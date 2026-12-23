/* SPDX-License-Identifier: GPL-3.0-only */
/* Bluetooth MIDI: the FM-1 as a peripheral (#594, D-1372, D-1377), and FM-1 LINK, the central role towards another FM-1
 * (#595, ble_link.h: no pairing). The stack in ble/ and the radio driver in
 * hal/fm1_ble.h, fm1_ble_rf.h are w0ts/optimist's (GPL-3.0-only OR MPL-2.0, taken as GPL-3.0-only); the radio's
 * start-up program is the factory region's radio section (D-1374, D-1388); without stock's radio trims the start measures
 * its own calibration (hal/fm1_rf_cal.h, Melodee's, Apache-2.0, D-1387). This file is ours, after Optimist's
 * io/midi/midi_ble.c:
 *   in    the stack decodes a central's BLE-MIDI writes in the BLE interrupts (priority 2, under the audio's 3 and
 *         TIMER5's 4) into USB-MIDI event packets, each with its time on our clock from its BLE-MIDI timestamp
 *         (midi_ble_time.h ble_in_time: the central's send time at the least delay lately, D-1397); they wait in
 *         ble_in_q until TIMER5's 2 kHz poll moves them into midi_in_q as source 3 with that time, where they play as
 *         USB's and the clock follower takes a clock at its time (clock_in.h; one producer, one consumer each).
 *   out   everything usb.c's midi_out_event sends (the panel's MIDI OUT, CLOCK OUT, TRANSPORT OUT, Note Out) also waits in
 *         ble_out_q, and so do the clock ticks kept off USB because its host stopped reading (usb.c midi_out_ble, D-1868),
 *         while a central has the MIDI notifications on (or, as FM-1 LINK's central, the other FM-1 does), each
 *         with its millisecond; the main loop (ble_poll: ble_midi_flush) and each connection event's end pack it with
 *         BLE-MIDI timestamps, and it goes at the next connection event (#595). Nothing is bridged between USB / TRS and
 *         Bluetooth. While FM-1 LINK runs, the panel's own control changes stay on USB (link_panel.h, D-1396). Of SysEx
 *         only an incoming MIDI Tuning Standard scale/octave tuning (tuning.h tun_ble_in, then ble_poll hands it to
 *         mts_frame, #1795), FM-1 LINK's hello and its shared state (link_sync.h, below) are taken; only those go out.
 *   start nothing Bluetooth runs at boot, in safe mode or in update mode (D-1383): main.c sets ble_allowed once the boot is
 *         up (USB started) and not in safe mode. GLO > LINK > CONNECTIONS > BLUETOOTH ON (cfg.bluetooth, kept in the settings
 *         extension) or DIAG 211 then arms it: the radio trims stock V15 keeps in its VM (0xE8000, read only, D-1377;
 *         without them the start measures them, D-1387), the address from the flash's unique ID (the name Matryoshka
 *         XXXX, D-1384), BLE's two interrupt vectors attached with the interrupts off and the locked top of RAM opened
 *         around the writes. The radio starts only while nothing sounds (transport stopped, nothing heard for 2 s, no USB
 *         audio stream) and the factory region holds a valid radio section: its start-up runs with the interrupts held,
 *         so the audio, USB and the second core's jobs stop meanwhile (about 150 ms with the measured calibration). A
 *         start whose interrupts-held part the previous run never finished (the watchdog cut it) leaves the radio off for
 *         this boot (D-1386; a failed boot in the first 30 s is safe mode, where it is off anyway).
 *   halt  an update session takes ota_dec back and update mode runs nothing Bluetooth: ble_halt stops the radio and it
 *         stays off until the next boot (D-1375, D-1383).
 * DIAG pages BLE_PAGE_FIRST..BLE_PAGE_LAST (tools/m1_link.py ble): ble_diag below. The link layer drops a link whose
 * central stopped answering itself (#1767): the events' path, and ble_poll's check for events that stopped.
 *   link  FM-1 LINK ON (GLO > LINK > CONNECTIONS, link_on) makes this FM-1 the leader: with the radio on, blk_poll scans for
 *         the remembered FM-1 (link_peer: 4 bytes, with FM-1 LINK, in the settings extension) or else the first FM-1 heard, connects to
 *         it as central and remembers it; MIDI then runs both ways through the rings above (ble_att.c writes to its
 *         MIDI characteristic, its notifications come in as a central's writes do), so CLOCK OUT and TRANSPORT OUT
 *         reach the other FM-1. It starts only with the radio, so nothing of it runs before USB (D-1383).
 *   sync  FM-1 LINK also carries the leader's state (D-1858..D-1861, link_sync.h the bytes): the leader (its own clock
 *         runs) sends the Time Signature, the tuning (tuning.h tun_frame) and a palette switch as whole frames from the
 *         main loop (lk_idle), the Bar Marker, PLAY's lead (eng_start_lead) and play once's stop word as clock_out.h
 *         tokens in order with the ticks (lk_token), and at link-up a catch-up. The follower (MIDI clock drives it)
 *         parses them in the BLE interrupt (lk_sx_in): the timed ones become 0xF9 / 0xFD events in ble_in_q, so
 *         clock_in.h clk_in_link takes them in order with the clock; lk_poll adopts the meter and the palette entry.
 *         Nothing adopted is sent on.
 *         DIAG 222 counts both sides.
 *   bsync Bluetooth broadcast sync (#1836, ble_sync_fw.h; GLO > LINK > BT SYNC): a leader's adverts carry its clock, any
 *         number of followers listen; it holds the radio and FM-1 LINK's scan table while SYNC is not OFF, so the two
 *         exclude each other (D-1863). DIAG 223..230. */

#define BLE_DEVICE_NAME "Matryoshka"   /* (ble_host.c adds " XXXX", the address's last four hex digits: D-1384) */
#define BLE_DIAG 0
#define BLE_CENTRAL 3                  /* FM-1 LINK (#595): connecting out, minimal (no pairing, no encryption as central) */
#define BLE_SCAN_N 4u                  /* (the scan table: FM-1 LINK needs one FM-1, not a list) */
#define BLE_SCAN_RING 8u
#define BLE_LL_MAX_OCTETS 27u          /* stock's PDU size; data length extension is untested on hardware (Optimist §12) */
#define BLE_LL_TX_RING 256u            /* D-1375: the link layer's state fits ota_dec (640 B) with this ring ... */
#define BLE_ATT_MTU_MAX 122u           /* ... which holds two whole ATT frames (ble_cfg.h); BLE-MIDI's are a few bytes */
#define BLE_MIDI_INITIAL_READ 0

/* RAM (D-1375): the stack's and the driver's zeroed state in the pool, which the main stack's 4 KiB grew (app.ld); the
 * link layer's state (ble_ll_init zeroes it) in the update's ota_dec, which only an update session uses (ota_service
 * decodes its handshakes on the stack) */
#define BLE_MEM ENG_POOL
#define FM1_BLE_MEM ENG_POOL
#define FM1_BLE_PLL_MEM ENG_POOL
struct ble_ll_state;
#define BLE_LL_STATE_AT ((struct ble_ll_state *)(void *)ota_dec)
#define BSYNC_PART 1
#include "ble_sync_fw.h"                       /* (Bluetooth broadcast sync, #1836: the driver's hooks) */
#undef BSYNC_PART
#include "ble/ble_stack.c"
#include "ble/ble_vm.c"
_Static_assert(sizeof(struct ble_ll_state) <= sizeof ota_dec, "BLE_LL_TX_RING: the link layer's state fits ota_dec (D-1375)");
#include "midi_ble_time.h"
/* FM-1 LINK's bindings to the stack (ble_link.h), each stack call with the BLE interrupts held, as ble_enable */
static void blk_hw_scan(int on)
{
    fm1_ble_irqs_hold(1);
    ble_ll_scan(on);
    fm1_ble_irqs_hold(0);
}
static int blk_hw_connect(const uint8_t addr[6], uint8_t addr_rand)
{
    struct ble_peer p;
    int r;
    memset(&p, 0, sizeof p);
    memcpy(p.addr, addr, 6);
    p.addr_rand = addr_rand;
    fm1_ble_irqs_hold(1);
    r = ble_central_connect(&p);
    fm1_ble_irqs_hold(0);
    return r;
}
static void blk_hw_cancel(void)
{
    fm1_ble_irqs_hold(1);
    ble_central_cancel();
    fm1_ble_irqs_hold(0);
}
#define blk_hw_state() ble_central_state()
#define blk_hw_fail() ble_central_fail()
#define blk_hw_other() ble_connected()
#include "ble_link.h"
#define BSYNC_PART 2
#include "ble_sync_fw.h"                       /* (Bluetooth broadcast sync, #1836: its state's types) */
#undef BSYNC_PART
static struct {
    union {
        struct ble_scan_tab found;      /* FM-1 LINK's scan table (blk.run.sync 0) */
        struct bsy sy;                  /* or broadcast sync's state (blk.run.sync its mode: ble_sync_fw.h, D-1863) */
    };
    struct blk_run run;
    uint32_t aged;                      /* fm1_ms of the table's last age pass */
} blk ENG_POOL;
#include "link_panel.h"
/* main.c midi_send: FM-1 LINK runs (this FM-1 leads it, or the leader said hello) */
static int ble_link_fm1(void) { return blk.run.st == BLK_LINKED || blk.run.peer_fm1; }
#define BLE_PAGE_FIRST 210u            /* (not BLE_DIAG_*: ble_diag.h's opcode log owns those names) */
#define BLE_PAGE_LAST 230u            /* (223..230: broadcast sync, ble_sync_fw.h bsync_diag) */
#define BMQ 16u
enum { BLE_SRC = 3 };                   /* midi_in_source: 1 USB, 2 TRS, 3 BLE */
/* ble_set's answers (DIAG 211 / 212 report them): */
enum { BLE_OK, BLE_ALREADY, BLE_NO_RADIO, BLE_NOT_QUIET, BLE_SKIPPED, BLE_NOT_NOW, BLE_HALTED };
static uint32_t ble_in_q[BMQ] ENG_POOL, ble_out_q[BMQ] ENG_POOL, ble_out_ms[BMQ] ENG_POOL;
static uint32_t ble_in_t[BMQ] ENG_POOL;     /* each one's time (TIMER4, ble_in_time) */
static struct bin ble_bin ENG_POOL;
static volatile uint32_t bmi_w, bmi_r, bmo_w, bmo_r;
static volatile uint8_t ble_out_on;     /* a central has the MIDI notifications on */
static volatile uint8_t ble_release;    /* the link is gone or off: end the notes a central left on */
static uint8_t ble_on, ble_up, ble_was_conn;
static uint8_t ble_allowed;             /* main.c: the boot is up, not in safe mode (D-1383) */
static uint8_t ble_armed;               /* the trims read and the vectors attached (the first start of this boot) */
static uint8_t ble_skip;                /* the previous run's start never finished: off for this boot (D-1386) */
static uint8_t ble_gone;                /* halted (an update session, update mode): off until the next boot */
static uint8_t ble_cal;                 /* the VM held all four trim records (else the start measures them, D-1387) */
static uint8_t ble_last;                /* ble_set's last answer to an ON (the menu's row) */
static uint8_t ble_forced;              /* DIAG 211 turned it on with BLUETOOTH OFF: on until 212 or the row changes */
static uint32_t ble_try_ms;             /* ble_poll: when it last tried to start */
static uint8_t ble_held[16][16] ENG_POOL;   /* the notes a central has on, a bit per note per channel (TIMER5's) */
static struct ble_rf_trims ble_trims ENG_POOL;
static uint8_t ble_addr[6];
static struct {
    uint32_t in_pushed, in_dropped, in_full, drained, out_queued, out_full, out_sent, links, start_us;
} ble_ct ENG_POOL;
#define BSYNC_PART 3
#include "ble_sync_fw.h"                       /* (Bluetooth broadcast sync, #1836) */
#undef BSYNC_PART
#define CIN_BSYNC_OWNS() bsync_owns()   /* (clock_in.h: FOLLOW wins over MIDI clock in) */
#define CIN_BSYNC_LOCKED() bsync_locked()

#include "link_sync.h"
/* FM-1 LINK's shared state (link_sync.h, D-1858): while this FM-1 leads (its own clock runs), the state frames waiting to
 * go (pend: LK_P_*; lk_idle sends each whole, the interrupts held, so nothing comes between its packets)
 * and the time signature and the palette switch they carry; the link-up's snapshot (up: 0 down, 1 due at up_ms + 1 s,
 * 2 sent; led: it led at the last pass). What the BLE interrupt took for the main loop: a Time Signature (in_meter:
 * its meter + 1) and a palette switch (in_pal: its entry + 1, in_bar its bar line). sx: the short frame it collects
 * (the tuning's: tuning.h ble_sx). ct: DIAG 222's counters (each wraps at 256) */
#define LK_LEAD_MS 12u                  /* a start's lead: the link's connection interval and this (engine.h eng_start_lead) */
enum { LK_P_TS = 1, LK_P_TUNE = 2, LK_P_PAL = 4 };
enum { LKC_TS, LKC_TS_IN, LKC_METER_IN, LKC_TUNE, LKC_TUNE_IN, LKC_CATCH, LKC_PAL, LKC_PAL_IN, LKC_E_IN, LKC_MARK, LKC_LEAD,
       LKC_DROP, LKC_N };
static struct {
    uint32_t up_ms;
    uint16_t pal_bar, bar_in;
    volatile uint16_t in_bar;
    uint8_t pend, up, led, meter, pal_e, sx_at;
    volatile uint8_t in_meter, in_pal;
    uint8_t ct[LKC_N], sx[9];
} lks ENG_POOL;
/* FM-1 LINK runs and a peer listens; this FM-1 leads it (no MIDI clock drives it) */
static int lk_linked(void) { return ble_up && ble_on && ble_out_on && ble_link_fm1(); }
static int lk_leads(void) { return lk_linked() && !eng_clock_is_external(); }
BLE_API void ble_app_state(void)        /* the BLE interrupts, or the main loop with them held */
{
    uint8_t c = (uint8_t)ble_connected();
    ble_out_on = (uint8_t)ble_midi_ready();
    if (!ble_out_on)
        bmo_r = bmo_w;                  /* nothing waits for a central that does not listen */
    if (c && !ble_was_conn) {
        ble_ct.links++;
        bin_reset(&ble_bin);            /* (a new central's clock) */
    }
    if (ble_was_conn && !c) {
        ble_release = 1;
        blk.run.peer_fm1 = 0;           /* (the leader's link, if it was one, is gone) */
    }
    ble_was_conn = c;
}

BLE_API int ble_app_midi_peek(uint32_t *pkt, uint32_t *t_ms)
{
    if (bmo_r == bmo_w)
        return 0;
    RING_PUBLISH();
    *pkt = ble_out_q[bmo_r % BMQ];
    *t_ms = ble_out_ms[bmo_r % BMQ];
    return 1;
}

BLE_API void ble_app_midi_pop(void)
{
    RING_PUBLISH();
    bmo_r++;
    ble_ct.out_sent++;
}

/* the BLE interrupt: a message into ble_in_q, with its time (TIMER5's poll moves it to the MIDI ring) */
static void ble_in_push(uint32_t pkt, uint16_t ts, uint16_t last_ts)
{
    if (bmi_w - bmi_r >= BMQ) {
        ble_ct.in_full++;
        return;
    }
    ble_in_q[bmi_w % BMQ] = pkt;
    ble_in_t[bmi_w % BMQ] = ble_in_time(&ble_bin, ts, last_ts, fm1_ticks());
    RING_PUBLISH();
    bmi_w++;
    ble_ct.in_pushed++;
}

/* the BLE interrupt: a SysEx packet. A short frame of link_sync.h is read here, beside tuning.h's own collecting (so a
 * tuning that waits for the main loop never drops it): the Bar Marker, the lead and the stop word go into ble_in_q as
 * clock_in.h's 0xF9 / 0xFD (the lead's Song Position as an 0xF2 before it), in order with the clock and at their time;
 * the Time Signature and the palette switch wait for the main loop (lk_poll). A tuning and the link hello: tuning.h
 * ble_sx */
static void lk_sx_in(uint32_t pkt, uint16_t ts, uint16_t last_ts)
{
    uint32_t cin = pkt & 15u, k, b, was = ble_sx_n, took = 0;
    lk_msg g;
    for (k = 0; k < (cin == 4u ? 3u : cin - 4u); k++) {
        b = (pkt >> (8u + 8u * k)) & 0xFFu;
        if (b == 0xF0u) {
            lks.sx_at = 0;
        } else if (b == 0xF7u) {
            if (lks.sx_at <= sizeof lks.sx && lk_parse(lks.sx, lks.sx_at, &g)) {
                took = 1;
                if (g.kind == LK_MARK) {
                    ble_in_push(0x0Fu | 0xF9u << 8 | (uint32_t)g.a << 16, ts, last_ts);
                } else if (g.kind == LK_LEAD) {
                    if (g.v)
                        ble_in_push(0x03u | 0xF2u << 8 | (g.v & 0x7Fu) << 16 | (uint32_t)(g.v >> 7) << 24, ts, last_ts);
                    ble_in_push(0x0Fu | 0xFDu << 8 | (uint32_t)g.a << 16 | (uint32_t)(g.b | (g.v ? 8u : 0u)) << 24, ts, last_ts);
                } else if (g.kind == LK_STOP) {     /* (the stop word: clock_in.h's 0xFD with d2 bit 4) */
                    ble_in_push(0x0Fu | 0xFDu << 8 | (uint32_t)g.a << 16 | 16u << 24, ts, last_ts);
                } else if (g.kind == LK_TS) {
                    lks.in_meter = (uint8_t)(g.a + 1u);
                } else {
                    lks.in_bar = g.v;
                    lks.in_pal = (uint8_t)(g.a + 1u);
                }
            }
            lks.sx_at = 0xFFu;
        } else if (lks.sx_at < sizeof lks.sx) {
            lks.sx[lks.sx_at++] = (uint8_t)b;
        } else {
            lks.sx_at = 0xFFu;
        }
    }
    tun_ble_in(pkt);
    if (took && !was)
        ble_sx_n = 0;                   /* (a frame read here: not one for the main loop) */
}

BLE_API void ble_app_midi_in(uint32_t pkt, uint16_t ts, uint16_t last_ts)
{
    uint32_t cin = pkt & 15u, st = (pkt >> 8) & 0xFFu;
    if (ble_on && cin >= 4u && cin <= 7u) {     /* SysEx: a scale/octave tuning (tuning.h, #1795), FM-1 LINK's (lk_sx_in) */
        lk_sx_in(pkt, ts, last_ts);
        return;
    }
    if (!ble_on || !((cin >= 8u && cin <= 0xEu) || (cin == 0xFu && (st == 0xF8u || (st >= 0xFAu && st <= 0xFCu))) ||
                     (cin == 3u && st == 0xF2u))) {
        ble_ct.in_dropped++;
        return;
    }
    ble_in_push(pkt, ts, last_ts);
}

static void ble_midi_out(uint32_t pkt)  /* usb.c midi_out_event: the audio ISR, TIMER5 or the main loop */
{
    uint32_t f;
    if (!ble_out_on)
        return;
    f = irq_save();                     /* (three producers at three priorities) */
    if (bmo_w - bmo_r < BMQ) {
        ble_out_q[bmo_w % BMQ] = pkt;
        ble_out_ms[bmo_w % BMQ] = fm1_ms;
        RING_PUBLISH();
        bmo_w++;
        ble_ct.out_queued++;
    } else
        ble_ct.out_full++;
    irq_restore(f);
}

/* a frame to the link, whole (the interrupts held while it goes into the ring: nothing comes between its packets): 0 when
 * the ring has no room for it and two more */
static int lk_frame_out(const uint8_t *m, uint32_t n)
{
    uint32_t pk[11], c = lk_packets(m, n, pk), i, f = irq_save(), ok = BMQ - (bmo_w - bmo_r) >= c + 2u;
    for (i = 0; ok && i < c; i++)
        ble_midi_out(pk[i]);
    irq_restore(f);
    return (int)ok;
}
/* clock_out.h clk_out_poll (TIMER5): the engine's word (engine.h ENG_TOK_*) at its time, in order with the clock, to the
 * link alone: the Bar Marker, the lead, the stop word, the catch-up's Song Position and Continue */
static void lk_token(uint32_t tok)
{
    uint8_t m[11];
    if (!lk_linked())
        return;
    if ((tok & 0xF0u) == ENG_TOK_CATCH) {
        uint32_t spp = (tok >> 8) & 0x3FFFu;
        if (BMQ - (bmo_w - bmo_r) < 4u) {
            lks.ct[LKC_DROP]++;
            return;
        }
        ble_midi_out(0x03u | 0xF2u << 8 | (spp & 0x7Fu) << 16 | (spp >> 7) << 24);
        ble_midi_out(0x0Fu | 0xFBu << 8);
        lks.ct[LKC_CATCH]++;
    } else if (lk_frame_out(m, lk_tok_frame(tok, m)))
        lks.ct[(tok & 0xF0u) == ENG_TOK_MARK ? LKC_MARK : LKC_LEAD]++;
    else
        lks.ct[LKC_DROP]++;
}
#define CO_LINK_TOKEN(p) lk_token(p)
/* lk_poll (main loop): one of the leader's state frames that wait, once the ring has room for it */
static void lk_idle(void)
{
    uint8_t m[33];
    int16_t q[12];
    uint32_t p = lks.pend;
    if (p & LK_P_TS) {
        if (lk_frame_out(m, lk_ts_frame(lks.meter, m)))
            lks.pend &= (uint8_t)~LK_P_TS;
    } else if (p & LK_P_PAL) {
        if (lk_frame_out(m, lk_pal_frame(lks.pal_e, lks.pal_bar, m)))
            lks.pend &= (uint8_t)~LK_P_PAL;
    } else if (p & LK_P_TUNE) {
        if (tun_link_table(q)) {
            tun_frame(q, m);
            if (!lk_frame_out(m, sizeof m))
                return;
        }
        lks.pend &= (uint8_t)~LK_P_TUNE;
    }
}

/* palette.c, a switch or scene this FM-1 asked for (its panel, the editor) while it leads FM-1 LINK: the other FM-1's own
 * entry e on the same bar line (bar: a run tick, -1 at once) */
static void lk_pal_out(uint32_t e, int32_t bar)
{
    if (!lk_leads() || lks.up != 2u)
        return;
    lks.pal_e = (uint8_t)e;
    lks.pal_bar = (uint16_t)(bar < 0 ? LK_AT_ONCE : (uint32_t)bar / eng_bar_ticks() & 0x3FFFu);
    lks.pend |= LK_P_PAL;
    lks.ct[LKC_PAL]++;
}

/* main loop, ble_poll: what the leader sent is taken while its clock drives this FM-1 (nothing taken is sent on); the
 * lead's length for the engine; while this FM-1 leads, the link-up's snapshot (1 s after a peer listens: the catch-up
 * if the transport runs, the time signature and the tuning, which also go when it begins to lead) and each change */
static void pal_link_in(uint32_t e, uint32_t bar);
static void lk_poll(void)
{
    int link = lk_linked(), lead = link && !eng_clock_is_external();
    uint32_t iv = ble_up ? ble_ll_interval() : 0u;
    if (lks.in_meter) {
        uint32_t m = lks.in_meter - 1u;
        lks.in_meter = 0;
        if (eng_clock_is_external()) {
            lks.ct[LKC_TS_IN]++;
            lks.ct[LKC_METER_IN] = (uint8_t)m;
            if (m != gt_meter) {
                gt_set_meter(m, fm1_ms);        /* (kept 5 s later, as any TIME SIG) */
                m1_tempo_now();                 /* (the editor follows, D-990) */
                ui_rows();
            }
        }
    }
    if (lks.in_pal) {
        uint32_t e = lks.in_pal - 1u;
        lks.in_pal = 0;
        if (eng_clock_is_external()) {
            lks.ct[LKC_PAL_IN]++;
            lks.ct[LKC_E_IN] = (uint8_t)e;
            lks.bar_in = lks.in_bar;
            pal_link_in(e, lks.bar_in);
        }
    }
    eng_start_lead(lead && cfg.clock_out && cfg.transport_out ? (iv * 5u / 4u + LK_LEAD_MS) * ENG_SR / 1000u : bsync_lead());
    tun_link_on = (uint8_t)(lead && lks.up == 2u);
    if (!link) {
        lks.up = lks.led = lks.pend = 0;
        return;
    }
    if (!lks.up) {
        lks.up = 1;
        lks.up_ms = fm1_ms;
    }
    if (lks.up == 1u) {
        if (fm1_ms - lks.up_ms < 1000u)
            return;
        lks.up = 2;
        if (lead && eng_transport_running())
            eng_link_catch();
    }
    if (lead && !lks.led) {
        lks.meter = 0xFFu;
        tun_link_due = 1;
    }
    lks.led = (uint8_t)lead;
    if (!lead)
        return;
    if (gt_meter != lks.meter) {
        lks.meter = gt_meter;
        lks.pend |= LK_P_TS;
        lks.ct[LKC_TS]++;
    }
    if (tun_link_due) {
        tun_link_due = 0;
        lks.pend |= LK_P_TUNE;
        lks.ct[LKC_TUNE]++;
    }
    if (lks.pend)
        lk_idle();
}

static void ble_note_seen(uint32_t pkt)
{
    uint32_t st = (pkt >> 8) & 0xF0u, ch = (pkt >> 8) & 15u, n = (pkt >> 16) & 0x7Fu;
    if (st == 0x90u && ((pkt >> 24) & 0x7Fu))
        ble_held[ch][n >> 3] |= (uint8_t)(1u << (n & 7u));
    else if (st == 0x80u || st == 0x90u)
        ble_held[ch][n >> 3] &= (uint8_t)~(1u << (n & 7u));
}

static void ble_notes_end(void)         /* a note-off for each note a central left on (the next poll if the ring is full) */
{
    uint32_t ch, n, left = 0;
    for (ch = 0; ch < 16u; ch++)
        for (n = 0; n < 128u; n++) {
            if (!(ble_held[ch][n >> 3] & (1u << (n & 7u))))
                continue;
            if (midi_enqueue(8u | (0x80u | ch) << 8 | n << 16, BLE_SRC))
                ble_held[ch][n >> 3] &= (uint8_t)~(1u << (n & 7u));
            else
                left = 1;
        }
    if (!left)
        ble_release = 0;
}

static void ble_midi_poll(void)         /* TIMER5, 2 kHz, beside usb_poll: Bluetooth in -> midi_in_q, with its times */
{
    while (bmi_r != bmi_w) {
        uint32_t pkt;
        RING_PUBLISH();
        pkt = ble_in_q[bmi_r % BMQ];
        if (!midi_enqueue_at(pkt, BLE_SRC, ble_in_t[bmi_r % BMQ]))
            return;                     /* the ring is full: the next poll */
        ble_ct.drained++;
        ble_note_seen(pkt);
        RING_PUBLISH();
        bmi_r++;
    }
    if (ble_release)
        ble_notes_end();
}

static int ble_vm_rd(void *ctx, uint32_t off, uint8_t *dst, uint32_t n)   /* SPI reads only: the VM is never written */
{
    (void)ctx;
    return flash_ok ? st_read(off, dst, n) : -1;
}

/* the radio section's tables to the runner's pointers (hal/fm1_ble_rf.h), read in place through the read window (the
 * plain window covers the region, main.c fl_plain_window_init): 0 ok, -1 none of the lengths this runner reads */
static int ble_tables(void)
{
    uint8_t h[FC_RADIO_HEAD];
    uint32_t at = fc_radio();
    if (!at || st_read(FC_BASE + at, h, sizeof h) || fc_u16(h + 4) != BLE_RF_NADDR || fc_u16(h + 6) != BLE_RF_NAGC ||
        fc_u16(h + 8) != 4u * BLE_RF_NFIELDS)
        return -1;
    at += FC_BASE + FC_RADIO_HEAD;
    ble_rf_addr = (const uint32_t *)(const void *)fm1_xip_ptr(at);
    ble_rf_agc = ble_rf_addr + BLE_RF_NADDR;
    ble_rf_fields = (const uint8_t *)(ble_rf_agc + BLE_RF_NAGC);
    ble_rf_prog = ble_rf_fields + 4u * BLE_RF_NFIELDS;
    ble_rf_prog_n = fc_u16(h + 2);
    return 0;
}

/* this FM-1's address, the same from the first read on, the radio started or not (device_settings.c tells it to the editor) */
static void ble_addr_make(void)
{
    uint32_t i, k, h = 0x811C9DC5u;
    for (i = 0; i < 6u; i++) {          /* FNV-1a over the flash's unique ID, then a step per octet */
        for (k = 0; k < 16u; k++)
            h = (h ^ fl_uid[k] ^ (i << 4)) * 0x01000193u;
        ble_addr[i] = (uint8_t)(h >> 24);
    }
    ble_addr[5] |= 0xC0u;               /* random static (Core Vol 6 Part B 1.3.2.1) */
}

/* the first start of this boot (main loop, after the boot is up; D-1383): what the previous run's start left, the VM
 * read, the address, the two vectors attached masked */
static void ble_arm(void)
{
    uint32_t ie, step;
    struct ble_vm_info seen;
    fm1_ble_crumb_boot();               /* (the crumb survives a warm reset: the previous run's last step -> prev) */
    step = fm1_ble_bc.prev >> 16 & 0xFFu;
    ble_skip = (uint8_t)(fm1_ble_bc.prev && step >= FM1_BLE_STEP_STACK_INIT && step < FM1_BLE_STEP_STARTED);
    ble_cal = (uint8_t)ble_vm_scan(ble_vm_rd, 0, &seen, &ble_trims, 0, 0);
    if (!ble_cal) {                     /* no stock trims (D-1387): the start measures record 187 (hal/fm1_rf_cal.h, about
                                         * 150 ms inside the interrupts-held start), RAM only; 106 / 107 / 108 are the SDK
                                         * board's constants, as Melodee at 165d177 (firmware/src/midi_ble.c) */
        static const struct ble_rf_trims sdk = {{0x0B, 0x0B}, {1, 7, 4, 7, 11, 1, 7}, {0}, {0}};
        ble_trims = sdk;
        fm1_rf_cal_on = 1;
    }
    ble_addr_make();
    ie = fm1_icfg();
    fm1_irq_off();
    if (fm1_guard_top_locked()) {       /* the vector table is in the top of RAM fm1_main locked: a write there faults */
        fm1_guard_unlock_top();
        ble_hw_wl82_attach();
        fm1_guard_lock_top();
    } else
        ble_hw_wl82_attach();
    fm1_icfg_set(ie);
    ble_armed = 1;
}

static int ble_quiet(void)
{
    return !eng_transport_running() && fm1_ms - snd_heard_ms >= 2000u && !(uac.alt && uac.flowing);
}

/* main loop: on or off now, a BLE_* answer */
static int ble_set(int on)
{
    if (!on) {
        if (!ble_up || !ble_on)
            return BLE_ALREADY;
        fm1_ble_irqs_hold(1);
        ble_on = 0;
        bsy_down(1);                    /* (broadcast sync lets go: SYNC takes the radio again once it is on) */
        ble_ll_scan(0);                 /* (FM-1 LINK's scan wish too: ON again advertises first) */
        blk.run.st = BLK_OFF;
        blk.run.scanning = 0;
        ble_enable(0);
        ble_release = 1;
        fm1_ble_irqs_hold(0);
        return BLE_OK;
    }
    if (ble_gone)
        return BLE_HALTED;
    if (!ble_allowed)
        return BLE_NOT_NOW;
    if (ble_up && ble_on)
        return BLE_ALREADY;
    if (!ble_up) {
        uint32_t ie, t;
        if (!ble_quiet())
            return BLE_NOT_QUIET;
        if (ble_tables())
            return BLE_NO_RADIO;
        if (!ble_armed)
            ble_arm();
        if (ble_skip)
            return BLE_SKIPPED;
        fm1_wdt_feed();
        ie = fm1_icfg();
        fm1_irq_off();
        t = fm1_ticks();
        fm1_ble_crumb_irqs = 0;
        fm1_ble_step(FM1_BLE_STEP_STACK_INIT);
        ble_init(ble_addr, 1);
        ble_hw_wl82_start(&ble_trims);
        fm1_ble_step(FM1_BLE_STEP_STARTED);
        ble_ct.start_us = (fm1_ticks() - t) / FM1_TICKS_PER_US;
        fm1_icfg_set(ie);
        ble_up = 1;
    }
    fm1_ble_irqs_hold(1);
    fm1_ble_step(FM1_BLE_STEP_ENABLE);
    ble_on = 1;
    ble_enable(1);
    fm1_ble_step(FM1_BLE_STEP_IRQS_ON);
    fm1_ble_irqs_hold(0);
    fm1_ble_step(FM1_BLE_STEP_RUNNING);
    return BLE_OK;
}

/* main loop, the radio on: FM-1 LINK (ble_link.h). The scan's reports into the table, aged every second, then a step;
 * a newly remembered FM-1 is kept 5 s later without SAVE, as BLUETOOTH */
static void blk_poll(void)
{
    uint8_t pdu[2u + 37u];
    uint16_t rssi;
    uint32_t i, n;
    __typeof__(blk) *k = FM1_OPAQUE(&blk);   /* (through a pointer: its fields off one register, not the address again at
                                                 * each, about 0.2 KB) */
    uint8_t was = k->run.st;
    for (i = 0; i < BLE_SCAN_RING && (n = ble_ll_scan_take(pdu, &rssi)); i++)
        ble_scan_add(&k->found, pdu, n, rssi, fm1_ms);
    if (fm1_ms - k->aged >= 1000u) {
        k->aged = fm1_ms;
        ble_scan_age(&k->found, fm1_ms);
    }
    if (blk_step(&k->run, &k->found, link_peer, link_on, fm1_ms))
        gt_changed(fm1_ms);
    if (k->run.st == BLK_LINKED && was != BLK_LINKED) {   /* linked: the hello tells the other FM-1 (link_panel.h) */
        ble_midi_out(LINK_HELLO_P1);
        ble_midi_out(LINK_HELLO_P2);
    }
}

/* menu.c, FORGET turned right (link_peer already cleared): with the radio on, a link or an attempt ends and the search
 * starts afresh */
static void blk_forget(void)
{
    if (ble_up && ble_on)
        blk_forgot(&blk.run, &blk.found, fm1_ms);
}

/* main loop, every pass: BLUETOOTH ON saved or chosen starts the radio at the first quiet moment (D-1386; tried every
 * 500 ms, the radio section's check every 5 s while it is missing), OFF stops it */
static const char *ble_row_text(void);
static const char *blk_row_text(void);
static void ble_poll(void)
{
    static const char *shown, *shown_link ENG_POOL;   /* (FM-1 LINK's in the pool: RAM has no room) */
    const char *t = ble_row_text(), *l = blk_row_text();
    if (ble_sx_n) {                     /* a tuning a central sent (tuning.h, #1795), or FM-1 LINK's hello */
        if (link_hello_is(ble_sx, ble_sx_n))
            blk.run.peer_fm1 = 1;
        else if (mts_frame(ble_sx, ble_sx_n))
            lks.ct[LKC_TUNE_IN]++;
        ble_sx_n = 0;
    }
    lk_poll();                          /* (FM-1 LINK's shared state, link_sync.h) */
    if (t != shown || l != shown_link) {   /* (GLO > LINK > CONNECTIONS on screen: its rows show the new state) */
        shown = t;
        shown_link = l;
        if (page == PAGE_MENU && menu_pg == MP_CONNECTIONS)
            ui_dirty = 1;
    }
    if (!cfg.bluetooth && !ble_forced) {
        if (ble_on)
            ble_last = (uint8_t)ble_set(0);
        return;
    }
    if (ble_up && ble_on) {             /* #1767: a link whose events stopped still times out, and advertising resumes */
        fm1_ble_irqs_hold(1);
        ble_ll_supervise();
        if (bmo_r != bmo_w)             /* MIDI out waits: on air at the next connection event (#595: else it waited for
                                         * an event's end, so FM-1 LINK's clock came one or two intervals late) */
            ble_midi_flush();
        fm1_ble_irqs_hold(0);
        if (!bsync_poll())              /* (broadcast sync holds the radio: FM-1 LINK waits, D-1863) */
            blk_poll();
    }
    if (ble_on || !ble_allowed || ble_gone || ble_skip ||
        fm1_ms - ble_try_ms < (ble_last == BLE_NO_RADIO ? 5000u : 500u))
        return;
    ble_try_ms = fm1_ms;
    ble_last = (uint8_t)ble_set(1);
}

/* the BLUETOOTH row's value (menu.c), at most 10 characters */
/* where MIDI out goes now (panel.c's SIDECHAIN OUT ON, D-1464): MIDI_OUT_USB a host configured USB and still reads it
 * (not suspended), MIDI_OUT_BT a Bluetooth central has the MIDI notifications on, MIDI_OUT_LINK that central is an FM-1
 * (FM-1 LINK): what midi_out_event's two paths reach (usb.c midi_out_usb, ble_midi_out) */
static uint32_t midi_out_dests(void)
{
    uint32_t d = usb.config && !usb.suspended ? MIDI_OUT_USB : 0u;
    if (ble_out_on)
        d |= ble_link_fm1() ? MIDI_OUT_LINK : MIDI_OUT_BT;
    return d;
}

static const char *ble_row_text(void)
{
    if (!cfg.bluetooth)
        return "OFF";
    if (ble_gone)
        return "OFF NOW";
    if (ble_skip)
        return "SKIPPED";
    if (ble_on)                         /* (LEADING: FM-1 LINK searches or connects, so this FM-1 is not visible) */
        return ble_up && ble_connected() ? "CONNECTED" : blk.run.scanning || blk.run.st == BLK_CONNECT ? "LEADING"
             : blk.run.sync == BSY_FOLLOW ? "FOLLOWING" : "VISIBLE";   /* (FOLLOWING: broadcast sync listens, #1836) */
    return ble_last == BLE_NO_RADIO ? "NO CONTENT" : "WAITING";
}

/* the FM-1 LINK row's value (menu.c), at most 10 characters: OFF; BT OFF (BLUETOOTH is OFF); WAITING (the radio is not
 * on: the BLUETOOTH row says why); SEARCHING; BUSY (a Mac's link to this FM-1 holds the search); CONNECTING; LINKED */
static const char *blk_row_text(void)
{
    if (!link_on)
        return "OFF";
    if (!cfg.bluetooth)
        return "BT OFF";
    if (!ble_up || !ble_on)
        return "WAITING";
    if (blk.run.st == BLK_CONNECT)
        return "CONNECTING";
    if (blk.run.st == BLK_LINKED)
        return "LINKED";
    return blk.run.st == BLK_SEARCH && !blk.run.scanning && ble_connected() ? "BUSY" : "SEARCHING";
}

/* main.c, before an update session and in update mode: the session decodes into ota_dec, the link layer's state
 * (D-1375), and update mode runs nothing Bluetooth (D-1383). The link ends, the interrupts stay masked, and Bluetooth
 * stays off until the next boot (a session that commits restarts) */
static void ble_halt(void)
{
    ble_gone = 1;
    if (!ble_up)
        return;
    fm1_ble_irqs_hold(1);
    ble_enable(0);
    ble_on = ble_up = 0;
    bsy_down(0);
    blk.run.st = BLK_OFF;               /* (FM-1 LINK with it: ota_dec, the link layer's state, is the session's now) */
    blk.run.scanning = 0;
    blk.run.peer_fm1 = 0;
    ble_out_on = 0;
    ble_release = 1;                    /* (TIMER5's poll ends the notes a central left on) */
}

/* DIAG (tools/m1_link.py ble): 210 the state (flags, FM-1 LINK's state and why its last attempt or link ended; the
 * start-up's breadcrumb now, its interrupts, the previous run's;
 * the radio program's ops and groups; its timeouts; the address), 211 start / 212 stop until the next change of the
 * BLUETOOTH row, not saved (both: the answer, the start's us and the measured calibration's results), 213 the MIDI
 * counters, 214 the radio driver's counters and its longest handler (audio nested in it included, ticks; read clears),
 * 215 the central's link-control messages and how links ended (ble_ll.c ble_ll_ctl), the link's interval and
 * supervision timeout, and the incoming send times (D-1397: the latest arrival after its time, ms, and the offset's
 * restarts), 216 the MIDI clock follower's state (clock_in.h cin_follow_state: any source's clock, here for the rig's
 * Bluetooth sessions), 217 FM-1 LINK's scan (#595: the scan's events and reports, the ring's losses, the table's
 * counters since its last clearing), 218 the table's four entries (each: in use, BLE-MIDI, random address, a name,
 * the address's two lowest octets, its hits; then the name's last four characters), 219 the active scan (the driver's
 * SCAN_REQs, the SCAN_RSPs after them and in all, reports with a bad status and of them headed SCAN_RSP, the backoff's
 * upperLimit now and its largest; the table's SCAN_RSPs from a device in it and from none; each entry's SCAN_REQs and
 * SCAN_RSPs), 220 the last SCAN_RSP of a BLE-MIDI device (its length, its first eleven octets), 221 FM-1 LINK's last
 * attempt (#1814: the failure's code, the LL reason, ATT error or SMP reason; then where the ATT client is and where its
 * last attempt ended, ble_gattc_diag) and 222 FM-1 LINK's shared state (link_sync.h, D-1858; counters since power-on,
 * each byte wrapping at 256): the clicks begun (CLICK OFF: none); REC's count-ins, adopted count-ins, Bar Markers and
 * leads taken; Time Signatures sent, taken, the last meter taken, flags (bit 0 FM-1 LINK runs, 1 the hello came, 2 this
 * FM-1 leads, 3 MIDI clock drives it, 4 a start waits for the lead's tick, 5 its starts lead); tunings sent, taken,
 * catch-ups sent, Song Position and Continue taken over Bluetooth; palette switches sent, taken, the last entry taken,
 * the last sent; the last bar line taken | the last sent << 16; Bar Markers sent, leads sent, Starts not taken twice,
 * frames that found no room; an adopted count-in's ticks left (0xFFFF none) | its bars << 16 | the link-up's state << 24 */
static void cin_follow_state(uint32_t *v);
static uint32_t cin_link_diag(void);
static __attribute__((noinline)) uint32_t ble_diag(uint32_t page, uint8_t *out)
{
    uint32_t v[8];
    if (page >= BSY_PAGE)
        return bsync_diag(page, out);
    if (page >= 217u && page <= 220u && blk.run.sync) {   /* (FM-1 LINK's table holds broadcast sync's state now) */
        memset(v, 0, sizeof v);
        return diag_words(out, v, 8);
    }
    if (page == 210u) {
        v[0] = (uint32_t)ble_cal | (uint32_t)ble_up << 1 | (uint32_t)ble_on << 2 | (uint32_t)(ble_up && ble_connected()) << 3 |
               (uint32_t)ble_out_on << 4 | (uint32_t)ble_quiet() << 5 | (uint32_t)ble_armed << 6 | (uint32_t)ble_skip << 7 |
               (uint32_t)ble_gone << 8 | (uint32_t)fm1_rf_cal_on << 9 | (uint32_t)ble_allowed << 10 |
               (uint32_t)cfg.bluetooth << 11 | (uint32_t)link_on << 12 | (uint32_t)blk.run.st << 13 |
               (uint32_t)ble_last << 16 | (uint32_t)blk.run.fail << 24;
        v[1] = fm1_ble_bc.now;
        v[2] = fm1_ble_bc.irqs;
        v[3] = fm1_ble_bc.prev;
        v[4] = fm1_ble_rf_stat.ops;
        v[5] = fm1_ble_rf_stat.sections;
        v[6] = fm1_ble_rf_stat.bbp_timeouts | fm1_ble_rf_stat.spi_timeouts << 16;
        v[7] = (uint32_t)ble_addr[0] | (uint32_t)ble_addr[1] << 8 | (uint32_t)ble_addr[4] << 16 | (uint32_t)ble_addr[5] << 24;
        return diag_words(out, v, 8);
    }
    if (page == 211u || page == 212u) {
        ble_forced = (uint8_t)(page == 211u);
        v[0] = (uint32_t)ble_set(page == 211u);
        v[1] = ble_ct.start_us;
        v[2] = (uint32_t)fm1_rf_cal_on | (uint32_t)fm1_rfc_scanned << 1 | (uint32_t)fm1_rfc_trimmed << 2 |
               (uint32_t)fm1_rfc.mid_found << 8 | (uint32_t)fm1_rfc.mid << 16 | (uint32_t)fm1_rfc.bank121 << 24;
        v[3] = (uint32_t)(fm1_rfc_scan_rc & 0xFF) | (uint32_t)(fm1_rfc_trim_rc & 0xFF) << 8 |
               (uint32_t)fm1_rfc.txlo_i << 16 | (uint32_t)fm1_rfc.txlo_q << 24;
        v[4] = fm1_rfc.us_scan;
        v[5] = fm1_rfc.us_total;
        v[6] = fm1_rfc.to_filter | fm1_rfc.to_dem << 16;
        v[7] = fm1_rfc.dem_reads | fm1_rfc.bbp_timeouts << 16;
        return diag_words(out, v, 8);
    }
    if (page == 213u) {
        v[0] = ble_ct.in_pushed;
        v[1] = ble_ct.in_dropped;
        v[2] = ble_ct.in_full;
        v[3] = ble_ct.drained;
        v[4] = ble_ct.out_queued;
        v[5] = ble_ct.out_full;
        v[6] = ble_ct.out_sent;
        v[7] = ble_ct.links;
        return diag_words(out, v, 8);
    }
    if (page == 215u) {
        v[0] = ble_ll_ctl.ctl_n;
        v[1] = ble_ll_ctl.upd_n | (uint32_t)ble_ll_ctl.chm_n << 16;
        v[2] = ble_ll_ctl.upd_lead | (uint32_t)ble_ll_ctl.chm_lead << 16;
        v[3] = ble_ll_ctl.lead_min | (uint32_t)ble_ll_ctl.last_op << 16 | (uint32_t)ble_ll_ctl.closes << 24;
        v[4] = ble_ll_ctl.close_reason | (uint32_t)ble_ll_ctl.close_by << 8 | (uint32_t)ble_ll_ctl.close_evt << 16;
        v[5] = ble_ll_ctl.close_since_rx_us;
        v[6] = ble_up ? (uint32_t)ble_ll_interval() | (uint32_t)ble_ll_timeout() << 16 : 0u;
        v[7] = ble_bin.late_max | (uint32_t)ble_bin.restarts << 16;
        return diag_words(out, v, 8);
    }
    if (page == 216u) {
        cin_follow_state(v);
        return diag_words(out, v, 8);
    }
    if (page == 217u) {
        v[0] = drv.scan_evts;
        v[1] = bscan.w;
        v[2] = bscan.lost;
        v[3] = blk.found.reports;
        v[4] = blk.found.kept;
        v[5] = blk.found.dropped_full;
        v[6] = blk.found.ignored_type | blk.found.bad_ad << 16;
        v[7] = (uint32_t)drv.state | (uint32_t)blk.run.scanning << 8 | (uint32_t)blk.run.st << 16;
        return diag_words(out, v, 8);
    }
    if (page == 218u) {
        uint32_t i;
        for (i = 0; i < 4u; i++) {
            const struct ble_found *e = &blk.found.e[i];
            const char *nm = e->name;
            uint32_t k = 0;
            while (k < BLE_NAME_MAX && nm[k])
                k++;
            nm += k > 4u ? k - 4u : 0u;         /* (the name's last four characters: an FM-1's four hex digits) */
            v[2u * i] = (uint32_t)e->used | (uint32_t)e->midi << 1 | (uint32_t)e->addr_rand << 2 | (uint32_t)(e->name_type != 0) << 3 |
                        (uint32_t)e->addr[0] << 8 | (uint32_t)e->addr[1] << 16 | (uint32_t)e->hits << 24;
            v[2u * i + 1u] = (uint32_t)(uint8_t)nm[0] | (uint32_t)(uint8_t)nm[1] << 8 | (uint32_t)(uint8_t)nm[2] << 16 |
                             (uint32_t)(uint8_t)nm[3] << 24;
        }
        return diag_words(out, v, 8);
    }
    if (page == 219u) {
        uint32_t i;
        v[0] = drv.sc_req;
        v[1] = drv.sc_rsp_req;
        v[2] = drv.sc_rsp;
        v[3] = (drv.sc_bad & 0xFFFFu) | drv.sc_bad_rsp << 16;
        v[4] = (uint32_t)drv.bo_upper | (uint32_t)drv.bo_max << 16;
        v[5] = (uint32_t)blk.found.rsp_found | (uint32_t)blk.found.rsp_unknown << 16;
        v[6] = v[7] = 0;
        for (i = 0; i < 4u; i++) {
            v[6] |= (uint32_t)blk.found.e[i].req << 8u * i;
            v[7] |= (uint32_t)blk.found.e[i].rsp << 8u * i;
        }
        return diag_words(out, v, 8);
    }
    if (page == 220u) {
        memcpy(v, blk.found.rsp_raw, sizeof blk.found.rsp_raw);
        return diag_words(out, v, 3);
    }
    if (page == 221u) {
        v[0] = ble_central_code();
        ble_gattc_diag(v + 1);
        return diag_words(out, v, 6);
    }
    if (page == 222u) {
        uint32_t cins, bars, in = cin_link_diag();
        int32_t left = eng_count_in_left(&bars);
        v[0] = eng_link_counts(&cins);
        v[1] = (cins & 0xFFFFu) | (in & 0xFFFFu) << 16;
        v[2] = lks.ct[LKC_TS] | (uint32_t)lks.ct[LKC_TS_IN] << 8 | (uint32_t)lks.ct[LKC_METER_IN] << 16 |
               ((uint32_t)ble_link_fm1() | (uint32_t)blk.run.peer_fm1 << 1 | (uint32_t)lk_leads() << 2 |
                (uint32_t)eng_clock_is_external() << 3 | (uint32_t)eng_start_waits() << 4 |
                (uint32_t)(lk_leads() && cfg.clock_out && cfg.transport_out) << 5) << 24;
        v[3] = lks.ct[LKC_TUNE] | (uint32_t)lks.ct[LKC_TUNE_IN] << 8 | (uint32_t)lks.ct[LKC_CATCH] << 16 | (in >> 24) << 24;
        v[4] = lks.ct[LKC_PAL] | (uint32_t)lks.ct[LKC_PAL_IN] << 8 | (uint32_t)lks.ct[LKC_E_IN] << 16 | (uint32_t)lks.pal_e << 24;
        v[5] = lks.bar_in | (uint32_t)lks.pal_bar << 16;
        v[6] = lks.ct[LKC_MARK] | (uint32_t)lks.ct[LKC_LEAD] << 8 | ((in >> 16) & 0xFFu) << 16 | (uint32_t)lks.ct[LKC_DROP] << 24;
        v[7] = (left < 0 ? 0xFFFFu : (uint32_t)left & 0xFFFFu) | (bars & 0xFFu) << 16 | (uint32_t)lks.up << 24;
        return diag_words(out, v, 8);
    }
    v[0] = ble_hw_stat.events;
    v[1] = ble_hw_stat.rx;
    v[2] = ble_hw_stat.rx_repeat;
    v[3] = ble_hw_stat.rx_error;
    v[4] = ble_hw_stat.tx;
    v[5] = ble_hw_stat.acked;
    v[6] = ble_hw_stat.connects | ble_hw_stat.late_instant << 16;
    v[7] = ble_hw_stat.isr_max_ticks;
    ble_hw_stat.isr_max_ticks = 0;
    return diag_words(out, v, 8);
}
