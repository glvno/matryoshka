/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN's SONG page as the owner confirmed it (the SONG grilling, 2026-12-17, build/design/triage/song-page/grill.md;
 * D-1980..D-1988) and without its cursor (the owner, 2026-12-18, build/design/triage/song-map): the grid, the keys alone as
 * STEPS' (a black key picks the row, a white key switches its entry), an entry held or in hand, the knob row, PLAY + a
 * key, PRESET, OCT, the marks, SAVE's copy, SEQ + REC's clear, the undo, the header. Each click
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
/* PLAY held, black key b (0-based) pressed and let go, PLAY let go */
static void pt_play_black(int b)
{
    held_down(BTN_PLAY, 40u);
    ct_key(ct_black(b), 1);
    ct_key(ct_black(b), 0);
    later(100u);
    held_up(BTN_PLAY);
    blocks(2);                                          /* (stopped: a track that waits takes it at its next block) */
    later(100u);
}
/* STEPS' second section as the header has it now: PATTERN 3: 1-16, or P3: 1-16 where that does not fit beside the track */
static int steps_pat_head(const head_t *h, int pat, const char *range)
{
    char a[32], b[32];
    snprintf(a, sizeof a, "PATTERN %d: %s", pat + 1, range);
    snprintf(b, sizeof b, "P%d: %s", pat + 1, range);
    return !strcmp(h->b, a) || !strcmp(h->b, b);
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
/* every key as STEPS' X0X rules say for SONG (the owner, 2026-12-17 and 2026-12-18): black key b, row b's pattern: lit the
 * selected row, dim another the song has entries on; white key n, entry n of the 16 on screen: lit when it plays the
 * selected row's pattern, the entry playing the playhead (mid when not lit, else dark); 0 all as said, else the first key
 * that is not + 1 */
static uint32_t song_keys_off(void)
{
    int n = eng_song_len(0), k0 = (int)song_pg * 16, pos = song_playing(), k;
    uint32_t lo = song_row & 56u, i, want;
    for (i = 0; i < 27u; i++) {
        int w = seq_white(i), b = seq_black(i), on, has = 0;
        if (b >= 0) {
            for (k = 0; k < n; k++)
                has |= (uint32_t)(eng_song_get(0, (uint32_t)k) & 63) == lo + (uint32_t)b;
            want = b >= (int)ENG_DRUM_ROWS ? 0u : lo + (uint32_t)b == song_row ? 3u : has ? 1u : 0u;
        } else {
            k = k0 + w;
            on = k < n && (uint32_t)(eng_song_get(0, (uint32_t)k) & 63) == song_row;
            want = on && k != pos ? 3u : !on && k == pos ? 2u : 0u;
        }
        if (song_key_lv(i) != want)
            return i + 1u;
    }
    return 0;
}

/* held_snap, and beside it NAME.keys: the 27 keys' lights as song_key_lv reads them (one digit each), for pictures */
static void song_snap(const char *name)
{
    char path[512];
    const char *d = getenv("HELD_SNAP");
    FILE *f;
    uint32_t i;
    held_snap(name);
    if (!d)
        return;
    snprintf(path, sizeof path, "%s/%s.keys", d, name);
    if ((f = fopen(path, "w")) == 0)
        return;
    for (i = 0; i < 27u; i++)
        fputc((int)('0' + song_key_lv(i)), f);
    fclose(f);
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
    if (!ct_enter(HS_SONG, 0)) {                       /* (<7PH; song 1: 16 entries, P01 and P02 in turn) */
        check("MODERN's SONG: the page opens", 0);
        return;
    }
    while (eng_song_len(0) > 0)                         /* (an empty song first) */
        (void)eng_song_delete(0, 0);
    song_last = 0;
    ui_dirty = 2;
    later(NUDGE_MS + 100u);
    head_layout(&h);
    song_snap("song-empty");
    check("MODERN's SONG, an empty song: sixteen empty places, the cursor on the first (D-1998); the header P01 > SONG 1 OFF: "
          "1-16 (a gold dash per row, P01's lit; one sky dash); PATTERN P01, SHIFT 0, TIMES 1X, BARS 0; no hint line, no footer",
          song_cell(3, 0) == C_CUR && song_cell(3, 1) != C_CUR && song_cell(3, 2) != C_CUR && song_cell(3, 1) == song_cell(3, 2)
          && !strcmp(h.a, "P01") && !strcmp(h.b, "SONG 1 OFF: 1-16") && h.nd == 8u && h.cd == 0u && h.ng == 1u && h.cg == 0u
          && on_screen("PATTERN") && on_screen("P01")
          && on_screen("TIMES") && on_screen("BARS") && song_no_foot() && !song_keys_off());

    /* the keys alone, STEPS' drum grid one level up (the owner, 2026-12-18): a white key switches the selected row's entry
     * on its release; past the last entry it adds entries up to it; on an entry of the selected row it deletes it, the later
     * ones closing up; presses one after another are one undo */
    (void)eng_song_put(0, 0, 0, 0);                     /* (P01, P02, P01) */
    (void)eng_song_put(0, 1, 1, 0);
    (void)eng_song_put(0, 2, 0, 0);
    ui_dirty = 2;
    later(100u);
    n0 = eng_song_len(0);
    check("  its keys as STEPS' X0X rules: black key 1 (P01, the selected row) bright, black key 2 (P02, in the song) dim; white "
          "keys 1 and 3 (entries on P01) lit, white key 2 dark", song_key_lv(ct_black(0)) == 3u && song_key_lv(ct_black(1)) == 1u
          && song_key_lv(ct_black(2)) == 0u && song_key_lv(ct_white(0)) == 3u && song_key_lv(ct_white(1)) == 0u
          && song_key_lv(ct_white(2)) == 3u && !song_keys_off());
    e = eng_song_get(0, 1);
    song_key_tap(ct_black(1));
    ok = song_partial_ok();
    head_layout(&h);
    snprintf(m, sizeof m, "  black key 2 alone: P02 the selected row (its name coral, the header's second dash lit), nothing in "
             "the song changed, nothing plays (%u px)", (unsigned)song_px);
    check(m, song_row == 1u && eng_song_len(0) == n0 && eng_song_get(0, 1) == e && h.cd == 1u && ok && !eng_transport_running());
    song_snap("song-row");
    check("  .. its keys: black key 2 bright, black key 1 dim; white key 2 lit, white keys 1 and 3 dark", song_key_lv(ct_black(1)) == 3u
          && song_key_lv(ct_black(0)) == 1u && song_key_lv(ct_white(1)) == 3u && song_key_lv(ct_white(0)) == 0u && !song_keys_off());
    song_key_tap(ct_white(1));
    ok = song_partial_ok();
    check("  white key 2 on an entry of the selected row: deleted, the third closes up (P01, P01)", eng_song_len(0) == n0 - 1
          && (eng_song_get(0, 1) & 63) == 0 && ok);
    song_key_tap(ct_white(4));
    ok = song_partial_ok();
    check("  white key 5, past the last: entries 3 to 5 added, all P02, once, no shift (one press)", eng_song_len(0) == 5
          && eng_song_get(0, 2) == 1 && eng_song_get(0, 3) == 1 && eng_song_get(0, 4) == 1 && ok);
    song_key_tap(ct_white(0));
    check("  white key 1 on an entry of another row: it plays P02, its shift and times kept", eng_song_len(0) == 5
          && (eng_song_get(0, 0) & 63) == 1);
    tap_home_oct(0);
    check("  one undo takes the three presses back together (P01, P02, P01: the close-up guarded, D-1987)", eng_song_len(0) == n0
          && (eng_song_get(0, 0) & 63) == 0 && (eng_song_get(0, 1) & 63) == 1 && (eng_song_get(0, 2) & 63) == 0);
    tap_home_oct(1);
    check("  .. redo puts all three again", eng_song_len(0) == 5 && (eng_song_get(0, 0) & 63) == 1);

    /* the knob row at rest: what a new entry gets (K1 the row, K2 SHIFT, K3 TIMES); K4 turns nothing */
    e = eng_song_get(0, 0);
    enc(4, 1);
    enc(3, 1);
    later(100u);
    ok = eng_song_get(0, 0) == e && eng_song_len(0) == 5 && song_pen == 0x40u && on_screen("+1");
    song_key_tap(ct_white(6));
    check("  nothing in hand, K3 and K2 one click: TIMES 2X, SHIFT +1 on the knob row, the song unchanged; white key 7 then adds "
          "entries 6 and 7 that play twice, shifted +1", ok && eng_song_len(0) == 7 && ENG_SONG_REP((uint32_t)eng_song_get(0, 6) & 0xFFu) == 2u
          && (int8_t)(eng_song_get(0, 6) >> 8) == 1);
    enc(4, -1);
    enc(3, -1);
    enc(2, 1);
    later(100u);
    check("  K1 one click: the selected row P03, the grid's coral name with it", song_row == 2u && on_screen("P03"));
    enc(2, -1);
    k = eng_song();
    enc(5, 1);
    check("  K4 turned: the song neither on nor off (no K4 switch, D-1983)", eng_song() == k && !on_screen("SONG PLAYS"));

    /* a white key held: its entry the knob row's while it is down; a knob turned, its release switches nothing */
    e = eng_song_get(0, 1);
    lcd_px = 0;
    ct_key(ct_white(1), 1);
    later(100u);
    head_layout(&h);
    ok = !strcmp(h.a, "ENTRY 02") && on_screen("ENTRY");
    enc(3, 1);
    ct_key(ct_white(1), 0);
    later(100u);
    check("  white key 2 held: the header ENTRY 02, the knob row its; K2 one click shifts it +1; let go, it is not switched",
          ok && eng_song_len(0) == 7 && (eng_song_get(0, 1) & 0xFF) == (e & 0xFF) && (int8_t)(eng_song_get(0, 1) >> 8) == (int8_t)(e >> 8) + 1);

    /* in hand: SEL + a white key (STEPS' hand, D-1930); K1 moves it, K3 its TIMES, SELECT the next entry, HOME lets go */
    later(1500u);                                       /* (the messages before it gone: the header's first section shows) */
    n0 = eng_song_len(0);
    held_down(BTN_SEL, 40u);
    ct_key(ct_white(2), 1);
    ct_key(ct_white(2), 0);
    held_up(BTN_SEL);
    later(100u);
    head_layout(&h);
    check("  SEL + white key 3: entry 3 in hand (its hit in STEPS' frame), the header ENTRY 03 with a gold dash per entry, the "
          "knob row ENTRY, SHIFT, TIMES, BARS", song_hand == 2 && !strcmp(h.a, "ENTRY 03") && h.nd == (uint8_t)n0 && h.cd == 2u
          && on_screen("ENTRY") && on_screen("BARS") && song_whole_diff() == 0u);
    song_snap("song-hand");
    e = eng_song_get(0, 2);
    k = eng_song_get(0, 3);
    enc(2, 1);
    enc(2, 1);
    head_layout(&h);
    ok = song_hand == 4 && eng_song_get(0, 4) == e && eng_song_get(0, 2) == k && !strcmp(h.a, "ENTRY 05") && eng_song_len(0) == n0;
    tap_home_oct(0);
    check("  K1 two clicks: it moves to entry 5, the two it passed back a place; one undo takes both clicks back", ok
          && eng_song_get(0, 2) == e && eng_song_get(0, 3) == k);
    song_hand = 2;
    ui_dirty = 2;
    later(100u);
    enc(4, 1);
    check("  K3 one click: the entry in hand plays twice as often", ENG_SONG_REP((uint32_t)eng_song_get(0, 2) & 0xFFu)
          == 2u * ENG_SONG_REP((uint32_t)e & 0xFFu) && song_partial_ok());
    enc(0, 1);
    head_layout(&h);
    check("  SELECT one click: the next entry in hand (ENTRY 04)", song_hand == 3 && !strcmp(h.a, "ENTRY 04"));
    tap(BTN_HOME);
    later(100u);
    head_layout(&h);
    check("  HOME: let go, the page stays; the header the selected row and SONG 1 again", song_hand < 0 && page == PAGE_SONG
          && h.a[0] == 'P' && !strncmp(h.b, "SONG 1", 6));
    song_snap("song-keys");

    /* SAVE + a white key: the entry touched last copied over entry n, one after the last: added (D-1986) */
    n0 = eng_song_len(0);
    e = eng_song_get(0, song_last - 1u);
    held_down(BTN_SAVE, 40u);
    ct_key(ct_white(0), 1);
    ct_key(ct_white(0), 0);
    ct_key(ct_white(n0), 1);
    ct_key(ct_white(n0), 0);
    held_up(BTN_SAVE);
    later(100u);
    check("  SAVE + white key 1: the entry touched last copied over entry 1; + the key after the last: added", eng_song_get(0, 0) == e
          && eng_song_get(0, n0) == e && eng_song_len(0) == n0 + 1);
    tap_home_oct(0);
    check("  undo takes the copy added back", eng_song_len(0) == n0);

    /* REC + a white key held 2 s deletes nothing now (the white key's switch replaced it); OCT the next eight rows */
    n0 = eng_song_len(0);
    held_down(BTN_REC, 40u);
    ct_key(ct_white(0), 1);
    later(2200u);
    ct_key(ct_white(0), 0);
    held_up(BTN_REC);
    later(100u);
    ok = eng_song_len(0) == n0 && !seq_rec && !eng_transport_running();
    k = song_row;
    tap(BTN_OCT_UP);
    later(100u);
    check("  REC + white key 1 held 2 s: nothing deleted, nothing records; OCT+: the keys' octave alone, the rows as they were "
          "(D-2000)", ok && song_row == (uint32_t)k && octave == 1 && !on_screen("P09") && !song_keys_off());
    tap(BTN_OCT_DOWN);
    later(100u);
    for (i = 0; i < 8u; i++)
        enc(0, 1);
    later(100u);
    ok = song_row == (uint32_t)k + 8u && on_screen("P09") && on_screen("P16") && !song_keys_off();
    for (i = 0; i < 8u; i++)
        enc(0, -1);
    later(100u);
    check("  OCT-: the octave back; SELECT eight clicks: the next eight rows, P09..P16 (the row eight on); back: P01..P08",
          ok && octave == 0 && song_row == (uint32_t)k && on_screen("P01"));

    /* SEQ + REC twice clears the song; undo brings it back (D-1950, D-1987) */
    n0 = eng_song_len(0);
    held_down(BTN_SEQ, 40u);
    tap(BTN_REC);
    later(100u);
    ok = eng_song_len(0) == n0 && msg_until && !strcmp(msg_text, "CLEAR SONG 1? REC AGAIN");
    tap(BTN_REC);
    later(100u);
    held_up(BTN_SEQ);
    later(100u);
    check("  SEQ held + REC: CLEAR SONG 1? REC AGAIN; REC again: the song is empty", ok && eng_song_len(0) == 0 && page == PAGE_SONG);
    tap_home_oct(0);
    check("  undo brings the song back", eng_song_len(0) == n0);
    while (eng_song_len(0) > 4)                         /* (P01, P02, P03, P04 from here on) */
        (void)eng_song_delete(0, (uint32_t)eng_song_len(0) - 1u);
    for (i = 0; i < 4u; i++)
        (void)eng_song_put(0, i, i, 0);
    ui_dirty = 2;
    later(100u);

    /* PLAY alone on SONG starts the song shown from its first entry, even with SONG 1 OFF; running, it stops. An empty song
     * shown: the pattern, as before. STEPS keeps PLAY the pattern (the owner 2026-12-20, D-2045) */
    if (eng_transport_running()) {
        tap(BTN_PLAY);
        later(100u);
    }
    eng_song_set(0);
    eng_pattern_set(2);                                 /* (P03 picked: song 1 starts with P01) */
    song_cur = 0;
    ui_dirty = 2;
    later(100u);
    head_layout(&h);
    ok = !strcmp(h.b, "SONG 1 OFF: 1-16");
    tap(BTN_PLAY);
    blocks(20);
    later(100u);
    head_layout(&h);
    snprintf(m, sizeof m, "  stopped, SONG 1 OFF: PLAY alone starts song 1 from its first entry (pattern %d, header %s)",
             eng_pattern_playing((uint32_t)seq_module()) + 1, h.b);
    check(m, ok && eng_transport_running() && eng_song() == 1 && eng_song_entry((uint32_t)seq_module()) == 0
          && eng_pattern_playing((uint32_t)seq_module()) == 0 && !strcmp(h.b, "SONG 1: 1-16"));
    tap(BTN_PLAY);
    later(100u);
    check("  PLAY again: stopped, song 1 still on", !eng_transport_running() && eng_song() == 1 && page == PAGE_SONG);
    while (eng_song_len(1) > 0)                         /* (song 2: P02, P01) */
        (void)eng_song_delete(1, 0);
    (void)eng_song_put(1, 0, 1, 0);
    (void)eng_song_put(1, 1, 0, 0);
    enc(6, 1);                                          /* (PRESET: song 2 shown, song 1 still on) */
    later(100u);
    ok = song_sel == 1u && eng_song() == 1;
    tap(BTN_PLAY);
    blocks(20);
    later(100u);
    check("  song 1 on, PRESET shows song 2: PLAY starts song 2 from its first entry (P02), song 2 on", ok && eng_transport_running()
          && eng_song() == 2 && eng_song_entry((uint32_t)seq_module()) == 0 && eng_pattern_playing((uint32_t)seq_module()) == 1);
    tap(BTN_PLAY);
    later(100u);
    for (e = 7; e > 0 && eng_song_len((uint32_t)e) > 0; e--)
        ;
    eng_song_set(1);
    eng_pattern_set(2);
    song_show((uint32_t)e);
    ui_dirty = 2;
    later(100u);
    tap(BTN_PLAY);
    blocks(20);
    later(100u);
    check("  song 1 on, an empty song shown: PLAY loops the pattern picked (P03), no song on", e > 0 && eng_transport_running()
          && eng_song() == 0 && eng_pattern_playing((uint32_t)seq_module()) == 2);
    tap(BTN_PLAY);
    later(100u);
    while (eng_song_len(1) > 0)
        (void)eng_song_delete(1, 0);
    song_show(0);
    tap(BTN_SEQ);                                       /* (STEPS) */
    later(100u);
    tap(BTN_PLAY);
    blocks(20);
    later(100u);
    check("  STEPS, SONG 1 OFF: PLAY loops the pattern picked (P03), the song stays off", page == PAGE_SEQ && eng_transport_running()
          && eng_song() == 0 && eng_pattern_playing((uint32_t)seq_module()) == 2);
    tap(BTN_PLAY);
    later(100u);
    tap(BTN_SEQ);                                       /* (SONG again) */
    later(100u);

    /* PLAY + a white key turns the song on (stopped: its column in the dotted frame, PLAY starts there) (D-1983) */
    eng_song_set(0);
    song_cur = 0;
    ui_dirty = 2;
    later(100u);
    head_layout(&h);
    ok = !strcmp(h.b, "SONG 1 OFF: 1-16");
    held_down(BTN_PLAY, 40u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    held_up(BTN_PLAY);
    later(100u);
    head_layout(&h);
    check("  stopped, SONG 1 OFF; PLAY + white key 2: the song on (SONG 1), entry 2 in the dotted frame, the transport still "
          "stopped", ok && eng_song() == 1 && song_cur == 1u && !strcmp(h.b, "SONG 1: 1-16") && !eng_transport_running()
          && px(seq_grid_x(1) - 1u, GRID_Y + 1u) == P_SKY);
    tap(BTN_PLAY);
    blocks(20);
    loop();
    check("  PLAY: it starts from entry 2, and the start uses the mark up", song_playing() == 1 && song_cur == 0u);
    tap(BTN_PLAY);
    later(100u);

    /* running: the marks (D-1985) */
    tap(BTN_PLAY);
    blocks(20);
    later(100u);
    k = song_playing();
    head_layout(&h);
    check("  playing: the column of the entry playing lit, a coral mark beside its pattern's row, a coral tick under it",
          k == 0 && song_cell((eng_song_get(0, 0) & 63) == 0 ? 1u : 0u, 0) == C_HINT
          && px(1u, GRID_Y + GRID_RH * (uint32_t)(eng_song_get(0, 0) & 63) + 4u) == C_ACC
          && px(seq_grid_x(0), GRID_TICK_Y) == C_ACC && h.cg == 0u);
    k = song_keys_off();
    check("  .. its keys: the entry playing the playhead, as STEPS' step playing (mid, or dark on an entry lit); the rest as "
          "stopped", !k && song_key_lv(ct_white(0)) == ((uint32_t)(eng_song_get(0, 0) & 63) != song_row ? 2u : 0u));
    for (i = 0; i < 3000u && song_playing() == 0; i++)
        blocks(1);
    loop();
    k = song_keys_off();
    snprintf(m, sizeof m, "  .. the next entry playing: the playhead's key moves with it (key %d not as said; 0 all are)", k);
    check(m, song_playing() == 1 && !k);
    song_snap("song-playing");
    held_down(BTN_PLAY, 40u);
    lcd_px = 0;
    ct_key(ct_white(3), 1);
    ct_key(ct_white(3), 0);
    held_up(BTN_PLAY);
    later(HL_VIEW_MS);
    check("  PLAY + white key 4: entry 4 cued, its column in a dotted frame; no NEXT message (D-1985)", eng_song_cued() == 3
          && px(seq_grid_x(3) - 1u, GRID_Y + 1u) == P_SKY && !on_screen("NEXT"));
    song_snap("song-cued");
    held_down(BTN_PLAY, 40u);
    ct_key(ct_white(3), 1);
    ct_key(ct_white(3), 0);
    held_up(BTN_PLAY);
    later(HL_VIEW_MS);
    check("  the same again: the cue taken back, its frame gone", eng_song_cued() < 0 && px(seq_grid_x(3) - 1u, GRID_Y + 1u) == C_BG
          && song_whole_diff() == 0u);

    /* PLAY + black key n: song n, shown and on, from its first entry where the pass ends (SONG 3 NEXT); the key of the song
     * that is on again: the song off, the pattern of the entry playing loops (the owner 2026-12-18, D-1983) */
    while (eng_song_len(2) > 0)
        (void)eng_song_delete(2, 0);
    (void)eng_song_put(2, 0, 5, 0);                     /* (song 3: P06, P07) */
    (void)eng_song_put(2, 1, 6, 0);
    for (e = 7; e > 0 && eng_song_len((uint32_t)e) > 0; e--)
        ;
    held_down(BTN_PLAY, 40u);
    later(HL_VIEW_MS + 100u);
    {
        char s0[24], s1[24], s2[24];
        uint32_t on = hl_label("song", 0, 0, 0, s0), three = hl_label("song", 0, 0, 2, s2), off = hl_label("song", 0, 0, (uint32_t)e, s1);
        ok = hl_b == HL_PLAY && on == KM_ON && !strcmp(s0, "S1") && three == KM_PLAIN && !strcmp(s2, "S3") && e > 0 && off == KM_OFF
             && on_screen_whole("S1") && on_screen_whole("S8");
    }
    held_snap("song-play-held");
    ct_key(ct_black(2), 1);
    ct_key(ct_black(2), 0);
    held_up(BTN_PLAY);
    later(100u);
    head_layout(&h);
    snprintf(m, sizeof m, "  SONG, song 1 playing: PLAY held names the songs (S1 lit, an empty one dim); + black key 3: %s, "
             "song 3 shown and on (%s)", msg_until ? msg_text : "-", h.a);
    check(m, ok && song_sel == 2u && eng_song() == 3 && msg_until && !strcmp(msg_text, "SONG 3 NEXT") && !strcmp(h.b, "SONG 3: 1-16"));
    held_snap("song-pick-next");
    ok = song_until(5);
    check("  .. at the end of the pass song 3 plays from its first entry (P06)", ok && eng_song_entry((uint32_t)seq_module()) == 0);
    later(1100u);
    held_down(BTN_PLAY, 40u);
    ct_key(ct_black(2), 1);
    ct_key(ct_black(2), 0);
    held_up(BTN_PLAY);
    later(HL_VIEW_MS);
    head_layout(&h);
    k = eng_pattern_playing((uint32_t)seq_module());
    check("  PLAY + black key 3 again: SONG 3 OFF, the pattern of the entry playing loops", eng_song() == 0 && eng_pattern() == k
          && !strcmp(h.b, "SONG 3 OFF: 1-16") && song_whole_diff() == 0u);
    for (i = 0; i < 400u; i++)
        blocks(1);
    check("  .. and goes on looping past the pass's end", eng_pattern_playing((uint32_t)seq_module()) == k && eng_song() == 0);
    k = eng_pattern_playing((uint32_t)seq_module());
    held_down(BTN_PLAY, 40u);                           /* (back to song 1, shown; STEPS then) */
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    held_up(BTN_PLAY);
    later(1100u);
    ok = song_sel == 0u && eng_song() == 1;
    held_down(BTN_PLAY, 40u);
    ct_key(ct_black(0), 1);
    ct_key(ct_black(0), 0);
    held_up(BTN_PLAY);
    later(100u);
    check("  PLAY + black key 1: song 1; again: song 1 off", ok && eng_song() == 0 && song_sel == 0u);
    tap(BTN_SEQ);
    later(100u);

    /* STEPS (the owner 2026-12-18, idea 4 with PLAY): PRESET loads nothing and says why; PLAY held names the patterns on
     * the black keys, the one playing lit; PLAY + black key n picks pattern n (a song playing: left at the end of the pass),
     * PATTERN 0n NEXT while it waits and PATTERN 0n for a second when it starts; PLAY's release then neither starts nor stops */
    eng_song_set(1);
    for (i = 0; i < 3000u && eng_song_entry((uint32_t)seq_module()) < 0; i++)
        blocks(1);
    later(100u);
    k = eng_pattern_playing((uint32_t)seq_module());
    n0 = (int)seq_trk;
    enc(6, 1);
    later(100u);
    ok = (int)seq_trk == (n0 + 1) % eng_steps_count() && seq_mod_armed(seq_module());
    enc(6, -1);
    later(100u);
    check("  STEPS, the song playing: PRESET one click shows the next track, armed, and back (D-1997); the song plays on, no "
          "pattern queued", ok && (int)seq_trk == n0 && eng_song() == 1 && eng_pattern_queued((uint32_t)seq_module()) < 0
          && !msg_until);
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
    check("  .. then the header is the track > the pattern in view (the one started) and the steps on screen again",
          !msg_until && steps_pat_head(&h, e, "1-16") && on_screen(h.b));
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

    /* PLAY + black key n on a pattern a track has not got: it starts from the pattern in view, the one its grid shows, not
     * pattern 1, so it doubles as "copy to the next slot" (the owner 2026-12-18, D-1990); a track that has n plays its own;
     * the copy is made by the first edit, the original stays as it was */
    if (eng_steps_count() >= 2) {
        uint32_t keep[TRACK_NOTES_MAX], m0 = (uint32_t)eng_steps_module(0), m1 = (uint32_t)eng_steps_module(1), j;
        const uint32_t *w;
        int n3, n1, l3, lk3, had3 = eng_pattern_has(m0, 2), had1;
        head_t h2;
        char want[32];
        seq_select(0);
        for (j = 4; j < 8u; j++) {                      /* (P05..P08: none on track 1; track 2 gets P05 of its own) */
            eng_pattern_drop(m0, j);
            eng_pattern_drop(m1, j);
        }
        n1 = eng_pattern_notes(m1, 0, &w);
        memcpy(keep, w, 4u * (uint32_t)n1);
        (void)eng_pattern_put_notes(m1, 4, keep, (uint32_t)n1);
        had1 = eng_pattern_has(m1, 4);
        pt_play_black(2);                               /* P03 in view on track 1, with notes P01 has not got and its own
                                                         * length */
        eng_steps_toggle(m0, 5, 50, STEP_VEL);
        (void)eng_pattern_shape(m0, 2, 12, (uint32_t)eng_pattern_rt(m0, 2));
        (void)eng_lock_set(m0, 2, 5, m0, STEPS_P_GATE, 0, 1 << 15, 1);
        n3 = eng_pattern_notes(m0, 2, &w);
        memcpy(keep, w, 4u * (uint32_t)n3);
        l3 = eng_steps_len(m0);
        lk3 = eng_locks_list(m0, 2, 0, 0);
        later(1100u);
        pt_play_black(4);
        snprintf(m, sizeof m, "  stopped, P03 in view, PLAY + black key 5 (track 1 has no P05): %s", msg_until ? msg_text : "-");
        check(m, eng_pattern_playing(m0) == 4 && !eng_pattern_has(m0, 4) && eng_pattern_slice(m0) == 2
              && eng_steps_len(m0) == l3 && l3 == 12 && msg_until && !strcmp(msg_text, "PATTERN 05: COPY OF 03"));
        check("  .. track 2, which has its own P05, plays that", had1 && eng_pattern_playing(m1) == 4 && eng_pattern_slice(m1) == 4);
        later(1100u);
        head_layout(&h2);
        snprintf(want, sizeof want, "1-%d", l3);
        snprintf(m, sizeof m, "  .. the header: %s > %s (the pattern in view and the steps on screen)", h2.a, h2.b);
        check(m, steps_pat_head(&h2, 4, want) && on_screen(h2.b));
        check("  .. the header's whole PATTERN 5: shown where it fits beside the track", !strncmp(h2.b, "PATTERN 5: ", 11));
        eng_steps_mute(m0, 1);
        ui_dirty = 2;
        later(100u);
        head_layout(&h2);
        snprintf(m, sizeof m, "  .. the track muted: MUTED in the band under the grid, the header whole: %s > %s", h2.a, h2.b);
        snprintf(want, sizeof want, "PATTERN 5: 1-%d", l3);
        check(m, strstr(band_text(), "MUTED") && !strstr(h2.a, "MUTED") && !strcmp(h2.b, want) && on_screen(want));
        eng_steps_mute(m0, 0);
        ui_dirty = 2;
        later(100u);
        eng_steps_toggle(m0, 7, 50, STEP_VEL);
        check("  an edit makes P05 from P03 (its notes with the edit, its length and locks), P03 as it was",
              eng_pattern_has(m0, 4) && eng_pattern_notes(m0, 4, &w) == n3 + 1 && eng_steps_len(m0) == 12
              && eng_locks_list(m0, 4, 0, 0) == lk3 && lk3 > 0
              && eng_pattern_notes(m0, 2, &w) == n3 && !memcmp(w, keep, 4u * (uint32_t)n3) && eng_locks_list(m0, 2, 0, 0) == lk3);
        pt_play_black(0);                               /* from P01, as before */
        later(1100u);
        pt_play_black(6);
        snprintf(m, sizeof m, "  P01 in view, PLAY + black key 7: %s, as before", msg_until ? msg_text : "-");
        check(m, eng_pattern_slice(m0) == 0 && msg_until && !strcmp(msg_text, "PATTERN 07: COPY OF 01"));
        later(1100u);
        pt_play_black(2);                               /* running, P03 in view: track 1 takes P06 at once, its pass going on */
        later(1100u);
        tap(BTN_PLAY);
        blocks(40);
        later(100u);
        pt_play_black(5);
        snprintf(m, sizeof m, "  running, P03 in view, PLAY + black key 6: %s, track 1 on it at once (its pass goes on)",
                 msg_until ? msg_text : "-");
        check(m, eng_pattern_playing(m0) == 5 && eng_pattern_queued(m0) < 0 && eng_pattern_slice(m0) == 2
              && !strcmp(msg_text, "PATTERN 06: COPY OF 03") && eng_steps_len(m0) == 12);
        eng_steps_toggle(m0, 9, 50, STEP_VEL);
        check("  .. an edit before the pass ends: in P06, P03 as it was", eng_pattern_has(m0, 5)
              && eng_pattern_notes(m0, 2, &w) == n3 && !memcmp(w, keep, 4u * (uint32_t)n3) && eng_pattern_notes(m0, 5, &w) == n3 + 1);
        tap(BTN_PLAY);
        later(100u);
        pt_play_black(0);
        later(1100u);
        for (j = 4; j < 8u; j++) {
            eng_pattern_drop(m0, j);
            eng_pattern_drop(m1, j);
        }
        if (!had3)
            eng_pattern_drop(m0, 2);
        ui_dirty = 2;
        later(100u);
    }
    tap(BTN_PLAY);
    later(100u);

    /* PRESET on SONG shows the song (D-1997); stopped, PLAY + black key n shows song n, on, and PLAY starts it
     * there; the same key again: the song off, the pattern of the entry PLAY would have started from (the owner
     * 2026-12-18, D-1984) */
    tap(BTN_PLAY);                                      /* (stopped) */
    later(100u);
    eng_song_set(1);
    tap(BTN_SEQ);
    later(100u);
    lcd_px = 0;
    enc(6, 1);
    ok = song_partial_ok();
    head_layout(&h);
    snprintf(m, sizeof m, "  SONG, stopped: PRESET one click shows song 2, not on (%s > %s, %u px); song 1 still on (D-1997)",
             h.a, h.b, (unsigned)song_px);
    check(m, ok && page == PAGE_SONG && song_sel == 1u && eng_song() == 1 && !msg_until && !strcmp(h.b, "SONG 2 OFF: 1-16"));
    enc(6, -1);
    later(100u);
    check("  PRESET back: song 1, on", song_sel == 0u && eng_song() == 1);
    (void)eng_song_put(2, 0, 2, 0);                     /* (song 3: P03, P07 now) */
    pt_play_black(2);
    head_layout(&h);
    check("  stopped, PLAY + black key 3: song 3 shown and on, the transport stopped, no message (the header says it)",
          song_sel == 2u && eng_song() == 3 && !eng_transport_running() && !msg_until && !strcmp(h.b, "SONG 3: 1-16"));
    held_down(BTN_PLAY, 40u);
    ct_key(ct_white(1), 1);
    ct_key(ct_white(1), 0);
    held_up(BTN_PLAY);
    later(100u);
    ok = song_cur == 1u;
    pt_play_black(2);
    head_layout(&h);
    check("  .. entry 2 in the dotted frame, PLAY + black key 3 again: SONG 3 OFF, entry 2's pattern (P07) picked",
          ok && eng_song() == 0 && eng_pattern() == 6 && eng_pattern_playing((uint32_t)seq_module()) == 6 && !strcmp(h.b, "SONG 3 OFF: 1-16"));
    while (eng_song_len(2) > 0)
        (void)eng_song_delete(2, 0);
    pt_play_black(0);

    /* ALGO: the cursor a place a click; past the 16th, 17-32; past one after the last entry, the first (D-1998) */
    while (eng_song_len(0) < 20) {
        (void)eng_song_put(0, (uint32_t)eng_song_len(0), (uint32_t)eng_song_len(0) & 7u, 0);
    }
    song_row = 1;
    song_to(0);
    ui_dirty = 2;
    later(100u);
    lcd_px = 0;
    enc(1, 1);
    ok = song_partial_ok() && song_cx == 1u && song_pg == 0u && song_cell(7, 1) == C_CUR && song_cell(7, 0) != C_CUR;
    snprintf(m, sizeof m, "  ALGO one click: the cursor on place 2, its column alone redrawn (%u px)", (unsigned)song_px);
    check(m, ok && song_px < 3000u);
    for (i = 0; i < 14u; i++)
        enc(1, 1);
    later(100u);
    lcd_px = 0;
    enc(1, 1);
    ok = song_partial_ok();
    head_layout(&h);
    snprintf(m, sizeof m, "  ALGO's 16th click: entries 17-32, the header P02 > SONG 1: 17-32, two sky dashes, the second lit (%u px)",
             (unsigned)song_px);
    check(m, song_cx == 16u && song_pg == 1u && !strcmp(h.b, "SONG 1: 17-32") && h.ng == 2u && h.cg == 1u && ok);
    song_snap("song-page2");
    for (i = 0; i < 5u; i++)
        enc(1, 1);
    later(100u);
    check("  ALGO on: one after the last entry (21), then the first again", song_cx == 0u && song_pg == 0u);
    for (i = 0; i < 16u; i++)
        enc(1, 1);
    later(100u);
    lcd_px = 0;
    enc(0, -1);
    ok = song_partial_ok();
    snprintf(m, sizeof m, "  SELECT one click back: P01 the selected row, its name and the keys (%u px)", (unsigned)song_px);
    check(m, song_row == 0u && ok && song_px < 12000u && !song_keys_off());
    enc(1, -1);
    for (i = 20; i-- > 2u;)
        (void)eng_song_delete(0, i);

    /* TRACKS with one Steps track: ENV on STEPS opens it (D-1981) */
    if (!ct_load("808 KIT")) {
        ct_seq(0, 0, 0);
        tap(BTN_ENV);
        later(100u);
        check("  ENV on STEPS with one Steps track: TRACKS", eng_steps_count() == 1 && page == PAGE_ENV);
        later(1600u);
        enc(6, 1);
        later(100u);
        ok = !strcmp(msg_text, MSG_PATTERNS_M) && eng_pattern() == 0;
        later(1600u);
        held_down(BTN_PLAY, 40u);
        ct_key(ct_black(1), 1);
        ct_key(ct_black(1), 0);
        later(100u);
        held_up(BTN_PLAY);
        later(100u);
        check("  TRACKS as STEPS: PRESET says where patterns are, PATTERNS: HOLD PLAY (#2048); PLAY + black key 2 picks pattern 2 (PATTERN 02)",
              ok && eng_pattern() == 1 && !strncmp(msg_text, "PATTERN 02", 10) && !eng_transport_running());
    }
    cfg.layout = 0;
    ct_reset();
}
