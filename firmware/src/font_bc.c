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

/* the font f's tables, or FONT_S's in f's line box (in fb) while the font area does not hold this firmware's font */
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

/* OCT- and OCT+ as small keycaps in a text (a mock for the footer's help hint, D-1494): the bytes 6 and 7 (OCT_DN,
 * OCT_UP) are keycaps filled in the text's ink, a pixel taller than the capitals each way, corners cut, their label cut
 * out in the paper under them. OCTCAP 1: the label a minus or a plus (7 px, 1 px strokes); OCTCAP 2: OCT- / OCT+ in a
 * 3 x 5 pixel font. The screen as text names them OCT- and OCT+ (screen_text.h scr_words) */
#ifndef OCTCAP
#define OCTCAP 1
#endif
#define OCT_DN "\006"
#define OCT_UP "\007"
#define CAP_W (OCTCAP == 3 ? 32u : OCTCAP == 2 ? 19u : 11u)   /* a keycap's width: OCT+ in FONT_S and 4 px each side (3),
                                                         * OCT- in 3 x 5 letters (2) or the sign (1), 2 px each side */
#define CAP_ADV(f) ((void)(f), CAP_W + 1u)
static const uint8_t MICRO3X5[5][5] = {               /* O C T - +: rows top down, bit 2 the left column */
    {7, 5, 5, 5, 7}, {7, 4, 4, 4, 7}, {7, 2, 2, 2, 2}, {0, 0, 7, 0, 0}, {0, 2, 7, 2, 0}};
static void cap_row(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, uint32_t k, uint32_t px, uint16_t c);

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

/* the width of the first n characters of s (n < 0: all of it) */
static uint32_t text_w(const font_t *f, const char *s, int32_t n)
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
        else if (c - 6u < 2u)
            w += CAP_ADV(f);
    }
    return w;
}

/* the coverage of glyph g's row r of the line box (two pixels a byte, high nibble first), or 0 for an empty row: font_bc.h
 * keeps only a glyph's ink rows, from g->y until the next glyph's begin */
static const uint8_t *glyph_row(const font_t *f, const fglyph_t *g, uint32_t r)
{
    uint32_t o = g->off + (r - g->y) * ((g->w + 1u) / 2u);
    return r >= g->y && o < g[1].off ? f->bits + o : 0;
}

/* the ink -> paper ramp of one text (16 coverage steps) */
static void text_ramp(uint16_t *lut, uint16_t fg, uint16_t bg)
{
    int32_t r0 = bg >> 11, g0 = (bg >> 5) & 63, b0 = bg & 31, r1 = fg >> 11, g1 = (fg >> 5) & 63, b1 = fg & 31, a;
    for (a = 0; a < 16; a++)
        lut[a] = (uint16_t)(((r0 + ((r1 - r0) * a + 7) / 15) << 11) | ((g0 + ((g1 - g0) * a + 7) / 15) << 5) | (b0 + ((b1 - b0) * a + 7) / 15));
}

/* row r of keycap k (0 OCT-, 1 OCT+) onto row[] (w px wide) from px, in c: rows 1 .. base of the line box (OCTCAP 3:
 * rows 1 .. base + 1, its label OCT- / OCT+ in FONT_S as the controls sheet's keycaps, antialiased out of the ink) */
static void cap_row(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, uint32_t k, uint32_t px, uint16_t c)
{
    int32_t h = (int32_t)f->base + (OCTCAP == 3 ? 1 : 0), i = (int32_t)r - 1, j;
    uint16_t bg, lut[16];
    if (i < 0 || i >= h || px + CAP_W > w)
        return;
    bg = row[px + CAP_W / 2u];
    for (j = 0; j < (int32_t)CAP_W; j++) {
        int corner = (i == 0 || i == h - 1) && (j == 0 || j == (int32_t)CAP_W - 1);
        int ink = !corner;
        if (OCTCAP == 2) {                            /* OCT- / OCT+ in 3 x 5, centred */
            int32_t y = i - (h - 5) / 2, x = j - 2, ch = x / 4, cx = x % 4;
            if (y >= 0 && y < 5 && x >= 0 && ch < 4 && cx < 3) {
                uint32_t g = ch == 0 ? 0u : ch == 1 ? 1u : ch == 2 ? 2u : 3u + k;
                if (MICRO3X5[g][y] >> (2 - cx) & 1u)
                    ink = 0;
            }
        } else if (OCTCAP == 1) {                     /* a minus or a plus, 7 px */
            int32_t y = i - h / 2, x = j - (int32_t)CAP_W / 2;
            if ((y == 0 && x >= -3 && x <= 3) || (k && x == 0 && y >= -3 && y <= 3))
                ink = 0;
        }
        if (!corner)
            row[px + (uint32_t)j] = ink ? c : bg;
    }
    if (OCTCAP == 3) {                                /* the label: FONT_S's row r - 1, centred */
        font_t fb;
        const font_t *s = font_use(&FONT_S, &fb);
        const char *lab = k ? "OCT+" : "OCT-";
        uint32_t x = px + (CAP_W - text_w(s, lab, -1)) / 2u, q;
        text_ramp(lut, bg, c);
        for (q = 0; lab[q]; q++) {
            const fglyph_t *g = &s->g[s->map[lab[q] - 0x20u]];
            const uint8_t *bits = (uint32_t)i < s->h ? glyph_row(s, g, (uint32_t)i) : 0;
            for (j = 0; bits && j < (int32_t)g->w; j++) {
                uint32_t a = (j & 1) ? bits[j >> 1] & 15u : bits[j >> 1] >> 4, at = x + (uint32_t)(j + g->x);
                if (a && at < w)
                    row[at] = lut[a];
            }
            x += g->adv;
        }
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
            uint32_t c = (uint8_t)s[k], gw, j;
            const fglyph_t *g;
            const uint8_t *bits;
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
            if (c - 6u < 2u) {                   /* an OCT keycap */
                cap_row(row, w, f, r, c - 6u, px, fg);
                if ((px += CAP_ADV(f)) >= w)
                    break;
                continue;
            }
            if (gi == 255u)
                continue;
            g = &f->g[gi];
            gw = g->w;
            bits = glyph_row(f, g, r);
            for (j = 0; bits && j < gw; j++) {
                uint32_t a = (j & 1u) ? bits[j >> 1] & 15u : bits[j >> 1] >> 4, at = px + (uint32_t)((int32_t)j + g->x);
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
