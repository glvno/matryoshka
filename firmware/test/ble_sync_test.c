/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* Bluetooth broadcast sync (firmware/src/ble_sync.h, D-1398, D-1399) on the host: a leader FM-1 advertises its clock, a
 * follower scans and runs its filter, both with the timing the radio and the interrupts give them:
 *   - the leader's advertising events BS_IV_US + a random 0..10 ms apart (the engine's advDelay), three PDUs 1.25 ms
 *     apart on 37, 38, 39; its event interrupt BS_LAG_EVT after the event's start; an event a scanner's SCAN_REQ
 *     lengthened is marked not exact, as the firmware's leader marks it (ble_sync_fw.h bsync_adv_req);
 *   - the follower scanning 37.5 ms of every 40 ms (ble_cfg.h), one channel a window, 37 -> 38 -> 39; a PDU heard only
 *     inside a window on its channel, and lost besides at random (interference);
 *   - on both, the BLE interrupts below the audio interrupt (a 128-frame half at 44,118 Hz, its length the CPU load)
 *     and the 2 kHz TIMER5 tick: an interrupt that comes while one of them runs waits for its end; "clean" is the
 *     firmware's test (its entry more than BS_CLEAN_US after the audio interrupt's last mark);
 *   - two crystals: the follower's TIMER4 and audio clock off the leader's by ppm;
 *   - the follower's ticks on its samples (the engine places each tick on the sample heard at its time).
 * Each of the leader's ticks is judged where the follower puts it, against where the leader plays it, with the
 * follower's line as it stood 12 ms before (when its main loop hands the tick to the engine). Reported as #1831's
 * jitter suite: mean, standard deviation, worst; and the drift (the mean in the first and the last minute).
 *   tools/ble_sync_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define FM1_TICKS_PER_US 24u
#include "../src/ble_sync.h"

#define SR 44118.0
#define HALF_S (128.0 / SR)
#define TICK_HZ 24e6

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static uint64_t rs = 88172645463325252ull;
static double jr(void)                              /* [0, 1) */
{
    rs ^= rs << 13;
    rs ^= rs >> 7;
    rs ^= rs << 17;
    return (double)(rs >> 11) / 9007199254740992.0;
}

/* one FM-1's interrupts above the BLE ones: the audio half (period HALF_S scaled by the crystal, length load x that)
 * and TIMER5 (500 us, 3..30 us) */
typedef struct {
    double ppm, load, a0, t5;                       /* crystal, CPU load, the audio's phase, TIMER5's phase */
} unit;
static double u_scale(const unit *u) { return 1.0 + u->ppm * 1e-6; }
static double irq_raw, irq_held;                    /* (the last entry itself; held: the audio interrupt's length, s) */
/* the BLE interrupt raised at x (true seconds): the time the firmware gives it (its entry, or held: the middle of the
 * audio interrupt that held it, from that one's first mark to the entry), and whether it calls the entry clean */
static double irq_enter(const unit *u, double x, int *clean)
{
    double in;
    double th = HALF_S / u_scale(u), d = u->load * th, k, s, e, mark;
    double t5p = 500e-6 / u_scale(u);
    x += (1.0 + 3.0 * jr()) * 1e-6;                 /* (the entry's own latency) */
    k = floor((x - u->a0) / th);
    s = u->a0 + k * th;
    e = s + d * (0.9 + 0.2 * jr());                 /* (this half's length varies a little) */
    if (x >= s && x < e)
        x = e + 2e-6;                               /* held behind the audio interrupt */
    mark = (x >= e ? e : s - th + d) - 15e-6;       /* (the last mark is a little before the ISR's end) */
    in = x >= e ? s : s - th;                       /* (its first mark) */
    {
        double k5 = floor((x - u->t5) / t5p), s5 = u->t5 + k5 * t5p, d5 = (3.0 + 27.0 * jr()) * 1e-6;
        if (x >= s5 && x < s5 + d5)
            x = s5 + d5 + 1e-6;                     /* held behind TIMER5 (not detected: small) */
    }
    irq_raw = x;
    *clean = (x - mark) * 1e6 > BS_CLEAN_US;
    irq_held = *clean ? 0 : x - in;
    return *clean ? x : (in + x) / 2;
}
static uint32_t ticks_of(const unit *u, double t, double off) { return (uint32_t)(uint64_t)llround(t * TICK_HZ * u_scale(u) + off); }
static double true_of(const unit *u, uint32_t tk, double off, double near)   /* TIMER4 count -> true seconds near `near` */
{
    double base = near * TICK_HZ * u_scale(u) + off;
    int64_t d = (int32_t)(tk - (uint32_t)(uint64_t)llround(base));
    return (base + (double)d - off) / (TICK_HZ * u_scale(u));
}

/* the leader's tempo: bpm b0 until `at` seconds (on its own clock), then a jump to b1 (ramp 0) or a ramp over `ramp` s */
typedef struct {
    const char *name;
    double b0, b1, at, ramp;
    double loadL, loadF, ppmL, ppmF;
    double loss;                                    /* PDUs lost besides the scan gaps */
    double extra_us;                                /* unmodelled jitter on each stamp and arrival, uniform +- (us) */
    double sreq;                                    /* share of events a scanner's SCAN_REQ lengthens by 0.8 ms */
    int detect;                                     /* the firmware's held test and middle (0: every entry taken as exact) */
    int gen_jump;                                   /* the leader counts its generation up at the jump */
    double secs;
    double lim_mean, lim_sd, lim_max;               /* the check's limits, ms */
} scase;

static double c_b0, c_b1, c_at, c_ramp;
static double pos_at(double s)                      /* ticks at leader seconds s (from 0) */
{
    double r0 = c_b0 * 24.0 / 60.0, r1 = c_b1 * 24.0 / 60.0;
    if (s <= c_at)
        return r0 * s;
    if (c_ramp <= 0)
        return r0 * c_at + r1 * (s - c_at);
    if (s <= c_at + c_ramp) {
        double u = s - c_at;
        return r0 * c_at + r0 * u + (r1 - r0) * u * u / (2.0 * c_ramp);
    }
    return r0 * c_at + (r0 + r1) * c_ramp / 2.0 + r1 * (s - c_at - c_ramp);
}
static double sec_of_pos(double p)                  /* the inverse (bisection) */
{
    double lo = 0, hi = 1;
    while (pos_at(hi) < p)
        hi *= 2;
    for (int i = 0; i < 60; i++) {
        double m = (lo + hi) / 2;
        if (pos_at(m) < p)
            lo = m;
        else
            hi = m;
    }
    return (lo + hi) / 2;
}

typedef struct {
    int n;
    double mean, sd, mn, mx, m_first, m_last, lock_s, t_mn, t_mx;
    uint32_t points, used, weak, unpaired, outliers, restarts, tempo;
} sres;

static sres run_case(const scase *c, uint64_t seed)
{
    unit L = {c->ppmL, c->loadL, 0, 0}, F = {c->ppmF, c->loadF, 0, 0};
    double offF, e, t_end = c->secs, sw0;
    struct bs_lead ld;
    struct bs_fol f;
    uint8_t ad[BS_AD_LEN], addr[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0xC6};
    struct bs_pay pay;
    double sum = 0, sum2 = 0, mn = 1e9, mx = -1e9, t_mn = 0, t_mx = 0, s_first = 0, s_last = 0, lock = -1;
    int n = 0, n_first = 0, n_last = 0, have_pay = 0;
    long tick = 1;
    sres r;
    rs = seed;
    L.a0 = jr() * HALF_S;
    L.t5 = jr() * 500e-6;
    F.a0 = jr() * HALF_S;
    F.t5 = jr() * 500e-6;
    offF = jr() * 4e9;
    sw0 = jr() * 0.04;
    c_b0 = c->b0, c_b1 = c->b1, c_at = c->at, c_ramp = c->ramp;
    memset(&ld, 0, sizeof ld);
    memset(&f, 0, sizeof f);
    e = 0.3 + jr() * 0.05;                          /* (the follower starts listening at 0.3 s) */
    while (e < t_end) {
        double x, ent, pdu;
        int clean, ch, sreq;
        /* the follower hears this advert (its payload was written after the one before) */
        if (have_pay) {
            for (ch = 37; ch <= 39; ch++) {
                double w;
                long wi;
                pdu = e + (ch - 37) * BS_CH_US * 1e-6;
                w = (pdu - sw0) / 0.04;
                wi = (long)floor(w);
                if (37 + (int)(((wi % 3) + 3) % 3) != ch)
                    continue;
                if ((w - wi) * 0.04 + 376e-6 > 0.0375 || jr() < c->loss)
                    continue;
                /* (the ticks due before this reception were handed to the engine on the line as it stood) */
                for (;;) {
                    double tt = sec_of_pos((double)tick) / u_scale(&L), est;
                    uint32_t ft;
                    if (tt - 0.012 > pdu)
                        break;
                    if (f.have >= 2u) {
                        ft = bs_time_of(&f, (uint32_t)(tick << 8));
                        est = true_of(&F, ft, offF, tt);
                        est = ceil(est * SR * u_scale(&F)) / (SR * u_scale(&F));   /* (on a sample) */
                        {
                            double err = (est - tt) * 1e3;
                            if (lock < 0 && fabs(err) < 1.0)
                                lock = tt;
                            if (tt > 5.0) {
                                sum += err;
                                sum2 += err * err;
                                if (err < mn)
                                    mn = err, t_mn = tt;
                                if (err > mx)
                                    mx = err, t_mx = tt;
                                n++;
                                if (tt < 65.0) {
                                    s_first += err;
                                    n_first++;
                                }
                                if (tt > t_end - 60.0) {
                                    s_last += err;
                                    n_last++;
                                }
                            }
                        }
                    }
                    tick++;
                }
                x = pdu + BS_LAG_RX * 1e-6;
                ent = irq_enter(&F, x, &clean);
                if (!c->detect) {
                    ent = irq_raw;
                    clean = 1;
                }
                ent += (jr() * 2.0 - 1.0) * c->extra_us * 1e-6;
#ifdef BS_DEBUG
                dbg_now = pdu;
#endif
                bs_rx(&f, addr, 1, ticks_of(&F, ent, offF), (uint8_t)ch, clean ? 0u : (uint32_t)(irq_held * 1e6), &pay);
                break;                              /* (one window: one PDU of an event at most) */
            }
        }
        /* the leader's event interrupt after it: the stamp of this advert goes into the next one */
        sreq = jr() < c->sreq;
        x = e + BS_LAG_EVT * 1e-6 + (sreq ? 800e-6 : 0);
        ent = irq_enter(&L, x, &clean);
        if (!c->detect) {
            ent = irq_raw;
            clean = 1;
        }
        ent += (jr() * 2.0 - 1.0) * c->extra_us * 1e-6;
        {
            double ls = (ent - BS_LAG_EVT * 1e-6) * u_scale(&L);   /* (the stamp's time on the leader's own clock) */
            double p = pos_at(ls);
            uint8_t gen = (uint8_t)(c->gen_jump && ls > c->at);   /* (a leader that tells its tempo changes) */
            bs_lead_event(&ld, (uint32_t)(uint64_t)llround(p * 256.0), clean && !sreq, 0, 1, gen, 0, 0, ad);
            bs_find(ad, BS_AD_LEN, &pay);
            have_pay = 1;
        }
        e += BS_IV_US * 1e-6 / u_scale(&L) + jr() * 0.010;
    }
    r.n = n;
    r.mean = n ? sum / n : 0;
    r.sd = n ? sqrt(sum2 / n - r.mean * r.mean) : 0;
    r.mn = mn;
    r.mx = mx;
    r.m_first = n_first ? s_first / n_first : 0;
    r.m_last = n_last ? s_last / n_last : 0;
    r.lock_s = lock;
    r.t_mn = t_mn;
    r.t_mx = t_mx;
    r.points = f.points, r.used = f.used, r.unpaired = f.unpaired, r.tempo = f.tempo;
    r.outliers = f.outliers, r.restarts = f.restarts, r.weak = f.weak;
    return r;
}

static void suite(void)
{
    static const scase C[] = {
        /* name                                     b0   b1   at  ramp loadL loadF ppmL ppmF loss extra sreq det gen secs mean  sd   max */
        {"120 bpm, idle CPUs (20 %)",               120, 120, 0,  0,   0.2, 0.2,  0,   0,   0.1, 0,    0,   1,  0,  120, 0.1, 0.1, 0.4},
        {"120 bpm, 80 % CPU both",                  120, 120, 0,  0,   0.8, 0.8,  0,   0,   0.1, 0,    0,   1,  0,  120, 0.1, 0.2, 0.6},
        {"120 bpm, leader 85 %, follower 10 %",     120, 120, 0,  0,   0.85, 0.1, 0,   0,   0.1, 0,    0,   1,  0,  120, 0.1, 0.2, 0.6},
        {"  the same, held entries taken as exact", 120, 120, 0,  0,   0.85, 0.1, 0,   0,   0.1, 0,    0,   0,  0,  120, 1.5, 0.6, 3.0},
        {"120 bpm, crystals +40 / -40 ppm, 10 min", 120, 120, 0,  0,   0.6, 0.6,  40,  -40, 0.1, 0,    0,   1,  0,  600, 0.1, 0.2, 0.6},
        {"174 bpm, 30 % loss, 70 % CPU",            174, 174, 0,  0,   0.7, 0.7,  20,  -20, 0.3, 0,    0,   1,  0,  120, 0.1, 0.2, 0.7},
        {"60 bpm, 80 % CPU",                        60,  60,  0,  0,   0.8, 0.8,  20,  -20, 0.1, 0,    0,   1,  0,  120, 0.1, 0.2, 0.7},
        {"120 bpm, +-100 us unmodelled jitter",     120, 120, 0,  0,   0.6, 0.6,  20,  -20, 0.1, 100,  0,   1,  0,  120, 0.2, 0.3, 1.0},
        {"120 bpm, +-500 us unmodelled jitter",     120, 120, 0,  0,   0.6, 0.6,  20,  -20, 0.1, 500,  0,   1,  0,  120, 0.2, 0.3, 4.0},
        {"120 bpm, 30 % of events 0.8 ms longer",   120, 120, 0,  0,   0.6, 0.6,  20,  -20, 0.1, 0,    0.3, 1,  0,  120, 0.1, 0.2, 0.6},
        {"120 -> 150 bpm jump at 30 s",             120, 150, 30, 0,   0.6, 0.6,  20,  -20, 0.1, 0,    0,   1,  0,  120, 0.5, 3.0, 80},
        {"  the same, the leader tells the change", 120, 150, 30, 0,   0.6, 0.6,  20,  -20, 0.1, 0,    0,   1,  1,  120, 0.5, 3.0, 80},
        {"100 -> 140 bpm ramp over 16 s",           100, 140, 30, 16,  0.6, 0.6,  20,  -20, 0.1, 0,    0,   1,  0,  120, 0.5, 1.5, 12},
    };
    uint32_t i;
    char what[200];
    printf("advertising every %u ms + 0..10 ms; scan 37.5 of 40 ms\n", BS_IV_US / 1000u);
    for (i = 0; i < sizeof C / sizeof C[0]; i++) {
        const scase *c = &C[i];
#ifdef BS_DEBUG
        dbg_on = getenv("BS_CASE") && atoi(getenv("BS_CASE")) == (int)i;
#endif
        sres r = run_case(c, 0x9E3779B97F4A7C15ull * (i + 1));
        double worst = r.mx > -r.mn ? r.mx : -r.mn;
        printf("%s: %d ticks\n      vs the leader: mean %+.3f sd %.3f min %+.3f (at %.1f s) max %+.3f (at %.1f s) ms; drift: first minute %+.3f, last "
               "%+.3f ms; locked (within 1 ms) %.2f s after it began listening\n      adverts heard %u, points used %u (weak %u), unpaired %u, outliers %u, "
               "restarts %u, tempo changes %u\n",
               c->name, r.n, r.mean, r.sd, r.mn, r.t_mn, r.mx, r.t_mx, r.m_first, r.m_last, r.lock_s - 0.3, r.points, r.used, r.weak,
               r.unpaired, r.outliers, r.restarts, r.tempo);
        snprintf(what, sizeof what, "  %s: |mean| <= %.1f, sd <= %.1f, worst <= %.1f ms", c->name, c->lim_mean, c->lim_sd,
                 c->lim_max);
        check(what, r.n > 100 && fabs(r.mean) <= c->lim_mean && r.sd <= c->lim_sd && worst <= c->lim_max);
        if (c->at > 0) {                            /* (a tempo change: its worst error over 20 runs, each its own luck) */
            double w[20], t;
            int a, b2;
            for (a = 0; a < 20; a++) {
                sres q = run_case(c, 0xD1B54A32D192ED03ull * (i + 1) + (uint64_t)a * 7919u);
                w[a] = q.mx > -q.mn ? q.mx : -q.mn;
            }
            for (a = 0; a < 20; a++)
                for (b2 = a + 1; b2 < 20; b2++)
                    if (w[b2] < w[a])
                        t = w[a], w[a] = w[b2], w[b2] = t;
            printf("      worst error over 20 runs: median %.1f, 90th percentile %.1f, largest %.1f ms\n", w[9], w[17], w[19]);
        }
    }
}

/* the payload's layout: what bs_pack writes bs_find reads back, inside an advert with the flags and the UUID before */
static void payload(void)
{
    uint8_t adv[31] = {2, 0x01, 0x06, 17, 0x07};
    struct bs_pay p = {0xFEDCBA98u, 5, 6, 1, 1, 0, 0, 9, 0}, q;
    memset(&q, 0, sizeof q);
    bs_pack(adv + 21, &p);
    check("payload: 21 + 10 octets, read back", bs_find(adv, 31, &q) && q.pos == p.pos && q.seq == 5 && q.group == 6 &&
                                                     q.run && q.clean && !q.pend && q.gen == 9);
    p.pend = 1;
    p.until = 100;
    bs_pack(adv + 21, &p);
    check("payload: a start coming", bs_find(adv, 31, &q) && q.pend && q.until == 100);
    adv[23] = 0x59;                                 /* (another company's data) */
    check("payload: another company identifier is not ours", !bs_find(adv, 31, &q));
}

/* two leaders in one group: every follower takes the lowest address; a lost leader gives way */
static void leaders(void)
{
    struct bs_fol f;
    struct bs_pay p = {0, 1, 2, 0, 1, 0, 0, 0, 0};
    uint8_t a[6] = {9, 9, 9, 9, 9, 0xC9}, b[6] = {1, 1, 1, 1, 1, 0xC1};
    memset(&f, 0, sizeof f);
    f.group = 2;
    bs_rx(&f, a, 1, 1000, 37, 1, &p);
    check("leaders: the first heard leads", f.leader && f.addr[0] == 9);
    check("leaders: a lower address takes over", (bs_rx(&f, b, 1, 2000, 37, 1, &p) & BS_RX_TWO) && f.addr[0] == 1);
    check("leaders: a higher one is only noted", (bs_rx(&f, a, 1, 3000, 37, 1, &p) & BS_RX_TWO) && f.addr[0] == 1);
    bs_rx(&f, a, 1, 3000 + (BS_LOST_MS + 1u) * 1000u * BS_US, 37, 1, &p);
    check("leaders: the lower one lost, the other leads", f.addr[0] == 9);
    p.group = 3;
    check("leaders: another group is not heard", !bs_rx(&f, b, 1, 4000, 37, 1, &p));
}

/* ---- the transport (bs_plan, bs_tick): a leader that starts (with and without the announced start, D-1477), stops,
 * jumps (a Song Position), changes tempo and goes silent; a follower's main loop every millisecond with a stand-in
 * engine. The radio's timing is perfect here (the suite above judges it): what is checked is where and when the
 * follower's transport starts and stops, and that its ticks stay on the leader's */
typedef struct {
    double rate, own0, t0;                          /* ticks a second; the leader's own clock: own0 at t0 */
    int run;
    double top;                                     /* running: the song's position = own - top */
    double pend_at;                                 /* a start announced on this own tick (0: none) */
    uint8_t gen;
} tl_lead;
static double tl_own(const tl_lead *l, double t) { return l->own0 + l->rate * (t - l->t0); }
static double tl_time(const tl_lead *l, double own) { return l->t0 + (own - l->own0) / l->rate; }
enum { TL_PLAY, TL_PLAY_CIN, TL_STOP, TL_SPP, TL_TEMPO, TL_MUTE, TL_UNMUTE };
typedef struct { double t; int what; double v; } tl_ev;
typedef struct {
    int starts, stops, ticks, bad, mute_ticks;
    double first_start, first_stop, start_err, worst;   /* (s after the leader's; the first start's error, the worst tick's, ms) */
    uint32_t last_from;
} tl_res;

static tl_res tl_run(const tl_ev *ev, int nev, double secs, double ppmF)
{
    tl_lead L = {2 * 24.0, 0, 0, 0, 0, 0, 0};       /* 120 bpm */
    struct bs_lead ld;
    struct bs_fol f;
    struct bs_play pl;
    struct bs_pay pay;
    uint8_t ad[BS_AD_LEN], addr[6] = {1, 2, 3, 4, 5, 0xC6};
    double e = 0.01, offF = 12345678.0, sc = TICK_HZ * (1.0 + ppmF * 1e-6), t, lead_start = -1, lead_stop = -1, arr = -1;
    double settle = 0;                              /* (ticks are judged from here: half a second after a change) */
    int k = 0, mute = 0, have = 0, running = 0, blind = 0;
    tl_res r;
    memset(&r, 0, sizeof r);
    r.first_start = r.first_stop = -1;
    memset(&ld, 0, sizeof ld);
    memset(&f, 0, sizeof f);
    memset(&pl, 0, sizeof pl);
    rs = 0x2545F4914F6CDD1Dull;
    for (t = 0; t < secs; t += 0.001) {
        uint32_t now = (uint32_t)(uint64_t)llround(t * sc + offF), tk, from, x, sh, d;
        for (; k < nev && ev[k].t <= t; k++) {      /* the leader's panel */
            double o = tl_own(&L, t);
            settle = t + 0.5;
            blind |= mute;                          /* (a change the follower cannot hear yet) */
            switch (ev[k].what) {
            case TL_PLAY: L.run = 1, L.top = ceil(o), L.gen++, lead_start = tl_time(&L, L.top); break;
            case TL_PLAY_CIN: L.pend_at = ceil(o + 0.25 * L.rate), lead_start = tl_time(&L, L.pend_at); break;
            case TL_STOP: L.run = 0, L.gen++, lead_stop = t; break;
            case TL_SPP: L.top = ceil(o) - ev[k].v, L.gen++; break;
            case TL_TEMPO: L.own0 = o, L.t0 = t, L.rate = ev[k].v * 24.0 / 60.0, L.gen++; break;
            case TL_MUTE: mute = 1; break;
            default: mute = blind = 0; break;
            }
        }
        if (L.pend_at > 0 && tl_own(&L, t) >= L.pend_at) {   /* (the announced start's tick) */
            L.run = 1, L.top = L.pend_at, L.gen++, L.pend_at = 0;
        }
        if (have && arr >= 0 && t >= arr) {         /* the follower hears the advert */
            if (!mute && jr() >= 0.1)
                bs_rx(&f, addr, 1, (uint32_t)(uint64_t)llround(arr * sc + offF) + BS_LAG_RX * BS_US, 37, 0, &pay);
            arr = -1;
        }
        if (t >= e + 0.003) {                       /* the leader's event interrupt after advert e: its stamp, next */
            double o = tl_own(&L, e), pos = L.run ? o - L.top : o;
            uint32_t p8 = (uint32_t)(int64_t)llround(pos * 256.0), u = L.pend_at > 0 && !L.run ? (uint32_t)(L.pend_at - floor(pos)) : 0u;
            bs_lead_event(&ld, p8, 1, 0, (uint8_t)L.run, (uint8_t)(L.gen & 15u), (uint8_t)(u >= 1u && u <= 127u), (uint8_t)u, ad);
            bs_find(ad, BS_AD_LEN, &pay);
            have = 1;
            e += BS_IV_US * 1e-6 + jr() * 0.010;
            arr = e;                                /* (the next advert carries it) */
        }
        d = bs_plan(&f, &pl, now, running);         /* the follower's main loop */
        if (d & BS_DO_STOP) {
            running = 0;
            r.stops++;
            if (r.first_stop < 0 && lead_stop >= 0)
                r.first_stop = t - lead_stop;
        }
        for (int nk = 0; nk < 64; nk++) {
            uint32_t kk;
            x = pl.next, sh = pl.shift;
            if (!(kk = bs_tick(&f, &pl, now, 12000u * BS_US, &tk, &from)))
                break;
            r.ticks++;
            if (mute)
                r.mute_ticks++;
            if (kk == 2u) {
                running = 1;
                r.starts++;
                r.last_from = from;
                if (r.first_start < 0 && lead_start >= 0) {
                    r.first_start = t - lead_start;
                    r.start_err = ((double)(int32_t)(tk - (uint32_t)(uint64_t)llround((lead_start + from / L.rate) * sc + offF))) / sc * 1e3;
                }
            }
            if (running && L.run && !sh && t > settle && !blind) {   /* (a tick of the song: where the leader plays it) */
                double err = ((double)(int32_t)(tk - (uint32_t)(uint64_t)llround(tl_time(&L, (double)(int32_t)x + L.top) * sc + offF))) / sc * 1e3;
                if (fabs(err) > r.worst)
                    r.worst = fabs(err);
            }
        }
    }
    return r;
}

static void transport(void)
{
    static const tl_ev start[] = {{5, TL_PLAY, 0}, {10, TL_STOP, 0}};
    static const tl_ev cin[] = {{5, TL_PLAY_CIN, 0}, {10, TL_STOP, 0}};
    static const tl_ev spp[] = {{2, TL_PLAY, 0}, {8, TL_SPP, 96}};
    static const tl_ev tempo[] = {{2, TL_PLAY, 0}, {8, TL_TEMPO, 150}};
    static const tl_ev lost[] = {{2, TL_PLAY, 0}, {6, TL_MUTE, 0}, {16, TL_UNMUTE, 0}};
    static const tl_ev lost2[] = {{2, TL_PLAY, 0}, {6, TL_MUTE, 0}, {8, TL_STOP, 0}, {12, TL_PLAY, 0}, {16, TL_UNMUTE, 0}};
    tl_res r = tl_run(start, 2, 14, 30);
    printf("transport: start %d, %.0f ms after the leader's, its tick %+.2f ms; stop %d, %.0f ms after; worst tick %.2f ms\n",
           r.starts, r.first_start * 1e3, r.start_err, r.stops, r.first_stop * 1e3, r.worst);
    check("transport: PLAY on the leader starts the follower within 0.2 s, where the song is (within 1 ms)",
          r.starts == 1 && r.first_start > 0 && r.first_start < 0.2 && fabs(r.start_err) < 1.0);
    check("transport: STOP on the leader stops the follower within 0.2 s", r.stops == 1 && r.first_stop > 0 && r.first_stop < 0.2);
    check("transport: every tick of the song within 1 ms of the leader's", r.worst < 1.0);
    r = tl_run(cin, 2, 14, 30);
    printf("transport, the start announced: start %d from %u, its tick %+.2f ms from the leader's; worst tick %.2f ms\n",
           r.starts, r.last_from, r.start_err, r.worst);
    check("transport: an announced start (D-1477): the follower starts on the leader's tick, from the top",
          r.starts == 1 && r.last_from == 0u && fabs(r.start_err) < 1.0 && r.worst < 1.0);
    r = tl_run(spp, 2, 14, 30);
    printf("transport, a Song Position: starts %d, the last from %u; worst tick %.2f ms\n", r.starts, r.last_from, r.worst);
    check("transport: a Song Position while running starts the follower again there", r.starts == 2 && r.last_from > 96u && r.worst < 1.0);
    r = tl_run(tempo, 2, 14, 30);
    printf("transport, 120 -> 150 bpm: starts %d, stops %d; worst tick after a second %.2f ms\n", r.starts, r.stops, r.worst);
    check("transport: a tempo change goes on without a new start", r.starts == 1 && r.stops == 0 && r.worst < 1.0);
    r = tl_run(lost, 2, 20, 80);
    printf("transport, the leader silent 10 s (crystals 80 ppm apart): starts %d, stops %d, ticks while silent %d; worst tick %.2f ms\n",
           r.starts, r.stops, r.mute_ticks, r.worst);
    check("transport: LOST free-wheels (ticks go on, nothing stops) and takes the leader back",
          r.starts == 1 && r.stops == 0 && r.mute_ticks > 450 && r.worst < 1.5);
    r = tl_run(lost2, 5, 20, 30);
    printf("transport, the leader stopped and started while silent: starts %d, stops %d; worst tick %.2f ms\n", r.starts, r.stops, r.worst);
    check("transport: back from LOST, the follower takes the leader's new start", r.starts == 2 && r.worst < 1.0);
}

int main(void)
{
    payload();
    leaders();
    transport();
    suite();
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
