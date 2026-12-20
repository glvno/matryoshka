/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's sequencer pages as the owner confirmed them on 2026-12-18 (build/design/triage/select-track/grill.md,
 * D-1997..D-2003): PRESET the level above the grid (STEPS the track, armed; SONG the song shown), SELECT the rows, ALGO the
 * cursor a step a click, always on screen, step record at it; the header's left names SELECT's row, the band under the
 * grid the track with a dash per track; OCT the octave alone. Each click redraws only what changed, and the screen it
 * leaves is the screen drawn whole. Included by panel_test.c after song_test.h (song_whole_diff, song_cell) */

/* the band's dash row (its bottom pixel row): how many dashes, which one sand (lit, -1 none) */
static uint32_t band_dashes(int *lit)
{
    uint32_t x, n = 0;
    uint16_t c, prev = C_BG;
    *lit = -1;
    for (x = 0; x < 240u; prev = c, x++)
        if ((c = px(x, 239u)) != C_BG && c != prev) {
            if (c == P_SAND)
                *lit = (int)n;
            n++;
        }
    return n;
}
/* a cursor column cell's colour in column i, row r (an empty cell: C_CUR in the cursor's column) */
static uint16_t sc_cell(uint32_t r, uint32_t i) { return px(seq_grid_x(i) + 5u, GRID_Y + GRID_RH * r + 1u); }
/* the cursor's tick under column i is drawn (sky) */
static int sc_tick(uint32_t i) { return px(seq_grid_x(i) + 2u, GRID_CUR_Y) == P_SKY; }
/* the empty row of the grid shown (-1 none): where the cursor's column shows as C_CUR */
static int sc_empty_row(void)
{
    uint32_t r, i, hit;
    for (r = 0; r < ENG_DRUM_ROWS; r++) {
        for (i = 0, hit = 0; i < 16u; i++)
            hit |= sc_cell(r, i) == C_FG || sc_cell(r, i) == C_ACC;
        if (!hit)
            return (int)r;
    }
    return -1;
}

static void seq_cursor_suite(void)
{
    char m[220], nm[40];
    head_t h;
    int ok, lit, mod, r, c;
    uint32_t n, k0, lo, row0, px0;
    cfg.layout = 1;
    if (ct_load("<7PH")) {                              /* (two tracks: DRUMS a drum grid, PATTERN a piano roll) */
        check("MODERN's sequencer cursor: <7PH loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    mod = seq_module();
    seq_name(seq_trk, nm);
    head_layout(&h);
    n = band_dashes(&lit);
    held_snap("sc-drum");
    snprintf(m, sizeof m, "MODERN STEPS, a drum grid (D-1999): the header's left names the selected row (%s, a gold dash per "
             "row); the band under the grid the track (%s, its arm circle) with a dash per track, the one in view lit (%u, %d)",
             h.a, band_text(), (unsigned)n, lit);
    seq_row_name(0, seq_row, nm + 20);
    check(m, mod >= 0 && seq_map() >= 0 && !strcmp(h.a, nm + 20) && h.nd == seq_rl_n && on_screen(nm)
          && strstr(band_text(), "ARMED") && n == 2u && lit == 0);
    r = sc_empty_row();
    check("  the cursor on its step (step 1 on a new track), always drawn: its column's empty cells sky, its tick under it",
          sr_k == 0u && r >= 0 && sc_cell((uint32_t)r, 0) == C_CUR && sc_cell((uint32_t)r, 1) != C_CUR && sc_tick(0) && !sc_tick(1));

    /* ALGO: the cursor a step a click; only its two columns and their ticks redrawn */
    ui_full = 1;                                        /* (the fixture's step put in without a draw) */
    later(100u);
    fb_watch_reset();
    lcd_px = 0;
    enc(1, 1);
    later(100u);
    px0 = lcd_px;
    ok = fb_sends_in(0, 0, 240u, GRID_Y - 3u) == 0u && fb_sends_in(0, BAND_Y, 240u, 240u) == 0u
         && fb_sends_in(0, 0, seq_grid_x(0), 240u) == 0u && fb_sends_in(seq_grid_x(2), 0, 240u, 240u) == 0u;
    ok &= song_whole_diff() == 0u;
    snprintf(m, sizeof m, "  ALGO one click: the cursor on step 2, only the two columns and their ticks sent (%u px), nothing "
             "of the header, the knob row or the band", (unsigned)px0);
    check(m, ok && sr_k == 1u && sc_cell((uint32_t)r, 1) == C_CUR && sc_cell((uint32_t)r, 0) != C_CUR && sc_tick(1) && px0 <= 4000u);
    held_snap("sc-drum-cursor");
    enc(1, -1);
    later(100u);

    /* SELECT: the row, its name in the header's first section alone */
    row0 = seq_row;
    head_layout(&h);
    {
        uint32_t xs = ((uint32_t)h.xd + LK_AD * 16u + 40u + 15u) >> 4;
        fb_watch_reset();
        enc(0, 1);
        later(100u);
        head_layout(&h);
        seq_row_name(0, seq_row, nm + 20);
        check("  SELECT one click: the next row, named in the header's left (its dash lit), the header's other sections, the "
              "cursor's tick and the band not sent", seq_row == row0 + 1u && !strcmp(h.a, nm + 20) && h.cd == seq_rl_first() + seq_row
              && fb_sends_in(xs, 0, 240u, LK_HH) == 0u && fb_sends_in(0, GRID_TICK_Y, 240u, 240u) == 0u && song_whole_diff() == 0u);
        enc(0, -1);
        later(100u);
    }

    /* ALGO's page turn at 16, the header's middle with it; step record at the cursor */
    eng_set_param((uint32_t)mod, STEPS_P_LEN, 32 << 16);
    ui_full = 1;
    later(100u);
    for (c = 0; c < 15; c++)
        enc(1, 1);
    later(100u);
    head_layout(&h);
    ok = sr_k == 15u && seq_pg == 0u && sc_tick(15);
    enc(1, 1);
    later(100u);
    head_layout(&h);
    held_snap("sc-drum-17-32");
    snprintf(m, sizeof m, "  ALGO to step 16, then one more: 17-32 shows (%s), the cursor on its first column", h.b);
    check(m, ok && sr_k == 16u && seq_pg == 1u && strstr(h.b, ": 17-32") && sc_tick(0) && song_whole_diff() == 0u);
    for (c = 0; c < 4; c++)
        enc(1, 1);
    later(100u);
    tap(BTN_REC);
    later(100u);
    head_layout(&h);
    check("  REC (stopped): step record starts at the cursor (step 21, STEP 21/32), the page staying (D-1998)",
          sr_on && sr_k == 20u && seq_pg == 1u && !strcmp(h.b, "STEP 21/32"));
    enc(1, 2);
    later(100u);
    tap(BTN_REC);
    later(100u);
    check("  ALGO in step record moves the same cursor; REC ends it and the cursor stays (step 23)", !sr_on && sr_k == 22u
          && seq_pg == 1u && sc_tick(6));
    for (c = 0; c < 10; c++)
        enc(1, 1);
    later(100u);
    check("  ALGO past the last step: the first again, 1-16 shown", sr_k == 0u && seq_pg == 0u && sc_tick(0));
    eng_set_param((uint32_t)mod, STEPS_P_LEN, 16 << 16);
    ui_full = 1;
    later(100u);

    /* OCT: the keys' octave alone, the rows and the view as they were (D-2000) */
    row0 = seq_row;
    lo = seq_view;
    tap(BTN_OCT_UP);
    later(100u);
    check("  OCT+ on the drum grid: the octave, the rows and their bank as they were; +1 after the track in the band",
          octave == 1 && seq_row == row0 && seq_view == lo && strstr(band_text(), "+1"));
    tap(BTN_OCT_DOWN);
    later(100u);

    /* PRESET: the next track, armed; its first step the cursor; back */
    sr_k = 5;
    ui_full = 1;
    later(100u);
    enc(6, 1);
    later(NUDGE_MS + 100u);
    head_layout(&h);
    n = band_dashes(&lit);
    seq_name(seq_trk, nm);
    held_snap("sc-roll");
    snprintf(m, sizeof m, "  PRESET one click: the next track (%s), armed (its arm circle in the band), its second dash lit; the "
             "roll, its selected pitch named at the header's left (%s); the cursor on its first step", band_text(), h.a);
    seq_note_name(nm + 20, seq_grid_note(-1, seq_row))[0] = 0;
    check(m, seq_trk == 1u && seq_map() < 0 && seq_mod_armed(seq_module()) && !seq_mod_armed(mod) && on_screen(nm)
          && strstr(band_text(), "ARMED") && n == 2u && lit == 1 && !strcmp(h.a, nm + 20) && h.nd == 8u && sr_k == 0u
          && sc_tick(0) && !msg_until);

    /* the roll: SELECT a pitch a click, the highlight through the eight rows, the view a pitch at its edge; OCT leaves it */
    lo = seq_roll_lo;
    for (c = 0; c < 8 && seq_roll_lo == lo; c++)
        enc(0, 1);
    later(100u);
    check("  the roll: SELECT a pitch a click, the view scrolling a pitch only at its edge, a row kept beyond the highlight",
          seq_roll_lo == lo - 1u && seq_row == 6u && c >= 1);
    lo = seq_roll_lo;
    row0 = seq_row;
    tap(BTN_OCT_UP);
    later(100u);
    check("  OCT+ on the roll: the keys' octave alone, the roll's view and pitch as they were", octave == 1 && seq_roll_lo == lo
          && seq_row == row0);
    tap(BTN_OCT_DOWN);
    later(100u);
    enc(1, 3);
    later(100u);
    check("  the roll: ALGO the cursor too (step 4)", sr_k == 3u && sc_tick(3));
    enc(6, 1);
    later(NUDGE_MS + 100u);
    check("  PRESET on the last track: round to the first (the drum grid), armed", seq_trk == 0u && seq_map() >= 0
          && seq_mod_armed(mod));

    /* one track: PATTERNS: HOLD PLAY */
    if (!ct_load("808 KIT")) {
        ct_seq(0, 0, 0);
        later(NUDGE_MS + 100u);
        enc(6, 1);
        later(100u);
        n = band_dashes(&lit);
        held_snap("sc-one-track");
        check("  a patch of one Steps track: PRESET says PATTERNS: HOLD PLAY, the track stays; one dash in the band, lit "
              "(D-1997, D-2004)", seq_trk == 0u && msg_until && !strcmp(msg_text, "PATTERNS: HOLD PLAY") && n == 1u && lit == 0);
        later(NUDGE_MS + 100u);
    }

    /* SONG: the cursor a place a click (song_test.h has its pages), PRESET the song shown, OCT the octave */
    if (!ct_enter(HS_SONG, 0)) {
        check("  SONG opens", 0);
    } else {
        k0 = song_cx;
        lo = song_row;
        enc(1, 2);
        later(100u);
        ok = song_cx == k0 + 2u && song_cell(7, song_cx) == C_CUR && sc_tick(song_cx);
        tap(BTN_OCT_UP);
        later(100u);
        ok &= song_row == lo && octave == 1;
        tap(BTN_OCT_DOWN);
        later(100u);
        enc(6, 1);
        later(100u);
        head_layout(&h);
        held_snap("sc-song");
        snprintf(m, sizeof m, "  SONG: ALGO the cursor two places, its column sky; OCT the octave alone; PRESET song 2 shown "
                 "(%s > %s), its cursor on the first place, not turned on", h.a, h.b);
        check(m, ok && song_sel == 1u && song_cx == 0u && eng_song() != 2 && !strncmp(h.b, "SONG 2", 6) && song_whole_diff() == 0u);
        enc(6, -1);
        later(100u);
    }
    cfg.layout = 0;
    ct_reset();
}
/* MODERN: a step in hand on a lock stop with a poly group's setting (Basic Poly's VOICES: a row, not a module's
 * parameter) shows its other rows and no cell for it. The held bar read that row as a parameter of the Part, past its
 * definition: the FM-1 crashed (red CRASH screen, then one core), the host faulted (GAUZE, 2026-12-19) */
static void hand_poly_suite(void)
{
    const ppage_t *pg = 0;
    char m[160], lab[16];
    uint32_t i, k;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN step in hand on VOICES: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white(CT_STEP), 1);
    ct_key(ct_white(CT_STEP), 0);
    held_up(BTN_SEL);
    later(HL_VIEW_MS + 100u);
    for (i = 0; i < 12u && !((pg = seq_lock_page()) && (pg->par[0] & POLY_ROW)); i++) {   /* (SELECT the devices on, ALGO
                                                         * their pages) */
        uint8_t was = seq_lpg;
        enc(1, 1);
        if (seq_lpg == was)
            enc(0, 1);
        later(100u);
    }
    later(NUDGE_MS + 100u);
    for (k = 1; pg && k < pg->nrows && (pg->par[k] & POLY_ROW); k++)
        ;
    lab[0] = 0;
    if (pg && k < pg->nrows)
        caps(lab, pg->lab[k], pg->llen[k], 12u);
    snprintf(m, sizeof m, "MODERN: a step in hand on BASIC POLY's lock stop with VOICES: no cell for it, the stop's other rows "
             "shown (%s)", lab);
    check(m, hand_on() && pg && (pg->par[0] & POLY_ROW) && hv_krow() == HL_STEP && !on_screen("VOICES") && lab[0]
          && on_screen(lab));
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}

/* SEL held on STEPS as a verb over the white keys (the owner, 2026-12-19): white key n stands for step n of the 16 shown,
 * so on the piano roll and in step record the white keys show the steps, dim with notes, bright the step in hand or the
 * cursor's; in step record SEL + white key n moves the cursor there. A step in hand on the roll: SELECT moves the device
 * section alone, a device's first page shown only when the device changed (one device: nothing moves) */
static uint32_t rs_white_bits(uint32_t steps)          /* (bit w of steps: step w's white key; as key bits) */
{
    uint32_t w, m = 0;
    for (w = 0; w < 16u; w++)
        if (steps >> w & 1u)
            m |= 1u << ct_white((int)w);
    return m;
}
static int rs_whites(uint32_t lit, uint32_t dim)       /* the white keys lit and dim exactly as given (steps as bits) */
{
    uint32_t all = rs_white_bits(0xFFFFu);
    return (host_led_mask(fm1_led, 14) & all) == rs_white_bits(lit) && (host_led_mask(fm1_led_dim, 14) & all) == rs_white_bits(dim)
           && !(host_led_mask(fm1_led_mid, 14) & all);
}
static uint32_t rs_notes_sig(void)
{
    const uint32_t *ws;
    int i, n = eng_steps_notes((uint32_t)seq_module(), &ws);
    uint32_t h = 2166136261u;
    for (i = 0; i < n; i++)
        h = (h ^ ws[i]) * 16777619u;
    return h ^ (uint32_t)n;
}
static void rs_hand(uint32_t step)                     /* SEL + white key: the step in hand, SEL let go */
{
    held_down(BTN_SEL, 50u);
    ct_key(ct_white((int)step), 1);
    ct_key(ct_white((int)step), 0);
    held_up(BTN_SEL);
    later(HL_VIEW_MS + 100u);
}
static void roll_sel_suite(void)
{
    head_t h;
    int mod;
    uint32_t sig, a, b, c;
    cfg.layout = 1;
    if (ct_load("<7PH")) {
        check("MODERN roll SEL: <7PH loads", 0);
        return;
    }
    ct_seq(1, 0, 1);                                    /* (the roll, PATTERN, emptied: notes on steps 3 and 6) */
    mod = seq_module();
    seq_roll_aim(mod);
    eng_steps_toggle((uint32_t)mod, (uint32_t)CT_STEP, seq_grid_note(-1, seq_row), STEP_VEL);
    eng_steps_toggle((uint32_t)mod, 5u, seq_grid_note(-1, seq_row), STEP_VEL);
    seq_sync(mod);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEL, 50u);
    check("MODERN roll, stopped: SEL held lights the white keys of the steps with notes dim (steps 3, 6), none bright",
          seq_map() < 0 && rs_whites(0, 1u << CT_STEP | 1u << 5));
    ct_key(ct_white(5), 1);
    ct_key(ct_white(5), 0);
    check("  SEL still held, step 6 taken in hand: its key bright, step 3's dim", hand_on() && rs_whites(1u << 5, 1u << CT_STEP));
    held_up(BTN_SEL);
    check("  SEL let go: the keys play pitches again (step 6's key not lit as a step)", page == PAGE_SEQ && !rs_whites(1u << 5, 1u << CT_STEP));
    later(HL_VIEW_MS + 100u);
    memset(&h, 0, sizeof h);
    seq_head(&h);
    check("MODERN roll, a step in hand: the step's own four first (STEP NOTE in the header, two device dashes: STEP, Silver "
          "Box)", seq_lpg == 0u && !strcmp(h.a, "STEP") && h.nd == 2u && h.cd == 0u);
    enc(0, 1);
    enc(1, 1);
    later(100u);
    a = seq_lpg;
    enc(0, 1);
    later(100u);
    b = seq_lpg;
    enc(0, -1);
    later(100u);
    c = seq_lpg;
    enc(0, 1);
    later(100u);
    memset(&h, 0, sizeof h);
    seq_head(&h);
    check("MODERN roll, a step in hand on a one-device track (Silver Box, 2 pages): SELECT, ALGO its second page; SELECT right "
          "keeps it there, left goes back to STEP, right again the device's first page; the header two dashes, the device's lit",
          a == 2u && b == 2u && c == 0u && seq_lpg == 1u && h.nd == 2u && h.cd == 1u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    enc(1, -(int32_t)sr_k);                             /* (the cursor went with the selected step: back to step 1) */
    later(100u);
    tap(BTN_REC);                                       /* (step record at the cursor, step 1) */
    sig = rs_notes_sig();
    held_down(BTN_SEL, 50u);
    check("MODERN roll, step record: SEL held lights the cursor's step bright (1), the steps with notes dim (3, 6)",
          sr_on && sr_k == 0u && rs_whites(1u, 1u << CT_STEP | 1u << 5));
    ct_key(ct_white(5), 1);
    ct_key(ct_white(5), 0);
    check("  SEL + white key 6: the cursor on step 6, nothing written, its key bright, step 3's dim",
          sr_on && sr_k == 5u && rs_notes_sig() == sig && rs_whites(1u << 5, 1u << CT_STEP));
    held_up(BTN_SEL);
    check("  SEL let go: still step record on STEPS, the cursor on step 6", sr_on && sr_k == 5u && page == PAGE_SEQ);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    if (ct_load("BASIC POLY")) {
        check("MODERN roll SEL: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    rs_hand(CT_STEP);
    enc(0, 1);                                          /* (from STEP to the first device) */
    enc(1, 1);
    later(100u);
    a = seq_lpg;
    enc(0, -1);
    later(100u);
    b = seq_lpg;
    enc(0, 1);
    later(100u);
    c = seq_lpg;
    memset(&h, 0, sizeof h);
    seq_head(&h);
    check("MODERN roll, a step in hand, two devices (Arpeggiator, basic poly): SELECT left from the first device's second "
          "page goes to STEP; right, the first device's first page, the header three dashes (STEP and two devices)",
          a == 2u && b == 0u && c == 1u && h.nd == 3u && h.cd == 1u && h.cg == 0u);
    enc(0, 1);
    enc(1, 1);
    later(100u);
    a = seq_lpg;
    enc(0, 1);
    later(100u);
    check("  ALGO its second page; SELECT right on the last device keeps it", a == 4u && seq_lpg == 4u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    if (ct_load("808 KIT")) {
        check("MODERN roll SEL: 808 KIT loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    tap(BTN_REC);
    sig = rs_notes_sig();
    held_down(BTN_SEL, 50u);
    ct_key(ct_white(5), 1);
    ct_key(ct_white(5), 0);
    check("MODERN drum grid, step record: SEL + white key 6 moves the cursor to step 6, nothing written, its key bright",
          sr_on && sr_k == 5u && rs_notes_sig() == sig && (host_led_mask(fm1_led, 14) >> ct_white(5) & 1u));
    held_up(BTN_SEL);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}

/* MODERN's SIZE (EDIT held + K4 on STEPS, D-838, D-841): the track in view's pattern alone doubled (right) or halved
 * (left), the other tracks keeping their lengths (the owner, 2026-12-19: shorter and longer loops on different tracks are
 * normal); refused only by that track, the bar naming it (PATTERN: 64 STEPS MAX) */
static char size_bar[80];                              /* (the bar with EDIT still held) */
static uint32_t size_trk;                              /* (the track in view then) */
static void size_turn(uint32_t t, int32_t d)
{
    if (page != PAGE_SEQ)
        ct_seq(0, 0, 0);
    if (t != seq_trk) {                                 /* (PRESET picks the track in view, D-1997) */
        enc(6, (int32_t)t - (int32_t)seq_trk);
        later(100u);
    }
    size_trk = seq_trk;
    held_down(BTN_EDIT, HL_VIEW_MS + 100u);
    enc(5, d);
    later(100u);
    snprintf(size_bar, sizeof size_bar, "%s", msg_text);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
}
static void size_view_suite(void)
{
    char want[40], nm[16];
    uint32_t told;
    int m0, m1;
    cfg.layout = 1;
    if (ct_load("<7PH")) {                              /* (two tracks: DRUMS, PATTERN) */
        check("MODERN's SIZE: <7PH loads", 0);
        return;
    }
    m0 = eng_steps_module(0);
    m1 = eng_steps_module(1);
    eng_set_param((uint32_t)m0, STEPS_P_LEN, 32 << 16);
    eng_set_param((uint32_t)m1, STEPS_P_LEN, 64 << 16);
    told = host_op_told;
    size_turn(0, 1);
    check("MODERN SIZE x2 on the 32-step track beside a 64-step one: it alone doubles to 64, the other stays 64; the editor "
          "told (PATTERN_OP double, the module, hash 1)", eng_steps_len((uint32_t)m0) == 64 && eng_steps_len((uint32_t)m1) == 64
          && host_op_told == told + 1u && host_op_last[0] == 4u && host_op_last[2] == (uint32_t)m0 && host_op_last[3] == 1u);
    told = host_op_told;
    size_turn(1, 1);
    seq_name(1, nm);
    snprintf(want, sizeof want, "%s: 64 STEPS MAX", nm);
    check("  x2 on the 64-step track: refused, the bar naming it (PATTERN: 64 STEPS MAX), nothing changes, the editor not told",
          size_trk == 1u && strstr(size_bar, want) != 0 && eng_steps_len((uint32_t)m0) == 64 && eng_steps_len((uint32_t)m1) == 64 && host_op_told == told);
    eng_set_param((uint32_t)m1, STEPS_P_LEN, 16 << 16);
    size_turn(0, -1);
    check("  /2 on the 64-step track beside a 16-step one: it alone halves to 32, the other stays 16",
          eng_steps_len((uint32_t)m0) == 32 && eng_steps_len((uint32_t)m1) == 16);
    eng_set_param((uint32_t)m0, STEPS_P_LEN, 1 << 16);
    told = host_op_told;
    size_turn(0, -1);
    seq_name(0, nm);
    snprintf(want, sizeof want, "%s: 1 STEP MIN", nm);
    check("  /2 on a 1-step track: refused, the bar naming it (DRUMS: 1 STEP MIN), nothing changes",
          strstr(size_bar, want) != 0 && eng_steps_len((uint32_t)m0) == 1 && eng_steps_len((uint32_t)m1) == 16 && host_op_told == told);
    size_turn(1, -1);
    check("  /2 on the 16-step track beside the 1-step one: it halves to 8, the 1-step track as it was",
          eng_steps_len((uint32_t)m1) == 8 && eng_steps_len((uint32_t)m0) == 1);
    cfg.layout = 0;
}
