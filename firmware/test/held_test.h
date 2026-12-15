/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The held layers (held_ui.c, D-1900, D-1901, D-1902): every button that is the held part of a combination, held alone a
 * moment, shows its combinations where the FM-1 is: the keys on the right, the rest in a bottom bar, the page at 3/5
 * between them while both show; the first combination keeps only its side; the release still does the button's job.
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

/* the page drawn at 3/5 (D-1902): every pixel of the shrunk page is the full page's nearest one, every text of the full page
 * between the top bar and the footer is reported where it lands, and partial redraws while it plays land as a whole
 * redraw would */
static void held_shrink_suite(void)
{
    static uint16_t was[240 * 240];
    static scr_text_t full[SCR_N];
    uint32_t x, y, bad = 0, i, j, nt = 0, miss = 0;
    char m[96];
    held_seq_page(0);
    if (eng_transport_running())
        tap(BTN_PLAY);
    later(NUDGE_MS + 100u);
    ui_full = 1;
    loop();
    memcpy(was, fb, sizeof was);
    memcpy(full, scr_text, sizeof full);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    check("(SEQ held on the drum grid: key side and bar, the page at 3/5)", hl_b == HL_SEQ && lcd_ovl == OVL_SHRINK);
    for (y = OVL_SY0; y < HB_SY; y++)
        for (x = 0; x < OVL_SX; x++)
            bad += fb[y * 240u + x] != was[(OVL_SY0 + OVL_SRC(y - OVL_SY0)) * 240u + OVL_SRC(x)];
    snprintf(m, sizeof m, "the shrunk page: screen pixel (x, y) is page pixel (x * 5/3, 36 + (y - 36) * 5/3), nearest (%u differ)", (unsigned)bad);
    check(m, bad == 0u);
    check("  the top bar whole", !memcmp(fb, was, 240u * OVL_SY0 * sizeof fb[0]));
    for (i = 0; i < SCR_N; i++) {
        const scr_text_t *t = &full[i];
        if (!t->w || t->y < OVL_SY0 || t->y >= OVL_SY1)
            continue;
        nt++;
        for (j = 0; j < SCR_N; j++)
            if (scr_text[j].w && !strcmp(scr_text[j].s, t->s) && scr_text[j].x == OVL_SH(t->x)
                && scr_text[j].y == OVL_SY0 + OVL_SH(t->y - OVL_SY0) && scr_text[j].h == (OVL_SY0 + OVL_SH(t->y - OVL_SY0) + OVL_SH(t->h) > OVL_SHY1 ? OVL_SHY1 - OVL_SY0 - OVL_SH(t->y - OVL_SY0) : OVL_SH(t->h)))
                break;
        if (j == SCR_N) {
            printf("      (not at 3/5: %s at %u,%u)\n", t->s, t->x, t->y);
            miss++;
        }
    }
    snprintf(m, sizeof m, "the screen as text: the page's %u texts at 3/5 (x, y and height), none of the footer's", (unsigned)nt);
    check(m, nt > 4u && miss == 0u);
    held_snap("seq-drum");
    held_up(BTN_SEQ);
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
    for (y = OVL_SY0, bad = 0; y < HB_SY; y++)
        for (x = 0; x < OVL_SX; x++)
            bad += fb[y * 240u + x] != was[y * 240u + x];
    snprintf(m, sizeof m, "  playing: the playhead's partial redraws land as a whole redraw of the shrunk page does (%u differ)", (unsigned)bad);
    check(m, hl_side == (HL_KEYS | HL_BAR) && eng_transport_running() && bad == 0u);
    held_up(BTN_SEQ);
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

    held_shrink_suite();

    /* ---- REC: the key side alone (black n arms track n), the page whole beside it; on the SEQ page white n step records */
    page_show(0);
    eng_arm_mask(s64(0));
    later(NUDGE_MS + 100u);
    held_down(BTN_REC, HL_VIEW_MS - 100u);
    check("REC held 0.5 s: no layer yet", hl_b == HL_NONE);
    later(200u);
    check("REC held 0.7 s on a device page: its key side alone, the page whole beside it (D-920's ARM: line gone)",
          hl_b == HL_REC && hl_side == HL_KEYS && lcd_ovl == OVL_SIDE && bar_w == BAR_W_SIDE && on_screen("arm")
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
    check("LFO held on the drum grid: white n ties step n on the keys, FX row drone in the bar, the page at 3/5",
          hl_b == HL_LFO && hl_side == (HL_KEYS | HL_BAR) && lcd_ovl == OVL_SHRINK && on_screen("tie") && on_screen("row drone")
          && on_screen("LFO +"));
    held_snap("lfo-drum");
    held_up(BTN_LFO);
    later(NUDGE_MS + 100u);
    held_seq_page(1);
    held_down(BTN_ACC, HL_VIEW_MS + 100u);
    check("FX held on the piano roll: its bar alone (KEYS accent stays in the list, D-1901), the page whole",
          hl_b == HL_FX && hl_side == HL_BAR && lcd_ovl == OVL_BAR && on_screen("KEYS") && on_screen("accent"));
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
    check("  SEL + SELECT: the view a pitch on; the keys close, the bar alone (rule C)", hl_side == HL_BAR && lcd_ovl == OVL_BAR);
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
    check("ENV held 0.7 s: its bar alone, one line: SAVE save preset", hl_b == HL_ENV && hl_side == HL_BAR && lcd_ovl == OVL_BAR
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
    check("HOME held 0.35 s on a device page: the palette, HOME's bar under the page at 3/5", hl_b == HL_HOME && pal_view
          && lcd_ovl == OVL_SHRINK && on_screen("patches") && on_screen("MIDI learn"));
    held_snap("home-device");
    panel_keys(1u << 0);                                /* HOME + a white key (no palette key): taken; the bar closes */
    loop();
    panel_keys(0);
    loop();
    check("  HOME + a key: the palette alone, the page whole beside it (rule C)", pal_view && hl_side == HL_KEYS && lcd_ovl == OVL_SIDE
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
    check("SEQ held on the piano roll: the tracks on its keys, the roll at 3/5, its bar", hl_b == HL_SEQ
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
    check("SEQ + black key 1 on the drum grid: KICK muted, its key grey, the keys alone beside the whole grid",
          hl_side == HL_KEYS && lcd_ovl == OVL_SIDE && hk_black(0) == P_DIM && rows_any((uint32_t)drums));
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
    check("HOME held in the settings menu: the palette alone (PRESET's patches are the menu's own there), the page beside it",
          page == PAGE_MENU && hl_b == HL_HOME && hl_side == HL_KEYS && lcd_ovl == OVL_SIDE);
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

/* MODERN (#552): every binding on MODERN's held layers shows where its row works. In each controls-test fixture
 * (controls_test.h ct_enter), each held button held alone opens its layer, and each of its rows that works there (hl_rows)
 * is drawn: a bar entry's control and word, a key row's word in the legend band (HOME's key rows: the palette). Every entry
 * of MODERN's held lists has to show in some fixture, but in sandbox mode, where no layer opens (held_ui.c). Called after
 * controls_suite (ct_enter, ct_reset) */
static int ct_enter(uint32_t s, uint32_t v);
static void ct_reset(void);
static uint32_t ct_white(int step);
static uint32_t ct_black(int b);
static void ct_key(uint32_t n, int down);
/* an entry's text as the screen as text reports it (screen_text.h scr_words: a knob K1..K4), drawn */
static int hl_drawn(const char *s)
{
    char w[SCR_CH + 1u];
    scr_words(w, s, -1);
    return on_screen(w);
}
static void hl_say(char *m, uint32_t mn, uint32_t b, uint32_t s, uint8_t e, const char *how)
{
    char k[SCR_CH + 1u], w[SCR_CH + 1u];
    scr_words(k, hl_key(e), -1);
    scr_words(w, hl_word(e), -1);
    snprintf(m, mn, "MODERN: %.4s held in %s: \"%s %s\" %s", &HL_NAMES[4u * b], HS_NAME[s], k, w, how);
}
/* MODERN's ring (SEQ + REC held 2 s; ENV held too: clear all, #552): its question drawn once, then each pass only the
 * line's newly filled pixels, never the bar again (the owner on the test build, 2026-12-14); partway through, the screen
 * is the screen with the ring drawn whole */
static void held_ring_suite(void)
{
    static uint16_t inc[240 * 240];
    uint32_t all, i, n, most, passes;
    char m[224];
    for (all = 0; all < 2u; all++) {
        cfg.layout = 1;
        if (!ct_enter(HS_DRUM, 0)) {
            check("MODERN's ring: the drum grid opens", 0);
            return;
        }
        later(NUDGE_MS + 100u);
        if (all)
            held_down(BTN_ENV, 100u);
        held_down(BTN_SEQ, 100u);
        held_down(BTN_REC, 40u);                        /* (its first pass: the question) */
        for (most = 0, passes = 0; passes < 20u; passes++) {
            lcd_px = 0;
            later(40u);
            most = lcd_px > most ? lcd_px : most;
        }
        memcpy(inc, fb, sizeof inc);
        ring_x = RING_UNDRAWN;                          /* (the ring drawn whole at the same moment) */
        loop();
        for (i = 0, n = 0; i < 240u * 240u; i++)
            n += inc[i] != fb[i];
        snprintf(m, sizeof m, "MODERN's ring%s: the question on show, each pass after it at most %u px (its line's new part), "
                 "drawn so the same as drawn whole (%u px differ)", all ? " with ENV (clear all)" : "", (unsigned)most, (unsigned)n);
        check(m, on_screen(all ? "CLEAR ALL" : "CLEAR P") && most && most < 3u * 240u && !n);
        held_up(BTN_REC);
        held_up(BTN_SEQ);
        if (all)
            held_up(BTN_ENV);
        later(NUDGE_MS + 100u);
    }
}
/* MODERN: PLAY held + HOME locks its layer open and says so; the layer reopening locked does not put PLAY's tempo over
 * that message */
static void held_lock_suite(void)
{
    int said, kept;
    cfg.layout = 1;
    if (!ct_enter(HS_DEVICE, 0)) {
        check("MODERN's lock: a device page opens", 0);
        return;
    }
    later(NUDGE_MS + 100u);
    held_down(BTN_PLAY, HL_VIEW_MS + 100u);
    tap(BTN_HOME);
    later(100u);
    said = on_screen("PLAY LOCKED");
    held_up(BTN_PLAY);
    later(400u);
    kept = on_screen("tap tempo") && lay_lock_bit;
    check("MODERN: PLAY held + HOME: PLAY LOCKED: HOME AGAIN CLOSES in the bar; PLAY let go, its layer stays open", said && kept);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
}
static void held_modern_suite(void)
{
    static uint16_t seen[HL_TABS];                       /* per (button, state) tab of MODERN's: its list's entries drawn, a bit each */
    static uint8_t shot[HL_TABS / 8u + 1u];
    uint8_t it[HL_MAX];
    uint32_t s, v, b, i, j, n, sides, sig, t, k, pos, entries = 0, shown = 0, opened = 0, bad = 0;
    char m[160];
    memset(seen, 0, sizeof seen);
    for (s = 0; s < HS_COUNT; s++)
        for (v = 0; ; v++) {
            int any = 0;
            for (b = 0; b < HL_NB; b++) {
                cfg.layout = 1;
                if (!ct_enter(s, v))
                    break;
                any = 1;
                if (help_state() != s)
                    continue;
                if (!b) {                               /* (HELD_SNAP: each state's page, its first fixture) */
                    char nm[48];
                    snprintf(nm, sizeof nm, "modern-page-%s-%u", HS_NAME[s], (unsigned)v);
                    later(NUDGE_MS + 100u);
                    held_snap(nm);
                }
                later(NUDGE_MS + 100u);
                held_down(HL_BTN[b], (b == HL_HOME ? PAL_VIEW_MS : HL_VIEW_MS) + 100u);
                n = hl_rows(b, it, &sides, &sig);
                if (hl_b == b && n) {
                    opened++;
                    t = b * HS_COUNT + s;               /* (the tab in MODERN's lists; HL_START holds both layouts' tabs) */
                    k = HL_TABS + t;
                    if (!(shot[t >> 3] >> (t & 7u) & 1u)) {   /* (HELD_SNAP: each layer once, its first fixture) */
                        char nm[48];
                        shot[t >> 3] |= (uint8_t)(1u << (t & 7u));
                        snprintf(nm, sizeof nm, "modern-held-%.4s-%s", &HL_NAMES[4u * b], HS_NAME[s]);
                        held_snap(nm);
                    }
                    for (i = 0; i < n; i++) {
                        int key = (HL_COND[it[i]] & HL_KEYROW) != 0, ok;
                        ok = key && b == HL_HOME ? pal_view : hl_drawn(hl_word(it[i])) && (key || hl_drawn(hl_key(it[i])));
                        for (j = HL_START[k]; j < HL_START[k + 1u]; j++)
                            if ((HL_LIST + HL_BASE[1])[j] == it[i]) {
                                pos = j - HL_START[k];
                                if (ok)
                                    seen[t] |= (uint16_t)(1u << pos);
                            }
                        if (!ok && bad++ < 12u) {
                            hl_say(m, sizeof m, b, s, it[i], "not drawn");
                            check(m, 0);
                        }
                    }
                }
                held_up(HL_BTN[b]);
                later(NUDGE_MS + 100u);
            }
            if (!any)
                break;
        }
    for (b = 0; b < HL_NB; b++)
        for (s = 0; s < HS_COUNT; s++) {
            if (s == HS_SANDBOX)
                continue;
            t = b * HS_COUNT + s;
            k = HL_TABS + t;
            for (j = HL_START[k]; j < HL_START[k + 1u]; j++) {
                uint8_t e = (HL_LIST + HL_BASE[1])[j];
                entries++;
                if (seen[t] >> (j - HL_START[k]) & 1u) {
                    shown++;
                    continue;
                }
                hl_say(m, sizeof m, b, s, e, "never drawn in a fixture");
                check(m, 0);
            }
        }
    if (getenv("HELD_SNAP")) {                          /* MODERN's own pages and moments, to look at */
        cfg.layout = 1;
        if (ct_enter(HS_DRUM, 0)) {
            held_snap("modern-page-seq-drum");
            held_down(BTN_ENV, 100u);
            held_down(BTN_REC, 900u);
            held_snap("modern-clear-ring");
            held_up(BTN_REC);
            held_up(BTN_ENV);
            later(1600u);
            ct_key(ct_white(0), 1);                     /* (step 1 held: the grid stays, its bar has the step's values; ALGO
                                                         * puts a lock stop's rows in it) */
            later(600u);
            held_snap("modern-step-held");
            enc(1, 1);
            later(300u);
            held_snap("modern-step-locks");
            ct_key(ct_white(0), 0);
            later(300u);
            ct_key(ct_black(1), 1);                     /* (the second drum row's key held: its feel offset in the bar) */
            later(600u);
            held_snap("modern-row-offset");
            ct_key(ct_black(1), 0);
            later(300u);
        }
        if (ct_enter(HS_ENV, 0)) {
            held_snap("modern-defaults-1");
            enc(1, 1);
            later(300u);
            held_snap("modern-defaults-2");
        }
        if (ct_enter(HS_DEVICE, 0)) {
            held_down(BTN_PLAY, HL_VIEW_MS + 100u);
            tap(BTN_HOME);
            held_up(BTN_PLAY);
            later(400u);
            held_snap("modern-locked-play");
            tap(BTN_HOME);
            later(NUDGE_MS + 100u);
        }
    }
    snprintf(m, sizeof m, "MODERN's held layers: each of the %u entries drawn where its row works (%u layers opened, %u entries wrong)",
             (unsigned)entries, (unsigned)opened, (unsigned)bad);
    check(m, entries > 0u && shown == entries && !bad);
    held_ring_suite();
    held_lock_suite();
    cfg.layout = 0;
    ct_reset();
}
