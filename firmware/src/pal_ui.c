/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The palette on the panel (#1196, palette.h): HOME + a black key 1..8 tapped switches to that position, held 1 s saves
 * the running sound there; HOME held alone shows the sidebar of the eight positions. panel.c takes the keys while HOME
 * is held (panel_key: state only, a key edge never draws, D-228) and acts on them from the loop (panel_status: pal_poll);
 * the switch and the save are palette.c's (pal_request, pal_save; the FM-1 tab's copy: its imports, fm1_ui.c). The
 * sidebar (D-942) is the FM-1's keyboard on its side along the right edge, between the header and the footer: a band of
 * white key ends, then the eight black keys to the edge in their 3-2-3 groups, F#3 at the top, each holding its entry's
 * name (ui.c pal_name). In the CLASSIC layout (D-1912) HOME held alone opens it here: the page goes on beside it, plain,
 * its bars narrowed (pages_ui.c bar_w) and kept off the sidebar (lcd_ovl.h OVL_SIDE). In MODERN it is HOME's held
 * layer's key side (held_ui.c sets pal_view, D-1901), an overlay over the full-size page (OVL_HELD), with HOME's other
 * combinations in the layer's bottom bar. Needs ui.c, pages_ui.c and help_ui.c before it, held_ui.c and panel.c after
 * it. */

#define PAL_KEY_NONE 0xFFu
#define PAL_NUDGE_MS 1500u                          /* (panel.c NUDGE_MS: a nudge's time, D-249) */
#define PK_KX (OVL_SX + 20u)                        /* the black keys from here to the edge (the white ends: OVL_SX on) */
#define PK_KW (240u - PK_KX)                        /* a black key's length: 76 px */
#define PK_PITCH 19u                                /* a white key, top to bottom: ten in the band OVL_SY0..OVL_SY1 */
#define PK_BLACK 14u                                /* a black key's thickness: FONT_S's line */
#define PK_TX (PK_KX + 5u)                          /* a name's x .. */
#define PK_ROOM (240u - PK_TX - 11u)                /* .. its room, 60 px, cut at the end to it; a scene's square after it */
static const uint8_t PK_AT[PAL_N] = {1, 2, 3, 5, 6, 8, 9, 10};   /* each black key's place: the white keys' edge it sits on */
static uint8_t pal_view;                            /* the sidebar shows (MODERN: HOME's held layer's key side, held_ui.c) */
static uint8_t pal_due;                             /* the sidebar to draw */
static uint8_t pal_shut;                            /* no sidebar until HOME's next press (another combo used this hold) */
static uint32_t pal_home_ms;                        /* fm1_ms of HOME's press */
static uint8_t pal_key = PAL_KEY_NONE;              /* the palette key held (its key number), whose release taps */
static uint32_t pal_key_t0;                         /* fm1_ms of its press */
static uint8_t pal_timing;                          /* its hold is timed (HOME still down since the press) */
static uint8_t pal_fired;                           /* its hold saved: its release does nothing */
static uint32_t pal_taken;                          /* bit n: key n went down while HOME was held: its release plays nothing */
static uint8_t pal_tap_due;                         /* a tap for the loop: the position + 1, 0 none */
static uint8_t pal_sb_due;                          /* sandbox mode: HOME + a black key, the refusal for the loop */
static uint8_t pal_bar_due;                         /* the bar again (NEXT: came, went or changed) */
static uint8_t pal_framed = PAL_KEY_NONE;           /* the position whose key the sidebar shows held (framed) */
static uint8_t pal_hold_px;                         /* the red bar along its foot so far (the 1 s hold that saves), px */

/* position pos tapped (HOME + its black key let go within 1 s): an empty or MISSING position says so in the bar and a
 * switch already waiting stays; else palette.c switches (now, or at the next bar line; the waiting position again
 * cancels). pal_go: without asking; pal_tap: a switch to another patch asks first while the patch has changes that are
 * not saved (help_ui.c ask_first, #1931); a cancel and a scene of the patch playing never do */
static void pal_go(uint32_t pos)
{
    char m[32], *q;
    if (pos >= PAL_N)
        return;
    if (pal_ix[pos].state == PAL_OK) {
        (void)pal_request(pos, 0);
        return;
    }
    q = put(m, MSG_PAL);                            /* PALETTE 3 EMPTY: HOLD KEY, PALETTE 3: MISSING (25, 18 characters) */
    *q++ = (char)('1' + pos);
    put(q, pal_ix[pos].state == PAL_MISSING ? MSG_PAL_MISSING : MSG_PAL_EMPTY)[0] = 0;
    ui_msg(m, PAL_NUDGE_MS);
}
static void pal_tap(uint32_t pos)
{
    if (pos < PAL_N && pal_ix[pos].state == PAL_OK && pos != pal_next && !pal_here(pos) && ask_first())
        ask_open(0, pos);
    else
        pal_go(pos);
}

/* the palette's state changed (palette.c after a switch, a cancel, a save, a check of the bank; fm1_ui.c from the
 * editor): the sidebar's keys and the bar's NEXT: again, by the loop's drawing (nothing drawn here) */
static void pal_ui_changed(void)
{
    if (pal_view)
        pal_due = 1;
    if (page == PAGE_SOUNDS)
        ui_dirty = 1;                               /* (MODERN's SOUNDS shows the palette) */
    pal_bar_due = 1;
}

/* the sidebar opens beside the page (the page is drawn again whole, its bars narrowed) / closes (the page whole) */
static void pal_open(void)
{
    pal_view = 1;
    pal_due = 1;
    lcd_ovl = OVL_SIDE;
    bar_w = BAR_W_SIDE;
    ovl_changed();
}
static void pal_close(void)
{
    if (!pal_view)
        return;
    pal_view = 0;
    pal_due = 0;
    bar_w = BAR_W_FULL;
    if (!help_on)
        lcd_ovl = OVL_NONE;
    ovl_changed();
}

/* the first edge of another combo while HOME is held (a button, a knob): the sidebar closes, and stays shut until
 * HOME's next press; the combo then does its own job */
static void pal_combo(void)
{
    pal_shut = 1;
    pal_close();
}

/* HOME pressed: the sidebar may show again after PAL_VIEW_MS */
static void pal_home_down(void)
{
    pal_home_ms = fm1_ms;
    pal_shut = 0;
}

/* HOME let go (panel_edges; panel_align: the FM-1 the copy follows let it go): a palette key's hold is no longer timed
 * (its release is a tap); CLASSIC's sidebar closes (MODERN's with HOME's held layer, held_ui.c hl_release) */
static void pal_home_up(void)
{
    pal_timing = 0;
    if (ctl_modern)
        return;
    pal_shut = 1;
    pal_close();
}

/* a key pressed while HOME is held (panel_key: taken, nothing sounds): a black key 1..8 (seq_black 0..7) is a palette
 * key, its hold timed; in sandbox mode only the refusal (the editor's patch stays). Returns 1 for a palette key (HOME's
 * release then goes nowhere) */
static int pal_key_down(uint32_t n)
{
    int b = seq_black(n);
    pal_taken |= 1u << n;
    if (b < 0 || b >= (int)PAL_N)
        return 0;
    if (sb_on) {
        pal_sb_due = 1;
        return 1;
    }
    pal_key = (uint8_t)n;
    pal_key_t0 = fm1_ms;
    pal_timing = 1;
    pal_fired = 0;
    return 1;
}

/* a key taken while HOME was held let go: 1 (it plays nothing). The palette key's release is the tap, unless its hold
 * saved; 0: not a taken key */
static int pal_key_up(uint32_t n)
{
    if (!(pal_taken >> n & 1u))
        return 0;
    pal_taken &= ~(1u << n);
    if (n == pal_key) {
        if (!pal_fired)
            pal_tap_due = (uint8_t)(seq_black(n) + 1);
        pal_key = PAL_KEY_NONE;
        pal_timing = 0;
    }
    return 1;
}

/* from panel_status, every pass: a tap or a refusal the keys asked for, the palette key's hold (PAL_HOLD_MS: save, once),
 * in CLASSIC HOME held alone (home_alone: no other button) PAL_VIEW_MS: the sidebar (not in sandbox mode, not under a
 * card; MODERN's opens as HOME's held layer, held_ui.c hl_poll). Returns 1 as the sidebar opens (HOME's release then
 * only closes it) */
static int pal_poll(int home_alone)
{
    if (pal_sb_due) {
        pal_sb_due = 0;
        if (sb_on && !help_on)
            ui_msg(MSG_SANDBOX_PATCH_STAYS, PAL_NUDGE_MS);
    }
    if (pal_tap_due) {
        uint32_t pos = pal_tap_due - 1u;
        pal_tap_due = 0;
        pal_tap(pos);
    }
    if (pal_key != PAL_KEY_NONE && pal_timing && !pal_fired && fm1_ms - pal_key_t0 >= PAL_HOLD_MS) {
        pal_fired = 1;
        pal_save((uint32_t)seq_black(pal_key));
    }
    if (ctl_modern)
        return 0;
    if (pal_view && (help_on || sb_on))
        pal_close();
    if (pal_view || pal_shut || !home_alone || sb_on || help_on || fm1_ms - pal_home_ms < PAL_VIEW_MS)
        return 0;
    pal_open();
    return 1;
}

/* black key i's top: in the band OVL_SY0..OVL_SY1, astride the white keys' edge PK_AT[i] */
static uint32_t pk_y(uint32_t i) { return OVL_SY0 + PK_AT[i] * PK_PITCH - PK_PITCH / 2u - PK_BLACK / 2u; }

static void pal_draw(void);
/* the held key's red bar along its foot, PK_KW px over the 1 s hold that saves (none once it saved or is no longer timed):
 * the part grown since it was drawn; the sidebar again when it went back */
static void pal_hold(void)
{
    uint32_t px = 0, t = fm1_ms - pal_key_t0;
    if (!pal_view || pal_framed >= PAL_N)
        return;
    if (pal_timing && !pal_fired)
        px = t >= PAL_HOLD_MS ? PK_KW : t * PK_KW / PAL_HOLD_MS;
    if (px < pal_hold_px) {
        pal_draw();
        return;
    }
    if (px == pal_hold_px)
        return;
    lcd_ovl_self = 1;
    lcd_fill(PK_KX + pal_hold_px, pk_y(pal_framed) + PK_BLACK - 2u, px - pal_hold_px, 2u, P_REDC);
    lcd_ovl_self = 0;
    pal_hold_px = (uint8_t)px;
}

/* MODERN's SOUNDS set (G1, D-1914): the palette's eight places under the top bar's patch, each with its number (ENV held +
 * black key n switches to it, held 1 s stores the sound there), the one playing in the accent colour, an empty one dim;
 * PRESET steps the patches. Each text pads its field, so a partial redraw is the whole one without the clear */
static void sounds_draw(int full)
{
    char s[PAL_PJOIN + 8u];
    uint32_t i;
    if (full)
        lcd_fill(0, BAR_H, 240, 240u - BAR_H, C_BG);
    for (i = 0; i < PAL_N; i++) {
        s[0] = (char)('1' + i);
        s[1] = s[2] = ' ';
        (void)pal_name(s + 3, i);                   /* (an empty place: its number alone) */
        text_bc(&FONT_S, 8, BAR_H + 26u + i * 22u, s, i == pal_cur ? C_ACC : C_FG, C_BG, 224, TA_LEFT);
    }
    text_bc(&FONT_S, 8, 222, HINT_SOUNDS_M, C_HINT, C_BG, 224, TA_LEFT);
}

/* the sidebar (D-942): the white key ends and their edges, then each black key named (ui.c pal_name, cut at its end to
 * PK_ROOM): sky the one playing, coral the one waiting for the bar line, grey with no name an empty one, a missing one's
 * name red, a scene's key a lilac square at its end (#1481, D-1470); the key held with HOME framed, with its hold's bar.
 * An empty palette: HOLD A BLACK KEY TO SAVE over the first group */
static void pal_draw(void)
{
    static const uint8_t AT[4] = {0, 7, 17, 24};   /* HOLD A | BLACK KEY | TO SAVE */
    uint32_t i, any = 0, held = pal_key != PAL_KEY_NONE ? (uint32_t)seq_black(pal_key) : PAL_KEY_NONE;
    _Static_assert(sizeof MSG_PAL_HOLD_TO_SAVE == 25u, "AT splits MSG_PAL_HOLD_TO_SAVE at its spaces");
    pal_due = 0;
    if (!pal_view)
        return;
    lcd_ovl_self = 1;
    lcd_fill(OVL_SX, OVL_SY0, 240u - OVL_SX, OVL_SY1 - OVL_SY0, P_SAND);
    for (i = 1; i <= 10u; i++)                      /* the white keys' edges, F3 .. B4 */
        lcd_fill(OVL_SX, OVL_SY0 + i * PK_PITCH - PK_PITCH / 2u, 240u - OVL_SX, 1, P_DIM);
    for (i = 0; i < PAL_N; i++)
        any |= pal_ix[i].state != PAL_EMPTY;
    for (i = 0; i < PAL_N; i++) {
        char s[PAL_PJOIN + 3u];                     /* (the dot, the name, the asterisk) */
        uint32_t y = pk_y(i), st = pal_ix[i].state;
        uint16_t bg = i == pal_next ? P_CORAL : i == pal_cur ? help_pct(P_SKY, 75u) : st == PAL_EMPTY ? P_DIM : P_NIGHT;
        uint16_t ink = bg != P_NIGHT ? P_NIGHT : st == PAL_MISSING ? P_REDC : P_INK;
        lcd_fill(PK_KX, y, PK_KW, PK_BLACK, bg);
        if (st != PAL_EMPTY) {
            int star = pal_name(s + 1, i);          /* (the live asterisk kept past the cut, N7; the edited dot before) */
            fit(s + 1, &FONT_S, PK_ROOM - (star == 1 ? text_w(&FONT_S, "*", -1) : star ? ED_ADV(&FONT_S) : 0u));
            if (star == 1)
                put(s + 1 + str_len(s + 1), "*")[0] = 0;
            s[0] = ED_DOT[0];
            text_bc(&FONT_S, PK_TX, y, star == 2 ? s : s + 1, ink, bg, PK_ROOM, TA_LEFT);
            if (pal_ix[i].rsv & PAL_IX_SCENE)
                lcd_fill(240u - 9u, y + PK_BLACK / 2u - 2u, 5u, 5u, bg == P_NIGHT ? P_LILAC : P_NIGHT);
        } else if (!any && i < 3u)
            text_bcn(&FONT_S, PK_TX, y, &MSG_PAL_HOLD_TO_SAVE[AT[i]], (int32_t)(AT[i + 1u] - AT[i] - (i < 2u)), ink, bg, PK_ROOM,
                     TA_LEFT);
        if (i == held) {
            lcd_fill(PK_KX, y, PK_KW, 1, P_INK);
            lcd_fill(PK_KX, y + PK_BLACK - 1u, PK_KW, 1, P_INK);
            lcd_fill(PK_KX, y, 1, PK_BLACK, P_INK);
        }
    }
    lcd_ovl_self = 0;
    pal_framed = (uint8_t)held;
    pal_hold_px = 0;
    pal_hold();
}

/* from panel_draw_now, first: the sidebar as pal_due asks or when another key is held, the held key's bar as it grows;
 * the bar again when NEXT: came or went */
static void pal_follow(void)
{
    if (pal_view && pal_framed != (pal_key != PAL_KEY_NONE ? (uint32_t)seq_black(pal_key) : PAL_KEY_NONE))
        pal_due = 1;
    if (pal_due)
        pal_draw();
    else
        pal_hold();
    if (pal_bar_due && !booting) {                  /* (the loading screen: the first redraw draws the bar) */
        pal_bar_due = 0;
        if (!msg_until || fm1_ms >= msg_until)      /* (a message on show keeps the bar: its end draws it) */
            header_draw();
    }
}
