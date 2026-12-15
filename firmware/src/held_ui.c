/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The held layers (D-1900, D-1901, D-1902): a button that is the held part of a combination (controls.h HL_BTN: SEQ, PLAY,
 * HOME, ENV, REC, SEL, FX, LFO), held alone a moment with no other control used since its press, shows what it does with
 * another control where the FM-1 is: each row of the controls table held with it that works in the state, its condition
 * holding (controls.h HL_*). The rows whose other control is a key label the keys on the key side, along the right edge
 * in the palette's design (pal_ui.c, D-942): the legend band, the white key ends and the black keys, each key named by what
 * it acts on (a track, a drum row, a step, a pitch), sky when on (armed, soloed), grey when muted, grey and blank with
 * nothing behind it, plain and blank when it keeps its own job. HOME's key side is the palette itself. The other rows are
 * the bottom bar's entries, flowed as the hint lines are after a tag (SEQ +). With both, the page between the top bar
 * and the footer is drawn at 3/5 into the top-left corner (lcd_ovl.h OVL_SHRINK) and the bar is under it; with the key
 * side alone the page stands beside it (OVL_SIDE); with the bar alone the bar runs the full width, as tall as its lines,
 * over the page's foot (OVL_BAR). The top bar stays whole. After the first combination only the side used stays (a key
 * closes the bar, a knob or another button the key side) and the page is whole again; a closed side stays closed until
 * the button's next press. It closes at the button's release, which still does the button's own job when no combination
 * was used (panel.c); HOME's opens at PAL_VIEW_MS and its release only closes it (D-942). Never over a card, in sandbox
 * mode, while MIDI clock sets the tempo (PLAY), or while the patch wires ENV's or SEL's jack (a Gate there). It only
 * draws. Needs help_ui.c, seq_ui.c and pal_ui.c before it; panel.c calls hl_press, hl_release, hl_combo, hl_poll and
 * hl_draw. */

#define HL_VIEW_MS 600u                             /* held alone this long (HOME: PAL_VIEW_MS) */
#define HL_NONE 0xFFu
#define HL_KEYS 1u                                  /* the key side */
#define HL_BAR 2u                                   /* the bottom bar */
#define HB_PITCH 12u                                /* the bar's lines (controls-h.ts HL_LINES of them beside the key side) */
#define HB_SY OVL_SHY1                             /* .. its top under the page at 3/5: y 149 */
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
static uint32_t hl_by;                              /* .. its bar's top as hl_set placed it */

static const char *hl_key(uint32_t i) { return HL_TXT + HL_AT[i]; }
static const char *hl_word(uint32_t i) { return hl_key(i) + str_len(hl_key(i)) + 1u; }

/* ---- MODERN's bars with values (#552, owner 2026-12-14: the page stays, the bar names each control's job and its value
 * now): PLAY's and REC's layers end with what K1..K4 set there (TIME > TEMPO's and, with no take running, TIME >
 * RECORD's rows, panel.c layer_knobs); a held step (in step record the cursor's) and a drum row's black key held have a
 * bar of their own, HL_STEP, over the grid's track and hint lines: the step's K1..K4, PRESET, OCT, SAVE and ALGO with
 * the note's values, a lock stop's four rows at the step's values (seq_ui.c seq_lock_page), the row's feel offset
 * (D-844). Each entry is its control and its word, as the rows' (hl_bar), made when asked for (hv_make): none is kept */
#define HL_STEP HL_NB                               /* the held step's bar (a layer of no button) */
#define HV_KC 12u                                   /* an entry's control, its word, HL_STEP's tag: their texts' room */
#define HV_WD 40u
#define HV_TAG 24u
static uint32_t hv_n, hv_want, hv_sig;              /* hv_make: the entries so far, the one asked for, their signature */
static char *hv_kc, *hv_wd, *hv_tg;                 /* .. where the one asked for and HL_STEP's tag go (0: not asked) */
/* an entry: the control (k < 4: knob k + 1's glyph, else the text c), then the words a and b (b 0: the number n); into
 * hv_kc and hv_wd when it is the one asked for, into the signature in any case */
static __attribute__((noinline)) void hv_put(uint32_t k, const char *c, const char *a, const char *b, int32_t n)
{
    char kb[HV_KC], wb[HV_WD], *kp = hv_n == hv_want ? hv_kc : kb, *wp = hv_n == hv_want ? hv_wd : wb, *p;
    if (k < 4u) {
        kp[0] = (char)(k + 1u);
        kp[1] = 0;
    } else
        put(kp, c)[0] = 0;
    p = put(wp, a);
    if (b)
        put(p, b)[0] = 0;
    else
        fmt_int(p, n);
    for (p = kp; *p; p++)
        hv_sig = hv_sig * 33u + (uint8_t)*p;
    for (p = wp; *p; p++)
        hv_sig = hv_sig * 33u + (uint8_t)*p;
    hv_n++;
}
/* the held step's bar: wanted now (MODERN, the SEQ page: step record, or a step or a drum row's key held a moment or
 * used) */
static int hs_want(void)
{
    int t = fm1_ms - seq_hold_ms >= HL_VIEW_MS;
    if (!ctl_modern || page != PAGE_SEQ || help_on || sb_on || seq_br_at || seq_module() < 0)
        return 0;
    return sr_on || (seq_held >= 0 ? !seq_held_tap || t : seq_row_key >= 0 && seq_map() >= 0 && t);
}
/* the entries of button b's bar with values (HL_STEP: its tag too); a signature of them */
static __attribute__((noinline)) uint32_t hv_make(uint32_t b, uint32_t want, char *kc, char *wd, char *tg)
{
    static const char *const PL[2][4] = {{"tempo ", "", "click ", ""}, {"quantize ", "preview ", "count-in ", ""}};
    char v[32], num[16], hv_tag[HV_TAG], *q;
    uint32_t k, w, x;
    int mod = seq_module(), st = vp_k(), map = seq_map();
    const ppage_t *pg;
    hv_n = 0;
    hv_sig = b;
    hv_want = want;
    hv_kc = kc;
    hv_wd = wd;
    hv_tag[0] = 0;
    if (ctl_modern && (b == HL_PLAY || (b == HL_REC && !hc_live_rec())))   /* (a take on its device: REC + K1..K4 erase) */
        for (k = 0; k < 4u; k++)
            if (MENU_ROWS_M[b == HL_REC][k] != MR_COUNT) {
                menu_value(MENU_ROWS_M[b == HL_REC][k], v);
                for (q = v; *q && (k < 3u || *q != ' '); q++)   /* (TEMPO IS: GLOBAL or PATCH alone) */
                    ;
                *q = 0;
                hv_put(k, 0, PL[b == HL_REC][k], v, 0);
            }
    if (b != HL_STEP || mod < 0)
        ;
    else if (!sr_on && seq_held < 0) {             /* a drum row's black key held: its feel offset (D-844) */
        int32_t o = 0;
        v[0] = 0;
        if (seq_row_list < seq_rl_n) {
            drum_row_name(seq_rl_map, seq_rl_row, seq_row_list, v);
            if (seq_rl_row[seq_row_list] < ENG_DRUM_ROWS)
                o = clampi((eng_get_param(seq_rl_map[seq_row_list], DRUMMAP_P_OFF1 + seq_rl_row[seq_row_list]) + 32768) >> 16, -MICRO_MAX, MICRO_MAX);
        }
        put(put(hv_tag, "ROW "), v)[0] = 0;
        q = put(v, o > 0 ? "feel +" : "feel ");
        fmt_int(q, o);
        put(put(q + str_len(q), o ? "/24" : ""), o < 0 ? " early" : o ? " late" : " on time")[0] = 0;
        hv_put(9, "OCT-/+", v, "", 0);
    } else if ((pg = seq_lock_page()) != 0) {      /* a lock stop: its rows at the held step's values */
        uint32_t m, j;
        int32_t lv;
        char u[8];
        caps(num, pg->name, pg->nlen, 12u);
        put(put(hv_tag, "LOCK "), num)[0] = 0;
        for (k = 0; k < pg->nrows && k < 4u; k++) {
            m = pg->mod[k];
            j = pg->par[k];
            if (m >= (uint32_t)eng_nmodules())
                continue;
            if (!eng_lock_get((uint32_t)mod, seq_lock_pat(mod), (uint32_t)st, m, j, &lv))
                lv = eng_get_param(m, j);
            caps(v, pg->lab[k], pg->llen[k], 12u);
            value_parts(&DEFS[eng_type(m)], j, lv, num, u);
            put(put(put(v + str_len(v), " "), num), u[0] ? " " : "")[0] = 0;
            hv_put(k, 0, v, u, 0);
        }
        hv_put(9, "ALGO", "next page or back", "", 0);
    } else if (st >= 0) {                          /* the held step: its knobs, PRESET, OCT, SAVE, ALGO */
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
        hv_put(0, 0, "step ", 0, st + 1);
        hv_put(1, 0, "vel ", no, (int32_t)((w >> 19) & 127u));
        hv_put(2, 0, "len ", no, (int32_t)((w >> 6) & 63u) + 1);
        if (w >> 26 == ENG_NOTE_COND)
            seq_cond_name(v, eng_steps_cond((uint32_t)mod, (uint32_t)st, (w >> 12) & 127u))[0] = 0;
        else {
            fmt_int(v, 100 - 5 * (int32_t)(w >> 26 & 31u));
            put(v + str_len(v), " %")[0] = 0;
        }
        hv_put(3, 0, no ? no : v, "", 0);
        k = x ? ENG_TIME_RATCHET(x) : 1u;
        hv_put(9, "PRESET", "ratchet ", k == ENG_HITS_FLAM ? "flam" : 0, (int32_t)k);
        hv_put(9, sr_on && map < 0 ? "HOME+\001" : "OCT-/+", x && ENG_TIME_MICRO(x) > 0 ? "micro +" : "micro ", 0, x ? ENG_TIME_MICRO(x) : 0);
        hv_put(9, sr_on ? "SEQ+SAVE" : "SAVE", "copy", "", 0);
        hv_put(9, "ALGO", "locks", "", 0);
    }
    for (q = hv_tag; *q; q++)
        hv_sig = hv_sig * 33u + (uint8_t)*q;
    if (tg)
        put(tg, hv_tag)[0] = 0;
    return hv_n;
}

/* button b's rows that work where the FM-1 is into it (HL_MAX bytes); how many. *sides: the sides they fill, *sig: which
 * (HL_STEP: none, its bar's values: hv_make) */
static uint32_t hl_rows(uint32_t b, uint8_t *it, uint32_t *sides, uint32_t *sig)
{
    uint32_t s = help_state(), k = cfg.layout * HL_TABS + b * HS_COUNT + s, n = 0, c, i, m;
    const uint8_t *l = HL_LIST + HL_BASE[cfg.layout];
    *sides = hv_make(b, ~0u, 0, 0, 0) ? HL_BAR : 0u;
    m = s + hv_sig * 977u;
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

/* the bar's entries (the rows of it[0..n) not on the key side) after the tag (SEQ +), flowed into w px from the screen's
 * left edge as the hint lines are, the control in ink and its word in grey, HB_PITCH apart: drawn from row y0 to the
 * screen's foot, a scanline at a time (one band: its lines overlap their neighbours' boxes, screen_text.h), when draw;
 * how many lines */
#define HV_EB 176u                                  /* the bar's values as hl_bar draws them: control, 0, word, 0, ... */
static uint32_t hl_bar(const uint8_t *it, uint32_t n, uint32_t y0, uint32_t w, int draw)
{
    char tag[HV_TAG + 4u], eb[HV_EB], kc[HV_KC], wd[HV_WD], *q = eb;
    uint32_t i, x, y, line = 0, base, sp = text_w(&FONT_S, " ", -1), tw, kw, ew, nv = hv_make(hl_b, ~0u, 0, 0, tag), j;
    uint16_t *row;
    const char *ks, *ws, *e;
    for (j = 0; j < nv; j++) {                      /* (each value made once, kept here while the bar draws) */
        (void)hv_make(hl_b, j, kc, wd, 0);
        if (q + str_len(kc) + str_len(wd) + 2u > eb + HV_EB)
            break;
        q = put(q, kc);
        *q++ = 0;
        q = put(q, wd);
        *q++ = 0;
    }
    nv = j;
    if (hl_b != HL_STEP) {
        for (i = 0; i < 4u && HL_NAMES[4u * hl_b + i]; i++)
            tag[i] = HL_NAMES[4u * hl_b + i];
        tag[i] = 0;
    }
    put(tag + str_len(tag), " +")[0] = 0;
    tw = text_w(&FONT_S, tag, -1) + 6u;
    for (y = y0; y < (draw ? 240u : y0 + 1u); y++) {
        row = lcd_line;
        line = 0;
        if (draw) {
            for (x = 0; x < w; x++)
                row[x] = y < y0 + 2u || (x - 2u < tw && y - y0 - 3u < FONT_S.h) ? (lay_lock_bit ? P_GOLD : P_SKY) : P_PANEL;   /* (locked
                                                     * open, MODERN: gold) */
            text_at(row, w, &FONT_S, y, y0 + 3u + FONT_S.base, tag, 5u, P_NIGHT);
        }
        x = 2u + tw + 6u;
        for (i = 0, e = eb; i < n + nv; i++) {
            if (i < n && (HL_COND[it[i]] & HL_KEYROW))
                continue;
            if (i < n) {
                ks = hl_key(it[i]);
                ws = hl_word(it[i]);
            } else {                                /* (the values after the rows) */
                ks = e;
                ws = ks + str_len(ks) + 1u;
                e = ws + str_len(ws) + 1u;
            }
            kw = text_w(&FONT_S, ks, -1);
            ew = kw + sp + text_w(&FONT_S, ws, -1);
            if (x + ew > w - 2u) {
                x = 4u;
                line++;
            }
            if (draw) {
                base = y0 + 3u + line * HB_PITCH + FONT_S.base;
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
    return line + 1u;
}

/* white key i (0..9: F3 .. A4) or black key i (0..7: F#3 .. A#4) on the key side: its name into s (24 bytes) and its mark.
 * row: the word of the row for that colour (0: none, the key keeps its job); key: SEL's rows for any key (its pitch) */
static uint32_t hl_label(const char *row, int key, int white, uint32_t i, char *s)
{
    static const uint8_t W[10] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16}, B[8] = {1, 3, 5, 8, 10, 13, 15, 17};
    int nt = eng_steps_count(), mod = seq_rows_mod(), r;
    s[0] = 0;
    if (key) {                                      /* SEL + a key: that key's pitch, the keys' octave with it (seq_pen) */
        seq_note_name(s, (uint32_t)clampi(53 + (white ? W[i] : B[i]) + 12 * octave, 0, 127))[0] = 0;
        return KM_PLAIN;
    }
    if (!row)
        return KM_SAME;
    if (hl_b == HL_SEQ && mod >= 0) {               /* SEQ on a drum-grid track: its rows, the keys' bank (D-1552) */
        r = white ? (int)(drum_bank_in(seq_rl_n) * ENG_DRUM_ROWS + i) : drum_key_row(seq_rl_n, (int)i);
        if (r < 0 || r >= (int)seq_rl_n)
            return KM_NONE;
        drum_row_name(seq_rl_map, seq_rl_row, (uint32_t)r, s);
        s[ENG_DRUM_NAME] = 0;
        if (white)
            return seq_solo == (int8_t)seq_trk && seq_solo_row == (int8_t)r ? KM_ON : KM_PLAIN;
        return eng_steps_row_muted((uint32_t)mod, seq_list_note((uint32_t)r)) ? KM_OFF : KM_PLAIN;
    }
    if (hl_b == HL_SEQ || !white) {                 /* SEQ: the tracks; REC's black keys: the tracks to arm */
        if ((int)i >= nt)
            return KM_NONE;
        seq_name(i, s);
        mod = eng_steps_module(i);
        if (hl_b == HL_REC) {
            if (!seq_mod_armed(mod))
                return KM_PLAIN;
            put(s + str_len(s), "*")[0] = 0;
            return KM_ON;
        }
        if (white)
            return seq_solo == (int8_t)i && seq_solo_row < 0 ? KM_ON : KM_PLAIN;
        return eng_steps_muted((uint32_t)mod) ? KM_OFF : KM_PLAIN;
    }
    fmt_int(put(s, "step "), (int32_t)(seq_pg * 16u + i + 1u));   /* REC, FX, LFO + a white key: the page's step */
    return KM_PLAIN;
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

/* the layer shows these sides (0: none): the overlay's shape, the bars' width, the palette for HOME's key side, all drawn
 * again (the page whole at the next panel_draw, below the top bar) */
static void hl_set(uint32_t sides)
{
    uint8_t it[HL_MAX];
    uint32_t n, all, sig;
    scr_erase(0, OVL_SY0, 240u, 240u - OVL_SY0);   /* (the screen as text: the page and the layer as they were go; the whole
                                                     * redraw reports them as they are) */
    hl_side = (uint8_t)sides;
    pal_view = (uint8_t)(hl_b == HL_HOME && (sides & HL_KEYS));
    pal_due = pal_view;
    lcd_ovl = sides == (HL_KEYS | HL_BAR) ? OVL_SHRINK : sides == HL_KEYS ? OVL_SIDE : sides ? OVL_BAR : help_on ? OVL_CARD : OVL_NONE;
    if (sides == HL_BAR) {                          /* (as tall as its lines, across the screen) */
        n = hl_rows(hl_b, it, &all, &sig);
        lcd_ovl_by = (uint8_t)(240u - 5u - HB_PITCH * hl_bar(it, n, 0, 240u, 0));
    }
    hl_by = lcd_ovl_by;
    bar_w = sides == HL_KEYS ? BAR_W_SIDE : BAR_W_FULL;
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
    hl_t0 = fm1_ms - HL_VIEW_MS - PAL_VIEW_MS;
}

/* the first combination's rule (D-1901), from panel.c: another control used while the button is held, keep the side it
 * belongs to (HL_KEYS: a key, HL_BAR: a knob or another button). Before the layer shows it never opens this hold, but
 * HOME + a key (a palette key held to save) still opens the palette alone, as D-942 does */
static void hl_combo(uint32_t keep)
{
    if (hl_cand == HL_NONE || !(panel_held >> HL_BTN[hl_cand] & 1u))
        return;
    if (hl_b == HL_NONE || hl_b == HL_STEP) {       /* (its layer not open: it opens no more this hold) */
        if (hl_cand == HL_HOME && keep == HL_KEYS)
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
    uint32_t sides, sig, b = hl_cand, n;
    int due;
    panel_held |= lay_lock_bit;                     /* (a layer locked open: its button counts as held, MODERN) */
    due = b != HL_NONE && !hl_used && (panel_held & 0x3FFFu) == 1u << HL_BTN[b] && fm1_ms - hl_t0 >= (b == HL_HOME ? PAL_VIEW_MS : HL_VIEW_MS);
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
        n = hl_rows(hl_b, it, &sides, &sig);
        if (sig != hl_sig) {                        /* (the state, a condition or a value changed: its rows again) */
            hl_sig = sig;
            sides &= ~(uint32_t)hl_shut;
            if (!sides)
                hl_close();
            else if (sides != hl_side || (sides == HL_BAR && 240u - 5u - HB_PITCH * hl_bar(it, n, 0, 240u, 0) != hl_by))
                hl_set(sides);                      /* (another shape, or the bar another height) */
            else
                hl_due = hl_side;
        }
        return 0;
    }
    if (b == HL_NONE || hl_used || (panel_held & 0x3FFFu) != 1u << HL_BTN[b] || lcd_ovl || help_on || sb_on
        || fm1_ms - hl_t0 < (b == HL_HOME ? PAL_VIEW_MS : HL_VIEW_MS))
        return 0;
    hl_used = 1;
    if (((b == HL_ENV || b == HL_SEL) && panel_btn_job(HL_BTN[b] - 2u))   /* (a patch button's index: its matrix id - 2) */
        || (b == HL_PLAY && eng_clock_is_external()))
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
    if ((due & hl_side & HL_KEYS) && hl_b != HL_HOME)
        hl_keys(it, n);
    if (due & hl_side & HL_BAR) {
        lcd_ovl_self = 1;
        if (hl_side & HL_KEYS) {                    /* (under the shrunk page, and the footer's corner under the keys) */
            lcd_fill(OVL_SX, OVL_SY1, KS_W, 240u - OVL_SY1, P_PANEL);
            (void)hl_bar(it, n, HB_SY, OVL_SX, 1);
        } else
            (void)hl_bar(it, n, lcd_ovl_by, 240u, 1);
        lcd_ovl_self = 0;
    }
}
