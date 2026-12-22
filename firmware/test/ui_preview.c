/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* Renders the device's LCD (firmware/src/ui.c) on the host into a PPM image, to look at the layout without a device.
 *   ui_preview OUT.ppm PRESET_INDEX [SELECTED_MODULE or DEVICE:PAGE [OCTAVE [PAGE [STEP [MENU_PAGE [GUIDE_LINE [POLY]]]]]]]
 * Environment: PATCHTOAST=1 PRESET's toast (the factory bank's slot; BANK=n: a bank of n filled slots instead, the patch
 * in slot SLOT, default the preset index), SANDBOX=1 sandbox mode before the editor's first page (the card), SANDBOX=2
 * with a page of the editor's (MIDIOUT=0: GLO > MIDI > NOTES > MIDI OUT off; SAVED=1 no unsaved edits, ARMED=1 a device armed), SANDBOX=3
 * an older editor's page, BATT=0..3 or 4 (USB) the battery's level, HELP=quick the quick
 * start, HELP=sheet the controls sheet over the page (HELP_TAB=1 its EVERYWHERE tab, HELP_TOP=n scrolled n rows) or HELP=ask
 * Save changes? for PRESET's next patch; EDITED=1 the patch with changes that are not saved (the edited dot); on the SEQ page
 * STEPS_LEN=n the track's length, HELD=k step k held, ARM=1 the track armed (#450); PAGE 11 the SONG page; MSG=text a message in the bar;
 * NAME=text the patch's name; DRUMBANK=n a kit's drum bank; OCTLEDS=1 the OCT lights' levels on stderr; ENVPAGE=1 the environment page; EXTCLK=1 MIDI clock sets the tempo; PATCHFILE=path plays that patch binary instead of the preset (PRESET_INDEX still names a slot)
 * tools/ui_preview.sh converts the image to PNG. With UI_PREVIEW_LIB defined it is only the host's stand-ins and the UI
 * (host_ui.h; panel_test.c includes it so). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define memset m_memset                     /* libc.c defines the freestanding versions */
#define memcpy m_memcpy
#define memcmp m_memcmp
#include "../src/libc.c"
#undef memset
#undef memcpy
#undef memcmp

#include "host_ui.h"

/* The host tests' region image (factory_region.h) has no LOGO section, so that help text for both layouts fits (export-defs).
 * Read the selected image as it ships (default MODERN) from the checkout's root: the logo the FM-1 gets
 * (D-1465). 0: in the region and scanned; -1: the file is missing or too long for the region */
#if defined(FM1_LAYOUT) && !FM1_LAYOUT
#define PREVIEW_LOGO_IMG "web/public/firmware/matryoshka-factory-legacy.bin"
#else
#define PREVIEW_LOGO_IMG "web/public/firmware/matryoshka-factory.bin"
#endif
static int preview_logo_region(void)
{
    FILE *f = fopen(PREVIEW_LOGO_IMG, "rb");
    size_t n;
    int more;
    if (!f)
        return -1;
    host_fr_blank();
    n = fread(host_fr_flash, 1, HOST_FR_SIZE, f);
    more = fgetc(f) != EOF;
    fclose(f);
    if (!n || more)
        return -1;
    fc_scan();
    return 0;
}

#ifndef UI_PREVIEW_LIB
static void m1_param_now(uint32_t mod, uint32_t par, int32_t v) { (void)mod; (void)par; (void)v; }   /* (host_ui.h: a harness's) */
static void screen_back(void) {}                   /* (panel.c's: midi_learn.c leaves the menu as a learn starts) */
static uint32_t pal_preset(uint32_t pos, char *out) { (void)pos; out[0] = 0; return 0; }   /* (no palette here: ui.c's NEXT bar) */
static int pal_here(uint32_t pos) { (void)pos; return 0; }
static int editor_live(void) { return 0; }
/* (held_ui.c's, which the preview leaves out: no held layer, no STEPS caps, D-1946) */
static const char *erase_hint(const ppage_t *pg, uint32_t k) { (void)pg; (void)k; return 0; }
static int hs_want(void) { return 0; }
static int hl_showing(uint32_t b) { (void)b; return 0; }
static uint32_t hv_krow_sig(void) { return 0; }
static uint32_t hv_krow(void) { return HL_NB + 1u; }
static void hv_krow_cells(int whole) { (void)whole; }
static uint32_t hv_fours(uint32_t b, uint32_t *at) { (void)b; *at = 0; return 0; }
static uint32_t hb_draw(uint32_t b, const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw)
{
    (void)b; (void)it; (void)n; (void)y0; (void)w; (void)draw;
    return 0;
}
/* (Save changes?, #1931: the factory patch after the one shown, as PRESET's next slot) */
static uint32_t preset_peek(int32_t d, char *name)
{
    uint32_t n = (uint32_t)(((int32_t)cur_preset + (d > 0 ? 1 : -1) + (int32_t)N_PRESETS) % (int32_t)N_PRESETS);
    snprintf(name, 21, "%s", PRESET_LIST[n].name);
    return n;
}
int main(int argc, char **argv)
{
    uint32_t i, p;
    FILE *f;
    if (argc < 3)
        return 2;
    p = (uint32_t)atoi(argv[2]);
    if (p >= N_PRESETS) {
        fprintf(stderr, "no such preset\n");
        return 1;
    }
    {   /* a copy of the preset; with argv[9] (parts, 1..8) all its modules go into one poly group of that many parts */
        uint8_t *bin = pv_bin;
        uint32_t len = PRESET_LIST[p].len;
        if (lz_unpack(PRESET_LIST[p].lz, PRESET_LIST[p].lz_len, bin, sizeof pv_bin) != (int32_t)len) {
            fprintf(stderr, "preset %u does not unpack\n", p);
            return 1;
        }
        if (argc > 9 && !bin[3] && len + ENG_GROUP_REC + bin[2] <= sizeof pv_bin) {
            uint32_t extra = ENG_GROUP_REC + bin[2];
            memmove(bin + 8 + extra, bin + 8, len - 8u);
            memset(bin + 8, 0, extra);
            bin[3] = 1;
            bin[8] = (uint8_t)atoi(argv[9]);
            for (i = 0; i < ENG_MAX_PARTS; i++)
                bin[8 + 4 + 5 * i + 4] = 100;      /* each part's level */
            for (i = 0; i < bin[2]; i++)
                bin[8 + ENG_GROUP_REC + i] = 1;  /* eng_load keeps delay, reverb, chorus, granular and output out */
            len += extra;
        }
        if (getenv("PATCHFILE")) {                          /* a patch binary from a file instead (a golden kit, a panel fixture) */
            FILE *pf = fopen(getenv("PATCHFILE"), "rb");
            if (!pf) {
                fprintf(stderr, "no such file\n");
                return 1;
            }
            len = (uint32_t)fread(bin, 1, sizeof pv_bin, pf);
            fclose(pf);
        }
        pv_len = len;
        if (eng_load(bin, len)) {
            fprintf(stderr, "eng_load failed\n");
            return 1;
        }
    }
    {   /* one block, so the modules have computed their effective parameters */
        static int32_t l[128], r[128];
        eng_render(l, r, 128);
    }
    sel = argc > 3 ? (uint32_t)atoi(argv[3]) : 0u;
    if (argc > 3 && strchr(argv[3], ':'))                   /* the device page: DEVICE:PAGE */
        pages_focus((uint32_t)atoi(argv[3]), (uint32_t)atoi(strchr(argv[3], ':') + 1));
    if (getenv("PATCHTOAST")) {                             /* PRESET's toast (#170) */
        uint32_t n = getenv("BANK") ? (uint32_t)atoi(getenv("BANK")) : N_PRESETS;
        pages_ensure();                                     /* (a fresh patch would end it) */
        bank_mask = n >= 64u ? ~(uint64_t)0 : ((uint64_t)1 << n) - 1u;
        cur_preset = getenv("SLOT") ? (uint32_t)atoi(getenv("SLOT")) - 1u : p;
        fm1_ms = 1;
        toast_start();
    }
    if (getenv("BATT")) {                                   /* the battery's level (4: USB) */
        int b = atoi(getenv("BATT"));
        batt_usb = b == 4;
        batt_lvl = (uint8_t)(b >= 0 && b <= 3 ? b : 3);
    }
    octave = argc > 4 ? atoi(argv[4]) : 0;
    page = argc > 5 ? (uint8_t)atoi(argv[5]) : 0u;          /* 5: menu, 8: SEQ (SELECTED_MODULE = the track) */
    if (argc > 6)                                           /* the transport running */
        eng_transport(atoi(argv[6]) != 0);
    if (page == PAGE_SEQ) {                                 /* the SEQ page: the track, a muted one, the playhead some steps in */
        static int32_t l[128], r[128];
        seq_trk = (uint8_t)sel;
        if (eng_steps_count() > 2)
            eng_steps_mute((uint32_t)eng_steps_module(2), 1);
        for (i = 0; i < 300u; i++)
            eng_render(l, r, 128);
        seq_rec = argc > 7 && atoi(argv[7]) != 0;
        if (getenv("STEPS_LEN") && eng_steps_module(seq_trk) >= 0)
            eng_set_param((uint32_t)eng_steps_module(seq_trk), STEPS_P_LEN, atoi(getenv("STEPS_LEN")) << 16);
        if (getenv("SWING") && eng_steps_module(seq_trk) >= 0)   /* SWING=n: the track's swing in % (#1930: SW 68% 8THS) */
            eng_set_param((uint32_t)eng_steps_module(seq_trk), STEPS_P_SWING, atoi(getenv("SWING")) << 16);
        if (getenv("ARM"))                                  /* ARM=1: the track armed, as opening the page arms it (#395) */
            seq_arm_shown(0);
        if (getenv("HELD"))
            seq_held = (int8_t)atoi(getenv("HELD"));
        if (getenv("STEPREC") && eng_steps_module(seq_trk) >= 0) {   /* STEPREC=n: step record on step n (#532), the view on
                                                     * its 16 steps */
            sr_on = 1;
            sr_trk = seq_trk;
            sr_gen = eng_generation();
            sr_k = (uint8_t)(atoi(getenv("STEPREC")) - 1);
            seq_pg = (uint8_t)(sr_k / 16u);
        }
    }
    if (page == PAGE_SONG)                                  /* the SONG page (#375) */
        song_prep();
    booting = 0;
    if (argc > 7) {                                         /* page 5: the menu's page (ui.c MP_*: 0 TIME > TEMPO .. 14 SYSTEM >
                                                             * GUIDE, #1861). VELLEVEL=% sets VEL TO LEVEL (D-1460), CLKDELAY=ms
                                                             * CLOCK IN DELAY (#870), MPE=n MPE ON with n member channels, MPEMODE=0/1/2
                                                             * OFF / AUTO / ON instead (#1404) */
        int t = atoi(argv[7]);
        menu_pg = (uint8_t)(t < 0 ? 0 : t >= MP_COUNT ? MP_COUNT - 1 : t);
        if (getenv("CLKDELAY"))
            cfg.clock_delay = (uint8_t)atoi(getenv("CLKDELAY"));
        if (getenv("MPE")) {
            cfg.mpe = MPE_ON;
            mpe_zone_n = (uint8_t)atoi(getenv("MPE"));
        }
        if (getenv("MPEMODE"))
            cfg.mpe = (uint8_t)atoi(getenv("MPEMODE"));
        if (getenv("VELLEVEL"))
            cfg.vel_level = (uint8_t)atoi(getenv("VELLEVEL"));
    }
    if (argc > 8) {                                         /* .. and the first line of the manual */
        int t = atoi(argv[8]), max = (int)man_n() - (int)MAN_VIS;
        man_top = (uint32_t)(t < 0 ? 0 : t > max ? max : t);
    }
    patch_label = getenv("NAME") ? getenv("NAME") : PRESET_LIST[p].name;   /* NAME=text: the patch's name instead */
    if (getenv("MIDIOUT"))
        cfg.midi_out = (uint8_t)atoi(getenv("MIDIOUT"));
    if (getenv("EXTCLK"))                                   /* MIDI clock sets the tempo (the menu's TEMPO row: GLOBAL EXT) */
        eng_clock_external(1);
    if (getenv("OUT35"))                                    /* OUT35=0: GLO > SOUND > OUTPUT > 3.5MM OUT OFF, its mark in the footer (#631) */
        out_off = (uint8_t)!atoi(getenv("OUT35"));
    if (getenv("SANDBOX")) {                                /* sandbox mode: the card, or (2) a page of the editor's, (3) an
                                                             * older editor's (no device, group or tempo fields) */
        sandbox_live(1, 5000);
        if (atoi(getenv("SANDBOX")) >= 2) {
            static sb_page_t s;
            static const char *const LAB[3] = {"Cutoff", "Resonance", "Wave"}, *const VAL[3] = {"2.40", "0.62", "SAW"};
            static const uint8_t POS[3] = {150, 158, 0};
            uint32_t k;
            s.rows = 7;
            s.index = 2;
            s.count = 5;
            strcpy(s.patch, "Sol 29N XL");
            strcpy(s.dev, "Sol filter");
            strcpy(s.page, "FILTER 1/2");
            for (k = 0; k < 3u; k++) {
                strcpy(s.label[k], LAB[k]);
                strcpy(s.value[k], VAL[k]);
                s.pos[k] = POS[k];
                s.steps[k] = k == 2u ? 4u : 0u;
            }
            strcpy(s.unit[0], "kHz");
            if (atoi(getenv("SANDBOX")) == 3)
                sb_guess(&s);
            else {                                          /* the third of five devices, its second group of three, the
                                                             * group's first page of two; 128 bpm, edited, nothing armed */
                s.ext = 1;
                s.ndev = 5;
                s.dev_at = 2;
                s.ngroup = 3;
                s.group_at = 1;
                s.npage = 2;
                s.page_at = 0;
                s.tempo = 128;
                s.flags = getenv("SAVED") ? 0u : SB_UNSAVED;
                s.armed = getenv("ARMED") ? 1u : 0u;
            }
            m1_sandbox(&s);
        }
    }
    if (getenv("ENVPAGE"))                                  /* ENVPAGE=1: the environment page (ENV) */
        page = PAGE_ENV;
    if (getenv("DRUMBANK"))                                 /* DRUMBANK=n: the black keys on a kit's bank n (0 the first, D-520) */
        drum_bank = (uint8_t)atoi(getenv("DRUMBANK"));
    if (getenv("EDITED"))                                   /* EDITED=1: the patch has changes that are not saved (the
                                                             * edited dot, #1931) */
        m1_edited = 1;
    if (page == 9u && !getenv("ENVPAGE")) {                 /* the loading screen, the bar 60 % in (PLAIN=1: without the logo) */
        if (preview_logo_region())
            fprintf(stderr, "%s missing: the loading screen without the logo\n", PREVIEW_LOGO_IMG);
        splash_draw(getenv("PLAIN") != 0);
        splash_line("LOADING PATCH");
        splash_bar(SPLASH_BAR_W * 3u / 5u);
    } else
        screen_idle();
    if (getenv("MSG"))                                      /* a message in the bar, over the page (#450: its 26 characters) */
        ui_msg(getenv("MSG"), 1000);
    if (getenv("HELP")) {                                   /* a card over the page (help_ui.c): the quick start, or the sheet on
                                                             * HELP_TAB (1: EVERYWHERE) from row HELP_TOP */
        help_open(!strcmp(getenv("HELP"), "quick") ? HELP_QUICK : !strcmp(getenv("HELP"), "ask") ? HELP_ASK : HELP_SHEET);
        help_ask_turn = 1;                                  /* (HELP=ask: Save changes? for PRESET's next patch, #1931) */
        help_tab = (uint8_t)(getenv("HELP_TAB") ? atoi(getenv("HELP_TAB")) : 0);
        help_top = (uint8_t)(getenv("HELP_TOP") ? atoi(getenv("HELP_TOP")) : 0);
        help_draw();
        screen_idle();                                      /* (the page again: the dim frame around the card) */
    }
    if (getenv("SIDE")) {                                   /* SEQ's sidebar (SEQ held alone a moment, help_ui.c seq_side_draw);
                                                             * LREC=1: REC records the device page's track, armed (live_rec) */
        if (getenv("LREC")) {
            int m;
            pages_ensure();
            m = pg_cur_dev < pg_ndev && pg_dev[pg_cur_dev].track < pg_ndev ? pg_track_mod(pg_dev[pg_cur_dev].track) : -1;
            if (m >= 0) {
                eng_arm_mask(mset_one((uint32_t)m));
                eng_transport(1);
                {
                    static int32_t l[128], r[128];
                    for (i = 0; i < 100u; i++)   /* (the playhead under way: eng_steps_pos) */
                        eng_render(l, r, 128);
                }
                seq_rec = 1;
            }
        }
        seq_side_open();
        screen_idle();
        seq_side_draw();
    }
    if (getenv("OCTLEDS")) {                                /* OCTLEDS=1: the OCT lights' levels (0 dark, 1 the glow, 2 the mid
                                                             * level, 3 lit; oct_leds.h) on stderr, OCT- then OCT+ */
        leds_octave();
        for (i = 0; i < 2u; i++) {
            uint32_t lit = host_led_mask(fm1_led, 0) >> i & 1u, mid = host_led_mask(fm1_led_mid, 0) >> i & 1u;
            fprintf(stderr, "%u%s", lit ? 3u : mid ? 2u : host_led_mask(fm1_led_dim, 0) >> i & 1u, i ? "\n" : " ");
        }
    }
    f = fopen(argv[1], "wb");
    fprintf(f, "P6\n240 240\n255\n");
    for (i = 0; i < 240u * 240u; i++) {
        uint16_t c = fb[i];
        fputc(((c >> 11) & 31u) * 255u / 31u, f);
        fputc(((c >> 5) & 63u) * 255u / 63u, f);
        fputc((c & 31u) * 255u / 31u, f);
    }
    fclose(f);
    return 0;
}
#endif
