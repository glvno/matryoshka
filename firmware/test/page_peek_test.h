/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's Page buttons on a device page (the statechart's S3, the owner 2026-12-20): HOME tapped while a Page button is
 * held and peeking ends the peek as letting go of the button would, and the button's release then does nothing; SELECT
 * turned with a Page button's list open closes the list as it moves the device, as in LEGACY. Included
 * by panel_test.c after controls_test.h (ct_page_button: LFO on the 808 Kit, panel id 5, button 3) */

static void page_peek_suite(void)
{
    cfg.layout = 1;
    if (!ct_page_button()) {
        check("MODERN Page button: the 808 Kit with LFO a Page button opens its list", 0);
        cfg.layout = 0;
        return;
    }
    tap(BTN_HOME);                                      /* (no list: the peek has nothing under it) */
    later(1500u);
    held_down(5, 500u);
    check("MODERN: LFO held, its list's first page peeks", pg_list_peek && pg_list_btn == 3 && pg_cur_dev == 1 && pg_cur_page == 0);
    tap(BTN_HOME);
    check("  HOME while it peeks: the peek ends, back to the page before it, no list, unlit",
          !pg_list_peek && pg_list_btn < 0 && pg_cur_dev == ct_pre_dev && pg_cur_page == ct_pre_pg && trail_n == 0
          && !(eng_buttons_get() >> 3 & 1u));
    later(500u);
    check("  still held: it does not peek again", !pg_list_peek && pg_list_btn < 0 && pg_cur_dev == ct_pre_dev);
    held_up(5);
    check("  let go: nothing more, no list opened", !pg_list_peek && pg_list_btn < 0 && pg_cur_dev == ct_pre_dev
          && pg_cur_page == ct_pre_pg && trail_n == 0);

    tap(5);                                             /* (the list on its second page: the peek has it under it) */
    later(1500u);
    tap(5);
    later(1500u);
    held_down(5, 500u);
    check("MODERN: LFO held over its list on page 2: the first page peeks", pg_list_peek && pg_cur_dev == 1 && pg_cur_page == 0);
    tap(BTN_HOME);
    check("  HOME while it peeks: back to the list on page 2, its step still on the trail, lit",
          !pg_list_peek && pg_list_btn == 3 && pg_list_step == 1 && pg_cur_dev == 1 && pg_cur_page == 1 && trail_n == 1
          && (eng_buttons_get() >> 3 & 1u));
    later(500u);
    held_up(5);
    check("  let go: the list stays on page 2 (no step, no peek)", !pg_list_peek && pg_list_btn == 3 && pg_list_step == 1
          && pg_cur_dev == 1 && pg_cur_page == 1);

    enc(0, 1);
    check("MODERN: SELECT with LFO's list open closes the list, unlit, and moves the device (from the 808 kit card)",
          pg_list_btn < 0 && !(eng_buttons_get() >> 3 & 1u) && pg_cur_dev != 1);
    cfg.layout = 0;
    ct_reset();
}
