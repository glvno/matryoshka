/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* A drum row's feel offset under MODERN (#552; the owner's early snare on GAUZE, 2026-12-14). Part of panel_test.c (its
 * helpers and controls_test.h's). The 909 KIT's SNARE row kept the offset its black key + OCT- gave it under CLASSIC
 * (D-844: the Drum map's off2, -16/24), so after a clear every new snare still played 2/3 of a step early. MODERN keeps
 * the gesture: the row's black key held shows its offset in the held step's bar (held_ui.c hv_make), OCT-/OCT+ move it
 * 1/24 a press as under CLASSIC, the bar showing the new value */

static void row_offset_suite(void)
{
    uint32_t i, map = 0, row = 0, snare = 0, n;
    check("(row offset: the factory 909 KIT, CLASSIC)", ct_load_factory("909 KIT") == 0);
    cfg.layout = 0;
    ct_seq(0, 0, 1);
    n = seq_map() >= 0 ? seq_rl_n : 0u;
    for (i = 0; i < n; i++)
        if (eng_drummap_note(seq_rl_map[i], seq_rl_row[i]) == 55) {   /* (SNARE: GM's 38 moved to the kit's 55) */
            snare = i;
            map = seq_rl_map[i];
            row = seq_rl_row[i];
            break;
        }
    check("(its drum grid has a SNARE row)", i < n);
    ct_key(ct_black((int)snare), 1);
    for (i = 0; i < 16u; i++)
        tap(BTN_OCT_DOWN);
    ct_key(ct_black((int)snare), 0);
    check("CLASSIC: SNARE's key held + OCT- 16 times: SNARE OFFSET -16/24, the Drum map's row -16",
          eng_get_param(map, DRUMMAP_P_OFF1 + row) == -16 * 65536 && strstr(msg_text, "SNARE OFFSET -16/24") != 0);
    cfg.layout = 1;
    later(1500);
    ct_key(ct_black((int)snare), 1);
    later(HL_VIEW_MS + 100u);
    check("MODERN: SNARE's key held: the grid stays, the bar names the row and its offset, feel -16/24 early",
          page == PAGE_SEQ && on_screen("ROW SNARE") && on_screen("feel -16/24 early"));
    tap(BTN_OCT_UP);
    later(100);
    check("  OCT+: -15 (the Drum map's row, and the bar)", eng_get_param(map, DRUMMAP_P_OFF1 + row) == -15 * 65536
          && on_screen("feel -15/24 early"));
    for (i = 0; i < 15u; i++)
        tap(BTN_OCT_UP);
    later(100);
    check("  15 more: 0, the snare on its step again (feel 0 on time)", eng_get_param(map, DRUMMAP_P_OFF1 + row) == 0
          && on_screen("feel 0 on time"));
    tap(BTN_OCT_DOWN);
    later(100);
    check("  OCT-: -1, the page and track as they were", eng_get_param(map, DRUMMAP_P_OFF1 + row) == -65536
          && page == PAGE_SEQ && on_screen("feel -1/24 early"));
    ct_key(ct_black((int)snare), 0);
    eng_set_param(map, DRUMMAP_P_OFF1 + row, 0);
    cfg.layout = 0;
    page_show(0);
    later(300);
}
