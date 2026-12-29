/* SPDX-License-Identifier: GPL-3.0-only */
/* From the held strip through the physical key to the live graph. */
static int fx_fixture(const char *name);

static void play_targets_suite(void)
{
    char label[24];
    cfg.layout = 1;
    if (ct_load_factory("MONOLITH D")) {
        check("MODERN play keys: load Monolith D", 0);
        goto done;
    }
    uint32_t home = pg_cur_dev;
    seq_arm_set(mset_none());
    ct_down(BTN_SEL);
    later(HL_VIEW_MS + 100u);
    int ok = hl_b == HL_SEL && hl_label("alone", 0, 0, 0, label) != KM_NONE && strstr(label, "MONOLITH D")
        && hl_label("alone", 0, 0, 1, label) == KM_NONE;
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    eng_mset_t armed = eng_arm_mask_get();
    ct_key(ct_black(1), 1);
    ct_key(ct_black(1), 0);
    ct_up(BTN_SEL);
    check("SEL gives Monolith one key, not another for its Steps source; the blank key cannot disarm it",
          ok && seq_mod_armed(seq_module()) && mset_eq(armed, eng_arm_mask_get()) && !key_sounding && pg_cur_dev == home);

    ct_down(BTN_ACC);
    later(HL_VIEW_MS + 100u);
    ok = hl_b == HL_FX;
    for (int k = 0; k < 8; k++) {
        if (hl_label("on/off", 0, 0, (uint32_t)k, label) == KM_NONE)
            break;
        ok &= !strstr(label, "MONOLITH D") && !strstr(label, "ARPEGGIATOR") && !strstr(label, "HARMONIZER")
            && mt_play_device(k, 1) != (int)pages_track_device(seq_module());
    }
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    ct_up(BTN_ACC);
    check("FX cannot remove Monolith or its track from the keyboard",
          ok && mset_eq(armed, eng_arm_mask_get()) && pg_cur_dev == home);

    if (!fx_fixture("build/panel-fixtures/play-targets.m1p")) {
        check("MODERN play keys: load two independent instruments", 0);
        goto done;
    }
    home = pg_cur_dev;
    uint32_t other = (uint32_t)mt_play_device(1, 0);
    ct_down(BTN_SEL);
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    ok = other < pg_ndev && other != home && env_armed(home) && !env_armed(other);
    ct_key(ct_black(1), 1);
    ct_key(ct_black(1), 0);
    ct_up(BTN_SEL);
    check("SEL keeps two independent instruments separate even without Steps",
          ok && env_armed(other) && !env_armed(home) && pg_cur_dev == home);

    if (!ct_fx_load()) {
        check("MODERN play keys: load the FX drawer", 0);
        goto done;
    }
    home = pg_cur_dev;
    armed = eng_arm_mask_get();
    ct_down(BTN_ACC);
    later(HL_VIEW_MS + 100u);
    ok = 1;
    for (uint32_t e = 0; e < eng_fx_count(); e++) {
        uint32_t d = pages_dev_of(eng_fx_device(e));
        int k = 0, on = eng_fx_on(e);
        while (k < 8 && mt_play_device(k, 1) != (int)d)
            k++;
        if (k == 8) {
            ok = 0;
            break;
        }
        ct_key(ct_black(k), 1);
        ct_key(ct_black(k), 0);
        ok &= eng_fx_on(e) != on && mt_play_device(k, 1) == (int)d
            && (hl_label("on/off", 0, 0, (uint32_t)k, label) == KM_ON) == !on;
    }
    ct_up(BTN_ACC);
    check("Drawer effects keep distinct keys and live marks through bypass, without moving focus or arming",
          ok && mset_eq(armed, eng_arm_mask_get()) && pg_cur_dev == home && !key_sounding);
done:
    ct_reset();
    cfg.layout = 0;
}
