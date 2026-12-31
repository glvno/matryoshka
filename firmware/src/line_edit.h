/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN, a device page: EDIT held + the knob of a delay's row sets the memory its line takes. A Delay (TIME, LENGTH): the
 * longest time kept for it, or AUTO right of the longest. A Stereo utility (DL, DR): the size its delays need now.
 * EDIT's bar shows the result while the knob turns; EDIT's release loads the patch again, once (line_apply). TIME, DL and
 * DR never move. The knob stops at the longest time the delay can play (eng_delay_floor); past that, only with SEL pressed
 * too. Another button, or another page, cancels. For held_ui.c */
#define LE_MAX 32u
/* the modules whose line row k of page pg sizes, into m, each once: the row's own and those it also sets (both sides of a
 * stereo Delay). How many; more than LE_MAX: too many */
static uint32_t line_row(const ppage_t *pg, uint32_t k, uint8_t *m)
{
    const uint8_t *x;
    uint32_t i, q, n = 0;
    int type = -1;
    if (!pg || k >= pg->nrows || pg->mod[k] >= VOICE_ROW || (pg->par[k] & POLY_ROW))
        return 0;
    x = row_more(pg, k);
    for (i = 0; i <= (x ? x[0] : 0u); i++) {
        uint32_t c = i ? x[2u * i - 1u] : pg->mod[k], j = i ? x[2u * i] : pg->par[k];
        int t = eng_type(c);
        if (!(t == T_DELAY ? j == DELAY_P_TIME || j == DELAY_P_LENGTH : t == T_STUTIL && (j == STUTIL_P_DL || j == STUTIL_P_DR))
            || (n && type != t))
            continue;
        for (q = 0; q < n && m[q] != c; q++)
            ;
        if (q < n)
            continue;
        if (n == LE_MAX)
            return LE_MAX + 1u;
        type = t;
        m[n++] = (uint8_t)c;
    }
    return n;
}

#ifdef MT_EDITOR_ONLY
static int line_turn(uint32_t k, int32_t c, int fast)
{
    uint8_t m[LE_MAX];
    (void)c;
    (void)fast;
    if (!line_row(pages_now(), k, m))
        return 0;
    ui_msg(MSG_SET_IN_EDITOR, 1200);
    return 1;
}
#else
static void hl_knob_bar(uint32_t b);                /* held_ui.c: button b's bar, open */
static struct {
    uint16_t at;                                    /* the page it is on, of the pages as last read (le_at) */
    int16_t ms;                                     /* the length previewed, 0 AUTO */
    uint8_t k, ok;                                  /* k: the knob + 1, 0 no preview; ok: SEL pressed */
} le UI_POOL;
static uint32_t le_at(void) { return (uint16_t)(pg_built_gen << 8 | (pg_dev[pg_cur_dev].pg0 + pg_cur_page)); }
static int le_on(void) { return le.k && !page && pg_cur_dev < pg_ndev && le.at == le_at(); }
/* Delay m's saved length, ms, and the one set by hand (0 AUTO) */
static int32_t line_length(uint32_t m, int manual)
{
    int32_t raw = eng_get_param(m, DELAY_P_LENGTH);
    return manual && !delay_reserved(raw) ? 0 : (raw + 32768) >> 16;
}
static int32_t line_saved(uint32_t m) { return line_length(m, 0); }

/* the preview's modules into m (LE_MAX), how many; *frees: the bytes it frees (below 0: takes); *cut: it is shorter than
 * a delay plays now and SEL was not pressed */
static uint32_t line_plan(uint8_t *m, int32_t *frees, int *cut)
{
    uint32_t i, n = line_row(pages_now(), le.k - 1u, m);
    int32_t b = 0;
    *cut = 0;
    for (i = 0; i < n; i++) {
        uint32_t mod = m[i];
        int32_t ms = le.ms;
        if (eng_type(mod) == T_DELAY) {
            if (ms)
                *cut |= !le.ok && ms < eng_delay_floor(mod) && (eng_line_parked(mod) || ms < eng_delay_max(mod));
            else {                                  /* AUTO: line_apply's */
                ms = line_saved(mod);
                if (ms < 700)
                    ms = 700;
            }
        }
        b += (int32_t)eng_line_bytes(mod) - (int32_t)eng_line_need(mod, ms);
    }
    *frees = b;
    return n;
}

/* knob k turned with EDIT held: 1 when its row is a delay's (the turn is taken) */
static __attribute__((noinline)) int line_turn(uint32_t k, int32_t c, int fast)
{
    uint8_t m[LE_MAX];
    uint32_t n = line_row(pages_now(), k, m);
    int32_t v, floor = 0;
    int delay;
    if (!n)
        return 0;
    if (n > LE_MAX || lay_lock_bit || eng_transport_running()) {   /* (locked open: no release to set it) */
        le.k = 0;
        ui_msg(n > LE_MAX ? MSG_SET_IN_EDITOR : lay_lock_bit ? MSG_HOLD_EDIT : "STOP BEFORE EDITING", 1200);
        return 1;
    }
    if (pal_refuse())
        return 1;
    delay = eng_type(m[0]) == T_DELAY;
    if (!le_on() || le.k != k + 1u) {
        le.ms = delay ? (int16_t)line_length(m[0], 1) : 0;
        le.at = (uint16_t)le_at();
        le.k = (uint8_t)(k + 1u);
    }
    le.ok = 0;
    if (delay && (le.ms || c < 0)) {
        v = le.ms ? le.ms + c * (fast ? 100 : 10) : eng_delay_max(m[0]);
        if (!le.ms && !v)                           /* parked: start at the saved length */
            v = line_saved(m[0]);
        while (n--) {
            int32_t f = eng_delay_floor(m[n]);
            if (f > floor)
                floor = f;
        }
        if (le.ms > floor && v < floor)
            v = floor;
        le.ms = (int16_t)(v > DELAY_LENGTH_MAX ? 0 : v < DELAY_LENGTH_MIN ? DELAY_LENGTH_MIN : v);
    }
    hl_knob_bar(HL_EDIT);
    return 1;
}

/* EDIT let go: the preview set, once */
static void line_commit(void)
{
    uint8_t m[LE_MAX];
    int32_t b;
    int cut;
    if (le_on()) {
        uint32_t n = line_plan(m, &b, &cut);
        if (cut)
            ui_msg("MAX KEPT: SEL ALLOWS CUT", 1500);
        else if (eng_type(m[0]) == T_DELAY ? le.ms != line_length(m[0], 1) : b != 0)
            line_apply(m, n, le.ms, 0);
    }
    le.k = 0;
}

static void line_item(const char *label, const char *value) { hv_put(9, label, "", value, 0); }

/* the preview's entries into eb and the bar's tag; the entries' end */
static char *line_bar(char *eb, char *tag)
{
    uint8_t m[LE_MAX];
    char v[24], u[8];
    uint32_t base, live;
    int32_t b;
    int cut;
    (void)line_plan(m, &b, &cut);
    hv_e = eb;
    put0(tag, cut ? "SEL: ALLOW CUT" : "RELEASE: SET");
    if (eng_type(m[0]) == T_DELAY) {
        if (le.ms)
            put0(put_int(v, dly_reach(m[0], le.ms)), "ms");
        line_item("MAX", le.ms ? v : "AUTO");
    }
    row_show(pages_now(), le.k - 1u, v, u, 200u, &base, &live);
    append(v, u);
    line_item("NOW", v);
    base = (uint32_t)(b < 0 ? -b : b);
    put0(put_int(v, (int32_t)(base < 1024u ? base : base / 1024u)), base < 1024u ? "B" : "KB");
    line_item(b < 0 ? "TAKES" : "FREES", v);
    return hv_e;
}

/* EDIT held, nothing turned: which knob has a delay's row, into the bar's tag. 0: none */
static int line_hint(char *tag)
{
    uint8_t m[LE_MAX];
    const ppage_t *pg = pages_now();
    uint32_t k;
    for (k = 0; k < 4u; k++)
        if (line_row(pg, k, m)) {
            char *p = put(tag, "EDIT + K");
            *p++ = (char)('1' + k);
            put0(p, eng_type(m[0]) == T_DELAY ? ": max" : ": fit");
            return 1;
        }
    return 0;
}
#endif
