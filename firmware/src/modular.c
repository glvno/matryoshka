/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Modified for Modular-1 (morgulbrut) and Matryoshka (glvno). */
/* Matryoshka firmware: one compilation unit (the HAL is header-only). Boots on Felucca's HAL, shows its
 * identity on the LCD, plays a sine on MIDI notes, and keeps Felucca's USB-MIDI + OTA path so it can be re-flashed. */

#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_7000000"  /* package identity (build.py: the .fwsc marker string): FM-1_7MMmmpp, 7000000 dev / CI */
#endif
#ifndef FELUCCA_VERSION
#define FELUCCA_VERSION "v1.49.0-DEV"
#endif
#define FELUCCA_FLASH 1
#define FELUCCA_OTA 1
#define FELUCCA_OTA_DRYRUN 0
#define FELUCCA_CDC 0
#ifndef FELUCCA_UAC
#define FELUCCA_UAC 1            /* USB audio out (UAC1 recording device, 44.1 kHz 16-bit stereo; usb.c); FELUCCA_UAC=0 builds without */
#endif
#ifndef FELUCCA_UAC_48K
#define FELUCCA_UAC_48K 0        /* 48 kHz needs Felucca's resampler table uac_fir.h, not in this repo */
#endif
#if FELUCCA_UAC_48K
#error "FELUCCA_UAC_48K needs uac_fir.h (not in this repo)"
#endif
#ifndef FELUCCA_UAC_TONE
#define FELUCCA_UAC_TONE 0
#endif
#define FELUCCA_UAC_RETURN (FELUCCA_UAC && !FELUCCA_CDC)
#define UAC_IN_SHIFT 8           /* the I2S words carry 24 bit in the low bits (audio.c): >> 8 for the 16-bit stream */
#ifndef M1_BENCH
#define M1_BENCH 0               /* the CPU benchmark (bench.c, DIAG pages 178..; #950): tools/build.py with M1_BENCH=1 */
#endif

#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
static volatile uint32_t fm1_ms;                   /* milliseconds since boot (TIMER5 ISR) */
static volatile uint32_t eng_halves;               /* the audio halves rendered since boot (audio.c's, declared there too):
                                                    * with fm1_ms, when fm1_cpu1.h's bar was set (#1702) */
#include "fm1_cpu1.h"          /* the second core (#271: main.c starts and checks it; engine.c render_split hands it parts) */
#include "fm1_timer.h"
#define FM1_TICK_SPLIT_ARM(ticks) fm1_timer2_once(ticks)   /* a split dim pulse ends in TIMER2 (#803; main.c fm1_timer2_irq) */
#include "fm1_input.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#define FL_READ_UID 1
#define FL_UID_MEM __attribute__((section(".pool")))
#define FL_STATUS_RAM 0                         /* (no caller here: its .ram_text is room for other RAM code, #725) */
#include "fm1_flash.h"
#include "fm1_flash_step.h"                     /* the store's writes in steps the interrupts run between (#656) */
#include "fm1_clock.h"                          /* the CPU clock and the rails, read only (#735, DIAG page 131) */
#include "fm1_power.h"                          /* the stock V15 supply setup at boot (#735, Melodee's; main.c fm1_cstart) */
#include "fm1_lcd_hw.h"
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")

#include "bootguard.h"
bootguard_t bootguard __attribute__((section(".noinit")));   /* (sealed against another firmware's .noinit, #1775) */

#include "libc.c"
#include "div64.c"           /* 64-bit division in 32-bit steps, ahead of libcompiler-rt.a in the link */
#define SCR_POOL __attribute__((section(".pool")))   /* screen_text.h: the texts on the screen, as text (#291) */
#include "lcd.c"
#include "font5x7.c"
#define FONT_AREA 1          /* the type's larger sizes from the font area, outside the firmware (#602, font_area.c) */
#include "font_bc.c"
#define ENG_POOL __attribute__((section(".pool")))
#define ENG_LOWRAM __attribute__((section(".lowram")))   /* app.ld: the SRAM below the RAM region (#273) */
#define ENG_NOINIT __attribute__((section(".noinit")))   /* app.ld: not cleared at boot */
#define ENG_LANE_HOOKS 1           /* #271, #802: engine.c hands lane 1 of its schedule to the second core (fm1_cpu1.h) */
#define BT_POOL ENG_POOL
#include "blk_time.h"              /* the block's time, measured (#802, #803: DIAG pages 132..139) */
#define ENG_TMARK(k) (bt_eng[k] = fm1_ticks(), (k) == 0 && mt_on ? mt_block(E.nmod) : (void)0)
static volatile uint32_t ld_t[11] BT_POOL __attribute__((used));   /* the last patch load's phase marks (#1552: engine.c
                                                                     * LM_*), ticks: read only by the emulator, by symbol
                                                                     * (m1emu cpu --loadtime), so never optimized out */
#define ENG_LMARK(k) (ld_t[k] = fm1_ticks())
#define ENG_LANE_PUT(p, x) fm1_cpu1_put((p), (x))                 /* a lane's progress, across the cores (#802) */
#define ENG_LANE_GET(p) fm1_cpu1_get(p)
#define ENG_LANE_NOW() fm1_ticks()                       /* core 0's waits inside the job count as its waits (BT_WAIT) */
#define ENG_LANE_WAITED(t0) (bt_wait += fm1_ticks() - (t0))
/* One 1 KiB bank per lane, no shared writes. Keep every 24 MHz tick. A counter whose upper word
 * reaches 229 (625 ms of work) takes one of 27 wider slots; the byte then names that slot. Thus
 * even a fully busy lane fits 17 s. Report exhaustion rather than returning a wrapped measurement.
 * tools/emu/src/cpu.rs also reads this layout, including trailing modules that never ran. */
#define MT_MODULES 320u
#define MT_WIDE 27u
#define MT_DIRECT (256u - MT_WIDE)
typedef struct {
    uint16_t lo[MT_MODULES];
    uint8_t hi[MT_MODULES];
    uint16_t wide[MT_WIDE], used;
    volatile uint16_t count, pending;
    volatile uint32_t value;
} mt_lane_t;
_Static_assert(sizeof(mt_lane_t) == 1024u, "module timer bank");
static uint8_t mt_on;
static uint32_t mt_blocks ENG_NOINIT;
static mt_lane_t mt_lane0 ENG_POOL, mt_lane1;

static void mt_block(uint32_t count)
{
    mt_lane0.count = (uint16_t)count;
    if (mt_blocks == UINT32_MAX)
        mt_lane0.used = MT_WIDE + 1u;
    else
        mt_blocks++;
}

static uint32_t mt_sum(const mt_lane_t *p, uint32_t m)
{
    uint32_t h = p->hi[m];
    return p->lo[m] | (h < MT_DIRECT ? h : (uint32_t)p->wide[h - MT_DIRECT]) << 16;
}

static __attribute__((noinline)) void mt_add(mt_lane_t *p, uint32_t m, uint32_t ticks)
{
    uint32_t h, sum;
    if (!mt_blocks)                  /* emulator armed mid-item: wait for the first block start */
        return;
    if (ticks < 65536u - p->lo[m]) {
        p->lo[m] += (uint16_t)ticks;
        return;
    }
    h = p->hi[m];
    sum = mt_sum(p, m) + ticks;
    if (sum < ticks || (h < MT_DIRECT && (sum >> 16) >= MT_DIRECT && p->used >= MT_WIDE)) {
        p->used = MT_WIDE + 1u;
        return;
    }
    /* The emulator can stop between the stores of a carry. Publish the complete sum until done. */
    p->value = sum;
    p->pending = (uint16_t)(m + 1u);
    RING_PUBLISH();
    p->lo[m] = (uint16_t)sum;
    if ((sum >> 16) < MT_DIRECT)
        p->hi[m] = (uint8_t)(sum >> 16);
    else {
        if (h < MT_DIRECT) {
            h = MT_DIRECT + p->used++;
            p->hi[m] = (uint8_t)h;
        }
        p->wide[h - MT_DIRECT] = (uint16_t)(sum >> 16);
    }
    RING_PUBLISH();
    p->pending = 0;
}
#define ENG_ITEM_TIMED() mt_on
#define ENG_ITEM_BEGIN() (mt_on ? fm1_ticks() : 0u)
#define MT_END(nd, lane, t0) do { if (mt_on) { uint32_t mt_m = (uint32_t)((nd) - E.node); \
    mt_add((lane) ? &mt_lane1 : &mt_lane0, mt_m, fm1_ticks() - (t0)); } } while (0)
#define ENG_ITEM_END(nd, it, t0) MT_END(nd, IT_LANE(nd, it), t0)
#define ENG_KERNEL_END(nd, it, slot, t0) MT_END(nd, (slot) >= sch.n[0], t0)
static uint8_t lanes_off;                  /* DIAG pages 110 / 111 (tools/m1_link.py cores split off / on): core 0 renders every part (to measure) */
static uint32_t lane_t0;                   /* when the last job was handed over (eng_lane_poll) */
static void bt_parts(uint32_t group);      /* (after engine.c; the actual segment, interpreted or compiled) */
/* Waiting for an interrupted self-test is not part of a normal hand-off. */
static __attribute__((noinline)) int lane_wait_test(void) { return fm1_cpu1_wait(); }
static int eng_lane_run(void (*fn)(uint32_t), uint32_t arg)
{
    uint32_t t = bt_hand_begin();
    int took = 0;
    if (!(lanes_off || (fm1_cpu1_busy() && lane_wait_test() != 0))) {  /* the main loop's self-test first, if this */
        bt_c1_fn = fn;                                                  /* interrupt came between its hand-off and its */
        took = fm1_cpu1_run(bt_c1_job, arg);                            /* wait; fn runs inside bt_c1_job (timed) */
    }
    bt_handed(t, took);
    lane_t0 = t;
    if (took)
        bt_parts(arg);
    return took;
}
static int eng_lane_poll(void)             /* 1 done, 0 working, -1 given up (held, barred): core 0 renders the lane */
{
    return fm1_cpu1_poll(lane_t0);
}
static int eng_lane_wait(void)             /* -1: given up (held, barred): core 0 renders the lane */
{
    uint32_t t = fm1_ticks();
    int rc = fm1_cpu1_wait();
    bt_waited(t, rc);
    return rc;
}
static const uint8_t *smp_xip_piece(uint32_t n, uint32_t k);   /* samplestore.c: the Sampler's pieces in place (D-1620) */
#define ENG_SMP_PIECE(num, k) smp_xip_piece(num, k)
#include "engine.c"
_Static_assert(ENG_MAX_MODULES <= MT_MODULES, "module timer coverage");
static void bt_parts(uint32_t arg)         /* the awake items handed over, per lane: the schedule's (#802), or a poly */
{                                          /* segment's of group `arg` (render_split: the even parts on core 0) */
    uint32_t v;
#if ENG_SCHED
    if (sch.on) {
        bt.parts[0] += sch_woke(0u);
        bt.parts[1] += sch_woke(1u);
        return;
    }
#endif
    for (v = 0; v < E.grp[arg].parts; v++)
        if (!E.pv[E.grp[arg].pv0 + v].skip)
            bt.parts[v & 1u]++;
}
#define FELUCCA_DEVICE_IDENTITY 1
#define DI_LOCK() fm1__lock()
#define DI_UNLOCK(k) fm1__unlock(k)
#define DEVICE_IDENTITY_COMMIT() di_usb_commit()
#include "device_identity.h"
#include "audio.c"
#define UR_MEM ENG_LOWRAM
#define UR_DIAG_MEM ENG_NOINIT      /* usb_return.h: the counters of #1702 (main.c zeroes them at boot) */
#define UR_DMA_MEM ENG_POOL
#define USB_LOG_STATE_MEM ENG_POOL
#define USB_LOG_MEM ENG_LOWRAM      /* usb.c: the USB setup log (#535), 1,092 B (#725) */
static void ble_midi_out(uint32_t pkt);   /* midi_ble.c: what usb.c's midi_out_event sends goes to a Bluetooth central too */
#define MIDI_OUT_TAP ble_midi_out
#include "usb.c"
#include "midi_uart.c"
#include "storage_hw.c"
#include "ota.c"
#include "ota_hw.c"
static int m1_device_settings(const uint8_t *p, uint32_t n, uint8_t *out);
static int m1_master_eq(const uint8_t *p, uint32_t n, uint8_t *out);   /* main.c: GLO > SOUND > EQ over the link (#1107) */
static void m1_palette(const uint8_t *d, uint32_t len);       /* palette.c: the link's PALETTE command (#1196) */
static int m1_apply(const uint8_t *patch, uint32_t len);       /* main.c: the hooks proto.c needs */
#define CIN_LOG_RING ((cin_ent_t *)ota_buf.words)   /* clock_in.h: the MIDI clock-in log in ota_stage's 2 KiB (#870) */
static int m1_store(const uint8_t *patch, uint32_t len);
static int m1_flash_ok(void);
static void m1_send(const uint8_t *f, uint32_t n);
static int m1_slot_write(uint32_t slot, const char *name, const uint8_t *p, uint32_t len);
static int m1_slot_erase(uint32_t slot);
static int m1_slot_info(uint32_t slot, char *name, uint32_t *len, uint8_t *format);
static const uint8_t *m1_slot_get(uint32_t slot, uint32_t mode, uint32_t off, uint32_t *len);   /* main.c: SLOT_GET (#1202 P2) */
static void m1_slot_back(void);
static uint32_t m1_diag(uint32_t page, uint8_t *out);          /* main.c: the DIAG command's pages */
static uint32_t diag_words(uint8_t *out, const uint32_t *v, uint32_t n);   /* main.c: n words as a page's bytes */
static void m1_ui_changed(void);                               /* main.c: a live edit changed what the LCD shows */
static void m1_ui_rows(void);                                  /* main.c: a live parameter changed: the rows */
static void m1_preset_live(uint32_t dev, int begin, const char *name);   /* pages_ui.c: the editor's PRESET_LIVE (#1545) */
static uint32_t m1_preset_load(uint32_t dev, uint32_t key, const char *name);   /* pages_ui.c: the editor's PRESET_LOAD (D-1698) */
static void m1_transport(int run);                             /* main.c: the editor's TRANSPORT command (PLAY) */
static void m1_focus(uint32_t dev, uint32_t pg);               /* main.c: the editor's FOCUS command (a device page) */
static void m1_live(uint32_t paused);                          /* live.c: the editor's LIVE command (it drives the FM-1; paused: its patch is a sandbox patch) */
static int m1_midi_out(void);                                  /* main.c: GLO > MIDI > NOTES > MIDI OUT (INFO says it) */
static uint32_t m1_panel_flags(void);                          /* main.c: INFO's flags bits 3 (EDITOR at IGNORE, #702) and 4 (MODERN, #552) */
static uint32_t m1_one_core(void);                             /* main.c: why the second core is barred (INFO byte 28, #1702) */
#include "sandbox_msg.h"
static void m1_sandbox(const sb_page_t *s);                    /* sandbox_ui.c: the editor's page in sandbox mode */
static int m1_test_key(uint32_t id, int down);                 /* main.c: the device test mode (#291) */
static int m1_test_turn(uint32_t enc, int32_t clicks);
static uint32_t m1_test_screen(uint32_t k, uint8_t *out);
static uint32_t m1_test_peak(void);
static void m1_tempo(uint32_t patch, uint32_t bpm, uint32_t meter);   /* main.c: the editor set the global tempo (D-907) and time signature (#1011) */
static void m1_arms(eng_mset_t mask);                         /* main.c: the editor's armed set (#191) */
static void m1_pat_load(void);                                /* patlink.c: the pattern store (#901), the hooks proto.c needs */
static uint64_t m1_pat_clean(void);
static int m1_pat_spill(uint32_t from);                       /* patlink.c: the patterns from..64 into the store (#1199, #1292) */
static int m1_pat_back(uint32_t mod);                         /* patlink.c: a track's pattern 1 back from its clean link (#1292) */
static void m1_patch_full(void);                              /* main.c: an edit the patch had no room for (#1199) */
static const char *m1_patch_name(void);                       /* main.c: the running patch's name (the stored patterns') */
static void m1_pat_info(uint8_t *p);
static uint32_t m1_pat_list(uint32_t after, uint8_t *e);
static const uint8_t *m1_pat_get(uint32_t id, uint32_t *len);
static uint32_t m1_pat_put(uint32_t *id, const char *name, const uint8_t *p, uint32_t len);
static uint32_t m1_pat_del(uint32_t id, uint32_t force, uint32_t *count);
static uint32_t m1_fact_info(uint8_t *out);                   /* factory.c: the factory region (#915), the hooks proto.c needs */
static uint32_t m1_fact_begin(void);
static uint32_t m1_fact_write(uint32_t s, uint32_t off, const uint8_t *p, uint32_t n);
static int m1_fact_sum(uint32_t s, uint32_t *crc);
static int m1_fact_read(uint32_t off, uint8_t *p, uint32_t n);
static uint32_t m1_fact_commit(const uint8_t *h);
#include "palette.h"              /* the palette (#1196): palette.c (main.c), pal_ui.c, panel.c, proto.c, ui.c's NEXT bar */
static void m1_font_info(uint8_t *p);                         /* font_area.c: the font area (#602), the hooks proto.c needs */
static uint32_t m1_font_begin(void);
static uint32_t m1_font_write(uint32_t s, uint32_t off, const uint8_t *p, uint32_t n);
static int m1_font_sum(uint32_t s, uint32_t *crc);
static uint32_t m1_font_commit(const uint8_t *h);
static void m1_font_changed(void);                            /* main.c: the font area changed: the screen drawn again */
static uint32_t m1_fx_count(void);                            /* main.c: EFFECTS, the effect definitions (#1546, drawer.c) */
static uint32_t m1_fx_entry(uint32_t k, uint8_t *out);
static uint32_t m1_fx_put(uint32_t structure, uint32_t total, uint32_t off, const uint8_t *p, uint32_t n);
#include "tempo_glo.h"            /* the global tempo (D-907): proto.c, menu.c, main.c */
#include "pad_map.h"              /* the global pad map (#1067): proto.c's PADS, ui.c's FACTORY RESET, midi_learn.c, main.c */
#define M1_SAMPLES 1           /* the stored samples' link commands (smp_link.c, D-1614) */
#if FM1_LAYOUT
#define M1_INSTRUMENTS 1
#endif
#include "proto.c"
#if FELUCCA_OTA
/* usb.c's frame holds the longest frame proto.c's m1_handle and ota.c's ota_take accept: (8 M + 7) / 7 wire bytes is the
 * most that decode (8 wire bytes carry 7) to at most M bytes, M their buffer's size; a longer frame is not taken (sx_lost) */
_Static_assert(sizeof sx_frame >= 4u + (8u * M1_RX_MAX + 7u) / 7u && sizeof sx_frame >= (8u * OTA_FRAME_MAX + 7u) / 7u,
               "sx_frame holds every frame a handler takes");
#endif
#define FC_MEM ENG_NOINIT      /* factory.c: its headers and merged list (fc_scan sets them first) */
#include "factory.c"           /* the factory content: the firmware tier and the factory region (#915) */
#include "font_area.c"         /* the type's larger sizes in their own flash sectors (#602) */
#include "slotstore.c"
#include "patstore.c"          /* the pattern store in the bank's last 4 sectors (#901; slotstore.c pt_claim hands them over) */
_Static_assert(PT_MAX == M1_PATTERN_MAX, "PAT_PUT and the pattern store agree");
#include "samplestore.c"       /* stored samples: pieces in the bank's slots (D-1600 .. D-1606) */
#include "smp_link.c"          /* their link commands and the engine's table of them (D-1613, D-1614) */
#include "patlink.c"           /* the pattern store's glue: the payloads, the running patch's links (#901) */
#include "presetstore.c"
#ifdef M1_INSTRUMENTS
#include "instrument_store.h"
#include "instrument_link.h"
#endif
#if M1_BENCH
#include "bench.c"
#endif
#define UI_POOL __attribute__((section(".pool")))
#include "ui.c"
#if FM1_LAYOUT
#include "mt_api.h"
#endif
#include "pages_ui.c"
#include "sandbox_ui.c"
static const uint8_t *pages_src(uint32_t *len) { *len = m1_cur_len; return m1_cur_len ? m1_cur : 0; }
static uint32_t pages_capacity(void) { return sizeof m1_cur; }
static uint32_t pages_gen(void) { return m1_gen; }
#include "midi_learn.c"      /* MIDI learn (#1067): the learned controls move their rows; GLO > MIDI > LEARN, the pad map on MIDI > PADS */
#include "tuning.h"          /* the global tuning (#1795): GLO > SOUND > TUNING > TUNING, MIDI Tuning Standard in and out */
#include "midi_ble.c"        /* Bluetooth MIDI (#594, D-1372) and FM-1 LINK (#595): GLO > LINK > CONNECTIONS */
#include "menu.c"
#include "clock_out.h"       /* MIDI clock out (#473): the audio ISR times the ticks, the 2 kHz timer sends them */
#include "seq_ui.c"
#include "splash.c"
#include "help_ui.c"         /* the controls sheet and the quick start (#450) */
#include "pal_ui.c"          /* the palette's overview and its keys' taps (#1196) */
#include "held_ui.c"         /* the held layers (D-1900): a button held alone a moment shows its combinations */
#define M1_KEYS_NOW          /* panel.c reports its key edges to the editor (main.c m1_keys_now, #549) */
#include "panel.c"
#include "main.c"
#ifdef M1_INSTRUMENTS
static int m1_ins_busy(void)
{
    return !flash_ok || eng_transport_running() || seq_rec || song_rec || sr_on || editor_live() ||
           drw_len || pal_next != PAL_NONE || mt_pending != -2 || fc_writing || smp_w_num;
}
#endif
