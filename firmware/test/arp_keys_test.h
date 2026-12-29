/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's ARP panel: each complete status belongs on its physical black key, even across gaps. */
static int arp_key_shows(uint32_t i, const char *label, uint16_t bg)
{
    if (hk_black(i) != bg)
        return 0;
    for (uint32_t j = 0; j < SCR_N; j++) {
        const scr_text_t *t = &scr_text[j];
        if (t->w && t->x >= OVL_SX + KS_WE && t->x + t->w <= 240u
            && t->y == KS_Y0 + KS_AT[i] * KS_P - KS_BT / 2u && !strcmp(t->s, label))
            return 1;
    }
    return 0;
}

static void arp_keys_suite(void)
{
    cfg.layout = 1;
    int ok = ct_performance(HS_DRUM);
    /* ct_seq seeds a hit after opening the grid. Show it before measuring overlay damage. */
    ui_full = 1;
    panel_draw();
    fb_watch_reset();
    ct_down(BTN_ARP);
    later(HL_VIEW_MS + 100u);
    check("ARP: the drum grid stays visible beside the keys, even as the page redraws",
          !fb_changed_in(0, GRID_Y, OVL_SX, GRID_Y + 4u * GRID_RH) && !fb_stale()
          && on_screen_whole("PERFORMANCE") && on_screen_whole("SELECT: INSTRUMENT"));
    check("ARP: the kit's absent harmony and ducking keep their keys, SC OUT fits between them",
          ok && hk_white(0) == P_SAND && arp_key_shows(1, "2 HARM -", P_DIM)
          && arp_key_shows(2, "3 SC OUT OFF", P_NIGHT) && arp_key_shows(3, "4 DUCK -", P_DIM));
    enc(0, 1);
    later(100);
    ct_key(ct_black(3), 1);
    ct_key(ct_black(3), 0);
    check("ARP: SELECT redraws the pad's switches and black key 4 lights DUCK in place",
          arp_key_shows(1, "2 HARM OFF", P_NIGHT) && arp_key_shows(2, "3 SC OUT -", P_DIM)
          && arp_key_shows(3, "4 DUCK ON", help_pct(P_SKY, 75u)));
    ct_up(BTN_ARP);
    check("ARP: release restores the grid and removes both the switches and the knob strip",
          !on_screen("4 DUCK ON") && !on_screen("PERFORMANCE") && !fb_stale());

    ok = !ct_load_factory("SALLEN 20");
    ct_down(BTN_ARP);
    later(HL_VIEW_MS + 100u);
    ok &= arp_key_shows(4, "HOLD SWITCH", P_NIGHT);
    ct_key(ct_black(4), 1);
    ok &= arp_key_shows(4, "SWITCH ON", help_pct(P_SKY, 75u));
    ct_key(ct_black(4), 0);
    check("ARP: releasing black key 5 restores its hold instruction", ok && arp_key_shows(4, "HOLD SWITCH", P_NIGHT));
    ct_up(BTN_ARP);
    ct_reset();
    cfg.layout = 0;
}
