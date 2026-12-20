/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* What a row of the controls table (web/src/controls.ts, controls.h CTL_ROW's effect) did: a snapshot of what the rows'
 * effects are checked on, before and after a gesture, and each effect kind's check. Shared by controls_test.h (#553: every
 * row driven in a fixture) and fm1_sim.c (tools/fm1_sim: which row each of a naive owner's actions triggered). The
 * includer defines CT_STEP (the step whose white key a step-record gesture pressed) and the hooks the snapshot reads:
 * saved, presets_stepped, mlog / mlen / sent (MIDI out), pal_requests, pal_saves, host_updates, host_defaults. */
/* what a row's effect is checked on */
typedef struct {
    uint32_t page, sr_on, sr_k, preview, run, once, rec, saved, stepped, dev, devpage, menu_pg, menu_ar, man_top, updates, cfg_sum, out_off;
    int32_t octave, tempo, list_btn, list_step;
    uint32_t params, mutes, trk, row, roll_lo, seq_pg, pattern, lpg, locks;
    eng_mset_t arms;                                    /* (all 128 modules: a big patch's tracks sit above 31, #721) */
    int32_t notes_n;
    uint32_t notes_sum, acc_n, len_sum, vel_sum, chance_sum, pitch_sum, cond_n, ratchet_sum;
    int32_t micro_sum;
    uint32_t song_sel, song_cur, song_len, song_sum, song, clear_at, del_at, msg_sum;
    int32_t cue;                                        /* the SONG page's entry cued (#1899), -1 none */
    uint32_t song_row, song_pg, song_cx;                /* MODERN's SONG: the selected row, the 16 entries on screen, the
                                                         * cursor (D-1998) */
    uint32_t fx_focus;                                  /* the device in focus is an effect in an FX drawer (fx_focus_effect) */
    uint32_t fx_on;                                     /* the effects switched on (eng_fx_on, bit e) */
    uint32_t bank;                                      /* the drum bank (D-520) */
    uint32_t stored, store_sum, pat_sum;                /* the pattern store (#901): its entries, their ids and hashes, and
                                                         * the selected pattern's notes on every track */
    int mlen;
    uint32_t learn;                                     /* MIDI learn (#1067, midi_learn.c learn_live): 0 none, 1 a row, 2 a control */
    uint32_t pal_go, pal_save;                          /* the palette (#1196): palette.c's switches and saves asked (the stubs) */
    int32_t slen;                                       /* the shown track's length (D-838: a double), 0 none */
    uint32_t br;                                        /* the stored patterns' browser's cursor (#1202 G8), 0 closed */
    int32_t rowoff_sum;                                 /* every Drum map's row offsets, off1..off8 (D-844), Q16 */
    int32_t swing8;                                     /* the shown track's pattern playing plays SWING NOTE 8THS (#1930) */
    uint32_t lock, vpg;                                 /* MODERN (#552): a layer locked open (lay_lock_bit); TRACKS' page, a
                                                         * held layer's four (g1s.lay_pg) */
    int32_t hand;                                       /* MODERN: the step in hand (D-1930), -1 none */
    uint32_t take;                                      /* MODERN's SONG: its take (song_rec, D-1995) */
} ct_snap_t;
static int ct_mod;                                      /* the track shown when the gesture began, -1 none */
static uint32_t ct_pre_dev, ct_pre_pg;                  /* the device page before the Page button's press (ct_page_button) */
static uint32_t ct_held_lpg;                            /* ALGO's lock stop (seq_lpg) just before a held step's release */
static uint32_t ct_eff;                                 /* the effect of the row ct_drive drives */
static int ct_undo_made;                                /* the change an undo or redo row takes back made already (pal_wait_test.h) */

static uint32_t ct_fnv(uint32_t h, uint32_t v) { return (h ^ v) * 0x01000193u; }
static uint32_t ct_params(void)
{
    uint32_t h = 0x811c9dc5u, m, p;
    for (m = 0; (int)m < eng_nmodules(); m++)
        for (p = 0; eng_type(m) >= 0 && p < DEFS[eng_type(m)].npar; p++)
            h = ct_fnv(h, (uint32_t)eng_get_param(m, p));
    return h;
}
static void ct_take(ct_snap_t *s)
{
    uint32_t i, k;
    int panel = eng_find(T_FM1);
    memset(s, 0, sizeof *s);
    s->page = page;
    s->sr_on = sr_on;
    s->preview = sr_preview;
    s->sr_k = sr_k;
    s->run = (uint32_t)eng_transport_running();
    s->once = (uint32_t)eng_once_state();
    s->rec = seq_rec;
    s->saved = (uint32_t)saved;
    s->stepped = (uint32_t)presets_stepped;
    pages_ensure();
    s->dev = pg_cur_dev;
    s->devpage = pg_cur_page;
    s->list_btn = pg_list_btn;
    s->list_step = pg_list_step;
    s->menu_pg = menu_pg;
    s->menu_ar = menu_area();
    s->learn = (uint32_t)learn_live();
    s->pal_go = (uint32_t)pal_requests;
    s->pal_save = (uint32_t)pal_saves;
    s->man_top = man_top;
    s->updates = (uint32_t)(host_updates + host_defaults);
    s->cfg_sum = ct_fnv(ct_fnv(ct_fnv(ct_fnv(ct_fnv(ct_fnv(ct_fnv(0, cfg.ch), cfg.midi_out), cfg.count_in), cfg.quick), (uint32_t)gt_patch), cfg.clock_in),
                       cfg.quantize);
    s->out_off = out_off;
    s->lock = lay_lock_bit;
    s->vpg = df_pg | (uint32_t)g1s.lay_pg << 1;
    s->hand = hand_on() ? seq_held : song_hand >= 0 ? 100 + song_hand : -1;   /* (SONG's entry in hand: 100 + it) */
    s->octave = octave;
    s->tempo = (panel >= 0 ? eng_get_param((uint32_t)panel, FM1_P_TEMPO) : 0) + (int32_t)eng_tempo_global_get();
    s->params = ct_params();
    s->fx_focus = (uint32_t)fx_focus_effect();
    for (i = 0; i < eng_fx_count(); i++)
        s->fx_on |= (uint32_t)eng_fx_on(i) << i;
    s->bank = page == PAGE_SONG ? song_row & 56u : drum_bank;   /* (MODERN's SONG: OCT's eight rows of patterns) */
    for (i = 0; (int)i < eng_nmodules(); i++)
        for (k = 0; eng_type(i) == T_DRUMMAP && k < ENG_DRUM_ROWS; k++)
            s->rowoff_sum += eng_get_param(i, DRUMMAP_P_OFF1 + k);
    s->arms = eng_arm_mask_get();
    for (i = 0; (int)i < eng_steps_count(); i++) {      /* (a track's mute, and its drum rows', #1510: mixed in) */
        uint32_t rw[4], q;
        s->mutes |= (uint32_t)(eng_steps_muted((uint32_t)eng_steps_module(i)) != 0) << i;
        if (eng_steps_row_mutes_get((uint32_t)eng_steps_module(i), rw))
            for (q = 0; q < 4u; q++)
                s->mutes ^= (rw[q] * 0x9e3779b9u + q + i) & ~0xFFFFu;
    }
    s->trk = seq_trk;
    s->row = seq_row;
    s->roll_lo = seq_roll_lo;
    s->seq_pg = seq_pg;
    s->pattern = (uint32_t)eng_pattern();
    s->lpg = seq_lpg;
    s->locks = (uint32_t)eng_locks_count();
    s->notes_sum = 0x811c9dc5u;
    if (ct_mod >= 0) {
        const uint32_t *w;
        int n = eng_steps_notes((uint32_t)ct_mod, &w);
        s->notes_n = n;
        for (k = 0; (int)k < n; k++) {
            s->notes_sum = ct_fnv(s->notes_sum, w[k]);
            s->acc_n += ((w[k] >> 19) & 127u) == ACCENT_VEL;
            s->len_sum += (w[k] >> 6) & 63u;
            s->vel_sum += (w[k] >> 19) & 127u;
            s->chance_sum += (w[k] >> 26) & 31u;
            s->cond_n += (w[k] >> 19 & 127u) && ((w[k] >> 26) & 31u) == ENG_NOTE_COND;
            if (ENG_IS_TIME(w[k])) {                    /* (#675, #677) */
                s->ratchet_sum += ENG_TIME_RATCHET(w[k]) - 1u;
                s->micro_sum += ENG_TIME_MICRO(w[k]);
            }
            s->pitch_sum += (w[k] >> 12) & 127u;
        }
    }
    s->song_sel = song_sel;
    s->song_cur = song_cur;
    s->song_row = song_row;
    s->song_pg = song_pg;
    s->song_cx = song_cx;
    s->song_len = (uint32_t)eng_song_len(song_sel);
    s->song_sum = 0x811c9dc5u;
    for (k = 0; (int)k < eng_song_len(song_sel); k++)
        s->song_sum = ct_fnv(s->song_sum, (uint32_t)eng_song_get(song_sel, k));
    s->song = (uint32_t)eng_song();
    s->take = song_rec;
    s->cue = eng_song_cued();
    s->clear_at = seq_clear_at;
    s->del_at = song_del_at;
    s->msg_sum = 0x811c9dc5u;
    for (k = 0; msg_text[k]; k++)
        s->msg_sum = ct_fnv(s->msg_sum, (uint8_t)msg_text[k]);
    s->mlen = mlen;
    s->slen = ct_mod >= 0 ? seq_len(ct_mod) : 0;
    s->swing8 = ct_mod >= 0 ? eng_swing8((uint32_t)ct_mod, (uint32_t)eng_pattern_playing((uint32_t)ct_mod)) : -1;
    {
        pt_info_t in;
        uint32_t id = 0, t;
        s->stored = pt_count();
        s->br = seq_br_at;
        s->store_sum = s->pat_sum = 0x811c9dc5u;
        while (!pt_next(id, &in))
            s->store_sum = ct_fnv(ct_fnv(s->store_sum, id = in.id), in.hash);
        for (t = 0; (int)t < eng_steps_count() && eng_pattern() >= 0; t++) {
            const uint32_t *w;
            uint32_t m = (uint32_t)eng_steps_module(t), p = (uint32_t)eng_pattern();
            int n = eng_pattern_has(m, p) ? eng_pattern_notes(m, p, &w) : -1;
            s->pat_sum = ct_fnv(s->pat_sum, (uint32_t)n);
            for (k = 0; (int)k < n; k++)
                s->pat_sum = ct_fnv(s->pat_sum, w[k]);
        }
    }
}

/* the row's effect from b (before) to a (after) */
static int ct_effect(uint32_t e, const ct_snap_t *b, const ct_snap_t *a)
{
    int moved = a->page != b->page || a->dev != b->dev || a->devpage != b->devpage || a->list_btn != b->list_btn;
    int same_notes = a->notes_n == b->notes_n;
    switch (e) {
    case CE_TRANSPORT: return a->run != b->run;
    case CE_PLAY_ONCE: return a->run != b->run || a->once != b->once;   /* (stopped: the count-in; running: a stop) */
    case CE_RECORD: return a->rec != b->rec;
    case CE_HAND: return a->hand >= 0 && b->hand < 0 && a->page == b->page;   /* (MODERN: SEL + a white key, the step stays
                                                         * in hand once both are let go, D-1930) */
    case CE_SEQ_SET:                                    /* (MODERN, G1: SEQ, STEPS; on STEPS, SONG: D-1981) */
        return b->page == PAGE_SEQ ? a->page == PAGE_SONG : a->page == PAGE_SEQ;
    case CE_SAVE: return a->saved != b->saved;
    case CE_BACK: return moved || (b->sr_on && !a->sr_on);
    case CE_MENU: return a->page == PAGE_MENU && b->page != PAGE_MENU;
    case CE_ENV: return a->page == PAGE_ENV && b->page != PAGE_ENV;
    case CE_SEQ: return a->page == PAGE_SEQ && b->page != PAGE_SEQ;
    case CE_FX_OPEN: return a->page == 0u && a->fx_focus && (b->page != 0u || !b->fx_focus || a->dev != b->dev);
    case CE_FX_SWITCH: return a->fx_on != b->fx_on && !moved && mset_eq(a->arms, b->arms);   /* (D-947: SEL on an FX drawer
                                                         * effect's page switches it, the page stays, nothing armed) */
    case CE_OCTAVE: case CE_KEYS_OCTAVE: return a->octave != b->octave;
    case CE_TEMPO: return a->tempo != b->tempo || (sb_on && a->msg_sum != b->msg_sum);   /* (sandbox: the editor's) */
    case CE_PATCH: return a->stepped != b->stepped;
    case CE_STORE: return a->msg_sum != b->msg_sum;     /* (dp_store says what it stored) */
    case CE_ARM: return !mset_eq(a->arms, b->arms);
    case CE_MUTE: return a->mutes != b->mutes;
    case CE_FOCUS: return a->dev != b->dev;
    case CE_DEVICE_PAGE: return a->devpage != b->devpage;
    case CE_LIST_BACK:                                  /* (the list closed, the page before the button's press back) */
        return b->list_btn >= 0 && a->list_btn < 0 && a->page == 0u && a->dev == ct_pre_dev && a->devpage == ct_pre_pg
            && (b->dev != ct_pre_dev || b->devpage != ct_pre_pg);
    case CE_LIST_PAGE: return a->list_step != b->list_step || a->dev != b->dev || a->devpage != b->devpage;
    case CE_PRESET: case CE_PARAM: case CE_FINE: return a->params != b->params;
    case CE_SWING_NOTE: return a->swing8 != b->swing8 && a->params == b->params && a->page == b->page;   /* (#1930: no row
                                                         * moved, SEL's release opened no SONG page) */
    case CE_STEP: return a->notes_n != b->notes_n;
    case CE_ROW: return a->row != b->row;
    case CE_ROLL_VIEW: return a->roll_lo == b->roll_lo + 8u || a->roll_lo + 8u == b->roll_lo;
    case CE_ROLL_PITCH:                                 /* (the selected pitch, a pitch up or down) */
        return a->roll_lo - a->row == b->roll_lo - b->row + 1u || a->roll_lo - a->row + 1u == b->roll_lo - b->row;
    case CE_JUMP: return a->roll_lo != b->roll_lo;
    case CE_TRACK: return a->trk != b->trk || (eng_steps_count() == 1 && a->msg_sum != b->msg_sum);   /* (MODERN's PRESET, one
                                                         * track: PATTERNS: HOLD PLAY, D-1997, D-2004) */
    case CE_PATTERN: return a->pattern != b->pattern;
    case CE_ACCENT: return a->acc_n != b->acc_n;
    case CE_TIE: return a->len_sum != b->len_sum;
    case CE_DRONE: return a->notes_sum != b->notes_sum || a->msg_sum != b->msg_sum;   /* (an empty row: NOTHING TO DRONE) */
    case CE_STEP_RECORD: return a->sr_on && !b->sr_on;
    case CE_STEP_RECORD_AT: return a->sr_on && !b->sr_on && a->sr_k == (uint32_t)CT_STEP;
    case CE_VELOCITY: return same_notes && a->vel_sum != b->vel_sum;
    case CE_CHANCE: return same_notes && a->chance_sum != b->chance_sum;
    case CE_PITCH: return same_notes && a->pitch_sum != b->pitch_sum;
    case CE_LOCK_PAGE: return ct_held_lpg != b->lpg;   /* (while the step is held: its release goes back to the grid, #1213) */
    case CE_LOCK: return a->locks != b->locks;
    case CE_SONG_PAGE: return a->page == PAGE_SONG && b->page != PAGE_SONG;
    case CE_CLEAR: return (a->notes_n == 0 && b->notes_n > 0) || (a->page == PAGE_SONG && b->song_len && !a->song_len);   /* (MODERN's
                                                         * SONG: the song) */
    case CE_STEPS_PAGE: return a->seq_pg != b->seq_pg;
    case CE_WRITE: return a->notes_n > b->notes_n && a->sr_k != b->sr_k;   /* (on an empty track) */
    case CE_CHORD: return a->notes_n >= b->notes_n + 2 && a->sr_k != b->sr_k;
    case CE_REST: case CE_CURSOR: return a->sr_k != b->sr_k && same_notes;
    case CE_BACK_CLEAR: return a->sr_k != b->sr_k && a->notes_n <= b->notes_n;
    case CE_STEP_NOTE: return a->notes_n != b->notes_n && a->sr_k == b->sr_k && a->sr_on;   /* (D-1577: a note added to the
                                                        * cursor's step, the cursor staying) */
    case CE_LENGTH: return same_notes && a->len_sum != b->len_sum && a->vel_sum == b->vel_sum;
    case CE_LIVE: return a->run && !b->run;
    case CE_END: return b->sr_on && !a->sr_on;
    case CE_PREVIEW: return a->preview != b->preview && a->sr_on && a->sr_k == b->sr_k && a->notes_sum == b->notes_sum;
    case CE_PLAY_NOTES: return a->notes_sum == b->notes_sum && sent(b->mlen, 0x90u | cfg.ch, 79u + 12u * octave, STEP_VEL);
    case CE_TAKE_ACCENT: return a->acc_n != b->acc_n || sent(b->mlen, 0x90u | cfg.ch, 57u + 12u * octave, ACCENT_VEL);
    case CE_TAKE: return a->notes_sum != b->notes_sum;
    case CE_ENTRY: return a->song_cur != b->song_cur || a->song_row != b->song_row || a->song_pg != b->song_pg || a->hand != b->hand
        || a->song_cx != b->song_cx;
    case CE_ENTRY_PATTERN: case CE_TRANSPOSE: case CE_REPEAT: return a->song_len == b->song_len && a->song_sum != b->song_sum;
    case CE_ENTRY_SWITCH: return a->song_len != b->song_len || a->song_sum != b->song_sum;   /* (MODERN's white key: entry n
                                                         * switched to the selected row, deleted, or added up to) */
    case CE_ADD_ENTRY: return a->song_len == b->song_len + 1u;
    case CE_DUP_ENTRY: return a->song_len == b->song_len + 1u || (ctl_modern && a->song_len == b->song_len && a->song_sum != b->song_sum);
    case CE_SONG_PLAY: return a->song != b->song;
    case CE_SONG: return a->song_sel != b->song_sel;
    case CE_SONG_CUE: return a->cue != b->cue || (ctl_modern && a->song != b->song);   /* (MODERN stopped: the song on, D-1983) */
    case CE_DELETE_ENTRY: return a->song_len + 1u == b->song_len;
    case CE_SONG_TAKE: return a->take != b->take && !a->rec && a->page == b->page;   /* (MODERN's SONG: REC begins a take of
                                                         * the patterns played, or ends it; no notes record, D-1995) */
    case CE_BACK_STEPS: return b->page == PAGE_SONG && a->page == PAGE_SEQ;
    case CE_MENU_AREA: return a->menu_ar != b->menu_ar;
    case CE_MENU_PAGE: return a->menu_pg != b->menu_pg && a->menu_ar == b->menu_ar;
    case CE_SCROLL: return a->man_top != b->man_top;
    case CE_SET: return a->cfg_sum != b->cfg_sum;
    case CE_SAVE_CLOSE: return a->saved != b->saved && a->page != PAGE_MENU;
    case CE_RUN_ROW: return a->updates != b->updates;
    case CE_ANALOG_OUT: return a->out_off != b->out_off && a->page == b->page && a->sr_on == b->sr_on && a->octave == b->octave && !help_on;   /* (HOME
                                                         * and the OCTs did nothing of their own, no sheet) */
    case CE_PATTERN_NEW: return a->stored == b->stored + 1u;
    case CE_PATTERN_LOAD: return a->msg_sum != b->msg_sum && a->pat_sum != b->pat_sum;
    case CE_CONDITION: return a->cond_n != b->cond_n;
    case CE_RATCHET: return a->ratchet_sum != b->ratchet_sum && a->micro_sum == b->micro_sum;
    case CE_MICRO: return a->micro_sum != b->micro_sum && a->ratchet_sum == b->ratchet_sum && a->seq_pg == b->seq_pg && a->octave == b->octave;
    case CE_LEARN_ROW: return b->learn == 1u && a->learn == 2u && a->params == b->params;   /* (a knob in learn mode: its row waits for a control, unmoved) */
    case CE_LEARN_MODE: return !b->learn && a->learn == 1u && a->page == b->page;   /* (HOME + SEL: learn mode, the page stays) */
    case CE_LEARN_END: return b->learn == 1u && !a->learn && a->page == b->page && a->devpage == b->devpage;   /* (HOME: learn mode ends, nowhere else) */
    case CE_LIVE_LOCK: return a->locks > b->locks && a->params == b->params && a->page == b->page;   /* (#519 Q2: a lock on the
                                                         * step playing, the row's own value as it was) */
    case CE_LIVE_ERASE: return a->locks < b->locks && a->params == b->params && a->page == b->page;   /* (SEQ's release
                                                         * opened no SEQ page) */
    case CE_LIVE_ERASE_NOTES: return a->notes_n < b->notes_n && a->params == b->params && a->page == b->page && a->rec && !seq_erase;
                                                        /* (#1900: notes gone, still recording; the erase let go with LFO,
                                                         * whose own job and SEQ's release's were not done) */
    case CE_PATTERN_COPY: return a->pattern != b->pattern && a->pat_sum == b->pat_sum && a->page == b->page;   /* (the copy
                                                         * selected: the same notes on every track; the page stays) */
    case CE_CLEAR_ALL: return b->notes_n > 0 && a->notes_n == 0 && !a->pattern && !a->song_len && !a->song && a->page == b->page;
    case CE_PATTERN_BROWSE: return a->page == b->page && ((a->br && !b->br) || (!a->stored && a->msg_sum != b->msg_sum));
                                                        /* (the browser open on the SEQ page; an empty store: the bar says so) */
    case CE_PALETTE_GO: case CE_PALETTE_SAVE: {         /* (#1196) the switch / the save asked once, the other not; the key
                                                         * played no note, the page stayed */
        int i, note = 0;
        for (i = b->mlen; i < a->mlen; i++)
            note |= (mlog[i][0] & 0xF0u) == 0x90u;
        return (e == CE_PALETTE_GO ? a->pal_go == b->pal_go + 1u && a->pal_save == b->pal_save
                                   : a->pal_save == b->pal_save + 1u && a->pal_go == b->pal_go)
            && !note && a->page == b->page;
    }
    case CE_PATTERN_DOUBLE: return b->slen > 0 && a->slen == 2 * b->slen && a->pattern == b->pattern && a->page == b->page
                                   && a->octave == b->octave && a->seq_pg == b->seq_pg;   /* (twice as long; OCT+'s own jobs not done) */
    case CE_PATTERN_HALVE: return b->slen > 1 && a->slen == b->slen / 2 && a->pattern == b->pattern && a->page == b->page
                                  && a->octave == b->octave && a->seq_pg == b->seq_pg;   /* (half as long; OCT-'s own jobs not done) */
    case CE_TAP_TEMPO: return (a->msg_sum != b->msg_sum || a->tempo != b->tempo) && a->page == b->page && a->run == b->run;   /* (D-1463:
                                                        * the first tap says TAP: TAP AGAIN; GLO opened nothing, PLAY did not run) */
    case CE_SHIFT: return a->notes_n == b->notes_n && a->notes_sum != b->notes_sum && a->trk == b->trk && a->row == b->row
                          && a->page == b->page;   /* (D-848: the notes moved, the track and row as they were) */
    case CE_UNDO: return a->notes_n == b->notes_n && a->notes_sum == b->notes_sum && !strcmp(msg_text, ctl_modern ? MSG_UNDONE_M : MSG_UNDONE)
                         && a->page == b->page;   /* (#333: ct_drive's change first, then the gesture took it back) */
    case CE_DRUM_BANK: return a->bank != b->bank && a->octave == b->octave && a->seq_pg == b->seq_pg && a->page == b->page;
    case CE_ROW_OFFSET: return a->rowoff_sum != b->rowoff_sum && a->notes_sum == b->notes_sum && a->bank == b->bank
                               && a->octave == b->octave && a->seq_pg == b->seq_pg && a->page == b->page;   /* (OCT's own jobs not done) */
    case CE_FILL: return a->msg_sum != b->msg_sum && a->page == b->page && a->notes_sum == b->notes_sum && a->mutes == b->mutes
                         && a->params == b->params && !eng_fill_on();   /* (FILL said, and let go with FX; FX's own job not done) */
    case CE_FILL_LATCH: return a->msg_sum != b->msg_sum && a->page == b->page && a->notes_sum == b->notes_sum && a->mutes == b->mutes
                               && a->params == b->params && eng_fill_on() == 2;   /* (#1903: latched past FX's release; FX's own job
                                                         * not done) */
    case CE_CHORD_BUTTON: {                             /* (#598) a chord button: its key under the split out, no note played;
                                                         * an inversion key (#1311): its key over the split */
        int i, btn = 0;
        for (i = b->mlen; i < a->mlen; i++)
            btn |= mlog[i][0] == 0x90u && ((mlog[i][1] >= 53u && mlog[i][1] <= 59u) || (mlog[i][1] >= 77u && mlog[i][1] <= 79u));
        return btn && (sr_on ? eng_steps_harm((uint32_t)ct_mod) : eng_keys_harm()) >= 0 && !moved;
    }
    case CE_EDITOR: {                                   /* sandbox mode: out as MIDI to the editor, nothing here moved (D-232) */
        int i, cc = 0;
        for (i = b->mlen; i < a->mlen; i++)
            cc |= mlog[i][0] == 0xB0u;
        return cc && !moved && a->params == b->params && a->run == b->run && a->saved == b->saved;
    }
    /* MODERN (#552 stage 2) */
    case CE_LOCK_LAYER: return a->lock && !b->lock && a->page == b->page;   /* (locked open; HOME went nowhere) */
    case CE_ERASE_KEY: return a->notes_n < b->notes_n && a->page == b->page;   /* (the key's notes the playhead passed) */
    case CE_REDO: return !strcmp(msg_text, MSG_REDONE) && a->page == b->page;   /* (ct_drive's change, taken back, back again) */
    case CE_NOTE_MOVE: return (a->notes_n == b->notes_n && a->notes_sum != b->notes_sum && a->page == b->page)
                              || (a->page == PAGE_SONG && a->song_len == b->song_len && a->song_sum != b->song_sum);   /* (SONG: an
                                                         * entry moved) */
    case CE_NOTE_COPY: return a->notes_n > b->notes_n && a->page == b->page;
    case CE_STEP_VALUES: return (a->vel_sum != b->vel_sum || a->len_sum != b->len_sum || a->chance_sum != b->chance_sum
                                 || a->pitch_sum != b->pitch_sum || a->cond_n != b->cond_n) && a->page == b->page;
    case CE_KNOB_PAGE: return a->vpg != b->vpg && a->page == b->page;
    default: return 0;
    }
}
