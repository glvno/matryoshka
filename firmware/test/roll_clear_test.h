/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's STEPS, from build/design/triage/roll-guide/audit.md (2026-12-19): SEQ + REC twice clears the pattern on screen
 * whole, its P-locks too (gap 16, D-1948); another patch starts STEPS' cursor on step 1 (gap 17, D-1998). Included by
 * panel_test.c after seq_cursor_test.h (rs_hand) */

static void roll_clear_suite(void)
{
    int mod;
    uint32_t p, n0;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN clear: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    mod = seq_module();
    rs_hand(0);
    enc(0, 1);                                          /* (on to a lock page, wherever the bar opened) */
    later(100u);
    enc(3, 3);
    enc(4, 3);
    enc(5, 3);
    later(100u);
    p = seq_lock_pat(mod);
    n0 = (uint32_t)eng_locks_list((uint32_t)mod, p, 0, 0);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    held_down(BTN_SEQ, 50u);
    tap(BTN_REC);
    later(100u);
    tap(BTN_REC);
    later(100u);
    held_up(BTN_SEQ);
    later(NUDGE_MS + 100u);
    check("MODERN STEPS: SEQ + REC twice clears the pattern on screen with its P-locks (step 1 locked first, none after)",
          n0 > 0u && eng_locks_list((uint32_t)mod, p, 0, 0) == 0 && !eng_locks_step((uint32_t)mod, p, 0));
    held_down(BTN_EDIT, 50u);
    tap(BTN_OCT_DOWN);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    check("  undo brings the locks back with the notes", eng_locks_list((uint32_t)mod, p, 0, 0) == (int)n0);
    enc(1, 5);
    later(100u);
    n0 = sr_k;
    if (ct_load("808 KIT")) {
        check("MODERN clear: 808 KIT loads", 0);
        return;
    }
    check("MODERN: another patch loaded starts STEPS' cursor on step 1 (it was on step 6), its first 16 on screen",
          n0 == 5u && sr_k == 0u && seq_pg == 0u);
    cfg.layout = 0;
    ct_reset();
}

/* SEQ + REC twice on TRACKS clears the track in view's pattern, as on STEPS (the owner 2026-12-20, D-1948): asked first,
 * its P-locks too, one undo; the other tracks keep theirs; REC's own job (a take) does not happen */
static void tracks_clear_suite(void)
{
    int m0, m1, ok;
    uint32_t p, n0, k0;
    const uint32_t *w;
    cfg.layout = 1;
    if (ct_load("<7PH")) {                              /* (two tracks: DRUMS, PATTERN) */
        check("MODERN TRACKS clear: <7PH loads", 0);
        return;
    }
    ct_seq(1, 0, 0);                                    /* (PATTERN, a note on a step) */
    m1 = seq_module();
    m0 = eng_steps_module(0);
    rs_hand(0);
    enc(0, 1);
    later(100u);
    enc(3, 3);
    later(100u);
    p = seq_lock_pat(m1);
    n0 = (uint32_t)eng_locks_list((uint32_t)m1, p, 0, 0);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    k0 = (uint32_t)eng_pattern_notes((uint32_t)m0, p, &w);
    g1_set(2, 1);
    ok = seq_mod_armed(m0);
    held_down(BTN_REC, 50u);
    ct_key(ct_black(0), 1);
    later(2200u);
    ct_key(ct_black(0), 0);
    held_up(BTN_REC);
    later(100u);
    check("MODERN TRACKS: REC + black held past two seconds toggles the other track's arm once without clearing it",
          !seq_rec && seq_module() == m1 && seq_mod_armed(m0) != ok && k0 > 0u
          && (uint32_t)eng_pattern_notes((uint32_t)m0, p, &w) == k0);
    held_down(BTN_SEQ, 50u);
    tap(BTN_REC);
    later(100u);
    ok = page == PAGE_ENV && msg_until && strstr(msg_text, "REC AGAIN") && eng_pattern_notes((uint32_t)m1, p, &w) > 0;
    tap(BTN_REC);
    later(100u);
    held_up(BTN_SEQ);
    later(100u);
    check("MODERN TRACKS: SEQ + REC asks, REC again clears the track in view's pattern with its P-locks; the other track "
          "keeps its notes, nothing records, the page stays (D-1948)", ok && n0 > 0u && k0 > 0u && page == PAGE_ENV
          && eng_pattern_notes((uint32_t)m1, p, &w) == 0 && eng_locks_list((uint32_t)m1, p, 0, 0) == 0
          && (uint32_t)eng_pattern_notes((uint32_t)m0, p, &w) == k0 && !seq_rec && !eng_transport_running()
          && msg_until && !strcmp(msg_text, "CLEARED"));
    held_down(BTN_EDIT, 50u);
    tap(BTN_OCT_DOWN);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    check("  undo brings the notes and the locks back", eng_pattern_notes((uint32_t)m1, p, &w) > 0
          && eng_locks_list((uint32_t)m1, p, 0, 0) == (int)n0);
    held_down(BTN_SEQ, 50u);
    tap(BTN_REC);
    later(100u);
    held_up(BTN_SEQ);
    later(100u);
    check("  SEQ let go after one REC: not cleared, no take, the page stays", eng_pattern_notes((uint32_t)m1, p, &w) > 0
          && !seq_rec && page == PAGE_ENV);
    cfg.layout = 0;
    ct_reset();
}
