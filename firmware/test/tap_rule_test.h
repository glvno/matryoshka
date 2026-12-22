/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's tap rule (D-2041, the owner's cancel rule made uniform): a button's or a key's own job happens on its release
 * only after a tap. Anything else pressed or turned while it is down, or a hold until its layer's moment (0.6 s), whether
 * a layer shows there or not, and letting go does nothing. One case per kind of mark: the buttons whose mark ends with
 * their release (SEQ, REC), with their next press (SAVE, ENV, GLO), at every press (HOME, PLAY), OCT's, FX's fill, a
 * Page button, and the keys (a drum step, a SONG entry), with the exceptions kept (a second step key, step record's
 * keys). From build/design/triage/consistency (findings 4, 5 and 8). Included by panel_test.c after ask_test.h */

/* the song shown, as one number: its entries and length */
static uint32_t tr_song(void)
{
    uint32_t k, s = (uint32_t)song_len();
    for (k = 0; k < 16u; k++)
        s = s * 31u + (uint32_t)eng_song_get(song_sel, k);
    return s;
}

/* step k of the drum grid's selected row on */
static int tr_on(uint32_t k)
{
    return eng_steps_note((uint32_t)seq_module(), k, seq_grid_note(seq_map(), seq_row)) != 0u;
}

/* A press first seen by knobs_poll, not yet taken by buttons_poll. */
static void tr_pending_tap(uint32_t id)
{
    later(HL_VIEW_MS + 100u);
    panel_held |= 1u << id;
    panel_scan_status(1u << id);
    ct_down(id);
    later(80u);
    ct_up(id);
}

static void tap_rule_suite(void)
{
    uint32_t n0, s0, W, W2;
    int run, oct0, ok;
    cfg.layout = 1;

    if (ct_enter(HS_DEVICE, 2)) {
        tr_pending_tap(BTN_SEQ);
        check("MODERN: SEQ first seen between polls still opens STEPS after idle", page == PAGE_SEQ);
        tap(BTN_ENV);
        seq_arm_set(mset_none());
        tr_pending_tap(BTN_REC);
        check("MODERN: REC first seen between polls starts on TRACKS and reports no armed track",
              page == PAGE_ENV && seq_rec && eng_transport_running() && !E.trk_rec && !strcmp(msg_text, MSG_REC_NO_TRACK_M));
        ct_reset();
    } else
        check("MODERN: idle tap fixture loads", 0);

    /* a knob turned while a button is held: the button's release does nothing of its own */
    if (ct_enter(HS_DRUM, 0)) {
        held_down(BTN_SEQ, 40u);
        enc(1, 1);
        held_up(BTN_SEQ);
        later(100u);
        check("MODERN tap rule: SEQ held, ALGO turned within 0.6 s, SEQ let go: STEPS stays (no SONG)", page == PAGE_SEQ);
        held_down(BTN_HOME, 40u);
        enc(1, 1);
        held_up(BTN_HOME);
        later(100u);
        check("  HOME held, ALGO turned, HOME let go: STEPS stays (HOME used)", page == PAGE_SEQ);
        held_down(BTN_ENV, 40u);
        enc(1, 1);
        held_up(BTN_ENV);
        later(100u);
        check("  ENV held, ALGO turned, ENV let go: STEPS stays (no TRACKS)", page == PAGE_SEQ);
        n0 = saved;
        held_down(BTN_SAVE, 40u);
        enc(1, 1);
        held_up(BTN_SAVE);
        later(100u);
        check("  SAVE held, ALGO turned, SAVE let go: nothing saved", saved == n0);
        tap(BTN_SAVE);
        later(100u);
        check("  SAVE tapped: saved", saved == n0 + 1u);
        oct0 = octave;
        held_down(BTN_OCT_DOWN, 40u);
        tap(BTN_SEL);
        held_up(BTN_OCT_DOWN);
        later(100u);
        check("  OCT- held, SEL tapped, OCT- let go: the octave stays (another button)", octave == oct0);
        held_down(BTN_GLO, 40u);
        ct_key(ct_black(0), 1);
        ct_key(ct_black(0), 0);
        held_up(BTN_GLO);
        later(100u);
        check("  GLO held, a black key, GLO let go: the settings stay shut (a key)", page == PAGE_SEQ);
        held_down(BTN_PLAY, 40u);
        held_down(BTN_ACC, 40u);
        ok = seq_fill == 1u;
        enc(1, 1);
        held_up(BTN_ACC);
        later(100u);
        check("  PLAY + FX, ALGO turned, FX let go: the fill ends, not latched", ok && seq_fill == 0u);
        tap(BTN_ACC);
        held_up(BTN_PLAY);
        later(100u);
        check("  a fresh FX tap under PLAY latches the fill without starting playback", seq_fill == 2u && !eng_transport_running());
        ct_reset();
    } else
        check("MODERN tap rule: the drum grid opens", 0);

    if (ct_enter(HS_DRUM, 0)) {
        W = ct_white(CT_STEP);
        W2 = ct_white(CT_STEP + 1);
        ct_down(BTN_LFO);
        ct_key(W2, 1);
        ct_up(BTN_LFO);
        ct_key(W, 1);
        enc(2, 1);
        ct_key(W2, 0);
        check("MODERN: releasing the destination key keeps the moved hit under the original finger",
              seq_held == CT_STEP + 1 && tr_on(CT_STEP + 1) && !tr_on(CT_STEP));
        ct_key(W, 0);
        check("  releasing the original key ends the hold without toggling the hit", seq_held < 0 && tr_on(CT_STEP + 1));
        ct_reset();
    }

    /* held its layer's moment and let go: nothing, where no layer shows too (finding 8) */
    if (ct_enter(HS_ROLL, 0)) {
        n0 = saved;
        held_down(BTN_SAVE, HL_VIEW_MS + 200u);
        held_up(BTN_SAVE);
        later(100u);
        check("MODERN tap rule: SAVE held 0.8 s on the piano roll (no layer there): nothing saved", saved == n0);
    }
    if (ct_enter(HS_STEP, 0)) {
        run = eng_transport_running();
        n0 = saved;
        held_down(BTN_PLAY, HL_VIEW_MS + 200u);
        held_up(BTN_PLAY);
        later(100u);
        held_down(BTN_SAVE, HL_VIEW_MS + 200u);
        held_up(BTN_SAVE);
        later(100u);
        check("MODERN tap rule: PLAY and SAVE held 0.8 s in step record: the transport as it was, nothing saved",
              eng_transport_running() == run && !seq_rec && saved == n0 && sr_on);
        s0 = sr_k;
        W = ct_white(0);
        ct_key(W, 1);
        later(HL_VIEW_MS + 200u);
        ct_key(W, 0);
        later(100u);
        check("  a key held 0.8 s in step record still writes its note and moves the cursor on (D-2031, playing)", sr_k != s0);
    }
    if (ct_enter(HS_MENU, 0)) {
        run = eng_transport_running();
        held_down(BTN_PLAY, HL_VIEW_MS + 200u);
        held_up(BTN_PLAY);
        later(100u);
        held_down(BTN_REC, HL_VIEW_MS + 200u);
        held_up(BTN_REC);
        later(100u);
        check("MODERN tap rule: PLAY and REC held 0.8 s in the settings: the transport as it was, no take",
              eng_transport_running() == run && !seq_rec && page == PAGE_MENU);
        ct_reset();
    }
    if (ct_enter(HS_DEVICE, 0)) {
        held_down(BTN_REC, HL_VIEW_MS + 200u);
        held_up(BTN_REC);
        later(100u);
        check("MODERN tap rule: REC held 0.8 s on a device page: no take, the transport stopped", !seq_rec && !eng_transport_running());
        ct_reset();
    }

    ok = ct_page_button();
    held_down(BTN_LFO, HL_VIEW_MS + 40u);
    enc(3, 1);
    held_up(BTN_LFO);
    later(100u);
    check("MODERN: a patch's LFO page assignment cannot open a list or move focus on tap or hold",
          ok && pg_list_btn < 0 && !pg_list_peek && pg_cur_dev == ct_pre_dev && pg_cur_page == ct_pre_pg);
    ct_reset();

    /* SAVE CHANGES? answered while another button is held (the feedback audit's finding 5): the button that answered and
     * the one held do nothing of their own when let go */
    if (ct_enter(HS_DRUM, 0)) {
        m1_edited = 1;
        cfg.ask_off = 0;
        ask_turn_modern(1);
        ok = help_on == HELP_ASK && on_screen(MSG_ASK_TITLE);
        held_down(BTN_SEQ, 40u);
        tap(BTN_REC);
        later(20u);
        check("  SAVE CHANGES? answered while SEQ is held: the card's picture goes at once, not at SEQ's release",
              ok && !help_on && !on_screen(MSG_ASK_TITLE));
        held_up(BTN_SEQ);
        later(100u);
        check("MODERN tap rule: SAVE CHANGES? up, SEQ held, REC answers (don't save), SEQ let go: the card gone, no SONG, "
              "no step record", ok && !help_on && page == PAGE_SEQ && !sr_on);
        m1_edited = 1;
        ask_turn_modern(1);
        ok = help_on == HELP_ASK;
        n0 = saved;
        tap(BTN_SAVE);
        later(100u);
        check("  SAVE CHANGES? answered SAVE: saved once, SAVE's release saves nothing more", ok && !help_on && saved == n0 + 1u);
        m1_edited = 1;
        ask_turn_modern(1);
        ok = help_on == HELP_ASK;
        held_down(BTN_GLO, 40u);
        tap(BTN_HOME);
        later(20u);
        check("  SAVE CHANGES? cancelled while GLO is held: the card's picture goes at once",
              help_on == 0 && !on_screen(MSG_ASK_TITLE));
        held_up(BTN_GLO);
        later(100u);
        check("  SAVE CHANGES? up, GLO held, HOME tapped (cancel), GLO let go: the card gone, the settings stay shut",
              ok && !help_on && page == PAGE_SEQ);
        m1_edited = 0;
        ct_reset();
    }

    /* a selected step on the piano roll (D-2008): a key held 0.8 s adds nothing when let go */
    if (ct_load("BASIC POLY") == 0) {
        int mod;
        uint32_t k = (uint32_t)CT_STEP, m = ct_white(5), q;
        static const uint32_t none[1];
        ct_seq(0, 0, 1);
        mod = seq_module();
        octave = 0;
        q = 53u + m;
        (void)eng_steps_set_notes((uint32_t)mod, none, 0);
        seq_sync(mod);
        later(100u);
        held_down(BTN_SEL, 50u);
        ct_key(ct_white((int)k), 1);
        ct_key(ct_white((int)k), 0);
        held_up(BTN_SEL);
        later(100u);
        ok = hand_on();
        ct_key(m, 1);
        later(HL_VIEW_MS + 200u);
        ct_key(m, 0);
        later(100u);
        check("MODERN tap rule: a key held 0.8 s on a selected roll step, let go: no note added", ok && hand_on()
              && !eng_steps_note((uint32_t)mod, k, q));
        ct_key(m, 1);
        ct_key(m, 0);
        later(100u);
        check("  the key tapped: its note added", eng_steps_note((uint32_t)mod, k, q) != 0u);
        tap(BTN_HOME);
        later(NUDGE_MS + 100u);
        ct_reset();
    }

    /* the keys: a drum step and a SONG entry switch on a tap only (finding 5) */
    if (ct_enter(HS_DRUM, 0)) {
        int a0, b0;
        W = ct_white(2);
        W2 = ct_white(5);
        a0 = tr_on(2u);
        ct_key(W, 1);
        later(HL_VIEW_MS + 200u);
        ct_key(W, 0);
        later(100u);
        check("MODERN tap rule: a drum step held 0.8 s to look at it, let go: not switched", tr_on(2u) == a0);
        ct_key(W, 1);
        tap(BTN_PLAY);
        run = eng_transport_running();
        ct_key(W, 0);
        later(100u);
        check("  a drum step held, PLAY tapped to hear it, the step let go: the music starts, the step not switched",
              run && tr_on(2u) == a0);
        tap(BTN_PLAY);
        later(100u);
        ct_key(W, 1);
        ct_key(W, 0);
        later(100u);
        check("  a drum step tapped: switched", tr_on(2u) != a0);
        a0 = tr_on(2u);
        b0 = tr_on(5u);
        ct_key(W, 1);
        ct_key(W2, 1);
        ct_key(W, 0);
        ct_key(W2, 0);
        later(100u);
        check("  two step keys rolled (the second pressed before the first is let go): both switched (the owner's 1.9.0 check)",
              tr_on(2u) != a0 && tr_on(5u) != b0);
        ct_reset();
    }
    if (ct_enter(HS_SONG, 0)) {
        W = ct_white(0);
        s0 = tr_song();
        ct_key(W, 1);
        later(HL_VIEW_MS + 200u);
        ct_key(W, 0);
        later(100u);
        check("MODERN tap rule: a SONG entry held 0.8 s, let go: the song unchanged", tr_song() == s0);
        ct_key(W, 1);
        ct_key(ct_black(1), 1);
        ct_key(ct_black(1), 0);
        ct_key(W, 0);
        later(100u);
        check("  a SONG entry held, a black key pressed meanwhile, the entry let go: the song unchanged", tr_song() == s0);
        ct_key(W, 1);
        ct_key(W, 0);
        later(100u);
        check("  a SONG entry tapped: switched", tr_song() != s0);
        ct_reset();
    }
    cfg.layout = 0;
}
