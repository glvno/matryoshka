/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Installed sounds, not rebuilt fixtures: a numbered device must still reach the factory signal or processor. */
static uint32_t fxc_dev(int type, int single);

static int candidate_gate(const char *name, int fx_first)
{
    uint32_t key = ct_black(0), gate = 1u << (FM1_O_EDIT - FM1_O_FX), before, home;
    int ok;
    if (ct_load_factory(name))
        return 0;
    before = eng_buttons_get();
    home = pg_cur_dev;
    ct_down(BTN_EDIT);
    ok = !(eng_buttons_get() & gate);
    ct_up(BTN_EDIT);
    ct_down(BTN_ACC);
    ct_key(key, 1);
    later(700);
    ok &= eng_buttons_get() == (before | gate) && !key_sounding;
    if (fx_first) {
        ct_up(BTN_ACC);
        ok &= eng_buttons_get() == before;
        ct_key(key, 0);
    } else {
        ct_key(key, 0);
        ok &= eng_buttons_get() == before;
        ct_up(BTN_ACC);
    }
    return ok && pg_cur_dev == home && !page && eng_buttons_get() == before;
}

static int candidate_processor(const char *name, int type)
{
    uint32_t d, home, m, k, i, at;
    int off, ok;
    if (ct_load_factory(name) || (d = fxc_dev(type, 1)) >= pg_ndev)
        return 0;
    home = pg_cur_dev;
    m = (uint32_t)pg_dev[d].module;
    off = eng_bypass(m);
    k = ct_black((int)(d % 8u));
    ct_down(BTN_ACC);
    for (i = 0; i < d / 8u; i++)
        tap(BTN_OCT_UP);
    ct_key(k, 1);
    ct_key(k, 0);
    ct_up(BTN_ACC);
    ok = eng_bypass(m) != off && !key_sounding && !page && pg_cur_dev == home;
    /* SAVE takes the running binary, not a transient switch in the engine. */
    for (i = 0, at = eng_records_at(pv_bin, pv_len); i < m; i++)
        at += eng_rec_size(pv_bin, at);
    return ok && (pv_bin[at] >> 7) != off;
}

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
    /* Performance owns other buttons until ARP is released, even if a palette key opens a card. */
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
    check("MODERN: Sallen 20 SWITCH follows FX + Main until the key comes up, not EDIT", candidate_gate("SALLEN 20", 0));
    check("MODERN: Canvas PULSER ends when FX comes up before Main's key", candidate_gate("CANVAS", 1));
    check("MODERN: FX switches the numbered Arpeggiator and keeps the page", candidate_processor("SILVER BOX", T_ARP));
    check("MODERN: FX switches the numbered Harmonizer and keeps the page", candidate_processor("SILVER BOX", T_HARM));
    check("MODERN: FX switches SC OUT and keeps the page", candidate_processor("808 KIT", T_NOUT));
    performance_suite();
    ct_reset();
    cfg.layout = 0;
}
