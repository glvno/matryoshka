/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN: the feedback audit's fixes (build/design/triage/feedback-audit, the owner's rulings of 2026-12-20): what a control
 * changes or refuses shows on the screen or the lights. Included by panel_test.c after ask_test.h */

/* the MODERN drum grid of the 808 Kit, its first track */
static int fb_grid(void)
{
    cfg.layout = 1;
    if (ct_load("808 KIT"))
        return 0;
    ct_seq(0, 0, 0);
    later(NUDGE_MS + 100u);
    return page == PAGE_SEQ && seq_map() >= 0;
}
static void fb_done(void)
{
    cfg.layout = 0;
    ct_reset();
}

/* ruling 3: FX's light while its fill plays */
static void fb_fill_suite(void)
{
    int on;
    if (!fb_grid()) {
        check("MODERN fill light: the 808 Kit's grid", 0);
        return;
    }
    held_down(BTN_PLAY, 50u);
    held_down(BTN_ACC, 50u);
    on = eng_fill_on() == 1 && (panel_lights() & 1u);
    held_up(BTN_PLAY);
    later(1000u);
    on &= eng_fill_on() == 1 && (panel_lights() & 1u);
    held_up(BTN_ACC);
    later(50u);
    check("MODERN STEPS: PLAY + FX lights FX immediately and past PLAY's release; a long FX hold ends with its light",
          on && !eng_fill_on() && !(panel_lights() & 1u) && !eng_transport_running());
    fb_done();
}

/* ruling 5: OCT under a held verb turns its keys' page, shown on the OCT lights as a kit's bank is (D-1495) */
static void fb_keys_page_suite(void)
{
    int on;
    if (!fb_grid()) {
        check("MODERN keys page: the 808 Kit's grid", 0);
        return;
    }
    held_down(BTN_SEL, 50u);
    held_down(BTN_OCT_UP, 50u);
    on = g1s.verb_pg == 1u && (host_led_mask(fm1_led_dim, 0) >> BTN_OCT_UP & 1u);
    held_up(BTN_OCT_UP);
    held_up(BTN_SEL);
    later(50u);
    check("MODERN: SEL held + OCT+ turns its keys to the next page, OCT+ glowing; SEL let go, the light goes with the page",
          on && g1s.verb_pg == 0u && !(host_led_mask(fm1_led_dim, 0) >> BTN_OCT_UP & 1u));
    fb_done();
}

/* ruling 1: PLAY + a black key mutes, the header's first section says so (D-1976) */
static void fb_mute_suite(void)
{
    int ok;
    if (!fb_grid()) {
        check("MODERN mute: the 808 Kit's grid", 0);
        return;
    }
    held_down(BTN_PLAY, 50u);
    enc(0, 1);
    panel_keys(1u << 1);
    loop();
    panel_keys(0);
    loop();
    ok = rows_any(seq_module()) && msg_head == 2u && strstr(msg_text, " MUTED") && on_screen(msg_text);
    held_up(BTN_PLAY);
    check("MODERN drum grid: PLAY held, used, + black key 1 mutes its row; the header's first section names it MUTED, dim",
          ok);
    later(1500u);
    check("  1.2 s on, the header is the page's again", !msg_until && !on_screen(" MUTED") && !fb_stale());
    ui_note("SNARE SOLO OFF", 0);
    check("MODERN: the full solo status fits even beside a long pattern range", on_screen("SNARE SOLO OFF"));
    later(1500u);
    check("  the pattern range returns intact", on_screen("PATTERN 1: 1-16") && !fb_stale());
    fb_done();
}

/* ruling 2: GLO + a knob opens GLO's bar, whatever came first */
static void fb_glo_suite(void)
{
    if (!fb_grid()) {
        check("MODERN GLO: the 808 Kit's grid", 0);
        return;
    }
    tap(BTN_ENV);                                   /* (TRACKS) */
    later(NUDGE_MS + 100u);
    held_down(BTN_GLO, 50u);
    held_down(BTN_REC, 50u);
    enc(3, 1);
    later(50u);
    check("MODERN TRACKS: GLO held, REC held with it, K2 turned: GLO's bar shows the setting", page == PAGE_ENV
          && hl_b == HL_GLO && (hl_side & HL_BAR));
    held_up(BTN_REC);
    held_up(BTN_GLO);
    later(50u);
    check("  GLO let go: the bar closes", hl_b == HL_NONE);
    fb_done();
}

/* ruling 4: a locked layer covers K4's cap: the header says the new value */
static void fb_covered_suite(void)
{
    if (!fb_grid()) {
        check("MODERN covered cap: the 808 Kit's grid", 0);
        return;
    }
    held_down(BTN_SEQ, 700u);
    held_down(BTN_HOME, 50u);
    held_up(BTN_HOME);
    held_up(BTN_SEQ);
    later(100u);
    panel_held &= ~lay_lock_bit;                    /* (main.c knobs_poll: the hardware's buttons, the locked one up) */
    enc(5, 1);
    later(50u);
    check("MODERN STEPS, SEQ's layer locked over the knob row's right: K4 says GATE and its value in the header",
          lay_lock_bit && msg_until && !strncmp(msg_text, "GATE ", 5));
    fb_done();
}

/* ruling 6: refusals that say where to go, once a gesture */
static void fb_refuse_suite(void)
{
    if (!fb_grid()) {
        check("MODERN refusals: the 808 Kit's grid", 0);
        return;
    }
    tap(BTN_ACC);
    check("MODERN STEPS: FX says FX: ON A DEVICE PAGE", msg_until && !strcmp(msg_text, MSG_FX_WHERE_M));
    later(2000u);
    tap(BTN_LFO);
    check("  LFO says LFO: WHILE RECORDING", msg_until && !strcmp(msg_text, MSG_LFO_WHERE_M));
    later(2000u);
    tap(BTN_SEQ);                                   /* (SONG) */
    later(NUDGE_MS + 100u);
    enc(5, 1);
    check("MODERN SONG: K4 under BARS says BARS IS THE SONG'S LENGTH", page == PAGE_SONG && msg_until
          && !strcmp(msg_text, MSG_BARS_M));
    {
        uint32_t until = msg_until;
        later(100u);
        enc(5, 1);
        check("  turned on, the same words stay as they are, not drawn again", msg_until == until);
    }
    fb_done();
}

/* ruling 9 (D-2042): a message ends when what it covers changes: undo's on SONG, then PRESET's new song */
static void fb_msg_end_suite(void)
{
    if (!fb_grid()) {
        check("MODERN message end: the 808 Kit's grid", 0);
        return;
    }
    tap(BTN_SEQ);                                   /* (SONG) */
    later(NUDGE_MS + 100u);
    panel_keys(1u << 0);
    loop();
    panel_keys(0);
    later(100u);
    held_down(BTN_EDIT, 50u);
    held_down(BTN_OCT_DOWN, 50u);
    held_up(BTN_OCT_DOWN);
    held_up(BTN_EDIT);
    later(50u);
    check("MODERN SONG: an entry added, EDIT + OCT- says UNDONE", page == PAGE_SONG && msg_until
          && !strcmp(msg_text, MSG_UNDONE_M));
    enc(6, 1);
    later(50u);
    check("  PRESET shows the next song: the message ends, the header names SONG 2 at once", !msg_until
          && on_screen("SONG 2") && !fb_stale());
    fb_done();
}

/* ruling 7: SAVE CHANGES? on a drum grid says the black keys still play */
static void fb_ask_suite(void)
{
    if (!fb_grid()) {
        check("MODERN SAVE CHANGES?: the 808 Kit's grid", 0);
        return;
    }
    m1_edited = 1;
    ask_turn_modern(1);
    check("MODERN drum grid: SAVE CHANGES? ends THE BLACK KEYS STILL PLAY", help_on == HELP_ASK
          && on_screen(MSG_ASK_BLACK_M));
    m1_edited = 0;
    fb_done();
}

static void feedback_suite(void)
{
    fb_fill_suite();
    fb_keys_page_suite();
    fb_mute_suite();
    fb_glo_suite();
    fb_covered_suite();
    fb_refuse_suite();
    fb_msg_end_suite();
    fb_ask_suite();
}
