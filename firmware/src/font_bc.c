/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The LCD's brand type (font_bc.h, tools/gen_font.py: Barlow Condensed SemiBold at eight sizes, 4-bit coverage). A text is
 * drawn as one block of the font's line box, row by row like text_dots: the field is painted in the paper colour, each
 * glyph's coverage blended from paper to ink (16 steps, per channel). Mixed case.
 * The font area (#602): a FONT_AREA build (the device's, modular.c) reads every size but FONT_S from flash outside the
 * firmware, which the installer writes (font_area.c). Until font_area.c finds this firmware's font there (font_ok), each
 * of those sizes draws FONT_S's letters in its own line box (font_use): smaller and set high, but every screen stays
 * readable and works while the FM-1 says how to install the font. */
#ifndef FONT_AREA
#define FONT_AREA 0
#endif
#include "font_bc.h"

#if FONT_AREA
static uint8_t font_ok;                         /* the font area holds this firmware's font (font_area.c fa_scan) */
#endif

/* the font f's tables, or FONT_S's in f's line box (in fb) while the font area does not hold this firmware's font (FONT_S
 * is the firmware's own) */
static const font_t *font_use(const font_t *f, font_t *fb)
{
#if FONT_AREA
    if (!font_ok && f->bits != font_s_bits) {
        fb->h = f->h;
        fb->base = f->base;
        fb->map = font_s_map;
        fb->g = font_s_g;
        fb->bits = font_s_bits;
        return fb;
    }
#endif
    (void)fb;
    return f;
}

/* K1..K4 in a text (D-1493): the bytes 1..4 (KN1..KN4 in a C string, controls.h's from controls.ts's words) are the knobs
 * drawn as the quick start card draws them (help_ui.c help_knobs): a circle in the knob's colour with its number in the
 * 5x7 font, as high as the font's capitals and a pixel more each way. Every renderer of this type draws them (text_bcn,
 * pages_ui.c text_onto, seq_ui.c song_line); the screen as text names them K1..K4 again (screen_text.h scr_words). */
#define P_NIGHT 0x10E4u
#define P_CORAL 0xE3ABu
#define P_GOLD 0xEDABu
#define P_SEA 0x7E38u
#define P_SAND 0xCE36u
static const uint16_t KNOB_HUE[4] = {P_CORAL, P_GOLD, P_SEA, P_SAND};   /* K1..K4: the logo's colours (style.css --k1..--k4) */
#define KN1 "\001"
#define KN2 "\002"
#define KN3 "\003"
#define KN4 "\004"
#define KNOB_ADV(f) ((uint32_t)(f)->base + 1u)    /* a knob's advance: its circle (base px) and a pixel */
/* the edited dot in a text (#1931): the byte 5 (ED_DOT) is a round dot in the text's ink, centred on the capitals, with a
 * gap after it, before a patch's name while the patch has changes that are not saved. The same renderers draw it as the
 * knobs; the screen as text names it EDITED (screen_text.h scr_words) */
#define ED_DOT "\005"
#define ED_D(f) ((((uint32_t)(f)->base + 2u) / 2u) | 1u)   /* its diameter: 7 px in FONT_S and FONT_F */
#define ED_ADV(f) (ED_D(f) + 3u)
/* OCT- and OCT+ as keycaps in a text (D-1494, D-1495): the bytes 6 and 7 (OCT_DN, OCT_UP) are keycaps as the controls
 * sheet draws them, filled in the text's ink, their label (OCT- / OCT+ in FONT_S, 4 px each side) cut out in the paper
 * under them; CAP_H rows high, its last row the one under the baseline (in the footer: a row of the bar above and below,
 * its capitals' middle the text's). The same
 * renderers draw them as the knobs; the screen as text names them OCT- and OCT+ (screen_text.h scr_words) */
#define OCT_DN "\006"
#define OCT_UP "\007"
#define CAP_H 13u
static uint32_t cap_w(uint32_t k);
#define CAP_ADV(k) (cap_w(k) + 1u)                    /* a keycap's advance: it and a pixel */
/* a track's record arm in a text, MODERN (D-1979, Ableton Live's Arm button): the byte 14 (ARM_ON) a disc filled in the
 * record red, the byte 15 (ARM_OFF, armable and not armed) its ring in the muted ink; as high as the capitals, centred
 * on them, a gap after. On the coral of a selection or on red both take the text's ink. The same renderers draw them
 * as the knobs; the screen as text names them ARMED and UNARMED (screen_text.h scr_words) */
#define ARM_ON "\016"
#define ARM_OFF "\017"
#define P_RED 0xE249u                                 /* (ui.c C_RED) */
#define P_MUTED 0x9CF2u                               /* (ui.c C_DIM) */
#define ARM_D(f) (((uint32_t)(f)->base - 2u) | 1u)    /* its diameter: the capitals' height, odd */
#define ARM_ADV(f) (ARM_D(f) + 3u)

/* row r of the arm mark (on: filled) onto row[] (w px wide) from px; fg the text's ink */
static void arm_row(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, int on, uint32_t px, uint16_t fg)
{
    int32_t d = (int32_t)ARM_D(f), i = (int32_t)r - 1 - ((int32_t)f->base - d) / 2, dy = 2 * i + 1 - d, j, in = d - 3;
    uint32_t m = px + (uint32_t)d / 2u;
    uint16_t c;
    if (i < 0 || i >= d)
        return;
    c = m < w && (row[m] == P_CORAL || row[m] == P_RED) ? fg : on ? P_RED : P_MUTED;
    for (j = 0; j < d; j++) {
        int32_t dx = 2 * j + 1 - d, q = dx * dx + dy * dy;
        if (q <= d * d && (on || q > in * in) && px + (uint32_t)j < w)
            row[px + (uint32_t)j] = c;
    }
}

/* row r of the edited dot onto row[] (w px wide) from px, in c: rows 1 .. base of the line box hold the capitals */
static void ed_row(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, uint32_t px, uint16_t c)
{
    int32_t d = (int32_t)ED_D(f), i = (int32_t)r - 1 - ((int32_t)f->base - d) / 2, dy = 2 * i + 1 - d, j;
    if (i < 0 || i >= d)
        return;
    for (j = 0; j < d; j++) {
        int32_t dx = 2 * j + 1 - d;
        if (dx * dx + dy * dy <= d * d && px + (uint32_t)j < w)
            row[px + (uint32_t)j] = c;
    }
}

/* row r of knob k (0..3) onto row[] (w px wide) from px: rows 1 .. base of the line box. On paper of the knob's own colour
 * (a coral selection under K1) it is drawn the other way round: night with its number in its colour */
static void knob_row(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, uint32_t k, uint32_t px)
{
    int32_t d = f->base, i = (int32_t)r - 1, dy = 2 * i + 1 - d, top = (d - 7) / 2, j;
    uint16_t hue = KNOB_HUE[k], ink = P_NIGHT;
    if (i < 0 || i >= d)
        return;
    if (px + (uint32_t)d / 2u < w && row[px + (uint32_t)d / 2u] == hue) {
        ink = hue;
        hue = P_NIGHT;
    }
    for (j = 0; j < d; j++) {
        int32_t dx = 2 * j + 1 - d;
        if (dx * dx + dy * dy <= d * d && px + (uint32_t)j < w)
            row[px + (uint32_t)j] = hue;
    }
    if (i >= top && i < top + 7)
        for (j = 0; j < 5; j++)
            if (FONT5X7['1' + k - 0x20u][j] >> (i - top) & 1u && px + (uint32_t)((d - 5) / 2 + j) < w)
                row[px + (uint32_t)((d - 5) / 2 + j)] = ink;
}

/* the width of s in plain letters only, no glyph bytes (a keycap's label: so cap_w never calls text_w, which calls it) */
static uint32_t letters_w(const font_t *f, const char *s)
{
    font_t fb;
    uint32_t w = 0;
    f = font_use(f, &fb);
    for (; *s; s++)
        w += f->g[f->map[(uint8_t)*s - 0x20u]].adv;
    return w;
}

/* the width of the first n characters of s (n < 0: all of it) */
static uint32_t text_w(const font_t *f, const char *s, int32_t n);
/* text_w(f, s, -1), the whole text's width, a shorter call at its ~50 places */
static __attribute__((noinline)) uint32_t text_w1(const font_t *f, const char *s) { return text_w(f, s, -1); }
#define text_w(f, s, n) (__builtin_constant_p(n) && (n) == -1 ? text_w1((f), (s)) : (text_w)((f), (s), (n)))
static uint32_t (text_w)(const font_t *f, const char *s, int32_t n)
{
    font_t fb;
    uint32_t w = 0;
    int32_t i;
    f = font_use(f, &fb);
    for (i = 0; s[i] && (n < 0 || i < n); i++) {
        uint32_t c = (uint8_t)s[i];
        uint8_t g = c >= 0x20u && c < 0x7Fu ? f->map[c - 0x20u] : 255u;
        if (g != 255u)
            w += f->g[g].adv;
        else if (c - 1u < 4u)
            w += KNOB_ADV(f);
        else if (c == 5u)
            w += ED_ADV(f);
        else if (c - 14u < 2u)
            w += ARM_ADV(f);
        else if (c - 6u < 2u)
            w += CAP_ADV(c - 6u);
    }
    return w;
}

/* glyph g's row r of the line box: the nibble of its first pixel in its font's bits (two pixels a byte, high nibble
 * first, the rows with no padding: D-195), or -1 for an empty row. font_bc.h keeps only a glyph's ink rows, from g->y
 * until the next glyph's begin */
static int32_t glyph_row(const fglyph_t *g, uint32_t r)
{
    uint32_t o = 2u * g->off + (r - g->y) * g->w;
    return r >= g->y && o + g->w <= 2u * g[1].off ? (int32_t)o : -1;
}

/* the coverage (0..15) of nibble q of bits */
static inline uint32_t glyph_a(const uint8_t *bits, uint32_t q)
{
    return q & 1u ? bits[q >> 1] & 15u : bits[q >> 1] >> 4;
}

/* Decode one row of coverage, returning zero outside the ink rows. FONT_S (including fallback) and the host's
 * fonts use the original nibbles. The external sizes have a row count, then independent byte-aligned groups.
 * Each group except the last starts with the distance to the next, bounding the work for a random row. */
static __attribute__((noinline)) int coverage_row(const font_t *f, const fglyph_t *g, uint32_t r, uint8_t *out)
{
#if FONT_AREA
    if (f->bits != font_s_bits) {
        const uint8_t *p = f->bits + g->off;
        uint32_t h = *p++, bit = 0;
        r -= g->y;
        if (r >= h)
            return 0;
        while (r >= FA_GROUP_ROWS) {
            p += *p;
            h -= FA_GROUP_ROWS;
            r -= FA_GROUP_ROWS;
        }
        if (h > FA_GROUP_ROWS)
            p++;
        for (uint32_t i = 0; i <= r; i++) {
            uint32_t same = p[bit >> 3] & (128u >> (bit & 7u)), left = 0;
            bit++;
            if (same)                         /* repeat the previous row; never the first in a group */
                continue;
            for (uint32_t j = 0; j < g->w; j++) {
                /* Six bits MSB first; gen_font.py appends one lookahead byte to the table. */
                const uint8_t *b = p + (bit >> 3);
                uint32_t prefix = (((uint32_t)b[0] << 8 | b[1]) >> (10u - (bit & 7u))) & 63u;
                uint32_t code = coverage_codes[prefix + (!left ? 0u : left == 15u ? 128u : 64u)];
                bit += code >> 4;
                out[j] = left = code & 15u;
            }
        }
        return 1;
    }
#endif
    int32_t n = glyph_row(g, r);
    if (n < 0)
        return 0;
    for (uint32_t j = 0; j < g->w; j++)
        out[j] = glyph_a(f->bits, (uint32_t)n + j);
    return 1;
}

/* the ink -> paper ramp of one text (16 coverage steps) */
static void text_ramp(uint16_t *lut, uint16_t fg, uint16_t bg)
{
    int32_t r0 = bg >> 11, g0 = (bg >> 5) & 63, b0 = bg & 31, r1 = fg >> 11, g1 = (fg >> 5) & 63, b1 = fg & 31, a;
    for (a = 0; a < 16; a++)
        lut[a] = (uint16_t)(((r0 + ((r1 - r0) * a + 7) / 15) << 11) | ((g0 + ((g1 - g0) * a + 7) / 15) << 5) | (b0 + ((b1 - b0) * a + 7) / 15));
}

static const char *const CAP_LABEL[2] = {"OCT-", "OCT+"};
static uint32_t cap_w(uint32_t k) { return letters_w(&FONT_S, CAP_LABEL[k]) + 8u; }

/* row r of keycap k (0 OCT-, 1 OCT+) onto row[] (w px wide) from px, in c (f: the text's font, on whose baseline it
 * stands) */
static void cap_row(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, uint32_t k, uint32_t px, uint16_t c)
{
    font_t fb;
    const font_t *s;
    const char *lab = CAP_LABEL[k];
    uint32_t cw = cap_w(k), x, q;
    int32_t i = (int32_t)r - ((int32_t)f->base + 1 - (int32_t)CAP_H), j;   /* (its last row the one under the baseline) */
    uint16_t bg, lut[16];
    if (i < 0 || i >= (int32_t)CAP_H || px + cw > w)
        return;
    bg = row[px + cw / 2u];
    for (j = 0; j < (int32_t)cw; j++)               /* the cap, its corners cut */
        if (!((i == 0 || i == (int32_t)CAP_H - 1) && (j == 0 || j == (int32_t)cw - 1)))
            row[px + (uint32_t)j] = c;
    s = font_use(&FONT_S, &fb);                       /* the label: FONT_S's row i - 1 (its capitals rows 2 .. 11 of the cap) */
    if (i < 1 || (uint32_t)i - 1u >= s->h)
        return;
    text_ramp(lut, bg, c);
    for (x = px + 4u, q = 0; lab[q]; q++) {
        const fglyph_t *g = &s->g[s->map[lab[q] - 0x20u]];
        int32_t n = glyph_row(g, (uint32_t)i - 1u);
        for (j = 0; n >= 0 && j < (int32_t)g->w; j++) {
            uint32_t a = glyph_a(s->bits, (uint32_t)(n + j)), at = x + (uint32_t)(j + g->x);
            if (a && at < w)
                row[at] = lut[a];
        }
        x += g->adv;
    }
}

#define TA_LEFT 0u
#define TA_RIGHT 1u
#define TA_CENTER 2u

/* the first n characters of s (n < 0: all) at (x, y) inside a field `field` px wide (0: as wide as the text), aligned
 * TA_LEFT / TA_RIGHT / TA_CENTER and cut at the field's edge; the field is painted bg first. Returns the text's width. */
static uint32_t text_bcn(const font_t *f, uint32_t x, uint32_t y, const char *s, int32_t n, uint16_t fg, uint16_t bg, uint32_t field, uint32_t align)
{
    font_t fb;
    uint16_t *row;                              /* (lcd.c's lcd_line, afresh for every row: it flips with each out, #377) */
    uint16_t lut[16];
    uint32_t tw, w, x0, r, i;
    int32_t k;
    f = font_use(f, &fb);
    tw = text_w(f, s, n);
    w = field ? field : tw;
    if (x >= 240u || !w)
        return tw;
    if (x + w > 240u)
        w = 240u - x;
    x0 = align == TA_RIGHT ? (tw < w ? w - tw : 0u) : align == TA_CENTER ? (tw < w ? (w - tw) / 2u : 0u) : 0u;
    text_ramp(lut, fg, bg);
    scr_pend(x0, tw, f->h, s, n);
    for (r = 0; r < f->h; r++) {
        uint32_t px = x0;
        row = lcd_line;
        for (i = 0; i < w; i++)
            row[i] = bg;
        for (k = 0; s[k] && (n < 0 || k < n); k++) {
            uint32_t c = (uint8_t)s[k], j;
            const fglyph_t *g;
            uint8_t cov[FONT_MAX_WIDTH];
            uint8_t gi = c >= 0x20u && c < 0x7Fu ? f->map[c - 0x20u] : 255u;
            if (c - 1u < 4u) {                   /* a knob */
                knob_row(row, w, f, r, c - 1u, px);
                if ((px += KNOB_ADV(f)) >= w)
                    break;
                continue;
            }
            if (c == 5u) {                       /* the edited dot */
                ed_row(row, w, f, r, px, fg);
                if ((px += ED_ADV(f)) >= w)
                    break;
                continue;
            }
            if (c - 14u < 2u) {                  /* the arm mark */
                arm_row(row, w, f, r, c == 14u, px, fg);
                if ((px += ARM_ADV(f)) >= w)
                    break;
                continue;
            }
            if (c - 6u < 2u) {                   /* an OCT keycap */
                cap_row(row, w, f, r, c - 6u, px, fg);
                if ((px += CAP_ADV(c - 6u)) >= w)
                    break;
                continue;
            }
            if (gi == 255u)
                continue;
            g = &f->g[gi];
            if (coverage_row(f, g, r, cov))
                for (j = 0; j < g->w; j++) {
                    uint32_t a = cov[j], at = px + (uint32_t)((int32_t)j + g->x);
                    if (a && at < w)
                        row[at] = lut[a];
                }
            px += g->adv;
            if (px >= w)
                break;
        }
        lcd_line_out(x, y + r, w);
    }
    return tw;
}

static uint32_t text_bc(const font_t *f, uint32_t x, uint32_t y, const char *s, uint16_t fg, uint16_t bg, uint32_t field, uint32_t align)
{
    return text_bcn(f, x, y, s, -1, fg, bg, field, align);
}
