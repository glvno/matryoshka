/* SPDX-License-Identifier: GPL-3.0-only */
/* EDIT held + a delay's knob (firmware/src/line_edit.h), driven as panel_test.c drives the panel:
 *   gcc -O1 -Wno-macro-redefined -DFM1_MODERN146=1 -o build/line_edit_test firmware/test/line_edit_test.c */
#define main standard_panel_main
#include "panel_test.c"
#undef main

static uint32_t lt_k;

/* the first factory patch with a row that sizes a line of type t, `linked` or more modules at once, in focus */
static int lt_find(int t, uint32_t linked)
{
    uint8_t m[LE_MAX];
    uint32_t p, d, g;
    for (p = 0; p < N_PRESETS; p++) {
        if (load_at(p))
            continue;
        pv_gen++;
        page_show(0);
        pages_ensure();
        for (d = 0; d < pg_ndev; d++)
            for (g = 0; g < pg_dev[d].npg; g++)
                for (lt_k = 0; lt_k < 4u; lt_k++) {
                    uint32_t n = line_row(&pg_page[pg_dev[d].pg0 + g], lt_k, m);
                    if (n >= linked && eng_type(m[0]) == t && (t != T_DELAY || eng_get_param(m[0], DELAY_P_SYNC) < 32768)) {
                        pages_focus(d, g);
                        later(300);
                        printf("      (%s, %u linked)\n", PRESET_LIST[p].name, (unsigned)n);
                        return 1;
                    }
                }
    }
    return 0;
}
static int32_t lt_len(uint32_t m) { return eng_get_param(m, DELAY_P_LENGTH); }

static void lt_delay(void)
{
    uint8_t m[LE_MAX];
    uint32_t n = line_row(pages_now(), lt_k, m), i, sw = host_drw_switches, bytes;
    int32_t time = eng_get_param(m[0], DELAY_P_TIME), len = lt_len(m[0]), floor = eng_delay_floor(m[0]);
    int same = 1;
    uint32_t dev = pg_cur_dev, pg = pg_cur_page;

    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    later(50);
    check("a turn shows MAX, NOW and the memory, and loads nothing", le_on() && on_screen("RELEASE: SET") && host_drw_switches == sw
          && lt_len(m[0]) == len);
    for (i = 0; i < 400u && le.ms > floor; i++)
        enc(2u + lt_k, -1);
    check("the knob stops at what the delay plays", le.ms == floor);
    enc(2u + lt_k, 1);
    ct_up(BTN_EDIT);
    later(50);
    for (i = 0; i < n; i++)
        same &= delay_reserved(lt_len(m[i])) && line_saved(m[i]) == floor + 10 && eng_delay_max(m[i]) == floor + 10;
    check("the release loads the patch once, every linked delay the same, by hand", same && host_drw_switches == sw + 1u);
    check("  TIME as it was", eng_get_param(m[0], DELAY_P_TIME) == time);

    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    enc(2u + lt_k, -1);
    later(50);
    check("past the stop the bar asks for SEL", le.ms < floor && on_screen("ALLOW"));
    ct_up(BTN_EDIT);
    check("  let go without it: nothing set, the bar says why", host_drw_switches == sw + 1u && line_saved(m[0]) == floor + 10
          && !strcmp(msg_text, "MAX KEPT: SEL ALLOWS CUT"));
    ct_down(BTN_EDIT);
    enc(2u + lt_k, -2);
    enc(2u + lt_k, -1);
    ct_down(BTN_SEL);
    enc(2u + lt_k, -1);
    check("  a turn after SEL asks again", !le.ok);
    while (le.ms > DELAY_LENGTH_MIN)
        enc(2u + lt_k, -1);
    enc(2u + lt_k, -1);
    check("turning down at the minimum stays there", le.ms == DELAY_LENGTH_MIN);
    ct_up(BTN_SEL);
    ct_down(BTN_SEL);
    ct_up(BTN_SEL);
    ct_up(BTN_EDIT);
    check("  with SEL it is set, TIME as it was", host_drw_switches == sw + 2u && line_saved(m[0]) < floor
          && eng_get_param(m[0], DELAY_P_TIME) == time);

    bytes = eng_line_bytes(m[0]);
    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    ct_down(BTN_ACC);
    ct_up(BTN_ACC);
    ct_up(BTN_EDIT);
    check("another button cancels", host_drw_switches == sw + 2u && eng_line_bytes(m[0]) == bytes);
    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    enc(0, 1);
    ct_up(BTN_EDIT);
    check("another device cancels", host_drw_switches == sw + 2u);
    pages_focus(dev, pg);

    ct_down(BTN_EDIT);
    for (i = 0; i < 500u && (le.ms || !le.k); i++)
        enc(2u + lt_k, 1);
    later(50);
    check("right to the end is AUTO", le.k && !le.ms && on_screen("AUTO"));
    ct_up(BTN_EDIT);
    check("  AUTO is 700 ms at least, not by hand", !delay_reserved(lt_len(m[0])) && line_saved(m[0]) == 700);

    sw = host_drw_switches;
    eng_transport(1);
    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    check("while playing: refused, TIME not turned instead", !le.k && !strcmp(msg_text, "STOP BEFORE EDITING")
          && eng_get_param(m[0], DELAY_P_TIME) == time);
    ct_up(BTN_EDIT);
    check("  nothing loaded", host_drw_switches == sw);
    eng_transport(0);

    for (i = 0; i < 4u && (i >= pages_now()->nrows || line_row(pages_now(), i, m) || row_fixed(pages_now()->mod[i], pages_now()->par[i])); i++)
        ;
    if (i < 4u) {
        uint32_t mod = pages_now()->mod[i], par = pages_now()->par[i];
        int32_t was = eng_get_param(mod, par);
        ct_down(BTN_EDIT);
        enc(2u + i, 1);
        if (eng_get_param(mod, par) == was)
            enc(2u + i, -1);
        ct_up(BTN_EDIT);
        check("another knob turns its own row with EDIT held", eng_get_param(mod, par) != was && host_drw_switches == sw);
    }
}

/* a row that also sets other Delays, one of them named twice, and a parameter that sizes nothing */
static void lt_linked(void)
{
    uint8_t m[LE_MAX], d[2];
    uint32_t p, i, n = 0, len;
    ppage_t row = {0};
    for (p = 0; p < N_PRESETS && n < 2u; p++) {
        if (load_at(p))
            continue;
        for (i = n = 0; i < (uint32_t)eng_nmodules() && n < 2u; i++)
            if (eng_type(i) == T_DELAY)
                d[n++] = (uint8_t)i;
    }
    if (n < 2u) {
        check("a factory patch with two Delays", 0);
        return;
    }
    pv_gen++;
    pages_ensure();
    len = pv_len;
    row.nrows = 1;
    row.mod[0] = d[0];
    row.par[0] = DELAY_P_TIME;
    row.kind = PG_CARD;
    row.rows = (uint16_t)(len - pg_section);
    {
        const uint8_t x[] = {d[0], DELAY_P_TIME | ENG_ROW_MORE, 0, 4, d[1], DELAY_P_TIME, d[1], DELAY_P_LENGTH,
                             d[0], DELAY_P_TIME, d[1], DELAY_P_FB, 0};
        memcpy(pv_bin + len, x, sizeof x);
        pv_len = len + sizeof x;
    }
    check("a row's further delays, each once", line_row(&row, 0, m) == 2u && m[0] == d[0] && m[1] == d[1]);
    row.par[0] = DELAY_P_FB;
    pv_bin[len + 1u] = DELAY_P_FB | ENG_ROW_MORE;
    pg_detail.page = 0;
    check("  also when its own parameter sizes nothing", line_row(&row, 0, m) == 2u && m[0] == d[1] && m[1] == d[0]);
    pg_detail.page = 0;
    pv_len = len;
}

static uint32_t lt_hash(void)                           /* every value the engine has, and the binary */
{
    uint32_t h = 2166136261u, m, j;
    for (m = 0; m < (uint32_t)eng_nmodules(); m++)
        for (j = 0; j < DEFS[eng_type(m)].npar; j++)
            h = fnv_word(h, (uint32_t)eng_get_param(m, j));
    for (j = 0; j < pv_len; j++)
        h = (h ^ pv_bin[j]) * 16777619u;
    return h;
}
/* a factory preset that makes a Delay longer, loaded with that Delay's line trimmed to what it plays now, as a full patch
 * leaves it: refused whole, nothing written; so is a knob turn past the line */
static void lt_trimmed(void)
{
    uint32_t p, d, k, m, was, tried = 0;
    for (p = 0; p < N_PRESETS && !tried; p++) {
        if (load_at(p))
            continue;
        pv_gen++;
        pages_ensure();
        for (d = 0; d < pg_ndev && !tried; d++)
            for (k = 0; k < dp_list(d) && !tried; k++) {
                int32_t before[ENG_MAX_MODULES], need;
                for (m = 0; m < (uint32_t)eng_nmodules(); m++)
                    before[m] = eng_type(m) == T_DELAY ? eng_delay_floor(m) : 0;
                if (dp_load(d, k))
                    continue;
                for (m = 0; m < (uint32_t)eng_nmodules() && !(before[m] && eng_delay_floor(m) > before[m]); m++)
                    ;
                need = m < (uint32_t)eng_nmodules() ? before[m] : 0;
                if (load_at(p))
                    return;
                pv_gen++;
                pages_ensure();
                if (!need)
                    continue;
                tried = 1;
                inst_pool[E.node[m].inst0].s.dly.len = dly_samples((uint32_t)need);
                printf("      (%s, preset %u, a Delay of %d ms)\n", PRESET_LIST[p].name, (unsigned)k, (int)need);
                check("a trimmed Delay", eng_delay_short(m) && eng_delay_max(m) == need);
                was = lt_hash();
                (void)dp_list(d);
                check("  a preset it has no room for is refused, nothing written", dp_load(d, k) && lt_hash() == was);
                check("  and the bar says what to do", !strcmp(msg_text, MSG_DELAY_MAX_M));
                check("  so is SYNC turned on, whose reach moves; MIX still turns", row_room(m, DELAY_P_SYNC, 65536, 0) < 0
                      && !row_room(m, DELAY_P_MIX, 0, 0));
            }
    }
    if (!tried)
        check("a factory preset that makes a Delay longer", 0);
}

/* A third voice fits only by shortening the rack Delay. The same preset turns on SYNC,
 * which needs the full line. Reject both edits, even though each alone would fit. */
static void lt_poly(void)
{
    const uint8_t *targets;
    uint32_t d, voice, mod, n, m, was, events;
    int k;
    ct_reset();
    host_ps_init();
    if (load_legacy("fx-preset-poly"))
        goto missing;
    pv_gen++;
    pages_ensure();
    for (d = 0; d < pg_ndev && dp_fx_mask(d) != 15u; d++)
        ;
    if (d == pg_ndev || !(n = eng_fx_targets(dp_fx_stage(ENG_FX_DELAY), &targets)))
        goto missing;
    for (voice = 0; voice < pg_dev[d].nrows && pg_dev[d].rows[2u * voice + 1u] != (POLY_ROW | ENG_POLY_PARTS); voice++)
        ;
    if (voice == pg_dev[d].nrows)
        goto missing;
    mod = pg_dev[d].rows[2u * voice];
    m = targets[0];
    for (uint32_t i = 0; i < n; i++) {
        m1_patch_param(targets[i], DELAY_P_SYNC, 0);
        m1_patch_param(targets[i], DELAY_P_TIME, 50 * 65536);
    }
    if (poly_row_set(mod, ENG_POLY_PARTS, 2) || !(n = dp_values(d)))
        goto missing;
    pr_vals[voice] = 3 * 65536;
    pr_vals[pg_dev[d].nrows + 13u] = 65536;   /* FXP1: Drive 5, Chorus 4, Delay on, TIME, FB, MIX, SYNC */
    if (ps_put(dp_structure(d), "SYNC", pr_vals, n) || (k = fx_preset_index(d, dp_structure(d), "SYNC")) < 0)
        goto missing;
    arena_size = host_patch_bytes();
    check("three voices shorten the full Delay", !eng_delay_short(m) && !poly_row_set(mod, ENG_POLY_PARTS, 3)
          && eng_delay_short(m) && !poly_row_set(mod, ENG_POLY_PARTS, 2) && !eng_delay_short(m));
    was = lt_hash();
    events = preset_events;
    check("  reject SYNC and restore voices, line, sound and patch without notifying the editor",
          dp_load(d, (uint32_t)k) && !strcmp(msg_text, MSG_DELAY_MAX_M) && poly_value(mod, ENG_POLY_PARTS) == 2
          && !eng_delay_short(m) && lt_hash() == was && preset_events == events);
    arena_size = ENG_ARENA;
    check("  with room the same preset loads", !dp_load(d, (uint32_t)k) && poly_value(mod, ENG_POLY_PARTS) == 3
          && eng_get_param(m, DELAY_P_SYNC) == 65536);
    host_ps_init();
    return;
missing:
    check("a scoped preset with VOICES and a rack Delay", 0);
}

/* Constrain the actual allocator so the delay has to give up both lines. */
static void lt_parked(void)
{
    const uint8_t *t;
    uint32_t e, was;
    if (!ct_fx_load()) {
        check("the FX drawer's fixture", 0);
        return;
    }
    for (e = 0; e < eng_fx_count(); e++)
        if (eng_fx_targets(e, &t) && eng_type(t[0]) == T_DELAY)
            break;
    if (e == eng_fx_count()) {
        check("a Delay in the FX drawer's fixture", 0);
        return;
    }
    pages_focus(pages_dev_of(eng_fx_device(e)), 0);
    fx_sel_switch(e);
    check("an effect switches off", !eng_fx_on(e) && eng_bypass(t[0]));
    uint32_t n = eng_fx_targets(e, &t), room = eng_line_free(), need = 0, next = 0;
    for (unsigned i = 0; i < n; i++) {
        room += eng_line_bytes(t[i]);
        need += eng_line_need(t[i], 53);
        next += eng_line_need(t[i], 54);
    }
    arena_size = ENG_ARENA - room;
    check("without spare bytes the load parks the delay", !eng_load(pv_bin, pv_len) && eng_line_parked(t[0]));
    was = lt_hash();
    fx_sel_switch(e);
    check("  no space: still off, in the patch too", !eng_fx_on(e) && lt_hash() == was && !strcmp(msg_text, MSG_FX_MEMORY));
    arena_size += next - 4;
    eng_transport(1);
    fx_sel_switch(e);
    check("  playing: no reload, transport continues", eng_transport_running() && !eng_fx_on(e) && lt_hash() == was
          && !strcmp(msg_text, "STOP BEFORE EDITING"));
    eng_transport(0);
    int32_t time = eng_get_param(t[0], DELAY_P_TIME);
    fx_sel_switch(e);
    int fitted = eng_fx_on(e) && lt_hash() != was && eng_line_free() == next - 4 - need;
    for (unsigned i = 0; i < n; i++)
        fitted &= !eng_bypass(t[i]) && eng_delay_max(t[i]) == 53 && !delay_reserved(lt_len(t[i]));
    check("  stopped: all sides fit at the longest possible maximum, TIME preserved", fitted
          && eng_get_param(t[0], DELAY_P_TIME) == time && strstr(msg_text, "DELAY MAX "));
    arena_size = ENG_ARENA;
    check("  reload keeps the fitted effect on", !eng_load(pv_bin, pv_len) && eng_fx_on(e) && eng_delay_max(t[0]) == 53);
    fx_sel_switch(e);
    fx_sel_switch(e);
    check("  ordinary switching still works", eng_fx_on(e));
}

/* A patch with a Stereo utility as a device of its own. */
static void lt_stereo(void)
{
    uint8_t m[LE_MAX];
    uint32_t sw = host_drw_switches, was;
    (void)line_row(pages_now(), lt_k, m);
    was = eng_line_bytes(m[0]);
    uint32_t hash = lt_hash();
    arena_size -= eng_line_free();
    check("a larger Stereo Utility that cannot reload leaves the patch intact",
          row_room(m[0], STUTIL_P_DL, 45 * 65536, 0) < 0 && !eng_set_param(m[0], STUTIL_P_DL, 45 * 65536)
          && lt_hash() == hash && !strcmp(msg_text, MSG_FX_MEMORY));
    arena_size = ENG_ARENA;
    eng_set_param(m[0], STUTIL_P_DL, 45 * 65536);
    m1_patch_param(m[0], STUTIL_P_DL, 45 * 65536);
    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    later(50);
    check("a Stereo utility's knob shows what a fit takes, its delay unmoved", le_on() && on_screen("TAKES")
          && eng_get_param(m[0], STUTIL_P_DL) == 45 * 65536 && eng_line_bytes(m[0]) == was);
    ct_up(BTN_EDIT);
    check("  the release fits its lines", host_drw_switches == sw + 1u && eng_line_bytes(m[0]) == eng_line_need(m[0], 0));
    ct_down(BTN_EDIT);
    enc(2u + lt_k, -1);
    ct_up(BTN_EDIT);
    check("  again: nothing to load", host_drw_switches == sw + 1u);
}

int main(void)
{
    host_pt_init();
    cfg.layout = 1;
    if (lt_find(T_DELAY, 1))
        lt_delay();
    else
        check("a factory patch with a Delay's row", 0);
    lt_linked();
    lt_trimmed();
    lt_poly();
    lt_parked();
    if (load_fixture("build/panel-fixtures/stutil.m1p"))
        check("load the Stereo utility fixture", 0);
    else {
        uint8_t m[LE_MAX];
        int found = 0;
        pv_gen++;
        page_show(0);
        pages_ensure();
        for (uint32_t d = 0; d < pg_ndev; d++)
            for (uint32_t g = 0; g < pg_dev[d].npg; g++)
                for (uint32_t k = 0; k < 4u; k++)
                    if (line_row(&pg_page[pg_dev[d].pg0 + g], k, m) && eng_type(m[0]) == T_STUTIL) {
                        lt_k = k;
                        pages_focus(d, g);
                        found = 1;
                    }
        check("Stereo utility delay row", found);
        if (found)
            lt_stereo();
    }
    printf(failed ? "line edit: %d FAILED\n" : "line edit: all passed\n", failed);
    return failed != 0;
}
