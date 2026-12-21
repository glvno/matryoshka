/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN: the page-order study's remedies that existing rulings decide (build/design/triage/sim-order, #2048). Included
 * by panel_test.c after roll_fix_test.h (rf_count, rf_ratchet) */

/* the cancel rule for keys (D-1904, D-1917, D-2011): in step record, a key held while ARP, K1..K4 or OCT is used writes
 * nothing when it is let go, and the cursor stays (the study: a ratchet set, then a held key + ARP, wiped by its release) */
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
    tap(BTN_ARP);
    later(100u);
    ct_key(n, 1);
    tap(BTN_ARP);
    later(100u);
    ct_key(n, 0);
    later(100u);
    check("MODERN step record on the roll: ARP sets x2, then its key held + ARP x3; the key let go writes nothing, the "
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
    ok = !(key_sounding >> ct_white(1) & 1u) && msg_until && !strcmp(msg_text, "COPY PATTERNS: BLACK KEYS");
    ct_key(ct_white(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("MODERN roll: SAVE held + a white key, let go at once: COPY PATTERNS: BLACK KEYS, no note, and SAVE's release "
          "saves nothing (D-1917, D-2004, #2048)", ok && saved == sv && seq_play_keys() && page == PAGE_SEQ);
    later(NUDGE_MS + 100u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_black(1), 1);
    ok = !(key_sounding >> ct_black(1) & 1u) && msg_until && strstr(msg_text, MSG_COPIED_TO "P02") != 0;
    ct_key(ct_black(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  SAVE held + black key 2 on the roll: the pattern copied to P02 and playing, no note, nothing saved (the owner "
          "2026-12-20)", ok && saved == sv && eng_pattern() == 1);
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

/* a key held on the piano roll outside step record is a note, not a step (the owner 2026-12-20, D-2036): K1..K4 and ARP
 * do nothing, and the bar says SELECT A STEP: HOLD SEL, once a gesture (the study: a key held then K2 changed RATE, ARP
 * started a FILL, in all 8 sessions) */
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
    tap(BTN_ARP);
    later(100u);
    ok = ok && !msg_until && !seq_fill;
    ct_key(n, 0);
    later(100u);
    for (i = 0, same = 1; i < 4u; i++)
        same &= eng_get_param((uint32_t)mod, P[i]) == was[i];
    check("MODERN roll: a key held + K2, K4, ARP: nothing changes (no RATE, no FILL), the bar says SELECT A STEP: HOLD SEL "
          "once (D-2036, #2048)", ok && same);
    ct_key(n, 1);
    tap(BTN_ARP);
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

/* PRESET turned while PLAY is already held, where PRESET picks no pattern (D-2004): the bar sends the owner to the black
 * keys, not to PLAY (the rerun: PATTERNS: HOLD PLAY read as wrong with PLAY held, roll-drums-1) */
static void preset_play_suite(void)
{
    int ok;
    cfg.layout = 1;
    if (ct_load("808 KIT")) {
        check("MODERN PRESET + PLAY: 808 KIT loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    held_down(BTN_PLAY, 50u);
    enc(6, 1);
    later(100u);
    ok = seq_trk == 0u && msg_until && !strcmp(msg_text, "PATTERNS: BLACK KEYS");
    held_up(BTN_PLAY);
    later(100u);
    check("MODERN STEPS, one track: PLAY held + PRESET says PATTERNS: BLACK KEYS, and PLAY's release starts nothing (D-1997, "
          "D-2004, #2048)", ok && !eng_transport_running());
    later(1600u);
    enc(6, 1);
    later(100u);
    check("  PRESET alone still says PATTERNS: HOLD PLAY", msg_until && !strcmp(msg_text, "PATTERNS: HOLD PLAY"));
    later(1600u);
    tap(BTN_ENV);
    later(1600u);
    ok = page == PAGE_ENV;
    held_down(BTN_PLAY, 50u);
    enc(6, 1);
    later(100u);
    ok = ok && msg_until && !strcmp(msg_text, "PATTERNS: BLACK KEYS");
    held_up(BTN_PLAY);
    later(100u);
    check("  TRACKS: PLAY held + PRESET says PATTERNS: BLACK KEYS too", ok && !eng_transport_running() && eng_pattern() == 0);
    cfg.layout = 0;
    ct_reset();
}

/* the cancel rule on a selected roll step (D-1917, D-2008): a key adds or deletes its pitch when it is let go after a
 * tap; a key held while ARP or a knob is used does neither (the rerun: the step's lit key pressed to hold it, as on a
 * drum grid, deleted the note before ARP could ratchet it) */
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
    tap(BTN_ARP);
    later(100u);
    ct_key(n, 0);
    later(100u);
    check("MODERN roll, a selected step: its lit key held + ARP, let go: the note stays, ratcheted x2 (the cancel rule, "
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
    check("MODERN drum grid: SAVE + black key 3 copies the pattern to P03, which plays, every note with it", eng_pattern() == 2
          && strstr(msg_text, "P01" MSG_COPIED_TO "P03") != 0 && eng_pattern_has((uint32_t)mod, 2));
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
    check("  step 3 selected, SAVE + that white key: its note copied to the step, the copy selected", eng_steps_note((uint32_t)mod,
          s, note) != 0u && eng_steps_note((uint32_t)mod, CT_STEP, note) != 0u && seq_held == (int)s);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    g1_set(2, 0);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  TRACKS: SAVE + a white key copies nothing and says COPY PATTERNS: BLACK KEYS", eng_pattern() == 2 && msg_until
          && !strcmp(msg_text, "COPY PATTERNS: BLACK KEYS"));
    later(1600u);
    held_down(BTN_SAVE, 50u);
    ct_key(ct_black(4), 1);
    ct_key(ct_black(4), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  TRACKS: SAVE + black key 5 copies the pattern to P05 at once (unused)", eng_pattern() == 4
          && strstr(msg_text, "P03" MSG_COPIED_TO "P05") != 0);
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
        ok = eng_pattern() == 4 && eng_pattern_notes((uint32_t)mod, 0, &w) == n1 && msg_until && !strcmp(msg_text, "REPLACE P01?");
        held_up(BTN_SAVE);
        later(100u);
        held_down(BTN_SAVE, 50u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok2 = eng_pattern() == 4 && eng_pattern_notes((uint32_t)mod, 0, &w) == n1 && !strcmp(msg_text, "REPLACE P01?");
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
        check("  TRACKS: SAVE + black key 1 over P01 (in use) asks REPLACE P01? and copies nothing; SAVE let go, a knob "
              "turned or 3 s passing takes the question back, so the key asks again", ok && ok2 && eng_pattern() == 4
              && eng_pattern_notes((uint32_t)mod, 0, &w) == n1 && !strcmp(msg_text, "REPLACE P01?"));
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok = eng_pattern() == 0 && eng_pattern_notes((uint32_t)mod, 0, &w) > n1 && strstr(msg_text, "P05" MSG_COPIED_TO "P01") != 0;
        held_up(BTN_SAVE);
        later(100u);
        check("  the same key again within 3 s, SAVE still down: P05 copied over P01, which plays; nothing saved, the "
              "transport as it was", ok && saved == sv && !eng_transport_running());
        held_down(BTN_HOME, 50u);
        tap(BTN_OCT_DOWN);
        held_up(BTN_HOME);
        later(NUDGE_MS + 100u);
        check("  undo (HOME + OCT-): P01's notes back on the track", eng_pattern_notes((uint32_t)mod, 0, &w) == n1);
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
        check("  SONG: SAVE + black key 6 copies the selected row's pattern to row 6's (P06), the row then P06, the pattern "
              "playing as it was", song_row == (int)(song_bank_now() + 5u) && song_row != row && eng_pattern() == pat
              && strstr(msg_text, MSG_COPIED_TO "P06") != 0);
        later(1600u);
        tap(BTN_PLAY);
        later(200u);
        held_down(BTN_SAVE, 50u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        ok = song_row == 5 && msg_until && !strcmp(msg_text, "P01 IS PLAYING");
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        later(100u);
        held_up(BTN_SAVE);
        later(100u);
        check("  SONG, running: SAVE + black key 1 over P01, which plays, copies nothing, even pressed again: P01 IS PLAYING "
              "(D-1574)", ok && song_row == 5 && !strcmp(msg_text, "P01 IS PLAYING") && eng_transport_running());
        tap(BTN_PLAY);
        later(200u);
    }
    cfg.layout = 0;
    ct_reset();
}
