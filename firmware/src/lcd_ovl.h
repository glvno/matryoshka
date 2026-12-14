/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The overlay under a card (help_ui.c: the controls sheet and the quick start, D-245 / D-247), or beside the palette's
 * sidebar (pal_ui.c, D-942). The device has no framebuffer, so the page under a card is not read back and dimmed: while
 * lcd_ovl is OVL_CARD, whatever the pages draw is dimmed to 40 % as it goes out and kept off the card's square (OVL_A..
 * OVL_B both ways), so the page goes on drawing itself, partial redraws too, as a dim frame around the card, and nothing
 * it draws ever paints over the card. The card draws with lcd_ovl_self set, as plain. The page's texts under the overlay
 * are not reported (screen_text.h): the card's are. While lcd_ovl is OVL_SIDE the page draws plain, its texts reported,
 * and is only kept off the sidebar (x from OVL_SX to the edge, y OVL_SY0..OVL_SY1), which draws with lcd_ovl_self set.
 * A held layer (held_ui.c, D-1900, D-1902) with a bottom bar alone: OVL_BAR, the page plain above lcd_ovl_by. With its key
 * side and its bar both: OVL_SHRINK, the page between the top bar and the footer (OVL_SY0..OVL_SY1) drawn at 3/5 into
 * the top-left corner, nearest pixels: screen pixel o shows page pixel OVL_SRC(o), and page pixel a lands on OVL_SH(a)
 * when it is one of those, so a fill shrinks to a fill and a scanline is sent only when it is a row kept, its pixels
 * thinned in place, and partial redraws land where a whole one would. The top bar stays whole; the footer is not drawn.
 * The texts on a kept row are reported where they land, at 3/5 (screen_text.h).
 * Included by the LCD driver (lcd.c on the device, host_ui.h on the host) after its lcd_fill_raw, lcd_line_out_raw,
 * lcd_blit and lcd_line_flip. */
#ifndef LCD_OVL_H
#define LCD_OVL_H

#define OVL_A 16u                                   /* the card's square: x and y from OVL_A up to (not with) OVL_B */
#define OVL_B 224u
#define OVL_SX 144u                                 /* the sidebar: x from OVL_SX to the edge, y from OVL_SY0 up to OVL_SY1 */
#define OVL_SY0 36u                                 /* (pages_ui.c LK_HH: the header stays whole) */
#define OVL_SY1 225u                                /* (240 - LK_FH: the footer too) */
#define OVL_SH(a) ((3u * (a) + 2u) / 5u)          /* OVL_SHRINK: the first screen pixel at or after page pixel a (from
                                                     * the page's corner: x, or y - OVL_SY0) */
#define OVL_SRC(o) ((5u * (o) + 2u) / 3u)         /* .. the page pixel screen pixel o shows */
#define OVL_SHY1 (OVL_SY0 + OVL_SH(OVL_SY1 - OVL_SY0))   /* .. the shrunk page's foot: y 149 */
enum { OVL_NONE, OVL_CARD, OVL_SIDE, OVL_BAR, OVL_SHRINK };
static uint8_t lcd_ovl;                             /* OVL_CARD: a card shows, the rest is the page under it, dimmed; OVL_SIDE:
                                                     * the palette's sidebar, the page beside it plain */
static uint8_t lcd_ovl_self;                        /* the card or the sidebar is drawing itself */
static uint8_t lcd_ovl_by = 240u;                   /* OVL_BAR: the bar's top row */

/* a colour (RGB565) 40 % as bright, channel by channel */
static uint16_t lcd_dim40(uint16_t c)
{
    uint32_t r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return (uint16_t)((r * 40u / 100u) << 11 | (g * 40u / 100u) << 5 | (b * 40u / 100u));
}

static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t y0, y1;
    if (!lcd_ovl || lcd_ovl_self) {
        lcd_fill_raw(x, y, w, h, c);
        return;
    }
    if (!w || !h || x >= 240u || y >= 240u)
        return;
    w = x + w > 240u ? 240u - x : w;
    h = y + h > 240u ? 240u - y : h;
    if (lcd_ovl == OVL_BAR) {                       /* above the bar */
        if (y < lcd_ovl_by)
            lcd_fill_raw(x, y, w, y + h > lcd_ovl_by ? lcd_ovl_by - y : h, c);
        return;
    }
    if (lcd_ovl == OVL_SHRINK) {                    /* the top bar whole, the page at 3/5, the footer not at all */
        if (y < OVL_SY0) {
            y0 = y + h < OVL_SY0 ? h : OVL_SY0 - y;
            lcd_fill_raw(x, y, w, y0, c);
            y += y0;
            h -= y0;
        }
        if (!h || y >= OVL_SY1)
            return;
        h = y + h > OVL_SY1 ? OVL_SY1 - y : h;
        y0 = OVL_SH(y - OVL_SY0);
        y1 = OVL_SH(y + h - OVL_SY0);
        if (y1 > y0 && OVL_SH(x + w) > OVL_SH(x))
            lcd_fill_raw(OVL_SH(x), OVL_SY0 + y0, OVL_SH(x + w) - OVL_SH(x), y1 - y0, c);
        return;
    }
    if (lcd_ovl == OVL_SIDE) {                      /* beside the sidebar: plain, its rows left of OVL_SX */
        y0 = y > OVL_SY0 ? y : OVL_SY0;
        y1 = y + h < OVL_SY1 ? y + h : OVL_SY1;
        if (y0 >= y1 || x + w <= OVL_SX) {
            lcd_fill_raw(x, y, w, h, c);
            return;
        }
        if (y < y0)
            lcd_fill_raw(x, y, w, y0 - y, c);
        if (x < OVL_SX)
            lcd_fill_raw(x, y0, OVL_SX - x, y1 - y0, c);
        if (y + h > y1)
            lcd_fill_raw(x, y1, w, y + h - y1, c);
        return;
    }
    c = lcd_dim40(c);
    y0 = y > OVL_A ? y : OVL_A;                     /* the rows the card's square shares with the fill */
    y1 = y + h < OVL_B ? y + h : OVL_B;
    if (y0 >= y1 || x >= OVL_B || x + w <= OVL_A) {
        lcd_fill_raw(x, y, w, h, c);
        return;
    }
    if (y < y0)                                     /* above the card */
        lcd_fill_raw(x, y, w, y0 - y, c);
    if (x < OVL_A)                                  /* left of it */
        lcd_fill_raw(x, y0, OVL_A - x, y1 - y0, c);
    if (x + w > OVL_B)                              /* right of it */
        lcd_fill_raw(OVL_B, y0, x + w - OVL_B, y1 - y0, c);
    if (y + h > y1)                                 /* below it */
        lcd_fill_raw(x, y1, w, y + h - y1, c);
}

/* OVL_SHRINK: page scanline y (kept: OVL_SY0 <= y < OVL_SY1, and a row some screen row shows) at 3/5, its pixels
 * thinned in place (each read at or after where it is written); the texts announced for it where they land, their
 * boxes at 3/5. A row not kept keeps them for the next one (the text's next row, which lands where its top would) */
static __attribute__((noinline)) void lcd_line_shrink(uint32_t x, uint32_t y, uint32_t w)   /* (off every scanline's frame) */
{
    uint32_t r = y - OVL_SY0, x0 = OVL_SH(x), x1 = OVL_SH(x + w), o, j, ox = scr_ox, a;
    if (y >= OVL_SY1) {
        scr_npend = 0;
        return;
    }
    if (OVL_SH(r) == OVL_SH(r + 1u) || x1 <= x0)
        return;
    for (o = x0; o < x1; o++)
        lcd_line[o - x0] = lcd_line[OVL_SRC(o) - x];
    for (j = 0; j < scr_npend; j++) {
        a = (ox != 0xFFFFu ? ox : x) + scr_pending[j].x;
        scr_pending[j].w = (uint16_t)(OVL_SH(a + scr_pending[j].w) - OVL_SH(a));
        scr_pending[j].h = (uint16_t)OVL_SH(scr_pending[j].h);
        if (OVL_SY0 + OVL_SH(r) + scr_pending[j].h > OVL_SHY1)   /* (cut at the shrunk page's foot) */
            scr_pending[j].h = (uint16_t)(OVL_SHY1 - OVL_SY0 - OVL_SH(r));
        scr_pending[j].x = (uint16_t)(OVL_SH(a) - (ox != 0xFFFFu ? OVL_SH(ox) : x0));
    }
    if (ox != 0xFFFFu)
        scr_ox = OVL_SH(ox);
    lcd_line_out_raw(x0, OVL_SY0 + OVL_SH(r), x1 - x0);
    scr_ox = ox;
}

static void lcd_line_out(uint32_t x, uint32_t y, uint32_t w)
{
    uint32_t i;
    if (lcd_ovl == OVL_BAR && !lcd_ovl_self && y < lcd_ovl_by)
        for (i = 0; i < scr_npend; i++)             /* (a text the bar hides: not reported; one it cuts: its part above) */
            if (y + scr_pending[i].h > lcd_ovl_by) {
                if (2u * (lcd_ovl_by - y) < scr_pending[i].h)
                    scr_pending[i].w = 0;
                scr_pending[i].h = (uint16_t)(lcd_ovl_by - y);
            }
    if (!lcd_ovl || lcd_ovl_self || (lcd_ovl >= OVL_BAR && y < (lcd_ovl == OVL_BAR ? lcd_ovl_by : OVL_SY0))) {
        lcd_line_out_raw(x, y, w);
        return;
    }
    if (lcd_ovl == OVL_SHRINK) {
        lcd_line_shrink(x, y, w);
        return;
    }
    if (lcd_ovl == OVL_BAR) {                       /* (under the bar: nothing, its texts not reported) */
        scr_npend = 0;
        return;
    }
    if (lcd_ovl == OVL_SIDE) {                      /* beside the sidebar: plain, cut at OVL_SX in its rows */
        if (y >= OVL_SY0 && y < OVL_SY1 && x + w > OVL_SX) {
            if (x >= OVL_SX) {
                scr_npend = 0;
                return;
            }
            w = OVL_SX - x;
        }
        lcd_line_out_raw(x, y, w);
        return;
    }
    scr_npend = 0;                                  /* (the page's texts under a card are not reported) */
    if (!w || x >= 240u || y >= 240u)
        return;
    w = x + w > 240u ? 240u - x : w;
    for (i = 0; i < w; i++) {                       /* dimmed, then big endian as the LCD takes it */
        uint16_t c = lcd_dim40(lcd_line[i]);
        lcd_line[i] = (uint16_t)((c >> 8) | (c << 8));
    }
    if (y < OVL_A || y >= OVL_B || x >= OVL_B || x + w <= OVL_A) {
        lcd_line_send(x, y, w);
        return;
    }
    if (x < OVL_A)
        lcd_blit(x, y, OVL_A - x, 1, lcd_line);
    if (x + w > OVL_B)
        lcd_blit(OVL_B, y, x + w - OVL_B, 1, lcd_line + (OVL_B - x));
    lcd_line_flip();
}
#endif
