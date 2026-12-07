/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Bluetooth MIDI's host-testable parts (#1767): the link layer (firmware/src/ble/ble_ll.c, through the stack as the
 * firmware builds it, over a stand-in radio driver) drops a link whose central went quiet and advertises again, from
 * the events' path and from the main loop's check when the events stopped, and counts the central's control messages
 * with their instants (DIAG 215); BLE-MIDI timestamps out of the encoder decode to the times they were queued at, across
 * the high part's step inside a packet; incoming clock and Start / Continue / Stop held by their timestamps keep the
 * central's spacing, everything else passes at once (firmware/src/midi_ble_space.h, D-1391).
 *   tools/ble_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLE_DEVICE_NAME "Matryoshka"   /* (midi_ble.c's configuration) */
#define BLE_DIAG 0
#define BLE_CENTRAL 0
#define BLE_LL_MAX_OCTETS 27u
#define BLE_LL_TX_RING 256u
#define BLE_ATT_MTU_MAX 122u
#define BLE_MIDI_INITIAL_READ 0
#define FELUCCA_BLE_HW 1                /* the radio driver: the stand-in below */
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "../src/ble/ble_stack.c"
#include "../src/midi_ble_space.h"
#define ble_ll_close_by_is(b) (ble_ll_ctl.close_by == (b))

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

/* ---- the stand-in driver */
static uint32_t now_us;
static int adv_starts, conn_starts, conn_stops;
static void ble_hw_adv_start(const struct ble_hw_adv *a) { (void)a; adv_starts++; }
static void ble_hw_adv_stop(void) {}
static void ble_hw_conn_start(const struct ble_hw_conn *c) { (void)c; conn_starts++; }
static void ble_hw_conn_stop(void) { conn_stops++; }
static void ble_hw_conn_update(const struct ble_hw_conn_upd *u) { (void)u; }
static void ble_hw_chmap_update(const uint8_t chm[5], uint16_t instant) { (void)chm, (void)instant; }
static void ble_hw_set_lengths(uint8_t max_tx, uint8_t max_rx) { (void)max_tx, (void)max_rx; }
static void ble_hw_tx_kick(void) {}
static uint8_t ble_hw_addr(uint8_t addr[6]) { (void)addr; return 1; }
static uint32_t ble_hw_time_us(void) { return now_us; }
static void ble_hw_rand(uint8_t *out, uint8_t n) { memset(out, 0x5A, n); }

/* ---- the app's side (midi_ble.c's callbacks) */
static int state_calls;
static void ble_app_state(void) { state_calls++; }
static int ble_app_midi_peek(uint32_t *pkt, uint32_t *t_ms) { (void)pkt, (void)t_ms; return 0; }
static void ble_app_midi_pop(void) {}
#define RXN 256
static uint32_t rx_pkt[RXN];
static uint16_t rx_ts[RXN];
static int rx_n;
static void ble_app_midi_in(uint32_t pkt, uint16_t ts, uint16_t last_ts)
{
    (void)last_ts;
    if (rx_n < RXN) {
        rx_pkt[rx_n] = pkt;
        rx_ts[rx_n++] = ts;
    }
}

/* ---- the link */
static const uint8_t ADDR[6] = {1, 2, 3, 4, 5, 0xC6};
#define IV 12u                          /* connInterval x 1.25 ms: 15 ms */
#define TO 200u                         /* supervision timeout x 10 ms: 2 s */
#define WS 2u
static uint16_t evt;

static int connect(void)
{
    uint8_t pdu[36] = {0}, *p = pdu + 2;
    pdu[0] = 0x05u | 0x80u;             /* CONNECT_IND, RxAdd random (ours) */
    pdu[1] = 34u;
    memcpy(p + 6, ADDR, 6);
    p[12] = 0x71, p[13] = 0x76, p[14] = 0x5B, p[15] = 0xAF;   /* access address */
    p[16] = 0x55, p[17] = 0x55, p[18] = 0x55;
    p[19] = WS;
    p[22] = IV;
    p[26] = TO;
    memset(p + 28, 0xFF, 4);
    p[32] = 0x1F;
    p[33] = 7u;                         /* hop 7, sca 0 */
    evt = 0;
    return ble_ll_hw_connect_ind(pdu, sizeof pdu);
}

static void event(int rx)               /* one connection event: the clock moves an interval */
{
    now_us += IV * 1250u;
    ble_ll_hw_event_end(evt++, (uint8_t)rx);
}

static void ctrl(const uint8_t *p, uint8_t n)  /* a control PDU from the central */
{
    uint8_t pdu[40];
    pdu[0] = 3u;
    pdu[1] = n;
    memcpy(pdu + 2, p, n);
    ble_ll_hw_rx(pdu, (uint8_t)(n + 2u));
}

static void fresh(void)
{
    now_us = 1000000u;
    ble_init(ADDR, 1);
    ble_enable(1);
    adv_starts = conn_starts = conn_stops = 0;
    if (!connect())
        printf("FAIL the CONNECT_IND was refused\n"), exit(1);
}

static void test_link(void)
{
    uint32_t t_rx, i;
    uint8_t closes;

    /* the central goes quiet, the engine's events go on (the spike's dropped link: EVTCOUNT moved on) */
    fresh();
    for (i = 0; i < 20u; i++)
        event(1);
    t_rx = now_us;
    closes = ble_ll_ctl.closes;
    while (ble_connected() && now_us - t_rx < 3000000u)
        event(0);
    check("events without a reception: the link closes", !ble_connected());
    check("... by the supervision timeout, its reason 0x08",
          ble_ll_ctl.close_by == BDC_SUPERVISION && ble_ll_ctl.close_reason == BLE_ERR_CONN_TIMEOUT &&
              (uint8_t)(ble_ll_ctl.closes - closes) == 1u);
    check("... at the first event past 2 s", now_us - t_rx > TO * 10000u && now_us - t_rx <= TO * 10000u + IV * 1250u);
    check("... and advertises again", adv_starts == 1 && conn_stops == 1);
    check("... DIAG 215's time since the last good packet", ble_ll_ctl.close_since_rx_us == now_us - t_rx);

    /* a reception now and then keeps it */
    fresh();
    for (i = 0; i < 400u; i++)
        event(i % 100u == 0);
    check("a reception every 1.5 s keeps the link", ble_connected());

    /* the events stop altogether: only the main loop's check sees it */
    fresh();
    for (i = 0; i < 5u; i++)
        event(1);
    t_rx = now_us;
    now_us = t_rx + TO * 10000u + 2u * IV * 1250u;
    ble_ll_supervise();
    check("no events: still connected at the timeout plus two intervals", ble_connected() && adv_starts == 0);
    now_us++;
    ble_ll_supervise();
    check("no events: the main loop closes it just after", !ble_connected() && ble_ll_close_by_is(BDC_SUPERVISION));
    check("... and advertises again", adv_starts == 1 && conn_stops == 1);
    ble_ll_supervise();
    check("... once", adv_starts == 1 && conn_stops == 1);

    /* a connection never established: six intervals after the transmit window */
    fresh();
    while (ble_connected() && now_us - 1000000u < 1000000u)
        event(0);
    check("never established: closed by the establishment rule, reason 0x3E",
          ble_ll_close_by_is(BDC_ESTABLISH) && ble_ll_ctl.close_reason == BLE_ERR_CONN_FAILED &&
              now_us - 1000000u > (1u + WS + 6u * IV) * 1250u && now_us - 1000000u <= (1u + WS + 7u * IV) * 1250u);
    fresh();
    now_us += (1u + WS + 6u * IV) * 1250u + 2u * IV * 1250u + 1u;
    ble_ll_supervise();
    check("never established, no events: the main loop closes it", ble_ll_close_by_is(BDC_ESTABLISH) && adv_starts == 1);

    /* control messages and their instants (DIAG 215) */
    fresh();
    for (i = 0; i < 10u; i++)
        event(1);
    {
        uint32_t n0 = ble_ll_ctl.ctl_n, u0 = ble_ll_ctl.upd_n, c0 = ble_ll_ctl.chm_n;
        uint8_t upd[12] = {0x00, 1, 0, 0, 24, 0, 0, 0, 100, 0, 0, 0};   /* interval 30 ms, timeout 1 s */
        uint8_t chm[8] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0, 0};
        upd[10] = (uint8_t)(evt + 6u);  /* the instant: six events after the next */
        ctrl(upd, 12);
        check("LL_CONNECTION_UPDATE_IND counted, its lead 6",
              ble_ll_ctl.ctl_n == n0 + 1u && ble_ll_ctl.upd_n == u0 + 1u && ble_ll_ctl.upd_lead == 6u &&
                  ble_ll_ctl.last_op == 0x00u && ble_ll_ctl.lead_min == 7u);
        chm[6] = (uint8_t)(evt + 2u);
        ctrl(chm, 8);
        check("LL_CHANNEL_MAP_IND counted, its lead 2, the least lead 2",
              ble_ll_ctl.chm_n == c0 + 1u && ble_ll_ctl.chm_lead == 2u && ble_ll_ctl.lead_min == 3u &&
                  ble_ll_ctl.last_op == 0x01u && ble_connected());
        for (i = 0; i < 8u; i++)
            event(1);
        check("after the instant: the new interval and timeout", ble_ll_interval() == 24u && ble_ll_timeout() == 100u);
        t_rx = now_us;
        while (ble_connected() && now_us - t_rx < 3000000u)
            event(0);
        check("the new timeout holds: closed after 1 s", now_us - t_rx > 1000000u && now_us - t_rx <= 1030000u);
    }
    fresh();
    for (i = 0; i < 10u; i++)
        event(1);
    {
        uint8_t upd[12] = {0x00, 1, 0, 0, 24, 0, 0, 0, 100, 0, 0, 0};
        uint16_t lm = ble_ll_ctl.lead_min;
        upd[10] = (uint8_t)(evt - 2u);  /* already passed */
        ctrl(upd, 12);
        check("an instant already passed: its lead 65534, the link closes (0x28), the least lead kept",
              ble_ll_ctl.upd_lead == 0xFFFEu && !ble_connected() && ble_ll_ctl.close_reason == BLE_ERR_INSTANT_PASSED &&
                  ble_ll_ctl.lead_min == lm && adv_starts == 1);
    }
}

/* ---- BLE-MIDI timestamps */
static void sink(void *ctx, uint32_t pkt, uint16_t ts)
{
    (void)ctx;
    ble_app_midi_in(pkt, ts, 0);
}

static void test_timestamps(void)
{
    struct ble_midi_enc e;
    struct ble_midi_dec d;
    uint8_t buf[64];
    uint32_t t[200], k, sent = 0, ok = 1, packets = 0, crossed = 0;
    /* the low part goes 0x7E -> 0x02: the second message is one high step later */
    static const uint8_t wrap[] = {0x80 | 0x05, 0x80 | 0x7E, 0xF8, 0x80 | 0x02, 0xF8, 0x80 | 0x03, 0x90, 60, 100, 0x80 | 0x04, 61, 0};
    ble_midi_dec_reset(&d);
    rx_n = 0;
    ble_midi_dec(&d, wrap, sizeof wrap, sink, 0);
    check("decoder: the high part steps when the low part wraps inside a packet",
          rx_n == 4 && rx_ts[0] == (5u << 7 | 0x7Eu) && rx_ts[1] == (6u << 7 | 2u) && rx_ts[2] == (6u << 7 | 3u) &&
              rx_pkt[2] == 0x643C9009u && rx_ts[3] == (6u << 7 | 4u) && rx_pkt[3] == 0x003D9009u);

    /* the FM-1's CLOCK OUT at 137 BPM (one every 18.25 ms), sent at connection events every 45 ms from 8150 ms (the
     * 13-bit wrap too): each message decodes to the millisecond it was queued at */
    for (k = 0; k < 200u; k++)
        t[k] = 8150u + (uint32_t)(k * 18.25);
    ble_midi_enc_reset(&e);
    ble_midi_dec_reset(&d);
    rx_n = 0;
    for (k = 1; sent < 200u; k++) {
        uint32_t at = 8150u + 45u * k, before = sent;
        while (sent < 200u && t[sent] <= at) {
            ble_midi_enc_begin(&e, buf, 20);
            while (sent < 200u && t[sent] <= at && ble_midi_enc_add(&e, 0xF80Fu, t[sent]) == 1)
                sent++;
            ble_midi_dec(&d, buf, ble_midi_enc_len(&e), sink, 0);
            packets++;
        }
        crossed += before < sent && t[before] >> 7 != t[sent - 1u] >> 7;
    }
    for (k = 0; k < 200u; k++)
        ok &= (int)k < rx_n && rx_pkt[k] == 0xF80Fu && rx_ts[k] == (t[k] & 0x1FFFu);
    check("encoder: every clock's timestamp decodes to its queue time, high steps inside packets included", ok && crossed > 10u);
    printf("     (%u packets, %u crossing a high step)\n", packets, crossed);
}

/* clock at 120 BPM out of 15 ms connection events (#1767's rig session). From 13 s on, either the radio delivers
 * nothing for `gap` ms and then everything at once, or the central's sender stalls for `stall` ms and stamps the clocks
 * it owed together. Each clock's due time (arrival plus hold; midi_ble.c plays them in order, so one due before the
 * clock ahead of it plays with it) against the one before: `off` how many clocks after the burst's first are more than
 * 2 ms off their stamps' spacing, `same` how many play in the millisecond of the one before (or earlier), `hold` the
 * most. */
struct burst { uint32_t off, same, hold; };
static struct burst burst_run(uint32_t gap, uint32_t stall)
{
    struct bsp s;
    struct burst r = {0, 0, 0};
    uint32_t k, prev_due = 0, prev_t = 0, first = 1;
    memset(&s, 0, sizeof s);
    for (k = 0; k < 400u; k++) {
        uint32_t tc = (uint32_t)(10000.0 + k * (60000.0 / 120.0 / 24.0)), t = tc, at, h, due;
        if (stall && tc >= 13000u && tc < 13000u + stall)
            t = 13000u + stall;
        at = (t / 15u + 1u) * 15u + 1u;
        if (gap && tc >= 13000u && tc < 13000u + gap)
            at = 13000u + gap + 1u;
        h = bsp_delay(&s, (uint16_t)((t + 5000u) & 0x1FFFu), at);
        due = at + h;
        r.hold = h > r.hold ? h : r.hold;
        if (k > 50u) {
            int32_t e = (int32_t)(due - prev_due) - (int32_t)(t - prev_t);
            r.same += (int32_t)(due - prev_due) <= 0;
            r.off += tc >= 13000u && !first && (e > 2 || e < -2);   /* (the burst's first: as soon as it came) */
            if (tc >= 13000u)
                first = 0;
        }
        if ((int32_t)(due - prev_due) < 0)
            due = prev_due;
        prev_due = due;
        prev_t = t;
    }
    return r;
}

static void test_bursts(void)
{
    /* the rig's (#1767): a 116.6 ms gap then three clocks at once, a 43 ms gap then two. Within the window a late burst
     * keeps its stamps' spacing. A 117 ms gap needs up to 116 ms of hold at 120 BPM: the clock past the window restarts
     * the base, and it and the clocks that come while the burst still plays go 1 ms apart behind it (5 here, and the one
     * after them a few ms short), never together; D-1391 keeps the window at 100 ms */
    struct burst a = burst_run(117u, 0), b = burst_run(43u, 0), c = burst_run(0, 117u), d = burst_run(0, 43u),
                 e = burst_run(250u, 0);
    check("a late burst after a 117 ms radio gap: none together, at most 6 clocks off their stamps' spacing",
          a.off <= 6u && !a.same && a.hold <= BSP_MAX_MS);
    check("... after a 43 ms gap: all at their stamps' spacing (2 ms), none together", !b.off && !b.same);
    check("clocks stamped together (the sender stalled 117 ms, 43 ms) never share a millisecond", !c.same && !d.same);
    check("a gap longer than the window (250 ms): none together, held at most BSP_MAX_MS",
          !e.same && e.hold <= BSP_MAX_MS);
    printf("     (off their spacing, held: 117 ms gap %u, %u ms; 43 ms %u, %u; 250 ms %u, %u)\n", a.off, a.hold, b.off,
           b.hold, e.off, e.hold);
}

/* ---- the spacing (midi_ble_space.h) */
static void test_spacing(void)
{
    struct bsp s;
    uint32_t k, n = 0, ok = 1, worst = 0, maxd = 0, prev_out = 0, prev_ts = 0;
    double period = 60000.0 / 120.0 / 24.0;   /* 120 BPM: 20.83 ms */
    uint32_t off = 5000u;                     /* the central's clock = ours + 5000 ms */
    memset(&s, 0, sizeof s);
    /* only clock and transport are held (D-1391): a packet of notes, a controller, Song Position and clock, decoded */
    {
        static const uint8_t p[] = {0x80, 0x81, 0x90, 60, 100, 0x82, 0xF8, 0x83, 0xB0, 7, 99, 0x84, 0xF2, 0, 1,
                                    0x85, 0xFA, 0x86, 0xFB, 0x87, 0xFC, 0x88, 0x80, 60, 0};
        struct ble_midi_dec d;
        int held = 0, passed = 0, i;
        ble_midi_dec_reset(&d);
        rx_n = 0;
        ble_midi_dec(&d, p, sizeof p, sink, 0);
        for (i = 0; i < rx_n; i++)
            bsp_held(rx_pkt[i]) ? held++ : passed++;
        check("held: clock, Start, Continue, Stop; at once: notes, controllers, Song Position",
              rx_n == 8 && held == 4 && passed == 4 && bsp_held(0xF80Fu) && !bsp_held(0x643C9009u) &&
                  !bsp_held(0x000100F2u | 3u) && !bsp_held(0xFE0Fu));
    }
    /* the central stamps each clock when it plays it; the packet goes at the next connection event (every 30 ms),
     * arriving 1 ms later */
    for (k = 0; k < 2000u; k++) {
        uint32_t tc = (uint32_t)(10000.0 + k * period), arrive = (tc / 30u + 1u) * 30u + 1u, delay, out;
        uint16_t ts = (uint16_t)((tc + off) & 0x1FFFu);
        delay = bsp_delay(&s, ts, arrive);
        out = arrive + delay;
        maxd = delay > maxd ? delay : maxd;
        if (k > 50u) {                        /* (the base settled) */
            int32_t gap = (int32_t)(out - prev_out) - (int32_t)((ts - prev_ts) & 0x1FFFu);
            uint32_t g = (uint32_t)(gap < 0 ? -gap : gap);
            worst = g > worst ? g : worst;
            ok &= g <= 2u;
            n++;
        }
        prev_out = out;
        prev_ts = ts;
    }
    check("spacing: clock out of 30 ms connection events keeps its stamps' spacing (2 ms at most)", ok && n > 1000u);
    check("... held at most one interval", maxd <= 31u);
    printf("     (%u gaps, worst %u ms off, longest hold %u ms)\n", n, worst, maxd);
    {
        uint32_t i, sum = 0, below = 0;
        for (i = 0; i < 16u; i++)
            sum += s.hist[i], below += i * 8u <= maxd ? s.hist[i] : 0u;
        check("DIAG 216 counts every hold in its 8 ms bucket", sum == 2000u && below == sum);
    }

    /* a late packet (missed events: 60 ms more) raises the base; the decay brings it back within a minute */
    {
        uint32_t base0 = s.base, t = 60000u, held_after;
        uint16_t ts = (uint16_t)((t - 1u + off) & 0x1FFFu);
        bsp_delay(&s, ts, t + 60u);
        check("a late packet raises the base by its lateness", ((s.base - base0) & 0x1FFFu) >= 25u && s.resyncs == 0);
        for (k = 0; k < 60u; k++)
            bsp_delay(&s, (uint16_t)((t + 1000u * k + off) & 0x1FFFu), t + 1000u * k + 1u);
        held_after = bsp_delay(&s, (uint16_t)((t + 60001u + off) & 0x1FFFu), t + 60002u);
        check("... and it decays (a millisecond a second)", held_after <= 1u);
    }
    /* the central's clock jumps ahead: the base starts again, nothing is held long */
    {
        uint32_t r0 = s.resyncs, dl = bsp_delay(&s, (uint16_t)((200000u + off + 2000u) & 0x1FFFu), 200000u);
        check("the central's clock jumps: restarted, held 0", dl == 0 && s.resyncs == r0 + 1u);
        dl = bsp_delay(&s, (uint16_t)((200000u + off + 2000u + 10u) & 0x1FFFu), 200000u);
        check("... the next message 10 ms later held 10 ms", dl == 10u);
    }
    /* after a long quiet, the first message starts the base again */
    {
        uint32_t dl = bsp_delay(&s, (uint16_t)((900000u + off + 50u) & 0x1FFFu), 900000u);
        check("after 700 s of quiet: held 0, the base new", dl == 0 && s.on);
    }
    check("never held more than BSP_MAX_MS", s.max_delay <= BSP_MAX_MS);
    test_bursts();
}

int main(void)
{
    test_link();
    test_timestamps();
    test_spacing();
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
