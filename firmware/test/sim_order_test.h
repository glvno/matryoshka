/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN: the page-order study's remedies that existing rulings decide (build/design/triage/sim-order, #2048). Included
 * by panel_test.c after roll_fix_test.h (rf_count, rf_ratchet) */

/* Stay in step record: enter C E G, move it to step 5 and soften only E. A lock at step 6 stops
 * the whole chord, but a single pitch can move onto it. */
static void sr_chord_scope(void)
{
    uint16_t first;
    head_t h = {0};
    int32_t value;
    if (ct_load("BASIC POLY")) {
        check("MODERN step-record scope: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    octave = 0;
    int mod = seq_module();
    if (!seq_lock_pages(&first, 1u)) {
        check("MODERN step-record scope: BASIC POLY has a lock page", 0);
        return;
    }
    uint32_t target = pg_page[first].mod[0], par = pg_page[first].par[0];
    (void)eng_lock_set((uint32_t)mod, 0, 0, target, par, 0, 456, 1);
    (void)eng_lock_set((uint32_t)mod, 0, 5, target, par, 0, 789, 1);
    (void)eng_lock_set((uint32_t)mod, 0, ENG_MOTION, target, par, 0, 123, 1);
    tap(BTN_REC);
    ct_key(K_C4, 1);
    ct_key(K_E4, 1);
    ct_key(K_G4, 1);
    ct_key(K_G4, 0);
    ct_key(K_E4, 0);
    ct_key(K_C4, 0);
    check("MODERN step record: releasing an unused chord writes it once", sr_on && sr_k == 1u && rf_count(0) == 3u);
    enc(1, -1);
    enc(2, 6);
    later(NUDGE_MS + 1600u);
    held_snap("sr-chord");
    head_layout(&h);
    check("  K1 moves all three notes and the manual lock up to the next lock; motion stays",
          !strcmp(h.a, "ALL NOTES") && !strncmp(h.b, "STEP 05/", 8) && sr_k == 4u && !eng_step_occupied((uint32_t)mod, 0)
          && rf_count(4) == 3u && eng_lock_get((uint32_t)mod, 0, 4, target, par, &value) && value == 456
          && eng_lock_get((uint32_t)mod, 0, ENG_MOTION, target, par, &value) && value == 123);
    enc(3, -1);
    enc(4, 1);
    enc(5, -1);
    held_down(BTN_OCT_DOWN, 50u);
    enc(2, 2);
    held_up(BTN_OCT_DOWN);
    tap(BTN_ACC);
    int all = 1;
    static const uint32_t chord[] = {60, 64, 67};
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t pitch = chord[i];
        all &= sr_vel_at(mod, 4, pitch) == STEP_VEL - 1u && sr_len_at(mod, 4, pitch) == 2u
            && (eng_steps_note((uint32_t)mod, 4, pitch) >> 26 & 31u) == 1u && rf_ratchet(4, pitch) == 2u
            && ENG_TIME_MICRO(eng_steps_time((uint32_t)mod, 4, pitch)) == 2;
    }
    check("  K2, K3, K4, OCT- with K1 and FX edit the chord", all);
    uint32_t before = rs_notes_sig();
    ct_key(K_C4, 1);
    ct_key(K_G4, 1);
    head_layout(&h);
    tap(BTN_ACC);
    ct_key(K_G4, 0);
    ct_key(K_C4, 0);
    ct_key(K_E4 + 1u, 1);
    enc(3, -1);
    ct_key(K_E4 + 1u, 0);
    check("  two pitches or an unlit pitch: no target and no write on release",
          !strcmp(h.a, "NO TARGET") && sr_k == 4u && rs_notes_sig() == before);
    ct_key(K_E4, 1);
    head_layout(&h);
    later(NUDGE_MS + 1600u);
    held_snap("sr-pitch");
    enc(3, -1);
    enc(4, 1);
    enc(5, -1);
    held_down(BTN_OCT_DOWN, 50u);
    enc(2, -1);
    held_up(BTN_OCT_DOWN);
    tap(BTN_ACC);
    tap(BTN_LFO);
    ct_key(K_E4, 0);
    check("  holding E4 changes only E4; neither a stray tie nor key release overwrites the edit or advances",
          !strcmp(h.a, "E4") && sr_k == 4u && rf_count(4) == 3u && sr_vel_at(mod, 4, 64) == STEP_VEL - 2u
          && sr_len_at(mod, 4, 64) == 3u && (eng_steps_note((uint32_t)mod, 4, 64) >> 26 & 31u) == 2u
          && rf_ratchet(4, 64) == 3u && ENG_TIME_MICRO(eng_steps_time((uint32_t)mod, 4, 64)) == 1
          && sr_len_at(mod, 4, 60) == 2u && sr_vel_at(mod, 4, 67) == STEP_VEL - 1u && rf_ratchet(4, 60) == 2u);
    ct_key(K_E4, 1);
    enc(2, 1);
    ct_key(K_E4, 0);
    head_layout(&h);
    check("  K1 with E4 leaves the other notes and locks; release returns to all notes at the new step",
          !strcmp(h.a, "ALL NOTES") && sr_k == 5u && rf_count(4) == 2u && rf_count(5) == 1u && rf_ratchet(5, 64) == 3u
          && eng_lock_get((uint32_t)mod, 0, 4, target, par, &value) && value == 456
          && eng_lock_get((uint32_t)mod, 0, 5, target, par, &value) && value == 789);
    tap(BTN_REC);
    held_down(BTN_EDIT, 50u);
    tap(BTN_OCT_DOWN);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    check("  one undo restores the pre-entry pattern and locks", !sr_notes(mod)
          && eng_lock_get((uint32_t)mod, 0, 0, target, par, &value) && value == 456
          && !eng_lock_get((uint32_t)mod, 0, 4, target, par, 0));
}

/* the cancel rule for keys (D-1904, D-1917, D-2011): in step record, a key held while FX, K1..K4 or OCT is used writes
 * nothing when it is let go, and the cursor stays. A ratchet set with a held key survives its release. */
static void key_used_suite(void)
{
    int mod, ok;
    uint32_t k = (uint32_t)CT_STEP, n = ct_white(3), p;
    static const uint32_t none[1];
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN key used: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = seq_module();
    octave = 0;
    p = 53u + n;
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    eng_steps_toggle((uint32_t)mod, k, p, STEP_VEL);
    seq_sync(mod);
    later(100u);
    tap(BTN_REC);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SEL);
    later(100u);
    tap(BTN_ACC);
    later(100u);
    ct_key(n, 1);
    tap(BTN_ACC);
    later(100u);
    ct_key(n, 0);
    later(100u);
    check("MODERN step record on the roll: FX sets x2, then its key held + FX x3; the key let go writes nothing, the "
          "ratchet stays x3 and the cursor stays (D-1904, D-1917, #2048)",
          sr_on && sr_k == k && rf_count(k) == 1u && rf_ratchet(k, p) == 3u);
    ct_key(n, 1);
    enc(3, -1);
    ct_key(n, 0);
    later(100u);
    check("  a key held + K2, let go: nothing written, the cursor stays", sr_on && sr_k == k && rf_count(k) == 1u
          && rf_ratchet(k, p) == 3u);
    ct_key(n, 1);
    tap(BTN_OCT_UP);
    ct_key(n, 0);
    later(100u);
    ok = sr_on && sr_k == k && rf_count(k) == 1u && rf_ratchet(k, p) == 3u;
    tap(BTN_OCT_DOWN);
    later(100u);
    check("  a key held + OCT, let go: nothing written, the cursor stays", ok && octave == 0);
    ct_key(n, 1);
    ct_key(n, 0);
    later(100u);
    check("  the key tapped alone still writes its note and moves the cursor on", sr_on && sr_k == k + 1u && rf_count(k) == 1u);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    sr_chord_scope();
    cfg.layout = 0;
    ct_reset();
}

/* SAVE held + a key with no SAVE job on the page (D-1917, D-2004): the key uses SAVE up, so its release saves nothing,
 * and the bar says where SAVE + that key works; the key plays no note (the study: SAVED read as "pattern copied") */
static void save_key_suite(void)
{
    int ok, sv;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN SAVE + key: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    sv = saved;
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white(1), 1);
    ok = !(key_sounding >> ct_white(1) & 1u) && msg_until && !strcmp(msg_text, MSG_STEP_WHERE_M);
    ct_key(ct_white(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("MODERN roll: SAVE held + a white key, let go at once: select a step first, no note, and SAVE's release "
          "saves nothing (D-1917, D-2004, #2048)", ok && saved == sv && seq_play_keys() && page == PAGE_SEQ);
    later(NUDGE_MS + 100u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_black(1), 1);
    ok = !(key_sounding >> ct_black(1) & 1u) && msg_until && !strcmp(msg_text, "T1 P01>P02 COPIED");
    ct_key(ct_black(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  SAVE held + black key 2 on the roll: part copied to P02, no switch, no note, nothing saved",
          ok && saved == sv && eng_pattern() == 0 && eng_pattern_has((uint32_t)seq_module(), 1));
    later(NUDGE_MS + 100u);
    page_show(0);
    later(NUDGE_MS + 100u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white(1), 1);
    ok = !(key_sounding >> ct_white(1) & 1u) && msg_until && !strcmp(msg_text, "COPY PATTERNS: ON STEPS");
    ct_key(ct_white(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  on a device page, SAVE held + a white key: COPY PATTERNS: ON STEPS, nothing saved", ok && saved == sv && page == 0u);
    later(NUDGE_MS + 100u);
    tap(BTN_SAVE);
    later(NUDGE_MS + 100u);
    check("  SAVE tapped alone still saves", saved == sv + 1);
    cfg.layout = 0;
    ct_reset();
}

/* a key held on the piano roll outside step record is a note, not a step (the owner 2026-12-20, D-2036): K1..K4 and FX
 * do nothing, and the bar says SELECT A STEP: HOLD SEL, once a gesture */
static void roll_key_suite(void)
{
    static const uint32_t P[4] = {STEPS_P_LEN, STEPS_P_RATE, STEPS_P_SWING, STEPS_P_GATE};
    int32_t was[4];
    uint32_t i, n = ct_white(3);
    int mod, ok, same;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll key: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    mod = seq_module();
    for (i = 0; i < 4u; i++)
        was[i] = eng_get_param((uint32_t)mod, P[i]);
    ct_key(n, 1);
    enc(3, 1);
    ok = seq_play_keys() && msg_until && !strcmp(msg_text, "SELECT A STEP: HOLD SEL");
    later(2000u);
    enc(5, -1);
    tap(BTN_ACC);
    later(100u);
    ok = ok && !msg_until && !seq_fill;
    ct_key(n, 0);
    later(100u);
    for (i = 0, same = 1; i < 4u; i++)
        same &= eng_get_param((uint32_t)mod, P[i]) == was[i];
    check("MODERN roll: a key held + K2, K4, FX: nothing changes (no RATE, no FILL), the bar says SELECT A STEP: HOLD SEL "
          "once (D-2036, #2048)", ok && same);
    ct_key(n, 1);
    tap(BTN_ACC);
    later(100u);
    ok = msg_until && !strcmp(msg_text, "SELECT A STEP: HOLD SEL") && !seq_fill;
    ct_key(n, 0);
    later(2000u);
    check("  the keys let go and held again: it says so again", ok);
    enc(3, 1);
    later(100u);
    ok = eng_get_param((uint32_t)mod, STEPS_P_RATE) != was[1];
    enc(3, -1);
    later(100u);
    check("  no key held: K2 turns RATE again", ok && eng_get_param((uint32_t)mod, STEPS_P_RATE) == was[1]);
    octave = 0;
    held_down(BTN_OCT_DOWN, 50u);
    ct_key(n, 1);
    enc(3, 1);
    ct_key(n, 0);
    held_up(BTN_OCT_DOWN);
    later(100u);
    check("  OCT- held, a key held + K2 (refused), OCT- let go: OCT- was used, the octave stays (D-1917, D-2016, D-2036)",
          octave == 0 && eng_get_param((uint32_t)mod, STEPS_P_RATE) == was[1]);
    cfg.layout = 0;
    ct_reset();
}

/* With SEQ down, name the missing half of the pattern gesture. */
static void preset_seq_suite(void)
{
    int ok;
    cfg.layout = 1;
    if (ct_load("808 KIT")) {
        check("MODERN PRESET + SEQ: 808 KIT loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEQ, 50u);
    enc(6, 1);
    later(100u);
    ok = seq_trk == 0u && msg_until && !strcmp(msg_text, "PATTERNS: BLACK KEYS");
    held_up(BTN_SEQ);
    later(100u);
    check("MODERN STEPS, one track: SEQ held + PRESET says PATTERNS: BLACK KEYS, SEQ release stays on STEPS",
          ok && page == PAGE_SEQ && !eng_transport_running());
    later(1600u);
    enc(6, 1);
    later(100u);
    check("  PRESET alone still says PATTERNS: HOLD SEQ", msg_until && !strcmp(msg_text, "PATTERNS: HOLD SEQ"));
    later(1600u);
    tap(BTN_ENV);
    later(1600u);
    ok = page == PAGE_ENV;
    held_down(BTN_SEQ, 50u);
    enc(6, 1);
    later(100u);
    ok = ok && msg_until && !strcmp(msg_text, "PATTERNS: BLACK KEYS");
    held_up(BTN_SEQ);
    later(100u);
    check("  TRACKS: SEQ held + PRESET says PATTERNS: BLACK KEYS too", ok && !eng_transport_running() && eng_pattern() == 0);
    cfg.layout = 0;
    ct_reset();
}

/* the cancel rule on a selected roll step (D-1917, D-2008): a key adds or deletes its pitch when it is let go after a
 * tap; a key held while FX or a knob is used does neither (the held key must not delete the note before FX ratchets it) */
static void hand_hold_suite(void)
{
    int mod, ok;
    uint32_t k = (uint32_t)CT_STEP, n = ct_white(3), m = ct_white(5), p, q;
    static const uint32_t none[1];
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN hand hold: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = seq_module();
    octave = 0;
    p = 53u + n;
    q = 53u + m;
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    eng_steps_toggle((uint32_t)mod, k, p, STEP_VEL);
    seq_sync(mod);
    later(100u);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SEL);
    later(100u);
    ok = hand_on() && seq_held == (int)k;
    ct_key(n, 1);
    ok = ok && rf_count(k) == 1u;
    tap(BTN_ACC);
    later(100u);
    ct_key(n, 0);
    later(100u);
    check("MODERN roll, a selected step: its lit key held + FX, let go: the note stays, ratcheted x2 (the cancel rule, "
          "D-1917, D-2008, #2048)", ok && rf_count(k) == 1u && rf_ratchet(k, p) == 2u && hand_on());
    ct_key(m, 1);
    enc(3, 1);
    ct_key(m, 0);
    later(100u);
    check("  an unlit key held + K2, let go: no note added", rf_count(k) == 1u && !eng_steps_note((uint32_t)mod, k, q)
          && hand_on());
    ct_key(m, 1);
    ok = rf_count(k) == 1u;
    ct_key(m, 0);
    later(100u);
    check("  the unlit key tapped alone: its pitch added when it is let go", ok && rf_count(k) == 2u
          && eng_steps_note((uint32_t)mod, k, q));
    ct_key(m, 1);
    ct_key(n, 1);
    ct_key(m, 0);
    ct_key(n, 0);
    later(100u);
    check("  both lit keys tapped together: both notes deleted", rf_count(k) == 0u && hand_on());
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}

/* PRESET on TRACKS picks the track as on STEPS (the owner 2026-12-20, D-1997): the next track down the list, armed, the
 * track's first four on K1..K4, as SELECT there; round from the last to the first; with one track PATTERNS: HOLD SEQ */
static void preset_tracks_suite(void)
{
    int ok, mod0, mod1;
    cfg.layout = 1;
    if (ct_load("<7PH")) {                              /* (two tracks: DRUMS, PATTERN) */
        check("MODERN PRESET on TRACKS: <7PH loads", 0);
        return;
    }
    g1_set(2, 0);
    mod0 = eng_steps_module(0);
    mod1 = eng_steps_module(1);
    df_pg = 1;
    enc(6, 1);
    later(100u);
    ok = page == PAGE_ENV && seq_trk == 1u && seq_mod_armed(mod1) && !seq_mod_armed(mod0) && df_pg == 0u && !msg_until;
    check("MODERN TRACKS: PRESET one click shows the next track, armed, on its first four, the page staying (D-1997)", ok);
    enc(6, 1);
    later(100u);
    check("  PRESET on the last track: round to the first, armed", page == PAGE_ENV && seq_trk == 0u && seq_mod_armed(mod0)
          && !seq_mod_armed(mod1));
    enc(6, -1);
    later(100u);
    check("  PRESET back: the last again", seq_trk == 1u && seq_mod_armed(mod1));
    if (!ct_load("808 KIT")) {
        g1_set(2, 0);
        enc(6, 1);
        later(100u);
        check("  a patch of one Steps track: PRESET on TRACKS says PATTERNS: HOLD SEQ, the track stays", page == PAGE_ENV
              && seq_trk == 0u && msg_until && !strcmp(msg_text, "PATTERNS: HOLD SEQ"));
    }
    cfg.layout = 0;
    ct_reset();
}

/* SAVE + a key on the sequencer's pages (the owner 2026-12-20): black key n copies the pattern on screen to pattern n on
 * STEPS, TRACKS and SONG, as PLAY + black key n picks it; white key n copies only the selected step (a drum grid) or the
 * selected entry (SONG); TRACKS' white keys copy nothing and say where patterns are copied */
static void save_copy_suite(void)
{
    int mod, ok, row;
    uint32_t note, s;
    cfg.layout = 1;
    if (ct_load("808 KIT")) {
        check("MODERN SAVE copy: 808 KIT loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    mod = seq_module();
    held_down(BTN_SAVE, 50u);
    ct_key(ct_black(2), 1);
    ct_key(ct_black(2), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("MODERN drum grid: SAVE + black key 3 copies just the track to P03, P01 still playing", eng_pattern() == 0
          && !strcmp(msg_text, "T1 P01>P03 COPIED") && eng_pattern_has((uint32_t)mod, 2));
    later(1600u);
    note = seq_grid_note(seq_map(), seq_row);
    for (s = 0; s < 16u && eng_steps_note((uint32_t)mod, s, note); s++)
        ;
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white((int)s), 1);
    ct_key(ct_white((int)s), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  SAVE + a white key, no step selected: SELECT A STEP: HOLD SEL, nothing copied (the step held last no longer "
          "counts)", msg_until && !strcmp(msg_text, "SELECT A STEP: HOLD SEL") && !eng_steps_note((uint32_t)mod, s, note));
    later(1600u);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white(CT_STEP), 1);
    ct_key(ct_white(CT_STEP), 0);
    held_up(BTN_SEL);
    later(100u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white((int)s), 1);
    ct_key(ct_white((int)s), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  step 3 selected, SAVE + that white key: its note copied, the source still selected", eng_steps_note((uint32_t)mod,
          s, note) != 0u && eng_steps_note((uint32_t)mod, CT_STEP, note) != 0u && seq_held == CT_STEP);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    g1_set(2, 0);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  TRACKS: SAVE + a white key copies nothing and says COPY PATTERNS: BLACK KEYS", eng_pattern() == 0 && msg_until
          && !strcmp(msg_text, "COPY PATTERNS: BLACK KEYS"));
    later(1600u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_black(4), 1);
    ct_key(ct_black(4), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  TRACKS: SAVE + black key 5 copies all tracks without switching", eng_pattern() == 0
          && eng_pattern_has((uint32_t)mod, 4) && !strcmp(msg_text, "ALL P01>P05 COPIED"));
    held_down(BTN_SEQ, 50u);
    ct_key(ct_black(4), 1);
    ct_key(ct_black(4), 0);
    held_up(BTN_SEQ);
    blocks(1);                                      /* the audio adopts the cue on its next block, even stopped */
    check("  SEQ + black key 5 plays the copy and stays on TRACKS", eng_pattern() == 4 && page == PAGE_ENV
          && eng_pattern_playing((uint32_t)mod) == 4);
    later(1600u);
    {                                                   /* (over a pattern in use: asked first, the owner 2026-12-20) */
        const uint32_t *w;
        int n1 = eng_pattern_notes((uint32_t)mod, 0, &w), sv = saved, ok2;
        for (s = 0; s < 16u && eng_steps_note((uint32_t)mod, s, note); s++)
            ;
        eng_steps_toggle((uint32_t)mod, s, note, STEP_VEL);   /* (P05, shown: a note more than P01) */
        seq_sync(mod);
        held_down(BTN_SAVE, 50u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok = eng_pattern() == 4 && eng_pattern_notes((uint32_t)mod, 0, &w) == n1 && msg_until && !strcmp(msg_text, "ALL P05>P01 REPLACE?");
        held_up(BTN_SAVE);
        later(100u);
        held_down(BTN_SAVE, 50u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok2 = eng_pattern() == 4 && eng_pattern_notes((uint32_t)mod, 0, &w) == n1 && !strcmp(msg_text, "ALL P05>P01 REPLACE?");
        enc(2, 1);                                      /* (a knob: the question goes) */
        later(100u);
        ok2 = ok2 && !msg_until;
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok2 = ok2 && eng_pattern() == 4 && eng_pattern_notes((uint32_t)mod, 0, &w) == n1;
        later(3100u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        check("  TRACKS: SAVE + black key 1 over P01 (in use) asks ALL P05>P01 REPLACE? and copies nothing; SAVE let go, a knob "
              "turned or 3 s passing takes the question back, so the key asks again", ok && ok2 && eng_pattern() == 4
              && eng_pattern_notes((uint32_t)mod, 0, &w) == n1 && !strcmp(msg_text, "ALL P05>P01 REPLACE?"));
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok = eng_pattern() == 4 && eng_pattern_notes((uint32_t)mod, 0, &w) > n1 && !strcmp(msg_text, "ALL P05>P01 COPIED");
        held_up(BTN_SAVE);
        later(100u);
        check("  the same key again within 3 s, SAVE still down: P05 copied over P01, P05 still playing; nothing saved, the "
              "transport as it was", ok && saved == sv && !eng_transport_running());
        held_down(BTN_EDIT, 50u);
        tap(BTN_OCT_DOWN);
        held_up(BTN_EDIT);
        later(NUDGE_MS + 100u);
        check("  undo (EDIT + OCT-): P01's notes back on the track", eng_pattern_notes((uint32_t)mod, 0, &w) == n1);
        held_down(BTN_SAVE, 50u);
        ct_key(ct_white(0), 1);
        ct_key(ct_black(2), 1);
        later(100u);
        ok = !strcmp(msg_text, "ALL P05>P03 REPLACE?");
        ct_key(ct_white(0), 0);
        ct_key(ct_black(2), 0);
        later(100u);
        check("  letting go of a different key cancels the replacement", ok && !g1s.copy_ask && !msg_until);
        tap(BTN_HOME);                                 /* (lock SAVE open) */
        ct_key(ct_black(2), 1);
        later(100u);
        ok = g1s.copy_ask == 3;
        held_up(BTN_SAVE);
        ct_key(ct_black(2), 0);
        later(100u);
        check("  SAVE locked open: its physical release still cancels the replacement", ok && !g1s.copy_ask && !msg_until);
        ct_key(ct_black(2), 1);
        later(100u);
        ok = g1s.copy_ask == 3;
        tap(BTN_SAVE);
        ct_key(ct_black(2), 0);
        later(100u);
        check("  tapping SAVE to unlock also cancels the replacement", ok && !g1s.copy_ask && !msg_until && !lay_lock_bit);
    }
    later(1600u);
    if (!ct_enter(HS_SONG, 0)) {
        check("  SONG opens", 0);
    } else {
        int pat = eng_pattern();
        row = song_row;
        held_down(BTN_SAVE, 50u);
        ct_key(ct_black(5), 1);
        ct_key(ct_black(5), 0);
        held_up(BTN_SAVE);
        later(100u);
        check("  SONG: SAVE + black key 6 copies the row's pattern to P06 without moving the row or playback",
              song_row == row && eng_pattern() == pat && strstr(msg_text, ">P06 COPIED") != 0);
        ct_key(ct_black(5), 1);
        ct_key(ct_black(5), 0);
        later(1600u);
        tap(BTN_PLAY);
        later(200u);
        held_down(BTN_SAVE, 50u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok = song_row == 5 && msg_until && !strcmp(msg_text, "ALL P06>P01 PLAYING");
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        held_up(BTN_SAVE);
        later(100u);
        check("  SONG, running: SAVE + black key 1 over P01, which plays, copies nothing, even pressed again: ALL P06>P01 PLAYING "
              "(D-1574)", ok && song_row == 5 && !strcmp(msg_text, "ALL P06>P01 PLAYING") && eng_transport_running());
        tap(BTN_PLAY);
        later(200u);
    }
    cfg.layout = 0;
    ct_reset();
}
