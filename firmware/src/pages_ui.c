/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* Device pages: the FM-1 as a player of the patch's devices (web/src/pages.ts). Every top-level module or assembly of the
 * editor's canvas is a device; its card's rows, four to a page, are what K1..K4 turn. SELECT steps the devices, ALGO the
 * pages of one; the patch binary lists them (patchbin.ts, the device pages section: pages_at). A plain
 * module's pages are made here: its parameters in order, four to a page, named as in defs.h.
 *
 * The screen (the owner's design of 2026-10-24; the numbers are the look constants, LK_*, below "drawing"; Barlow
 * Condensed, font_bc.c):
 *   y   0  the header (LK_HH): three sections, the device | its page group | the group's pages, each of the first two
 *          ending in a point; the names with a dash per device (the current gold) and per group (the current sky), the
 *          third a stack of bars, one per page of the group (the current mist)
 *   y  40  K1..K4: four full-width bars, each tinted in its knob's hue: an accent tab, the row's name, its value and unit
 *          right, the fill to the base value edged in the hue, an ivory tick where modulation has it; an empty slot where
 *          the page has no row. A knob turned moves its own bar in place: the slider and the number (#298)
 *   y 211  the hint line (LK_HINT): what PRESET turns here, in the controls table's words (page_hint, D-1487); the bars
 *          end 4 px above it
 *   y 225  the footer (LK_FH, sand): the patch, the tempo, the help hint, the battery
 * SELECT and ALGO redraw the header's sections that changed and the bars; PRESET grows the footer into a toast for a
 * second (the slot's number, the patch's name, a dash per filled slot), drawn first, the page around it; when it goes,
 * only its band is drawn again. A newer click stops a draw, so turning fast redraws only what is needed. */

#include "panel_controls.h"
#include "dev_text.h"                              /* a preset's name as the extras keep it (the editor's deviceText, #1740) */

/* ---- colours (RGB565): web/src/style.css's dark theme (P_NIGHT and the knobs' P_CORAL .. P_SAND, KNOB_HUE: font_bc.c) */
#define P_STRIP 0x08A2u
#define P_PANEL 0x2145u
#define P_TRACK 0x31E7u
#define P_INK 0xFFBDu
#define P_DIM 0x9CF2u
#define P_FAINT 0x6B6Du
#define P_LILAC 0xC55Bu
#define P_SKY 0x9DFCu
#define P_REDC 0xE249u

/* ---- the model, read from the running patch's binary (in the pool on the device: modular.c UI_POOL) */
#ifndef UI_POOL
#define UI_POOL
#endif
#define PG_DEVS 32u
#define PG_PAGES 160u
#define PG_ROWS 4u
typedef struct {
    const char *name;
    uint8_t nlen, pg0, npg;
    uint8_t last;                                       /* MODERN: this track's last instrument page in pg_page, 0xFF none */
    int16_t module;                                     /* >= 0: a plain module */
    uint8_t bin, track;                                 /* its index in the binary's device list; the device that drives it (0xFF none) */
    uint32_t structure;                                 /* format 34's extras: an assembly's structure (0 none) */
    const uint8_t *rows;                                /* its card rows in canonical order (module, parameter byte) pairs */
    uint8_t nrows, nmem, unreached;                     /* unreached: an engine no keys cable reaches (ENG_KEYS_UNREACHED, #215; ENG_KEYS_UNREACHED_TRACK, #633) */
    uint8_t mrun;                                       /* mem is one run (ENG_MEMBER_RUN): its first module, the rest follow it */
    const uint8_t *mem;                                 /* the modules it is made of (#191: arming it arms them; pg_mem) */
} pdev_t;
enum { PG_PLAIN, PG_CARD, PG_TRACKS };
typedef struct {
    const char *name;
    uint8_t nlen, part, parts, display, nrows;          /* display: 1 + the envelope module drawn above, 0 none */
    uint8_t mod[PG_ROWS], par[PG_ROWS], kind;
    union {
        uint16_t rows;                                  /* PG_CARD: first row relative to the device pages section */
        uint16_t voice;                                 /* PG_PLAIN: DX7 module for all its voice rows */
    };
} ppage_t;

/* Keep the bindings of every page for searches and locks. Only the page being
 * shown needs its labels and extras decoded; all four bars share that read. */
static uint32_t pg_section;                            /* actual start even when pg_built_at marks a pending reread */
typedef struct {
    const ppage_t *page;
    const char *lab[PG_ROWS];
    uint8_t llen[PG_ROWS];
    const uint8_t *extra[PG_ROWS];
} pg_detail_t;
static pg_detail_t pg_detail;
static const pg_detail_t *page_detail(const ppage_t *pg);
typedef struct {
    uint16_t pat_id, song_n;                    /* PATTERN: its entry (0 none); SONG: its entries (0 with no song) */
    uint8_t song_index, has_song;               /* SONG: the song (0-based), the record has one */
    uint32_t song[ENG_SONG_LEN];                /* an entry: pattern | shift << 8 | stored id << 16 (0: not carried) */
} dp_ptrs_t;
#ifdef MT_CONTROLS
/* One local focus beyond the binary's device indices. No patch slot or pg_page
 * entry: the mixer has bars, but no parameters for MIDI learn, CCs or locks. */
#define MT_MIXER PG_DEVS
#ifdef MT_USER_SOURCES
/* Track changes and linked saves run synchronously, outside preset browsing.
 * Keep the current preset names and dirty baselines alive, but lend the
 * derived device/page lists and the last preset decode to the transaction.
 * ps_vbuf stays separate: the track writer needs it to assemble cards. */
#define PR_MAX 255u
static union {
    struct {
        ppage_t pages[PG_PAGES];
        pdev_t devices[PG_DEVS + 1u];
        char tracks[PG_DEVS][9];
        uint16_t presets[PR_MAX];
        int32_t values[PS_MAXV];
        dp_ptrs_t pointers;
        uint8_t members[256];
    } view;
    uint8_t transaction[M1_PATCH_MAX];
} pg_cache UI_POOL;
#define pg_dev pg_cache.view.devices
#define pg_page pg_cache.view.pages
#define pg_tname pg_cache.view.tracks
#define pr_list pg_cache.view.presets
#define pr_vals pg_cache.view.values
#define dp_ptr_new pg_cache.view.pointers
#define dp_mem pg_cache.view.members
#else
static pdev_t pg_dev[PG_DEVS + 1u] UI_POOL;
#endif
static void mt_mix_set(unsigned ordinal, unsigned percent);
static int mt_recording_now(void);
static int learn_live(void);
#else
static pdev_t pg_dev[PG_DEVS] UI_POOL;
#endif
/* the k-th module device d is made of (k < nmem) */
static uint32_t pg_mem(uint32_t d, uint32_t k) { return eng_member_id(pg_dev[d].mem, 0, pg_dev[d].mrun, k); }
/* the Steps track device d is (#196), -1 none: a track's own device, or a card with the track inside, which the device
 * extras name as its own driver (#1202 K2: the kits' DRUMS) */
static int pg_track_mod(uint32_t d)
{
    uint32_t k;
    if (pg_dev[d].module >= 0)
        return eng_type((uint32_t)pg_dev[d].module) == T_STEPS ? pg_dev[d].module : -1;
    if (pg_dev[d].track == d)
        for (k = 0; k < pg_dev[d].nmem; k++)
            if (eng_type(pg_mem(d, k)) == T_STEPS)
                return (int)pg_mem(d, k);
    return -1;
}
#ifndef MT_USER_SOURCES
static char pg_tname[PG_DEVS][9] UI_POOL;              /* a Steps track's name, for its device (m1_track_name: 8 characters) */
static ppage_t pg_page[PG_PAGES] UI_POOL;
#endif
static char pg_pname[PG_DEVS][17] UI_POOL;             /* the preset each device was set to (#194; read from the extras for a new patch) */
/* pages_extras clears every active entry on a fresh patch, including the first after boot.
 * A zero namespace means infer the saved name from its values. */
static uint32_t pg_pstructure[PG_DEVS] ENG_NOINIT;
static uint32_t pg_ndev, pg_npage, pg_built_gen = 0xFFFFFFFFu, pg_built_at;
static uint8_t pg_built_ver;                            /* the binary's format then */
static uint32_t pg_cur_dev, pg_cur_page;                /* the focus: the device and its page K1..K4 turn */
static uint8_t home_count, home_index, home_mod;        /* HOME held on STEPS: the armed devices, this one's index and driver */
static int home_view(void) { return ctl_modern && home_count; }
static uint8_t pg_strip_dirty = 1;                      /* the header needs a redraw (the focus moved) */
static uint8_t pg_row_dirty;                            /* K1..K4 turned these rows: redrawn where they changed (#298) */
static struct {
    uint16_t base, live, vx;                            /* as the bar was drawn: its fill's end, live tick, value's x */
    uint32_t txt, name;                                 /* its value and unit, its name and whether the page has the row (text_hash) */
    uint8_t h, ok;                                      /* its height; ok: known */
} pg_drawn[4];
static uint8_t pg_algo_due;                             /* SELECT, ALGO or PRESET moved: the page they reached is still to be
                                                         * drawn (pages_staged), in passes a newer click stops */
static int (*pages_waiting)(void);                      /* main.c: an encoder's step waits (a draw gives way to it) */
/* PRESET turned (#170): the next patch's name in its toast; asked before the load (pg_patch_ask, at pg_patch_ask_ms),
 * started when the new patch's pages are built */
static uint32_t pg_patch_ask_ms;
static uint8_t pg_patch_ask;
static uint32_t pages_sounds(void);
static void toast_start(void);
static void toast_end(void);
/* a Page button's list on K1..K4 (#117): its button (-1: none), the step showing, whether a hold peeks at its first page */
static int8_t pg_list_btn = -1;
static uint8_t pg_list_step, pg_list_peek;
static int seq_lock_value(uint32_t m, uint32_t j, int32_t *v);   /* seq_ui.c: the lock view's held step locks the row (*v its value) */

static void m1_track_name(uint32_t mod, char *out);     /* proto.c: a Steps track's name ("" none) */
static void m1_param_now(uint32_t mod, uint32_t par, int32_t v);   /* proto.c: a row turned here (the editor follows) */
static void m1_focus_now(uint32_t dev, uint32_t page);           /* proto.c: the selected FX row's device page */
static void m1_patch_param(uint32_t mod, uint32_t par, int32_t v); /* proto.c: the running binary follows */
static void m1_patch_bypass(uint32_t mod, int on);
static int poly_row_set(uint32_t mod, uint32_t field, int32_t v); /* main.c: a poly group's setting */
static void m1_preset_stored(uint32_t structure, const char *name);   /* proto.c: a preset stored here (#195) */
static void m1_arms_now(eng_mset_t mask);                       /* proto.c: the armed modules changed here (#191) */
static void *m1_glide_area(void);                      /* main.c: a preset load's glide area (bank_buf), 0 while it is held */
static const uint8_t *pages_src(uint32_t *len);         /* the running patch's binary (proto.c m1_cur; the preview's) */
static uint32_t pages_gen(void);                        /* changes when another patch becomes current */
static uint32_t pages_capacity(void);                 /* writable native patch bytes, not preset-store capacity */
static uint8_t *drw_buf(uint32_t *cap);                 /* drawer.c: the buffer a rebuilt patch is made in (main.c bank_buf,
                                                         * a waiting palette switch called off), 0 none */
static void drw_switch(uint32_t len);                   /* drawer.c: drw_buf's patch (len bytes) becomes the running one on the
                                                         * bar with the palette's fades, then drw_commit (main.c) */
static void m1_drawer_now(uint32_t dev, uint32_t key, const char *name);   /* proto.c: EFFECTS DRAWER_NOW, the editor told */
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
static void line_apply(const uint8_t *mods, unsigned n, int ms, int enable);
#endif

/* where the device pages section starts in (p, len), 0 if there is none (engine.c eng_section_at, on any binary) */
static uint32_t pages_at(const uint8_t *p, uint32_t len)
{
    uint32_t at;
    if (len < 8u || !(p[6] & 32u) || !(at = eng_section_at(p, len, ENG_SEC_DEVICES)))
        return 0;
    return at < len ? at : 0;
}

/* bit 7 of a row's parameter byte: a setting of the poly group of that Part (patchbin.ts POLY_ROW_PARAMS): the voices,
 * assign, legato, priority, unison, steal, stack */
#define POLY_ROW 0x80u
#define POLY_FIELDS ENG_NPOLY
#define VOICE_ROW 0xFEu                                 /* a DX7 voice row's module byte (no module: ENG_MAX_MODULES is 254;
                                                         * dx7_page) */
static int row_ok(uint32_t m, uint32_t par)
{
    if (par & POLY_ROW)
        return eng_type(m) == T_PART && (par & 0x7Fu) < POLY_FIELDS && eng_module_group(m) > 0;
    return eng_type(m) >= 0 && par < DEFS[eng_type(m)].npar;
}

/* a poly row's value (an integer) and its largest */
static int32_t poly_value(uint32_t m, uint32_t f)
{
    uint32_t g = (uint32_t)eng_module_group(m) - 1u;
    return eng_poly_get(g, f);
}
static int32_t poly_max(uint32_t f) { return f == 0u || f == ENG_POLY_STACK ? ENG_MAX_PARTS : f == ENG_POLY_STEAL ? 1 : f == 1u ? 3 : 2; }

static const ppage_t *pages_now(void);
static void caps(char *out, const char *s, uint32_t n, uint32_t max);
static uint32_t snd_name(char *out, const font_t *f, uint32_t px);   /* N7: the sound's name (below, after the presets) */
static uint32_t dn_label(uint32_t d, char *out);                    /* N7: device d's preset name, its live asterisk */
static int snd_star(void);                                          /* N7: some engine plays other values than its preset */
static uint32_t dn_epoch UI_POOL;                                   /* N7: a preset deleted (ps_seq counts the stores) */
static uint32_t dn_base[PG_DEVS] UI_POOL;                           /* each device's values as loaded or saved (dn_rebase) */
static uint32_t dn_pbase[PG_DEVS] UI_POOL;                          /* each device's selected pattern as loaded or saved (dp_pattern_hash) */
static void dn_rebase(void);

/* a Delay's rate step's k (#659): 1, 2 or 4 samples a line sample */
static int32_t dly_k(uint32_t m)
{
    return 1 << clampi((eng_get_param(m, DELAY_P_RATE) + 32768) >> 16, 0, DELAY_NRATE - 1);
}

/* the longest time a Delay plays from a line of l ms (modules.ts delayReach) */
static int32_t dly_reach(uint32_t m, int32_t l)
{
    l *= dly_k(m);
    return eng_get_param(m, DELAY_P_PINGPONG) >= 32768 ? l / 2 : l;
}

/* a Selector's position row spans the positions in use, 1..count (#358: it never offers one that plays nothing): the
 * top of row j of module m, Q16 (else the parameter's own, DEF_TOP) */
static int32_t row_top(uint32_t m, uint32_t j, const def_t *d)
{
    if (eng_type(m) == T_SELECT && j == SELECT_P_POS)
        return clampi((eng_get_param(m, SELECT_P_COUNT) + 32768) >> 16, 2, (int32_t)(def_pmax(d, j) >> 16)) << 16;
    if (eng_type(m) == T_DELAY && j == DELAY_P_TIME && eng_get_param(m, DELAY_P_SYNC) < 32768) {   /* a free Delay's time: up to
                                                     * its length times its rate's k, half of it with ping-pong (modules.ts delayReach) */
        int32_t l = eng_delay_max(m);                   /* (0: no line while it is off, its saved length) */
        return dly_reach(m, l ? l : clampi((eng_get_param(m, DELAY_P_LENGTH) + 32768) >> 16, DELAY_LENGTH_MIN, DELAY_LENGTH_MAX)) << 16;
    }
    return DEF_TOP(d, j);
}
/* a row set when the patch loads (DEF_FIXED: a Delay's length) does not turn here: the editor sets it */
static int row_fixed(uint32_t m, uint32_t j)
{
    if (eng_type(m) < 0 || !DEF_FIXED((uint32_t)eng_type(m), j))
        return 0;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (ctl_modern) {
        ui_msg(MSG_HOLD_EDIT, 1200);
        return 1;
    }
#endif
    ui_msg(MSG_SET_IN_EDITOR, 1200);
    return 1;
}
/* a row whose parameter came in a later format than the running counted binary's (defs.h def_since: the Harmonizer's INVKEYS,
 * format 68), when the binary cannot be raised to it (engine.h eng_can_raise: a master FX bus before format 66), does not
 * turn here, as SAVE could not keep it (D-1041): the editor writes it (`say`: in the bar) */
static int row_old(uint32_t m, uint32_t j, int say)
{
    uint32_t len;
    const uint8_t *p = pages_src(&len);
    int t = eng_type(m);
    if (t < 0 || !p || len < 8u || j >= DEFS[t].npar)
        return 0;
    if (p[1] >= def_since(&DEFS[t], j) || p[1] < ENG_COUNTED || eng_can_raise(p))
        return 0;
    if (say)
        ui_msg(MSG_OLD_ROW, 1200);
    return 1;
}

/* a row a cable's macro range sets (#1202 K1, eng_set_by) does not turn here: SET BY and the source's name, the bar's 26
 * characters: its device's name when it is a device, else the label of a row of its own (an assembly's PRE-SCALE), else the
 * name of the device it is part of, else its type's */
static int row_set_by(uint32_t m, uint32_t j)
{
    static char t[27];
    const char *s = 0;
    uint32_t d, k, n = 0;
    int src = eng_set_by(m, j);
    if (src < 0)
        return 0;
    for (d = 0; d < pg_ndev && !s; d++)
        if (pg_dev[d].module == src)
            s = pg_dev[d].name, n = pg_dev[d].nlen;
    for (d = 0; d < pg_npage && !s; d++)
        for (k = 0; k < pg_page[d].nrows && !s; k++)
            if (pg_page[d].mod[k] == (uint32_t)src && !(pg_page[d].par[k] & POLY_ROW)) {
                const pg_detail_t *a = page_detail(&pg_page[d]);
                if (a->llen[k])
                    s = a->lab[k], n = a->llen[k];
            }
    for (d = 0; d < pg_ndev && !s; d++)
        for (k = 0; k < pg_dev[d].nmem && !s; k++)
            if (pg_mem(d, k) == (uint32_t)src)
                s = pg_dev[d].name, n = pg_dev[d].nlen;
    if (!s || !n)
        s = def_name(&DEFS[eng_type((uint32_t)src)]), n = str_len(s);
    put(t, "SET BY ");
    caps(t + 7, s, n, sizeof t - 8u);
    ui_msg(t, 1200);
    return 1;
}

/* row k's extras in the running binary (ENG_ROW_MORE), 0 when it has none: u8 n, n (module, parameter), u8 k, k texts */
static const uint8_t *row_more(const ppage_t *pg, uint32_t k)
{
    return pg->kind == PG_CARD && k < pg->nrows && !(pg->par[k] & POLY_ROW) ? page_detail(pg)->extra[k] : 0;
}

/* the top of poly row k of page pg: its own (format 51: the most voices a VOICES row offers, the CPU's limit for the patch,
 * patchbin.ts polyTop) where the binary gives one, else the setting's (poly_max) */
static int32_t poly_top(const ppage_t *pg, uint32_t k)
{
    uint32_t f = pg->par[k] & 0x7Fu;
    const uint8_t *x = f == ENG_POLY_PARTS && pg->kind == PG_CARD ? page_detail(pg)->extra[k] : 0;
    if (x && *x)
        return clampi(*x, 1, poly_max(f));
    return poly_max(f);
}

/* a palette scene's two passes over its devices (#1816, pal_scene_load): DP_PH_ENG the engine alone (the sound, on the bar
 * line), then DP_PH_BIN the running binary alone (m1_cur, what the editor and SAVE read); 0 both at once, as a PRESET turn */
#define DP_PH_ENG 1u
#define DP_PH_BIN 2u
static uint8_t dp_ph;
#ifdef MT_CONTROLS
/* Keep the timing of embedded Steps tracks too, including a card row's further
 * bindings. The same row walker writes the live device and rebuilt drawers. */
static uint8_t dp_tone;
#else
#define dp_tone 0
#endif

/* a preset's dry run (dp_fits): what it would write to the Delay dp_dry_m lands in dp_dry alone, nothing else is written */
static int32_t *dp_dry UI_POOL;
static uint16_t dp_dry_m UI_POOL;
static int dp_dry_take(uint32_t m, uint32_t j, int32_t v)
{
    if (dp_dry && m == dp_dry_m && j <= DELAY_P_HEADS)
        dp_dry[j] = v;
    return dp_dry != 0;
}

/* Further parameters take the same value clipped to each one's own range, including its stretch. */
static __attribute__((noinline)) int32_t row_clip(const def_t *d, uint32_t j, int32_t v)
{
    return clampi(v, def_pmin(d, j), DEF_TOP(d, j));
}

/* a row's further parameters take its value (#357): the engine and the running binary; the editor follows the first and
 * sets the others itself */
static void more_set(const uint8_t *x, int32_t v)
{
    uint32_t i, was;
    for (i = 0; x && i < x[0]; i++) {
        uint32_t m = x[1u + 2u * i], j = x[2u + 2u * i];
        int t;
        if (m >= (uint32_t)eng_nmodules() || (t = eng_type(m)) < 0 || j >= DEFS[t].npar || (dp_tone && t == T_STEPS))
            continue;
        int32_t value = row_clip(&DEFS[t], j, v);
        if (dp_dry_take(m, j, value))
            continue;
        if (dp_ph != DP_PH_BIN)
            eng_preset_param(m, j, value);              /* (eng_set_param's, unless a preset loads: #1545) */
        if (dp_ph != DP_PH_ENG) {
            was = pg_built_at;
            m1_patch_param(m, j, value);
            x += (int32_t)(pg_built_at - was);          /* (the binary moved under x: pages_follow) */
        }
    }
}

/* knob k's row was set to v (pages_turn / pages_set_unit returned 0): the parameters it also sets follow */
static void pages_also(uint32_t k, int32_t v)
{
    const ppage_t *pg = pages_now();
    if (pg)
        more_set(row_more(pg, k), v);
}

/* the name row k gives position v (a Selector's, Q16 1..; #358) into out in capitals, 0 when it names none */
static int row_name(const ppage_t *pg, uint32_t k, int32_t v, char *out)
{
    const uint8_t *x = row_more(pg, k), *t, *p;
    const char *s;
    uint32_t n, i, want, len;
    if (!x)
        return 0;
    t = x + 1u + 2u * x[0];
    n = *t++;
    want = (uint32_t)(((v + 32768) >> 16) - 1);
    if (n & ENG_NAMES_BUILT) {                          /* (format 77, rule C: a parameter's first choices, defs.h) */
        const def_t *d = t[0] < N_TYPES && t[1] < DEFS[t[0]].npar ? &DEFS[t[0]] : 0;
        uint32_t c = d && d->pchoice ? d->pchoice[t[1]] : CH_NONE;
        if (c < CH_STORED || want >= (n & 0x7Fu) || want >= def_nchoice(d, t[1]))   /* (a list written by code holds no names) */
            return 0;
        s = def_nth(def_choices(c), want);
        caps(out, s, str_len(s), 12u);
        return 1;
    }
    p = pages_src(&len);
    for (i = 0; i < n; i++) {
        if (i == want) {
            if (!(len = eng_text(p ? eng_text_table(p, pg_section) : 0, t, -1, &s)))
                return 0;
            caps(out, s, len, 12u);
            return 1;
        }
        t += eng_text_size(t, 0);
    }
    return 0;
}

/* ---- a DX7's pages (#1338; pages.ts moduleSections the same, so FOCUS agrees): its six parameters and its voice's values,
 * 13 pages. A voice row is a field of the packed voice (DX7_NDATA bytes, the record's data: proto.c m1_voice_at): VOICE_ROW
 * in its module byte, the field (DXF_*) in its parameter byte, the module in voice. The operator pages show one operator,
 * the one K1 of the first picks (dx7_op; they are named after it, OP 1 .. OP 6): one picker for the six copies of the
 * operator's rows (the owner, 2026-11-27). The algorithm is a number; the editor draws the diagram */
static uint8_t *m1_voice_at(uint32_t mod);              /* proto.c: module mod's voice in the running binary, 0 none */
static void m1_voice_edited(uint32_t mod);              /* proto.c: it changed here: the engine's copies, SAVE, VOICE_NOW */
enum { DXF_OP, DXF_OUT, DXF_COARSE, DXF_FINE, DXF_MODE, DXF_DETUNE, DXF_VEL, DXF_AMS, DXF_R1, DXF_L1 = DXF_R1 + 4,
       DXF_BP = DXF_L1 + 4, DXF_LD, DXF_RD, DXF_LC, DXF_RC, DXF_RS, DXF_ALG, DXF_FB, DXF_PR1, DXF_PL1 = DXF_PR1 + 4,
       DXF_WAVE = DXF_PL1 + 4, DXF_SPEED, DXF_DELAY, DXF_SYNC, DXF_PMD, DXF_AMD, DXF_PMS, DXF_OKS, DXF_TRANS, DXF_N };
enum { DXK_NUM, DXK_OP, DXK_COARSE, DXK_MODE, DXK_DETUNE, DXK_NOTE, DXK_CURVE, DXK_ALG, DXK_WAVE, DXK_ONOFF, DXK_TRANS };
#define DXG 0x80u                                       /* a byte of the voice's own (102..117), not the operator's 17 */
#define DXB(sh, w) ((sh) | (w) << 3)
#define DX7_NPAGES 13u
/* each field: its byte (in the picked operator's 17, operator 6 first; DXG: in the voice), bits (shift | width << 3), its
 * top, its display (dx7_show) */
static const uint8_t DX7_FIELD[DXF_N][4] = {
    {0, 0, 5, DXK_OP}, {14, DXB(0, 7), 99, DXK_NUM}, {15, DXB(1, 5), 31, DXK_COARSE}, {16, DXB(0, 7), 99, DXK_NUM},
    {15, DXB(0, 1), 1, DXK_MODE}, {12, DXB(3, 4), 14, DXK_DETUNE}, {13, DXB(2, 3), 7, DXK_NUM}, {13, DXB(0, 2), 3, DXK_NUM},
    {0, DXB(0, 7), 99, DXK_NUM}, {1, DXB(0, 7), 99, DXK_NUM}, {2, DXB(0, 7), 99, DXK_NUM}, {3, DXB(0, 7), 99, DXK_NUM},
    {4, DXB(0, 7), 99, DXK_NUM}, {5, DXB(0, 7), 99, DXK_NUM}, {6, DXB(0, 7), 99, DXK_NUM}, {7, DXB(0, 7), 99, DXK_NUM},
    {8, DXB(0, 7), 99, DXK_NOTE}, {9, DXB(0, 7), 99, DXK_NUM}, {10, DXB(0, 7), 99, DXK_NUM},
    {11, DXB(0, 2), 3, DXK_CURVE}, {11, DXB(2, 2), 3, DXK_CURVE}, {12, DXB(0, 3), 7, DXK_NUM},
    {DXG | 110u, DXB(0, 5), 31, DXK_ALG}, {DXG | 111u, DXB(0, 3), 7, DXK_NUM},
    {DXG | 102u, DXB(0, 7), 99, DXK_NUM}, {DXG | 103u, DXB(0, 7), 99, DXK_NUM}, {DXG | 104u, DXB(0, 7), 99, DXK_NUM},
    {DXG | 105u, DXB(0, 7), 99, DXK_NUM}, {DXG | 106u, DXB(0, 7), 99, DXK_NUM}, {DXG | 107u, DXB(0, 7), 99, DXK_NUM},
    {DXG | 108u, DXB(0, 7), 99, DXK_NUM}, {DXG | 109u, DXB(0, 7), 99, DXK_NUM},
    {DXG | 116u, DXB(1, 3), 5, DXK_WAVE}, {DXG | 112u, DXB(0, 7), 99, DXK_NUM}, {DXG | 113u, DXB(0, 7), 99, DXK_NUM},
    {DXG | 116u, DXB(0, 1), 1, DXK_ONOFF}, {DXG | 114u, DXB(0, 7), 99, DXK_NUM}, {DXG | 115u, DXB(0, 7), 99, DXK_NUM},
    {DXG | 116u, DXB(4, 3), 7, DXK_NUM}, {DXG | 111u, DXB(3, 1), 1, DXK_ONOFF}, {DXG | 117u, DXB(0, 7), 48, DXK_TRANS}};
static const char *const DX7_FNAME[DXF_N] = {"OP", "OUT LEVEL", "COARSE", "FINE", "MODE", "DETUNE", "VELOCITY", "AMS",
    "RATE 1", "RATE 2", "RATE 3", "RATE 4", "LEVEL 1", "LEVEL 2", "LEVEL 3", "LEVEL 4", "BREAK", "L DEPTH", "R DEPTH",
    "L CURVE", "R CURVE", "RATE SCALE", "ALGORITHM", "FEEDBACK", "RATE 1", "RATE 2", "RATE 3", "RATE 4", "LEVEL 1",
    "LEVEL 2", "LEVEL 3", "LEVEL 4", "WAVE", "SPEED", "DELAY", "SYNC", "PMD", "AMD", "PMS", "OSC SYNC", "TRANSPOSE"};
#define DXV(f) (0x40u + (f))                            /* a page's row: below 0x40 a parameter, else a voice field */
static const uint8_t DX7_ROW[DX7_NPAGES][PG_ROWS] = {
    {DX7_P_LEVEL, DX7_P_TUNE, DX7_P_MOD, DX7_P_OPS}, {DX7_P_RANGE, DX7_P_DEST, DXV(DXF_ALG), DXV(DXF_FB)},
    {DXV(DXF_OP), DXV(DXF_OUT), DXV(DXF_COARSE), DXV(DXF_FINE)}, {DXV(DXF_MODE), DXV(DXF_DETUNE), DXV(DXF_VEL), DXV(DXF_AMS)},
    {DXV(DXF_R1), DXV(DXF_R1 + 1), DXV(DXF_R1 + 2), DXV(DXF_R1 + 3)}, {DXV(DXF_L1), DXV(DXF_L1 + 1), DXV(DXF_L1 + 2), DXV(DXF_L1 + 3)},
    {DXV(DXF_BP), DXV(DXF_LD), DXV(DXF_RD), DXV(DXF_LC)}, {DXV(DXF_RC), DXV(DXF_RS), 0xFF, 0xFF},
    {DXV(DXF_PR1), DXV(DXF_PR1 + 1), DXV(DXF_PR1 + 2), DXV(DXF_PR1 + 3)}, {DXV(DXF_PL1), DXV(DXF_PL1 + 1), DXV(DXF_PL1 + 2), DXV(DXF_PL1 + 3)},
    {DXV(DXF_WAVE), DXV(DXF_SPEED), DXV(DXF_DELAY), DXV(DXF_SYNC)}, {DXV(DXF_PMD), DXV(DXF_AMD), DXV(DXF_PMS), DXV(DXF_OKS)},
    {DXV(DXF_TRANS), 0xFF, 0xFF, 0xFF}};
static const uint8_t DX7_SECTION[5] = {2, 6, 2, 2, 1};   /* the device's, the operator's, PITCH EG, LFO, VOICE */
static uint8_t dx7_op;                                  /* the operator the operator pages show, 0..5 (operator 1..6) */
static char dx7_opname[5] = "OP 1";

/* page j of DX7 module m into pg (its name the device's, no rows yet) */
static __attribute__((noinline)) void dx7_page(ppage_t *pg, uint32_t m, uint32_t j)
{
    static const char *const SEC[5] = {0, dx7_opname, "PITCH EG", "LFO", "VOICE"};
    uint32_t s = 0, g = j, r;
    while (g >= DX7_SECTION[s])
        g -= DX7_SECTION[s++];
    if (s) {
        pg->name = SEC[s];
        pg->nlen = (uint8_t)str_len(SEC[s]);
    }
    pg->part = (uint8_t)g;
    pg->parts = DX7_SECTION[s];
    pg->kind = PG_PLAIN;
    pg->voice = (uint16_t)m;
    for (r = 0; r < PG_ROWS && DX7_ROW[j][r] != 0xFFu; r++) {
        uint32_t x = DX7_ROW[j][r], v = x >= 0x40u;
        pg->mod[r] = (uint8_t)(v ? VOICE_ROW : m);
        pg->par[r] = (uint8_t)(v ? x - 0x40u : x);
        pg->nrows++;
    }
}

/* the byte of DX7 module m's voice field f is in (an operator's: the picked operator's), 0 none */
static uint8_t *dx7_byte(uint32_t m, uint32_t f)
{
    uint8_t *v = f != DXF_OP ? m1_voice_at(m) : 0;
    uint32_t at = DX7_FIELD[f][0];
    return v ? v + ((at & DXG) ? at & 0x7Fu : (5u - dx7_op) * 17u + at) : 0;
}
/* field f's value (the picker's: the operator, 0..5) */
static int32_t dx7_get(uint32_t m, uint32_t f)
{
    const uint8_t *b = dx7_byte(m, f);
    uint32_t bits = DX7_FIELD[f][1];
    if (f == DXF_OP)
        return dx7_op;
    return b ? clampi((int32_t)(*b >> (bits & 7u) & ((1u << (bits >> 3)) - 1u)), 0, DX7_FIELD[f][2]) : 0;
}
/* voice row f of module m turned by `clicks` (fast: five steps a click on a row of 32 steps or more): the voice in the
 * running binary, the engine and the editor (m1_voice_edited); the picker picks the operator the next pages show */
static void dx7_turn(uint32_t m, uint32_t f, int32_t clicks, int fast)
{
    uint32_t bits = DX7_FIELD[f][1], sh = bits & 7u, mask = ((1u << (bits >> 3)) - 1u) << sh;
    int32_t was = dx7_get(m, f), v = clampi(was + clicks * (fast && DX7_FIELD[f][2] > 30u ? 5 : 1), 0, DX7_FIELD[f][2]);
    uint8_t *b = dx7_byte(m, f);
    if (f == DXF_OP) {
        dx7_op = (uint8_t)v;
        dx7_opname[3] = (char)('1' + v);
        pg_strip_dirty = 1;                             /* (the header names the operator) */
        return;
    }
    if (!b || v == was)
        return;
    *b = (uint8_t)((*b & ~mask) | ((uint32_t)v << sh & mask));
    m1_voice_edited(m);
}
/* voice row f of module m as its bar shows it, as the DX7 and the editor's card: coarse 0.50 / 1..31 (ratio) or 1, 10,
 * 100, 1000 Hz (fixed), fine 0..99, detune -7..+7, curves, the break point as a note (A-1 .. C8), the LFO's waves, the
 * algorithm 1..32; *base its place over `width` px */
static void dx7_show(uint32_t m, uint32_t f, char *num, char *unit, uint32_t width, uint32_t *base)
{
    static const char *const CURVE[4] = {"-LIN", "-EXP", "+EXP", "+LIN"};
    static const char *const WAVE[6] = {"TRI", "SAW DN", "SAW UP", "SQUARE", "SINE", "S/H"};
    static const char NOTE[] = "C C#D D#E F F#G G#A A#B ";
    int32_t v = dx7_get(m, f);
    char *q = num;
    unit[0] = 0;
    *base = (uint32_t)v * width / DX7_FIELD[f][2];
    switch (DX7_FIELD[f][3]) {
    case DXK_OP:
    case DXK_ALG:
        fmt_int(num, v + 1);
        return;
    case DXK_DETUNE:
    case DXK_TRANS:
        v -= DX7_FIELD[f][3] == DXK_DETUNE ? 7 : 24;
        if (v > 0)
            *q++ = '+';
        fmt_int(q, v);
        if (DX7_FIELD[f][3] == DXK_TRANS)
            put0(unit, "st");
        return;
    case DXK_CURVE:
        put0(num, CURVE[v]);
        return;
    case DXK_WAVE:
        put0(num, WAVE[v]);
        return;
    case DXK_ONOFF:
    case DXK_MODE:
        put0(num, DX7_FIELD[f][3] == DXK_MODE ? (v ? "FIXED" : "RATIO") : v ? "ON" : "OFF");
        return;
    case DXK_NOTE:
        v += 21;
        *q++ = NOTE[2 * (v % 12)];
        if (NOTE[2 * (v % 12) + 1] != ' ')
            *q++ = '#';
        fmt_int(q, v / 12 - 2);
        return;
    case DXK_COARSE:                                    /* (fixed: 10 ^ (coarse & 3) Hz; a ratio: coarse 0 is 0.50) */
        if (dx7_get(m, DXF_MODE)) {
            put0(num, (v & 3) == 0 ? "1" : (v & 3) == 1 ? "10" : (v & 3) == 2 ? "100" : "1000");
            put0(unit, "Hz");
        } else if (!v)
            put0(num, "0.50");
        else
            fmt_int(num, v);
        return;
    default:
        fmt_int(num, v);
    }
}

/* a plain module's pages: its parameters, four to a page, the module's name (`name`, nlen bytes: its own, ENG_DEV_NAMED; 0
 * its type's); an envelope draws its shape on the first */
static void pages_plain(uint32_t m, const char *name, uint32_t nlen)
{
    int t = eng_type(m);
    const def_t *d;
    uint32_t j, n;
    if (t < 0 || pg_ndev >= PG_DEVS)
        return;
    d = &DEFS[t];
    n = t == T_DX7 ? DX7_NPAGES : (d->npar + PG_ROWS - 1u) / PG_ROWS;
    if (!n || pg_npage + n > PG_PAGES)
        return;
    pg_dev[pg_ndev].name = def_name(d);
    if (t == T_STEPS) {                                 /* a Steps track: its name if it has one, else STEPS (#196) */
        m1_track_name(m, pg_tname[pg_ndev]);
        if (pg_tname[pg_ndev][0])
            pg_dev[pg_ndev].name = pg_tname[pg_ndev];
    }
    pg_dev[pg_ndev].nlen = (uint8_t)str_len(pg_dev[pg_ndev].name);
    if (name && nlen) {                                 /* its own name (#518) */
        pg_dev[pg_ndev].name = name;
        pg_dev[pg_ndev].nlen = (uint8_t)nlen;
    }
    pg_dev[pg_ndev].pg0 = (uint8_t)pg_npage;
    pg_dev[pg_ndev].npg = (uint8_t)n;
    pg_dev[pg_ndev].module = (int16_t)m;
    for (j = 0; j < n; j++) {
        ppage_t *pg = &pg_page[pg_npage + j];
        uint32_t r;
        pg->name = pg_dev[pg_ndev].name;
        pg->nlen = pg_dev[pg_ndev].nlen;
        pg->part = (uint8_t)j;
        pg->parts = (uint8_t)n;
        if (t == T_MATRIX) {                            /* a Matrix: a page per output, each its own group (pages.ts) */
            static const char *const OUTS[MATRIX_NOUT] = {"OUT 1", "OUT 2", "OUT 3", "OUT 4"};
            pg->name = OUTS[j % MATRIX_NOUT];
            pg->nlen = (uint8_t)str_len(pg->name);
            pg->part = 0;
            pg->parts = 1;
        }
        pg->display = (uint8_t)(j == 0 && (t == T_ADSR || t == T_ENV || t == T_ENV8) ? m + 1u : 0u);
        pg->nrows = 0;
        if (t == T_DX7) {                               /* a DX7: its own pages (dx7_page) */
            dx7_page(pg, m, j);
            continue;
        }
        pg->kind = PG_PLAIN;
        for (r = 0; r < PG_ROWS && j * PG_ROWS + r < d->npar; r++) {
            pg->mod[r] = (uint8_t)m;
            pg->par[r] = (uint8_t)(j * PG_ROWS + r);
            pg->nrows++;
        }
    }
    pg_npage += n;
    pg_ndev++;
}

/* the device extras of format 34 (#194, #197) into pg_dev: the driving track (as a pg_dev index), the structure, the rows
 * in canonical order; with fresh != 0 (another patch) also the preset names into pg_pname */
static uint8_t pg_names_fresh = 1;
static void pages_extras(const uint8_t *p, uint32_t len)
{
    uint32_t at, cnt, k, i, j;
    for (i = 0; i < pg_ndev; i++) {
        pg_dev[i].track = 0xFFu;
        pg_dev[i].structure = 0;
        pg_dev[i].rows = 0;
        pg_dev[i].nrows = 0;
        pg_dev[i].mem = 0;
        pg_dev[i].nmem = 0;
        pg_dev[i].mrun = 0;
        pg_dev[i].unreached = 0;
        if (pg_names_fresh) {
            pg_dev[i].last = 0xFFu;
            pg_pname[i][0] = 0;
            pg_pstructure[i] = 0;
        }
    }
    if (!p || !(p[6] & 32u) || !(p[7] & ENG_FLAG_EXTRAS) || !(at = eng_section_at(p, len, ENG_SEC_EXTRAS))
        || !eng_section_at(p, len, ENG_SEC_BUTTONS)) {
        pg_names_fresh = 0;
        return;
    }
    cnt = p[at++];
    for (k = 0; k < cnt; k++) {
        uint32_t nl = p[at + 5u], tr = p[at], un;
        for (i = 0; i < pg_ndev && pg_dev[i].bin != k; i++)
            ;
        if (i < pg_ndev) {
            /* (no keys cable reaches it: 0xFE with no track, or the track's index with bit 7, #633) */
            un = tr == ENG_KEYS_UNREACHED || (tr != ENG_NO_TRACK && (tr & ENG_KEYS_UNREACHED_TRACK));
            if (un)
                tr = tr == ENG_KEYS_UNREACHED ? ENG_NO_TRACK : tr & ~ENG_KEYS_UNREACHED_TRACK;
            for (j = 0; j < pg_ndev && (tr == 0xFFu || pg_dev[j].bin != tr); j++)
                ;
            pg_dev[i].track = (uint8_t)(j < pg_ndev ? j : 0xFFu);
            pg_dev[i].unreached = (uint8_t)un;
            pg_dev[i].structure = (uint32_t)p[at + 1u] | (uint32_t)p[at + 2u] << 8 | (uint32_t)p[at + 3u] << 16 | (uint32_t)p[at + 4u] << 24;
            if (pg_names_fresh) {
                for (j = 0; j < nl && j < 16u; j++)
                    pg_pname[i][j] = (char)p[at + 6u + j];
                pg_pname[i][j] = 0;
            }
        }
        at += 6u + nl;
        if (i < pg_ndev) {
            pg_dev[i].nrows = p[at];
            pg_dev[i].rows = p + at + 1u;
        }
        at += 1u + 2u * p[at];
        if (i < pg_ndev) {
            uint32_t nm, run, from;
            (void)eng_members(p, at, &nm, &run, &from);
            pg_dev[i].nmem = (uint8_t)nm;
            pg_dev[i].mrun = (uint8_t)run;
            pg_dev[i].mem = p + from;
        }
        at += eng_members_size(p, at);
    }
    pg_names_fresh = 0;
}

static void lag_clear(void);
/* an assembly device holding exactly one DX7 (a poly DX7 in its card, #1338): that DX7's voice pages after the card's own,
 * as pages.ts devicePages: a page DX7 (ALGORITHM, FEEDBACK), then OP n 1/6 .. VOICE (dx7_page's pages 2..12). Its
 * members come from the extras, so this runs after pages_extras and moves the later devices' pages up */
#define DX7_CARD_PAGES (DX7_NPAGES - 1u)
static __attribute__((noinline)) void pages_dx7_cards(void)
{
    uint32_t d, k, j, e, m = 0, c;
    for (d = 0; d < pg_ndev; d++) {
        if (pg_dev[d].module >= 0)
            continue;
        for (k = 0, c = 0; k < pg_dev[d].nmem; k++)
            if (eng_type(pg_mem(d, k)) == T_DX7)
                c++, m = pg_mem(d, k);
        if (c != 1u || pg_npage + DX7_CARD_PAGES > PG_PAGES)
            continue;
        e = pg_dev[d].pg0 + pg_dev[d].npg;
        for (j = pg_npage; j-- > e;)
            pg_page[j + DX7_CARD_PAGES] = pg_page[j];
        for (k = 0; k < pg_ndev; k++)
            if (k != d && pg_dev[k].pg0 >= e)
                pg_dev[k].pg0 = (uint8_t)(pg_dev[k].pg0 + DX7_CARD_PAGES);
        for (j = 0; j < DX7_CARD_PAGES; j++) {
            ppage_t *pg = &pg_page[e + j];
            pg->name = "DX7";
            pg->nlen = 3;
            pg->display = 0;
            pg->nrows = 0;
            dx7_page(pg, m, j + 1u);
            if (!j) {                                   /* (DX7 2/2's voice rows alone: the card has its own parameters) */
                for (k = 0; k + 2u < PG_ROWS; k++)
                    pg->mod[k] = pg->mod[k + 2u], pg->par[k] = pg->par[k + 2u];
                pg->nrows = 2;
                pg->part = 0;
                pg->parts = 1;
            }
        }
        pg_npage += DX7_CARD_PAGES;
        pg_dev[d].npg = (uint8_t)(pg_dev[d].npg + DX7_CARD_PAGES);
    }
}

#ifdef MT_CONTROLS
static int seq_module(void);
static void mt_fresh(void);
static uint32_t pages_dev_of(uint32_t bin);
static uint32_t fx_drawer_at(uint32_t bin);

/* Navigation alone: a Steps card owns itself and a drawer follows its instrument.
 * Keep the actual drivers (arming, HOME holds and lock routing) untouched. */
static uint8_t mt_owner[PG_DEVS] UI_POOL;
/* A processor need not have a driver in the extras. Follow its key chain in either
 * direction (a Harmonizer can precede Steps), or SC OUT's gate back to its kit.
 * A source feeding several tracks stays shared. */
static uint8_t mt_processor_owner(uint32_t m)
{
    int type = eng_type(m);
    if (type == T_NOUT) {
        uint32_t i, from, fp, to, tp;
        for (i = 0; i < (uint32_t)eng_ncables(); i++) {
            eng_cable(i, &from, &fp, &to, &tp);
            if (to == m && tp == NOUT_I_GATE && eng_type(from) == T_DRUMMAP)
                break;
        }
        if (i == (uint32_t)eng_ncables())
            return ENG_NO_TRACK;
        m = from;
    } else if (type != T_HARM && type != T_ARP)
        return ENG_NO_TRACK;
    eng_mset_t chain = eng_arms(m);
    uint8_t owner = ENG_NO_TRACK;
    for (uint32_t d = 0; d < pg_ndev; d++) {
        int t = pg_track_mod(d);
        if (t < 0 || (!mset_has(chain, (uint32_t)t) && !mset_has(eng_arms((uint32_t)t), m)))
            continue;
        if (owner != ENG_NO_TRACK)
            return ENG_NO_TRACK;
        owner = (uint8_t)d;
    }
    return owner;
}
static void mt_owners(void)
{
    for (uint32_t d = 0; d < pg_ndev; d++) {
        mt_owner[d] = pg_track_mod(d) >= 0 ? (uint8_t)d : pg_dev[d].track;
        if (mt_owner[d] >= pg_ndev && pg_dev[d].module >= 0)
            mt_owner[d] = mt_processor_owner((uint32_t)pg_dev[d].module);
    }
    for (uint32_t r = 0; r < eng_rack_count(); r++) {
        uint32_t owner = pages_dev_of(eng_rack_owner(r)), first = eng_rack_first(r);
        for (uint32_t e = first; e < first + eng_rack_len(r); e++) {
            uint32_t d = pages_dev_of(eng_fx_device(e));
            if (d < pg_ndev)
                mt_owner[d] = owner < pg_ndev ? mt_owner[owner] : ENG_NO_TRACK;
        }
    }
}
#endif

/* Skip one checked card row, including the optional poly top or linked parameters. */
static uint32_t page_row_end(const uint8_t *p, uint32_t len, uint32_t at)
{
    uint32_t par = p[at + 1u];
    at += 2u;
    at += eng_text_size(p, at);
    if (par & ENG_ROW_MORE)
        at = par & POLY_ROW ? at + 1u : eng_row_more_end(p, len, at, 0x80u);
    return at;
}

/* read the device pages of the running patch again (another patch, or its binary moved: a step value added) */
static void pages_build(void)
{
    uint32_t len, at, n, d, g;
    const uint8_t *p = pages_src(&len), *tab;
    pg_detail.page = 0;
    pg_ndev = pg_npage = 0;
    pg_built_gen = pages_gen();
    pg_built_at = at = p ? pages_at(p, len) : 0;
    pg_built_ver = p ? p[1] : 0u;
    pg_strip_dirty = 1;
    lag_clear();
    if (!at || !eng_devices_end(p, len, at))
        return;
    pg_section = at;
    tab = eng_text_table(p, at);                        /* (format 77's text table, rule D: eng_text) */
    at = eng_devs_first(p, at, &n);
    for (d = 0; d < n && pg_ndev < PG_DEVS; d++) {
        uint32_t np, nl = 0;
        const char *s = 0, *prev = 0;
        if (p[at] == 0u || p[at] == ENG_DEV_NAMED) {
            uint32_t was = pg_ndev, named = p[at] == ENG_DEV_NAMED;
            if (named)
                nl = eng_text(tab, p + at + 2u, eng_type(p[at + 1u]), &s);
            pages_plain(p[at + 1u], s, nl);
            if (pg_ndev > was)
                pg_dev[was].bin = (uint8_t)d;
            at += named ? 2u + eng_text_size(p, at + 2u) : 2u;
            continue;
        }
        at++;
        /* (rule T on an assembly's name: its first member's type, which the extras give: 0 until they are read, below) */
        pg_dev[pg_ndev].name = 0;
        pg_dev[pg_ndev].nlen = 0;
        if ((p[at] & (ENG_TEXT_TYPE | ENG_TEXT_REF)) != ENG_TEXT_TYPE)
            pg_dev[pg_ndev].nlen = (uint8_t)eng_text(tab, p + at, -1, &pg_dev[pg_ndev].name);
        at += eng_text_size(p, at);
        np = p[at++];
        /* (format 51, D-1003: an empty page name is the device's, an empty row label its parameter's name; format 77, rule
         * P: an empty name on a later page of a group is the page before's) */
        pg_dev[pg_ndev].pg0 = (uint8_t)pg_npage;
        pg_dev[pg_ndev].module = -1;
        for (g = 0; g < np; g++) {
            ppage_t *pg = pg_npage < PG_PAGES ? &pg_page[pg_npage] : 0;
            uint32_t r, nr, w = eng_text_size(p, at), plen = nl;
            nr = p[at + w + 3u];
            nl = eng_text(tab, p + at, nr ? eng_type(p[at + w + 4u]) : -1, &s);
            if (!nl && p[1] >= ENG_COUNTED) {
                if (p[1] >= ENG_LABELS && g && p[at + w])
                    s = prev, nl = plen;
                else
                    s = pg_dev[pg_ndev].name, nl = pg_dev[pg_ndev].nlen;
            }
            prev = s;
            at += w;
            if (pg) {
                pg->name = s;
                pg->nlen = (uint8_t)nl;
                pg->part = p[at];
                pg->parts = p[at + 1u];
                pg->display = p[at + 2u];
                pg->nrows = 0;
                pg->kind = PG_CARD;
                pg->rows = (uint16_t)(at + 4u - pg_built_at);
            }
            at += 4u;
            for (r = 0; r < nr; r++) {
                uint32_t par = p[at + 1u] & ~ENG_ROW_MORE;
                if (pg && pg->nrows < PG_ROWS && p[at] < (uint32_t)eng_nmodules() && eng_type(p[at]) >= 0 && row_ok(p[at], par)) {
                    pg->mod[pg->nrows] = p[at];
                    pg->par[pg->nrows] = (uint8_t)par;
                    pg->nrows++;
                }
                at = page_row_end(p, len, at);
            }
            if (pg && pg->nrows)
                pg_npage++;
        }
        pg_dev[pg_ndev].npg = (uint8_t)(pg_npage - pg_dev[pg_ndev].pg0);
        pg_dev[pg_ndev].bin = (uint8_t)d;
        if (pg_dev[pg_ndev].npg)
            pg_ndev++;
    }
    pages_extras(p, len);
    for (d = 0; d < pg_ndev; d++)                       /* (rule T on an assembly's name: its first member's type) */
        if (!pg_dev[d].name) {
            int t = pg_dev[d].nmem ? eng_type(pg_mem(d, 0)) : -1;
            pg_dev[d].name = t >= 0 ? def_name(&DEFS[t]) : "";
            pg_dev[d].nlen = (uint8_t)str_len(pg_dev[d].name);
            for (g = pg_dev[d].pg0; g < pg_dev[d].pg0 + pg_dev[d].npg; g++)
                if (!pg_page[g].name)                   /* (its pages named after it) */
                    pg_page[g].name = pg_dev[d].name, pg_page[g].nlen = pg_dev[d].nlen;
        }
    pages_dx7_cards();
#ifdef MT_CONTROLS
    mt_owners();
    pg_dev[MT_MIXER].npg = 3;
    pg_dev[MT_MIXER].track = ENG_NO_TRACK;
    if (pg_cur_dev == MT_MIXER && ctl_modern && eng_steps_count())
        return;                                         /* same patch, its binary moved */
#endif
    if (pg_cur_dev >= pg_ndev)
        pg_cur_dev = 0;
    if (pg_ndev && pg_cur_page >= pg_dev[pg_cur_dev].npg)
        pg_cur_page = 0;
}

/* Main, a Steps track, an Arpeggiator, a Harmonizer or the Output: the environment's frame, not where a patch opens
 * (pages.ts homeDevice, #196; a Tidy puts a Harmonizer before the instrument it plays, D-1458). For a track's HOME,
 * skip a plain Drum map too: the kit it drives follows it. A kit card with Steps inside is itself an instrument. */
static int pages_frame(uint32_t d, int track)
{
    int t = pg_dev[d].module >= 0 ? eng_type((uint32_t)pg_dev[d].module) : -1;
    return t == T_FM1 || t == T_STEPS || t == T_ARP || t == T_HARM || t == T_OUTPUT || (track && t == T_DRUMMAP);
}

/* The device whose track drives the lock pages and HOME's instrument, pg_ndev if none. */
static uint32_t pages_track_device(int mod)
{
    uint32_t e;
    if (mod >= 0)
        for (e = 0; e < pg_ndev; e++)
            if (pg_track_mod(e) == mod)
                return e;
    return pg_ndev;
}

#ifdef MT_CONTROLS
/* The same device order for SELECT, its dashes, and the numbered shortcuts. Shared
 * processors and the Output drawer follow the track. No track pages: ordinary canvas. */
static uint32_t mt_list(uint8_t *list)
{
    uint32_t track = pages_track_device(seq_module()), n = 0;
    if (track < pg_ndev)
        for (uint32_t d = 0; d < pg_ndev; d++)
            if (mt_owner[d] == track)
                list[n++] = (uint8_t)d;
    for (uint32_t d = 0; d < pg_ndev; d++)
        if (track == pg_ndev || mt_owner[d] >= pg_ndev)
            list[n++] = (uint8_t)d;
    return n;
}

/* Append MIXER only to SELECT and its dashes. Numbered shortcuts still
 * address the real devices, including when all PG_DEVS slots are occupied. */
static uint32_t mt_select_list(uint8_t *list)
{
    uint32_t n = mt_list(list);
    if (eng_steps_count())
        list[n++] = MT_MIXER;
    return n;
}

static int mt_mix_track(uint32_t k)
{
    uint32_t key = PG_ROWS * pg_cur_page + k;
    return key < 11u ? mt_ordinal((int)key) : -1;
}

static int mt_device(int n)
{
    uint8_t list[PG_DEVS + 1u];
    return (uint32_t)n < mt_list(list) && list[n] < pg_ndev ? list[n] : -1;
}

/* A preset belongs to an instrument, never the Steps frame or an effect. Prefer the
 * last instrument on a layered track; never borrow one from another track. */
static int mt_tone_device(void)
{
    uint32_t track = pages_track_device(seq_module());
    int first = -1;
    if (track < pg_ndev)
        for (uint32_t d = 0; d < pg_ndev; d++)
            if (pg_dev[d].track == track && pg_dev[d].structure && fx_drawer_at(pg_dev[d].bin) == UINT32_MAX) {
                if ((uint32_t)pg_dev[track].last - pg_dev[d].pg0 < pg_dev[d].npg)
                    return (int)d;
                if (first < 0)
                    first = (int)d;
            }
    return first;
}
#endif

/* HOME and a fresh patch: the track's first instrument, else its Steps page.
 * Without a track, open the first device that is no frame, else the first. */
static uint32_t pages_home(void)
{
#ifdef MT_CONTROLS
    if (ctl_modern) {
        uint32_t track = pages_track_device(seq_module());
        if (track < pg_ndev) {
            for (uint32_t d = 0; d < pg_ndev; d++)
                if (pg_dev[d].track == track && !pages_frame(d, 1))
                    return d;
            return track;
        }
    }
#endif
    for (uint32_t d = 0; d < pg_ndev; d++)
        if (!pages_frame(d, 0))
            return d;
    return 0;
}

/* the Steps track (its index among the patch's tracks) the device in focus is, -1 when it is none (#196) */
static int pages_focus_track(void)
{
    int m, t;
    if (pg_cur_dev >= pg_ndev || (m = pg_track_mod(pg_cur_dev)) < 0)
        return -1;
    for (t = 0; t < eng_steps_count(); t++)
        if (eng_steps_module((uint32_t)t) == m)
            return t;
    return -1;
}


/* a knob's value the engine has not run with yet (#298 follow-up). eng_get_eff is the value of the last audio block, so
 * right after a turn it still holds the old value (plus what modulates it), and a bar drawn then showed a live tick at the
 * old place that no later redraw knew of: the thin ivory stripes. A turn notes the value and the effective value it
 * started from; until the engine's next block changes the effective value, the live tick is that value moved by the
 * turn, the same for a bar drawn whole or in part */
static struct {
    uint8_t mod, par, on;
    int32_t eff, was;
} pg_lag[PG_ROWS];
static void lag_note(uint32_t k, uint32_t m, uint32_t j)
{
    int32_t e = eng_get_eff(m, j);
    if (k >= PG_ROWS)
        return;
    if (!pg_lag[k].on || pg_lag[k].mod != m || pg_lag[k].par != j || pg_lag[k].eff != e) {
        pg_lag[k].on = 1;
        pg_lag[k].mod = (uint8_t)m;
        pg_lag[k].par = (uint8_t)j;
        pg_lag[k].eff = e;
        pg_lag[k].was = eng_get_param(m, j);
    }
}
static void lag_clear(void)
{
    uint32_t k;
    for (k = 0; k < PG_ROWS; k++)
        pg_lag[k].on = 0;
}
/* the effective value of module m's parameter j (of def d) whose value is v now */
static int32_t eff_now(uint32_t m, uint32_t j, const def_t *d, int32_t v)
{
    int32_t e = eng_get_eff(m, j);
    uint32_t k;
    for (k = 0; k < PG_ROWS; k++)
        if (pg_lag[k].on && pg_lag[k].mod == m && pg_lag[k].par == j) {
            if (pg_lag[k].eff != e) {                   /* the engine ran since: its value is current */
                pg_lag[k].on = 0;
                return e;
            }
            return clampi(e + (v - pg_lag[k].was), def_pmin(d, j), DEF_TOP(d, j));
        }
    return e;
}

/* the model, current with the running patch */
/* An edit made a module's record in the running binary longer or shorter (proto.c m1_patch_param): what stands after the
 * records, the device pages and the extras among it, has moved with it. The places kept here follow at once: a preset's
 * walk (ds_walk) and a row's further parameters read the next module and parameter through them between two edits, and a
 * stale one sends the values to other modules (Main's tempo went to 20). A raise to another format: all read again */
static uint32_t pg_at_moved;                            /* pages_follow's: how far */
static const uint8_t *pg_follow(const uint8_t *q, const uint8_t *p, uint32_t len)
{
    return q >= p + pg_built_at && q < p + (uint32_t)(len - pg_at_moved) ? q + (int32_t)pg_at_moved : q;   /* (a name may stand in DEFS instead) */
}
static __attribute__((noinline)) void pages_follow(void)
{
    uint32_t len, at, d;
    const uint8_t *p = pages_src(&len);
    if (pg_built_gen != pages_gen() || !pg_built_at || pg_built_at == 0xFFFFFFFFu || !p)
        return;                                         /* (not read yet, or to be read again: pages_ensure) */
    if (p[1] != pg_built_ver) {
        pages_build();
        return;
    }
    at = pages_at(p, len);
    if (!(pg_at_moved = at - pg_built_at))
        return;
    for (d = 0; d < pg_ndev; d++) {
        pdev_t *x = &pg_dev[d];
        x->name = (const char *)pg_follow((const uint8_t *)x->name, p, len);
        x->rows = pg_follow(x->rows, p, len);
        x->mem = pg_follow(x->mem, p, len);
    }
    for (d = 0; d < pg_npage; d++) {
        ppage_t *g = &pg_page[d];
        g->name = (const char *)pg_follow((const uint8_t *)g->name, p, len);
    }
    pg_detail.page = 0;
    pg_section = at;
    pg_built_at = at;
}

static void pages_ensure(void)
{
    uint32_t len;
    const uint8_t *p = pages_src(&len);
    int fresh = pg_built_gen != pages_gen();
    if (fresh || (p && pages_at(p, len) != pg_built_at)) {
        if (fresh)
            pg_names_fresh = 1;
        pages_build();
        if (fresh) {                                    /* another patch: its home device's first page, no list */
#ifdef MT_CONTROLS
            if (ctl_modern)
                mt_fresh();
#endif
            dn_rebase();                                /* (its values as loaded: what SAVE compares with) */
            pg_cur_dev = pages_home();
            pg_cur_page = 0;
            pg_list_btn = -1;
            pg_list_peek = 0;
            toast_end();
            if (pg_patch_ask && fm1_ms - pg_patch_ask_ms < 2000u) {   /* PRESET loaded it: its toast */
                uint32_t n = pages_sounds();
                pg_patch_ask = 0;
                toast_start();
                pg_algo_due = 1;
                if (n > 1u && !ctl_modern) {            /* (#582: a patch that can layer says so, and how; MODERN: a
                                                         * CLASSIC gesture, the controls sheet teaches, D-1978) */
                    static char m[32];
                    m[0] = (char)('0' + (n > 9u ? 9u : n));
                    put0(m + 1, " SOUNDS: ENV THEN SEL");   /* (as the sheet says it: "ENV+SEL" read as both at once) */
                    ui_msg(m, 2000);
                }
            }
            pg_patch_ask = 0;
        }
    }
}

/* PRESET or a program change is about to load another patch: show its name once it runs (panel.c, main.c) */
static void pages_patch_ask(void)
{
    pg_patch_ask = 1;
    pg_patch_ask_ms = fm1_ms;
}

/* The menu's pages of settings (#395, #1861; GLO's own page of #199 became them): each a page of up to four of the
 * FM-1's settings on K1..K4, drawn as a device page under its area's header (ui.c MP_*: which page holds which row). The
 * settings live in the state (SAVE), never in a patch (menu.c setting_step). UPDATE MODE, FACTORY RESET and CLEAR ALL
 * take a hold: a turn arms the row, GLO held 2 s does it (menu.c menu_fire). A row of them is a setting, not a module's
 * parameter: SETTING_ROW in its module byte. */
#define SETTING_ROW 0xFFu
static void setting_step(uint32_t row, int32_t s);      /* menu.c */
static void menu_value(uint32_t row, char *out);
static const char *const ROW_NAME[MR_COUNT];            /* menu.c: each row's name */
static uint8_t menu_armed = MR_COUNT;                   /* menu.c: the row a turn armed for GLO's hold (MR_COUNT: none) */
static const char *map_label(void);                     /* midi_learn.c: MIDI > LEARN's mapping row's label */
static uint32_t vp_kind(void);                          /* seq_ui.c: MODERN's page of values on show (the track's
                                                         * defaults), 0 none; the page, a row's value, bar, turn */
static const ppage_t *vp_page(void);
static char *vp_value(uint32_t row, char *p);
static uint32_t vp_bar(uint32_t row, uint32_t width);
static void vp_step(uint32_t row, int32_t s, int fast);
static uint32_t map_bar(uint32_t row, uint32_t width);
static const char *pad_label(void);                     /* midi_learn.c: MIDI > PADS's row label (1 BASS DRUM) */
static const char *const MENU_AREA_NAME[MA_COUNT] = {"TIME", "MIDI", "SOUND", "LINK", "SYSTEM"};
static const char *const MENU_PAGE_NAME[MP_COUNT] = {"TEMPO", "RECORD", "SYNC IN", "SYNC OUT", "NOTES", "LEARN", "PADS", "OUTPUT", "EQ",
                                                     "TUNING", "MEMORY", "CONNECTIONS", "BT SYNC", "PANEL", "UPDATE", "INFO", "GUIDE"};
/* each page's rows, K1 first (MR_COUNT: none) */
static const uint8_t MENU_ROWS[MP_INFO][PG_ROWS] = {
    {MR_TEMPO, MR_METER, MR_CIN, MR_CLICK}, {MR_QUANT, MR_ROW_PREVIEW, MR_COUNT, MR_COUNT},
    {MR_CLOCK, MR_TIN, MR_CLK_DELAY, MR_COUNT}, {MR_CLKOUT, MR_TOUT, MR_COUNT, MR_COUNT},
    {MR_CH, MR_MOUT, MR_VEL_LEVEL, MR_MPE}, {MR_MAPS, MR_MAP_CLEAR, MR_LEARN, MR_COUNT}, {MR_PADS_ON, MR_PAD_ROW, MR_PAD_CLEAR, MR_PADS_CLEAR},
    {MR_OUTPUT, MR_OUT35, MR_USB_RETURN, MR_LIMITER}, {MR_EQ_LOW, MR_EQ_MID, MR_EQ_HIGH, MR_EQ_FREQ}, {MR_TUNING, MR_TUN_OUT, MR_COUNT, MR_COUNT},
    {MR_COUNT, MR_COUNT, MR_COUNT, MR_COUNT},       /* (MEMORY: a list, menu.c) */
    {MR_BLUETOOTH, MR_LINK, MR_FORGET, MR_EDITOR}, {MR_SYNC, MR_SYNC_GROUP, MR_SYNC_START, MR_COUNT},
    {MR_LEDS, MR_ACCEL, MR_QUICK, MR_ASK}, {MR_UPDATE, MR_DEFAULTS, MR_COUNT, MR_COUNT}};   /* (no CONTROLS: each image
                                                         * has one layout, D-194) */
/* MODERN's TIME > TEMPO and TIME > RECORD (#552 stage 2: PLAY's and REC's layers show them): the tempo alone on K1 and
 * GLOBAL or PATCH on K4 (TEMPO IS); COUNT-IN with REC's settings, PREVIEW (ROW PREVIEW, which step record's notes follow
 * too) */
static const uint8_t MENU_ROWS_M[2][PG_ROWS] = {{MR_BPM, MR_METER, MR_CLICK, MR_TEMPO}, {MR_QUANT, MR_ROW_PREVIEW, MR_CIN, MR_COUNT}};
static ppage_t pg_menu;
static const ppage_t *menu_rows_page(void)
{
    uint32_t k, r;
    pg_menu.name = MENU_PAGE_NAME[menu_pg];
    pg_menu.nlen = (uint8_t)str_len(pg_menu.name);
    pg_menu.part = 0;
    pg_menu.parts = 1;
    pg_menu.display = 0;
    pg_menu.nrows = 0;
    if (pg_detail.page == &pg_menu)
        pg_detail.page = 0;                             /* mapping and pad labels can change in place */
    for (k = 0; k < PG_ROWS; k++) {
        r = ctl_modern && menu_pg <= MP_RECORD ? MENU_ROWS_M[menu_pg][k] : MENU_ROWS[menu_pg][k];
        pg_menu.mod[k] = SETTING_ROW;
        pg_menu.par[k] = (uint8_t)r;
        if (r != MR_COUNT)
            pg_menu.nrows = (uint8_t)(k + 1u);
    }
    return &pg_menu;
}

static const pg_detail_t *page_detail(const ppage_t *pg)
{
    static const char *const track[2][PG_ROWS] = {{"LENGTH", "RATE", "SWING", "GATE"}, {"SWING NOTE", "", "", "CLEAR ALL"}};
    pg_detail_t *a = &pg_detail;
    uint32_t k, at = 0, len = 0;
    const uint8_t *p = 0;
    if (a->page == pg)
        return a;
    if (pg->kind == PG_CARD) {
        p = pages_src(&len);
        at = pg_section + pg->rows;
    }
    for (k = 0; k < pg->nrows; k++) {
        uint32_t m = pg->mod[k], r = pg->par[k];
        const char *s;
        if (p) {
            /* Match the accepted rows in order, skipping any pages_build
             * rejected. Repeated bindings can have different labels/extras. */
            uint32_t n;
            while (p[at] != m || (p[at + 1u] & ~ENG_ROW_MORE) != r)
                at = page_row_end(p, len, at);
            n = eng_text(eng_text_table(p, pg_section), p + at + 2u, -1, &s);
            a->extra[k] = p[at + 1u] & ENG_ROW_MORE ? p + at + 2u + eng_text_size(p, at + 2u) : 0;
            if (k + 1u < pg->nrows)
                at = page_row_end(p, len, at);
            if (n || p[1] < ENG_COUNTED || (r & POLY_ROW)) {
                a->lab[k] = s;
                a->llen[k] = (uint8_t)n;
                continue;
            }
        }
        if (pg->kind == PG_TRACKS)
            s = track[pg->part][k];
        else if (m == SETTING_ROW)
            s = r == MR_COUNT ? "" : r == MR_MAPS ? map_label() : r == MR_PAD_ROW ? pad_label() : ctl_modern && r == MR_TEMPO
                ? "TEMPO IS" : ctl_modern && r == MR_ROW_PREVIEW ? "PREVIEW" : ROW_NAME[r];
        else
            s = m == VOICE_ROW ? DX7_FNAME[r] : def_pname(&DEFS[eng_type(m)], r);
        a->lab[k] = s;
        a->llen[k] = (uint8_t)str_len(s);
    }
    a->page = pg;
    return a;
}

static void row_caps(char *out, const ppage_t *pg, uint32_t k, uint32_t max)
{
    const pg_detail_t *a = page_detail(pg);
    caps(out, a->lab[k], a->llen[k], max);
}

/* a setting's place in its range, 0..width (its bar) */
static uint32_t setting_bar(uint32_t row, uint32_t width)
{
    return row == MR_USB_RETURN ? di_level * width / 100u : row == MR_CH ? cfg.ch * width / 16u : row == MR_LEDS ? cfg.leds * width / 2u : row == MR_OUTPUT ? out_mono * width / 2u : row == MR_EDITOR ? cfg.editor_ignore * width : row == MR_CIN ? cfg.count_in * width / 2u
         : row == MR_METER ? gt_meter * width / (METER_N - 1u)
         : row == MR_EQ_LOW || row == MR_EQ_MID || row == MR_EQ_HIGH   /* (a gain from -12 dB at the left to +12 at the right) */
         ? (uint32_t)((int8_t)(row == MR_EQ_LOW ? meq_low : row == MR_EQ_MID ? meq_mid : meq_high) + MEQ_GAIN_MAX) * width / (2u * MEQ_GAIN_MAX)
         : row == MR_EQ_FREQ ? meq_freq * width / (MEQ_FREQS - 1u)
         : row == MR_CLK_DELAY ? cfg.clock_delay * width / CIN_DELAY_MAX
         : row == MR_VEL_LEVEL ? cfg.vel_level * width / 100u
         : row == MR_QUANT ? cfg.quantize * width / 2u     /* (100%, 50%, OFF) */
         : row == MR_LIMITER ? cfg.limiter * width / 4u    /* (OFF, -3 .. -12 dB) */
         : row == MR_UPDATE || row == MR_DEFAULTS || row == MR_PADS_CLEAR || row == MR_CLEAR_ALL ? (menu_armed == row ? width : 0u)
         : row == MR_LEARN || row == MR_MAPS || row == MR_MAP_CLEAR || row == MR_PAD_ROW || row == MR_PAD_CLEAR ? map_bar(row, width)
         : row == MR_PADS_ON ? pad_on * width
         : row == MR_MPE ? cfg.mpe * width / 2u        /* (OFF, AUTO, ON) */
         : row == MR_TUNING ? TUN_PLACE((uint32_t)cfg.tun_key) * width / TUN_LAST   /* (EQUAL, JI C .. B, ADAPT, ADAPT C .. B, MTS) */
         : row == MR_CLICK ? eng_click_get() * width / 2u     /* (OFF, COUNT-IN, ALWAYS) */
         : row == MR_SYNC ? ((link_sync & 3u) == LSYNC_FOLLOW ? width : (link_sync & 3u) ? width / 2u : 0u)   /* (OFF, LEAD, FOLLOW) */
         : row == MR_SYNC_GROUP ? (link_sync >> 2 & 7u) * width / 7u   /* (A .. H) */
         : row == MR_SYNC_START ? ((link_sync & 3u) == LSYNC_LEAD_TOGETHER ? width : 0u)   /* (AT ONCE, TOGETHER) */
         : row == MR_SWING_NOTE ? vp_bar(row, width) : row == MR_BPM ? 0u
         : (row == MR_CLOCK ? cfg.clock_in : row == MR_MOUT ? cfg.midi_out : row == MR_CLKOUT ? cfg.clock_out : row == MR_TIN ? cfg.transport_in : row == MR_TOUT ? cfg.transport_out : row == MR_QUICK ? cfg.quick : row == MR_TEMPO ? gt_patch : row == MR_OUT35 ? !out_off : row == MR_BLUETOOTH ? cfg.bluetooth : row == MR_ROW_PREVIEW ? !cfg.row_quiet : row == MR_ASK ? !cfg.ask_off : row == MR_TUN_OUT ? cfg.tun_out
            : row == MR_LINK ? link_on : row == MR_FORGET ? link_peer[0] & LINK_PEER_ON : cfg.accel) ? width : 0u;
}

static const ppage_t *pages_now(void)
{
    pages_ensure();
    if (vp_kind())
        return vp_page();
    if (menu_page())
        return menu_rows_page();
    return pg_cur_dev < pg_ndev ? &pg_page[pg_dev[pg_cur_dev].pg0 + pg_cur_page] : 0;
}

/* ---- the focus */

/* the page list of button b in the running patch (the button kinds section, flag bit 6): its length, *l = its (device,
 * page) pairs; 0 if b is no Page button */
static uint32_t pages_list(uint32_t b, const uint8_t **l)
{
    uint32_t len, at, k;
    const uint8_t *p = pages_src(&len), *kind;
    if (!p || !(p[6] & 64u) || !(p[6] & 32u) || b >= ENG_PANEL_BUTTONS || !(at = eng_section_at(p, len, ENG_SEC_BUTTONS))
        || !eng_section_at(p, len, ENG_SEC_NAMES))
        return 0;
    kind = p + at;
    at += ENG_PANEL_BUTTONS;
    for (k = 0; k < b; k++)
        if (kind[k] == ENG_BTN_TOGGLE || kind[k] == ENG_BTN_PAGE)
            at += 1u + (kind[k] == ENG_BTN_PAGE ? 2u : 1u) * p[at];
    if (kind[b] != ENG_BTN_PAGE)
        return 0;
    *l = p + at + 1u;
    return p[at];
}

/* put a device page on K1..K4 (indices into the section, clamped); returns whether it moved. PRESET's toast ends */
static int pages_focus(uint32_t d, uint32_t g)
{
    pages_ensure();
    if (!pg_ndev)
        return 0;
#ifdef MT_CONTROLS
    if (d != MT_MIXER || !ctl_modern || !eng_steps_count())
#endif
        d = d < pg_ndev ? d : pg_ndev - 1u;
    g = g < pg_dev[d].npg ? g : pg_dev[d].npg - 1u;
    if (d == pg_cur_dev && g == pg_cur_page)
        return 0;
    pg_cur_dev = d;
    pg_cur_page = g;
    if (ctl_modern && !pg_list_peek && pg_dev[d].track < pg_ndev && !pages_frame(d, 1))
        pg_dev[pg_dev[d].track].last = (uint8_t)(pg_dev[d].pg0 + g);
    pg_strip_dirty = 1;
    toast_end();
    return 1;
}

/* HOME on STEPS: a tap opens the track's instrument. Held, SELECT wraps through the instruments of the armed
 * tracks only. Open on this track's remembered page if available, else its first instrument, else the first armed. */
static eng_mset_t home_arms UI_POOL;
static __attribute__((noinline)) int pages_track_home(int mod, int held, int32_t step)
{
    uint8_t list[PG_DEVS];
    uint32_t d, n = 0, at = PG_DEVS, g = 0;
    if (held)
        home_arms = eng_arm_mask_get();
    for (d = 0; d < pg_ndev; d++) {
        uint32_t e = pg_dev[d].track;
        int t;
        if (e >= pg_ndev || (t = pg_track_mod(e)) < 0 || (held ? !mset_has(home_arms, (uint32_t)t) : t != mod)
            || pages_frame(d, 1))
            continue;
        if (home_view() ? d == pg_cur_dev : t == mod) {
            uint32_t p = home_view() ? pg_cur_page : (uint32_t)pg_dev[e].last - pg_dev[d].pg0;
            if (at == PG_DEVS || p < pg_dev[d].npg) {
                at = n;
                g = p < pg_dev[d].npg ? p : 0u;
            }
        }
        list[n++] = (uint8_t)d;
    }
    if (at == PG_DEVS)
        at = 0;
    if (held) {
        if (step && n > 1u) {
            at = (uint32_t)(((int32_t)at + step % (int32_t)n + (int32_t)n) % (int32_t)n);
            g = 0;
        }
        home_count = (uint8_t)n;
        home_index = (uint8_t)at;
        if (!n)
            return 0;
        home_mod = (uint8_t)pg_track_mod(pg_dev[list[at]].track);
    }
    return pages_focus(n ? list[at] : pages_home(), g);
}

/* SELECT: the next / previous device (wrapping), on its first page. Kept out of line: it is fast text (tools/build.py
 * FAST_TEXT), and MODERN's image calls it from one place (panel.c BF_KNOBS_DEVICE_FOCUS), where it would be inlined */
static __attribute__((noinline)) int pages_select(int32_t s)
{
    pages_ensure();
    if (!pg_ndev || !s)
        return 0;
#ifdef MT_CONTROLS
    if (ctl_modern) {
        uint8_t list[PG_DEVS + 1u];
        int32_t n = (int32_t)mt_select_list(list), at = 0;
        while (at < n && list[at] != pg_cur_dev)
            at++;
        if (at == n && s > 0)                          /* (leaving an explicit page list or editor jump) */
            at = -1;
        return pages_focus(list[(at + s % n + n) % n], 0);
    }
#endif
    return pages_focus((uint32_t)(((int32_t)pg_cur_dev + s % (int32_t)pg_ndev + (int32_t)pg_ndev) % (int32_t)pg_ndev), 0);
}

/* ALGO: the next / previous page of the device (wrapping) */
static int pages_page(int32_t s)
{
    uint32_t n;
    pages_ensure();
    if (!pg_ndev || !s)
        return 0;
    n = pg_dev[pg_cur_dev].npg;
    return pages_focus(pg_cur_dev, (uint32_t)(((int32_t)pg_cur_page + s % (int32_t)n + (int32_t)n) % (int32_t)n));
}

/* row (m, j) at v, or a parameter it also sets, needs more than a Delay's line that was made shorter to fit the patch: 1,
 * the bar saying what makes room */
static void delay_cut_msg(void) { ui_msg(ctl_modern ? MSG_DELAY_MAX_M : MSG_DELAY_MAX, 1500); }
static int row_cuts(uint32_t m, uint32_t j, int32_t v, const uint8_t *more)
{
    uint32_t i;
    for (i = 0; ; i++) {
        if (eng_type(m) == T_STUTIL && !eng_delay_allows(m, j, v)) {
            ui_msg(MSG_FX_MEMORY, 1500);
            return 1;
        }
        if (eng_type(m) == T_DELAY && j < DEFS[T_DELAY].npar
            && !eng_delay_allows(m, j, i ? row_clip(&DEFS[T_DELAY], j, v) : v)) {
            delay_cut_msg();
            return 1;
        }
        if (!more || i == more[0])
            return 0;
        m = more[1u + 2u * i];
        j = more[2u + 2u * i];
    }
}

/* Track assembly can use room the editor keeps for later knob turns. Check every
 * target before starting a ramp or changing the saved bytes. Don't count on a
 * previous value shrinking: eng_rec_put keeps its old width when possible. */
static int row_room(uint32_t m, uint32_t j, int32_t v, const uint8_t *more)
{
    uint32_t len, cap = pages_capacity(), count = more ? more[0] : 0;
    const uint8_t *p = pages_src(&len);
    if (row_cuts(m, j, v, more))
        return -1;
    if (!p || !eng_packed(p) || len + (count + 1u) * 33u <= cap)
        return 0;  /* at most 16 tag bytes, 8 mask bytes, 4 B-side bytes and a 5-byte value */
    uint32_t need = len;
    for (uint32_t i = 0; ; i++) {
        uint32_t at = eng_rec_at(p, len, m);
        if (at && j < DEFS[p[at] & 0x7Fu].npar && !eng_tempo_row(m, j)) {
            const def_t *d = &DEFS[p[at] & 0x7Fu];
            uint32_t n = eng_rec_npar(p, at), had = 0;
            int bad;
            uint32_t bm = eng_b_at(p, len, m, &bad);
            if (j < n)
                had = eng_val_bytes(eng_val_code(p, at, j), p + eng_val_at(p, len, at, j));
            else {
                need += (j + 4u) / 4u - (n + 3u) / 4u;
                if (bm) need += (j + 8u) / 8u - (n + 7u) / 8u;
            }
            if (bm && (j >= n || !(p[bm + (j >> 3)] >> (j & 7u) & 1u))) need += 4u;
            uint8_t b[5];
            int32_t value = i ? row_clip(d, j, v) : v;
            uint32_t bytes = eng_val_bytes(eng_val_put(b, value, def_pdef(d, j)), b);
            if (bytes > had) need += bytes - had;
            if (bad || need > cap) {
                ui_msg("PATCH FULL: NO CHANGE", 1200);
                return -1;
            }
        }
        if (i == count) return 0;
        m = more[1u + 2u * i];
        j = more[2u + 2u * i];
    }
}

/* module m's parameter j turned by `clicks` as knob k turns a device page's row (pages_turn; the SEQ page's K1..K4 too,
 * D-1462): its new value in *v and 0, or -1 when it does not turn here (set when the patch loads, set by a macro range, too
 * new for the binary: the bar says so) */
static int param_turn(uint32_t k, uint32_t m, uint32_t j, int32_t clicks, int fast, int fine, int32_t *v, const uint8_t *more)
{
    const def_t *d;
    if (row_fixed(m, j) || row_set_by(m, j) || row_old(m, j, 1))
        return -1;
    d = &DEFS[eng_type(m)];
    if (d->pchoice && d->pchoice[j]) {                  /* a choice steps one name a click */
        int32_t n = (int32_t)def_nchoice(d, j), i = (eng_get_param(m, j) + 32768) >> 16;
        i = clampi(i + (clicks > 0 ? 1 : -1), 0, n - 1);
        *v = i << 16;
    } else if (eng_param_is_log(m, j)) {
        *v = eng_step_param(m, j, clicks * (fast ? 5 : 1), 655);   /* 1/100 of the octaves a click */
        if (fine) {                                     /* a fine click: 1/1000, raised to the editor's step, never past the click */
            int32_t was = eng_get_param(m, j), f = eng_step_param(m, j, clicks * (fast ? 5 : 1), 65), st = def_pstep(d, j);
            if (st && f != was && (f > was ? f - was : was - f) < st)
                f = clampi(was + (clicks > 0 ? st : -st), def_pmin(d, j), def_pmax(d, j));
            *v = clicks > 0 ? (f < *v ? f : *v) : (f > *v ? f : *v);
        }
    } else {
        int32_t inc = def_pinc(d, j) * (eng_type(m) == T_DELAY && j == DELAY_P_TIME ? dly_k(m) : 1);   /* (a Delay's time: k times the
                                                     * click at a lower rate, #659, so the knob spans the longer reach alike) */
        if (fine)                                       /* a fine click: a tenth of a click, never under the editor's step */
            inc = def_pstep(d, j) > inc / 10 ? def_pstep(d, j) : inc / 10;
        *v = clampi(eng_get_param(m, j) + clicks * (fast ? 5 : 1) * inc, def_pmin(d, j), row_top(m, j, d));   /* (past pmax: a stretch) */
    }
    if (row_room(m, j, *v, more))
        return -1;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (ctl_modern && eng_type(m) == T_STUTIL && (j == STUTIL_P_DL || j == STUTIL_P_DR) && eng_line_need(m, 0) > eng_line_bytes(m))
        ui_msg(MSG_FIT, 1200);                          /* (longer than the lines it loaded with: heard after a fit) */
#endif
    lag_note(k, m, j);
    return 0;
}

/* knob k's row on the page in focus edits the running patch (a module's row, a DX7 voice's, a poly group's, MODERN's
 * DEFAULTS SWING NOTE), not an FM-1 setting (panel.c: refused while a palette switch waits) */
static int pages_edits(uint32_t k)
{
    const ppage_t *pg = pages_now();
#ifdef MT_CONTROLS
    if (!pg && pg_cur_dev == MT_MIXER)
        return 1;
#endif
    return pg && k < pg->nrows && (pg->mod[k] != SETTING_ROW || pg->par[k] == MR_SWING_NOTE);
}

/* knob k turned by `clicks` (fast: five times as far; fine, HOME held: a tenth of a click, never under the editor's step,
 * #340): its row's new value; *mod / *par say which parameter. A missing row needs a message; on -1 param_turn
 * already explained why the row cannot turn. */
enum { PAGE_NO_ROW = -2 };
static int pages_turn(uint32_t k, int32_t clicks, int fast, int fine, uint32_t *mod, uint32_t *par, int32_t *v)
{
    const ppage_t *pg = pages_now();
    uint32_t m, j;
#ifdef MT_CONTROLS
    if (!pg && pg_cur_dev == MT_MIXER) {
        int t = mt_mix_track(k);
        if (t < 0)
            return PAGE_NO_ROW;
        if (learn_live() || mt_recording_now()) {
            ui_msg(learn_live() ? "HOME: END MIDI LEARN" : "END TAKE FIRST", 1200);
            return -1;
        }
        toast_end();
        mt_mix_set(t, clampi((int)mix_level(t) + clicks * (fast && !fine ? 5 : 1), 0, 100));
        pg_row_dirty |= (uint8_t)(1u << k);
        return 2;
    }
#endif
    if (!pg || k >= pg->nrows || !clicks)
        return PAGE_NO_ROW;
    m = pg->mod[k];
    j = pg->par[k];
    pg_row_dirty |= (uint8_t)(1u << k);                 /* (the row moves where it is, #298) */
    toast_end();
    *mod = m;
    *par = j;
    if (m == SETTING_ROW) {                             /* GLO: an FM-1 setting, one step a click, applied here (CLOCK IN
                                                         * DELAY's 200 steps: turned fast, five, as a device page's row) */
        if (j == MR_SWING_NOTE)
            vp_step(j, clicks, fast);                   /* (MODERN's DEFAULTS 2/2: seq_ui.c) */
        else
            setting_step(j, (j == MR_CLK_DELAY || j == MR_BPM) && fast ? clicks * 5 : clicks);
        *v = 0;
        return 2;
    }
    if (m == VOICE_ROW) {                               /* a DX7 voice row: its field, one step a click, set here */
        dx7_turn(pg->voice, j, clicks, fast);
        *v = 0;
        return 2;
    }
    if (j & POLY_ROW) {                                 /* a poly group's setting: one step a click (main.c applies it) */
        *v = clampi(poly_value(m, j & 0x7Fu) + (clicks > 0 ? 1 : -1), (j & 0x7Fu) == 0u ? 1 : 0, poly_top(pg, k));
        return 1;
    }
    return param_turn(k, m, j, clicks, fast, fine, v, row_more(pg, k));
}

/* The rows a lock turn can reach, also the ones HOME + LFO marks before the first turn. */
static int pages_lockable(const ppage_t *pg, uint32_t k)
{
    int t = eng_type(pg->mod[k]);
    return pg->mod[k] != SETTING_ROW && pg->mod[k] != VOICE_ROW && !(pg->par[k] & POLY_ROW)
        && t >= 0 && t != T_PART && !DEF_FIXED((uint32_t)t, pg->par[k]);
}

/* row k of page pg turned by `clicks` from the value cur (a P-lock's, #524: not the parameter's), as pages_turn steps it:
 * a choice a name a click, a logarithmic row 1/100 of its octaves, else its increment (fast: five times as far). 0 and
 * the new value in *v; -1 for a row that cannot be locked (an FM-1 setting, a poly group's setting) */
static int pages_lock_turn(const ppage_t *pg, uint32_t k, int32_t cur, int32_t clicks, int fast, int32_t *v)
{
    const def_t *d;
    uint32_t m, j;
    if (!pg || k >= pg->nrows || !clicks || !pages_lockable(pg, k))
        return -1;
    m = pg->mod[k];
    j = pg->par[k];
    d = &DEFS[eng_type(m)];
    if (d->pchoice && d->pchoice[j]) {
        int32_t n = (int32_t)def_nchoice(d, j), i = (cur + 32768) >> 16;
        *v = clampi(i + (clicks > 0 ? 1 : -1), 0, n - 1) << 16;
    } else if (eng_param_is_log(m, j))
        *v = eng_step_value(m, j, cur, clicks * (fast ? 5 : 1), 655);
    else
        *v = clampi(cur + clicks * (fast ? 5 : 1) * def_pinc(d, j) * (eng_type(m) == T_DELAY && j == DELAY_P_TIME ? dly_k(m) : 1), def_pmin(d, j), row_top(m, j, d));
    return 0;
}

/* row k of page pg set to a position u (Q16 0..1) of its range, as pages_turn: its module, parameter (POLY_ROW: a poly
 * group's setting) and value. -1: nothing to set (an FM-1 setting, a parameter only the editor's knob sets), 1: a poly row */
static int row_set_unit(const ppage_t *pg, uint32_t k, int32_t u, uint32_t *mod, uint32_t *par, int32_t *v)
{
    const def_t *d;
    uint32_t m = pg->mod[k], j = pg->par[k];
    if (m == SETTING_ROW || m == VOICE_ROW)             /* (an FM-1 setting, a DX7 voice row: not from MIDI) */
        return -1;
    *mod = m;
    *par = j;
    if (j & POLY_ROW) {
        int32_t lo = (j & 0x7Fu) == 0u ? 1 : 0, hi = poly_top(pg, k);
        *v = lo + (int32_t)((((int64_t)u * (hi - lo)) + 32768) >> 16);
        return 1;
    }
    if (eng_type(m) >= 0 && (DEF_FIXED((uint32_t)eng_type(m), j) || row_old(m, j, 0)))   /* (MIDI CC: no message, the
                                                     * editor's knob says it) */
        return -1;
    d = &DEFS[eng_type(m)];
    if (d->pchoice && d->pchoice[j]) {
        int32_t n = (int32_t)def_nchoice(d, j);
        *v = (int32_t)((((int64_t)u * (n - 1)) + 32768) >> 16) << 16;
    } else if (row_top(m, j, d) != DEF_TOP(d, j)) {      /* a Selector's position: over the positions in use */
        int32_t lo = def_pmin(d, j) >> 16, hi = row_top(m, j, d) >> 16;
        *v = (lo + (int32_t)((((int64_t)u * (hi - lo)) + 32768) >> 16)) << 16;
    } else {
        *v = value_of(d, j, u);
    }
    return row_room(m, j, *v, row_more(pg, k));
}

/* knob k set to a position u (Q16 0..1) of its row's range (MIDI CC 16..19): as pages_turn */
static int pages_set_unit(uint32_t k, int32_t u, uint32_t *mod, uint32_t *par, int32_t *v)
{
    const ppage_t *pg = pages_now();
    int r;
    if (!pg || k >= pg->nrows || pg->mod[k] == SETTING_ROW)
        return -1;
    pg_row_dirty |= (uint8_t)(1u << k);                 /* (the row moves where it is, #298) */
    toast_end();
    r = row_set_unit(pg, k, u, mod, par, v);
    if (!r)
        lag_note(k, *mod, *par);
    return r;
}

/* First matching row in [first, end), for the whole patch or just one device. */
static const ppage_t *row_in(uint32_t first, uint32_t end, uint32_t m, uint32_t j, uint32_t *k)
{
    uint32_t i, r;
    for (i = first; i < end && i < PG_PAGES; i++)
        for (r = 0; r < pg_page[i].nrows; r++)
            if (pg_page[i].mod[r] == m && pg_page[i].par[r] == j) {
                *k = r;
                return &pg_page[i];
            }
    return 0;
}
static const ppage_t *row_find(uint32_t m, uint32_t j, uint32_t *k)
{
    pages_ensure();
    return row_in(0, pg_npage, m, j, k);
}

/* a learned MIDI control (#1067) moved its row, module m's row byte j, to position u (Q16 0..1) of the row's range,
 * wherever the row's page is: as K1..K4 turn a row in focus (CC 16..19), over ramp slot `slot` (eng_knob_param), with the
 * parameters the row also sets. 0: no page has the row, or it takes no value from MIDI (a poly group's setting, which
 * rebuilds the patch, an FM-1 setting, a parameter only the editor sets); else 1 and the parameter set and its value */
static int pages_map_move(uint32_t m, uint32_t j, int32_t u, uint32_t slot, uint32_t *mod, uint32_t *par, int32_t *v)
{
    uint32_t k;
    const ppage_t *pg = row_find(m, j, &k);
    if (!pg || (j & POLY_ROW) || row_set_unit(pg, k, u, mod, par, v) != 0)
        return 0;
    if (pg == pages_now()) {                            /* (on screen: the row moves where it is, #298) */
        pg_row_dirty |= (uint8_t)(1u << k);
        lag_note(k, *mod, *par);
        ui_rows();
    }
    eng_knob_param(ENG_KNOBS + slot % ENG_MAP_RAMPS, *mod, *par, *v);
    m1_patch_param(*mod, *par, *v);
    more_set(row_more(pg, k), *v);                      /* (the parameters the row also sets, #357) */
    return 1;
}

/* Linear position within the range in use. Keep the product wide for Q16 values. */
static __attribute__((noinline)) uint32_t row_position(int32_t v, int32_t lo, int32_t hi, uint32_t width)
{
    return (uint32_t)(((int64_t)clampi(v, lo, hi) - lo) * width / (hi - lo));
}

/* where knob k's row stands in its range, 0..127 (MIDI out) */
static uint32_t pages_cc(uint32_t k)
{
    const ppage_t *pg = pages_now();
    if (!pg || k >= pg->nrows)
        return 0;
    if (pg->mod[k] == SETTING_ROW)
        return setting_bar(pg->par[k], 127u);
    if (pg->mod[k] == VOICE_ROW)
        return (uint32_t)dx7_get(pg->voice, pg->par[k]) * 127u / DX7_FIELD[pg->par[k]][2];
    if (pg->par[k] & POLY_ROW)
        return (uint32_t)(clampi(poly_value(pg->mod[k], pg->par[k] & 0x7Fu), 0, poly_top(pg, k)) * 127 / poly_top(pg, k));
    {
        const def_t *d = &DEFS[eng_type(pg->mod[k])];
        uint32_t j = pg->par[k];
        int32_t v = eng_get_param(pg->mod[k], j), lo = def_pmin(d, j), u, top;
        if (d->stretch && d->pchoice && d->pchoice[j])     /* a choice list past its max (a stretch): over every choice, as pages_set_unit */
            u = (int32_t)row_position(v, lo, DEF_TOP(d, j), 65536u);
        else if ((top = row_top(pg->mod[k], j, d)) != DEF_TOP(d, j))   /* a Selector's position: over the positions in use */
            u = (int32_t)row_position(v, lo, top, 65536u);
        else
            u = unit_of(d, j, v);
        return (uint32_t)((u * 127 + 32768) >> 16);
    }
}

/* ---- drawing */

/* a name from the binary or defs.h in capitals, cut to max characters */
static void caps(char *out, const char *s, uint32_t n, uint32_t max)
{
    uint32_t i;
    n = n > max ? max : n;
    for (i = 0; i < n; i++)
        out[i] = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i];
    out[n] = 0;
}

/* a parameter's value and its unit apart: "2.40" "kHz", "420" "ms", a choice by name */
static void value_parts(const def_t *d, uint32_t j, int32_t q16, char *num, char *unit)
{
    static const char units[][2][4] = {
        {"HZ", "Hz"}, {"S", "s"}, {"MS", "ms"}, {"DB", "dB"}, {"BPM", "bpm"}, {"CT", "ct"}, {"ST", "st"}, {"OCT", "oct"}
    };
    const char *u = def_punit(d, j);
    unit[0] = 0;
    if (d->pchoice && d->pchoice[j]) {
        put_param(num, d, j, q16);
        return;
    }
    if (d == &DEFS[T_LFO] && j == LFO_P_BPM && (q16 + 32768) >> 16 <= LFO_TEMPO) {   /* the engine's clock (#956) */
        put0(num, "TEMPO");
        return;
    }
    if (str_eq(u, "HZ") && q16 >= (1000 << 16)) {        /* kilohertz */
        *put_num(num, (int32_t)(((int64_t)q16 + 500) / 1000)) = 0;
        put0(unit, "kHz");
        return;
    }
    if (str_eq(u, "HZ") && q16 > 0 && q16 < 655) {      /* below 0.01 Hz: millihertz, so a slow LFO never displays zero */
        *put_num(num, q16 * 1000) = 0;
        put0(unit, "mHz");
        return;
    }
    if (str_eq(u, "S") && q16 < 65536) {                 /* below a second: milliseconds (to a tenth below 100) */
        int32_t t = (int32_t)(((int64_t)q16 * 10000 + 32768) >> 16);
        char *e;
        if (t >= 1000)
            fmt_int(num, (t + 5) / 10);
        else {
            e = put_int(num, t / 10);
            *e++ = '.';
            *e++ = (char)('0' + t % 10);
            *e = 0;
        }
        put0(unit, "ms");
        return;
    }
    *put_value(num, d, j, q16) = 0;
    for (uint32_t i = 0; i < sizeof units / sizeof units[0]; i++)
        if (str_eq(u, units[i][0])) {
            u = units[i][1];
            break;
        }
    put0(unit, u);
}

/* the value a row plays, where a switch of its module stretches it (the editor's card shows the same): the ADSR's long
 * (decay and release x 2.4), the Delay's swell (feedback x 198 / 95), its length at a lower rate (x 2, x 4) and the LFO's free rate in its slow / fast range
 * (/ 25, x 2: modules.ts lfoRateText); the bar keeps the knob's range */
static int32_t stretched(uint32_t m, uint32_t j, int32_t v)
{
    int t = eng_type(m);
    if (t == T_LFO && j == LFO_P_RATE) {
        int32_t r = (eng_get_param(m, LFO_P_RANGE) + 32768) >> 16;
        return r == 1 ? v / 25 : r == 2 ? v * 2 : v;
    }
    if (t == T_ADSR && (j == ADSR_P_D || j == ADSR_P_R) && eng_get_param(m, ADSR_P_LONG) >= 32768)
        return (int32_t)(((int64_t)v * ADSR_LONG_Q16) >> 16);
    if (t == T_DELAY && j == DELAY_P_FB && eng_get_param(m, DELAY_P_SWELL) >= 32768)
        return (int32_t)((int64_t)v * DELAY_SWELL_NUM / DELAY_SWELL_DEN);
    if (t == T_DELAY && j == DELAY_P_LENGTH)            /* the time the line holds at its rate (#659) */
        return v * dly_k(m);
    return v;
}

/* a row's value as text and its bar positions (base, live) over `width` px: a parameter, or a poly group's setting */
static void row_show(const ppage_t *pg, uint32_t k, char *num, char *unit, uint32_t width, uint32_t *base, uint32_t *live)
{
    uint32_t m = pg->mod[k], j = pg->par[k];
    if (m == SETTING_ROW) {                             /* GLO: one of the FM-1's settings */
        menu_value(j, num);
        unit[0] = 0;
        *base = *live = setting_bar(j, width);
        return;
    }
    if (m == VOICE_ROW) {                               /* a DX7 voice row */
        dx7_show(pg->voice, j, num, unit, width, base);
        *live = *base;
        return;
    }
    if (j & POLY_ROW) {
        uint32_t f = j & 0x7Fu;
        int32_t v = poly_value(m, f);
        static const char *const UNI[3] = {"OFF", "ON", "SHARE"};
        unit[0] = 0;
        if (f == ENG_POLY_STACK && !v)
            put0(num, "ALL");
        else if (f == 0u || f == ENG_POLY_STACK)
            fmt_int(num, v);
        else
            put0(num, f == 1u ? POLY_ASSIGN_NAME[clampi(v, 0, 3)] : f == 2u ? POLY_LEGATO_NAME[clampi(v, 0, 2)] : f == 3u ? POLY_PRIORITY_NAME[clampi(v, 0, 2)] : UNI[clampi(v, 0, 2)]);
        *base = *live = (uint32_t)(clampi(v, 0, poly_top(pg, k)) * (int32_t)width / poly_top(pg, k));
        return;
    }
    if (eng_type(m) < 0 || j >= DEFS[eng_type(m)].npar) {   /* a row that is not the running patch's: nothing to show */
        put0(num, "-");
        unit[0] = 0;
        *base = *live = 0;
        return;
    }
    {                                                   /* (the SEQ page's lock view: the held step's lock, if it has one;
                                                         * the live tick stays the engine's, #1213) */
        const def_t *d = &DEFS[eng_type(m)];
        int32_t v = eng_get_param(m, j), e = eff_now(m, j, d, v), top = row_top(m, j, d);
        if (home_view())
            (void)eng_motion_get(home_mod, m, j, &v);
        else
            (void)seq_lock_value(m, j, &v);
        if (row_name(pg, k, v, num))                    /* a Selector's position by the name its card row gives it (#358) */
            unit[0] = 0;
        else {
            value_parts(d, j, stretched(m, j, v), num, unit);
            if (eng_type(m) == T_STEPS && j == STEPS_P_SWING && eng_swing8(m, 0))   /* (the track's SWING NOTE at 8THS beside
                                                         * it, #1930: 68% 8THS) */
                append(unit, " " MSG_8THS);
        }
        if (top != DEF_TOP(d, j)) {                     /* a Selector's position: the bar spans the positions in use */
            int32_t lo = def_pmin(d, j);
            *base = row_position(v, lo, top, width);
            *live = row_position(e, lo, top, width);
        } else {
            *base = param_bar(d, j, v, width);
            *live = param_bar(d, j, e, width);
        }
    }
}

/* ---- the look: the owner's mock of 2026-10-24 ("gold device dashes, sky page dashes"), with the values he set on its
 * sliders; every number of it is here, so a change is one edit. The type sizes are tools/gen_font.py's: another size needs
 * the font made again there (lk_fonts checks that they agree) */
#define LK_AD 18u                                       /* the point of a header section: how deep, px */
#define LK_HH 36u                                       /* the header's height */
#define LK_FH 15u                                       /* the footer's height (its type FONT_F: LK_FH - 1 px per em) */
#define LK_VP 2u                                        /* a bar's accent tab: px from the bar's left */
#define LK_TN 15u                                       /* the header's strength, %: at 45 the sections are lilac at 26, 17
                                                         * and 10 % over night, the mock's design */
#define LK_ET 2u                                        /* the fill's edge in the knob's hue, px */
#define LK_SG 3u                                        /* the subpages' stack: the gap between its bars */
#define LK_SI 3u                                        /* .. its inset above and below */
#define LK_VS 26u                                       /* a bar's value, px per em (FONT_V) */
#define LK_NS 20u                                       /* a bar's name (FONT_N) */
#define LK_US 14u                                       /* a bar's unit (FONT_F) */
#define LK_HS 16u                                       /* the header's names (FONT_H) */
#define LK_TOH 60u                                      /* PRESET's toast: its height (4 px more with two rows of dashes) */
#define LK_TSP 6u                                       /* .. its side margins */
#define LK_TTS 32u                                      /* .. its type, px per em (FONT_T) */
#define LK_TNY (-5)                                     /* .. its type's nudge, px down */
#define LK_TDH 6u                                       /* .. its slot dashes: their height */
#define LK_TDG 1u                                       /* .. the gap between two */
#define LK_TDB 5u                                       /* .. how far above the bottom */
#define LK_TMS 1000u                                    /* .. how long it shows, ms */
typedef char lk_fonts[(FONT_V_PX == LK_VS && FONT_N_PX == LK_NS && FONT_F_PX == LK_US && FONT_F_PX == LK_FH - 1u
                       && FONT_H_PX == LK_HS && FONT_T_PX == LK_TTS) ? 1 : -1];

/* the mock's colours (RGB 8:8:8) and its mixes: mix(a, b, t) = a t + b (1 - t) per channel, t in thousandths */
#define RGB565(c) ((uint16_t)(((((c) >> 19) & 31u) << 11) | ((((c) >> 10) & 63u) << 5) | (((c) >> 3) & 31u)))
#define MIXC(a, b, t, s) (((((a) >> (s)) & 255u) * (t) + (((b) >> (s)) & 255u) * (1000u - (t))) / 1000u)
#define MIX24(a, b, t) (MIXC(a, b, t, 16) << 16 | MIXC(a, b, t, 8) << 8 | MIXC(a, b, t, 0))
#define LK_KS(t) ((t) * LK_TN / 45u > 1000u ? 1000u : (t) * LK_TN / 45u)   /* a section's strength at the header's */
#define LK_OFF(t) (LK_KS(t) + 140u > 1000u ? 1000u : LK_KS(t) + 140u)     /* .. and its dashes that are not current */
#define C24_LILAC 0xC6ABDFu
#define C24_NIGHT 0x171F21u
#define C24_PANEL 0x232C2Eu
#define C24_SAND 0xCFC6B5u
#define P_SEC1 RGB565(MIX24(C24_LILAC, C24_NIGHT, LK_KS(260u)))
#define P_SEC2 RGB565(MIX24(C24_LILAC, C24_NIGHT, LK_KS(170u)))
#define P_SEC3 RGB565(MIX24(C24_LILAC, C24_NIGHT, LK_KS(100u)))
#define P_SEC1_OFF RGB565(MIX24(C24_LILAC, C24_NIGHT, LK_OFF(260u)))
#define P_SEC2_OFF RGB565(MIX24(C24_LILAC, C24_NIGHT, LK_OFF(170u)))
#define P_MIST RGB565(0xB4B8ADu)                        /* the current subpage, a bar's unit */
#define P_DARK RGB565(0x2C3638u)                        /* the other subpages */
#define P_INK2 RGB565(0x202A2Cu)                        /* the footer's second ink */
#define P_WARN RGB565(0xB33135u)                        /* REC and an empty battery on the footer's sand */
#define P_SLOT_OFF RGB565(MIX24(C24_NIGHT, C24_SAND, 220u))   /* PRESET's toast: a filled slot not current */
static const uint16_t KNOB_FILL[4] = {RGB565(MIX24(0xE7775Du, C24_PANEL, 400u)), RGB565(MIX24(0xE8B65Au, C24_PANEL, 400u)),
                                      RGB565(MIX24(0x79C7C1u, C24_PANEL, 400u)), RGB565(MIX24(0xCFC6B5u, C24_PANEL, 400u))};

/* where text sits: the mock's canvas puts a text's middle (textBaseline middle) at y, its baseline a third of its size
 * below. BASE6(y2, px): the baseline row for a middle at y2 / 2 */
#define BASE6(y2, px) ((3u * (y2) + 2u * (px) + 3u) / 6u)
#define HEAD_BASE BASE6(LK_HH - 8u, LK_HS)              /* the header's names: middle at LK_HH / 2 - 4 */
#define BAND_BASE BASE6(LK_HH, LK_HS)                   /* a plain band's text (GLO, sandbox, a list): in the middle */
#define FOOT_Y (240u - LK_FH)
#define FOOT_MID ((2u * FOOT_Y + LK_FH + 1u) / 2u)     /* the footer's middle row (the mock: its centre + 0.5) */
#define FOOT_BASE BASE6(2u * FOOT_Y + LK_FH + 1u, LK_FH - 1u)   /* its type's baseline */
#define BAR_X 6u
#define BAR_W_FULL 228u
#define BAR_W_SIDE (OVL_SX - 2u * BAR_X)               /* beside CLASSIC's sidebars (pal_ui.c, help_ui.c): 6 px before */
static uint8_t bar_w = BAR_W_FULL;                     /* the bars' width now: the layout (bar_layout) keeps the value whole */
#define BAR_W ((uint32_t)bar_w)
#define ROW_GAP 4u

/* a mixed with b: a by 0..16 sixteenths (RGB565) */
static uint16_t mix565(uint16_t a, uint16_t b, uint32_t k)
{
    uint32_t r = ((a >> 11) * k + (b >> 11) * (16u - k) + 8u) >> 4, g = (((a >> 5) & 63u) * k + ((b >> 5) & 63u) * (16u - k) + 8u) >> 4,
             bl = ((a & 31u) * k + (b & 31u) * (16u - k) + 8u) >> 4;
    return (uint16_t)(r << 11 | g << 5 | bl);
}

/* glyph row r of s (font f) blended in fg onto whatever row[] already holds, from x (row[] is w px wide) */
static void text_onto(uint16_t *row, uint32_t w, const font_t *f, uint32_t r, const char *s, uint32_t x, uint16_t fg)
{
    font_t fb;
    uint32_t px = x;
    int32_t k;
    if (r >= f->h)
        return;
    f = font_use(f, &fb);                               /* (FONT_S's letters until the font area holds the font: font_bc.c) */
    if (r == 0u)
        scr_pend(x, text_w(f, s, -1), f->h, s, -1);
    for (k = 0; s[k]; k++) {
        uint32_t c = (uint8_t)s[k], j;
        const fglyph_t *g;
        uint8_t cov[FONT_MAX_WIDTH];
        uint8_t gi = c >= 0x20u && c < 0x7Fu ? f->map[c - 0x20u] : 255u;
        if (c - 1u < 4u) {                              /* a knob (font_bc.c knob_row) */
            knob_row(row, w, f, r, c - 1u, px);
            if ((px += KNOB_ADV(f)) >= w)
                break;
            continue;
        }
        if (c == 5u) {                                  /* the edited dot (font_bc.c ed_row) */
            ed_row(row, w, f, r, px, fg);
            if ((px += ED_ADV(f)) >= w)
                break;
            continue;
        }
        if (c - 14u < 2u) {                             /* the arm mark (font_bc.c arm_row) */
            arm_row(row, w, f, r, c == 14u, px, fg);
            if ((px += ARM_ADV(f)) >= w)
                break;
            continue;
        }
        if (c - 6u < 2u) {                              /* an OCT keycap (font_bc.c cap_row) */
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
                    row[at] = mix565(fg, row[at], a + (a > 7u ? 1u : 0u));
            }
        px += g->adv;
        if (px >= w)
            break;
    }
}
/* s in font f with its baseline at row `base` of the screen, onto the scanline of row y */
static void text_at(uint16_t *row, uint32_t w, const font_t *f, uint32_t y, uint32_t base, const char *s, uint32_t x, uint16_t fg)
{
    if (y + f->base >= base && y + f->base < base + f->h)
        text_onto(row, w, f, y + f->base - base, s, x, fg);
}

/* the text of s cut to fit `max` px (the rest dropped at a character) */
static void fit(char *s, const font_t *f, uint32_t max)
{
    uint32_t n = str_len(s);
    while (n && text_w(f, s, (int32_t)n) > max)
        n--;
    s[n] = 0;
}

/* n dashes onto a scanline between x0 and x1 (exclusive), `gap` apart, every one as wide as the others in whole pixels and
 * the row centred in what is left; dash `on` in c_on, the rest c_off (the mock's dashes(); a row too long for its gap
 * closes it up, then is cut at x1) */
static void dashes_onto(uint16_t *row, int32_t x0, int32_t x1, uint32_t gap, uint32_t n, int32_t on, uint16_t c_on, uint16_t c_off)
{
    int32_t w, used, s0, i, a, b;
    if (!n || x1 <= x0)
        return;
    while (gap && (int32_t)(n + gap * (n - 1u)) > x1 - x0)
        gap--;
    w = (x1 - x0 - (int32_t)(gap * (n - 1u))) / (int32_t)n;
    w = w < 1 ? 1 : w;
    used = (int32_t)n * w + (int32_t)(gap * (n - 1u));
    s0 = x0 + (used <= x1 - x0 ? (x1 - x0 - used) / 2 : 0);
    for (i = 0; i < (int32_t)n; i++) {
        uint16_t c = i == on ? c_on : c_off;
        a = s0 + i * (w + (int32_t)gap);
        for (b = a; b < a + w && b < x1 && b < 240; b++)
            row[b] = c;
    }
}

/* ---- the header (LK_HH high): three sections, the device | its page group | the group's pages. The first two end in a
 * point LK_AD deep, the next one notched to match, a 2.5 px band of the strip's colour between; the names in ivory with
 * a dash per device (the current gold) and per page group (the current sky) under them; the third section a stack of
 * bars, one per page of the group (the current mist). Widths 2 : 3 : 1 of the screen; a section whose name needs more
 * grows, the others give the rest up evenly, never below their own need. The menu's header is the same in its own colours
 * (sand, #1861). Other headers on the same band: a Page button's list (seafoam), no devices. Sandbox mode has the device
 * page's header (sandbox_ui.c sb_head) */
#define HM_DEV 0u
#define HM_LIST 1u
#define HM_GLO 2u
#define HM_NONE 3u
typedef struct {
    uint8_t mode, nd, cd, ng, cg, ns, cs;               /* devices, the one in focus; its page groups, the current; the group's
                                                         * pages, the current */
    uint8_t off;                                        /* the effect on show is off (fx_page_off, #1323): its name and OFF, dim */
    uint8_t bmin;                                       /* the group's section as if its name were this wide at least, px
                                                         * (STEPS' PATTERN 3: 17-32: as with the widest digits) */
    uint8_t clear;                                      /* SEQ held: REC TWICE above the clear target in b */
    uint8_t solo;                                       /* space reserved beside the page bars */
    char a[40], b[24];                                  /* the device's and the group's names (the bands: their texts) */
    int32_t xd, xs;                                     /* where the second and the third section start, 1/16 px */
} head_t;
static head_t hd_drawn;                                 /* what the header shows (hd_ok: known) */
static uint8_t hd_ok;
static uint32_t page_bar_h(void) { return LK_HH; }

static int pages_unheaded(const ppage_t *pg, const pdev_t *d);
static void sb_head(head_t *h);                         /* sandbox_ui.c: the editor's device page's header */
static void vp_head(head_t *h);                         /* seq_ui.c: TRACKS, STEPS and SONG, including SEQ held */
static void seq_head(head_t *h);                        /* seq_ui.c: MODERN's STEPS and SONG headers */
static void head_widths(head_t *h);
static int fx_page_off(void);

/* Same target in the held hint and the question. A queued pattern is not on the grid yet. */
static char *put2(char *p, int32_t v);
static char *clear_target(char *s, int mod, int hand, int lock_page)
{
    if (hand)
        return put(s, lock_page ? MSG_CLEAR "PAGE LOCKS" : MSG_CLEAR "ALL LOCKS");
    return put2(put(s, MSG_CLEAR "P"), eng_pattern_playing((uint32_t)mod) + 1);
}

/* Device, HOME and lock headers share ALGO's groups, parts and page names. */
static __attribute__((noinline)) const ppage_t *head_group(head_t *h, const pdev_t *dev, uint32_t pi)
{
    const ppage_t *pages = &pg_page[dev->pg0];
    uint32_t gs = 0, i;
    h->ns = 0;
    for (i = 0; i < dev->npg; i++)
        if (!i || !pages[i].part) {
            if (i <= pi) {
                h->cg = h->ng;
                gs = i;
            }
            h->ng++;
        }
    for (i = gs; i < dev->npg && (i == gs || pages[i].part); i++)
        h->ns++;
    h->cs = (uint8_t)(pi - gs);
    return &pages[gs];
}

static void head_names(head_t *h, const pdev_t *dev, const ppage_t *pg)
{
    caps(h->a, dev->name, dev->nlen, 16);
    if (pages_unheaded(pg, dev))
        put0(h->b, "PAGE");
    else
        caps(h->b, pg->name, pg->nlen, 16);
}

/* the header as it is now */
static void head_layout(head_t *h)
{
    char *q;
    memset(h, 0, sizeof *h);
    if (sb_on && page == 0u) {                          /* sandbox mode: the editor's device, group and page (D-232) */
        sb_head(h);
        head_widths(h);
        return;
    }
    if (seq_headed() || vp_kind()) {
        vp_head(h);
        head_widths(h);
        return;
    }
    if (page == PAGE_MENU) {                            /* the menu (#395, #1861): its area | the page, drawn as a device
                                                         * page's header in the menu's colours (head_row) */
        uint32_t a = menu_area();
        h->mode = HM_GLO;
        h->nd = MA_COUNT;
        h->cd = (uint8_t)a;
        h->ng = (uint8_t)(MA_P0[a + 1u] - MA_P0[a]);
        h->cg = (uint8_t)(menu_pg - MA_P0[a]);
        h->ns = 1;
        put0(h->a, MENU_AREA_NAME[a]);
        put0(h->b, MENU_PAGE_NAME[menu_pg]);
        head_widths(h);
        return;
    }
    if (!pg_ndev) {
        h->mode = HM_NONE;
        put0(h->a, "NO DEVICES ON THIS PATCH");
        return;
    }
    if (pg_list_btn >= 0) {                             /* a Page button's list: "SEL 2/3 - AMP ENV" */
        const uint8_t *l;
        uint32_t cnt = pages_list((uint32_t)pg_list_btn, &l);
        const ppage_t *pg = &pg_page[pg_dev[pg_cur_dev].pg0 + pg_cur_page];
        char t[12];
        h->mode = HM_LIST;
        if (!m1_panel_label((uint32_t)pg_list_btn, t))
            put0(t, PANEL_BTN_NAME[pg_list_btn]);
        q = put(h->a, t);
        *q++ = ' ';
        q = put_int(q, (int32_t)(pg_list_peek ? 1u : pg_list_step + 1u));
        *q++ = '/';
        q = put_int(q, (int32_t)cnt);
        q = put(q, " - ");
        caps(q, pg->name, pg->nlen, 14);
        q += str_len(q);
        if (pg->parts > 1u) {
            *q++ = ' ';
            q = put_int(q, pg->part + 1);
            *q++ = '/';
            q = put_int(q, pg->parts);
        }
        *q = 0;
        fit(h->a, &FONT_H, 228u);
        return;
    }
    {                                                   /* the device page: its groups, the current one and its pages */
        const pdev_t *dev = &pg_dev[pg_cur_dev];
        h->mode = HM_DEV;
        h->nd = (uint8_t)pg_ndev;
        h->cd = (uint8_t)pg_cur_dev;
#ifdef MT_CONTROLS
        if (ctl_modern) {
            uint8_t list[PG_DEVS + 1u];
            h->nd = (uint8_t)mt_select_list(list);
            for (h->cd = 0; h->cd < h->nd && list[h->cd] != pg_cur_dev; h->cd++)
                ;
            if (pg_cur_dev == MT_MIXER) {
                h->ng = dev->npg;
                h->cg = (uint8_t)pg_cur_page;
                h->ns = 1;
                put0(h->a, "MIXER");
                put0(h->b, pg_cur_page == 0u ? "1-4" : pg_cur_page == 1u ? "5-8" : "9-11");
                head_widths(h);
                return;
            }
        }
#endif
        head_names(h, dev, head_group(h, dev, pg_cur_page));
        if ((h->off = (uint8_t)fx_page_off()) != 0)
            append(h->a, MSG_OFF);
    }
    head_widths(h);
}

/* the device page's header: where its sections start, from their names (cut to fit together) */
static int seq_solo_active(void);
static void head_widths(head_t *h)
{
    uint32_t i, n0, n1, n2, w[3], need[3], j;
    if (ctl_modern && seq_solo_active())
        h->solo = (uint8_t)(text_w(&FONT_S, "SOLO", -1) + 4u);
    n2 = (12u + LK_AD + h->solo) * 16u;                /* what each section needs (1/16 px); long names cut to fit together */
    for (;;) {
        n0 = (text_w(&FONT_H, h->a, -1) + 14u) * 16u;
        n1 = text_w(&FONT_H, h->b, -1);
        n1 = ((n1 > h->bmin ? n1 : h->bmin) + 14u + LK_AD) * 16u;
        if (n0 + n1 + n2 <= 240u * 16u)
            break;
        h->bmin = 0;
        if (str_len(h->a) >= str_len(h->b)) {
            char *q = str_end(h->a) - (h->off & 1u ? 5u : 1u);   /* (an effect that is off keeps its OFF) */
            do
                q[0] = q[1];
            while (*q++);
        } else
            h->b[str_len(h->b) - 1u] = 0;
    }
    need[0] = n0;
    need[1] = n1;
    need[2] = n2;
    w[0] = 240u * 16u * 2u / 6u;
    w[1] = 240u * 16u * 3u / 6u;
    w[2] = 240u * 16u / 6u;
    for (i = 0; i < 3u; i++)                            /* (the mock's splitW) */
        if (need[i] > w[i]) {
            uint32_t d = need[i] - w[i];
            w[i] = need[i];
            for (j = 0; j < 3u; j++)
                if (j != i)
                    w[j] -= d / 2u;
        }
    for (i = 0; i < 3u; i++)                            /* never below its own need: from the one with the most to spare */
        if (w[i] < need[i]) {
            uint32_t d = need[i] - w[i], m = i == 0u ? 1u : 0u;
            for (j = 0; j < 3u; j++)
                if (j != i && w[j] - need[j] > w[m] - need[m])
                    m = j;
            w[i] += d;
            w[m] -= d;
        }
    h->xd = (int32_t)w[0];
    h->xs = (int32_t)(w[0] + w[1]);
}

/* the point's depth at row y (its middle), 1/16 px */
static int32_t head_tri(uint32_t y)
{
    int32_t d = (int32_t)(2u * y + 1u) - (int32_t)LK_HH;
    return (int32_t)(LK_AD * 16u) * ((int32_t)LK_HH - (d < 0 ? -d : d)) / (int32_t)LK_HH;
}

/* the device page's header colours, then the menu's (Paper, #1861, D-1481: the footer's sand at the top too, night ink, a
 * rust page dash): the sections and the bands between them, the names' ink, the first section's dashes (current, other),
 * the second's, the stack's bar */
#define C24_RUST 0x8E2E22u
enum { HDC_INK = 5, HDC_D1, HDC_D1_OFF, HDC_D2, HDC_D2_OFF, HDC_STACK, HDC_N };
static const uint16_t HEAD_C[2][HDC_N] = {
    {P_SEC1, P_STRIP, P_SEC2, P_STRIP, P_SEC3, P_INK, P_GOLD, P_SEC1_OFF, P_SKY, P_SEC2_OFF, P_MIST},
    {P_SAND, P_NIGHT, RGB565(MIX24(C24_SAND, C24_NIGHT, 820u)), P_NIGHT, RGB565(MIX24(C24_SAND, C24_NIGHT, 660u)), P_NIGHT, P_NIGHT,
     RGB565(MIX24(C24_SAND, C24_NIGHT, 700u)), RGB565(C24_RUST), RGB565(MIX24(C24_SAND, C24_NIGHT, 600u)), RGB565(MIX24(C24_SAND, C24_NIGHT, 380u))}};

/* the header's scanline y, w px wide (the screen's 240; the controls sheet's card: narrower, D-1950) */
static void head_row(const head_t *h, uint32_t y, uint16_t *row, uint32_t w)
{
    uint32_t x = 0, i;
    const uint16_t *c = HEAD_C[h->mode == HM_GLO];
    if (h->mode != HM_DEV && h->mode != HM_GLO) {
        uint16_t bg = h->mode == HM_LIST ? P_SEA : P_STRIP;
        for (i = 0; i < w; i++)
            row[i] = bg;
        if (h->mode == HM_LIST)
            text_at(row, 240, &FONT_H, y, BAND_BASE, h->a, (240u - text_w(&FONT_H, h->a, -1)) / 2u, P_NIGHT);
        else
            text_at(row, 240, &FONT_H, y, BAND_BASE, h->a, 8u, P_FAINT);
        return;
    }
    {                                                   /* the sections and the bands between them, their edges blended */
        int32_t t = head_tri(y), e[4], hi;
        e[0] = h->xd + t;
        e[1] = e[0] + 40;
        e[2] = h->xs + t;
        e[3] = e[2] + 40;
        for (i = 0; i < 5u; i++) {
            hi = i < 4u ? e[i] : (int32_t)w * 16;
            for (; (int32_t)(x + 1u) * 16 <= hi && x < w; x++)
                row[x] = c[i];
            if (i < 4u && x < w && (int32_t)x * 16 < hi) {   /* (the pixel the edge crosses: by how much of it) */
                row[x] = mix565(c[i], c[i + 1u], (uint32_t)(hi - (int32_t)x * 16));
                x++;
            }
        }
    }
    {
        uint32_t px = ((uint32_t)h->xd + (LK_AD + 6u) * 16u + 8u) >> 4;   /* the group's name: the second section + A + 6 */
        text_at(row, 240, &FONT_H, y, HEAD_BASE, h->a, 6u, h->off & 1u ? P_DIM : c[HDC_INK]);
        if (h->clear) {
            text_at(row, 240, &FONT_S, y, BASE6(LK_HH - 15u, FONT_S_PX), "REC TWICE", px, P_SKY);
            text_at(row, 240, &FONT_S, y, BASE6(LK_HH + 15u, FONT_S_PX), h->b, px, P_INK);
        } else
            text_at(row, 240, &FONT_H, y, HEAD_BASE, h->b, px, h->off & 2u ? P_DIM : c[HDC_INK]);
        if (y >= LK_HH - 7u && y < LK_HH - 4u) {        /* the dashes: 3 px, their bottom 4 above the header's; in MODERN
                                                         * every section has its row (D-1954): none to count, one unlit
                                                         * dash (LEGACY's sandbox header as 1.44's: D-1961) */
            dashes_onto(row, 6, (h->xd - 64) >> 4, 2u, h->nd ? h->nd : ctl_modern, h->nd ? h->cd : -1, c[HDC_D1], c[HDC_D1_OFF]);
            if (!h->clear)
                dashes_onto(row, (int32_t)px, (h->xs - 64) >> 4, 2u, h->ng ? h->ng : ctl_modern, h->ng ? h->cg : -1, c[HDC_D2],
                            c[HDC_D2_OFF]);
        }
    }
    if (h->solo) {
        w -= h->solo;
        text_at(row, 240, &FONT_S, y, BASE6(LK_HH, FONT_S_PX), "SOLO", w, c[HDC_INK]);
    }
    if (y >= LK_SI && y < LK_HH - LK_SI) {              /* the stack: a bar per page of the group, the left edge along the notch */
        uint32_t n = h->ns ? h->ns : 1u, span = LK_HH - 2u * LK_SI, k, l;
        for (k = 0; k < n; k++) {
            uint32_t y0 = (2u * (LK_SI * n + k * (span + LK_SG)) + n) / (2u * n),
                     y1 = (2u * (LK_SI * n + k * (span + LK_SG) + span - LK_SG * (n - 1u)) + n) / (2u * n);
            if (y >= y0 && y < (y1 > y0 ? y1 : y0 + 1u)) {
                l = ((uint32_t)h->xs + (uint32_t)head_tri(y) + (LK_SG + 1u) * 16u + 8u) >> 4;
                for (x = l; x < w - 4u; x++)
                    row[x] = n == 1u || k == h->cs ? c[HDC_STACK] : P_DARK;
                break;
            }
        }
    }
}

/* the header, its columns x0..x1 (every row) */
static void line_out(uint32_t x0, uint32_t y, uint32_t w, uint32_t s0, uint32_t s1);
static void head_out(const head_t *h, uint32_t x0, uint32_t x1)
{
    uint32_t y;
    for (y = 0; y < LK_HH; y++) {
        head_row(h, y, lcd_line, 240u);
        line_out(0, y, 240, x0, x1);
    }
    hd_drawn = *h;
    hd_ok = 1;
}

/* the header, whole (header_draw: the page's own; a message's end) or only the sections that changed since it was drawn:
 * the stack for another page of the group, the second section for another group, the first for another device; all of
 * it when a boundary moves */
static void head_draw(int whole)
{
    head_t h;
    int32_t a = 240, b = 0;
    if (msg_part)                                       /* (a message's end, MODERN: only what it took, msg_slot) */
        whole = 0;
    head_layout(&h);
    if (whole || !hd_ok || h.mode != hd_drawn.mode || h.xd != hd_drawn.xd || h.xs != hd_drawn.xs || h.mode != HM_DEV) {
        if (whole || !hd_ok || memcmp(&h, &hd_drawn, sizeof h))
            head_out(&h, 0, 240);
        return;
    }
    if (h.nd != hd_drawn.nd || h.cd != hd_drawn.cd || !str_eq(h.a, hd_drawn.a)) {
        a = 0;
        b = (h.xd + (int32_t)LK_AD * 16 + 40 + 15) >> 4;
    }
    if (h.clear != hd_drawn.clear || h.ng != hd_drawn.ng || h.cg != hd_drawn.cg || !str_eq(h.b, hd_drawn.b)) {
        a = a < (h.xd >> 4) - 1 ? a : (h.xd >> 4) - 1;
        b = b > (h.xs + (int32_t)LK_AD * 16 + 40 + 15) >> 4 ? b : (h.xs + (int32_t)LK_AD * 16 + 40 + 15) >> 4;
    }
    if (h.ns != hd_drawn.ns || h.cs != hd_drawn.cs || h.solo != hd_drawn.solo) {
        a = a < (h.xs >> 4) ? a : (h.xs >> 4);
        b = 240;
    }
    if (a < b)
        head_out(&h, (uint32_t)(a < 0 ? 0 : a), (uint32_t)(b > 240 ? 240 : b));
}

/* the header's band is the page's (no message, no OVERLOAD or LOAD ERR, no palette switch waiting: ui.c's NEXT bar) */
static int head_free(void) { return !msg_until && !eng_overload && !load_err && pal_next == PAL_NONE; }

/* MODERN: a signature of the header as the page would draw it now (D-2042: a message ends when what it covers changes) */
static uint32_t head_sig(void)
{
    head_t h;
    uint32_t i, m = page;
    head_layout(&h);
    for (i = 0; i < sizeof h; i++)
        m = m * 33u + ((const uint8_t *)&h)[i];
    return m;
}

/* MODERN's messages (D-1976): the header's second and third sections turn ivory and hold the message, one line or two
 * (cut after ':', '?' or '.', else at the last space that fits), a FONT_S em after the chevron's point; the first section
 * stays as it is, so the device or track and its ARM / REC stay on screen (STEPS: the track takes the first section
 * meanwhile, its pattern giving way). Only the columns from the band before the second section are sent when the first
 * section is drawn already. Not the menu's sand header, sandbox mode or a page without the chevron header: 0, the bar as
 * before */
#define MSG_PAD 13u                                     /* the em after the point: FONT_S's height */
static void msg_split(char *a, char *b, uint32_t max)
{
    uint32_t n = str_len(a), i, cut = 0;
    b[0] = 0;
    if (text_w(&FONT_S, a, -1) <= max)
        return;
    for (i = 1; i + 1u < n && !cut; i++)
        if ((a[i - 1u] == ':' || a[i - 1u] == '?' || a[i - 1u] == '.') && a[i] == ' ' && text_w(&FONT_S, a, (int32_t)i) <= max)
            cut = i;
    for (i = n; i > 1u && !cut; i--)
        if (a[i - 1u] == ' ' && text_w(&FONT_S, a, (int32_t)i - 1) <= max)
            cut = i - 1u;
    if (cut) {
        put0(b, a + cut + 1u);
        a[cut] = 0;
        fit(b, &FONT_S, max);
    }
    fit(a, &FONT_S, max);
}
static int msg_slot(const char *s)
{
    head_t h;
    char a[40], b[40];
    uint32_t y, x, px, x0;
    int whole;
    if (page == PAGE_MENU || (sb_on && page == 0u) || !(dev_like() || seq_headed()) || eng_overload || load_err
        || pal_next != PAL_NONE)
        return 0;
    head_layout(&h);
    if (h.mode != HM_DEV)
        return 0;
    if (msg_head) {                                     /* (a note, ui_note: the first section names it, the rest stays) */
        put(h.a, s)[0] = 0;
        h.off = (uint8_t)(msg_head - 1u);
        /* Keep the whole action (especially SOLO OFF). If the two labels cannot fit,
         * leave just the page dashes rather than cutting either the action or the range. */
        h.bmin = 0;
        if (text_w(&FONT_H, h.a, -1) + text_w(&FONT_H, h.b, -1) + h.solo > 240u - 2u * LK_AD - 40u)
            h.b[0] = 0;
        head_widths(&h);
        head_out(&h, 0, 240);
        hd_drawn = h;
        hd_drawn.b[0] = 1;                              /* (its end draws the header whole: msg_x0 0) */
        hd_ok = 1;
        msg_x0 = 0;
        return 1;
    }
    h.clear = 0;
    h.b[0] = 0;                                         /* (the names it covers are not drawn under it: the screen's text
                                                         * would list them) */
    if (h.xd > (int32_t)(104u * 16u)) {                 /* (a long first name gives the message its share back) */
        h.xd = (int32_t)(104u * 16u);
        fit(h.a, &FONT_H, 104u - 14u);
    }
    whole = !hd_ok || hd_drawn.mode != HM_DEV || hd_drawn.xd != h.xd || hd_drawn.nd != h.nd
            || hd_drawn.cd != h.cd || (hd_drawn.off & 1u) != (h.off & 1u) || !str_eq(hd_drawn.a, h.a);
    px = ((uint32_t)h.xd + (LK_AD + 6u + MSG_PAD) * 16u + 8u) >> 4;
    put(a, s)[0] = 0;
    msg_split(a, b, 240u - 6u - px);
    x0 = whole ? 0u : ((uint32_t)h.xd + 40u) >> 4;
    for (y = 0; y < LK_HH; y++) {
        int32_t e = h.xd + head_tri(y) + 40;
        head_row(&h, y, lcd_line, 240u);
        x = (uint32_t)e >> 4;
        if ((uint32_t)e & 15u)
            lcd_line[x] = mix565(P_STRIP, C_FG, (uint32_t)e & 15u), x++;
        for (; x < 240u; x++)
            lcd_line[x] = C_FG;
        if (b[0]) {
            text_at(lcd_line, 240, &FONT_S, y, BASE6(LK_HH - 15u, FONT_S_PX), a, px, P_NIGHT);
            text_at(lcd_line, 240, &FONT_S, y, BASE6(LK_HH + 15u, FONT_S_PX), b, px, P_NIGHT);
        } else
            text_at(lcd_line, 240, &FONT_S, y, BASE6(LK_HH, FONT_S_PX), a, px, P_NIGHT);
        line_out(0, y, 240, x0, 240);
    }
    hd_drawn = h;                                       /* (what shows: the first section; the rest never matches, so the
                                                         * header's next draw puts back what the message took) */
    hd_drawn.b[0] = 1;
    hd_drawn.ns = 0xFFu;
    hd_ok = 1;
    msg_x0 = (uint8_t)(((uint32_t)h.xd + 40u) >> 4);
    return 1;
}

/* the top bar of page 0, GLO and ENV (ui.c header_draw): the device page's header; ENV's bar */
static void pages_strip(void)
{
    if (page == PAGE_ENV && !ctl_modern) {              /* the environment: ENVIRONMENT and the patch, on lilac */
        char nm[32], *q = nm;
        if (cur_preset < bank_slots) {
            q = put2(q, (int32_t)cur_preset + 1);
            *q++ = ' ';
        }
        put0(q, patch_label ? patch_label : "");
        nm[22] = 0;
        bar_fill(P_LILAC);
        text_bc(&FONT_S, 8, 3, "ENVIRONMENT", P_NIGHT, P_LILAC, 100, TA_LEFT);
        text_bc(&FONT_S, 108, 3, nm, P_NIGHT, P_LILAC, 124, TA_RIGHT);
        return;
    }
    head_draw(1);
}

/* a page before its device's first heading: its section carries the device's name, which the header already shows */
static int pages_unheaded(const ppage_t *pg, const pdev_t *d)
{
    uint32_t i;
    if (pg->nlen != d->nlen)
        return 0;
    for (i = 0; i < pg->nlen; i++)
        if (pg->name[i] != d->name[i])
            return 0;
    return 1;
}

/* ---- the bars: K1..K4's rows, four full-width bars in the knob's hue. The area they share (g_y0..g_y1: the device page's
 * between the header and the footer, 4 px from each; GLO's and the sandbox page's smaller) gives four equal heights,
 * ROW_GAP apart. A bar: the panel colour, filled to its value in the hue mixed 40 % with it and edged LK_ET px in the
 * hue, an ivory tick where modulation has the parameter now; an accent tab in the hue at LK_VP, 45 % of the bar high;
 * the name after it, the value and its unit right. A row the page lacks: the strip's colour */
static uint32_t g_y0 = LK_HH + 4u, g_y1 = FOOT_Y - 4u;
static void geo_set(uint32_t y0, uint32_t y1)
{
    g_y0 = y0;
    g_y1 = y1;
}
static uint32_t row_y(uint32_t k) { return (4u * g_y0 + k * (g_y1 - g_y0 + ROW_GAP) + 2u) / 4u; }
static uint32_t row_h(void) { return (g_y1 - g_y0 - 3u * ROW_GAP + 2u) / 4u; }
/* the device page's and the menu's area for the bars: above the hint line (LK_HINT, page_row) */
#define LK_HINT 14u                                     /* the hint line's band above the footer: FONT_S's line */
static void geo_page(void) { geo_set(LK_HH + 4u, FOOT_Y - 4u - LK_HINT); }

/* what a bar shows; grid: a Matrix column's row (#525), its four pins `amt` (Q16) and the column the page turns `cur` */
typedef struct {
    uint8_t used, grid, cur;
    char name[24], num[20], unit[8];
    uint32_t base, live, nx, vx, ux;
    int32_t amt[MATRIX_NOUT];
} bar_t;

/* ---- a Matrix's grid (#525, docs/ARCHITECTURE.md "Matrix"): a page whose four rows are the pins of one Matrix output, in1..in4
 * in order (a plain Matrix device's pages are its columns: ALGO picks the column, K1..K4 turn its pins), draws the whole
 * 4 x 4 grid instead of four bars. Bar k is input k's row: its tab and name (IN1..IN4), its four cells (one per output,
 * left to right), each filled from its middle to its amount (right for above 0, left for below) in the knob's hue, the
 * page's column framed; the framed cell's value on the right */
#define MX_X0 44u                                     /* the first cell's x in the bar */
#define MX_CW 26u                                     /* a cell's width */
#define MX_GAP 3u
#define MX_END (MX_X0 + MATRIX_NOUT * MX_CW + (MATRIX_NOUT - 1u) * MX_GAP)
#define MX_IN 4u                                      /* a cell's inset from the bar's top and bottom */
/* the Matrix output whose column page pg is, -1 when it is no such page */
static int page_grid(const ppage_t *pg)
{
    uint32_t k, m;
    if (!pg || pg->nrows != PG_ROWS || (pg->par[0] & POLY_ROW) || eng_type(m = pg->mod[0]) != T_MATRIX || pg->par[0] % MATRIX_NOUT)
        return -1;
    for (k = 1; k < PG_ROWS; k++)
        if (pg->mod[k] != m || pg->par[k] != pg->par[0] + k)
            return -1;
    return pg->par[0] / MATRIX_NOUT;
}
static uint32_t bar_nb(void) { return BASE6(row_h() + 2u, LK_NS); }   /* the name's baseline in the bar */
static uint32_t bar_vb(void) { return BASE6(row_h() + 2u, LK_VS); }   /* the value's */
static uint32_t bar_ub(void) { return BASE6(row_h() + 6u, LK_US); }   /* the unit's */
/* the band of rows that holds the value and the unit */
static uint32_t bar_vr0(void)
{
    uint32_t a = bar_vb() - FONT_V.base, b = bar_ub() - FONT_F.base;
    return a < b ? a : b;
}
static uint32_t bar_vr1(void)
{
    uint32_t a = bar_vb() - FONT_V.base + FONT_V.h, b = bar_ub() - FONT_F.base + FONT_F.h, r = a > b ? a : b;
    return r > row_h() ? row_h() : r;
}

/* where its type goes: name and num cut to fit, the x of each */
static void bar_layout(bar_t *b)
{
    uint32_t uw, vw, vr;
    b->nx = LK_VP + 10u;
    b->vx = b->ux = 0;
    if (!b->used)
        return;
    uw = b->unit[0] ? text_w(&FONT_F, b->unit, -1) : 0u;
    b->ux = BAR_W - 6u - uw;
    vr = b->unit[0] ? b->ux - 3u : BAR_W - 6u;
    if (b->grid) {                                      /* the name before the cells, the value after them */
        fit(b->name, &FONT_N, MX_X0 - b->nx - 3u);
        fit(b->num, &FONT_V, vr > MX_END + 4u ? vr - MX_END - 4u : 0u);
        b->vx = vr - text_w(&FONT_V, b->num, -1);
        return;
    }
    {                                                   /* the value: up to 110 px, or the room a short name leaves (D-200,
                                                         * #1861: CONNECTING whole after FM-1 LINK) */
        uint32_t nw = b->nx + text_w(&FONT_N, b->name, -1) + 6u;
        fit(b->num, &FONT_V, vr > nw + 110u ? vr - nw : 110u);
    }
    vw = text_w(&FONT_V, b->num, -1);
    b->vx = vr - vw;
    fit(b->name, &FONT_N, b->vx > b->nx + 6u ? b->vx - b->nx - 6u : 0u);
}

/* a grid row's scanline r (bar k: input k) into p[0..BAR_W): the panel, and inside MX_IN the four cells: the strip's colour
 * (the page's column: the track's, framed in ivory), a faint tick in the middle, the fill from it to the amount edged in
 * the hue */
static void grid_row(const bar_t *b, uint32_t k, uint32_t r, uint16_t *p)
{
    uint32_t i, c, h = row_h();
    for (i = 0; i < BAR_W; i++)
        p[i] = P_PANEL;
    if (r < MX_IN || r + MX_IN >= h)
        return;
    for (c = 0; c < MATRIX_NOUT; c++) {
        uint32_t x0 = MX_X0 + c * (MX_CW + MX_GAP), mid = x0 + MX_CW / 2u, len, f0, f1;
        int32_t a = clampi(b->amt[c], -ENG_ONE, ENG_ONE);
        int cur = c == b->cur, rim = cur && (r == MX_IN || r + MX_IN + 1u == h);
        len = (uint32_t)(((int64_t)(a < 0 ? -a : a) * (MX_CW / 2u) + 32768) >> 16);
        f0 = a < 0 ? mid - len : mid;
        f1 = a < 0 ? mid : mid + len;
        for (i = x0; i < x0 + MX_CW; i++) {
            uint16_t px = cur ? P_TRACK : P_STRIP;
            if (i >= f0 && i < f1)
                px = (a < 0 ? i < f0 + LK_ET : i + LK_ET >= f1) ? KNOB_HUE[k] : KNOB_FILL[k];
            else if (i == mid)
                px = P_FAINT;
            if (rim || (cur && (i == x0 || i + 1u == x0 + MX_CW)))
                px = P_INK;
            p[i] = px;
        }
    }
}

/* bar k's scanline r into row[], the bar from row[ox] on (row[] is ox + BAR_W wide at least) */
static void bar_row(const bar_t *b, uint32_t k, uint32_t r, uint16_t *row, uint32_t ox)
{
    uint32_t i, h = row_h(), base = b->base > BAR_W ? BAR_W : b->base, live = b->live > BAR_W ? BAR_W : b->live, w = ox + BAR_W;
    uint16_t hue = KNOB_HUE[k], *p = row + ox;
    if (!b->used) {
        for (i = 0; i < BAR_W; i++)
            p[i] = P_STRIP;
        text_at(row, w, &FONT_N, r, bar_nb(), "-", ox + b->nx, P_FAINT);
        return;
    }
    if (b->grid) {
        grid_row(b, k, r, p);
        base = live = 0;
    } else {
        for (i = 0; i < BAR_W; i++)
            p[i] = i < base ? KNOB_FILL[k] : P_PANEL;
        for (i = base > LK_ET ? base - LK_ET : 0u; i < base; i++)   /* the fill's edge */
            p[i] = hue;
    }
    if (live != base && r >= 4u && r + 4u < h) {        /* modulated: where the parameter is now (2 px, inside the bar) */
        uint32_t t = live < 1u ? 1u : live > BAR_W - 1u ? BAR_W - 1u : live;
        p[t - 1u] = p[t] = P_INK;
    }
    {
        uint32_t ah = (h * 45u + 50u) / 100u, ty = (h - ah + 1u) / 2u;
        if (r >= ty && r < ty + ah)
            for (i = LK_VP; i < LK_VP + 4u; i++)
                p[i] = hue;
    }
    text_at(row, w, &FONT_N, r, bar_nb(), b->name, ox + b->nx, P_INK);
    text_at(row, w, &FONT_V, r, bar_vb(), b->num, ox + b->vx, P_INK);
    if (b->unit[0])
        text_at(row, w, &FONT_F, r, bar_ub(), b->unit, ox + b->ux, P_MIST);
}

/* ---- PRESET's toast (#170): the footer grows to LK_TOH px of sand for LK_TMS: the slot's number ("07.") left, the
 * patch's name right, and a dash per filled slot of the bank along its bottom (the current one night): up to 32 in a row,
 * more in two (4 px taller). It is drawn first, the page around it; when it goes, only its band is drawn again */
static uint32_t toast_until;
static uint8_t toast_scr;                               /* it is on the screen (the page leaves its rows alone) */
static uint32_t toast_top = 240u;                       /* its first row while it shows */
static uint32_t toast_slot = UINT32_MAX;                /* the slot its drawn band names (a faster turn: drawn again) */
static int toast_wanted(void)                           /* (MODERN: on every page but the settings, D-1934) */
{
    return toast_until && fm1_ms < toast_until && !sb_on && (page == 0u || (ctl_modern && page != PAGE_MENU));
}
static int toast_up(void) { return toast_scr && toast_wanted(); }
static void toast_end(void) { toast_until = 0; }

/* the bank's filled slots, and where the current one is among them (-1 none) */
static uint32_t bank_filled(int32_t *at)
{
    uint64_t b = bank_mask;
    uint32_t n = 0, i;
    *at = -1;
    for (i = 0; i < 64u && b >> i; i++)
        if (b >> i & 1u) {
            if (i == cur_preset)
                *at = (int32_t)n;
            n++;
        }
    return n;
}

/* the toast's scanline y (>= toast_top) */
static void toast_row(uint32_t y, uint16_t *row)
{
    int32_t at;
    uint32_t i, f = bank_filled(&at), h = 240u - toast_top,
             y2 = (uint32_t)((int32_t)(480u - h - 2u) + 2 * LK_TNY), base, by = 240u - LK_TDB - LK_TDH;
    const font_t *ft = &FONT_T;
    char num[8], nm[32], *q = num;
    for (i = 0; i < 240u; i++)
        row[i] = P_SAND;
    if (cur_preset < bank_slots) {
        q = put2(q, (int32_t)cur_preset + 1);
        *q++ = '.';
    }
    *q = 0;
    caps(nm, patch_label && patch_label[0] ? patch_label : "EMPTY", patch_label && patch_label[0] ? str_len(patch_label) : 5u, 24);
    if (text_w(ft, num, -1) + 10u + text_w(ft, nm, -1) > 240u - 2u * LK_TSP)
        ft = &FONT_V;                                   /* a long name: the bars' value size, so it is whole (PLUCKED STRING) */
    base = BASE6(y2, ft == &FONT_T ? LK_TTS : LK_VS);
    fit(nm, ft, 240u - 2u * LK_TSP - text_w(ft, num, -1) - 10u);
    text_at(row, 240, ft, y, base, num, LK_TSP, P_NIGHT);
    text_at(row, 240, ft, y, base, nm, 240u - LK_TSP - text_w(ft, nm, -1), P_NIGHT);
    if (f <= 32u) {
        if (y >= by && y < by + LK_TDH)
            dashes_onto(row, LK_TSP, 240 - (int32_t)LK_TSP, LK_TDG, f, at, P_NIGHT, P_SLOT_OFF);
    } else {                                            /* two rows, balanced: ceil(f / 2) on top */
        uint32_t r1 = (f + 1u) / 2u, ty = by - LK_TDH - 2u;
        if (y >= ty && y < ty + LK_TDH)
            dashes_onto(row, LK_TSP, 240 - (int32_t)LK_TSP, LK_TDG, r1, at < (int32_t)r1 ? at : -1, P_NIGHT, P_SLOT_OFF);
        if (y >= by && y < by + LK_TDH)
            dashes_onto(row, LK_TSP, 240 - (int32_t)LK_TSP, LK_TDG, f - r1, at >= (int32_t)r1 ? at - (int32_t)r1 : -1, P_NIGHT, P_SLOT_OFF);
    }
}

/* PRESET loaded a patch: its toast from now on (drawn by the next pass, first) */
static void toast_start(void)
{
    int32_t at;
    toast_until = fm1_ms + LK_TMS;
    toast_scr = 0;                                      /* (another patch's over the last one: drawn again) */
    toast_top = 240u - LK_TOH - (bank_filled(&at) > 32u ? 4u : 0u);
}

/* the toast, first: its band, whole; from then on the page draws around it */
static void toast_first(void)
{
    uint32_t y;
    ut_begin(UT_TOAST);
    for (y = toast_top; y < 240u; y++) {
        toast_row(y, lcd_line);
        lcd_line_out(0, y, 240);
    }
    toast_scr = 1;
    toast_slot = cur_preset;
    ut_end(UT_TOAST);
}

/* MODERN (D-1934): the toast over a page that draws itself (STEPS, SONG), after its draw: kept off by the overlay's bar
 * (lcd_ovl.h OVL_HELD across the whole width from toast_top, toast_clip) so the page's redraws go around it; drawn again
 * when a held layer took the overlay meanwhile; its time up (or a device page reached), the page whole again */
static int toast_clip(void) { return lcd_ovl == OVL_HELD && lcd_ovl_kx == 240u && lcd_ovl_by == toast_top; }
static void toast_over(void)
{
    if (pg_patch_ask)
        pages_ensure();                                 /* (a load the page did not build yet: its toast now) */
    if (!dev_like() && toast_wanted()) {
        if (toast_clip() && (!toast_scr || toast_slot != cur_preset)) {   /* PRESET turned faster than the toast:
                                                                           * the patch it landed on, never a stale name */
            lcd_ovl_self = 1;
            toast_first();
            lcd_ovl_self = 0;
        } else if (lcd_ovl == OVL_NONE) {
            lcd_ovl = OVL_HELD;
            lcd_ovl_kx = 240u;
            lcd_ovl_ky1 = OVL_SY1;
            lcd_ovl_by = (uint8_t)toast_top;
            lcd_ovl_self = 1;
            toast_first();
            lcd_ovl_self = 0;
        }
        return;
    }
    if (toast_clip()) {
        lcd_ovl = OVL_NONE;
        lcd_ovl_by = 240u;
        toast_scr = 0;
        ui_full = 1;
    }
}

/* ---- the footer (LK_FH high, sand): the sound's name (N7, snd_name: its engines' presets joined with " + ", each with its
 * live asterisk; none named: the patch's name; ARM / REC and the track while one is armed; the edited dot before
 * whichever while the patch has changes that are not saved, #1931; nothing while the keys are wired, D-1494), the tempo
 * and a quarter note ("MIDI" on MIDI clock), the help hint HELP: [OCT-]+[OCT+] (D-1494: the octave and a kit's drum bank
 * show on the OCT lights, oct_leds.h) and the battery, spread from margin to margin. In sandbox mode (D-232)
 * the same on gold, with SANDBOX in place of the name and the editor's tempo (sandbox_ui.c sb_foot). The battery: 0..3
 * bars, a bolt on USB power, red when empty. Left of it while GLO > SOUND > OUTPUT > 3.5MM OUT is OFF (#631, D-925): a red
 * speaker with an X, the speaker and the jack silent */
static void sb_foot(char *name, char *tempo);           /* sandbox_ui.c */
enum { CLIP_CLEAR, CLIP_HIT, CLIP_ADVICE, CLIP_ADJUST };
static uint8_t clip_phase;
typedef struct {
    uint8_t mode, rec, off;                             /* 1: sandbox, 2: mix warning; REC in red; 3.5MM OUT OFF mark */
    char a[40], t[8], o[12];                            /* the name, the tempo, the help hint */
    char v[4];                                          /* MODERN: the octave while it is not 0, after the tempo's note
                                                         * (+1, -2: D-1977) */
    uint32_t xa, xt, xo;                                /* where each goes */
} foot_t;
static uint32_t ft_drawn;                               /* the hash of the footer as drawn (0: not on the screen) */
#define BATT_FX (240u - 6u - 13u)                       /* the battery's x: 11 x 6 and its nub 2 px */
#define BATT_FY (FOOT_MID - 3u)
#define OFF_FW 9u                                       /* 3.5MM OUT OFF's mark (#631): 9 x 6, 3 px left of the battery */
#define OFF_FX (BATT_FX - 3u - OFF_FW)
static const char OFF_MARK[6][10] = {"..#......", ".##.#..#.", "###..##..", "###..##..", ".##.#..#.", "..#......"};
static int seq_arm_label(char *out, int *rec);          /* (seq_ui.c) */
static const uint8_t NOTE_A[9][6] = {                   /* the quarter note as the mock draws it (4-bit coverage), x - 1 .. x + 4 */
    {0, 0, 0, 0, 6, 9}, {0, 0, 0, 0, 6, 9}, {0, 0, 0, 0, 6, 9}, {0, 0, 0, 0, 6, 9}, {0, 0, 0, 0, 6, 9},
    {0, 3, 11, 14, 12, 9}, {2, 15, 15, 15, 15, 10}, {3, 15, 15, 15, 14, 2}, {0, 11, 15, 12, 2, 0}};

static uint32_t foot_layout(foot_t *f)
{
    uint32_t h = 2166136261u, wa, wt, wo, wm, gap16, i, ed = 0;
    int panel = eng_find(T_FM1), rec = 0, named = 0;
    const char *s;
    memset(f, 0, sizeof *f);
    f->off = out_off;
    if (ctl_modern && !page && clip_phase) {
        f->mode = 2;
        f->xa = 6;
        put0(f->a, clip_phase == CLIP_ADVICE ? "MIX CLIP: LOWER TRACKS" : "MIX CLIP");
        goto hash;
    }
    wm = f->off ? OFF_FW + 3u : 0u;                     /* (the mark's room, taken from the spaces and the name) */
    if (sb_on && page == 0u) {                          /* sandbox mode (D-232): SANDBOX where the name goes, on gold, and the
                                                         * editor's tempo */
        f->mode = 1;
        sb_foot(f->a, f->t);
    } else {
        if (seq_arm_label(f->a, &rec)) {                /* a track armed (#139): ARM / REC and its name */
            f->rec = (uint8_t)rec;
            caps(f->a, f->a, str_len(f->a), 30);
        } else {
            named = 1;                                  /* the sound's name (N7, snd_name), fitted below */
        }
        ed = m1_edited ? ED_ADV(&FONT_F) : 0u;          /* (the edited dot's room, taken from the name) */
        if (eng_clock_is_external())
            put0(f->t, "MIDI");
        else
            fmt_int(f->t, panel >= 0 ? (eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16 : 120);
        if (ctl_modern && octave)
            oct_text(f->v);
    }
    {
        put0(f->o, MSG_FOOT_HELP);
        wt = text_w(&FONT_F, f->t, -1) + 8u + (f->v[0] ? text_w(&FONT_F, f->v, -1) + 4u : 0u);
        wo = text_w(&FONT_F, f->o, -1);
        {
            if (named)
                (void)snd_name(f->a, &FONT_F, 240u - 12u - 13u - wm - wt - wo - 3u * 6u - ed);
            else
                fit(f->a, &FONT_F, 240u - 12u - 13u - wm - wt - wo - 3u * 6u - ed);
            if (ed) {                                   /* the edited dot before the name (font_bc.c ED_DOT) */
                for (i = str_len(f->a) < sizeof f->a - 2u ? str_len(f->a) : sizeof f->a - 2u, f->a[i + 1u] = 0; i; i--)
                    f->a[i] = f->a[i - 1u];
                f->a[0] = ED_DOT[0];
            }
            wa = text_w(&FONT_F, f->a, -1);
        }
        gap16 = (228u - wa - wt - wo - 13u - wm) * 16u / 3u;  /* (space between: the battery ends at the right margin) */
        f->xa = 6u;
        f->xt = 6u + ((wa * 16u + gap16 + 8u) >> 4);
        f->xo = 6u + (((wa + wt) * 16u + 2u * gap16 + 8u) >> 4);
    }
hash:
    for (s = (const char *)f; s < (const char *)(f + 1); s++)   /* (what it shows, the battery apart: foot_batt) */
        h = (h ^ (uint8_t)*s) * 16777619u;
    return h | 1u;
}

/* the battery's pixel x, y of the footer (0: the footer's ground) */
static uint16_t batt_px(uint32_t x, uint32_t y, uint8_t lvl)
{
    static const char BOLT[4][10] = {"....##...", "..####...", "...####..", "...##...."};
    uint16_t ink = lvl == 0u ? P_WARN : P_NIGHT;
    if (lvl == BATT_NONE || x > 12u || y > 5u)
        return 0;
    if (x >= 11u)                                       /* the nub */
        return y >= 2u && y <= 3u ? ink : 0;
    if (x == 0u || x == 10u || y == 0u || y == 5u)
        return ink;                                     /* the outline */
    if (lvl == BATT_USB)
        return BOLT[y - 1u][x - 1u] == '#' ? ink : 0;
    return y >= 2u && y <= 3u && x >= 2u && (x - 2u) % 3u != 2u && (x - 2u) / 3u < lvl ? ink : 0;   /* bar k: x 2 + 3k */
}

/* the footer's scanline y */
static void foot_row(const foot_t *f, uint32_t y, uint16_t *row)
{
    uint32_t i;
    uint8_t lvl = batt_shown();
    for (i = 0; i < 240u; i++)
        row[i] = f->mode ? P_GOLD : P_SAND;
    text_at(row, 240, &FONT_F, y, FOOT_BASE, f->a, f->xa, f->rec ? P_WARN : P_NIGHT);
    if (f->mode != 2) {
        uint32_t nx = f->xt + text_w(&FONT_F, f->t, -1) + 2u;
        text_at(row, 240, &FONT_F, y, FOOT_BASE, f->t, f->xt, P_INK2);
        text_at(row, 240, &FONT_F, y, FOOT_BASE, f->v, nx + 8u, P_INK2);
        text_at(row, 240, &FONT_F, y, FOOT_BASE, f->o, f->xo, P_INK2);
        if (y + 5u >= FOOT_MID && y <= FOOT_MID + 3u)   /* the quarter note: rows -5..3 around the middle */
            for (i = 0; i < 6u; i++) {
                uint32_t a = NOTE_A[y + 5u - FOOT_MID][i];
                if (a && nx + i >= 1u)
                    row[nx + i - 1u] = mix565(P_INK2, row[nx + i - 1u], a + (a > 7u ? 1u : 0u));
            }
    }
    if (y >= BATT_FY && y < BATT_FY + 6u) {
        for (i = 0; i < 13u; i++) {
            uint16_t c = batt_px(i, y - BATT_FY, lvl);
            if (c)
                row[BATT_FX + i] = c;
        }
        if (f->off && y == BATT_FY)                     /* (the device test mode's SCREEN reads the mark as a text) */
            scr_pend(OFF_FX, OFF_FW, 6u, MSG_FOOT_OUT35_OFF, -1);
        for (i = 0; f->off && i < OFF_FW; i++)
            if (OFF_MARK[y - BATT_FY][i] == '#')
                row[OFF_FX + i] = P_WARN;
    }
}

/* the footer, whole (or when what it shows changed: whole 0) */
static void foot_draw(int whole)
{
    foot_t f;
    uint32_t h = foot_layout(&f), y;
    if (!whole && h == ft_drawn && batt_drawn == batt_shown())
        return;
    for (y = FOOT_Y; y < 240u; y++) {
        foot_row(&f, y, lcd_line);
        line_out(0, y, 240, 0, 240);
    }
    if (!toast_up()) {
        ft_drawn = h;
        batt_drawn = batt_shown();
    }
}

/* the battery's level changed (ui.c batt_mark_sync): its cell alone */
static void foot_batt_sync(void)
{
    foot_t f;
    uint32_t y;
    if (!ft_drawn || toast_up())
        return;                                         /* (not on the screen: drawn with the footer) */
    (void)foot_layout(&f);
    for (y = BATT_FY; y < BATT_FY + 6u; y++) {
        foot_row(&f, y, lcd_line);
        line_out(0, y, 240, BATT_FX, BATT_FX + 13u);
    }
    batt_drawn = batt_shown();
}

/* lcd_line holds a scanline of the page at y, its pixel 0 at screen x x0 and w px wide: its pixels s0..s1 out (the
 * buffer is then the LCD's and lcd_line the other one), none while PRESET's toast stays on the screen over that row */
static void line_out(uint32_t x0, uint32_t y, uint32_t w, uint32_t s0, uint32_t s1)
{
    uint16_t *row = lcd_line;
    uint32_t i;
    if (toast_up()) {
        if (y >= toast_top) {
            scr_npend = 0;                              /* (its texts were not drawn: none to report) */
            return;
        }
        for (i = 0; i < scr_npend; i++)                 /* (a text the toast cuts: what shows of it ends at the toast) */
            if (y + scr_pending[i].h > toast_top)
                scr_pending[i].h = (uint16_t)(toast_top - y);
    }
    if (s0 || s1 < w) {                                 /* a part of the scanline: its pixels to the front (the texts */
        for (i = s0; i < s1; i++)                       /* announced still count from the whole one's x: scr_ox) */
            row[i - s0] = row[i];
        scr_ox = x0;
    }
    if (s1 > s0)
        lcd_line_out(x0 + s0, y, s1 - s0);
    scr_ox = 0xFFFFu;
}

/* knob k's bar, its rows r0..r1 and of each the pixels s0..s1 of the bar (0, BAR_W: all), a scanline at a time (the
 * fill, the tick, the tab, then the type blended onto them). The device page's (pages_bar_part), GLO's and the sandbox
 * page's (sandbox_ui.c: row_bar) */
static void row_bar_part(uint32_t k, const bar_t *b, uint32_t r0, uint32_t r1, uint32_t s0, uint32_t s1)
{
    uint32_t r, y0 = row_y(k);
    for (r = r0; r < r1; r++) {
        bar_row(b, k, r, lcd_line, 0);
        line_out(BAR_X, y0 + r, BAR_W, s0, s1);
    }
}
static void row_bar(uint32_t k, const bar_t *b) { row_bar_part(k, b, 0, row_h(), 0, BAR_W); }

static const char *erase_hint(const ppage_t *pg, uint32_t k);
/* knob k's row of page pg (or an empty slot) as its bar shows it */
static void pages_row(const ppage_t *pg, uint32_t k, bar_t *b)
{
    int o = page_grid(pg);
    b->used = (uint8_t)(pg && k < pg->nrows);
    b->grid = (uint8_t)(o >= 0);
    b->cur = 0;
    b->name[0] = b->num[0] = b->unit[0] = 0;
    b->base = b->live = 0;
#ifdef MT_CONTROLS
    if (!pg && pg_cur_dev == MT_MIXER) {
        int t = mt_mix_track(k);
        if (t >= 0) {
            int key = (int)(PG_ROWS * pg_cur_page + k);
            const char *name = mt_label(key);
            unsigned level = mix_level(t);
            b->used = 1;
            caps(put(put_int(b->name, key + 1), " "), name, str_len(name), 19u);
            fmt_int(b->num, (int)level);
            put0(b->unit, "%");
            b->base = b->live = level * BAR_W / 100u;
        }
        bar_layout(b);
        return;
    }
#endif
    if (b->used) {
        row_show(pg, k, b->num, b->unit, BAR_W, &b->base, &b->live);
        const char *hint = erase_hint(pg, k);
        if (hint) {
            put0(b->num, hint);
            b->unit[0] = 0;
        }
        row_caps(b->name, pg, k, 16);
    }
    if (b->grid) {                                      /* input k's row: no live tick, its name IN1..IN4 */
        uint32_t c;
        b->cur = (uint8_t)o;
        for (c = 0; c < MATRIX_NOUT; c++)
            b->amt[c] = eng_get_param(pg->mod[k], c * MATRIX_NOUT + k);
        b->live = b->base;
        caps(b->name, def_inname(&DEFS[T_MATRIX], MATRIX_I_IN1 + k), 3, 16);
    }
    if (b->base > BAR_W)
        b->base = BAR_W;
    if (b->live > BAR_W)
        b->live = BAR_W;
    bar_layout(b);
}

/* a short hash of two texts: whether a bar's number (or name) changed */
static uint32_t text_hash(const char *a, const char *b)
{
    uint32_t h = 2166136261u;
    while (*a)
        h = (h ^ (uint8_t)*a++) * 16777619u;
    h = (h ^ 0xFFu) * 16777619u;
    while (*b)
        h = (h ^ (uint8_t)*b++) * 16777619u;
    return h;
}

/* a bar's value and unit as a hash (pg_drawn.txt); a grid row's cells and column too */
static uint32_t bar_txt(const bar_t *b)
{
    uint32_t h = text_hash(b->num, b->unit), c;
    if (b->grid)
        for (c = 0; c < MATRIX_NOUT; c++)
            h = (h ^ (uint32_t)b->amt[c] ^ (uint32_t)b->cur << 24) * 16777619u;
    return h;
}

/* what knob k's bar shows now (pg_drawn): drawn whole with these */
static void drawn_note(uint32_t k, const bar_t *b)
{
    if (k >= PG_ROWS)
        return;
    pg_drawn[k].base = (uint16_t)b->base;
    pg_drawn[k].live = (uint16_t)b->live;
    pg_drawn[k].vx = (uint16_t)b->vx;
    pg_drawn[k].txt = bar_txt(b);
    pg_drawn[k].name = text_hash(b->name, "") ^ b->used ^ (uint32_t)b->grid << 1;
    pg_drawn[k].h = (uint8_t)row_h();
    pg_drawn[k].ok = 1;
}

/* the page's bars as they are now (pages_now), for a draw, and its hint line */
static bar_t pg_bar[PG_ROWS] UI_POOL;
static const char *hint_now, *hint_drawn;              /* the hint line to draw, the one on screen (page_hint) */
static const char *page_hint(void);
static void bars_get(const ppage_t *pg)
{
    uint32_t k;
    for (k = 0; k < PG_ROWS; k++)
        pages_row(pg, k, &pg_bar[k]);
    hint_now = page_hint();
}

/* the device page's (or GLO's) scanline y, whole: the header, the bars and the night around them, the hint line, the
 * footer */
static head_t hd_now;
static foot_t ft_now;
static void page_row(uint32_t y, uint16_t *row)
{
    uint32_t i, k;
    if (y < LK_HH) {
        head_row(&hd_now, y, row, 240u);
        return;
    }
    if (y >= FOOT_Y) {
        foot_row(&ft_now, y, row);
        return;
    }
    for (i = 0; i < 240u; i++)
        row[i] = P_NIGHT;
    if (y >= FOOT_Y - LK_HINT) {                        /* (its baseline 3 px above the footer) */
        if (hint_now)
            text_at(row, 240, &FONT_S, y, FOOT_Y - 3u, hint_now, BAR_X, C_HINT);
        return;
    }
    for (k = 0; k < PG_ROWS; k++)
        if (y >= row_y(k) && y < row_y(k) + row_h()) {
            bar_row(&pg_bar[k], k, y - row_y(k), row, BAR_X);
            return;
        }
}

/* ---- the hint line (D-1487): a line in the controls table's words (controls.ts HINTS) between the bars and the footer,
 * as the SEQ page has under its grid. A device page: what PRESET turns there, alone (the device's presets, when it has
 * any), with HOME held (the patches) and with PLAY held (the tempo); a settings page: PRESET's patches, SAVE, GLO.
 * MODERN leaves this band blank. */
static const char *page_hint(void)
{
    if (ctl_modern)
        return 0;
    if (bar_w != BAR_W_FULL)                            /* (a CLASSIC sidebar shows, the palette or SEQ's: no line beside it) */
        return 0;
    return vp_kind() ? 0 : menu_page() ? HINT_MENU : hc_dev_presets() ? HINT_DEVICE : HINT_DEVICE_PLAIN;
}
/* the hint line again when another device changed it (SELECT, ALGO: pages_staged) */
static void hint_draw(void)
{
    uint32_t y;
    hint_now = page_hint();
    if (hint_now == hint_drawn)
        return;
    for (y = FOOT_Y - LK_HINT; y < FOOT_Y; y++) {
        page_row(y, lcd_line);
        line_out(0, y, 240, 0, 240);
    }
    hint_drawn = hint_now;
}

/* rows y0..y1 of the page, columns x0..x1 */
static void page_out(uint32_t y0, uint32_t y1, uint32_t x0, uint32_t x1)
{
    uint32_t y;
    for (y = y0; y < y1; y++) {
        page_row(y, lcd_line);
        line_out(0, y, 240, x0, x1);
    }
}

/* K1..K4 turned (#298), or a live tick moved: the bar moves where it is, the slider and the number: only the columns its
 * fill's end and live tick moved across (the whole height) and its value and unit when they changed (their band), from
 * what the bar showed (pg_drawn); a bar whose name or kind changed is drawn whole. Every part is drawn from the same
 * values the bar is then noted with, so the bar is then the bar drawn whole, pixel for pixel (panel_test.c) */
static void pages_row_update(const ppage_t *pg, uint32_t k)
{
    bar_t b;
    uint32_t n = 0, i, j, sp[4][4], h = row_h();
    pages_row(pg, k, &b);
    if (!pg_drawn[k].ok || pg_drawn[k].h != h || pg_drawn[k].name != (text_hash(b.name, "") ^ b.used ^ (uint32_t)b.grid << 1)
        || (b.grid && (pg_drawn[k].txt != bar_txt(&b) || pg_drawn[k].vx != b.vx))) {   /* (a grid row: whole) */
        row_bar(k, &b);
        drawn_note(k, &b);
        return;
    }
    if (b.grid) {
        drawn_note(k, &b);
        return;
    }
#define SPAN(a, b_, r0, r1) do { uint32_t a_ = (a), e_ = (b_) > BAR_W ? BAR_W : (b_); if (e_ > a_) { sp[n][0] = a_; \
        sp[n][1] = e_; sp[n][2] = (r0); sp[n][3] = (r1); n++; } } while (0)
    {
        uint32_t lo = pg_drawn[k].base < b.base ? pg_drawn[k].base : b.base, hi = pg_drawn[k].base < b.base ? b.base : pg_drawn[k].base;
        if (lo != hi)                                   /* the fill's end (and its edge in the hue) */
            SPAN(lo >= LK_ET ? lo - LK_ET : 0u, hi, 0u, h);
    }
    {                                                   /* the live ticks, the old and the new, where they moved */
        int was = pg_drawn[k].live != pg_drawn[k].base, now = b.live != b.base, same = was && now && b.live == pg_drawn[k].live;
        if (was && !same)
            SPAN(pg_drawn[k].live >= 2u ? pg_drawn[k].live - 2u : 0u, pg_drawn[k].live + 2u, 4u, h - 4u);
        if (now && !same)
            SPAN(b.live >= 2u ? b.live - 2u : 0u, b.live + 2u, 4u, h - 4u);
    }
    if (b.used && (pg_drawn[k].vx != b.vx || pg_drawn[k].txt != bar_txt(&b))) {   /* the value and unit */
        uint32_t x = pg_drawn[k].vx < b.vx ? pg_drawn[k].vx : b.vx;
        SPAN(x >= 1u ? x - 1u : 0u, BAR_W - 5u, bar_vr0(), bar_vr1());
    }
#undef SPAN
    for (i = 0; i < n; i++)                             /* overlapping spans merge (their rows too) */
        for (j = i + 1u; j < n; j++)
            if (sp[j][0] < sp[i][1] && sp[i][0] < sp[j][1]) {
                sp[i][0] = sp[i][0] < sp[j][0] ? sp[i][0] : sp[j][0];
                sp[i][1] = sp[i][1] > sp[j][1] ? sp[i][1] : sp[j][1];
                sp[i][2] = sp[i][2] < sp[j][2] ? sp[i][2] : sp[j][2];
                sp[i][3] = sp[i][3] > sp[j][3] ? sp[i][3] : sp[j][3];
                sp[j][0] = sp[j][1] = 0;
                j = i;                                  /* (again from the start: the bigger span may meet another) */
            }
    for (i = 0; i < n; i++)
        if (sp[i][1] > sp[i][0])
            row_bar_part(k, &b, sp[i][2], sp[i][3], sp[i][0], sp[i][1]);
    drawn_note(k, &b);
}

/* a patch loaded (main.c preset_load): PRESET's (its toast, then the page drawn in passes by panel_draw), or the whole
 * screen */
static void screen_patch(void)
{
    pages_ensure();
    if (!booting && page == 0 && !sb_on && pg_plain && toast_wanted()) {
        ui_full = 0;
        ui_rows();
        return;
    }
    screen_idle();
}

/* SELECT or ALGO moved the focus (panel.c): the page it reached, drawn in passes (pages_staged) */
static void pages_moved(void)
{
    pg_algo_due = 1;
}

/* its time is up: the page in its band, alone */
static void toast_restore(const ppage_t *pg)
{
    uint32_t k, top = toast_top;
    toast_scr = 0;
    if (!pg)
        return;
    ut_begin(UT_TOAST_END);
    bars_get(pg);
    head_layout(&hd_now);
    ft_drawn = foot_layout(&ft_now);
    page_out(top, 240, 0, 240);
    hint_drawn = hint_now;
    batt_drawn = batt_shown();
    for (k = 0; k < PG_ROWS && pg_plain; k++)           /* (a bar it met: noted as it is now, the rest of it too) */
        if (row_y(k) + row_h() > top)
            pages_row_update(pg, k);
    ut_end(UT_TOAST_END);
}

/* a newer click waits: the draw gives way (and comes back through ui_dirty) */
static int pages_stop(void)
{
    if (!pages_waiting || !pages_waiting())
        return 0;
    ui_rows();
    return 1;
}

/* the page SELECT, ALGO or PRESET reached, over the page that was there (pg_plain): PRESET's toast first, then the
 * header's sections that changed, the band of each bar that holds its type, then the rest of the bars and the footer;
 * each pixel once, nothing cleared first. A click waiting stops it between bands (pages_stop) */
static void pages_staged(const ppage_t *pg)
{
    uint32_t k, v0 = bar_vr0(), v1 = bar_vr1(), r0 = bar_nb() - FONT_N.base;
    if (toast_scr && !toast_wanted())
        toast_restore(pg);                              /* (its time ran out before the draw came round) */
    if (toast_wanted() && !toast_scr) {
        toast_first();
        if (pages_stop())
            return;
    }
    if (head_free())
        head_draw(0);
    if (pages_stop())
        return;
    v0 = r0 < v0 ? r0 : v0;                             /* (the band from the name's top: every text's first row in it) */
    for (k = 0; k < PG_ROWS; k++) {                     /* the name, value and unit of each */
        bar_t b;
        pages_row(pg, k, &b);
        row_bar_part(k, &b, v0, v1, 0, BAR_W);
        if (pages_stop())
            return;
    }
    for (k = 0; k < PG_ROWS; k++) {                     /* the rest: above and below the type */
        bar_t b;
        pages_row(pg, k, &b);
        row_bar_part(k, &b, 0, v0, 0, BAR_W);
        row_bar_part(k, &b, v1, row_h(), 0, BAR_W);
        drawn_note(k, &b);
        if (k < 3u && pages_stop())
            return;
    }
    hint_draw();
    foot_draw(0);                                       /* (PRESET: another patch's name) */
    pg_strip_dirty = 0;
    pg_algo_due = 0;
    pg_row_dirty = 0;
    pg_plain = 1;
}

/* the device page (page 0) and the menu's settings tabs (menu_page); full: everything, else what changed (the header's sections, the bars
 * in place, the footer, PRESET's toast going) */
static __attribute__((noinline)) void pages_draw(int full)
{
    const ppage_t *pg = pages_now();
    uint32_t k;
    int glo = menu_page();
    geo_page();
    if (!full && pg && pg_algo_due && pg_plain && !glo) {
        ut_begin(UT_PAGE);
        pages_staged(pg);                               /* SELECT, ALGO or PRESET reached it */
        ut_end(UT_PAGE);
        return;
    }
    if (!full && toast_scr && !toast_wanted())
        toast_restore(pg);                              /* PRESET's toast's time is up: its band, alone */
    if (!full && pg_plain) {                            /* in place: what changed */
        int knob = pg_row_dirty != 0;
        if (knob)
            ut_begin(UT_KNOB);
        if (head_free())
            head_draw(0);
        for (k = 0; k < PG_ROWS; k++)
            pages_row_update(pg, k);
        if (!knob)
            hint_draw();
        foot_draw(0);
        pg_row_dirty = 0;
        pg_strip_dirty = 0;
        pg_algo_due = 0;
        if (knob)
            ut_end(UT_KNOB);
        return;
    }
    ut_begin(UT_FULL);                                  /* whole: every row of the screen once, nothing cleared first */
    pg_algo_due = 0;
    pg_row_dirty = 0;
    pg_strip_dirty = 0;
    if (!toast_wanted())
        toast_scr = 0;
    else if (!toast_scr && !glo)
        toast_first();                                  /* the toast first, the page around it */
    bars_get(pg);
    head_layout(&hd_now);
    ft_drawn = foot_layout(&ft_now);
    page_out(head_free() ? 0u : LK_HH, 240, 0, 240);
    hint_drawn = hint_now;
    if (head_free()) {
        hd_drawn = hd_now;
        hd_ok = 1;
    } else
        hd_ok = 0;
    if (toast_up())
        ft_drawn = 0;                                   /* (under the toast: drawn when it goes) */
    else
        batt_drawn = batt_shown();
    for (k = 0; k < PG_ROWS; k++)
        drawn_note(k, &pg_bar[k]);
    pg_plain = 1;
    ut_end(UT_FULL);
}

/* PRESET's toast ends: what it covered comes back (main loop) */
static int pages_expired(void)
{
    static uint8_t was;
    uint8_t now = (uint8_t)(toast_wanted() ? 1u : 0u);
    int out = now != was;
    was = now;
    return out;
}

/* the live ticks ten times a second (a cable or pin moves a row's parameter; a turn's value reaching the engine): each
 * bar whose fill or tick is not where the bar shows it moves in place (pages_row_update) */
static void pages_ticks(void)
{
    const ppage_t *pg = pages_now();
    uint32_t k;
    if (!pg || sb_on || pg_algo_due || !pg_plain)
        return;
    geo_page();
    for (k = 0; k < PG_ROWS; k++) {
        bar_t b;
        pages_row(pg, k, &b);
        if (!pg_drawn[k].ok || b.base != pg_drawn[k].base || b.live != pg_drawn[k].live || (b.grid && bar_txt(&b) != pg_drawn[k].txt))
            pages_row_update(pg, k);
    }
}

/* ---- the environment (#197, docs/ledger/vocabulary.md "Environment"): every device of the patch as a rack of equipment, Main first, the
 * Output last, in the device pages' grouped order (pages.ts devicesOf). ENV opens it from any page, on the device you were
 * on; ENV or HOME goes back. SELECT moves the row (the device in focus: K1..K4 turn its first page), SEL opens its device
 * pages. A Steps track's row reads its name; the devices it drives follow it, indented, with a stripe in the track's hue
 * (Decision 5D, from the device extras of format 34). A row: the name, the preset it was set to (coral), and on the right
 * what it is doing (Main's tempo, a track's length, ARMED, or WIRED while nothing is armed); a long row cuts the preset name
 * first. */
#define ENV_Y0 24u
#define ENV_ROW_H 26u
#define ENV_ROWS 8u
static const uint16_t TRACK_HUE[4] = {P_LILAC, P_SKY, P_GOLD, P_SEA};
static uint32_t env_first;                              /* the first row shown */

/* device d's extras (format 34): the device that drives it (ENG_NO_TRACK none) and the preset it was set to */
static uint32_t env_extras(uint32_t d, const char **name, uint32_t *n)
{
    *name = pg_pname[d][0] ? pg_pname[d] : 0;
    *n = str_len(pg_pname[d]);
    return pg_dev[d].track;
}

/* which Steps track (0.. among the device rows that are tracks) device d is, -1 none: its hue */
static int env_track_no(uint32_t d)
{
    uint32_t i;
    int n = 0;
    for (i = 0; i < pg_ndev; i++) {
        if (pg_track_mod(i) >= 0) {
            if (i == d)
                return n;
            n++;
        }
    }
    return -1;
}

/* what arming device d arms (#191), as a module mask: its key listeners, and the key sources its keys come through (#395:
 * the track and the Arpeggiator in front of an instrument). An Arpeggiator alone is not a device to arm, nor an engine the
 * editor marks as one no keys cable reaches (D-905): a poly engine keeps its group without its Voicing, so its modules
 * would arm a group with no Part that plays nothing, while the editor drew the armed keys into it and played it */
static eng_mset_t env_listeners(uint32_t d)
{
    eng_mset_t mask = mset_none();
    uint32_t k;
    if (pg_dev[d].unreached || (pg_dev[d].module >= 0 && (eng_type((uint32_t)pg_dev[d].module) == T_ARP || eng_type((uint32_t)pg_dev[d].module) == T_HARM)))
        return mask;                             /* (a Harmonizer alone neither, #598: arm.ts KEY_SOURCES) */
    if (pg_dev[d].mem) {
        for (k = 0; k < pg_dev[d].nmem; k++) {
            eng_mset_t a = eng_arms(pg_mem(d, k));
            mset_or(&mask, &a);
        }
    } else if (pg_dev[d].module >= 0) {
        mask = eng_arms((uint32_t)pg_dev[d].module);
    }
    return mask;
}

static int env_armed(uint32_t d)
{
    eng_mset_t a = eng_arm_mask_get(), l = env_listeners(d);
    return mset_meets(&a, &l);
}

/* the patch's sounds (#582): its devices that take keys, the tracks, Main and an Arpeggiator alone apart (a track arms
 * with what it plays: that one counts) */
static uint32_t pages_sounds(void)
{
    uint32_t d, n = 0;
    for (d = 0; d < pg_ndev; d++) {
        int m = pg_dev[d].module;
        if (m >= 0 && (eng_type((uint32_t)m) == T_STEPS || eng_type((uint32_t)m) == T_FM1))
            continue;
        n += (uint32_t)mset_any(env_listeners(d));
    }
    return n;
}

/* device d has a keys input that no cable may reach (#215; SEL says so, dev_arm, D-249): a Drum map, whose keys source is
 * then none, or an engine the editor marks (the device extras' ENG_KEYS_UNREACHED, D-905): its Voicing, no keys cable
 * reaching it, is left out of the binary (poly.ts deviceView). An Arpeggiator alone is no keys input that arms (D-235) */
static int dev_keys_input(uint32_t d)
{
    uint32_t k;
    if (pg_dev[d].unreached)
        return 1;
    if (pg_dev[d].mem) {
        for (k = 0; k < pg_dev[d].nmem; k++)
            if (eng_type(pg_mem(d, k)) == T_DRUMMAP)
                return 1;
        return 0;
    }
    return pg_dev[d].module >= 0 && eng_type((uint32_t)pg_dev[d].module) == T_DRUMMAP;
}

static void seq_arm_set(eng_mset_t mask);                 /* (seq_ui.c: the armed set changed; REC on: they record) */
static void seq_name(uint32_t t, char *out);            /* (seq_ui.c: a track's name as the bar shows it) */

/* SEL arms the device in focus (#395), a toggle. Armed, it is taken out of the armed set, the others stay; the last one
 * out leaves the keys WIRED (Main's cables decide). Not armed: layer (the environment) adds it to the set (a layer, a
 * split), else (a device page) it is armed and every other device disarmed. A device that takes no keys leaves the armed
 * set as it is, and the nudge says why: no keys input, or one no cable reaches (D-249). State and a message only */
static void dev_arm(int layer)
{
    eng_mset_t l, mask;
    char m[32], t[20];
    int on;
    pages_ensure();
    if (pg_cur_dev >= pg_ndev)
        return;
    if (!mset_any(l = env_listeners(pg_cur_dev))) {
        ui_msg(dev_keys_input(pg_cur_dev) ? ctl_modern ? MSG_NO_KEYS_REACH_M : MSG_NO_KEYS_REACH
               : ctl_modern ? MSG_NOTHING_TAKES_KEYS_M : MSG_NOTHING_TAKES_KEYS, 1200);
        return;
    }
    on = env_armed(pg_cur_dev);
    mask = on || layer ? eng_arm_mask_get() : l;
    if (on)
        mset_minus(&mask, &l);
    else if (layer)
        mset_or(&mask, &l);
    seq_arm_set(mask);
    if (ctl_modern)                                     /* (MODERN: the footer's ARM and the key side, D-1976) */
        return;
    caps(t, pg_dev[pg_cur_dev].name, pg_dev[pg_cur_dev].nlen, 14);
    put_ab0(m, t, env_armed(pg_cur_dev) ? MSG_ARMED : MSG_DISARMED);
    if (env_armed(pg_cur_dev) && env_track_no(pg_cur_dev) < 0) {   /* (#582: a track that came along is named too, as the
                                                     * footer then names it: SILVER BOX + PATTERN ARMED; 26 characters, else
                                                     * the track's name alone) */
        int k;
        for (k = 0; k < eng_steps_count(); k++) {
            int mod = eng_steps_module((uint32_t)k);
            char tn[TRACK_NAME_MAX + 8], tc[TRACK_NAME_MAX + 8];
            if (mod < 0 || !mset_has(l, (uint32_t)mod))
                continue;
            seq_name((uint32_t)k, tn);
            caps(tc, tn, str_len(tn), TRACK_NAME_MAX + 7u);
            if (str_len(t) + sizeof MSG_ARMED_PLUS - 1u + str_len(tc) + sizeof MSG_ARMED - 1u <= 26u)
                put_ab0(put(put(m, t), MSG_ARMED_PLUS), tc, MSG_ARMED);
            else
                put_ab0(m, tc, MSG_ARMED);
            break;
        }
    }
    ui_msg(mset_any(eng_arm_mask_get()) ? m : MSG_KEYS_WIRED, 1200);
}

/* nothing armed and the keys reach device d by its cables (#582): its row says WIRED, dim, where ARMED goes (the footer's
 * KEYS WIRED, a row at a time) */
static int env_wired(uint32_t d)
{
    eng_mset_t l = mset_any(eng_arm_mask_get()) ? mset_none() : env_listeners(d);
    uint32_t m;
    for (m = 0; m < ENG_MAX_MODULES; m++)
        if (mset_has(l, m) && eng_hears_keys(m))
            return 1;
    return 0;
}

/* the right-hand text of device d's row: Main's tempo, a track's length, ARMED, WIRED */
static void env_status(uint32_t d, char *out)
{
    int m = pg_dev[d].module, t = m >= 0 ? eng_type((uint32_t)m) : -1;
    char num[12];
    out[0] = 0;
    if (env_armed(d)) {
        put0(out, ctl_modern ? ARM_ON : MSG_ROW_ARMED);    /* (MODERN: the arm mark, D-1979) */
    } else if (env_wired(d)) {
        put0(out, MSG_ROW_WIRED);
    } else if (t == T_FM1) {
        fmt_int(num, (eng_get_param((uint32_t)m, FM1_P_TEMPO) + 32768) >> 16);
        put_ab0(out, num, " BPM");
    } else if ((m = pg_track_mod(d)) >= 0) {           /* (a track, or a card with its track inside: #1202 K2) */
        fmt_int(num, (eng_get_param((uint32_t)m, STEPS_P_LEN) + 32768) >> 16);
        put_ab0(out, num, " STEPS");
    }
}

/* a list row's look as a number (FNV-1a over what it shows), so a redraw paints only the rows whose look changed (#229) */
static uint32_t row_sig(uint32_t h, const char *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}
/* h with v's four bytes mixed in, low first (FNV-1a) */
static uint32_t fnv_word(uint32_t h, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 4u; i++, v >>= 8)
        h = (h ^ (v & 0xFFu)) * 16777619u;
    return h;
}

/* a row of the environment (#229), drawn a scanline at a time into lcd.c's line (the frame, the
 * square or stripe, the type blended onto them), so every pixel goes out once and a row that changes does not blink.
 * frame 0: none, 1: ivory lines over and under, 2: and at the sides. mark_w 8: a track's square, 3: a stripe, 0 none.
 * a in afg, then b (0 none) in coral; c (0 none) in the small type, 3 px lower */
static void list_row(uint32_t y, int frame, uint16_t bg, uint32_t mark_x, uint32_t mark_w, uint16_t mark, const char *a,
                     uint32_t ax, uint16_t afg, const char *b, uint32_t bx, const char *c, uint32_t cx, uint16_t cfg)
{
    uint16_t *row;
    uint32_t r, i;
    for (r = 0; r < ENV_ROW_H; r++) {
        row = lcd_line;                                 /* (the free one: the last row went out of the other, #377) */
        for (i = 0; i < 240u; i++)
            row[i] = P_NIGHT;
        if (r >= 1u && r < ENV_ROW_H - 1u) {
            int edge = frame && (r < 3u || r >= ENV_ROW_H - 3u);
            for (i = 2; i < 238u; i++)
                row[i] = edge || (frame > 1 && (i < 4u || i >= 236u)) ? P_INK : bg;
            if (mark_w == 8u && r >= 9u && r < 17u)
                for (i = mark_x; i < mark_x + 8u; i++)
                    row[i] = mark;
            else if (mark_w == 3u && r >= 4u && r < ENV_ROW_H - 4u)
                for (i = mark_x; i < mark_x + 3u; i++)
                    row[i] = mark;
        }
        if (r >= 4u) {
            text_onto(row, 240, &FONT_M, r - 4u, a, ax, afg);
            if (b)
                text_onto(row, 240, &FONT_M, r - 4u, b, bx, P_CORAL);
        }
        if (c && r >= 7u)
            text_onto(row, 240, &FONT_S, r - 7u, c, cx, cfg);
        lcd_line_out(0, y + r, 240);
    }
}

/* the environment's rows as on the LCD: their looks (row_sig), 0 not drawn, 1 an empty row */
static uint32_t list_shown[ENV_ROWS];

/* screen row i of the environment: device d (none past pg_ndev), drawn only when its look changed */
static void env_row(uint32_t d, uint32_t i)
{
    char name[24], pre[24], st[16], lab[18];
    const char *pn;
    uint32_t pl, tr, x = 6u, right, w, mark_x = 0, mark_w = 0, h, y = ENV_Y0 + i * ENV_ROW_H, n;
    int on, tn, hue = 0;
    if (d >= pg_ndev) {
        if (list_shown[i] != 1u)
            lcd_fill(0, y, 240, ENV_ROW_H, P_NIGHT);
        list_shown[i] = 1u;
        return;
    }
    tr = env_extras(d, &pn, &pl);
    if (pg_dev[d].structure) {                          /* (N7: the live asterisk; set to none, the preset it matches) */
        pl = dn_label(d, lab);
        pn = pl ? lab : 0;
    }
    on = d == pg_cur_dev;
    tn = env_track_no(d);
    if (tn >= 0)                                        /* a track: a square in its hue */
        mark_x = x + 2u, mark_w = 8u, hue = tn, x += 14u;
    else if (tr != ENG_NO_TRACK && tr < pg_ndev) {      /* driven by a track: indented, a stripe in the track's hue */
        int t = env_track_no(tr);
        mark_x = x + 2u, mark_w = 3u, hue = t < 0 ? 0 : t, x += 12u;
    }
    caps(name, pg_dev[d].name, pg_dev[d].nlen, 16);
    env_status(d, st);
    right = st[0] ? text_w(&FONT_S, st, -1) + 10u : 6u;
    fit(name, &FONT_M, 236u - right - x);
    w = text_w(&FONT_M, name, -1);
    pre[0] = 0;
    if (pn && x + w + 8u + 20u < 236u - right) {        /* the preset's name: what room is left (cut first) */
        caps(pre, pn, pl, 18);
        fit(pre, &FONT_M, 236u - right - x - w - 8u);
        if ((n = str_len(pre)) != 0u && n < pl && pn[pl - 1u] == '*')
            pre[n - 1u] = '*';                          /* (cut short: the asterisk stays) */
    }
    h = fnv_word(fnv_word(2166136261u, d), (uint32_t)on << 16 | mark_w << 8 | (uint32_t)hue);
    h = row_sig(row_sig(row_sig(h, name, str_len(name) + 1u), pre, str_len(pre) + 1u), st, str_len(st) + 1u);
    h = fnv_word(h, (uint32_t)env_armed(d)) | 2u;   /* (never 0 or 1) */
    if (list_shown[i] == h)
        return;
    list_shown[i] = h;
    list_row(y, on ? 2 : 0, on ? P_TRACK : P_PANEL, mark_x, mark_w, TRACK_HUE[hue & 3], name, x, P_INK,
             pre[0] ? pre : 0, x + w + 8u, st[0] ? st : 0, 242u - right, env_armed(d) ? P_SEA : P_DIM);
}

/* the environment: whole, or the rows whose look changed (SELECT: the old and the new row; past the window: the list,
 * not the bar; #229) */
static void env_draw(int full)
{
    uint32_t i;
    pages_ensure();
    if (full) {
        if (!msg_until && pal_next == PAL_NONE)
            pages_strip();
        for (i = 0; i < ENV_ROWS; i++)
            list_shown[i] = 0;
    }
    pg_strip_dirty = 0;                                 /* (the bar here does not show the focus) */
    if (pg_cur_dev < env_first)
        env_first = pg_cur_dev;
    if (pg_cur_dev >= env_first + ENV_ROWS)
        env_first = pg_cur_dev + 1u - ENV_ROWS;
    for (i = 0; i < ENV_ROWS; i++)
        env_row(env_first + i, i);
    if (!pg_ndev && full)
        text_bc(&FONT_S, 8, ENV_Y0 + 4u, "NO DEVICES ON THIS PATCH", P_FAINT, P_NIGHT, 0, TA_LEFT);
}

/* the environment opens: the first page of the device in focus is what K1..K4 turn there */
static void env_open(void)
{
    pages_ensure();
    pg_cur_page = 0;
    env_first = pg_cur_dev >= ENV_ROWS ? pg_cur_dev + 1u - ENV_ROWS : 0u;
}

/* K turned on the environment: "DEVICE: ROW VALUE" in the top bar for a second. The bar takes 26 characters: the value
 * whole (up to 14), the device's name cut to 8 when both names do not fit, the row's name to what is left, and a short
 * row name leaves the device more */
static __attribute__((noinline)) void env_knob_msg(uint32_t k)   /* (not inlined: its text off panel_encoders' frame, #1452) */
{
    const ppage_t *pg = pages_now();
    const pdev_t *dv = &pg_dev[pg_cur_dev];
    char m[40], num[20], unit[8], val[30], *q;
    uint32_t base, live, room, d, r;
    if (!pg || k >= pg->nrows)
        return;
    row_show(pg, k, num, unit, 100, &base, &live);
    q = put(val, num);
    if (unit[0])
        q = put_ab(q, " ", unit);
    *q = 0;
    if (str_len(val) > 14u)
        val[14] = 0;
    room = 26u - 3u - str_len(val);                    /* (": " and " ") */
    d = dv->nlen < 8u ? dv->nlen : 8u;
    const pg_detail_t *a = page_detail(pg);
    r = a->llen[k] < room - d ? a->llen[k] : room - d;
    d = dv->nlen < room - r ? dv->nlen : room - r;
    caps(m, dv->name, d, d);
    q = put(str_end(m), ": ");
    caps(q, a->lab[k], r, r);
    q = put(str_end(q), " ");
    q = put(q, val);
    *q = 0;
    ui_msg(m, 1000);
}

/* ---- FX (the FX drawer, 1.26.3): the rack's effects are ordinary devices, each drawer's right after its instrument in
 * chain order (the editor's device list: SELECT walks them, nothing to page here). FX goes to the first page of the first
 * effect of a drawer (panel.c fx_button). A patch of formats 55..65 holds the master FX bus (D-1010): its stages are the
 * effects of one Output drawer, all on the bus device (engine.c) */
/* the pg device of binary device index bin, pg_ndev none */
static uint32_t pages_dev_of(uint32_t bin)
{
    uint32_t d;
    for (d = 0; d < pg_ndev && pg_dev[d].bin != bin; d++)
        ;
    return d;
}
/* the drawer whose effects include one on binary device bin, UINT32_MAX none (no effect, or one on the canvas) */
static uint32_t fx_drawer_at(uint32_t bin)
{
    uint32_t r, e;
    for (r = 0; r < eng_rack_count(); r++)
        for (e = eng_rack_first(r); e < eng_rack_first(r) + eng_rack_len(r); e++)
            if (eng_fx_device(e) == bin)
                return r;
    return UINT32_MAX;
}
/* the drawer of owner (an instrument's binary device index, ENG_RACK_OUTPUT the Output drawer) when it holds an effect,
 * UINT32_MAX none */
static uint32_t fx_drawer_full(uint32_t owner)
{
    uint32_t r;
    for (r = 0; r < eng_rack_count(); r++)
        if (eng_rack_owner(r) == owner && eng_rack_len(r))
            return r;
    return UINT32_MAX;
}
/* the device in focus (a device page, the environment's row) is an effect in an FX drawer: FX's light (ui.c) */
static int fx_focus_effect(void)
{
    return (page == 0u || page == PAGE_ENV) && pg_cur_dev < pg_ndev && fx_drawer_at(pg_dev[pg_cur_dev].bin) != UINT32_MAX;
}
/* MODERN: the performance panel can hold a gate. Installed Sallen 20 and Canvas wire the EDIT
 * output (older copies: FX). Follow the cable, never a button's Toggle, page list or switched state. The
 * label names the signal on the key strip; it does not decide what the key does. Returns its signal bit. */
static uint32_t dev_gate_label(uint32_t d, char *out)
{
    int main = pg_dev[d].module;
    uint32_t i, from, fp, to, tp, b;
    const uint8_t *pn;
    if (main < 0 || eng_type((uint32_t)main) != T_FM1)
        return 0;
    pn = m1_panel();
    for (i = 0; i < (uint32_t)eng_ncables(); i++) {
        eng_cable(i, &from, &fp, &to, &tp);
        if (from != (uint32_t)main || (fp != FM1_O_EDIT && fp != FM1_O_FX))
            continue;
        b = fp - FM1_O_FX;
        if (eng_button_kind(b) != ENG_BTN_GATE || (pn && (pn[0] >> b & 1u)))
            continue;
        if (out && !m1_panel_label(b, out))
            put0(out, "GATE");
        return 1u << b;
    }
    return 0;
}
static uint8_t dev_gate_bit, dev_gate_key;
static uint32_t dev_gate_gen;
static int dev_gate_down(uint32_t d, uint32_t n)
{
    uint32_t bit = dev_gate_label(d, 0);
    if (!bit)
        return 0;
    dev_gate_bit = (uint8_t)bit;
    dev_gate_key = (uint8_t)n;
    dev_gate_gen = pages_gen();
    eng_buttons(eng_buttons_get() | bit);
    return 1;
}
static void dev_gate_up(uint32_t n)
{
    if (dev_gate_bit && (n == dev_gate_key || n == 27u)) {   /* release the key or ARP, in either order */
        if (dev_gate_gen == pages_gen())
            eng_buttons(eng_buttons_get() & ~(uint32_t)dev_gate_bit);
        dev_gate_bit = 0;
    }
}

/* MODERN's performance panel switches these processors, even without a Toggle in the patch. */
static int dev_processor_on(uint32_t d)
{
    int m = pg_dev[d].module, t = m < 0 ? -1 : eng_type((uint32_t)m);
    return t == T_ARP || t == T_HARM || t == T_NOUT ? !eng_bypass((uint32_t)m) : -1;
}
/* fx_sel_effect's canvas effects outside the FX rack: FX_SEL_MODULE | m, the device of the one module m (SEL bypasses it);
 * FX_SEL_TOGGLE, a device of several modules, all of effect types */
#define FX_SEL_MODULE 0x100u
#define FX_SEL_TOGGLE 0x1FFu
/* the effect SEL switches on the device page in focus (D-947): the FX rack's effect whose device this is, in an FX drawer
 * or on the canvas (an ordinary device, D-945: one that takes keys arms instead); on a format 55..65 bus device, the stage
 * whose modules this page shows. A device of no rack effect that takes no keys: FX_SEL_MODULE | m when it is the one
 * module m of an effect type (DEF_EFFECT: the editor's isEffect, what fits a drawer; no helpers, its ⏻ is its bypass);
 * FX_SEL_TOGGLE when it is several modules all of effect types: the binary lists no targets for it, so the FM-1 cannot
 * tell which members its ⏻ switches (a member switched off by hand stays off, an effect's helpers play on). UINT32_MAX
 * none: an instrument, any other device, a bus page of no stage. Pass the shortcut's first page or 0 for the page in focus. */
static uint32_t fx_sel_at(uint32_t d, const ppage_t *pg)
{
    const uint8_t *t;
    uint32_t e, bin, k, j, n, rack = 0;
    bin = pg_dev[d].bin;
    for (e = 0; e < eng_fx_count(); e++) {         /* (formats 55..65: every stage is the Output drawer's) */
        if (eng_fx_device(e) != bin)
            continue;
        if (eng_format() >= 66u)
            return fx_drawer_at(bin) != UINT32_MAX || !mset_any(env_listeners(d)) ? e : UINT32_MAX;
        rack = 1;
        if (!pg)
            pg = pages_now();
        for (n = eng_fx_targets(e, &t), k = 0; pg && k < pg->nrows; k++)
            for (j = 0; j < n; j++)
                if (pg->mod[k] == t[j])
                    return e;
    }
    if (rack || mset_any(env_listeners(d)))
        return UINT32_MAX;
    if (pg_dev[d].module >= 0)
        return DEF_EFFECT(eng_type((uint32_t)pg_dev[d].module)) ? FX_SEL_MODULE | (uint32_t)pg_dev[d].module : UINT32_MAX;
    for (k = 0; k < pg_dev[d].nmem && DEF_EFFECT(eng_type(pg_mem(d, k))); k++)
        ;
    return pg_dev[d].nmem && k == pg_dev[d].nmem ? FX_SEL_TOGGLE : UINT32_MAX;
}
static uint32_t fx_sel_effect(void)
{
    if (page != 0u || pg_cur_dev >= pg_ndev)
        return UINT32_MAX;
    /* Processor pages still show OFF. Their switches live under ARP, not in the FX list. */
    if (ctl_modern && dev_processor_on(pg_cur_dev) >= 0)
        return FX_SEL_MODULE | (uint32_t)pg_dev[pg_cur_dev].module;
    return fx_sel_at(pg_cur_dev, 0);
}
static int fx_switchable(uint32_t e)
{
    return e != FX_SEL_TOGGLE && ((e & FX_SEL_MODULE) || eng_fx_targets(e, 0));
}

#ifdef MT_CONTROLS
/* Main -> Steps -> Harmony -> Arp -> instrument is one keyboard destination.
 * Ignore processors fed by this track only when comparing destinations. Keep
 * upstream processors, other inputs and the full mask used by dev_arm. */
static eng_mset_t mt_play_path(uint32_t d)
{
    eng_mset_t a = env_listeners(d);
    int t = seq_module();
    if (mset_has(a, (uint32_t)t))
        for (uint32_t m = 0; m < (uint32_t)eng_nmodules(); m++)
            if (mset_has(a, m) && (eng_type(m) == T_ARP || eng_type(m) == T_HARM)
                && mset_has(eng_arms(m), (uint32_t)t))
                mset_flip(&a, m);
    return a;
}

/* Keep SELECT's order, never its focus or the current arm/bypass state.
 * FX uses the same first page as dev_key. SEL skips the Steps frame, not
 * a kit with Steps inside it. Keep just the first card for each key path.
 * Play only needs a choice: don't offer the first path until there's a second. */
static int mt_play_device(int k, int fx)
{
    uint8_t list[PG_DEVS + 1u];
    uint32_t n = mt_list(list), count = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t d = list[i];
        if (d >= pg_ndev)
            continue;
        if (fx) {
            uint32_t e = fx_sel_at(d, &pg_page[pg_dev[d].pg0]);
            if (e == UINT32_MAX || !fx_switchable(e))
                continue;
        } else {
            if (pages_frame(d, 0))
                continue;
            eng_mset_t a = mt_play_path(d);
            if (!mset_any(a))
                continue;
            uint32_t j = 0;
            while (j < count && !mset_eq(a, mt_play_path(list[j])))
                j++;
            if (j < count)
                continue;
            if (!k && count)
                return list[0];
        }
        if (count == (uint32_t)k && (fx || k))
            return (int)d;
        list[count++] = (uint8_t)d;
    }
    return -1;
}

static int mt_play_on(uint32_t d, int fx)
{
    if (!fx)
        return env_armed(d);
    uint32_t e = fx_sel_at(d, &pg_page[pg_dev[d].pg0]);
    return e & FX_SEL_MODULE ? !eng_bypass(e & 0xFFu) : eng_fx_on(e);
}
#endif
/* the effect SEL switches on the page in focus is off (#1323: the header says NAME OFF, dim): a rack effect by
 * its on/off, a canvas effect module by its bypass; an effect of no runtime targets and a canvas device of several effect
 * modules (a Toggle switches them, fx_sel_switch) when every effect module of the device is bypassed. 0: on, or no effect */
static int fx_page_off(void)
{
    uint32_t e = fx_sel_effect(), d = pg_cur_dev, k, m;
    if (e == UINT32_MAX)
        return 0;
    if (e != FX_SEL_TOGGLE && (e & FX_SEL_MODULE))
        return eng_bypass(e & 0xFFu);
    if (e != FX_SEL_TOGGLE && eng_fx_targets(e, 0))
        return !eng_fx_on(e);
    if (pg_dev[d].module >= 0)
        return eng_bypass((uint32_t)pg_dev[d].module);
    for (k = 0; k < pg_dev[d].nmem; k++)
        if (DEF_EFFECT(eng_type(m = pg_mem(d, k))) && !eng_bypass(m))
            return 0;
    return pg_dev[d].nmem != 0u;
}
/* the loop, before its redraw (panel.c): the header follows the effect on show whatever switched it (SEL, a Toggle, a
 * preset, the editor's on/off button, MIDI), redrawing the device's section when it no longer says what the engine does */
static void fx_head_follow(void)
{
    if (page == 0u && !sb_on && pg_plain && hd_ok && hd_drawn.mode == HM_DEV && head_free()
        && (uint32_t)fx_page_off() != hd_drawn.off)
        ui_rows();
}
/* the effect FX goes to (pages_ensure first): the first of the drawer of the instrument on show (an effect's page counts
 * as its drawer's instrument's), else of the first armed instrument with one, else of the Output drawer, the first that
 * has a page (pages_build leaves out a device of no rows); UINT32_MAX none */
static uint32_t fx_target(void)
{
    uint32_t r = UINT32_MAX, d, e;
    if (pg_cur_dev < pg_ndev && (r = fx_drawer_at(pg_dev[pg_cur_dev].bin)) == UINT32_MAX)
        r = fx_drawer_full(pg_dev[pg_cur_dev].bin);
#ifdef MT_CONTROLS
    uint32_t track = ctl_modern ? pages_track_device(seq_module()) : pg_ndev;
    if (track < pg_ndev) {
        if (pg_cur_dev < pg_ndev && mt_owner[pg_cur_dev] < pg_ndev && mt_owner[pg_cur_dev] != track)
            r = UINT32_MAX;
        for (d = 0; r == UINT32_MAX && d < pg_ndev; d++)
            if (mt_owner[d] == track)
                r = fx_drawer_full(pg_dev[d].bin);
    } else
#endif
        for (d = 0; r == UINT32_MAX && d < pg_ndev; d++)
            if (env_armed(d))
                r = fx_drawer_full(pg_dev[d].bin);
    if (r == UINT32_MAX)
        r = fx_drawer_full(ENG_RACK_OUTPUT);
    for (e = r == UINT32_MAX ? 0u : eng_rack_first(r); r != UINT32_MAX && e < eng_rack_first(r) + eng_rack_len(r); e++)
        if (pages_dev_of(eng_fx_device(e)) < pg_ndev)
            return e;
    return UINT32_MAX;
}
/* the page of pg device d effect e opens on: its first; a master FX bus stage (eng_fx_page past 0, format 55..65) the
 * first page that shows one of the stage's modules, as the bus record names it (pages_build leaves out pages of no rows,
 * so the record's page index is not the pg one) */
static uint32_t fx_first_page(uint32_t d, uint32_t e)
{
    const uint8_t *t;
    uint32_t g, k, j, n;
    if (!eng_fx_page(e))
        return 0;
    n = eng_fx_targets(e, &t);
    for (g = 0; g < pg_dev[d].npg && pg_dev[d].pg0 + g < PG_PAGES; g++)
        for (k = 0; k < pg_page[pg_dev[d].pg0 + g].nrows; k++)
            for (j = 0; j < n; j++)
                if (pg_page[pg_dev[d].pg0 + g].mod[k] == t[j])
                    return g;
    return eng_fx_page(e);
}

/* ---- presets on the FM-1 (#194, docs/ledger/vocabulary.md "Preset"): an assembly device's card row values under a name, for its
 * structure. The factory engines' come with the factory region (factory.c, read-only; none without it), the user's from
 * the preset store
 * (presetstore.c). A device's list: the factory ones in their order, then the user's by name. Loading sets the device's
 * rows (format 34's extras say which, in canonical order) as K1..K4 would, the editor told; ENV held + SAVE stores the
 * device's values (over the user preset it was set to, else under a new name). */
#define PR_USER 0x8000u                                 /* a list entry: a store slot | PR_USER, else a factory preset's index */
/* a device's list holds one structure's factory presets (at most FC_STRUCT_PRESETS, factory.c) and up to two user
 * namespaces (dp_list) */
#ifdef MT_USER_SOURCES
/* A bundled entry is not a preset-store slot. Six bits name the physical
 * source for this read only; the track resolves it from identity on each list. */
#define PR_BUNDLE 0xC000u
_Static_assert(MT_USER_SOURCES <= 64, "bundled preset address");
static int mt_library_slot(unsigned d);
#else
#define PR_MAX (FC_STRUCT_PRESETS + 2u * PS_SLOTS)
static uint16_t pr_list[PR_MAX] UI_POOL;
static int32_t pr_vals[PS_MAXV] ENG_POOL;              /* existing store/factory decode scratch */
#endif
static uint8_t dp_short;                                /* the entry dp_load loaded last had fewer values than the device's rows */
static uint8_t dp_kept;                                 /* the entry dp_load loaded last put its own message in the bar: it
                                                         * kept a pointer back for an edit (dp_ptrs_apply: MSG_PATTERN_KEPT)
                                                         * or its drawer was not rebuilt (drawer.c drw_preset says why) */
static const int32_t *pr_at = pr_vals;                  /* decoded entry values; no heap or audio-path decompression */
static uint32_t pr_structure;                           /* identity of the last dp_entry, including scoped factory entries */
static uint32_t pr_key;                                 /* the last dp_entry's namespace in its store (a v2 drawer preset's:
                                                         * its instrument's structure; pr_structure: its drawer's FXD1) */

/* The patch a preset's values go into (dp_rows, the one row walker: the device's rows, its poly rows, the further
 * parameters a row also sets, an FX-scoped preset's effects). Either the running patch (pb 0: the engine, m1_cur through
 * proto.c and the editor told; pg_dev and pg_page describe it, d is the device: a PRESET turn, dp_load), or a patch binary
 * that is not loaded (the palette's next sound, pal_presets_into, #1196): its own bytes say what it holds (pg_dev still
 * describes the running patch) and only those bytes change. What such a binary holds after its records, cables and morph
 * B set (the device pages, the extras) moves when a record grows: their offsets are as at dp_pb_open, ds_at says where
 * they are now. */
#include "poly_edit.h"
typedef struct {
    uint8_t *pb;                                        /* the binary; 0: the running patch */
    uint32_t *len, cap, len0;                           /* its length now, its room, its length at dp_pb_open */
    uint32_t d;                                         /* the running patch's device (pg_dev) */
    uint32_t bin, structure, rows, nrows;               /* pb's device: its index in the device lists, its structure, its
                                                         * rows in the extras (offset, count) */
    uint32_t pages, extras, nmod;                       /* pb's device pages and extras sections (offsets), its modules */
    int32_t main;                                       /* pb's Main (the first, as eng_load takes it), -1 none */
    uint8_t type[ENG_MAX_MODULES], grp[ENG_MAX_MODULES];   /* pb's modules: their types, the poly group each is in (its
                                                         * membership byte: eng_load keeps the shared types out of groups,
                                                         * only a Part's is asked) */
    uint32_t rack;                                      /* pb's FX rack (flag bit 14's section: offset, 0 none; read where
                                                         * it is each time, ds_fx_at) */
    uint8_t fmt;                                        /* pb's format (55..65: the rack is the master FX bus) */
} dp_at_t;
static const uint8_t *dev_row_more(uint32_t d, uint32_t mod, uint32_t par);
static int32_t dev_poly_top(uint32_t d, uint32_t mod, uint32_t par);

/* the running patch's device d as the walker's patch */
static dp_at_t *dp_eng(dp_at_t *s, uint32_t d)
{
    s->pb = 0;
    s->d = d;
    return s;
}
static uint32_t ds_at(const dp_at_t *s, uint32_t o) { return o + *s->len - s->len0; }
static uint32_t ds_structure(const dp_at_t *s) { return s->pb ? s->structure : pg_dev[s->d].structure; }
static uint32_t ds_nrows(const dp_at_t *s) { return s->pb ? s->nrows : pg_dev[s->d].nrows; }
/* the device's row i (canonical order, as a preset holds its values): its module and parameter byte */
static void ds_row(const dp_at_t *s, uint32_t i, uint32_t *mod, uint32_t *par)
{
    const uint8_t *r = s->pb ? s->pb + ds_at(s, s->rows) : pg_dev[s->d].rows;
    *mod = r[2u * i];
    *par = r[2u * i + 1u];
}
static int ds_type(const dp_at_t *s, uint32_t m) { return !s->pb ? eng_type(m) : m < s->nmod ? (int)s->type[m] : -1; }
static int ds_row_ok(const dp_at_t *s, uint32_t m, uint32_t par)   /* (row_ok's) */
{
    int t;
    if (!s->pb)
        return row_ok(m, par);
    if ((t = ds_type(s, m)) < 0)
        return 0;
    if (par & POLY_ROW)
        return t == T_PART && (par & 0x7Fu) < POLY_FIELDS && s->grp[m] > 0u;
    return par < DEFS[t].npar;
}
/* (eng_tempo_row's: the global tempo, engine.c's, leaves Main's own value as it is, D-907) */
static int ds_tempo_row(const dp_at_t *s, uint32_t m, uint32_t par)
{
    return !s->pb ? eng_tempo_row(m, par) : tempo_glo && s->main >= 0 && m == (uint32_t)s->main && par == FM1_P_TEMPO;
}
/* the patch's format: 66 on, its rack holds effects and FX drawers; 55..65 the master FX bus (D-1010) */
static uint32_t ds_fmt(const dp_at_t *s) { return s->pb ? s->fmt : eng_format(); }
/* where pb's rack record of effect e starts (formats 55..65: a stage, its kind byte first), 0 none (eng_rack_end checked
 * the section at dp_pb_open: format 66 u8 device, u8 n, n modules; older u8 kind, device, page, n, n modules) */
static uint32_t ds_fx_at(const dp_at_t *s, uint32_t e)
{
    const uint8_t *p = s->pb;
    uint32_t at, i, hd = s->fmt >= 66u ? 2u : 4u;
    if (!s->rack || e >= p[at = ds_at(s, s->rack)])
        return 0;
    for (at++, i = 0; i < e; i++)
        at += hd + p[at + hd - 1u];
    return at;
}
static uint32_t ds_fx_count(const dp_at_t *s) { return !s->pb ? eng_fx_count() : s->rack ? s->pb[ds_at(s, s->rack)] : 0u; }
static uint32_t ds_fx_targets(const dp_at_t *s, uint32_t e, const uint8_t **targets)
{
    uint32_t at, hd = s->fmt >= 66u ? 2u : 4u;
    if (!s->pb)
        return eng_fx_targets(e, targets);
    at = ds_fx_at(s, e);
    if (targets)
        *targets = at ? s->pb + at + hd : 0;
    return at ? s->pb[at + hd - 1u] : 0u;
}
static uint32_t ds_fx_device(const dp_at_t *s, uint32_t e)
{
    uint32_t at;
    if (!s->pb)
        return eng_fx_device(e);
    return (at = ds_fx_at(s, e)) ? s->pb[at + (s->fmt >= 66u ? 0u : 1u)] : UINT32_MAX;
}
/* (eng_fx_kind's: the master FX kind of its first target's type) */
static uint32_t ds_fx_kind(const dp_at_t *s, uint32_t e)
{
    const uint8_t *t;
    int type;
    if (!s->pb)
        return eng_fx_kind(e);
    type = ds_fx_targets(s, e, &t) ? ds_type(s, t[0]) : -1;
    return type == T_SHAPE ? ENG_FX_DRIVE : type == T_CHORUS ? ENG_FX_CHORUS : type == T_DELAY ? ENG_FX_DELAY
         : type == T_REVERB ? ENG_FX_REVERB : UINT32_MAX;
}
/* the running patch's FX drawer of pg device d (an instrument): its first effect and how many, 0 none */
static int dp_drawer(uint32_t d, uint32_t *first, uint32_t *n)
{
    uint32_t r;
    for (r = 0; d < pg_ndev && r < eng_rack_count(); r++)
        if (eng_rack_owner(r) == pg_dev[d].bin) {
            *first = eng_rack_first(r);
            *n = eng_rack_len(r);
            return 1;
        }
    return 0;
}
/* the FX drawer of the walker's patch's instrument at binary device index bin (format 66): its first effect and how many,
 * 0 none */
static int ds_drawer(const dp_at_t *s, uint32_t bin, uint32_t *first, uint32_t *n)
{
    const uint8_t *p = s->pb;
    uint32_t r, at, cnt;
    if (!p)
        return dp_drawer(pages_dev_of(bin), first, n);
    if (!s->rack || s->fmt < 66u)
        return 0;
    at = ds_at(s, s->rack);
    for (cnt = p[at++], r = 0; r < cnt; r++)
        at += 2u + p[at + 1u];
    for (cnt = p[at++], r = 0; r < cnt; r++, at += 3u)
        if (p[at] == bin) {
            *first = p[at + 1u];
            *n = p[at + 2u];
            return 1;
        }
    return 0;
}
static uint32_t ds_ncables(const dp_at_t *s) { return s->pb ? ((uint32_t)s->pb[4] | (uint32_t)s->pb[5] << 8) : (uint32_t)eng_ncables(); }
/* cable i (< ds_ncables): from module and output, to module and input (eng_cable's; pb's decoded as eng_load does) */
static void ds_cable(const dp_at_t *s, uint32_t i, uint32_t *f, uint32_t *fp, uint32_t *t, uint32_t *tp)
{
    const uint8_t *p = s->pb;
    if (!p) {
        eng_cable(i, f, fp, t, tp);
        return;
    }
    uint16_t c[4];
    eng_cable_get(p, eng_records_end(p, *s->len, 0), i, c);   /* (the cables follow the records: dp_pb_open checked them) */
    *f = c[0];
    *fp = c[1];
    *t = c[2];
    *tp = c[3];
}
/* where pb's extras entry of device k starts, 0 none */
static uint32_t pb_extra(const dp_at_t *s, uint32_t k)
{
    const uint8_t *p = s->pb;
    uint32_t at = ds_at(s, s->extras), i;
    if (k >= p[at])
        return 0;
    for (at++, i = 0; i < k; i++) {
        at += 6u + p[at + 5u];
        at += 1u + 2u * p[at];
        at += eng_members_size(p, at);
    }
    return at;
}
static uint32_t pb_dev_structure(const dp_at_t *s, uint32_t k)
{
    uint32_t at = pb_extra(s, k);
    return at ? (uint32_t)rd32(s->pb + at + 1u) : 0u;
}
/* member i of pb's device k (its extras' list, k an effect of its rack: dp_pb_open checked it), how many into *n */
static uint32_t pb_member(const dp_at_t *s, uint32_t k, uint32_t i, uint32_t *n)
{
    uint32_t at = pb_extra(s, k), run, from;
    at += 6u + s->pb[at + 5u];
    at += 1u + 2u * s->pb[at];
    (void)eng_members(s->pb, at, n, &run, &from);
    return eng_member_id(s->pb, from, run, i);
}
/* the device the walker is on: its index in the binary's device lists */
static uint32_t ds_bin(const dp_at_t *s) { return s->pb ? s->bin : pg_dev[s->d].bin; }
/* the walker onto the device at binary index bin (an FX drawer's effect, and back to the instrument): its structure and
 * rows; 0 when the patch shows no such device (the running patch: no page, so no pg_dev; pb: no extras entry) */
static int ds_point(dp_at_t *s, uint32_t bin)
{
    uint32_t at, d;
    if (!s->pb) {
        for (d = 0; d < pg_ndev && pg_dev[d].bin != bin; d++)
            ;
        s->d = d < pg_ndev ? d : s->d;
        return d < pg_ndev;
    }
    if (!(at = pb_extra(s, bin)))
        return 0;
    s->bin = bin;
    s->structure = (uint32_t)rd32(s->pb + at + 1u);
    at += 6u + s->pb[at + 5u];
    s->nrows = s->pb[at];
    s->rows = at + 1u - (*s->len - s->len0);           /* (as ds_at reads it: an offset as at dp_pb_open) */
    return 1;
}
/* pb's page row of its device on module mod's parameter byte par, as pages_build takes the rows (the first PG_ROWS of a
 * page that row_ok takes): where its extras start (ENG_ROW_MORE), 0 none; *found: it has such a row */
static uint32_t pb_page_row(const dp_at_t *s, uint32_t mod, uint32_t par, int *found)
{
    const uint8_t *p = s->pb;
    uint32_t len = *s->len, at = ds_at(s, s->pages), n, d, g, r, np, nr;
    *found = 0;
    at = eng_devs_first(p, at, &n);
    for (d = 0; d < n && d <= s->bin; d++) {
        if (p[at] == 0u || p[at] == ENG_DEV_NAMED) {   /* (a plain module: no extras on its rows) */
            at += p[at] == ENG_DEV_NAMED ? 2u + eng_text_size(p, at + 2u) : 2u;
            continue;
        }
        at++;
        at += eng_text_size(p, at);
        np = p[at++];
        for (g = 0; g < np; g++) {
            uint32_t taken = 0;
            at += eng_text_size(p, at);
            nr = p[at + 3u];
            at += 4u;
            for (r = 0; r < nr; r++) {
                uint32_t m = p[at], q = p[at + 1u] & ~ENG_ROW_MORE, xo = (p[at + 1u] & ENG_ROW_MORE) ? at + 2u + eng_text_size(p, at + 2u) : 0u;
                if (taken < PG_ROWS && ds_row_ok(s, m, q)) {
                    taken++;
                    if (d == s->bin && m == mod && q == par) {
                        *found = 1;
                        return xo;
                    }
                }
                at = page_row_end(p, len, at);
            }
        }
    }
    return 0;
}
/* the extras (row_more) of the device's row on module mod's parameter par, 0 none */
static const uint8_t *ds_more(const dp_at_t *s, uint32_t mod, uint32_t par)
{
    int found;
    uint32_t xo;
    if (!s->pb)
        return dev_row_more(s->d, mod, par);
    if (par & POLY_ROW)
        return 0;
    xo = pb_page_row(s, mod, par, &found);
    return xo && xo < *s->len ? s->pb + xo : 0;
}
/* A preset of one of several instruments leaves its voices as they are (D-1809): they share the CPU, and a preset's count
 * was chosen for a patch of its own. Several: more than one track plays an instrument (a card with a structure). p's
 * extras section is at `at`, 0 none; par: the row's parameter byte (device-presets.ts voicesKept, the same rule) */
static int voices_kept(const uint8_t *p, uint32_t at, uint32_t par)
{
    uint32_t n, t, was = ENG_NO_TRACK;
    if (!at || par != (POLY_ROW | ENG_POLY_PARTS))
        return 0;
    for (n = p[at++]; n; n--) {
        t = p[at] >= ENG_KEYS_UNREACHED ? ENG_NO_TRACK : p[at] & ~ENG_KEYS_UNREACHED_TRACK;
        if (t != ENG_NO_TRACK && rd32(p + at + 1u)) {
            if (was != ENG_NO_TRACK && was != t)
                return 1;
            was = t;
        }
        at += 6u + p[at + 5u];
        at += 1u + 2u * p[at];
        at += eng_members_size(p, at);
    }
    return 0;
}
static int pg_voices_kept(uint32_t par)                 /* (the running patch's) */
{
    uint32_t len;
    const uint8_t *p = pages_src(&len);
    return p && (p[6] & 32u) && (p[7] & ENG_FLAG_EXTRAS) && voices_kept(p, eng_section_at(p, len, ENG_SEC_EXTRAS), par);
}
/* the top of the device's poly row on module mod's setting par (dev_poly_top's) */
static int32_t ds_poly_top(const dp_at_t *s, uint32_t mod, uint32_t par)
{
    int found;
    uint32_t xo, f = par & 0x7Fu;
    if (!s->pb)
        return dev_poly_top(s->d, mod, par);
    xo = pb_page_row(s, mod, par, &found);
    return found && f == ENG_POLY_PARTS && xo && xo < *s->len && s->pb[xo] ? clampi(s->pb[xo], 1, poly_max(f)) : poly_max(f);
}
/* a value into pb (proto.c m1_patch_param's): a counted record that leaves the parameter out grows to hold it, a B side
 * keeps its value (D-1005); one that would not fit in the room is left out. A value at its default that the record leaves
 * out is there already: the record stays as it is, as the editor writes it (patchbin.ts storedParams, #1738). pb_put: any
 * parameter (a drawer preset's SETTINGS into a patch not loaded yet, drawer.c), pb_param: not the global tempo nor one
 * set when the patch loads */
static void pb_put(dp_at_t *s, uint32_t mod, uint32_t par, int32_t v)
{
    uint8_t *p = s->pb;
    uint32_t at = eng_rec_at(p, *s->len, mod), t;
    if (!at)
        return;
    if (par >= eng_rec_npar(p, at) && (((t = p[at] & 0x7Fu) < N_TYPES && par < DEFS[t].npar && v == def_pdef(&DEFS[t], par))
                                       || p[1] < ENG_COUNTED || eng_rec_grow(p, s->len, s->cap, mod, par + 1u) || !(at = eng_rec_at(p, *s->len, mod))))
        return;                                         /* (a raise to SLIM's layout moves the record: found again) */
    if (eng_b_keep(p, s->len, s->cap, mod, par))
        return;
    (void)eng_rec_put(p, s->len, s->cap, at, par, v);
}
static void pb_param(dp_at_t *s, uint32_t mod, uint32_t par, int32_t v)
{
    if (!ds_tempo_row(s, mod, par) && mod < s->nmod && !DEF_FIXED(s->type[mod], par))
        pb_put(s, mod, par, v);
}
static void pb_bypass(dp_at_t *s, uint32_t mod, int on)   /* (proto.c m1_patch_bypass's) */
{
    uint32_t at = eng_rec_at(s->pb, *s->len, mod);
    if (at)
        s->pb[at] = (uint8_t)(on ? s->pb[at] | 0x80u : s->pb[at] & 0x7Fu);
}
/* the further parameters the device's row on module mod's parameter par also sets (#357) take its value, in pb (more_set's,
 * dp_more_set's) */
static void pb_more(dp_at_t *s, uint32_t mod, uint32_t par, int32_t v)
{
    const uint8_t *x;
    uint32_t i;
    for (i = 0; (x = ds_more(s, mod, par)) && i < x[0]; i++) {   /* (found again each time: a grown record moved them) */
        uint32_t m = x[1u + 2u * i], p = x[2u + 2u * i];
        if (!ds_row_ok(s, m, p) || (p & POLY_ROW) || (dp_tone && s->type[m] == T_STEPS))
            continue;
        pb_param(s, m, p, row_clip(&DEFS[s->type[m]], p, v));
    }
}
/* pb's device's preset name is name as the extras keep it (dev_text.h), in any case */
static int pb_named(const dp_at_t *s, const char *name)
{
    const uint8_t *p = s->pb;
    char t[DEV_TEXT_MAX];
    uint32_t at = pb_extra(s, s->bin), nl = p[at + 5u], i;
    if (dev_text(name, t) != nl)
        return 0;
    for (i = 0; i < nl; i++) {
        uint32_t a = p[at + 6u + i], b = (uint8_t)t[i];
        if (a >= 'a' && a <= 'z')
            a -= 32u;
        if (b >= 'a' && b <= 'z')
            b -= 32u;
        if (a != b)
            return 0;
    }
    return 1;
}
/* the preset's name into pb's device extras as proto.c m1_preset_name writes it (dev_text.h); what follows moves; a name
 * that would not fit is left out */
static void pb_name(dp_at_t *s, const char *name)
{
    uint8_t *p = s->pb;
    char t[DEV_TEXT_MAX];
    uint32_t at = pb_extra(s, s->bin), len = *s->len, n, old, j;
    if (!at)
        return;
    n = dev_text(name, t);
    old = p[at + 5u];
    if (len + n > s->cap + old)
        return;
    p[at + 5u] = (uint8_t)n;
    at += 6u;
    if (n > old)
        for (j = len; j-- > at + old;)
            p[j + n - old] = p[j];
    else if (n < old)
        for (j = at + old; j < len; j++)
            p[j - (old - n)] = p[j];
    *s->len = len + n - old;
    for (j = 0; j < n; j++)
        p[at + j] = (uint8_t)t[j];
}
/* s: binary buf (*len bytes, room for cap) and its device of this structure: the one at index dev in its device lists
 * when it has that structure, else the first that has. 0; -1 malformed, or no such device */
static int dp_pb_open(dp_at_t *s, uint8_t *buf, uint32_t *len, uint32_t cap, uint32_t dev, uint32_t structure)
{
    uint32_t n = *len, at, i, k;
    s->pb = buf;
    s->len = len;
    s->cap = cap;
    s->len0 = n;
    s->rack = 0;
    s->fmt = n > 1u ? buf[1] : 0u;
    s->main = -1;
    if (n < 8u || n > cap || eng_nmod(buf) > ENG_MAX_MODULES || !(at = eng_records_at(buf, n)))
        return -1;
    s->nmod = eng_nmod(buf);
    for (i = 0; i < s->nmod; i++) {
        s->grp[i] = (uint8_t)eng_member(buf, n, i);   /* (eng_records_at: the membership bytes are there) */
        if (!eng_rec_ok(buf, n, at) || s->grp[i] > eng_ngrp(buf))
            return -1;
        s->type[i] = buf[at] & 0x7Fu;
        if (s->type[i] == T_FM1 && s->main < 0)
            s->main = (int32_t)i;
        at += eng_rec_size(buf, at);
    }
    if (at > n || !eng_cables_to(buf, n, at) || !(s->pages = pages_at(buf, n)) || !eng_devices_end(buf, n, s->pages)
        || !(buf[7] & ENG_FLAG_EXTRAS) || !(s->extras = eng_section_at(buf, n, ENG_SEC_EXTRAS)) || s->extras >= n
        || !eng_extras_end(buf, n, s->extras) || !(at = eng_section_at(buf, n, ENG_SEC_BUTTONS)) || at > n)
        return -1;
    if (buf[7] & (ENG_FLAG_FX_BUS >> 8)) {          /* (the rack: eng_rack_end checks its counts and bounds) */
        const uint8_t *t;
        at = eng_section_at(buf, n, ENG_SEC_FX);
        if (!at || at > n || !eng_rack_end(buf, n, at))
            return -1;
        s->rack = at;
        for (i = 0; i < ds_fx_count(s); i++)
            for (k = ds_fx_targets(s, i, &t); k--;)
                if (t[k] >= s->nmod)
                    return -1;
    }
    for (k = 0; k < buf[s->extras] && pb_dev_structure(s, k) != structure; k++)
        ;
    if (dev < buf[s->extras] && pb_dev_structure(s, dev) == structure)
        k = dev;
    if (!structure || k >= buf[s->extras])
        return -1;
    return ds_point(s, k) ? 0 : -1;
}

/* FXP1 (formats 55..65's master FX bus, D-1010) hashes binary bytes, not printed hex. Footer words are signed whole Q16
 * numbers. The FM-1 still reads these presets on such a patch (a bank slot saved before 1.26.3 with its user presets) */
static uint32_t dp_fx_hash(uint32_t base, uint32_t mask)
{
    uint32_t h = 2166136261u, i;
    static const uint8_t prefix[4] = {'F', 'X', 'P', '1'};
    for (i = 0; i < 4u; i++) h = (h ^ prefix[i]) * 16777619u;
    for (i = 0; i < 4u; i++) h = (h ^ ((base >> (8u * i)) & 255u)) * 16777619u;
    return (h ^ mask) * 16777619u;
}

/* FXP1: only the sole non-master structure-bearing device of a master FX bus patch owns the graph-recognized rack */
static uint32_t ds_fx_mask(const dp_at_t *s)
{
    uint32_t i, n, bus, self, owner = UINT32_MAX, mask = 0;
    if (ds_fmt(s) >= 66u || (!s->pb && s->d >= pg_ndev) || !ds_structure(s) || !ds_fx_count(s)) return 0;
    bus = ds_fx_device(s, 0);
    self = s->pb ? s->bin : pg_dev[s->d].bin;
    n = s->pb ? s->pb[ds_at(s, s->extras)] : pg_ndev;
    for (i = 0; i < n; i++) {
        uint32_t bin = s->pb ? i : pg_dev[i].bin;
        if ((s->pb ? pb_dev_structure(s, i) : pg_dev[i].structure) && bin != bus) {
            if (owner != UINT32_MAX) return 0;
            owner = bin;
        }
    }
    if (owner != self) return 0;
    for (i = 0; i < ds_fx_count(s); i++) {
        uint32_t kind = ds_fx_kind(s, i);
        if (kind >= 4u || ds_fx_device(s, i) != bus || (mask & (1u << kind))) return 0;
        mask |= 1u << kind;
    }
    return mask;
}

/* FXD1 (the FX drawer, 1.26.3, docs/ARCHITECTURE.md): an instrument with an FX drawer has its presets with its drawer, the
 * values [ its rows | each effect in chain order: on (0 / 1), the effect's rows | lo16 base, hi16 base, n, 23119 ] under
 * FNV-1a over 'F','X','D','1', the base structure (u32 LE), n (u8) and each effect's structure (u32 LE): a preset lists
 * only where the instrument and every effect match, device for device (web/src/fx-preset-format.ts) */
#define FXD1_MAGIC 23119
static uint32_t dp_fnv(uint32_t h, uint32_t v, uint32_t bytes)
{
    uint32_t i;
    for (i = 0; i < bytes; i++)
        h = (h ^ ((v >> (8u * i)) & 255u)) * 16777619u;
    return h;
}
/* The walker's instrument's FXD1 namespace for its drawer in form `form`: 0 today's; 1 as 1.33 made it, each Drive and
 * Overdrive without its dc row (drawer_older.h); 2 as 1.26.3 .. 1.32 made it, that and without the factory Compressor a
 * factory drawer has last (D-1241). 0 when it has no drawer (or an effect the patch shows no structure for), or the form is today's or
 * does not apply (D-1684, build/design/v1341/translation.md) */
#include "drawer_older.h"
static uint32_t ds_fxd_key(dp_at_t *s, uint32_t form)
{
    uint32_t base = ds_structure(s), own = ds_bin(s), first, n, e, h, st = 1, k, older = form != 1u;
    if (!base || !ds_drawer(s, own, &first, &n))
        return 0;
    if (form == 2u) {                                   /* (the factory Compressor last, on a drawer the factory has presets for) */
        k = n && ds_point(s, ds_fx_device(s, first + n - 1u)) && ds_structure(s) == DO_COMPRESSOR;
        (void)ds_point(s, own);
        if (!k || fc_preset_find(ds_fxd_key(s, 0), 0) < 0)
            return 0;
        n--;
    }
    h = dp_fnv(dp_fnv(dp_fnv(2166136261u, 0x31445846u, 4u), base, 4u), n, 1u);   /* ('F','X','D','1') */
    for (e = first; st && e < first + n; e++)
        if ((st = ds_point(s, ds_fx_device(s, e)) ? ds_structure(s) : 0u) != 0u) {
            for (k = 0; form && k < DO_DC_N && DO_DC_NOW[k] != st; k++)
                ;
            if (form && k < DO_DC_N)
                st = DO_DC_WAS[k], older = 1;
            h = dp_fnv(h, st, 4u);
        }
    (void)ds_point(s, own);
    return st && older ? h : 0u;
}
/* the walker's device's namespace beyond its structure: FXD1 when it owns an FX drawer, FXP1 when it is the sole
 * instrument of a master FX bus; 0 none (or a drawer's effect the patch shows no structure for) */
static uint32_t ds_scope(dp_at_t *s)
{
    uint32_t first, n, mask;
    if (!ds_structure(s))
        return 0;
    if (ds_drawer(s, ds_bin(s), &first, &n))
        return ds_fxd_key(s, 0);
    mask = ds_fx_mask(s);
    return mask ? dp_fx_hash(ds_structure(s), mask) : 0u;
}
/* an FXD1 preset's length for the walker's instrument, its drawer's effects first .. first + n (ds_scope passed) */
static uint32_t ds_fxd_size(dp_at_t *s, uint32_t first, uint32_t n)
{
    uint32_t own = ds_bin(s), total = ds_nrows(s) + 4u, e;
    for (e = first; e < first + n; e++)
        total += ds_point(s, ds_fx_device(s, e)) ? 1u + ds_nrows(s) : 0u;
    (void)ds_point(s, own);
    return total;
}
/* device d's presets' namespace: its FX-scoped one, else its structure */
static uint32_t dp_structure(uint32_t d)
{
    dp_at_t s;
    uint32_t scope = ds_scope(dp_eng(&s, d));
    return scope ? scope : pg_dev[d].structure;
}

static const uint8_t DP_FX_N[4] = {4, 3, 6, 6};
static const uint8_t DP_FX_PAR[4][6] = {
    {SHAPE_P_DRIVE, SHAPE_P_MODE, SHAPE_P_LEVEL, SHAPE_P_SYM},
    {CHORUS_P_RATE, CHORUS_P_DEPTH, CHORUS_P_MIX},
    {DELAY_P_TIME, DELAY_P_FB, DELAY_P_MIX, DELAY_P_SYNC, DELAY_P_PINGPONG, DELAY_P_NOTE},
    {REVERB_P_SIZE, REVERB_P_DAMP, REVERB_P_MIX, REVERB_P_PRE, REVERB_P_MOD, REVERB_P_FREEZE}
};

static uint32_t dp_fx_size(uint32_t mask)
{
    uint32_t k, n = 4;
    for (k = 0; k < 4u; k++) if (mask & (1u << k)) n += 1u + DP_FX_N[k];
    return n;
}

static uint32_t ds_fx_stage(const dp_at_t *s, uint32_t kind)
{
    uint32_t st;
    for (st = 0; st < ds_fx_count(s); st++) if (ds_fx_kind(s, st) == kind) return st;
    return UINT32_MAX;
}
static __attribute__((noinline)) uint32_t dp_fx_stage(uint32_t kind)   /* (not inlined: its dp_at_t off its callers' frames, #1452) */
{
    dp_at_t s;
    return ds_fx_stage(dp_eng(&s, 0), kind);
}

/* Actual graph bindings, independent of labels, pagination, and row order. The reverb mix is
 * the Macro on the wet return's B input, never the wet-only kernel's mix parameter. */
static int ds_fx_binding(const dp_at_t *s, uint32_t stage, uint32_t control, uint32_t target, uint32_t *mod, uint32_t *par)
{
    const uint8_t *targets;
    uint32_t n = ds_fx_targets(s, stage, &targets), kind = ds_fx_kind(s, stage), i, j;
    if (kind >= 4u || control >= DP_FX_N[kind] || target >= n) return 0;
    *mod = targets[target];
    *par = DP_FX_PAR[kind][control];
    if (kind == ENG_FX_REVERB && control == 2u) {
        uint32_t mix = UINT32_MAX;
        for (i = 0; i < ds_ncables(s); i++) {
            uint32_t f, fp, t, tp;
            ds_cable(s, i, &f, &fp, &t, &tp);
            if (f != targets[0] || fp != REVERB_O_OUT || ds_type(s, t) != T_MATH || tp != MATH_I_A) continue;
            for (j = 0; j < ds_ncables(s); j++) {
                uint32_t a, ap, b, bp;
                ds_cable(s, j, &a, &ap, &b, &bp);
                if (b == t && bp == MATH_I_B && ds_type(s, a) == T_MACRO && ap == MACRO_O_OUT) {
                    if (mix != UINT32_MAX && mix != a) return 0;
                    mix = a;
                }
            }
        }
        if (mix == UINT32_MAX) return 0;
        *mod = mix;
        *par = MACRO_P_VALUE;
    }
    return ds_row_ok(s, *mod, *par);
}
static __attribute__((noinline)) int dp_fx_binding(uint32_t stage, uint32_t control, uint32_t target, uint32_t *mod, uint32_t *par)   /* (#1452) */
{
    dp_at_t s;
    return ds_fx_binding(dp_eng(&s, 0), stage, control, target, mod, par);
}

/* the walker's device's rows hold values in range at pr_at[at ..] (a poly row a whole number within its setting) */
static int ds_rows_ok(const dp_at_t *s, uint32_t at)
{
    uint32_t i, m, p;
    for (i = 0; i < ds_nrows(s); i++, at++) {
        ds_row(s, i, &m, &p);
        if (m == 0xFFu) continue;
        if (!ds_row_ok(s, m, p)) return 0;
        if (p & POLY_ROW) {
            if (pr_at[at] % 65536 || pr_at[at] < ((p & 0x7Fu) == ENG_POLY_PARTS ? 65536 : 0) ||
                pr_at[at] / 65536 > poly_max(p & 0x7Fu)) return 0;
        } else if (pr_at[at] < def_pmin(&DEFS[ds_type(s, m)], p) || pr_at[at] > DEF_TOP(&DEFS[ds_type(s, m)], p)) return 0;
    }
    return 1;
}
/* an FX-scoped preset's footer at pr_at[n - 4 ..]: the base structure, the drawer's effects or the bus's kinds, magic */
static int dp_footer_ok(int n, uint32_t base, uint32_t count, int32_t magic)
{
    const int32_t *f = pr_at + n - 4;
    return f[0] == (int32_t)(int16_t)base * 65536 && f[1] == (int32_t)(int16_t)(base >> 16) * 65536
        && f[2] == (int32_t)count * 65536 && f[3] == magic * 65536;
}
/* k zeros into pr_vals at `at` (n values), the rest moved up: the new count, 0 no room */
static int dp_vals_open(int n, uint32_t at, uint32_t k)
{
    uint32_t j;
    if (at > (uint32_t)n || (uint32_t)n + k > PS_MAXV)
        return 0;
    for (j = (uint32_t)n; j-- > at;)
        pr_vals[j + k] = pr_vals[j];
    for (j = 0; j < k; j++)
        pr_vals[at + j] = 0;
    return n + (int)k;
}
/* a user record of the walker's instrument's drawer in older form `form` (ds_fxd_key; its n values in pr_vals) as
 * today's, in place (D-1684): form 2, the factory Compressor off at its rows as made before the footer and counted there; each Drive and
 * Overdrive its rows mapped onto its form with the dc row, that row 0 (off). The new count, 0 when it does not fit */
static int ds_older_vals(dp_at_t *s, int n, uint32_t form)
{
    uint32_t own = ds_bin(s), first, cnt, e, at = ds_nrows(s), k, i;
    int32_t was[DO_DC_ROWS];
    if (pr_at != pr_vals || n < 4 || !ds_drawer(s, own, &first, &cnt))
        return 0;
    if (form == 2u) {
        if (!(n = dp_vals_open(n, (uint32_t)n - 4u, 1u + DO_COMPRESSOR_N)))
            return 0;
        for (i = 0; i < DO_COMPRESSOR_N; i++)
            pr_vals[(uint32_t)n - 4u - DO_COMPRESSOR_N + i] = DO_COMPRESSOR_V[i];
        pr_vals[n - 2] += 65536;
    }
    for (e = first; n && e < first + cnt; e++) {
        if (!ds_point(s, ds_fx_device(s, e)))
            n = 0;
        for (k = 0; n && k < DO_DC_N && DO_DC_NOW[k] != ds_structure(s); k++)
            ;
        if (n && k < DO_DC_N) {                         /* (its rows as they were: one up once the dc row's room opens) */
            n = at + 1u + DO_DC_ROWS <= PS_MAXV ? dp_vals_open(n, at + 1u, 1u) : 0;
            for (i = 0; n && i + 1u < DO_DC_NROWS[k]; i++)
                was[i] = pr_vals[at + 2u + i];
            for (i = 0; n && i < DO_DC_NROWS[k]; i++)
                pr_vals[at + 1u + i] = DO_DC_OPS[k][i] == DO_DC ? 0 : was[DO_DC_OPS[k][i]];
        }
        at += 1u + ds_nrows(s);
    }
    (void)ds_point(s, own);
    return n;
}
/* Validate the entire envelope and all bindings before touching synth, pattern, or rack state.
 * A scoped key without a valid tail is never treated as a shortened legacy preset. A user record keyed to an older form
 * of the device's drawer becomes today's first (ds_older_vals). How many values the entry has (0 refused) */
static int ds_check(dp_at_t *s, int n)
{
    uint32_t mask, base = ds_structure(s), nrows = ds_nrows(s), own = ds_bin(s), at, kind, c, t, m, p, first, cnt, e,
             scope = ds_scope(s);
    int ok = 1;
    if (n <= 0) return 0;
    if (pr_structure == base) return n;
    for (c = 1; c < 3u && pr_structure && pr_structure != scope; c++)
        if (pr_structure == ds_fxd_key(s, c) && (n = ds_older_vals(s, n, c)) > 0)
            pr_structure = scope;
    if (n <= 0 || pr_structure != scope || !pr_structure || (uint32_t)n > PS_MAXV) return 0;
    if (ds_drawer(s, own, &first, &cnt)) {            /* FXD1: the instrument's rows, then each effect's on and rows */
        if ((uint32_t)n != ds_fxd_size(s, first, cnt) || !dp_footer_ok(n, base, cnt, FXD1_MAGIC) || !ds_rows_ok(s, 0))
            return 0;
        for (at = nrows, e = first; ok && e < first + cnt; e++) {
            ok = ds_point(s, ds_fx_device(s, e)) && (pr_at[at] == 0 || pr_at[at] == 65536) && ds_rows_ok(s, at + 1u);
            at += 1u + ds_nrows(s);
        }
        (void)ds_point(s, own);
        return ok ? n : 0;
    }
    mask = ds_fx_mask(s);                               /* FXP1: the rows, then each stage's on and its fixed controls */
    if ((uint32_t)n != nrows + dp_fx_size(mask) || !dp_footer_ok(n, base, mask, 23118) || !ds_rows_ok(s, 0)) return 0;
    for (at = nrows, kind = 0; kind < 4u; kind++) if (mask & (1u << kind)) {
        uint32_t stage = ds_fx_stage(s, kind), count = ds_fx_targets(s, stage, 0);
        if (!count || (pr_at[at] != 0 && pr_at[at] != 65536)) return 0;
        at++;
        for (c = 0; c < DP_FX_N[kind]; c++, at++)
            for (t = 0; t < count; t++) {
                if (!ds_fx_binding(s, stage, c, t, &m, &p) ||
                    pr_at[at] < def_pmin(&DEFS[ds_type(s, m)], p) || pr_at[at] > DEF_TOP(&DEFS[ds_type(s, m)], p) ||
                    (kind == ENG_FX_REVERB && c == 2u && (pr_at[at] < 0 || pr_at[at] > 65536))) return 0;
            }
    }
    return n;
}
static __attribute__((noinline)) int dp_validate(uint32_t d, int n)   /* (not inlined: its dp_at_t off its callers' frames, #1452) */
{
    dp_at_t s;
    return ds_check(dp_eng(&s, d), n);
}

/* pr_list's factory entries 0 .. nf - 1 without those whose name one of its user entries nf .. n - 1 has (in any case):
 * a user preset saved under a factory preset's name takes its place (D-1235). The list's new length */
static uint32_t dp_unshadow(uint32_t nf, uint32_t n)
{
    char fn[FC_PNAME + 1u], un[PS_NAME + 1u];
    uint32_t k, u, w = 0;
    int hit;
    for (k = 0; k < nf; k++) {
        hit = 0;
        if (fc_preset_name(pr_list[k], fn) >= 0)
            for (u = nf; u < n && !hit; u++)
                hit = !ps_name_of(pr_list[u] & 0xFFu, un) && !ps_name_cmp(fn, un);
        if (!hit)
            pr_list[w++] = pr_list[k];
    }
    for (u = nf; u < n; u++)
        pr_list[w++] = pr_list[u];
    return w;
}

/* the FXD1 namespace of the v2 record read last (ps_read) for an instrument of structure base: the hash over its DRAWER
 * section's effects (ds_scope's); 0 when it has none or a malformed one (fw-contract.md (a), D-1676) */
static uint32_t dp_drawer_key(uint32_t base)
{
    const int32_t *s;
    uint32_t w, h, k;
    if (!(s = ps_section(PS_SEC_DRAWER, &w)) || !w || (uint32_t)s[0] + 1u != w || (uint32_t)s[0] > 32u)
        return 0;
    h = dp_fnv(dp_fnv(dp_fnv(2166136261u, 0x31445846u, 4u), base, 4u), (uint32_t)s[0], 1u);   /* ('F','X','D','1') */
    for (k = 1; k < w; k++)
        h = dp_fnv(h, (uint32_t)s[k], 4u);
    return h;
}

/* device d's drawer's older FXD1 namespaces (ds_fxd_key forms 1 and 2, D-1684) into old[0], old[1]; 0 none */
static __attribute__((noinline)) void dp_older(uint32_t d, uint32_t *old)   /* (its dp_at_t off its callers' frames, #1452) */
{
    dp_at_t s;
    old[0] = ds_fxd_key(dp_eng(&s, d), 1u);
    old[1] = ds_fxd_key(&s, 2u);
}
/* user record `slot` of the device's own structure (base) lists for it: 1 every readable one, a v2 drawer preset whatever
 * its drawer holds (the FM-1 rebuilds the drawer as it loads, drawer.c; D-1217 amended, D-1686); 2 a v2 drawer preset of
 * an older form of the device's drawer (old, dp_older: it loads as today's, D-1684); 0 not */
static int dp_user_listed(uint32_t slot, uint32_t base, const uint32_t *old)
{
    uint32_t st, n, w, k;
    char nm[PS_NAME + 1u];
    if (ps_read(slot, &st, nm, &n))
        return 0;
    if (!ps_section(PS_SEC_DRAWER, &w))
        return 1;
    k = dp_drawer_key(base);
    return k && (k == old[0] || k == old[1]) ? 2 : 1;
}
/* user record `slot`'s name is that of one of pr_list's user entries from .. n - 1 (in any case), or unreadable */
static int dp_named_in(uint32_t from, uint32_t n, uint32_t slot)
{
    char a[PS_NAME + 1u], b[PS_NAME + 1u];
    if (ps_name_of(slot, a))
        return 1;
    for (; from < n; from++)
        if (!ps_name_of(pr_list[from] & 0xFFu, b) && !ps_name_cmp(a, b))
            return 1;
    return 0;
}

#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
static const mt_recipe_t *mt_recipe(uint32_t d);
#endif

/* Prefer the authored factory bank for this exact rack, falling back to base factory sounds.
 * Both user namespaces remain visible; factory entries are never synthesized at recall time. A factory entry whose name
 * a user entry of the list has is left out: that user preset takes its place (D-1235, as in the editor's lists,
 * device-presets.ts unshadowed), and deleting it brings the factory one back. Then the drawer presets of the drawer's
 * older forms (D-1684: they load as today's), but those whose name a user entry before them has. */
static uint32_t dp_list(uint32_t d)
{
    uint8_t slots[PS_SLOTS];
    uint32_t n = 0, nf, k, m, scoped, factory, base, ns, j, old[2];
    int f, u;
    if (d >= pg_ndev || !pg_dev[d].structure)
        return 0;
#ifdef MT_USER_SOURCES
    int slot = mt_library_slot(d);
    if (slot != -1) {
        if (slot < 0) return 0;
        n = instrument_preset_count(slot);
        if (n > PR_MAX) return 0;
        for (k = 0; k < n; k++) pr_list[k] = (uint16_t)(PR_BUNDLE | k << 6 | slot);
        return n;
    }
#endif
    scoped = dp_structure(d);
    factory = base = pg_dev[d].structure;
    dp_older(d, old);
    if (scoped != factory && fc_preset_find(scoped, 0) >= 0)
        factory = scoped;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    else if (dp_tone) {
        const mt_recipe_t *r = mt_recipe(d);
        if (r && fc_preset_find(r->key, 0) >= 0) factory = r->key;
    }
#endif
    for (f = fc_preset_find(factory, 0); f >= 0 && n < FC_STRUCT_PRESETS; f = fc_preset_find(factory, (uint32_t)f + 1u))
        pr_list[n++] = (uint16_t)f;
    nf = n;
    for (j = 0; j < 5u; j++) {                          /* the base's, the drawer's; the base's v2 of an older drawer, the
                                                         * older drawers' v1 */
        ns = j == 1u ? scoped : j > 2u ? old[j - 3u] : base;
        if (!ns || (j == 1u && scoped == base))
            continue;
        m = ps_list(ns, slots, PS_SLOTS);
        for (k = 0; k < m && k < PS_SLOTS && n < PR_MAX; k++) {
            u = j == 0u || j == 2u ? dp_user_listed(slots[k], base, old) : 2;
            if (j == 1u || (j == 0u ? u == 1 : u == 2 && !dp_named_in(nf, n, slots[k])))
                pr_list[n++] = (uint16_t)(PR_USER | slots[k]);
        }
    }
    return n > nf ? dp_unshadow(nf, n) : n;
}

/* entry e's name (17 bytes) and values (pr_at): how many values, -1 unreadable */
static int dp_entry(uint16_t e, char *name)
{
    uint32_t k, n, st;
    if (e & PR_USER) {
#ifdef MT_USER_SOURCES
        if ((e & PR_BUNDLE) == PR_BUNDLE) {
            int words = instrument_preset(e & 63u, (e >> 6) & 255u, &st, name, ps_vbuf);
            if (words <= 0 || !ps_body_ok(ps_vbuf, words)) return -1;
            ps_rv = 2;
            ps_rw = words;
            n = (uint32_t)ps_vbuf[0] & 0x3FFu;
            if (ps_section(PS_SEC_PATTERN, &k) || ps_section(PS_SEC_SONG, &k)) return -1;
        } else
#endif
        if (ps_read(e & 0xFFu, &st, name, &n))
            return -1;
        pr_key = st;
        pr_structure = ps_section(PS_SEC_DRAWER, &k) ? dp_drawer_key(st) : st;   /* (a v2 drawer preset: its drawer's) */
        for (k = 0; k < n; k++)
            pr_vals[k] = ps_vals()[k];
        pr_at = pr_vals;
        return (int)n;
    }
    pr_key = pr_structure = fc_preset_structure(e);
    k = (uint32_t)fc_preset_name(e, name);
    pr_at = (int)k >= 0 ? fc_preset_values(e, pr_vals, sizeof pr_vals / sizeof *pr_vals) : 0;
    return pr_at ? (int)k : -1;
}

/* device d's row i value now (canonical order, as a preset holds it) */
static int32_t dp_row_value(uint32_t d, uint32_t i)
{
    uint32_t mod = pg_dev[d].rows[2u * i], par = pg_dev[d].rows[2u * i + 1u];
    return mod == 0xFFu ? 0 : (par & POLY_ROW) ? (row_ok(mod, par) ? poly_value(mod, par & 0x7Fu) << 16 : 0) : eng_get_param(mod, par);
}

/* device d's rows 0 .. n - 1 hold the values at pr_at[at ..] (a poly row its whole number) */
static int dp_rows_same(uint32_t d, uint32_t at, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n && i < pg_dev[d].nrows; i++) {
        uint32_t mod = pg_dev[d].rows[2u * i], par = pg_dev[d].rows[2u * i + 1u];
        int32_t v = pr_at[at + i];
        if (mod == 0xFFu)
            continue;
        if (par & POLY_ROW) {
            if (row_ok(mod, par) && !pg_voices_kept(par) && poly_value(mod, par & 0x7Fu) != clampi((v + 32768) >> 16, 0, dev_poly_top(d, mod, par)))
                return 0;
        } else if (eng_type(mod) >= 0 && par < DEFS[eng_type(mod)].npar && eng_get_param(mod, par) != v)
            return 0;
    }
    return 1;
}
static __attribute__((noinline)) uint32_t dp_fx_mask(uint32_t d)   /* (not inlined: its dp_at_t off its callers' frames, #1452) */
{
    dp_at_t s;
    return ds_fx_mask(dp_eng(&s, d));
}

/* whether loading entry e (its values at pr_at, n of them) would leave device d as it is: each row dp_load
 * sets holds the entry's value already (a poly row at its whole number); rows past a shorter entry are kept by a load,
 * so they do not count; an FX-scoped one's effects (an effect of no runtime targets: its on/off is not the preset's,
 * fxd_on). An entry of no values never matches. */
static int dp_same(uint32_t d, int n)
{
    uint32_t first, cnt, e, at = pg_dev[d].nrows;
    if ((n = dp_validate(d, n)) <= 0 || !dp_rows_same(d, 0, (uint32_t)n))
        return 0;
    if (pr_structure == pg_dev[d].structure)
        return 1;
    if (dp_drawer(d, &first, &cnt)) {
        for (e = first; e < first + cnt; e++) {
            uint32_t ed = pages_dev_of(eng_fx_device(e));   /* (dp_validate: every effect is a device) */
            if ((eng_fx_targets(e, 0) && pr_at[at] != eng_fx_on(e) * 65536) || !dp_rows_same(ed, at + 1u, pg_dev[ed].nrows))
                return 0;
            at += 1u + pg_dev[ed].nrows;
        }
    } else {
        uint32_t mask = dp_fx_mask(d), kind, c, t, m, p;
        for (kind = 0; kind < 4u; kind++) if (mask & (1u << kind)) {
            uint32_t stage = dp_fx_stage(kind);
            if (pr_at[at++] != eng_fx_on(stage) * 65536) return 0;
            for (c = 0; c < DP_FX_N[kind]; c++, at++)
                for (t = 0; t < eng_fx_targets(stage, 0); t++)
                    if (!dp_fx_binding(stage, c, t, &m, &p) || eng_get_param(m, p) != pr_at[at]) return 0;
        }
    }
    return 1;
}

/* where device d's list stands: the entry named as the device's preset; a device not set to one (a patch just loaded,
 * #432): the first entry whose values it has (a fresh factory engine is on Init, so the next is the first after it);
 * -1 none. The name is not set by a match: only a load or a store names the device's preset. */
static int dp_current(uint32_t d, uint32_t n)
{
    char nm[17];
    uint32_t k;
    int c, named = -1, same = -1;
    for (k = 0; k < n; k++) {
        c = dp_entry(pr_list[k], nm);
        if (c >= 0 && ((pr_list[k] & PR_USER) ? pr_key != pr_structure : dp_tone) && pg_pname[d][0] && !ps_name_cmp(nm, pg_pname[d])
            && pg_pstructure[d] == pr_key)
            return (int)k;                              /* (a v2 drawer preset it is set to, its drawer rebuilt or waiting) */
        if (c < 0 || (c = dp_validate(d, c)) <= 0) continue;
        if (pg_pname[d][0] && !ps_name_cmp(nm, pg_pname[d])) {
            if (pg_pstructure[d] && pg_pstructure[d] == pr_key) return (int)k;
            if (dp_same(d, c)) {
                if (same < 0 || pr_structure != pg_dev[d].structure) same = (int)k;
            }
            if (named < 0 || pr_structure != pg_dev[d].structure) named = (int)k;
        } else if (!pg_pname[d][0] && dp_same(d, c)) {
            if (same < 0 || pr_structure != pg_dev[d].structure) same = (int)k;
        }
    }
    return same >= 0 ? same : named;
}

/* Resolve display-only names while both namespaces still exist, before deletion.
 * Runtime loads/stores carry exact identity; native saved patches retain their old layout. */
static void dp_remember_names(void)
{
    uint32_t d;
    pages_ensure();
    for (d = 0; d < pg_ndev; d++) if (pg_pname[d][0] && !pg_pstructure[d]) {
        int k = dp_current(d, dp_list(d));
        char nm[17];
        if (k >= 0 && dp_entry(pr_list[k], nm) >= 0) pg_pstructure[d] = pr_key;
    }
}

static void dp_name_set(uint32_t d, const char *name)
{
    uint32_t k;
    for (k = 0; k < 16u && name[k]; k++)
        pg_pname[d][k] = name[k];
    pg_pname[d][k] = 0;
    pg_pstructure[d] = 0;
    if (!m1_preset_name(pg_dev[d].bin, pg_pname[d]))
        pg_built_at = 0xFFFFFFFFu;                      /* (the binary moved after it: the pages are read again, the names kept) */
}

/* PRESET_LIVE (proto.c, #1545): the editor loads a preset into device dev (its index in the binary's device list) under
 * Live. The begin names the device's modules to the engine (its dip) and the PARAMs after it glide or dip
 * (eng_preset_param); the end gives the device the preset's name, as a PRESET turn does (dp_name_set). A device the
 * running patch does not have: a load with no module named (what reaches the Output dips), no name */
static __attribute__((noinline)) void m1_preset_live(uint32_t dev, int begin, const char *name)
{
    uint32_t d, i;
    pages_ensure();
    d = pages_dev_of(dev);
    if (begin) {
        eng_preset_begin(m1_glide_area());          /* (bank_buf, as dp_load's; kept: the PARAMs set the rows at once) */
        for (i = 0; d < pg_ndev && i < pg_dev[d].nmem; i++)
            eng_preset_member(pg_mem(d, i));
        return;
    }
    eng_preset_end();
    if (d < pg_ndev && name[0])
        dp_name_set(d, name);
}

static const ppage_t *dev_row_find(uint32_t d, uint32_t mod, uint32_t par, uint32_t *k)
{
    uint32_t first = pg_dev[d].pg0;
    return row_in(first, first + pg_dev[d].npg, mod, par, k);
}

/* the extras (row_more) of device d's page row on module mod's parameter par, 0 none */
static const uint8_t *dev_row_more(uint32_t d, uint32_t mod, uint32_t par)
{
    uint32_t k;
    const ppage_t *pg = dev_row_find(d, mod, par, &k);
    return pg ? row_more(pg, k) : 0;
}

/* the top of device d's poly row on module mod's setting par (poly_top), poly_max when it has no such row */
static int32_t dev_poly_top(uint32_t d, uint32_t mod, uint32_t par)
{
    uint32_t k;
    const ppage_t *pg = dev_row_find(d, mod, par, &k);
    return pg ? poly_top(pg, k) : poly_max(par & 0x7Fu);
}

#include "preset_pattern.h"
/* device d's driving tracks into mods (ENG_MAX_TRACKS): the Steps modules its keys or its gate inputs reach, in module
 * order (pages.ts patternDriver); how many */
static uint32_t dp_pattern_tracks(uint32_t d, uint8_t *mods)
{
    eng_mset_t sources = mset_none(), maps = mset_none();
    uint32_t k, i, f, fp, t, tp, has_map = 0, n = 0;
    pages_ensure();
    /* Keys into poly members, or gate cables into this device. eng_arms follows only bounded key-source chains. */
    for (k = 0; k < pg_dev[d].nmem; k++) {
        uint32_t member = pg_mem(d, k);
        int type = eng_type(member);
        if (type != T_DRUMMAP && type != T_STEPS && type != T_ARP && type != T_HARM) {
            eng_mset_t a = eng_arms(member);
            mset_or(&sources, &a);
        }
        for (i = 0; i < (uint32_t)eng_ncables(); i++) {
            int source;
            eng_mset_t a;
            eng_cable(i, &f, &fp, &t, &tp);
            if (t != member || type < 0 || tp >= 32u || !(PRESET_GATE_IN[type] & (1u << tp))) continue;
            source = eng_type(f);
            if ((source != T_STEPS && source != T_ARP && source != T_HARM && source != T_DRUMMAP)
                || fp >= 32u || !(PRESET_GATE_OUT[source] & (1u << fp))) continue;
            a = eng_arms(f);
            if (source == T_DRUMMAP) { has_map = 1; mset_or(&maps, &a); }
            else mset_or(&sources, &a);
        }
    }
    /* The drum map owns the drum default when a Steps track reaches it; companion melodic tracks keep their patterns. Maps
     * that no track reaches drive nothing, so the other gate and keys sources decide (pages.ts patternDriver) */
    if (has_map)
        for (i = 0; i < (uint32_t)eng_nmodules(); i++)
            if (mset_has(maps, i) && eng_type(i) == T_STEPS) {
                sources = maps;
                break;
            }
    for (i = 0; i < (uint32_t)eng_nmodules() && n < ENG_MAX_TRACKS; i++)
        if (mset_has(sources, i) && eng_type(i) == T_STEPS)
            mods[n++] = (uint8_t)i;
    return n;
}
/* the one Steps track driving device d (its factory pattern's, D-882), -1 none or more than one */
static int dp_pattern_module(uint32_t d)
{
    uint8_t mods[ENG_MAX_TRACKS];
    return dp_pattern_tracks(d, mods) == 1u ? (int)mods[0] : -1;
}
static void dp_clear_origin(uint32_t d)
{
    int mod = dp_pattern_module(d), pattern = eng_pattern();
    if (mod >= 0 && pattern >= 0) m1_clear_origin((uint32_t)mod, (uint32_t)pattern);
}
/* the factory pattern `name` of device d's structure into *after when the pattern on show is its structure's factory
 * pattern, untouched, and the same length and rate: 1 (*old_count: its notes) */
static int dp_pattern_for(uint32_t d, const char *name, int *mod, int *pattern, uint32_t *old_count, fc_pattern_t *after)
{
    fc_pattern_t before;
    *mod = dp_pattern_module(d); *pattern = eng_pattern();
    if (*mod < 0 || *pattern < 0) return 0;
    if (preset_pattern_identity(m1_pattern_origin((uint32_t)*mod, (uint32_t)*pattern), &before) ||
        before.structure != pg_dev[d].structure || preset_pattern_find(pg_dev[d].structure, name, after) ||
        before.len != after->len || before.rate != after->rate ||
        !preset_pattern_untouched((uint32_t)*mod, (uint32_t)*pattern, &before)) return 0;
    *old_count = before.n;
    return 1;
}
static __attribute__((noinline)) void dp_pattern(uint32_t d, const char *name)   /* (not inlined: off dp_load's frame, #1745) */
{
    int mod, pattern;
    uint32_t old_count;
    fc_pattern_t after;
    if (dp_pattern_for(d, name, &mod, &pattern, &old_count, &after))
        (void)m1_default_pattern((uint32_t)mod, (uint32_t)pattern, after.notes, after.n, after.identity);
}

/* ---- presets' pattern and song pointers (1.34, Q11c, Q11d, D-1677, D-1678; build/design/v134/fw-contract.md (a)): a v2
 * record's PATTERN section names a stored entry for the device's driving tracks' selected pattern, its SONG section a song
 * (its entries, each pattern's entry); the entries hold the driving tracks only (patlink.c pl_preset_payload) */
static uint32_t pl_preset_payload(uint32_t p, const uint8_t *mods, uint32_t nt, uint32_t layout, const uint8_t *mem,
                                  uint32_t nm, uint32_t old, uint8_t *out, uint32_t cap, uint32_t *hash);   /* (patlink.c) */
static int pl_entry_stat(uint32_t id, uint32_t *len, uint32_t *hash);
static int pl_preset_load(uint32_t p, uint32_t id, const uint8_t *mods, uint32_t nt, uint32_t layout, const uint8_t *mem,
                          uint32_t nm);
static void m1_patch_patterns(void);                     /* (proto.c: the patterns and songs section after an edit) */
static void m1_song_now(uint32_t s);                     /* (proto.c: SONG_NOW, unasked) */
#ifndef MT_USER_SOURCES
static dp_ptrs_t dp_ptr_new ENG_POOL;                        /* the preset loading (the one the device is set to: read
                                                              * where judged, dp_cur_read, never copied: pool, #1578) */
static uint8_t dp_mem[256] ENG_POOL;                         /* a device's members (dp_tracks_of) */
#endif

/* the SONG section of the record ps_read read last: its entries (pattern | shift << 8 | stored id << 16), how many into
 * *n, the song (0-based) into *s; 0 none or malformed */
static const int32_t *dp_song_sec(uint32_t *n, uint32_t *s)
{
    uint32_t w;
    const int32_t *x = ps_section(PS_SEC_SONG, &w);
    if (!x || !w)
        return 0;
    *n = ((uint32_t)x[0] >> 8) & 0xFFu;
    *s = (uint32_t)x[0] & 0xFFu;
    return *s < ENG_SONGS && *n <= ENG_SONG_LEN && *n + 1u == w ? x + 1 : 0;
}
/* the pointers of the record ps_read read last */
static void dp_ptrs_read(dp_ptrs_t *o)
{
    const int32_t *s;
    uint32_t w, k, n, si;
    o->pat_id = o->song_n = 0;
    o->has_song = o->song_index = 0;
    if ((s = ps_section(PS_SEC_PATTERN, &w)) != 0 && w >= 1u)
        o->pat_id = (uint16_t)s[0];
    if ((s = dp_song_sec(&n, &si)) != 0) {
        o->has_song = 1;
        o->song_index = (uint8_t)si;
        o->song_n = (uint16_t)n;
        for (k = 0; k < n; k++)
            o->song[k] = (uint32_t)s[k];
    }
}
/* the user preset device d is set to now read (ps_read: its sections then by ps_section, dp_song_sec); 0 none */
static int dp_cur_read(uint32_t d)
{
    char nm[PS_NAME + 1u];
    uint32_t st, n;
    int slot;
    if (!pg_pname[d][0])
        return 0;
    slot = ps_find(pg_pstructure[d] ? pg_pstructure[d] : pg_dev[d].structure, pg_pname[d]);
    return slot >= 0 && !ps_read((uint32_t)slot, &st, nm, &n);
}
/* device d's driving tracks into mods and its members into dp_mem (*nm of them): how many tracks */
static uint32_t dp_tracks_of(uint32_t d, uint8_t *mods, uint32_t *nm)
{
    uint32_t nt = dp_pattern_tracks(d, mods), k;
    *nm = pg_dev[d].nmem;                               /* (a uint8_t: dp_mem's 256 always hold them) */
    for (k = 0; k < *nm; k++)
        dp_mem[k] = pg_mem(d, k) < ENG_NMOD8_MAX ? (uint8_t)pg_mem(d, k) : 255u;
    return nt;
}
/* pattern p of the tracks mods[0 .. nt) holds nothing: no notes, no locks */
static int dp_pattern_bare(const uint8_t *mods, uint32_t nt, uint32_t p)
{
    const uint32_t *w;
    uint32_t t;
    for (t = 0; t < nt; t++)
        if (((!p || eng_pattern_has(mods[t], p)) && eng_pattern_notes(mods[t], p, &w) > 0) || eng_locks_list(mods[t], p, 0, 0) > 0)
            return 0;
    return 1;
}
/* pattern p of device d's driving tracks (dp_tracks_of's) is stored entry id's payload (its length and hash, as the store
 * keeps them; an entry stored before 1.43 as that firmware wrote it, #1892) */
static int dp_pattern_is(uint32_t d, const uint8_t *mods, uint32_t nt, uint32_t nm, uint32_t p, uint32_t id)
{
    uint32_t len, h, now, old;
    if (!id || pl_entry_stat(id, &len, &h))
        return 0;
    for (old = 0; old < 2u; old++)
        if (pl_preset_payload(p, mods, nt, pg_dev[d].structure, dp_mem, nm, old, 0, 0, &now) == len && now == h)
            return 1;
    return 0;
}
/* device d's selected pattern (of the tracks that drive it) as a hash, with its number: 0 none or empty */
static uint32_t dp_pattern_hash(uint32_t d)
{
    uint8_t mods[ENG_MAX_TRACKS];
    uint32_t nm, nt, h = 0;
    int p = eng_pattern();
    if (p >= 0 && d < pg_ndev && (nt = dp_tracks_of(d, mods, &nm)) != 0u && !dp_pattern_bare(mods, nt, (uint32_t)p))
        (void)pl_preset_payload((uint32_t)p, mods, nt, pg_dev[d].structure, dp_mem, nm, 0, 0, 0, &h);
    return h ? h + (uint32_t)p : 0;
}

/* pattern p of device d's driving tracks is as the last preset put it there (Q11c: D-882's rule, D-1677): it holds
 * nothing, or what the preset the device is set to now points at for it (its PATTERN entry, or its song's entry for p),
 * or its structure's factory pattern untouched. 0 with no driving track */
static int dp_pattern_unedited(uint32_t d, uint32_t p)
{
    uint8_t mods[ENG_MAX_TRACKS];
    uint32_t nm, nt, k, w, n, s;
    const int32_t *x;
    fc_pattern_t f;
    if (d >= pg_ndev || p >= ENG_PATTERNS || !(nt = dp_tracks_of(d, mods, &nm)))
        return 0;
    if (dp_pattern_bare(mods, nt, p))
        return 1;
    if (dp_cur_read(d)) {
        if ((x = ps_section(PS_SEC_PATTERN, &w)) != 0 && w >= 1u && dp_pattern_is(d, mods, nt, nm, p, (uint16_t)x[0]))
            return 1;
        if ((x = dp_song_sec(&n, &s)) != 0)
            for (k = 0; k < n; k++)
                if (((uint32_t)x[k] & 0xFFu) == p && dp_pattern_is(d, mods, nt, nm, p, (uint32_t)x[k] >> 16))
                    return 1;
    }
    return nt == 1u && !preset_pattern_identity(m1_pattern_origin(mods[0], p), &f) && f.structure == pg_dev[d].structure
        && preset_pattern_untouched(mods[0], p, &f);
}

/* pattern p of device d's driving tracks as a preset's pattern entry (the payload SAVE stores, pt_put, before the record
 * that points at it) into out (cap bytes): its length; 0 when it holds nothing, the device has no driving track, or it
 * passes cap */
static uint32_t dp_pattern_payload(uint32_t d, uint32_t p, uint8_t *out, uint32_t cap)
{
    uint8_t mods[ENG_MAX_TRACKS];
    uint32_t nm, nt, n, h;
    if (d >= pg_ndev || p >= ENG_PATTERNS || !(nt = dp_tracks_of(d, mods, &nm)) || dp_pattern_bare(mods, nt, p))
        return 0;
    n = pl_preset_payload(p, mods, nt, pg_dev[d].structure, dp_mem, nm, 0, out, cap, &h);
    return n <= cap ? n : 0u;
}

/* song s is empty, or holds the song of the preset device d is set to now (its patterns and shifts) */
static int dp_song_unedited(uint32_t d, uint32_t s)
{
    int n = eng_song_len(s);
    uint32_t k, cn, cs;
    const int32_t *c;
    if (n <= 0)
        return 1;
    if (!dp_cur_read(d) || !(c = dp_song_sec(&cn, &cs)) || cs != s || cn != (uint32_t)n)
        return 0;
    for (k = 0; k < (uint32_t)n; k++)
        if (((uint32_t)eng_song_get(s, k) & 0xFFFFu) != ((uint32_t)c[k] & 0xFFFFu))
            return 0;
    return 1;
}

static const char *const SEQ_PL_LOADED[] = { "PATCH FULL", MSG_NOT_LOADED, "", "LOCKS LEFT OUT: OTHER LAYOUT" };   /* pl_load_entry / pl_preset_load + 2 */
/* device d takes n's pattern and song (the pointers of the preset it loads), judged against the preset it is set to now:
 * its PATTERN entry into the selected pattern of its driving tracks, its song's patterns into theirs, each only where
 * that pattern is unedited (dp_pattern_unedited); its song only where that song is empty or the current preset's. The
 * selected pattern and the song playing stay (Q11a). A pointer kept back for an edit: the bar says so */
static void dp_ptrs_apply(uint32_t d, const dp_ptrs_t *n)
{
    uint8_t mods[ENG_MAX_TRACKS];
    uint32_t nm, nt, k, p, id, kept = 0, song_ok = 0, s = n->song_index;
    uint64_t done = 0;
    int sel = eng_pattern(), err = 0;
    if ((!n->pat_id && !n->has_song) || !dp_tracks_of(d, mods, &nm))
        return;
    if (n->has_song)
        song_ok = dp_song_unedited(d, s);
    for (k = 0; k <= n->song_n; k++) {                  /* PATTERN first: its entry wins over a song's for the same pattern */
        p = k ? n->song[k - 1u] & 0xFFu : (uint32_t)sel;
        id = k ? n->song[k - 1u] >> 16 : n->pat_id;
        if (!id || p >= ENG_PATTERNS || (done >> p & 1u))
            continue;
        done |= (uint64_t)1u << p;
        if (dp_pattern_unedited(d, p) && (nt = dp_tracks_of(d, mods, &nm)) != 0u) {
            int rc = pl_preset_load(p, id, mods, nt, pg_dev[d].structure, dp_mem, nm);
            if (rc && !err)
                err = rc;
        } else
            kept++;
    }
    if (song_ok) {
        while (eng_song_len(s) > 0)
            (void)eng_song_delete(s, (uint32_t)eng_song_len(s) - 1u);
        for (k = 0; k < n->song_n; k++)
            (void)eng_song_put(s, k, n->song[k] & 0xFFu, (int32_t)(int8_t)(n->song[k] >> 8));
        m1_patch_patterns();
        m1_edited = 1;
        m1_song_now(s);
    } else if (n->has_song)
        kept++;
    pages_ensure();                                     /* (notes precede page metadata: every row pointer can move) */
    dp_kept = err || kept;
    if (dp_kept)
        ui_msg(err ? SEQ_PL_LOADED[err + 2] : MSG_PATTERN_KEPT, 1500);
}

/* the pointers of the user preset device d is set to now into its patterns and song, by the same rule (a factory slot
 * just loaded: a user preset that takes a factory one's place brings its saved patterns back, Q13) */
static void dp_pointers_apply(uint32_t d)
{
    if (d >= pg_ndev || !dp_cur_read(d))
        return;
    dp_ptrs_read(&dp_ptr_new);
    dp_ptrs_apply(d, &dp_ptr_new);
}

static int dp_mark_param(uint32_t *written, uint32_t m, uint32_t p)
{
    if (!row_ok(m, p) || (p & POLY_ROW) || p >= 32u) return 0;
    if (!eng_tempo_row(m, p) && !DEF_FIXED((uint32_t)eng_type(m), p)) written[m] |= 1u << p;
    return 1;
}

/* device d's rows (and the further parameters each also sets) into written: 0 when one cannot take a value */
static int dp_room_rows(uint32_t *written, uint32_t d)
{
    uint32_t i, j, m, par;
    for (i = 0; i < pg_dev[d].nrows; i++) {
        const uint8_t *x;
        m = pg_dev[d].rows[2u * i]; par = pg_dev[d].rows[2u * i + 1u];
        if (m == 0xFFu || (par & POLY_ROW)) continue;
        if (!dp_mark_param(written, m, par)) return 0;
        if (eng_tempo_row(m, par) || DEF_FIXED((uint32_t)eng_type(m), par)) continue;
        x = dev_row_more(d, m, par);
        for (j = 0; x && j < x[0]; j++)
            if (!dp_mark_param(written, x[1u + 2u * j], x[2u + 2u * j])) return 0;
    }
    return 1;
}

/* Exact native growth before any recall mutation: missing A parameters, sparse B preservation,
 * factory pattern growth, and the remembered name. No patch-size copy or speculative engine load. */
static __attribute__((noinline)) int dp_room(uint32_t d, const char *name, int factory)   /* (not inlined: #1452) */
{
    uint32_t written[ENG_MAX_MODULES] = {0}, len, total, at, i, j, kind, c, t, m, par, old_name = 0, first, cnt;
    const uint8_t *bin = pages_src(&len);
    if (!bin || len < 8u || len > pages_capacity() || bin[1] < ENG_COUNTED || !dp_room_rows(written, d)) return 0;
    total = len;
    if (dp_drawer(d, &first, &cnt)) {
        for (i = first; i < first + cnt; i++)
            if (!dp_room_rows(written, pages_dev_of(eng_fx_device(i)))) return 0;   /* (dp_validate: each a device) */
    } else {
        uint32_t mask = dp_fx_mask(d);
        for (kind = 0; kind < 4u; kind++) if (mask & (1u << kind)) {
            uint32_t stage = dp_fx_stage(kind);
            for (c = 0; c < DP_FX_N[kind]; c++)
                for (t = 0; t < eng_fx_targets(stage, 0); t++)
                    if (!dp_fx_binding(stage, c, t, &m, &par) || !dp_mark_param(written, m, par)) return 0;
        }
    }
    at = eng_records_at(bin, len);
    for (m = 0; m < eng_nmod(bin); m++) {
        if (!eng_rec_ok(bin, len, at)) return 0;
        if (written[m]) {
            uint32_t held = eng_rec_npar(bin, at), want = held, bm;
            int bad;
            for (j = 0; j < 32u; j++) if ((written[m] >> j & 1u) && want <= j) want = j + 1u;
            bm = eng_b_at(bin, len, m, &bad);
            if (bad) return 0;
            if (!eng_packed(bin))
                total += 4u * (want - held);
            else {                                       /* (each value at its longest, #1450) */
                total += (want + 3u) / 4u - (held + 3u) / 4u;
                for (j = 0; j < want; j++)
                    if (written[m] >> j & 1u) {
                        uint32_t had = j < held ? eng_val_at(bin, len, at, j + 1u) - eng_val_at(bin, len, at, j) : 0u;
                        uint32_t top = eng_val_room(&DEFS[bin[at] & 0x7Fu], j);
                        total += top > had ? top - had : 0u;
                    }
            }
            if (bm) {
                total += (want + 7u) / 8u - (held + 7u) / 8u;
                for (j = 0; j < want; j++)
                    if ((written[m] >> j & 1u) && (j >= held || !(bin[bm + (j >> 3)] >> (j & 7u) & 1u))) total += 4u;
            }
        }
        at += eng_rec_size(bin, at);
    }
    if (!(bin[6] & 32u) || !(bin[7] & ENG_FLAG_EXTRAS) || !(at = eng_section_at(bin, len, ENG_SEC_EXTRAS))) return 0;
    j = bin[at++];
    for (i = 0; i < j; i++) {
        uint32_t n = bin[at + 5u];
        if (i == pg_dev[d].bin) { old_name = n; break; }
        at += 6u + n;
        at += 1u + 2u * bin[at];
        at += eng_members_size(bin, at);
    }
    if (i == j) return 0;
    i = str_len(name);
    if (i > old_name) total += i - old_name;
    if (factory) {
        int mod, pattern;
        uint32_t before;
        fc_pattern_t after;
        if (dp_pattern_for(d, name, &mod, &pattern, &before, &after))
            total = total - 4u * before + 4u * after.n; /* pattern writes precede parameter growth */
    }
    return total <= pages_capacity();
}

/* PARAM_NOW for a row a preset load set (the editor follows), but none while a palette scene loads (#1481, dp_quiet:
 * the editor loads the scene itself on PALETTE_NOW, so the bar line never waits on a full USB queue) */
static uint8_t dp_quiet;
static void dp_now(uint32_t mod, uint32_t par, int32_t v)
{
    if (!dp_quiet)
        m1_param_now(mod, par, v);
}
/* a poly row a preset sets: poly_row_set. A palette scene (dp_quiet, #1816) loads no patch, so it keeps the voices and the
 * unison, which only a load sets (D-1800); it sets the others in its engine pass, the group's bytes with them */
static int dp_poly_set(uint32_t mod, uint32_t field, int32_t v)
{
    if (dp_quiet && (field == ENG_POLY_PARTS || field == ENG_POLY_UNISON || dp_ph == DP_PH_BIN))
        return 0;
    if (ctl_modern && (field == ENG_POLY_PARTS || field == ENG_POLY_UNISON) && v == poly_value(mod, field))
        return 0;                               /* a preset with the same voices needs no engine reload */
    return poly_row_set(mod, field, v);
}

/* Counted records and sparse morph-B values can grow on an edit; refresh page pointers only
 * when the binary moved, before reading another canonical row or its additional bindings. */
static int dp_param_set(uint32_t mod, uint32_t par, int32_t value)
{
    uint32_t before, after;
    if (dp_dry_take(mod, par, value))
        return 0;
    if (dp_ph != DP_PH_BIN)
        eng_preset_param(mod, par, value);             /* (a preset load's: its glide or dip, #1545) */
    if (dp_ph == DP_PH_ENG)
        return 0;
    (void)pages_src(&before);
    m1_patch_param(mod, par, value);
    dp_now(mod, par, value);
    (void)pages_src(&after);
    if (before != after) pages_ensure();
    return before != after;
}

static void dp_more_set(uint32_t d, uint32_t mod, uint32_t par, int32_t value)
{
    uint32_t i;
    const uint8_t *x = dev_row_more(d, mod, par);
    for (i = 0; x && i < x[0]; i++) {
        uint32_t m = x[1u + 2u * i], p = x[2u + 2u * i];
        if (!row_ok(m, p) || (p & POLY_ROW) || (dp_tone && eng_type(m) == T_STEPS)) continue;
        if (dp_param_set(m, p, row_clip(&DEFS[eng_type(m)], p, value)))
            x = dev_row_more(d, mod, par);             /* a grown record moved the row extras too */
    }
}

static int dp_fits(uint32_t d, int n, int scoped);

/* Voices and unison can reload the patch with shorter lines. Check the preset against those
 * lines before any other writes or editor notifications. dp_take copied the record, so borrow
 * its buffer for the undo log (module, field, old value: three bytes per changed row). */
static int dp_prepare_poly(uint32_t d, int n, int scoped)
{
    uint8_t *undo = (uint8_t *)ps_vbuf, edited = m1_edited;
    uint32_t dev = d, at = 0, first = 0, cnt = 0, i;
    ps_rv = 0;
    if (scoped)
        dp_drawer(d, &first, &cnt);
    for (;;) {
        for (i = 0; i < pg_dev[dev].nrows && at < (uint32_t)n; i++, at++) {
            uint32_t m = pg_dev[dev].rows[2u * i], p = pg_dev[dev].rows[2u * i + 1u], f = p & 0x7Fu;
            int32_t v, old;
            if (!(p & POLY_ROW) || !row_ok(m, p) || pg_voices_kept(p)) continue;
            v = clampi((pr_at[at] + 32768) >> 16, 0, dev_poly_top(dev, m, p));
            old = poly_value(m, f);
            if (v == old) continue;
            if (dp_poly_set(m, f, v))
                goto reject;
            *undo++ = (uint8_t)m;
            *undo++ = (uint8_t)f;
            *undo++ = (uint8_t)old;
        }
        if (!cnt) break;
        dev = pages_dev_of(eng_fx_device(first++));
        cnt--;
        at++;                                           /* effect on/off */
    }
    if (dp_fits(d, n, scoped))
        return 1;
reject:
    while (undo != (uint8_t *)ps_vbuf) {
        undo -= 3;
        (void)dp_poly_set(undo[0], undo[1], undo[2]);
    }
    m1_edited = edited;
    return 0;
}

/* effect e of the walker's patch on or off as a preset says (FXD1, FXP1: the targets' bypass, never the processing tail;
 * PARAM_NOW 0xFF is Q16 bypass, the editor applies it to the target's effect; helpers keep their own state). An effect
 * of no runtime targets (format 66's fallback past 8) switches by its members' bypass, which the FM-1 cannot tell from
 * its helpers: it keeps its state, and its preset value is not compared (dp_same). 0: the running effect stays off, its
 * memory given back when the patch loaded (eng_line_parked); the binary and the editor stay with it */
static int ds_fx_switch(dp_at_t *s, uint32_t e, int on)
{
    const uint8_t *targets;
    uint32_t t, count = ds_fx_targets(s, e, &targets);
    if (dp_dry)
        return 1;
    for (t = 0; !s->pb && on && t < count; t++)
        if (eng_line_parked(targets[t])) {
            ui_msg(MSG_FX_MEMORY, 1500);
            return 0;
        }
    if (!s->pb && count && dp_ph != DP_PH_BIN)
        eng_fx_set(e, on);
    for (t = 0; t < count && dp_ph != DP_PH_ENG; t++) {
        if (s->pb) {
            pb_bypass(s, targets[t], !on);
            continue;
        }
        m1_patch_bypass(targets[t], !on);
        dp_now(targets[t], 0xFFu, on ? 0 : 65536);
    }
    return 1;
}

/* SEL on an effect's device page (D-947): effect e on or off as the editor's on/off button does it (the targets through
 * eng_fx_set: a Delay or Reverb rings out, D-1100; the running binary's bypass bits, so SAVE keeps it; the editor told,
 * PARAM_NOW 0xFF), the bar saying DRIVE ON / DRIVE OFF (the name as the page's header has it). A canvas effect of one
 * module (FX_SEL_MODULE | m) switches by that module's bypass, as its card's ⏻ does. An effect of no runtime targets
 * switches by its members' bypass, which the FM-1 cannot tell from its helpers (ds_fx_switch), nor those of a canvas
 * device of several effect modules (FX_SEL_TOGGLE, fx_sel_effect): a Toggle on it switches it, SEL says so */
static __attribute__((noinline)) void fx_sel_switch(uint32_t e)   /* (not inlined: its dp_at_t off panel_edges' frame, #1452) */
{
    dp_at_t s;
    char m[32];
    uint32_t mod = e & 0xFFu;
    int on = e & FX_SEL_MODULE ? eng_bypass(mod) : !eng_fx_on(e);
    if (!fx_switchable(e)) {
        ui_msg(MSG_FX_TOGGLE_ONLY, 1200);
        return;
    }
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (on) {
        uint8_t one = (uint8_t)mod;
        const uint8_t *targets = &one;
        unsigned n = e & FX_SEL_MODULE ? 1u : eng_fx_targets(e, &targets);
        if (n && eng_line_parked(targets[0]) && eng_type(targets[0]) == T_DELAY) {
            line_apply(targets, n, 0, 1);
            return;
        }
    }
#endif
    if (e & FX_SEL_MODULE) {
        if (!eng_set_bypass(mod, !on)) {
            ui_msg(MSG_FX_MEMORY, 1500);
            return;
        }
        m1_patch_bypass(mod, !on);
        m1_param_now(mod, 0xFFu, on ? 0 : 65536);
    } else if (!ds_fx_switch(dp_eng(&s, pg_cur_dev), e, on))
        return;
    if (ctl_modern)                                     /* (MODERN: the page's header, OFF dim, D-1976) */
        return;
    caps(m, pg_dev[pg_cur_dev].name, pg_dev[pg_cur_dev].nlen, 16);
    append(m, on ? MSG_ON : MSG_OFF);
    ui_msg(m, 1200);
}

/* an FXP1 preset's rack (its values after the device's rows at pr_at, ds_check passed) into the patch s */
static void ds_fx_apply(dp_at_t *s)
{
    uint32_t mask = ds_fx_mask(s), kind, c, t, m = 0, p = 0, at = ds_nrows(s);
    uint8_t on[4] = {0};
    for (kind = 0; kind < 4u; kind++) if (mask & (1u << kind)) {
        uint32_t stage = ds_fx_stage(s, kind);
        on[kind] = pr_at[at++] != 0;
        for (c = 0; c < DP_FX_N[kind]; c++, at++)
            for (t = 0; t < ds_fx_targets(s, stage, 0); t++) {
                (void)ds_fx_binding(s, stage, c, t, &m, &p); /* fully checked before any writes */
                if (s->pb)
                    pb_param(s, m, p, pr_at[at]);
                else
                    (void)dp_param_set(m, p, pr_at[at]);
            }
    }
    for (kind = 0; kind < 4u; kind++) if (mask & (1u << kind))
        ds_fx_switch(s, ds_fx_stage(s, kind), on[kind]);
}

/* the walker's device's rows take the values at pr_at[at ..] (n of them, ds_check passed), scoped: 1 an FX-scoped preset,
 * -1 a prepared legacy preset, 0 drw_partial sets poly here. The device's rows in order (a poly row at its whole number, within its
 * row's top), the further parameters a row also sets. The running patch: the engine, m1_cur and the editor, as K1..K4
 * would; -1 a poly row refused (no room). pb: its bytes alone; a value that would not fit is left out */
static int ds_walk(dp_at_t *s, uint32_t at, uint32_t n, int scoped)
{
    uint32_t i, mod, par;
    for (i = 0; i < n && i < ds_nrows(s); i++) {
        int32_t v = pr_at[at + i];
        int t;
        ds_row(s, i, &mod, &par);
        if (mod == 0xFFu)
            continue;
        if (par & POLY_ROW) {
            if (dp_dry || !ds_row_ok(s, mod, par) || (s->pb ? voices_kept(s->pb, ds_at(s, s->extras), par) : pg_voices_kept(par)))
                continue;
            v = clampi((v + 32768) >> 16, 0, ds_poly_top(s, mod, par));   /* (a VOICES row's top: a preset of more
                                                     * voices plays the most the row offers) */
            if (s->pb) {
                (void)poly_bytes_set(s->pb, *s->len, s->grp[mod], par & 0x7Fu, v);
                continue;
            }
            if (!scoped && dp_poly_set(mod, par & 0x7Fu, v))
                return -1;
            dp_now(mod, par, v << 16);
            continue;
        }
        t = ds_type(s, mod);
        if (dp_tone && t == T_STEPS)
            continue;
        if (t < 0 || par >= DEFS[t].npar || ds_tempo_row(s, mod, par) || DEF_FIXED((uint32_t)t, par))   /* (a preset
                                                     * leaves the global tempo, D-907, and a row set when the patch loads) */
            continue;
        if (s->pb) {
            pb_param(s, mod, par, v);
            pb_more(s, mod, par, v);
        } else if (scoped > 0) {
            (void)dp_param_set(mod, par, v);
            dp_more_set(s->d, mod, par, v);
        } else {
            if (dp_dry_take(mod, par, v))
                ;
            else if (dp_ph != DP_PH_BIN)
                eng_preset_param(mod, par, v);         /* (its glide or dip: dp_load, #1545) */
            if (!dp_dry && dp_ph != DP_PH_ENG) {
                m1_patch_param(mod, par, v);
                dp_now(mod, par, v);
            }
            more_set(dev_row_more(s->d, mod, par), v); /* legacy row propagation */
        }
    }
    return 0;
}

/* the row walker: the entry's values at pr_at (n of them, ds_check passed) into the patch s, scoped: an FX-scoped preset.
 * The device's rows, then an FXD1 preset's effects in chain order (each one's rows, then its on/off), or an FXP1 preset's
 * rack. The walker ends on the device it began on */
static int dp_rows(dp_at_t *s, int n, int scoped)
{
    uint32_t own = ds_bin(s), first, cnt, e, at = ds_nrows(s);
    if (ds_walk(s, 0, (uint32_t)n, scoped ? 1 : -1))
        return -1;
    if (!scoped)
        return 0;
    if (!ds_drawer(s, own, &first, &cnt)) {
        ds_fx_apply(s);
        return 0;
    }
    for (e = first; e < first + cnt; e++) {
        int on = pr_at[at] != 0;
        (void)ds_point(s, ds_fx_device(s, e));          /* (ds_check: every effect is a device) */
        (void)ds_walk(s, at + 1u, ds_nrows(s), 1);
        at += 1u + ds_nrows(s);
        ds_fx_switch(s, e, on);
    }
    (void)ds_point(s, own);
    return 0;
}

/* the checked preset at pr_at (n values) fits every Delay of the running patch whose line was made shorter, all its values
 * together (a time and ping-pong): 0 and why in the bar. Before anything of it is written */
static __attribute__((noinline)) int dp_fits(uint32_t d, int n, int scoped)
{
    int32_t par[DELAY_P_HEADS + 1u];
    dp_at_t s;
    uint32_t m, j;
    int ok = 1;
    int room = (int)eng_line_free();
    for (m = 0; ok && m < (uint32_t)eng_nmodules(); m++) {
        int stereo = eng_type(m) == T_STUTIL && !eng_line_parked(m);
        if (!stereo && !dly_limit(m))
            continue;
        for (j = 0; j <= DELAY_P_HEADS; j++)
            par[j] = eng_get_param(m, j);
        dp_dry = par;
        dp_dry_m = (uint16_t)m;
        (void)dp_rows(dp_eng(&s, d), n, scoped);
        dp_dry = 0;
        if (stereo)
            room -= stu_delta(m, par);
        else
            ok = eng_delay_fits(m, par);
    }
    if (room < 0) {
        ui_msg(MSG_FX_MEMORY, 1500);
        return 0;
    }
    if (!ok)
        delay_cut_msg();
    return ok;
}

/* a v2 drawer preset's DRAWER effects st (n) with each Drive and Overdrive of form from[] made form to[] (drawer_older.h's
 * DO_DC_WAS / DO_DC_NOW): how many. Before a rebuild (drawer.c drw_preset) a 1.33 one becomes today's, so the rebuilt
 * drawer holds today's effect and ds_check then takes the record as that drawer's 1.33 form, its rows mapped and the dc
 * row off (D-1684: translated first, then rebuilt); back again for a drawer that could not be rebuilt (drw_partial) */
static uint32_t dp_dc_swap(uint32_t *st, uint32_t n, const uint32_t *from, const uint32_t *to)
{
    uint32_t i, k, c = 0;
    for (i = 0; i < n; i++)
        for (k = 0; k < DO_DC_N; k++)
            if (st[i] == from[k]) {
                st[i] = to[k];
                c++;
                break;
            }
    return c;
}
#include "drawer.c"                                     /* the FX drawer rebuild (Q1, #1544) and the effect definitions (Q17, #1546) */
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
#include "mt_drawer.h"
#endif

/* load list entry k of device d: its rows take the values (the running binary and the editor too); an entry of fewer
 * values than the device has rows (a Cassia 1 preset stored before 1.8.2 kept 88 of its 118, #485, D-858) sets the rows it
 * has, in order, and the rest keep their values (dp_short says so). The engine hides the seam (#1545, Q7: eng_preset_*):
 * the continuous rows glide there, a stepped one switches under a dip of the device's sound before its FX drawer (in
 * main.c's bank_buf: m1_glide_area; while that holds a palette switch, the rows take their values at once). A v2 drawer
 * preset whose drawer is not the device's rebuilds the drawer instead (drawer.c drw_preset: the palette's fades, no glide).
 * dp_load_e takes the list entry itself (pr_list's form) and how: DP_SCENE a palette scene's load (#1481: no pattern or
 * song of the preset, no drawer rebuild: such a preset does not load). dp_take reads entry e and checks it for device d
 * (its name into nm, 17 bytes): how many values load, -1 none, DP_REBUILD the drawer rebuilds instead (*raw values) */
#define DP_SCENE 1u
#define DP_TONE 2u                                      /* keep all music, allow a different FX drawer */
#if defined(MT_CONTROLS) && !defined(UI_PREVIEW_LIB)
static void drw_unwait(void);
#endif
#define DP_REBUILD (-2)
static __attribute__((noinline)) int dp_take(uint32_t d, uint32_t e, uint32_t how, char *nm, int *raw)   /* (its checks
                                                         * off the frames of drw_preset's callers: pal_scene_resolve) */
{
    uint32_t w, old[2];
    int n;
    if ((n = dp_entry((uint16_t)e, nm)) < 0)
        return -1;
#ifdef MT_USER_SOURCES
    if ((e & PR_BUNDLE) == PR_BUNDLE &&
        (mt_library_slot(d) != (int)(e & 63u) || pr_key != pg_dev[d].structure
         || (pr_structure == pr_key && (unsigned)n != pg_dev[d].nrows))) return -1;
#endif
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (how == DP_TONE && !(e & PR_USER) && pr_key != pg_dev[d].structure && pr_key != dp_structure(d)) {
        n = mt_project(d, n, drw_st);
        if (n < 0) return -1;
        if (pr_structure != dp_structure(d)) {
            *raw = n;
            return DP_REBUILD;
        }
    }
#endif
    if ((e & PR_USER) && !how)
        dp_ptrs_read(&dp_ptr_new);                       /* (its pattern and song pointers, before anything reads again) */
    if ((e & PR_USER) && ps_section(PS_SEC_DRAWER, &w) && pr_structure != dp_structure(d)) {
        dp_older(d, old);                               /* (an older form of the device's drawer loads as today's, D-1684:
                                                         * ds_check translates it, no rebuild; any other drawer rebuilds) */
        if (pr_structure != old[0] && pr_structure != old[1]) {
            *raw = n;
            return DP_REBUILD;
        }
    }
    if ((n = dp_validate(d, n)) <= 0)
        return -1;
    return pr_structure != pg_dev[d].structure && !dp_room(d, nm, how != DP_TONE && !(e & PR_USER)) ? -1 : n;
}
static int dp_load_e(uint32_t d, uint32_t e, uint32_t how)
{
    char nm[17];
    int n, rc, raw = 0;
    uint32_t scoped, key, i;
    dp_at_t s;
    dp_kept = 0;
    if ((n = dp_take(d, e, how, nm, &raw)) == DP_REBUILD) {
        if (how == DP_SCENE)
            return -1;
#ifdef MT_EDITOR_ONLY
        if (how == DP_TONE) {                   /* the tab can report row edits but not a new graph */
            ui_msg("CHANGE FX IN EDITOR", 1500);
            return -1;
        }
#endif
        dp_short = 0;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        if (!(e & PR_USER)) return mt_load_rack(d, nm, raw);
#endif
        return drw_preset(d, nm, raw);
    }
    if (n <= 0)
        return -1;
    key = pr_key;
    scoped = pr_structure != pg_dev[d].structure;
    if (!dp_prepare_poly(d, n, (int)scoped)) return -1;
#if defined(MT_CONTROLS) && !defined(UI_PREVIEW_LIB)
    if (how == DP_TONE)
        drw_unwait();                                   /* a later in-place tone supersedes a rebuild waiting on the bar */
#endif
    if (!how && !(e & PR_USER)) {                       /* (a scene keeps the pattern playing, D-1800) */
        dp_pattern(d, nm);
        pages_ensure(); /* Notes precede page metadata; growth or shrink can move every row pointer. */
    } else if (!how) {
        dp_ptrs_apply(d, &dp_ptr_new);                   /* (judged against the preset the device is set to: still the old,
                                                          * Q11c / Q11d; its own pages_ensure) */
        dp_clear_origin(d);
    }
    dp_short = (uint32_t)n < pg_dev[d].nrows;
    eng_preset_begin(m1_glide_area());
    for (i = 0; i < pg_dev[d].nmem; i++)
        eng_preset_member(pg_mem(d, i));
    rc = dp_rows(dp_eng(&s, d), n, (int)scoped);
    eng_preset_end();
    if (rc)
        return -1;
    dp_name_set(d, nm);
    pg_pstructure[d] = key;
    return 0;
}
static int dp_load(uint32_t d, uint32_t k)
{
    return d >= pg_ndev || k >= dp_list(d) ? -1 : dp_load_e(d, pr_list[k], 0);
}

/* PRESET_LOAD (proto.c, feature bit 48, D-1698): the editor's Live pick of the stored preset (key, name) for device dev (its
 * index in the binary's device list), loaded as a PRESET turn to it loads it (dp_load: a v2 drawer preset whose drawer is
 * not the device's rebuilds the drawer, the palette's fades; drw_commit tells the editor, DRAWER_NOW). S_OK the rebuild
 * waits for its switch (drw_key: the one drw_preset made), S_MISSING the device's list has no such entry, S_LOAD it
 * loaded without a rebuild (refused: the bar says why) or not at all */
static uint32_t m1_preset_load(uint32_t dev, uint32_t key, const char *name)
{
    uint32_t d, n, k;
    int slot = ps_find(key, name);
    pages_ensure();
    d = pages_dev_of(dev);
    n = dp_list(d);
    for (k = 0; k < n && (slot < 0 || pr_list[k] != (PR_USER | (uint32_t)slot)); k++)
        ;
    if (k == n)
        return S_MISSING;
    drw_key = 0;
    return dp_load(d, k) || drw_key != key ? S_LOAD : S_OK;
}

/* the palette (#1196, palette.c): the running patch's devices that carry a preset name (pages_ensure first; the namespace
 * of a name read from the binary resolved, dp_remember_names) into out (cap bytes): u8 ndev (0..PAL_DEVS), then per device
 * u8 dev (its index in the device lists, pg_dev[d].bin), u32 LE structure, u32 LE pstructure (the preset's namespace,
 * pg_pstructure; 0 unknown), u8 nl (1..16) and the name. A device of no structure or no name is left out, so are those past
 * PAL_DEVS and one that would not fit. The bytes written (1 at least; 0 when cap is 0) */
static __attribute__((unused)) uint32_t pal_capture(uint8_t *out, uint32_t cap)
{
    uint32_t d, k, nl, w = 1, n = 0;
    if (!cap)
        return 0;
    dp_remember_names();
    for (d = 0; d < pg_ndev && n < PAL_DEVS; d++) {
        if (!pg_dev[d].structure || !pg_pname[d][0])
            continue;
        nl = str_len(pg_pname[d]);
        if (w + 10u + nl > cap)
            break;
        out[w++] = pg_dev[d].bin;
        for (k = 0; k < 4u; k++)
            out[w++] = (uint8_t)(pg_dev[d].structure >> (8u * k));
        for (k = 0; k < 4u; k++)
            out[w++] = (uint8_t)(pg_pstructure[d] >> (8u * k));
        out[w++] = (uint8_t)nl;
        for (k = 0; k < nl; k++)
            out[w++] = (uint8_t)pg_pname[d][k];
        n++;
    }
    out[0] = (uint8_t)n;
    return w;
}

/* the user record `name` of a device of this structure, its rack namespace (scoped) and its drawer's older ones (old,
 * dp_older: 0 none), searched in that order: its slot, -1 none */
static int dp_user_find(uint32_t structure, uint32_t scoped, const uint32_t *old, const char *name)
{
    int slot = ps_find(structure, name);
    uint32_t k;
    if (slot < 0 && scoped != structure)
        slot = ps_find(scoped, name);
    for (k = 0; slot < 0 && k < 2u; k++)
        if (old[k])
            slot = ps_find(old[k], name);
    return slot;
}
/* the preset `name` of a device of this structure, rack namespace (scoped: its FX-scoped one, else its structure) and
 * older drawer namespaces (old), as dp_list finds it: the user store's under pstructure (0 unknown, or none of that name
 * there any more: dp_user_find); else the factory's (its rack's when the factory has some for it, else its
 * structure's); a user preset of a factory preset's name takes its place (D-1235). Its list entry (PR_USER | slot, or the
 * factory index), -1 none */
static int32_t dp_preset_of(uint32_t structure, uint32_t scoped, const uint32_t *old, uint32_t pstructure, const char *name)
{
    uint32_t factory = structure, k = 0;
    char fn[FC_PNAME + 1u];
    int f, slot;
    slot = pstructure ? ps_find(pstructure, name) : -1;
    if (slot < 0)                                       /* (none remembered, or no longer there: the device's own) */
        slot = dp_user_find(structure, scoped, old, name);
    if (slot >= 0)
        return (int32_t)(PR_USER | (uint32_t)slot);
    if (scoped != factory && fc_preset_find(scoped, 0) >= 0)
        factory = scoped;
    for (f = fc_preset_find(factory, 0); f >= 0 && k < FC_STRUCT_PRESETS; f = fc_preset_find(factory, (uint32_t)f + 1u), k++)
        if (fc_preset_name((uint32_t)f, fn) >= 0 && !ps_name_cmp(fn, name))
            return f;
    return -1;
}
/* the preset `name` of the patch s's device (dp_preset_of). Its values into pr_at as dp_entry gives them, its stored name
 * into nm (17 bytes): how many values, -1 none */
static int pb_preset(dp_at_t *s, uint32_t pstructure, const char *name, char *nm)
{
    uint32_t scoped = ds_scope(s), old[2];
    int32_t e;
    old[0] = ds_fxd_key(s, 1u);
    old[1] = ds_fxd_key(s, 2u);
    e = dp_preset_of(s->structure, scoped ? scoped : s->structure, old, pstructure, name);
    return e < 0 ? -1 : dp_entry((uint16_t)e, nm);
}

/* the palette (#1196, palette.c): an entry's device presets into the patch binary buf (*len bytes, room for cap) before it
 * loads, while the patch before it still plays. devs: the entry's ndev byte and its devices (pal_capture's layout), n bytes
 * from there. Each device whose preset name is not the one buf's own extras name (in any case, over the first 12
 * characters: the binary keeps 12) is found in buf (at index dev with that structure, else the first with it), its preset
 * found (pb_preset) and written in through the row walker (dp_rows: its rows, poly rows, the further parameters, an
 * FX-scoped preset's rack), then its name (12 characters). A device not found, a preset gone or one that does not fit the
 * device: left as buf has it; a value that would not fit in cap: left out. *len follows. buf's own bytes describe it
 * (pg_dev describes the running patch); nothing but buf changes (m1_cur, m1_edited, the engine, pg_dev, the editor), and
 * no buffer but dp_entry's (pr_vals, ps_vbuf). The devices written */
static __attribute__((unused, noinline)) uint32_t pal_presets_into(uint8_t *buf, uint32_t *len, uint32_t cap, const uint8_t *devs, uint32_t n)   /* (not inlined: its dp_at_t off pal_prepare's, #1745) */
{
    dp_at_t s;
    char want[PAL_PNAME + 1u], nm[17];
    uint32_t at = 1, k, j, nl, written = 0;
    int c;
    for (k = 0; n && k < devs[0] && at + 10u <= n; k++) {
        uint32_t dev = devs[at], structure = (uint32_t)rd32(devs + at + 1u), pstructure = (uint32_t)rd32(devs + at + 5u);
        nl = devs[at + 9u];
        if (!nl || nl > PAL_PNAME || at + 10u + nl > n)
            break;
        for (j = 0; j < nl; j++)
            want[j] = (char)devs[at + 10u + j];
        want[nl] = 0;
        at += 10u + nl;
        if (dp_pb_open(&s, buf, len, cap, dev, structure) || pb_named(&s, want) || (c = pb_preset(&s, pstructure, want, nm)) < 0
            || (c = ds_check(&s, c)) <= 0)
            continue;
        (void)dp_rows(&s, c, pr_structure != structure);
        pb_name(&s, nm);
        written++;
    }
    return written;
}

/* palette scenes (#1481, palette.c, D-1802): the running patch's device for an entry's device record (index bin with
 * that structure, else the first with it), pg_ndev none */
static uint32_t pal_dev_find(uint32_t bin, uint32_t structure)
{
    uint32_t d = pages_dev_of(bin);
    if (d < pg_ndev && pg_dev[d].structure == structure)
        return d;
    for (d = 0; d < pg_ndev && pg_dev[d].structure != structure; d++)
        ;
    return d;
}
/* a scene's device staged when it is asked for (#1816): the namespaces and stored name dp_take left, then its n values as
 * the load takes them (decoded, checked, translated); the bar line decodes nothing */
typedef struct { uint32_t key, structure; uint16_t n; char nm[17]; uint8_t pad; } pal_st_t;
/* a scene's device records (devs: n bytes, its first record to its marker) against the running patch: each device found
 * (pal_dev_find), its preset found as the palette finds one (dp_preset_of: the user store's under the record's namespace,
 * else the device's own, else the factory's) and checked as its load checks it (dp_take: the values, the FX drawer chain,
 * the binary's room; a drawer rebuild does not load in place). Each that passes into bin[] (its index in the binary's
 * device list) and ent[] (its list entry), PAL_DEVS each: how many; the others are left out. With an area (cap bytes,
 * 4-aligned: palette.c pal_stage_area) each one's pal_st_t goes there too, in order, while they fit: *staged says how
 * many did (the rest load as a PRESET turn loads them, pal_scene_load) */
static __attribute__((unused, noinline)) uint32_t pal_scene_resolve(const uint8_t *devs, uint32_t n, uint8_t *bin, uint16_t *ent,
                                                                    uint8_t *area, uint32_t cap, uint32_t *staged)
{
    char want[PAL_PNAME + 1u];
    uint32_t at = 0, j, nl, d, w = 0, structure, old[2], put = 0;
    int32_t e;
    int raw, c;
    pages_ensure();
    *staged = 0;
    for (; at + 10u <= n && w < PAL_DEVS; at += 10u + nl) {
        structure = (uint32_t)rd32(devs + at + 1u);
        nl = devs[at + 9u];
        if (!nl || nl > PAL_PNAME || at + 10u + nl > n)
            break;
        for (j = 0; j < nl; j++)
            want[j] = (char)devs[at + 10u + j];
        want[nl] = 0;
        if ((d = pal_dev_find(devs[at], structure)) >= pg_ndev)
            continue;
        dp_older(d, old);
        e = dp_preset_of(structure, dp_structure(d), old, (uint32_t)rd32(devs + at + 5u), want);
        if (e < 0 || (c = dp_take(d, (uint32_t)e, DP_SCENE, want, &raw)) <= 0)   /* (want: its stored name now) */
            continue;
        if (area && *staged == w && put + sizeof(pal_st_t) + 4u * (uint32_t)c <= cap) {
            pal_st_t *h = (pal_st_t *)(area + put);
            int32_t *v = (int32_t *)(h + 1);
            h->key = pr_key;
            h->structure = pr_structure;
            h->n = (uint16_t)c;
            for (j = 0; j < sizeof h->nm; j++)
                h->nm[j] = want[j];
            for (j = 0; j < (uint32_t)c; j++)
                v[j] = pr_at[j];
            put += sizeof(pal_st_t) + 4u * (uint32_t)c;
            ++*staged;
        }
        bin[w] = pg_dev[d].bin;
        ent[w++] = (uint16_t)e;
    }
    return w;
}
/* one pass (dp_ph) over a scene's staged devices (pal_scene_resolve's area, the first `staged`) whose bit is set in `mask`,
 * each as a PRESET turn loads it: the bits of those whose rows all took */
static uint32_t pal_scene_pass(const uint8_t *bin, const uint8_t *area, uint32_t staged, uint32_t mask)
{
    uint32_t k, d, i, at, ok = 0, scoped;
    const pal_st_t *h = 0;
    dp_at_t s;
    for (k = at = 0; k < staged; k++, at += sizeof(pal_st_t) + 4u * h->n) {
        h = (const pal_st_t *)(area + at);
        if (!(mask >> k & 1u))
            continue;
        if (dp_ph == DP_PH_BIN)
            pages_ensure();                             /* (a row of the device before may have grown the binary; the
                                                         * engine pass moves nothing in it: a poly row's bytes in place) */
        if ((d = pages_dev_of(bin[k])) >= pg_ndev)
            continue;
        pr_at = (const int32_t *)(h + 1);
        pr_structure = h->structure;
        scoped = pr_structure != pg_dev[d].structure;
        if (dp_ph == DP_PH_ENG) {
            if (!dp_prepare_poly(d, h->n, (int)scoped))
                continue;
            eng_preset_begin(m1_glide_area());
            for (i = 0; i < pg_dev[d].nmem; i++)
                eng_preset_member(pg_mem(d, i));
        }
        if (!dp_rows(dp_eng(&s, d), h->n, (int)scoped))
            ok |= 1u << k;
        if (dp_ph == DP_PH_ENG)
            eng_preset_end();
    }
    return ok;
}
/* the resolved scene into the running patch, each device as a PRESET turn loads it (the glide, its name, the patch
 * edited), without the preset's pattern, without PARAM_NOW (dp_quiet) and keeping its voices and unison (dp_poly_set:
 * only a load sets them, and a scene loads none). First the engine, all the staged devices at once (pal_scene_pass), then
 * each device not staged, whole (dp_load_e); heard() then (0 none): the scene sounds. Then the staged devices' running
 * binary, their names last. How many loaded */
static __attribute__((unused, noinline)) uint32_t pal_scene_load(const uint8_t *bin, const uint16_t *ent, uint32_t n,
                                                                 const uint8_t *area, uint32_t staged, void (*heard)(void))
{
    uint32_t k, d, at, w = 0, ok;
    const pal_st_t *h = 0;
    dp_quiet = 1;
    pages_ensure();
    dp_ph = DP_PH_ENG;
    ok = pal_scene_pass(bin, area, staged, ~0u);
    dp_ph = 0;
    for (k = staged; k < n; k++) {
        pages_ensure();                                 /* (a load before it may have moved the binary) */
        d = pages_dev_of(bin[k]);
        w += d < pg_ndev && !dp_load_e(d, ent[k], DP_SCENE);
    }
    if (heard)
        heard();
    dp_ph = DP_PH_BIN;
    (void)pal_scene_pass(bin, area, staged, ok);
    dp_ph = 0;
    for (k = at = 0; k < staged; k++, at += sizeof(pal_st_t) + 4u * h->n) {   /* (the names: each may move the binary) */
        h = (const pal_st_t *)(area + at);
        if (ok >> k & 1u && (d = pages_dev_of(bin[k])) < pg_ndev) {
            dp_name_set(d, h->nm);
            pg_pstructure[d] = h->key;
            w++;
        }
    }
    pr_at = pr_vals;
    dp_quiet = 0;
    if (w)
        ui_rows();                                     /* redraw the values and preset name even when stopped */
    return w;
}
/* a scene updated (palette.c pal_save): entry e (n bytes, its marker at mk) into out (PAL_ENTRY_MAX bytes), each device
 * record before the marker taking the preset its device has now (its name and namespace, dp_remember_names) when it has
 * one; the rest, the marker and the tempo as they were. The new length, 0 when it would not fit */
static __attribute__((unused, noinline)) uint32_t pal_scene_names(const uint8_t *e, uint32_t n, uint32_t mk, uint8_t *out)
{
    uint32_t at = PAL_FIXED, w = PAL_FIXED, k, nl, d, ps;
    const char *nm;
    pages_ensure();
    dp_remember_names();
    for (k = 0; k < PAL_FIXED; k++)
        out[k] = e[k];
    for (; at < mk; at += 10u + e[at + 9u]) {
        d = pal_dev_find(e[at], (uint32_t)rd32(e + at + 1u));
        nm = (const char *)e + at + 10u;
        nl = e[at + 9u];
        ps = (uint32_t)rd32(e + at + 5u);
        if (d < pg_ndev && pg_pname[d][0]) {
            nm = pg_pname[d];
            nl = str_len(nm);
            ps = pg_pstructure[d];
        }
        if (w + 10u + nl > PAL_ENTRY_MAX)
            return 0;
        for (k = 0; k < 5u; k++)
            out[w++] = e[at + k];
        for (k = 0; k < 4u; k++)
            out[w++] = (uint8_t)(ps >> (8u * k));
        out[w++] = (uint8_t)nl;
        for (k = 0; k < nl; k++)
            out[w++] = (uint8_t)nm[k];
    }
    if (w + (n - mk) > PAL_ENTRY_MAX)
        return 0;
    for (k = mk; k < n; k++)
        out[w++] = e[k];
    return w;
}

/* the palette's tempo (v2, Q11a, palette.c): the patch binary p's Main (its first T_FM1 module): where its record starts
 * and its index in *mod; 0 none or malformed */
static uint32_t pal_main_at(const uint8_t *p, uint32_t len, uint32_t *mod)
{
    uint32_t at = eng_records_at(p, len), i;
    for (i = 0; at && i < eng_nmod(p); i++) {
        if (!eng_rec_ok(p, len, at))
            return 0;
        if ((p[at] & 0x7Fu) == T_FM1) {
            *mod = i;
            return at;
        }
        at += eng_rec_size(p, at);
    }
    return 0;
}
/* Main's TEMPO row as the binary holds it (the patch's own, never the global tempo): Q16, 0 none (no Main, or its record
 * leaves the row out at its default) */
static __attribute__((unused)) int32_t pal_tempo_of(const uint8_t *p, uint32_t len)
{
    uint32_t mod, at = pal_main_at(p, len, &mod);
    if (!at || FM1_P_TEMPO >= eng_rec_npar(p, at))
        return 0;
    return eng_rec_get(p, at, FM1_P_TEMPO);
}
/* v into Main's TEMPO row of the binary buf (*len bytes, room for cap) before it loads (m1_patch_param's way: a counted
 * record that leaves it out grows, a B side keeps its value); no Main, or no room: left as it was */
static __attribute__((unused)) void pal_tempo_into(uint8_t *buf, uint32_t *len, uint32_t cap, int32_t v)
{
    uint32_t mod, at = pal_main_at(buf, *len, &mod);
    if (!at)
        return;
    if (FM1_P_TEMPO >= eng_rec_npar(buf, at) && (buf[1] < ENG_COUNTED || eng_rec_grow(buf, len, cap, mod, FM1_P_TEMPO + 1u)
                                                 || !(at = pal_main_at(buf, *len, &mod))))
        return;
    if (eng_b_keep(buf, len, cap, mod, FM1_P_TEMPO))
        return;
    (void)eng_rec_put(buf, len, cap, at, FM1_P_TEMPO, v);
}

/* device d's values now into pr_vals, as a preset of its namespace (dp_structure) holds them: its rows in canonical
 * order; with an FX drawer then each effect's on/off and rows and the FXD1 footer, an FXP1 instrument the bus's stages
 * and its footer: how many, 0 none (more than PS_MAXV: never cut short) */
static uint32_t dp_values(uint32_t d)
{
    uint32_t i, mask = 0, n = pg_dev[d].nrows, at = n, kind, c, m, p, first = 0, cnt = 0, e, fxd;
    fxd = dp_structure(d) != pg_dev[d].structure && dp_drawer(d, &first, &cnt);
    if (!fxd)
        mask = dp_fx_mask(d);
    for (e = first; fxd && e < first + cnt; e++)
        n += 1u + pg_dev[pages_dev_of(eng_fx_device(e))].nrows;   /* (dp_structure: every effect is a device) */
    if (n + (fxd ? 4u : mask ? dp_fx_size(mask) : 0u) > PS_MAXV) return 0;
    for (i = 0; i < pg_dev[d].nrows; i++) pr_vals[i] = dp_row_value(d, i);
    for (e = first; fxd && e < first + cnt; e++) {
        uint32_t ed = pages_dev_of(eng_fx_device(e));
        pr_vals[at++] = !eng_fx_targets(e, 0) || eng_fx_on(e) ? 65536 : 0;   /* (no runtime targets: on, ds_fx_switch) */
        for (i = 0; i < pg_dev[ed].nrows; i++) pr_vals[at++] = dp_row_value(ed, i);
    }
    for (kind = 0; kind < 4u; kind++) if (mask & (1u << kind)) {
        uint32_t stage = dp_fx_stage(kind), t;
        pr_vals[at++] = eng_fx_on(stage) ? 65536 : 0;
        for (c = 0; c < DP_FX_N[kind]; c++) {
            if (!dp_fx_binding(stage, c, 0, &m, &p)) return 0;
            pr_vals[at] = eng_get_param(m, p);
            for (t = 1; t < eng_fx_targets(stage, 0); t++)
                if (!dp_fx_binding(stage, c, t, &m, &p) || eng_get_param(m, p) != pr_vals[at]) return 0;
            at++;
        }
    }
    if (fxd || mask) {
        pr_vals[at++] = (int32_t)(int16_t)pg_dev[d].structure * 65536;
        pr_vals[at++] = (int32_t)(int16_t)(pg_dev[d].structure >> 16) * 65536;
        pr_vals[at++] = (int32_t)(fxd ? cnt : mask) * 65536;
        pr_vals[at++] = (fxd ? FXD1_MAGIC : 23118) * 65536;
    }
    pr_at = pr_vals;
    pr_structure = dp_structure(d);
    return dp_validate(d, (int)at) ? at : 0;
}

/* the pattern pointers' side (fw-contract.md (a)): device d's driving tracks' pattern p as a store payload, its length (0
 * none); 1 when that pattern is as a preset put it there (the rule a preset load replaces it by); the PATTERN / SONG
 * sections of the record d is set to applied to the running patch */
static uint32_t dp_pattern_payload(uint32_t d, uint32_t p, uint8_t *out, uint32_t cap);
static int dp_pattern_unedited(uint32_t d, uint32_t p);
static void dp_pointers_apply(uint32_t d);
/* what dp_save did besides the values (*what) and why it stored nothing (its result) */
#define DS_PATTERN 1u                                   /* the device's pattern went to the pattern store, the record points at it */
#define DS_PATFULL 2u                                   /* its edited pattern could not be stored (the store full or off) */
enum { DS_OK = 0, DS_ASSEMBLY = -1, DS_NAME_FULL = -2, DS_VALUES = -3, DS_FULL = -4, DS_FLASH = -5 };
#define dp_body ((int32_t *)(void *)sl_buf)             /* the v2 payload dp_save builds, in slotstore.c's sl_buf (ps_put2's must not be ps_vbuf) */
_Static_assert(4u * PS_MAXW <= M1_PATCH_MAX, "dp_body fits in sl_buf");

/* the PATTERN section (fw-contract.md (a), Q11c) of device d's record into w (its head and 3 words): the selected pattern
 * of the tracks that drive it, into the pattern store (pt_put, before the record that points at it: a cut between them
 * leaves an entry no record names, which pl_gc removes) when it was edited since a preset put it there (dp_pattern_unedited:
 * the rule a load replaces it by), else the pointer of the record it replaces (o, 3 words; 0 none). Its words, 0 none */
static uint32_t dp_pattern_sec(uint32_t d, const char *nm, int32_t *w, const int32_t *o, uint32_t *what)
{
    int p = eng_pattern();
    uint32_t len, id = 0, k;
    char pn[PT_NAME + 1u];
    if (p >= 0 && !dp_pattern_unedited(d, (uint32_t)p) && (len = dp_pattern_payload(d, (uint32_t)p, m1_up, sizeof m1_up)) != 0u) {
        for (k = 0; k < PT_NAME - 4u && nm[k]; k++)    /* (named after the preset: VELOUR BASS P03, as patlink.c pl_name) */
            pn[k] = nm[k] >= 'a' && nm[k] <= 'z' ? (char)(nm[k] - 32) : nm[k];
        put_int(put_ab(pn + k, " P", p < 9 ? "0" : ""), p + 1);
        if (!pt_put(&id, pn, m1_up, len, 0)) {
            w[0] = (int32_t)(PS_SEC_PATTERN | 3u << 16);
            w[1] = (int32_t)id;
            w[2] = (int32_t)pt_fnv(PT_FNV0, m1_up, len);
            w[3] = p;
            *what |= DS_PATTERN;
            return 4;
        }
        *what |= DS_PATFULL;
    }
    if (!o)
        return 0;
    w[0] = (int32_t)(PS_SEC_PATTERN | 3u << 16);
    w[1] = o[0];
    w[2] = o[1];
    w[3] = o[2];
    return 4;
}

/* device d's values as a preset (ENV held + SAVE; SAVE, Q12 / Q13: main.c fm1_save.h), its name into nm (17 bytes): over
 * the user preset it was set to; under the name of the factory preset it was set to, as a user preset that takes that
 * one's place (D-1235: dp_list, pb_preset); else under a new name: the preset it was based on (none: the first of its
 * list, a factory engine's Init; none either: the device's name) with the next free number ("BRIGHT 2", from "BRIGHT 2":
 * "BRIGHT 3"). An instrument with an FX drawer is stored as a v2 record keyed by its own structure with a DRAWER section
 * naming its effects (its v1 FXD1 twin of that name deleted); the record keeps its pattern pointer (dp_pattern_sec) and
 * the song pointer of the record it replaces (fw-contract.md (e), D-1691). v1 when it has no section and at most
 * PS_V1_MAXV values. Tells the editor (PRESET_STORED). DS_OK and *what (DS_PATTERN, DS_PATFULL), else a DS_ code */
static int dp_save(uint32_t d, char *nm, uint32_t *what)
{
    char base[17];
    int32_t op[3], pw[4];
    const int32_t *sec;
    uint32_t k, n, len, structure, key, factory = 0, first = 0, cnt = 0, nw, nsec = 0, w, has_op = 0, np, older[2];
    int rc, old;
    *what = 0;
    pages_ensure();
    if (d >= pg_ndev || !pg_dev[d].structure)
        return DS_ASSEMBLY;
#ifdef MT_USER_SOURCES
    /* The ordinary store is structure-scoped. Never write a fork's edit
     * into that namespace, or replace an installed definition on SAVE. */
    if (mt_library_slot(d) != -1) return DS_ASSEMBLY;
#endif
    structure = dp_structure(d);
    key = structure != pg_dev[d].structure && dp_drawer(d, &first, &cnt) ? pg_dev[d].structure : structure;
    dp_older(d, older);
    for (k = 0; k < 16u && pg_pname[d][k]; k++)
        nm[k] = pg_pname[d][k];
    nm[k] = 0;
    for (k = 0; k < 2u && !factory; k++) {             /* (the device's structure, then its rack's) */
        char fn[FC_PNAME + 1u];
        uint32_t s = k ? structure : pg_dev[d].structure;
        int f;
        for (f = fc_preset_find(s, 0); f >= 0 && !factory; f = fc_preset_find(s, (uint32_t)f + 1u))
            factory = fc_preset_name((uint32_t)f, fn) >= 0 && !ps_name_cmp(fn, nm);
    }
    if (!nm[0] || (!factory && dp_user_find(key, structure, older, nm) < 0)) {   /* (neither stored, an older drawer's
                                                         * included, D-1684, nor the factory's: numbered) */
        int taken;
        uint32_t m = dp_list(d);
        if (!nm[0] && (!m || dp_entry(pr_list[0], nm) < 0))
            nm[0] = 0;
        caps(base, nm[0] ? nm : pg_dev[d].name, nm[0] ? str_len(nm) : pg_dev[d].nlen, 12);
        len = str_len(base);                            /* (a number at its end goes: BRIGHT 2 -> BRIGHT 3) */
        for (k = len; k > 0u && base[k - 1u] >= '0' && base[k - 1u] <= '9'; k--)
            ;
        if (k < len && k >= 2u && base[k - 1u] == ' ')
            base[k - 1u] = 0;
        for (k = 2; k < 100u; k++) {
            uint32_t i;
            put_int(put_ab(nm, base, " "), (int32_t)k);
            taken = 0;
            for (i = 0; i < m && !taken; i++) {
                char other[17];
                taken = dp_entry(pr_list[i], other) >= 0 && !ps_name_cmp(other, nm);
            }
            if (!taken)
                break;
        }
        if (k == 100u)
            return DS_NAME_FULL;
    }
    n = dp_values(d);                                   /* (after the names: dp_entry reads a user one's values into pr_vals) */
    if (!n)
        return DS_VALUES;                               /* (never cut short: the rack or the synth whole, or nothing) */
    if ((old = ps_find(key, nm)) >= 0 && ps_read((uint32_t)old, &k, base, &len))   /* (the record it replaces: its pointers) */
        old = -1;
    if (old >= 0 && (sec = ps_section(PS_SEC_PATTERN, &w)) != 0 && w == 3u) {
        op[0] = sec[0], op[1] = sec[1], op[2] = sec[2];
        has_op = 1;
    }
    np = dp_pattern_sec(d, nm, pw, has_op ? op : 0, what);   /* (before dp_body: pt_put works in sl_buf) */
    for (k = 0; k < n; k++)
        dp_body[1u + k] = pr_vals[k];
    nw = 1u + n;
    if (key != structure) {                             /* DRAWER: the effects' structures in chain order */
        dp_body[nw++] = (int32_t)(PS_SEC_DRAWER | (1u + cnt) << 16);
        dp_body[nw++] = (int32_t)cnt;
        for (k = first; k < first + cnt; k++)
            dp_body[nw++] = (int32_t)pg_dev[pages_dev_of(eng_fx_device(k))].structure;
        nsec++;
    }
    if (old >= 0 && (sec = ps_section(PS_SEC_SONG, &w)) != 0 && nw + 1u + w + 4u <= PS_MAXW) {
        dp_body[nw++] = (int32_t)(PS_SEC_SONG | w << 16);
        for (k = 0; k < w; k++)
            dp_body[nw++] = sec[k];
        nsec++;
    }
    if (np && nw + 4u <= PS_MAXW) {
        for (k = 0; k < np; k++)
            dp_body[nw++] = pw[k];
        nsec++;
    }
    if (key != structure && nw + 1u + cnt <= PS_MAXW) {    /* SETTINGS (D-1237), last: each effect's modules in member
                                                         * order, every parameter and its bypass; an effect whose block
                                                         * the record has no room for left has none (its head 0) */
        uint32_t h = nw++, e, ed, i, m, bw;
        for (e = first; e < first + cnt; e++) {
            ed = pages_dev_of(eng_fx_device(e));
            for (bw = 0, i = 0; i < pg_dev[ed].nmem; i++)
                bw += 1u + DEFS[eng_type(pg_mem(ed, i))].npar;
            if (nw + 1u + bw + (first + cnt - e - 1u) > PS_MAXW) {
                dp_body[nw++] = 0;
                continue;
            }
            dp_body[nw++] = (int32_t)(bw | (uint32_t)pg_dev[ed].nmem << 16);
            for (i = 0; i < pg_dev[ed].nmem; i++) {
                m = pg_mem(ed, i);
                dp_body[nw++] = (int32_t)(DEFS[eng_type(m)].npar | (eng_bypass(m) ? 1u << 16 : 0u));
                for (k = 0; k < DEFS[eng_type(m)].npar; k++)
                    dp_body[nw++] = eng_get_param(m, k);
            }
        }
        dp_body[h] = (int32_t)(PS_SEC_SETTINGS | (nw - h - 1u) << 16);
        nsec++;
    }
    if (!nsec && n <= PS_V1_MAXV) {
        rc = ps_put(key, nm, dp_body + 1, n);
    } else {
        dp_body[0] = (int32_t)(n | nsec << 16 | PS_LAYOUT2 << 24);
        rc = ps_put2(key, nm, dp_body, nw);
    }
    if (rc)
        return rc == -2 ? DS_FULL : rc == -1 ? DS_FLASH : DS_VALUES;
    if (key != structure)
        (void)ps_del(structure, nm);                    /* (its v1 FXD1 twin of a 1.33 save goes) */
    dp_name_set(d, nm);
    pg_pstructure[d] = key;
    dp_clear_origin(d);
    m1_preset_stored(key, nm);                          /* editor fetches the same namespace that was written */
    return DS_OK;
}

/* ENV held + SAVE: the device in focus's values as a preset (dp_save); the message says what happened */
static void dp_store(uint32_t d)
{
    if (pal_refuse())                            /* (a palette switch waits: the preset's name would go into the patch) */
        return;
    char nm[17], m[40];
    uint32_t what;
    int rc = dp_save(d, nm, &what);
    if (rc) {
        ui_msg(rc == DS_ASSEMBLY ? "PRESETS: ASSEMBLIES ONLY" : rc == DS_NAME_FULL ? "PRESET NAME FULL"
               : rc == DS_FULL ? "PRESETS FULL" : "PRESET NOT STORED", rc == DS_ASSEMBLY ? 1200 : 1500);
        return;
    }
    put_ab0(put(m, "STORED "), nm, what & DS_PATTERN ? MSG_SAVED_PATTERN : "");
    ui_msg(m, 1500);
}

/* the editor deleted a preset on the FM-1: a device set to it keeps its sound but no longer names it (ENV shows no preset,
 * SEL's list marks none, ENV+SAVE names a new one), and the message says so */
static void dp_deleted(uint32_t structure, const char *name)
{
    uint32_t d, hit = 0;
    pages_ensure();
    dn_epoch++;                                         /* (N7: the names worked out again) */
    for (d = 0; d < pg_ndev; d++)
        if ((pg_pstructure[d] ? pg_pstructure[d] == structure :
             (pg_dev[d].structure == structure || dp_structure(d) == structure)) &&
            pg_pname[d][0] && !ps_name_cmp(pg_pname[d], name)) {
            dp_name_set(d, "");
            pg_pstructure[d] = 0;
            hit = 1;
        }
    if (!hit)
        return;
    ui_msg(MSG_PRESET_DELETED, 2500);                  /* (the bar's 26 characters) */
    ui_dirty = 2;                                       /* (ENV's rows lose the name) */
}

/* why a device has no presets to show, in the bar (26 characters): a plain module never has any (and HOME held + PRESET
 * steps the patches, which a newcomer turning PRESET there is after: #450); an assembly in a patch
 * stored before format 34 has no structure to match them by (the bank's slots keep the format they were saved in: the
 * editor's Send or Live, then SAVE, rewrites it); else none stored yet. Each says where to go (MODERN's words: its
 * gestures, D-1978) */
static void dp_none_msg(uint32_t d)
{
    ui_msg(d >= pg_ndev || pg_dev[d].module >= 0 ? ctl_modern ? MSG_NONE_PATCHES_M : MSG_NONE_PATCHES
           : !pg_dev[d].structure ? MSG_OLD_PATCH : ctl_modern ? MSG_NONE_YET_M : MSG_NONE_YET, 1500);
}

/* PRESET on a device page (#395), PRESET or ALGO on the environment (#198): the focused device's next / previous preset,
 * loaded as you turn, its name in the bar; a device without presets: nothing (a short message) */
static int dp_step(uint32_t d, int32_t st, uint32_t how)
{
    uint32_t n;
    int c;
    char m[32], t[20];
    if (!st || d >= pg_ndev)
        return 0;
    n = dp_list(d);
    if (!n) {
        dp_none_msg(d);
        return 0;
    }
    c = dp_current(d, n);
    c = c < 0 ? (st > 0 ? 0 : (int)n - 1) : (int)(((int32_t)c + st % (int32_t)n + (int32_t)n) % (int32_t)n);
    if (dp_load_e(d, pr_list[c], how))
        return 0;
    if (dp_kept)                                        /* (a pattern or song kept back for an edit, D-1677, or the drawer not
                                                         * rebuilt: that message stays) */
        return 1;
    if (dp_short) {                                     /* (some rows kept their values: the editor's status line says what to do) */
        ui_msg(MSG_STORED_SHORT, 1500);                 /* (the bar's 26 characters) */
        return 1;
    }
    caps(t, pg_pname[d], str_len(pg_pname[d]), 16);
    put_ab0(m, MSG_PRESET, t);
    ui_msg(m, 1000);
    return 1;
}

static int dev_preset_step(int32_t st)
{
    pages_ensure();
    return dp_step(pg_cur_dev, st, 0);
}

#ifdef MT_CONTROLS
static int mt_tone_step(uint32_t d, int32_t delta)
{
    pages_ensure();
    if (d >= pg_ndev)
        return -1;
    dp_tone = 1;
    int changed = dp_step(d, delta, DP_TONE);
    dp_tone = 0;
    return changed;
}
#endif

/* ---- the sound's name on the FM-1 (N7, D-1694; the owner's naming rules N1-N4, build/design/presets133/decisions.md):
 * an engine (a device with presets that is no effect of an FX drawer) is named by the preset it is set to, with an
 * asterisk while its values differ from what that preset holds (N2, N3: compared live, as dp_same compares them for
 * PRESET; turning a knob back clears it). An engine set to no preset takes the name of a preset whose values it has,
 * without an asterisk (N4). The sound: its engines' names joined with " + " (N1); none named: the patch's name (the
 * footer puts the edited dot before either while the patch has changes that are not saved, #1931). Each device's answer
 * is kept until its values, its preset, the preset store or the patch change (dn_sig), so a redraw reads the store only
 * after a change. */
#define DN_NONE 0xFFFFu
#define DN_STAR 1u
static uint32_t dn_sig[PG_DEVS] UI_POOL;               /* what device d's answer was worked out for, 0 never */
static uint16_t dn_entry[PG_DEVS] UI_POOL;             /* N4: the list entry whose values it has (set to none), DN_NONE */
static uint8_t dn_flag[PG_DEVS] UI_POOL;               /* DN_STAR */

/* device d's values (and its drawer's, on/off too) mixed into h */
static uint32_t dn_vals(uint32_t h, uint32_t d)
{
    uint32_t i, e, first, cnt;
    for (i = 0; i < pg_dev[d].nrows; i++)
        h = fnv_word(h, (uint32_t)dp_row_value(d, i));
    if (dp_drawer(d, &first, &cnt))
        for (e = first; e < first + cnt; e++) {
            uint32_t ed = pages_dev_of(eng_fx_device(e));
            h = fnv_word(h, (uint32_t)eng_fx_on(e));
            for (i = 0; ed < pg_ndev && i < pg_dev[ed].nrows; i++)
                h = fnv_word(h, (uint32_t)dp_row_value(ed, i));
        }
    return h | 1u;
}
/* device d's preset, its values (and its drawer's), the store and the patch, as one number (never 0) */
static uint32_t dn_sig_of(uint32_t d)
{
    uint32_t h = fnv_word(fnv_word(fnv_word(2166136261u, dn_epoch), ps_seq), pages_gen()), i;
    h = fnv_word(h, pg_pstructure[d]);
    for (i = 0; i < 16u && pg_pname[d][i]; i++)
        h = fnv_word(h, (uint8_t)pg_pname[d][i]);
    return dn_vals(h, d);
}
/* every device's values as the patch loaded or was last saved (SAVE keeps only devices changed since: fm1_save.h, as the
 * editor's Save compares with the patch as opened, D-1660) */
static void dn_rebase(void)
{
    uint32_t d;
    for (d = 0; d < pg_ndev; d++) {
        dn_base[d] = dn_vals(2166136261u, d);
        dn_pbase[d] = dp_pattern_hash(d);
    }
}
/* device d's values changed since the patch loaded or SAVE kept it */
static int dn_moved(uint32_t d) { return d < pg_ndev && dn_base[d] != dn_vals(2166136261u, d); }
/* device d's selected pattern changed since the patch loaded or SAVE kept it (a save clears its factory origin, so
 * dp_pattern_unedited alone would call an untouched factory pattern edited after it) */
static int dn_pmoved(uint32_t d) { return d < pg_ndev && dn_pbase[d] != dp_pattern_hash(d); }
/* device d's answer brought up to date (pages_ensure first) */
static void dn_update(uint32_t d)
{
    uint32_t sig, n, k, old[2];
    int32_t e;
    int c;
    char nm[17];
    if (d >= pg_ndev || !pg_dev[d].structure || dn_sig[d] == (sig = dn_sig_of(d)))
        return;
    dn_sig[d] = sig;
    dn_flag[d] = 0;
    dn_entry[d] = DN_NONE;
    if (pg_pname[d][0]) {                               /* (a preset gone from this FM-1: its name, nothing to compare) */
        uint32_t scoped = dp_structure(d), bank = scoped, key = pg_pstructure[d];
        dp_older(d, old);
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        /* A compact tone remembers the authored rack, not just the inserts that survived the load. */
        if (key && key != scoped && key != pg_dev[d].structure) {
            const mt_recipe_t *r = mt_recipe(d);
            if (r && r->key == key) bank = key;
        }
#endif
#ifdef MT_USER_SOURCES
        if (mt_library_slot(d) != -1) {
            e = -1;
            for (n = dp_list(d), k = 0; k < n; k++)
                if (dp_entry(pr_list[k], nm) >= 0 && !ps_name_cmp(nm, pg_pname[d])) {
                    e = pr_list[k];
                    break;
                }
        } else
#endif
        e = dp_preset_of(pg_dev[d].structure, bank, old, key, pg_pname[d]);
        if (e < 0) return;
        c = dp_entry((uint16_t)e, nm);
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        if (bank != scoped && !(e & PR_USER) && pr_key == bank) {
            uint32_t st[sizeof MT_RECIPES[0].stage];   /* a redraw must not borrow the rebuild's sl_buf */
            c = mt_project(d, c, st);
        }
#endif
        if (c < 0 || !dp_same(d, c))
            dn_flag[d] = DN_STAR;
        return;
    }
    for (n = dp_list(d), k = 0; k < n; k++)
        if ((c = dp_entry(pr_list[k], nm)) >= 0 && dp_same(d, c)) {
            dn_entry[d] = pr_list[k];
            return;
        }
}
/* an engine: a device with presets, no effect of an FX drawer (its values are its instrument's preset's) */
static int dn_engine(uint32_t d) { return d < pg_ndev && pg_dev[d].structure && fx_drawer_at(pg_dev[d].bin) == UINT32_MAX; }

/* device d's name as a sound's (out: 18 bytes): its preset's in capitals and the asterisk, else the preset whose values it
 * has; its length, 0 and "" none */
static uint32_t dn_label(uint32_t d, char *out)
{
    char nm[24];
    uint32_t n;
    out[0] = 0;
    if (d >= pg_ndev || !pg_dev[d].structure)
        return 0;
    dn_update(d);
    if (pg_pname[d][0])
        caps(out, pg_pname[d], str_len(pg_pname[d]), 16);
#ifdef MT_USER_SOURCES
    else if (dn_entry[d] != DN_NONE && (dn_entry[d] & PR_BUNDLE) == PR_BUNDLE) {
        if (mt_library_slot(d) != (int)(dn_entry[d] & 63u)
            || instrument_preset(dn_entry[d] & 63u, (dn_entry[d] >> 6) & 255u, 0, nm, 0) < 0) return 0;
        caps(out, nm, str_len(nm), 16);
    }
#endif
    else if (dn_entry[d] != DN_NONE && ((dn_entry[d] & PR_USER) ? !ps_name_of(dn_entry[d] & 0xFFu, nm)
                                                                 : fc_preset_name(dn_entry[d], nm) >= 0))
        caps(out, nm, str_len(nm), 16);
    else
        return 0;
    n = str_len(out);
    if (dn_flag[d] & DN_STAR) {
        out[n++] = '*';
        out[n] = 0;
    }
    return n;
}
/* some engine set to a preset plays other values than it holds */
static int snd_star(void)
{
    uint32_t d;
    pages_ensure();
    for (d = 0; d < pg_ndev; d++)
        if (dn_engine(d) && pg_pname[d][0]) {
            dn_update(d);
            if (dn_flag[d] & DN_STAR)
                return 1;
        }
    return 0;
}
#define SND_MAX 39u                                     /* the sound's name at most (the footer's foot_t a) */
#define SND_ENGINES 4u                                  /* engines named at most */
#define SND_FIT_MIN 4u                                  /* a name shortened to fit keeps this many characters */
/* the sound's name (N1-N4) into out (SND_MAX + 1 bytes), fitted into px pixels of f: the engines' names joined with " + ",
 * the longest shortened first (its asterisk kept), down to SND_FIT_MIN characters each, then cut; none named: the patch's
 * name. Its length */
static uint32_t snd_name(char *out, const font_t *f, uint32_t px)
{
    char lab[SND_ENGINES][18];
    uint32_t len[SND_ENGINES], star[SND_ENGINES], n = 0, d, k, m;
    char *q;
    pages_ensure();
    for (d = 0; d < pg_ndev && n < SND_ENGINES; d++)
        if (dn_engine(d) && (len[n] = dn_label(d, lab[n])) != 0) {
            star[n] = lab[n][len[n] - 1u] == '*';
            len[n] -= star[n];
            n++;
        }
    if (!n) {
        caps(out, patch_label ? patch_label : "", patch_label ? str_len(patch_label) : 0u, 30);
        fit(out, f, px);
        return str_len(out);
    }
    for (;;) {                                          /* (SND_ENGINES x (SND_FIT_MIN + 1) + 3 x 3 < SND_MAX: it always fits) */
        uint32_t total = 3u * (n - 1u);
        for (k = 0; k < n; k++)
            total += len[k] + star[k];
        if (total <= SND_MAX) {
            q = out;
            for (k = 0; k < n; k++) {
                if (k)
                    q = put(q, " + ");
                for (m = 0; m < len[k]; m++)
                    *q++ = lab[k][m];
                if (star[k])
                    *q++ = '*';
            }
            *q = 0;
            if (text_w(f, out, -1) <= px)
                return total;
        }
        for (m = 0, k = 1; k < n; k++)                  /* the longest gives up a character (and a space left at the cut) */
            if (len[k] > len[m])
                m = k;
        if (len[m] <= SND_FIT_MIN) {
            fit(out, f, px);
            return str_len(out);
        }
        do
            len[m]--;
        while (len[m] > SND_FIT_MIN && lab[m][len[m] - 1u] == ' ');
    }
}
