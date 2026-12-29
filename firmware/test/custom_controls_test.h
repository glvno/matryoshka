/* SPDX-License-Identifier: GPL-3.0-only */
/* Drive the same physical masks as buttons_poll, including held keys between edges. */
static void custom_edge(uint32_t *scan, unsigned id, int down)
{
    uint32_t bit = 1u << id;
    *scan = down ? *scan | bit : *scan & ~bit;
    panel_held = custom_buttons(*scan);
    panel_edges(down ? custom_buttons(bit) : 0, down ? 0 : custom_buttons(bit));
    later(50);
}
static void custom_tap(uint32_t *scan, unsigned id)
{
    custom_edge(scan, id, 1);
    custom_edge(scan, id, 0);
}

static void custom_controls_suite(void)
{
    uint8_t map[CUSTOM_LEN];
    uint32_t scan = 0;
    for (unsigned base = 0; base < 2; base++) {
        cfg.layout = (uint8_t)base;
        custom_reset(base);
        memcpy(map, custom_map, sizeof map);
        map[23] = (uint8_t)(15u | (base ? CUSTOM_UNDO : CUSTOM_RESIZE));
        check("custom: layout-specific flags and base", custom_valid(map, base) && !custom_valid(map, 1 - base));
        map[23] ^= CUSTOM_UNDO | CUSTOM_RESIZE;
        check("custom: rejects the other layout's shortcut", !custom_valid(map, base));
        map[23] = 64;
        check("custom: rejects reserved shortcuts", !custom_valid(map, base));
        map[23] = 0;
        map[2] = 1;
        check("custom: rejects duplicate buttons", !custom_valid(map, base));
        map[3] = 2; map[4] = 0;
        check("custom: rejects a three-button cycle", !custom_valid(map, base));
        memcpy(map, custom_map, sizeof map);
        map[16] = 7;
        check("custom: rejects an out-of-range knob", !custom_valid(map, base));
        map[16] = 1; map[17] = 2; map[18] = 0;
        check("custom: rejects a three-knob cycle", !custom_valid(map, base));

        if (ct_load("808 KIT")) {
            check("custom: 808 KIT loads", 0);
            break;
        }
        memcpy(map, custom_map, sizeof map);
        map[2 + BTN_ACC] = BTN_GLO; map[2 + BTN_GLO] = BTN_ACC;
        map[2 + BTN_LFO] = base ? BTN_EDIT : BTN_SEQ;
        map[2 + map[2 + BTN_LFO]] = BTN_LFO;
        map[2 + BTN_ENV] = BTN_ARP; map[2 + BTN_ARP] = BTN_ENV;
        map[16] = 2; map[18] = 0;
        map[23] = (uint8_t)(14u | (base ? CUSTOM_UNDO : CUSTOM_RESIZE));
        check("custom: independent swaps on both layouts", custom_valid(map, base));
        custom_apply(map);
        custom_tap(&scan, BTN_ACC);
        check("custom: physical FX opens GLO on the right edge", page == PAGE_MENU && menu_pg == MP_TEMPO && !panel_held);
        enc(2, 1);
        check("custom: K1 -> SELECT -> ALGO moves one menu page", menu_pg == MP_RECORD);
        custom_edge(&scan, BTN_OCT_DOWN, 1);
        enc(2, 1);
        check("custom: a button held skips the menu shortcut, not K1 -> SELECT", menu_pg == MP_NOTES);
        custom_tap(&scan, BTN_OCT_UP);
        custom_edge(&scan, BTN_OCT_DOWN, 0);
        enc(base ? 2 : 1, 1);
        check("custom: the sheet's tab knob uses only the global swap", help_on == HELP_SHEET && help_tab == 1u);
        custom_tap(&scan, BTN_HOME);
        ct_seq(0, 0, 1);
        int before = eng_steps_len((uint32_t)seq_module()), oct = octave;
        uint32_t empty = rs_notes_sig();
        ct_key(ct_white(CT_STEP), 1);
        ct_key(ct_white(CT_STEP), 0);
        uint32_t hit = rs_notes_sig();
        custom_edge(&scan, BTN_LFO, 1);
        custom_tap(&scan, BTN_OCT_UP);
        if (base)
            check("custom: LFO as EDIT + OCT+ undoes a key edit", hit != empty && rs_notes_sig() == empty);
        else
            check("custom: LFO as SEQ + OCT+ halves", eng_steps_len((uint32_t)seq_module()) == before / 2);
        custom_edge(&scan, BTN_LFO, 0);
        later(NUDGE_MS + 100u);
        custom_edge(&scan, BTN_LFO, 1);
        custom_tap(&scan, BTN_OCT_DOWN);
        custom_edge(&scan, BTN_LFO, 0);
        check("custom: opposite shortcut restores the pattern without a page or octave release",
              page == PAGE_SEQ && !panel_held && octave == oct && (base ? rs_notes_sig() == hit : eng_steps_len((uint32_t)seq_module()) == before));
        custom_reset(base);
        if (ct_load("<7PH")) {
            check("custom: two-track patch loads", 0);
            break;
        }
        ct_seq(0, 0, 0);
        custom_apply(map);
        enc(2, 1);
        check("custom: K1 on SEQ moves the MODERN cursor or LEGACY track", base ? sr_k == 1u : seq_trk == 1u);
        if (base) {
            custom_edge(&scan, BTN_ARP, 1);
            ct_key(ct_black(1), 1);
            ct_key(ct_black(1), 0);
            custom_edge(&scan, BTN_ARP, 0);
            check("custom: mapped ENV + black 2 selects track 2 without a release jump",
                  seq_trk == 1u && page == PAGE_SEQ && !panel_held && seq_mod_armed(seq_module()));
        }
        song_prep();
        page_set(PAGE_SONG);
        if (base) {
            song_row = 0;
            enc(1, 1);
            check("custom: ALGO on MODERN SONG chooses a pattern row", song_row == 1u);
        } else {
            song_sel = 0;
            enc(2, 1);
            check("custom: K1 on LEGACY SONG chooses the next song", song_sel == 1u);
        }
        custom_reset(base);
        ct_reset();
    }
    cfg.layout = 0;
    custom_reset(0);
}
