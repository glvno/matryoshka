/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* Bluetooth broadcast sync (#1836, D-1398, D-1399; docs/ARCHITECTURE.md "Bluetooth broadcast sync"). One FM-1 leads:
 * its advertising packets carry its clock. Any number of FM-1s follow: they listen (passive scanning) and run their
 * clock on the leader's. No connection, no notes, no thru (owner, 2026-12-09). This file is the plain logic (the
 * payload, the leader's stamp, the follower's filter); ble_sync_fw.h binds it to the radio and the engine.
 *
 * The packet: one manufacturer-specific AD structure (type 0xFF) in the leader's ADV_IND, after the flags and the
 * BLE-MIDI service UUID (21 octets), in the place of the shortened name (D-1854; the scan response keeps the whole
 * name), so the advert stays the 31-octet legacy one and Macs still see a BLE-MIDI device:
 *   0      9 (the length of what follows)
 *   1      0xFF
 *   2..3   the company identifier, BS_CID, least significant first
 *   4      bits 0..2 seq (this advert's number, mod 8); 3..5 group (A..H); 6 the transport runs; 7 the stamp is exact
 *          ("clean": the event interrupt it was taken in was not held behind the audio interrupt)
 *   5..8   the stamp: the leader's position, in 1/256 clock ticks (24 a quarter note), when the PREVIOUS advert (seq - 1)
 *          went out; running: from the song's top; stopped: the leader's own clock (wraps at 2^24 ticks)
 *   9      bit 7 0: bits 4..6 the version (BS_VER), 0..3 the transport's generation (one more at each Start, Stop, Song
 *          Position and tempo change); bit 7 1: a start is coming (D-1477): bits 0..6 its tick, counted from the stamp's
 *          whole tick (1..127), while the transport stays stopped
 * The stamp is the previous advert's (a "follow-up"): the advertising engine adds its own random delay of 0..10 ms to
 * each event, so the leader learns when an advert went out only afterwards, in the event interrupt that ends it.
 *
 * Times are TIMER4 counts (24 MHz, wrapping every 179 s: compared as differences). The leader's stamp is taken at the
 * event interrupt's entry less BS_LAG_EVT; a follower's arrival at the RX interrupt's entry less BS_LAG_RX and the
 * channel's place in the event (37, 38, 39 go out BS_CH_US apart). "Clean": the interrupt was not held behind the audio
 * interrupt (it came in more than BS_CLEAN_US after the audio interrupt's last mark, blk_time.h bt_m), so its entry is
 * within a few microseconds of the radio event. A held one takes the middle of the audio interrupt that held it (its
 * first mark to the entry): the radio event fell somewhere in it. The filter takes both, each with its variance. The
 * leader also calls a stamp not exact when a scanner's SCAN_REQ was answered in that event (it lengthens the event).
 *
 * The follower's filter tracks the same two things as the clock follower (clock_follow.h: the time of a tick and the
 * period), but on points (arrival, position) a fraction of ticks apart, and each point with its own spread: exact
 * points are 100 times surer than held ones. That weighting needs a Kalman filter instead of clock_follow.h's equal
 * weights; it runs at the adverts' rate on the main loop, in single-precision float (the FPU, D-1111). The clock
 * follower's outlier hold, its restart from two points and its tempo-change test (residuals of one sign) are kept; a
 * tempo change loosens the period instead of halving the memory.
 *
 * A follower pairs two adverts in a row (their sequence numbers one apart, BS_PAIR_MIN_US..BS_PAIR_MAX_US apart): any
 * advertising interval the leader uses from 20 to 100 ms pairs, and eight lost adverts never pair by the wrapped
 * sequence number. Needs FM1_TICKS_PER_US. Host test: firmware/test/ble_sync_test.c (tools/ble_sync_test.sh: the
 * jitter suite, CFLAGS=-DBS_IV_US=... for another interval). */
#ifndef BLE_SYNC_H
#define BLE_SYNC_H
#include <stdint.h>

#define BS_US FM1_TICKS_PER_US
#define BS_CID 0xFFFFu                          /* the test company identifier (owner, #1836: D-1398) */
#define BS_AD_LEN 10u
#define BS_VER 0u
#ifndef BS_IV_US
#define BS_IV_US 30000u                         /* the leader's advertising interval while it leads (the engine counts
                                                 * 625 us steps; ble_sync_fw.h may switch it to BS_IV2_US for the rig) */
#endif
#define BS_PAIR_MIN_US 19000u                   /* two adverts in a row: at least the shortest interval, less 1 ms */
#define BS_PAIR_MAX_US 111000u                  /* .. at most the longest (100 ms) and the engine's 10 ms, plus 1 */
#define BS_CH_US 1250u                          /* the engine's spacing of the three PDUs (ble_hw_wl82.c ADVIDX) */
#ifndef BS_LAG_EVT
#define BS_LAG_EVT (2500u + 376u + 200u)        /* advert start -> the leader's event interrupt [estimate: rig] */
#endif
#ifndef BS_LAG_RX
#define BS_LAG_RX 376u                          /* PDU start -> the follower's RX interrupt (a 47-octet PDU) [estimate] */
#endif
#define BS_CLEAN_US 40u                         /* (blk_time.h: the audio ISR runs about 15 us after its last mark) [estimate: rig] */
#define BS_EXACT_US 15.0f                       /* an exact stamp's or arrival's spread (the entry's own latency, TIMER5) */
#define BS_HELD_LEAD_US 2400.0f                 /* a held stamp: how long the leader's audio interrupt is taken to run */
#define BS_QT 4.0f                              /* the filter: the time's drift a point, us^2 */
#define BS_QP 1e-6f                             /* .. the period's a tick, us^2 */
#define BS_LOOSE 0.003f                         /* a tempo change: the period's spread raised by this share of it */
#define BS_GATE_US 300.0f
#define BS_E_MAX 300000.0f                      /* .. a correction at most (us) */
#define BS_TOLD 0.3f                            /* a generation change: the period's spread this share of it */
#define BS_EX_MAX 250000.0f                     /* .. the learnt extra noise at most (500 us squared) */
#define BS_TEMPO_Z 2.0f                         /* .. seen when the residuals' mean passes this many standard deviations */
#define BS_LOST_MS 2000u                        /* no advert from the leader this long: lost */
#define BS_PMIN (8000u * BS_US)                 /* periods accepted: 8 .. 130 ms a tick (312 .. 19 bpm) */
#define BS_PMAX (130000u * BS_US)

struct bs_pay {
    uint32_t pos;                               /* Q8 ticks */
    uint8_t seq, group, run, clean, pend, until, gen, ver;
};

static void bs_pack(uint8_t *ad, const struct bs_pay *p)
{
    ad[0] = 9;
    ad[1] = 0xFF;
    ad[2] = (uint8_t)BS_CID;
    ad[3] = (uint8_t)(BS_CID >> 8);
    ad[4] = (uint8_t)((p->seq & 7u) | (p->group & 7u) << 3 | (p->run ? 0x40u : 0u) | (p->clean ? 0x80u : 0u));
    ad[5] = (uint8_t)p->pos;
    ad[6] = (uint8_t)(p->pos >> 8);
    ad[7] = (uint8_t)(p->pos >> 16);
    ad[8] = (uint8_t)(p->pos >> 24);
    ad[9] = p->pend ? (uint8_t)(0x80u | (p->until & 0x7Fu)) : (uint8_t)((BS_VER & 7u) << 4 | (p->gen & 15u));
}

/* our AD structure in an advert's AdvData (n octets): 1 and *p filled, else 0 */
static int bs_find(const uint8_t *ad, uint32_t n, struct bs_pay *p)
{
    uint32_t i = 0;
    while (i + 1u < n && ad[i]) {
        const uint8_t *d = ad + i;
        if (i + 1u + d[0] > n)
            return 0;
        if (d[0] == 9u && d[1] == 0xFFu && d[2] == (uint8_t)BS_CID && d[3] == (uint8_t)(BS_CID >> 8)) {
            p->seq = d[4] & 7u;
            p->group = d[4] >> 3 & 7u;
            p->run = d[4] >> 6 & 1u;
            p->clean = d[4] >> 7;
            p->pos = (uint32_t)d[5] | (uint32_t)d[6] << 8 | (uint32_t)d[7] << 16 | (uint32_t)d[8] << 24;
            p->pend = d[9] >> 7;
            p->until = p->pend ? d[9] & 0x7Fu : 0u;
            p->gen = p->pend ? 0u : d[9] & 15u;
            p->ver = p->pend ? BS_VER : d[9] >> 4 & 7u;
            return p->ver == BS_VER;
        }
        i += 1u + d[0];
    }
    return 0;
}

/* ---------------------------------------------------------------------------------------------- the leader --- */

struct bs_lead {
    uint8_t seq, have;
};
/* the event interrupt after an advert went out: `pos` the leader's position (Q8) at this interrupt's entry less
 * BS_LAG_EVT, `clean` that entry not held by the audio interrupt; writes the next advert's AD structure into ad */
static void bs_lead_event(struct bs_lead *l, uint32_t pos, int clean, uint8_t group, uint8_t run, uint8_t gen,
                          uint8_t pend, uint8_t until, uint8_t *ad)
{
    struct bs_pay p;
    p.seq = (uint8_t)(l->seq + 1u);             /* the next advert: it stamps this one */
    p.group = group;
    p.run = run;
    p.clean = (uint8_t)(clean && l->have);
    p.pos = pos;
    p.pend = pend;
    p.until = until;
    p.gen = gen;
    p.ver = BS_VER;
    l->seq = p.seq;
    l->have = 1;
    bs_pack(ad, &p);
}

/* -------------------------------------------------------------------------------------------- the follower --- */

struct bs_fol {
    /* the filter: position pq (Q8 ticks) falls at tq (TIMER4 Q8; low 32 bits of tq >> 8 wrap); p TIMER4 Q8 a tick;
     * c00, c01, c11 the covariance of (that time, the period) in us^2, us^2 a tick, us^2 a tick^2 */
    uint64_t tq;
    uint32_t pq, p;
    float c00, c01, c11, bias;                  /* bias: the residuals' mean (in standard deviations): a tempo change */
    uint32_t t1, pos1;                          /* the point before the filter locked, or the suspect held */
    float r1;                                   /* (that point's variance) */
    float ex;                                   /* the noise the variances miss, us^2 (learnt from the residuals) */
    uint8_t have, suspect, cool, chg;           /* chg: the generation changed (the next paired point takes it) */
    uint16_t nm;                                /* points since the filter (re)started */
    /* the leader and its adverts */
    uint8_t addr[6], rnd, leader, group, gen, run;
    uint8_t ng;                                 /* one more each time the line took a change of the generation or the
                                                 * transport, or a new leader (bs_plan acts on it) */
    uint8_t pend;                               /* a start is announced (D-1477), on the leader's tick pend_at */
    uint32_t pend_at;
    uint32_t heard;                             /* TIMER4 of its last advert */
    uint32_t at;                                /* the last advert's arrival (TIMER4, its event's start) */
    uint16_t at_held;                           /* .. how long the audio interrupt that held it ran (us; 0: exact) */
    uint8_t at_seq, at_ok;                      /* .. its seq; heard (the next advert stamps it) */
    /* counts (the test, DIAG) */
    uint32_t points, used, weak, unpaired, outliers, restarts, tempo, others;
};

static void bs_period(struct bs_fol *f, uint32_t p)
{
    f->p = p < BS_PMIN << 8 ? BS_PMIN << 8 : p >= BS_PMAX << 8 ? (BS_PMAX << 8) - 1u : p;
}

/* the filter from two points (t1, pos1, variance r1) and (t, pos, r); 0 when they give no period */
static int bs_restart(struct bs_fol *f, uint32_t t1, uint32_t pos1, float r1, uint32_t t, uint32_t pos, float r)
{
    int32_t dp = (int32_t)(pos - pos1);
    uint32_t dt = t - t1;
    float d;
    if (dp < 64 || dt > 2000000u * BS_US)       /* (a quarter tick at least) */
        return 0;
    d = (float)dp * (1.0f / 256.0f);
    bs_period(f, (uint32_t)(((uint64_t)dt << 16) / (uint32_t)dp));
    f->tq = (uint64_t)t << 8;
    f->pq = pos;
    f->c00 = r;
    f->c01 = r / d;
    f->c11 = (r + r1) / (d * d);
    f->bias = 0;
    f->suspect = 0;
    f->nm = 2;
    f->have = 2;
    f->restarts++;
    return 1;
}

/* the leader's position jumped (a Start, a Stop, a Song Position: the generation changed): the period kept, the phase
 * from this point */
static void bs_rephase(struct bs_fol *f, uint32_t t, uint32_t pos, float r)
{
    if (f->have < 2u) {
        f->have = 1;
        f->t1 = t;
        f->pos1 = pos;
        f->r1 = r;
        return;
    }
    f->tq = (uint64_t)t << 8;
    f->pq = pos;
    f->c00 = r;
    f->c01 = 0;
    f->bias = 0;
    f->suspect = 0;
}

/* the period's uncertainty raised (a tempo change, told or seen): the next points move it */
static void bs_loosen(struct bs_fol *f)
{
    float p = (float)(f->p >> 8) * (1.0f / BS_US);
    f->c11 += p * p * (BS_LOOSE * BS_LOOSE);
    f->bias = 0;
    f->cool = 4;
    f->tempo++;
}

/* 1 / sqrt(x), x > 0, to a part in 10^5 (no libm in the firmware: the bit trick and two Newton steps) */
static float bs_rsqrt(float x)
{
    union { float f; uint32_t u; } v;
    float y;
    v.f = x;
    v.u = 0x5F3759DFu - (v.u >> 1);
    y = v.f;
    y *= 1.5f - 0.5f * x * y * y;
    return y * (1.5f - 0.5f * x * y * y);
}

/* the TIMER4 time of position pos (Q8) on the filter's line */
static uint32_t bs_time_of(const struct bs_fol *f, uint32_t pos)
{
    return (uint32_t)((f->tq + (uint64_t)(((int64_t)(int32_t)(pos - f->pq) * (int64_t)f->p) >> 8)) >> 8);
}

/* the position (Q8) on the filter's line at TIMER4 time t */
static uint32_t bs_pos_at(const struct bs_fol *f, uint32_t t)
{
    int32_t dt = (int32_t)(t - (uint32_t)(f->tq >> 8));
    return f->pq + (uint32_t)(int32_t)(((int64_t)dt << 16) / (int64_t)(f->p | 1u));
}

/* one point: the leader was at pos (Q8) at our TIMER4 time t, give or take r (its variance, us^2). A Kalman filter on
 * (the time of a position, the period): a point's step d (ticks) moves the prediction d periods on, and the period
 * drifts BS_QP us^2 a tick (the crystals; a tempo change is caught by the residuals' mean). A point off by more than 5
 * of its standard deviations (and BS_GATE_US) is held as a suspect: the next point decides (back on the line: it was
 * an outlier; off again: the tempo jumped, the filter starts again from the two) */
static void bs_point(struct bs_fol *f, uint32_t t, uint32_t pos, float r)
{
    int32_t dp;
    uint64_t pred;
    float d, e, s, k0, k1, c00, c01, c11;
    int exact;
    f->used++;
    if (f->have < 2u) {
        if (!f->have || !bs_restart(f, f->t1, f->pos1, f->r1, t, pos, r)) {
            f->have = 1;
            f->t1 = t;
            f->pos1 = pos;
            f->r1 = r;
        }
        return;
    }
    dp = (int32_t)(pos - f->pq);
    if (dp <= 0 || dp > (int32_t)(4000u << 8)) {  /* (back, or far on: the position jumped without a generation) */
        f->outliers++;
        bs_rephase(f, t, pos, r);
        return;
    }
    d = (float)dp * (1.0f / 256.0f);
    pred = f->tq + (uint64_t)(((int64_t)dp * (int64_t)f->p) >> 8);
    e = (float)(int32_t)(t - (uint32_t)(pred >> 8)) * (1.0f / BS_US);
    c00 = f->c00 + 2.0f * d * f->c01 + d * d * f->c11 + BS_QT;
    c01 = f->c01 + d * f->c11;
    c11 = f->c11 + d * BS_QP;
    exact = r <= 4.0f * BS_EXACT_US * BS_EXACT_US;
    r += f->ex;
    s = c00 + r;
#ifdef BS_DEBUG
    BS_DEBUG(f, e, r, s);
#endif
    if (e * e > 25.0f * s && (e > BS_GATE_US || e < -BS_GATE_US) && f->nm >= 8u) {
        f->outliers++;
        if (!f->suspect) {                      /* held: the next point decides */
            f->suspect = 1;
            f->t1 = t;
            f->pos1 = pos;
            f->r1 = r;
            return;
        }
        if (!bs_restart(f, f->t1, f->pos1, f->r1, t, pos, r))   /* off twice: the tempo jumped */
            bs_rephase(f, t, pos, r);
        return;
    }
    f->suspect = 0;
    if (exact) {                                /* (the exact points alone tell the noise the variances miss) */
        float x = f->ex + (e * e - s) * (1.0f / 32.0f);
        f->ex = x > 0.0f ? (x < BS_EX_MAX ? x : BS_EX_MAX) : 0.0f;
    }
    k0 = c00 / s;
    k1 = c01 / s;
    if (e > BS_E_MAX)                           /* (the corrections as 32-bit integers: no 64-bit float conversion) */
        e = BS_E_MAX;
    else if (e < -BS_E_MAX)
        e = -BS_E_MAX;
    f->tq = pred + (uint64_t)(int64_t)(int32_t)(k0 * e * (256.0f * BS_US));
    bs_period(f, (uint32_t)((int32_t)f->p + (int32_t)(k1 * e * (256.0f * BS_US))));
    f->pq = pos;
    f->c00 = (1.0f - k0) * c00;
    f->c01 = (1.0f - k0) * c01;
    f->c11 = c11 - k1 * c01;
    if (f->nm < 65535u)
        f->nm++;
    f->bias += (e * bs_rsqrt(s) - f->bias) * 0.25f;   /* (the residuals in their standard deviations: the mean's
                                                 * spread is about 0.38) */
    if (f->cool)
        f->cool--;
    else if (f->nm >= 8u && (f->bias > BS_TEMPO_Z || f->bias < -BS_TEMPO_Z))
        bs_loosen(f);                           /* residuals of one sign: the tempo changed */
}

static int bs_addr_lt(const uint8_t *a, uint8_t ar, const uint8_t *b, uint8_t br)
{
    int i;
    if (ar != br)
        return ar < br;
    for (i = 5; i >= 0; i--)
        if (a[i] != b[i])
            return a[i] < b[i];
    return 0;
}

/* what an advert told the follower (bs_rx's result): bit 0 a new point went to the filter, bit 1 a second leader in
 * the group. The transport's state is in f (run, gen, pend: bs_plan reads it) */
enum { BS_RX_POINT = 1, BS_RX_TWO = 2 };

/* an advert with our AD structure, from addr (6 octets, rnd its TxAdd), its RX interrupt's entry t (TIMER4) on channel
 * ch (37..39); held: 0 when that entry was exact, else how long the audio interrupt that held it ran (us), and t the
 * middle of that interrupt. The leader: the lowest address heard in our group (so every follower picks the same),
 * kept until it is not heard for BS_LOST_MS */
static uint32_t bs_rx(struct bs_fol *f, const uint8_t *addr, uint8_t rnd, uint32_t t, uint8_t ch, uint32_t held,
                      const struct bs_pay *p)
{
    uint32_t r = 0, s = p->seq & 7u, q = (s - 1u) & 7u, k, pt, pok;
    uint16_t ph;
    float v;
    if (p->group != f->group)
        return 0;
    if (f->leader && !(rnd == f->rnd && addr[0] == f->addr[0] && addr[1] == f->addr[1] && addr[2] == f->addr[2] &&
                       addr[3] == f->addr[3] && addr[4] == f->addr[4] && addr[5] == f->addr[5])) {
        f->others++;
        if (t - f->heard < BS_LOST_MS * 1000u * BS_US && !bs_addr_lt(addr, rnd, f->addr, f->rnd))
            return BS_RX_TWO;
        r |= BS_RX_TWO;                         /* a lower address, or ours lost: this one leads now */
        f->leader = 0;
    }
    if (!f->leader) {                           /* (a new leader: the line from scratch, its transport taken once the
                                                 * line stands, bs_plan) */
        for (k = 0; k < 6u; k++)
            f->addr[k] = addr[k];
        f->rnd = rnd;
        f->leader = 1;
        f->have = 0;
        f->at_ok = 0;
        f->gen = p->gen;
        f->run = p->run;
        f->chg = 0;
        f->ng++;
    }
    f->heard = t;
    f->points++;
    t -= (uint32_t)(ch - 37u) * BS_CH_US * BS_US + BS_LAG_RX * BS_US;
    pt = f->at;
    ph = f->at_held;
    pok = f->at_ok && f->at_seq == q;
    f->at = t;
    f->at_held = (uint16_t)(held < 65535u ? held : 65535u);
    f->at_seq = (uint8_t)s;
    f->at_ok = 1;
    if (p->pend) {                              /* (the transport stopped, a start announced: D-1477) */
        f->pend = 1;
        f->pend_at = (p->pos >> 8) + p->until;
    } else {
        f->pend = 0;
        if (p->gen != f->gen || p->run != f->run) {
            f->gen = p->gen;
            f->run = p->run;
            f->chg = 1;
        }
    }
    if (!pok || t - pt < BS_PAIR_MIN_US * BS_US || t - pt > BS_PAIR_MAX_US * BS_US) {
        f->unpaired++;                          /* the advert it stamps was not heard (or is not the one before) */
        return r;
    }
    /* the point's variance: each side exact (BS_EXACT_US) or held (uniform over its audio interrupt: w^2 / 12) */
    v = (float)ph;
    v = 2.0f * BS_EXACT_US * BS_EXACT_US + v * v * (1.0f / 12.0f) +
        (p->clean ? 0.0f : BS_HELD_LEAD_US * BS_HELD_LEAD_US * (1.0f / 12.0f));
    if (ph || !p->clean)
        f->weak++;
    if (f->chg && f->have >= 2u) {              /* a Start, Stop, Song Position or tempo change: the phase from this
                                                 * point, the period free to move (the next point gives it afresh) */
        float pp = (float)(f->p >> 8) * (1.0f / BS_US) * BS_TOLD;
        f->chg = 0;
        f->ng++;
        bs_rephase(f, pt, p->pos, v);
        f->c11 = pp * pp;
        f->tempo++;
        return r | BS_RX_POINT;
    }
    bs_point(f, pt, p->pos, v);
    return r | BS_RX_POINT;
}

/* ---------------------------------------------------------------------------- the follower's transport --- */

/* The leader's ticks for the follower's engine (ble_sync_fw.h bsync_poll; the host test drives them the same way): next,
 * the leader's tick the engine gets next (whole ticks on the line's scale: the leader's own clock while it is stopped,
 * the song's from its top while it runs); a start waits for tick `at`, from song position `from`; shift: a start
 * announced on the leader's own clock (D-1477), whose scale moves back by it once the leader's transport runs */
struct bs_play {
    uint32_t next, at, from, shift;
    uint8_t locked, start, ng, jump;            /* jump: a jump waits for the line to take its change (f->chg) */
};
/* bs_plan's answer: the engine follows from now (eng_clock_external), the transport stops now, the line jumped (a
 * relock: more than BS_SLIDE ticks off, so the leader's position is taken afresh, a Song Position while it runs) */
enum { BS_DO_LOCK = 1, BS_DO_STOP = 2, BS_DO_JUMP = 4 };
#define BS_SLIDE 8                              /* ticks the line may move under the ticks already handed before a jump */
#define BS_SAME 2                               /* .. at most this far off after a change: the transport goes on */

/* after a pass's adverts (now: TIMER4; running: the follower's transport runs): what to do (BS_DO_*) */
static uint32_t bs_plan(struct bs_fol *f, struct bs_play *pl, uint32_t now, int running)
{
    uint32_t out = 0, p;
    int32_t off;
    if (f->have < 2u)
        return 0;
    if (pl->ng != f->ng && !f->chg && f->run && pl->shift) {
        pl->next -= pl->shift;                  /* (the announced start came: the leader counts from the song's top; */
        pl->at -= pl->shift;                    /* a start still waiting moves with it) */
        pl->shift = 0;
    }
    p = (bs_pos_at(f, now) >> 8) + 2u;          /* (from two ticks on: none handed twice) */
    off = (int32_t)(p - pl->next);
    if (!pl->locked || off > BS_SLIDE || off < -BS_SLIDE) {
        out = pl->locked ? BS_DO_JUMP : BS_DO_LOCK;
        pl->jump = pl->locked;
        pl->locked = 1;
        pl->next = p;
    }
    if (f->pend && !f->run && !running) {      /* a start on the leader's tick pend_at, or at once when it went by */
        pl->start = 1;
        pl->shift = f->pend_at;
        pl->at = (int32_t)(f->pend_at - pl->next) > 0 ? f->pend_at : pl->next;
        pl->from = pl->at - f->pend_at;
        return out;
    }
    if (pl->start && pl->shift && !running) {   /* (the announcement ended without a start: PLAY again on the leader) */
        pl->start = 0;
        pl->shift = 0;
    }
    if (f->chg || (pl->ng == f->ng && !pl->jump))
        return out;
    pl->ng = f->ng;
    if (!f->run) {                              /* the leader stopped */
        pl->start = 0;
        pl->shift = 0;
        if (running)
            out |= BS_DO_STOP;
    } else if ((!running && !pl->start) || pl->jump || off > BS_SAME || off < -BS_SAME) {
        pl->start = 1;                          /* it started, or its position moved: the follower there, on next */
        pl->shift = 0;
        pl->at = pl->from = pl->next;
    }
    pl->jump = 0;
    return out;
}

/* the next tick, when its time (*t) is less than `ahead` from now: 0 none yet; 1 a tick; 2 a tick the transport starts
 * on, from song position *from */
static uint32_t bs_tick(const struct bs_fol *f, struct bs_play *pl, uint32_t now, uint32_t ahead, uint32_t *t, uint32_t *from)
{
    uint32_t k = 1;
    *t = bs_time_of(f, pl->next << 8);
    if ((int32_t)(*t - now) >= (int32_t)ahead)
        return 0;
    if (pl->start && (int32_t)(pl->next - pl->at) >= 0) {
        pl->start = 0;
        *from = pl->from + (pl->next - pl->at);
        k = 2;
    }
    pl->next++;
    return k;
}
#endif
