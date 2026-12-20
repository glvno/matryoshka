/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* #553, part of panel_test.c (its helpers): every row of the controls table (web/src/controls.ts, generated into
 * controls.h) driven in each state whose sheet lists it, and its effect checked. A fixture puts the FM-1 in the state
 * (some states have variants: a Page button's list on, a long track, a menu tab); the row is tested in the first variant
 * whose sheet shows it, so its condition is checked too. Its gesture is driven as the panel takes it (each alternative of
 * "OCT- / OCT+" alone; an encoder or knob one click right, else left), then what the row says it does must have
 * happened. A handler changed without its row fails here: change controls.ts with it (the sheet, the editor's help and
 * the hints follow). */

#define CT_STEP 2                                       /* the white key a gesture presses: the one of step 3 */

#include "controls_effect.h"                       /* the snapshot and each row's effect (fm1_sim.c shares it) */

/* ---- the fixtures */

/* the device with an assembly's presets and keys, else the first with any */
static void ct_focus_assembly(void)
{
    uint32_t d;
    pages_ensure();
    for (d = 0; d < pg_ndev; d++)
        if (pg_dev[d].structure && dp_list(d) > 0u && m64(env_listeners(d))) {
            pages_focus(d, 0);
            return;
        }
    for (d = 0; d < pg_ndev; d++)
        if (pg_dev[d].structure) {
            pages_focus(d, 0);
            return;
        }
}
static void ct_reset(void)
{
    uint32_t i;
    while (help_on)
        tap(BTN_HOME);
    if (sr_on)
        sr_stop();
    if (eng_transport_running() || eng_once_state())
        tap(BTN_PLAY);
    if (seq_rec)
        seq_rec_off();
    sandbox_set(0);
    out_off = 0;
    panel_held = 0;
    panel_keys(0);
    for (i = 0; i < 2u; i++)
        loop();
    page = 0;
    trail_n = 0;
    octave = 0;
    drum_bank = 0;
    menu_pg = 0;
    menu_armed = MR_COUNT;
    man_top = 0;
    mlen = 0;
    cfg.midi_out = 1;
    cfg.ch = 0;                                     /* (the menu fixture's K1 turned MIDI CHANNEL: each layout's rows from 0) */
    cfg.count_in = 0;
    sr_preview = 1;
    cfg.row_quiet = 0;
    lay_unlock(0);                                  /* (MODERN: no layer locked, nothing waiting, ringing or erasing) */
    g1s.ring_t0 = 0;
    erase_key = -1;
    df_pg = 0;
    g1s.lay_pg = 0;
    pg_list_btn = -1;
    song_sel = 0;
    song_cur = 0;
    ui_full = 1;
    later(3000);
}
static int ct_load(const char *name)
{
    ct_reset();
    if (load(name))
        return -1;
    pv_gen++;
    page_show(0);
    screen_patch();
    pages_ensure();
    pages_focus(pages_home(), 0);
    later(2000);
    return 0;
}
/* factory patch `name` as the FM-1 has it (factory.c: the firmware tier and the region), not the panel's fixture graphs:
 * the layout and patterns the factory ships */
static int ct_load_factory(const char *name)
{
    char n[M1_NAME + 1u];
    uint32_t i;
    int32_t len;
    ct_reset();
    for (i = 0; i < fc_npatches(); i++) {
        if (fc_patch_info(i, n, 0, 0) || strcmp(n, name) || (len = fc_patch(i, pv_bin, sizeof pv_bin)) <= 0)
            continue;
        pv_len = (uint32_t)len;
        if (eng_load(pv_bin, pv_len))
            return -1;
        m1_pat_load();
        pv_gen++;
        page_show(0);
        screen_patch();
        pages_ensure();
        pages_focus(pages_home(), 0);
        later(2000);
        return 0;
    }
    return -1;
}
/* an instrument with an FX drawer of three effects (panel-fixtures.ts fx-drawer), its first page in focus */
static int ct_fx_load(void)
{
    ct_reset();
    if (load_fixture("build/panel-fixtures/fx-drawer.m1p"))
        return 0;
    pv_gen++;
    page_show(0);
    screen_patch();
    pages_ensure();
    pages_focus(pages_home(), 0);
    later(2000);
    return eng_rack_count() == 1u && eng_fx_count() == 3u;
}
/* the SEQ page of track t (a step of it on, in the selected row, under the white key CT_STEP: a held step has a note;
 * longer: 32 steps; empty: no notes, for step record and a live take) */
static void ct_seq(uint32_t t, int longer, int empty)
{
    int mod, map;
    uint32_t note;
    ct_focus_assembly();
    seq_select(t);
    mod = seq_module();
    if (longer && mod >= 0)
        eng_set_param((uint32_t)mod, STEPS_P_LEN, 32 << 16);
    page_set(PAGE_SEQ);
    later(1500);
    mod = seq_module();
    map = seq_map();
    if (mod >= 0 && empty) {
        static const uint32_t none[1];
        (void)eng_steps_set_notes((uint32_t)mod, none, 0);
        seq_sync(mod);
    } else if (mod >= 0) {
        if (map < 0)
            seq_roll_aim(mod);
        note = seq_grid_note(map, seq_row);
        if (!eng_steps_note((uint32_t)mod, (uint32_t)CT_STEP, note))
            eng_steps_toggle((uint32_t)mod, (uint32_t)CT_STEP, note, STEP_VEL);
        seq_sync(mod);
    }
    later(200);
}
/* a Page button: LFO on the 808 Kit (as the Page buttons' test above), its list on */
static int ct_page_button(void)
{
    static const uint8_t sec[] = {0, 0, 0, 3, 0, 0, 0, 2, 1, 0, 1, 1};
    uint32_t at;
    if (ct_load("808 KIT"))
        return 0;
    at = panel_buttons_at();
    memmove(pv_bin + at + sizeof sec, pv_bin + at, pv_len - at);
    memcpy(pv_bin + at, sec, sizeof sec);
    pv_len += sizeof sec;
    pv_bin[6] |= 64u;
    pv_gen++;
    if (eng_load(pv_bin, pv_len))
        return 0;
    page_show(0);
    trail_n = 0;
    pages_focus(pg_ndev - 1u, 0);                       /* (the Output: not on the list, so HOME's way back shows) */
    ct_pre_dev = pg_cur_dev;
    ct_pre_pg = pg_cur_page;
    loop();
    tap(5);
    later(1500);
    return pg_list_btn >= 0;
}
/* sandbox mode with a page from the editor (rows 1..3) */
static void ct_sandbox(void)
{
    static uint8_t d[SB_BYTES + SB_EXT_BYTES];
    sb_page_t pg;
    uint32_t k;
    m1_live(1);
    loop();
    memset(d, 0, sizeof d);
    d[0] = 7;
    d[1] = 2;
    d[2] = 5;
    memcpy(d + 3, "SOL 29N XL", 10);
    memcpy(d + 3 + SB_PATCH, "Sol filter", 10);
    memcpy(d + 3 + SB_PATCH + SB_DEV, "FILTER 1/2", 10);
    for (k = 0; k < 3u; k++) {
        uint8_t *r = d + SB_HEAD_BYTES + k * SB_ROW_BYTES;
        memcpy(r, "Row", 3);
        memcpy(r + SB_LABEL, "2.40", 4);
        r[SB_LABEL + SB_VALUE + SB_UNIT] = 128u;
    }
    if (sb_parse(d, SB_BYTES, &pg) == 0)
        m1_sandbox(&pg);
    later(500);
}
/* every Harmonizer's INVKEYS row on (#1311: its inversion keys) */
static void ct_inv_on(void)
{
    uint32_t i;
    for (i = 0; i < E.nharm; i++)
        eng_set_param(E.harm[i].node, HARM_P_INVKEYS, ENG_ONE);
}
/* the FM-1 in state s, variant v (0..): 0 when there is no such variant */
static int ct_enter(uint32_t s, uint32_t v)
{
    if ((s == HS_ROLL && (v == 2u || v == 4u)) || (s == HS_STEP && (v == 3u || v == 4u))) {   /* (v 4: its inversion keys on) */
        ct_reset();
        if (load_fixture("build/panel-fixtures/route-harm-steps.m1p")) return 0;
        if (v == 4u) ct_inv_on();
        pv_gen++; pages_ensure(); page = 0;
        ct_seq(0, 0, 1);
        if (s == HS_STEP) { tap(BTN_REC); later(100); }
        return s == HS_STEP ? sr_on : page == PAGE_SEQ;
    }
    switch (s) {
    case HS_DEVICE:
        if (v == 0) {                                   /* ORACLE V: an assembly with presets and keys, its second page */
            if (ct_load("ORACLE V"))
                return 0;
            ct_focus_assembly();
            pages_page(1);
            later(500);
            return 1;
        }
        if (v == 1)
            return ct_page_button();
        if (v == 2) {                                   /* tracks: <7PH */
            if (ct_load("<7PH"))
                return 0;
            ct_focus_assembly();
            pages_page(1);
            later(500);
            return 1;
        }
        if (v == 3 || v == 7) {                         /* the keys on a Harmonizer (#598): its chord buttons; v 7: its inversion
                                                         * keys on too (#1311) */
            ct_reset();
            if (load_fixture("build/panel-fixtures/harm-side.m1p"))
                return 0;
            if (v == 7)
                ct_inv_on();
            pv_gen++;
            page_show(0);
            screen_patch();
            pages_ensure();
            pages_focus(pages_home(), 0);
            later(2000);
            return eng_keys_harm() >= 0;
        }
        if (v == 4)
            return ct_fx_load();
        if (v == 6) {                                   /* an FX drawer effect's device page: SEL switches it (D-947) */
            if (!ct_fx_load())
                return 0;
            pages_focus(pages_dev_of(eng_fx_device(eng_rack_first(0))), 0);
            later(500);
            return fx_sel_effect() != UINT32_MAX;
        }
        if (v == 5) {                                   /* learn mode (HOME + SEL, D-939) on a page whose K1 takes MIDI */
            if (ct_load("ORACLE V"))
                return 0;
            ct_focus_assembly();
            {                                           /* (a page whose K1 MIDI can move: Oracle V's first two start with poly rows) */
                uint32_t q;
                for (q = 0; q < 8u && pages_now() && pages_now()->nrows && (pages_now()->par[0] & POLY_ROW); q++)
                    pages_page(1);
            }
            later(500);
            learn_mode(1);
            return learn_live() == 1;
        }
        if (v == 8 || v == 9) {                         /* live P-lock recording (#519 Q2): the 808 Kit's drums armed and REC
                                                         * recording while it runs, a page of the device the track drives whose
                                                         * K1 locks in focus; v 9: K1's row locked on every step */
            uint16_t l[PG_PAGES];
            uint32_t n, q, d, s;
            int32_t x, w;
            int mod, p;
            const ppage_t *pg = 0;
            if (ct_load("808 KIT"))
                return 0;
            ct_seq(0, 0, 0);                            /* (the SEQ page arms its track, which stays armed after it) */
            mod = seq_module();
            n = seq_lock_pages(l, PG_PAGES);
            for (q = 0; q < n && !pg; q++)
                if (pages_lock_turn(&pg_page[l[q]], 0, 0, 1, 0, &x) >= 0)
                    pg = &pg_page[l[q]];
            if (mod < 0 || !pg)
                return 0;
            for (d = 0; d + 1u < pg_ndev && (uint32_t)(pg - pg_page) >= (uint32_t)pg_dev[d].pg0 + pg_dev[d].npg; d++)
                ;
            page_show(0);
            (void)pages_focus(d, (uint32_t)(pg - pg_page) - pg_dev[d].pg0);
            ui_full = 1;
            later(500);
            if (v == 9 && (p = eng_locks_pattern((uint32_t)mod)) >= 0) {
                w = eng_get_param(pg->mod[0], pg->par[0]);
                if (pages_lock_turn(pg, 0, w, 1, 0, &x) < 0 || x == w)
                    (void)pages_lock_turn(pg, 0, w, -1, 0, &x);
                for (s = 0; s < 16u; s++)
                    (void)eng_lock_set((uint32_t)mod, (uint32_t)p, s, pg->mod[0], pg->par[0], 0, x, 1);
            }
            tap(BTN_PLAY);
            tap(BTN_REC);
            blocks(40);
            later(100);
            return hc_live_rec() && (v == 8 || eng_locks_count() >= 16);
        }
        return 0;
    case HS_ENV:
        if (ctl_modern) {                               /* (MODERN, G1: TRACKS by SEQ, then ENV on STEPS (D-1981), a patch
                                                         * with Steps tracks: <7PH; the 808 Kit, its 12 drum rows in two banks
                                                         * on the keys) */
            if (v > 1 || ct_load(v ? "808 KIT" : "<7PH"))
                return 0;
            tap(BTN_SEQ);
            later(500);
            if (page == PAGE_SEQ) {
                tap(BTN_ENV);
                later(500);
            }
            return page == PAGE_ENV;
        }
        if (v == 2) {
            if (!ct_fx_load())
                return 0;
            tap(BTN_ENV);
            return page == PAGE_ENV;
        }
        if (v == 3) {                                   /* the 808 Kit: the keys reach its DRUMS, 12 rows in two banks (D-520) */
            if (ct_load("808 KIT"))
                return 0;
            tap(BTN_ENV);
            later(500);
            return page == PAGE_ENV;
        }
        if (v > 1 || ct_load(v ? "<7PH" : "ORACLE V"))
            return 0;
        ct_focus_assembly();
        tap(BTN_ENV);
        later(500);
        return page == PAGE_ENV;
    case HS_DRUM:                                       /* the 808 Kit's DRUMS, 16 and 32 steps; <7PH's drums (two tracks); the
                                                         * factory 808 Kit as it ships */
        if (v == 3u) {
            if (ct_load_factory("808 KIT"))
                return 0;
            ct_seq(0, 0, 0);
            return seq_map() >= 0;
        }
        if (v == 4u) {                                  /* (a take: MODERN's REC + a key erases as it plays; the SEQ page
                                                         * armed its track) */
            if (ct_load("808 KIT"))
                return 0;
            ct_seq(0, 0, 0);
            tap(BTN_PLAY);
            blocks(10);
            tap(BTN_REC);
            blocks(10);
            return seq_rec && eng_transport_running();
        }
        if (v > 2 || ct_load(v == 2 ? "<7PH" : "808 KIT"))
            return 0;
        ct_seq(0, v == 1, 0);
        return 1;
    case HS_ROLL:                                       /* <7PH's melodic track, 16 and 32 steps; the factory Silver Box as it
                                                         * ships */
        if (v == 3u) {
            if (ct_load_factory("SILVER BOX"))
                return 0;
            ct_seq(0, 0, 0);
            return seq_map() < 0;
        }
        if (v > 1 || ct_load("<7PH"))
            return 0;
        ct_seq(1, (int)v, 0);
        return 1;
    case HS_LIVE:
        if (v > 1 || ct_load("<7PH"))
            return 0;
        ct_seq(1, 0, 1);
        if (v == 1) {                                   /* (v 1: a note on every step, for the notes' erase, #1900) */
            uint32_t k;
            for (k = 0; k < 16u; k++)
                eng_steps_set((uint32_t)seq_module(), k, 1u);
        }
        tap(BTN_PLAY);
        tap(BTN_REC);
        blocks(40);                                     /* (the take under way, as the live take's test above) */
        later(100);
        return seq_kbd();
    case HS_SONG:                                       /* (v 1: song 1 plays, the transport runs, the cursor on entry 2:
                                                         * LFO's cue, #1899) */
        if (v > 1 || ct_load("<7PH"))
            return 0;
        ct_seq(1, 0, 0);
        (void)eng_song_put(0, 0, 0, 0);                 /* (an entry to edit) */
        (void)eng_song_put(0, 1, 1, 0);
        for (uint32_t k = 2; ctl_modern && k < 16u; k++)   /* (MODERN: 16 entries, P01 and P02 in turn, so ALGO has a
                                                         * second screen to show) */
            (void)eng_song_put(0, k, k & 1u, 0);
        if (ctl_modern)
            tap(BTN_SEQ);                               /* (MODERN: SEQ on STEPS, D-1981) */
        else
            tap(BTN_SEL);
        song_cur = 0;
        song_last = 2;                                  /* (MODERN: entry 2 touched last, SAVE + a white key's copy) */
        if (v) {
            eng_song_set(1);
            tap(BTN_PLAY);
            song_cur = 1;
        }
        later(500);
        return page == PAGE_SONG && (!v || eng_transport_running());
    case HS_MENU:
        if (v > 4 || ct_load("<7PH"))
            return 0;
        ct_focus_assembly();
        tap(BTN_GLO);
        menu_pg = (uint8_t)(v == 1 ? MP_RECORD : v == 2 ? MP_UPDATE : v == 3 ? MP_INFO : v == 4 ? MP_GUIDE : MP_NOTES);   /* (v 0: MIDI >
                                                         * NOTES, whose K1..K4 the suites after this leave as they were before) */
        ui_dirty = 2;
        later(300);
        if (v == 2)
            enc(2, 1);                                  /* (SYSTEM > UPDATE: UPDATE MODE armed for GLO's hold) */
        return page == PAGE_MENU;
    case HS_SANDBOX:                                    /* (v 1: begun in the menu, a step on the trail: D-243's HOME) */
        if (v > 1 || ct_load("<7PH"))
            return 0;
        if (v)
            tap(BTN_GLO);
        ct_sandbox();
        return sb_on;
    case HS_STEP:
        if (v > 2 || ct_load(v == 1 ? "808 KIT" : "<7PH"))
            return 0;
        ct_seq(v == 1 ? 0u : 1u, 0, 1);
        sr_preview = v != 2;
        cfg.row_quiet = ctl_modern && v == 2;           /* (MODERN: PREVIEW, a setting) */
        tap(BTN_REC);
        later(100);
        return sr_on;
    }
    return 0;
}

/* ---- the gestures */

static uint32_t ct_white(int step)
{
    uint32_t n;
    for (n = 0; n < 27u && seq_white(n) != step; n++)
        ;
    return n;
}
static uint32_t ct_black(int b)
{
    uint32_t n;
    for (n = 0; n < 27u && seq_black(n) != b; n++)
        ;
    return n;
}
static void ct_down(uint32_t id) { panel_held |= 1u << id; panel_edges(1u << id, 0); loop(); }
static void ct_up(uint32_t id) { panel_held &= ~(1u << id); panel_edges(0, 1u << id); loop(); }
static uint32_t ct_keys;
static void ct_key(uint32_t n, int down)
{
    ct_keys = down ? ct_keys | 1u << n : ct_keys & ~(1u << n);
    panel_keys(ct_keys);
    loop();
    if (eng_transport_running())
        blocks(10);                                     /* (a live take: the engine records) */
    loop();
}
/* part p of the row's gesture (dir: an encoder's or knob's click) */
static void ct_part(const ctl_part_t *p, uint32_t how, int dir, uint32_t hold)
{
    uint32_t k;
    switch (p->kind) {
    case CK_BUTTON:
        if (how == CW_HOLD2S || how == CW_HOLD1S) {     /* (MODERN: SEL held 1 s, the layer of devices) */
            ct_down(p->id);
            later(how == CW_HOLD2S ? 2100u : 1100u);
            ct_up(p->id);
        } else if (how == CW_HELD) {                    /* FX held while a key plays (MODERN, G1: ARP held past a tap) */
            ct_down(p->id);
            if (ctl_modern && p->id == BTN_ARP)
                later(HL_VIEW_MS + 100u);
            else {
                ct_key(ct_white(CT_STEP), 1);
                ct_key(ct_white(CT_STEP), 0);
            }
            ct_up(p->id);
        } else if (how == CW_TWICE) {                   /* (pressed again soon after its release: the FILL latch, #1903;
                                                         * first past any earlier tap's window) */
            later(500);
            tap(p->id);
            later(100);
            tap(p->id);
        } else
            tap(p->id);
        break;
    case CK_ENCODER:
        enc(p->id, dir);
        break;
    case CK_KNOBS:
        for (k = 0; k < 4u && !(p->id >> k & 1u); k++)
            ;
        enc(2u + k, dir);
        break;
    case CK_WHITE:                                      /* (SEQ held: track 1's, the solo; MODERN's REC or PLAY on SONG: entry 1;
                                                         * else step 3's) */
        k = hold == 11u || (ctl_modern && page == PAGE_SONG && (hold == 13u || hold == 12u)) ? ct_white(0) : ct_white(CT_STEP);
        ct_key(k, 1);
        if (how == CW_HOLD2S)                           /* (MODERN: REC + white key n held 2 s, entry n deleted) */
            later(2100);
        ct_key(k, 0);
        break;
    case CK_BLACK:                                      /* (REC / SEQ held: track 1; MODERN's PLAY + a device's key: the device
                                                         * in view, an effect in the fixture; else a second row; b:N black key N) */
        k = p->n ? ct_black(p->n - 1) : ct_eff == CE_FX_SWITCH && ctl_modern ? ct_black((int)pg_cur_dev)
            : ct_black(hold == 13u || hold == 11u ? 0 : 1);
        ct_key(k, 1);
        if (how == CW_HOLD1S || how == CW_HOLD2S)       /* (HOME + a black key held 1 s: the palette's save; MODERN's REC + a
                                                         * track's key held 2 s: its pattern cleared) */
            later(how == CW_HOLD2S ? 2100u : 1100u);
        ct_key(k, 0);
        break;
    case CK_ANY:
        ct_key(26, 1);                                  /* (the top key: a pitch out of the view) */
        ct_key(26, 0);
        break;
    case CK_KEYS:
        ct_key(ct_white(CT_STEP), 1);
        ct_key(ct_white(CT_STEP), 0);
        break;
    case CK_CHORD:
        ct_key(ct_white(CT_STEP), 1);
        ct_key(ct_white(CT_STEP + 2), 1);
        ct_key(ct_white(CT_STEP), 0);
        ct_key(ct_white(CT_STEP + 2), 0);
        break;
    case CK_TOP:                                        /* (the top key: G5, the 3rd inversion's) */
        ct_key(26, 1);
        ct_key(26, 0);
        break;
    }
}
/* the row's gesture, alternative alt. What some effects need besides the row's own words: a lock's rows are a lock
 * page's, which ALGO picks first with the step held (#524); a clear and a delete ask first, REC again does it (#231) */
/* the key whose notes the shown track has (MODERN's erase): a black key on a drum grid, else any */
static uint32_t ct_note_key(void)
{
    const uint32_t *ws;
    int mod = seq_module(), nn = mod >= 0 ? eng_steps_notes((uint32_t)mod, &ws) : 0, i, p;
    uint32_t n;
    for (n = 0; n < 27u; n++)
        if ((p = sr_pitch(seq_map(), n)) >= 0 && (seq_map() < 0 || seq_black(n) >= 0))
            for (i = 0; i < nn; i++)
                if ((ws[i] >> 19 & 127u) && ((ws[i] >> 12) & 127u) == (uint32_t)p)
                    return n;
    return 26u;
}
static void ct_drive(const ctl_row_t *r, uint32_t alt, int dir)
{
    ct_held_lpg = seq_lpg;
    ct_eff = r->effect;
    if (ctl_modern && r->effect == CE_CLEAR_ALL) {     /* (MODERN, G1: on TRACKS ALGO to the track's second four, K4 CLEAR
                                                         * ALL right arms it, GLO held 2 s clears) */
        enc(1, 1);
        enc(5, 1);
        ct_down(BTN_GLO);
        later(2100);
        ct_up(BTN_GLO);
        later(50);
        return;
    }
    if ((r->effect == CE_UNDO || r->effect == CE_REDO) && ct_mod >= 0 && !ct_undo_made) {   /* (#333: a change to take back,
                                                         * made as a take would; MODERN's redo: taken back first) */
        eng_undo_begin(0);
        eng_steps_toggle((uint32_t)ct_mod, 5u, 60u, STEP_VEL);
        eng_undo_end();
        if (r->effect == CE_REDO)
            seq_undo_press();
    }
    if (r->first != CH_NONE) {                          /* (ENV then SEL: ENV tapped first, on the page it opens) */
        tap(r->first);
        later(500);
    }
    if (r->where == CX_END)                             /* (on END: the SONG page's cursor past the last entry) */
        song_cur = (uint8_t)eng_song_len(song_sel);
    if (r->all) {                                       /* (pressed together: down in order, held, up in reverse; MODERN's
                                                         * held button first, a key or a knob last) */
        uint32_t k, key = 0;
        if (r->hold != CH_NONE)
            ct_down(r->hold);
        for (k = 0; k < r->all; k++) {
            const ctl_part_t *q = &r->alt[k];
            if (q->kind == CK_BUTTON)
                ct_down(q->id);
            else if (q->kind == CK_KNOBS)
                ct_part(q, CW_PRESS, dir, r->hold);
            else
                ct_key(key = ct_note_key(), 1);
        }
        if (r->effect == CE_ERASE_KEY)                  /* (the playhead passes its notes: a pass and more) */
            for (k = 0; k < 120u; k++) {
                blocks(20);
                loop();
            }
        if (r->how == CW_HOLD2S)
            later(2100);
        for (k = r->all; k-- > 0;) {
            const ctl_part_t *q = &r->alt[k];
            if (q->kind == CK_BUTTON)
                ct_up(q->id);
            else if (q->kind != CK_KNOBS)
                ct_key(key, 0);
        }
        if (r->hold != CH_NONE)
            ct_up(r->hold);
    } else if (r->hold == CH_STEP) {                    /* (MODERN: step record's cursor is the held step, no key held) */
        uint32_t n = ct_white(CT_STEP);
        if (!sr_on)
            ct_key(n, 1);
        if (r->effect == CE_LOCK || (ctl_modern && r->effect == CE_LOCK_PAGE && r->alt[alt].id == 1u))
            enc(ctl_modern ? 0 : 1, 1);                 /* (ALGO: the device's first page to lock; MODERN: SELECT, the
                                                         * first device, D-1932) */
        ct_part(&r->alt[alt], r->how, r->effect == CE_CHANCE && ctl_modern ? -1 : dir, r->hold);   /* (MODERN's K4: left
                                                         * lowers it from 100 %) */
        ct_held_lpg = seq_lpg;
        if (!sr_on)
            ct_key(n, 0);
    } else if (r->hold == CH_ROW) {                     /* (a drum row's black key held: the second row) */
        uint32_t n = ct_black(1);
        ct_key(n, 1);
        ct_part(&r->alt[alt], r->how, dir, r->hold);
        ct_key(n, 0);
    } else if (r->hold == CH_LAYER) {                   /* (MODERN: SEQ held + HOME, its layer locked open) */
        ct_down(BTN_SEQ);
        ct_part(&r->alt[alt], r->how, dir, BTN_SEQ);
        ct_up(BTN_SEQ);
    } else if (r->effect == CE_ERASE_KEY) {             /* (MODERN: REC held + a key during a take; the playhead passes its
                                                         * notes, a pass and more) */
        uint32_t key = ct_note_key(), k;
        ct_down(r->hold);
        ct_key(key, 1);
        for (k = 0; k < 120u; k++) {
            blocks(20);
            loop();
        }
        ct_key(key, 0);
        ct_up(r->hold);
    } else if (r->hold != CH_NONE) {
        ct_down(r->hold);
        if (r->effect == CE_LIVE_ERASE_NOTES) {         /* (#1900: the erase lasts while its button is down, the playhead
                                                         * moving on meanwhile) */
            ct_down(r->alt[alt].id);
            blocks(50);
            loop();
            ct_up(r->alt[alt].id);
        } else {
            if (ctl_modern && r->hold == BTN_EDIT && (r->effect == CE_PATTERN_NEW || r->effect == CE_PATTERN_LOAD))
                enc(1, 1);                              /* (MODERN, G1: EDIT's bar turned to its second four, LOAD and KEEP) */
            ct_part(&r->alt[alt], r->how, dir, r->hold);
        }
        if ((!ctl_modern && (r->effect == CE_CLEAR || r->effect == CE_DELETE_ENTRY || r->effect == CE_CLEAR_ALL))
            || (ctl_modern && r->effect == CE_CLEAR && r->hold == BTN_SEQ))
            ct_part(&r->alt[alt], r->how, dir, r->hold);   /* (a clear asks first, REC again does it: CLASSIC's, and MODERN's
                                                         * SEQ + REC, D-1927; MODERN's other clears are a hold) */
        ct_held_lpg = seq_lpg;                          /* (the lock stop before the held button's release) */
        ct_up(r->hold);
    } else
        ct_part(&r->alt[alt], r->how, dir, r->hold);
    later(50);
}

/* what the row's state needs before its snapshot: K2 / K3 in step record on the roll set the cursor's step's notes
 * (D-1577), so the step gets one */
static void ct_prep(const ctl_row_t *r)
{
    if (ctl_modern && r->effect == CE_NOTE_COPY && !sr_on && ct_mod >= 0 && seq_map() >= 0) {   /* (MODERN, G1: SAVE + white
                                                         * key n copies the step touched last: an empty step of the row tapped
                                                         * on first, step 3 emptied for the copy) */
        uint32_t note = seq_grid_note(seq_map(), seq_row), s;
        if (eng_steps_note((uint32_t)ct_mod, CT_STEP, note))
            eng_steps_toggle((uint32_t)ct_mod, CT_STEP, note, STEP_VEL);
        seq_sync(ct_mod);
        for (s = 0; s < 16u && (s == CT_STEP || eng_steps_note((uint32_t)ct_mod, s, note)); s++)
            ;
        ct_key(ct_white((int)s), 1);
        ct_key(ct_white((int)s), 0);
    }
    if (sr_on && ct_mod >= 0 && (r->effect == CE_NOTE_MOVE || r->effect == CE_NOTE_COPY || r->effect == CE_MICRO
        || ((r->effect == CE_RATCHET || r->effect == CE_CHANCE || r->effect == CE_VELOCITY || r->effect == CE_LENGTH) && r->hold == CH_STEP))
        && !vp_word(ct_mod, sr_k)) {
        eng_steps_toggle((uint32_t)ct_mod, sr_k, seq_map() >= 0 ? seq_grid_note(seq_map(), seq_row) : 60u, STEP_VEL);
        seq_sync(ct_mod);                               /* (MODERN: step record's cursor's step holds a note to edit) */
        loop();
    }
    if (sr_on && ct_mod >= 0 && seq_map() < 0 && (r->effect == CE_VELOCITY || r->effect == CE_LENGTH)
        && !eng_steps_note((uint32_t)ct_mod, sr_k, 60u)) {
        eng_steps_toggle((uint32_t)ct_mod, sr_k, 60u, STEP_VEL);
        seq_sync(ct_mod);
        loop();
    }
}

/* the sheet of state s's tab t lists row i now */
static int ct_listed(uint32_t i, uint32_t t)
{
    const char *r[HC_ROWS];
    uint32_t n = help_rows(t, r), k;
    for (k = 0; k < n; k++)
        if (help_line[k] != CTL_PATCH && CTL_LINE_ROW[help_line[k]] == i)
            return 1;
    return 0;
}

/* row i, which the sheet leaves out (controls.ts `listed: false`), works now: its line's condition holds */
static int ct_applies(uint32_t i)
{
    uint32_t l, c;
    for (l = 0; l < CTL_NLINES; l++)
        if (CTL_LINE_ROW[l] == i)
            return !((c = CTL_COND[l]) & 127u) || !HC_FN[c & 127u]() != !(c >> 7);
    return 0;
}

/* a text on the screen (SCREEN keeps the first SCR_CH characters of each) */
static int ct_shows(const char *t)
{
    char b[SCR_CH + 1u];
    scr_words(b, t, -1);                            /* (its knobs as the screen's text names them) */
    return on_screen(b);
}

/* every {list} line of the DEVICE tab (its spec from the factory region's HELP section), "{list}" made name, is a row of
 * the sheet now (and one is) */
static int ct_list_named(const char *name)
{
    const char *r[HC_ROWS];
    const uint8_t *l;
    uint32_t n = help_rows(0, r), k, lines = 0;
    for (l = CTL_SHEET[0][0][HS_DEVICE]; *l != CTL_END; l++) {
        char spec[HELP_LINE];
        const char *m = fc_help_str(fc_help(), *l, 1u, spec, sizeof spec) >= 0 ? strstr(spec, "{list}") : 0;
        char want[64];
        int found = 0;
        if (!m)
            continue;
        snprintf(want, sizeof want, "%.*s%s%s", (int)(m - spec), spec, name, m + 6);
        for (k = 0; k < n && !found; k++)
            found = !strcmp(r[k], want);
        if (!found)
            return 0;
        lines++;
    }
    return lines > 0u;
}

static void controls_suite(void)
{
    uint32_t i, s, t, v, alt, lay, rows = 0, runs = 0, bad = 0;
    pal_ix_t pal_was[PAL_N];
    memcpy(pal_was, pal_ix, sizeof pal_was);            /* (#1196: a palette whose every position holds a patch, so HOME + a
                                                         * black key switches) */
    for (i = 0; i < PAL_N; i++) {
        memset(&pal_ix[i], 0, sizeof pal_ix[i]);
        pal_ix[i].state = PAL_OK;
        snprintf(pal_ix[i].name, sizeof pal_ix[i].name, "ENTRY %u", (unsigned)i + 1u);
    }
    for (lay = 0; lay < CTL_NLAYOUTS; lay++)            /* (each layout's rows in its own sheet, #552) */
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
                for (alt = 0; alt < r->nalt; alt++) {
                    int shown = 0, ok = 0, dir;
                    for (v = 0; !ok && ct_enter(s, v); v++) {
                        if (help_state() != s || !(placed ? ct_listed(i, t) : ct_applies(i)))
                            continue;
                        shown = 1;
                        for (dir = 1; !ok && dir >= -1; dir -= 2) {
                            ct_snap_t b, a;
                            if (dir < 0 && (!ct_enter(s, v) || help_state() != s))
                                break;
                            if (dir < 0 && r->nalt == 2u)   /* (the other way: OCT+ first, then OCT- has a page to go back to) */
                                ct_drive(r, alt ^ 1u, 1);
                            ct_mod = seq_module();
                            ct_prep(r);
                            msg_text[0] = 0;
                            ct_take(&b);
                            ct_drive(r, alt, dir);
                            ct_take(&a);
                            ok = ct_effect(r->effect, &b, &a);
                            runs++;
                            if (getenv("CT_DEBUG") && !strcmp(getenv("CT_DEBUG"), r->id))   /* CT_DEBUG=<row id>: each run */
                                printf("      [%s v%u dir %d] page %u>%u dev %u>%u pg %u>%u sr %u/%u>%u/%u notes %d>%d acc %u>%u len %u>%u run %u>%u rec %u>%u"
                                       " mlen %d>%d trk %u>%u params %08x>%08x lbtn %d>%d song %u>%u del %u>%u msg '%s' ok %d\n", r->id, (unsigned)v, dir,
                                       b.page, a.page, b.dev, a.dev, b.devpage, a.devpage, b.sr_on, b.sr_k, a.sr_on, a.sr_k, b.notes_n, a.notes_n,
                                       b.acc_n, a.acc_n, b.len_sum, a.len_sum, b.run, a.run, b.rec, a.rec, b.mlen, a.mlen, b.trk, a.trk, b.params,
                                       a.params, b.list_btn, a.list_btn, b.song_len, a.song_len, b.del_at, a.del_at, msg_text, ok);
                            if (getenv("CT_DEBUG") && !strcmp(getenv("CT_DEBUG"), r->id))
                                printf("        sums notes %08x>%08x vel %u>%u lock %u>%u oct %d>%d\n", b.notes_sum, a.notes_sum, b.vel_sum, a.vel_sum, b.lock, a.lock, b.octave, a.octave);
                            if (getenv("CT_DEBUG") && !strcmp(getenv("CT_DEBUG"), r->id))
                                for (int q = b.mlen; q < a.mlen; q++)
                                    printf("        midi %02x %02x %02x\n", mlog[q][0], mlog[q][1], mlog[q][2]);
                        }
                    }
                    if (!shown || !ok) {
                        char what[96];
                        snprintf(what, sizeof what, "controls: %s %s (alternative %u) in %s%s: %s", CTL_LAYOUT_NAME[lay], r->id, (unsigned)alt + 1u,
                                 HS_NAME[s], t ? " (EVERYWHERE)" : "", shown ? "does not do what its row says" : "never shown in a fixture");
                        check(what, 0);
                        bad++;
                    }
                }
                rows++;
            }
    }
    ct_reset();                                         /* (MODERN's held layers closed first, as the settings' LAYOUT row
                                                         * finds them) */
    cfg.layout = 0;
    ctl_switched();
    ct_reset();
    printf("      (controls: %u rows in their states, %u gestures driven, %u wrong)\n", (unsigned)rows, (unsigned)runs, (unsigned)bad);
    /* the hint lines come from the table too: the SONG page's */
    {                                                   /* {list}: the Page button whose list shows, as the top bar names it */
        const char *r[HC_ROWS];
        uint32_t n = ct_enter(HS_DEVICE, 1) ? help_rows(0, r) : 0u;
        char name[16];
        if (n && !m1_panel_label((uint32_t)pg_list_btn, name))
            snprintf(name, sizeof name, "%s", PANEL_BTN_NAME[pg_list_btn]);
        check("a Page button's list: the sheet's {list} rows (controls.h) name it", n && ct_list_named(name));
        if (n && m1_panel()) {                          /* the patch's label for it, as the top bar; one too wide: the name */
            uint8_t *lab = (uint8_t *)m1_panel() + 4u + 3u * ENG_PANEL_LABEL;
            uint8_t was[ENG_PANEL_LABEL];
            int mod, wide;
            memcpy(was, lab, sizeof was);
            memset(lab, 0, ENG_PANEL_LABEL);
            memcpy(lab, "MOD", 3);
            mod = ct_list_named("MOD");
            memcpy(lab, "WWWWWWWWWW", ENG_PANEL_LABEL);
            wide = ct_list_named(PANEL_BTN_NAME[pg_list_btn]);
            memcpy(lab, was, sizeof was);
            check("  the patch's label for it (MOD); a label too wide for the line: the button's name", mod && wide);
        }
        if (n) {                                        /* the trail emptied under the list (a full trail): HOME still leaves it */
            trail_n = 0;
            tap(BTN_HOME);
            check("  HOME with the trail empty: the list closes", pg_list_btn < 0);
        }
    }
    check("the SONG page's two hint lines from the table", ct_enter(HS_SONG, 0) && ct_shows(HINT_SONG_1) && ct_shows(HINT_SONG_2));
    check("every row of the controls table does what it says in each state it works in (web/src/controls.ts)", bad == 0u);
    ct_reset();
    memcpy(pal_ix, pal_was, sizeof pal_was);
}

/* MODERN step record: LFO a rest or a tie, as LEGACY's (the owner 2026-12-19): no key held, the cursor's step cleared and
 * the cursor on one; keys held, their notes tied through the next step. On the piano roll and on the drum grid */
static uint32_t sr_len_any(int mod, uint32_t k)
{
    uint32_t note, len = 0;
    for (note = 0; note < 128u; note++)
        if (sr_len_at(mod, k, note) > len)
            len = sr_len_at(mod, k, note);
    return len;
}
static void modern_rest_suite(void)
{
    static const char *const NM[2] = {"the piano roll", "the drum grid"};
    char m[200];
    uint32_t v, key, k0;
    int mod, in, n0;
    cfg.layout = 1;
    for (v = 0; v < 2u; v++) {
        in = ct_enter(HS_STEP, v);
        mod = seq_module();
        sr_empty(mod);
        sr_held = 0;
        key = v ? ct_black(0) : K_C4;
        k0 = sr_k;
        sr_tap_key(key);
        enc(1, -1);                                     /* (ALGO: the cursor back onto the note) */
        n0 = sr_notes(mod);
        tap(BTN_LFO);
        snprintf(m, sizeof m, "MODERN step record on %s: LFO with no key held clears the cursor's step and moves the cursor on one", NM[v]);
        check(m, in && sr_on && n0 >= 1 && sr_k == k0 + 1u && sr_notes(mod) == 0 && sr_len_any(mod, k0) == 0u);
        sr_down(key);
        tap(BTN_LFO);
        sr_up(key);
        snprintf(m, sizeof m, "  %s: a key held + LFO ties its note through the next step, the cursor after it", NM[v]);
        check(m, sr_notes(mod) == 1 && sr_len_any(mod, k0 + 1u) == 2u && sr_k == k0 + 3u);
        if (sr_on)
            tap(BTN_REC);
        later(300u);
    }
    page_show(0);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
}

/* MODERN: a step in hand on the piano roll (SEL + a white key), a key adds its pitch to the step or deletes it, as REC + a
 * key in step record (the owner 2026-12-19) */
static void hand_roll_suite(void)
{
    uint32_t k = CT_STEP, p;
    int mod, in, added, lit, gone;
    cfg.layout = 1;
    in = ct_enter(HS_ROLL, 0);
    mod = seq_module();
    sr_empty(mod);
    ct_down(BTN_SEL);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    ct_up(BTN_SEL);
    in = in && hand_on() && seq_held == (int)k;
    p = (uint32_t)(53 + K_C4 + 12 * octave);
    ct_key(K_C4, 1);
    ct_key(K_C4, 0);
    later(100);
    added = sr_len_at(mod, k, p) == 1u && sr_notes(mod) == 1 && hand_on() && page == PAGE_SEQ;
    lit = (host_led_mask(fm1_led_mid, 14) >> K_C4 & 1u) != 0u;
    ct_key(K_C4, 1);
    ct_key(K_C4, 0);
    later(100);
    gone = sr_notes(mod) == 0 && hand_on();
    check("MODERN, a step in hand on the piano roll: an unlit key adds its pitch to the step (one step), its key lit",
          in && added && lit);
    check("  the same key again (lit): the note deleted, the step still in hand", gone);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
}

/* MODERN: the keys light only for what they mean on the page, no C dim as a place marker (the owner 2026-12-19); LEGACY
 * keeps its C */
static void c_lights_suite(void)
{
    uint32_t v, c = 0, l;
    int in = 0;
    for (l = 0; l < 2u; l++) {
        cfg.layout = 1u - l;
        for (v = 0; v < 2u; v++) {
            in += (v ? ct_enter(HS_STEP, 0) : ct_enter(HS_ROLL, 0)) != 0;
            later(100);
            c |= (host_led_mask(fm1_led_dim, 14) >> K_C4 & 1u) << (l * 2u + v);
            if (sr_on)
                tap(BTN_REC);
            later(100);
        }
    }
    check("MODERN, the piano roll and step record on it: C4's key not lit as a place marker", in == 4 && !(c & 3u));
    check("  LEGACY: the Cs still dim on the roll's keyboard and in step record", (c & 12u) == 12u);
    page_show(0);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
}

/* MODERN step record on the piano roll: OCT- held + K1 the cursor step's micro timing, K1's cell showing it while OCT- is
 * held (MICRO +3/24), the other cells as they were (the owner 2026-12-19) */
static void sr_micro_suite(void)
{
    char bar[300], b0[300], m[400];
    int mod, in;
    cfg.layout = 1;
    in = ct_enter(HS_STEP, 0);
    mod = seq_module();
    sr_empty(mod);
    sr_held = 0;
    sr_tap_key(K_C4);
    enc(1, -1);                                         /* (ALGO: the cursor back onto the note) */
    later(HL_VIEW_MS + 100u);
    hl_bar_text(b0, sizeof b0);
    ct_down(BTN_OCT_DOWN);
    enc(2, 3);
    later(100u);
    hl_bar_text(bar, sizeof bar);
    snprintf(m, sizeof m, "MODERN step record on the roll: OCT- held + K1 three clicks, the note 3/24 late and K1's cell MICRO +3/24 "
             "(%s; before %s)", bar, b0);
    check(m, in && sr_on && strstr(bar, "MICRO") && hv_mask == 1u && strstr(bar, "+3/24") && ENG_TIME_MICRO(eng_steps_time((uint32_t)mod, sr_k, 60u)) == 3 && strstr(bar, "VEL") && strstr(bar, "LEN"));
    ct_up(BTN_OCT_DOWN);
    later(HL_VIEW_MS + 100u);
    hl_bar_text(bar, sizeof bar);
    check("  OCT- let go: K1's cell back to MOVE", !strstr(bar, "MICRO") && strstr(bar, "MOVE"));
    if (sr_on)
        tap(BTN_REC);
    page_show(0);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
}
