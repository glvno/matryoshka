/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* The same authored bank serves the standalone sound and its compact track.
 * Never take over a custom chain: match by structure, in factory order. */
static const mt_recipe_t *mt_recipe(uint32_t d)
{
#ifdef MT_USER_SOURCES
    if (mt_library_slot(d) != -1) return 0;
#endif
    uint32_t first, n;
    if (!dp_drawer(d, &first, &n)) return 0;
    for (unsigned i = 0; i < sizeof MT_RECIPES / sizeof *MT_RECIPES; i++) {
        const mt_recipe_t *r = MT_RECIPES + i;
        if (r->base != pg_dev[d].structure) continue;
        unsigned j = 0;
        for (unsigned k = 0; k < sizeof r->stage && r->stage[k] && j < n; k++) {
            unsigned dev = pages_dev_of(eng_fx_device(first + j));
            if (dev < pg_ndev && MT_STAGES[r->stage[k] - 1].structure == pg_dev[dev].structure) j++;
        }
        if (j == n) return r;
    }
    return 0;
}

/* Compact the FXD1 row stream in place. pr_key still identifies the original
 * record; pr_structure describes the shorter drawer passed to ds_check. */
static int mt_project(unsigned d, int n, uint32_t *st)
{
    const mt_recipe_t *r = mt_recipe(d);
    if (!r || r->key != pr_key || n < 4) return -1;
    unsigned at = pg_dev[d].nrows, out = at, count = 0, k = 0;
    for (; k < sizeof r->stage && r->stage[k]; k++) {
        unsigned i = r->stage[k] - 1u, words = MT_STAGES[i].words;
        if (at + words > (unsigned)n - 4u || (pr_at[at] && pr_at[at] != ENG_ONE)) return -1;
        if (pr_at[at]) {
            st[count++] = MT_STAGES[i].structure;
            for (unsigned j = 0; j < words; j++) pr_vals[out++] = pr_at[at + j];
        }
        at += words;
    }
    if (at + 4u != (unsigned)n || !dp_footer_ok(n, r->base, k, FXD1_MAGIC)) return -1;
    for (unsigned j = 0; j < 4; j++) pr_vals[out++] = pr_at[at + j];
    pr_vals[out - 2u] = count * ENG_ONE;
    pr_at = pr_vals;
    pr_structure = dp_fnv(dp_fnv(dp_fnv(2166136261u, 0x31445846u, 4u), r->base, 4u), count, 1u);
    for (unsigned i = 0; i < count; i++) pr_structure = dp_fnv(pr_structure, st[i], 4u);
    return (int)out;
}

static int editor_live(void);
#ifndef UI_PREVIEW_LIB
static uint32_t drw_len ENG_POOL;                  /* drawer_switch.h */
#endif

/* A preset installs only stages carrying sound. Opening a dry track's FX
 * page explicitly requests the editable rack, with its targets still off. */
static int mt_load_rack(unsigned d, const char *name, int n)
{
    unsigned size, len, cap, miss, fresh, count = 0;
    if (pal_refuse()) return -1;                   /* drw_buf would cancel the switch */
    /* DRAWER_NOW names the full factory rack, not the projected chain.
     * Opening dry FX has no preset key at all. Neither can mirror a rebuild. */
    if (editor_live()) {
        ui_msg("FINISH OTHER EDIT", 1200);
        return -1;
    }
    if (n) count = pr_at[n - 2] / ENG_ONE;
    else {
#ifndef UI_PREVIEW_LIB
        if (drw_len) {                            /* only a later preset may replace a queued rebuild */
            ui_msg("WAIT FOR FX CHANGE", 1200);
            return -1;
        }
#endif
        const mt_recipe_t *r = mt_recipe(d);
        if (!r) return -1;
        for (; count < sizeof r->stage && r->stage[count]; count++)
            drw_st[count] = MT_STAGES[r->stage[count] - 1].structure;
    }
#ifdef UI_PREVIEW_LIB
    if (!host_steps_sync()) return -1;
    pages_ensure();
#endif
    const uint8_t *src = pages_src(&size);
    uint8_t *buf = src ? drw_buf(&cap) : 0;
    if (buf && !drw_build(src, size, buf, &len, cap, pg_dev[d].bin, drw_st, count, &miss, &fresh)
        && len + drw_reserve(buf, len) <= cap) {
        if (n) {
            if (!drw_take(d, name, n, buf, len, cap, 0, fresh, pr_key)) return 0;
        } else {
            unsigned first, old;
            if (!dp_drawer(d, &first, &old) || old) return -1;
            unsigned at = eng_section_at(buf, len, ENG_SEC_FX) + 1u;
            for (unsigned e = 0; e < first + count; e++, at += 2u + buf[at + 1])
                if (e >= first) for (unsigned j = 0; j < buf[at + 1]; j++)
                    buf[eng_rec_at(buf, len, buf[at + 2 + j])] |= 128u;
            drw_key = 0;
            drw_dev = d + 1u;
            drw_switch(len);
            return 0;
        }
    }
    ui_msg(MSG_DRAWER_KEPT, 1500);
    return -1;
}

static int mt_open_fx(void)
{
    int d = mt_tone_device();
    unsigned first, n;
    if (d < 0 || !dp_drawer(d, &first, &n) || n || !mt_recipe(d)) return 0;
    (void)mt_load_rack(d, 0, 0);
    return 1;
}
