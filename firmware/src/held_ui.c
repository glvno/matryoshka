/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The held layers (D-1900, D-1901, D-1902; MODERN's, G1: D-1914..D-1921): a button that is the held part of a combination
 * (controls.h HL_BTN: SEQ, PLAY, HOME, ENV, REC, SEL, FX, SAVE, GLO, EDIT, LFO), held alone a moment with no other control used
 * since its press, shows what it does with
 * another control where the FM-1 is: each row of the controls table held with it that works in the state, its condition
 * holding (controls.h HL_*). The rows whose other control is a key label the keys on the key side, along the right edge
 * in the palette's design (pal_ui.c, D-942): the legend band, the white key ends and the black keys, each key named by what
 * it acts on (a track, a drum row, a step, a pitch), sky when on (armed, soloed), grey when muted, grey and blank with
 * nothing behind it, plain and blank when it keeps its own job; key n is thing n of the set on screen (a device on SOUND, a
 * track, a drum row, a pattern on TRACKS, a step, a song entry), OCT under the verb its next ones (g1s.verb_pg, D-1919).
 * HL_TRACKS shows tracks and a free key, HL_PALETTE the palette. A settings knob opens GLO's bar. The other rows are
 * the bottom bar's entries, flowed as the hint lines are after a tag (SEQ +). Both sides are overlays over the page,
 * which draws at its full size under them, plain (lcd_ovl.h OVL_HELD): the key side from the top bar down to its last
 * key with a name (a black one: the white key under it too), at least the first seven keys (D-1972), the page under it
 * showing; the bar as tall as its lines over the page's foot, across the whole width, or left of the key side with it
 * (the key side then down to the screen's foot). They open, change and close over the page as it is: only their own
 * rows drawn, and what they leave (lcd_ovl_move). The top bar stays whole. After the first combination only the side
 * used stays (a key closes the bar, a knob or another button the key side); a closed side stays closed until the
 * button's next press. It closes at the button's release, which does the button's own job only when neither a combination
 * was used nor its layer showed (the cancel rule, D-1917: panel.c marks it used as it opens). Never over a card or in sandbox
 * mode. It only
 * draws. Needs help_ui.c, seq_ui.c and pal_ui.c before it; panel.c calls hl_press, hl_release, hl_combo, hl_poll and
 * hl_draw. */

#define HL_VIEW_MS 600u                             /* held alone this long */
#define HL_PAGERS ((1u << HL_SEQ) | (1u << HL_SEL) | (1u << HL_PLAY) | (1u << HL_REC) | (1u << HL_SAVE) | (page || sb_on ? 0u : 1u << HL_FX))
#define HL_NONE 0xFFu
#define HL_KEYS 1u                                  /* the key side */
#define HL_BAR 2u                                   /* the bottom bar */
#define HB_PITCH 12u                                /* the bar's lines (controls-h.ts HL_LINES of them beside the key side) */
#define KS_W (240u - OVL_SX)                        /* the key side: 96 px (controls-h.ts HL_KEYS_W) */
#define KS_Y0 (OVL_SY0 + 16u)                       /* .. its keys, under the legend band */
#define KS_P 16u                                    /* a white key: F3 .. A4 whole, B4 in part */
#define KS_WE 30u                                   /* the white key ends' width; the black keys from there to the edge */
#define KS_BT 14u                                   /* a black key's thickness: FONT_S's line */
static const uint8_t KS_AT[8] = {1, 2, 3, 5, 6, 8, 9, 10};   /* black key i: on white key KS_AT[i]'s top edge (pal_ui.c
                                                     * PK_AT) */
enum { KM_PLAIN, KM_ON, KM_OFF, KM_NONE, KM_SAME };  /* a key: named; on (sky); muted (grey, named); nothing there (grey);
                                                     * its own job (plain, no name) */
static uint8_t hl_b = HL_NONE;                      /* the button whose layer shows (HL_BTN's index) */
static uint8_t hl_side;                             /* its sides showing */
static uint8_t hl_shut;                             /* its sides closed this hold (the first combination's rule) */
static uint8_t hl_due;                              /* its sides to draw */
static uint8_t hl_cand = HL_NONE;                   /* the button held alone since its press: its layer may open */
static uint8_t hl_used;                             /* .. a combination came first, or its layer showed: it opens no more */
static uint32_t hl_t0;                              /* .. fm1_ms of its press */
static uint32_t hl_sig;                             /* what the layer shows: its rows and the state */

/* HOME on STEPS: 1 pressed alone, 2 held its moment or used with an encoder. Like the step's lock view this
 * borrows the header and the knob row, never the grid. Only LFO may join it, to erase a row during a take. */
static uint8_t home_hold, home_dev;
static uint8_t lfo_mode;                           /* press owner: 1 step record, 2 live take, 3 take under HOME (knobs only) */
static int home_ready(void)
{
    return home_hold && page == PAGE_SEQ && !sr_on && seq_held < 0 && !help_on && !sb_on
        && (panel_held & ~(1u << BTN_LFO)) == (1u << BTN_HOME);
}
static const char *erase_hint(const ppage_t *pg, uint32_t k)
{
    if (!ctl_modern || !(panel_held >> BTN_LFO & 1u) || sb_on || pal_next != PAL_NONE
        || !(home_view() ? lfo_mode == 3u && home_ready() : !page && lfo_mode == 2u)
        || !hc_taking() || seq_lrec_track() < 0 || !pages_lockable(pg, k))
        return 0;
    return seq_lrec[k].on & LREC_ERASE ? "ERASE" : "ERASE?";
}
static void home_end(void)
{
    if (home_count)
        ui_rows();
    home_hold = home_count = 0;
}
static int home_changed(void)
{
    return home_dev != pg_cur_dev || !mset_eq(home_arms, eng_arm_mask_get());
}
static void home_move(int32_t select, int32_t algo)
{
    int moved = 0;
    if (home_hold != 2u || select || home_changed()) {
        pages_ensure();
        moved = pages_track_home(seq_module(), 1, select);
    }
    if (home_view() && algo)
        moved |= pages_page(algo);
    if (moved)
        m1_focus_now(pg_cur_dev, pg_cur_page);
    home_dev = (uint8_t)pg_cur_dev;
    home_hold = 2;
    hl_used = 1;
    ui_rows();
}

static const char *hl_key(uint32_t i) { return HL_TXT + HL_AT[i]; }
static const char *hl_word(uint32_t i) { return hl_key(i) + str_len(hl_key(i)) + 1u; }

/* ---- MODERN's bars with values (#552, owner 2026-12-14: the page stays, the bar names each control's job and its value
 * now): GLO's layer is what K1..K4 set while it is held (TIME > TEMPO's rows, ALGO: TIME > RECORD's and ONCE, panel.c
 * layer_knobs), EDIT's on STEPS the pattern's tools (SHIFT, ROW, SWING NOTE, SIZE; ALGO: LOAD, KEEP; panel.c edit_knobs,
 * G1); a held step (in step record the cursor's) and a drum row's black key held have a
 * bar of their own, HL_STEP, over the grid's track and hint lines: the step's K1..K4, ARP, OCT with the note's values, a
 * lock stop's four rows at the step's values (seq_ui.c seq_lock_page), the row's feel offset (D-844). Each entry is its
 * control and its word, as the rows' (hl_bar), made when asked for (hv_make): none is kept. A bar of knobs is a knob row
 * (D-1926, layout B: D-1940): the four knobs of the page showing, in knob order, each a cap in the knob's colour with
 * its value inside and its label under it (a row locked on the held step: the knob's full colour, else muted); with more
 * than one four, a segment per four along the bar's top rule, the one showing lit (no ALGO entry), ALGO turning the bar
 * to the next four; the tag and the buttons on the line under the knobs */
#define HL_STEP HL_NB                               /* the held step's bar (a layer of no button) */
#define HV_EN 52u                                   /* hv_make's entries: a knob's: knob, 0, label, 0, value, 0; a button's:
                                                     * control, 0, word, 0; an entry's most */
#define HV_EB (6u * HV_EN)                          /* .. and the room for the most a bar has (the held step's: K1..K4, ARP,
                                                     * OCT) */
#define HV_TAG 28u
#define HV_24 16u                                   /* hv_put: a number in 24ths: + before it above 0, /24 after it not 0 */
static char *hv_e;                                  /* hv_make: the entries' end */
static uint8_t hv_pn, hv_pc;                        /* .. its fours (the top rule's segments, 0 or 1: none) and the one showing */
static uint8_t hv_locked;                           /* .. a lock stop's rows locked on the held step (bit k: knob k) */
static uint8_t hv_lockpg;                           /* .. its caps are a lock stop's rows */
static uint8_t hv_mask = 15u;                       /* hb_draw: the knob cells it sends to the LCD (bit k: knob k's) */
static uint32_t hv_cell_sig[4];                     /* hv_krow_sig: each knob cell's entries' signature */
static uint8_t hv_fill, hv_bip;                     /* hv_put: the next knob's fill (0: none, else 1 + 0..200) and its kind */
/* EDIT's four showing: its second (LOAD, KEEP) only with the pattern store on */
static uint32_t edit_pg(void) { return g1s.lay_pg && hc_pattern_store(); }
/* the stops ALGO turns a held step through: its note, then the pages of the device its track drives (seq_lock_pages) */
static __attribute__((noinline)) uint32_t hv_stops(void) { uint16_t l[PG_PAGES]; return 1u + seq_lock_pages(l, PG_PAGES); }
/* an entry: the control (k & 15 < 4: knob k + 1, its label a, then its value; else the text c, then its word a and the
 * value), the value b (b 0: the number n) */
static __attribute__((noinline)) void hv_put(uint32_t k, const char *c, const char *a, const char *b, int32_t n)
{
    char *p = hv_e;
    if ((k & 15u) < 4u) {                           /* (knob k + 1, its fill, its kind, its label, its value) */
        *p++ = (char)((k & 15u) + 1u);
        *p++ = (char)hv_fill;
        *p++ = (char)(hv_bip + 1u);
        hv_fill = 0;
        hv_bip = 0;
        p = put(p, a) + 1;
        p[-1] = 0;
    } else {
        p = put(p, c) + 1;
        p[-1] = 0;
        p = put(p, a);
    }
    if (b)
        p = put(p, b);
    else {
        if (k & HV_24 && n > 0)
            *p++ = '+';
        fmt_int(p, n);
        p += str_len(p);
        if (k & HV_24 && n)
            p = put(p, "/24");
    }
    *p++ = 0;
    hv_e = p;
}
/* the next knob's fill: where its value stands in its range, 0..200 (none: no fill, a choice or a move); bip: from the
 * middle */
static void hv_at(uint32_t f, uint32_t bip)
{
    hv_fill = (uint8_t)((f > 200u ? 200u : f) + 1u);
    hv_bip = (uint8_t)bip;
}
/* .. a parameter's (its range's middle a bipolar one's) */
static void hv_par(const def_t *d, uint32_t j, int32_t v)
{
    hv_at(param_bar(d, j, v, 200u), def_pmin(d, j) < 0 && DEF_TOP(d, j) > 0);
}
/* knob k's cell for row r of page pg, the row a macro range's source turns (seq_ui.c tk_target): its own label and value,
 * filled to where it stands, a Selector's from 1 to its count, not its definition's top (not inlined: hv_make's frame
 * stays as it was on the main stack's deepest chain) */
static __attribute__((noinline)) void hv_src(uint32_t k, const ppage_t *pg, uint32_t r)
{
    uint32_t m = pg->mod[r], j = pg->par[r];
    const def_t *d = &DEFS[eng_type(m)];
    int32_t lv = eng_get_param(m, j), lo = def_pmin(d, j), hi = row_top(m, j, d);
    char lab[16], num[24], unit[8];
    caps(lab, pg->lab[r], pg->llen[r], 12u);
    if (!row_name(pg, r, lv, num)) {
        value_parts(d, j, lv, num, unit);
        append(num, unit);
    }
    hv_at(hi > lo ? (uint32_t)(((int64_t)clampi(lv, lo, hi) - lo) * 200 / (hi - lo)) : 0u, 0);
    hv_put(k, 0, lab, num, 0);
}
/* STEPS, nothing held: K1..K4 the track's LEN, RATE, SWING, GATE (the pattern's own where it has them; a row a macro range
 * sets, D-944: the row K1..K3 turn instead, by its own name and value; seq_ui.c tk_target, as seq_track_knob turns them,
 * D-1462). Not inlined: hv_make's frame stays small on the main stack's deepest chain */
static __attribute__((noinline)) void hv_def(int mod)
{
    char v[40], num[24];
    uint32_t k;
    const ppage_t *pg;
    uint32_t rt = (uint32_t)eng_pattern_rt((uint32_t)mod, (uint32_t)eng_pattern_slice((uint32_t)mod)), r;
    char unit[8];
    int32_t rv = (rt & 15u) != 15u ? (int32_t)(rt & 15u) << 16 : eng_get_param((uint32_t)mod, STEPS_P_RATE),
            sw = rt >> 4 != 15u ? (int32_t)ENG_SWING_PCT(rt >> 4) : (eng_get_param((uint32_t)mod, STEPS_P_SWING) + 32768) >> 16,
            g = eng_get_param((uint32_t)mod, STEPS_P_GATE);
    for (k = 0; k < 4u; k++) {
        int t = tk_target((uint32_t)mod, k, 0, &pg, &r);
        if (t == TK_SETBY)
            hv_put(k, 0, "SET BY", "-", 0);
        else if (t == TK_SRC)
            hv_src(k, pg, r);
        else if (k == 0u) {
            hv_par(&DEFS[T_STEPS], STEPS_P_LEN, seq_len(mod) << 16);
            hv_put(0, 0, "LEN", 0, seq_len(mod));
        } else if (k == 1u) {
            *put_param(v, &DEFS[T_STEPS], STEPS_P_RATE, rv) = 0;
            hv_par(&DEFS[T_STEPS], STEPS_P_RATE, rv);
            hv_put(1, 0, "RATE", v, 0);
        } else if (k == 2u) {
            fmt_int(v, sw);
            append(v, "%");
            hv_par(&DEFS[T_STEPS], STEPS_P_SWING, sw << 16);
            hv_put(2, 0, "SWING", v, 0);
        } else {
            value_parts(&DEFS[T_STEPS], STEPS_P_GATE, g, num, unit);
            append(num, unit);
            hv_par(&DEFS[T_STEPS], STEPS_P_GATE, g);
            hv_put(3, 0, "GATE", num, 0);
        }
    }
}
/* the bar's fours: the one showing (from 1) of n */
static void hv_page(uint32_t at, uint32_t n)
{
    hv_pc = (uint8_t)(at - 1u);
    hv_pn = (uint8_t)n;
}
/* the held step's bar: wanted now (MODERN, the SEQ page: step record, or a step or a drum row's key held a moment or
 * used) */
static int hs_want(void)
{
    if (!ctl_modern || page != PAGE_SEQ || help_on || sb_on || seq_br_at)
        return 0;
    return sr_on || (seq_held >= 0 && !seq_held_tap) || ((seq_held >= 0 || seq_row_key >= 0) && fm1_ms - seq_hold_ms >= HL_VIEW_MS);
}
/* the entries of button b's bar with values into hv_eb (HV_EB bytes; HL_STEP: its tag into hv_tag, HV_TAG); their end */
static __attribute__((noinline)) char *hv_make(uint32_t b, char *hv_eb, char *hv_tag)
{
    static const char *const PL[2][4] = {{"TEMPO", "TIME SIG", "CLICK", "TEMPO IS"}, {"QUANTIZE", "PREVIEW", "COUNT-IN", "ONCE"}};
    char v[40], num[24], *q;
    uint32_t k, w, x;
    int mod = seq_module(), st = vp_k(), map = seq_map();
    const ppage_t *pg;
    hv_e = hv_eb;
    hv_tag[0] = 0;
    hv_pn = hv_pc = hv_locked = hv_lockpg = 0;
    if (b == HL_GLO) {                              /* GLO: the clock, then the settings for a take */
        for (k = 0; k < 4u; k++) {
            v[0] = 0;
            if (MENU_ROWS_M[g1s.lay_pg][k] != MR_COUNT)
                menu_value(MENU_ROWS_M[g1s.lay_pg][k], v);
            for (q = v; *q && (k < 3u || *q != ' '); q++)   /* (TEMPO IS: GLOBAL or PATCH alone) */
                ;
            *q = 0;
            hv_put(k, 0, PL[g1s.lay_pg][k], v, 0);
        }
        hv_page(g1s.lay_pg + 1u, 2u);
    }
    if (b == HL_EDIT && mod >= 0 && page == PAGE_SEQ) {   /* EDIT on STEPS (a take, step record too: its knobs work there,
                                                     * controls.h edit_knobs): the pattern's tools, ALGO: the pattern
                                                     * store's */
        if (edit_pg()) {                            /* (a knob that moves things: "< >", turn it either way) */
            hv_put(0, 0, "LOAD", "< >", 0);
            hv_put(1, 0, "KEEP", "< >", 0);
        } else {
            hv_put(0, 0, "SHIFT", "< >", 0);
            hv_put(1, 0, "ROW", "< >", 0);
            hv_put(2, 0, "SWING", eng_swing8((uint32_t)mod, (uint32_t)eng_pattern_slice((uint32_t)mod)) ? MSG_8THS : MSG_16THS, 0);
            hv_put(3, 0, "SIZE", 0, (int32_t)seq_len(mod));
        }
        if (hc_pattern_store())
            hv_page(edit_pg() + 1u, 2u);
    }
    if (b == HL_HOME && home_view() && (pg = pages_now()) != 0) {
        for (k = 0; k < pg->nrows; k++) {
            char unit[8];
            uint32_t base, live, m = pg->mod[k], j = pg->par[k];
            const def_t *d = m != VOICE_ROW && !(j & POLY_ROW) ? &DEFS[eng_type(m)] : 0;
            caps(num, pg->lab[k], pg->llen[k], 12u);
            const char *hint = erase_hint(pg, k);
            if (hint) {
                hv_put(k, 0, num, hint, 0);
                continue;
            }
            row_show(pg, k, v, unit, 200u, &base, &live);
            append(v, unit);
            hv_at(base, d && def_pmin(d, j) < 0 && DEF_TOP(d, j) > 0);
            hv_put(k, 0, num, v, 0);
        }
    }
    if (b == HV_DEF && mod >= 0)
        hv_def(mod);
    if (b == HV_SONG)
        song_caps();
    if (b != HL_STEP || mod < 0)
        ;
    else if (!sr_on && seq_held < 0) {             /* a drum row's black key held: its feel offset (D-844) */
        v[0] = 0;
        if (seq_row_list < seq_rl_n)
            drum_row_name(seq_rl_map, seq_rl_row, seq_row_list, v);
        put_ab0(hv_tag, "ROW ", v);
        hv_put(9u | HV_24, "OCT-/+", "feel ", 0, seq_row_off(seq_row_list));
    } else if ((pg = seq_lock_page()) != 0) {      /* a lock stop: its rows at the held step's values (STEP 5 > KICK) */
        uint32_t m;
        int32_t lv;
        char unit[8];
        hv_lockpg = 1;                              /* (the page's header names the device and the page, D-1947) */
        for (k = 0; k < pg->nrows && k < 4u; k++) {
            m = pg->mod[k];
            if ((pg->par[k] & POLY_ROW) || !row_ok(m, pg->par[k]))   /* (only a module's parameter locks: not a poly
                                                     * group's setting, VOICES, nor a setting's or a DX7 voice's row) */
                continue;
            if (eng_lock_get((uint32_t)mod, seq_lock_pat(mod), (uint32_t)st, m, pg->par[k], &lv))
                hv_locked |= (uint8_t)(1u << k);
            else
                lv = eng_get_param(m, pg->par[k]);
            caps(v, pg->lab[k], pg->llen[k], 12u);
            if (!row_name(pg, k, lv, num)) {        /* (a choice by its name, no fill, as the device page's) */
                value_parts(&DEFS[eng_type(m)], pg->par[k], lv, num, unit);
                append(num, unit);   /* (80.0ms: the unit right after the number) */
                hv_par(&DEFS[eng_type(m)], pg->par[k], lv);
            }
            hv_put(k, 0, v, num[0] ? num : "-", 0);
        }
    } else if (st >= 0) {                          /* the held step: its knobs, ALGO's stops, ARP, OCT */
        const char *no = 0;
        w = vp_word(mod, st);                       /* show the same pitch the next turn edits */
        x = w ? eng_steps_time((uint32_t)mod, (uint32_t)st, (w >> 12) & 127u) : 0u;
        q = put(hv_tag, "STEP ");
        fmt_int(q, st + 1);
        q += str_len(q);
        *q++ = ' ';
        if (map >= 0)
            seq_row_name(map, seq_row, q);
        else
            vp_scope(q, w);
        caps(hv_tag, hv_tag, str_len(hv_tag), 20u);
        if (!w)
            no = "-";
        if (panel_held & 1u) {                      /* (OCT- (button 0) held: K1 the step's micro timing, its cell alone
                                                     * redrawn, D-2010, D-2021) */
            if (w)
                hv_at((uint32_t)((x ? ENG_TIME_MICRO(x) : 0) + MICRO_MAX) * 200u / (2u * MICRO_MAX), 1);
            hv_put(0u | HV_24, 0, "MICRO", no, x ? ENG_TIME_MICRO(x) : 0);
        } else {
            hv_at((uint32_t)st * 200u / (uint32_t)(seq_len(mod) > 1 ? seq_len(mod) - 1 : 1), 0);
            hv_put(0, 0, sr_on ? "MOVE" : "STEP", 0, st + 1);   /* (step record: the cursor follows the move) */
        }
        /* K2 and K3 start from the longest note when editing the whole chord (sr_step_knob). */
        uint32_t main_note = w && map < 0 && !vp_pitches() ? sr_step_main(mod, (uint32_t)st) : w;
        if (main_note)
            hv_at(((main_note >> 19) & 127u) * 200u / 127u, 0);
        hv_put(1, 0, "VEL", no, (int32_t)((main_note >> 19) & 127u));
        if (main_note)
            hv_at((((main_note >> 6) & 63u) + 1u) * 200u / (uint32_t)seq_len(mod), 0);
        hv_put(2, 0, "LEN", no, (int32_t)((main_note >> 6) & 63u) + 1);
        if ((w >> 26 & 31u) == ENG_NOTE_COND)
            seq_cond_name(v, eng_steps_cond((uint32_t)mod, (uint32_t)st, (w >> 12) & 127u))[0] = 0;
        else {
            fmt_int(v, 100 - 5 * (int32_t)(w >> 26 & 31u));
            put(v + str_len(v), "%")[0] = 0;
            if (w)
                hv_at(200u - 10u * (w >> 26 & 31u), 0);
        }
        hv_put(3, 0, "CHANCE", no ? no : v, 0);
        k = x ? ENG_TIME_RATCHET(x) : 1u;
        hv_put(9, "ARP", "ratchet ", k == ENG_HITS_FLAM ? "flam" : 0, (int32_t)k);
        hv_put(9u | HV_24, "OCT-+\001", "micro ", 0, x ? ENG_TIME_MICRO(x) : 0);   /* (OCT- held + K1 alone: an OCT tapped
                                                     * is the octave, D-2044) */
    }
    return hv_e;
}

#ifdef MT_CONTROLS
#include "line_edit.h"
#endif

/* EDIT's knobs stay in the grid's knob row. Its overlay names the history buttons, also on other pages. */
static char *hl_entries(uint32_t b, char *eb, char *tag)
{
    const char *hint = 0;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (b == HL_EDIT && !page && (le_on() || line_hint(tag))) {
        hv_pn = hv_pc = hv_locked = 0;
        return le_on() ? line_bar(eb, tag) : eb;
    }
#endif
    if (b == HL_EDIT)
        hint = "EDIT +";
    else if (b == HL_HOME)
        hint = "HOME: back / release";
    else if (b == HL_LFO && !hc_taking())
        hint = !sr_on ? MSG_LFO_WHERE_M : !hc_roll() ? "Tap: rest  Keys + LFO: tie" : 0;
    else if (b == HL_LFO && !seq_mod_armed(seq_module()))
        hint = MSG_TRACK_NOT_RECORDING;
    else if (b == HL_SEQ && sr_on)
        hint = MSG_END_STEP_M;
    else if (!page || page == PAGE_MENU)
        hint = b == HL_REC ? MSG_ARM_WHERE_M : b == HL_SEQ ? "MUTE: PLAY + BLACK" : 0;
    if (!hint)
        return hv_make(b, eb, tag);
    put0(tag, hint);
    hv_pn = hv_pc = hv_locked = 0;
    return eb;
}

/* button b's rows that work where the FM-1 is into it (HL_MAX bytes); how many. *sides: the sides they fill, *sig: which
 * (HL_STEP: none, its bar's values: hv_make) */
static uint32_t hl_rows(uint32_t b, uint8_t *it, uint32_t *sides, uint32_t *sig)
{
    uint32_t s = help_state(), k = b * HS_COUNT + s, n = 0, c, i, m;   /* (MODERN's layers alone: D-1912) */
    const uint8_t *l = HL_LIST;
    char eb[HV_EB], tg[HV_TAG], *e, *q;
    if (b == hl_cand && !(hl_shut & HL_KEYS) && (b != HL_GLO || page != PAGE_MENU)) {
        if (b == HL_PALETTE) {
            *sides = HL_KEYS;
            *sig = 0;
            return 0;
        }
#if defined(FM1_MODERN146) && defined(MT_CONTROLS)
        /* The track keyboard takes GLO's whole layer until a settings knob opens its bar. */
        if (b == HL_TRACKS) {
            *sides = HL_KEYS;
            *sig = (uint32_t)(mt_current() + 1);
            return 0;
        }
#endif
    }
    e = hl_entries(b, eb, tg);
    *sides = e != eb || tg[0] ? HL_BAR : 0u;
    m = b;                                          /* (a signature of the bar's entries and tag) */
    for (q = eb; q < e; q++)
        m = m * 33u + (uint8_t)*q;
    for (q = tg; *q; q++)
        m = m * 33u + (uint8_t)*q;
    m = s + m * 977u + g1s.verb_pg * 7u + page + (uint32_t)hv_locked * 131u + hv_pc * 13u + hv_pn;   /* (OCT under the verb, the
                                                     * set: its keys again; the locks, the four showing) */
#if defined(MT_CONTROLS) && !defined(FM1_MODERN146)
    if (b == HL_TRACKS)
        m = m * 61u + (uint32_t)(mt_current() + 1);
#endif
    if (b == HL_SAVE || b == (page == PAGE_SONG ? HL_SONG_KEYS : HL_SEQ))
        m = m * 61u + seq_pat_state();
    if (b == HL_STEP) {
        *sig = m;
        return 0;
    }
    for (i = HL_START[k]; i < HL_START[k + 1u]; i++) {
        c = HL_COND[l[i]];
        if ((c & 63u) && !HC_FN[c & 63u]() == !(c >> 7))
            continue;
        if ((b == HL_LFO && tg[0]) || (b == HL_REC && *hl_key(l[i]) == 'W' && hc_taking()))
            continue;                               /* no erase on a disarmed track, no step entry in a live take */
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        if (b == HL_EDIT && le_on())
            continue;                               /* the preview alone */
#endif
        it[n++] = l[i];
        *sides |= c & HL_KEYROW ? HL_KEYS : HL_BAR;
        m = m * 61u + l[i] + 1u;
    }
    if (page == PAGE_SEQ && b == HL_GLO)            /* GLO's knobs are in the grid's knob row */
        *sides &= ~HL_BAR;
    *sig = m;
    return n;
}

/* the entry just announced for the screen as text (its control, then its word: the last two texts announced) as one
 * text, "PLAY play once", so a bar's entries take as few of screen_text.h's places as the hint lines' */
static void hl_join(void)
{
    uint32_t a = scr_npend - 2u, k, j;
    if (scr_npend < 2u)
        return;
    k = str_len(scr_pending[a].s);
    scr_pending[a].w = (uint16_t)(scr_pending[a + 1u].x + scr_pending[a + 1u].w - scr_pending[a].x);
    if (k < SCR_CH)
        scr_pending[a].s[k++] = ' ';
    for (j = 0; k < SCR_CH && scr_pending[a + 1u].s[j]; j++)
        scr_pending[a].s[k++] = scr_pending[a + 1u].s[j];
    scr_pending[a].s[k] = 0;
    scr_npend--;
}

#define HV_SL_H 29u                                 /* a knob's slider: its height (a quarter of the width, less 2) */
#define HV_KNOB_H 34u                               /* a bar of sliders at the foot: its rule, the sliders (px) */

/* button b's bar (HL_*; HL_STEP: the held step's; HV_DEF: the STEPS page's knobs; | HV_BAND: as the STEPS page's knob row
 * under its header, D-1946) from the rows of it[0..n) not on the key side and hv_make's entries, w px wide from the
 * screen's left edge, drawn from row y0 (a bar of knobs: its own height, else to the screen's foot) a scanline at a time
 * when draw; its height in px. A bar of knobs (D-1926, D-1940, D-1946) is a row of mini sliders, a quarter of w each in
 * knob order, as the device page's bars (pages_ui.c bar_row) made small: the panel, filled to where the value stands in
 * its range in the knob's muted colour (KNOB_FILL, from the middle for a bipolar one), its end and an accent tab in the
 * knob's own (KNOB_HUE, the controls sheet's knobs); a row locked on the held step framed in the knob's colour. The label
 * top left, the value bottom right, always ivory. At the foot, a rule above them (2 px; the fours: a segment each, the
 * one showing lit). No button name and no buttons: the controls sheet lists them. A bar without knobs (a drum row's
 * feel) flows its tag and buttons as the hint lines do, HB_PITCH apart (the knob row never: empty cells) */
static uint32_t hb_draw(uint32_t b, const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw)
{
    const font_t *fs = FM1_OPAQUE(&FONT_S);         /* (through a pointer: one register, not the address again at each use) */
    char tag[HV_TAG + 4u], eb[HV_EB], *end = b & HV_BAND ? hv_make(b & 0xFFu, eb, tag) : hl_entries(b, eb, tag);
    uint32_t i, x, y, line = 0, base, sp = text_w(fs, " ", -1), tw, kw, ew, k, nc = 0, ty, cell = w / 4u,
             band = b & HV_BAND, ys = band ? y0 + 1u : y0 + 3u, h, r;
    uint16_t *row, rule = band ? P_NIGHT : lay_lock_bit ? P_GOLD : P_SKY;   /* (locked open, MODERN: gold) */
    const char *ks, *ws, *q, *e = eb;
    struct { const char *v, *l; const font_t *f, *lf; uint16_t x0, a, b, mid, vx, ux, nl, lk; uint8_t k; } c[4];   /* the
                                                     * sliders, read once */
    while (nc < 4u && e < end && (uint8_t)e[0] - 1u < 4u) {   /* knob k: fill, kind, label, value */
        uint32_t f = (uint8_t)e[1], bip = (uint8_t)e[2] == 2u, x0, at, vw, uw;
        k = (uint8_t)e[0] - 1u;
        c[nc].k = (uint8_t)k;
        c[nc].l = e + 3;
        ws = c[nc].l + str_len(c[nc].l) + 1u;
        e = str_end(ws) + 1u;
        c[nc].v = ws[0] ? ws : "-";
        x0 = cell * k + 1u;
        c[nc].x0 = (uint16_t)x0;
        c[nc].mid = (uint16_t)(bip ? x0 + (cell - 2u) / 2u : 0u);
        at = x0 + (f ? (f - 1u) * (cell - 2u) / 200u : 0u);
        c[nc].a = (uint16_t)(f && bip && at < c[nc].mid ? at : f && bip ? c[nc].mid : x0);
        c[nc].b = (uint16_t)(!f ? x0 : bip && at < c[nc].mid ? c[nc].mid : at);
        for (i = 0; c[nc].v[i] && (c[nc].v[i] - '0' < 10u || c[nc].v[i] == '.' || c[nc].v[i] == '-' || c[nc].v[i] == '+'
                                   || c[nc].v[i] == '/'); i++)
            ;
        c[nc].nl = (uint16_t)(i ? i : str_len(c[nc].v));   /* (the number's letters, the unit after it in FONT_S) */
        uw = c[nc].v[c[nc].nl] ? text_w(fs, c[nc].v + c[nc].nl, -1) + 1u : 0u;
        c[nc].f = text_w(&FONT_M, c[nc].v, (int32_t)c[nc].nl) + uw + 8u <= cell - 2u ? &FONT_M : fs;
        vw = text_w(c[nc].f, c[nc].v, (int32_t)c[nc].nl);
        c[nc].vx = (uint16_t)(x0 + cell - 2u - 3u - uw - vw);
        c[nc].ux = (uint16_t)(c[nc].vx + vw + 1u);
        c[nc].lf = text_w(fs, c[nc].l, -1) <= cell - 9u ? fs : &FONT_XS;
        c[nc].lk = (uint16_t)(hv_lockpg && (hv_locked >> k & 1u));
        nc++;
    }
    tw = nc ? 0u : text_w(fs, tag, -1) + 6u;   /* (no button's name: D-1946) */
    ty = y0 + 3u;
    h = band ? HV_SL_H + 2u : nc ? HV_KNOB_H : 0u;  /* (the knob row its own height, even with no knob: never down over the
                                                     * grid) */
    for (y = y0; y < (draw ? (h ? y0 + h : 240u) : y0 + 1u); y++) {
        row = lcd_line;
        line = 0;
        if (draw) {
            for (x = 0; x < w; x++)
                row[x] = (!nc && x - 2u < tw && y - ty < FONT_S.h) || (!band && y < y0 + 2u && hv_pn < 2u) ? rule
                    : band ? P_NIGHT : P_PANEL;
            if (!band && y < y0 + 2u && hv_pn > 1u)  /* (the fours: as the device header's page dashes) */
                dashes_onto(row, 2, (int32_t)w - 2, 2u, hv_pn, hv_pc, rule, P_SEC2_OFF);
            if (!nc)
                text_at(row, w, fs, y, ty + FONT_S.base, tag, 5u, P_NIGHT);
            for (k = 0; k < nc && (r = y - ys) < HV_SL_H; k++) {   /* the sliders */
                uint16_t hue = KNOB_HUE[c[k].k], *p = row + c[k].x0;
                uint32_t sw = cell - 2u, ah = (HV_SL_H * 45u + 50u) / 100u;
                for (x = 0; x < sw; x++) {
                    uint32_t at = c[k].x0 + x;
                    p[x] = at >= c[k].a && at < c[k].b ? KNOB_FILL[c[k].k] : at == c[k].mid && c[k].mid && r - 3u < HV_SL_H - 6u
                        ? P_FAINT : P_PANEL;
                }
                if (c[k].b > c[k].a)                /* (the fill's end in the knob's colour, as the device bar's) */
                    p[(c[k].mid && c[k].a < c[k].mid ? c[k].a : c[k].b - 1u) - c[k].x0] = hue;
                if (r - (HV_SL_H - ah + 1u) / 2u < ah)   /* (the accent tab) */
                    p[1] = p[2] = hue;
                if (c[k].lk && (r == 0u || r + 1u == HV_SL_H))   /* (locked: framed in the knob's colour) */
                    for (x = 0; x < sw; x++)
                        p[x] = hue;
                if (c[k].lk)
                    p[0] = p[sw - 1u] = hue;
                text_at(row, w, c[k].lf, y, ys + c[k].lf->base, c[k].l, c[k].x0 + 5u, P_INK);   /* (always ivory) */
                if (c[k].f == &FONT_M) {
                    char nb[16];
                    uint32_t m = c[k].nl < sizeof nb - 1u ? c[k].nl : sizeof nb - 1u;
                    for (i = 0; i < m; i++)
                        nb[i] = c[k].v[i];
                    nb[m] = 0;
                    text_at(row, w, &FONT_M, y, ys + 13u + FONT_M.base, nb, c[k].vx, P_INK);
                    text_at(row, w, fs, y, ys + 13u + FONT_M.base, c[k].v + c[k].nl, c[k].ux, P_INK);
                } else
                    text_at(row, w, fs, y, ys + HV_SL_H - 2u, c[k].v, c[k].vx, P_INK);
            }
        }
        x = tw + 8u;                                /* the buttons: every line of a bar without knobs */
        for (i = 0, q = e; (i < n || q < end) && !nc; i++) {
            if (i < n && (HL_COND[it[i]] & HL_KEYROW))
                continue;
            if (i < n) {
                ks = hl_key(it[i]);
                ws = hl_word(it[i]);
            } else {                                /* (the values after the rows) */
                ks = q;
                ws = str_end(ks) + 1u;
                q = str_end(ws) + 1u;
            }
            kw = text_w(fs, ks, -1);
            ew = kw + sp + text_w(fs, ws, -1);
            if (x + ew > w - 2u) {
                x = 4u;
                line++;
            }
            if (draw) {
                base = ty + line * HB_PITCH + FONT_S.base;
                text_at(row, w, fs, y, base, ks, x, P_INK);
                text_at(row, w, fs, y, base, ws, x + kw + sp, P_DIM);
                if (y + FONT_S.base == base)
                    hl_join();
            }
            x += ew + 8u;
        }
        if (draw && (!band || hv_mask == 15u))
            lcd_line_out(0, y, w);
        else if (draw && hv_mask) {                 /* (the knob row: only the span of the cells that changed, D-1946; its
                                                     * texts where they are on the row) */
            uint32_t lo = 0, hi = 3u;
            while (!(hv_mask >> lo & 1u))
                lo++;
            while (!(hv_mask >> hi & 1u))
                hi--;
            for (x = 0; x < (hi + 1u - lo) * cell; x++)   /* (to the line's start: lcd_line_out sends from there) */
                lcd_line[x] = lcd_line[cell * lo + x];
            scr_ox = 0;
            lcd_line_out(cell * lo, y, (hi + 1u - lo) * cell);
            scr_ox = 0xFFFFu;
        }
    }
    return h ? h : 5u + HB_PITCH * (line + 1u);
}
static uint32_t hl_bar(const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw) { return hb_draw(hl_b, it, n, y0, w, draw); }
/* a held step's bar is one of knobs: a step held or step record's cursor (not a drum row's feel) */
static int hs_knobs(void) { return sr_on || seq_held >= 0; }
/* what the STEPS page's knob row shows (D-1946): EDIT's or GLO's four while held (no bar of their own there), a held
 * step's (its own four or its lock page), else the page's own (HV_DEF) */
static uint32_t hv_krow(void)
{
    if (page == PAGE_SONG)                          /* (SONG: its own, D-1980) */
        return HV_SONG;
    if (panel_held >> HL_BTN[HL_EDIT] & 1u)
        return HL_EDIT;
    if (panel_held >> HL_BTN[HL_GLO] & 1u)
        return HL_GLO;
    if (home_view())
        return HL_HOME;
    return hs_want() && hs_knobs() ? HL_STEP : HV_DEF;
}
/* button b's layer (HL_*) shows its bar or its key side, or its knobs show in the STEPS page's knob row */
static int hl_showing(uint32_t b) { return (hl_b == b && hl_side) || (ctl_modern && page == PAGE_SEQ && hv_krow() == b); }
/* the knob row's cells to send (hv_mask): all (whole), else those whose entries changed since they were drawn */
static void hv_krow_cells(int whole)
{
    static uint32_t drawn[4];
    uint32_t k;
    hv_mask = 0;
    for (k = 0; k < 4u; k++) {
        if (whole || drawn[k] != hv_cell_sig[k])
            hv_mask |= (uint8_t)(1u << k);
        drawn[k] = hv_cell_sig[k];
    }
}
/* button b's fours (0 or 1: one) and the one showing, *at (seq_ui.c seq_head: EDIT's and GLO's on STEPS) */
static uint32_t hv_fours(uint32_t b, uint32_t *at)   /* (as hv_make's hv_page, without its entries) */
{
    *at = b == HL_EDIT ? edit_pg() : g1s.lay_pg;
    return b == HL_GLO || hc_pattern_store() ? 2u : 0u;
}/* the STEPS page's knob row (seq_ui.c seq_frame): a signature of what it shows */
static __attribute__((noinline)) uint32_t hv_krow_sig(void)   /* (not inlined: its entries off seq_frame's frame) */
{
    char eb[HV_EB], tg[HV_TAG], *e = hv_make(hv_krow(), eb, tg), *q = eb, *s;
    uint32_t m = 2166136261u, k, c;
    hv_cell_sig[0] = hv_cell_sig[1] = hv_cell_sig[2] = hv_cell_sig[3] = 0;   /* (a knob with no entry: an empty cell) */
    while (q < e) {                                 /* (and each cell's own, hv_cell_sig: which of them changed) entry by
                                                     * entry, as hb_draw reads them: a knob's head (its fill 0 for a choice
                                                     * or a move) then its label and value, a button's two texts */
        k = (uint8_t)*q - 1u;
        s = q;
        q += k < 4u ? 3u : 0u;
        q += str_len(q) + 1u;
        q += str_len(q) + 1u;
        for (c = 2166136261u; s < q; s++)
            c = (c ^ (uint8_t)*s) * 16777619u;
        m = (m ^ c) * 16777619u;
        if (k < 4u)
            hv_cell_sig[k] = c;
    }
    return m | 1u;
}

#ifdef MT_CONTROLS
/* Show physical slots through the next empty one. A high key starts the view one octave later. */
static uint8_t hl_free_track, hl_track_base;
static int hl_selected_track;
#endif

/* white key i (0..9: F3 .. A4) or black key i (0..7: F#3 .. A#4) on the key side: its name into s (24 bytes) and its mark.
 * row: the word of the row for that colour (0: none, the key keeps its job); key: LFO's rows for any key (its pitch) */
static uint32_t hl_label(const char *row, int key, int white, uint32_t i, char *s)
{
    static const uint8_t W[10] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16}, B[8] = {1, 3, 5, 8, 10, 13, 15, 17};
    int mod, on, k = (int)i + 8 * (int)g1s.verb_pg;
    s[0] = 0;
    if (key) {
        int map = seq_map(), pitch = sr_pitch(map, white ? W[i] : B[i]);
        if (pitch < 0)
            return KM_NONE;
        if (map >= 0 && !white && (k = drum_key_row(seq_rl_n, (int)i)) >= 0)
            drum_row_name(seq_rl_map, seq_rl_row, (uint32_t)k, s);
        else
            seq_note_name(s, (uint32_t)pitch)[0] = 0;
        return KM_PLAIN;
    }
    if (!row)
        return KM_SAME;
#ifdef FM1_MODERN146
    int solo = !white && hl_b == HL_SEL && (page == PAGE_SEQ || page == PAGE_ENV);
    int mix = solo || hl_b == (page == PAGE_SONG ? HL_SEQ : HL_PLAY);
#else
    int solo = 0, mix = hl_b == HL_PLAY;
#endif
    if ((mix || (hl_b == HL_FX && !white)) && (mod = seq_rows_mod()) >= 0) {
        if ((k = seq_mix_row((int)i)) < 0)
            return KM_NONE;
        if (white) {
            fmt_int(s, k + 1);
            return seq_row_soloed(k) ? KM_ON : KM_PLAIN;
        }
        drum_row_name(seq_rl_map, seq_rl_row, (uint32_t)k, s);
        if (solo || hl_b == HL_FX)
            return seq_row_soloed(k) ? KM_ON : KM_PLAIN;
        return eng_steps_row_muted((uint32_t)mod, seq_list_note((uint32_t)k)) ? KM_OFF : KM_PLAIN;
    }
    if (mix) {                                      /* White ends fit the number alone. */
        int t = seq_mix_track(k);
        if (t < 0)
            return KM_NONE;
        char *p = put_int(s, k + 1);
        if (white)
            return seq_solo == t ? KM_ON : KM_PLAIN;
        mod = eng_steps_module((uint32_t)t);
        m1_track_name((uint32_t)mod, p + 1);
#ifdef MT_CONTROLS
        /* TRACK n is a slot marker, not an instrument name. */
        if (!p[1] || (!memcmp(p + 1, "TRACK ", 6) && str_eq(p + 7, s))) {
            const char *name = mt_label(k);
            caps(p + 1, name, str_len(name), 19u);
        }
#endif
        *p = ' ';
        if (solo)
            return seq_solo == t ? KM_ON : KM_PLAIN;
        return eng_steps_muted((uint32_t)mod) ? KM_OFF : KM_PLAIN;
    }
    if (white) {
        if (page == PAGE_SONG) {                    /* SONG: entry k of the 16 the cursor is among (SAVE: one past the
                                                     * last adds one) */
            if ((k = song_key(i, white)) >= ENG_SONG_LEN || k >= song_len() + (hl_b == HL_SAVE))
                return KM_NONE;
            put2(put(s, "E"), k + 1);
        } else {
            k = (int)i + (seq_pg + g1s.verb_pg) * 16;
            if (k >= seq_len(seq_module()))
                return KM_NONE;
            fmt_int(hl_b == HL_SEL ? put(s, "STEP ") : s, k + 1);
        }
        return KM_PLAIN;
    }
#ifdef MT_CONTROLS
    if (hl_b == HL_TRACKS) {
        i += hl_track_base;
        if (i >= 11u)
            return KM_NONE;
        const char *name = mt_label((int)i);
        if (!name && i != hl_free_track)
            return KM_NONE;
        char *p = put(put_int(s, (int)i + 1), " ");
        if (name)
            caps(p, name, str_len(name), 19u);
        else
            put0(p, "+");
        return !name ? KM_OFF : (int)i == hl_selected_track ? KM_ON : KM_PLAIN;
    }
#endif
    if ((hl_b == HL_SEQ || hl_b == HL_SAVE) && (page == PAGE_SEQ || page == PAGE_ENV)) {
        if (k >= (int)ENG_PATTERNS)
            return KM_NONE;
        put2(put(s, "P"), k + 1);
        mod = seq_module();
        return mod < 0 ? KM_PLAIN : eng_pattern_playing((uint32_t)mod) == k ? KM_ON
               : k && !eng_pattern_has((uint32_t)mod, (uint32_t)k) ? KM_OFF : KM_PLAIN;
    }
    if (page == PAGE_SONG && hl_b == HL_SONG_KEYS) {   /* The selected song lit, empty songs dim. */
        if (k >= (int)ENG_SONGS)
            return KM_NONE;
        s[0] = 'S';
        s[1] = (char)('1' + k);
        s[2] = 0;
        return eng_song() == k + 1 ? KM_ON : !eng_song_len((uint32_t)k) ? KM_OFF : KM_PLAIN;
    }
    if (page == PAGE_SONG && hl_b == HL_SAVE) {     /* SONG: the pattern of row k */
        uint32_t p = song_bank_now() + (uint32_t)k;
        if (p >= ENG_PATTERNS)
            return KM_NONE;
        put2(put(s, "P"), (int32_t)p + 1);
        return KM_PLAIN;
    }
    if (!page) {                                    /* FX, SEL and SAVE name devices */
#ifdef MT_CONTROLS
        k = hl_b == HL_SAVE ? mt_device(k) : mt_play_device(k, hl_b == HL_FX);
        if (k < 0)
            return KM_NONE;
#endif
        if (k >= (int)pg_ndev)
            return KM_NONE;
        caps(s, pg_dev[k].name, pg_dev[k].nlen, 14u);
#ifdef MT_CONTROLS
        on = mt_play_on((uint32_t)k, hl_b == HL_FX);
#else
        on = env_armed((uint32_t)k);
#endif
    } else {                                        /* REC: armed tracks */
#ifdef MT_CONTROLS
        k = mt_ordinal(k);
#endif
        if (k < 0 || k >= eng_steps_count())
            return KM_NONE;
        seq_name((uint32_t)k, s);
        on = seq_mod_armed(eng_steps_module((uint32_t)k));
    }
    return on ? KM_ON : KM_PLAIN;
}

/* Keep the labels legible even for long names. */
static void hl_tile_text(uint32_t x, uint32_t y, uint32_t th, uint32_t room, char *s, uint16_t ink, uint16_t bg)
{
    fit(s, &FONT_S, room);
    text_bc(&FONT_S, x, y + (th - FONT_S.h) / 2u, s, ink, bg, 0, TA_LEFT);
}

/* the key side's words of rows it[0..n): the black keys' row's (*lb), the white keys' (*lw), LFO's for any key (*lk) */
static void hl_legend(const uint8_t *it, uint32_t n, const char **lb, const char **lw, const char **lk)
{
    const char *k;
    uint32_t i;
    *lb = *lw = *lk = 0;
#ifdef MT_CONTROLS
    if (hl_b == HL_TRACKS) {
#ifdef FM1_MODERN146
        *lb = "track";
#endif
        int t = mt_current();
        hl_selected_track = t < 0 ? -1 : mt_key_of((uint32_t)t);
        hl_free_track = 0;
        while (hl_free_track < 11u && mt_label(hl_free_track))
            hl_free_track++;
        hl_track_base = hl_selected_track >= 8 || (hl_free_track >= 8u && hl_free_track < 11u) ? 5u : 0u;
    }
#endif
    for (i = 0; i < n; i++)
        if (HL_COND[it[i]] & HL_KEYROW) {
            k = hl_key(it[i]);
            *(k[0] == 'B' ? lb : k[0] == 'W' ? lw : lk) = hl_word(it[i]);
        }
    if (hl_b == HL_FX && page == PAGE_SEQ && *lw && hc_taking())
        *lb = "rec";                                /* drum hits played live also get the accent */
}

/* the key side's foot for rows it[0..n) (D-1972: "only as many keys as it needs", the owner 2026-12-17): under the last
 * key with a name (hl_label: on, plain or muted), a black one with the white key under it, at least F3 .. B3 (seven keys,
 * a keyboard still); B4's part to the footer when A#4 has one */
static uint32_t hl_foot(const uint8_t *it, uint32_t n)
{
    const char *lb, *lw, *lk;
    char s[24];
    uint32_t i, m, last = hl_b == HL_TRACKS ? 0u : 3u;
    hl_legend(it, n, &lb, &lw, &lk);
    int numbered = (hl_b == HL_SAVE && page) || hl_b == HL_SEQ || hl_b == HL_PLAY || lk || (hl_b == HL_SEL && page);
    /* A gap before the next octave must not hide the continuation. Follow the mix keys,
     * not PLAY's song choices or SEL's white steps. */
#ifdef FM1_MODERN146
    int white = 0;
    const char *mix = hl_b == (page == PAGE_SONG ? HL_SEQ : HL_PLAY) || (hl_b == HL_SEL && page == PAGE_ENV) ? lb : 0;
#else
    int white = 1;
    const char *mix = hl_b == HL_PLAY ? lw : 0;
#endif
    if (mix)
        for (i = 5u; i < 11u; i++)
            if (hl_label(mix, 0, white, i, s) != KM_NONE)
                return KS_Y0 + 8u * KS_P + 1u;
    for (i = numbered ? 5u : 8u; i-- > 0u && KS_AT[i] > last;)
        if ((m = hl_label(lb, lk != 0, 0, i, s)) != KM_SAME && m != KM_NONE)
            last = KS_AT[i];
    for (i = 7u; i-- > last;)
        if ((m = hl_label(lw, lk != 0, 1, i, s)) != KM_SAME && m != KM_NONE)
            last = i;
    if (last == 6u) {
        m = hl_label(lw, lk != 0, 1, 7u, s);
        if (numbered && (m == KM_SAME || m == KM_NONE))
            m = hl_label(lb, lk != 0, 0, 5u, s);
        if (m != KM_SAME && m != KM_NONE)
            last = 7u;
    }
    return last >= 10u ? OVL_SY1 : KS_Y0 + (last + 1u) * KS_P + 1u;
}

/* the key side (except the palette): the legend band (a black key's swatch and word, a white key's; LFO's word alone),
 * the white keys' ends and edges, the black keys over them to the edge, each key named and marked (hl_label), down to
 * its foot (lcd_ovl_ky1, hl_foot): the white keys above it, the black keys on their edges */
static uint32_t perf_key_label(uint32_t i, char *s);  /* ARP uses this keyboard on its own screen (it == 0). */
static void hl_keys(const uint8_t *it, uint32_t n)
{
    const char *lb, *lw, *lk, *k;
    char s[24];
    uint32_t i, y, m, cx = OVL_SX + 4u, foot = lcd_ovl_ky1 < OVL_SY1 ? lcd_ovl_ky1 : OVL_SY1;
    uint32_t edge = it && hl_b == HL_SEL && page == PAGE_SEQ ? 45u : KS_WE;
    uint16_t bg;
    if (it)
        hl_legend(it, n, &lb, &lw, &lk);
    else {
        foot = KS_Y0 + (KS_AT[n - 1u] + 1u) * KS_P + 1u;
        lb = "Switch";
        lw = lk = 0;
    }
    uint32_t last = foot >= OVL_SY1 ? 10u : (foot - 1u - KS_Y0) / KS_P - 1u;
    lcd_ovl_self = 1;
    lcd_fill(OVL_SX, OVL_SY0, KS_W, KS_Y0 - OVL_SY0, P_SKY);
    const char *title = lk;
#ifdef MT_CONTROLS
    if (it && hl_b == HL_TRACKS && hl_selected_track >= 0)
        title = "LFO: Delete track";
    if (it && !page && hl_b == HL_FX && mt_play_device(0, 1) < 0)
        title = "No effects";
#endif
    if (title)
        text_bc(&FONT_S, cx, OVL_SY0 + 1u, title, P_NIGHT, P_SKY, 240u - cx, TA_LEFT);
    for (i = 0; !title && i < 2u; i++) {
        k = i ? lw : lb;
        if (!k)
            continue;
        lcd_fill(cx, OVL_SY0 + 4u, 8u, 8u, P_NIGHT);
        if (i)
            lcd_fill(cx + 1u, OVL_SY0 + 5u, 6u, 6u, P_SAND);
        cx += 10u;
        text_bc(&FONT_S, cx, OVL_SY0 + 1u, k, P_NIGHT, P_SKY, 240u - cx, TA_LEFT);
        cx += text_w(&FONT_S, k, -1) + 5u;
    }
    lcd_fill(OVL_SX, KS_Y0, KS_W, foot - KS_Y0, P_SAND);
    for (i = 1; i <= 10u && i <= last + 1u; i++)    /* the white keys' edges */
        lcd_fill(OVL_SX, KS_Y0 + i * KS_P, KS_W, 1, P_DIM);
    for (i = 0; it && i < 10u && i <= last; i++) {
        y = KS_Y0 + i * KS_P;
        if (i == 7u && last == 7u) {
            text_bc(&FONT_S, OVL_SX + 3u, y + 1u, "etc.", P_NIGHT, P_SAND, KS_WE - 4u, TA_LEFT);
            continue;
        }
        m = hl_label(lw, lk != 0, 1, i, s);
        if (m == KM_SAME)
            continue;
        bg = m == KM_ON ? help_pct(P_SKY, 75u) : m == KM_PLAIN ? P_SAND : P_DIM;
        lcd_fill(OVL_SX, y + 1u, edge, KS_P - 1u, bg);
        if (m != KM_NONE)
            hl_tile_text(OVL_SX + 3u, y + 1u, KS_P - 1u, edge - 4u, s, P_NIGHT, bg);
    }
    for (i = 0; i < 8u && KS_AT[i] <= last; i++) {
        m = it ? hl_label(lb, lk != 0, 0, i, s) : perf_key_label(i, s);
        y = KS_Y0 + KS_AT[i] * KS_P - KS_BT / 2u;
        bg = m == KM_ON ? help_pct(P_SKY, 75u) : m == KM_PLAIN || m == KM_SAME ? P_NIGHT : P_DIM;
        lcd_fill(OVL_SX + edge, y, KS_W - edge, KS_BT, bg);
        if (m == KM_PLAIN || m == KM_ON || m == KM_OFF)
            hl_tile_text(OVL_SX + edge + 2u, y, KS_BT, KS_W - edge - 3u, s, bg == P_NIGHT ? P_INK : P_NIGHT, bg);
    }
    lcd_ovl_self = 0;
}

/* the bar's top row for these sides: as tall as its lines (240: no bar) */
static uint32_t hl_by(uint32_t sides)
{
    uint8_t it[HL_MAX];
    uint32_t n, all, sig;
    if (!(sides & HL_BAR))
        return 240u;
    n = hl_rows(hl_b, it, &all, &sig);
    return 240u - hl_bar(it, n, 0, sides & HL_KEYS ? OVL_SX : 240u, 0);
}
/* The key side fills the screen beside the bar, the palette fills the band; otherwise stop at the last useful key. */
static uint32_t hl_ky(uint32_t sides)
{
    uint8_t it[HL_MAX];
    uint32_t n, all, sig;
    if (sides & HL_BAR)
        return 240u;
    if (!(sides & HL_KEYS) || hl_b == HL_PALETTE)
        return OVL_SY1;
    n = hl_rows(hl_b, it, &all, &sig);
    return hl_foot(it, n);
}

/* the layer shows these sides (0: none): the overlay's shape, the palette for its key side, the sides drawn again.
 * From the page or another shape of the sides (MODERN), the page stays: what the sides leave is drawn again alone
 * (lcd_ovl_move, D-1972); else (a card, a CLASSIC sidebar) the whole screen at the next panel_draw, below the top bar */
static void hl_set(uint32_t sides)
{
    uint32_t kx = sides & HL_KEYS ? OVL_SX : 240u, ky1 = hl_ky(sides), by = hl_by(sides);
    uint8_t ovl = sides ? OVL_HELD : help_on ? OVL_CARD : OVL_NONE;
    if (ovl != OVL_CARD && (lcd_ovl == OVL_NONE || lcd_ovl == OVL_HELD)) {
        lcd_ovl_move(kx, ky1, by);
        if (lcd_win_due)
            pg_plain = 0;                           /* (the device page's bars not all on screen: none in place until then) */
        if (lcd_win_by < 240u)
            batt_drawn = BATT_NONE;                 /* (the footer's battery under the bar that went) */
    } else {
        scr_erase(0, OVL_SY0, 240u, 240u - OVL_SY0);   /* (the screen as text: the page and the layer as they were go; the
                                                     * whole redraw reports them as they are) */
        ovl_changed();
    }
    if (hl_b == HL_SEQ && (seq_headed() || vp_kind()))
        ui_rows();                                  /* the clear hint takes the header, outside the key side's window */
    hl_side = (uint8_t)sides;
    pal_view = (uint8_t)(hl_b == HL_PALETTE && (sides & HL_KEYS));
    pal_due = pal_view;
    lcd_ovl = ovl;
    lcd_ovl_kx = (uint8_t)kx;
    lcd_ovl_ky1 = (uint8_t)ky1;
    lcd_ovl_by = (uint8_t)by;
    hl_due = (uint8_t)sides;
}

/* MODERN: the lock's message, still on show, ends as the layer is used or closes, so the header it covers is drawn at the
 * next frame, only its own sections (the feedback audit's 4 and 7) */
static void lay_msg_end(void)
{
    if (msg_until && msg_until == g1s.lock_until)
        msg_until = fm1_ms;
}

static void hl_close(void)
{
    if (hl_b == HL_NONE)
        return;
    hl_set(0);
    hl_b = HL_NONE;
}

/* MODERN (#552): button b's layer locked open (panel.c, a layer held + HOME): it opens as HOME is let go, its button
 * counting as held (lay_lock_bit) until HOME again or the button tapped; its sides open whole again */
static void hl_lock(uint32_t b)
{
    hl_close();
    hl_cand = (uint8_t)b;
    hl_used = 0;
    hl_shut = 0;
    hl_t0 = fm1_ms - HL_VIEW_MS;
}

/* OCT under a held verb (panel.c page_keys, D-1919): its key side shows at once with the next things, as soon as the
 * verb is held alone again (only a paging verb's: a button held before the verb, HOME or ENV, keeps its layer closed) */
static void hl_show_now(void)
{
    if (hl_cand != HL_NONE && (HL_PAGERS >> hl_cand & 1u) && hl_b == HL_NONE) {
        hl_used = 0;
        hl_t0 = fm1_ms - HL_VIEW_MS;
    }
}

/* the first combination's rule (D-1901), from panel.c: another control used while the button is held, keep the side it
 * belongs to (HL_KEYS: a key, HL_BAR: a knob or another button). Before the layer shows it never opens this hold, but
 * ENV and GLO still show their keys after a key press */
static void hl_combo(uint32_t keep)
{
    lay_msg_end();                                  /* (a locked layer's button is not in panel_held under a knob or a key) */
    if (hl_cand == HL_NONE || !(panel_held >> HL_BTN[hl_cand] & 1u))
        return;
    if (hl_b == HL_NONE || hl_b == HL_STEP) {       /* (its layer not open: it opens no more this hold) */
        if ((hl_cand == HL_ENV || hl_cand == HL_GLO) && keep == HL_KEYS)
            hl_shut |= HL_BAR;
        else
            hl_used = 1;
        return;
    }
    hl_shut |= (HL_KEYS | HL_BAR) & ~keep;
    hl_due |= hl_side & keep;                       /* (the key side follows a mute, a solo, an arm) */
    if (hl_side & ~keep) {
        if (hl_side & keep)
            hl_set(hl_side & keep);
        else
            hl_close();
    }
}

/* MODERN: a knob turned with button b (GLO; EDIT on a delay's row) held: its bar opens at once, whatever was used since
 * its press or is held with it, so the setting the knob moves shows (the owner 2026-12-20, the feedback audit). On STEPS
 * the knob row shows GLO's knobs already (D-1946); the button's release closes the bar */
static void hl_knob_bar(uint32_t b)
{
    uint8_t it[HL_MAX];
    uint32_t sides, sig;
    if (!((panel_held | lay_lock_bit) >> HL_BTN[b] & 1u) || (hl_b == b && (hl_side & HL_BAR)) || help_on || sb_on)
        return;
    if (hl_cand == b) {
        hl_shut |= HL_KEYS;
        if (hl_b == b)
            hl_close();
    }
    (void)hl_rows(b, it, &sides, &sig);
    if (!(sides & HL_BAR))
        return;
    hl_close();
    hl_cand = (uint8_t)b;
    hl_used = 1;
    hl_shut = HL_KEYS;
    hl_b = (uint8_t)b;
    hl_sig = sig;
    hl_set(HL_BAR);
}

/* buttons pressed (panel_edges, before anything uses them): another button while the button is held is a combination;
 * a button of HL_BTN pressed alone is the one whose layer may open */
static void hl_press(uint32_t p)
{
    uint32_t b;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (p == 1u << HL_BTN[HL_SEL])                  /* SEL allows a shorter time than the delay plays; another button cancels */
        le.ok = 1;
    else if (p)
        le.k = 0;
#endif
    if (p && home_hold) {
        if (p == (1u << BTN_LFO) && home_ready())
            home_move(0, 0);
        else
            home_end();
    }
    if (hl_cand != HL_NONE && (HL_PAGERS >> hl_cand & 1u))
        p &= ~3u;                                   /* (OCT under a paging verb turns its keys' page: no combination, G1) */
    if (p & ~(hl_cand != HL_NONE ? 1u << HL_BTN[hl_cand] : 0u))
        hl_combo(HL_BAR);
    for (b = 0; b < HL_NB; b++)
        if ((p >> HL_BTN[b] & 1u) && (panel_held & 0x3FFFu) == 1u << HL_BTN[b]) {
            if (hl_b != HL_STEP)                    /* (a held step's bar stays: no layer opens over it) */
                hl_close();
            if (b == HL_HOME && page == PAGE_SEQ && !lay_lock_bit && !sr_on && seq_held < 0 && !help_on && !sb_on)
                home_hold = 1;
            hl_cand = (uint8_t)b;
            hl_t0 = fm1_ms;
            hl_used = 0;
            hl_shut = 0;
            g1s.lay_pg = 0;
        }
}

/* buttons let go: the button's layer closes before its own job draws */
static void hl_release(uint32_t rel)
{
    if (rel >> BTN_HOME & 1u)
        home_end();
    if (hl_cand != HL_NONE && (rel >> HL_BTN[hl_cand] & 1u)) {
        if (hl_b != HL_STEP)
            hl_close();
        hl_cand = HL_NONE;
    }
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (rel >> BTN_EDIT & 1u)
        line_commit();
#endif
}

/* every pass (panel_status): the layer opens when its button has been held alone its moment (once a press), closes under
 * a card or in sandbox mode, follows the state. Returns the button + 1 as its layer opens, else 0 */
static uint32_t hl_poll(void)
{
    uint8_t it[HL_MAX];
    uint32_t sides, sig, b = hl_cand;
    int due;
    panel_held |= lay_lock_bit;                     /* (a layer locked open: its button counts as held, MODERN) */
    due = b != HL_NONE && !hl_used && (panel_held & 0x3FFFu) == 1u << HL_BTN[b] && fm1_ms - hl_t0 >= HL_VIEW_MS;
    if (hl_b == HL_STEP && (due || !hs_want() || hs_knobs()))   /* (a button's layer due: it shows instead, the
                                                     * step's bar after it; its knobs: the STEPS page's knob row, D-1946) */
        hl_close();
    if (home_hold) {
        if (!home_ready())
            home_end();
        else if (due || (home_hold == 2u && home_changed())) {
            home_move(0, 0);
            return 0;
        }
    }
    if (hl_b == HL_NONE && !due && hs_want() && !hs_knobs()) {   /* (MODERN: a drum row's feel bar) */
        hl_b = HL_STEP;
        hl_shut = 0;
        (void)hl_rows(HL_STEP, it, &sides, &hl_sig);
        hl_set(HL_BAR);
        return 0;
    }
    if (hl_b != HL_NONE) {
        if (help_on || sb_on) {
            hl_close();
            return 0;
        }
        (void)hl_rows(hl_b, it, &sides, &sig);
        if (sig != hl_sig) {                        /* (the state, a condition or a value changed: its rows again) */
            hl_sig = sig;
            if (hl_b == HL_SEQ && vp_kind())
                ui_rows();                          /* TRACKS: the track started another pattern while SEQ stayed down */
            sides &= ~(uint32_t)hl_shut;
            if (!sides)
                hl_close();
            else if (sides != hl_side || hl_by(sides) != lcd_ovl_by || hl_ky(sides) != lcd_ovl_ky1)   /* (another shape,
                                                     * the bar's lines, the keys with names) */
                hl_set(sides);
            else
                hl_due = hl_side;
        }
        return 0;
    }
    if (b == HL_NONE || hl_used || (panel_held & 0x3FFFu) != 1u << HL_BTN[b] || lcd_ovl || help_on || sb_on
        || fm1_ms - hl_t0 < HL_VIEW_MS)
        return 0;
    hl_used = 1;
#ifdef MT_CONTROLS
    if (b == HL_SEL && !page && mt_play_device(0, 0) < 0) {
        ui_msg(MSG_TRACK_BTN ": tracks  PLAY: mix", 1200);
        return 0;
    }
#endif
    (void)hl_rows(b, it, &sides, &hl_sig);
    if (!(sides & ~(uint32_t)hl_shut))
        return 0;
    hl_b = (uint8_t)b;
    hl_set(sides & ~(uint32_t)hl_shut);
    return b + 1u;
}

/* from panel_draw_now: the sides asked for (the palette: pal_ui.c pal_follow) */
static __attribute__((noinline)) void hl_draw(void)   /* (not inlined: its rows off panel_draw's frame, #1452) */
{
    uint8_t it[HL_MAX];
    uint32_t n, sides, due = hl_due;
    hl_due = 0;
    if (hl_b == HL_NONE)
        return;
    n = hl_rows(hl_b, it, &sides, &hl_sig);
    if ((due & hl_side & HL_KEYS) && hl_b != HL_PALETTE) {
        if (!(hl_side & HL_BAR) && hl_foot(it, n) != lcd_ovl_ky1) {   /* (a key's job named more keys or fewer: D-1972) */
            hl_set(hl_side);
            due |= hl_due;
            hl_due = 0;
        }
        hl_keys(it, n);
    }
    if (due & hl_side & HL_BAR) {
        lcd_ovl_self = 1;
        if (hl_side & HL_KEYS) {                    /* (left of the key side, and the footer's corner under the keys) */
            lcd_fill(OVL_SX, OVL_SY1, KS_W, 240u - OVL_SY1, P_PANEL);
            (void)hl_bar(it, n, lcd_ovl_by, OVL_SX, 1);
        } else
            (void)hl_bar(it, n, lcd_ovl_by, 240u, 1);
        lcd_ovl_self = 0;
    }
}
