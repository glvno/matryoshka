/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's piano roll and step record, the gaps of build/design/triage/roll-guide/audit.md (2026-12-19) that existing
 * rulings decide. Included by panel_test.c after seq_cursor_test.h (rs_hand, rs_notes_sig) */

/* the notes on step k of the track in view (velocity non-zero: not a condition's or timing's word) */
static uint32_t rf_count(uint32_t k)
{
    const uint32_t *ws;
    int i, n = eng_steps_notes((uint32_t)seq_module(), &ws);
    uint32_t c = 0;
    for (i = 0; i < n; i++)
        c += (ws[i] & 63u) == k && (ws[i] >> 19 & 127u);
    return c;
}
static uint32_t rf_ratchet(uint32_t k, uint32_t note)
{
    uint32_t x = eng_steps_time((uint32_t)seq_module(), k, note);
    return x ? ENG_TIME_RATCHET(x) : 1u;
}
/* the track in view emptied, a two-note chord (p, p + 4) at velocity 100 on step k */
static void rf_chord(uint32_t k, uint32_t p)
{
    int mod = seq_module();
    static const uint32_t none[1];
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    eng_steps_toggle((uint32_t)mod, k, p, STEP_VEL);
    eng_steps_toggle((uint32_t)mod, k, p + 4u, STEP_VEL);
    seq_sync(mod);
    later(100u);
}

/* Gap 3: ARP on the piano roll (a selected step, step record) ratchets the step's notes and never adds a note */
static void roll_arp_suite(void)
{
    int mod;
    uint32_t p, k = (uint32_t)CT_STEP, n0;
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN roll ARP: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = seq_module();
    seq_roll_aim(mod);
    p = seq_grid_note(-1, seq_row);
    rf_chord(k, p);
    rs_hand(k);
    seq_row = (uint8_t)(seq_row > 2u ? seq_row - 2u : seq_row + 2u);   /* (the selected pitch on none of the step's notes) */
    later(100u);
    n0 = rf_count(k);
    tap(BTN_ARP);
    later(100u);
    check("MODERN roll, a step selected, the selected pitch not on it: ARP ratchets both of its notes (2) and adds no note",
          rf_count(k) == n0 && rf_ratchet(k, p) == 2u && rf_ratchet(k, p + 4u) == 2u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    rs_hand(k + 1u);
    tap(BTN_ARP);
    later(100u);
    check("  an empty step selected: ARP adds nothing", rf_count(k + 1u) == 0u);
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    tap(BTN_REC);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SEL);
    seq_row = (uint8_t)(seq_row > 2u ? seq_row - 2u : seq_row + 2u);
    later(100u);
    tap(BTN_ARP);
    later(100u);
    check("MODERN roll, step record on the chord's step, the selected pitch elsewhere: ARP ratchets both notes (3), no stray "
          "note", sr_on && sr_k == k && rf_count(k) == 2u && rf_ratchet(k, p) == 3u && rf_ratchet(k, p + 4u) == 3u);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}
