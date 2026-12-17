/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The held layers (D-1900, D-1901, D-1902; MODERN's, G1: D-1914..D-1921): a button that is the held part of a combination
 * (controls.h HL_BTN: SEQ, PLAY, HOME, ENV, REC, SEL, FX, SAVE, GLO, EDIT), held alone a moment with no other control used
 * since its press, shows what it does with
 * another control where the FM-1 is: each row of the controls table held with it that works in the state, its condition
 * holding (controls.h HL_*). The rows whose other control is a key label the keys on the key side, along the right edge
 * in the palette's design (pal_ui.c, D-942): the legend band, the white key ends and the black keys, each key named by what
 * it acts on (a track, a drum row, a step, a pitch), sky when on (armed, soloed), grey when muted, grey and blank with
 * nothing behind it, plain and blank when it keeps its own job; key n is thing n of the set on screen (a device on SOUND, a
 * track, a drum row, a pattern on TRACKS, a step, a song entry), OCT under the verb its next ones (g1s.verb_pg, D-1919). ENV's
 * key side is the palette itself. A layer shows its key side or its bar, never both (D-1913, controls-h.ts). The other rows are
 * the bottom bar's entries, flowed as the hint lines are after a tag (SEQ +). Both sides are overlays over the page,
 * which draws at its full size under them, plain (lcd_ovl.h OVL_HELD): the key side from the top bar down to the
 * footer, the bar as tall as its lines over the page's foot, across the whole width, or left of the key side with it
 * (the key side then down to the screen's foot). The top bar stays whole. After the first combination only the side
 * used stays (a key closes the bar, a knob or another button the key side); a closed side stays closed until the
 * button's next press. It closes at the button's release, which does the button's own job only when neither a combination
 * was used nor its layer showed (the cancel rule, D-1917: panel.c marks it used as it opens). Never over a card, in sandbox
 * mode, or while the patch wires ENV's or SEL's jack (a Gate there). It only
 * draws. Needs help_ui.c, seq_ui.c and pal_ui.c before it; panel.c calls hl_press, hl_release, hl_combo, hl_poll and
 * hl_draw. */

#define HL_VIEW_MS 600u                             /* held alone this long */
#define HL_PAGERS ((1u << HL_SEQ) | (1u << HL_SEL) | (1u << HL_PLAY) | (1u << HL_REC) | (1u << HL_SAVE))   /* (OCT pages their keys) */
#define HL_NONE 0xFFu
#define HL_KEYS 1u                                  /* the key side */
#define HL_BAR 2u                                   /* the bottom bar */
#define HB_PITCH 12u                                /* the bar's lines (controls-h.ts HL_LINES of them beside the key side) */
#define KS_W (240u - OVL_SX)                        /* the key side: 96 px (controls-h.ts HL_KEYS_W) */
#define KS_Y0 (OVL_SY0 + 16u)                       /* .. its keys, under the legend band */
#define KS_P 16u                                    /* a white key: F3 .. A4 whole, B4 in part */
#define KS_WE 40u                                   /* the white key ends' width; the black keys from there to the edge */
#define KS_BT 14u                                   /* a black key's thickness: FONT_S's line */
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
#define HV_TAG 24u
#define HV_24 16u                                   /* hv_put: a number in 24ths: + before it above 0, /24 after it not 0 */
static char *hv_e;                                  /* hv_make: the entries' end */
static uint8_t hv_pn, hv_pc;                        /* .. its fours (the top rule's segments, 0 or 1: none) and the one showing */
static uint8_t hv_locked;                           /* .. a lock stop's rows locked on the held step (bit k: knob k) */
static uint8_t hv_lockpg;                           /* .. its caps are a lock stop's rows */
/* EDIT's four showing: its second (LOAD, KEEP) only with the pattern store on */
static uint32_t edit_pg(void) { return g1s.lay_pg && hc_pattern_store(); }
/* the stops ALGO turns a held step through: its note, then the pages of the device its track drives (seq_lock_pages) */
static __attribute__((noinline)) uint32_t hv_stops(void) { uint16_t l[PG_PAGES]; return 1u + seq_lock_pages(l, PG_PAGES); }
/* an entry: the control (k & 15 < 4: knob k + 1, its label a, then its value; else the text c, then its word a and the
 * value), the value b (b 0: the number n) */
static __attribute__((noinline)) void hv_put(uint32_t k, const char *c, const char *a, const char *b, int32_t n)
{
    char *p = hv_e;
    if ((k & 15u) < 4u) {
        *p++ = (char)((k & 15u) + 1u);
        *p++ = 0;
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
    if (b == HL_EDIT && mod >= 0 && (help_state() == HS_DRUM || help_state() == HS_ROLL)) {   /* EDIT on STEPS: the pattern's
                                                     * tools, ALGO: the pattern store's */
        if (edit_pg()) {                            /* (a knob that moves things: "< >", turn it either way) */
            hv_put(0, 0, "LOAD", "< >", 0);
            hv_put(1, 0, "KEEP", "< >", 0);
        } else {
            hv_put(0, 0, "SHIFT", "< >", 0);
            hv_put(1, 0, "ROW", "< >", 0);
            hv_put(2, 0, "SWING", eng_swing8((uint32_t)mod, (uint32_t)eng_pattern_playing((uint32_t)mod)) ? MSG_8THS : MSG_16THS, 0);
            hv_put(3, 0, "SIZE", 0, (int32_t)seq_len(mod));
        }
        if (hc_pattern_store())
            hv_page(edit_pg() + 1u, 2u);
    }
    if (b == HV_DEF && mod >= 0) {                 /* STEPS, nothing held: K1..K4 the track's LEN, RATE, SWING, GATE (the
                                                     * pattern's own where it has them, as seq_track_knob sets them) */
        uint32_t rt = (uint32_t)eng_pattern_rt((uint32_t)mod, (uint32_t)eng_pattern_playing((uint32_t)mod));
        char unit[8];
        hv_put(0, 0, "LEN", 0, seq_len(mod));
        *put_param(v, &DEFS[T_STEPS], STEPS_P_RATE, (rt & 15u) != 15u ? (int32_t)(rt & 15u) << 16
                   : eng_get_param((uint32_t)mod, STEPS_P_RATE)) = 0;
        hv_put(1, 0, "RATE", v, 0);
        fmt_int(v, rt >> 4 != 15u ? (int32_t)ENG_SWING_PCT(rt >> 4) : (eng_get_param((uint32_t)mod, STEPS_P_SWING) + 32768) >> 16);
        put(v + str_len(v), "%")[0] = 0;
        hv_put(2, 0, "SWING", v, 0);
        value_parts(&DEFS[T_STEPS], STEPS_P_GATE, eng_get_param((uint32_t)mod, STEPS_P_GATE), num, unit);
        put(num + str_len(num), unit)[0] = 0;
        hv_put(3, 0, "GATE", num, 0);
    }
    if (b != HL_STEP || mod < 0)
        ;
    else if (!sr_on && seq_held < 0) {             /* a drum row's black key held: its feel offset (D-844) */
        v[0] = 0;
        if (seq_row_list < seq_rl_n)
            drum_row_name(seq_rl_map, seq_rl_row, seq_row_list, v);
        put(put(hv_tag, "ROW "), v)[0] = 0;
        hv_put(9u | HV_24, "OCT-/+", "feel ", 0, seq_row_off(seq_row_list));
    } else if ((pg = seq_lock_page()) != 0) {      /* a lock stop: its rows at the held step's values (STEP 5 > KICK) */
        uint32_t m;
        int32_t lv;
        char unit[8];
        hv_lockpg = 1;                              /* (the page's header names the device and the page, D-1947) */
        for (k = 0; k < pg->nrows && k < 4u; k++) {
            m = pg->mod[k];
            if (m >= (uint32_t)eng_nmodules())
                continue;
            if (eng_lock_get((uint32_t)mod, seq_lock_pat(mod), (uint32_t)st, m, pg->par[k], &lv))
                hv_locked |= (uint8_t)(1u << k);
            else
                lv = eng_get_param(m, pg->par[k]);
            caps(v, pg->lab[k], pg->llen[k], 12u);
            value_parts(&DEFS[eng_type(m)], pg->par[k], lv, num, unit);
            put(num + str_len(num), unit)[0] = 0;  /* (80.0ms: the unit right after the number) */
            hv_put(k, 0, v, num[0] ? num : "-", 0);
        }
    } else if (st >= 0) {                          /* the held step: its knobs, ALGO's stops, ARP, OCT */
        const char *no = 0;
        w = eng_steps_note((uint32_t)mod, (uint32_t)st, seq_grid_note(map, seq_row));
        if (!w && map < 0 && sr_on)
            w = sr_step_main(mod);                 /* (as vp_word, without aiming the roll) */
        x = w ? eng_steps_time((uint32_t)mod, (uint32_t)st, (w >> 12) & 127u) : 0u;
        q = put(hv_tag, "STEP ");
        fmt_int(q, st + 1);
        q += str_len(q);
        *q++ = ' ';
        if (map >= 0)
            seq_row_name(map, seq_row, q);
        else if (w)
            *seq_note_name(q, (w >> 12) & 127u) = 0;
        else
            q[-1] = 0;
        caps(hv_tag, hv_tag, str_len(hv_tag), 20u);
        if (!w)
            no = "-";
        hv_put(0, 0, "STEP", 0, st + 1);
        hv_put(1, 0, "VEL", no, (int32_t)((w >> 19) & 127u));
        hv_put(2, 0, "LEN", no, (int32_t)((w >> 6) & 63u) + 1);
        if (w >> 26 == ENG_NOTE_COND)
            seq_cond_name(v, eng_steps_cond((uint32_t)mod, (uint32_t)st, (w >> 12) & 127u))[0] = 0;
        else {
            fmt_int(v, 100 - 5 * (int32_t)(w >> 26 & 31u));
            put(v + str_len(v), "%")[0] = 0;
        }
        hv_put(3, 0, "CHANCE", no ? no : v, 0);
        k = x ? ENG_TIME_RATCHET(x) : 1u;
        hv_put(9, "ARP", "ratchet ", k == ENG_HITS_FLAM ? "flam" : 0, (int32_t)k);
        hv_put(9u | HV_24, sr_on && map < 0 ? "OCT-+\001" : "OCT-/+", "micro ", 0, x ? ENG_TIME_MICRO(x) : 0);
    }
    return hv_e;
}

/* button b's rows that work where the FM-1 is into it (HL_MAX bytes); how many. *sides: the sides they fill, *sig: which
 * (HL_STEP: none, its bar's values: hv_make) */
static uint32_t hl_rows(uint32_t b, uint8_t *it, uint32_t *sides, uint32_t *sig)
{
    uint32_t s = help_state(), k = b * HS_COUNT + s, n = 0, c, i, m;   /* (MODERN's layers alone: D-1912) */
    const uint8_t *l = HL_LIST;
    char eb[HV_EB], tg[HV_TAG], *e = hv_make(b, eb, tg), *q;
    *sides = e != eb ? HL_BAR : 0u;
    m = b;                                          /* (a signature of the bar's entries and tag) */
    for (q = eb; q < e; q++)
        m = m * 33u + (uint8_t)*q;
    for (q = tg; *q; q++)
        m = m * 33u + (uint8_t)*q;
    m = s + m * 977u + g1s.verb_pg * 7u + page + (uint32_t)hv_locked * 131u + hv_pc * 13u + hv_pn;   /* (OCT under the verb, the
                                                     * set: its keys again; the locks, the four showing) */
    if (b == HL_STEP) {
        *sig = m;
        return 0;
    }
    for (i = HL_START[k]; i < HL_START[k + 1u]; i++) {
        c = HL_COND[l[i]];
        if ((c & 63u) && !HC_FN[c & 63u]() == !(c >> 7))
            continue;
        it[n++] = l[i];
        *sides |= c & HL_KEYROW ? HL_KEYS : HL_BAR;
        m = m * 61u + l[i] + 1u;
    }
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

/* scanline r (0..HV_CH - 1) of a cap w px wide centred on cx: the knob's circle stretched to hold its value */
#define HV_CH 22u                                   /* a cap's height: FONT_N's line and a margin */
#define HV_KNOB_H 40u                               /* a bar of caps: its rule, the caps, their labels (px) */
static void hv_cap_row(uint16_t *row, uint32_t cx, uint32_t w, uint32_t r, uint16_t c)
{
    int32_t dy = 2 * (int32_t)r + 1 - (int32_t)HV_CH, j, dx, h = (int32_t)HV_CH;
    for (j = 0; j < (int32_t)w; j++) {
        dx = j < h / 2 ? 2 * j + 1 - h : j >= (int32_t)w - h / 2 ? 2 * (j - ((int32_t)w - h)) + 1 - h : 0;
        if (dx * dx + dy * dy <= h * h)
            row[cx - w / 2u + (uint32_t)j] = c;
    }
}

/* button b's bar (HL_STEP: the held step's, under the page's header, D-1947; HV_DEF: the STEPS page's knobs, as part of
 * the page) from the rows of it[0..n) not on the key side and hv_make's entries, w px wide from the screen's left edge,
 * drawn from row y0 (to the screen's foot, a bar of caps HV_KNOB_H rows) a scanline at a time (one band: its lines overlap their neighbours' boxes, screen_text.h) when draw; its
 * height in px. A bar of knobs (D-1926, D-1940, D-1946) is a row of caps, a quarter of w each in knob order, in the knobs'
 * own colours (font_bc.c KNOB_HUE, the controls sheet's knobs): the value inside in FONT_N (FONT_S when too wide), its
 * label under it in the knob's colour; a row locked on the held step: the cap filled, night digits; on a lock page a row
 * not locked: a night cap edged in the colour, its digits in the colour (the sheet's knob on its own colour); every other
 * cap filled. Above them the rule (2 px; the fours: a segment each, the one showing lit). No button name and no buttons:
 * the controls sheet lists them (D-1946). A bar without knobs (a drum row's feel) flows its tag and buttons as the hint lines do, HB_PITCH apart */
static uint32_t hb_draw(uint32_t b, const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw)
{
    char tag[HV_TAG + 4u], eb[HV_EB], *end = hv_make(b, eb, tag);
    uint32_t i, x, y, line = 0, base, sp = text_w(&FONT_S, " ", -1), tw, kw, ew, k, nc = 0, ty, cell = w / 4u,
             co = 3u, h;
    uint16_t *row, rule = b == HV_DEF ? P_NIGHT : lay_lock_bit ? P_GOLD : P_SKY;   /* (locked open, MODERN: gold) */
    const char *ks, *ws, *q, *e = eb;
    struct { const char *v, *l; const font_t *f; uint16_t cx, cw, vw, fill, edge, ink, lab; } c[4];   /* the caps, read once */
    while (nc < 4u && e < end && (uint8_t)e[0] - 1u < 4u) {   /* knob k: label, value */
        k = (uint8_t)e[0] - 1u;
        c[nc].l = e + 2;
        ws = c[nc].l + str_len(c[nc].l) + 1u;
        e = ws + str_len(ws) + 1u;
        x = !ws[0] || str_eq(ws, "-");
        c[nc].v = x ? "-" : ws;
        c[nc].f = text_w(&FONT_N, c[nc].v, -1) + 10u <= cell - 2u ? &FONT_N : &FONT_S;
        c[nc].vw = (uint16_t)text_w(c[nc].f, c[nc].v, -1);
        c[nc].cx = (uint16_t)(cell * k + cell / 2u);
        c[nc].cw = (uint16_t)(c[nc].vw + 12u > cell - 2u ? cell - 2u : c[nc].vw + 12u < HV_CH ? HV_CH : c[nc].vw + 12u);
        x = hv_lockpg && !(hv_locked >> k & 1u);    /* (a lock page's row not locked: the sheet's knob on its own colour) */
        c[nc].fill = x ? P_NIGHT : KNOB_HUE[k];
        c[nc].edge = KNOB_HUE[k];
        c[nc].ink = x ? KNOB_HUE[k] : P_NIGHT;      /* (night on each hue 5.8..10.2 : 1; each hue on night the same) */
        c[nc].lab = KNOB_HUE[k];                    /* (on the panel 5.1..8.8 : 1) */
        nc++;
    }
    tw = nc ? 0u : text_w(&FONT_S, tag, -1) + 6u;   /* (no button's name: D-1946) */
    ty = y0 + 3u;
    h = nc ? HV_KNOB_H : 0u;
    for (y = y0; y < (draw ? (h ? y0 + h : 240u) : y0 + 1u); y++) {
        row = lcd_line;
        line = 0;
        if (draw) {
            for (x = 0; x < w; x++)
                row[x] = (!nc && x - 2u < tw && y - ty < FONT_S.h) || (y < y0 + 2u && hv_pn < 2u) ? rule
                    : b == HV_DEF ? P_NIGHT : P_PANEL;
            if (y < y0 + 2u && hv_pn > 1u)          /* (the fours: as the device header's page dashes) */
                dashes_onto(row, 2, (int32_t)w - 2, 2u, hv_pn, hv_pc, rule, P_SEC2_OFF);
            if (!nc)
                text_at(row, w, &FONT_S, y, ty + FONT_S.base, tag, 5u, P_NIGHT);
            for (k = 0; k < nc; k++) {              /* the caps */
                if (y - y0 - co < HV_CH) {
                    hv_cap_row(row, c[k].cx, c[k].cw, y - y0 - co, c[k].edge);
                    if (c[k].fill != c[k].edge && y - y0 - co - 2u < HV_CH - 4u)   /* (its edge: 2 px of the colour) */
                        hv_cap_row(row, c[k].cx, c[k].cw - 4u, y - y0 - co, c[k].fill);
                }
                text_at(row, w, c[k].f, y, y0 + co + (HV_CH + c[k].f->h) / 2u - (c[k].f->h - c[k].f->base) + 1u, c[k].v,
                        c[k].cx - c[k].vw / 2u, c[k].ink);
                text_at(row, w, &FONT_S, y, y0 + co + HV_CH + 1u + FONT_S.base, c[k].l,
                        c[k].cx - text_w(&FONT_S, c[k].l, -1) / 2u, c[k].lab);   /* (its label: capitals, hv_make) */
            }
        }
        x = tw + 8u;                                /* the buttons: every line of a
                                                     * bar without knobs */
        for (i = 0, q = e; (i < n || q < end) && !nc; i++) {
            if (i < n && (HL_COND[it[i]] & HL_KEYROW))
                continue;
            if (i < n) {
                ks = hl_key(it[i]);
                ws = hl_word(it[i]);
            } else {                                /* (the values after the rows) */
                ks = q;
                ws = ks + str_len(ks) + 1u;
                q = ws + str_len(ws) + 1u;
            }
            kw = text_w(&FONT_S, ks, -1);
            ew = kw + sp + text_w(&FONT_S, ws, -1);
            if (x + ew > w - 2u) {
                x = 4u;
                line++;
            }
            if (draw) {
                base = ty + line * HB_PITCH + FONT_S.base;
                text_at(row, w, &FONT_S, y, base, ks, x, P_INK);
                text_at(row, w, &FONT_S, y, base, ws, x + kw + sp, P_DIM);
                if (y + FONT_S.base == base)
                    hl_join();
            }
            x += ew + 8u;
        }
        if (draw)
            lcd_line_out(0, y, w);
    }
    return h ? h : 5u + HB_PITCH * (line + 1u);
}
static uint32_t hl_bar(const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw) { return hb_draw(hl_b, it, n, y0, w, draw); }
/* button b's layer (HL_*) shows its bar or its key side */
static int hl_showing(uint32_t b) { return hl_b == b && hl_side; }
/* the STEPS page's caps (seq_ui.c seq_frame): a signature of what they show */
static __attribute__((noinline)) uint32_t hv_def_sig(void)   /* (not inlined: its entries off seq_frame's frame) */
{
    char eb[HV_EB], tg[HV_TAG], *e = hv_make(HV_DEF, eb, tg), *q;
    uint32_t m = 2166136261u;
    for (q = eb; q < e; q++)
        m = (m ^ (uint8_t)*q) * 16777619u;
    return m | 1u;
}

/* white key i (0..9: F3 .. A4) or black key i (0..7: F#3 .. A#4) on the key side: its name into s (24 bytes) and its mark.
 * row: the word of the row for that colour (0: none, the key keeps its job); key: SEL's rows for any key (its pitch) */
static uint32_t hl_label(const char *row, int key, int white, uint32_t i, char *s)
{
    static const uint8_t W[10] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16}, B[8] = {1, 3, 5, 8, 10, 13, 15, 17};
    int mod = seq_rows_mod(), on, off = 0, k = (int)i + (white ? 16 : 8) * (int)g1s.verb_pg;   /* (thing k: G1) */
    s[0] = 0;
    if (key) {                                      /* REC + a key: that key's pitch, the keys' octave with it */
        seq_note_name(s, (uint32_t)clampi(53 + (white ? W[i] : B[i]) + 12 * octave, 0, 127))[0] = 0;
        return KM_PLAIN;
    }
    if (!row)
        return KM_SAME;
    if (white) {
        if (page == PAGE_SONG || page == PAGE_ENV) {   /* SONG: entry k of the 16 the cursor is among (SAVE: one past the
                                                     * last adds one); TRACKS: pattern k */
            if (page == PAGE_SONG && (k = song_key(i, white)) >= song_len() + (hl_b == HL_SAVE))
                return KM_NONE;
            put2(put(s, page == PAGE_SONG ? "E" : "P"), k + 1)[0] = 0;
        } else
            fmt_int(put(s, "step "), seq_pg * 16 + k + 1);   /* a drum grid's steps (REC, SAVE, FX) */
        return KM_PLAIN;
    }
    if (page == 0u) {                               /* SOUND: device k, sky when it takes the keys */
        if (k >= (int)pg_ndev)
            return KM_NONE;
        caps(s, pg_dev[k].name, pg_dev[k].nlen, 14u);
        on = env_armed((uint32_t)k);
    } else if (mod >= 0) {                          /* a drum grid: its rows, the keys' bank (D-1552) and OCT's next; soloed
                                                     * (SEL) sky, muted grey */
        if ((k = drum_key_row(seq_rl_n, (int)i)) < 0)
            return KM_NONE;
        drum_row_name(seq_rl_map, seq_rl_row, (uint32_t)k, s);
        s[ENG_DRUM_NAME] = 0;
        on = seq_solo == (int8_t)seq_trk && seq_solo_row == (int8_t)k;
        off = eng_steps_row_muted((uint32_t)mod, seq_list_note((uint32_t)k));
    } else {                                        /* the tracks: armed (REC) or soloed (SEL) sky, muted grey */
        if (k >= eng_steps_count())
            return KM_NONE;
        seq_name((uint32_t)k, s);
        mod = eng_steps_module((uint32_t)k);
        on = hl_b == HL_REC ? seq_mod_armed(mod) : seq_solo == (int8_t)k && seq_solo_row < 0;
        off = eng_steps_muted((uint32_t)mod);
    }
    return hl_b == HL_SEQ && page ? (off ? KM_OFF : KM_PLAIN) : on ? KM_ON : KM_PLAIN;
}

/* a key's name s in its tile, from (x, y), room px wide and th high: in FONT_S when it fits, else in FONT_XS, the next
 * size down, cut at a whole letter only when even that does not fit (D-1902) */
static void hl_tile_text(uint32_t x, uint32_t y, uint32_t th, uint32_t room, char *s, uint16_t ink, uint16_t bg)
{
    const font_t *f = text_w(&FONT_S, s, -1) <= room ? &FONT_S : &FONT_XS;
    if (f == &FONT_XS)
        fit(s, f, room);
    text_bc(f, x, y + (th - f->h) / 2u, s, ink, bg, room, TA_LEFT);
}

/* the key side (not HOME's: the palette): the legend band (a black key's swatch and word, a white key's; SEL's word alone),
 * the white keys' ends and edges, the black keys over them to the edge, each key named and marked (hl_label) */
static void hl_keys(const uint8_t *it, uint32_t n)
{
    const char *lb = 0, *lw = 0, *lk = 0, *k;
    char s[24];
    uint32_t i, y, m, cx = OVL_SX + 4u;
    uint16_t bg;
    for (i = 0; i < n; i++)
        if (HL_COND[it[i]] & HL_KEYROW) {
            k = hl_key(it[i]);
            *(k[0] == 'B' ? &lb : k[0] == 'W' ? &lw : &lk) = hl_word(it[i]);
        }
    lcd_ovl_self = 1;
    lcd_fill(OVL_SX, OVL_SY0, KS_W, KS_Y0 - OVL_SY0, P_SKY);
    if (lk)
        text_bc(&FONT_S, cx, OVL_SY0 + 1u, lk, P_NIGHT, P_SKY, 240u - cx, TA_LEFT);
    for (i = 0; !lk && i < 2u; i++) {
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
    lcd_fill(OVL_SX, KS_Y0, KS_W, OVL_SY1 - KS_Y0, P_SAND);
    for (i = 1; i <= 10u; i++)                      /* the white keys' edges */
        lcd_fill(OVL_SX, KS_Y0 + i * KS_P, KS_W, 1, P_DIM);
    for (i = 0; i < 10u; i++) {
        m = hl_label(lw, lk != 0, 1, i, s);
        y = KS_Y0 + i * KS_P;
        if (m == KM_SAME)
            continue;
        bg = m == KM_ON ? help_pct(P_SKY, 75u) : m == KM_PLAIN ? P_SAND : P_DIM;
        lcd_fill(OVL_SX, y + 1u, KS_WE, KS_P - 1u, bg);
        if (m != KM_NONE)
            hl_tile_text(OVL_SX + 3u, y + 1u, KS_P - 1u, KS_WE - 4u, s, P_NIGHT, bg);
    }
    for (i = 0; i < 8u; i++) {
        static const uint8_t AT[8] = {1, 2, 3, 5, 6, 8, 9, 10};   /* (pal_ui.c PK_AT: the white keys' edge it sits on) */
        m = hl_label(lb, lk != 0, 0, i, s);
        y = KS_Y0 + AT[i] * KS_P - KS_BT / 2u;
        bg = m == KM_ON ? help_pct(P_SKY, 75u) : m == KM_PLAIN || m == KM_SAME ? P_NIGHT : P_DIM;
        lcd_fill(OVL_SX + KS_WE, y, KS_W - KS_WE, KS_BT, bg);
        if (m == KM_PLAIN || m == KM_ON || m == KM_OFF)
            hl_tile_text(OVL_SX + KS_WE + 4u, y, KS_BT, KS_W - KS_WE - 6u, s, bg == P_NIGHT ? P_INK : P_NIGHT, bg);
    }
    lcd_ovl_self = 0;
}

/* a held step's caps under the page's header (D-1947): a bar of caps, unless they would hide the held cell (a drum grid's
 * top two rows: then at the foot, as the other bars) */
static __attribute__((noinline)) int hs_top(void)   /* (not inlined: its entries off hl_by's frame) */
{
    char eb[HV_EB], tg[HV_TAG], *e = hv_make(HL_STEP, eb, tg);
    return e > eb && (uint8_t)eb[0] - 1u < 4u && (seq_map() < 0 || seq_row >= 2u);
}
/* the bar's top row for these sides: as tall as its lines (240: no bar) */
static uint32_t hl_by(uint32_t sides)
{
    uint8_t it[HL_MAX];
    uint32_t n, all, sig;
    if (!(sides & HL_BAR))
        return 240u;
    n = hl_rows(hl_b, it, &all, &sig);
    if (hl_b == HL_STEP && hs_top())               /* (a held step's caps: under the page's header, D-1947) */
        return OVL_SY0;
    return 240u - hl_bar(it, n, 0, sides & HL_KEYS ? OVL_SX : 240u, 0);
}

/* the layer shows these sides (0: none): the overlay's shape, the palette for HOME's key side, all drawn again (the page
 * whole at the next panel_draw, below the top bar) */
static void hl_set(uint32_t sides)
{
    scr_erase(0, OVL_SY0, 240u, 240u - OVL_SY0);   /* (the screen as text: the page and the layer as they were go; the whole
                                                     * redraw reports them as they are) */
    hl_side = (uint8_t)sides;
    pal_view = (uint8_t)(hl_b == HL_ENV && (sides & HL_KEYS));
    pal_due = pal_view;
    lcd_ovl = sides ? OVL_HELD : help_on ? OVL_CARD : OVL_NONE;
    lcd_ovl_kx = (uint8_t)(sides & HL_KEYS ? OVL_SX : 240u);
    lcd_ovl_ky1 = (uint8_t)(sides & HL_BAR ? 240u : OVL_SY1);
    lcd_ovl_by = (uint8_t)hl_by(sides);
    lcd_ovl_be = (uint8_t)(lcd_ovl_by == OVL_SY0 ? OVL_SY0 + HV_KNOB_H : 240u);
    hl_due = (uint8_t)sides;
    ovl_changed();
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
 * verb is held alone again */
static void hl_show_now(void)
{
    if (hl_cand != HL_NONE && hl_b == HL_NONE) {
        hl_used = 0;
        hl_t0 = fm1_ms - HL_VIEW_MS;
    }
}

/* the first combination's rule (D-1901), from panel.c: another control used while the button is held, keep the side it
 * belongs to (HL_KEYS: a key, HL_BAR: a knob or another button). Before the layer shows it never opens this hold, but
 * HOME + a key (a palette key held to save) still opens the palette alone, as D-942 does */
static void hl_combo(uint32_t keep)
{
    if (hl_cand == HL_NONE || !(panel_held >> HL_BTN[hl_cand] & 1u))
        return;
    if (hl_b == HL_NONE || hl_b == HL_STEP) {       /* (its layer not open: it opens no more this hold) */
        if (hl_cand == HL_ENV && keep == HL_KEYS)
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

/* buttons pressed (panel_edges, before anything uses them): another button while the button is held is a combination;
 * a button of HL_BTN pressed alone is the one whose layer may open */
static void hl_press(uint32_t p)
{
    uint32_t b;
    if (hl_cand != HL_NONE && (HL_PAGERS >> hl_cand & 1u))
        p &= ~3u;                                   /* (OCT under a paging verb turns its keys' page: no combination, G1) */
    if (p & ~(hl_cand != HL_NONE ? 1u << HL_BTN[hl_cand] : 0u))
        hl_combo(HL_BAR);
    for (b = 0; b < HL_NB; b++)
        if ((p >> HL_BTN[b] & 1u) && (panel_held & 0x3FFFu) == 1u << HL_BTN[b]) {
            if (hl_b != HL_STEP)                    /* (a held step's bar stays: no layer opens over it) */
                hl_close();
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
    if (hl_cand != HL_NONE && (rel >> HL_BTN[hl_cand] & 1u)) {
        if (hl_b != HL_STEP)
            hl_close();
        hl_cand = HL_NONE;
    }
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
    if (hl_b == HL_STEP && (due || !hs_want()))   /* (a button's layer due: it shows instead, the step's bar after it) */
        hl_close();
    if (hl_b == HL_NONE && !due && hs_want()) {    /* (MODERN: a held step's bar) */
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
            sides &= ~(uint32_t)hl_shut;
            if (!sides)
                hl_close();
            else if (sides != hl_side || hl_by(sides) != lcd_ovl_by)   /* (another shape, or the bar's lines) */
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
    if ((b == HL_ENV || b == HL_SEL) && panel_btn_job(HL_BTN[b] - 2u))   /* (a patch button's index: its matrix id - 2) */
        return 0;
    (void)hl_rows(b, it, &sides, &hl_sig);
    if (!(sides & ~(uint32_t)hl_shut))
        return 0;
    hl_b = (uint8_t)b;
    hl_set(sides & ~(uint32_t)hl_shut);
    return b + 1u;
}

/* from panel_draw_now: the sides asked for (HOME's key side: pal_ui.c pal_follow) */
static __attribute__((noinline)) void hl_draw(void)   /* (not inlined: its rows off panel_draw's frame, #1452) */
{
    uint8_t it[HL_MAX];
    uint32_t n, sides, due = hl_due;
    hl_due = 0;
    if (hl_b == HL_NONE)
        return;
    n = hl_rows(hl_b, it, &sides, &hl_sig);
    if ((due & hl_side & HL_KEYS) && hl_b != HL_ENV)
        hl_keys(it, n);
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
