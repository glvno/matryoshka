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
    held_down(BTN_HOME, 50u);
    tap(BTN_OCT_DOWN);
    held_up(BTN_HOME);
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
