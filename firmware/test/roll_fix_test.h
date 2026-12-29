/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's piano roll and step record, the gaps of build/design/triage/roll-guide/audit.md (2026-12-19) that existing
 * rulings decide. Included by panel_test.c after seq_cursor_test.h (rs_hand, rs_notes_sig) */

/* the notes on step k of the track in view (velocity non-zero: not a condition's or timing's word) */
static uint32_t rf_count(uint32_t k)
{
    const uint32_t *ws;
    int i, n = eng_steps_notes((uint32_t)seq_module(), &ws);
    uint32_t c = 0;
    for (i = 0; i < n; i++)
        c += (ws[i] & 63u) == k && (ws[i] >> 19 & 127u);
    return c;
}
static uint32_t rf_ratchet(uint32_t k, uint32_t note)
{
    uint32_t x = eng_steps_time((uint32_t)seq_module(), k, note);
    return x ? ENG_TIME_RATCHET(x) : 1u;
}
/* the track in view emptied, a two-note chord (p, p + 4) at velocity 100 on step k */
static void rf_chord(uint32_t k, uint32_t p)
{
    int mod = seq_module();
    static const uint32_t none[1];
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    eng_steps_toggle((uint32_t)mod, k, p, STEP_VEL);
    eng_steps_toggle((uint32_t)mod, k, p + 4u, STEP_VEL);
    seq_sync(mod);
    later(100u);
}

/* Gap 3: FX on the piano roll (a selected step, step record) ratchets the step's notes and never adds a note */
static void roll_ratchet_suite(void)
{
    int mod;
    uint32_t p, k = (uint32_t)CT_STEP, n0;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll ratchet: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = seq_module();
    seq_roll_aim(mod);
    p = seq_grid_note(-1, seq_row);
    rf_chord(k, p);
    rs_hand(k);
    seq_row = (uint8_t)(seq_row > 2u ? seq_row - 2u : seq_row + 2u);   /* (the selected pitch on none of the step's notes) */
    later(100u);
    n0 = rf_count(k);
    tap(BTN_ACC);
    later(100u);
    check("MODERN roll, a step selected, the selected pitch not on it: FX ratchets both of its notes (2) and adds no note",
          rf_count(k) == n0 && rf_ratchet(k, p) == 2u && rf_ratchet(k, p + 4u) == 2u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    rs_hand(k + 1u);
    tap(BTN_ACC);
    later(100u);
    check("  an empty step selected: FX adds nothing", rf_count(k + 1u) == 0u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    tap(BTN_REC);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SEL);
    seq_row = (uint8_t)(seq_row > 2u ? seq_row - 2u : seq_row + 2u);
    later(100u);
    tap(BTN_ACC);
    later(100u);
    check("MODERN roll, step record on the chord's step, the selected pitch elsewhere: FX ratchets both notes (3), no stray "
          "note", sr_on && sr_k == k && rf_count(k) == 2u && rf_ratchet(k, p) == 3u && rf_ratchet(k, p + 4u) == 3u);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}

/* Gap 1 (D-1935 reversed, the owner 2026-12-20): a selected step on the roll opens on its own four (STEP), K2 and K3 on
 * every note on the step, then SELECT to the devices' lock pages */
static void roll_step_suite(void)
{
    head_t h;
    int mod;
    uint32_t p, k = (uint32_t)CT_STEP;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll step: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = seq_module();
    seq_roll_aim(mod);
    p = seq_grid_note(-1, seq_row);
    rf_chord(k, p);
    rs_hand(k);
    memset(&h, 0, sizeof h);
    seq_head(&h);
    check("MODERN roll: the selected step and all notes appear before the first turn",
          hand_on() && seq_lpg == 0u && !strcmp(h.a, "STEP 03") && !strcmp(h.b, "ALL NOTES") && h.cd == 0u && h.nd >= 2u);
    enc(3, -1);
    later(100u);
    enc(4, 1);
    later(100u);
    check("  K2 the velocity and K3 the length of every note on the step (99, 2 steps), none added",
          rf_count(k) == 2u && (eng_steps_note((uint32_t)mod, k, p) >> 19 & 127u) == STEP_VEL - 1u
          && (eng_steps_note((uint32_t)mod, k, p + 4u) >> 19 & 127u) == STEP_VEL - 1u
          && (eng_steps_note((uint32_t)mod, k, p) >> 6 & 63u) == 1u && (eng_steps_note((uint32_t)mod, k, p + 4u) >> 6 & 63u) == 1u);
    enc(0, 1);
    later(100u);
    check("  SELECT: the first device's first lock page", seq_lpg == 1u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}

/* a roll note with micro timing shows a mark on the grid (the owner 2026-12-20, D-2022) */
static void roll_mark_suite(void)
{
    int mod;
    uint32_t k = (uint32_t)CT_STEP, p, r, x, y, code;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll mark: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    mod = seq_module();
    seq_roll_aim(mod);
    p = seq_grid_note(-1, seq_row);
    r = seq_row;
    (void)eng_steps_time_set((uint32_t)mod, k, p, 1u, 3);
    seq_sync(mod);
    ui_full = 1;
    later(200u);
    code = seq_grid_cell[r][k];
    x = seq_grid_x(k) + GRID_CW - 2u;
    y = GRID_Y + GRID_RH * r + GRID_CH - 1u;
    check("MODERN roll: a note 3/24 late shows a lilac edge down the cell's right side, top to foot",
          (code >> GRID_TIME_SHIFT) % 3u == 2u && px(x, y) == P_LILAC && px(x, GRID_Y + GRID_RH * r) == P_LILAC
          && px(x, GRID_Y + GRID_RH * r + GRID_CH / 2u) == P_LILAC);
    cfg.layout = 0;
    ct_reset();
}

/* HOME ending step record says so (the owner 2026-12-20, D-2023) */
static void roll_home_suite(void)
{
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN home: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    tap(BTN_REC);
    later(100u);
    tap(BTN_HOME);
    later(100u);
    check("MODERN step record: HOME ends it, STEP RECORD OFF on screen, STEPS stays", !sr_on && page == PAGE_SEQ && on_screen("STEP RECORD OFF"));
    later(NUDGE_MS + 1500u);
    cfg.layout = 0;
    ct_reset();
}

/* selecting a step moves the cursor there: one current step (the owner 2026-12-20, D-2024) */
static void roll_cur_suite(void)
{
    int g;
    cfg.layout = 1;
    for (g = 0; g < 2; g++) {
        if (ct_load(g ? "808 KIT" : "BASIC POLY")) {
            check("MODERN cursor: the patch loads", 0);
            return;
        }
        ct_seq(0, 0, 0);
        rs_hand(5u);
        check(g ? "MODERN drum grid: SEL + white key 6 selects step 6 and puts the cursor there"
                : "MODERN roll: SEL + white key 6 selects step 6 and puts the cursor there", hand_on() && seq_held == 5 && sr_k == 5u);
        tap(BTN_HOME);
        later(NUDGE_MS + 100u);
        check("  HOME lets it go, the cursor stays on step 6", !hand_on() && sr_k == 5u);
    }
    cfg.layout = 0;
    ct_reset();
}

static void roll_sel_black_suite(void)
{
    uint32_t b = ct_black(2);
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll SEL: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    octave = 2;                                         /* (the keys two octaves up: a pitch far off the roll's view) */
    for (int rec = 0; rec < 2; rec++) {
        if (rec)
            tap(BTN_REC);
        uint32_t cursor = sr_k, pitch = seq_grid_note(-1, seq_row), lo = seq_roll_lo, sig = rs_notes_sig();
        held_down(BTN_SEL, 50u);
        ct_key(b, 1);
        int quiet = !key_sounding;
        ct_key(b, 0);
        held_up(BTN_SEL);
        later(100u);
        check(rec ? "MODERN step record: SEL + black leaves cursor, pitch, notes and view alone"
                  : "MODERN roll: SEL + black leaves cursor, pitch, notes and view alone",
              quiet && seq_grid_note(-1, seq_row) == pitch && seq_roll_lo == lo && sr_k == cursor
              && !!sr_on == rec && rs_notes_sig() == sig && page == PAGE_SEQ);
    }
    octave = 0;
    cfg.layout = 0;
    ct_reset();
}

/* OCT- held + K1 on any selected step, both grids: its micro timing, K1's cell MICRO (the owner 2026-12-20, D-2021) */
static void roll_micro_suite(void)
{
    int mod, oct0, g;
    uint32_t k = (uint32_t)CT_STEP, p, x;
    char bar[256];
    cfg.layout = 1;
    for (g = 0; g < 2; g++) {
        if (ct_load(g ? "808 KIT" : "BASIC POLY")) {
            check("MODERN micro: the patch loads", 0);
            return;
        }
        ct_seq(0, 0, 0);
        mod = seq_module();
        if (seq_map() < 0)
            seq_roll_aim(mod);
        p = seq_grid_note(seq_map(), seq_row);
        oct0 = octave;
        int length = seq_len(mod);
        ct_down(BTN_OCT_DOWN);
        enc(2, -1);
        ct_up(BTN_OCT_DOWN);
        check(g ? "MODERN drum grid: unselected OCT- + K1 never shortens the pattern"
                : "MODERN roll: unselected OCT- + K1 never shortens the pattern",
              seq_len(mod) == length && octave == oct0);
        rs_hand(k);
        ct_down(BTN_OCT_DOWN);
        enc(2, 3);
        later(100u);
        hl_bar_text(bar, sizeof bar);
        ct_up(BTN_OCT_DOWN);
        later(100u);
        x = eng_steps_time((uint32_t)mod, k, p);
        check(g ? "MODERN drum grid, a step selected: OCT- held + K1 three clicks, the note 3/24 late, K1's cell MICRO +3/24, "
                  "the octave kept" : "MODERN roll, a step selected: OCT- held + K1 three clicks, the note 3/24 late, K1's cell "
                  "MICRO +3/24, the octave kept",
              hand_on() && x && ENG_TIME_MICRO(x) == 3 && strstr(bar, "MICRO") && strstr(bar, "+3/24") && octave == oct0);
        tap(BTN_HOME);
        later(NUDGE_MS + 100u);
    }
    /* a drum step held (its white key down, not selected with SEL): OCT- held + K1 its micro timing too (D-2021: "a
     * selected or held step"; bind_knobs' held_knobs row, step_on: seq_held >= 0, fine = OCT- held: seq_timing) */
    if (!ct_load("808 KIT")) {
        ct_seq(0, 0, 0);
        mod = seq_module();
        p = seq_grid_note(seq_map(), seq_row);
        ct_key(ct_white((int)k), 1);
        later(HL_VIEW_MS + 100u);
        oct0 = octave;
        ct_down(BTN_OCT_DOWN);
        enc(2, 2);
        later(100u);
        hl_bar_text(bar, sizeof bar);
        ct_up(BTN_OCT_DOWN);
        later(100u);
        x = eng_steps_time((uint32_t)mod, k, p);
        ct_key(ct_white((int)k), 0);
        later(100u);
        check("MODERN drum grid, a step held (its key down): OCT- held + K1 two clicks, the note 2/24 late, K1's cell MICRO +2/24, "
              "the octave kept, the note still there when the key is let go",
              x && ENG_TIME_MICRO(x) == 2 && strstr(bar, "MICRO") && strstr(bar, "+2/24") && octave == oct0
              && eng_steps_note((uint32_t)mod, k, p));
    }
    cfg.layout = 0;
    ct_reset();
}
/* OCT tapped never edits a pattern: with a step selected or held, on both grids, it changes the octave and leaves the
 * step's micro timing, which is OCT- held + K1's alone (the owner 2026-12-20, D-2044) */
static void oct_tap_suite(void)
{
    int mod, oct0, g, h;
    uint32_t k = (uint32_t)CT_STEP, p, sig, x0, x;
    char m[200];
    cfg.layout = 1;
    for (g = 0; g < 2; g++)
        for (h = 0; h < 2; h++) {
            if (ct_load(g ? "808 KIT" : "BASIC POLY")) {
                check("MODERN OCT tap: the patch loads", 0);
                return;
            }
            ct_seq(0, 0, 0);
            mod = seq_module();
            if (seq_map() < 0)
                seq_roll_aim(mod);
            p = seq_grid_note(seq_map(), seq_row);
            x0 = eng_steps_time((uint32_t)mod, k, p);
            if (h)
                ct_key(ct_white((int)k), 1);            /* (a step held: its white key down) */
            else
                rs_hand(k);
            later(100u);
            sig = rs_notes_sig();
            oct0 = octave;
            tap(BTN_OCT_UP);
            later(100u);
            x = eng_steps_time((uint32_t)mod, k, p);
            snprintf(m, sizeof m, "MODERN %s, a step %s: OCT+ tapped, the octave up, the pattern and the step's micro timing "
                     "as they were", g ? "drum grid" : "roll", h ? "held" : "selected");
            check(m, octave == oct0 + 1 && rs_notes_sig() == sig && (x ? ENG_TIME_MICRO(x) : 0) == (x0 ? ENG_TIME_MICRO(x0) : 0));
            if (h)
                ct_key(ct_white((int)k), 0);
            else
                tap(BTN_HOME);
            later(NUDGE_MS + 100u);
            octave = 0;
        }
    cfg.layout = 0;
    ct_reset();
}
