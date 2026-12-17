/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The settings menu, after ui.c, pages_ui.c and sandbox_ui.c, before main.c:
 *
 * MENU (GLO; GLO again closes it; #395; its controls: web/src/controls.ts, #553): the FM-1's settings in five areas of
 * pages (#1861, D-1481; ui.c MP_*: TIME, MIDI, SOUND, LINK, SYSTEM), moved through as devices are: SELECT the area (on its
 * first page), ALGO the area's page, wrapping inside it; HOME the area's first page, there it closes the menu. GLO opens
 * it on TIME > TEMPO. A page of settings is drawn as a device page under the area's header (pages_ui.c menu_rows_page; the
 * knobs go through panel.c as on a device page); SYSTEM > INFO lists readings and SYSTEM > GUIDE is a text K1..K4 scroll
 * (the ideas, D-248), both drawn here under the header. The values are applied at once and saved with the state (SAVE:
 * main.c save bits; SAVE in the menu closes it). UPDATE MODE, FACTORY RESET (SYSTEM > UPDATE) and CLEAR ALL (MIDI > PADS)
 * take a hold: a turn to the right arms the row for MENU_ARM_MS, GLO held 2 s then does it (menu_fire, from panel.c), so
 * a nudge never starts them. OCT- and OCT+ do nothing in the menu; PRESET steps the patches, PLAY held + PRESET sets the
 * tempo as everywhere (D-914), ENV opens the environment (D-249).
 *
 * The state is plain bytes the main loop writes. */

#include "controls.h"                              /* the controls table (web/src/controls.ts, #553): the hint line */

#ifndef FELUCCA_VERSION
#define FELUCCA_VERSION "v?"
#endif
static void leds_avail(void);
static void leds_octave(void);
static void update_only(const char *why);
static void defaults_now(void);

/* ---- settings menu */

static const char *const ROW_NAME[MR_COUNT] = {"LEDS", "KNOB ACCEL", "COUNT-IN", "MIDI CHANNEL", "CLOCK IN", "MIDI OUT",
                                              "VERSION", "CPU", "CPU PEAK", "BANK SLOTS", "BATTERY", "UPDATE MODE", "FACTORY RESET",
                                              "QUICK START", "TEMPO", "CLOCK OUT", "OUTPUT", "PROCESSOR", "EDITOR", "3.5MM OUT", "USB RETURN", "NAME",
                                              "TIME SIG", "LOW", "MID", "HIGH", "MID FREQ", "TRANSPORT IN", "TRANSPORT OUT", "LEARN", "MAPPING",
                                              "CLEAR", "PAD MAP", "", "CLEAR", "CLEAR ALL", "CLOCK IN DELAY", "MPE EXP", "VEL TO LEVEL", "QUANTIZE",
                                              "LIMITER", "BLUETOOTH", "ROW PREVIEW", "TUNING", "TUNING OUT", "CLICK", "FM-1 LINK", "FORGET",
                                              "SYNC", "GROUP", "START", "ASK TO SAVE", "CONTROLS", "TEMPO", "SWING NOTE", "CLEAR ALL"};
#ifdef CTL_FROZEN                               /* (dispatch_diff.c: CLASSIC as 1.43 had it, with no layout to show) */
#define INFO_N 7u
static const uint8_t INFO_ROWS[INFO_N] = {MR_VERSION, MR_CPU, MR_PEAK, MR_SLOTS, MR_BATT, MR_CORES, MR_DEVICE_NAME};
#else
#define INFO_N 8u
static const uint8_t INFO_ROWS[INFO_N] = {MR_VERSION, MR_CPU, MR_PEAK, MR_SLOTS, MR_BATT, MR_CORES, MR_DEVICE_NAME, MR_CONTROLS};   /* SYSTEM >
                                                 * INFO's list, top down (CONTROLS: the layout, #552) */
#endif
static void tempo_change(int32_t bpm, int relative);   /* (panel.c: MODERN's TIME > TEMPO K1, MR_BPM) */
static void ctl_switched(void);                 /* (panel.c: the layout's own state set aside as it changes) */
#define MENU_ARM_MS 5000u                               /* an armed row waits this long for GLO's hold */

static uint32_t cpu_peak;                       /* the highest CPU % since boot */
static uint32_t diag_us_peak;                   /* the longest audio ISR in us since the DIAG CPU page was last read (main.c m1_diag) */
static uint32_t update_arm;                     /* UPDATE MODE / FACTORY RESET: fm1_ms | 1 of the turn that armed menu_armed */

static uint32_t info_pos(uint32_t row)          /* a reading's place in the INFO list, INFO_N when it is not one */
{
    uint32_t k = 0;
    while (k < INFO_N && INFO_ROWS[k] != row)
        k++;
    return k;
}

static void menu_value(uint32_t row, char *out)
{
    static const char *const ONOFF[2] = {"OFF", "ON"};
    char *p = out;
    switch (row) {
    case MR_LEDS: p = put(p, cfg.leds == 0 ? "OFF" : cfg.leds == 1 ? "DIM LOW" : "DIM HIGH"); break;
    case MR_ACCEL: p = put(p, ONOFF[cfg.accel]); break;
    case MR_CIN: p = put(p, cfg.count_in == 0 ? "OFF" : cfg.count_in == 1 ? "1 BAR" : "2 BARS"); break;
    case MR_METER: p = put(p, METER_NAME[gt_meter]); break;   /* the time signature (#1011) */
    case MR_TEMPO: case MR_BPM: {                /* GLOBAL or PATCH, and the tempo now as the footer shows it (#582);
                                                  * under MIDI clock (the footer: MIDI) EXT in its place, as GLOBAL EXT
                                                  * (D-907: GLOBAL MIDI would not fit the row's 10 characters) */
        int m = eng_find(T_FM1);
        if (row == MR_TEMPO) {                   /* (MODERN's MR_BPM, TIME > TEMPO K1: the tempo alone) */
            p = put(p, gt_patch ? "PATCH" : "GLOBAL");
            *p++ = ' ';
        }
        if (eng_clock_is_external()) {
            p = put(p, "EXT");
        } else {
            fmt_int(p, m >= 0 ? (eng_get_param((uint32_t)m, FM1_P_TEMPO) + 32768) >> 16 : 120);
            p += str_len(p);
        }
        break;
    }
    case MR_CPU:
        fmt_int(p, (int32_t)cpu_pct);
        p += str_len(p);
        *p++ = '%';
        break;
    case MR_SLOTS: {                             /* the occupied slots of the bank */
        uint64_t b = bank_mask;
        uint32_t n = 0;
        for (; b; b &= b - 1u)
            n++;
        fmt_int(p, (int32_t)n);
        p += str_len(p);
        p = put(p, " OF 64");
        break;
    }
    case MR_CH: {
        uint32_t c = cfg.ch;
        if (!c) {
            p = put(p, "OMNI");
        } else {
            fmt_int(p, (int32_t)c);
            p += str_len(p);
        }
        break;
    }
    case MR_CLOCK: p = put(p, ONOFF[cfg.clock_in]); break;
    case MR_MOUT: p = put(p, ONOFF[cfg.midi_out]); break;
    case MR_CLKOUT: p = put(p, ONOFF[cfg.clock_out]); break;
    case MR_TIN: p = put(p, ONOFF[cfg.transport_in]); break;
    case MR_TOUT: p = put(p, ONOFF[cfg.transport_out]); break;
    case MR_CLK_DELAY:                           /* CLOCK IN DELAY (#870): 0 MS .. 200 MS */
        fmt_int(p, cfg.clock_delay);
        p += str_len(p);
        p = put(p, " MS");
        break;
    case MR_MPE:                                 /* MPE (#1404): OFF; AUTO alone while no zone (no RPN 6 yet, or RPN 6 = 0);
                                                  * else AUTO or ON and the zone now, its member channels (2-16, CH 2), or NONE
                                                  * (ON: RPN 6 cleared it). The row's label, MPE EXP, is short enough that the
                                                  * widest (AUTO 2-16) leaves it whole */
        if (cfg.mpe == MPE_OFF) {
            p = put(p, "OFF");
            break;
        }
        if (cfg.mpe == MPE_AUTO && !mpe_zone_n) {
            p = put(p, "AUTO");
            break;
        }
        p = put(p, cfg.mpe == MPE_ON ? "ON " : "AUTO ");
        if (!mpe_zone_n) {
            p = put(p, "NONE");
        } else {
            p = put(p, mpe_zone_n == 1u ? "CH 2" : "2-");
            if (mpe_zone_n > 1u) {
                fmt_int(p, 1 + (int32_t)mpe_zone_n);
                p += str_len(p);
            }
        }
        break;
    case MR_VEL_LEVEL:                           /* VEL TO LEVEL (D-1460): OFF, 5% .. 100% */
        if (!cfg.vel_level) {
            p = put(p, ONOFF[0]);
            break;
        }
        fmt_int(p, cfg.vel_level);
        p += str_len(p);
        *p++ = '%';
        break;
    case MR_QUANT: p = put(p, cfg.quantize == ENG_QUANT_OFF ? "OFF" : cfg.quantize == ENG_QUANT_HALF ? "50%" : "100%"); break;   /* (D-843) */
    case MR_LIMITER:                             /* LIMITER (D-1128): OFF, -3 DB .. -12 DB */
        if (!cfg.limiter) {
            p = put(p, ONOFF[0]);
            break;
        }
        *p++ = '-';
        fmt_int(p, 3 * cfg.limiter);
        p = put(p + str_len(p), " DB");
        break;
    case MR_QUICK: p = put(p, ONOFF[cfg.quick]); break;
    case MR_BLUETOOTH: p = put(p, ble_row_text()); break;   /* (D-1389: OFF, or ON's state: WAITING, VISIBLE, CONNECTED ...) */
    case MR_LINK: p = put(p, blk_row_text()); break;    /* (#595: OFF, or ON's state: SEARCHING, CONNECTING, LINKED ...) */
    case MR_FORGET:                              /* (#595) the FM-1 remembered, as its name ends (Matryoshka A1B2: its
                                                  * address's two lowest octets, D-1384), or NONE */
        if (link_peer[0] & LINK_PEER_ON) {
            static const char HEX[] = "0123456789ABCDEF";
            *p++ = HEX[link_peer[2] >> 4];
            *p++ = HEX[link_peer[2] & 15u];
            *p++ = HEX[link_peer[1] >> 4];
            *p++ = HEX[link_peer[1] & 15u];
        } else
            p = put(p, "NONE");
        break;
    case MR_SYNC: p = put(p, bsync_row_text()); break;   /* (#1836: OFF, or LEAD's or FOLLOW's state: LEADING, WITH A1B2 ...) */
    case MR_SYNC_GROUP: *p++ = (char)('A' + (link_sync >> 2 & 7u)); break;   /* (A .. H) */
    case MR_SYNC_START: p = put(p, !(link_sync & 1u) ? "LEAD ONLY" : (link_sync & 3u) == LSYNC_LEAD_TOGETHER ? "TOGETHER" : "AT ONCE"); break;
    case MR_ROW_PREVIEW: p = put(p, ONOFF[!cfg.row_quiet]); break;   /* (#1636) */
    case MR_ASK: p = put(p, ONOFF[!cfg.ask_off]); break;   /* (D-908) */
    case MR_TUNING: {                            /* (#1795, #1834) EQUAL, JI C .. JI B, ADAPT, ADAPT C .. ADAPT B, MTS */
        uint32_t k = cfg.tun_key, key = k < TUN_MTS ? k : k - TUN_ADAPT;   /* (the key + 1; 0 none) */
        if (!k || k == TUN_MTS) {
            p = put(p, k ? "MTS" : "EQUAL");
            break;
        }
        p = put(p, k < TUN_MTS ? "JI" : "ADAPT");
        if (key) {
            *p++ = ' ';
            p = put(p, def_nth(def_choices(QUANT_CH[1]), key - 1u));   /* (the Quantizer's keys, C .. B) */
        }
        break;
    }
    case MR_TUN_OUT: p = put(p, ONOFF[cfg.tun_out]); break;
    case MR_CLICK: p = put(p, eng_click_get() == ENG_CLICK_OFF ? "OFF" : eng_click_get() == ENG_CLICK_ALWAYS ? "ALWAYS" : "COUNT-IN"); break;
    case MR_OUTPUT: p = put(p, out_mono == 2u ? "MONO L" : out_mono ? "MONO" : "STEREO"); break;
    case MR_EDITOR: p = put(p, cfg.editor_ignore ? "IGNORE" : "ALLOW"); break;
    case MR_OUT35: p = put(p, ONOFF[!out_off]); break;
    case MR_USB_RETURN: fmt_int(p, di_level); p += str_len(p); *p++='%'; break;
    case MR_EQ_LOW:                              /* the master EQ's gains (#1107): 0 DB, +1.5 DB, -12.0 DB */
    case MR_EQ_MID:
    case MR_EQ_HIGH: {
        int32_t g = (int8_t)(row == MR_EQ_LOW ? meq_low : row == MR_EQ_MID ? meq_mid : meq_high), a = g < 0 ? -g : g;
        if (g)
            *p++ = g < 0 ? '-' : '+';
        fmt_int(p, a / 2);
        p += str_len(p);
        if (g) {
            *p++ = '.';
            *p++ = a & 1 ? '5' : '0';
        }
        p = put(p, " DB");
        break;
    }
    case MR_EQ_FREQ: {                           /* 100 HZ .. 890 HZ, 1.0 KHZ .. 8.1 KHZ */
        int32_t hz = (int32_t)(meq_hz(meq_freq) + 0.5f);
        if (hz < 1000) {
            fmt_int(p, hz);
            p += str_len(p);
            p = put(p, " HZ");
        } else {
            hz = (hz + 50) / 100;
            fmt_int(p, hz / 10);
            p += str_len(p);
            *p++ = '.';
            *p++ = (char)('0' + hz % 10);
            p = put(p, " KHZ");
        }
        break;
    }
    case MR_DEVICE_NAME: p=put(p, di_name[0] ? di_name : "Matryoshka"); break;
    case MR_VERSION: p = put(p, FELUCCA_VERSION); break;
    case MR_CORES: p = put(p, cores_up == 2 ? "2 CORES" : "1 CORE"); break;   /* (#271: main.c c1_poll) */
    case MR_BATT: {                              /* the smoothed reading (0..1023) and the bars it gives (ui.c ui_battery) */
        uint8_t s = batt_shown();
        if (s == BATT_NONE) {
            p = put(p, "-");
            break;
        }
        fmt_int(p, batt_raw());
        p += str_len(p);
        p = put(p, "  ");
        if (s == BATT_USB) {
            p = put(p, "USB");
        } else {
            *p++ = (char)('0' + s);
            p = put(p, "/3");
        }
        break;
    }
#ifdef FM1_PROTO_MODERN_ONLY
    case MR_CONTROLS: p = put(p, "MODERN ONLY"); break;   /* (a prototype build: no CLASSIC to switch to, D-1777) */
#else
    case MR_CONTROLS: p = put(p, CTL_LAYOUT_NAME[cfg.layout]); break;   /* (#552: CLASSIC, MODERN) */
#endif
    case MR_SWING_NOTE: p = vp_value(row, p); break;   /* (MODERN's DEFAULTS 2/2: seq_ui.c) */
    case MR_PEAK:
        fmt_int(p, (int32_t)cpu_peak);
        p += str_len(p);
        *p++ = '%';
        break;
    case MR_LEARN: case MR_MAPS: case MR_MAP_CLEAR:
    case MR_PADS_ON: case MR_PAD_ROW: case MR_PAD_CLEAR: map_value(row, out); return;   /* (MIDI learn, the pad map: midi_learn.c) */
    case MR_COUNT: break;                       /* (an empty row: MODERN's TRACKS, K2 and K3 of the second four) */
    default: p = put(p, menu_armed == row ? "HOLD GLO" : "TURN >"); break;   /* (UPDATE MODE, FACTORY RESET, CLEAR ALL) */
    }
    *p = 0;
}

#define MENU_Y (LK_HH + 21u)                            /* SYSTEM > INFO's list: the first row's top, the rows' pitch */
#define MENU_PITCH 21u
#define MENU_ROW_H 20u
#define MENU_TXT 1u                                     /* a row's text below its top */

/* a reading's value alone, over the old one, on SYSTEM > INFO (text_bc paints its field's background with each
 * scanline: no blink) */
static void menu_value_draw(uint32_t row)
{
    char val[24];
    uint32_t k = info_pos(row), y = MENU_Y + k * MENU_PITCH;
    if (k >= INFO_N || page != PAGE_MENU || menu_pg != MP_INFO)
        return;
    menu_value(row, val);
    text_bc(&FONT_M, row == MR_DEVICE_NAME ? 65 : 150, y + MENU_TXT, val, C_FG, C_BG, row == MR_DEVICE_NAME ? 163 : 78, TA_RIGHT);
}

static void menu_row_draw(uint32_t row)         /* an INFO row: the name and its value (nothing is selected there) */
{
    uint32_t y = MENU_Y + info_pos(row) * MENU_PITCH;
    lcd_fill(6, y, 228, MENU_ROW_H, C_BG);
    text_bc(&FONT_M, 14, y + MENU_TXT, ROW_NAME[row], C_DIM, C_BG, 136, TA_LEFT);
    menu_value_draw(row);
}

/* SYSTEM > GUIDE (D-248): the GUIDE's lines of the factory region's HELP section (D-1466; factory.c fc_help, its strings
 * from CTL_NLINES on; web/src/fm1-guide.ts says their rules: at most MAN_COLS characters after a style marker), MAN_VIS
 * from man_top under the area's header, K1..K4 scroll. Without the section the GUIDE is HELP_NONE, which the controls
 * sheet shows too (help_ui.c): its first character is a style marker as well */
#define MAN_COLS 35u
static const char *const HELP_NONE[3] = {"#HELP NEEDS THE FACTORY CONTENT", " INSTALL IT FROM THE EDITOR:", " CONNECT TO MATRYOSHKA.LOL"};
#define HELP_NONE_N ((uint32_t)(sizeof HELP_NONE / sizeof HELP_NONE[0]))
#define MAN_Y (LK_HH + 7u)
#define MAN_VIS 12u
#define MAN_PITCH 14u
static uint32_t man_top;

static uint32_t man_n(void)                         /* the GUIDE's lines */
{
    uint32_t n = fc_help_guide(fc_help());
    return n ? n : HELP_NONE_N;
}

static void manual_draw(void)
{
    uint32_t at = fc_help(), n = fc_help_guide(at), i, h = MAN_VIS * MAN_PITCH, thumb, ty;
    char b[MAN_VIS][MAN_COLS + 5u];                 /* the visible lines, each block read once (fc_help_str) */
    int ok = at && fc_help_str(at, CTL_NLINES + man_top, MAN_VIS, b[0], sizeof b[0]) >= 0;
    if (!n)
        n = HELP_NONE_N;
    for (i = 0; i < MAN_VIS; i++) {
        uint32_t k = man_top + i, y = MAN_Y + i * MAN_PITCH, c = 0, nm = 0, w;
        uint16_t col = C_FG;
        const char *s = k >= n ? "" : !at ? HELP_NONE[k] : ok ? b[i] : "";
        if (s[0] == '#')
            col = C_ACC;
        else if (s[0] == '~')
            col = C_DIM;
        else if (s[0] == ' ' && s[1] != ' ')         /* "NAME: text": the name (up to a colon in the first 18) in the accent colour */
            while (s[1u + c] && c < 18u && s[1u + c] != ':')
                c++;
        if (s[0] == ' ' && s[1] != ' ' && s[1u + c] == ':')
            nm = c + 1u;
        if (!s[0]) {
            lcd_fill(10, y, 220, MAN_PITCH, C_BG);
            continue;
        }
        w = nm ? text_bcn(&FONT_S, 10, y, s + 1, (int32_t)nm, C_ACC, C_BG, 0, TA_LEFT) : 0u;
        text_bc(&FONT_S, 10u + w, y, s + 1 + nm, col, C_BG, 218u - w, TA_LEFT);
    }
    thumb = h * MAN_VIS / n;                        /* the scroll bar at the right */
    thumb = thumb < 8u ? 8u : thumb > h ? h : thumb;
    ty = n > MAN_VIS ? (h - thumb) * man_top / (n - MAN_VIS) : 0u;
    lcd_fill(232, MAN_Y, 3, h, C_TRACK);
    lcd_fill(232, MAN_Y + ty, 3, thumb, C_ACC);
}

static void manual_scroll(int32_t s)
{
    int32_t t = (int32_t)man_top + s, max = (int32_t)man_n() - (int32_t)MAN_VIS;
    t = t > max ? max : t;
    t = t < 0 ? 0 : t;
    if ((uint32_t)t != man_top) {
        man_top = (uint32_t)t;
        ui_dirty = 1;
    }
}

/* SYSTEM > INFO and GUIDE (view_draw; a page of settings is drawn as a device page, pages_ui.c pages_draw): the area's
 * header (unless a message has it), the list or the text, the footer */
static __attribute__((noinline)) void menu_draw(int full)
{
    static uint8_t shown = 255;
    uint32_t r;
    if (full || shown != menu_pg) {                 /* (another page: its ground cleared, the header and footer drawn) */
        lcd_fill(0, LK_HH, 240, FOOT_Y - LK_HH, C_BG);
        if (head_free())
            head_draw(1);
        else
            hd_ok = 0;
        foot_draw(1);
        shown = menu_pg;
    } else
        foot_draw(0);
    if (menu_pg == MP_GUIDE) {
        manual_draw();
        return;
    }
    for (r = 0; r < INFO_N; r++)
        menu_row_draw(INFO_ROWS[r]);
}

static void menu_open(void)             /* GLO (panel.c): the menu on TIME > TEMPO, nothing armed (#395, #1861) */
{
    menu_pg = MP_TEMPO;
    menu_armed = MR_COUNT;
    update_arm = 0;
}

static void seq_clear_all_press(void);          /* (seq_ui.c) */
/* GLO held 2 s in the menu (panel.c panel_edges): the row a turn armed (UPDATE MODE, FACTORY RESET, CLEAR ALL; MODERN's
 * TRACKS: its CLEAR ALL), while its MENU_ARM_MS last. 1 = taken */
static __attribute__((noinline)) int menu_fire(void)
{
    uint32_t row = menu_armed;
    if (row == MR_COUNT || fm1_ms - (update_arm & ~1u) > MENU_ARM_MS)
        return 0;
    menu_armed = MR_COUNT;
    update_arm = 0;
    ui_dirty = 1;
    if (test_input_recent()) {                      /* the device test mode (#291): a script never wipes or leaves the FM-1 */
        ui_msg(MSG_TEST_REFUSED, 2000);
        return 1;
    }
    if (row == MR_UPDATE)
        update_only("FROM THE MENU");
    else if (row == MR_PADS_CLEAR)
        pad_clear_now();
    else if (row == MR_CLEAR_ALL) {                 /* (MODERN's TRACKS: every pattern and song, asked and answered at once) */
        seq_clear_all_press();
        seq_clear_all_press();
    } else
        defaults_now();
    return 1;
}

static void setting_step(uint32_t row, int32_t s)       /* a setting's next / previous value (the menu's and GLO's rows) */
{
    int up = s > 0;
    int32_t d = s > 0 ? 1 : -1;
    switch (row) {
    case MR_LEDS: {
        int32_t v = (int32_t)cfg.leds + d;
        cfg.leds = (uint8_t)(v < 0 ? 0 : v > 2 ? 2 : v);
        leds_avail();
        break;
    }
    case MR_ACCEL: cfg.accel = (uint8_t)up; break;
    case MR_CIN: {                                      /* REC's count-in (#414): OFF, 1 BAR, 2 BARS */
        int32_t v = (int32_t)cfg.count_in + d;
        cfg.count_in = (uint8_t)(v < 0 ? 0 : v > 2 ? 2 : v);
        break;
    }
    case MR_CH: {
        int32_t v = (int32_t)cfg.ch + d;
        cfg.ch = (uint8_t)(v < 0 ? 0 : v > 16 ? 16 : v);
        break;
    }
    case MR_CLOCK: cfg.clock_in = (uint8_t)up; break;
    case MR_MOUT: cfg.midi_out = (uint8_t)up; break;
    case MR_CLKOUT: cfg.clock_out = (uint8_t)up; break;  /* MIDI clock out (#473; without MIDI OUT too, #596) */
    case MR_TIN: cfg.transport_in = (uint8_t)up; break;  /* MIDI Start / Continue / Stop / Song Position in (#596) */
    case MR_TOUT: cfg.transport_out = (uint8_t)up; break;   /* PLAY's Start / Continue / Stop / Song Position out (#596) */
    case MR_CLK_DELAY: {                                /* CLOCK IN DELAY (#870, clock_in.h): a millisecond a click */
        int32_t v = (int32_t)cfg.clock_delay + s;
        cfg.clock_delay = (uint8_t)(v < 0 ? 0 : v > (int32_t)CIN_DELAY_MAX ? (int32_t)CIN_DELAY_MAX : v);
        break;
    }
    case MR_MPE: {                                      /* MPE (#1404, experimental): OFF / AUTO / ON, midi_input.h takes the zone at its next drain */
        int32_t v = (int32_t)cfg.mpe + d;
        cfg.mpe = (uint8_t)(v < MPE_OFF ? MPE_OFF : v > MPE_ON ? MPE_ON : v);
        break;
    }
    case MR_VEL_LEVEL: {                                /* VEL TO LEVEL (D-1460): VEL_LEVEL_STEP % a click, to the engine now */
        int32_t v = (int32_t)cfg.vel_level + s * (int32_t)VEL_LEVEL_STEP;
        cfg.vel_level = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
        vel_level_apply();
        break;
    }
    case MR_QUANT: {                                    /* QUANTIZE (D-843): 100% / 50% / OFF, to the engine now */
        int32_t v = (int32_t)cfg.quantize + d;
        cfg.quantize = (uint8_t)(v < ENG_QUANT_FULL ? ENG_QUANT_FULL : v > ENG_QUANT_OFF ? ENG_QUANT_OFF : v);
        quantize_apply();
        break;
    }
    case MR_LIMITER: {                                  /* LIMITER (D-1128): OFF, -3, -6, -9, -12 dB, to the engine now; kept 5 s
                                                         * later without SAVE, as the master EQ (tempo_glo.h gt_changed) */
        int32_t v = (int32_t)cfg.limiter + d;
        v = v < 0 ? 0 : v > 4 ? 4 : v;
        if ((uint32_t)v != cfg.limiter) {
            cfg.limiter = (uint8_t)v;
            limiter_apply();
            gt_changed(fm1_ms);
        }
        break;
    }
    case MR_BLUETOOTH:                                  /* BLUETOOTH (D-1389): ON starts the radio at the first quiet moment
                                                         * (midi_ble.c ble_poll), OFF stops it; kept 5 s later without SAVE, as
                                                         * LIMITER, so a saved ON starts it at the next boot (D-1386) */
        if ((uint32_t)up != cfg.bluetooth) {
            cfg.bluetooth = (uint8_t)up;
            ble_forced = 0;
            gt_changed(fm1_ms);
        }
        break;
    case MR_LINK:                                       /* FM-1 LINK (#595): ON, this FM-1 leads: with the radio on it searches
                                                         * for the remembered FM-1, else the first heard, and connects to it
                                                         * (midi_ble.c blk_poll); kept 5 s later without SAVE, as BLUETOOTH, so
                                                         * it reconnects after the next boot's radio start */
        if ((uint32_t)up != link_on) {
            link_on = (uint8_t)up;
            if (up)
                link_sync &= (uint8_t)~3u;              /* (SYNC OFF: one radio, their state shared, #1836) */
            gt_changed(fm1_ms);
        }
        break;
    case MR_SYNC: {                                     /* SYNC (#1836, D-1476): OFF, LEAD, FOLLOW, kept 5 s later without SAVE
                                                         * as FM-1 LINK; LEAD or FOLLOW turns FM-1 LINK OFF (midi_ble.c
                                                         * bsync_poll takes the radio at its next pass) */
        uint32_t m = link_sync & 3u, k = m == LSYNC_FOLLOW ? 2u : m ? 1u : 0u, n = (uint32_t)clampi((int32_t)k + d, 0, 2);
        if (n != k) {
            m = n == 2u ? LSYNC_FOLLOW : n ? LSYNC_LEAD : LSYNC_OFF;
            link_sync = (uint8_t)((link_sync & ~3u) | m);
            if (m)
                link_on = 0;
            gt_changed(fm1_ms);
        }
        break;
    }
    case MR_SYNC_GROUP: {                               /* GROUP (#1836): A .. H, the leader's and its followers' */
        int32_t g = (int32_t)(link_sync >> 2 & 7u) + d;
        g = g < 0 ? 0 : g > 7 ? 7 : g;
        if ((uint32_t)g != (link_sync >> 2 & 7u)) {
            link_sync = (uint8_t)((link_sync & ~0x1Cu) | (uint32_t)g << 2);
            gt_changed(fm1_ms);
        }
        break;
    }
    case MR_SYNC_START:                                 /* START (D-1477): while LEAD, TOGETHER makes PLAY wait 250 ms so every
                                                         * follower starts on its tick; AT ONCE as made */
        if ((link_sync & 1u) && (uint32_t)up != ((link_sync & 3u) == LSYNC_LEAD_TOGETHER)) {
            link_sync = (uint8_t)((link_sync & ~3u) | (up ? LSYNC_LEAD_TOGETHER : LSYNC_LEAD));
            gt_changed(fm1_ms);
        }
        break;
    case MR_FORGET:                                     /* FORGET (#595): a turn right forgets the FM-1 remembered; a link
                                                         * to it ends, and FM-1 LINK searches for any FM-1 again */
        if (up && (link_peer[0] & LINK_PEER_ON)) {
            memset(link_peer, 0, sizeof link_peer);
            blk_forget();
            gt_changed(fm1_ms);
        }
        break;
    case MR_ROW_PREVIEW:                                /* ROW PREVIEW (#1636): OFF, a black key picks a drum row on the SEQ
                                                         * page silently (seq_ui.c seq_key); kept 5 s later without SAVE */
        if ((uint32_t)!up != cfg.row_quiet) {
            cfg.row_quiet = (uint8_t)!up;
            gt_changed(fm1_ms);
        }
        break;
    case MR_ASK:                                        /* ASK TO SAVE (D-908): OFF, a patch change on the panel loads without
                                                         * SAVE CHANGES? (help_ui.c ask_first); kept 5 s later without SAVE */
        if ((uint32_t)!up != cfg.ask_off) {
            cfg.ask_off = (uint8_t)!up;
            gt_changed(fm1_ms);
        }
        break;
    case MR_TUNING:                                     /* TUNING (#1795, tuning.h): EQUAL, JI C .. JI B, ADAPT, ADAPT C .. ADAPT B
                                                         * (#1834); MTS (a tuning received) sits past ADAPT B, so a turn left
                                                         * leaves it; the sounding notes move, and TUNING OUT sends it; kept 5 s
                                                         * later without SAVE */
        if (cfg.tun_key != TUN_MTS || d < 0) {
            int32_t v = (int32_t)TUN_PLACE((uint32_t)cfg.tun_key) + d;
            v = v < 0 ? 0 : v > (int32_t)TUN_LAST - 1 ? (int32_t)TUN_LAST - 1 : v;
            v = v < (int32_t)TUN_MTS ? v : v + 1;           /* (the place back to its value) */
            if ((uint32_t)v != cfg.tun_key) {
                tun_key((uint32_t)v);
                gt_changed(fm1_ms);
            }
        }
        break;
    case MR_TUN_OUT:                                    /* TUNING OUT (#1795): ON sends TUNING at once (not a tuning received) */
        if ((uint32_t)up != cfg.tun_out) {
            cfg.tun_out = (uint8_t)up;
            if (up && cfg.tun_key != TUN_MTS)
                tun_key(cfg.tun_key);
            gt_changed(fm1_ms);
        }
        break;
    case MR_CLICK: {                                    /* CLICK: OFF, COUNT-IN, ALWAYS (engine.h eng_click_mode), to the engine
                                                         * now; kept 5 s later without SAVE, as LIMITER */
        int32_t v = (int32_t)eng_click_get() + d;
        v = v < (int32_t)ENG_CLICK_OFF ? (int32_t)ENG_CLICK_OFF : v > (int32_t)ENG_CLICK_ALWAYS ? (int32_t)ENG_CLICK_ALWAYS : v;
        if ((uint32_t)v != eng_click_get()) {
            eng_click_mode((uint32_t)v);
            gt_changed(fm1_ms);
        }
        break;
    }
    case MR_QUICK: cfg.quick = (uint8_t)up; break;  /* the quick start after power-on (D-240, D-247) */
    case MR_CONTROLS:                                   /* CONTROLS (#552): CLASSIC, MODERN; at once (the bar says how to see the
                                                         * controls), kept without SAVE, as TEMPO (tempo_glo.h gt_changed) */
        if (CTL_LAYOUT != (uint8_t)up && !FM1_MODERN_ONLY_ON) {   /* (a prototype build: it stays MODERN, D-1777) */
            char m[40];
            cfg.layout = (uint8_t)up;
            gt_changed(fm1_ms);
            ctl_switched();
            put(put(put(m, "CONTROLS: "), CTL_LAYOUT_NAME[up]), "  (OCT-+OCT+ SHEET)")[0] = 0;
            ui_msg(m, 2000);
        }
        break;
    case MR_BPM: tempo_change(s, 1); break;             /* (MODERN's TIME > TEMPO K1, as PLAY held + PRESET turns it) */
    case MR_OUTPUT: {                                   /* STEREO, MONO (the sum on both sides), MONO L (on the left only), #612 */
        int32_t v = (int32_t)out_mono + d;
        out_mono = (uint8_t)(v < 0 ? 0 : v > 2 ? 2 : v);
        break;
    }
    case MR_EDITOR:                                     /* ALLOW, IGNORE (#702): a linked editor hears it at once (INFO's
                                                         * flags) and lets go; the firmware itself refuses nothing */
        if ((uint32_t)up != cfg.editor_ignore) {
            cfg.editor_ignore = (uint8_t)up;
            editor_info_due = 1;                        /* (main.c editor_poll: INFO, once the editor said HELLO) */
        }
        break;
    case MR_USB_RETURN: { int32_t v=(int32_t)di_level+d; di_level=(uint8_t)(v<0 ? 0 : v>100 ? 100 : v); break; }
    case MR_OUT35: out_off = (uint8_t)!up; break;      /* ON, OFF (#631, D-925): the speaker and the jack; USB audio plays on */
    case MR_TEMPO:                                      /* GLOBAL, PATCH (D-907): kept 5 s later, without SAVE */
        if ((uint32_t)up != gt_patch) {
            gt_set((uint32_t)up, 0u, fm1_ms);
            m1_tempo_now();
        }
        break;
    case MR_METER: {                                    /* TIME SIG (#1011): one meter a click, no wrap; kept 5 s later, without SAVE */
        int32_t v = (int32_t)gt_meter + d;
        v = v < 0 ? 0 : v > (int32_t)METER_N - 1 ? (int32_t)METER_N - 1 : v;
        if ((uint32_t)v != gt_meter) {
            gt_set_meter((uint32_t)v, fm1_ms);
            m1_tempo_now();
        }
        break;
    }
    case MR_EQ_LOW:                                     /* the master EQ (#1107): half a decibel a click; kept 5 s later, */
    case MR_EQ_MID:                                     /* without SAVE, as TEMPO (tempo_glo.h gt_changed) */
    case MR_EQ_HIGH: {
        volatile uint8_t *g = row == MR_EQ_LOW ? &meq_low : row == MR_EQ_MID ? &meq_mid : &meq_high;
        uint8_t v = meq_gain_of((int8_t)*g + s);
        if (v != *g) {
            *g = v;
            gt_changed(fm1_ms);
        }
        break;
    }
    case MR_EQ_FREQ: {                                  /* MID FREQ: a sixth of an octave a click */
        int32_t v = (int32_t)meq_freq + s;
        v = v < 0 ? 0 : v > (int32_t)MEQ_FREQS - 1 ? (int32_t)MEQ_FREQS - 1 : v;
        if ((uint32_t)v != meq_freq) {
            meq_freq = (uint8_t)v;
            gt_changed(fm1_ms);
        }
        break;
    }
    case MR_UPDATE:
    case MR_DEFAULTS:
    case MR_CLEAR_ALL:
    case MR_PADS_CLEAR:                             /* a turn right arms the row for GLO's hold (menu_fire), left disarms it */
        menu_armed = MR_COUNT;
        update_arm = 0;
        if (!up)
            break;
        if (test_input_recent()) {                  /* the device test mode (#291): a script never wipes or leaves the FM-1 */
            ui_msg(MSG_TEST_REFUSED, 2000);
            break;
        }
        menu_armed = (uint8_t)row;
        update_arm = fm1_ms | 1u;
        ui_msg(row == MR_UPDATE ? MSG_HOLD_UPDATE : row == MR_PADS_CLEAR ? MSG_HOLD_PADS : row == MR_CLEAR_ALL ? "HOLD GLO"
               : MSG_HOLD_RESET, MENU_ARM_MS);   /* (26 characters) */
        break;
    case MR_LEARN:
    case MR_MAPS:
    case MR_MAP_CLEAR:                              /* MIDI learn (midi_learn.c, #1067): LEARN turned right starts learn mode (D-939) */
    case MR_PADS_ON:
    case MR_PAD_ROW:
    case MR_PAD_CLEAR:                              /* the pad map (midi_learn.c, #1067) */
        map_step(row, s);
        break;
    default: break;
    }
    ui_dirty = 1;
}

/* the menu's page p, drawn whole (another layout), nothing armed */
static void menu_go(uint32_t p)
{
    menu_pg = (uint8_t)p;
    menu_armed = MR_COUNT;
    update_arm = 0;
    ui_dirty = 2;
}

/* HOME in the menu (panel.c home_tap, #1861): on a later page of its area, the area's first page (1); on the first, 0 (the
 * menu closes) */
static int menu_home(void)
{
    uint32_t p0 = MA_P0[menu_area()];
    if (menu_pg == p0)
        return 0;
    menu_go(p0);
    return 1;
}

/* the encoders while the menu is open (panel.c panel_encoders), as on a device page: SELECT the next / previous area on
 * its first page, ALGO the area's next / previous page, both wrapping (#1861); on SYSTEM > GUIDE K1..K4 scroll. A page of
 * settings' K1..K4 go on in panel.c as a device page's (pages_turn) */
static void menu_knobs(const int32_t *st)
{
    uint32_t a = menu_area(), p0 = MA_P0[a], n = MA_P0[a + 1u] - p0;
    if (st[0])
        menu_go(MA_P0[(a + (st[0] > 0 ? 1u : MA_COUNT - 1u)) % MA_COUNT]);
    else if (st[1] && n > 1u)
        menu_go(p0 + (menu_pg - p0 + (st[1] > 0 ? 1u : n - 1u)) % n);
    if (menu_pg == MP_GUIDE)
        manual_scroll(st[2] + st[3] + st[4] + st[5]);
}

/* the CPU load (INFO's CPU and CPU PEAK rows): the peak ISR time of the last half second, in % of the 128 frame half
 * buffer (2.9 ms). On an idle INFO tab only the two values are redrawn, not the page (#146). */
static void cpu_poll(void)
{
    static uint32_t t0;
    uint32_t pct, peak = cpu_peak;
    int shown;
    if (fm1_ms - t0 < 500u)
        return;
    t0 = fm1_ms;
    pct = eng_us_max * 100u / 2902u;
    if (eng_us_max > diag_us_peak)
        diag_us_peak = eng_us_max;
    eng_us_max = 0;
    if (pct > 999u)
        pct = 999u;
    if (pct > cpu_peak)
        cpu_peak = pct;
    shown = page == PAGE_MENU && menu_pg == MP_INFO && !ui_dirty;   /* (a pending redraw shows them anyway) */
    if (pct != cpu_pct) {
        cpu_pct = pct;
        if (shown)
            menu_value_draw(MR_CPU);
    }
    if (cpu_peak != peak && shown)
        menu_value_draw(MR_PEAK);
}

/* the battery on screen (ui.c ui_battery set it): by the loop's drawing (panel_draw), never by a key. LOW BATTERY in the
 * bar once, the cell in the top bar when its level changed, GLO > SYSTEM > INFO's BATTERY value when the reading changed */
static void batt_draw(void)
{
    static int32_t raw_shown = -1;
    static uint8_t lvl_shown = BATT_NONE - 1u;
    if (booting)
        return;
    if (batt_low_due) {
        batt_low_due = 0;
        ui_msg(MSG_LOW_BATTERY, 3000);
    }
    batt_mark_sync();
    if (batt_raw() != raw_shown || batt_shown() != lvl_shown) {
        raw_shown = batt_raw();
        lvl_shown = batt_shown();
        if (page == PAGE_MENU && menu_pg == MP_INFO && !ui_dirty)   /* (a pending redraw shows it anyway) */
            menu_value_draw(MR_BATT);
    }
}
