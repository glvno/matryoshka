/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Bluetooth MIDI's host-testable parts (#1767): the link layer (firmware/src/ble/ble_ll.c, through the stack as the
 * firmware builds it, over a stand-in radio driver) drops a link whose central went quiet and advertises again, from
 * the events' path and from the main loop's check when the events stopped, and counts the central's control messages
 * with their instants (DIAG 215); BLE-MIDI timestamps out of the encoder decode to the times they were queued at, across
 * the high part's step inside a packet; each incoming message's send time on our clock takes the connection events'
 * bunching out (firmware/src/midi_ble_time.h, D-1397); and FM-1 LINK's clock (#595): one FM-1's CLOCK OUT through this
 * stack's MIDI out to another FM-1's clock follower lands within 2 ms of the leader with the main loop's flush
 * (ble_midi_flush), where the events alone left it one connection interval late, two when the leader is the central.
 *   tools/ble_test.sh */
#include <stdio.h>
#include <math.h>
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
#define FM1_TICKS_PER_US 24u
#include "../src/midi_ble_time.h"
#include "../src/defs.h"
#include "../src/engine.h"
#include "../src/link_sync.h"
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
static void hw_load(void);
static void ble_hw_tx_load(void) { hw_load(); }
static uint8_t ble_hw_addr(uint8_t addr[6]) { (void)addr; return 1; }
static uint32_t ble_hw_time_us(void) { return now_us; }
static void ble_hw_rand(uint8_t *out, uint8_t n) { memset(out, 0x5A, n); }

/* ---- the app's side (midi_ble.c's callbacks) */
static int state_calls;
static void ble_app_state(void) { state_calls++; }
/* MIDI out (midi_ble.c's ble_out_q): each message with the millisecond it was queued at */
#define OQN 64u
static uint32_t oq_pkt[OQN], oq_ms[OQN], oq_w, oq_r;
static int ble_app_midi_peek(uint32_t *pkt, uint32_t *t_ms)
{
    if (oq_r == oq_w)
        return 0;
    *pkt = oq_pkt[oq_r % OQN];
    *t_ms = oq_ms[oq_r % OQN];
    return 1;
}
static void ble_app_midi_pop(void) { oq_r++; }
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

/* ---- FM-1 LINK's shared state (link_sync.h, D-1858 .. D-1861): each message as the leader writes it, through this
 * stack's BLE-MIDI encoder in packets of 20 bytes with a clock after each of its USB-MIDI packets (real time inside
 * SysEx, as clock_out.h's ticks come), back through the decoder: the follower's reading gets the same message and every
 * clock, in order */
static int lk_round(const uint8_t *m, uint32_t n, lk_msg *g, uint8_t *frame, uint32_t *fn, int *clocks_before)
{
    struct ble_midi_enc e;
    struct ble_midi_dec d;
    uint8_t buf[20];
    uint32_t pk[12], c = lk_packets(m, n, pk), i = 0, k, t = 100;
    int clocks = 0, end_at = -1;
    ble_midi_enc_reset(&e);
    ble_midi_dec_reset(&d);
    rx_n = 0;
    while (i < 2u * c) {
        ble_midi_enc_begin(&e, buf, sizeof buf);
        while (i < 2u * c && ble_midi_enc_add(&e, i & 1u ? 0xF80Fu : pk[i / 2u], t) == 1)
            i++, t++;
        ble_midi_dec(&d, buf, ble_midi_enc_len(&e), sink, 0);
    }
    *fn = 0;
    for (k = 0; k < (uint32_t)rx_n; k++) {
        uint32_t p = rx_pkt[k], cin = p & 15u, j;
        if (p == 0xF80Fu) {
            clocks++;
            continue;
        }
        for (j = 0; cin >= 4u && cin <= 7u && j < (cin == 4u ? 3u : cin - 4u); j++) {
            uint8_t b = (uint8_t)(p >> (8u + 8u * j));
            if (b == 0xF7u)
                end_at = clocks;
            else if (b != 0xF0u && *fn < 40u)
                frame[(*fn)++] = b;
        }
    }
    *clocks_before = end_at;
    return clocks == (int)c && lk_parse(frame, *fn, g);
}
static void test_link_sync(void)
{
    uint8_t m[40], f[40];
    uint32_t fn, i, ok = 1;
    int cb;
    lk_msg g;
    for (i = 1; i <= 2u; i++)                   /* the Bar Marker: 1 or 2 bars of count-in */
        ok &= lk_round(m, lk_tok_frame(ENG_TOK_MARK | i << 8, m), &g, f, &fn, &cb) && g.kind == LK_MARK && g.a == i && cb == 2;
    check("the Bar Marker (F0 7F 7F 03 01): one and two bars of count-in come back, the clocks between its packets too", ok);
    check("  its bytes: bar 0 for one bar, bar -1 (7F 7F) for two", lk_tok_frame(ENG_TOK_MARK | 1u << 8, m) == 8u && m[5] == 0
          && m[6] == 0 && lk_tok_frame(ENG_TOK_MARK | 2u << 8, m) == 8u && m[5] == 0x7Fu && m[6] == 0x7Fu && m[3] == 3u && m[4] == 1u);
    ok = lk_round(m, lk_tok_frame(ENG_TOK_LEAD | 3u << 8 | 1u << 14 | 1u << 16 | 300u << 17, m), &g, f, &fn, &cb);
    check("the lead (F0 7D 4D 31 0E 00): k 3, one bar, play once, Song Position 300 come back", ok && g.kind == LK_LEAD
          && g.a == 3u && g.b == 5u && g.v == 300u && m[4] == LK_CMD && m[5] == 0u);
    ok = lk_round(m, lk_tok_frame(ENG_TOK_STOP | 63u << 8, m), &g, f, &fn, &cb);
    check("the stop word (F0 7D 4D 31 0E 02): k 63 comes back", ok && g.kind == LK_STOP && g.a == 63u && m[5] == 2u
          && m[7] == 0xF7u);
    for (i = 0, ok = 1; i < METER_N; i++)
        ok &= lk_round(m, lk_ts_frame(i, m), &g, f, &fn, &cb) && g.kind == LK_TS && g.a == i;
    check("the Time Signature (F0 7F 7F 03 02 04): all eight meters come back", ok);
    lk_ts_frame(2, m);
    check("  4/4 is 04 02 18 08 (the BeatBuddy's bytes), 6/8 06 03 24, 7/8 07 03 0C", m[6] == 4 && m[7] == 2 && m[8] == 24 && m[9] == 8
          && lk_ts_frame(4, f) && f[6] == 6 && f[7] == 3 && f[8] == 36 && lk_ts_frame(5, f) && f[6] == 7 && f[7] == 3 && f[8] == 12);
    {
        static const uint8_t other[] = {0x7F, 0x7F, 0x03, 0x02, 0x04, 0x0B, 0x03, 0x0C, 0x08};   /* 11/8: none of ours */
        static const uint8_t next[] = {0x7F, 0x7F, 0x03, 0x42, 0x04, 0x03, 0x02, 0x18, 0x08};    /* 3/4 at the next bar */
        static const uint8_t hello[] = {0x7D, 0x4D, 0x31, 0x0D};
        check("  a meter the FM-1 lacks is not taken; 42 (at the next bar line) is taken now; the link hello is not one of these",
              !lk_parse(other, sizeof other, &g) && lk_parse(next, sizeof next, &g) && g.kind == LK_TS && g.a == 1u
              && !lk_parse(hello, sizeof hello, &g));
    }
    ok = lk_round(m, lk_pal_frame(5, 1234, m), &g, f, &fn, &cb) && g.kind == LK_PAL && g.a == 5u && g.v == 1234u;
    ok &= lk_round(m, lk_pal_frame(0, LK_AT_ONCE, m), &g, f, &fn, &cb) && g.kind == LK_PAL && g.a == 0u && g.v == LK_AT_ONCE;
    check("the palette switch (F0 7D 4D 31 0E 01): entry 6 on bar 1234, entry 1 at once come back", ok);
    {
        static const int16_t q[12] = {0, 641, 214, 854, -747, -107, -534, 107, 747, -854, 961, -641};
        uint8_t t33[33];
        uint32_t k;
        for (k = 0; k < 8u; k++)
            t33[k] = (uint8_t)(k ? (k == 3u ? 8u : k == 4u ? 9u : k == 5u ? 3u : 0x7Fu) : 0xF0u);
        for (k = 0; k < 12u; k++) {
            int32_t v = 8192 + (3 * q[k] + (q[k] < 0 ? -1 : 1)) / 2;
            t33[8u + 2u * k] = (uint8_t)(v >> 7);
            t33[9u + 2u * k] = (uint8_t)(v & 127);
        }
        t33[32] = 0xF7u;
        ok = !lk_round(t33, sizeof t33, &g, f, &fn, &cb) && fn == 31u && !memcmp(f, t33 + 1, 31) && cb == 10;
        check("the tuning (the MIDI Tuning Standard's real-time 2-byte form, 33 bytes): 31 bytes for tuning.h whole, its 11 "
              "packets' clocks in order; not one of link_sync.h's", ok);
    }
}

/* ---- the send times (midi_ble_time.h, D-1397). The central stamps each clock when it plays it (its clock = ours + 5 s,
 * running `ppm` fast); a packet goes at the next connection event (every `ci` ms), 1 in 8 an event later, plus `extra`
 * ms of the central's own bunching (0 .. extra, in order). Each message's time against when it was played: `spread` the most
 * any one is off the others (the bunching taken out: a millisecond's grain and the drift's rise left), `ahead` how many
 * came out after their own arrival */
struct sent { uint32_t spread, ahead, n; };
static uint64_t srnd = 0x9E3779B97F4A7C15ull;
static uint32_t sr(uint32_t m)
{
    srnd ^= srnd << 13;
    srnd ^= srnd >> 7;
    srnd ^= srnd << 17;
    return (uint32_t)(srnd % m);
}
static struct sent send_run(struct bin *b, uint32_t ci, uint32_t extra, int32_t ppm, uint32_t n0, uint32_t n)
{
    struct sent r = {0, 0, 0};
    uint32_t k, last_at = 0;
    int32_t lo = 0x7FFFFFFF, hi = -0x7FFFFFFF;
    for (k = n0; k < n0 + n; k++) {
        uint32_t tc = (uint32_t)(10000.0 + k * (60000.0 / 120.0 / 24.0));   /* ms on our clock */
        uint32_t tcen = tc + 5000u + (uint32_t)((int64_t)tc * ppm / 1000000);
        uint32_t at = tc + (extra ? sr(extra) : 0u), t;
        uint16_t ts = (uint16_t)(tcen & 0x1FFFu);
        at = (at / ci + 1u) * ci + (sr(8) ? 0u : ci);
        if (at < last_at)
            at = last_at;
        last_at = at;
        t = ble_in_time(b, ts, ts, at * BIN_MS);
        r.ahead += (int32_t)(t - at * BIN_MS) > 0;
        if (k >= n0 + 48u) {                    /* (the offset settled: a beat of the least delayed) */
            int32_t d = (int32_t)(t - tc * BIN_MS);
            lo = d < lo ? d : lo;
            hi = d > hi ? d : hi;
            r.n++;
        }
    }
    r.spread = (uint32_t)(hi - lo) / BIN_MS;
    return r;
}

static void test_send_times(void)
{
    struct bin b;
    struct sent a, c, d;
    uint32_t i, t0, t1, r0;
    memset(&b, 0, sizeof b);
    a = send_run(&b, 30u, 0, 0, 0, 2000u);
    check("clock out of 30 ms connection events: its times keep the stamps' spacing (within 2 ms), none after its arrival",
          a.spread <= 2u && !a.ahead && a.n > 1900u);
    check("DIAG 215: the latest within an interval and a resend, the offset taken once", b.late_max <= 61u && b.restarts == 1u);
    memset(&b, 0, sizeof b);
    c = send_run(&b, 11u, 40u, 0, 0, 2000u);
    check("... out of 11 ms events bunched 0..40 ms by the central (the #594 spike): within 2 ms", c.spread <= 2u && !c.ahead);
    memset(&b, 0, sizeof b);
    d = send_run(&b, 8u, 40u, -200, 0, 4000u);
    check("... the central's clock 200 ppm slow: the offset follows its drift (within 4 ms)", d.spread <= 4u && !d.ahead);
    printf("     (spread %u, %u, %u ms; the latest %u ms)\n", a.spread, c.spread, d.spread, b.late_max);
    /* a late packet keeps the offset: its time stays where its stamp puts it */
    memset(&b, 0, sizeof b);
    send_run(&b, 8u, 0, 0, 0, 200u);
    t0 = ble_in_time(&b, (uint16_t)((14200u + 5000u) & 0x1FFFu), (uint16_t)((14200u + 5000u) & 0x1FFFu), 14260u * BIN_MS);
    t1 = ble_in_time(&b, (uint16_t)((14210u + 5000u) & 0x1FFFu), (uint16_t)((14210u + 5000u) & 0x1FFFu), 14261u * BIN_MS);
    check("a packet 60 ms late keeps the offset: its time 50 ms and more before its arrival, the next's 10 ms after it",
          (int32_t)(14260u * BIN_MS - t0) >= (int32_t)(50u * BIN_MS) && t1 - t0 >= 10u * BIN_MS && t1 - t0 < 10u * BIN_MS + BIN_MS / 10u);
    /* BIN_LATE_N in a row more than BIN_LATE_MS late (the radio held them all 150 ms): the offset from the last one */
    r0 = b.restarts;
    for (i = 0; i < BIN_LATE_N; i++) {
        uint16_t ts = (uint16_t)((14220u + 5000u + 21u * i) & 0x1FFFu);
        t0 = ble_in_time(&b, ts, ts, (14370u + 21u * i) * BIN_MS);
    }
    check("a beat of messages more than 100 ms late: the offset taken from the last (its time its arrival)",
          b.restarts == r0 + 1u && t0 == (14370u + 21u * (BIN_LATE_N - 1u)) * BIN_MS);
    /* the central's clock jumps ahead: a time after now is taken from the arrival */
    r0 = b.restarts;
    t0 = ble_in_time(&b, (uint16_t)((30000u + 5000u + 2000u) & 0x1FFFu), (uint16_t)((30000u + 5000u + 2000u) & 0x1FFFu),
                     30000u * BIN_MS);
    check("the central's clock jumps ahead: its arrival, the offset afresh", t0 == 30000u * BIN_MS && b.restarts == r0 + 1u);
    /* after 4 s of quiet, the first message starts again; a new link too */
    r0 = b.restarts;
    t0 = ble_in_time(&b, 77u, 77u, 40000u * BIN_MS);
    check("after 4 s of quiet: from this message", t0 == 40000u * BIN_MS && b.restarts == r0 + 1u);
    bin_reset(&b);
    t0 = ble_in_time(&b, 78u, 79u, 40001u * BIN_MS);
    check("a new link: from its first message (less how much older than the packet's newest)", t0 == 40000u * BIN_MS);
}

/* ---- one link after another (#1842): does every connection settle on the same least delay? The central (the rig's probe,
 * tools/ble_midi_probe.swift) plays 3 notes 0.4 s apart, then Start and clock at 120 bpm from 1.5 s, each message in its own
 * packet stamped with its millisecond when played. Each connection has its own clock offset and drift (+-150 ppm) and its
 * own phase of the connection events (ci ms apart) against the clock; the central needs a message 0.6 ms before an event
 * to send it in that event. The first 300 ms of the connection come in one burst at its end (the central's queue while
 * the link set up); after that 1 in 8 goes an event later (a resend) and 1 in 64 two events later; packets in one event
 * come 0.4 ms apart. Each message's time from ble_in_time, against when it was played: from 2 s on, within 2.5 ms of the
 * least delay of the messages around it (the 2.5: the stamps' millisecond, and the offset's rise of 1/4096 between the
 * messages that bring it down again), whatever the connection's start did; and that least delay the same on every link
 * (within 1.5 ms: the clock's period sweeps the events' phase in steps of under a millisecond), so the steps land alike
 * on every connection */
static int32_t link_run(struct bin *b, double ci, double lead, double ph, int32_t ppm, uint32_t coff, double *floor_ms)
{
    enum { NM = 3 + 1400 };
    static double play[NM], arr[NM];
    static uint32_t stamp[NM];
    double ev_last = -1, worst = 0, lo = 1e9;
    int k, j, in_ev = 0;
    for (k = 0; k < NM; k++) {
        double p = 100000.0 + (k < 3 ? k * 400.0 : 1500.0 + (k - 3) * (60000.0 / 120.0 / 24.0)), e;   /* ms, our clock */
        play[k] = p;
        stamp[k] = (uint32_t)floor(p + p * ppm / 1e6) + coff;
        e = p < 100300.0 ? 100300.0 + lead : p + lead;                    /* (the connection's first 300 ms: one burst) */
        e = ph + ceil((e - ph) / ci) * ci;
        if (p >= 100300.0)
            e += sr(8) ? (sr(64) ? 0 : 2 * ci) : ci;
        if (e < ev_last)
            e = ev_last;
        in_ev = e == ev_last ? in_ev + 1 : 0;
        ev_last = e;
        arr[k] = e + 0.4 * in_ev;
    }
    bin_reset(b);
    for (k = 0; k < NM; k++) {
        uint16_t ts = (uint16_t)(stamp[k] & 0x1FFFu);
        uint32_t t = ble_in_time(b, ts, ts, (uint32_t)(int64_t)llround(arr[k] * BIN_MS));
        double d = (double)(int32_t)(t - (uint32_t)(int64_t)llround(play[k] * BIN_MS)) / BIN_MS, least = 1e9;
        if (play[k] < 102000.0)
            continue;
        for (j = k - 48 > 0 ? k - 48 : 0; j < NM && j <= k + 48; j++)    /* (the least delay within a second either side,
                                                                             * less the stamp's millisecond grain) */
            if (arr[j] - play[j] < least)
                least = arr[j] - play[j];
        lo = least < lo ? least : lo;
        if (fabs(d - least) > worst)
            worst = fabs(d - least);
    }
    *floor_ms = lo;
    return (int32_t)(worst * 1000.0);
}

static void test_links(void)
{
    static const double CI[] = {30.0, 7.5, 11.25};
    struct bin b;
    double fl, lo = 1e9, hi = -1e9;
    int32_t worst = 0, w;
    uint32_t i, r0;
    memset(&b, 0, sizeof b);
    r0 = b.restarts;
    for (i = 0; i < 12u; i++) {
        double ci = CI[i % 3u];
        w = link_run(&b, ci, 0.6, sr(1000) * ci / 1000.0, (int32_t)sr(301) - 150, sr(8000), &fl);
        worst = w > worst ? w : worst;
        lo = fl < lo ? fl : lo;
        hi = fl > hi ? fl : hi;
    }
    check("12 links (30, 7.5, 11.25 ms events), each starting with a burst: from 2 s on every time within 2.5 ms of its link's "
          "least delay, the same on every link (within 1.5 ms), the offset taken once a link",
          worst <= 2500 && hi - lo <= 1.5 && b.restarts == r0 + 12u);
    printf("     (worst %.2f ms off its least delay; the links' least delays %.2f .. %.2f ms)\n", worst / 1000.0, lo, hi);
}

/* the advertising (#1814, D-1384): flags, the BLE-MIDI service and the shortened name "Matryosh" fill the advert's 31
 * octets, since a Mac answers scan requests with empty scan responses; the scan response keeps the whole name */
static void test_advert(void)
{
    static const uint8_t tail[] = {9, 0x08, 'M', 'a', 't', 'r', 'y', 'o', 's', 'h'};
    ble_init(ADDR, 1);
    check("the advert: 31 octets, ending in the shortened name \"Matryosh\"",
          bll.adv_len == 8u + 31u && bll.adv[1] == 6u + 31u && bll.adv[8 + 3] == 17u && bll.adv[8 + 4] == 0x07u
              && !memcmp(bll.adv + 8 + 21, tail, sizeof tail));
    check("the scan response: the complete name \"Matryoshka XXXX\"",
          bll.sr[1] == 6u + 2u + 15u && bll.sr[8] == 16u && bll.sr[9] == 0x09u && !memcmp(bll.sr + 10, "Matryoshka ", 11));
}

/* ---- FM-1 LINK's clock (#595): one FM-1's CLOCK OUT to another over the link, through this stack's MIDI out (att_midi_out,
 * the link layer's ring) and the receiver's send times and clock follower (midi_ble_time.h, clock_follow.h). The radio
 * as the WL82 driver serves it (ble_hw_wl82.c): a PDU goes into a TX buffer at a connection RX interrupt (after the
 * central's packet for a peripheral, after the peripheral's answer for a central) or in the main loop (ble_hw_tx_load,
 * through ble_midi_flush), and on air at the sender's next turn: a central's at the event's anchor, a peripheral's
 * 0.3 ms after it; the event's end (0.6 ms) runs the host's event (att_midi_out). The leader's ticks are due when they
 * are heard (clock_out.h); TIMER5's 2 kHz poll queues each with its millisecond (midi_ble.c ble_midi_out, fm1_ms); the
 * leader's clock runs 40 ppm fast on the follower's. The follower takes each clock at ble_in_time's time when its RX
 * interrupt (0.2 ms after the packet) decodes it, and plays it at the follower's filtered time: its lag behind the
 * leader's sound is that time less the tick's heard time. */
#include "../src/clock_follow.h"
#define HWQ 2u                                  /* the driver's two TX buffers */
static uint8_t hw_q[HWQ][2u + 40u];
static uint32_t hw_n, hw_loads;
static int hw_on;
static void hw_load(void)
{
    while (hw_on && hw_n < HWQ && ble_ll_hw_tx(hw_q[hw_n]))
        hw_n++, hw_loads++;
}
static int hw_send(uint8_t *out)               /* the next PDU on air, acknowledged at once (one a turn) */
{
    if (!hw_n)
        return 0;
    memcpy(out, hw_q[0], sizeof hw_q[0]);
    memmove(hw_q[0], hw_q[1], sizeof hw_q[0] * (HWQ - 1u));
    hw_n--;
    ble_ll_hw_tx_acked();
    return 1;
}

static struct bin lk_bin;
static struct ble_midi_dec lk_dec;
static double lk_heard0, lk_lag[4000];
static uint32_t lk_got, lk_at;
static void lk_sink(void *ctx, uint32_t pkt, uint16_t ts)
{
    uint32_t t;
    if (pkt != 0xF80Fu)
        return;
    t = ble_in_time(&lk_bin, ts, *(const uint16_t *)ctx, lk_at);
    cf_tick(t);
    if (lk_got < 4000u)                         /* (the filtered time less the tick's heard time, both TIMER4) */
        lk_lag[lk_got] = (double)(int32_t)((uint32_t)(cf.tq >> 8) - (uint32_t)llround((lk_heard0 + lk_got * 62500.0 / 3.0) * 24.0)) / 24000.0;
    lk_got++;
}
static int cmp_d(const void *a, const void *b) { double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }

/* the follower's lag behind the leader (ms, the median from 8 s on; *sd its spread), the leader the link's central or its
 * peripheral, the main loop's flush on (a pass every 0.2 .. `ml` ms) or off (the events alone) */
static double link_clock(int central, double ml, double *sd)
{
    const double I = 11250.0, PH = 3170.0, P = 62500.0 / 3.0, END = 30e6;
    double t, next_poll = 0, next_ml = 0, next_ev = PH, rx_at = -1, s = 0, s2 = 0, med, tk = 1e6;
    uint8_t pdu[2u + 40u], air[2u + 40u];
    uint32_t k, n = 0, first;
    fresh();
    batt.ccc_midi = 1;                          /* (the follower listens: notifications, or our writes as central) */
    memset(&cf, 0, sizeof cf);
    memset(&lk_bin, 0, sizeof lk_bin);
    ble_midi_dec_reset(&lk_dec);
    oq_w = oq_r = hw_n = hw_loads = lk_got = 0;
    hw_on = 1;
    lk_heard0 = tk;
    for (t = 0; t < END; t += 5.0) {
        if (t >= next_poll) {                   /* TIMER5: the ticks due now, stamped with the leader's millisecond */
            next_poll += 500.0;
            while (tk <= t) {
                oq_pkt[oq_w % OQN] = 0xF80Fu;
                oq_ms[oq_w % OQN] = (uint32_t)((t * 1.00004 + 7.3e6) / 1000.0);
                oq_w++;
                tk += P;
            }
        }
        if (ml > 0 && t >= next_ml) {           /* the main loop: ble_poll's flush */
            next_ml = t + 200.0 + sr((uint32_t)((ml - 0.2) * 1000.0) + 1u);
            if (oq_r != oq_w)
                ble_midi_flush();
        }
        if (t >= next_ev) {                     /* a connection event from its anchor */
            double a = next_ev;
            next_ev += I;
            now_us = (uint32_t)a;
            if (central) {                      /* we send first, the RX interrupt after the answer, then the end */
                if (hw_send(air))
                    memcpy(pdu, air, sizeof pdu), rx_at = a + 200.0;
                hw_load();
            } else {                            /* the RX interrupt for the central's packet, then our answer */
                hw_load();
                if (hw_send(air))
                    memcpy(pdu, air, sizeof pdu), rx_at = a + 300.0 + 200.0;
            }
            now_us = (uint32_t)(a + 600.0);
            ble_ll_hw_event_end(evt++, 1);
        }
        if (rx_at >= 0 && t >= rx_at) {         /* the follower's RX interrupt: a notification / write of BLE-MIDI */
            uint16_t len = pdu[1], last;
            const uint8_t *m = pdu + 2 + 4 + 3;
            rx_at = -1;
            if ((pdu[0] & 3u) == 2u && len > 7u && (pdu[6] == 0x1Bu || pdu[6] == 0x52u)) {
                last = ble_midi_last_ts(m, (uint16_t)(len - 7u));
                lk_at = (uint32_t)llround(t * 24.0 + 5e6);
                ble_midi_dec(&lk_dec, m, (uint16_t)(len - 7u), lk_sink, &last);
            }
        }
    }
    hw_on = 0;
    first = (uint32_t)(8e6 / P);
    for (k = first; k < lk_got && k < 4000u; k++, n++) {
        lk_lag[k] -= 5e6 / 24000.0;             /* (the follower's TIMER4 started 5e6 ticks on) */
        s += lk_lag[k];
        s2 += lk_lag[k] * lk_lag[k];
    }
    *sd = n > 1u ? sqrt((s2 - s * s / n) / (n - 1u)) : 0;
    qsort(lk_lag + first, n, sizeof lk_lag[0], cmp_d);
    med = n ? lk_lag[first + n / 2u] : 1e9;
    return med;
}

static void test_link_clock(void)
{
    double sd, c0, p0, c, p, worst = 0, sdw = 0;
    static const double ML[] = {0.5, 2.0, 5.0};
    uint32_t i;
    c0 = link_clock(1, 0, &sd);
    p0 = link_clock(0, 0, &sd);
    check("FM-1 LINK, MIDI out at the events alone (1.41.0): the follower 2 intervals behind a central leader, 1 behind a "
          "peripheral one (the rig: +22.2, +11.6 ms)", fabs(c0 - 22.2) < 1.5 && fabs(p0 - 11.6) < 1.5);
    printf("     (central leader %+.2f ms, peripheral leader %+.2f ms)\n", c0, p0);
    for (i = 0; i < 3u; i++) {
        c = link_clock(1, ML[i], &sd);
        sdw = sd > sdw ? sd : sdw;
        p = link_clock(0, ML[i], &sd);
        sdw = sd > sdw ? sd : sdw;
        worst = fabs(c) > worst ? fabs(c) : worst;
        worst = fabs(p) > worst ? fabs(p) : worst;
        printf("     (main loop up to %.1f ms: central leader %+.2f ms, peripheral leader %+.2f ms)\n", ML[i], c, p);
    }
    check("... flushed from the main loop (a pass up to 5 ms apart): within 2 ms of the leader both ways, steady (sd under "
          "0.5 ms)", worst <= 2.0 && sdw < 0.5);
    printf("     (the largest sd %.2f ms)\n", sdw);
}

/* FM-1 LINK and the panel (link_panel.h, D-1396): usb.c's two ways out, with midi_ble.c's tap as one ring each */
static uint32_t lp_usb[16], lp_ble[16], lp_nu, lp_nb;
static void midi_out_usb(uint32_t pkt) { lp_usb[lp_nu++ & 15u] = pkt; }
static void midi_out_event(uint32_t pkt) { lp_ble[lp_nb++ & 15u] = pkt; midi_out_usb(pkt); }
#include "../src/link_panel.h"
static int lp_sent(const uint32_t *q, uint32_t n, uint32_t pkt)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        if (q[i] == pkt)
            return 1;
    return 0;
}
static void test_link_panel(void)
{
    const uint32_t arp = 0xBu | 0xB0u << 8 | 86u << 16 | 127u << 24, k1 = 0xBu | 0xB0u << 8 | 16u << 16 | 64u << 24,
                   note = 0x9u | 0x90u << 8 | 60u << 16 | 100u << 24, side = 0xBu | 0xBFu << 8 | 119u << 16 | 127u << 24,
                   clock = 0xFu | 0xF8u << 8, start = 0xFu | 0xFAu << 8;
    uint8_t sx[8];
    uint32_t i, n = 0;
    lp_nu = lp_nb = 0;
    link_panel_out(arp, 1);                     /* main.c midi_send, linked: the panel's ARP, K1, a key */
    link_panel_out(k1, 1);
    link_panel_out(note, 1);
    midi_out_event(side);                       /* clock_out.h: Note Out's sidechain CC 119 on channel 16, clock, Start */
    midi_out_event(clock);
    midi_out_event(start);
    check("FM-1 LINK: the panel's ARP (CC 86) and K1 (CC 16) go out over USB, not to the other FM-1",
          lp_sent(lp_usb, lp_nu, arp) && lp_sent(lp_usb, lp_nu, k1) && !lp_sent(lp_ble, lp_nb, arp) &&
              !lp_sent(lp_ble, lp_nb, k1));
    check("... a key's note, the sidechain's CC 119 on channel 16, the clock and Start cross, and go over USB too",
          lp_sent(lp_ble, lp_nb, note) && lp_sent(lp_ble, lp_nb, side) && lp_sent(lp_ble, lp_nb, clock) &&
              lp_sent(lp_ble, lp_nb, start) && lp_sent(lp_usb, lp_nu, note) && lp_sent(lp_usb, lp_nu, side) &&
              lp_sent(lp_usb, lp_nu, clock));
    lp_nu = lp_nb = 0;
    link_panel_out(arp, 0);
    check("... without FM-1 LINK the panel's ARP goes over Bluetooth too (a Mac or an iPad)",
          lp_sent(lp_ble, lp_nb, arp) && lp_sent(lp_usb, lp_nu, arp));
    for (i = 0; i < 2u; i++) {                  /* the hello's packets, as tuning.h tun_ble_in keeps a frame */
        uint32_t p = i ? LINK_HELLO_P2 : LINK_HELLO_P1, k, b;
        for (k = 0; k < 3u; k++)
            if ((b = (p >> (8u + 8u * k)) & 0xFFu) != 0xF0u && b != 0xF7u)
                sx[n++] = (uint8_t)b;
    }
    check("the link hello: F0 7D 4D 31 0D F7 in two SysEx packets, recognised, and not a tuning",
          link_hello_is(sx, n) && (LINK_HELLO_P1 >> 8 & 0xFFu) == 0xF0u && (LINK_HELLO_P2 >> 24) == 0xF7u &&
              !(sx[3] = 0x0Eu, link_hello_is(sx, n)));
}

int main(void)
{
    test_advert();
    test_link();
    test_timestamps();
    test_link_sync();
    test_send_times();
    test_links();
    test_link_clock();
    test_link_panel();
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
