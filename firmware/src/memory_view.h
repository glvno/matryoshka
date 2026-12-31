/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* SOUND > MEMORY (menu.c): the audio memory still free, then every module that holds some (engine.h eng_line_bytes) or
 * whose memory was given back while it is off (eng_line_parked), the largest first. A row says what the module takes, its
 * track and what makes it take less. K1..K4 pick a row, FX opens its device page (panel.c fx_button). The list is read from
 * the engine as it is drawn: nothing is kept but the row picked. */
#define MEM_VIS 4u
#define MEM_Y (LK_HH + 25u)
#define MEM_PITCH 40u
static uint8_t mem_at;                              /* the row picked */

/* the row after key (~0u: the first), 0 at the end: bytes << 9 | 511 - module, so equal sizes stay in module order */
static uint32_t mem_key(uint32_t m)
{
    uint32_t b = eng_line_bytes(m);
    return b || eng_line_parked(m) ? b << 9 | (511u - m) : 0;
}
static uint32_t mem_next(uint32_t key)
{
    uint32_t m, best = 0;
    for (m = 0; m < (uint32_t)eng_nmodules(); m++) {
        uint32_t k = mem_key(m);
        if (k < key && k > best)
            best = k;
    }
    return best;
}
#define MEM_MOD(key) (511u - ((key) & 511u))
_Static_assert(ENG_MAX_MODULES < 512u, "mem_next's keys hold a module");

/* The parameter FX looks for and how to save memory with or without that row. For equal delays FX opens DL. */
typedef struct {
    uint8_t par;
    char panel[15], editor[15];
} mem_setting_t;
static const mem_setting_t *mem_setting(uint32_t m, int t)
{
    static const mem_setting_t delay = {DELAY_P_TIME, "LOWER TIME MAX", "LENGTH: EDITOR"};
    static const mem_setting_t dl = {STUTIL_P_DL, "LOWER + FIT DL", "DL: EDITOR"};
    static const mem_setting_t dr = {STUTIL_P_DR, "LOWER + FIT DR", "DR: EDITOR"};
    static const mem_setting_t both = {STUTIL_P_DL, "FIT DL + DR", "DL+DR: EDITOR"};
    if (t == T_STUTIL) {
        int32_t l = eng_get_param(m, STUTIL_P_DL), r = eng_get_param(m, STUTIL_P_DR);
        return r > l ? &dr : r < l ? &dl : &both;
    }
    return t == T_DELAY ? &delay : 0;
}

/* the device module m is in (-1 none) */
static int mem_dev(uint32_t m)
{
    uint32_t d, k;
    pages_ensure();
    for (d = 0; d < pg_ndev; d++) {
        if (pg_dev[d].module == (int)m)
            return (int)d;
        for (k = 0; k < pg_dev[d].nmem; k++)
            if (pg_mem(d, k) == m)
                return (int)d;
    }
    return -1;
}

/* the first page setting m's parameter, alone or with others (a stereo pair on one row), ~0u if none */
static uint32_t mem_page(int d, uint32_t m, uint32_t par)
{
    uint32_t i, k, j;
    if (d < 0)
        return ~0u;
    for (i = 0; i < pg_dev[d].npg; i++) {
        const ppage_t *p = &pg_page[pg_dev[d].pg0 + i];
        for (k = 0; k < p->nrows; k++) {
            const uint8_t *x;
            if (p->mod[k] == m && p->par[k] == par)
                return i;
            x = row_more(p, k);
            for (j = x ? *x : 0u; j; j--, x += 2)
                if (x[1] == m && x[2] == par)
                    return i;
        }
    }
    return ~0u;
}

/* device d's track (1..), 0: none or several */
static int mem_track(int d)
{
#ifdef MT_CONTROLS
    uint32_t t;
    if (d >= 0 && mt_owner[d] < pg_ndev) {
        int mod = pg_track_mod(mt_owner[d]);
        for (t = 0; t < (uint32_t)eng_steps_count(); t++)
            if (eng_steps_module(t) == mod)
                return mt_key_of(t) + 1;
    }
#else
    (void)d;
#endif
    return 0;
}

#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
static int memory_track(unsigned m) { return mem_track(mem_dev(m)); }
#endif

/* Skip n rows, stopping on the last (before the first: ~0u). */
static uint32_t mem_skip(uint32_t n)
{
    uint32_t key = ~0u, next;
    while (n-- && (next = mem_next(key)) != 0u)
        key = next;
    return key;
}

/* the row picked: its device and page, 0 when there is none */
static int mem_target(uint32_t *d, uint32_t *g)
{
    uint32_t key = mem_skip(mem_at + 1u), m = MEM_MOD(key);
    int at;
    const mem_setting_t *s;
    if (key == ~0u || (at = mem_dev(m)) < 0)
        return 0;
    *d = (uint32_t)at;
    s = mem_setting(m, eng_type(m));
    *g = s ? mem_page(at, m, s->par) : ~0u;
    if (*g == ~0u)
        *g = 0;                                     /* no such row: the device's first page */
    return 1;
}

/* What makes module m, of device d (-1 none), take less. An effect turned off gives its memory back when a load needs
 * it; one parked so comes back when a load has room. An effect inside an instrument has no switch here. */
static const char *mem_how(uint32_t m, int d, int t)
{
    const mem_setting_t *s = mem_setting(m, t);
    uint32_t e;
    int g;
    if (s) {
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        if (ctl_modern && mem_page(d, m, s->par) != ~0u) return s->panel;
#endif
        return s->editor;
    }
    g = eng_module_group(m);
    if (g)
        return eng_poly_get((uint32_t)g - 1u, ENG_POLY_PARTS) > 1 ? "LOWER VOICES" : "REMOVE";
    if (!DEF_EFFECT(t))
        return "REMOVE";
    if (eng_bypass(m))
        return "FREED IF NEEDED";
    e = d < 0 ? UINT32_MAX : fx_sel_at((uint32_t)d, &pg_page[pg_dev[d].pg0]);
    return e != UINT32_MAX && fx_switchable(e) ? "TURN OFF" : "OFF IN EDITOR";
}

static void mem_kb(char *p, uint32_t b)
{
    put0(put_hundredths(p, (int32_t)(b * 25u / 256u), 1), " KB");
}

static void memory_draw(void)
{
    uint32_t key, n = 0, i, top, free = eng_line_free();
    char b[32], *p;
    for (i = 0; i < (uint32_t)eng_nmodules(); i++)
        n += mem_key(i) != 0u;
    if (mem_at >= n)
        mem_at = n ? (uint8_t)(n - 1u) : 0;
    top = mem_at < MEM_VIS ? 0u : mem_at + 1u - MEM_VIS;
    if (free < 1024u)
        put0(put_int(b, (int32_t)free), " B");
    else
        mem_kb(b, free);
    text_bc(&FONT_M, 14, LK_HH + 4u, n ? "FREE" : "FREE, NONE USED", C_DIM, C_BG, 126, TA_LEFT);
    text_bc(&FONT_M, 140, LK_HH + 4u, b, C_FG, C_BG, 86, TA_RIGHT);
    key = mem_skip(top);
    for (i = 0; i < MEM_VIS; i++) {
        uint32_t y = MEM_Y + i * MEM_PITCH, m;
        uint16_t bg = top + i == mem_at && n ? C_TRACK : C_BG;
        int d, t, track, parked;
        const char *name;
        lcd_fill(6, y, 224, MEM_PITCH - 1u, bg);
        if (top + i >= n)
            continue;
        key = mem_next(key);
        m = MEM_MOD(key);
        d = mem_dev(m);
        t = eng_type(m);
        name = def_name(&DEFS[t]);
        if (d >= 0)
            caps(b, pg_dev[d].name, pg_dev[d].nlen, 14);
        text_bc(&FONT_M, 14, y + 2u, d < 0 ? name : b, C_FG, bg, 116, TA_LEFT);
        parked = !(key >> 9);
        if (!parked)
            mem_kb(eng_bypass(m) ? put(b, "OFF ") : b, key >> 9);
        text_bc(&FONT_M, 130, y + 2u, parked ? "PARKED" : b, C_FG, bg, 96, TA_RIGHT);
        track = mem_track(d);
        p = track ? put(put_int(put(b, "TRACK "), track), " ") : put(b, "SHARED ");
        put0(p, name);
        text_bc(&FONT_S, 14, y + 22u, b, C_DIM, bg, 116, TA_LEFT);
        text_bc(&FONT_S, 130, y + 22u, parked ? "NEEDS ROOM" : mem_how(m, d, t), C_ACC, bg, 96, TA_RIGHT);
    }
    scroll_bar(MEM_Y, MEM_VIS * MEM_PITCH - 1u, top, MEM_VIS, n);
}
