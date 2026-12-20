/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's pattern tools and undo, from build/design/triage/roll-guide/audit.md (2026-12-19), gap 15: EDIT held + K1 SHIFT
 * or K2 ROW is one undo for the gesture, as a clear is (D-1948). Included by panel_test.c after seq_cursor_test.h
 * (rs_notes_sig) */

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
    enc(3, 1);
    later(100u);
    held_up(BTN_EDIT);
    later(NUDGE_MS + 100u);
    s1 = rs_notes_sig();
    held_down(BTN_HOME, 50u);
    tap(BTN_OCT_DOWN);
    held_up(BTN_HOME);
    later(NUDGE_MS + 100u);
    s2 = rs_notes_sig();
    check("MODERN: EDIT held + K1 SHIFT twice and K2 ROW once, EDIT let go: HOME + OCT- takes the whole gesture back",
          s1 != s0 && s2 == s0);
    held_down(BTN_HOME, 50u);
    tap(BTN_OCT_UP);
    held_up(BTN_HOME);
    later(NUDGE_MS + 100u);
    check("  HOME + OCT+ redoes it", rs_notes_sig() == s1);
    cfg.layout = 0;
    ct_reset();
}
