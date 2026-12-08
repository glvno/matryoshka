/* SPDX-License-Identifier: GPL-3.0-only */
/* Bluetooth MIDI, the FM-1 as a peripheral only (#594, D-1372, D-1377). The stack in ble/ and the radio driver in
 * hal/fm1_ble.h, fm1_ble_rf.h are w0ts/optimist's (GPL-3.0-only OR MPL-2.0, taken as GPL-3.0-only); the radio's
 * start-up program is the factory region's radio section (D-1374, D-1388); without stock's radio trims the start measures
 * its own calibration (hal/fm1_rf_cal.h, Melodee's, Apache-2.0, D-1387). This file is ours, after Optimist's
 * io/midi/midi_ble.c:
 *   in    the stack decodes a central's BLE-MIDI writes in the BLE interrupts (priority 2, under the audio's 3 and
 *         TIMER5's 4) into USB-MIDI event packets; channel messages and Song Position wait in ble_in_q, clock and
 *         Start / Continue / Stop in ble_clk_st until their BLE-MIDI timestamps say they are due (midi_ble_space.h: the
 *         central's spacing at one latency, D-1391); TIMER5's 2 kHz poll moves them into midi_in_q as source 3, where
 *         they play as USB's (one producer, one consumer each).
 *   out   everything usb.c's midi_out_event sends (the panel's MIDI OUT, CLOCK OUT, TRANSPORT OUT) also waits in
 *         ble_out_q while a central has the MIDI notifications on; the stack packs it into the next connection event with
 *         BLE-MIDI timestamps. Nothing is bridged between USB / TRS and Bluetooth. Of SysEx only an incoming MIDI Tuning
 *         Standard scale/octave tuning is taken (tuning.h tun_ble_in, then ble_poll hands it to mts_frame, #1795); none goes
 *         out (D-1379).
 *   start nothing Bluetooth runs at boot, in safe mode or in update mode (D-1383): main.c sets ble_allowed once the boot is
 *         up (USB started) and not in safe mode. GLO > SYSTEM 3/3 BLUETOOTH ON (cfg.bluetooth, kept in the settings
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
 * central stopped answering itself (#1767): the events' path, and ble_poll's check for events that stopped. */

#define BLE_DEVICE_NAME "Matryoshka"   /* (ble_host.c adds " XXXX", the address's last four hex digits: D-1384) */
#define BLE_DIAG 0
#define BLE_CENTRAL 0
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
#include "ble/ble_stack.c"
#include "ble/ble_vm.c"
_Static_assert(sizeof(struct ble_ll_state) <= sizeof ota_dec, "BLE_LL_TX_RING: the link layer's state fits ota_dec (D-1375)");
#include "midi_ble_space.h"
#define BLE_PAGE_FIRST 210u            /* (not BLE_DIAG_*: ble_diag.h's opcode log owns those names) */
#define BLE_PAGE_LAST 216u
#define BMQ 16u
#define BMC 16u                         /* clock held: up to BSP_MAX_MS of it at 300 BPM (24 a quarter: 12) */
enum { BLE_SRC = 3 };                   /* midi_in_source: 1 USB, 2 TRS, 3 BLE */
/* ble_set's answers (DIAG 211 / 212 report them): */
enum { BLE_OK, BLE_ALREADY, BLE_NO_RADIO, BLE_NOT_QUIET, BLE_SKIPPED, BLE_NOT_NOW, BLE_HALTED };
static uint32_t ble_in_q[BMQ] ENG_POOL, ble_out_q[BMQ] ENG_POOL, ble_out_ms[BMQ] ENG_POOL;
static uint8_t ble_clk_st[BMC] ENG_POOL;    /* F8, FA, FB or FC */
static uint16_t ble_clk_due[BMC] ENG_POOL;  /* fm1_ms's low 16 bits when each is due */
static struct bsp ble_sp ENG_POOL;
static volatile uint32_t bmi_w, bmi_r, bmo_w, bmo_r, bmc_w, bmc_r;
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

BLE_API void ble_app_state(void)        /* the BLE interrupts, or the main loop with them held */
{
    uint8_t c = (uint8_t)ble_connected();
    ble_out_on = (uint8_t)ble_midi_ready();
    if (!ble_out_on)
        bmo_r = bmo_w;                  /* nothing waits for a central that does not listen */
    if (c && !ble_was_conn) {
        ble_ct.links++;
        bsp_reset(&ble_sp);             /* (a new central's clock) */
    }
    if (ble_was_conn && !c)
        ble_release = 1;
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

BLE_API void ble_app_midi_in(uint32_t pkt, uint16_t ts, uint16_t last_ts)
{
    uint32_t cin = pkt & 15u, st = (pkt >> 8) & 0xFFu, now = fm1_ms;
    (void)last_ts;
    if (ble_on && cin >= 4u && cin <= 7u) {     /* SysEx: only a scale/octave tuning is taken (tuning.h, #1795) */
        tun_ble_in(pkt);
        return;
    }
    if (!ble_on || !((cin >= 8u && cin <= 0xEu) || (cin == 0xFu && (st == 0xF8u || (st >= 0xFAu && st <= 0xFCu))) ||
                     (cin == 3u && st == 0xF2u))) {
        ble_ct.in_dropped++;
        return;
    }
    if (bsp_held(pkt)) {                /* clock and transport: spaced by their timestamps, in their order (D-1391) */
        if (bmc_w - bmc_r >= BMC) {
            ble_ct.in_full++;
            return;
        }
        ble_clk_st[bmc_w % BMC] = (uint8_t)st;
        ble_clk_due[bmc_w % BMC] = (uint16_t)(now + bsp_delay(&ble_sp, ts, now));
        RING_PUBLISH();
        bmc_w++;
    } else {                            /* the rest at once */
        if (bmi_w - bmi_r >= BMQ) {
            ble_ct.in_full++;
            return;
        }
        ble_in_q[bmi_w % BMQ] = pkt;
        RING_PUBLISH();
        bmi_w++;
    }
    ble_ct.in_pushed++;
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

static void ble_midi_poll(void)         /* TIMER5, 2 kHz, beside usb_poll: Bluetooth in -> midi_in_q (clock when due) */
{
    uint8_t flush = ble_release;        /* (the link is gone: the clock held plays now) */
    while (bmi_r != bmi_w) {
        uint32_t pkt;
        RING_PUBLISH();
        pkt = ble_in_q[bmi_r % BMQ];
        if (!midi_enqueue(pkt, BLE_SRC))
            return;                     /* the ring is full: the next poll */
        ble_ct.drained++;
        ble_note_seen(pkt);
        RING_PUBLISH();
        bmi_r++;
    }
    while (bmc_r != bmc_w) {
        RING_PUBLISH();
        if (!flush && (int16_t)(uint16_t)(fm1_ms - ble_clk_due[bmc_r % BMC]) < 0)
            break;                      /* not due yet: it and the clock after it */
        if (!midi_enqueue(0xFu | (uint32_t)ble_clk_st[bmc_r % BMC] << 8, BLE_SRC))
            return;
        ble_ct.drained++;
        RING_PUBLISH();
        bmc_r++;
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

/* the first start of this boot (main loop, after the boot is up; D-1383): what the previous run's start left, the VM
 * read, the address, the two vectors attached masked */
static void ble_arm(void)
{
    uint32_t i, h = 0x811C9DC5u, ie, step;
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
    for (i = 0; i < 6u; i++) {          /* FNV-1a over the flash's unique ID, then a step per octet */
        uint32_t k;
        for (k = 0; k < 16u; k++)
            h = (h ^ fl_uid[k] ^ (i << 4)) * 0x01000193u;
        ble_addr[i] = (uint8_t)(h >> 24);
    }
    ble_addr[5] |= 0xC0u;               /* random static (Core Vol 6 Part B 1.3.2.1) */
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

/* main loop, every pass: BLUETOOTH ON saved or chosen starts the radio at the first quiet moment (D-1386; tried every
 * 500 ms, the radio section's check every 5 s while it is missing), OFF stops it */
static const char *ble_row_text(void);
static void ble_poll(void)
{
    static const char *shown;
    const char *t = ble_row_text();
    if (ble_sx_n) {                     /* a tuning a central sent (tuning.h, #1795) */
        (void)mts_frame(ble_sx, ble_sx_n);
        ble_sx_n = 0;
    }
    if (t != shown) {                   /* (GLO > SYSTEM 3/3 on screen: its row shows the new state) */
        shown = t;
        if (page == PAGE_MENU && menu_tab == MT_SYSTEM && menu_page2 == 2u)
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
        fm1_ble_irqs_hold(0);
    }
    if (ble_on || !ble_allowed || ble_gone || ble_skip ||
        fm1_ms - ble_try_ms < (ble_last == BLE_NO_RADIO ? 5000u : 500u))
        return;
    ble_try_ms = fm1_ms;
    ble_last = (uint8_t)ble_set(1);
}

/* the BLUETOOTH row's value (menu.c), at most 10 characters */
static const char *ble_row_text(void)
{
    if (!cfg.bluetooth)
        return "OFF";
    if (ble_gone)
        return "OFF NOW";
    if (ble_skip)
        return "SKIPPED";
    if (ble_on)
        return ble_up && ble_connected() ? "CONNECTED" : "VISIBLE";
    return ble_last == BLE_NO_RADIO ? "NO CONTENT" : "WAITING";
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
    ble_out_on = 0;
    ble_release = 1;                    /* (TIMER5's poll ends the notes a central left on) */
}

static uint32_t ble_put_words(uint8_t *out, const uint32_t *v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < 4u * n; i++)
        out[i] = (uint8_t)(v[i / 4u] >> (8u * (i % 4u)));
    return 4u * n;
}

/* DIAG (tools/m1_link.py ble): 210 the state (flags; the start-up's breadcrumb now, its interrupts, the previous run's;
 * the radio program's ops and groups; its timeouts; the address), 211 start / 212 stop until the next change of the
 * BLUETOOTH row, not saved (both: the answer, the start's us and the measured calibration's results), 213 the MIDI
 * counters, 214 the radio driver's counters and its longest handler (audio nested in it included, ticks; read clears),
 * 215 the central's link-control messages and how links ended (ble_ll.c ble_ll_ctl), the link's interval and
 * supervision timeout, and the incoming spacing (D-1391), 216 the holds the spacing gave, by 8 ms (read clears) */
static uint32_t ble_diag(uint32_t page, uint8_t *out)
{
    uint32_t v[8];
    if (page == 210u) {
        v[0] = (uint32_t)ble_cal | (uint32_t)ble_up << 1 | (uint32_t)ble_on << 2 | (uint32_t)(ble_up && ble_connected()) << 3 |
               (uint32_t)ble_out_on << 4 | (uint32_t)ble_quiet() << 5 | (uint32_t)ble_armed << 6 | (uint32_t)ble_skip << 7 |
               (uint32_t)ble_gone << 8 | (uint32_t)fm1_rf_cal_on << 9 | (uint32_t)ble_allowed << 10 |
               (uint32_t)cfg.bluetooth << 11 | (uint32_t)ble_last << 16;
        v[1] = fm1_ble_bc.now;
        v[2] = fm1_ble_bc.irqs;
        v[3] = fm1_ble_bc.prev;
        v[4] = fm1_ble_rf_stat.ops;
        v[5] = fm1_ble_rf_stat.sections;
        v[6] = fm1_ble_rf_stat.bbp_timeouts | fm1_ble_rf_stat.spi_timeouts << 16;
        v[7] = (uint32_t)ble_addr[0] | (uint32_t)ble_addr[1] << 8 | (uint32_t)ble_addr[4] << 16 | (uint32_t)ble_addr[5] << 24;
        return ble_put_words(out, v, 8);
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
        return ble_put_words(out, v, 8);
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
        return ble_put_words(out, v, 8);
    }
    if (page == 215u) {
        v[0] = ble_ll_ctl.ctl_n;
        v[1] = ble_ll_ctl.upd_n | (uint32_t)ble_ll_ctl.chm_n << 16;
        v[2] = ble_ll_ctl.upd_lead | (uint32_t)ble_ll_ctl.chm_lead << 16;
        v[3] = ble_ll_ctl.lead_min | (uint32_t)ble_ll_ctl.last_op << 16 | (uint32_t)ble_ll_ctl.closes << 24;
        v[4] = ble_ll_ctl.close_reason | (uint32_t)ble_ll_ctl.close_by << 8 | (uint32_t)ble_ll_ctl.close_evt << 16;
        v[5] = ble_ll_ctl.close_since_rx_us;
        v[6] = ble_up ? (uint32_t)ble_ll_interval() | (uint32_t)ble_ll_timeout() << 16 : 0u;
        v[7] = ble_sp.max_delay | (uint32_t)ble_sp.resyncs << 16;
        return ble_put_words(out, v, 8);
    }
    if (page == 216u) {                 /* (the holds' histogram, 16 counts of 16 bits; read clears) */
        memcpy(out, ble_sp.hist, sizeof ble_sp.hist);
        memset(ble_sp.hist, 0, sizeof ble_sp.hist);
        return sizeof ble_sp.hist;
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
    return ble_put_words(out, v, 8);
}
