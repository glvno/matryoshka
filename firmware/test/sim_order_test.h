/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN: the page-order study's remedies that existing rulings decide (build/design/triage/sim-order, #2048). Included
 * by panel_test.c after roll_fix_test.h (rf_count, rf_ratchet) */

/* the cancel rule for keys (D-1904, D-1917, D-2011): in step record, a key held while ARP, K1..K4 or OCT is used writes
 * nothing when it is let go, and the cursor stays (the study: a ratchet set, then a held key + ARP, wiped by its release) */
static void key_used_suite(void)
{
    int mod, ok;
    uint32_t k = (uint32_t)CT_STEP, n = ct_white(3), p;
    static const uint32_t none[1];
    cfg.layout = 1;
    if (ct_load("BASIC POLY")) {
        check("MODERN key used: BASIC POLY loads", 0);
        return;
    }
    ct_seq(0, 0, 1);
    mod = seq_module();
    octave = 0;
    p = 53u + n;
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    eng_steps_toggle((uint32_t)mod, k, p, STEP_VEL);
    seq_sync(mod);
    later(100u);
    tap(BTN_REC);
    held_down(BTN_SEL, 50u);
    ct_key(ct_white((int)k), 1);
    ct_key(ct_white((int)k), 0);
    held_up(BTN_SEL);
    later(100u);
    tap(BTN_ARP);
    later(100u);
    ct_key(n, 1);
    tap(BTN_ARP);
    later(100u);
    ct_key(n, 0);
    later(100u);
    check("MODERN step record on the roll: ARP sets x2, then its key held + ARP x3; the key let go writes nothing, the "
          "ratchet stays x3 and the cursor stays (D-1904, D-1917, #2048)",
          sr_on && sr_k == k && rf_count(k) == 1u && rf_ratchet(k, p) == 3u);
    ct_key(n, 1);
    enc(3, -1);
    ct_key(n, 0);
    later(100u);
    check("  a key held + K2, let go: nothing written, the cursor stays", sr_on && sr_k == k && rf_count(k) == 1u
          && rf_ratchet(k, p) == 3u);
    ct_key(n, 1);
    tap(BTN_OCT_UP);
    ct_key(n, 0);
    later(100u);
    ok = sr_on && sr_k == k && rf_count(k) == 1u && rf_ratchet(k, p) == 3u;
    tap(BTN_OCT_DOWN);
    later(100u);
    check("  a key held + OCT, let go: nothing written, the cursor stays", ok && octave == 0);
    ct_key(n, 1);
    ct_key(n, 0);
    later(100u);
    check("  the key tapped alone still writes its note and moves the cursor on", sr_on && sr_k == k + 1u && rf_count(k) == 1u);
    tap(BTN_REC);
    later(NUDGE_MS + 100u);
    cfg.layout = 0;
    ct_reset();
}
