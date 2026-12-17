/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The overlay under a card (help_ui.c: the controls sheet and the quick start, D-245 / D-247), or under a held layer
 * (held_ui.c, D-1900, D-1902; HOME's key side is the palette, pal_ui.c, D-942). The device has no framebuffer, so the
 * page under a card is not read back and dimmed: while lcd_ovl is OVL_CARD, whatever the pages draw is dimmed to 40 % as
 * it goes out and kept off the card's square (OVL_A..OVL_B both ways), so the page goes on drawing itself, partial
 * redraws too, as a dim frame around the card, and nothing it draws ever paints over the card. The card draws with
 * lcd_ovl_self set, as plain. The page's texts under the overlay are not reported (screen_text.h): the card's are.
 * While lcd_ovl is OVL_HELD the page draws plain at its full size, its texts reported, and is only kept off the layer's
 * sides: the key side (x from lcd_ovl_kx to the edge, y from OVL_SY0 up to lcd_ovl_ky1) and the bottom bar (y from
 * lcd_ovl_by to the foot, the whole width), which draw with lcd_ovl_self set. Both reach the right edge, so a row's
 * page shows from x 0 up to one place (lcd_ovl_cov). A text a side hides more than half of is not reported; one it
 * cuts is reported as its part left of the key side or above the bar.
 * In the CLASSIC layout (D-1912) the palette's and SEQ's sidebars (pal_ui.c, help_ui.c) use OVL_SIDE instead: the page
 * beside them plain, cut at OVL_SX between OVL_SY0 and OVL_SY1, its texts reported whole, as in 1.43.
 * Included by the LCD driver (lcd.c on the device, host_ui.h on the host) after its lcd_fill_raw, lcd_line_out_raw,
 * lcd_blit and lcd_line_flip. */
#ifndef LCD_OVL_H
#define LCD_OVL_H

#define OVL_A 16u                                   /* the card's square: x and y from OVL_A up to (not with) OVL_B */
#define OVL_B 224u
#define OVL_SX 144u                                 /* the key side: x from OVL_SX to the edge, y from OVL_SY0 */
#define OVL_SY0 36u                                 /* (pages_ui.c LK_HH: the header stays whole) */
#define OVL_SY1 225u                                /* .. up to OVL_SY1 alone (240 - LK_FH: the footer whole too) */
enum { OVL_NONE, OVL_CARD, OVL_HELD, OVL_SIDE };
static uint8_t lcd_ovl;                             /* OVL_CARD: a card shows, the rest is the page under it, dimmed;
                                                     * OVL_HELD: a held layer's sides over the page, plain (MODERN);
                                                     * OVL_SIDE: CLASSIC's sidebar (the palette's, SEQ's), the page beside
                                                     * it plain */
static uint8_t lcd_ovl_self;                        /* the card or the layer is drawing itself */
static uint8_t lcd_ovl_kx = 240u;                   /* OVL_HELD: the key side's left edge (240: none) .. */
static uint8_t lcd_ovl_ky1 = OVL_SY1;               /* .. and its foot (the screen's with the bar) */
static uint8_t lcd_ovl_by = 240u;                   /* .. the bar's top row (240: none) .. */
static uint8_t lcd_ovl_be = 240u;                   /* .. and its end (240: the screen's foot; MODERN's held step: a band
                                                     * under the header, D-1947) */

/* OVL_HELD: the page shows from x 0 up to (not with) this in row y; *end: the first row below y where that changes */
static uint32_t lcd_ovl_cov(uint32_t y, uint32_t *end)
{
    uint32_t e = 240u;
    if (y < OVL_SY0)
        e = OVL_SY0;
    else if (y < lcd_ovl_ky1)
        e = lcd_ovl_ky1;
    if (y < lcd_ovl_by && lcd_ovl_by < e)
        e = lcd_ovl_by;
    else if (y >= lcd_ovl_by && y < lcd_ovl_be && lcd_ovl_be < e)
        e = lcd_ovl_be;
    *end = e;
    return y >= lcd_ovl_by && y < lcd_ovl_be ? 0u : y >= OVL_SY0 && y < lcd_ovl_ky1 ? lcd_ovl_kx : 240u;
}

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
    if (lcd_ovl == OVL_HELD) {                      /* plain, a band of rows at a time, left of the layer's sides */
        for (y1 = y + h; y < y1; y = y0) {
            uint32_t cx = lcd_ovl_cov(y, &y0);
            y0 = y0 < y1 ? y0 : y1;
            if (x < cx)
                lcd_fill_raw(x, y, x + w > cx ? cx - x : w, y0 - y, c);
        }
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

static void lcd_line_out(uint32_t x, uint32_t y, uint32_t w)
{
    uint32_t i;
    if (!lcd_ovl || lcd_ovl_self) {
        lcd_line_out_raw(x, y, w);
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
    if (lcd_ovl == OVL_HELD) {                      /* plain, left of the layer's sides */
        uint32_t cx = lcd_ovl_cov(y, &i), tx, tw, th;
        if (x >= cx) {                              /* (all under a side: nothing, its texts not reported) */
            scr_npend = 0;
            return;
        }
        for (i = 0; i < scr_npend; i++) {           /* (a text a side hides: not reported; one it cuts: its part left or above) */
            tx = (scr_ox != 0xFFFFu ? scr_ox : x) + scr_pending[i].x;
            tw = scr_pending[i].w;
            th = scr_pending[i].h;
            if (tx + tw > cx) {
                if (2u * (tx < cx ? cx - tx : 0u) < tw)
                    scr_pending[i].w = 0;
                else
                    scr_pending[i].w = (uint16_t)(cx - tx);
            }
            if (y < lcd_ovl_by && y + th > lcd_ovl_by) {
                if (2u * (lcd_ovl_by - y) < th)
                    scr_pending[i].w = 0;
                scr_pending[i].h = (uint16_t)(lcd_ovl_by - y);
            }
        }
        lcd_line_out_raw(x, y, x + w > cx ? cx - x : w);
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
