/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The LCD's frame: the top bar, messages, and which page shows. Page 0 is the device page (pages_ui.c), the others the
 * menu (menu.c) and the SEQ page (seq_ui.c). The colours are the editor's dark theme (style.css):
 * night paper, ivory ink, the coral accent. */
#define C_BG 0x10E4u                            /* night */
#define C_FG 0xFFBDu                            /* ivory */
#define C_ACC 0xE3ABu                           /* the accent: coral */
#define C_DIM 0x9CF2u
#define C_RED 0xE249u
#define C_TRACK 0x2145u                         /* a bar's empty part, a hot row (the panel colour) */
#define C_HINT 0x6B6Du                          /* hint lines */

/* shorter calls for the screen's code, the same drawing: lcd_fill in the night colour (C_BG) passes no colour (its fifth
 * argument goes on the stack), with another constant colour and a constant height both in one argument; text_bc passes
 * its two colours as one argument */
static __attribute__((noinline)) void lcd_fill_bg(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { lcd_fill(x, y, w, h, C_BG); }
static __attribute__((noinline)) void lcd_fill_hc(uint32_t x, uint32_t y, uint32_t w, uint32_t hc)
{
    lcd_fill(x, y, w, hc & 0xFFFFu, (uint16_t)(hc >> 16));
}
#define lcd_fill(x, y, w, h, c) (__builtin_constant_p(c) && (c) == C_BG ? lcd_fill_bg((x), (y), (w), (h)) \
                                 : __builtin_constant_p(c) && __builtin_constant_p(h) && (h) < 65536u \
                                 ? lcd_fill_hc((x), (y), (w), (uint32_t)(h) | (uint32_t)(uint16_t)(c) << 16) \
                                 : (lcd_fill)((x), (y), (w), (h), (c)))
static __attribute__((noinline)) uint32_t text_bc2(const font_t *f, uint32_t x, uint32_t y, const char *s, uint32_t fgbg, uint32_t field,
                                                   uint32_t align)
{
    return text_bcn(f, x, y, s, -1, (uint16_t)fgbg, (uint16_t)(fgbg >> 16), field, align);
}
/* Fixed columns: pack x, field, alignment and font (S or M), low byte first. With y, text and the colours that's
 * four register arguments. For variable columns the common small, left-aligned labels still need only one stack
 * argument. Never narrow a variable or an out-of-range constant: text_bcn handles clipping and returns the width. */
static __attribute__((noinline)) uint32_t text_box(uint32_t box, uint32_t y, const char *s, uint32_t fgbg)
{
    return text_bcn(box >> 24 ? &FONT_M : &FONT_S, (uint8_t)box, y, s, -1, (uint16_t)fgbg, (uint16_t)(fgbg >> 16),
                    (uint8_t)(box >> 8), (uint8_t)(box >> 16));
}
static __attribute__((noinline)) uint32_t text_sl(uint32_t x, uint32_t y, const char *s, uint32_t fgbg, uint32_t field)
{
    return text_bcn(&FONT_S, x, y, s, -1, (uint16_t)fgbg, (uint16_t)(fgbg >> 16), field, TA_LEFT);
}
#define UI_BYTE(v) (__builtin_constant_p(v) && (uint32_t)(v) < 256u)
#define UI_FONT(f, name) (__builtin_constant_p((f) == &(name)) && (f) == &(name))
#define UI_PAIR(fg, bg) ((uint32_t)(uint16_t)(fg) | (uint32_t)(uint16_t)(bg) << 16)
#define text_bc(f, x, y, s, fg, bg, field, align) \
    (UI_BYTE(x) && UI_BYTE(field) && UI_BYTE(align) && (UI_FONT(f, FONT_S) || UI_FONT(f, FONT_M)) \
     ? text_box((uint32_t)(x) | (uint32_t)(field) << 8 | (uint32_t)(align) << 16 | (uint32_t)UI_FONT(f, FONT_M) << 24, \
                (y), (s), UI_PAIR(fg, bg)) \
     : UI_FONT(f, FONT_S) && __builtin_constant_p(align) && (align) == TA_LEFT \
     ? text_sl((x), (y), (s), UI_PAIR(fg, bg), (field)) \
     : text_bc2((f), (x), (y), (s), UI_PAIR(fg, bg), (field), (align)))

#include "messages.h"                           /* the bar's, the toasts' and the footer's words */

/* the panel state of the patch: the preset in the list, the module the knobs act on (SELECT turns it), its load error and name */
static uint32_t cur_preset, sel;
static int load_err;
static const char *patch_label;
#define PAGE_MENU 5u                            /* GLO: the settings menu (menu.c, #395), in areas of pages (#1861): the pages
                                                 * of settings are drawn as a device page (pages_ui.c menu_rows_page); INFO
                                                 * and GUIDE are a list and a text under the area's header */
#define PAGE_ENV 9u                             /* ENV: the environment (#197, pages_ui.c env_draw); MODERN: TRACKS */
static uint8_t page;                            /* 0: the device page, 5 the menu (6, GLO's own page, went into it: #395), 8 the SEQ page, 9 the environment,
                                                 * 11 the SONG page (seq_ui.c); (7, the legend, is gone: #114; 10, the preset list, too: #395) */
static void seq_bar(void);
static void seq_draw(int full);
static void seq_frame(int whole, int foot);
static void song_bar(void);                     /* the SONG page (seq_ui.c, #375) */
static void song_draw(int full);
static uint8_t booting = 1;                     /* the loading screen is up (main.c boot_step): the pages stay unseen */
static uint8_t sb_on;                           /* sandbox mode (sandbox_ui.c): the device page shows the editor's page instead */
static void sandbox_draw(int full);
static void sandbox_bar(void);

/* the settings' rows (menu.c; the menu's pages show them as device pages: pages_ui.c menu_rows_page) */
#include "device_identity.h"
enum { MR_LEDS, MR_ACCEL, MR_CIN, MR_CH, MR_CLOCK, MR_MOUT, MR_VERSION, MR_CPU, MR_PEAK, MR_SLOTS, MR_BATT, MR_UPDATE, MR_DEFAULTS, MR_QUICK, MR_TEMPO,
       MR_CLKOUT, MR_OUTPUT, MR_CORES, MR_EDITOR, MR_OUT35, MR_USB_RETURN, MR_DEVICE_NAME, MR_METER, MR_EQ_LOW, MR_EQ_MID, MR_EQ_HIGH,
       MR_EQ_FREQ, MR_TIN, MR_TOUT, MR_LEARN, MR_MAPS, MR_MAP_CLEAR, MR_PADS_ON, MR_PAD_ROW, MR_PAD_CLEAR, MR_PADS_CLEAR, MR_CLK_DELAY,
       MR_MPE, MR_VEL_LEVEL, MR_QUANT, MR_LIMITER, MR_BLUETOOTH, MR_ROW_PREVIEW, MR_TUNING, MR_TUN_OUT, MR_CLICK, MR_LINK, MR_FORGET,
       MR_SYNC, MR_SYNC_GROUP, MR_SYNC_START, MR_ASK, MR_BPM, MR_SWING_NOTE, MR_CLEAR_ALL, MR_COUNT };   /* (MR_ASK:
                                         * ASK TO SAVE, D-908; MR_BPM: the tempo alone, MODERN's TIME >
                                         * TEMPO K1; MR_SWING_NOTE and MR_CLEAR_ALL the track's second four on MODERN's TRACKS,
                                         * seq_ui.c vp_*) */
/* the menu's areas and their pages (menu.c, #395, #1861): SELECT steps the areas, ALGO an area's pages (wrapping inside
 * it), as on device pages. TIME: TEMPO (D-936, D-1479), RECORD, SYNC IN, SYNC OUT; MIDI: NOTES, LEARN, PADS (#1067); SOUND:
 * OUTPUT, EQ (master_eq.h, #1107), TUNING (#1795), MEMORY (a list of what takes audio memory); LINK: CONNECTIONS (D-1389,
 * #595), BT SYNC (#1836, D-1485); SYSTEM: PANEL, UPDATE, INFO (a list of readings), GUIDE (a text, D-248). Every page but MEMORY, INFO and GUIDE is a page of settings on K1..K4 */
enum { MA_TIME, MA_MIDI, MA_SOUND, MA_LINK, MA_SYSTEM, MA_COUNT };
enum { MP_TEMPO, MP_RECORD, MP_SYNC_IN, MP_SYNC_OUT, MP_NOTES, MP_LEARN, MP_PADS, MP_OUTPUT, MP_EQ, MP_TUNING, MP_MEMORY, MP_CONNECTIONS,
       MP_BSYNC, MP_PANEL, MP_UPDATE, MP_INFO, MP_GUIDE, MP_COUNT };
static const uint8_t MA_P0[MA_COUNT + 1u] = {MP_TEMPO, MP_NOTES, MP_OUTPUT, MP_CONNECTIONS, MP_PANEL, MP_COUNT};   /* each area's first page */
static uint8_t menu_pg;                         /* the menu's page on show (MP_*) */
static uint32_t menu_area(void)                 /* its area */
{
    uint32_t a = 0;
    while (menu_pg >= MA_P0[a + 1u])
        a++;
    return a;
}
static int menu_page(void) { return page == PAGE_MENU && menu_pg < MP_INFO && menu_pg != MP_MEMORY; }   /* the menu on a page drawn as a device page */
/* MPE (#1404, experimental): cfg.mpe in the MPE row's order, OFF / AUTO / ON (midi_input.h; settings_ext.h keeps its own
 * byte values) */
enum { MPE_OFF, MPE_AUTO, MPE_ON };
/* the settings of the menu (menu.c); saved with the state (SAVE) */
static struct {
    uint8_t leds;                       /* the idle buttons glow: 0 off, 1 dim low, 2 dim higher */
    uint8_t cpu_bar;                    /* the CPU load in the top bar */
    uint8_t accel;                      /* a knob turned fast steps 5 times as far */
    uint8_t ch;                         /* the MIDI channel: 1..16, 0 all (omni); MIDI out goes on it (omni: channel 1) */
    uint8_t clock_in;                   /* MIDI clock in drives the clock (CLOCK IN) */
    uint8_t prog_chg;                   /* MIDI program change loads a preset */
    uint8_t midi_out;                   /* the keys, knobs and patch buttons go out over USB MIDI (MIDI OUT) */
    uint8_t count_in;                   /* REC waits this many bars before it records (#414): 0 off, 1, 2 */
    uint8_t quick;                      /* the quick start shows after power-on (help_ui.c, D-247) */
    uint8_t clock_out;                  /* MIDI clock goes out (CLOCK OUT, clock_out.h, #473) */
    uint8_t editor_ignore;              /* GLO > LINK > CONNECTIONS > EDITOR at IGNORE (#702): INFO says so and the editor leaves this FM-1
                                         * alone; the firmware itself refuses nothing (proto.c) */
    uint8_t transport_in;               /* MIDI Start, Continue, Stop and Song Position are followed (TRANSPORT IN, #596) */
    uint8_t transport_out;              /* PLAY's Start, Continue, Stop and Song Position go out (TRANSPORT OUT, #596) */
    uint8_t clock_delay;                /* CLOCK IN DELAY: MIDI clock in and transport in are followed this many ms later,
                                         * 0..CIN_DELAY_MAX (clock_in.h, #870); kept in the settings extension (settings_ext.h) */
    uint8_t mpe;                        /* MPE (#1404, experimental): MPE_OFF, MPE_AUTO (a zone from RPN 6 only) or MPE_ON (the
                                         * lower zone; MIDI 2/4; midi_input.h follows it at its next drain); kept in the settings
                                         * extension */
    uint8_t vel_level;                  /* VEL TO LEVEL (D-1460): every patch's level follows velocity by this many %, 0 (off)
                                         * ..100 in VEL_LEVEL_STEP steps (engine.h eng_vel_level); kept in the settings extension */
    uint8_t quantize;                   /* QUANTIZE (D-843): how much a live take snaps to the steps, ENG_QUANT_FULL (100 %), _HALF
                                         * (50 %) or _OFF (engine.h eng_rec_quantize); kept in the settings extension */
    uint8_t limiter;                    /* LIMITER (D-1128): 0 OFF, k = 1..4 the ear guard's cap at -3k dB (engine.h eng_limiter),
                                         * as made 2 (-6 dB); kept in the settings extension */
    uint8_t bluetooth;                  /* BLUETOOTH (D-1386, D-1389): the radio starts at the first quiet moment after the boot
                                         * (midi_ble.c ble_poll); OFF as made; kept in the settings extension */
    uint8_t row_quiet;                  /* ROW PREVIEW at OFF (#1636): a black key that picks a drum row on the SEQ page, REC not
                                         * recording it, sounds nothing (seq_ui.c seq_key); 0 (ON) as made; kept in the settings
                                         * extension */
    uint8_t tun_key, tun_out;           /* TUNING (#1795, tuning.h): 0 EQUAL, 1..12 JI on C .. B, TUN_MTS a tuning received,
                                         * TUN_ADAPT ADAPT, 15..26 ADAPT C .. B (#1834);
                                         * TUNING OUT; EQUAL and OFF as made; kept in the settings extension */
    uint8_t ask_off;                    /* ASK TO SAVE at OFF (D-908): a patch change on the panel loads without SAVE CHANGES?
                                         * (help_ui.c ask_first), its unsaved changes dropped; 0 (ON) as made; kept in the
                                         * settings extension */
    uint8_t layout;                     /* the host tests' and the editor's Emu FM-1's controls layout (#552): 0 CLASSIC (LEGACY),
                                         * 1 MODERN (controls.h CTL_LAYOUT_*: panel.c dispatches from its table, the hints, the
                                         * held layers and the controls sheet are its own). A device image has one layout,
                                         * FM1_LAYOUT (below), and no setting for it (D-194, D-1962) */
} cfg = {2, 1, 1, 0, 1, 1, 1, 0, 1, 1, 0, 1, 1, 0, MPE_AUTO, 0, 0, 2, 0, 0, 0, 0, 0, 0};
#ifdef FM1_LAYOUT                              /* a device image (tools/build.py, D-1962): one layout, FM1_LAYOUT its index,
                                                 * the other's paths and tables compiled out */
#define ctl_modern (FM1_LAYOUT != 0)           /* the MODERN layout is the one in use */
#define CTL_LAYOUT ((uint32_t)FM1_LAYOUT)      /* .. its index (controls.h CTL_LAYOUT_*) */
#else                                          /* (the host tests and the Emu FM-1: both, cfg.layout picks) */
#define ctl_modern (cfg.layout != 0u)
#define CTL_LAYOUT ((uint32_t)cfg.layout)
#endif
static uint32_t lay_lock_bit;                  /* MODERN: the button (a matrix id's bit) whose layer is locked open (a layer
                                                 * held + HOME, panel.c): it counts as held until HOME again or its tap, 0 none */
/* FM-1 LINK (#595): link_on, this FM-1 leads, connecting out to another over Bluetooth (midi_ble.c, ble_link.h), OFF as
 * made; link_peer, the FM-1 it linked to last (ble_link.h): LINK_PEER_ON / LINK_PEER_RANDOM, then its address's three
 * lowest octets, all 0: none (FORGET). Both kept in the settings extension. In the pool, not in cfg: RAM has no room to
 * spare, and an array in cfg, its address taken, would keep cfg from being split into bytes (64 B more) */
static uint8_t link_on ENG_POOL, link_peer[4] ENG_POOL;
/* Bluetooth broadcast sync (#1836, D-1476; ble_sync_fw.h): link_sync bits 0..1 SYNC (LSYNC_*: LEAD_TOGETHER is LEAD
 * with START TOGETHER, D-1477), bits 2..4 GROUP (A..H); OFF and A as made. Kept in FM-1 LINK's settings byte, bits 3..7
 * (settings_ext.h). SYNC and FM-1 LINK exclude each other: they share the radio and their state (midi_ble.c blk) */
enum { LSYNC_OFF, LSYNC_LEAD, LSYNC_FOLLOW, LSYNC_LEAD_TOGETHER };
static uint8_t link_sync ENG_POOL;
#define TUN_MTS 13u                     /* cfg.tun_key: a tuning received (MTS, tuning.h) */
#define TUN_ADAPT 14u                   /* cfg.tun_key: ADAPT (#1834, zero-sum), then 15 .. 26 ADAPT C .. B (anchored) */
#define TUN_LAST 26u
/* TUNING's place in the menu's order: EQUAL, JI C .. B, ADAPT, ADAPT C .. B, then MTS (a tuning received) last */
#define TUN_PLACE(k) ((k) < TUN_MTS ? (k) : (k) == TUN_MTS ? TUN_LAST : (k) - 1u)
#define LINK_PEER_ON 1u                 /* link_peer[0]: an FM-1 is remembered */
#define LINK_PEER_RANDOM 2u             /* ... at a random (static) address */
static uint8_t mpe_zone_n;               /* MPE: the member channels of the zone now (midi_input.h mpe_zone; RPN 6 sets it), for the menu */
#define CIN_DELAY_MAX 200u              /* CLOCK IN DELAY's top, ms */
#define VEL_LEVEL_STEP 5u               /* VEL TO LEVEL's step, % */
static void vel_level_apply(void) { eng_vel_level((int32_t)(cfg.vel_level * 65536u / 100u)); }   /* (to the engine, now) */
static void quantize_apply(void) { eng_rec_quantize(cfg.quantize); }   /* (to the engine, now) */
static void limiter_apply(void) { eng_limiter(cfg.limiter); }   /* (to the engine, now) */
static uint8_t editor_info_due;         /* EDITOR changed (menu.c): INFO goes to an editor that said HELLO (main.c editor_poll, #702) */
static void tun_key(uint32_t k);        /* tuning.h: TUNING set, to the engine (and out with TUNING OUT) */
static void cfg_defaults(void)
{
    cfg.cpu_bar = cfg.accel = cfg.clock_in = cfg.prog_chg = cfg.midi_out = cfg.clock_out = 1;
    cfg.transport_in = cfg.transport_out = 1;
    cfg.clock_delay = 0;                /* (and CLOCK IN DELAY at 0 ms, #870) */
    cfg.vel_level = 0;                  /* (and VEL TO LEVEL off, D-1460) */
    vel_level_apply();
    cfg.quantize = ENG_QUANT_FULL;      /* (and QUANTIZE at 100 %, D-843) */
    quantize_apply();
    cfg.limiter = 2;                    /* (and LIMITER at -6 dB, D-1128) */
    limiter_apply();
    eng_click_mode(ENG_CLICK_COUNT_IN);   /* (and CLICK at COUNT-IN: the engine holds it, engine.h eng_click_get) */
    cfg.leds = 2;
    cfg.ch = 0;
    cfg.count_in = 0;
    cfg.quick = 1;                      /* (FACTORY RESET turns the quick start on again, D-247) */
    out_mono = 0;                       /* (and the output stereo again, #612) */
    cfg.editor_ignore = 0;              /* (and EDITOR at ALLOW, #702) */
    out_off = 0;                        /* (and 3.5MM OUT ON, #631) */
    meq_defaults();                     /* (and the master EQ flat, #1107) */
    pad_defaults();                     /* (and the pad map empty, #1067) */
    cfg.mpe = MPE_AUTO;                 /* (and MPE at AUTO, #1404) */
    cfg.bluetooth = 0;                  /* (and BLUETOOTH OFF, D-1389: the radio stops at the main loop's next pass) */
    cfg.row_quiet = 0;                  /* (and ROW PREVIEW ON, #1636) */
    cfg.ask_off = 0;                    /* (and ASK TO SAVE ON, D-908) */
    cfg.tun_out = 0;                    /* (and TUNING OUT OFF, TUNING EQUAL: the sounding notes too, #1795) */
    tun_key(0);
    link_on = 0;                       /* (and FM-1 LINK OFF, nothing remembered, #595) */
    memset(link_peer, 0, sizeof link_peer);
    link_sync = 0;                     /* (and SYNC OFF, GROUP A, #1836) */
}
static uint32_t cpu_pct;                /* the audio ISR's peak time over the last half second, in % of the 2.9 ms half buffer */
static uint8_t cores_up = 1;            /* the processor cores at work: 2 while the second core runs and passes its self-test (main.c, #271) */
static volatile uint8_t ui_dirty;               /* 1: the knob rows need a redraw, 2: the module changed too (title, picture) */
/* the knob rows need a redraw (a module's change already asked for stays asked): one call, not the test at each place */
static __attribute__((noinline)) void ui_rows(void) { ui_dirty = ui_dirty ? ui_dirty : 1; }
static uint8_t ui_full;                         /* a patch was loaded: the whole screen (header too) at the next panel_draw */
static uint32_t panel_held;                     /* the buttons held now, matrix ids as bits (main.c sets it from the HAL, panel.c) */
static uint8_t perf_stage;                      /* ARP owns the black key lights while its panel shows */
static int32_t octave;                          /* the keys' octave shift, -3..3 (OCT- / OCT+) */
static uint32_t msg_until;                      /* a message in the top bar (SAVED ...) until this fm1_ms */
/* the device test mode (#291): the last fm1_ms a key or knob came over the editor link (main.c m1_test_key / m1_test_turn),
 * 0 none. Within TEST_HOLD_MS of it the panel refuses what a script must never do: UPDATE MODE, FACTORY RESET (menu.c) */
#define TEST_HOLD_MS 10000u
static uint32_t test_input_ms;
static int test_input_recent(void) { return test_input_ms && fm1_ms - test_input_ms < TEST_HOLD_MS; }

/* The draw times (the owner's benchmark, 2026-10-24): fm1_ticks around each kind of redraw, the last and the worst in
 * microseconds and how many, LCD transfers included (the SPI's DMA is waited for inside the draw). Read over the link:
 * DIAG pages 121 (the last of each), 122 (the worst), 123 (the counts), page 120 resets them (main.c m1_diag;
 * tools/m1_link.py uitime; npm run rig:bench). UT_FULL: the device page drawn whole (pages_draw(1)); UT_HEADER: the top bar
 * (header_draw); UT_KNOB: K1..K4's bars moved in place; UT_PAGE: the page SELECT, ALGO or PRESET reached; UT_TOAST:
 * PRESET's toast drawn; UT_TOAST_END: the page put back where it was */
enum { UT_FULL, UT_HEADER, UT_KNOB, UT_PAGE, UT_TOAST, UT_TOAST_END, UT_N };
static struct {
    uint32_t last, worst, n;
} ui_time[UT_N];
static uint32_t ui_time_t0[UT_N];
static __attribute__((noinline)) void ut_begin(uint32_t k) { ui_time_t0[k] = fm1_ticks(); }   /* (not inlined: smaller) */
static void ut_end(uint32_t k)
{
    uint32_t us = (fm1_ticks() - ui_time_t0[k]) / FM1_TICKS_PER_US;
    ui_time[k].last = us;
    ui_time[k].worst = us > ui_time[k].worst ? us : ui_time[k].worst;
    ui_time[k].n++;
}
/* DIAG page p (120..123) of the draw times into out: its length (0: no such page) */
static uint32_t ui_time_diag(uint32_t p, uint8_t *out)
{
    uint32_t k, i, v;
    if (p == 120u) {
        for (k = 0; k < UT_N; k++)
            ui_time[k].last = ui_time[k].worst = ui_time[k].n = 0;
        out[0] = UT_N;
        return 1;
    }
    if (p < 121u || p > 123u)
        return 0;
    for (k = 0; k < UT_N; k++) {
        v = p == 121u ? ui_time[k].last : p == 122u ? ui_time[k].worst : ui_time[k].n;
        for (i = 0; i < 4u; i++)
            out[4u * k + i] = (uint8_t)(v >> (8u * i));
    }
    return 4u * UT_N;
}

static char *put(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    return d;
}
/* put, the text ended there: one call instead of a put and a 0 stored after it at each of ~150 places */
static char *put0(char *d, const char *s)
{
    d = put(d, s);
    *d = 0;
    return d;
}
/* the end of the text at s (its 0); append: s after it, the text ended there (a put0 at its end) */
static char *str_end(const char *s) { return (char *)(uintptr_t)s + str_len(s); }
static char *append(char *d, const char *s) { return put0(str_end(d), s); }
/* put(put(d, a), b), one call (put_ab0: the text ended after b, as put0) */
static char *put_ab(char *d, const char *a, const char *b) { return put(put(d, a), b); }
static char *put_ab0(char *d, const char *a, const char *b) { return put0(put(d, a), b); }
/* the number v there, the text ended after it; its end: one call for a fmt_int into a buffer and a put of it */
static char *put_int(char *d, int32_t v)
{
    fmt_int(d, v);
    return str_end(d);
}

static char *pad(char *d, const char *start, uint32_t width)
{
    while (d < start + width)
        *d++ = ' ';
    *d = 0;
    return d;
}

/* a poly group's part count: 1 PART / 4 PARTS */
static char *put_parts(char *d, int32_t n)
{
    d = put_int(d, n);
    return put(d, n == 1 ? " PART" : " PARTS");
}

/* hundredths as -0.50 / 12.5 / 1200 (fmt_fix leaves out the leading zero) */
static char *put_hundredths(char *d, int32_t x, int decimals)
{
    int32_t a = x < 0 ? -x : x;
    if (x < 0)
        *d++ = '-';
    if (decimals == 0) {
        return put_int(d, (a + 50) / 100);
    }
    d = put_int(d, a / 100);
    *d++ = '.';
    if (decimals == 1) {
        *d++ = (char)('0' + (a / 10) % 10);
    } else {
        *d++ = (char)('0' + (a / 10) % 10);
        *d++ = (char)('0' + a % 10);
    }
    *d = 0;
    return d;
}

/* a Q16 number, three significant figures: 1200, 12.5, 0.25. Rounded to the figure shown, not cut: a 0..1 row's knob
 * click is 655 (0.00999), which read 0.00 after one click and 0.02 after three (#426) */
static char *put_num(char *d, int32_t q16)
{
    int64_t h = (int64_t)q16 * 100, x = (h + (h < 0 ? -32768 : 32768)) / 65536;   /* hundredths, rounded */
    int64_t a = x < 0 ? -x : x;
    if (a >= 1000 && a < 10000)                         /* one decimal: rounded to tenths (put_hundredths cuts) */
        x = (x + (x < 0 ? -5 : 5)) / 10 * 10;
    return put_hundredths(d, (int32_t)x, a >= 10000 ? 0 : a >= 1000 ? 1 : 2);
}

/* parameter j's number: a row of whole steps (the editor's step 1, 10, ...) holding a whole number shows no decimals (2,
 * not 2.00), as the editor's card does; a value typed between its steps keeps them */
static char *put_value(char *d, const def_t *def, uint32_t j, int32_t q16)
{
    int32_t st = def_pstep(def, j);
    if (st >= 65536 && !(st & 0xFFFF)) {
        int64_t h = (int64_t)q16 * 100, x = (h + (h < 0 ? -32768 : 32768)) / 65536;   /* hundredths, rounded as put_num */
        if (x % 100 == 0) {
            fmt_int(d, (int32_t)(x / 100));
            return str_end(d);
        }
    }
    return put_num(d, q16);
}

static char *seq_note_name(char *p, uint32_t n);        /* (seq_ui.c: C4 is note 60) */

/* name i of choice list k (defs.h def_t pchoice): stored, or written by code (CH_NOTE .. CH_RATIO: a note name, CC n or
 * NOTE and a note name, a ratio in hundredths) */
static char *choice_put(char *d, uint32_t k, uint32_t i)
{
    if (k == CH_RATIO) {
        d = put_int(d, RATIO_X100[i] / 100u);
        *d++ = '.';
        *d++ = (char)('0' + RATIO_X100[i] / 10u % 10u);
        *d++ = (char)('0' + RATIO_X100[i] % 10u);
        return d;
    }
    if (k == CH_SIDE) {
        if (i < 128u) {
            return put_int(put(d, "CC "), (int32_t)i);
        }
        return seq_note_name(put(d, "NOTE "), i - 128u);
    }
    if (k == CH_NOTE)
        return seq_note_name(d, i);
    return put(d, def_nth(def_choices(k), i));
}

/* parameter j of a module type as the LCD shows it: a choice by name (SAW), else the number and its unit (1200 HZ) */
static char *put_param(char *d, const def_t *def, uint32_t j, int32_t q16)
{
    if (def->pchoice && def->pchoice[j]) {
        int32_t i = (q16 + 32768) >> 16, n = (int32_t)def_nchoice(def, j);
        i = i < 0 ? 0 : i >= n ? n - 1 : i;
        d = choice_put(d, def->pchoice[j], (uint32_t)i);
        *d = 0;
        return d;
    }
    d = put_value(d, def, j, q16);
    if (def_punit_n(def, j)) {
        *d++ = ' ';
        d = put(d, def_punit(def, j));
    }
    *d = 0;
    return d;
}

static uint32_t log2_q8(uint32_t x)             /* log2 of x >= 1 in 1/256, linear inside each octave */
{
    uint32_t b = 31u - (uint32_t)__builtin_clz(x);
    uint32_t frac = b >= 8u ? (x >> (b - 8u)) - 256u : (x << (8u - b)) - 256u;
    return b * 256u + frac;
}

/* where parameter j stands in its range, 0..width pixels (logarithmic parameters on a log scale) */
static uint32_t param_bar(const def_t *def, uint32_t j, int32_t q16, uint32_t width)
{
    int32_t lo = def_pmin(def, j), hi = DEF_TOP(def, j);
    int64_t v = q16 < lo ? lo : q16 > hi ? hi : q16;
    if (hi <= lo)
        return 0;
    if (def_plog(def, j) && lo > 0) {
        uint32_t a = log2_q8((uint32_t)lo), b = log2_q8((uint32_t)hi), x = log2_q8((uint32_t)v);
        return b > a ? (x - a) * width / (b - a) : 0u;
    }
    return (uint32_t)(((v - lo) * (int64_t)width) / (hi - lo));
}

/* ---- the picture of the patch: modules as coloured boxes in rows by depth (a vertical strip), cables as lines */

#define BAR_H 20u                               /* the top bar of the menu, SEQ, ENV (the device page's
                                                 * header is taller: pages_ui.c LK_HH) */

/* The battery (#240): main.c reads SARADC ch 3 (the divider on PB1) every 2 s and hands the mean of a few conversions to
 * ui_battery; it is smoothed here (a one-pole, x16) into batt_q16 (0: not read yet). Its level is 0..3 bars by the stock
 * firmware's thresholds 531 / 561 / 591, as Felucca (hugelton/Felucca, GPL-3.0, firmware/src/ui_draw.c batt_level) has
 * them; still to be confirmed on our device. BATT_HYST of hysteresis on the way up keeps a reading at a threshold from
 * flickering. USB configured by a host (and not suspended) is shown as external power instead (a bolt): there is no
 * charger status line (Felucca's note), so a plain USB charger is not told apart from the battery. It shows at the right
 * end of the device page's footer (pages_ui.c foot_batt), drawn by the loop's drawing only and only when the shown level
 * changes (batt_mark_sync); under the lowest threshold the top bar says LOW BATTERY once (again only after it rose to a
 * bar or USB came). Host builds (host_ui.h) start from BATT_START. */
#ifndef BATT_START
#define BATT_START 0
#endif
#define BATT_HYST 3
#define BATT_USB 4u                             /* the shown level for external power */
#define BATT_NONE 0xFFu                         /* not read yet: no battery drawn */
static const int16_t BATT_T[3] = {531, 561, 591};
static int32_t batt_q16 = BATT_START * 16;      /* the smoothed raw reading x16 (0: none yet) */
static uint8_t batt_lvl = BATT_START >= 591 ? 3u : BATT_START >= 561 ? 2u : BATT_START >= 531 ? 1u : 0u;
static uint8_t batt_usb;                        /* a USB host powers it */
static uint8_t batt_drawn = BATT_NONE;          /* the level the footer shows */
static uint8_t batt_low_said, batt_low_due;     /* LOW BATTERY: said since the level fell to 0 / to say at the next draw */

static int32_t batt_raw(void) { return (batt_q16 + 8) >> 4; }   /* 0..1023, 0 = not read yet */

static uint8_t batt_shown(void)
{
    if (!batt_q16)
        return BATT_NONE;
    return batt_usb ? BATT_USB : batt_lvl;
}

/* a new reading (0..1023; <= 0: none, the conversion timed out) and whether a USB host is there. State only: drawn later */
static void ui_battery(int32_t sample, int host)
{
    uint32_t l = 0;
    batt_usb = (uint8_t)(host != 0);
    if (sample > 0) {
        sample = sample > 1023 ? 1023 : sample;
        if (!batt_q16)
            batt_q16 = sample * 16;             /* the first reading as it is */
        else
            batt_q16 += (sample * 16 - batt_q16) / 4;   /* then about 8 s (4 readings) to settle */
        while (l < 3u && batt_raw() >= BATT_T[l] + (l >= batt_lvl ? BATT_HYST : 0))
            l++;
        batt_lvl = (uint8_t)l;
    }
    if (!batt_q16)
        return;
    if (batt_lvl || batt_usb)
        batt_low_said = 0;
    else if (!batt_low_said) {
        batt_low_said = 1;
        batt_low_due = 1;
    }
}

/* the device page, the menu's settings tabs, the sandbox page (page 0 in sandbox mode) and the SEQ page's lock view (a
 * step held on a device page, seq_ui.c seq_lock_follow, #1213): a header and a footer of their own (pages_ui.c); the
 * other pages have the 20 px top bar */
static uint8_t seq_lv;                          /* seq_ui.c: the SEQ page shows a device's real page for its held step's locks */
static int dev_like(void) { return page == 0u || page == PAGE_MENU || (page == 8u && seq_lv) || (page == PAGE_ENV && ctl_modern); }   /* (the menu:
                                                 * its area's header; MODERN's ENV: the track's defaults, seq_ui.c vp_*) */
static uint32_t page_bar_h(void);               /* pages_ui.c: the header's height (LK_HH) */
/* MODERN's sequencer pages (STEPS, SONG): the device page's header (H-A, D-1942: the track > its pattern) and footer
 * around their own drawing */
static int seq_headed(void) { return ctl_modern && ((page == 8u && !seq_lv) || page == 11u); }
static uint32_t bar_h(void) { return dev_like() || seq_headed() ? page_bar_h() : BAR_H; }

/* a top bar's ground, the whole width (on the device page the header's height: a message covers it) */
static void bar_fill(uint16_t bg)
{
    lcd_fill(0, 0, 240, bar_h(), bg);
}

/* the battery as it is now, when its level changed (by the loop's drawing: panel_draw, screen_idle) */
static void foot_batt_sync(void);               /* pages_ui.c: the footer's battery */
static void batt_mark_sync(void)
{
    if (batt_shown() != batt_drawn && !booting && dev_like())
        foot_batt_sync();
}

#define MSG_FRAME 3u                            /* a message's frame in the menu (bar_text): px */
static uint8_t bar_dot;                         /* the next bar_text has the edited dot at its left (seq_ui.c seq_bar,
                                                 * #1931): its text is centred in what is left between two dots' room */
static void bar_text(const char *s, uint16_t bg)
{
    char b[48];
    uint32_t n = str_len(s), i, h = bar_h(), x = 0, w = 240, dot = bar_dot;
    uint16_t fg = bg == C_FG || bg == C_ACC || bg == C_RED ? C_BG : C_FG;
    n = n > 47u ? 47u : n;                      /* (a nudge has at most 26, D-249; QUICK START OFF: GLO>SYSTEM 27, D-247; the
                                                 * SEQ bar of a roll in step record about 36, D-809; the palette's NEXT:
                                                 * up to 47, fitted to the bar's pixels, D-942) */
    for (i = 0; i < n; i++)
        b[i] = s[i];
    b[n] = 0;
    bar_fill(bg);
    if (bg == C_FG && page == PAGE_MENU) {      /* the menu's header is sand (D-1481): a message there is ivory on night in
                                                 * an ivory frame, so it stands out from the header it covers */
        x = MSG_FRAME;
        w = 240u - 2u * MSG_FRAME;
        lcd_fill(x, MSG_FRAME, w, h - 2u * MSG_FRAME, C_BG);
        bg = C_BG;
        fg = C_FG;
    }
    bar_dot = 0;
    if (dot) {
        text_bc(&FONT_S, x + 4u, (h - FONT_S.h) / 2u, ED_DOT, fg, bg, 0, TA_LEFT);
        x += 4u + ED_ADV(&FONT_S);
        w -= 2u * (4u + ED_ADV(&FONT_S));
    }
    if (n)
        text_bc(&FONT_S, x, (h - FONT_S.h) / 2u, b, fg, bg, w, TA_CENTER);
}

static void pages_draw(int full);
static void pages_strip(void);
static uint8_t ui_yielding;                     /* panel.c: keys are taken from inside a redraw (#230): nothing may draw */
static uint8_t ui_header_due;                   /* a header_draw asked for meanwhile: panel_draw does it at the end */
static void header_draw_now(void);
static int snd_star(void);                      /* pages_ui.c: some engine plays other values than its preset (N7) */
static void fit(char *s, const font_t *f, uint32_t max);   /* pages_ui.c: s cut at its end to max px */
/* One device's preset (possibly the effect drawer's) cannot name a multitrack
 * patch. Use the slot name without changing the presets recalled with it. */
static uint32_t pal_title(uint32_t pos, char *out)
{
    if (ctl_modern && (pal_ix[pos].rsv & PAL_IX_MULTI))
        return 0;
    return pal_preset(pos, out);
}
/* position pos's name for the screen mirror (fm1live.c, D-942): its presets' names in capitals (N1: joined with " + "),
 * then the patch's (BRIGHT PAD | HERA 6), or the patch's alone with no preset title (pal_title). A scene (#1481, D-1470):
 * its name (pal_preset), then the patch's only when its recall would load that patch (DROP, DROP | MONOLITH D). The entry
 * playing gets the live asterisk (N7, D-1694): after its presets while an engine plays other values than its preset
 * holds, after the patch's name while an entry of no preset has edits not saved. out: PAL_LABEL bytes, zero ended.
 * Returns its end */
static char *pal_label(char *out, uint32_t pos)
{
    char pn[PAL_PJOIN + 1u], *q = out;
    const char *nm = pal_ix[pos].name;
    uint32_t np = pal_title(pos, pn), nn = 0, k;
    int star = pos == pal_cur && (np ? snd_star() : m1_edited != 0);
    if (!PAL_SHOW_INIT && np == 4u && (pn[0] | 32) == 'i' && (pn[1] | 32) == 'n' && (pn[2] | 32) == 'i' && (pn[3] | 32) == 't')
        np = 0;                                 /* (Init: no name of its own, D-1457) */
    while (nn < PAL_NAME && nm[nn])
        nn++;
    if (pal_here(pos))                          /* (a scene of the patch playing: its name alone) */
        nn = 0;
    for (k = 0; k < np; k++)
        *q++ = pn[k] >= 'a' && pn[k] <= 'z' ? (char)(pn[k] - 32) : pn[k];
    if (np && star)
        *q++ = '*';
    if (np && nn)
        q = put(q, MSG_PAL_SEP);
    for (k = 0; k < nn; k++)
        *q++ = nm[k];
    if (!np && star)
        *q++ = '*';
    *q = 0;
    return q;
}
/* position pos's name on the palette's sidebar (pal_ui.c) and in the bar's NEXT: (D-942): its presets' names (N1: joined
 * with " + ") or its scene's, in capitals, no patch name; the patch's name alone with no preset title or when its preset
 * is Init (D-1457). out: PAL_PJOIN + 1 bytes, zero ended. Returns, for the entry playing, 1 when it gets the live
 * asterisk (N7, D-1694: an engine plays other values than its preset), 2 when it keeps no preset and the patch has
 * changes that are not saved (the edited dot before its name, #1931); else 0 */
static int pal_name(char *out, uint32_t pos)
{
    uint32_t n = pal_title(pos, out), k;
    int star = pos != pal_cur ? 0 : n ? snd_star() : 2 * (m1_edited != 0);
    if (n == 4u && (out[0] | 32) == 'i' && (out[1] | 32) == 'n' && (out[2] | 32) == 'i' && (out[3] | 32) == 't')
        n = 0;
    if (!n)
        while (n < PAL_NAME && pal_ix[pos].name[n]) {
            out[n] = pal_ix[pos].name[n];
            n++;
        }
    out[n] = 0;
    for (k = 0; k < n; k++)
        if (out[k] >= 'a' && out[k] <= 'z')
            out[k] = (char)(out[k] - 32);
    return star;
}
static void header_draw(void)
{
    if (ui_yielding) {
        ui_header_due = 1;
        return;
    }
    ut_begin(UT_HEADER);
    header_draw_now();
    ut_end(UT_HEADER);
}
static void header_draw_now(void)
{
    if (sb_on && page == 0u) {                  /* sandbox: SANDBOX and the editor's patch, on gold (sandbox_ui.c) */
        sandbox_bar();
        msg_until = 0;
        return;
    }
    if (pal_next < PAL_N && !eng_overload && !load_err) {   /* a palette switch waits for the bar line (#1196): NEXT: 3 BRIGHT PAD
                                                 * (pal_name), cut to the bar, on every page but sandbox mode's, as the SEQ
                                                 * bar's P03>P04 (the device page leaves its header band to it: pages_ui.c
                                                 * head_free) */
        char b[8 + PAL_PJOIN + 1u], *p = put(b, MSG_PAL_NEXT);
        *p++ = (char)('1' + pal_next);
        *p++ = ' ';
        (void)pal_name(p, pal_next);
        fit(b, &FONT_S, 236u);
        bar_text(b, C_ACC);
        msg_until = 0;
        return;
    }
    if (page == 8u && !seq_lv && !eng_overload && !load_err) {   /* the SEQ page: the track's name (seq_ui.c PAGE_SEQ) */
        seq_bar();
        msg_until = 0;
        return;
    }
    if (page == 11u && !eng_overload && !load_err) {    /* the SONG page: the song (seq_ui.c PAGE_SONG) */
        song_bar();
        msg_until = 0;
        return;
    }
    if (eng_overload) {                     /* Only a CPU overload retries automatically. */
        bar_text(eng_overload == 2u ? "TOO LOUD: CHANGE PATCH" : "OVERLOAD: RECOVERING", C_RED);
    } else if (load_err) {
        char b[24], num[12], *p = b;
        p = put(p, "LOAD ERR ");
        fmt_int(num, load_err);
        put(p, num);
        p[str_len(num)] = 0;
        bar_text(b, C_RED);
    } else {
        char b[40], num[12], *p = b;
        if (cur_preset < bank_slots && !booting) {   /* the slot's number (1..60, 64 without the pattern store) before the name */
            fmt_int(num, (int32_t)cur_preset + 1);
            if (cur_preset < 9u)
                *p++ = '0';
            p = put(p, num);
            *p++ = ' ';
        }
        p = put(p, patch_label ? patch_label : "");
        *p = 0;
        if (m1_edited) {                        /* the edited dot before it (#1931): changed since it was loaded, SAVE
                                                 * writes it into its slot */
            for (b[25] = 0, p = b + 24; p > b; p--)
                *p = p[-1];
            b[0] = ED_DOT[0];
        }
        b[24] = 0;                              /* (the CPU load is in GLO > SYSTEM > INFO) */
        msg_until = 0;
        if (dev_like() || page == PAGE_ENV)
            pages_strip();
        else
            bar_text(b, C_ACC);
        return;
    }
    msg_until = 0;
}

static char msg_text[40];                       /* the message on show (panel_draw puts it back after a full redraw) */
static const char *msg_then;                    /* a message that follows the one on show when it ends (main.c's boot: #915) */
static uint32_t msg_then_ms;
static uint8_t msg_wt_sine;                     /* the patch just loaded plays the sine for its Wavetable's frames (D-1475):
                                                 * main.c m1_engine_load sets it, panel_draw_now says so once the screen is drawn */
/* MODERN: the octave as the footer and STEPS' header show it while it is not 0: +1, -2 (D-1977) */
static void oct_text(char *o)
{
    if (octave > 0)
        *o++ = '+';
    fmt_int(o, octave);
}
static uint8_t msg_x0;                          /* MODERN: the message has the header's columns from here on, the first
                                                 * section staying (pages_ui.c msg_slot, D-1976); 0: the whole bar */
static uint8_t msg_part;                        /* the header's draw after such a message: only what it took (head_draw) */
static uint8_t msg_head;                        /* MODERN: the message is a note in the header's first section (ui_note) */
static uint8_t msg_sig_due;                     /* MODERN: the header under the message is taken at the next draw (D-2042) */
static int msg_slot(const char *s);
/* A new message needs the header underneath it sampled even when the draw is deferred until the card closes. */
static void msg_prepare(const char *s, uint32_t ms)
{
    uint32_t i;
    if (s != msg_text)                          /* (msg_text: the one on show put back after a full redraw, as it was) */
        msg_head = 0;
    msg_sig_due = 1;
    for (i = 0; s[i] && i < sizeof msg_text - 1u; i++)
        msg_text[i] = s[i];
    msg_text[i] = 0;
    msg_until = fm1_ms + ms;
}
static void ui_msg_ms(const char *s, uint32_t ms)   /* a short message in the bar instead of the name, for ms */
{
    msg_prepare(s, ms);
    if (ctl_modern && msg_slot(msg_text))
        return;
    msg_x0 = 0;
    bar_text(msg_text, C_FG);
}
/* ui_msg(s, ms): a message for a constant time goes through a shorter call, 1.5 s (most of them) with no time at all,
 * another whole tenth of a second in tenths: a smaller argument at each of the firmware's ~150 messages */
static __attribute__((noinline)) void ui_msg_ds(const char *s, uint32_t ds) { ui_msg_ms(s, ds * 100u); }
static __attribute__((noinline)) void ui_msg15(const char *s) { ui_msg_ms(s, 1500u); }
static __attribute__((noinline)) void ui_msg10(const char *s) { ui_msg_ms(s, 1000u); }
#define ui_msg(s, ms) (__builtin_constant_p(ms) && (ms) == 1500u ? ui_msg15(s) \
                       : __builtin_constant_p(ms) && (ms) == 1000u ? ui_msg10(s) \
                       : __builtin_constant_p(ms) && (ms) % 100u == 0u && (ms) / 100u < 128u ? ui_msg_ds((s), (ms) / 100u) \
                       : ui_msg_ms((s), (ms)))
/* MODERN: a mute or a solo said where the track or row is named, the header's first section (BASS MUTED, KICK ON,
 * D-1976; dim: muted): in the settings, the whole bar */
static void ui_note(const char *s, int dim)
{
    msg_head = (uint8_t)(1 + dim);
    put(msg_text, s)[0] = 0;
    ui_msg(msg_text, 1200);
}

/* a palette switch waits for the bar line (#1196): the bar line loads another patch over the running one, so nothing edits
 * it meanwhile (the owner 2026-12-20). 1: the edit is refused, and the bar says so once a gesture (a refused edit more than
 * PAL_REFUSE_GAP_MS after the one before begins another; the loop's panel_status shows it: an input never draws, D-228);
 * 0: no switch waits, the edit goes on */
#define PAL_REFUSE_GAP_MS 600u
static uint32_t pal_refused_ms;                 /* fm1_ms | 1 of the last refused edit, 0 none */
static uint8_t pal_refused_due;                 /* the bar's message is due */
static int pal_refuse(void)
{
    if (pal_next == PAL_NONE)
        return 0;
    if (!pal_refused_ms || fm1_ms - (pal_refused_ms & ~1u) > PAL_REFUSE_GAP_MS)
        pal_refused_due = 1;
    pal_refused_ms = fm1_ms | 1u;
    return 1;
}

static void ui_msg_clear(void)
{
    msg_part = msg_x0 != 0u;
    msg_x0 = 0;
    header_draw();
    msg_part = 0;
}

/* the patch has an FX rack (format 66: an effect or an FX drawer; formats 55..65: the master FX bus): FX is the rack's
 * (panel.c fx_button), the patch's own FX button job shadowed (the lead's ruling, 1.26.3) */
static int fx_rack(void) { return eng_rack_count() || eng_fx_count(); }

/* the patch buttons that glow: assigned (any kind but Nothing, #116) or with a cable from them; the rest stay dark. FX
 * glows in a patch with an FX rack (it goes to the effects, panel.c fx_button) */
static uint32_t panel_used(void)
{
    uint32_t i, from, fp, to, tp, used = fx_rack() ? 1u : 0u;
    if (ctl_modern)
        return (1u << ENG_PANEL_BUTTONS) - 1u;
    int main = eng_find(T_FM1);
    for (i = 0; i < ENG_PANEL_BUTTONS; i++)
        if (eng_button_kind(i) != ENG_BTN_NOTHING)
            used |= 1u << i;
    for (i = 0; main >= 0 && i < (uint32_t)eng_ncables(); i++) {
        eng_cable(i, &from, &fp, &to, &tp);
        if (from == (uint32_t)main && fp >= FM1_O_FX && fp < FM1_O_FX + ENG_PANEL_BUTTONS)
            used |= 1u << (fp - FM1_O_FX);
    }
    return used;
}

/* patch button b (FX, LFO, EDIT, ARP) has a job in the loaded patch: a Toggle, a Page button, or a Gate with a cable from
 * its jack (help_ui.c lists these; a press of any other names it with a nudge, panel.c, D-249). FX in a patch with an FX
 * rack: the effects */
static int panel_btn_job(uint32_t b)
{
    uint32_t i, from, fp, to, tp, kind = eng_button_kind(b);
    if (b == 0u && fx_rack())
        return 1;
    int main = eng_find(T_FM1);
    if (kind == ENG_BTN_TOGGLE || kind == ENG_BTN_PAGE)
        return 1;
    for (i = 0; main >= 0 && i < (uint32_t)eng_ncables(); i++) {
        eng_cable(i, &from, &fp, &to, &tp);
        if (from == (uint32_t)main && fp == FM1_O_FX + b)
            return 1;
    }
    return 0;
}

static int fx_focus_effect(void);                   /* pages_ui.c: the device in focus is an effect in an FX drawer */
static uint8_t seq_fill;                            /* (seq_ui.c: the fill, 1 held, 2 latched) */
/* Format 55's verified Harmony Toggle shows enabled state even without an added FX rack. In a patch with an FX rack FX
 * is lit while an effect of an FX drawer is in focus. Older formats keep their bypass light; FX's sequencer contexts keep
 * their existing meaning. */
static uint32_t panel_lights(void)
{
    if (ctl_modern)
        return (seq_fill || (!page && fx_focus_effect())) | (perf_stage >= 2u ? 8u : 0u);
    uint32_t mask = eng_buttons_lit();
    if (eng_format() >= 55u && !sb_on && page != 8u && page != 11u) {
        const uint8_t *targets;
        uint32_t k, n = eng_button_targets(3u, &targets);
        int harmony = eng_button_kind(3u) == ENG_BTN_TOGGLE && n > 0u, on = 1;
        if (fx_rack())
            mask = fx_focus_effect() ? mask | 1u : mask & ~1u;
        for (k = 0; k < n; k++) {
            if (eng_type(targets[k]) != T_HARM)
                harmony = 0;
            if (eng_bypass(targets[k]))
                on = 0;
        }
        if (harmony)
            mask = on ? mask | 8u : mask & ~8u;
    }
    return mask;
}

static void menu_draw(int full);
static void env_draw(int full);

#define LEFT_W 216u

static const char *const PANEL_BTN_NAME[ENG_PANEL_BUTTONS] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "ARP"};

static uint8_t pg_plain;                        /* pages_ui.c: the device page's bars are on screen as it draws them */
static void view_draw(int full)                 /* whichever page is showing */
{
    if (!dev_like() || sb_on || (page == PAGE_MENU && !menu_page()))
        pg_plain = 0;
    if (page == PAGE_MENU && !menu_page())
        menu_draw(full);                        /* (MEMORY, INFO, GUIDE; a page of settings is drawn as a device page) */
    else if ((page == 8u && !seq_lv) || page == 11u) {
        if (page == 8u)
            seq_draw(full);                     /* (its lock view: the device page, below) */
        else
            song_draw(full);
        if (seq_headed())                       /* MODERN: the device page's header and footer (H-A) */
            seq_frame(0, full);
    }
    else if (page == PAGE_ENV && !ctl_modern)
        env_draw(full);
    else if (sb_on && page == 0u)
        sandbox_draw(full);
    else
        pages_draw(full);
}


static void screen_idle(void)                   /* redraws in place: every text pads its field, no blanking of the screen */
{
    if (booting)
        return;
    ui_full = 0;                                /* (a patch load's pending full redraw: this is it, not a second one) */
    if (dev_like() && !sb_on && !eng_overload && !load_err && pal_next == PAL_NONE && !ui_yielding)
        msg_until = 0;                          /* (the device page draws its header with the rest: pages_draw) */
    else
        header_draw();
    view_draw(1);
    batt_mark_sync();
}
