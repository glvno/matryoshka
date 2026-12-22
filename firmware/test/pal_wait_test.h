/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Part of panel_test.c (controls_test.h's helpers): a palette switch waiting for the bar line refuses edits (the owner
 * 2026-12-20). Every row of the controls table is driven, in each state its sheet lists it, with a switch waiting
 * (pal_next set): none may change the running patch (its rows, notes, patterns, song, P-locks), and none may mark it
 * edited. The bar line would load the new patch over any such edit. */

/* the running patch's rows, the global tempo's left out (it is no part of the patch, D-907) */
static uint32_t pw_params(void)
{
    uint32_t h = 0x811c9dc5u, m, p;
    for (m = 0; (int)m < eng_nmodules(); m++)
        for (p = 0; eng_type(m) >= 0 && p < DEFS[eng_type(m)].npar; p++)
            if (!eng_tempo_row(m, p))
                h = ct_fnv(h, (uint32_t)eng_get_param(m, p));
    return h;
}

/* every song's entries */
static uint32_t pw_songs(void)
{
    uint32_t h = 0x811c9dc5u, k, n;
    int i;
    for (k = 0; k < ENG_SONGS; k++)
        for (i = 0, n = (uint32_t)eng_song_len(k), h = ct_fnv(h, n); i < (int)n; i++)
            h = ct_fnv(h, (uint32_t)eng_song_get(k, (uint32_t)i));
    return h;
}

/* what a palette switch's load would throw away, from b (before) to a (after): rows (pr: pw_params before and after, then
 * pw_songs; pn: m1_param_now's count), notes, patterns, the song, P-locks; 0 nothing. Arming and mutes are no part of the patch */
static const char *pw_edit(const ct_snap_t *b, const ct_snap_t *a, int edited, const uint32_t *pr, const int *pn)
{
    if (edited) return "marked edited";
    if (pr[0] != pr[1] || pn[0] != pn[1]) return "a row";
    if (pr[2] != pr[3]) return "the song";
    if (a->pattern != b->pattern) return "the pattern";
    if (a->notes_n != b->notes_n || a->notes_sum != b->notes_sum || a->pat_sum != b->pat_sum) return "notes";
    if (a->locks != b->locks) return "P-locks";
    if (a->rowoff_sum != b->rowoff_sum) return "row offsets";
    if (a->swing8 != b->swing8 || a->slen != b->slen) return "a track";
    return 0;
}

static void pal_wait_sweep(void)
{
    uint32_t i, s, t, v, alt, lay, runs = 0, bad = 0;
    int dir;
    pal_ix_t pal_was[PAL_N];
    memcpy(pal_was, pal_ix, sizeof pal_was);
    for (i = 0; i < PAL_N; i++) {
        memset(&pal_ix[i], 0, sizeof pal_ix[i]);
        pal_ix[i].state = PAL_OK;
        snprintf(pal_ix[i].name, sizeof pal_ix[i].name, "ENTRY %u", (unsigned)i + 1u);
    }
    for (lay = 0; lay < CTL_NLAYOUTS; lay++)
    for (i = 0; i < CTL_NROWS; i++) {
        const ctl_row_t *r = &CTL_ROW[i];
        if (!(r->lays >> lay & 1u))
            continue;
        cfg.layout = (uint8_t)lay;
        for (s = 0; s < HS_COUNT; s++)
            for (t = 0; t < 2u; t++) {
                const uint8_t *l;
                int placed = 0, unlisted = 0;
                for (l = CTL_SHEET[lay][t][s]; *l != CTL_END; l++)
                    placed |= CTL_LINE_ROW[*l] == i;
                for (l = CTL_UNLISTED[lay][t][s]; *l != CTL_END; l++)
                    unlisted |= CTL_LINE_ROW[*l] == i;
                if (!placed && !unlisted)
                    continue;
                for (alt = 0; alt < r->nalt; alt++)
                    for (v = 0; ct_enter(s, v); v++) {
                        if (help_state() != s || !(placed ? ct_listed(i, t) : ct_applies(i)))
                            continue;
                        for (dir = 1; dir >= -1; dir -= 2) {
                            ct_snap_t b, a;
                            const char *e;
                            if (dir < 0 && (!ct_enter(s, v) || help_state() != s))
                                break;
                            ct_mod = seq_module();
                            ct_prep(r);
                            if ((r->effect == CE_UNDO || r->effect == CE_REDO) && ct_mod >= 0) {   /* (its change to take
                                                         * back, made before the switch waits, as controls_suite's) */
                                eng_undo_begin(0);
                                eng_steps_toggle((uint32_t)ct_mod, 5u, 60u, STEP_VEL);
                                eng_undo_end();
                                if (r->effect == CE_REDO)
                                    seq_undo_press();
                                ct_undo_made = 1;
                            }
                            loop();
                            m1_edited = 0;
                            pal_next = 0;
                            uint32_t wrote = host_patch_wrote;
                            uint32_t pr[4];
                            int pn[2];
                            ct_take(&b);
                            pr[0] = pw_params();
                            pr[2] = pw_songs();
                            pn[0] = param_now;
                            ct_drive(r, alt, dir);
                            ct_undo_made = 0;
                            ct_take(&a);
                            pr[1] = pw_params();
                            pr[3] = pw_songs();
                            pn[1] = param_now;
                            e = pw_edit(&b, &a, m1_edited != 0 || host_patch_wrote != wrote, pr, pn);
                            pal_next = PAL_NONE;
                            runs++;
                            if (e) {
                                char what[160];
                                snprintf(what, sizeof what, "palette switch waiting: %s %s (alternative %u, %s, fixture %u, %s) changed %s",
                                         CTL_LAYOUT_NAME[lay], r->id, (unsigned)alt + 1u, HS_NAME[s], (unsigned)v, dir > 0 ? "right" : "left", e);
                                check(what, 0);
                                bad++;
                            }
                        }
                        break;                          /* (the first fixture whose sheet shows it, as controls_suite) */
                    }
            }
    }
    ct_reset();
    cfg.layout = 0;
    ctl_switched();
    ct_reset();
    printf("      (palette switch waiting: %u gestures driven, %u edits)\n", (unsigned)runs, (unsigned)bad);
    check("a palette switch waiting for the bar line: no row of the controls table edits the running patch", bad == 0u);
    memcpy(pal_ix, pal_was, sizeof pal_was);
}

/* the owner's case, in each layout: a palette key tapped while the music runs (the patch unedited), so the switch waits
 * for the bar line; K1 turned meanwhile moves nothing and marks nothing edited, the bar says SWITCHING AT NEXT BAR once a
 * gesture, the keys still play; at the bar line the next patch loads with nothing of the old one lost, and K1 works again */
static void pal_wait_suite(void)
{
    uint32_t lay, k, mod = 0, par = 0, wrote, key;
    int32_t v0;
    int pn, from, found;
    char what[160];
    pal_ix_t pal_was[PAL_N];
    memcpy(pal_was, pal_ix, sizeof pal_was);
    for (k = 0; k < PAL_N; k++) {                   /* (every position holds a patch) */
        memset(&pal_ix[k], 0, sizeof pal_ix[k]);
        pal_ix[k].state = PAL_OK;
        snprintf(pal_ix[k].name, sizeof pal_ix[k].name, "ENTRY %u", (unsigned)k + 1u);
    }
    for (lay = 0; lay < CTL_NLAYOUTS; lay++) {
        const char *nm = CTL_LAYOUT_NAME[lay];
        uint32_t hb;
        cfg.layout = (uint8_t)lay;
        ctl_switched();
        hb = ctl_modern ? BTN_ENV : BTN_HOME;       /* (the palette's held button) */
        if (ct_load("ORACLE V")) {
            check("pal_wait: ORACLE V loads", 0);
            continue;
        }
        if (!eng_transport_running())
            play_toggle();
        later(100);
        pal_requests = 0;
        ct_down(hb);
        ct_key(ct_black(0), 1);
        later(200);
        ct_key(ct_black(0), 0);
        loop();
        ct_up(hb);
        snprintf(what, sizeof what, "%s: the palette's key 1 tapped while the music runs asks for position 1", nm);
        check(what, eng_transport_running() && pal_requests == 1 && pal_req_pos == 0u);
        pal_next = 0;                               /* (palette.c pal_request: running, it waits for the bar line) */
        m1_edited = 0;
        pages_ensure();
        for (k = 0, found = 0; k < pages_now()->nrows && !found; k++)
            if (pages_now()->mod[k] != SETTING_ROW && !(pages_now()->par[k] & POLY_ROW)) {
                mod = pages_now()->mod[k];
                par = pages_now()->par[k];
                found = 1;
            }
        k--;
        v0 = eng_get_param(mod, par);
        wrote = host_patch_wrote;
        pn = param_now;
        msg_text[0] = 0;
        enc(2u + k, 1);
        enc(2u + k, 1);
        blocks(20);                                 /* (a knob's move glides over 20 ms: done by now) */
        snprintf(what, sizeof what, "  %s: K%u turned during the wait: the row stays, the patch not edited, the editor told nothing", nm, (unsigned)k + 1u);
        check(what, found && eng_get_param(mod, par) == v0 && !m1_edited && host_patch_wrote == wrote && param_now == pn);
        snprintf(what, sizeof what, "  %s: the bar says " MSG_PAL_NO_EDIT, nm);
        check(what, !strcmp(msg_text, MSG_PAL_NO_EDIT) && on_screen(MSG_PAL_NO_EDIT));
        msg_text[0] = 0;
        enc(2u + k, 1);
        snprintf(what, sizeof what, "  %s: once a gesture: another click at once says nothing again; a turn later does", nm);
        later(700);
        check(what, !msg_text[0] && (enc(2u + k, -1), !strcmp(msg_text, MSG_PAL_NO_EDIT)));
        from = mlen;
        key = ct_white(0);
        ct_key(key, 1);
        ct_key(key, 0);
        snprintf(what, sizeof what, "  %s: the keys still play (a note on out)", nm);
        for (found = 0; from < mlen; from++)
            found |= (mlog[from][0] & 0xF0u) == 0x90u && mlog[from][2] != 0u;
        check(what, found);
        pal_next = PAL_NONE;                        /* (the bar line: palette.c pal_switch_poll loads position 1's patch, and
                                                     * the old one had nothing to lose) */
        snprintf(what, sizeof what, "  %s: at the bar line the old patch has no edit to lose", nm);
        check(what, !m1_edited && host_patch_wrote == wrote && eng_get_param(mod, par) == v0);
        msg_text[0] = 0;
        enc(2u + k, 1);
        blocks(20);
        snprintf(what, sizeof what, "  %s: no switch waiting, K%u moves its row again", nm, (unsigned)k + 1u);
        check(what, eng_get_param(mod, par) != v0 && strcmp(msg_text, MSG_PAL_NO_EDIT));
    }
    ct_reset();
    cfg.layout = 0;
    ctl_switched();
    ct_reset();
    memcpy(pal_ix, pal_was, sizeof pal_was);
}
