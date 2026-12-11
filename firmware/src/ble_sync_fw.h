/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* Bluetooth broadcast sync on the FM-1 (#1836, D-1398, D-1399, D-1476, D-1477, D-1485, D-1862, D-1863; ble_sync.h the
 * logic; docs/ARCHITECTURE.md "Bluetooth broadcast sync"). midi_ble.c includes this three times: part 1 before the stack
 * (the hooks its driver calls), part 2 before FM-1 LINK's state (the types: broadcast sync's state shares FM-1 LINK's
 * scan table, blk), part 3 after it.
 *   LEAD    the ADV_IND carries ble_sync.h's AD structure in the place of the shortened name, advertised every 30 ms (50
 *           ms by DIAG 229, for the rig); the event interrupt after each advert writes the next one's stamp (the engine's
 *           clock, engine.c eng_sync_get) and marks it not exact when it was held behind the audio interrupt or a SCAN_REQ
 *           was answered in that event. START TOGETHER (D-1477) makes PLAY wait 250 ms (eng_start_lead) and the adverts
 *           announce its tick, so every follower starts on it. A Mac that connects stops the advertising: the sync pauses
 *           (PAUSED) until it leaves (owner, #1836).
 *   FOLLOW  the radio scans without SCAN_REQ (no advertising: no Mac finds this FM-1 meanwhile, and a Mac connected
 *           already holds the scan off: BUSY); each ADV_IND with our AD structure goes with its RX interrupt's time to
 *           the main loop, then to the filter; the main loop hands the engine each of the leader's ticks 12 ms before it
 *           is due (eng_clock_follow puts it on its sample), and its Start, Stop and Song Position (bs_plan). While FOLLOW
 *           is on (with BLUETOOTH ON) MIDI clock in and transport in are ignored (clock_in.h, owner: broadcast wins).
 *           CLOCK OUT passes the leader's clock on (ENG_FOL_RELAY) and TRANSPORT OUT its Start and Stop (owner, #1836).
 *           Without an advert for BS_LOST_MS it plays on at the leader's last tempo and phase (LOST), and takes the
 *           leader back when it returns. Two leaders in its group: it follows the lower address (2 LEADERS).
 * FM-1 LINK and SYNC exclude each other (D-1863): one radio link, and broadcast sync's state lives in FM-1 LINK's scan
 * table (blk.sy over blk.found: the pool does not grow). SYNC LEAD or FOLLOW turns FM-1 LINK OFF, FM-1 LINK ON turns SYNC
 * OFF (menu.c). blk.run.sync says which one holds it: 0 FM-1 LINK, else the SYNC mode applied (BSY_LEAD, BSY_FOLLOW).
 * Nothing of it runs before the radio, which starts as ever (D-1383, D-1386: never before USB is up).
 * DIAG (midi_ble.c ble_diag, tools/m1_link.py bsync): 223 the state and the leader's or the follower's counters, 224 the
 * follower's transport, 225 OFF, 226 LEAD, 227 FOLLOW, 228 the next GROUP, 229 the leader's interval 30 / 50 ms, 230
 * START AT ONCE / TOGETHER (225..230: the setting itself, not saved until SAVE or a menu change saves the settings). */
#if BSYNC_PART == 1
static void bsync_adv_event(uint32_t t0);
static void bsync_report(const uint8_t *pdu, uint32_t len, uint32_t ch);
static void bsync_adv_req(void);
#define BLE_ADV_EVENT_HOOK(t) bsync_adv_event(t)
#define BLE_SCAN_REPORT_HOOK(pdu, len, ch) bsync_report(pdu, len, (uint32_t)(ch))
#define BLE_ADV_REQ_HOOK() bsync_adv_req()
#elif BSYNC_PART == 2
#include "ble_sync.h"
enum { BSY_OFF, BSY_LEAD, BSY_FOLLOW };
#define BSY_RING 2u                             /* (an advert a scan window: the main loop takes them long before a third) */
#define BSY_AHEAD (12000u * FM1_TICKS_PER_US)   /* a tick goes to the engine this long before it is due */
#define BSY_PAGE 223u
#define BSY_IV2_US 50000u                       /* the leader's other interval (DIAG 229, the rig's choice, #1836) */
#define BSY_LEAD_MS 250u                        /* START TOGETHER: PLAY waits at least this long (D-1477) */
struct bsy_q {
    uint32_t t;
    uint16_t held;
    uint8_t ch, rnd, addr[6], ad[BS_AD_LEN];
};
struct bsy {
    union {
        struct {                                /* FOLLOW */
            struct bs_fol f;
            struct bs_play pl;
            struct bsy_q q[BSY_RING];
            uint32_t two_ms;                    /* fm1_ms | 1 when a second leader was last heard in the group */
            uint16_t starts, stops, jumps, locks;
        } fo;
        struct {                                /* LEAD */
            struct bs_lead ld;
            uint32_t run, top, bpm;             /* the clock's last state (the generation counts its changes) */
            uint32_t ev, held, req, noeng, pend;
        } le;
    } u;
    const char *shown;                          /* the SYNC row's text last drawn */
    char txt[10];                               /* (its WITH A1B2, LOST A1B2) */
    volatile uint8_t qw, qr, req;               /* req: a SCAN_REQ answered in this advertising event */
    uint8_t group, tog, iv2, gen, qfull, busy;
};
#else
static void leds_play(void);                    /* main.c */
static void clk_out_play(uint32_t b, uint32_t spp);   /* clock_out.h */
_Static_assert(sizeof(struct bsy) <= sizeof(struct ble_scan_tab), "broadcast sync's state fits FM-1 LINK's table (D-1863)");
#define bsy (blk.sy)

/* SYNC as set (BSY_*) */
static uint32_t bsync_want(void)
{
    uint32_t m = link_sync & 3u;
    return m == LSYNC_FOLLOW ? BSY_FOLLOW : m ? BSY_LEAD : BSY_OFF;
}

/* clock_in.h: broadcast wins over MIDI clock in and transport in while FOLLOW is on with BLUETOOTH ON (owner, #1836);
 * bsync_locked: its clock drives the engine (MIDI clock in must not let go of it) */
static int bsync_owns(void) { return bsync_want() == BSY_FOLLOW && cfg.bluetooth; }
static int bsync_locked(void) { return blk.run.sync == BSY_FOLLOW && bsy.u.fo.pl.locked; }

/* lk_poll: the samples PLAY waits under START TOGETHER while this FM-1 leads and no Mac holds the link (D-1477) */
static uint32_t bsync_lead(void)
{
    return blk.run.sync == BSY_LEAD && bsy.tog && !bsy.busy ? BSY_LEAD_MS * ENG_SR / 1000u : 0u;
}

/* how long the audio interrupt that held an interrupt entered at t0 ran (us), 0 when it did not hold it; *mid the
 * time to take: the entry, or held, the middle of that audio interrupt (the radio event fell somewhere in it) */
static uint32_t bsy_held(uint32_t t0, uint32_t *mid)
{
    uint32_t ack = bt_m[BT_M_ACK1], in = bt_m[BT_M_IN];
    *mid = t0;
    if (t0 - ack >= BS_CLEAN_US * FM1_TICKS_PER_US || t0 - in > 4000u * FM1_TICKS_PER_US)
        return 0;
    *mid = in + (t0 - in) / 2u;
    return (t0 - in) / FM1_TICKS_PER_US;
}

/* the RX interrupt, advertising: a scanner's SCAN_REQ was answered in this event, which ran longer (ble_hw_wl82.c) */
static void bsync_adv_req(void)
{
    if (blk.run.sync == BSY_LEAD)
        bsy.req = 1;
}

/* the event interrupt after an advertising event (the driver's BLE_ADV_EVENT_HOOK): the next advert's stamp */
static void bsync_adv_event(uint32_t t0)
{
    eng_sync_t s;
    uint8_t ad[BS_AD_LEN];
    uint32_t mid, held, tau, pos, until = 0, req = bsy.req;
    if (blk.run.sync != BSY_LEAD)
        return;
    bsy.req = 0;
    held = bsy_held(t0, &mid);
    if (!eng_sync_get(&s) || !s.per) {
        bsy.u.le.noeng++;
        return;
    }
    if (s.run != bsy.u.le.run || (s.run && s.top != bsy.u.le.top) || s.bpm != bsy.u.le.bpm) {
        bsy.gen = (uint8_t)((bsy.gen + 1u) & 15u);   /* a Start, Stop, Song Position or tempo change */
        bsy.u.le.run = s.run;
        bsy.u.le.top = s.top;
        bsy.u.le.bpm = s.bpm;
    }
    tau = mid - BS_LAG_EVT * FM1_TICKS_PER_US;  /* (when that advert went out) */
    pos = ((s.base - (s.run ? s.top : 0u)) << 8) + (uint32_t)(int32_t)(((int64_t)(int32_t)(tau - s.t0) << 8) / (int64_t)s.per);
    if (s.pend && !s.run) {                     /* (START TOGETHER: PLAY's tick, from the stamp's whole tick) */
        until = s.at - (pos >> 8);
        if (until - 1u > 126u)
            until = 0;
        bsy.u.le.pend += until != 0u;
    }
    bs_lead_event(&bsy.u.le.ld, pos, !held && !req, bsy.group, (uint8_t)s.run, bsy.gen, (uint8_t)(until != 0u),
                  (uint8_t)until, ad);
    ble_ll_adv_tail(ad, BS_AD_LEN);
    bsy.u.le.ev++;
    bsy.u.le.held += held != 0;
    bsy.u.le.req += req;
}

/* an ADV_IND heard while scanning (the RX interrupt, the driver's BLE_SCAN_REPORT_HOOK): ours to the ring */
static void bsync_report(const uint8_t *pdu, uint32_t len, uint32_t ch)
{
    struct bs_pay p;
    struct bsy_q *q;
    uint32_t mid, held;
    if (blk.run.sync != BSY_FOLLOW || hwd.rx_from_evt || len < 8u + BS_AD_LEN || !bs_find(pdu + 8, len - 8u, &p))
        return;
    if ((uint8_t)(bsy.qw - bsy.qr) >= BSY_RING) {
        if (bsy.qfull < 255u)
            bsy.qfull++;
        return;
    }
    held = bsy_held(hwd.isr_t0, &mid);
    q = &bsy.u.fo.q[bsy.qw % BSY_RING];
    q->t = mid;
    q->held = (uint16_t)(held < 65535u ? held : 65535u);
    bs_pack(q->ad, &p);
    q->ch = (uint8_t)ch;
    q->rnd = (uint8_t)(pdu[0] >> 6 & 1u);
    memcpy(q->addr, pdu + 2, 6);
    BLE_BARRIER();
    bsy.qw++;
}

/* the follower lets go of the engine's clock (eng_clock_follow's relay off too) */
static void bsy_unlock(void)
{
    uint32_t ie;
    if (!bsync_locked())
        return;
    ie = irq_save();
    eng_clock_follow(0u, 0u, 0u, 0u);
    irq_restore(ie);
    eng_clock_external(0);
}

/* broadcast sync gives the radio and the table back to FM-1 LINK (main loop; ll: the link layer is ours to call, the
 * BLE interrupts held, else the radio is gone) */
static void bsy_down(int ll)
{
    if (!blk.run.sync)
        return;
    bsy_unlock();
    if (ll && blk.run.sync == BSY_LEAD) {
        ble_ll_adv_interval(0);
        ble_adv_data(0, 0);                     /* (the shortened name back) */
    }
    if (ll && blk.run.sync == BSY_FOLLOW) {
        ble_ll_scan(0);                         /* (advertising again) */
        ble_ll_scan_passive(0);
    }
    blk.run.sync = BSY_OFF;
    ble_scan_clear(&blk.found);
}

/* LEAD's advertising from now (the BLE interrupts held): its interval, and an advert the next event's stamp follows (its
 * own stamp not exact: a follower pairs nothing with it) */
static void bsy_lead_data(void)
{
    uint8_t ad[BS_AD_LEN];
    struct bs_pay p;
    memset(&p, 0, sizeof p);
    p.seq = bsy.u.le.ld.seq;
    p.group = bsy.group;
    p.run = (uint8_t)bsy.u.le.run;
    p.gen = bsy.gen;
    p.ver = BS_VER;
    bs_pack(ad, &p);
    ble_ll_adv_interval((uint16_t)((bsy.iv2 ? BSY_IV2_US : BS_IV_US) / 625u));
    ble_adv_data(ad, BS_AD_LEN);
}

/* the radio as SYNC wants it (main loop, the radio on; the BLE interrupts held around the stack's calls) */
static void bsy_apply(void)
{
    uint32_t want = bsync_want(), grp = link_sync >> 2 & 7u, tog = (link_sync & 3u) == LSYNC_LEAD_TOGETHER;
    uint8_t iv2 = 0;
    if (blk.run.sync == want && (!want || (bsy.group == grp && bsy.tog == tog)))
        return;
    if (blk.run.sync)
        iv2 = bsy.iv2;                          /* (DIAG 229's choice, kept while SYNC is on) */
    fm1_ble_irqs_hold(1);
    bsy_down(1);
    if (want && blk.run.st != BLK_OFF)          /* (FM-1 LINK lets go first, with its table: blk_step's OFF) */
        blk_to(&blk.run, &blk.found, BLK_OFF, fm1_ms);
    if (want) {
        memset(&bsy, 0, sizeof bsy);
        bsy.group = (uint8_t)grp;
        bsy.tog = (uint8_t)tog;
        bsy.iv2 = iv2;
        blk.run.sync = (uint8_t)want;
    }
    if (want == BSY_LEAD) {
        bsy_lead_data();
    } else if (want == BSY_FOLLOW) {
        bsy.u.fo.f.group = (uint8_t)grp;
        ble_ll_scan_passive(1);
    }
    fm1_ble_irqs_hold(0);
}

/* the follower's main loop pass: the adverts to the filter, then the engine's ticks and transport */
static void bsy_follow(void)
{
    struct bs_fol *f = &bsy.u.fo.f;
    struct bs_play *pl = &bsy.u.fo.pl;
    uint32_t now, d, k, s, t = 0, tt = 0, n = 0, from = 0;
    int scan = ble_ll_scanning();
    bsy.busy = (uint8_t)ble_connected();
    if (!scan && !bsy.busy) {                   /* (a Mac's link holds the scan off until it ends: BUSY) */
        fm1_ble_irqs_hold(1);
        ble_ll_scan(1);
        fm1_ble_irqs_hold(0);
    }
    while (bsy.qr != bsy.qw) {
        const struct bsy_q *q = &bsy.u.fo.q[bsy.qr % BSY_RING];
        struct bs_pay p;
        if (bs_find(q->ad, BS_AD_LEN, &p) && (bs_rx(f, q->addr, q->rnd, q->t, q->ch, q->held, &p) & BS_RX_TWO))
            bsy.u.fo.two_ms = fm1_ms | 1u;
        BLE_BARRIER();
        bsy.qr++;
    }
    now = fm1_ticks();
    d = bs_plan(f, pl, now, eng_transport_running());
    if (d & BS_DO_LOCK) {
        uint32_t ie = irq_save();
        eng_clock_follow(0u, 0u, 0u, 0u);
        irq_restore(ie);
        eng_clock_external(1);
        bsy.u.fo.locks++;
    }
    if (d & BS_DO_JUMP)
        bsy.u.fo.jumps++;
    if (d & BS_DO_STOP) {
        eng_transport(0);
        clk_out_play(0xFCu, 0u);                /* (TRANSPORT OUT passes it on) */
        bsy.u.fo.stops++;
        leds_play();
        ui_dirty = ui_dirty ? ui_dirty : 1;
    }
    for (k = 0; k < 8u && (s = bs_tick(f, pl, now, BSY_AHEAD, &t, &from)); k++) {
        if (s == 2u) {                          /* (the transport starts on this tick, `from` ticks into the song) */
            eng_transport_at(from, 1);
            clk_out_play(from ? 0xFBu : 0xFAu, from / 6u);
            bsy.u.fo.starts++;
            leds_play();
            ui_dirty = ui_dirty ? ui_dirty : 1;
        }
        n = eng_clock_tick();
        tt = t;
    }
    if (k) {
        uint32_t ie = irq_save(), per = f->p >> 8;
        eng_clock_follow(n, tt, per, (1u + 60000u * FM1_TICKS_PER_US / (per | 1u)) | (cfg.clock_out ? ENG_FOL_RELAY : 0u));
        irq_restore(ie);
    }
}

static const char *bsync_row_text(void);
/* main loop, the radio on (midi_ble.c ble_poll): 1 when broadcast sync has the radio (FM-1 LINK waits) */
static int bsync_poll(void)
{
    const char *t;
    if (!blk.run.sync && !bsync_want())
        return 0;
    bsy_apply();
    if (!blk.run.sync)
        return 0;
    if (blk.run.sync == BSY_FOLLOW)
        bsy_follow();
    else
        bsy.busy = (uint8_t)ble_connected();    /* (a Mac's link: advertising stops, the sync pauses) */
    t = bsync_row_text();
    if (t != bsy.shown) {                       /* (LINK > BT SYNC on screen: its SYNC row shows the new state) */
        bsy.shown = t;
        if (page == PAGE_MENU && menu_pg == MP_BSYNC)
            ui_dirty = ui_dirty ? ui_dirty : 1;
    }
    return 1;
}

/* the SYNC row's value (menu.c), at most 10 characters: OFF; NEEDS BT (BLUETOOTH is OFF); WAITING (the radio is not on:
 * the BLUETOOTH row says why); LEAD: LEADING, PAUSED (a Mac is connected); FOLLOW: BUSY (a Mac is connected),
 * LISTENING (no leader heard), WITH A1B2 (the leader's name ends so), LOST A1B2 (silent BS_LOST_MS: playing on),
 * 2 LEADERS (another leader in the group lately) */
static const char *bsync_row_text(void)
{
    const struct bs_fol *f = &bsy.u.fo.f;
    static const char HEX[] = "0123456789ABCDEF";
    uint32_t want = bsync_want();
    if (!want)
        return "OFF";
    if (!cfg.bluetooth)
        return "NEEDS BT";
    if (!ble_up || !ble_on || blk.run.sync != want)
        return "WAITING";
    if (want == BSY_LEAD)
        return bsy.busy ? "PAUSED" : "LEADING";
    if (bsy.busy)
        return "BUSY";
    if (!f->leader)
        return "LISTENING";
    if (bsy.u.fo.two_ms && fm1_ms - bsy.u.fo.two_ms < BS_LOST_MS)
        return "2 LEADERS";
    memcpy(bsy.txt, fm1_ticks() - f->heard > BS_LOST_MS * 1000u * FM1_TICKS_PER_US ? "LOST " : "WITH ", 5);
    bsy.txt[5] = HEX[f->addr[1] >> 4];          /* (the address's two lowest octets: the leader's name, D-1384) */
    bsy.txt[6] = HEX[f->addr[1] & 15u];
    bsy.txt[7] = HEX[f->addr[0] >> 4];
    bsy.txt[8] = HEX[f->addr[0] & 15u];
    bsy.txt[9] = 0;
    return bsy.txt;
}

/* DIAG 223..230 (midi_ble.c ble_diag): see the file's head. 223: v0 the mode applied | SYNC set << 4 | GROUP << 8 |
 * START TOGETHER << 11 | the 50 ms interval << 12 | a Mac connected << 13 | (FOLLOW) locked << 16, the leader heard << 17,
 * lost << 18, 2 leaders << 19, the leader runs << 20, a start announced << 21, the transport runs << 22 | the generation
 * << 24 (LEAD: its own; FOLLOW: the leader's) | the ring full count (FOLLOW) << 28 (4 bits); LEAD: v1 adverts stamped,
 * v2 held stamps, v3 SCAN_REQ events, v4 stamps without the engine, v5 the bpm, v6 adverts announcing a start, v7 the
 * sequence number; FOLLOW: v1 adverts heard, v2 points used, v3 weak points | unpaired << 16, v4 outliers | restarts <<
 * 16, v5 tempo changes taken | adverts of another leader << 16, v6 the period (TIMER4 counts a tick), v7 the line's
 * variance (us^2, at most 65535). 224 (FOLLOW): v0 starts | stops << 16, v1 jumps | locks << 16, v2 the next tick, v3 a
 * start's tick, v4 its song position, v5 the start's scale shift, v6 ms since the leader's last advert, v7 the
 * leader's address's four lowest octets */
static uint32_t bsync_diag(uint32_t page, uint8_t *out)
{
    const struct bs_fol *f = &bsy.u.fo.f;
    const struct bs_play *pl = &bsy.u.fo.pl;
    uint32_t v[8], i, lead = blk.run.sync == BSY_LEAD, fol = blk.run.sync == BSY_FOLLOW;
    if (page >= BSY_PAGE + 2u && page <= BSY_PAGE + 4u) {
        uint32_t m = page - BSY_PAGE - 2u;      /* (OFF, LEAD, FOLLOW) */
        link_sync = (uint8_t)((link_sync & ~3u) | (m == 2u ? LSYNC_FOLLOW : m));
        if (m)
            link_on = 0;
    } else if (page == BSY_PAGE + 5u) {
        link_sync = (uint8_t)((link_sync & ~0x1Cu) | ((link_sync >> 2) + 1u & 7u) << 2);
    } else if (page == BSY_PAGE + 6u && lead) {
        bsy.iv2 ^= 1u;                          /* (advertising starts again at the other interval) */
        fm1_ble_irqs_hold(1);
        bsy_lead_data();
        fm1_ble_irqs_hold(0);
    } else if (page == BSY_PAGE + 7u && (link_sync & 1u)) {
        link_sync ^= 2u;                        /* (LEAD <-> LEAD with START TOGETHER) */
    }
    memset(v, 0, sizeof v);
    v[0] = blk.run.sync | bsync_want() << 4 | (link_sync >> 2 & 7u) << 8 | (uint32_t)((link_sync & 3u) == LSYNC_LEAD_TOGETHER) << 11;
    if (lead) {
        v[0] |= (uint32_t)bsy.iv2 << 12 | (uint32_t)bsy.busy << 13 | (uint32_t)bsy.gen << 24;
        v[1] = bsy.u.le.ev;
        v[2] = bsy.u.le.held;
        v[3] = bsy.u.le.req;
        v[4] = bsy.u.le.noeng;
        v[5] = bsy.u.le.bpm;
        v[6] = bsy.u.le.pend;
        v[7] = bsy.u.le.ld.seq;
    } else if (fol && page == BSY_PAGE + 1u) {
        v[0] = bsy.u.fo.starts | (uint32_t)bsy.u.fo.stops << 16;
        v[1] = bsy.u.fo.jumps | (uint32_t)bsy.u.fo.locks << 16;
        v[2] = pl->next;
        v[3] = pl->at;
        v[4] = pl->from;
        v[5] = pl->shift;
        v[6] = f->leader ? (fm1_ticks() - f->heard) / (1000u * FM1_TICKS_PER_US) : 0xFFFFFFFFu;
        v[7] = (uint32_t)f->addr[0] | (uint32_t)f->addr[1] << 8 | (uint32_t)f->addr[2] << 16 | (uint32_t)f->addr[3] << 24;
    } else if (fol) {
        float var = f->c00 + f->ex;
        v[0] |= (uint32_t)bsy.busy << 13 | (uint32_t)pl->locked << 16 | (uint32_t)f->leader << 17 |
                (uint32_t)(f->leader && fm1_ticks() - f->heard > BS_LOST_MS * 1000u * FM1_TICKS_PER_US) << 18 |
                (uint32_t)(bsy.u.fo.two_ms && fm1_ms - bsy.u.fo.two_ms < BS_LOST_MS) << 19 | (uint32_t)f->run << 20 |
                (uint32_t)f->pend << 21 | (uint32_t)eng_transport_running() << 22 | (uint32_t)f->gen << 24 |
                (uint32_t)(bsy.qfull < 15u ? bsy.qfull : 15u) << 28;
        v[1] = f->points;
        v[2] = f->used;
        v[3] = (f->weak & 0xFFFFu) | f->unpaired << 16;
        v[4] = (f->outliers & 0xFFFFu) | f->restarts << 16;
        v[5] = (f->tempo & 0xFFFFu) | f->others << 16;
        v[6] = f->p >> 8;
        v[7] = (uint32_t)(var < 65535.0f ? var : 65535.0f);
    }
    for (i = 0; i < 32u; i++)
        out[i] = (uint8_t)(v[i / 4u] >> (8u * (i % 4u)));
    return 32u;
}
#endif
