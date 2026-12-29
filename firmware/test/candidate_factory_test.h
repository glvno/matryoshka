/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Installed sounds: performance switches belong to ARP, not to the effects list. */
static void performance_suite(void)
{
    int ok = ct_performance(HS_DRUM);
    ct_down(BTN_ARP);
    later(HL_VIEW_MS + 100u);
    uint32_t kit = perf_target[PF_ARP];
    held_snap("perf-kit");
    ct_key(ct_black(2), 1);
    ct_key(ct_black(2), 0);
    ok &= on_screen("3 SC OUT ON") && on_screen("2 HARM -") && on_screen("4 DUCK -");
    enc(0, 1);
    later(100);
    uint32_t pad = perf_target[PF_ARP];
    ok &= on_screen("3 SC OUT -") && on_screen("2 HARM OFF") && on_screen("4 DUCK OFF");
    for (int i = 0; i < 4; i++) {
        ct_key(ct_black(i), 1);
        ct_key(ct_black(i), 0);
    }
    later(100);
    held_snap("perf-pad");
    check("ARP: switch only this instrument's arpeggiator, harmony, kick sender and ducking", ok
        && kit != pad && eng_bypass(kit) && !eng_bypass(pad)
        && on_screen("2 HARM ON") && on_screen("4 DUCK ON"));
    if (pad < (uint32_t)eng_nmodules()) {
        ok = 1;
        for (uint32_t j = 0; j < 4; j++) {
            int32_t before = eng_get_param(pad, j);
            enc(j + 2, 1);
            blocks(20);
            ok &= eng_get_param(pad, j) != before;
        }
        check("ARP: K1 to K4 change mode, rate, octaves and gate", ok);
    }
    ct_down(BTN_HOME);
    ct_up(BTN_ARP);
    ct_up(BTN_HOME);
    check("ARP: HOME cannot lock the panel or leave the kit, even released last",
          !perf_stage && !lay_lock_bit && page == PAGE_SEQ && seq_map() >= 0);
#ifdef MT_CONTROLS
    tap(BTN_HOME);
    ct_down(BTN_ACC);
    later(HL_VIEW_MS + 100u);
    ok = !on_screen_whole("SC OUT") && !on_screen_whole("ARPEGGIATOR") && !on_screen_whole("COMPRESSOR");
    ct_up(BTN_ACC);
    ct_pick_track(1);
    ct_down(BTN_ACC);
    later(HL_VIEW_MS + 100u);
    ok &= !on_screen_whole("HARMONIZER") && !on_screen_whole("ARPEGGIATOR") && on_screen_whole("COMPRESSOR");
    ct_up(BTN_ACC);
    check("FX lists the pad compressor, not performance controls, without changing either ARP",
          ok && !page && seq_trk == 1u && !eng_bypass(pad) && eng_bypass(kit));
#endif
    for (int first = 0; first < 2; first++) {
        ok = !ct_load_factory(first ? "CANVAS" : "SALLEN 20");
        uint32_t before = eng_buttons_get();
        ct_down(BTN_ARP);
        ct_key(ct_black(4), 1);
        ok &= eng_buttons_get() != before;
        if (first) ct_up(BTN_ARP); else ct_key(ct_black(4), 0);
        ok &= eng_buttons_get() == before;
        if (first) ct_key(ct_black(4), 0); else ct_up(BTN_ARP);
        check(first ? "ARP up ends Canvas PULSER" : "Black 5 up ends Sallen SWITCH",
              ok && eng_buttons_get() == before && !key_sounding);
    }
    /* A card takes over even if ARP comes up before the next display pass. */
    for (uint32_t card = HELP_SHEET; card <= HELP_ASK; card++) {
        ct_performance(HS_DRUM);
        ct_down(BTN_ARP);
        help_open(card);
        ct_up(BTN_ARP);
        check("ARP released under a card closes performance and preserves the card", !perf_stage && help_on == card);
        help_close();
    }
    /* A moved selection belongs to its original key, in either direction, not the destination key. */
    for (int dir = -1; dir <= 1; dir += 2) {
        ct_load("808 KIT");
        ct_seq(0, 0, 1);
        int mod = seq_module();
        eng_steps_toggle(mod, CT_STEP, seq_grid_note(seq_map(), seq_row), STEP_VEL);
        uint32_t owner = ct_white(CT_STEP), other = ct_white(CT_STEP + dir);
        ct_down(BTN_LFO);
        ct_key(other, 1);
        ct_up(BTN_LFO);
        ct_key(owner, 1);
        enc(2, dir);
        int moved = seq_held;
        ct_key(other, 0);
        check("releasing a move's destination key preserves the held step", moved == CT_STEP + dir && seq_held == moved);
        ct_key(owner, 0);
        check("releasing a moved step's owner ends its hold", seq_held < 0);
    }
    ok = !ct_load_factory("SILVER BOX");
    int m = eng_find(T_ARP);
    tap(BTN_ARP);
    check("ARP tap switches Silver Box on without opening another page",
          ok && m >= 0 && !eng_bypass((uint32_t)m) && !page && !strcmp(msg_text, "ARP ON"));
}
static void candidate_factory_suite(void)
{
    cfg.layout = 1;
    performance_suite();
    ct_reset();
    cfg.layout = 0;
}
