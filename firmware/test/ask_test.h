/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* #1931, part of panel_test.c (its helpers and pal_panel_test.h's): Save changes? and the edited dot. A patch change
 * made on the panel (HOME + PRESET, PRESET in the menu, a palette tap) asks first while the patch has changes that are
 * not saved: SAVE saves and goes on, REC goes on, HOME cancels; the keys and PLAY work under the card, every other
 * control does nothing, and more PRESET turns never answer it. With no unsaved changes, under the editor's Live, a scene
 * of the patch playing or a cancel, nothing asks; another load closes the card. The edited dot follows m1_edited on the
 * device page's footer, the menu's and the SEQ page's top bar (the sandbox page's: the sandbox suite). */

/* NEXT: as the card names PRESET's next slot d (preset_peek) into out (48 bytes) */
static const char *ask_next(int32_t d, char *out)
{
    char nm[PAL_PJOIN + 1u];
    uint32_t s = preset_peek(d, nm), i;
    for (i = 0; nm[i]; i++)
        nm[i] = nm[i] >= 'a' && nm[i] <= 'z' ? (char)(nm[i] - 32) : nm[i];
    snprintf(out, 48, MSG_PAL_NEXT "%02u %s", s + 1u, nm);
    return out;
}
/* HOME held + PRESET, as patch_enc, then a pass of the loop (the card drawn) */
static void ask_turn(int32_t d)
{
    patch_enc(d);
    loop();
}

/* MODERN's patch change: ENV held + PRESET (D-1934) */
static void ask_turn_modern(int32_t d)
{
    panel_held |= 1u << BTN_ENV;
    panel_edges(1u << BTN_ENV, 0);
    enc(6, d);
    panel_held &= ~(1u << BTN_ENV);
    panel_edges(0, 1u << BTN_ENV);
    loop();
}

/* ENV released first leaves a palette tap waiting for black key 1 to come up. */
static void ask_arp_down(void)
{
    m1_edited = 1;
    pal_requests = 0;
    ct_down(BTN_ENV);
    ct_key(ct_black(0), 1);
    ct_up(BTN_ENV);
    ct_down(BTN_ARP);
}

static void ask_arp_suite(void)
{
    pt_palette();
    check("(Save changes?: Silver Box loads)", !ct_load_factory("SILVER BOX"));
    int arp = eng_find(T_ARP);
    for (int shown = 0; shown < 2; shown++) {
        const uint32_t answers[] = {BTN_HOME, BTN_SAVE, BTN_REC};
        for (int i = 0; i < 3; i++) {
            uint32_t answer = answers[i];
            int before = saved;
            ask_arp_down();
            if (shown)
                later(HL_VIEW_MS + 1u);
            check("ARP has Silver Box's arpeggiator, still bypassed", arp >= 0 && perf_target[PF_ARP] == arp
                  && eng_bypass((uint32_t)arp) && (shown ? on_screen("PERFORMANCE") : perf_stage == 1u));
            ct_key(ct_black(0), 0);
            check(shown ? "Save changes? replaces PERFORMANCE" : "Save changes? cancels the pending ARP tap",
                  !perf_stage && help_on == HELP_ASK && on_screen(MSG_ASK_TITLE) && !pal_requests);
            if (answer == BTN_HOME) {
                ct_up(BTN_ARP);
                check("ARP released: the question stays", help_on == HELP_ASK && !pal_requests);
                tap(BTN_HOME);
                check("HOME cancels the palette tap", !help_on && !pal_requests && m1_edited);
            } else {
                tap(answer);
                check(answer == BTN_SAVE ? "SAVE answers with ARP still held" : "REC answers with ARP still held",
                      !help_on && pal_requests == 1 && pal_req_pos == 0u);
                ct_up(BTN_ARP);
            }
            check("No ARP toggle, extra save, switch or recording on release",
                  arp >= 0 && eng_bypass((uint32_t)arp) && saved == before + (answer == BTN_SAVE)
                  && pal_requests == (answer != BTN_HOME) && !seq_rec && !perf_stage);
            if (help_on)
                help_close();
        }
    }

    check("(Save changes?: Canvas loads)", !ct_load_factory("CANVAS"));
    tap(BTN_HOME);
    uint32_t buttons = eng_buttons_get();
    ask_arp_down();
    ct_key(ct_black(4), 1);
    check("ARP + black key 5 holds PULSER", eng_buttons_get() != buttons);
    ct_down(BTN_HOME);
    ct_key(ct_black(0), 0);
    check("Save changes? ends PULSER before either release", help_on == HELP_ASK && !perf_stage && eng_buttons_get() == buttons);
    ct_up(BTN_ARP);
    ct_up(BTN_HOME);
    check("HOME pressed under ARP cannot cancel on release", help_on == HELP_ASK);
    tap(BTN_HOME);
    ct_key(ct_black(4), 0);
    check("A fresh HOME cancels; black key 5 stays silent", !help_on && !pal_requests && !key_sounding && eng_buttons_get() == buttons);
}

static void ask_suite(void)
{
    uint32_t k3 = pt_black(2), dev, pgi, i;
    int sv, sv_saved, from, pn;
    char next[48];
    foot_t f;
    while (page != 0u && trail_n)
        tap(BTN_HOME);
    if (eng_transport_running())
        tap(BTN_PLAY);
    if (help_on)
        help_close();
    bank_mask = ((uint64_t)1 << N_PRESETS) - 1u;
    check("(Save changes?: ORACLE V loads)", load("ORACLE V") == 0);
    cur_preset = preset_at("ORACLE V");
    pv_gen++;
    page = 0;
    trail_n = 0;
    octave = 0;
    eng_arm_mask(s64(0));
    screen_idle();
    later(2000);

    /* no unsaved changes: PRESET steps as before, no dot */
    sv = presets_stepped;
    ask_turn(1);
    check("HOME + PRESET with no unsaved changes: the next patch at once, no card", presets_stepped == sv + 1
          && help_on != HELP_ASK);
    check("  no edited dot in the footer", (foot_layout(&f), f.a[0] != ED_DOT[0]) && !on_screen("EDITED"));

    /* unsaved changes: the dot, then the card; nothing loads */
    m1_edited = 1;
    ui_dirty = 2;
    loop();
    check("unsaved changes: the edited dot before the footer's name", (foot_layout(&f), f.a[0] == ED_DOT[0])
          && on_screen("EDITED "));
    dev = pg_cur_dev;
    pgi = pg_cur_page;
    sv = presets_stepped;
    ask_turn(1);
    check("HOME + PRESET with unsaved changes: Save changes?, nothing loads", help_on == HELP_ASK && presets_stepped == sv);
    check("  SAVE CHANGES? / ORACLE V HAS CHANGES / THAT ARE NOT SAVED. / NEXT: the slot and its name, the three answers, "
          "THE KEYS STILL PLAY", on_screen(MSG_ASK_TITLE) && on_screen("ORACLE V" MSG_ASK_HAS) && on_screen(MSG_ASK_NOT_SAVED)
          && on_screen(ask_next(1, next)) && on_screen(MSG_ASK_DONT) && on_screen(MSG_ASK_CANCEL) && on_screen(MSG_ASK_KEYS));
    check("  HOME's release after HOME + PRESET: the card stays", help_on == HELP_ASK);

    /* every other control does nothing; PRESET spins never answer it */
    pn = param_now;
    enc(6, 3);
    enc(6, -2);
    ask_turn(4);
    enc(0, 1);
    enc(1, 1);
    enc(2, 2);
    tap(BTN_SEQ);
    tap(BTN_GLO);
    check("PRESET turned on, alone and with HOME, SELECT, ALGO, K1, SEQ and GLO: nothing, the card stays",
          help_on == HELP_ASK && presets_stepped == sv && param_now == pn && page == 0u && pg_cur_dev == dev
          && pg_cur_page == pgi);
    panel_held |= OCT_BTNS;
    panel_edges(OCT_BTNS, 0);
    loop();
    panel_held &= ~OCT_BTNS;
    panel_edges(0, OCT_BTNS);
    loop();
    check("  OCT- + OCT+: no controls sheet over it, the octave kept", help_on == HELP_ASK && octave == 0);
    later(60000);
    check("  a minute later: still open (no time limit)", help_on == HELP_ASK);
    from = mlen;
    pt_key(k3, 1);
    pt_key(k3, 0);
    check("  the keys still play: black key 3's note on and off", pt_noted(from));
    tap(BTN_PLAY);
    check("  PLAY starts the transport under it", eng_transport_running() && help_on == HELP_ASK);
    tap(BTN_PLAY);
    check("  ... and stops it", !eng_transport_running() && help_on == HELP_ASK);

    /* HOME: cancel */
    tap(BTN_HOME);
    check("HOME: Cancel, the card goes, nothing loads, the changes stay, the page stays", !help_on && presets_stepped == sv
          && m1_edited && page == 0u && pg_cur_dev == dev && pg_cur_page == pgi && on_screen("EDITED "));

    /* REC: don't save, the next patch loads; REC's release records nothing */
    ask_turn(1);
    sv_saved = saved;
    preset_loads = 1;
    tap(BTN_REC);
    preset_loads = 0;
    check("REC: Don't Save, the next patch loads without a save", !help_on && presets_stepped == sv + 1 && saved == sv_saved
          && !m1_edited);
    check("  REC's release: no recording, the transport stays stopped", !seq_rec && !eng_transport_running());
    ui_dirty = 2;
    loop();
    check("  the new patch: no edited dot", !on_screen("EDITED"));

    /* SAVE: save, then the previous patch loads */
    m1_edited = 1;
    sv = presets_stepped;
    ask_turn(-1);
    check("HOME + PRESET back: the card names the previous slot", help_on == HELP_ASK && on_screen(ask_next(-1, next)));
    sv_saved = saved;
    tap(BTN_SAVE);
    check("SAVE: saved as SAVE saves, then the previous patch", !help_on && saved == sv_saved + 1 && presets_stepped == sv - 1);

    /* SAVE that fails: nothing loads */
    m1_edited = 1;
    sv = presets_stepped;
    ask_turn(1);
    save_fails = 1;
    sv_saved = saved;
    tap(BTN_SAVE);
    save_fails = 0;
    check("SAVE that fails: the card goes, nothing loads, the changes stay", !help_on && saved == sv_saved + 1
          && presets_stepped == sv && m1_edited);

    /* another load meanwhile (a program change, the editor): the card goes */
    ask_turn(1);
    check("(the card again)", help_on == HELP_ASK);
    load("ORACLE V");
    pv_gen++;
    loop();
    check("another patch loaded under the card (a program change): the card goes, nothing more loads", !help_on
          && presets_stepped == sv);

    /* the editor's Live: never asks */
    m1_edited = 1;
    m1_live(0);
    msg_text[0] = 0;
    ask_turn(1);
    check("HOME + PRESET under the editor's Live with unsaved changes: no card, EDITOR LIVE: PATCH STAYS", !help_on
          && presets_stepped == sv && !strcmp(msg_text, MSG_LIVE_PATCH_STAYS));
    later(LIVE_HOLD_MS + 100u);
    check("(Live lapsed)", !editor_live());

    /* PRESET in the settings menu */
    tap(BTN_GLO);
    check("(the menu)", page == PAGE_MENU);
    m1_edited = 1;
    ui_dirty = 2;
    loop();
    check("the menu's footer: the edited dot", on_screen("EDITED "));
    enc(6, 1);
    check("PRESET in the menu with unsaved changes: Save changes?, nothing loads", help_on == HELP_ASK && presets_stepped == sv);
    tap(BTN_HOME);
    check("  HOME: cancelled, the menu stays", !help_on && page == PAGE_MENU);
    m1_edited = 0;
    enc(6, 1);
    check("PRESET in the menu with no unsaved changes: the next patch", !help_on && presets_stepped == sv + 1);
    tap(BTN_GLO);
    page = 0;
    trail_n = 0;
    screen_idle();
    later(2000);

    /* a palette tap */
    pt_palette();
    m1_edited = 1;
    pal_requests = 0;
    pt_home(1);
    pt_key(k3, 1);
    later(200);
    pt_key(k3, 0);
    check("HOME + black key 3 with unsaved changes: Save changes?, no switch asked", help_on == HELP_ASK && !pal_requests
          && on_screen(MSG_PAL_NEXT "3 SILVER BOX"));
    pt_home(0);
    check("  HOME's release after the key: the card stays", help_on == HELP_ASK);
    tap(BTN_REC);
    check("  REC: palette.c asked for position 3", !help_on && pal_requests == 1 && pal_req_pos == 2u);
    m1_edited = 1;
    pal_requests = 0;
    pal_ix[1].rsv |= PAL_IX_HERE;
    pt_home(1);
    pt_key(pt_black(1), 1);
    pt_key(pt_black(1), 0);
    pt_home(0);
    check("a scene of the patch playing: no card, asked at once", !help_on && pal_requests == 1 && pal_req_pos == 1u);
    pal_ix[1].rsv &= (uint8_t)~PAL_IX_HERE;
    pal_requests = 0;
    pal_next = 2;
    pt_home(1);
    pt_key(k3, 1);
    pt_key(k3, 0);
    pt_home(0);
    check("the waiting position again (a cancel): no card", !help_on && pal_requests == 1 && pal_req_pos == 2u);
    pal_next = PAL_NONE;
    pal_requests = 0;
    msg_text[0] = 0;
    pt_home(1);
    pt_key(pt_black(4), 1);
    pt_key(pt_black(4), 0);
    pt_home(0);
    check("an empty position: its nudge, no card", !help_on && !pal_requests && strstr(msg_text, MSG_PAL_EMPTY));
    screen_idle();
    later(2000);

    /* ASK TO SAVE OFF (D-908): a panel patch change never asks; the patch loads and its changes go */
    cfg.ask_off = 1;
    m1_edited = 1;
    pal_requests = 0;
    pt_home(1);
    pt_key(k3, 1);
    pt_key(k3, 0);
    pt_home(0);
    check("ASK TO SAVE OFF: HOME + black key 3 with unsaved changes, no card, the switch asked at once", !help_on && pal_requests == 1
          && pal_req_pos == 2u);
    m1_edited = 1;
    sv = presets_stepped;
    sv_saved = saved;
    preset_loads = 1;
    ask_turn(1);
    preset_loads = 0;
    check("ASK TO SAVE OFF: HOME + PRESET with unsaved changes, no card, the next patch without a save, its changes gone",
          !help_on && presets_stepped == sv + 1 && saved == sv_saved && !m1_edited);
    tap(BTN_GLO);
    m1_edited = 1;
    enc(6, -1);
    check("ASK TO SAVE OFF: PRESET in the menu with unsaved changes, no card, the patch before", !help_on && page == PAGE_MENU
          && presets_stepped == sv);
    tap(BTN_GLO);
    cfg.ask_off = 0;
    m1_edited = 0;
    page = 0;
    trail_n = 0;
    screen_idle();
    later(2000);

    /* MODERN (the owner's MODERN-only build: the same row and the same skip, D-908 in every layout) */
    cfg.layout = 1;
    cfg.quick = 1;
    help_open(HELP_QUICK);
    sv_saved = saved;
    ct_down(BTN_HOME);
    ct_down(BTN_SAVE);
    ct_up(BTN_SAVE);
    ct_up(BTN_HOME);
    check("MODERN HOME + SAVE: quick start off, no patch save on release, confirmation stays visible",
          !cfg.quick && !help_on && saved == sv_saved && on_screen("QUICK START OFF"));
    cfg.quick = 1;
    menu_pg = MP_PANEL;
    check("MODERN: ASK TO SAVE on K4 of SYSTEM > PANEL", menu_rows_page()->par[3] == MR_ASK);
    cfg.ask_off = 1;
    m1_edited = 1;
    sv = presets_stepped;
    sv_saved = saved;
    preset_loads = 1;
    ask_turn_modern(1);
    preset_loads = 0;
    check("MODERN, ASK TO SAVE OFF: a patch change with unsaved changes, no card, no save, its changes gone",
          !help_on && presets_stepped == sv + 1 && saved == sv_saved && !m1_edited);
    cfg.ask_off = 0;
    m1_edited = 1;
    sv = presets_stepped;
    ask_turn_modern(1);
    check("MODERN, ASK TO SAVE ON: the card again, nothing loads", help_on == HELP_ASK && presets_stepped == sv);
    help_close();
    ask_arp_suite();
    cfg.layout = 0;
    m1_edited = 0;
    page = 0;
    trail_n = 0;
    screen_idle();
    later(2000);

    /* the SEQ page's top bar */
    check("(808 KIT loads)", load("808 KIT") == 0);
    pv_gen++;
    m1_edited = 1;
    tap(BTN_SEQ);
    later(2000);
    check("the SEQ page with unsaved changes: the edited dot at the top bar's left", page == PAGE_SEQ && on_screen("EDITED"));
    for (i = 0; i < 240u * bar_h() && !(fb[i] == C_BG && i % 240u < 16u); i++)
        ;
    check("  drawn at the bar's left in the bar's ink", i < 240u * bar_h());
    m1_edited = 0;
    loop();
    check("  saved: the dot goes, the loop redraws the bar", !on_screen("EDITED"));
    m1_edited = 1;
    loop();
    check("  edited again: the dot again", on_screen("EDITED"));
    m1_edited = 0;
    page = 0;
    trail_n = 0;
    screen_idle();
}
