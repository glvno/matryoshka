/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* #333, part of panel_test.c (its helpers and controls_test.h's): one level of undo on the FM-1, SEQ held + GLO. A live
 * take, a step record run or a clear is taken back bit for bit (the notes, patterns and P-locks sections the engine
 * writes), the same gesture redoes it, and the undo goes when its pattern is changed another way or a patch loads */

static uint8_t ud_a[16384], ud_b[16384];
static int ud_mod;
/* the Steps sections as the engine has them now into out: their bytes */
static uint32_t ud_rec(uint8_t *out)
{
    int a, b, c;
    eng_patterns_omit(0);
    a = eng_notes_record(out, 4096);
    b = eng_patterns_record(out + a, 8192);
    c = eng_locks_record(out + a + b, 4096);
    return a < 0 || b < 0 || c < 0 ? 0u : (uint32_t)(a + b + c);
}
static uint32_t ud_len;
static void ud_keep(void) { ud_len = ud_rec(ud_a); }
static int ud_same(void) { uint32_t n = ud_rec(ud_b); return n == ud_len && !memcmp(ud_a, ud_b, n); }
static void ud_press(void)
{
    ct_down(BTN_SEQ);
    tap(BTN_GLO);
    ct_up(BTN_SEQ);
    later(50);
}
/* a live take on the drum grid: two hits of black key 2, and a P-lock as REC + a knob writes one */
static void ud_take(void)
{
    const ppage_t *pg;
    uint16_t l[PG_PAGES];
    int p;
    tap(BTN_PLAY);
    blocks(20);
    tap(BTN_REC);
    blocks(10);
    ct_key(ct_black(1), 1);
    blocks(30);
    ct_key(ct_black(1), 0);
    blocks(30);
    ct_key(ct_black(1), 1);
    blocks(10);
    ct_key(ct_black(1), 0);
    if (seq_lock_pages(l, PG_PAGES) && (pg = &pg_page[l[0]]) && (p = eng_locks_pattern((uint32_t)ud_mod)) >= 0)
        (void)eng_lock_set((uint32_t)ud_mod, (uint32_t)p, 3u, pg->mod[0], pg->par[0], 0, 1234, 1);
    blocks(10);
    tap(BTN_REC);
    tap(BTN_PLAY);
    later(100);
}

static void undo_suite(void)
{
    uint8_t s1[16384];
    uint32_t n1, i, w[250];
    static const uint32_t none[1];
    printf("undo (#333)\n");
    if (ct_load("808 KIT"))
        return;
    ct_seq(0, 0, 0);
    ud_mod = seq_module();
    check("the 808 Kit's drum track on the SEQ page", ud_mod >= 0 && seq_map() >= 0);
    if (ud_mod < 0)
        return;
    ud_press();
    check("nothing done yet: NOTHING TO UNDO", !strcmp(msg_text, MSG_NOTHING_TO_UNDO));

    ud_keep();
    ud_take();
    n1 = ud_rec(s1);
    check("a live take changed the track (notes and a P-lock)", n1 && (n1 != ud_len || memcmp(s1, ud_a, n1)) && !seq_rec);
    ud_press();
    check("SEQ held + GLO: the take undone, bit for bit; the bar says UNDONE", ud_same() && !strcmp(msg_text, MSG_UNDONE));
    check("  GLO opened no menu, SEQ's release no page", page == PAGE_SEQ);
    ud_press();
    check("  again: redone, bit for bit (REDONE)", ud_rec(ud_b) == n1 && !memcmp(ud_b, s1, n1) && !strcmp(msg_text, MSG_REDONE));
    ud_press();
    check("  and again: undone", ud_same() && !strcmp(msg_text, MSG_UNDONE));

    ct_key(ct_white(CT_STEP + 1), 1);                    /* (a step edit on the pattern the undo holds) */
    ct_key(ct_white(CT_STEP + 1), 0);
    later(50);
    ud_press();
    check("a step edit on that pattern after it: the redo is gone (NOTHING TO UNDO)", !strcmp(msg_text, MSG_NOTHING_TO_UNDO));

    ud_keep();
    ct_down(BTN_SEQ);
    tap(BTN_REC);
    tap(BTN_REC);
    ct_up(BTN_SEQ);
    later(50);
    check("SEQ held + REC, REC: the track cleared", eng_pattern_notes((uint32_t)ud_mod, (uint32_t)eng_pattern_playing((uint32_t)ud_mod), &(const uint32_t *){0}) == 0);
    enc(6, 1);                                           /* (another pattern: the undo stays) */
    later(50);
    ud_press();
    i = !strcmp(msg_text, MSG_UNDONE);
    enc(6, -1);
    later(50);
    check("  undone after a pattern switch: the cleared pattern back, bit for bit", i && ud_same());

    ud_keep();
    tap(BTN_REC);                                        /* (stopped: step record from the first step shown) */
    ct_key(ct_black(2), 1);
    ct_key(ct_black(2), 0);
    ct_key(ct_black(3), 1);
    ct_key(ct_black(3), 0);
    tap(BTN_REC);
    later(50);
    check("step record wrote notes", !ud_same() && !sr_on);
    ud_press();
    check("  the run undone, bit for bit", ud_same() && !strcmp(msg_text, MSG_UNDONE));
    help_open(HELP_QUICK);                               /* (the quick start's last row says SEQ + GLO undo, D-247) */
    loop();
    ud_press();
    check("  under the quick start: SEQ closes the card, SEQ + GLO redoes the run", !help_on && !strcmp(msg_text, MSG_REDONE));
    ud_press();
    check("  and undoes it again", ud_same() && !strcmp(msg_text, MSG_UNDONE));

    enc(6, 4);                                           /* (P05, which the track has not got) */
    later(50);
    blocks(5);                                           /* (stopped: the track takes it at once) */
    i = (uint32_t)eng_pattern();
    check("a pattern the track has not got", !eng_pattern_has((uint32_t)ud_mod, i));
    ud_keep();
    ud_take();
    check("  a take there makes it", eng_pattern_has((uint32_t)ud_mod, i));
    ud_press();
    check("  undone: the track has not got it again, bit for bit", !eng_pattern_has((uint32_t)ud_mod, i) && ud_same());
    enc(6, -4);
    later(50);

    for (i = 0; i < 250u; i++)                           /* (the limit: 250 notes do not fit the undo) */
        w[i] = NW(i % 64u, 1u, 36u + i / 64u, STEP_VEL, 0u);
    (void)eng_steps_set_notes((uint32_t)ud_mod, w, 250u);
    seq_sync(ud_mod);
    ct_down(BTN_SEQ);
    tap(BTN_REC);
    tap(BTN_REC);
    ct_up(BTN_SEQ);
    later(50);
    ud_keep();
    ud_press();
    check("a clear of 250 notes: TOO BIG TO UNDO, the track stays cleared", !strcmp(msg_text, MSG_UNDO_TOO_BIG) && ud_same());

    (void)eng_steps_set_notes((uint32_t)ud_mod, none, 0);
    eng_undo_begin(0);
    eng_steps_toggle((uint32_t)ud_mod, 1u, 36u, STEP_VEL);
    eng_undo_end();
    if (ct_load("808 KIT"))
        return;
    ct_seq(0, 0, 0);
    ud_press();
    check("a patch load empties it (NOTHING TO UNDO)", !strcmp(msg_text, MSG_NOTHING_TO_UNDO));
    ct_reset();
}
