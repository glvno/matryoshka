/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's cancel rule (D-1948, the owner's): a button held until its layer would show does nothing on release. From
 * build/design/triage/roll-guide/audit.md (2026-12-19), gap 11: OCT- still changed the octave, GLO still opened the
 * settings. Included by panel_test.c after seq_cursor_test.h */

static void roll_hold_suite(void)
{
    int oct0, menu_after_tap;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN hold: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    oct0 = octave;
    held_down(BTN_OCT_DOWN, HL_VIEW_MS + 200u);
    held_up(BTN_OCT_DOWN);
    later(100u);
    check("MODERN: OCT- held past a layer's moment and let go: the octave stays", octave == oct0);
    tap(BTN_OCT_DOWN);
    later(100u);
    check("  OCT- tapped: the octave down one", octave == oct0 - 1);
    tap(BTN_OCT_UP);
    later(100u);
    held_down(BTN_GLO, HL_VIEW_MS + 200u);
    held_up(BTN_GLO);
    later(100u);
    check("MODERN: GLO held past its layer's moment and let go: the settings stay shut", page == PAGE_SEQ);
    tap(BTN_GLO);
    later(100u);
    menu_after_tap = page == PAGE_MENU;
    if (menu_after_tap)
        tap(BTN_GLO);
    later(100u);
    check("  GLO tapped: the settings open", menu_after_tap);
    /* the 0.6 s count from the OCT's own press, a press under a card too: OCT- pressed under the controls sheet a second
     * after the pair opened it, the sheet closed (HOME), OCT- let go 150 ms after its press: a tap, the octave down one */
    oct0 = octave;
    held_down(BTN_OCT_DOWN, 50u);
    held_down(BTN_OCT_UP, 50u);
    held_up(BTN_OCT_UP);
    held_up(BTN_OCT_DOWN);
    later(1000u);
    menu_after_tap = help_on == HELP_SHEET;
    held_down(BTN_OCT_DOWN, 50u);
    tap(BTN_HOME);
    later(50u);
    held_up(BTN_OCT_DOWN);
    later(100u);
    check("MODERN: OCT- pressed under the sheet, the sheet closed, OCT- let go 150 ms after its press: the octave down one",
          menu_after_tap && !help_on && octave == oct0 - 1);
    tap(BTN_OCT_UP);
    later(100u);
    /* an armed row works only where it was armed (D-2016: in the settings a 2 s hold works an armed row): FACTORY RESET
     * armed on SYSTEM > UPDATE, GLO tapped back to STEPS, GLO held 2 s there within the arm's 5 s: nothing is reset */
    host_defaults = 0;
    tap(BTN_GLO);
    later(100u);
    glo_to(MP_UPDATE);
    enc(3, 1);
    menu_after_tap = page == PAGE_MENU && menu_armed == MR_DEFAULTS;
    tap(BTN_GLO);
    later(100u);
    held_down(BTN_GLO, 2100u);
    held_up(BTN_GLO);
    later(100u);
    check("MODERN: FACTORY RESET armed, GLO tapped back to STEPS, GLO held 2 s there: nothing reset",
          menu_after_tap && page == PAGE_SEQ && host_defaults == 0);
    host_defaults = 0;
    cfg.layout = 0;
    ct_reset();
}
