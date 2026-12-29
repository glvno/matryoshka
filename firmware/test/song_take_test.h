/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's SONG records a take of the patterns played (the owner, 2026-12-18: D-1995, issue #2044): REC stopped starts it
 * after COUNT-IN's bars, running from the end of the pass playing; black keys play the next pattern; each pass that begins
 * is an entry after the last, repeats folded into TIMES; REC again or PLAY ends it; one undo; SONG FULL; the header, the
 * red tick, REC's light. Included by panel_test.c after song_test.h (song_key_tap, song_dotted, song_history) */

/* the engine run, the panel polled as it goes, until n more passes of the longest track have begun (the take's count,
 * eng_song_passes); 0 when they did not within ~40 s */
static int take_run(uint32_t n)
{
    uint32_t want = (eng_song_passes() + n) & 0xFFu, i;
    for (i = 0; i < 16000u && (eng_song_passes() & 0xFFu) != want; i++) {
        blocks(1);
        if (i % 8u == 0u)
            later(3u);
    }
    blocks(4);
    later(20u);
    return (eng_song_passes() & 0xFFu) == want;
}
/* the song is these entries: a pattern byte each (pattern | times' exponent << 6), no shift */
static int take_is(const uint8_t *e, int n)
{
    int k;
    if (eng_song_len(0) != n)
        return 0;
    for (k = 0; k < n; k++)
        if (eng_song_get(0, (uint32_t)k) != e[k])
            return 0;
    return 1;
}
/* the song as text, for the checks' lines: P01x2 P03x4 .. */
static const char *take_text(void)
{
    static char t[400];
    char *p = t;
    int k, e;
    *p = 0;
    for (k = 0; k < eng_song_len(0) && p < t + sizeof t - 16; k++) {
        e = eng_song_get(0, (uint32_t)k);
        p += sprintf(p, "%sP%02dx%u", k ? " " : "", (e & 63) + 1, (unsigned)ENG_SONG_REP((uint32_t)e & 0xFFu));
    }
    return t;
}
/* REC's light */
static int take_rec_lit(void) { return (int)(host_led_mask(fm1_led, 0) >> BTN_REC & 1u); }
/* the tick under column i: its colour */
static uint16_t take_tick(uint32_t i) { return px(seq_grid_x(i) + 1u, GRID_TICK_Y + 1u); }

static void song_take_suite(void)
{
    static const uint8_t A[] = {0x40}, B[] = {0x40, 2}, C[] = {0x40, 0x82}, D[] = {0x40, 0x82, 1},
        E3[] = {0x40, 0x82, 0x41, 1}, F[] = {0x40, 0x82, 0x41, 1, 0xC3}, G[] = {0x40, 0x82, 0x41, 1, 0xC3, 0};
    char m[300];
    head_t h;
    uint32_t i, t, on, off, keep[TRACK_NOTES_MAX];
    int ok, n0, k, e;
    cfg.layout = 1;
    if (!ct_enter(HS_SONG, 0)) {
        check("MODERN's SONG take: the page opens", 0);
        return;
    }
    while (eng_song_len(0) > 0)                         /* (an empty song) */
        (void)eng_song_delete(0, 0);
    for (t = 0; t < (uint32_t)eng_steps_count(); t++) { /* (every track 16 steps, so a pass is a bar; patterns 1..5 copies
                                                         * of its first, so a pattern picked waits for the pass's end) */
        uint32_t mod = (uint32_t)eng_steps_module(t), p;
        const uint32_t *w;
        int nn = eng_pattern_notes(mod, 0, &w);
        eng_set_param(mod, STEPS_P_LEN, 16 << 16);
        memcpy(keep, w, 4u * (uint32_t)(nn < 0 ? 0 : nn));
        for (p = 1; p < 5u; p++)
            if (!eng_pattern_has(mod, p))
                (void)eng_pattern_put_notes(mod, p, keep, (uint32_t)(nn < 0 ? 0 : nn));
    }
    blocks(8);
    song_key_tap(ct_black(0));                          /* (P01 the selected row) */
    song_undo_key = 0;
    ui_dirty = 2;
    later(100u);

    /* stopped: REC counts in (COUNT-IN 1), the transport held; the take starts with it, the selected row's pattern */
    cfg.count_in = 1;
    tap(BTN_REC);
    later(50u);
    head_layout(&h);
    check("SONG take: REC stopped, COUNT-IN 1: it counts in with the transport held, COUNT-IN in the header's message, the "
          "header SONG 1 REC, nothing written yet", !eng_transport_running() && eng_once_state() == 1 && song_rec == 1u
          && msg_until && !strncmp(msg_text, MSG_COUNT_IN, strlen(MSG_COUNT_IN)) && !strncmp(h.b, "SONG 1 REC:", 11) && !h.off
          && eng_song_len(0) == 0);
    on = off = 0;
    for (i = 0; i < 8000u && !eng_transport_running(); i++) {
        blocks(1);
        if (i % 4u == 0u) {
            later(3u);
            if (!eng_transport_running())
                take_rec_lit() ? on++ : off++;
        }
    }
    later(20u);
    snprintf(m, sizeof m, "  REC's light blinks on the count-in's beats (lit %u, dark %u looks); the transport starts after it",
             (unsigned)on, (unsigned)off);
    check(m, on > 0u && off > 0u && eng_transport_running());
    head_layout(&h);
    check("  .. its first pass is the take's first entry, P01 once; SONG 1 REC in the header (under COUNT-IN's message while "
          "it shows, D-1976); the entry has the playhead's lit column and a red tick; REC lit", take_is((const uint8_t[]){0}, 1)
          && song_rec == 3u && !strncmp(h.b, "SONG 1 REC:", 11) && (msg_until || on_screen("SONG 1 REC"))
          && take_tick(0) == C_RED && song_cell(3, 0) != song_cell(3, 1) && take_rec_lit());
    held_snap("song-take-first");
    ok = take_run(1);
    snprintf(m, sizeof m, "  the second pass of P01 folds into the first entry: %s", take_text());
    check(m, ok && take_is(A, 1));

    /* a black key plays the next pattern, from the end of the pass; white keys and PRESET do nothing meanwhile */
    song_key_tap(ct_black(2));
    later(50u);
    check("  black key 3 during the second pass: P03 the selected row, waiting for the end of the pass (its dotted mark); "
          "nothing written", song_row == 2u && eng_pattern_queued((uint32_t)seq_module()) == 2 && song_dotted(2) && take_is(A, 1));
    held_snap("song-take-queued");
    held_key(BTN_PLAY, ct_white(0));
    check("  PLAY + white 1 solos track 1 without cueing an entry or interrupting the take",
          eng_steps_muted(eng_steps_module(1)) && !eng_steps_muted(eng_steps_module(0)) && eng_song_cued() < 0
          && song_rec == 3u && eng_transport_running() && eng_pattern_queued(seq_module()) == 2 && take_is(A, 1));
    held_key(BTN_PLAY, ct_white(0));
    song_key_tap(ct_white(5));
    enc(6, 1);
    held_down(BTN_SEQ, 40u);
    ct_key(ct_black(1), 1);
    ct_key(ct_black(1), 0);
    held_up(BTN_SEQ);
    later(50u);
    check("  white key 6, a PRESET click and SEQ + black key 2 in a take: nothing (the song off, song 1 shown, the transport "
          "running, P03 still next)", take_is(A, 1) && song_sel == 0u && eng_song() == 0 && eng_transport_running() && song_rec == 3u
          && eng_pattern_queued((uint32_t)seq_module()) == 2);
    ok = take_run(1);
    snprintf(m, sizeof m, "  the pass ends: P03 begins and is entry 2, the red tick under it: %s", take_text());
    check(m, ok && take_is(B, 2) && take_tick(1) == C_RED && take_tick(0) != C_RED
          && eng_pattern_playing((uint32_t)seq_module()) == 2);
    ok = take_run(3);
    snprintf(m, sizeof m, "  four passes of P03 fold into one entry of 4X: %s", take_text());
    check(m, ok && take_is(C, 2));
    song_key_tap(ct_black(1));
    ok = take_run(1);
    snprintf(m, sizeof m, "  black key 2, a pass: P02 once: %s", take_text());
    check(m, ok && take_is(D, 3));
    ok = take_run(2);
    snprintf(m, sizeof m, "  three passes of P02: 2X then 1X (an entry says 1, 2, 4 or 8 times): %s", take_text());
    check(m, ok && take_is(E3, 4));
    check("  its keys as STEPS': black key 2 (P02, selected) bright, 1 and 3 dim; white key 3 (P02) lit, white key 4 (P02, "
          "being written) dark, white key 2 (P03) dark", song_key_lv(ct_black(1)) == 3u && song_key_lv(ct_black(0)) == 1u
          && song_key_lv(ct_black(2)) == 1u && song_key_lv(ct_white(2)) == 3u && song_key_lv(ct_white(3)) == 0u
          && song_key_lv(ct_white(1)) == 0u);
    song_key_tap(ct_black(3));
    later(50u);
    check("  black key 4: white key 4 (P02, being written, not the selected row) at the middle level",
          song_key_lv(ct_white(3)) == 2u);
    ok = take_run(1);
    song_key_tap(ct_black(1));                          /* (P02 next, then P04's own key takes the choice back) */
    later(50u);
    k = eng_pattern_queued((uint32_t)seq_module());
    song_key_tap(ct_black(3));
    later(50u);
    check("  P04 playing: black key 2 queues P02, then P04's own key takes the choice back", ok && k == 1
          && eng_pattern_queued((uint32_t)seq_module()) < 0 && song_row == 3u);
    ok = take_run(7);
    snprintf(m, sizeof m, "  eight passes of P04: one entry of 8X: %s", take_text());
    check(m, ok && take_is(F, 5));
    held_snap("song-take-8x");

    /* PLAY ends the take and stops: the song on, its first entry in the dotted frame; one undo takes the whole take */
    tap(BTN_PLAY);
    later(100u);
    head_layout(&h);
    check("  PLAY: the transport stops and the take ends; the song is on (SONG 1), the take's first entry (entry 1) in the "
          "dotted frame, REC dark", !eng_transport_running() && !song_rec && eng_song() == 1 && !strncmp(h.b, "SONG 1:", 7)
          && px(seq_grid_x(0) - 1u, GRID_Y + 1u) == P_SKY && take_tick(0) != C_RED && !take_rec_lit() && take_is(F, 5));
    held_snap("song-take-play-end");
    song_history(0);
    check("  one undo takes the whole take back (an empty song)", eng_song_len(0) == 0);
    song_history(1);
    check("  .. redo brings all of it", take_is(F, 5));

    /* running: REC waits for the end of the pass playing (REC blinks), the song left there with its pattern looping on;
     * the take goes after the last entry, the song's own entries untouched */
    eng_song_set(1);
    tap(BTN_PLAY);
    for (i = 0; i < 3000u && eng_song_entry((uint32_t)seq_module()) < 0; i++)
        blocks(1);
    blocks(40);
    later(20u);
    e = eng_pattern_playing((uint32_t)seq_module());
    tap(BTN_REC);
    later(10u);
    on = off = 0;
    for (i = 0; i < 6u; i++) {
        later(100u);
        take_rec_lit() ? on++ : off++;
    }
    head_layout(&h);
    snprintf(m, sizeof m, "  REC while the song plays (entry 1, P01): the take waits for the end of the pass, REC blinking (lit %u, "
             "dark %u); SONG 1 REC; the song off, nothing written yet", (unsigned)on, (unsigned)off);
    check(m, song_rec == 2u && on && off && !strncmp(h.b, "SONG 1 REC:", 11) && eng_song() == 0 && take_is(F, 5) && e == 0);
    held_snap("song-take-wait");
    ok = take_run(1);
    snprintf(m, sizeof m, "  .. the pass ends: the pattern that played loops on and is entry 6, after the last: %s", take_text());
    check(m, ok && take_is(G, 6) && eng_pattern_playing((uint32_t)seq_module()) == 0 && take_rec_lit() && take_tick(5) == C_RED);
    tap(BTN_REC);
    later(50u);
    head_layout(&h);
    check("  REC again: the take ends, the pattern loops on, the song off (SONG 1 OFF)", !song_rec && eng_transport_running()
          && eng_song() == 0 && !strncmp(h.b, "SONG 1 OFF:", 11) && eng_song_len(0) == 6);
    n0 = eng_song_len(0);
    blocks(400);
    later(20u);
    check("  .. and nothing more is written", eng_song_len(0) == n0);
    tap(BTN_PLAY);
    blocks(4);                                          /* (the engine takes the stop at its next block) */
    later(100u);

    /* REC again in the count-in: called off, nothing written, the transport stopped */
    tap(BTN_REC);
    blocks(4);
    later(50u);
    ok = song_rec == 1u && eng_once_state() == 1 && seq_cin == 3u;
    tap(BTN_REC);
    later(50u);
    blocks(200);
    later(50u);
    check("  REC again in the count-in: the take called off, the transport stays stopped, nothing written", ok && !song_rec
          && !eng_transport_running() && eng_once_state() != 1 && eng_song_len(0) == n0);

    /* a full song: the take ends at 64 entries (SONG FULL); REC on a full song starts none */
    cfg.count_in = 0;
    while (eng_song_len(0) < 63)
        (void)eng_song_put(0, (uint32_t)eng_song_len(0), (uint32_t)eng_song_len(0) & 1u, 0);
    eng_undo_end();
    song_sync();
    song_key_tap(ct_black(4));                          /* (P05: alike with no entry before it) */
    tap(BTN_REC);
    later(50u);
    check("  COUNT-IN off, REC stopped on a 63-entry song: the transport starts at once; P05 is entry 64", eng_transport_running()
          && eng_song_len(0) == 64 && (eng_song_get(0, 63) & 63) == 4 && song_rec == 3u);
    song_key_tap(ct_black(3));
    ok = take_run(1);
    check("  .. the next pass (P04) has no room: the take ends, SONG FULL: 64 ENTRIES, the pattern playing on", ok && !song_rec
          && eng_song_len(0) == 64 && eng_transport_running() && !strcmp(msg_text, "SONG FULL: 64 ENTRIES"));
    tap(BTN_PLAY);
    blocks(4);
    later(1100u);
    tap(BTN_REC);
    later(50u);
    check("  REC on a full song: no take, SONG FULL said", !song_rec && !eng_transport_running() && !strcmp(msg_text, "SONG FULL: 64 ENTRIES"));
    later(1000u);
    cfg.layout = 0;
    ct_reset();
}
