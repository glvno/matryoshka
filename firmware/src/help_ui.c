/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The FM-1 teaching its own controls (#450): the controls sheet (OCT- + OCT+, D-245 / D-246) and the quick start after
 * power-on (D-247). Both are a card 16 px in from the screen's edges, with a 2 px sky edge, over the page dimmed to 40 %
 * (lcd_ovl.h: the page goes on drawing itself as a dim frame around it). After seq_ui.c, before panel.c, which routes the
 * controls while a card shows (help_edges, help_knobs): the note keys and PLAY work, HOME closes, the sheet's knobs turn
 * it (help_knobs_turn: CLASSIC's ALGO its tabs and SELECT its rows, MODERN's SELECT its tabs and ALGO its pages); every
 * other control does nothing.
 *
 * The sheet's rows are specs: parts separated by '|', then '~' and the description. A part: k:NAME a button (an outlined
 * keycap), n:NAME a grey knob and its name, c:DIGITS coloured knobs K1..K4 with their numbers, w: a white key, b: a
 * black key (b:N black key N), t:TEXT grey joining words, m:TEXT bright words. The rows, the states and tabs they show
 * on, their order and conditions are web/src/controls.ts, the one table of the FM-1's controls (#553): export-defs puts
 * the conditions in controls.h and the specs and each tab's lines in the factory region's HELP section (D-1466; factory.c
 * fc_help), read as the sheet draws only the rows it shows; without the section the sheet says where to get it
 * (HELP_NONE, menu.c). Which rows show is decided per state as the sheet is drawn (help_lines), so the sheet follows the
 * state (help_follow): rows that do not apply to the device in focus, the patch or the tab are left out (their condition,
 * hc_<name> below), and a patch button is listed by its job in the loaded patch. The quick start's rows are its own. */

#include "controls.h"

#define HELP_SHEET 1u
#define HELP_QUICK 2u
#define HELP_ASK 3u                                 /* Save changes? before a patch change on the panel (#1931) */
static uint8_t help_on;                             /* the card showing: 0 none, HELP_SHEET, HELP_QUICK, HELP_ASK */
static int8_t help_ask_turn;                        /* HELP_ASK: PRESET's clicks it holds back (patch_turn), 0 none .. */
static uint8_t help_ask_pal = PAL_NONE;             /* .. or the palette position tapped (pal_ui.c pal_tap) */
static uint8_t help_tab;                            /* the sheet's tab: 0 the state's, 1 EVERYWHERE */
static uint8_t help_top;                            /* the sheet's first row shown */
static uint8_t help_due;                            /* the card to draw: 1 its rows and tabs, 2 all of it */
static uint32_t help_sig;                           /* the state the sheet was drawn for (help_state_sig) */
static const char *help_msg;                        /* a boot message held back while the quick start shows (main.c) */
static uint32_t help_msg_ms;

/* the card's geometry (the approved mock, scratchpad/mock/mock_draw.h m_sheet / m_toast_quick10) */
#define HC_M 16u                                    /* the card's square: x, y 16 .. 223 (lcd_ovl.h OVL_A, OVL_B) */
#define HC_W 208u
#define HC_IX (HC_M + 2u)                           /* inside the sky edge */
#define HC_IW (HC_W - 4u)
#define HC_TOP (HC_M + 26u)                         /* the sheet's rows: y 42 .. 200 */
#define HC_BOT (HC_M + HC_W - 24u)
#define HC_ROW 19u
#define HC_X0 (HC_M + 8u)                           /* a row's first part */
#define HC_AC 124u                                  /* the sheet's description column */
#define HC_VIS ((HC_BOT - HC_TOP) / HC_ROW)         /* rows that fit: 8 */
#define HC_ROWS 30u

/* the state (D-245; controls.h HS_*): the sheet's first tab is named after it */
static uint32_t help_state(void)
{
    if (page == PAGE_MENU)
        return HS_MENU;
    if (page == PAGE_ENV)
        return HS_ENV;
    if (page == PAGE_SONG)
        return HS_SONG;
    if (page == PAGE_SEQ)
        return sr_on ? HS_STEP : seq_kbd() ? HS_LIVE : seq_module() >= 0 && seq_map() < 0 ? HS_ROLL : HS_DRUM;
    return sb_on ? HS_SANDBOX : HS_DEVICE;
}

/* what the sheet's rows depend on: the state, the device in focus, a Page button's list, the menu's page or else the
 * track, the track's length, the patch */
static uint32_t help_state_sig(void)
{
    int mod = page == PAGE_SEQ ? seq_module() : -1;
    uint32_t s = help_state(), len = mod >= 0 ? (uint32_t)seq_len(mod) > 16u : 0u;
    return s | (uint32_t)(pg_cur_dev & 63u) << 4 | (uint32_t)(ctl_modern ? hc_taking() : pg_list_btn >= 0) << 10
         | (page == PAGE_MENU ? menu_pg : seq_trk & 15u) << 11 | len << 18 | (uint32_t)(eng_steps_count() > 0) << 19 | (pages_gen() & 0x3FFu) << 20
         | (uint32_t)(!sr_preview) << 30 | ((uint32_t)(eng_keys_harm() >= 0) << 31 ^ (uint32_t)CTL_LAYOUT << 9);   /* (the layout: #552) */
}

/* the rows' conditions (controls.ts CONDITIONS): the device in focus has presets to step / can store one (an assembly) /
 * takes keys (SEL arms it: not on an effect's device page, where SEL switches the effect, fx_effect: in an FX drawer, or
 * on the canvas taking no keys); a Page button's list is on; the SEQ page's track is longer than 16 steps / a melodic
 * track (the roll); the patch has tracks; the menu's tab is GUIDE / a page of settings / SYSTEM; the keys reach a
 * Harmonizer */
static int hc_dev_presets(void)
{
    pages_ensure();
    uint32_t d = pg_cur_dev;
#ifdef MT_CONTROLS
    if (ctl_modern && mt_current() >= 0)
        d = (uint32_t)mt_tone_device();
#endif
    return d < pg_ndev && dp_list(d) > 0u;
}
static int hc_dev_store(void) { pages_ensure(); return pg_cur_dev < pg_ndev && pg_dev[pg_cur_dev].structure != 0u; }
static int hc_dev_keys(void) { pages_ensure(); return pg_cur_dev < pg_ndev && mset_any(env_listeners(pg_cur_dev)) && fx_sel_effect() == UINT32_MAX; }
static int hc_fx_effect(void) { pages_ensure(); return fx_sel_effect() != UINT32_MAX; }   /* (SEL switches it: panel.c sel_open, D-947) */
static int hc_list(void) { return pg_list_btn >= 0; }
static int hc_long_track(void) { int mod = seq_module(); return page == PAGE_SEQ && mod >= 0 && seq_len(mod) > 16; }
static int hc_roll(void) { return seq_module() >= 0 && seq_map() < 0; }
static int hc_roll_preview(void) { return hc_roll() && sr_preview; }
static int hc_roll_silent(void) { return hc_roll() && !sr_preview; }
static int hc_tracks(void) { return eng_steps_count() > 0; }
static int hc_menu_guide(void) { return menu_pg == MP_GUIDE; }
static int hc_menu_page(void) { return menu_page() != 0; }
static int hc_menu_run(void) { return menu_pg == MP_UPDATE || menu_pg == MP_PADS; }   /* (the pages with a row GLO's hold runs:
                                                     * UPDATE MODE, FACTORY RESET; CLEAR ALL) */
static int hc_harm(void) { return (sr_on ? eng_steps_harm((uint32_t)seq_module()) : eng_keys_harm()) >= 0; }   /* (the keys reach a Harmonizer: its chord buttons, #598) */
static int hc_harm_inv(void)                       /* (... with its INVKEYS row on: its inversion keys, #1311; panel.c chord_button_of) */
{
    int h = sr_on ? eng_steps_harm((uint32_t)seq_module()) : eng_keys_harm();
    return h >= 0 && eng_get_param((uint32_t)h, HARM_P_INVKEYS) >= ENG_ONE / 2;
}
static int hc_fx_rack(void) { return fx_rack(); }  /* (FX goes to the rack's effects: panel.c fx_button) */
static int hc_pattern_store(void) { return pt_on; }   /* (the pattern store is claimed: the SEQ page's pattern rows, #901) */
static int hc_oct_banks(void) { return drum_bank_oct(); }   /* (OCT picks the drum bank, not the octave: D-520) */
static int hc_drum_banks(void) { return page == PAGE_SEQ && seq_map() >= 0 && seq_rl_n > ENG_DRUM_ROWS; }   /* (a drum grid in banks: SEL + OCT) */
static int hc_learning(void) { return learn_keys(); }   /* (learn mode waits for a knob or a drum key: HOME + SEL, D-939) */
static int hc_live_rec(void) { pages_ensure(); return seq_lrec_track() >= 0; }   /* (REC records the device in focus: K1..K4
                                                     * lock the step playing, seq_ui.c seq_lrec_turn, #519 Q2) */
static int hc_song_runs(void) { return eng_song() == song_sel + 1 && eng_transport_running(); }   /* (the song shown plays: LFO
                                                     * plays the cursor's entry next, seq_ui.c song_cue_press, #1899) */
static int hc_taking(void) { return seq_rec && !seq_cin && eng_transport_running(); }   /* LFO + key erases during a take */

/* the rows of the patch buttons with a job in the loaded patch (FX, LFO, EDIT, ARP; SEL, ENV and GLO are fixed): how
 * many, and with out row `want` into out (at least 40 bytes): the button by its own name, then its job: a Toggle "name
 * on/off", a Page button "name pages", a Gate with a cable from its jack "name held", or "name on/off" when it switches;
 * the name is the patch's label for it, in lower case. A Gate with no cable does nothing: no row. (Made again for each
 * row drawn, not kept: #1904, static RAM.) */
static uint32_t help_patch_rows(uint32_t want, char *out)
{
    static const uint8_t B[4] = {0, 3, 4, 6};
    const uint8_t *pn = m1_panel();
    uint32_t i, n = 0, tog = pn ? ((uint32_t)pn[0] | (uint32_t)pn[1] << 8) : 0u;
    for (i = 0; i < 4u; i++) {
        uint32_t b = B[i], kind = eng_button_kind(b), k;
        char lab[16], *p = out;
        if (b == 0u && hc_fx_rack())
            continue;                              /* controls.ts's FX row says where FX goes in a patch with an FX rack */
        if (!panel_btn_job(b))                      /* (ui.c: a Gate's job is its jack's cable) */
            continue;
        if (p && n == want) {
            if (!m1_panel_label(b, lab))
                put0(lab, PANEL_BTN_NAME[b]);
            for (k = 0; lab[k]; k++)
                lab[k] = lab[k] >= 'A' && lab[k] <= 'Z' ? (char)(lab[k] + 32) : lab[k];
            p = put_ab(put(p, "k:"), PANEL_BTN_NAME[b], "~");
            p = put(p, lab);
            p = put(p, kind == ENG_BTN_PAGE ? " pages" : kind == ENG_BTN_TOGGLE || (tog >> b & 1u) ? " on/off" : " held");
            *p = 0;
        }
        n++;
    }
    return n;
}

/* spec b (HELP_LINE bytes) with "{list}" (controls.ts LIST_MARK) made the Page button whose list shows, as the top bar
 * names it (pages_ui.c: the patch's label, else the button's name); a label whose words do not fit the description's
 * field is the button's name. A line without it stays as it is */
#define HELP_LINE 64u                               /* a row's words as drawn, the NUL with them */
static const char *help_fill(char *b)
{
    char *m = b, t[HELP_LINE], lab[16], *p;
    const char *d;
    while (*m && !(m[0] == '{' && m[1] == 'l' && m[2] == 'i' && m[3] == 's' && m[4] == 't' && m[5] == '}'))
        m++;
    if (!*m || pg_list_btn < 0)
        return b;
    if (!m1_panel_label((uint32_t)pg_list_btn, lab))
        put0(lab, PANEL_BTN_NAME[pg_list_btn]);
    for (;;) {
        p = t;
        for (d = b; d < m && p < t + 40; d++)
            *p++ = *d;
        for (d = lab; *d; d++)
            *p++ = *d;
        for (d = m + 6; *d && p < t + HELP_LINE - 1u; d++)
            *p++ = *d;
        *p = 0;
        for (d = t; *d && *d != '~'; d++)
            ;
        if (!*d || text_w(&FONT_S, d + 1, -1) <= 222u - HC_AC || str_eq(lab, PANEL_BTN_NAME[pg_list_btn])) {
            *put(b, t) = 0;
            return b;
        }
        put0(lab, PANEL_BTN_NAME[pg_list_btn]);
    }
}

/* the rows of tab t (0 the state's, 1 EVERYWHERE) in the state now: the HELP section's lines of that tab whose condition
 * holds (controls.h CTL_COND), the patch buttons in their place; help_line[i]: row i's line (CTL_PATCH a patch button's,
 * help_patch_rows). None without the section */
static uint8_t help_line[HC_ROWS];
static uint32_t help_lines(uint32_t t)
{
    uint8_t l[CTL_TAB_MAX + 1u];
    const uint8_t *p;
    uint32_t n = 0, k, c;
    if (fc_help_tab(fc_help(), CTL_LAYOUT * 2u * HS_COUNT + (t ? HS_COUNT : 0u) + help_state(), l, sizeof l))   /* (the layout's own
                                                     * tabs, #552) */
        return 0;
    for (p = l; *p != CTL_END && *p < CTL_NLINES && n < HC_ROWS; p++) {
        c = CTL_COND[*p];
        if ((c & 127u) && !HC_FN[c & 127u]() == !(c >> 7))
            continue;
        if (!ctl_modern && *p == CTL_PATCH_LINE) {
            for (k = help_patch_rows(0, 0); k && n < HC_ROWS; k--)
                help_line[n++] = (uint8_t)CTL_PATCH;
        } else
            help_line[n++] = *p;
    }
    return n;
}

/* row i's words as drawn (help_lines first), b HELP_LINE bytes to hold them: a patch button's row, else its line's spec
 * from the HELP section with {list} filled */
static const char *help_text(uint32_t i, char *b)
{
    uint32_t k, j = 0;
    if (!ctl_modern && help_line[i] == CTL_PATCH) {
        for (k = 0; k < i; k++)
            j += help_line[k] == CTL_PATCH;
        b[0] = 0;
        (void)help_patch_rows(j, b);
        return b;
    }
    if (fc_help_str(fc_help(), help_line[i], 1u, b, HELP_LINE) < 0)
        b[0] = 0;
    return ctl_modern ? b : help_fill(b);
}

/* ---- drawing (the card draws itself plain: lcd_ovl_self) */

/* a colour PCT % as bright, channel by channel (RGB565) */
static uint16_t help_pct(uint16_t c, uint32_t pct)
{
    uint32_t r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return (uint16_t)((r * pct / 100u) << 11 | (g * pct / 100u) << 5 | (b * pct / 100u));
}

/* n 16 px knobs side by side at (x, y), 17 px apart, on the panel: grey with no number (digits 0), or K1..K4 in their
 * colours with the number inside in the 5x7 font; a 2 px pointer at the top, 4 px long, in the knob's colour at 50 % */
static void help_knobs(uint32_t x, uint32_t y, const char *digits, uint32_t n)
{
    static const uint8_t W[16] = {6, 10, 12, 14, 14, 16, 16, 16, 16, 16, 16, 14, 14, 12, 10, 6};
    uint32_t r, i, j, w = n * 17u - 1u;
    for (r = 0; r < 16u; r++) {
        uint16_t *row = lcd_line;
        for (j = 0; j < w; j++)
            row[j] = P_PANEL;
        for (i = 0; i < n; i++) {
            uint16_t c = digits ? KNOB_HUE[digits[i] - '1'] : P_DIM, *k = row + i * 17u;
            for (j = (16u - W[r]) / 2u; j < (16u + W[r]) / 2u; j++)
                k[j] = c;
            if (r < 4u)
                k[7] = k[8] = help_pct(c, 50u);
            if (digits && r >= 5u && r < 12u) {
                const uint8_t *g = FONT5X7[digits[i] - 0x20];
                for (j = 0; j < 5u; j++)
                    if (g[j] >> (r - 5u) & 1u)
                        k[5u + j] = P_NIGHT;
            }
        }
        lcd_line_out(x, y + r, w);
    }
}

/* The card describes the page underneath. Its own tab/scroll controls use
 * global roles only. Resolve the gesture tokens, never substitute in prose. */
static int custom_page_swap(void)
{
    unsigned bit = !page ? 1u : page == PAGE_MENU ? 2u : page == PAGE_SEQ ? 4u : page == PAGE_SONG ? 8u : 0u;
    return (custom_flags() & bit) != 0;
}

static const char *const CUSTOM_NAMES[] = {
    "OCT-", "OCT+", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC",
    "SELECT", "ALGO", "K1", "K2", "K3", "K4", "PRESET"
};
static const char *custom_label(const char *s, int oct, int knobs)
{
    if (custom_map[0]) {
        for (unsigned i = 0; i < 21u; i++)
            if (str_eq(s, CUSTOM_NAMES[i])) {
                if (i < 2u && oct) i ^= 1u;
                if ((i == 14u || i == 15u) && knobs) i ^= 1u;
                return CUSTOM_NAMES[i < 14u ? custom_button(i) : 14u + custom_knob(i - 14u)];
            }
    }
    return s;
}

/* a part's width (and with draw, the part at (x, y)) */
static uint32_t help_part(uint32_t x, uint32_t y, const char *p, uint32_t len, int draw, int *oct, int knobs)
{
    char buf[32];
    uint32_t n = len - 2u < sizeof buf - 1u ? len - 2u : sizeof buf - 1u, w, k;
    for (k = 0; k < n; k++)
        buf[k] = p[2u + k];
    buf[n] = 0;
    char kind = p[0];
    if (kind == 'k' || kind == 'n') {
        if (kind == 'k' && ((custom_flags() & CUSTOM_UNDO && str_eq(buf, "EDIT"))
                       || (custom_flags() & CUSTOM_RESIZE && str_eq(buf, "SEQ"))))
            *oct = 1;
        const char *label = custom_label(buf, *oct, knobs);
        if (label != buf) put0(buf, label);
    } else if (kind == 'c' && custom_map[0]) {
        /* Only numbered knobs have coloured glyphs. A mixed group needs names. */
        if (!n || n > 4u) return 0;
        for (k = 0; k < n; k++) {
            unsigned id = (unsigned)(buf[k] - '1');
            if (id >= 4u) return 0;
            unsigned mapped = custom_knob(id + 2u);
            if (mapped < 2u || mapped == 6u) kind = 'm';
            buf[k] = (char)('1' + mapped - 2u);
        }
        if (kind == 'm') {
            char *end = buf;
            for (k = 0; k < n; k++) {
                if (k) *end++ = ' ';
                end = put0(end, CUSTOM_NAMES[14u + custom_knob(2u + (unsigned)(p[2u + k] - '1'))]);
            }
        }
    }
    switch (kind) {
    case 'k': w = text_w(&FONT_S, buf, -1) + 8u; break;
    case 'n': w = 16u + 4u + text_w(&FONT_S, buf, -1); break;
    case 'c': w = n * 17u - 1u; break;
    case 'w': w = 11u + text_w(&FONT_S, "WHITE", -1); break;
    case 'b': w = 11u + text_w(&FONT_S, "BLACK", -1) + (n ? text_w(&FONT_S, " ", -1) + text_w(&FONT_S, buf, -1) : 0u); break;
    default: w = text_w(&FONT_S, buf, -1); break;
    }
    if (!draw || x + w > 240u)
        return w;
    switch (kind) {
    case 'k':                                       /* an outlined keycap, 15 px high, its corners cut */
        lcd_fill(x, y + 1u, w, 15, P_DIM);
        lcd_fill(x + 1u, y + 2u, w - 2u, 13, P_PANEL);
        lcd_fill(x, y + 1u, 1, 1, P_PANEL);
        lcd_fill(x + w - 1u, y + 1u, 1, 1, P_PANEL);
        lcd_fill(x, y + 15u, 1, 1, P_PANEL);
        lcd_fill(x + w - 1u, y + 15u, 1, 1, P_PANEL);
        text_bc(&FONT_S, x + 4u, y + 2u, buf, P_INK, P_PANEL, w - 8u, TA_LEFT);
        break;
    case 'n':
        help_knobs(x, y, 0, 1);
        text_bc(&FONT_S, x + 20u, y + 2u, buf, P_INK, P_PANEL, w - 20u, TA_LEFT);
        break;
    case 'c':
        help_knobs(x, y, buf, n);
        break;
    case 'w':                                       /* a white key: ivory, 7 x 15, and its word */
        lcd_fill(x, y + 1u, 7, 15, P_INK);
        text_bc(&FONT_S, x + 11u, y + 2u, "WHITE", P_INK, P_PANEL, w - 10u, TA_LEFT);
        break;
    case 'b':                                       /* a black key: night with a grey edge; b:N its number after BLACK */
        lcd_fill(x, y + 1u, 7, 15, P_DIM);
        lcd_fill(x + 1u, y + 2u, 5, 13, P_NIGHT);
        {
            char t[40];
            *(n ? put_ab(t, "BLACK ", buf) : put(t, "BLACK")) = 0;
            text_bc(&FONT_S, x + 11u, y + 2u, t, P_INK, P_PANEL, w - 10u, TA_LEFT);
        }
        break;
    default:
        text_bc(&FONT_S, x, y + 2u, buf, kind == 'm' ? P_INK : P_DIM, P_PANEL, w + 1u, TA_LEFT);
    }
    return w;
}

/* a row at (x, y), its description at column ac or after the parts (draw 0: only where its parts end) */
static uint32_t help_row(uint32_t x, uint32_t y, const char *r, uint32_t ac, int draw)
{
    const char *q = r, *e, *d = r;
    while (*d && *d != '~')
        d++;
    int oct = 0;
    int knobs = custom_page_swap();
    while (q < d) {
        if (*q == 'k') knobs = 0;
        e = q;
        while (e < d && *e != '|')
            e++;
        x += help_part(x, y, q, (uint32_t)(e - q), draw, &oct, knobs) + 4u;
        q = e < d ? e + 1 : e;
    }
    if (draw && *d) {
        uint32_t dx = x > ac ? x + 2u : ac;
        if (dx < 222u)
            text_bc(&FONT_S, dx, y + 2u, d + 1, P_DIM, P_PANEL, 222u - dx, TA_LEFT);
    }
    return x;
}

/* text in runs of colour, centred as a whole in the card: t[i] in c[i] */
static void help_runs(uint32_t y, const char *const *t, const uint16_t *c, uint32_t n)
{
    uint32_t i, tw = 0, x;
    const char *label[6];
    for (i = 0; i < n; i++) {
        label[i] = custom_label(t[i], 0, 0);
        tw += text_w(&FONT_S, label[i], -1);
    }
    x = HC_IX + (tw < HC_IW ? (HC_IW - tw) / 2u : 0u);
    for (i = 0; i < n; i++) {
        uint32_t sw = text_w(&FONT_S, label[i], -1);
        text_bc(&FONT_S, x, y, label[i], c[i], P_PANEL, sw, TA_LEFT);
        x += sw;
    }
}

/* the card's ground: the sky edge and the panel inside */
static void help_ground(void)
{
    lcd_fill(HC_M, HC_M, HC_W, HC_W, P_SKY);
    lcd_fill(HC_IX, HC_M + 2u, HC_IW, HC_W - 4u, P_PANEL);
}

/* MODERN's sheet (D-1950, D-1953): a tab strip across the card, HC_TB high, its two tabs equals: the state's list and
 * EVERYWHERE, each a cell as wide as the other, a straight 2 px band of the strip's colour between them (the header's
 * band between sections, without its point). Each tab its name in the header's type over its own dashes, one per page of
 * its rows (the header's dashes: 3 px, 2 px apart; sky, as every dash ALGO moves along). The tab shown: on the header's
 * first tint, its name in ink, the page shown its lit dash; the other: on its third, its name grey, no dash lit. ALGO
 * turns the page, on from a tab's last into the other tab; SELECT the other tab. A turn draws the body once (one fill,
 * then each row once) and of the strip only what changed; the page under the card never */
#define HC_TB 26u                                   /* the tab strip's height .. */
#define HC_TBASE 15u                                /* .. its names' baseline row .. */
#define HC_TD (HC_TB - 6u)                          /* .. its dashes' first row */
#define HC_MTOP (HC_M + 2u + HC_TB + 2u)            /* the rows: under the strip */
#define HC_MVIS ((HC_BOT - HC_MTOP) / HC_ROW)       /* rows on a page: 8 */
static uint8_t help_hd = 255u, help_hd_cs, help_hd_ns;   /* the strip as drawn: help_tab << 7 | the state (255: none yet),
                                                     * the page shown, both tabs' pages (the state's + 16 x EVERYWHERE's) */

/* the strip's scanline y in row: tab k's cell, HC_TC wide, from x0 (the first one's band after it); each tab the same:
 * its name centred over its dashes, the dashes 6 px in from both of the cell's edges, one even for a single page */
#define HC_TC ((HC_IW - 2u) / 2u)
static void help_tabs_row(uint32_t y, uint16_t *row, const char *name, const uint32_t *np, uint32_t cs)
{
    uint32_t k, x;
    for (k = 0; k < 2u; k++) {
        const char *t = k ? "EVERYWHERE" : name;
        uint32_t x0 = k * (HC_TC + 2u), x1 = x0 + HC_TC, on = k == help_tab, tw = text_w(&FONT_H, t, -1);
        for (x = x0; x < x1; x++)
            row[x] = on ? P_SEC1 : P_SEC3;
        if (!k)
            row[x1] = row[x1 + 1u] = P_STRIP;
        text_at(row, x1 - 2u, &FONT_H, y, HC_TBASE, t, x0 + (tw + 4u < HC_TC ? (HC_TC - tw) / 2u : 2u), on ? P_INK : P_DIM);
        if (y >= HC_TD && y < HC_TD + 3u)
            dashes_onto(row, (int32_t)x0 + 6, (int32_t)x1 - 6, 2u, np[k], on ? (int32_t)cs : -1, P_SKY, P_SEC2_OFF);
    }
}

static __attribute__((noinline)) void help_sheet_modern(int full)   /* (not inlined: its strip off panel_draw's frame) */
{
    static const char *const F[6] = {"SELECT", " tab   ", "ALGO", " page   ", "HOME", " close"};
    static const uint16_t FC[6] = {P_INK, P_FAINT, P_INK, P_FAINT, P_INK, P_FAINT};
    char b[HELP_LINE];
    uint32_t s = help_state(), np[2], n, i, y, y0 = 0, y1 = HC_TB, cs, hd = (uint32_t)help_tab << 7 | s;
    n = help_lines(help_tab ^ 1u);
    np[help_tab ^ 1u] = n ? (n + HC_MVIS - 1u) / HC_MVIS : 1u;
    n = help_lines(help_tab);                       /* (the tab shown last: help_line its rows) */
    np[help_tab] = n ? (n + HC_MVIS - 1u) / HC_MVIS : 1u;
    if (help_top >= np[help_tab] * HC_MVIS)
        help_top = (uint8_t)((np[help_tab] - 1u) * HC_MVIS);
    cs = help_top / HC_MVIS;
    if (full)
        help_ground();
    else {
        lcd_fill(HC_IX, HC_MTOP, HC_IW, HC_M + HC_W - 2u - HC_MTOP, P_PANEL);
        if (hd == help_hd)                          /* the same tab: its dashes' rows, if another page or another count */
            y0 = cs == help_hd_cs && np[0] + 16u * np[1] == help_hd_ns ? HC_TB : HC_TD, y1 = HC_TD + 3u;
    }
    for (y = y0; y < y1; y++) {
        help_tabs_row(y, lcd_line, s == HS_ENV ? "TRACKS" : HS_NAME[s], np, cs);
        line_out(HC_IX, HC_M + 2u + y, HC_IW, 0, HC_IW);
    }
    help_hd = (uint8_t)hd;
    help_hd_cs = (uint8_t)cs;
    help_hd_ns = (uint8_t)(np[0] + 16u * np[1]);
    help_runs(HC_M + HC_W - 20u, F, FC, 6u);
    for (i = help_top, y = HC_MTOP; i < n && i < help_top + HC_MVIS; i++, y += HC_ROW)
        help_row(HC_X0, y, help_text(i, b), HC_AC, 1);
    for (i = 0; !fc_help() && i < sizeof HELP_NONE / sizeof HELP_NONE[0]; i++)
        text_bc(&FONT_S, HC_IX, HC_MTOP + 2u * HC_ROW + i * 16u, HELP_NONE[i] + 1, i ? P_DIM : P_INK, P_PANEL, HC_IW, TA_CENTER);
}

/* the sheet: full, the card whole; else its tabs, rows and scroll bar (ALGO, SELECT, the state changed). Without the
 * factory region's HELP section its rows are HELP_NONE (menu.c), centred */
static void help_sheet_draw(int full)
{
    char b[HELP_LINE];
    uint32_t n = help_lines(help_tab), i, y, total = n * HC_ROW, win = HC_BOT - HC_TOP;
    uint32_t hs = help_state();
    const char *title = ctl_modern && hs == HS_ENV ? "TRACKS" : HS_NAME[hs];   /* (MODERN: TRACKS, D-1914) */
    uint32_t w1 = text_w(&FONT_S, title, -1) + 20u, w2 = HC_IW - w1;
    uint16_t on = help_pct(P_SKY, 75u);
    int t = help_tab != 0;
    if (help_top + HC_VIS > n)
        help_top = (uint8_t)(n > HC_VIS ? n - HC_VIS : 0u);
    if (full)
        help_ground();
    else
        lcd_fill(HC_IX, HC_TOP, HC_IW, HC_M + HC_W - 2u - HC_TOP, P_PANEL);
    {                                               /* the bottom line: the scroll only when the rows scroll (D-246) */
        static const char *const F[6] = {"ALGO", " tab   ", "SELECT", " scroll   ", "HOME", " close"};
        static const char *const F2[4] = {"ALGO", " tab   ", "HOME", " close"};
        static const uint16_t FC[6] = {P_INK, P_FAINT, P_INK, P_FAINT, P_INK, P_FAINT};
        if (n > HC_VIS)
            help_runs(HC_M + HC_W - 20u, F, FC, 6);
        else
            help_runs(HC_M + HC_W - 20u, F2, FC, 4);
    }
    lcd_fill(HC_IX, HC_M + 2u, w1, 20, t ? P_TRACK : on);          /* the tabs: the one shown sky at 75 % */
    lcd_fill(HC_IX + w1, HC_M + 2u, w2, 20, t ? on : P_TRACK);
    text_bc(&FONT_S, HC_IX, HC_M + 5u, title, t ? P_DIM : P_NIGHT, t ? P_TRACK : on, w1, TA_CENTER);
    text_bc(&FONT_S, HC_IX + w1, HC_M + 5u, "EVERYWHERE", t ? P_NIGHT : P_DIM, t ? on : P_TRACK, w2, TA_CENTER);
    lcd_fill(HC_IX + w1, HC_M + 2u, 1, 20, P_PANEL);
    for (i = help_top, y = HC_TOP; i < n && y + HC_ROW <= HC_BOT; i++, y += HC_ROW)
        help_row(HC_X0, y, help_text(i, b), HC_AC, 1);
    for (i = 0; !fc_help() && i < sizeof HELP_NONE / sizeof HELP_NONE[0]; i++)
        text_bc(&FONT_S, HC_IX, HC_TOP + 2u * HC_ROW + i * 16u, HELP_NONE[i] + 1, i ? P_DIM : P_INK, P_PANEL, HC_IW, TA_CENTER);
    if (total > win) {                              /* the scroll bar */
        uint32_t s0 = help_top * HC_ROW, th = win * win / total;
        s0 = s0 > total - win ? total - win : s0;
        lcd_fill(HC_M + HC_W - 6u, HC_TOP, 2, win, P_TRACK);
        lcd_fill(HC_M + HC_W - 6u, HC_TOP + (win - th) * s0 / (total - win), 2, th, P_DIM);
    }
}

/* the quick start (D-247) */
static void help_quick_draw(void)
{
    static const char *const RL[2][7] = {{"n:SELECT~devices", "n:ALGO~device pages", "n:PRESET~device presets",
                                          "k:HOME|t:+|n:PRESET~patches", "k:PLAY|t:+|n:PRESET~tempo", "c:1234~adjust values",
                                          "k:SEQ|t:+|k:GLO~undo"},
                                         {"n:SELECT~devices", "n:ALGO~device pages", "k:ENV|t:+ black key~track",
                                          "k:ENV|t:+|n:PRESET~instrument", "n:PRESET~track presets",
                                          "k:GLO|t:+|n:PRESET~patches", "c:1234~adjust values"}};
    const char *const *R = RL[CTL_LAYOUT];
    static const char *const F[6] = {"HOME", " dismiss    ", "HOME", "+", "SAVE", " forever"};
    static const uint16_t FC[6] = {P_INK, P_FAINT, P_INK, P_FAINT, P_INK, P_FAINT};
    /* (seven rows: 17 px apart, the sheet's 19 less; PRESS beside the OCT keycaps, not over them, so the seventh fits) */
    const uint32_t cx = 138u, ky0 = 4u, kw = 46u, kh = 18u, rh = 17u;
    uint32_t i, k, y, ac = 0;
    for (i = 0; i < 7u; i++) {                      /* the description column: clear of the widest row */
        uint32_t e = help_row(HC_X0, 0, R[i], 0, 0);
        ac = e > ac ? e : ac;
    }
    ac += 6u;
    help_ground();
    lcd_fill(HC_IX, HC_M + 2u, HC_IW, 20, P_SKY);
    text_bc(&FONT_M, HC_IX, HC_M + 3u, "QUICK START", P_NIGHT, P_SKY, HC_IW, TA_CENTER);
    for (i = 0, y = HC_M + 27u; i < 7u; i++, y += rh)
        help_row(HC_X0, y, R[i], ac, 1);
    y += 2u;
    lcd_fill(HC_X0, y, HC_W - 16u, 1, P_TRACK);
    text_bc(&FONT_S, HC_IX, y + ky0 + 2u, "PRESS", P_DIM, P_PANEL, cx - 16u - kw - HC_IX, TA_RIGHT);
    for (k = 0; k < 2u; k++) {                      /* OCT- + OCT+ as two ivory keycaps */
        uint32_t x = k ? cx + 10u : cx - 10u - kw, ky = y + ky0;
        lcd_fill(x, ky, kw, kh, P_INK);
        lcd_fill(x, ky, 2, 2, P_PANEL);
        lcd_fill(x + kw - 2u, ky, 2, 2, P_PANEL);
        lcd_fill(x, ky + kh - 2u, 2, 2, P_PANEL);
        lcd_fill(x + kw - 2u, ky + kh - 2u, 2, 2, P_PANEL);
        text_bc(&FONT_S, x, ky + 2u, CUSTOM_NAMES[custom_button(k)], P_NIGHT, P_INK, kw, TA_CENTER);
    }
    text_bc(&FONT_M, cx - 10u, y + ky0, "+", P_INK, P_PANEL, 20, TA_CENTER);
    text_bc(&FONT_S, HC_IX, y + ky0 + kh + 2u, "TO SEE CONTROLS FOR CURRENT PAGE", P_DIM, P_PANEL, HC_IW, TA_CENTER);
    help_runs(HC_M + HC_W - 20u, F, FC, 6);
}

static uint32_t preset_peek(int32_t d, char *name); /* (main.c: the slot PRESET turned d would load, its name) */
/* Save changes? (#1931): the patch's name has changes that are not saved; NEXT: the patch PRESET would load (02 ORACLE
 * V) or the palette position tapped (3 BRIGHT PAD, as the bar's NEXT: names it); SAVE, REC and HOME answer it, in the
 * stack order of a Mac alert (the default action on top, Cancel at the bottom) */
static void help_ask_draw(void)
{
    static const char *const R[3] = {"k:SAVE~" MSG_ASK_SAVE, "k:REC~" MSG_ASK_DONT, "k:HOME~" MSG_ASK_CANCEL};
    char t[8u + PAL_PJOIN + 1u], nm[PAL_PJOIN + 1u], *p;   /* (NEXT: 3 and a palette name, the longest line) */
    uint32_t i, s;
    help_ground();
    lcd_fill(HC_IX, HC_M + 2u, HC_IW, 20, P_SKY);
    text_bc(&FONT_M, HC_IX, HC_M + 3u, MSG_ASK_TITLE, P_NIGHT, P_SKY, HC_IW, TA_CENTER);
    caps(t, patch_label && patch_label[0] ? patch_label : MSG_ASK_PATCH, patch_label && patch_label[0] ? str_len(patch_label)
         : sizeof MSG_ASK_PATCH - 1u, M1_NAME);
    append(t, MSG_ASK_HAS);
    fit(t, &FONT_S, HC_IW - 8u);
    text_bc(&FONT_S, HC_IX, HC_M + 32u, t, P_INK, P_PANEL, HC_IW, TA_CENTER);
    text_bc(&FONT_S, HC_IX, HC_M + 48u, MSG_ASK_NOT_SAVED, P_INK, P_PANEL, HC_IW, TA_CENTER);
    p = put(t, MSG_PAL_NEXT);
    if (help_ask_pal < PAL_N) {
        *p++ = (char)('1' + help_ask_pal);
        *p++ = ' ';
        (void)pal_name(nm, help_ask_pal);
        p = put(p, nm);
    } else if ((s = preset_peek(help_ask_turn, nm)) < 100u) {
        *p++ = (char)('0' + (s + 1u) / 10u);
        *p++ = (char)('0' + (s + 1u) % 10u);
        *p++ = ' ';
        caps(p, nm, str_len(nm), M1_NAME);
        p += str_len(p);
    } else
        p = put(p, help_ask_turn > 0 ? MSG_ASK_UP : MSG_ASK_DOWN);
    *p = 0;
    fit(t, &FONT_S, HC_IW - 8u);
    text_bc(&FONT_S, HC_IX, HC_M + 68u, t, P_DIM, P_PANEL, HC_IW, TA_CENTER);
    lcd_fill(HC_X0, HC_M + 90u, HC_W - 16u, 1, P_TRACK);
    for (i = 0; i < 3u; i++)
        help_row(HC_X0 + 40u, HC_M + 100u + i * 24u, R[i], HC_X0 + 96u, 1);
    lcd_fill(HC_X0, HC_M + 174u, HC_W - 16u, 1, P_TRACK);
    text_bc(&FONT_S, HC_IX, HC_M + 182u, ctl_modern && page == PAGE_SEQ && seq_map() >= 0 ? MSG_ASK_BLACK_M : MSG_ASK_KEYS,
            P_DIM, P_PANEL, HC_IW, TA_CENTER);       /* (MODERN's drum grid: its white keys are steps, D-1496) */
}

/* the card, as help_due asks (panel.c panel_draw, before the page's own drawing) */
static void help_draw(void)
{
    uint32_t full = help_due > 1u;
    help_due = 0;
    if (!help_on)
        return;
    lcd_ovl_self = 1;
    if (help_on == HELP_QUICK)
        help_quick_draw();
    else if (help_on == HELP_ASK)
        help_ask_draw();
    else if (ctl_modern)
        help_sheet_modern((int)full);
    else
        help_sheet_draw((int)full);
    lcd_ovl_self = 0;
}

/* ---- opening, closing, following */

/* a card, a CLASSIC sidebar (the palette's, SEQ's) or a MODERN held layer (held_ui.c) opened, went or changed shape: the
 * whole screen at the next panel_draw, the footer's battery too. Until then the bars on screen are not the page as it
 * draws them (dimmed, narrowed, or under a held layer),
 * so nothing draws in place over them: PRESET's next patch (screen_patch) keeps the whole redraw rather than staging
 * its page over the old one (#1222: the overview left between the next patch's bars) */
static void ovl_changed(void)
{
    ui_full = 1;
    pg_plain = 0;
    batt_drawn = BATT_NONE;
}

/* a card opens over the page (the sheet replaces the quick start): the page is drawn again as the dim frame around it */
static void help_open(uint32_t which)
{
    if (help_on == which)
        return;
    if (ctl_modern && (seq_clear_at || song_del_at))
        seq_clear_cancel();                         /* a palette key's release can open SAVE CHANGES? without a new press */
    help_on = (uint8_t)which;
    help_tab = 0;
    help_top = 0;
    help_sig = help_state_sig();
    help_due = 2;
    lcd_ovl = OVL_CARD;
    ovl_changed();
}

/* HOME (or HOME + SAVE on the quick start): the card goes, the page is drawn whole again; a boot message held back
 * shows now */
static void help_close(void)
{
    if (!help_on)
        return;
    help_on = 0;
    help_ask_turn = 0;
    help_ask_pal = PAL_NONE;
    help_due = 0;
    lcd_ovl = 0;
    ovl_changed();
    if (help_msg) {
        msg_prepare(help_msg, help_msg_ms);         /* panel_draw's full redraw puts it in the bar */
        help_msg = 0;
    }
}

/* Save changes? (#1931): a patch change made on the panel (PRESET in the menu, HOME + PRESET: panel.c patch_turn; a
 * palette tap: pal_ui.c pal_tap) asks first while the running patch has changes that are not saved. Never in sandbox
 * mode or under the editor's Live (the editor's patch, D-580), never for a program change (main.c loads it as
 * before), and never with GLO > SYSTEM > PANEL > ASK TO SAVE OFF (D-908: the patch loads, its changes dropped).
 * ask_open: the card, holding back PRESET's clicks d or palette position pos (PAL_NONE) */
static int ask_first(void) { return m1_edited && !cfg.ask_off && !sb_on && !editor_live(); }
static void ask_open(int32_t d, uint32_t pos)
{
    help_open(HELP_ASK);
    help_ask_turn = (int8_t)(d > 127 ? 127 : d < -127 ? -127 : d);
    help_ask_pal = (uint8_t)pos;
}

/* the sheet follows the state (D-245): another state, device, tab, track or patch draws its rows again, from the top
 * when the state itself changed. From panel_draw, every pass */
static void help_follow(void)
{
    uint32_t s;
    if (help_on != HELP_SHEET)
        return;
    s = help_state_sig();
    if (s == help_sig)
        return;
    if ((s & 15u) != (help_sig & 15u))
        help_top = 0;
    help_sig = s;
    help_due = help_due ? help_due : 1u;
}

/* the knobs on the sheet. MODERN (D-1950): ALGO a page a click, from a tab's last page on into the other tab's first
 * (back: its last), round; SELECT the other tab, its first page. CLASSIC: SELECT whole rows, as far as the last row; ALGO
 * the other tab */
static __attribute__((noinline)) void help_knobs_turn(int32_t select, int32_t algo)   /* (not inlined: #1452) */
{
    if (help_on != HELP_SHEET || (!select && !algo))   /* (every pass comes here: the rows are asked only for a turn, as
                                                       * their conditions read the factory region and the preset store) */
        return;
    if (ctl_modern) {
        uint32_t n;
        if (select & 1) {
            help_tab ^= 1u;
            help_top = 0;
            help_due = help_due ? help_due : 1u;
        }
        n = help_lines(help_tab);
        for (; algo; algo += algo > 0 ? -1 : 1) {
            if (algo > 0 ? help_top + HC_MVIS < n : help_top != 0u)
                help_top = (uint8_t)(algo > 0 ? help_top + HC_MVIS : help_top - HC_MVIS);
            else {
                help_tab ^= 1u;
                n = help_lines(help_tab);
                help_top = (uint8_t)(algo > 0 || !n ? 0u : (n - 1u) / HC_MVIS * HC_MVIS);
            }
            help_due = help_due ? help_due : 1u;
        }
        return;
    }
    if (algo && (algo > 0) != (help_tab != 0)) {     /* right: EVERYWHERE, left: the state's tab */
        help_tab = (uint8_t)(algo > 0);
        help_top = 0;
        help_due = help_due ? help_due : 1u;
    }
    if (select) {
        uint32_t n = help_lines(help_tab), max = n > HC_VIS ? n - HC_VIS : 0u;
        int32_t t = (int32_t)help_top + select;
        t = t < 0 ? 0 : t > (int32_t)max ? (int32_t)max : t;
        if ((uint32_t)t != help_top) {
            help_top = (uint8_t)t;
            help_due = help_due ? help_due : 1u;
        }
    }
}

/* ---- SEQ's sidebar (D-1486, D-1489; the CLASSIC layout's alone, D-1912: MODERN's SEQ shows its held layer, held_ui.c):
 * SEQ held alone a moment lists what SEQ held + another control does where the FM-1 is: each row of the controls table held with SEQ that works in the state, its condition holding (controls.h SIDE_*),
 * the control in ink and its word in grey. It stands along the right edge as HOME's palette does (pal_ui.c, D-942:
 * lcd_ovl.h OVL_SIDE), the page beside it plain and the header whole, so a combination's result shows in the bar and on
 * the page while it stays. It stays while SEQ is held, through the combinations, and follows the state; SEQ's release
 * closes it and still does SEQ's own job when no combination was used. Not under a card or the palette, not in sandbox
 * mode. panel.c: seq_side_poll from panel_status, seq_side_close at SEQ's release, seq_side_draw from panel_draw_now */
#define SS_VIEW_MS 600u                             /* SEQ held alone this long (as PLAY's and REC's hints: panel.c PLAY_HINT_MS) */
#define SS_W (240u - OVL_SX)                        /* its width: 96 px */
#define SS_TITLE 16u                                /* the title band, SEQ HELD + */
#define SS_PITCH 16u                                /* a row's pitch: closer when they are many, 12 px at least (SIDE_MAX rows) */
#define SS_TX 6u                                    /* the text's x, after the 2 px edge (controls-h.ts SIDE_ROOM: 88 px of room) */
static uint8_t seq_side;                            /* the sidebar shows */
static uint8_t seq_side_due;                        /* .. to draw */
static uint32_t seq_side_sig;                       /* what it shows: bit i the row SIDE_*[i], the state from bit 27 */
static uint32_t seq_down_ms;                        /* fm1_ms of SEQ's press (panel.c panel_edges) */

/* the rows that apply now into it (SIDE_MAX bytes), how many; *sig: which, and the state */
static uint32_t seq_side_rows(uint8_t *it, uint32_t *sig)
{
    uint32_t s = help_state(), n = 0, c, m = 0;
    const uint8_t *t;
    for (t = SIDE_TAB[s]; *t != CTL_END && n < SIDE_MAX; t++) {
        c = SIDE_COND[*t];
        if ((c & 127u) && !HC_FN[c & 127u]() == !(c >> 7))
            continue;
        it[n++] = *t;
        m |= 1u << *t;
    }
    *sig = m | s << 27;
    return n;
}

/* the sidebar, a scanline at a time: a 2 px sky edge, the title on sky, the rows on the panel colour */
static void seq_side_draw(void)
{
    uint8_t it[SIDE_MAX];
    uint32_t n = seq_side_rows(it, &seq_side_sig), pitch, y, x, i, top = OVL_SY0 + SS_TITLE + 2u, sp = text_w(&FONT_S, " ", -1);
    seq_side_due = 0;
    if (!seq_side)
        return;
    pitch = n ? (OVL_SY1 - top - 2u) / n : SS_PITCH;
    pitch = pitch > SS_PITCH ? SS_PITCH : pitch;
    lcd_ovl_self = 1;
    for (y = OVL_SY0; y < OVL_SY1; y++) {
        uint16_t *row = lcd_line, bg = y < OVL_SY0 + SS_TITLE ? P_SKY : P_PANEL;
        for (x = 0; x < SS_W; x++)
            row[x] = bg;
        row[0] = row[1] = P_SKY;
        text_at(row, SS_W, &FONT_S, y, OVL_SY0 + 1u + FONT_S.base, MSG_SEQ_HELD, SS_TX, P_NIGHT);
        for (i = 0; i < n; i++) {
            uint32_t base = top + i * pitch + FONT_S.base;
            if (y + FONT_S.base < base || y + FONT_S.base >= base + FONT_S.h)
                continue;
            const char *key = custom_label(SIDE_KEY[it[i]], custom_flags() & CUSTOM_RESIZE, 0);
            text_at(row, SS_W, &FONT_S, y, base, key, SS_TX, P_INK);
            text_at(row, SS_W, &FONT_S, y, base, SIDE_WORD[it[i]], SS_TX + text_w(&FONT_S, key, -1) + sp, P_DIM);
        }
        lcd_line_out(OVL_SX, y, SS_W);
    }
    lcd_ovl_self = 0;
}

/* the sidebar opens beside the page (drawn again whole, its bars narrowed) / closes (the page whole) */
static void seq_side_open(void)
{
    seq_side = 1;
    seq_side_due = 1;
    lcd_ovl = OVL_SIDE;
    bar_w = BAR_W_SIDE;
    ovl_changed();
}
static void seq_side_close(void)
{
    if (!seq_side)
        return;
    seq_side = 0;
    seq_side_due = 0;
    bar_w = BAR_W_FULL;
    if (!help_on)
        lcd_ovl = OVL_NONE;
    ovl_changed();
}

/* every pass (panel.c panel_status). alone: SEQ is the only button held and no combination was used since its press.
 * Open: closes when SEQ is up, a card opened or sandbox mode began; drawn again when the state or a condition changed */
static void seq_side_poll(int alone)
{
    uint8_t it[SIDE_MAX];
    uint32_t sig;
    if (seq_side) {
        if (!(panel_held >> BTN_SEQ & 1u) || help_on || sb_on)
            seq_side_close();
        else if (!seq_side_due && (seq_side_rows(it, &sig), sig != seq_side_sig))
            seq_side_due = 1;
        return;
    }
    if (alone && !lcd_ovl && !help_on && !sb_on && fm1_ms - seq_down_ms >= SS_VIEW_MS && seq_side_rows(it, &sig))
        seq_side_open();
}

/* ---- the FM-1's state for the editor (#549, #554): GUIDE_NOW (proto.c m1_guide_now), and the FM-1 tab's copy of the
 * panel logic the same (fm1_ui.c fm1w_guide), so the two can be compared byte for byte:
 *   0 the state (HS_*)            1 the page (ui.c page)         2 flags: bit0 step record, bit1 a live take (the keys are
 *   the armed track's keyboard), bit2 REC records, bit3 sandbox mode, bit4 the controls sheet shows, bit5 the quick start
 *   shows, bit6 the sheet's EVERYWHERE tab, bit7 a step's white key held
 *   3 the device in focus          4 its page                     5 the SEQ page's track (among the Steps modules)
 *   6 the menu's place as an editor before the areas reads it (MENU_TAB_OLD)    7..8 the buttons held (matrix ids, LE)
 *   9..10 the rows' conditions that hold (LE; bit c: controls.h HC_FN[c], c = 1.. as controls.ts CONDITIONS from 1)
 *   11 the sheet's first row shown 12 the keys' octave (i8)       13 step record's cursor (a step of the pattern)
 *   14 the conditions' bits 16..23 (#1067: CONDITIONS from 16, `learning`; an editor before it reads the first 14 bytes)
 *   15 the menu's page (MENU_PG_WIRE, #1861; an editor before it reads the first 15 bytes, and takes an older FM-1's byte 6
 *   from a GUIDE_NOW without it: protocol.ts parseGuideNow)
 * The conditions are asked only with `conds` (they read the preset store): GUIDE_NOW asks them when anything else changed */
#define GUIDE_BYTES 16u
/* byte 6 for an editor before the areas (#1861): the old tab holding the page's first row (MIDI 0, PANEL 1, SYSTEM 2, EQ 3,
 * INFO 4, GUIDE 5; bit 7 its second page, bit 6 with it the third, bit 5 with both the fourth), so its copy of the panel
 * logic shows the older menu's nearest page */
static const uint8_t MENU_TAB_OLD[MP_COUNT] = {0x01, 0x81, 0x00, 0x00, 0x00, 0xC0, 0xE0, 0x02, 0x03, 0xC2, 0xC2, 0x81, 0x81,
                                               0x02, 0x04, 0x05};
/* byte 15: the menu's page as the wire numbers it (D-481): append-only, as module type indices, so an editor and an FM-1
 * of different releases agree on every page both know. 0 TIME › TEMPO .. 14 SYSTEM › GUIDE as 1.42 numbered them, then
 * 15 LINK › BT SYNC (1.43, #1836), whatever ui.c's MP_* order (the menu's own, by area) */
static const uint8_t MENU_PG_WIRE[MP_COUNT] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 11, 12, 13, 14};
static void guide_state(uint8_t *p, int conds)
{
    uint32_t c, hc = 0;
    if (conds)
        for (c = 1; c < HC_COUNT; c++)
            hc |= (uint32_t)(HC_FN[c]() != 0) << c;
    p[0] = (uint8_t)help_state();
    p[1] = page;
    p[2] = (uint8_t)((sr_on ? 1u : 0u) | (seq_kbd() ? 2u : 0u) | (seq_rec ? 4u : 0u) | (sb_on ? 8u : 0u)
         | (help_on == HELP_SHEET ? 16u : 0u) | (help_on == HELP_QUICK ? 32u : 0u) | (help_tab ? 64u : 0u) | (seq_held >= 0 ? 128u : 0u));
    p[3] = (uint8_t)pg_cur_dev;
    p[4] = (uint8_t)pg_cur_page;
    p[5] = seq_trk;
    p[6] = MENU_TAB_OLD[menu_pg];
    p[7] = (uint8_t)panel_held;
    p[8] = (uint8_t)((panel_held >> 8) & 0x3Fu);
    p[9] = (uint8_t)hc;
    p[10] = (uint8_t)(hc >> 8);
    p[11] = help_top;
    p[12] = (uint8_t)(int8_t)octave;
    p[13] = sr_k;
    p[14] = (uint8_t)(hc >> 16);
    p[15] = MENU_PG_WIRE[menu_pg];
}

/* does state g, read without its conditions (guide_state's conds 0), differ from `last`, a whole GUIDE_NOW, in anything
 * but the conditions (bytes 9, 10 and 14)? main.c guide_poll asks the conditions only when it does: a byte left out of
 * this compare that a pass without them reads as 0 would send a GUIDE_NOW on every pass while a condition there holds */
static int guide_changed(const uint8_t *g, const uint8_t *last)
{
    uint32_t i;
    for (i = 0; i < GUIDE_BYTES; i++)
        if (i != 9u && i != 10u && i != 14u && g[i] != last[i])
            return 1;
    return 0;
}
