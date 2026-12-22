/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's pattern tools and undo, from build/design/triage/roll-guide/audit.md (2026-12-19), gap 15: EDIT held + K1 SHIFT
 * or K2 ROW is one undo for the gesture, as a clear is (D-1948). Included by panel_test.c after seq_cursor_test.h
 * (rs_notes_sig) */

static void roll_history(uint32_t button)
{
    held_down(BTN_EDIT, 50u);
    tap(button);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
}
/* The note under the finger is shorter, quieter and off the highlighted row. Neither another note on
 * the source step nor one on the destination should change. */
static void roll_pitch_history(void)
{
    uint32_t mod, k = CT_STEP, p = 60u, q = 64u, key = q - 53u, before, after, x, other;
    if (ct_load("BASIC POLY")) {
        check("MODERN pitch undo: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = (uint32_t)seq_module();
    octave = 0;
    rf_chord(k, p);
    eng_steps_overdub(mod, eng_steps_note(mod, k, p) | 3u << 6);
    eng_steps_overdub(mod, k | q << 12 | 70u << 19);
    (void)eng_steps_time_set(mod, k, q, 2u, -3);
    eng_steps_toggle(mod, k + 1u, p, 84u);
    eng_steps_toggle(mod, k + 2u, q, 88u);
    seq_sync((int)mod);
    seq_roll_show((int32_t)p, 0);
    rs_hand(k);
    before = rs_notes_sig();
    ct_key(key, 1);
    ct_key(p - 53u, 1);
    enc(3, -1);
    tap(BTN_ACC);
    ct_key(p - 53u, 0);
    ct_key(key, 0);
    check("MODERN roll: two held pitches have no single edit target, and neither release toggles",
          hand_on() && seq_held == (int)k && rs_notes_sig() == before && seq_grid_note(-1, seq_row) == p);
    ct_key(key, 1);
    held_down(BTN_OCT_DOWN, 50u);
    enc(2, 2);
    held_up(BTN_OCT_DOWN);
    ct_key(key, 0);
    check("  a lit pitch and OCT- with K1 retime only that pitch without changing octave",
          ENG_TIME_MICRO(eng_steps_time(mod, k, q)) == -1 && !eng_steps_time(mod, k, p) && octave == 0);
    before = rs_notes_sig();
    ct_key(key, 1);
    enc(3, -1);
    enc(4, 1);
    enc(5, -1);
    tap(BTN_ACC);
    enc(2, 3);                                      /* the second cell in this row is occupied */
    ct_key(key, 0);
    later(100u);
    after = rs_notes_sig();
    x = eng_steps_note(mod, k + 1u, q);
    check("  one hold: K2, K3, K4 and FX edit only E4 from its own values; K1 stops before the next E4",
          hand_on() && sr_k == k + 1u && seq_held == (int)sr_k && seq_grid_note(-1, seq_row) == q
          && (x >> 19 & 127u) == 69u && (x >> 6 & 63u) == 1u && (x >> 26 & 31u) == 1u
          && rf_ratchet(k + 1u, q) == 3u && ENG_TIME_MICRO(eng_steps_time(mod, k + 1u, q)) == -1
          && !eng_steps_note(mod, k, q) && rf_ratchet(k, p) == 1u && (eng_steps_note(mod, k, p) >> 6 & 63u) == 3u
          && (eng_steps_note(mod, k, p) >> 19 & 127u) == STEP_VEL && (eng_steps_note(mod, k + 2u, q) >> 19 & 127u) == 88u);
    roll_history(BTN_OCT_DOWN);
    check("  one undo restores both steps and their timing", rs_notes_sig() == before);
    roll_history(BTN_OCT_UP);
    check("  one redo restores all five edits", rs_notes_sig() == after);
    rs_hand(k + 1u);
    held_down(BTN_OCT_DOWN, 50u);
    enc(2, 2);
    held_up(BTN_OCT_DOWN);
    check("  after release OCT- and K1 set both offsets together and preserve ratchets",
          ENG_TIME_MICRO(eng_steps_time(mod, k + 1u, q)) == 1 && ENG_TIME_MICRO(eng_steps_time(mod, k + 1u, p)) == 1
          && rf_ratchet(k + 1u, q) == 3u && rf_ratchet(k + 1u, p) == 1u);
    other = eng_steps_note(mod, k, p);
    before = rs_notes_sig();
    ct_key(key, 1);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SAVE);
    ct_key(key, 0);
    check("  hold E4, SAVE + white copies just E4 with timing and chance, leaves both C4s and keeps the source selected",
          hand_on() && seq_held == (int)k + 1 && sr_k == k + 1u && eng_steps_note(mod, k, p) == other
          && eng_steps_note(mod, k, q) == (x - 1u) && eng_steps_note(mod, k + 1u, q) == x
          && eng_steps_time(mod, k, q) == eng_steps_time(mod, k + 1u, q) - 1u && (eng_steps_note(mod, k + 1u, p) >> 19 & 127u) == 84u);
    roll_history(BTN_OCT_DOWN);
    check("  undo copy keeps the preceding micro edit", rs_notes_sig() == before);
    rs_hand(k + 1u);
    seq_roll_show((int32_t)q + 1, 0);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SAVE);
    check("  whole-step copy refuses an occupied column even if the highlighted row is free", rs_notes_sig() == before);
    ct_key(key, 1);
    ct_key(key, 0);
    after = rs_notes_sig();
    roll_history(BTN_OCT_DOWN);
    check("  undo a pitch toggle restores the original note and its timing", after != before && rs_notes_sig() == before);
}
static void roll_chord_history(void)
{
    uint32_t k = CT_STEP, dest = 7u, mod, target, notes, locks;
    int32_t v;
    head_t h = {0};
    if (ct_load("BASIC POLY")) {
        check("MODERN chord undo: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    octave = 0;
    mod = (uint32_t)seq_module();
    rf_chord(k, 60u);
    rs_hand(k);
    enc(0, 1);
    later(100u);
    const ppage_t *pg = seq_lock_page();
    if (!pg || !pg->nrows) {
        check("MODERN chord: the track has a lock page", 0);
        return;
    }
    target = pg->mod[0];
    uint32_t par = pg->par[0];
    ct_key(7, 1);
    later(100u);
    head_layout(&h);
    enc(2, 1);
    ct_key(7, 0);
    check("  holding C4 on a lock page still sets a step lock and leaves both pitches",
          !strcmp(h.a, "STEP 03 LOCKS") && eng_lock_get(mod, 0, k, target, par, &v) && rf_count(k) == 2u);
    enc(0, -1);
    later(100u);
    enc(5, -20);
    tap(BTN_ACC);
    check("  whole chord gets the condition and ratchet", eng_steps_cond(mod, k, 60) == 1u
          && eng_steps_cond(mod, k, 64) == 1u && rf_ratchet(k, 60) == 2u && rf_ratchet(k, 64) == 2u);
    (void)eng_lock_set(mod, 0, ENG_MOTION | dest, target, par, 0, 123, 1);
    (void)eng_lock_set(mod, 0, k + 2u, target, par, 0, 456, 1);
    notes = host_track_told;
    locks = host_locks_told;
    enc(2, 3);
    later(100u);
    check("  a lock-only step stops K1: chord, timing, condition, lock, cursor and editor move one step",
          seq_held == (int)k + 1 && sr_k == k + 1u && !eng_step_occupied(mod, k) && rf_count(k + 1u) == 2u
          && eng_steps_cond(mod, k + 1u, 64) == 1u && rf_ratchet(k + 1u, 60) == 2u
          && eng_lock_get(mod, 0, k + 1u, target, par, 0) && host_track_told == notes + 1u && host_locks_told == locks + 1u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white(dest), 1);
    ct_key(ct_white(dest), 0);
    held_up(BTN_SAVE);
    check("  SAVE copies both notes and their lock over motion without touching it or moving the selection",
          rf_count(dest) == 2u && seq_held == (int)k + 1 && sr_k == k + 1u && rf_count(k + 1u) == 2u
          && eng_steps_cond(mod, dest, 60) == 1u && rf_ratchet(dest, 64) == 2u && eng_lock_get(mod, 0, dest, target, par, 0)
          && eng_lock_get(mod, 0, ENG_MOTION | dest, target, par, &v) && v == 123);
    host_patterns_room = 0;
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white(8), 1);
    ct_key(ct_white(8), 0);
    held_up(BTN_SAVE);
    host_patterns_room = 1;
    check("  a full patch refuses the entire copy", !eng_step_occupied(mod, 8) && rf_count(dest) == 2u);
    roll_history(BTN_OCT_DOWN);
    check("  undo still takes back the previous copy, including its lock but not the sweep",
          !eng_step_occupied(mod, dest) && rf_count(k + 1u) == 2u && eng_lock_get(mod, 0, k + 1u, target, par, 0)
          && eng_lock_get(mod, 0, ENG_MOTION | dest, target, par, &v) && v == 123);
}
static void roll_undo_suite(void)
{
    uint32_t s0, s1, s2;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN tool undo: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    s0 = rs_notes_sig();
    held_down(BTN_EDIT, 50u);
    enc(2, 1);
    later(100u);
    enc(2, 1);
    later(100u);
    check("  two SHIFT clicks show their total", !strcmp(msg_text, "SHIFT +2"));
    enc(3, 1);
    later(100u);
    check("  ROW counts separately", strstr(msg_text, " SHIFT +1") != NULL);
    enc(2, -2);
    check("  reversing SHIFT returns to zero", !strcmp(msg_text, "SHIFT 0"));
    enc(2, 2);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    s1 = rs_notes_sig();
    roll_history(BTN_OCT_DOWN);
    s2 = rs_notes_sig();
    check("MODERN: EDIT held + K1 SHIFT twice and K2 ROW once, EDIT let go: EDIT + OCT- takes the whole gesture back",
          s1 != s0 && s2 == s0);
    roll_history(BTN_OCT_UP);
    check("  EDIT + OCT+ redoes it", rs_notes_sig() == s1);
    held_down(BTN_EDIT, 50u);
    enc(2, -1);
    enc(2, -2);
    check("  a new EDIT hold starts again and totals left turns", !strcmp(msg_text, "SHIFT -3"));
    held_snap("shift-three");
    held_up(BTN_EDIT);
    roll_pitch_history();
    roll_chord_history();
    if (ct_load("808 KIT")) {
        check("MODERN drum undo: 808 KIT loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    s0 = rs_notes_sig();
    ct_key(ct_white(CT_STEP), 1);
    ct_key(ct_white(CT_STEP), 0);
    s1 = rs_notes_sig();
    roll_history(BTN_OCT_DOWN);
    check("MODERN drum grid: undo removes a tapped hit", s0 != s1 && rs_notes_sig() == s0);
    roll_history(BTN_OCT_UP);
    check("  redo brings the hit back", rs_notes_sig() == s1);
    cfg.layout = 0;
    ct_reset();
}
