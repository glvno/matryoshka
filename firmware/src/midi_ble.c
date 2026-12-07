/* SPDX-License-Identifier: GPL-3.0-only */
/* Bluetooth MIDI, the FM-1 as a peripheral only (#594 spike, a rig-only build: D-1372, D-1377). The stack in ble/ and the
 * radio driver in hal/fm1_ble.h, fm1_ble_rf.h are w0ts/optimist at 498a3ae (GPL-3.0-only OR MPL-2.0, taken as
 * GPL-3.0-only); hal/ble_rf_tables.h is the radio's start-up program captured from M-VAVE's stock V15 (D-1372). This file
 * is ours, after Optimist's io/midi/midi_ble.c:
 *   in    the stack decodes a central's BLE-MIDI writes in the BLE interrupts (priority 2, under the audio's 3 and
 *         TIMER5's 4) into USB-MIDI event packets; channel messages, clock and transport wait in ble_in_q (one producer)
 *         until TIMER5's 2 kHz poll moves them into midi_in_q as source 3, where they play as USB's.
 *   out   everything usb.c's midi_out_event sends (the panel's MIDI OUT, CLOCK OUT) also waits in ble_out_q while a
 *         central has the MIDI notifications on; the stack packs it into the next connection event with real
 *         BLE-MIDI timestamps. Nothing is bridged between USB / TRS and BLE.
 *   start nothing Bluetooth runs at boot, in safe mode or in update mode (D-1383): the first request after the boot is up
 *         (DIAG page 216, which reaches the FM-1 over USB, so USB is up) reads the radio trims stock V15 keeps in its VM
 *         (0xE8000, read only; without them the start measures the radio's own calibration, D-1387) and attaches BLE's
 *         two interrupt vectors with the interrupts off and the locked top of RAM opened around the writes
 *         (fm1_guard_unlock_top / _lock_top). Then the
 *         radio starts only while nothing sounds (transport stopped, nothing heard for 2 s, no USB audio stream): its
 *         start-up runs with the interrupts held (as Melodee's port), so the audio, USB and the second core's jobs stop
 *         meanwhile. A start whose interrupts-held part the previous run never finished (the watchdog cut it) leaves the
 *         radio off for this boot (D-1386; a failed boot in the first 30 s is safe mode, where it is off anyway).
 *   update an update session takes ota_dec back: Bluetooth stops first and stays off until the next boot (D-1375).
 *   addr  a random static address made from the flash's unique ID: the same every boot, no record.
 * DIAG pages 210..219 (tools/m1_link.py diag N): the spike's state, the VM trims, start / stop, the counters, a test note,
 * the arrival times of BLE clock. */

#define BLE_DEVICE_NAME "Matryoshka"
#define BLE_DIAG 0
#define BLE_CENTRAL 0
#define BLE_LL_MAX_OCTETS 27u          /* stock's PDU size; data length extension is untested on hardware (Optimist §12) */
#define BLE_LL_TX_RING 256u            /* D-1375: the link layer's state fits ota_dec (640 B) with this ring ... */
#define BLE_ATT_MTU_MAX 122u           /* ... which holds two whole ATT frames (ble_cfg.h); BLE-MIDI's are a few bytes */
#define BLE_MIDI_INITIAL_READ 0

/* RAM (D-1375): the stack's and the driver's zeroed state in the pool, which this build grows by 4 KiB of the main stack
 * (app.ld); the link layer's state (ble_ll_init zeroes it) in the update's ota_dec, which only an update session uses
 * (ota_service decodes its handshakes on the stack); the trims in the .lowram the USB setup log gave up (modular.c) */
#define BLE_MEM ENG_POOL
#define FM1_BLE_MEM ENG_POOL
#define FM1_BLE_PLL_MEM ENG_POOL
struct ble_ll_state;
#define BLE_LL_STATE_AT ((struct ble_ll_state *)(void *)ota_dec)
#include "ble/ble_stack.c"
#include "ble/ble_vm.c"
_Static_assert(sizeof(struct ble_ll_state) <= sizeof ota_dec, "BLE_LL_TX_RING: the link layer's state fits ota_dec (D-1375)");

#define BMQ 16u
enum { BLE_SRC = 3 };                   /* midi_in_source: 1 USB, 2 TRS, 3 BLE */
static uint32_t ble_in_q[BMQ] ENG_POOL, ble_out_q[BMQ] ENG_POOL, ble_out_ms[BMQ] ENG_POOL;
static volatile uint32_t bmi_w, bmi_r, bmo_w, bmo_r;
static volatile uint8_t ble_out_on;     /* a central has the MIDI notifications on */
static volatile uint8_t ble_release;    /* the link is gone or off: end the notes a central left on */
static uint8_t ble_on, ble_up, ble_was_conn;
static uint8_t ble_armed;               /* the trims read and the vectors attached (the first request of this boot) */
static uint8_t ble_skip;                /* the previous run's start never finished: off for this boot (D-1386) */
static uint8_t ble_gone;                /* stopped for an update session: off until the next boot */
static uint8_t ble_held[16][16] ENG_POOL;   /* the notes a central has on, a bit per note per channel (TIMER5's) */
static struct ble_rf_trims ble_trims ENG_LOWRAM;
static struct ble_vm_info ble_vm_seen ENG_POOL;
static uint8_t ble_cal;                 /* the VM held all four trim records */
static uint8_t ble_addr[6];
static struct {
    uint32_t in_pushed, in_dropped, in_full, drained, drained_on, out_queued, out_full, out_sent, links, start_us, start_rc;
} ble_ct ENG_POOL;
#define BLE_CLK_LOG 32u                 /* the TIMER4 time each BLE clock (F8) came in, at the radio and at the drain */
static uint32_t ble_clk_rx[BLE_CLK_LOG] ENG_POOL, ble_clk_dr[BLE_CLK_LOG] ENG_POOL;   /* (read only below the counts) */
static volatile uint32_t ble_clk_n, ble_clk_dn;

BLE_API void ble_app_state(void)        /* the BLE interrupts, or the main loop with them held */
{
    uint8_t c = (uint8_t)ble_connected();
    ble_out_on = (uint8_t)ble_midi_ready();
    if (!ble_out_on)
        bmo_r = bmo_w;                  /* nothing waits for a central that does not listen */
    if (c && !ble_was_conn)
        ble_ct.links++;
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
    uint32_t cin = pkt & 15u, st = (pkt >> 8) & 0xFFu;
    (void)ts, (void)last_ts;
    if (!ble_on || !((cin >= 8u && cin <= 0xEu) || (cin == 0xFu && (st == 0xF8u || (st >= 0xFAu && st <= 0xFCu))) ||
                     (cin == 3u && st == 0xF2u))) {
        ble_ct.in_dropped++;
        return;
    }
    if (st == 0xF8u)
        ble_clk_rx[ble_clk_n++ % BLE_CLK_LOG] = fm1_ticks();
    if (bmi_w - bmi_r >= BMQ) {
        ble_ct.in_full++;
        return;
    }
    ble_in_q[bmi_w % BMQ] = pkt;
    RING_PUBLISH();
    bmi_w++;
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

static void ble_midi_poll(void)         /* TIMER5, 2 kHz, beside usb_poll: BLE in -> midi_in_q */
{
    while (bmi_r != bmi_w) {
        uint32_t pkt;
        RING_PUBLISH();
        pkt = ble_in_q[bmi_r % BMQ];
        if (!midi_enqueue(pkt, BLE_SRC))
            return;                     /* the ring is full: the next poll */
        if (((pkt >> 8) & 0xFFu) == 0xF8u)
            ble_clk_dr[ble_clk_dn++ % BLE_CLK_LOG] = fm1_ticks();
        ble_ct.drained++;
        if (((pkt >> 8) & 0xF0u) == 0x90u && (pkt >> 24))
            ble_ct.drained_on++;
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

/* the first request of this boot (DIAG 216, main loop, after USB and the boot are up; D-1383): what the previous run's
 * start left, the VM read, the address, the two vectors attached masked */
static void ble_arm(void)
{
    uint32_t i, h = 0x811C9DC5u, ie, step;
    fm1_ble_crumb_boot();               /* (the crumb survives a warm reset: the previous run's last step -> prev) */
    step = fm1_ble_bc.prev >> 16 & 0xFFu;
    ble_skip = (uint8_t)(fm1_ble_bc.prev && step >= FM1_BLE_STEP_STACK_INIT && step < FM1_BLE_STEP_STARTED);
    ble_cal = (uint8_t)ble_vm_scan(ble_vm_rd, 0, &ble_vm_seen, &ble_trims, 0, 0);
    if (!ble_cal) {                     /* no stock trims (D-1387): the start measures record 187 (hal/fm1_rf_cal.h, about
                                         * 160 ms inside the interrupts-held start), RAM only; 106 / 107 / 108 are the SDK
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

/* main loop: 0 on, 1 already on, (2 unused: no trims now measures them, D-1387), 3 not quiet, 4 the previous start
 * never finished (off for this boot),
 * 5 not now (the boot not up, safe mode or update mode), 6 stopped for an update (off until the next boot). may: the
 * boot is up and not in safe mode (main.c m1_diag; update mode never serves DIAG) */
static int ble_set(int on, int may)
{
    if (!on) {
        if (!ble_up || !ble_on)
            return 1;
        fm1_ble_irqs_hold(1);
        ble_on = 0;
        ble_enable(0);
        ble_release = 1;
        fm1_ble_irqs_hold(0);
        return 0;
    }
    if (ble_gone)
        return 6;
    if (!may)
        return 5;
    if (ble_up && ble_on)
        return 1;
    if (!ble_armed)
        ble_arm();
    if (ble_skip)
        return 4;
    if (!ble_up) {
        uint32_t ie, t;
        if (!ble_quiet())
            return 3;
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
    return 0;
}

/* main.c host_poll, before an update session: the session decodes into ota_dec, the link layer's state (D-1375). The
 * link ends, the interrupts stay masked, and Bluetooth stays off until the next boot (a session that commits restarts) */
static void ble_ota_stop(void)
{
    if (!ble_up)
        return;
    fm1_ble_irqs_hold(1);
    ble_enable(0);
    ble_on = ble_up = 0;
    ble_out_on = 0;
    ble_release = 1;                    /* (TIMER5's poll ends the notes a central left on) */
    ble_gone = 1;
}

static uint32_t ble_put_words(uint8_t *out, const uint32_t *v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < 4u * n; i++)
        out[i] = (uint8_t)(v[i / 4u] >> (8u * (i % 4u)));
    return 4u * n;
}

/* DIAG 210 state, 211..214 the trims used (97 B: the VM's, or with the measured calibration the SDK's 106..108 and a
 * zero 187), 215 the VM scan, 216 start, 217 stop (both also report the measured calibration), 218 the counters, 219 a
 * test note on / off (out: USB and BLE as the panel's), 220 the BLE clock log's counts, 221..228 its slots 4 a page (the
 * radio's time, the drain's, TIMER4 ticks). may: ble_set's */
static uint32_t ble_diag(uint32_t page, uint8_t *out, int may)
{
    uint32_t v[8], i;
    if (page == 210u) {
        v[0] = (uint32_t)ble_cal | (uint32_t)ble_up << 1 | (uint32_t)ble_on << 2 | (uint32_t)(ble_up && ble_connected()) << 3 |
               (uint32_t)ble_out_on << 4 | (uint32_t)ble_quiet() << 5 | (uint32_t)ble_armed << 6 | (uint32_t)ble_skip << 7 |
               (uint32_t)ble_gone << 8 | (uint32_t)fm1_rf_cal_on << 9;
        v[1] = fm1_ble_bc.now;
        v[2] = fm1_ble_bc.irqs;
        v[3] = fm1_ble_bc.prev;
        v[4] = fm1_ble_rf_stat.ops;
        v[5] = fm1_ble_rf_stat.sections;
        v[6] = fm1_ble_rf_stat.bbp_timeouts | fm1_ble_rf_stat.spi_timeouts << 16;
        v[7] = (uint32_t)ble_addr[0] | (uint32_t)ble_addr[1] << 8 | (uint32_t)ble_addr[4] << 16 | (uint32_t)ble_addr[5] << 24;
        return ble_put_words(out, v, 8);
    }
    if (page >= 211u && page <= 214u) {
        uint32_t off = (page - 211u) * 32u, n = BLE_RF_TRIMS_SIZE > off ? BLE_RF_TRIMS_SIZE - off : 0u;
        n = n > 32u ? 32u : n;
        for (i = 0; i < n; i++)
            out[i] = ((const uint8_t *)&ble_trims)[off + i];
        return n;
    }
    if (page == 215u) {
        v[0] = ble_vm_seen.area;
        v[1] = ble_vm_seen.size;
        v[2] = ble_vm_seen.end;
        v[3] = ble_vm_seen.nrec | (uint32_t)ble_vm_seen.have << 16 | (uint32_t)ble_vm_seen.ok187 << 24;
        v[4] = ble_vm_seen.wrong_len | (uint32_t)ble_vm_seen.read_err << 8;
        v[5] = fm1_ble_rf_stat.scan_found | (uint32_t)fm1_ble_rf_stat.scan_band << 8 | (uint32_t)fm1_ble_rf_stat.scan_steps << 16 |
               (uint32_t)fm1_ble_rf_stat.burst << 24;
        v[6] = fm1_ble_rf_stat.lut_words | fm1_ble_rf_stat.trims << 16;
        v[7] = fm1_ble_rf_stat.skipped | (uint32_t)fm1_ble_rf_stat.bad_op << 16 | (uint32_t)fm1_ble_rf_stat.section << 24;
        return ble_put_words(out, v, 8);
    }
    if (page == 216u || page == 217u) {
        ble_ct.start_rc = (uint32_t)ble_set(page == 216u, may);
        v[0] = ble_ct.start_rc;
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
    if (page == 218u) {
        v[0] = ble_ct.in_pushed;
        v[1] = ble_ct.in_dropped;
        v[2] = ble_ct.in_full;
        v[3] = ble_ct.drained;
        v[4] = ble_ct.drained_on;
        v[5] = ble_ct.out_queued;
        v[6] = ble_ct.out_full;
        v[7] = ble_ct.out_sent;
        return ble_put_words(out, v, 8);
    }
    if (page == 219u) {                 /* a note on, 100 ms later its off, as the panel's MIDI OUT would send them */
        uint32_t t0 = fm1_ms;
        midi_out_event(9u | 0x90u << 8 | 60u << 16 | 100u << 24);
        while (fm1_ms - t0 < 100u)
            fm1_wdt_feed();
        midi_out_event(8u | 0x80u << 8 | 60u << 16);
        v[0] = ble_ct.links;
        v[1] = bmo_w - bmo_r;
        return ble_put_words(out, v, 2);
    }
    if (page == 220u) {
        v[0] = ble_clk_n;
        v[1] = ble_clk_dn;
        v[2] = fm1_ticks();
        v[3] = FM1_TICKS_PER_US;
        v[4] = ble_ct.links;
        v[5] = ble_ct.start_us;
        v[6] = (uint32_t)fm1_ble_rf_stat.ran | (uint32_t)ble_ct.start_rc << 8;
        v[7] = (uint32_t)(ble_up ? ble_ll_interval() : 0u) | (uint32_t)(ble_up ? ble_att_mtu() : 0u) << 16;
        return ble_put_words(out, v, 8);
    }
    if (page == 229u) {                 /* the driver's counters; its longest handler (audio nested in it included), ticks */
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
    if (page >= 221u && page <= 228u) {
        uint32_t k = (page - 221u) * 4u;
        for (i = 0; i < 4u; i++) {
            v[2u * i] = ble_clk_rx[k + i];
            v[2u * i + 1u] = ble_clk_dr[k + i];
        }
        return ble_put_words(out, v, 8);
    }
    return 0;
}
