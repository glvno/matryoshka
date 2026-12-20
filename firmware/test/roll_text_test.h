/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's piano roll and step record, what they say and REC on the roll, from build/design/triage/roll-guide/audit.md
 * (2026-12-19), gaps 4, 5, 7 and 9; K1 and K4 of gap 13. Included by panel_test.c after seq_cursor_test.h */

/* the MODERN STEP RECORD tab's lines as one text (the HELP section's strings, '|' between them) */
static void rt_step_tab(char *out, uint32_t cap)
{
    uint32_t k, n = 0;
    char b[64];
    out[0] = 0;
    for (k = 0; k < CTL_TAB_MAX && CTL_SHEET[1][0][HS_STEP][k] != CTL_END; k++) {
        if (fc_help_str(fc_help(), CTL_SHEET[1][0][HS_STEP][k], 1u, b, sizeof b) < 0)
            continue;
        n += (uint32_t)snprintf(out + n, n < cap ? cap - n : 0, "%s|", b);
    }
}
static void roll_text_suite(void)
{
    char tab[2048];
    int mod;
    uint32_t c0;
    rt_step_tab(tab, sizeof tab);
    check("MODERN's STEP RECORD tab: K1 moves the note, K4 the chance, ARP the ratchet, LFO, SEL the cursor, REC add or take "
          "off; no 'edit, lock it'",
          strstr(tab, "move the note") && strstr(tab, "chance") && strstr(tab, "ratchet") && strstr(tab, "rest") && strstr(tab, "cursor")
          && strstr(tab, "add, take off") && !strstr(tab, "edit, lock it") && !strstr(tab, "take a note off"));
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll text: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 0);
    mod = seq_module();
    held_down(BTN_REC, HL_VIEW_MS + 200u);
    check("MODERN roll: REC held alone shows its layer (WHITE step rec)", seq_map() < 0 && hl_showing(HL_REC) && on_screen("step rec"));
    ct_key(ct_white(10), 1);
    ct_key(ct_white(10), 0);
    held_up(BTN_REC);
    later(100u);
    check("  REC + white key 11: step record from step 11", sr_on && sr_k == 10u);
    later(HL_VIEW_MS + 100u);
    check("  step record: K1's cell says MOVE", on_screen("MOVE"));
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    tap(BTN_REC);                                        /* (step record at the cursor, step 3 has the note) */
    sr_move(mod, (int32_t)CT_STEP - (int32_t)sr_k);
    later(100u);
    c0 = eng_steps_note((uint32_t)mod, (uint32_t)CT_STEP, seq_grid_note(-1, seq_row)) >> 26 & 31u;
    enc(5, -2);
    later(100u);
    enc(5, 1);
    later(100u);
    check("  K4 left lowers the chance (100 % > 90 %), right raises it (95 %)",
          c0 == 0u && (eng_steps_note((uint32_t)mod, (uint32_t)CT_STEP, seq_grid_note(-1, seq_row)) >> 26 & 31u) == 1u);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}
