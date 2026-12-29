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
/* A repeating mapping shows F3 .. E4 at normal pitch, then "etc." on F4. */
static int hk_octave(void)
{
    if (lcd_ovl_ky1 != KS_Y0 + 8u * KS_P + 1u || hk_white(7) != P_SAND)
        return 0;
    for (uint32_t i = 0; i < SCR_N; i++) {
        const scr_text_t *t = &scr_text[i];
        if (t->w && t->x >= OVL_SX && t->x + t->w <= OVL_SX + KS_WE && t->y == KS_Y0 + 7u * KS_P + 1u
            && !strcmp(t->s, "etc."))
            return 1;
    }
    return 0;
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

static int ct_enter(uint32_t s, uint32_t v);
static int ct_load(const char *name);
static int ct_load_factory(const char *name);
static void ct_seq(uint32_t t, int longer, int empty);
static void ct_reset(void);
static uint32_t ct_white(int step);
static uint32_t ct_black(int b);
static void ct_key(uint32_t n, int down);

/* the layer's sides are overlays (D-1902): the page under them is drawn at its full size, every pixel and text of it
 * left of the key side and above the bar as with nothing held; the bar is as tall as its lines; partial redraws while
 * it plays land as a whole redraw would; the release leaves the page as a whole redraw draws it. G1 (D-1918): a layer
 * shows its key side or its bar, never both: SEQ's key side, EDIT's bar */
static void held_overlay_suite(void)
{
    static uint16_t was[240 * 240];
    static scr_text_t full[SCR_N];
    uint32_t x, y, bad = 0, i, j, nt = 0, miss = 0, hid = 0;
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
    check("SEQ held on the drum grid: the header explains REC twice, the key side still names patterns",
          hl_b == HL_SEQ && hl_side == HL_KEYS && on_screen_whole("REC TWICE") && on_screen("CLEAR P") && on_screen("pattern")
          && lcd_ovl == OVL_HELD && lcd_ovl_kx == OVL_SX && lcd_ovl_by == 240u);
    for (y = OVL_SY0; y < 240u; y++)
        for (x = 0; x < OVL_SX; x++)
            bad += fb[y * 240u + x] != was[y * 240u + x];
    snprintf(m, sizeof m, "the page full size under the key side: every pixel left of the keys as unheld (%u differ)", (unsigned)bad);
    check(m, bad == 0u);
    for (i = 0; i < SCR_N; i++) {
        const scr_text_t *t = &full[i];
        if (!t->w || t->y < OVL_SY0)
            continue;
        if (t->x + t->w <= OVL_SX) {
            nt++;
            for (j = 0; j < SCR_N; j++)
                if (scr_text[j].w && !strcmp(scr_text[j].s, t->s) && scr_text[j].x == t->x && scr_text[j].y == t->y
                    && scr_text[j].w == t->w
                    && (scr_text[j].h == t->h || t->y + t->h > 240u))   /* (the footer's box: 1 px past the screen, cut there
                                                     * under the overlay) */
                    break;
            if (j == SCR_N) {
                printf("      (not where it was: %s at %u,%u)\n", t->s, t->x, t->y);
                miss++;
            }
        } else if (t->x >= OVL_SX && t->y < OVL_SY1)   /* (under the key side; the foot below it stays the page's) */
            for (j = 0; j < SCR_N; j++)
                if (scr_text[j].w && !strcmp(scr_text[j].s, t->s) && scr_text[j].x == t->x && scr_text[j].y == t->y) {
                    printf("      (reported under a side: %s at %u,%u)\n", t->s, t->x, t->y);
                    hid++;
                }
    }
    snprintf(m, sizeof m, "the screen as text: the page's %u uncovered texts where they were, none under the key side", (unsigned)nt);
    check(m, nt > 4u && miss == 0u && hid == 0u);
    held_snap("seq-drum");
    held_up(BTN_SEQ);
    bad = fb_stale();
    snprintf(m, sizeof m, "  SEQ let go: the page whole again, as a whole redraw draws it (%u differ)", (unsigned)bad);
    check(m, hl_b == HL_NONE && lcd_ovl == OVL_NONE && !on_screen("REC TWICE") && bad == 0u);
    later(NUDGE_MS + 100u);

    ui_full = 1;                                        /* EDIT held on STEPS: its bar alone, as tall as its lines */
    loop();
    memcpy(was, fb, sizeof was);
    held_down(BTN_EDIT, HL_VIEW_MS + 100u);
    {
        head_t hh;
        head_layout(&hh);
        snprintf(m, sizeof m, "EDIT held on the drum grid: history under the grid, tools under %s > %s", hh.a, hh.b);
        check(m, hl_b == HL_EDIT && hl_side == HL_BAR && hv_krow() == HL_EDIT && !strcmp(hh.a, "EDIT") && on_screen("SHIFT")
              && on_screen("OCT- undo") && on_screen("OCT+ redo"));
    }
    for (y = SEQ_KROW_Y + SEQ_KROW_H, bad = 0; y < lcd_ovl_by; y++)
        for (x = 0; x < 240u; x++)
            bad += fb[y * 240u + x] != was[y * 240u + x];
    snprintf(m, sizeof m, "  the grid under the knob row: every pixel as unheld (%u differ)", (unsigned)bad);
    check(m, bad == 0u);
    held_snap("edit-drum");
    held_up(BTN_EDIT);
    bad = fb_stale();
    snprintf(m, sizeof m, "  EDIT let go: the page whole again (%u differ)", (unsigned)bad);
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
    check(m, hl_side == HL_KEYS && eng_transport_running() && bad == 0u);
    held_up(BTN_SEQ);
    bad = fb_stale();
    snprintf(m, sizeof m, "  let go while playing: nothing of the layer left (%u differ)", (unsigned)bad);
    check(m, bad == 0u);
    tap(BTN_PLAY);
    blocks(400);
    later(NUDGE_MS + 100u);
}

/* the key side as long as its keys need (D-1972): down to white key w (0..9: F3 .. A4; 10: B4's part to the footer), the
 * page under it as unheld; opening sends only the key side's rows, letting go only those again (the page where it was),
 * and leaves the page as a whole redraw draws it */
static void hk_sized(uint32_t btn, uint32_t w, const char *what)
{
    static uint16_t was[240 * 240];
    uint32_t foot = w >= 10u ? OVL_SY1 : KS_Y0 + (w + 1u) * KS_P + 1u, x, y, under = 0, out, in, back, stale;
    char m[220];
    ui_full = 1;
    loop();
    memcpy(was, fb, sizeof was);
    fb_watch_reset();
    held_down(btn, HL_VIEW_MS + 100u);
    in = fb_sends_in(OVL_SX, OVL_SY0, 240u, foot);
    out = fb_sends_in(0, 0, 240u, 240u) - in;
    for (y = foot; y < 240u; y++)
        for (x = OVL_SX; x < 240u; x++)
            under += fb[y * 240u + x] != was[y * 240u + x];
    snprintf(m, sizeof m, "%s: the key side down to %s (y %u), the page under it as unheld (%u differ); opening sent its rows "
             "alone (%u px outside)", what, w >= 10u ? "the footer" : "its last white key", (unsigned)foot, (unsigned)under,
             (unsigned)out);
    check(m, hl_side == HL_KEYS && lcd_ovl_ky1 == foot && in > 0u && out == 0u && under == 0u);
    if (w == 7u)
        check("  steps 1 .. 7, then etc. on the last white key", hk_octave() && on_screen_whole(btn == BTN_SEL ? "STEP 1" : "1")
              && on_screen_whole(btn == BTN_SEL ? "STEP 7" : "7"));
#ifdef MT_CONTROLS
    if (btn == BTN_ENV)
        check("  ENV: both instruments, then only the next free slot, dim", on_screen_whole("1 909 KIT")
              && on_screen_whole("2 SILVER BOX") && on_screen_whole("3 +") && hk_black(2) == P_DIM);
#endif
    fb_watch_reset();
    held_up(btn);
    in = fb_sends_in(OVL_SX, OVL_SY0, 240u, foot);
    back = fb_sent_in(OVL_SX, OVL_SY0, 240u, foot, 1u);
    out = fb_sends_in(0, 0, 240u, 240u) - in;
    stale = fb_stale();
    snprintf(m, sizeof m, "  let go: the page drawn again where the keys were, every pixel of it (%u of %u), nothing else (%u px), "
             "as a whole redraw draws it (%u differ)", (unsigned)back, (unsigned)((240u - OVL_SX) * (foot - OVL_SY0)),
             (unsigned)out, (unsigned)stale);
    check(m, hl_b == HL_NONE && back == (240u - OVL_SX) * (foot - OVL_SY0) && out == 0u && stale == 0u);
    later(NUDGE_MS + 100u);
}
static void g1_set(uint32_t s, uint32_t t);
static void held_sized_suite(void)
{
    g1_set(2, 0);
    check("(TRACKS: two tracks)", page == PAGE_ENV && eng_steps_count() == 2);
    hk_sized(BTN_REC, 3u, "REC held on TRACKS, two tracks on F#3 and G#3: seven keys, F3 .. B3 (the least)");
    g1_set(1, 0);
    check("(a device page: seven devices)", page == 0u && pg_ndev == 7u);
#ifdef MT_CONTROLS
    hk_sized(BTN_PLAY, 3u, "PLAY held on DRUMS: both tracks");
    hk_sized(BTN_ENV, 3u, "ENV held on DRUMS: two tracks and the free slot on A#3, down to B3");
#else
    hk_sized(BTN_SEL, 9u, "SEL held on a device page, the seventh device on G#4: the white key under it, A4");
#endif
    g1_set(3, 0);
    hk_sized(BTN_REC, 7u, "REC held on STEPS: one octave and a continuation key, down to F4");
    hk_sized(BTN_SEL, 7u, "SEL held on the drum grid: steps on the white keys");
    int row = seq_row, mod = seq_module();
    held_key(BTN_SEL, ct_black(1));
    check("SEL + black on a drum grid neither picks nor solos a row", seq_row == row && !rows_any((uint32_t)mod));
    g1_set(3, 1);
    held_down(BTN_SEL, HL_VIEW_MS + 100u);
    int ok = hk_octave() && on_screen_whole("STEP 1") && on_screen_whole("STEP 7");
    for (uint32_t i = 0; i < SCR_N; i++)
        if (scr_text[i].w && scr_text[i].x >= OVL_SX + 45u && scr_text[i].y >= KS_Y0 && scr_text[i].y < lcd_ovl_ky1)
            ok = 0;
    check("Piano roll SEL names steps, not pitch jumps", ok);
    held_snap("sel-steps");
    held_up(BTN_SEL);
    g1_set(3, 0);
}

static void hl_bar_text(char *out, size_t size);
/* the shown track's note count */
static int g1_notes(void)
{
    const uint32_t *ws;
    int mod = seq_module();
    return mod >= 0 ? eng_steps_notes((uint32_t)mod, &ws) : -1;
}
/* MODERN on STEPS (the owner's notes of 2026-12-16): SELECT picks the roll's pitch row as a list does, the highlight moving
 * and the view scrolling only at its margin, both ways (D-1928, D-1932); a step in hand on both grids (D-1930), its lock
 * pages by SELECT and ALGO (D-1933), REC held 2 s clearing its locks (D-1931), HOME letting go; GLO held + PRESET with the
 * toast over the grid (D-1934); REC held alone 2 s clears the pattern on screen, a tap still step records, a release
 * before does nothing, undo brings it back, and during a take it clears nothing */
static void hand_suite(void);
static void g1_steps_suite(void)
{
    int ok, moved, scrolled, i, n0;
    uint32_t r, lo, p;
    if (!ct_enter(HS_ROLL, 0)) {
        check("G1 roll: <7PH's roll opens", 0);
        return;
    }
    for (i = 0, ok = 1, moved = scrolled = 0; i < 12; i++) {
        r = seq_row;
        lo = seq_roll_lo;
        p = lo + 7u - r;
        enc(0, 1);
        later(100u);
        ok &= seq_roll_lo + 7u - seq_row == p - 1u;
        if (seq_roll_lo == lo)
            ok &= seq_row == r + 1u && seq_row <= 6u, moved++;
        else
            ok &= seq_roll_lo == lo - 1u && seq_row == 6u, scrolled++;
    }
    check("G1 roll: SELECT right picks the next pitch down, the highlight moving down the rows shown, the view scrolling only "
          "past its last row but one", ok && moved && scrolled);
    for (i = 0, ok = 1, moved = scrolled = 0; i < 12; i++) {
        r = seq_row;
        lo = seq_roll_lo;
        p = lo + 7u - r;
        enc(0, -1);
        later(100u);
        ok &= seq_roll_lo + 7u - seq_row == p + 1u;
        if (seq_roll_lo == lo)
            ok &= seq_row + 1u == r && seq_row >= 1u, moved++;
        else
            ok &= seq_roll_lo == lo + 1u && seq_row == 1u, scrolled++;
    }
    check("  SELECT left: the highlight moving up, the view scrolling only past its first row but one", ok && moved && scrolled);
    for (i = 0; i < 140; i++)
        enc(0, -1);
    later(100u);
    check("  at the top pitch the highlight reaches the top row (no margin left), and stays", seq_roll_lo == 120u
          && seq_row == 0u);
    ct_enter(HS_ROLL, 0);

    hand_suite();

    /* STEPS: REC held alone clears nothing (its layer); SEQ held + REC twice clears the pattern on screen (D-1948) */
    for (i = 0; i < 2; i++) {
        if (!ct_enter(i ? HS_DRUM : HS_ROLL, 0)) {
            check("G1 SEQ + REC twice on STEPS: the grid opens", 0);
            continue;
        }
        n0 = g1_notes();
        tap(BTN_REC);
        later(300u);
        ok = sr_on && g1_notes() == n0;
        tap(BTN_REC);
        later(300u);
        ok &= !sr_on;
        held_down(BTN_REC, 2200u);
        held_up(BTN_REC);
        later(NUDGE_MS + 100u);
        ok &= g1_notes() == n0 && !sr_on && page == PAGE_SEQ;
        held_down(BTN_SEQ, HL_VIEW_MS + 1u);            /* (SEQ let go before the second REC: not cleared) */
        ok &= on_screen_whole("REC TWICE") && on_screen_whole("CLEAR P01") && hl_side == HL_KEYS;
        if (!i)
            held_snap("seq-clear-roll");
        tap(BTN_REC);
        later(100u);
        ok &= !on_screen("REC TWICE") && on_screen("CLEAR P01?") && on_screen("REC AGAIN") && g1_notes() == n0;
        held_up(BTN_SEQ);
        later(100u);
        held_down(BTN_SEQ, 50u);
        tap(BTN_REC);
        later(100u);
        ok &= g1_notes() == n0;
        held_up(BTN_SEQ);
        later(NUDGE_MS + 100u);
        ok &= g1_notes() == n0 && page == PAGE_SEQ;
        held_down(BTN_SEQ, 50u);
        tap(BTN_REC);
        later(100u);
        tap(BTN_REC);
        later(100u);
        held_up(BTN_SEQ);
        later(NUDGE_MS + 100u);
        check(i ? "  the drum grid: the same" : "G1 STEPS (the roll): a REC tap step records (again ends it); REC held 2 s alone "
              "changes nothing; SEQ + REC asks, SEQ let go cancels; SEQ + REC twice clears the pattern, SEQ's release opening "
              "nothing (D-1948)", ok && n0 > 0 && g1_notes() == 0 && !sr_on && page == PAGE_SEQ);
        held_down(BTN_EDIT, 50u);
        held_down(BTN_OCT_DOWN, 50u);
        held_up(BTN_OCT_DOWN);
        held_up(BTN_EDIT);
        later(NUDGE_MS + 100u);
        check(i ? "  undo: back" : "  EDIT + OCT- (undo): the pattern back", g1_notes() == n0);
        held_down(BTN_REC, 300u);
        ct_key(ct_white(0), 1);
        later(2000u);
        ct_key(ct_white(0), 0);
        held_up(BTN_REC);
        later(NUDGE_MS + 100u);
        if (!i)
            check("  REC + white held 2 s: step record, nothing cleared", sr_on && g1_notes() == n0);
        if (sr_on) {
            tap(BTN_REC);
            later(300u);
        }
    }
    if (ct_enter(HS_LIVE, 1)) {
        n0 = g1_notes();
        held_down(BTN_REC, 2200u);
        held_up(BTN_REC);
        later(NUDGE_MS + 100u);
        check("  during a take REC held 2 s clears nothing", n0 > 0 && g1_notes() >= n0);
        if (eng_transport_running())
            tap(BTN_PLAY);
        later(300u);
        if (seq_rec)
            tap(BTN_REC);
        later(NUDGE_MS + 100u);
    } else
        check("  a take on <7PH starts", 0);
    page_show(0);
    later(NUDGE_MS + 100u);
}

/* MODERN: a step in hand (D-1930) on the drum grid and the piano roll: SEL + white key n, both let go, step n stays in hand
 * under its bar, the knobs act at once (the roll: its column framed, its bar on the lock pages, the keys still playing);
 * SELECT the lock device, ALGO that device's pages (D-1933); K1 locks; REC held 2 s clears the locks of the page shown, the
 * pattern staying (D-1931); HOME lets go, the page staying. Then GLO held + PRESET over the grid: the palette goes,
 * the patch's toast shows over STEPS, GLO's release opens no settings, and the toast's end leaves the page whole */
static void hand_suite(void)
{
    uint32_t g, dn, pi, pn, g0, l0, l1, note, v0, v1, s0;
    int grid, ok, mod, n0, played;
    char m[240];
    for (grid = 0; grid < 2; grid++) {
        if (!ct_enter(grid ? HS_ROLL : HS_DRUM, 0)) {
            check("MODERN step in hand: the grid opens", 0);
            continue;
        }
        if (!grid) {                                    /* (a drum row below the caps' band: the third) */
            enc(0, 3);
            later(100u);
        }
        mod = seq_module();
        note = seq_grid_note(seq_map(), seq_row);
        for (s0 = 0; s0 < 16u && !eng_steps_note((uint32_t)mod, s0, note); s0++)
            ;
        if (s0 == 16u)
            s0 = 2u;
        n0 = g1_notes();
        held_down(BTN_SEL, 50u);
        ct_key(ct_white((int)s0), 1);
        loop();
        snprintf(m, sizeof m, "  %s: the first frame after SEL + white key: the step's bar already over the grid, none of the "
                 "older hints or messages under it (HELD:, IN HAND, LOCK)", grid ? "the roll" : "the drum grid");
        check(m, hv_krow() == HL_STEP && lcd_ovl == OVL_NONE && !on_screen("HELD:") && !on_screen("IN HAND") && !on_screen("LOCK ")
              && !msg_until);
        ct_key(ct_white((int)s0), 0);
        held_up(BTN_SEL);
        later(HL_VIEW_MS + 100u);
        ok = hand_on() && seq_held == (int)s0 && hv_krow() == HL_STEP && lcd_ovl == OVL_NONE && page == PAGE_SEQ && g1_notes() == n0;
        if (!grid) {
            v0 = (eng_steps_note((uint32_t)mod, s0, note) >> 19) & 127u;
            enc(3, -1);
            later(100u);
            v1 = (eng_steps_note((uint32_t)mod, s0, note) >> 19) & 127u;
            snprintf(m, sizeof m, "MODERN step in hand (drum grid): SEL + white key %u, both let go: step %u stays in hand, its bar alone, "
                     "no note switched; K2 sets its velocity at once (%u > %u)", (unsigned)s0 + 1u, (unsigned)s0 + 1u, (unsigned)v0, (unsigned)v1);
            check(m, ok && v1 != v0 && hand_on());
        } else {
            ct_key(ct_white(9), 1);
            ct_key(ct_white(9), 0);
            loop();
            played = g1_notes() != n0;                  /* (a key adds its pitch to the step in hand, the owner 2026-12-19) */
            ct_key(ct_white(9), 1);
            ct_key(ct_white(9), 0);
            loop();
            check("MODERN step in hand (piano roll): SEL + white key n, let go: in hand, its whole column framed, its bar on the "
                  "step's own four (STEP, D-1933); a key adds its pitch to the step and again takes it off, the step staying in hand",
                  ok && seq_lpg == 0u && (seq_grid_hf & GRID_COLUMN) && played && g1_notes() == n0 && !msg_until && hand_on() && seq_held == (int)s0);
        }
        held_down(BTN_SEQ, HL_VIEW_MS + 1u);
        snprintf(m, sizeof m, "STEP %02u", (unsigned)s0 + 1u);
        ok = on_screen_whole(m) && on_screen_whole("REC TWICE") && on_screen_whole("CLEAR ALL LOCKS") && hl_side == HL_KEYS;
        if (grid)
            held_snap("seq-clear-all-locks");
        held_up(BTN_SEQ);
        check("  SEQ on the selected step's own knobs names all its locks; release keeps the selection",
              ok && hand_on() && !seq_lpg && !on_screen("REC TWICE") && !fb_stale());
        (void)seq_lock_where(&g0, &dn, &pi, &pn);
        enc(0, -1);
        later(100u);
        (void)seq_lock_where(&g, &dn, &pi, &pn);
        ok = g == 0u && g0 == g;                        /* (STEP, the step's own four, first on both) */
        enc(0, 1);
        later(100u);
        (void)seq_lock_where(&g, &dn, &pi, &pn);
        ok &= (dn > g0 + 1u ? g == g0 + 1u : g == g0) && pi == 0u && seq_lpg > 0u;
        g0 = g;
        enc(1, 1);
        ok &= hv_krow() == HL_STEP && !on_screen("HELD:") && !msg_until;   /* (the first frame of the page turned: its knobs) */
        later(100u);
        (void)seq_lock_where(&g, &dn, &pi, &pn);
        ok &= g == g0 && (pn > 1u ? pi == 1u : pi == 0u);
        held_snap(grid ? "hand-roll-lock" : "hand-drum-lock");
        ok &= !msg_until;                               /* (SELECT, ALGO: no LOCK toast, D-1944) */
        {                                               /* the page's header turned to the lock view, the knob row its page */
            head_t h;
            char scope[24];
            snprintf(scope, sizeof scope, "STEP %02u LOCKS", (unsigned)s0 + 1u);
            head_layout(&h);
            snprintf(m, sizeof m, "  %s: the page's own header turns to the lock view (D-1947): %s (a dash per device, %u, the %u. "
                     "lit) > %s (a dash per page group, %u); the knob row under it the page's four, the grid's 8 rows under it "
                     "(D-1946), no bar over them", grid ? "the roll" : "the drum grid", h.a, (unsigned)h.nd, (unsigned)h.cd + 1u,
                     h.b, (unsigned)h.ng);
            check(m, h.mode == HM_DEV && h.nd == dn && h.cd == g && h.a[0] && h.b[0] && strcmp(h.a, "STEP")
                  && hv_krow() == HL_STEP && lcd_ovl == OVL_NONE && GRID_Y >= SEQ_KROW_Y + SEQ_KROW_H
                  && GRID_CUR_Y + 2u <= 240u && px(2u, 2u) == P_SEC1
                  && (grid ? on_screen_whole(scope) : !on_screen("STEP ")));
        }
        enc(1, 5 * (int32_t)pn);
        later(100u);
        (void)seq_lock_where(&g, &dn, &pi, &pn);
        ok &= g == g0 && pi == pn - 1u;
        enc(1, -5 * (int32_t)pn);
        later(100u);
        (void)seq_lock_where(&g, &dn, &pi, &pn);
        snprintf(m, sizeof m, "  %s: SELECT the lock device (%s first), ALGO its pages, stopping at its ends (device %u of %u, %u pages)",
                 grid ? "the roll" : "the drum grid", grid ? "no STEP on the roll" : "STEP, its own four,", (unsigned)g, (unsigned)dn, (unsigned)pn);
        check(m, ok && g == g0 && pi == 0u && hand_on());
        l0 = (uint32_t)eng_locks_count();
        enc(2, 3);
        later(200u);
        l1 = (uint32_t)eng_locks_count();
        held_snap(grid ? "hand-roll-locked" : "hand-drum-locked");
        if (grid && getenv("HELD_SNAP")) {              /* (every row of the page locked: the caps all filled, for the preview) */
            enc(3, 3);
            enc(4, 3);
            enc(5, 3);
            later(200u);
            held_snap("hand-roll-all-locked");
            l1 = (uint32_t)eng_locks_count();
        }
        snprintf(m, sizeof m, "  a row locked: its cap in the knob's full colour (D-1940), and no top-bar toast over the header "
                 "(the cap and the small header say it, D-1944; top bar: %s)", msg_until ? msg_text : "none");
        check(m, hv_locked != 0u && !msg_until && !on_screen("LOCK "));
        n0 = g1_notes();
        held_down(BTN_REC, 2200u);                      /* (REC held alone: its layer, nothing cleared, D-1948) */
        held_up(BTN_REC);
        later(NUDGE_MS + 100u);
        ok = (uint32_t)eng_locks_count() == l1 && !sr_on;
        held_down(BTN_SEQ, HL_VIEW_MS + 1u);
        ok &= on_screen_whole("REC TWICE") && on_screen_whole("CLEAR PAGE LOCKS") && hl_side == HL_KEYS;
        if (grid)
            held_snap("seq-clear-page-locks");
        tap(BTN_REC);
        later(100u);
        ok &= !on_screen("REC TWICE") && on_screen("CLEAR PAGE LOCKS?") && on_screen("REC AGAIN") && (uint32_t)eng_locks_count() == l1;
        tap(BTN_REC);
        later(100u);
        held_up(BTN_SEQ);
        later(NUDGE_MS + 100u);
        snprintf(m, sizeof m, "  K1 locks its row (%u > %u locks); REC held 2 s alone clears nothing; SEQ held + REC asks, REC again "
                 "clears the page's locks (%u), the pattern and the hand staying, no step record (D-1949)", (unsigned)l0,
                 (unsigned)l1, (unsigned)eng_locks_count());
        check(m, l1 > l0 && ok && (uint32_t)eng_locks_count() == l0 && g1_notes() == n0 && hand_on() && !sr_on);
        tap(BTN_HOME);
        later(NUDGE_MS + 100u);
        check("  HOME tapped: the step let go, the grid stays (no device page)", !hand_on() && seq_held < 0 && page == PAGE_SEQ
              && hl_b == HL_NONE);
    }
    if (ct_enter(HS_DRUM, 0)) {                         /* GLO held + PRESET on STEPS: the toast over the grid */
        uint64_t bm = bank_mask;
        uint32_t cp = cur_preset;
        int at;
        bank_mask = ((uint64_t)1 << N_PRESETS) - 1u;
        cur_preset = preset_at("<7PH") - 1u;
        preset_loads = 1;
        held_down(BTN_GLO, HL_VIEW_MS + 100u);
        ok = pal_view && hl_b == HL_GLO;
        enc(6, 1);
        later(100u);
        at = toast_scr && toast_wanted() && px(0, toast_top) == P_SAND && px(0, 239u) == P_SAND;
        check("MODERN: GLO held on STEPS shows the palette; PRESET turned, the palette goes, the next patch loads and its toast "
              "shows over the grid", ok && !pal_view && at && !strcmp(patch_label, "<7PH") && page == PAGE_SEQ);
        held_up(BTN_GLO);
        later(100u);
        check("  GLO let go after the turn: no settings, the toast still up", page == PAGE_SEQ && toast_scr && toast_wanted());
        later(LK_TMS + 200u);
        loop();
        snprintf(m, sizeof m, "  the toast's time up: the page whole again (%u differ)", (unsigned)fb_stale());
        check(m, !toast_wanted() && lcd_ovl == OVL_NONE && fb_stale() == 0u);
        held_down(BTN_HOME, 50u);
        enc(6, 1);
        held_up(BTN_HOME);
        later(100u);
        check("  HOME held + PRESET: no patch (patches are GLO's)", !strcmp(patch_label, "<7PH"));
        preset_loads = 0;
        bank_mask = bm;
        cur_preset = cp;
        later(LK_TMS + 200u);
    } else
        check("MODERN GLO + PRESET: the drum grid opens", 0);
    {   /* the owner's stale toast: PRESET turned faster than a load on the grid, SONG and TRACKS; the toast ends naming
         * the patch it landed on */
        static const uint32_t ON[3] = {HS_DRUM, HS_SONG, HS_ENV};
        static const char *const NM[3] = {"STEPS", "SONG", "TRACKS"};
        uint64_t bm = bank_mask;
        uint32_t cp = cur_preset, s, c;
        bank_mask = ((uint64_t)1 << N_PRESETS) - 1u;
        preset_loads = 1;
        for (s = 0; s < 3u; s++) {
            if (!ct_enter(ON[s], 0)) {
                check("MODERN fast PRESET: the page opens", 0);
                continue;
            }
            held_down(BTN_GLO, HL_VIEW_MS + 100u);
            enc(6, 1);                                  /* the first click: its toast up */
            later(30u);
            pages_waiting = stop_probe;
            stop_answer = 1;                            /* the next clicks each faster than a draw */
            for (c = 0; c < 5u; c++) {
                enc(6, 1);
                fm1_ms += 10u;
            }
            stop_answer = 0;
            pages_waiting = 0;
            later(100u);
            snprintf(m, sizeof m, "  %s: a burst of six PRESET clicks, the toast names the patch landed on (%s)", NM[s],
                     patch_label);
            check(m, toast_scr && toast_wanted() && toast_slot == cur_preset && on_screen(patch_label)
                  && px(0, toast_top) == P_SAND);
            held_up(BTN_GLO);
            later(LK_TMS + 200u);
        }
        preset_loads = 0;
        bank_mask = bm;
        cur_preset = cp;
    }
    {   /* the owner's 909 / 808 Kits (D-1462): K2 and K3 on STEPS turn the rows a macro range sets the track's RATE and
         * SWING with, and the knob row's cells name those rows with their new values */
        static const char *const KIT[2] = {"909 KIT", "808 KIT"};
        static const char *const LAB[2][2] = {{"SCALE", "SHUFFLE"}, {"PRE-SCALE", "SWING"}};
        uint32_t kt, k, r;
        for (kt = 0; kt < 2u; kt++) {
            int ok = ct_load_factory(KIT[kt]) == 0;
            if (ok) {
                tap(BTN_SEQ);
                later(100u);
                ok = page == PAGE_SEQ && seq_module() >= 0 && eng_pattern_playing((uint32_t)seq_module()) == 0;
            }
            for (k = 1; ok && k < 3u; k++) {
                const ppage_t *pg;
                char ceb[HV_EB], ctg[HV_TAG], *ce, want[40];
                int t = tk_target((uint32_t)seq_module(), k, 0, &pg, &r), moved;
                uint32_t sm = t == TK_SRC ? pg->mod[r] : (uint32_t)seq_module(), j = t == TK_SRC ? pg->par[r] : TK_PAR[k], i;
                int32_t was = eng_get_param(sm, j);
                enc(2u + k, was > def_pmin(&DEFS[eng_type(sm)], j) ? -1 : 1);
                later(100u);
                moved = eng_get_param(sm, j) != was;
                ce = hv_make(HV_DEF, ceb, ctg);
                snprintf(want, sizeof want, "%s", LAB[kt][k - 1u]);
                for (i = 0; ceb + i < ce && strcmp(ceb + i, want); i++)
                    ;
                snprintf(m, sizeof m, "MODERN %s: K%u turns %s (%s, moved %d), the knob row's cell names it", KIT[kt],
                         (unsigned)k + 1u, want, t == TK_SRC ? "its macro's source" : "the track's own row", moved);
                check(m, moved && ceb + i < ce && (strcmp(want, "SWING") ? t == TK_SRC : t == TK_ROW));
            }
            if (!ok)
                check("MODERN: the factory kit's STEPS open", 0);
        }
    }
}

/* MODERN: the page s (0, 1 a device page, 2 TRACKS, 3 STEPS on track t, 4 SONG from STEPS), nothing held, stopped */
static void g1_set(uint32_t s, uint32_t t)
{
    page_show(0);
    trail_n = 0;
    loop();
    seq_select(t);
    if (s == 2u || s == 3u)
        set_go(s == 2u ? PAGE_ENV : PAGE_SEQ);
    else if (s == 4u) {
        set_go(PAGE_SEQ);
        set_go(PAGE_SONG);
    }
    later(NUDGE_MS + 100u);
}
/* MODERN's STEPS: no text under the grid, no hint line (D-1942: the controls sheet teaches) */
static int steps_no_hint(void)                          /* (the band under it: the track, D-1999) */
{
    uint32_t i;
    for (i = 0; i < SCR_N; i++)
        if (scr_text[i].w && scr_text[i].y >= GRID_TICK_Y && scr_text[i].y < BAND_Y)
            return 0;
    return 1;
}
/* the band under the grid's text as reported (MODERN STEPS: the track, D-1999), "" none */
static const char *band_text(void)
{
    uint32_t i;
    for (i = 0; i < SCR_N; i++)
        if (scr_text[i].w && scr_text[i].y == BAND_Y)
            return scr_text[i].s;
    return "";
}
/* a button held to its layer: the layer that shows is the button's, with the word, a key side or a bar alone (never
 * both, D-1918) */
static int g1_layer(uint32_t b, uint32_t hl, uint32_t side, const char *word)
{
    int ok;
    held_down(b, HL_VIEW_MS + 100u);
    ok = hl_b == hl && hl_side == side && (!word || on_screen(word));
    held_up(b);
    later(NUDGE_MS + 100u);
    return ok;
}

/* the bar's top rule as hl_bar_text last read it: its segments (runs of colour on the panel) and the lit one (-1: none) */
static uint32_t hb_segs;
static int hb_lit;
/* the bar showing as text, in reading order: its texts (a knob row's values, then their labels, then the tag and each
 * button, "PLAY tap tempo") joined by '|', or by '/' where the next starts a line below; its top rule's segments into
 * hb_segs, hb_lit */
static void hl_bar_text(char *out, size_t size)
{
    const scr_text_t *t[SCR_N], *x;
    uint32_t i, j, n = 0, at = 0;
    uint16_t c, prev = P_PANEL;
    uint32_t y0 = lcd_ovl_by, y1 = 240u;
    hb_segs = 0;
    hb_lit = -1;
    if ((y0 == 240u || hl_b == HL_EDIT) && ctl_modern && page == PAGE_SEQ) {   /* (STEPS: the knob row under the header, its fours the header's
                                                     * second level's dashes, D-1946) */
        head_t h;
        head_layout(&h);
        y0 = SEQ_KROW_Y;
        y1 = SEQ_KROW_Y + SEQ_KROW_H;
        hb_segs = h.ng > 1u ? h.ng : 1u;
        hb_lit = h.ng > 1u ? (int)h.cg : -1;
    } else
        for (i = 0; y0 < 240u && i < 240u; prev = c, i++)
            if ((c = px(i, y0)) != P_PANEL && c != prev) {
                if (c == P_SKY || c == P_GOLD)
                    hb_lit = (int)hb_segs;
                hb_segs++;
            }
    for (i = 0; i < SCR_N; i++)
        if (y0 < 240u && scr_text[i].w && scr_text[i].y >= y0 && scr_text[i].y < y1)
            t[n++] = &scr_text[i];
    for (i = 1; i < n; i++)
        for (j = i; j && (t[j]->y < t[j - 1u]->y || (t[j]->y == t[j - 1u]->y && t[j]->x < t[j - 1u]->x)); j--) {
            x = t[j];
            t[j] = t[j - 1u];
            t[j - 1u] = x;
        }
    out[0] = 0;
    for (i = 0; i < n && at < size; i++)
        at += (uint32_t)snprintf(out + at, size - at, "%s%s", !i ? "" : t[i]->y != t[i - 1u]->y ? "/" : "|", t[i]->s);
    if (at < size)
        snprintf(out + at, size - at, "@%u:%d", (unsigned)hb_segs, hb_lit);   /* (the top rule: @segments:lit) */
}
/* a bar of knobs is a knob row of caps (D-1926, D-1940): its first line the values, its second the labels, exactly
 * `labels` in knob order; no ALGO entry, its fours a segment each along the top rule, four pg lit (pg 0: one four, the
 * plain rule); button (0: none) on the third line, after the tag */
static int knob_row_ok(const char *bar, const char *labels, uint32_t pg, const char *button)
{
    char want[64];
    const char *l, *t;
    size_t n = strlen(labels);
    snprintf(want, sizeof want, "%s/", labels);    /* (the sliders: their labels first, D-1946) */
    if (strncmp(bar, want, n + 1u) || strstr(bar, "ALGO") || strstr(bar, " +"))
        return 0;                                   /* (no button's name: D-1946) */
    l = bar - 1;
    unsigned segs = 0;
    int lit = -1;
    if (!strrchr(bar, '@') || sscanf(strrchr(bar, '@'), "@%u:%d", &segs, &lit) != 2
        || (pg ? segs < 2u || lit != (int)pg - 1 : segs != 1u))
        return 0;
    t = l + 1 + n + 1;
    return !button || (strstr(t, button) && !strchr(t, '/') && strstr(t, button)[-1] == '|');
}

/* MODERN's STEPS: knob k (0..3) clicked d (D-1946): what it sent to the LCD and changed where; never a pixel cleared and
 * drawn again (a knob cell filled black before its redraw blinks: the owner's LEN, 2026-12-17), in the knob row only the
 * cell of the knob turned; then a whole redraw changes nothing (what it drew is the page's). out: the pixels sent, the
 * header's, the grid's (x0..x1) and the lines' under it changed */
typedef struct { uint32_t sent, head, grid, cols, below, blinked, stray, stale; } krow_click_t;
static krow_click_t krow_click(uint32_t k, int32_t d, uint32_t x0, uint32_t x1)
{
    krow_click_t r;
    uint32_t b = lcd_px, cell = 240u / 4u, y, x;
    memset(&r, 0, sizeof r);
    fb_watch_reset();
    enc(2u + k, d);
    later(100u);
    r.sent = lcd_px - b;
    r.blinked = fb_blinked();
    for (y = 0; y < 240u; y++)
        for (x = 0; x < 240u; x++) {
            uint32_t c = fb_changes[y * 240u + x] != 0u;
            if (y < SEQ_KROW_Y)
                r.head += c;
            else if (y < SEQ_KROW_Y + SEQ_KROW_H)
                r.stray += c && (x < cell * k || x >= cell * (k + 1u));
            else if (y < GRID_TICK_Y) {
                r.grid += c;
                r.cols += c && x >= x0 && x < x1;
            } else
                r.below += c;
        }
    r.stale = fb_stale();
    return r;
}
static void krow_report(const char *what, uint32_t k, int32_t d, const krow_click_t *r)
{
    printf("      (%s: K%u %s: %u px sent; changed: header %u, grid %u (%u in the columns allowed), under it %u; blinked %u, "
           "other cells %u, stale %u)\n", what, (unsigned)k + 1u, d > 0 ? "+" : "-", (unsigned)r->sent, (unsigned)r->head,
           (unsigned)r->grid, (unsigned)r->cols, (unsigned)r->below, (unsigned)r->blinked, (unsigned)r->stray, (unsigned)r->stale);
}
/* the value knob k's cell in the STEPS page's knob row should show now (hv_make's entries, as hb_draw reads them) into
 * v (24 bytes), "" no entry */
static void krow_value(uint32_t k, char *v)
{
    char eb[HV_EB], tg[HV_TAG], *e = hv_make(hv_krow(), eb, tg), *q = eb, *l;
    v[0] = 0;
    while (q < e && (uint8_t)q[0] - 1u < 4u) {
        l = q + 3;
        q = l + strlen(l) + 1u;
        if ((uint8_t)l[-3] - 1u == k)
            snprintf(v, 24, "%s", q);
        q += strlen(q) + 1u;
    }
}
/* MODERN's STEPS: button btn held (GLO, EDIT: their knobs in the knob row, D-1946), ALGO to its four pg, each knob of
 * mask clicked left then right (and left again where the first click was at an end, so the value is as it was): every
 * click draws the cells whose values changed while the button is still held, each changed cell's pixels and no other
 * cell's, no pixel cleared and drawn again, and a whole redraw then changes nothing (the owner's GLO + K, 2026-12-19:
 * the value stayed until GLO was let go) */
static void held_krow_clicks(uint32_t btn, int pg, uint32_t mask, const char *what)
{
    char v0[4][24], v1[4][24], m[300];
    uint32_t k, j, cell = 240u / 4u, n = 0, bad = 0, moved = 0, still = 0;
    int32_t d;
    g1_set(3, 0);
    held_down(btn, HL_VIEW_MS + 100u);
    if (pg || btn == BTN_GLO)
        enc(1, pg ? 1 : -1);                          /* GLO: close the palette before measuring a single knob cell */
    later(100u);
    for (k = 0; k < 4u; k++)
        for (d = -1; (mask >> k & 1u) && d <= 1; d += 2) {
            for (j = 0; j < 4u; j++)
                krow_value(j, v0[j]);
            fb_watch_reset();
            enc(2u + k, d);
            for (j = 0; j < 4u; j++) {
                uint32_t ch = fb_changed_in(cell * j, SEQ_KROW_Y, cell * (j + 1u), SEQ_KROW_Y + SEQ_KROW_H);
                krow_value(j, v1[j]);
                if (strcmp(v0[j], v1[j]) ? !ch : ch != 0u) {
                    bad++;
                    printf("      (%s K%u %+d: cell %u \"%s\" -> \"%s\", %u px changed)\n", what, (unsigned)k + 1u, (int)d,
                           (unsigned)j + 1u, v0[j], v1[j], (unsigned)ch);
                }
            }
            j = strcmp(v0[k], v1[k]) != 0;
            moved |= j << k;
            bad += fb_blinked() + fb_stale();
            n++;
            if (d < 0)
                still = !j;                         /* (at its lower end: the right click moves it, a left one back) */
            else if (still && j)
                enc(2u + k, -1);
        }
    held_up(btn);
    later(NUDGE_MS + 100u);
    snprintf(m, sizeof m, "%s: each knob clicked each way (%u clicks), its new value in its cell at once with the button "
             "still held, the other cells untouched, no blink, nothing stale", what, (unsigned)n);
    check(m, !bad && moved == mask && page == PAGE_SEQ);
}
static void krow_clicks_suite(void)
{
    static const char *const NM[4] = {"LEN", "RATE", "SWING", "GATE"};
    const uint32_t cell = (240u / 4u) * SEQ_KROW_H, head = 240u * SEQ_KROW_Y;
    char m[300];
    krow_click_t r;
    uint32_t k, note, s0;
    int32_t d, len0;
    int mod, ok;
    g1_set(3, 0);
    later(NUDGE_MS + 100u);
    mod = seq_module();
    len0 = seq_len(mod);
    for (k = 0, ok = 1; k < 4u; k++)                    /* the page's own four, nothing held */
        for (d = 1; d >= -1; d -= 2) {
            r = krow_click(k, d, 0, 0);
            krow_report(NM[k], k, d, &r);
            ok &= !r.blinked && !r.stray && !r.stale && r.sent > 0u;
            if (k == 0u)                                /* (LEN 16 <> 17: a page out of view; no hint line under the grid,
                                                         * D-1942) */
                ok &= !r.grid && !r.below && r.sent <= cell + head;
            else if (k > 1u)                            /* (SWING, GATE: their cell alone) */
                ok &= !r.head && !r.grid && !r.below && r.sent <= cell;
            else                                        /* (RATE: the groups move the columns; the cells again, nothing else) */
                ok &= !r.head && !r.below;
        }
    snprintf(m, sizeof m, "STEPS, nothing held: K1..K4 clicked each way, no pixel cleared and drawn again, the knob row "
             "only the knob's cell (%u px), LEN on a page out of view not the grid, SWING / GATE their cell alone (D-1946)",
             (unsigned)cell);
    check(m, ok && seq_len(mod) == len0);
    eng_set_param((uint32_t)mod, STEPS_P_LEN, 32 << 16);   /* LEN 32, steps 1-16 in view: LEN 33 and back, 31 and back */
    ui_full = 1;
    later(100u);
    ok = seq_len(mod) == 32 && seq_pg == 0u;
    for (d = 1; d >= -1; d -= 2) {
        r = krow_click(0, d, 0, 0);
        krow_report("LEN 32, steps 1-16", 0, d, &r);
        ok &= !r.blinked && !r.stray && !r.stale && !r.grid && !r.below && (d > 0 ? r.head > 0u : !r.head) && r.sent <= cell + head;
        r = krow_click(0, -d, 0, 0);
        krow_report("LEN 32, steps 1-16", 0, -d, &r);
        ok &= !r.blinked && !r.stray && !r.stale && !r.grid && !r.below && seq_len(mod) == 32;
    }
    check("  LEN 32 with steps 1-16 in view: 33 and 31 change the header's pages of steps and K1's cell, the grid untouched", ok);
    seq_pg = 1;                                         /* steps 17-32 in view: LEN 31 and back, column 16 alone */
    sr_k = 16;                                          /* (MODERN: the cursor's page, D-1998) */
    ui_dirty = 2;
    later(100u);
    ok = seq_pg == 1u;
    for (d = -1; d <= 1; d += 2) {
        head_t h;
        uint32_t xs;
        head_layout(&h);
        xs = ((uint32_t)h.xd >> 4) - 1u;
        r = krow_click(0, d, seq_grid_x(15) - 1u, seq_grid_x(15) + GRID_CW + 1u);
        krow_report("LEN 32, steps 17-32", 0, d, &r);
        ok &= !r.blinked && !r.stray && !r.stale && r.grid && r.grid == r.cols && r.head && !fb_changed_in(0, 0, xs, LK_HH)
              && !r.below && r.sent <= cell + GRID_CW * GRID_TICK_Y + (240u - xs) * LK_HH;
    }
    check("  LEN 32 with steps 17-32 in view: 31 and back redraw step 32's column and the header's second section (17-31) "
          "alone, no pixel twice", ok && seq_len(mod) == 32);
    eng_set_param((uint32_t)mod, STEPS_P_LEN, len0 << 16);
    seq_pg = 0;
    sr_k = 0;
    ui_full = 1;
    later(100u);
    note = (uint32_t)seq_grid_note(seq_map(), seq_row);   /* a step held: its own four, then SELECT's device page */
    for (s0 = 0; s0 < 16u && !eng_steps_note((uint32_t)mod, s0, note); s0++)
        ;
    ct_key(ct_white((int)s0), 1);
    later(HL_VIEW_MS + 100u);
    for (k = 0, ok = hv_krow() == HL_STEP; k < 4u; k++)
        for (d = 1; d >= -1; d -= 2) {
            r = krow_click(k, d, 0, 240u);
            krow_report("a step held", k, d, &r);
            ok &= !r.blinked && !r.stray && !r.stale && r.below <= (k ? 0u : 4u * GRID_CW) && r.sent <= cell + head + r.grid * 2u;
        }
    check("  a step held: its four clicked each way, no pixel cleared and drawn again, the knob row only the knob's cell (K1 "
          "moves the note, the cursor's tick with it, D-2001)", ok);
    enc(0, 1);                                          /* (SELECT: the first device's lock page, D-1933) */
    later(200u);
    for (k = 0, ok = hv_krow() == HL_STEP && hv_lockpg; k < 4u; k++)
        for (d = 1; d >= -1; d -= 2) {
            r = krow_click(k, d, 0, 240u);
            krow_report("a device's lock page", k, d, &r);
            ok &= !r.blinked && !r.stray && !r.stale && !r.below && r.sent <= cell + head + r.grid * 2u;
        }
    check("  the step's device lock page: its four clicked each way, the same", ok);
    ct_key(ct_white((int)s0), 0);
    later(NUDGE_MS + 100u);
    held_krow_clicks(BTN_GLO, 0, 15u, "STEPS, GLO held: TEMPO, TIME SIG, CLICK, TEMPO IS");
    held_krow_clicks(BTN_GLO, 1, 7u, "  ALGO turned, GLO held: QUANTIZE, PREVIEW, COUNT-IN");
    held_krow_clicks(BTN_EDIT, 0, 4u, "  EDIT held: SWING NOTE");
}
static void held_suite(void)
{
    int drums, pat, w, ok, k;
    const uint32_t *ws0;
    uint32_t n, sv;
    char m[160];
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
    held_sized_suite();

    /* ---- the jumps: HOME to the instrument; SEQ to STEPS, again SONG, again STEPS; ENV on STEPS or SONG to TRACKS,
     * again back; no SOUNDS page */
    pages_focus(0, 0);                                 /* the editor had Main in focus */
    focus_dev = focus_pg = -1;
    g1_set(3, 1);                                      /* selecting PATTERN already moves the editor */
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    check("MODERN: HOME on PATTERN opens the Silver Box, not DRUMS or the Steps controller; the editor follows",
          page == 0u && pg_dev[pg_cur_dev].module < 0 && pg_dev[pg_cur_dev].track < pg_ndev
          && pg_track_mod(pg_dev[pg_cur_dev].track) == pat && pg_cur_page == 0u
          && focus_dev == (int)pg_cur_dev && focus_pg == 0);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    check("  HOME again on the instrument's first page: patch home (no SOUNDS page)",
          page == 0u && pg_cur_dev == pages_home() && !pg_cur_page && !on_screen("SOUNDS") && !on_screen("SOUND "));
    tap(BTN_SEQ);
    later(NUDGE_MS + 100u);
    ok = page == PAGE_SEQ;
    tap(BTN_SEQ);
    later(NUDGE_MS + 100u);
    ok &= page == PAGE_SONG && on_screen("PATTERN");
    tap(BTN_SEQ);
    later(NUDGE_MS + 100u);
    check("  SEQ tapped: STEPS; again: SONG; again: STEPS", ok && page == PAGE_SEQ);
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    {                                                   /* (its header's second section names the page as the sheet does, #2048) */
        head_t h;
        head_layout(&h);
        ok = page == PAGE_ENV && !strcmp(h.b, "TRACKS") && !on_screen("DEFAULTS");
    }
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    ok &= page == PAGE_SEQ;
    tap(BTN_SEQ);
    later(NUDGE_MS + 100u);
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    ok &= page == PAGE_ENV;
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    ok &= page == PAGE_SONG;
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    tap(BTN_SEQ);
    later(NUDGE_MS + 100u);
    check("  ENV tapped on STEPS: TRACKS (its header TRACKS), again back to STEPS; on SONG: TRACKS, again back to SONG; SEQ on TRACKS: STEPS",
          ok && page == PAGE_SEQ);
    {                                                   /* the sequencer's heading (H-A, D-1942) */
        head_t h;
        char nm[40], pv[24], rn[16];
        int mod;
        page_show(PAGE_SEQ);
        later(NUDGE_MS + 100u);
        mod = seq_module();
        head_layout(&h);
        seq_name(seq_trk, nm);
        if (seq_map() >= 0)
            seq_row_name(0, seq_row, rn);
        else
            seq_note_name(rn, seq_grid_note(-1, seq_row))[0] = 0;
        printf("      (STEPS: %s > %s, %u/%u rows, %u/%u pages)\n", h.a, h.b, h.cd + 1u, h.nd, h.cg + 1u, h.ng);
        held_snap("ha-steps-drum");
        snprintf(pv, sizeof pv, "PATTERN %d: 1-16", eng_pattern_playing((uint32_t)mod) + 1);
        check("H-A on STEPS, two levels as a device page's (D-1999): the selected row by its name (a gold dash per row of "
              "its grid, SELECT's row lit) > the pattern in view and the steps on screen (PATTERN 1: 1-16, a sky dash per 16 "
              "steps), one bar; no set word, no rate, no info line, no hint line; the track in the band under the grid",
              mod >= 0 && h.mode == HM_DEV && !strcmp(h.a, rn) && h.ns == 1u && on_screen(nm)
              && (seq_map() >= 0 ? h.nd == seq_rl_n && h.cd == seq_rl_first() + seq_row : h.nd == 8u && h.cd == seq_row)
              && !strcmp(h.b, pv) && h.ng == (uint32_t)(seq_len(mod) + 15) / 16u && h.cg == seq_pg
              && px(2u, 2u) == P_SEC1 && px(7u, LK_HH - 6u) != P_SAND && !on_screen("P01") && !on_screen("TRACK ")
              && steps_no_hint());
        {                                               /* SELECT: the first section's columns alone */
            uint32_t r0 = seq_row, xs = ((uint32_t)h.xd + LK_AD * 16u + 40u + 15u) >> 4, out;
            fb_watch_reset();
            enc(0, 1);
            later(100u);
            head_layout(&h);
            out = fb_sends_in(0, 0, 240u, LK_HH) - fb_sends_in(0, 0, xs, LK_HH);
            check("  SELECT on STEPS: the next row; its gold dash lit, only the first section's columns of the header sent",
                  seq_row != r0 && h.cd == (seq_map() >= 0 ? seq_rl_first() : 0u) + seq_row && fb_sends_in(0, 0, xs, LK_HH) > 0u && out == 0u
                  && fb_sent_in(0, 0, 240u, LK_HH, 2u) == 0u);
            enc(0, -1);
            later(100u);
        }
        check("  STEPS with nothing held: K1..K4's sliders under the header (LEN, RATE, SWING, GATE, their values) in the "
              "footer's place (D-1946)", on_screen("LEN") && on_screen("RATE") && on_screen("SWING")
              && on_screen("GATE") && px(2u, 232u) != P_SAND && !on_screen("ARM "));
        {                                               /* (a 32-step pattern: ALGO to its second 16, D-1945) */
            int32_t len0 = eng_get_param((uint32_t)mod, STEPS_P_LEN);
            eng_set_param((uint32_t)mod, STEPS_P_LEN, 32 << 16);
            ui_full = 1;
            loop();
            {
                int pat = eng_pattern(), c;
                uint32_t xs = ((uint32_t)h.xd >> 4) - 1u;
                for (c = 0, sr_k = 0, ui_full = 1, loop(); c < 15; c++)
                    enc(1, 1);
                later(100u);
                fb_watch_reset();
                enc(1, 1);
                later(100u);
                head_layout(&h);
                held_snap("ha-steps-drum-32");
                printf("      (32 steps, ALGO: %s, %u/%u pages, top bar %s)\n", h.b, h.cg + 1u, h.ng, msg_until ? msg_text : "free");
                snprintf(pv, sizeof pv, "PATTERN %d: 17-32", eng_pattern_playing((uint32_t)mod) + 1);
                check("  H-A pagination (D-1998): ALGO's 16th click, the cursor past step 16: the second section reads "
                      "PATTERN 1: 17-32, its second sky dash lit, only its columns of the header sent, and no top-bar toast "
                      "says it", seq_len(mod) == 32 && sr_k == 16u && !strcmp(h.b, pv) && h.ng == 2u && h.cg == 1u && seq_pg == 1u
                      && !msg_until && fb_sends_in(xs, 0, 240u, LK_HH) > 0u && fb_sends_in(0, 0, xs, LK_HH) == 0u && steps_no_hint());
                for (c = 0; c < 16; c++)
                    enc(1, 1);
                later(100u);
                check("  ALGO past the last step: the cursor on step 1 again, 1-16 shown, the pattern unchanged (it never "
                      "reaches another pattern)", sr_k == 0u && seq_pg == 0u && eng_pattern() == pat);
            }
            eng_set_param((uint32_t)mod, STEPS_P_LEN, len0);
            ui_full = 1;
            loop();
        }
        page_show(PAGE_SONG);
        later(NUDGE_MS + 100u);
        head_layout(&h);
        printf("      (SONG: %s > %s)\n", h.a, h.b);
        held_snap("ha-song");
        snprintf(pv, sizeof pv, "P%02u", (unsigned)song_row + 1u);
        check("  SONG's header (D-1999): the selected row, P01 (a gold dash per row on screen, the selected one lit) > SONG 1: "
              "1-16 (a sky dash per 16 entries); the knob row, no footer",
              !strcmp(h.a, pv) && h.nd == 8u && h.cd == (song_row & 7u) && !strncmp(h.b, "SONG 1", 6) && strstr(h.b, ": 1-16")
              && h.ng == (uint32_t)(song_len() / 16 + 1) && h.cg == 0u
              && px(2u, 2u) == P_SEC1 && px(2u, 232u) == C_BG && on_screen("PATTERN"));
        page_show(PAGE_SEQ);
        later(NUDGE_MS + 100u);
    }
    g1_set(3, 1);
    check("  the piano roll: no hint line under the grid either (D-1942)", page == PAGE_SEQ && seq_map() < 0 && steps_no_hint());
    {
        head_t h;
        head_layout(&h);
        held_snap("ha-steps-roll");
        check("  the piano roll's header: the track's gold dashes the eight pitches on screen, SELECT's lit",
              h.nd == 8u && h.cd == seq_row);
    }
    g1_set(1, 0);
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    check("  ENV tapped on a device page: nothing", page == 0u);
    for (n = 0, ok = 1; n < 5u; n++) {                  /* (no SELECT turn reaches a page of sets) */
        g1_set(n, 0);
        for (k = 0; k < 6; k++) {
            enc(0, k < 3 ? 1 : -2);
            ok &= page == 0u || page == PAGE_ENV || page == PAGE_SEQ || page == PAGE_SONG;
        }
    }
    check("  SELECT on every page: no page of sets (SOUNDS) anywhere", ok);

    /* ---- the two axes (D-1932): SELECT down the list on screen, ALGO sideways */
    g1_set(1, 0);
    {
        uint32_t d0 = pg_cur_dev, p0 = pg_cur_page;
        enc(1, 1);
        later(100u);
        ok = pg_cur_dev == d0 && (pg_dev[d0].npg < 2u || pg_cur_page != p0);
        enc(0, 1);
        later(100u);
        check("MODERN axes on a device page: ALGO the device's pages (the device stays), SELECT the next device on its first page",
              ok && pg_cur_dev != d0 && pg_cur_page == 0u);
    }
    g1_set(2, 0);
    enc(1, 1);
    later(100u);
    ok = df_pg == 1u && seq_trk == 0u;
    enc(1, 1);
    later(100u);
    ok &= df_pg == 1u && seq_trk == 0u;
    enc(0, 1);
    later(100u);
    check("  TRACKS: ALGO the track's second four (and no further), SELECT the next track on its first four",
          ok && seq_trk == 1u && df_pg == 0u && page == PAGE_ENV);
    g1_set(3, 0);
    {
        uint32_t r0 = seq_row, pg0 = seq_pg, k0 = sr_k;
        int mod = seq_module();
        enc(0, 1);
        later(100u);
        ok = seq_row != r0 && seq_pg == pg0;
        if (mod >= 0 && seq_len(mod) <= 16)
            seq_resize_press(0);                        /* (32 steps: a page to turn to) */
        later(100u);
        enc(1, 1);
        later(100u);
        check("  STEPS (a drum grid): SELECT the row, ALGO the cursor one step (D-1998)", ok && sr_k == k0 + 1u && !sr_on);
        enc(1, -1);
        if (mod >= 0)
            seq_resize_press(1);
        later(NUDGE_MS + 100u);
    }
    (void)eng_song_put(0, 0, 0, 0);
    (void)eng_song_put(0, 1, 1, 0);
    g1_set(4, 0);
    song_row = 0;
    enc(0, 1);
    later(100u);
    ok = song_row == 1u;
    enc(1, 1);
    later(100u);
    check("  SONG: SELECT the row; ALGO the cursor a place (D-1998)", ok && song_cx == 1u && song_pg == 0u && page == PAGE_SONG);
    g1_set(1, 0);
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    {
        uint32_t a0 = menu_area(), p0 = menu_pg;
        enc(1, 1);
        later(100u);
        ok = menu_area() == a0 && menu_pg != p0;
        enc(0, 1);
        later(100u);
        check("  settings: ALGO the area's pages, SELECT the next area", page == PAGE_MENU && ok && menu_area() != a0);
    }
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    held_down(BTN_OCT_DOWN, 50u);
    held_down(BTN_OCT_UP, 50u);
    held_up(BTN_OCT_DOWN);
    held_up(BTN_OCT_UP);
    later(NUDGE_MS + 100u);
    ok = help_on == HELP_SHEET && help_tab == 0u;
    check("  the controls sheet on a device page: its tab DEVICE (no SOUND)", ok && on_screen("DEVICE"));
    {                                                   /* the tab strip (D-1953): both names, a straight cut, the tab shown lit */
        uint32_t t0 = HC_M + 2u, tb = t0 + HC_TB;
        check("  its tab strip in the card: DEVICE and EVERYWHERE side by side, a straight cut, DEVICE's cell lit (D-1953)",
              on_screen("EVERYWHERE") && px(HC_IX + HC_TC, t0) == P_STRIP
              && px(HC_IX + HC_TC + 1u, tb - 1u) == P_STRIP && px(HC_IX + HC_TC - 2u, t0 + 2u) == P_SEC1
              && px(HC_IX + HC_IW - 2u, t0 + 2u) == P_SEC3);
    }
    {                                                   /* SELECT the other tab; ALGO the pages, on into the other tab (D-1950) */
        uint32_t n0 = help_lines(0), n1 = help_lines(1), t0 = HC_M + 2u, tb = t0 + HC_TB, body, out, twice, band, k;
        fb_watch_reset();
        enc(0, 1);
        later(100u);
        out = fb_sends_in(0, 0, 240u, 240u) - fb_sends_in(HC_M, HC_M, HC_M + HC_W, HC_M + HC_W);
        check("  SELECT: EVERYWHERE's first page, nothing outside the card", help_tab == 1u && help_top == 0u && out == 0u
              && px(HC_IX + HC_IW - 2u, t0 + 2u) == P_SEC1 && px(HC_IX + HC_TC - 2u, t0 + 2u) == P_SEC3);
        enc(0, -1);
        later(100u);
        ok = help_tab == 0u && help_top == 0u;
        for (k = 0; help_tab == 0u && k < 8u; k++) {
            fb_watch_reset();
            enc(1, 1);
            later(100u);
        }
        out = fb_sends_in(0, 0, 240u, 240u) - fb_sends_in(HC_M, HC_M, HC_M + HC_W, HC_M + HC_W);
        snprintf(m, sizeof m, "  SELECT back, then ALGO past DEVICE's last page (%u lines): EVERYWHERE's first, nothing outside the"
                 " card (%u px)", (unsigned)n0, (unsigned)out);
        check(m, ok && k == (n0 + HC_MVIS - 1u) / HC_MVIS && help_tab == 1u && help_top == 0u && out == 0u);
        fb_watch_reset();
        lcd_px = 0;
        enc(1, 1);
        later(100u);
        {                                               /* (its rows' pixels, each row drawn once more) */
            char b[HELP_LINE];
            uint32_t sent = lcd_px, i, y, rows = fb_sends_in(HC_IX, HC_MTOP, HC_IX + HC_IW, HC_BOT);
            body = fb_sent_in(HC_IX, HC_MTOP, HC_IX + HC_IW, HC_M + HC_W - 2u, 1u);
            twice = fb_sent_in(HC_IX, t0, HC_IX + HC_IW, tb, 2u);
            out = fb_sends_in(0, 0, 240u, 240u) - fb_sends_in(HC_M, HC_M, HC_M + HC_W, HC_M + HC_W);
            band = fb_sends_in(HC_IX, t0, HC_IX + HC_IW, t0 + HC_TD) + fb_sends_in(HC_IX, t0 + HC_TD + 3u, HC_IX + HC_IW, tb);
            lcd_px = 0;
            lcd_ovl_self = 1;
            for (i = help_top, y = HC_MTOP; i < n1 && i < help_top + HC_MVIS; i++, y += HC_ROW)
                help_row(HC_X0, y, help_text(i, b), HC_AC, 1);
            lcd_ovl_self = 0;
            snprintf(m, sizeof m, "  ALGO: EVERYWHERE's next page (%u lines): one fill of the body, each line once, of the strip its"
                     " dashes' rows alone, nothing outside the card (%u px)", (unsigned)n1, (unsigned)sent);
            check(m, n1 > HC_MVIS && help_tab == 1u && help_top == HC_MVIS && body == HC_IW * (HC_M + HC_W - 2u - HC_MTOP)
                  && rows == HC_IW * (HC_BOT - HC_MTOP) + lcd_px && twice == 0u && out == 0u && band == 0u
                  && fb_sent_in(HC_IX, t0 + HC_TD, HC_IX + HC_IW, t0 + HC_TD + 3u, 1u) == HC_IW * 3u);
        }
        for (k = 0; help_tab == 1u && k < 8u; k++) {
            enc(1, 1);
            later(100u);
        }
        check("  ALGO past EVERYWHERE's last page: round to DEVICE's first", k == (n1 - 1u) / HC_MVIS && help_tab == 0u
              && help_top == 0u);
        enc(1, -1);
        later(100u);
        check("  ALGO back: EVERYWHERE's last page", help_tab == 1u && help_top == (n1 - 1u) / HC_MVIS * HC_MVIS);
    }
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);

    /* ---- the verbs: held + black key n acts on thing n of the set on screen, + white key n on place n; each key side
     * names them (D-1915); GLO + a black key is the palette from any set */
    g1_set(1, 0);
    check("DEVICE: FX and SAVE name devices; PLAY mutes and solos tracks",
          g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "solo") && g1_layer(BTN_ACC, HL_FX, HL_KEYS, mt_play_device(0, 1) < 0 ? "No effects" : "FX on/off")
          && g1_layer(BTN_SAVE, HL_SAVE, HL_KEYS, "store") && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "mute"));
    g1_set(2, 0);
    check("TRACKS: REC arm, PLAY mute and solo, SEQ pattern, SAVE all tracks",
          g1_layer(BTN_REC, HL_REC, HL_KEYS, "arm") && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "solo")
          && g1_layer(BTN_SEQ, HL_SEQ, HL_KEYS, "pattern") && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "mute")
          && g1_layer(BTN_SAVE, HL_SAVE, HL_KEYS, "all tracks"));
    g1_set(3, 0);
    check("STEPS: REC step rec, FX accent, SAVE part or hit, SEL select, PLAY mute and solo, SEQ pattern",
          g1_layer(BTN_REC, HL_REC, HL_KEYS, "step rec") && g1_layer(BTN_ACC, HL_FX, HL_KEYS, "accent")
          && g1_layer(BTN_SAVE, HL_SAVE, HL_KEYS, "part") && g1_layer(BTN_SAVE, HL_SAVE, HL_KEYS, "hit")
          && g1_layer(BTN_SEL, HL_SEL, HL_KEYS, "STEP 1") && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "mute")
          && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "solo")
          && g1_layer(BTN_SEQ, HL_SEQ, HL_KEYS, "pattern"));
    held_down(BTN_EDIT, HL_VIEW_MS + 100u);
    ok = hl_side == HL_BAR && hv_krow() == HL_EDIT && on_screen("SHIFT") && on_screen("SWING") && on_screen("SIZE");
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    check("  EDIT held on STEPS: pattern tools in the knob row, history in the bar", ok);
    {                                                   /* the knob rows (D-1926) */
        char bar[400], b2[400], b3[400];
        int pt = pt_on;
        uint32_t note = seq_grid_note(seq_map(), seq_row), s0;
        pt_on = 1;
        held_down(BTN_EDIT, HL_VIEW_MS + 100u);
        hl_bar_text(bar, sizeof bar);
        held_snap("bar-edit");
        enc(1, 1);
        later(100u);
        hl_bar_text(b2, sizeof b2);
        ok = hv_krow() == HL_EDIT && g1s.lay_pg == 1u;
        enc(1, -1);
        later(100u);
        hl_bar_text(b3, sizeof b3);
        held_up(BTN_EDIT);
        later(NUDGE_MS + 100u);
        printf("      (EDIT: %s; ALGO: %s)\n", bar, b2);
        check("G1 knob row: EDIT held on STEPS, the knob row its first four as sliders in knob order (SHIFT, ROW, SWING, SIZE "
              "over < >, < >, 16THS, 16), no ALGO: the header's second level a dash per four, the first lit (D-1946)",
              strstr(bar, "/< >|< >|16|16") && knob_row_ok(bar, "SHIFT|ROW|SWING|SIZE", 1u, 0)
              && !strstr(bar, "LOAD") && !strstr(bar, "KEEP"));
        check("  ALGO turned, EDIT held: the second four (LOAD, KEEP), the second dash lit; back: the first again",
              ok && !strcmp(b2, "LOAD|KEEP/< >|< >@2:1") && knob_row_ok(b2, "LOAD|KEEP", 2u, 0) && !strcmp(b3, bar));
        pt_on = 0;
        held_down(BTN_EDIT, HL_VIEW_MS + 100u);
        hl_bar_text(b2, sizeof b2);
        enc(1, 1);
        later(100u);
        hl_bar_text(b3, sizeof b3);
        held_up(BTN_EDIT);
        later(NUDGE_MS + 100u);
        pt_on = pt;
        check("  with the pattern store off: one four, no dashes, and ALGO keeps it",
              knob_row_ok(b2, "SHIFT|ROW|SWING|SIZE", 0u, 0) && !strcmp(b2, b3));
        held_down(BTN_GLO, HL_VIEW_MS + 100u);
        enc(1, -1);
        later(100u);
        hl_bar_text(bar, sizeof bar);
        held_snap("bar-glo");
        enc(1, 1);
        later(100u);
        hl_bar_text(b2, sizeof b2);
        held_up(BTN_GLO);
        later(NUDGE_MS + 100u);
        printf("      (GLO: %s; ALGO: %s)\n", bar, b2);
        check("  GLO held: TEMPO .. TEMPO IS in the knob row, the first of two dashes lit, no button name (D-1946); ALGO: "
              "QUANTIZE .., the second lit",
              knob_row_ok(bar, "TEMPO|TIME SIG|CLICK|TEMPO IS", 1u, 0)
              && knob_row_ok(b2, "QUANTIZE|PREVIEW|COUNT-IN|ONCE", 2u, 0));
        for (s0 = 0; s0 < 16u && !eng_steps_note((uint32_t)seq_module(), s0, note); s0++)
            ;
        ct_key(ct_white((int)s0), 1);
        later(HL_VIEW_MS + 100u);
        hl_bar_text(bar, sizeof bar);
        held_snap("bar-step-drum");
        enc(0, 1);                                      /* (SELECT: the first device to lock, D-1933) */
        later(200u);
        hl_bar_text(b2, sizeof b2);
        held_snap("bar-lock-drum");
        ct_key(ct_white((int)s0), 0);
        later(NUDGE_MS + 100u);
        printf("      (a held step: %s; ALGO: %s)\n", bar, b2);
        check("  a step held: its four in the knob row (STEP, VEL, LEN, CHANCE), no ALGO, no button, no step named (the header says STEP, "
              "D-1947); SELECT: the device's page's four",
              knob_row_ok(bar, "STEP|VEL|LEN|CHANCE", 0u, 0) && !strstr(bar, "ARP") && !strstr(b2, "STEP ") && !strstr(b2, "ALGO")
              && !strstr(b2, "ARP"));
    }
    (void)eng_song_put(0, 0, 0, 0);
    (void)eng_song_put(0, 1, 1, 0);
    g1_set(4, 0);
    check("SONG: SEQ cue, SEL select, SAVE copy (entry n on the white keys), PLAY mute and solo",
          page == PAGE_SONG && g1_layer(BTN_SEQ, HL_SEQ, HL_KEYS, "cue") && g1_layer(BTN_PEN, HL_SEL, HL_KEYS, "select")
          && g1_layer(BTN_SAVE, HL_SAVE, HL_KEYS, "copy") && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "mute")
          && g1_layer(BTN_PLAY, HL_PLAY, HL_KEYS, "solo"));
    for (n = 1, ok = 1; n < 5u; n++) {
        g1_set(n, 0);
        held_down(BTN_ENV, HL_VIEW_MS + 100u);
        ok &= hl_b == HL_ENV && !pal_view && hl_side == HL_KEYS && on_screen("track");
        held_up(BTN_ENV);
        later(NUDGE_MS + 100u);
        held_down(BTN_GLO, HL_VIEW_MS + 100u);
        ok &= hl_b == HL_GLO && pal_view && hl_side == HL_KEYS;
        enc(1, -1);
        later(100u);
        ok &= !pal_view && on_screen("TEMPO") && (page == PAGE_SEQ ? hv_krow() == HL_GLO : hl_side == HL_BAR);
        held_up(BTN_GLO);
        later(NUDGE_MS + 100u);
    }
    check("MODERN: ENV shows tracks, GLO shows the palette until ALGO turns to the clock controls", ok);
    g1_set(0, 0);
    tap(BTN_GLO);
    check("  settings: GLO opens the clock bar directly", page == PAGE_MENU && g1_layer(BTN_GLO, HL_GLO, HL_BAR, "TEMPO"));
    tap(BTN_GLO);
    krow_clicks_suite();

    /* ---- OCT under a held verb: its key side's next things; letting go goes back to the first (D-1919) */
    g1_set(2, 0);
    w = octave;
    held_down(BTN_SAVE, HL_VIEW_MS + 100u);
    ok = hl_b == HL_SAVE && on_screen_whole("P01") && !on_screen_whole("P09");
    tap(BTN_OCT_UP);
    later(100u);
    check("G1: SAVE held on TRACKS + OCT+: its black keys patterns 9 .. (P09 shown, P01 gone), the octave as it was",
          ok && g1s.verb_pg == 1u && hl_b == HL_SAVE && on_screen_whole("P09") && !on_screen_whole("P01") && octave == w);
    tap(BTN_OCT_DOWN);
    tap(BTN_OCT_DOWN);
    later(100u);
    check("  OCT- twice: back to the first 8, and no further (P01)", g1s.verb_pg == 0u && on_screen_whole("P01") && octave == w);
    tap(BTN_OCT_UP);
    later(100u);
    w = eng_pattern();
    ct_key(ct_black(0), 1);                             /* SAVE + black key 1 on the second 8: pattern 9 */
    ct_key(ct_black(0), 0);
    check("  SAVE + black key 1 there: copy to P09, playback stays put",
          strstr(msg_text, "P09") && eng_pattern() == w && eng_pattern_has((uint32_t)drums, 8u));
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    check("  SAVE + black key 1 again: P09 now needs confirmation", eng_pattern() == w && strstr(msg_text, "P09") && strchr(msg_text, '?'));
    sv = (uint32_t)saved;
    held_up(BTN_SAVE);
    later(100u);
    check("  SAVE let go: its keys back on their first page; nothing saved (it was used)", g1s.verb_pg == 0u && (uint32_t)saved == sv);
    held_down(BTN_SAVE, HL_VIEW_MS + 100u);
    check("  SAVE held again: P01 on its first black key", hl_b == HL_SAVE && on_screen_whole("P01") && !on_screen_whole("P09"));
    held_up(BTN_SAVE);
    later(NUDGE_MS + 100u);

    /* ---- the cancel rule (D-1917): a button's own job on release after a tap; held until its layer showed, letting go
     * does nothing; a combination acts at once, before the layer */
    g1_set(1, 0);
    sv = (uint32_t)saved;
    tap(BTN_SAVE);
    later(NUDGE_MS + 100u);
    ok = (uint32_t)saved == sv + 1u;
    held_down(BTN_SAVE, HL_VIEW_MS + 100u);
    held_up(BTN_SAVE);
    later(NUDGE_MS + 100u);
    check("G1 cancel rule: SAVE tapped saves; SAVE held until its layer showed, then let go, does not", ok && (uint32_t)saved == sv + 1u);
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    ok = page == PAGE_MENU;
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    ok &= page == 0u;
    held_down(BTN_GLO, HL_VIEW_MS + 100u);
    held_up(BTN_GLO);
    later(NUDGE_MS + 100u);
    check("  GLO tapped: the settings, again back; GLO held past its layer then let go: nowhere", ok && page == 0u);
    held_down(BTN_SEQ, HL_VIEW_MS + 100u);
    held_up(BTN_SEQ);
    later(NUDGE_MS + 100u);
    check("  SEQ held past its layer then let go: no TRACKS", page == 0u);
    held_down(BTN_HOME, HL_VIEW_MS + 100u);
    held_up(BTN_HOME);
    later(NUDGE_MS + 100u);
    check("  HOME held past its layer then let go: nowhere", page == 0u);
    tap(BTN_SEL);
    tap(BTN_ENV);
    later(NUDGE_MS + 100u);
    check("  SEL, ENV tapped alone: nothing (no page, no layer, D-1917)", page == 0u && hl_b == HL_NONE);

    /* ---- PLAY held + a key or a knob, let go before its layer: the key solos, the knob does its job,
     * and PLAY's release then neither stops nor starts */
    g1_set(3, 0);
    tap(BTN_PLAY);
    later(NUDGE_MS + 100u);
    ok = eng_transport_running();
    k = g1_notes();
    held_down(BTN_PLAY, 50u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    held_up(BTN_PLAY);
    later(100u);
    check("G1: running, PLAY held + white key 2 on STEPS, let go at once: row solo, no step switched, the music plays on",
          ok && eng_transport_running() && g1_notes() == k && rows_any((uint32_t)drums));
    held_key(BTN_PLAY, ct_white(1));
    if (!eng_transport_running())
        tap(BTN_PLAY);
    later(100u);
    ok = eng_transport_running();
    held_down(BTN_PLAY, 50u);
    {
        int32_t st[7] = {0, 0, 0, 1, 0, 0, 0};
        panel_encoders(st);
        loop();
    }
    held_up(BTN_PLAY);
    later(100u);
    check("  PLAY held + K2 turned, let go at once: the music plays on", ok && eng_transport_running());
    g1_set(1, 0);
    if (!eng_transport_running())
        tap(BTN_PLAY);
    later(100u);
    w = eng_transport_running();
    held_down(BTN_PLAY, 50u);
    ct_key(ct_white(1), 1);
    ok = w && !(key_sounding >> ct_white(1) & 1u);
    ct_key(ct_white(1), 0);
    held_up(BTN_PLAY);
    later(100u);
    check("  on a device page: PLAY held + white 2 solos track 2 without a note, and PLAY's release does not stop",
          ok && eng_transport_running() && eng_steps_muted((uint32_t)drums) && !eng_steps_muted((uint32_t)pat));
    held_key(BTN_PLAY, ct_white(1));
    tap(BTN_PLAY);
    blocks(400);
    later(NUDGE_MS + 100u);

    /* REC + black key on TRACKS arms on the press, however long it stays down. */
    g1_set(2, 0);
    eng_arm_mask(s64(0));
    loop();
    held_down(BTN_REC, 50u);
    ct_key(ct_black(0), 1);
    later(200u);
    ok = mset_has(eng_arm_mask_get(), (uint32_t)drums) && hl_b == HL_NONE;
    ct_key(ct_black(0), 0);
    held_up(BTN_REC);
    later(NUDGE_MS + 100u);
    check("G1: REC + black key 1 on TRACKS, before REC's layer: DRUMS armed at once; let go, it stays armed, nothing records",
          ok && mset_has(eng_arm_mask_get(), (uint32_t)drums) && !seq_rec && !eng_transport_running());
    {
        const uint32_t *ws;
        n = (uint32_t)eng_steps_notes((uint32_t)drums, &ws);
    }
    held_down(BTN_REC, 50u);
    ct_key(ct_black(0), 1);
    later(100u);
    ok = !mset_has(eng_arm_mask_get(), (uint32_t)drums);
    later(900u);
    ok &= !on_screen("CLEAR P");
    later(1100u);
    ct_key(ct_black(0), 0);
    held_up(BTN_REC);
    later(NUDGE_MS + 100u);
    check("  REC + black key 1 held 2 s: disarmed once, no clear prompt, pattern intact",
          n && ok && (uint32_t)eng_steps_notes((uint32_t)drums, &ws0) == n && !mset_has(eng_arm_mask_get(), (uint32_t)drums));

    /* ---- a held step (D-1909): the grid stays, its bar names the step's values, the knobs act at once */
    g1_set(3, 0);
    {
        uint32_t note = seq_grid_note(seq_map(), seq_row), s0, v0, v1;
        for (s0 = 0; s0 < 16u && !eng_steps_note((uint32_t)drums, s0, note); s0++)
            ;
        v0 = (eng_steps_note((uint32_t)drums, s0, note) >> 19) & 127u;
        ct_key(ct_white((int)s0), 1);
        later(HL_VIEW_MS + 100u);
        ok = hv_krow() == HL_STEP && lcd_ovl == OVL_NONE && on_screen("VEL");
        enc(3, -1);                                     /* K2: the velocity, at once */
        v1 = (eng_steps_note((uint32_t)drums, s0, note) >> 19) & 127u;
        ct_key(ct_white((int)s0), 0);
        later(NUDGE_MS + 100u);
        snprintf(m, sizeof m, "G1: a step held on the grid: its bar alone, the grid whole; K2 sets its velocity at once (%u > %u), "
                 "the note stays on its release", (unsigned)v0, (unsigned)v1);
        check(m, s0 < 16u && ok && v1 != v0 && eng_steps_note((uint32_t)drums, s0, note));
    }

    /* ---- the other buttons and the sandbox: nothing */
    page_show(0);
    later(NUDGE_MS + 100u);
    {
        uint32_t any = 0;
        for (n = BTN_OCT_DOWN; n <= BTN_OCT_UP; n++) {
            held_down(n, HL_VIEW_MS + 100u);
            any |= hl_b != HL_NONE || lcd_ovl;
            held_up(n);
            later(NUDGE_MS + 100u);
        }
        check("OCT- and OCT+ held alone on a device page: no layer", !any);
        held_down(BTN_ARP, HL_VIEW_MS + 100u);
        check("ARP held on a device page: performance overlay", lcd_ovl == OVL_HELD && on_screen("PERFORMANCE"));
        held_up(BTN_ARP);
        later(NUDGE_MS + 100u);
    }
    held_wire(2);
    held_down(BTN_ENV, HL_VIEW_MS + 100u);
    check("ENV held while the patch wires ENV's jack: tracks still open", hl_b == HL_ENV && hl_side == HL_KEYS && !pal_view);
    held_up(BTN_ENV);
    held_wire(-1);
    later(NUDGE_MS + 100u);
    (void)pat;
    check("(909 KIT)", load("909 KIT") == 0);
    pv_gen++;
    page_show(0);
    screen_patch();
    later(2000);
    held_seq_page(0);
    held_down(BTN_PLAY, HL_VIEW_MS + 100u);
    check("PLAY held on the 909 Kit's drum grid: black row names, numbered white keys, then etc.",
          hl_b == HL_PLAY && hl_side == HL_KEYS && hk_octave() && on_screen_whole("KICK") && on_screen_whole("SNARE")
          && on_screen_whole("1") && on_screen_whole("7"));
    held_snap("play-drum-909");
    ct_key(ct_black(5), 1);
    ct_key(ct_black(5), 0);
    ct_key(ct_white(7), 1);
    ct_key(ct_white(7), 0);
    check("Beyond the first octave: white 8 solos HI TOM",
          !eng_steps_row_muted(seq_module(), seq_list_note(7)) && eng_steps_row_muted(seq_module(), seq_list_note(0)));
    ct_key(ct_white(7), 1);
    ct_key(ct_white(7), 0);
    check("White 8 again restores black 6's LOW TOM mute",
          eng_steps_row_muted(seq_module(), seq_list_note(5)) && !eng_steps_row_muted(seq_module(), seq_list_note(0)));
    ct_key(ct_black(5), 1);
    ct_key(ct_black(5), 0);
    held_up(BTN_PLAY);
    later(NUDGE_MS + 100u);
    check("(SCROUNGE: 8 tracks)", load("SCROUNGE") == 0 && eng_steps_count() == 8);
    pv_gen++;
    page_show(0);
    screen_patch();
    later(2000);
    eng_arm_mask(s64(0));
    g1_set(2, 0);
    held_down(BTN_REC, HL_VIEW_MS + 100u);
    {
        char n1[24];
        seq_name(0, n1);
        check("REC held on SCROUNGE's TRACKS: all eight tracks on the black keys, each name whole", hl_b == HL_REC && on_screen_whole(n1)
              && hk_black(7) == P_NIGHT);
    }
    held_snap("rec-tracks-scrounge");
    held_up(BTN_REC);
    later(NUDGE_MS + 100u);
    eng_arm_mask(s64(0));
    page_show(0);
    later(NUDGE_MS + 100u);
    g1_steps_suite();
    mlen = 0;                                           /* (the MIDI log: room for the suites after this one) */
}

/* MODERN (#552): every binding on MODERN's held layers shows where its row works. In each controls-test fixture
 * (controls_test.h ct_enter), each held button held alone opens its layer, and each of its rows that works there (hl_rows)
 * is drawn: a bar entry's control and word, a key row's word in the legend band (HOME's key rows: the palette). Every entry
 * of MODERN's held lists has to show in some fixture, but in sandbox mode, where no layer opens (held_ui.c). Called after
 * controls_suite (ct_enter, ct_reset) */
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
/* MODERN: PLAY held + HOME locks its layer open and says so; the layer reopening locked keeps that message */
static void held_lock_suite(void)
{
    int said, kept;
    cfg.layout = 1;
    if (!ct_enter(HS_DEVICE, 2)) {
        check("MODERN's lock: a device page with tracks opens", 0);
        return;
    }
    later(NUDGE_MS + 100u);
    held_down(BTN_PLAY, HL_VIEW_MS + 100u);
    tap(BTN_HOME);
    later(100u);
    said = on_screen("PLAY LOCKED");
    held_up(BTN_PLAY);
    later(400u);
    kept = on_screen("mute") && lay_lock_bit;
    check("MODERN: PLAY held + HOME on DEVICE: PLAY LOCKED; PLAY let go, its mute keys stay open", said && kept);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
}
/* MODERN: what a locked layer's message covers, and what its sides leave, is drawn at the next frame, in part (the feedback
 * audit's 4 and 7). SEL locked as the audit locks it (SEL, HOME, SEL let go, HOME let go, 20 ms apart), then: HOME again
 * on a drum grid, the sides and LOCKED gone; PRESET on SONG, the next song in the header; SEL + a white key on the roll,
 * the selected step. A knob or a key finds the locked button out of panel_held, as main.c's knobs_poll
 * and keys_poll leave it. Last, SEL held past its layer on SONG (not locked) + PRESET: the layer closes as the song
 * changes, and the rows it never covered are the new song's too */
static void lock_redraw_suite(void)
{
    static const uint32_t ST[4] = {HS_DRUM, HS_SONG, HS_ROLL, HS_SONG};
    static const char *const NM[4] = {"SEL locked, STEPS, drum grid: HOME again drops the layer's sides and LOCKED",
                                      "SEL locked, SONG: PRESET drops LOCKED, the header names the next song",
                                      "SEL locked, the roll: SEL + a white key drops LOCKED, its step selected",
                                      "SEL held on SONG, its layer up: PRESET closes it, every row the next song's"};
    char m[300];
    uint32_t i, sends, stale;
    int in, before, after;
    cfg.layout = 1;
    for (i = 0; i < 4u; i++) {
        in = ct_enter(ST[i], 0);
        later(NUDGE_MS + 100u);
        ui_full = 1;                                    /* (the fixture's notes, put in directly, on screen) */
        loop();
        if (i < 3u) {
            held_down(BTN_SEL, 20u);
            held_down(BTN_HOME, 20u);
            held_up(BTN_SEL);
            later(20u);
            held_up(BTN_HOME);
            later(20u);
            before = lay_lock_bit != 0u && hl_b == HL_SEL && on_screen("SEL LOCKED");
        } else {
            held_down(BTN_SEL, HL_VIEW_MS + 100u);
            before = hl_b == HL_SEL && !lay_lock_bit;
        }
        fb_watch_reset();
        if (i == 0u) {
            panel_held |= 1u << BTN_HOME;
            panel_edges(1u << BTN_HOME, 0);
            later(10u);
        } else {
            panel_held &= ~lay_lock_bit;
            if (i == 2u)
                ct_key(ct_white(1), 1);
            else
                enc(6, 1);
        }
        sends = fb_sends_in(0, 0, 240u, 240u);
        after = !on_screen("LOCKED") && (i ? i < 3u || hl_b == HL_NONE : !lay_lock_bit && hl_b == HL_NONE);
        stale = fb_stale();
        snprintf(m, sizeof m, "MODERN, %s at the next frame, in part (%u pixels sent), nothing stale (%u)", NM[i],
                 (unsigned)sends, (unsigned)stale);
        check(m, in && before && after && sends && sends < 240u * 240u && !stale);
        if (i == 0u)
            held_up(BTN_HOME);
        else if (i == 3u)
            held_up(BTN_SEL);
        else {
            if (i == 2u)
                ct_key(ct_white(1), 0);
            tap(BTN_HOME);
        }
        later(NUDGE_MS + 100u);
    }
}
/* MODERN: the empty piano roll says PRESS REC TO WRITE NOTES where its cells would be (the owner, 2026-12-20, D-2043).
 * A note written takes it away in part, the pattern emptied again brings it back, step record and a selected step take
 * it away; nothing stale each time. A drum grid and CLASSIC never say it */
static int empty_roll_says(void)
{
    return on_screen("PRESS REC") && on_screen("TO WRITE NOTES");
}
static void empty_roll_suite(void)
{
    static const uint32_t none[1];
    char m[400];
    int mod, says[6];
    uint32_t sends[3], stale[6];
    cfg.layout = 1;
    if (ct_load("<7PH"))
        return;
    ct_seq(1, 0, 1);
    mod = seq_module();
    later(NUDGE_MS + 100u);
    ui_full = 1;
    loop();
    says[0] = seq_map() < 0 && empty_roll_says();
    stale[0] = fb_stale();
    fb_watch_reset();                                   /* a note written: the words go, the grid back */
    eng_steps_toggle((uint32_t)mod, 2u, seq_grid_note(-1, seq_row), STEP_VEL);
    seq_sync(mod);
    ui_rows();
    loop();
    says[1] = !empty_roll_says();
    sends[0] = fb_sends_in(0, 0, 240u, 240u);
    stale[1] = fb_stale();
    fb_watch_reset();                                   /* emptied again: the words back */
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    seq_sync(mod);
    ui_rows();
    loop();
    says[2] = empty_roll_says();
    sends[1] = fb_sends_in(0, 0, 240u, 240u);
    stale[2] = fb_stale();
    fb_watch_reset();                                   /* step record: the words go */
    tap(BTN_REC);
    later(100u);
    says[3] = sr_on && !empty_roll_says();
    sends[2] = fb_sends_in(0, 0, 240u, 240u);
    stale[3] = fb_stale();
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    held_key(BTN_SEL, ct_white(2));                     /* a step selected: the words go; HOME lets go, back */
    later(100u);
    says[4] = !sr_on && hand_on() && !empty_roll_says();
    stale[4] = fb_stale();
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    says[4] = says[4] && !hand_on() && empty_roll_says();
    cfg.layout = 0;                                     /* CLASSIC: never */
    ct_load("<7PH");
    ct_seq(1, 0, 1);
    later(NUDGE_MS + 100u);
    ui_full = 1;
    loop();
    says[5] = seq_map() < 0 && !empty_roll_says();
    stale[5] = fb_stale();
    snprintf(m, sizeof m, "MODERN's empty roll says PRESS REC TO WRITE NOTES (%d), a note takes it away (%d, %u px sent), emptied "
             "it comes back (%d, %u px), step record (%d, %u px) and a selected step (%d) take it away; CLASSIC never (%d); "
             "nothing stale (%u %u %u %u %u %u)", says[0], says[1], (unsigned)sends[0], says[2], (unsigned)sends[1], says[3],
             (unsigned)sends[2], says[4], says[5], (unsigned)stale[0], (unsigned)stale[1], (unsigned)stale[2], (unsigned)stale[3],
             (unsigned)stale[4], (unsigned)stale[5]);
    check(m, says[0] && says[1] && says[2] && says[3] && says[4] && says[5] && sends[0] < 240u * 240u && sends[1] < 240u * 240u
          && !stale[0] && !stale[1] && !stale[2] && !stale[3] && !stale[4] && !stale[5]);
    cfg.layout = 1;
}
/* the header's dash row under section k (0 the first, 1 the second): its colour in the middle of the section's dashes */
static uint16_t hd_dash(uint32_t k)
{
    head_t h;
    uint32_t x0, x1;
    head_layout(&h);
    x0 = k ? ((uint32_t)h.xd + (LK_AD + 6u) * 16u + 8u) >> 4 : 6u;
    x1 = (uint32_t)((k ? h.xs : h.xd) - 64) >> 4;
    return px((x0 + x1) / 2u, LK_HH - 6u);
}
/* sandbox mode begun by the editor's LIVE while the settings show, opened from STEPS: the settings stay, and GLO's way
 * back is the sandbox page, not STEPS, which does not open in sandbox mode (D-232) */
static void sb_menu_suite(void)
{
    cfg.layout = 1;
    ct_load_factory("909 KIT");
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    check("sandbox mode begun in the settings: GLO on STEPS opens them", page == PAGE_MENU && trail_n && trail[trail_n - 1u].page == PAGE_SEQ);
    sandbox_live(1, fm1_ms + 20000u);
    later(200u);
    check("  the editor's LIVE begins sandbox mode: the settings stay", sb_on && page == PAGE_MENU);
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    check("  GLO goes back to the sandbox page, not to STEPS (D-232)", sb_on && page == 0u);
    sandbox_live(0, 0);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}

/* MODERN: every section of the chevron header has its dash row (D-1954): alone, one dash, lit; nothing to count, one
 * unlit dash. SONG, EDIT held on STEPS, a step in hand on STEP > NOTE, a patch with no Steps track (TRACKS, STEPS),
 * sandbox mode before the editor's device; HELD_SNAP: each as head-dash-<case> */
static void head_dash_suite(void)
{
    static const char *const NO_STEPS[] = {"dx7-voice", "fx-none", "matrix-audio", "dx7-poly"};
    char n[M1_NAME + 1u], m[200];
    uint32_t i, s, g, dn, pi, pn;
    int ok;
    cfg.layout = 1;
    ct_load_factory("909 KIT");
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    held_down(BTN_EDIT, HL_VIEW_MS + 100u);
    held_snap("head-dash-edit");
    check("MODERN header (D-1954): EDIT held on STEPS: EDIT's one dash, lit", hv_krow() == HL_EDIT && hd_dash(0) == P_GOLD);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEL, 50u);                            /* (a step in hand, SELECT to the lock view's first: STEP, its own four) */
    ct_key(ct_white(2), 1);
    loop();
    ct_key(ct_white(2), 0);
    held_up(BTN_SEL);
    later(HL_VIEW_MS + 100u);
    enc(0, -8);
    later(NUDGE_MS + 100u);
    held_snap("head-dash-step-note");
    check("  a step in hand on STEP > NOTE: NOTE's one dash, lit", hand_on() && seq_lock_where(&g, &dn, &pi, &pn) < 0
          && hd_dash(1) == P_SKY);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    for (s = 0; s < ENG_SONGS && eng_song_len(s); s++)
        ;
    song_sel = (uint8_t)s;
    page_show(PAGE_SONG);
    later(NUDGE_MS + 100u);
    held_snap("head-dash-song");
    for (i = 6, ok = 0; i < 60u; i++)
        ok |= px(i, LK_HH - 6u) == P_GOLD;
    check("  SONG with an empty song: the selected row's gold dash lit, the entry section's one dash lit", s < ENG_SONGS && !song_len()
          && ok && hd_dash(1) == P_SKY);
    song_sel = 0;
    page_show(0);
    later(NUDGE_MS + 100u);
    for (i = 0, ok = 0; i < sizeof NO_STEPS / sizeof NO_STEPS[0] && !ok; i++) {   /* (a patch with no Steps track) */
        snprintf(n, sizeof n, "%s", NO_STEPS[i]);
        snprintf(m, sizeof m, "build/panel-fixtures/%s.m1p", n);
        ct_reset();
        ok = !load_fixture(m) && !eng_steps_count();
    }
    page_show(PAGE_ENV);
    later(NUDGE_MS + 100u);
    held_snap("head-dash-tracks-none");
    snprintf(m, sizeof m, "  TRACKS on a patch with no Steps track (%s): the track section's one unlit dash", n);
    check(m, ok && vp_kind() && hd_dash(0) == P_SEC1_OFF && hd_dash(1) == P_SKY);
    page_show(PAGE_SEQ);
    later(NUDGE_MS + 100u);
    held_snap("head-dash-steps-none");
    check("  STEPS on it: the track and pattern sections, one unlit dash each", ok && seq_headed() && hd_dash(0) == P_SEC1_OFF
          && hd_dash(1) == P_SEC2_OFF);
    check("  .. the page says Patch has no SEQ, no hint line (D-1971)", on_screen_whole("Patch has no SEQ")
          && !on_screen("SEQ tracks") && !on_screen("Steps module"));
    held_down(BTN_SEQ, HL_VIEW_MS + 1u);
    check("  SEQ with no Steps track offers no pattern clear", !on_screen("REC TWICE"));
    held_up(BTN_SEQ);
    tap(BTN_HOME);
    check("  HOME without a track falls back to patch home", page == 0u && pg_cur_dev == pages_home() && !pg_cur_page);
    later(NUDGE_MS + 100u);
    ui_full = 1;
    later(100u);
    check("  its device page (no presets): no hint line above the footer (D-1970)", !hc_dev_presets() && !on_screen("PRESET")
          && !on_screen("ENV+"));
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);
    check("  the settings: no hint line (D-1970)", page == PAGE_MENU && !on_screen("ALGO page") && !on_screen("SAVE close")
          && !on_screen("GLO back"));
    tap(BTN_GLO);
    page_show(0);
    later(NUDGE_MS + 100u);
    sandbox_live(1, fm1_ms + 20000u);
    for (i = 0; msg_until && i < 60u; i++)              /* (the bar's message ends: the header's band) */
        later(100u);
    ui_full = 1;
    later(100u);
    held_snap("head-dash-sandbox");
    check("  sandbox mode before the editor sends its device: one unlit dash in each section", sb_on && !sb_have
          && hd_dash(0) == P_SEC1_OFF && hd_dash(1) == P_SEC2_OFF);
    sandbox_live(0, 0);
    ui_full = 1;
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}
/* MODERN's messages (D-1976, D-1977, D-1978): in the header's second and third sections, the first staying; what they
 * send; what they leave behind; the octave by the tempo */
static int scr_at_least(const char *s, uint32_t x)
{
    uint32_t i;
    for (i = 0; i < SCR_N; i++)
        if (scr_text[i].w && strstr(scr_text[i].s, s))
            return scr_text[i].x >= x;
    return 0;
}
static void toast_suite(void)
{
    static uint16_t keep[240 * LK_HH];
    head_t h;
    uint32_t x0, tip, y, x, out;
    int ok, same;
    char nm[TRACK_NAME_MAX + 8];
    char m[160];
    cfg.layout = 1;
    if (!ct_enter(HS_DEVICE, 0)) {
        check("MODERN's messages: a device page opens", 0);
        return;
    }
    later(NUDGE_MS + 1500u);
    ui_full = 1;                                        /* (the header as a whole draw draws it) */
    later(100u);
    head_layout(&h);
    tip = ((uint32_t)h.xd >> 4) + LK_AD;
    memcpy(keep, fb, sizeof keep);
    fb_watch_reset();
    ui_msg("TOO MANY NOTES TO DOUBLE", 1000);
    x0 = msg_x0;
    held_snap("toast-device");
    for (y = 0, same = 1; y < LK_HH; y++)
        for (x = 0; x < x0; x++)
            same &= fb[y * 240u + x] == keep[y * 240u + x];
    out = fb_sends_in(0, 0, x0, 240u) + fb_sends_in(x0, LK_HH, 240u, 240u);
    check("MODERN, a message on a device page: the header's second and third sections ivory, the first (the device, its "
          "dashes) untouched and not sent, nothing under the header sent (D-1976)",
          x0 > 0u && x0 < tip && same && out == 0u && px(236u, 2u) == C_FG && px(x0 + 2u, 0) == C_FG);
    check("  its text a FONT_S em after the chevron's point, in two lines when one does not fit",
          scr_at_least("TOO MANY NOTES", tip + 6u + 13u) && on_screen("DOUBLE") && !on_screen("TOO MANY NOTES TO DOUBLE"));
    fb_watch_reset();
    later(1100u);
    for (y = 0, same = 1; y < LK_HH * 240u; y++)
        same &= fb[y] == keep[y];
    check("  at its end the header is the page's again, pixel for pixel, the first section not sent again",
          !msg_until && same && fb_sends_in(0, 0, ((uint32_t)h.xd >> 4) - 1u, LK_HH) == 0u && fb_sends_in(0, LK_HH, 240u, 240u) == 0u);
    tap(BTN_OCT_UP);
    later(100u);
    held_snap("toast-octave-device");
    check("MODERN: OCT+ shows no message; +1 by the footer's tempo while the octave is not 0 (D-1977)",
          octave == 1 && !msg_until && on_screen_whole("+1"));
    tap(BTN_OCT_DOWN);
    later(100u);
    check("  OCT- back to 0: the +1 goes", octave == 0 && !msg_until && !on_screen_whole("+1"));
    pages_ensure();
    later(100u);
    fb_watch_reset();
    dev_arm(0);
    later(100u);
    held_snap("toast-arm-device");
    for (y = FOOT_Y, same = 0; y < 240u; y++)
        for (x = 0; x < 120u; x++)
            same += fb[y * 240u + x] == C_RED;
    check("MODERN: the footer's ARM is the arm mark, a disc in the record red, and only the footer and the device's row "
          "are sent (D-1979)", same >= 20u && fb_sends_in(0, 0, 240u, LK_HH) == 0u);
    ok = !msg_until && mset_any(eng_arm_mask_get()) && on_screen("ARMED");
    dev_arm(0);
    later(100u);
    check("MODERN: a device armed and disarmed shows no message; the footer names what is armed "
          "(D-1976)", ok && !msg_until && !mset_any(eng_arm_mask_get()));
    dp_none_msg(pg_ndev);
    check("MODERN: PRESET on a module says where its patches are: PATCHES: HOLD GLO",
          !strcmp(msg_text, MSG_NONE_PATCHES_M) && on_screen("PATCHES:") && on_screen("HOLD GLO"));
    later(2000u);
    {   /* each refusal that says where to go, beside the longest first section the header gives it (104 px): at most
         * two lines, nothing cut (msg_slot's split) */
        static const char *const SAYS[] = {MSG_PATTERNS_M, MSG_PATTERNS_KEYS_M, MSG_NONE_PATCHES_M, MSG_NONE_YET_M, MSG_OLD_PATCH, MSG_FX_TOGGLE_ONLY,
                                           MSG_REC_NO_TRACK_M, MSG_COPY_WHERE_M, MSG_COPY_KEYS_M, MSG_ENTRY_WHERE_M, MSG_STORE_WHERE_M,
                                           MSG_STEP_WHERE_M, MSG_FX_WHERE_M, MSG_LFO_WHERE_M, MSG_OCT_WHERE_M,
                                           MSG_BARS_M, MSG_ENTRY_BARS_M, MSG_NO_ROW_M, MSG_LOCK_PAGES_M};
        uint32_t i, max = 240u - 6u - ((104u * 16u + (LK_AD + 6u + MSG_PAD) * 16u + 8u) >> 4);
        char a[40], b[40], bad[64] = "";
        for (i = 0; i < sizeof SAYS / sizeof *SAYS; i++) {
            uint32_t na;
            put(a, SAYS[i])[0] = 0;
            msg_split(a, b, max);
            na = str_len(a);
            if (strncmp(a, SAYS[i], na) || (b[0] ? SAYS[i][na] != ' ' || strcmp(b, SAYS[i] + na + 1u) : SAYS[i][na] != 0))
                put(bad, SAYS[i])[0] = 0;
        }
        snprintf(m, sizeof m, "MODERN: every refusal that says where to go fits the top bar in two lines (%s)", bad[0] ? bad : "all fit");
        check(m, !bad[0]);
    }
    ct_load_factory("909 KIT");
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 1500u);
    seq_name(seq_trk, nm);
    tap(BTN_OCT_UP);
    later(100u);
    head_layout(&h);
    check("MODERN STEPS: OCT+ puts +1 after the track's name in the band under the grid (STEPS has no footer, D-1977, "
          "D-1999)", octave == 1 && !msg_until && !strstr(h.a, "+1") && strstr(band_text(), "+1") != 0 && on_screen("+1"));
    seq_arm_set(mset_none());
    later(100u);
    fb_watch_reset();
    seq_arm_set(mset_one((uint32_t)eng_steps_module(seq_trk)));
    later(100u);
    held_snap("arm-steps");
    for (y = BAND_Y, same = 0; y < 240u; y++)
        for (x = 0; x < 240u; x++)
            same += fb[y * 240u + x] == C_RED;
    check("MODERN STEPS: an armed track's arm mark after its name in the band, red, the band alone sent (D-1979, D-1999)",
          same >= 15u && strstr(band_text(), "ARMED") && fb_sends_in(0, 0, 240u, BAND_Y) == 0u);
    tap(BTN_OCT_DOWN);
    later(100u);
    held_down(BTN_SEQ, 50u);
    tap(BTN_REC);
    later(100u);
    ok = msg_until && on_screen("CLEAR P01") && on_screen("REC AGAIN");
    tap(BTN_REC);
    later(100u);
    held_up(BTN_SEQ);
    later(100u);
    check("MODERN STEPS: SEQ + REC asks CLEAR P01? REC AGAIN beside the track; REC again clears, and the question goes "
          "with no message after it (the grid says it, D-1976)", ok && !msg_until && !on_screen("REC AGAIN") && !g1_notes());
    held_down(BTN_EDIT, 50u);
    tap(BTN_OCT_DOWN);
    later(100u);
    held_up(BTN_EDIT);
    later(100u);
    check("  EDIT + OCT- undoes it: UNDONE, no gesture named (D-1978)", !strcmp(msg_text, MSG_UNDONE_M) && g1_notes() > 0);
    later(1500u);
    memcpy(keep, fb, sizeof keep);
    ui_msg("NO TRACK ARMED", 1000);
    held_snap("toast-steps");
    head_layout(&h);
    check("MODERN STEPS, a message: the first section stays, the track (and its arm / REC) in the band, the steps give way (D-1976, D-1999)", msg_x0 > 0u && scr_at_least(nm, 0u) && !on_screen("1-16") && on_screen("NO TRACK ARMED"));
    later(1100u);
    for (y = 0, same = 1; y < LK_HH * 240u; y++)
        same &= fb[y] == keep[y];
    check("  at its end STEPS' two levels again, pixel for pixel", !msg_until && same && on_screen("1-16"));
    cfg.layout = 0;
    ct_reset();
}
static void held_modern_suite(void)
{
    static uint16_t seen[HL_NB * HS_COUNT];                     /* per (button, state) tab of MODERN's: its list's entries drawn, a bit each */
    static uint8_t shot[HL_NB * HS_COUNT / 8u + 1u];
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
                held_down(HL_BTN[b], HL_VIEW_MS + 100u);
                if (b == HL_GLO && pal_view) {
                    enc(1, -1);                         /* the clock controls replace the palette */
                    later(100u);
                }
                n = hl_rows(b, it, &sides, &sig);
                if (hl_b == b && hl_side == (HL_KEYS | HL_BAR) && bad++ < 12u) {   /* (G1: a key side or a bar, never both) */
                    snprintf(m, sizeof m, "MODERN: %.4s held in %s: key side and bar together", &HL_NAMES[4u * b], HS_NAME[s]);
                    check(m, 0);
                }
                if (hl_b != b && page == PAGE_SEQ && b == HL_GLO && hv_krow() == b) {
                    t = b * HS_COUNT + s;               /* (STEPS: their knobs the knob row's, their buttons the sheet's) */
                    seen[t] = 0xFFFFu;
                }
                if (hl_b == b && n) {
                    opened++;
                    t = b * HS_COUNT + s;               /* (the tab in MODERN's lists) */
                    k = t;
                    if (!(shot[t >> 3] >> (t & 7u) & 1u)) {   /* (HELD_SNAP: each layer once, its first fixture) */
                        char nm[48];
                        shot[t >> 3] |= (uint8_t)(1u << (t & 7u));
                        snprintf(nm, sizeof nm, "modern-held-%.4s-%s", &HL_NAMES[4u * b], HS_NAME[s]);
                        held_snap(nm);
                    }
                    char ceb[HV_EB], ctg[HV_TAG], *ce = hl_entries(b, ceb, ctg);
                    int caps = ce > ceb && (uint8_t)ceb[0] - 1u < 4u;   /* (a bar of caps: its buttons left to the sheet, D-1946) */
                    for (i = 0; i < n; i++) {
                        int key = (HL_COND[it[i]] & HL_KEYROW) != 0, ok;
                        ok = (!key && caps) || (hl_drawn(hl_word(it[i])) && (key || hl_drawn(hl_key(it[i]))));
                        if (key && !page && b == HL_FX && mt_play_device(0, 1) < 0)
                            ok = hl_drawn("No effects");
                        for (j = 0; key && !ok && j < n; j++)   /* (a key row whose condition holds, drawn, acts on the keys
                                                         * instead: REC's erase during a take, not its step record) */
                            ok = j != i && (HL_COND[it[j]] & HL_KEYROW) && (HL_COND[it[j]] & 63u) && hl_drawn(hl_word(it[j]));
                        for (j = HL_START[k]; j < HL_START[k + 1u]; j++)
                            if (HL_LIST[j] == it[i]) {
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
            k = t;
            for (j = HL_START[k]; j < HL_START[k + 1u]; j++) {
                uint8_t e = HL_LIST[j];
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
            ct_key(ct_white(0), 1);                     /* (step 1 held: the grid stays, its bar has the step's values; ALGO
                                                         * puts a lock stop's rows in it) */
            later(600u);
            held_snap("modern-step-held");
            enc(0, 1);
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
            held_snap("modern-tracks-1");
            enc(1, 1);
            later(300u);
            held_snap("modern-tracks-2");
            held_down(BTN_SEQ, 40u);
            tap(BTN_REC);
            later(100u);
            held_snap("modern-clear-part");
            held_up(BTN_SEQ);
            later(NUDGE_MS + 100u);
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
    held_lock_suite();
    lock_redraw_suite();
    empty_roll_suite();
    cfg.layout = 0;
    ct_reset();
}
/* MODERN's STEPS, EDIT held in a take on the piano roll and in step record (the owner's PAD track, playing, REC on,
 * 2026-12-19: the grid went and the knob row stayed empty, its knobs still working): the grid stays, the knob row is
 * EDIT's four with their values, as with nothing recording; let go, the page's own four again */
static void edit_rec_suite(void)
{
    static const uint32_t ST[2] = {HS_LIVE, HS_STEP};
    static const char *const NM[2] = {"a live take on the piano roll (playing, REC on)", "step record"};
    char bar[300], m[300];
    uint32_t i, grid;
    int in, krow, back;
    cfg.layout = 1;
    for (i = 0; i < 2u; i++) {
        in = ct_enter(ST[i], 0) && help_state() == ST[i];
        fb_watch_reset();
        held_down(BTN_EDIT, HL_VIEW_MS + 100u);
        grid = fb_changed_in(0, SEQ_KROW_Y + SEQ_KROW_H, 240u, GRID_TICK_Y);
        hl_bar_text(bar, sizeof bar);
        krow = hv_krow() == HL_EDIT && !strncmp(bar, "SHIFT|ROW|SWING|SIZE/< >|< >|", 29u) && on_screen("TOOLS");
        held_snap(i ? "edit-steprec" : "edit-take");
        held_up(BTN_EDIT);
        later(NUDGE_MS + 100u);
        back = hv_krow() != HL_EDIT && help_state() == ST[i];
        printf("      (%s, EDIT held: %u grid px changed; the knob row: %s)\n", NM[i], (unsigned)grid, bar);
        snprintf(m, sizeof m, "MODERN STEPS, %s: EDIT held, the grid stays and the knob row shows SHIFT, ROW, SWING, SIZE "
                 "with values; let go, EDIT's four go, still recording", NM[i]);
        check(m, in && krow && grid < GRID_CW * GRID_TICK_Y && back);
        if (sr_on)
            tap(BTN_REC);
        if (eng_transport_running())
            tap(BTN_PLAY);
        later(300u);
        if (seq_rec)
            tap(BTN_REC);
        later(NUDGE_MS + 100u);
    }
    page_show(0);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
}
