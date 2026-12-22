/* SPDX-License-Identifier: GPL-3.0-only
 * MODERN: ARP borrows the controls, not the page, arming or the step selection. Resolve the instrument's
 * own key chain and drawer, not the first processor of that type in the patch. Included by panel.c. */
enum { PF_ARP, PF_HARM, PF_OUT, PF_DUCK, PF_GATE, PF_COUNT };
static uint8_t perf_dev, perf_target[PF_COUNT]; /* perf_stage: 0 closed, 1 tap pending, 2 redraw, 3 showing */
static uint16_t perf_mask;
static uint32_t perf_keys;

static void perf_select(int32_t step)
{
    uint8_t list[PG_DEVS];
    uint32_t i, d, n = 0, at = 0, best = 0, track = pages_track_device(seq_module());
    eng_mset_t listeners;
    memset(perf_target, 0xff, sizeof perf_target);
    for (d = 0; d < pg_ndev; d++) {
        if (pages_frame(d, 0) || !mset_any(env_listeners(d))) continue;
        uint32_t rank = step ? d == perf_dev : !page && d == pg_cur_dev ? 4u :
            track < pg_ndev && pg_dev[d].track == track ? 3u : env_armed(d) ? 2u : 1u;
        if (rank > best) best = rank, at = n;
        list[n++] = (uint8_t)d;
    }
    if (!n) {
        perf_dev = PG_DEVS;
        return;
    }
    d = perf_dev = list[((int32_t)at + step % (int32_t)n + (int32_t)n) % (int32_t)n];
    listeners = env_listeners(d);
    for (i = 0; i < pg_ndev; i++) {
        int m = pg_dev[i].module;
        if (m < 0) continue;
        int type = eng_type((uint32_t)m);
        if ((type == T_ARP || type == T_HARM) && mset_has(listeners, (uint32_t)m))
            perf_target[type == T_HARM ? PF_HARM : PF_ARP] = (uint8_t)m;
        if (type == T_FM1 && dev_gate_label(i, 0)) perf_target[PF_GATE] = (uint8_t)i;
    }
    if (dev_keys_input(d)) {
        uint32_t f, fp, t, tp, j;
        for (i = 0; i < (uint32_t)eng_ncables(); i++) {
            eng_cable(i, &f, &fp, &t, &tp);
            if (tp != NOUT_I_GATE || fp != DRUMMAP_O_G1 || eng_type(t) != T_NOUT || eng_type(f) != T_DRUMMAP
                || !eng_get_param(t, NOUT_P_SEND) || eng_get_param(t, NOUT_P_CC) != 119 << 16
                || eng_get_param(t, NOUT_P_CHANNEL) != 16 << 16) continue;
            for (j = 0; j < pg_dev[d].nmem && pg_mem(d, j) != f; j++) ;
            if (j < pg_dev[d].nmem || pg_dev[d].module == (int)f) perf_target[PF_OUT] = (uint8_t)t;
        }
    }
    for (i = 0; i < eng_rack_count(); i++) if (eng_rack_owner(i) == pg_dev[d].bin) {
        uint32_t e = eng_rack_first(i);
        for (uint32_t j = 0; j < eng_rack_len(i); j++, e++) {
            const uint8_t *t;
            if (eng_fx_targets(e, &t) && eng_type(*t) == T_DYN && eng_get_param(*t, DYN_P_SIDESRC))
                perf_target[PF_DUCK] = (uint8_t)e;
        }
    }
}

static const char *const perf_label[] = {"ARP", "HARM", "SC OUT", "DUCK"};
static int perf_on(uint32_t k)
{
    uint32_t m = perf_target[k];
    return k == PF_DUCK ? eng_fx_on(m) : k == PF_GATE ? !!dev_gate_bit : !eng_bypass(m);
}

static void perf_switch(uint32_t k, uint32_t key)
{
    if (!perf_stage || k >= PF_COUNT || pal_refuse()) return;
    uint32_t m = perf_target[k];
    if (m == 255u) {
        if (!k) ui_msg("NO ARPEGGIATOR", 1200);
        return;
    }
    if (k == PF_GATE) {
        dev_gate_down(m, key);
        return;
    }
    fx_sel_switch(k == PF_DUCK ? m : FX_SEL_MODULE | m);
    if (!key) ui_msg(perf_on(k) ? "ARP ON" : "ARP OFF", 1000);
    ui_rows();
}

static void perf_knobs(const int32_t *st)
{
    if (!perf_stage) return;
    perf_stage = 2;
    if (st[0]) perf_select(st[0]);
    uint32_t m = perf_target[PF_ARP];
    if (m == 255u || pal_refuse()) return;
    for (uint32_t k = 0; k < 4u; k++) {
        int32_t v;
        if (st[k + 2u] && !param_turn(k, m, k, st[k + 2u], 0, 0, &v)) {
            eng_knob_param(k, m, k, v);
            m1_patch_param(m, k, v);
            m1_param_now(m, k, v);
        }
    }
}

static void perf_text(uint32_t x, uint32_t y, const char *s, uint16_t ink)
{
    text_bc(&FONT_S, x, y, s, ink, C_BG, 240u - x, TA_LEFT);
}

static void perf_draw(void)
{
    static const uint8_t key[] = {1, 3, 5, 8, 10};
    uint32_t lit = 0, dim = 0, m = perf_target[PF_ARP];
    char s[40];
    lcd_fill(0, 0, 240, 240, C_BG);
    perf_text(9, 12, "PERFORMANCE", C_FG);
    if (perf_dev < pg_ndev) caps(s, pg_dev[perf_dev].name, pg_dev[perf_dev].nlen, 16);
    else put0(s, "NO INSTRUMENT");
    perf_text(9, 40, s, P_SKY);
    perf_text(9, 64, "BLACK KEYS", C_DIM);
    for (uint32_t k = 0; k < PF_COUNT; k++) {
        int has = perf_target[k] != 255u, on = has && perf_on(k);
        char *p = put(put_int(s, k + 1u), " ");
        if (k < PF_GATE) put0(p, perf_label[k]);
        else if (has) dev_gate_label(perf_target[k], p);
        else continue;
        if (has) {
            append(s, on ? MSG_ON : k == PF_GATE ? " HOLD" : MSG_OFF);
            if (on) lit |= 1u << key[k]; else dim |= 1u << key[k];
        } else append(s, " -");
        perf_text(9, 86u + k * 21u, s, !has ? C_HINT : on ? P_SKY : C_FG);
    }
    keys_light(lit, 0, dim);
    if (m != 255u) {
        for (uint32_t k = 0; k < 4u; k++) {
            char *p = put(put_int(put(s, "K"), k + 1u), " ");
            put0(p, def_pname(&DEFS[T_ARP], k));
            perf_text(129, 64u + k * 33u, s, C_DIM);
            put_param(s, &DEFS[T_ARP], k, eng_get_param(m, k));
            perf_text(129, 79u + k * 33u, s, C_FG);
        }
    }
    perf_text(9, 201, "SELECT: INSTRUMENT", C_DIM);
    perf_stage = 3;
    leds_panel();
}

static void perf_close(void)
{
    if (perf_stage >= 2u) {
        song_led_ok = 0;
        keys_light(0, 0, 0);
        ui_full = 1;
        hl_due = hl_side;
    }
    perf_stage = 0;
    leds_panel();
}
