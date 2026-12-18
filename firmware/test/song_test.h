/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's SONG page as the owner confirmed it (the SONG grilling, 2026-12-17, build/design/triage/song-page/grill.md;
 * D-1980..D-1988): the grid, the keys alone, PLAY + a key, PRESET, the marks, SAVE's copy, the undo, the header. Each click
 * redraws only what changed, and the screen it leaves is the screen drawn whole. Included by panel_test.c after
 * controls_test.h (ct_enter, ct_key) and held_test.h (held_down, held_snap) */

/* the screen after the last draw against the same screen drawn whole: the pixels that differ */
static uint32_t song_whole_diff(void)
{
    static uint16_t inc[240 * 240];
    uint32_t i, n = 0;
    memcpy(inc, fb, sizeof inc);
    ui_dirty = 2;
    loop();
    for (i = 0; i < 240u * 240u; i++)
        n += inc[i] != fb[i];
    return n;
}
/* the pixels one action sends (its draw), and whether the screen it leaves is the one drawn whole */
static uint32_t song_px;
static int song_partial_ok(void)
{
    song_px = lcd_px;
    return song_whole_diff() == 0u;
}
/* a key tapped alone (or with the buttons held) */
static void song_key_tap(uint32_t n)
{
    lcd_px = 0;
    ct_key(n, 1);
    ct_key(n, 0);
}
/* an empty cell of column i, row r (its colour shows the column's state); a hit's top */
static uint16_t song_cell(uint32_t r, uint32_t i) { return px(seq_grid_x(i) + 5u, GRID_Y + GRID_RH * r + 1u); }
/* no text under the grid (no hint line, no footer: D-1980) */
static int song_no_foot(void)
{
    uint32_t i;
    for (i = 0; i < SCR_N; i++)
        if (scr_text[i].w && scr_text[i].y >= GRID_TICK_Y)
            return 0;
    return 1;
}
/* a dotted mark at x 1 beside row r (the pattern queued): ink dots, ground between */
static int song_dotted(uint32_t r) { return px(1u, GRID_Y + GRID_RH * r + 1u) == C_FG && px(1u, GRID_Y + GRID_RH * r + 2u) == C_BG; }
/* the transport running until the pattern playing is p (at most ~8 s) */
static int song_until(int p)
{
    uint32_t i;
    for (i = 0; i < 3000u && eng_pattern_playing((uint32_t)seq_module()) != p; i++)
        blocks(1);
    loop();
    return eng_pattern_playing((uint32_t)seq_module()) == p;
}

/* key n's LED as STEPS' drum grid lights it (seq_leds): 3 lit, 2 mid, 1 dim, 0 dark (9: two levels at once) */
static uint32_t song_key_lv(uint32_t n)
{
    uint32_t lit = host_led_mask(fm1_led, 14) >> n & 1u, mid = host_led_mask(fm1_led_mid, 14) >> n & 1u,
             dim = host_led_mask(fm1_led_dim, 14) >> n & 1u;
    return lit + mid + dim > 1u ? 9u : lit ? 3u : mid ? 2u : dim;
}
/* every key as STEPS' X0X rules say for SONG (the owner, 2026-12-17): black key b, row b's pattern: lit the cursor's entry's,
 * dim another the song has entries on; white key n, entry n of the 16 on screen: lit when it plays the cursor's entry's
 * pattern, the entry playing the playhead (mid when not lit, else dark); 0 all as said, else the first key that is not + 1 */
static uint32_t song_keys_off(void)
{
    int n = eng_song_len(0), k0 = (int)song_cur & ~15, pos = song_playing(), e = (int)song_cur < n ? eng_song_get(0, song_cur) : -1, k;
    uint32_t lo = song_bank_now(), i, want;
    for (i = 0; i < 27u; i++) {
        int w = seq_white(i), b = seq_black(i), on, has = 0;
        if (b >= 0) {
            for (k = 0; k < n; k++)
                has |= (uint32_t)(eng_song_get(0, (uint32_t)k) & 63) == lo + (uint32_t)b;
            want = b >= (int)ENG_DRUM_ROWS ? 0u : e >= 0 && (uint32_t)(e & 63) == lo + (uint32_t)b ? 3u : has ? 1u : 0u;
        } else {
            k = k0 + w;
            on = e >= 0 && k < n && (eng_song_get(0, (uint32_t)k) & 63) == (e & 63);
            want = on && k != pos ? 3u : !on && k == pos ? 2u : 0u;
        }
        if (song_key_lv(i) != want)
            return i + 1u;
    }
    return 0;
}

/* HOME held + OCT- (undo) or OCT+ (redo) */
static void tap_home_oct(int redo)
{
    held_down(BTN_HOME, 40u);
    tap(redo ? BTN_OCT_UP : BTN_OCT_DOWN);
    held_up(BTN_HOME);
    later(100u);
}

static void song_suite(void)
{
    char m[200], pt[24];
    int e, ok, n0, k;
    uint32_t i;
    head_t h;
    cfg.layout = 1;
    if (!ct_enter(HS_SONG, 0)) {                       /* (<7PH; song 1: P01, P02; the cursor on entry 1) */
        check("MODERN's SONG: the page opens", 0);
        return;
    }
    later(NUDGE_MS + 100u);
    held_snap("song-two");

    /* the body (D-1980): the grid, its knob row K1 PATTERN, K2 SHIFT, K3 TIMES, K4 empty; no hint line, no footer */
    check("MODERN's SONG (D-1980): a row per pattern, a column per entry (entry 1 on P01, entry 2 on P02), the cursor's column "
          "sky; the knob row PATTERN, SHIFT, TIMES and an empty K4; no hint line, no footer",
          song_cell(0, 0) == C_FG && song_cell(1, 1) == C_FG && song_cell(1, 0) == C_CUR && song_cell(0, 1) != C_FG
          && on_screen("PATTERN") && on_screen("SHIFT") && on_screen("TIMES") && !on_screen("PLAYS") && song_no_foot());
    check("  its keys as STEPS' X0X rules (the owner, 2026-12-17): black key 1 (P01, the cursor's entry's) bright, black key 2 "
          "(P02, in the song) dim, the rest dark; white key 1 (an entry on P01) lit, white key 2 dark",
          song_key_lv(ct_black(0)) == 3u && song_key_lv(ct_black(1)) == 1u && song_key_lv(ct_black(2)) == 0u
          && song_key_lv(ct_white(0)) == 3u && song_key_lv(ct_white(1)) == 0u && song_key_lv(ct_white(2)) == 0u
          && !song_keys_off());

    /* the keys alone (D-1982) */
    n0 = eng_song_len(0);
    song_key_tap(ct_white(1));
    ok = song_partial_ok();
    snprintf(m, sizeof m, "  white key 2 alone: the cursor to entry 2, no cue, nothing plays (%u px, the screen as drawn whole)",
             (unsigned)song_px);
    check(m, song_cur == 1u && eng_song_cued() < 0 && ok && song_px < 12000u);
    e = eng_song_get(0, 1);
    song_key_tap(ct_black(2));
    ok = song_partial_ok();
    snprintf(m, sizeof m, "  black key 3 alone: the cursor's entry plays P03, its shift and times kept (%u px)", (unsigned)song_px);
    check(m, (eng_song_get(0, 1) & 63) == 2 && (eng_song_get(0, 1) & ~63) == (e & ~63) && eng_song_len(0) == n0 && ok);
    check("  .. its keys: black key 3 bright, black key 1 dim, black key 2 dark (P02 in no entry now); white key 2 lit, white "
          "key 1 dark (P01 is not the selected row)", song_key_lv(ct_black(2)) == 3u && song_key_lv(ct_black(0)) == 1u
          && song_key_lv(ct_black(1)) == 0u && song_key_lv(ct_white(1)) == 3u && song_key_lv(ct_white(0)) == 0u && !song_keys_off());
    tap_home_oct(0);
    check("  undo (HOME + OCT-) takes the black key back; redo (HOME + OCT+) puts it again (D-1987)", eng_song_get(0, 1) == e
          && (tap_home_oct(1), (eng_song_get(0, 1) & 63) == 2));
    song_key_tap(ct_white(2));                          /* (END) */
    check("  on END no row selected: no black key bright, the rows with entries dim, no white key lit", song_key_lv(ct_black(0)) == 1u
          && song_key_lv(ct_black(2)) == 1u && !(host_led_mask(fm1_led, 14) & 0x7FFFFFFu) && !song_keys_off());
    for (i = 0; i < 4u; i++)
        song_key_tap(ct_black(3));
    e = eng_song_get(0, 2);
    check("  on END black key 4 four times: one entry, P04 four times; END moved on", eng_song_len(0) == n0 + 1 && (e & 63) == 3
          && ENG_SONG_REP((uint32_t)e & 0xFFu) == 4u && song_cur == (uint32_t)eng_song_len(0));
    song_key_tap(ct_black(3));
    song_key_tap(ct_black(4));
    check("  .. once more: P04 4 times then once; another key: a new entry", eng_song_len(0) == n0 + 3
          && (eng_song_get(0, 3) & 0xFF) == 3 && (eng_song_get(0, 4) & 63) == 4);
    tap_home_oct(0);
    check("  undo takes the last added entry back", eng_song_len(0) == n0 + 2);
    held_snap("song-keys");

    /* K1..K3 the cursor's entry, the clicks of a knob on an entry one undo; K4 nothing */
    song_key_tap(ct_white(0));
    e = eng_song_get(0, 0);
    enc(2, 1);
    enc(2, 1);
    enc(2, 1);
    ok = (eng_song_get(0, 0) & 63) == (e & 63) + 3;
    tap_home_oct(0);
    check("  K1 three clicks: three patterns on; one undo takes all three back (one knob, one entry)", ok && eng_song_get(0, 0) == e);
    lcd_px = 0;
    enc(4, 1);
    ok = song_partial_ok();
    snprintf(m, sizeof m, "  K3 one click: 2 times, the hit cut in two (%u px: its cap and its cell)", (unsigned)song_px);
    check(m, ENG_SONG_REP((uint32_t)eng_song_get(0, 0) & 0xFFu) == 2u && ok && song_px < 8000u);
    tap_home_oct(0);
    k = eng_song();
    enc(5, 1);
    check("  K4 turned: the song neither on nor off (no K4 switch, D-1983)", eng_song() == k && !on_screen("SONG PLAYS"));

    /* SAVE + a white key: the cursor's entry copied over entry n, one after the last: added; FX + K1 inserts nothing; SEL
     * + a white key nothing (D-1986) */
    n0 = eng_song_len(0);
    e = eng_song_get(0, 0);
    held_down(BTN_SAVE, 40u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    ct_key(ct_white(n0), 1);
    ct_key(ct_white(n0), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  SAVE + white key 2: entry 1 copied over entry 2; + the key after the last: added", eng_song_get(0, 1) == e
          && eng_song_get(0, n0) == e && eng_song_len(0) == n0 + 1);
    tap_home_oct(0);
    check("  undo takes the copy added back", eng_song_len(0) == n0);
    n0 = eng_song_len(0);
    held_down(BTN_ACC, 40u);
    enc(2, 1);
    held_up(BTN_ACC);
    k = song_cur;
    held_down(BTN_SEL, 40u);
    ct_key(ct_white(2), 1);
    ct_key(ct_white(2), 0);
    held_up(BTN_SEL);
    later(100u);
    check("  FX + K1 inserts no copy; SEL + a white key: the cursor stays", eng_song_len(0) == n0 && song_cur == (uint32_t)k);

    /* PLAY + a white key turns the song on (stopped: the cursor there, PLAY starts from it) (D-1983) */
    eng_song_set(0);
    song_cur = 0;
    ui_dirty = 2;
    later(100u);
    head_layout(&h);
    ok = !strcmp(h.a, "SONG 1 OFF");
    held_down(BTN_PLAY, 40u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    held_up(BTN_PLAY);
    later(100u);
    head_layout(&h);
    check("  stopped, SONG 1 OFF; PLAY + white key 2: the song on (SONG 1), the cursor on entry 2, the transport still stopped",
          ok && eng_song() == 1 && song_cur == 1u && !strcmp(h.a, "SONG 1") && !eng_transport_running());

    /* running: the marks (D-1985) */
    song_cur = 0;
    tap(BTN_PLAY);
    blocks(20);
    song_key_tap(ct_white(2));
    later(100u);
    k = song_playing();
    head_layout(&h);
    check("  playing: the column of the entry playing lit, a coral mark beside its pattern's row, a coral tick under it; its "
          "header dash ivory", k == 0 && song_cell((eng_song_get(0, 0) & 63) == 0 ? 1u : 0u, 0) == C_HINT
          && px(1u, GRID_Y + GRID_RH * (uint32_t)(eng_song_get(0, 0) & 63) + 4u) == C_ACC
          && px(seq_grid_x(0), GRID_TICK_Y) == C_ACC && h.pi == 1u && h.cg == 2u);
    k = song_keys_off();
    check("  .. its keys: the entry playing the playhead, as STEPS' step playing (mid, or dark on an entry lit); the rest as "
          "stopped", !k && song_key_lv(ct_white(0)) == ((eng_song_get(0, 0) ^ eng_song_get(0, 2)) & 63 ? 2u : 0u));
    for (i = 0; i < 3000u && song_playing() == 0; i++)
        blocks(1);
    loop();
    k = song_keys_off();
    snprintf(m, sizeof m, "  .. the next entry playing: the playhead's key moves with it (key %d not as said; 0 all are)", k);
    check(m, song_playing() == 1 && !k);
    held_snap("song-playing");
    held_down(BTN_PLAY, 40u);
    lcd_px = 0;
    ct_key(ct_white(3), 1);
    ct_key(ct_white(3), 0);
    held_up(BTN_PLAY);
    later(HL_VIEW_MS);
    check("  PLAY + white key 4: entry 4 cued, its column in a dotted frame; no NEXT message (D-1985)", eng_song_cued() == 3
          && px(seq_grid_x(3) - 1u, GRID_Y + 1u) == C_FG && !on_screen("NEXT"));
    held_snap("song-cued");
    held_down(BTN_PLAY, 40u);
    ct_key(ct_white(3), 1);
    ct_key(ct_white(3), 0);
    held_up(BTN_PLAY);
    later(HL_VIEW_MS);
    check("  the same again: the cue taken back, its frame gone", eng_song_cued() < 0 && px(seq_grid_x(3) - 1u, GRID_Y + 1u) == C_BG
          && song_whole_diff() == 0u);

    /* PLAY + a black key: its pattern loops from the end of the pass, the song left (D-1983); STEPS says S1 P02>P05 */
    k = eng_pattern_playing((uint32_t)seq_module());
    held_down(BTN_PLAY, 40u);
    ct_key(ct_black(5), 1);
    ct_key(ct_black(5), 0);
    held_up(BTN_PLAY);
    later(HL_VIEW_MS);
    head_layout(&h);
    check("  PLAY + black key 6: SONG 1 OFF at once, P06 queued (a dotted mark beside its row), the pattern playing goes on",
          eng_song() == 0 && eng_pattern_queued((uint32_t)seq_module()) == 5 && !strcmp(h.a, "SONG 1 OFF") && song_dotted(5)
          && eng_pattern_playing((uint32_t)seq_module()) == k && song_whole_diff() == 0u);
    held_snap("song-loop-next");
    tap(BTN_SEQ);
    later(100u);
    head_layout(&h);
    snprintf(m, sizeof m, "  STEPS meanwhile: %s > %s, the pattern not in the header (the owner 2026-12-18)", h.a, h.b);
    check(m, page == PAGE_SEQ && !h.three && !strstr(h.a, "P0") && !strstr(h.b, "P0"));
    held_snap("steps-song-left");
    ok = song_until(5);
    check("  .. at the end of the pass P06 loops", ok && eng_song() == 0);

    /* STEPS (the owner 2026-12-18, idea 4 with PLAY): PRESET loads nothing and says why; PLAY held names the patterns on
     * the black keys, the one playing lit; PLAY + black key n picks pattern n (a song playing: left at the end of the pass),
     * PATTERN 0n NEXT while it waits and PATTERN 0n for a second when it starts; PLAY's release then neither starts nor stops */
    eng_song_set(1);
    for (i = 0; i < 3000u && eng_song_entry((uint32_t)seq_module()) < 0; i++)
        blocks(1);
    later(100u);
    k = eng_pattern_playing((uint32_t)seq_module());
    enc(6, 1);
    later(100u);
    check("  STEPS, the song playing: PRESET one click loads nothing and says only why, NO PRESETS HERE (D-1978); the song "
          "plays on", eng_song() == 1 && eng_pattern_queued((uint32_t)seq_module()) < 0 && !strcmp(msg_text, MSG_NONE_PATCHES_M));
    later(1600u);
    e = k == 2 ? 3 : 2;
    held_down(BTN_PLAY, 40u);
    later(HL_VIEW_MS + 100u);
    {
        char s0[24], s1[24];
        uint32_t on = hl_label("pattern", 0, 0, (uint32_t)k, s0), off = hl_label("pattern", 0, 0, 7u, s1);
        snprintf(pt, sizeof pt, "P%02d", k + 1);
        ok = hl_b == HL_PLAY && on_screen_whole("P01") && on_screen_whole("P08") && on == KM_ON && !strcmp(s0, pt)
             && !strcmp(s1, "P08") && (eng_pattern_has((uint32_t)seq_module(), 7u) || off == KM_OFF) && !msg_until;
    }
    held_snap("steps-play-held");
    ct_key(ct_black(e), 1);
    ct_key(ct_black(e), 0);
    later(100u);
    snprintf(pt, sizeof pt, "PATTERN %02d NEXT", e + 1);
    snprintf(m, sizeof m, "  STEPS, the song playing: PLAY held names the patterns on its keys (P01..P08, P%02d lit); + black "
             "key %d: %s, the song left at the end of the pass", k + 1, e + 1, msg_until ? msg_text : "-");
    check(m, ok && eng_song() == 0 && eng_pattern_queued((uint32_t)seq_module()) == e && msg_until && !strncmp(msg_text, pt, strlen(pt)));
    held_snap("steps-play-pick-next");
    held_up(BTN_PLAY);
    later(100u);
    check("  PLAY let go: the transport runs on", eng_transport_running());
    later(1100u);
    ok = song_until(e);
    snprintf(pt, sizeof pt, "PATTERN %02d", e + 1);
    snprintf(m, sizeof m, "  .. at the end of the pass P%02d plays, and the header says %s for a second", e + 1, msg_until ? msg_text : "-");
    check(m, ok && msg_until && !strcmp(msg_text, pt));
    held_snap("steps-pattern-started");
    later(1100u);
    head_layout(&h);
    check("  .. then the header is the track > the steps on screen again, no pattern", !msg_until && !strcmp(h.b, "1-16")
          && !on_screen("PATTERN 0"));
    tap(BTN_PLAY);
    later(100u);
    held_down(BTN_PLAY, 40u);
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    later(100u);
    ok = eng_pattern_playing((uint32_t)seq_module()) == 0 && eng_pattern() == 0 && msg_until && !strcmp(msg_text, "PATTERN 01");
    held_up(BTN_PLAY);
    later(100u);
    check("  stopped: PLAY + black key 1 picks pattern 1 at once, PATTERN 01 for a second; PLAY's release does not start",
          ok && !eng_transport_running());
    held_down(BTN_PLAY, 40u);
    ct_key(ct_black(9), 1);
    ct_key(ct_black(9), 0);
    later(100u);
    held_up(BTN_PLAY);
    later(1100u);
    check("  PLAY + black key 10 (past the eight on its keys): nothing", eng_pattern() == 0 && !msg_until);
    tap(BTN_PLAY);
    later(100u);

    /* PRESET on SONG: the song (while one plays, that one, from its first entry) (D-1984) */
    eng_song_set(1);
    tap(BTN_SEQ);
    later(100u);
    enc(6, 1);
    check("  SONG, song 1 playing: PRESET one click shows song 2 and it plays (from its first entry at the end of the pass)",
          page == PAGE_SONG && song_sel == 1u && eng_song() == 2);
    enc(6, -1);
    tap(BTN_PLAY);
    later(100u);

    /* ALGO: 16 entries on; the header's three levels (D-1988) */
    while (eng_song_len(0) < 20) {
        (void)eng_song_put(0, (uint32_t)eng_song_len(0), (uint32_t)eng_song_len(0) & 7u, 0);
    }
    song_cur = 2;
    ui_dirty = 2;
    later(100u);
    lcd_px = 0;
    enc(1, 1);
    ok = song_partial_ok();
    head_layout(&h);
    snprintf(m, sizeof m, "  ALGO one click: entries 17-32 (the cursor on 19), the header 17-32, two sky dashes, the second lit "
             "(%u px)", (unsigned)song_px);
    check(m, song_cur == 18u && !strcmp(h.c, "17-32") && h.np == 2u && h.cp == 1u && h.ng == 4u && h.cg == 2u && ok);
    held_snap("song-page2");
    lcd_px = 0;
    enc(0, -1);
    ok = song_partial_ok();
    snprintf(m, sizeof m, "  SELECT one click back: the cursor's column alone and its header dash (%u px)", (unsigned)song_px);
    check(m, song_cur == 17u && ok && song_px < 12000u);
    for (i = 20; i-- > 2u;)
        (void)eng_song_delete(0, i);

    /* the ring's delete and undo */
    song_cur = 0;
    n0 = eng_song_len(0);
    held_down(BTN_REC, 40u);
    ct_key(ct_white(0), 1);
    later(2200u);
    ct_key(ct_white(0), 0);
    held_up(BTN_REC);
    later(100u);
    ok = eng_song_len(0) == n0 - 1;
    tap_home_oct(0);
    check("  REC + white key 1 held 2 s deletes entry 1; undo puts it back (D-1987)", ok && eng_song_len(0) == n0);

    /* TRACKS with one Steps track: ENV on STEPS opens it (D-1981) */
    if (!ct_load("808 KIT")) {
        ct_seq(0, 0, 0);
        tap(BTN_ENV);
        later(100u);
        check("  ENV on STEPS with one Steps track: TRACKS", eng_steps_count() == 1 && page == PAGE_ENV);
        later(1600u);
        enc(6, 1);
        later(100u);
        ok = !strcmp(msg_text, MSG_NONE_PATCHES_M) && eng_pattern() == 0;
        later(1600u);
        held_down(BTN_PLAY, 40u);
        ct_key(ct_black(1), 1);
        ct_key(ct_black(1), 0);
        later(100u);
        held_up(BTN_PLAY);
        later(100u);
        check("  TRACKS as STEPS (proposed): PRESET says NO PRESETS HERE; PLAY + black key 2 picks pattern 2 (PATTERN 02)",
              ok && eng_pattern() == 1 && !strncmp(msg_text, "PATTERN 02", 10) && !eng_transport_running());
    }
    cfg.layout = 0;
    ct_reset();
}
