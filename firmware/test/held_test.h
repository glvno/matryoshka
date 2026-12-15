/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The held layers (held_ui.c, D-1900, D-1901, D-1902): every button that is the held part of a combination, held alone a
 * moment, shows its combinations where the FM-1 is: the keys on the right, the rest in a bottom bar, both overlays over
 * the page at its full size; the first combination keeps only its side; the release still does the button's job.
 * Included by panel_test.c after nudge_test.h (SEQ's and PLAY's own checks are there: seq_side_suite, teach_suite).
 * HELD_SNAP=dir: each layer as dir/NAME.ppm, to look at */

static void held_snap(const char *name)
{
    char path[512];
    const char *d = getenv("HELD_SNAP");
    if (!d)
        return;
    snprintf(path, sizeof path, "%s/%s.ppm", d, name);
    snap_to(path);
}
static void held_down(uint32_t id, uint32_t ms)
{
    panel_held |= 1u << id;
    panel_edges(1u << id, 0);
    later(ms);
}
static void held_up(uint32_t id)
{
    panel_held &= ~(1u << id);
    panel_edges(0, 1u << id);
    loop();
}
/* the SEQ page on track t, stopped, nothing armed but what the page arms */
static void held_seq_page(uint32_t t)
{
    page_show(0);
    loop();
    seq_select(t);
    page_set(PAGE_SEQ);
    later(NUDGE_MS + 100u);
}
/* white key i's (0..9) / black key i's (0..7) background on the key side, at its right end (no text there) */
static uint16_t hk_white(uint32_t i) { return px(OVL_SX + KS_WE - 2u, KS_Y0 + i * KS_P + KS_P - 2u); }
static uint16_t hk_black(uint32_t i)
{
    static const uint8_t AT[8] = {1, 2, 3, 5, 6, 8, 9, 10};
    return px(239u, KS_Y0 + AT[i] * KS_P - KS_BT / 2u + 1u);
}
/* the patch's first cable as if from Main's jack of patch button b (ENV 2, SEL 1: a Gate wired), or back (b < 0) */
static void held_wire(int b)
{
    static uint8_t m0, p0;
    if (b >= 0) {
        m0 = E.from_m[0];
        p0 = E.from_p[0];
        E.from_m[0] = (uint8_t)eng_find(T_FM1);
        E.from_p[0] = (uint8_t)(FM1_O_FX + (uint32_t)b);
    } else {
        E.from_m[0] = m0;
        E.from_p[0] = p0;
    }
}

/* the layer's sides are overlays (D-1902): the page under them is drawn at its full size, every pixel and text of it
 * left of the key side and above the bar as with nothing held; the bar is as tall as its lines; partial redraws while
 * it plays land as a whole redraw would; the release leaves the page as a whole redraw draws it */
static void held_overlay_suite(void)
{
    static uint16_t was[240 * 240];
    static scr_text_t full[SCR_N];
    uint8_t it[HL_MAX];
    uint32_t x, y, bad = 0, i, j, nt = 0, miss = 0, hid = 0, lines, sides, sig;
    char m[128];
    held_seq_page(0);
    if (eng_transport_running())
        tap(BTN_PLAY);
    later(NUDGE_MS + 100u);
    ui_full = 1;
    loop();
    memcpy(was, fb, sizeof was);
    memcpy(full, scr_text, sizeof full);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    check("(SEQ held on the drum grid: key side and bar over the page)", hl_b == HL_SEQ && hl_side == (HL_KEYS | HL_BAR)
          && lcd_ovl == OVL_HELD && lcd_ovl_kx == OVL_SX && lcd_ovl_ky1 == 240u);
    for (y = 0; y < lcd_ovl_by; y++)
        for (x = 0; x < (y < OVL_SY0 ? 240u : OVL_SX); x++)
            bad += fb[y * 240u + x] != was[y * 240u + x];
    snprintf(m, sizeof m, "the page full size under the layer: every pixel left of the keys and above the bar as unheld (%u differ)", (unsigned)bad);
    check(m, bad == 0u);
    lines = hl_bar(it, hl_rows(hl_b, it, &sides, &sig), 0, OVL_SX, 0);
    snprintf(m, sizeof m, "  the bar as tall as its %u lines: its top rule at 240 - 5 - 12 x lines, the page right above it", (unsigned)lines);
    check(m, lines >= 2u && lines <= 7u && lcd_ovl_by == 240u - 5u - HB_PITCH * lines && px(4u, lcd_ovl_by) == P_SKY && px(4u, lcd_ovl_by + 1u) == P_SKY
          && px(70u, lcd_ovl_by - 1u) == was[(lcd_ovl_by - 1u) * 240u + 70u]);
    for (i = 0; i < SCR_N; i++) {
        const scr_text_t *t = &full[i];
        if (!t->w || t->y < OVL_SY0)
            continue;
        if (t->x + t->w <= OVL_SX && t->y + t->h <= lcd_ovl_by) {
            nt++;
            for (j = 0; j < SCR_N; j++)
                if (scr_text[j].w && !strcmp(scr_text[j].s, t->s) && scr_text[j].x == t->x && scr_text[j].y == t->y
                    && scr_text[j].w == t->w && scr_text[j].h == t->h)
                    break;
            if (j == SCR_N) {
                printf("      (not where it was: %s at %u,%u)\n", t->s, t->x, t->y);
                miss++;
            }
        } else if (t->x >= OVL_SX || t->y >= lcd_ovl_by)
            for (j = 0; j < SCR_N; j++)
                if (scr_text[j].w && !strcmp(scr_text[j].s, t->s) && scr_text[j].x == t->x && scr_text[j].y == t->y) {
                    printf("      (reported under a side: %s at %u,%u)\n", t->s, t->x, t->y);
                    hid++;
                }
    }
    snprintf(m, sizeof m, "the screen as text: the page's %u uncovered texts where they were, none under a side", (unsigned)nt);
    check(m, nt > 4u && miss == 0u && hid == 0u);
    held_snap("seq-drum");
    held_up(BTN_SEQ);
    bad = fb_stale();
    snprintf(m, sizeof m, "  SEQ let go: the page whole again, as a whole redraw draws it (%u differ)", (unsigned)bad);
    check(m, hl_b == HL_NONE && lcd_ovl == OVL_NONE && bad == 0u);
    later(NUDGE_MS + 100u);

    tap(BTN_PLAY);                                      /* playing: the playhead redraws its cells while SEQ's layer shows */
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    for (i = 0; i < 12u; i++) {
        blocks(60);
        loop();
    }
    memcpy(was, fb, sizeof was);
    ui_full = 1;
    loop();
    for (i = 0, bad = 0; i < 240u * 240u; i++)
        bad += fb[i] != was[i];
    snprintf(m, sizeof m, "  playing: the playhead's partial redraws land as a whole redraw does, the layer untouched (%u differ)", (unsigned)bad);
    check(m, hl_side == (HL_KEYS | HL_BAR) && eng_transport_running() && bad == 0u);
    held_up(BTN_SEQ);
    bad = fb_stale();
    snprintf(m, sizeof m, "  let go while playing: nothing of the layer left (%u differ)", (unsigned)bad);
    check(m, bad == 0u);
    tap(BTN_PLAY);
    blocks(400);
    later(NUDGE_MS + 100u);
}

static void held_suite(void)
{
    int drums, pat;
    check("(<7PH: DRUMS a drum grid, PATTERN a piano roll)", load("<7PH") == 0 && eng_steps_count() == 2);
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    if (eng_transport_running())
        tap(BTN_PLAY);
    drums = eng_steps_module(0);
    pat = eng_steps_module(1);
    eng_arm_mask(s64(0));
    later(NUDGE_MS + 100u);

    held_overlay_suite();

    /* ---- REC: the key side alone (black n arms track n), over the page's right edge; on the SEQ page white n step records */
    page_show(0);
    eng_arm_mask(s64(0));
    later(NUDGE_MS + 100u);
    held_down(BTN_REC, HL_VIEW_MS - 100u);
    check("REC held 0.5 s: no layer yet", hl_b == HL_NONE);
    later(200u);
    check("REC held 0.7 s on a device page: its key side alone over the page's right edge, the footer whole (D-920's ARM: line gone)",
          hl_b == HL_REC && hl_side == HL_KEYS && lcd_ovl == OVL_HELD && lcd_ovl_kx == OVL_SX && lcd_ovl_ky1 == OVL_SY1
          && lcd_ovl_by == 240u && on_screen("arm")
          && on_screen_whole("DRUMS") && on_screen_whole("PATTERN") && !on_screen("ARM:"));
    check("  black keys 1, 2 the tracks (plain), 3..8 grey (no track), the white keys plain and blank (they play)",
          hk_black(0) == P_NIGHT && hk_black(1) == P_NIGHT && hk_black(2) == P_DIM && hk_black(7) == P_DIM && hk_white(0) == P_SAND
          && !on_screen("step 1"));
    held_snap("rec-device");
    panel_keys(1u << 1);                                /* REC + black key 1: DRUMS armed, its key sky with a * */
    loop();
    panel_keys(0);
    loop();
    check("  REC + black key 1: DRUMS armed, its key sky, DRUMS*; the layer stays (its key side)",
          mset_has(eng_arm_mask_get(), (uint32_t)drums) && hl_side == HL_KEYS && hk_black(0) == help_pct(P_SKY, 75u)
          && on_screen_whole("DRUMS*"));
    held_up(BTN_REC);
    check("  REC let go: the layer goes, nothing records (a combination was used)", hl_b == HL_NONE && !lcd_ovl && !seq_rec
          && !eng_transport_running());
    later(NUDGE_MS + 100u);
    held_down(BTN_REC, HL_VIEW_MS + 100u);              /* a look, then let go: REC records, as its tap does */
    check("REC held 0.7 s again: DRUMS shown armed", hl_b == HL_REC && on_screen_whole("DRUMS*"));
    held_up(BTN_REC);
    check("  let go with no combination: REC records (the transport starts), the layer gone", seq_rec && eng_transport_running()
          && hl_b == HL_NONE);
    tap(BTN_REC);
    tap(BTN_PLAY);
    blocks(400);
    later(NUDGE_MS + 100u);
    held_seq_page(0);
    held_down(BTN_REC, HL_VIEW_MS + 100u);
    check("REC held on the drum grid: the tracks on the black keys, white n step n (step record from there), keys alone",
          hl_b == HL_REC && hl_side == HL_KEYS && on_screen_whole("step 1") && on_screen_whole("step 10") && on_screen("step rec"));
    held_snap("rec-drum");
    held_up(BTN_REC);
    later(NUDGE_MS + 100u);
    held_seq_page(1);
    held_down(BTN_REC, HL_VIEW_MS + 100u);
    check("REC held on the piano roll: the same", hl_b == HL_REC && hl_side == HL_KEYS && on_screen_whole("step 1"));
    held_snap("rec-roll");
    held_up(BTN_REC);
    later(NUDGE_MS + 100u);

    /* ---- FX and LFO: only where they belong to the page (the SEQ and SONG pages) */
    page_show(0);
    later(NUDGE_MS + 100u);
    held_down(BTN_ACC, HL_VIEW_MS + 100u);
    check("FX held on a device page: no layer (FX is the patch's there)", hl_b == HL_NONE && !lcd_ovl);
    held_up(BTN_ACC);
    held_down(BTN_LFO, HL_VIEW_MS + 100u);
    check("LFO held on a device page: no layer", hl_b == HL_NONE && !lcd_ovl);
    held_up(BTN_LFO);
    later(NUDGE_MS + 100u);
    held_seq_page(0);
    held_down(BTN_ACC, HL_VIEW_MS + 100u);
    check("FX held on the drum grid: white n accents step n on the key side, the black keys plain (they keep their job)",
          hl_b == HL_FX && (hl_side & HL_KEYS) && on_screen("accent") && on_screen_whole("step 1") && hk_black(0) == P_NIGHT);
    held_snap("fx-drum");
    held_up(BTN_ACC);
    later(NUDGE_MS + 100u);
    held_down(BTN_LFO, HL_VIEW_MS + 100u);
    check("LFO held on the drum grid: white n ties step n on the keys, FX row drone in the bar, over the page",
          hl_b == HL_LFO && hl_side == (HL_KEYS | HL_BAR) && lcd_ovl == OVL_HELD && on_screen("tie") && on_screen("row drone")
          && on_screen("LFO +"));
    held_snap("lfo-drum");
    held_up(BTN_LFO);
    later(NUDGE_MS + 100u);
    held_seq_page(1);
    held_down(BTN_ACC, HL_VIEW_MS + 100u);
    check("FX held on the piano roll: its bar alone (KEYS accent stays in the list, D-1901), the page whole",
          hl_b == HL_FX && hl_side == HL_BAR && lcd_ovl == OVL_HELD && on_screen("KEYS") && on_screen("accent"));
    held_snap("fx-roll");
    held_up(BTN_ACC);
    later(NUDGE_MS + 100u);

    /* ---- SEL: the roll's keys named by their pitch, its bar; none while the patch wires SEL's jack */
    held_down(BTN_SEL, HL_VIEW_MS + 100u);
    check("SEL held on the piano roll: each key named by its pitch (white 1 F3 .. black 8 A#4), SELECT nudge in the bar",
          hl_b == HL_SEL && hl_side == (HL_KEYS | HL_BAR) && on_screen("jump there") && on_screen_whole("F3")
          && on_screen_whole("A#4") && on_screen("nudge"));
    held_snap("sel-roll");
    held_up(BTN_SEL);
    check("  SEL let go with no combination: the SONG page, as SEL's tap", page == PAGE_SONG && hl_b == HL_NONE);
    tap(BTN_SEL);
    held_seq_page(1);
    held_wire(1);
    held_down(BTN_SEL, HL_VIEW_MS + 100u);
    check("SEL held while the patch wires SEL's jack (a Gate): no layer (D-1900)", hl_b == HL_NONE && !lcd_ovl);
    held_up(BTN_SEL);
    held_wire(-1);
    if (page == PAGE_SONG)
        tap(BTN_SEL);
    later(NUDGE_MS + 100u);
    held_seq_page(1);
    held_down(BTN_SEL, HL_VIEW_MS + 100u);
    enc(0, 1);                                          /* SEL + SELECT (nudge): the key side closes, the bar stays */
    check("  SEL + SELECT: the view a pitch on; the keys close, the bar alone (rule C)", hl_side == HL_BAR && lcd_ovl == OVL_HELD);
    held_up(BTN_SEL);
    check("  let go: no SONG page (a combination was used)", page == PAGE_SEQ && hl_b == HL_NONE);
    later(NUDGE_MS + 100u);

    /* ---- PLAY on the SEQ page; ENV: SAVE save preset, none while its jack is wired */
    held_seq_page(0);
    held_down(BTN_PLAY, HL_VIEW_MS + 100u);
    check("PLAY held on the drum grid: its bar alone (PRESET tempo, GLO tap tempo)", hl_b == HL_PLAY && hl_side == HL_BAR
          && on_screen("tap tempo"));
    held_snap("play-drum");
    tap(BTN_GLO);                                       /* PLAY + GLO (tap tempo): a button keeps the bar */
    check("  PLAY + GLO: the bar stays (its side)", hl_side == HL_BAR);
    held_up(BTN_PLAY);
    check("  let go: the transport stays stopped (a combination was used)", !eng_transport_running() && hl_b == HL_NONE);
    later(TAP_GAP_MS + NUDGE_MS);
    page_show(0);
    loop();
    {
        uint32_t k;
        for (k = 0; k < 16u && !hc_dev_store(); k++)
            enc(0, 1);
        check("(a device page of an assembly, which keeps presets)", hc_dev_store() && page == 0u);
    }
    later(NUDGE_MS + 100u);
    held_down(BTN_ENV, HL_VIEW_MS - 100u);
    check("ENV held 0.5 s: no layer yet", hl_b == HL_NONE);
    later(200u);
    check("ENV held 0.7 s: its bar alone, one line: SAVE save preset", hl_b == HL_ENV && hl_side == HL_BAR && lcd_ovl == OVL_HELD
          && lcd_ovl_by == 240u - 5u - HB_PITCH && on_screen("ENV +") && on_screen("save preset"));
    held_snap("env-device");
    held_up(BTN_ENV);
    check("  let go with no combination: the environment opens, as ENV's tap", page == PAGE_ENV && hl_b == HL_NONE);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    held_wire(2);
    held_down(BTN_ENV, HL_VIEW_MS + 100u);
    check("ENV held while the patch wires ENV's jack (a Gate): no layer (D-1900)", hl_b == HL_NONE && !lcd_ovl);
    held_up(BTN_ENV);
    held_wire(-1);
    if (page == PAGE_ENV)
        tap(BTN_HOME);
    later(NUDGE_MS + 100u);

    /* ---- HOME: the palette and its bar; a key keeps the palette alone, as D-942's keys always did */
    held_down(BTN_HOME, PAL_VIEW_MS + 50u);
    check("HOME held 0.35 s on a device page: the palette, HOME's bar over the page's foot", hl_b == HL_HOME && pal_view
          && lcd_ovl == OVL_HELD && on_screen("patches") && on_screen("MIDI learn"));
    held_snap("home-device");
    panel_keys(1u << 0);                                /* HOME + a white key (no palette key): taken; the bar closes */
    loop();
    panel_keys(0);
    loop();
    check("  HOME + a key: the palette alone, the bar gone (rule C)", pal_view && hl_side == HL_KEYS && lcd_ovl == OVL_HELD
          && !on_screen("MIDI learn"));
    held_up(BTN_HOME);
    check("  let go: nothing else (HOME's release only closes it, D-942)", hl_b == HL_NONE && !pal_view && !lcd_ovl && page == 0u);
    later(NUDGE_MS + 100u);
    held_seq_page(0);
    held_down(BTN_HOME, PAL_VIEW_MS + 50u);
    check("HOME held on the drum grid: the palette and PRESET patches", hl_b == HL_HOME && pal_view && on_screen("patches")
          && !on_screen("fine"));
    held_snap("home-drum");
    held_up(BTN_HOME);
    later(NUDGE_MS + 100u);

    /* ---- more pages: SEQ on the roll and after a mute, HOME in the menu, FX on the SONG page, SEL on a big kit */
    held_seq_page(1);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    check("SEQ held on the piano roll: the tracks on its keys, its bar, the roll full size under them", hl_b == HL_SEQ
          && hl_side == (HL_KEYS | HL_BAR) && on_screen_whole("PATTERN") && on_screen("swing note"));
    held_snap("seq-roll");
    held_up(BTN_SEQ);
    later(NUDGE_MS + 100u);
    held_seq_page(0);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    panel_keys(1u << 1);
    loop();
    panel_keys(0);
    loop();
    check("SEQ + black key 1 on the drum grid: KICK muted, its key grey, the keys alone over the grid",
          hl_side == HL_KEYS && lcd_ovl == OVL_HELD && hk_black(0) == P_DIM && rows_any((uint32_t)drums));
    held_snap("seq-drum-afterkey");
    panel_keys(1u << 1);
    loop();
    panel_keys(0);
    loop();
    held_up(BTN_SEQ);
    later(NUDGE_MS + 100u);
    if (eng_steps_count()) {
        tap(BTN_SEL);                                   /* the SONG page */
        later(NUDGE_MS + 100u);
        held_down(BTN_ACC, HL_VIEW_MS + 100u);
        check("FX held on the SONG page: its bar alone, K1 duplicate", page == PAGE_SONG && hl_b == HL_FX && hl_side == HL_BAR
              && on_screen("duplicate"));
        held_snap("fx-song");
        held_up(BTN_ACC);
        tap(BTN_SEQ);
        later(NUDGE_MS + 100u);
    }
    page_show(0);
    later(NUDGE_MS + 100u);
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    held_down(BTN_HOME, PAL_VIEW_MS + 50u);
    check("HOME held in the settings menu: the palette alone (PRESET's patches are the menu's own there)",
          page == PAGE_MENU && hl_b == HL_HOME && hl_side == HL_KEYS && lcd_ovl == OVL_HELD);
    held_snap("home-menu");
    held_up(BTN_HOME);
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    held_down(BTN_PLAY, HL_VIEW_MS + 100u);
    held_snap("play-device");
    held_up(BTN_PLAY);
    if (eng_transport_running())
        tap(BTN_PLAY);
    blocks(400);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    held_snap("seq-device");
    held_up(BTN_SEQ);
    if (page != 0u)
        tap(BTN_SEQ);
    later(NUDGE_MS + 100u);

    /* ---- the other buttons and the sandbox: nothing */
    page_show(0);
    later(NUDGE_MS + 100u);
    {
        static const uint8_t NONE_BTNS[4] = {BTN_OCT_DOWN, BTN_OCT_UP, 6u, 10u}   /* (EDIT 6, ARP 10) */;
        uint32_t k, any = 0;
        for (k = 0; k < 4u; k++) {
            held_down(NONE_BTNS[k], HL_VIEW_MS + 100u);
            any |= hl_b != HL_NONE || lcd_ovl;
            held_up(NONE_BTNS[k]);
            later(NUDGE_MS + 100u);
        }
        check("OCT-, OCT+, EDIT, ARP held alone: no layer", !any);
    }
    (void)pat;
    check("(808 KIT: a drum track of more than 8 rows)", load("808 KIT") == 0);
    pv_gen++;
    page_show(0);
    screen_patch();
    later(2000);
    held_seq_page(0);
    held_down(BTN_SEL, HL_VIEW_MS + 100u);
    check("SEL held on a drum grid of more than 8 rows: its bar alone, OCT-/+ 8 rows", hl_b == HL_SEL && hl_side == HL_BAR
          && on_screen("8 rows"));
    held_snap("sel-drum");
    held_up(BTN_SEL);
    if (page == PAGE_SONG)
        tap(BTN_SEL);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    held_snap("seq-drum-808");
    held_up(BTN_SEQ);
    later(NUDGE_MS + 100u);
    check("(909 KIT)", load("909 KIT") == 0);
    pv_gen++;
    page_show(0);
    screen_patch();
    later(2000);
    held_seq_page(0);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    check("SEQ held on the 909 Kit's drum grid: LOW TOM and MID TOM whole on their white keys, in the smaller FONT_XS (D-1902)",
          hl_b == HL_SEQ && on_screen_whole("LOW TOM") && on_screen_whole("MID TOM") && text_w(&FONT_S, "MID TOM", -1) > KS_WE - 4u);
    held_snap("seq-drum-909");
    held_up(BTN_SEQ);
    later(NUDGE_MS + 100u);
    check("(SCROUNGE: 8 tracks)", load("SCROUNGE") == 0 && eng_steps_count() == 8);
    pv_gen++;
    page_show(0);
    screen_patch();
    later(2000);
    eng_arm_mask(s64(0));
    loop();
    held_down(BTN_REC, HL_VIEW_MS + 100u);
    {
        char n1[24];
        seq_name(0, n1);
        check("REC held on SCROUNGE: all eight tracks on the black keys, each name whole", hl_b == HL_REC && on_screen_whole(n1)
              && hk_black(7) == P_NIGHT);
    }
    held_snap("rec-device-scrounge");
    panel_keys(1u << 1);
    loop();
    panel_keys(0);
    loop();
    held_snap("rec-device-scrounge-armed");
    held_up(BTN_REC);
    later(NUDGE_MS + 100u);
    eng_arm_mask(s64(0));
    page_show(0);
    later(NUDGE_MS + 100u);
    mlen = 0;                                           /* (the MIDI log: room for the suites after this one) */
}
