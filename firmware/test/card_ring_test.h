/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN under a card, track arming and the held step (the statechart spike's agreement run, F1..F5): each a directed
 * path from that run, checked on the FM-1's state. Included by panel_test.c after held_test.h (its helpers, g1_notes) and
 * controls_test.h (ct_enter, ct_key) */

static int card_notes_out(void)
{
    int i, n = 0;
    for (i = 0; i < mlen; i++)
        n += (mlog[i][0] & 0xF0u) == 0x90u;
    return n;
}

static void card_ring_suite(void)
{
    uint32_t B1, W;
    int n0, ok;
    cfg.layout = 1;

    /* F1: OCT under a held verb, then the sheet over it (the OCT pair): the verb let go, its keys play under the sheet (D-245) */
    if (ct_enter(HS_DRUM, 0)) {
        held_down(BTN_SEQ, 50u);
        held_down(BTN_OCT_UP, 50u);                 /* (SEQ's keys to their next page) */
        held_down(BTN_OCT_DOWN, 50u);               /* (the pair: the sheet) */
        ok = help_on == HELP_SHEET;
        held_up(BTN_SEQ);
        held_up(BTN_OCT_DOWN);
        held_up(BTN_OCT_UP);
        mlen = 0;
        ct_key(ct_black(0), 1);
        check("MODERN: SEQ + OCT+ then the OCT pair opens the sheet; SEQ let go, a black key under the sheet plays its note "
              "(the verb's page of keys back to the first)", ok && g1s.verb_pg == 0u && card_notes_out() > 0);
        ct_key(ct_black(0), 0);
        tap(BTN_HOME);
    } else
        check("MODERN under a card: the drum grid opens", 0);

    /* F3: a track armed on TRACKS stays changed just once, whether REC comes up under the sheet or stays down. */
    for (int release = 0; release < 2; release++) {
        if (!ct_enter(HS_ENV, 1)) {
            check("MODERN under a card: TRACKS opens", 0);
            continue;
        }
        B1 = ct_black(0);
        n0 = g1_notes();
        int mod = eng_steps_module(0), armed = seq_mod_armed(mod);
        held_down(BTN_OCT_DOWN, 40u);
        held_down(BTN_REC, 40u);
        ct_key(B1, 1);
        ok = seq_mod_armed(mod) != armed;
        held_down(BTN_OCT_UP, 40u);
        held_up(BTN_OCT_UP);
        held_up(BTN_OCT_DOWN);
        if (release)
            held_up(BTN_REC);
        later(2500u);
        ok &= help_on == HELP_SHEET && g1_notes() == n0;
        tap(BTN_HOME);
        later(2500u);
        if (!release)
            held_up(BTN_REC);
        ct_key(B1, 0);
        check(release ? "MODERN: REC released under the sheet leaves the one arm change and the pattern"
                      : "MODERN: REC + track held through the sheet and 2.5 s more leaves one arm change, never a clear",
              ok && !help_on && seq_mod_armed(mod) != armed && n0 > 0 && g1_notes() == n0 && !seq_rec);
    }

    /* F4: a locked REC layer must not carry a delayed clear across pages. */
    if (ct_enter(HS_ENV, 1)) {
        B1 = ct_black(0);
        n0 = g1_notes();
        int locks = eng_locks_count();
        held_down(BTN_REC, 40u);
        tap(BTN_HOME);
        ok = lay_lock_bit == 1u << BTN_REC;
        held_up(BTN_REC);
        ct_key(B1, 1);
        tap(BTN_SEQ);
        later(2500u);
        check("MODERN: a track key under locked REC on TRACKS, still held on STEPS, never clears the pattern or locks",
              ok && page == PAGE_SEQ && n0 > 0 && g1_notes() == n0 && eng_locks_count() == locks);
        ct_key(B1, 0);
        tap(BTN_HOME);
    } else
        check("MODERN: TRACKS opens", 0);

    /* F5: OCT under a verb held after HOME: HOME's layer stays shut; SEQ pressed while HOME is held used HOME, so its
     * release goes nowhere (the tap rule, D-2041) */
    if (ct_enter(HS_DRUM, 0)) {
        held_down(BTN_HOME, 40u);
        held_down(BTN_SEQ, 40u);
        tap(BTN_OCT_UP);
        held_up(BTN_SEQ);
        later(HL_VIEW_MS + 100u);
        held_up(BTN_HOME);
        later(100u);
        check("MODERN: HOME held, SEQ + OCT+ (its keys' page), SEQ let go: HOME's layer does not open, and HOME used by SEQ "
              "goes nowhere when let go (D-2041)", page == PAGE_SEQ && hl_b == HL_NONE);
    }

    /* F6: a card can interrupt either order of release during a fill. */
    if (ct_enter(HS_DRUM, 0)) {
        held_down(BTN_PLAY, 40u);
        held_down(BTN_ACC, 40u);
        ok = seq_fill == 1u;
        held_down(BTN_OCT_DOWN, 40u);
        held_down(BTN_OCT_UP, 40u);                 /* (the pair: the sheet over the fill) */
        ok = ok && help_on == HELP_SHEET;
        held_up(BTN_PLAY);
        ok = ok && seq_fill == 1u && !eng_transport_running();
        held_up(BTN_ACC);
        later(100u);
        held_up(BTN_OCT_UP);
        held_up(BTN_OCT_DOWN);
        tap(BTN_HOME);
        later(100u);
        check("MODERN: under the sheet PLAY up leaves the fill running, FX up ends it without latching or starting playback",
              ok && !seq_fill && !eng_fill_on() && !help_on && !eng_transport_running());
    } else
        check("MODERN: the drum grid opens for PLAY + FX", 0);

    /* A latched fill (#1903) ends with its pass, or when playback stops. */
    if (ct_enter(HS_DRUM, 0)) {
        tap(BTN_PLAY);
        later(100u);
        held_down(BTN_PLAY, 40u);
        held_down(BTN_ACC, 40u);
        held_up(BTN_PLAY);
        ok = eng_transport_running() && eng_fill_on() == 1;
        held_up(BTN_ACC);
        later(100u);
        ok &= eng_transport_running() && seq_fill == 2u && eng_fill_on() == 2 && (panel_lights() & 1u);
        blocks(3000);                               /* (8 s: past the end of the pass) */
        later(100u);
        check("MODERN: PLAY up first does not stop; a quick FX release latches and lights the fill until the pass ends",
              ok && eng_transport_running() && !eng_fill_on() && !seq_fill && !(panel_lights() & 1u));
        held_down(BTN_PLAY, 40u);
        tap(BTN_ACC);
        held_up(BTN_PLAY);
        later(100u);
        ok = seq_fill == 2u;
        tap(BTN_PLAY);
        blocks(4);
        later(100u);
        check("MODERN: a stop ends a latched fill", ok && !eng_transport_running() && eng_fill_on() == 0 && seq_fill == 0u);
    }

    /* F7: the OCT pair (the sheet) leaves MODERN's GLO and SAVE marks alone: GLO used (ALGO, its layer's page), the sheet
     * opened and closed under it, GLO's release opens no menu */
    if (ct_enter(HS_ENV, 1)) {
        held_down(BTN_GLO, 40u);
        enc(1, 1);                                  /* (ALGO with GLO held: its layer's other page; GLO used) */
        ok = (oct_used & OU_GLO) != 0u;
        held_down(BTN_OCT_DOWN, 40u);
        held_down(BTN_OCT_UP, 40u);                 /* (the pair: the sheet) */
        ok = ok && help_on == HELP_SHEET;
        held_up(BTN_OCT_UP);
        held_up(BTN_OCT_DOWN);
        tap(BTN_HOME);                              /* (the sheet closes, GLO still held) */
        ok = ok && help_on == 0u;
        held_up(BTN_GLO);
        later(100u);
        check("MODERN: GLO used (ALGO), the sheet opened and closed while it is held; its release opens no menu",
              ok && page != PAGE_MENU);
    } else
        check("MODERN: TRACKS opens for GLO's mark under the sheet", 0);

    /* F8: GLO let go while its layer is locked open spends its press: HOME closing the layer later leaves nothing of it,
     * so GLO pressed under the sheet and let go once the sheet closed opens no menu (as without the lock before) */
    if (ct_enter(HS_ENV, 1)) {
        held_down(BTN_GLO, 40u);
        held_down(BTN_HOME, 40u);                   /* (HOME with GLO held: GLO's layer locked open) */
        held_up(BTN_GLO);
        held_up(BTN_HOME);
        ok = lay_lock_bit != 0u;
        tap(BTN_HOME);                              /* (the layer closed, GLO up) */
        ok = ok && lay_lock_bit == 0u;
        held_down(BTN_OCT_DOWN, 40u);
        held_down(BTN_OCT_UP, 40u);                 /* (the pair: the sheet) */
        held_up(BTN_OCT_UP);
        held_up(BTN_OCT_DOWN);
        ok = ok && help_on == HELP_SHEET;
        held_down(BTN_GLO, 40u);                    /* (under the sheet: no press of its own) */
        tap(BTN_HOME);                              /* (the sheet closes, GLO still held) */
        ok = ok && help_on == 0u;
        held_up(BTN_GLO);
        later(100u);
        check("MODERN: GLO's layer locked, GLO let go, the layer closed; GLO pressed under the sheet and let go once it "
              "closed opens no menu", ok && page != PAGE_MENU);
    } else
        check("MODERN: TRACKS opens for GLO's locked layer", 0);

    /* F9: SAVE + a white key on a drum grid copies the step held last; with none held since the page opened it does
     * nothing (it used to copy step 1) */
    if (ct_enter(HS_DRUM, 0)) {
        int mod = seq_module(), i, k = -1, t = -1;
        uint32_t nt = seq_grid_note(seq_map(), seq_row), before = 0, after = 0;
        for (i = 0; i < 16 && i < seq_len(mod); i++) {
            if (eng_steps_note((uint32_t)mod, (uint32_t)i, nt) ? k < 0 : t < 0)
                *(eng_steps_note((uint32_t)mod, (uint32_t)i, nt) ? &k : &t) = i;
        }
        if (k < 0) {                                /* (no hit on the row: one on the first step) */
            k = t == 0 ? 1 : 0;
            ct_key(ct_white(k), 1);
            ct_key(ct_white(k), 0);
        } else {
            W = ct_white(k);                        /* (the hit held and let go twice: held last, still on) */
            ct_key(W, 1); ct_key(W, 0); ct_key(W, 1); ct_key(W, 0);
        }
        tap(BTN_HOME);                              /* (the page left .. */
        tap(BTN_SEQ);                               /* .. and opened again) */
        ok = page == PAGE_SEQ && eng_steps_note((uint32_t)mod, (uint32_t)k, nt) != 0u && t >= 0 && t != k;
        for (i = 0; i < seq_len(mod); i++)
            before = before * 31u + eng_steps_note((uint32_t)mod, (uint32_t)i, nt);
        held_down(BTN_SAVE, 40u);
        ct_key(ct_white(t), 1);
        ct_key(ct_white(t), 0);
        held_up(BTN_SAVE);
        for (i = 0; i < seq_len(mod); i++)
            after = after * 31u + eng_steps_note((uint32_t)mod, (uint32_t)i, nt);
        check("MODERN: SAVE + a white key on the drum grid with no step held since the page opened leaves the pattern",
              ok && before == after);
    } else
        check("MODERN: the drum grid opens for SAVE's copy", 0);

    /* F10: SEQ + REC's clear asks (D-534); a patch button pressed then cancels it. */
    if (ct_enter(HS_DRUM, 0)) {
        uint32_t bs[4] = {BTN_ACC, BTN_LFO, BTN_EDIT, BTN_ARP};
        int i, all = 1;
        for (i = 0; i < 4; i++) {
            held_down(BTN_SEQ, 40u);
            held_down(BTN_REC, 40u);                /* (CLEAR name? REC AGAIN) */
            held_up(BTN_REC);
            all = all && seq_clear_at != 0u;
            held_down(bs[i], 40u);
            all = all && seq_clear_at == 0u && seq_fill == 0u;
            held_up(bs[i]);
            held_up(BTN_SEQ);
            later(100u);
        }
        check("MODERN: SEQ + REC's question; FX, LFO, EDIT or ARP pressed cancels it without a fill", all);
    } else
        check("MODERN: the drum grid opens for the clear's question", 0);

    /* A palette key pressed before the clear can open SAVE CHANGES? without another button going down. */
    if (ct_enter(HS_DRUM, 0)) {
        pal_ix_t was = pal_ix[0];
        uint8_t ask = cfg.ask_off, edited = m1_edited;
        pal_ix[0] = (pal_ix_t){.state = PAL_OK, .name = "ENTRY 1"};
        cfg.ask_off = 0;
        m1_edited = 1;
        n0 = g1_notes();
        ct_down(BTN_ENV);
        ct_key(ct_black(0), 1);
        ct_up(BTN_ENV);
        ct_down(BTN_SEQ);
        tap(BTN_REC);
        ok = seq_clear_at != 0u;
        ct_key(ct_black(0), 0);
        check("MODERN: the palette key's SAVE CHANGES? replaces the pending clear",
              ok && !seq_clear_at && help_on == HELP_ASK && on_screen(MSG_ASK_TITLE));
        tap(BTN_HOME);
        tap(BTN_REC);
        check("  HOME cancels the switch; REC asks again without erasing the pattern",
              !help_on && seq_clear_at && n0 > 0 && g1_notes() == n0);
        ct_up(BTN_SEQ);
        pal_ix[0] = was;
        cfg.ask_off = ask;
        m1_edited = edited;
    } else
        check("MODERN: the drum grid opens for a palette tap", 0);

    /* F2: the wrong key under SEQ is consumed even if SEQ comes up first. */
    if (ct_enter(HS_DRUM, 0)) {
        W = ct_white(CT_STEP);
        n0 = g1_notes();
        held_down(BTN_SEQ, 40u);
        ct_key(W, 1);
        ok = seq_held < 0;
        held_up(BTN_SEQ);
        ct_key(W, 0);
        check("MODERN: SEQ + white, SEQ up first: stay on STEPS, no step held or switched",
              ok && page == PAGE_SEQ && seq_held < 0 && g1_notes() == n0);
    }
    /* .. a white key held, SEQ tapped (SEQ pressed after the key: not used, the key is): SONG, and no step held there */
    if (ct_enter(HS_DRUM, 0)) {
        uint32_t n0 = g1_notes();
        W = ct_white(CT_STEP);
        ct_key(W, 1);
        ok = seq_held >= 0;
        tap(BTN_SEQ);
        later(100u);
        check("MODERN: a white key held on STEPS, SEQ tapped: SONG (D-1981), and no step held there", ok && page == PAGE_SONG
              && seq_held < 0);
        ct_key(W, 0);
        check("  the key let go there: no step switched (D-2041)", g1_notes() == n0);
    }

    /* the sheet open and left alone reads nothing from the flash: every main-loop pass hands it the knobs (main.c
     * knobs_poll, no clicks), and a read there kept the interrupts off on every pass, a flicker of the glowing buttons
     * (the device's tab asks the preset store and the factory region's presets) */
    if (ct_enter(HS_DEVICE, 0)) {
        int32_t none[7] = {0};
        uint32_t i, r0, top;
        oct_pair();
        r0 = host_st_reads;
        top = help_top;
        for (i = 0; i < 10u; i++) {
            panel_encoders(none);
            later(20u);
        }
        ok = help_on == HELP_SHEET && host_st_reads == r0;
        enc(1, 1);
        check("MODERN: the sheet on the device's tab, ten passes with no knob turned: no flash read; ALGO still turns "
              "its pages", ok && host_st_reads > r0 && (help_top != top || help_tab != 0u));
        tap(BTN_HOME);
    } else
        check("MODERN: the sheet on a device page: ORACLE V's device page opens", 0);

    /* Cross the page boundary with LFO held: its release must not act on the new page. */
    if (ct_enter(HS_DEVICE, 2)) {
        held_down(BTN_LFO, 50u);
        tap(BTN_SEQ);
        uint32_t trail_before = trail_n;
        ok = page == PAGE_SEQ;
        held_up(BTN_LFO);
        check("MODERN: LFO held, SEQ tapped, LFO let go on STEPS: STEPS stays, no list or extra trail entry",
              ok && page == PAGE_SEQ && pg_list_btn < 0 && trail_n == trail_before && !(eng_buttons_get() >> 3 & 1u));
        tap(BTN_HOME);
    } else
        check("MODERN: a device page with tracks opens", 0);
    cfg.layout = 0;
    ct_reset();
}
