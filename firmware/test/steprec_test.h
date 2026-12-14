/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* #532, part of panel_test.c (its helpers): step record on the SEQ page (D-804..D-808; the owner's REC gestures of
 * 2026-11-02). REC held + a white key starts it on that step, REC tapped while stopped on the first step of the page shown
 * (never where the cursor last was); on the roll SEL held + any key is the pen (nothing written); the
 * keys play and write chords, LFO a rest or a tie, FX the accent, K4 the cursor, black key 10 back, the cursor wraps and
 * pages the view; stopped and running; REC, HOME, SEQ, ALGO end it; PLAY makes it a live take. On <7PH's PATTERN (the
 * roll) and the 808 Kit's DRUMS (a drum grid). PANEL_SNAP_STEPREC / PANEL_SNAP_STEPREC_DRUM write the screens. */

#define K_C4 7u                                         /* note keys (0 = F3): C4 E4 G4 D4 F4 B3 */
#define K_E4 11u
#define K_G4 14u
#define K_D4 9u
#define K_F4 12u
#define K_B3 6u

static uint32_t sr_held;                                /* the keys held, as panel_keys takes them */
static void sr_down(uint32_t n) { sr_held |= 1u << n; panel_keys(sr_held); loop(); }
static void sr_up(uint32_t n) { sr_held &= ~(1u << n); panel_keys(sr_held); loop(); }
static void sr_tap_key(uint32_t n) { sr_down(n); sr_up(n); }
/* REC held, the white key of step k (on the page shown) pressed, REC let go, then the key */
static void sr_begin(int k)
{
    uint32_t n;
    for (n = 0; seq_white(n) != k % 16; n++)
        ;
    panel_held |= 1u << BTN_REC;
    panel_edges(1u << BTN_REC, 0);
    sr_down(n);
    panel_held &= ~(1u << BTN_REC);
    panel_edges(0, 1u << BTN_REC);
    loop();
    sr_up(n);
}
/* the controls sheet's rows of the state now each fit the card (the description from x 124, or after parts that pass
 * it, to 222) */
static const char *sr_rows[HC_ROWS];
static int sheet_fits(void)
{
    uint32_t n = help_rows(0, sr_rows), i, ok = 1;
    for (i = 0; i < n; i++) {
        uint32_t x = help_row(HC_X0, 0, sr_rows[i], HC_AC, 0), dx = x > HC_AC ? x + 2u : HC_AC;
        ok &= dx + text_w(&FONT_S, strchr(sr_rows[i], '~') + 1, -1) <= 222u;
    }
    return (int)ok;
}
/* the track's note of this pitch starting on step k: its length (0 none) and velocity */
static uint32_t sr_len_at(int mod, uint32_t k, uint32_t note)
{
    uint32_t w = eng_steps_note((uint32_t)mod, k, note);
    return w ? ((w >> 6) & 63u) + 1u : 0u;
}
static uint32_t sr_vel_at(int mod, uint32_t k, uint32_t note) { return (eng_steps_note((uint32_t)mod, k, note) >> 19) & 127u; }
static int sr_notes(int mod)
{
    const uint32_t *w;
    return eng_steps_notes((uint32_t)mod, &w);
}
static void sr_empty(int mod)
{
    static const uint32_t none[1];
    (void)eng_steps_set_notes((uint32_t)mod, none, 0);
    seq_sync(mod);
}
/* the grid below the bar = the same drawn whole */
static int sr_whole_same(void)
{
    static uint16_t was[240 * 240];
    uint32_t i, n = 0;
    memcpy(was, fb, sizeof was);
    ui_dirty = 2;
    loop();
    for (i = 240u * BAR_H; i < 240u * 240u; i++)
        n += was[i] != fb[i];
    if (n)
        printf("      (%u pixels differ from a whole draw)\n", (unsigned)n);
    return !n;
}

/* SEL held + key n in step record */
static void sr_sel_key(uint32_t n)
{
    panel_held |= 1u << BTN_SEL;
    panel_edges(1u << BTN_SEL, 0);
    loop();
    sr_tap_key(n);
    panel_held &= ~(1u << BTN_SEL);
    panel_edges(0, 1u << BTN_SEL);
    loop();
    later(200);
}
/* the track's note words now, as their count (into w) */
static int sr_words(int mod, uint32_t *w)
{
    const uint32_t *ws;
    int i, n = eng_steps_notes((uint32_t)mod, &ws);
    for (i = 0; i < n; i++)
        w[i] = ws[i];
    return n;
}
/* a CC sent since mlog entry `from` */
static int sr_cc_since(int from)
{
    int i, cc = 0;
    for (i = from; i < mlen; i++)
        cc |= (mlog[i][0] & 0xF0u) == 0xB0u;
    return cc;
}

/* PANEL_SNAP_STEPEDIT=dir: step editing's screens as dir/NAME.ppm, with the keys' LEDs as dir/NAME.keys (three masks,
 * bit n key n: bright, middle, dim), to look at (#1925) */
static void snap_stepedit(const char *name)
{
    char path[512];
    const char *d = getenv("PANEL_SNAP_STEPEDIT");
    FILE *f;
    if (!d)
        return;
    ui_dirty = 2;
    loop();
    snprintf(path, sizeof path, "%s/%s.ppm", d, name);
    snap_to(path);
    snprintf(path, sizeof path, "%s/%s.keys", d, name);
    if ((f = fopen(path, "w"))) {
        fprintf(f, "%u %u %u\n", (unsigned)host_led_mask(fm1_led, 14), (unsigned)host_led_mask(fm1_led_mid, 14),
                (unsigned)host_led_mask(fm1_led_dim, 14));
        fclose(f);
    }
}
/* step editing on the roll in step record (#1925, D-1577, D-1578; the design page's example): the cursor's step is the
 * held step, its notes on the info line and lit on the keys; SEL + a lit key deletes that note, SEL + an unlit key adds
 * its pitch with the step's longest note's length and velocity; K3 / K2 set the length / velocity of every note on the
 * step and send no CC; the run is one undo */
static void steprec_edit_suite(int pat)
{
    static uint32_t before[TRACK_NOTES_MAX], after[TRACK_NOTES_MAX], now[TRACK_NOTES_MAX];
    static const uint32_t ex[] = {                       /* step 1: C4 E4 G4, 4 steps; step 13: C4 D#4 2 steps, G4 4 at 90 */
        0u | 3u << 6 | 60u << 12 | 100u << 19, 0u | 3u << 6 | 64u << 12 | 100u << 19, 0u | 3u << 6 | 67u << 12 | 100u << 19,
        12u | 1u << 6 | 60u << 12 | 100u << 19, 12u | 1u << 6 | 63u << 12 | 100u << 19, 12u | 3u << 6 | 67u << 12 | 90u << 19,
    };
    uint32_t keys = 1u << K_C4 | 1u << K_E4 | 1u << K_G4, d4s = 10u;   /* (key 10: D#4) */
    int nb, na, i, same, at;
    if (page != PAGE_SEQ)
        page_set(PAGE_SEQ);
    seq_select(1);
    octave = 0;
    (void)eng_steps_set_notes((uint32_t)pat, ex, sizeof ex / sizeof ex[0]);
    (void)eng_steps_time_set((uint32_t)pat, 0, 60, 3, 0);   /* (C4 a ratchet, G4 a condition: the details a delete keeps) */
    (void)eng_steps_cond_set((uint32_t)pat, 0, 67, 4);
    seq_sync(pat);
    nb = sr_words(pat, before);
    sr_begin(0);
    later(1100);
    check("step editing: step record on step 1 of the roll, the info line names its notes, the longest's length and velocity",
          sr_on && sr_k == 0u && !strcmp(seq_grid_text[0], MSG_BAR_STEP "1: C4 E4 G4  " MSG_STEP_LEN "4  " MSG_STEP_VEL "100"));
    check("  the keys of its notes lit at the middle level (not bright), C5 still dim; the hint line SEL+KEY add/del, K2, K3",
          (host_led_mask(fm1_led_mid, 14) & keys) == keys && !(host_led_mask(fm1_led, 14) & keys)
          && (host_led_mask(fm1_led_dim, 14) >> 19 & 1u) && !strcmp(seq_grid_text[2], HINT_STEP_ROLL)
          && text_w(&FONT_S, seq_grid_text[2], -1) <= 228u);
    snap_stepedit("1-step1");

    /* fix A: E4 becomes D#4 by add + delete; C4 and G4 keep their details */
    sr_sel_key(d4s);
    check("SEL + D#4 (unlit): D#4 added on step 1 with the step's length and velocity, the cursor stays, the bar says so",
          sr_len_at(pat, 0, 63) == 4u && sr_vel_at(pat, 0, 63) == 100u && sr_k == 0u && sr_on && page == PAGE_SEQ
          && !strcmp(msg_text, "D#4" MSG_NOTE_ADDED "4") && (host_led_mask(fm1_led_mid, 14) >> d4s & 1u));
    snap_stepedit("2-add-d#4");
    sr_sel_key(K_E4);
    check("SEL + E4 (lit): E4 deleted; C4 keeps its ratchet, G4 its condition, D#4 stays; the bar says E4 DELETED",
          !sr_len_at(pat, 0, 64) && sr_len_at(pat, 0, 60) == 4u && ENG_TIME_RATCHET(eng_steps_time((uint32_t)pat, 0, 60)) == 3u
          && eng_steps_cond((uint32_t)pat, 0, 67) == 4u && sr_len_at(pat, 0, 63) == 4u && sr_k == 0u
          && !strcmp(msg_text, "E4" MSG_NOTE_DELETED) && !(host_led_mask(fm1_led_mid, 14) >> K_E4 & 1u)
          && !strcmp(seq_grid_text[0], MSG_BAR_STEP "1: C4 D#4 G4  " MSG_STEP_LEN "4  " MSG_STEP_VEL "100"));
    snap_stepedit("3-delete-e4");
    check("  drawn in place = drawn whole", sr_whole_same());

    /* fix C: K3 sets every note on step 13 to 2 steps; K2 their velocity; K1..K3 send no CC */
    enc(5, 12);
    later(200);
    check("K4 to step 13: its notes named, the longest (G4, 4 steps, 90) gives LEN and VEL",
          sr_k == 12u && !strcmp(seq_grid_text[0], MSG_BAR_STEP "13: C4 D#4 G4  " MSG_STEP_LEN "4  " MSG_STEP_VEL "90"));
    at = mlen;
    later(500);
    enc(4, -2);
    check("K3 two clicks left: every note on step 13 two steps long, velocities kept, the bar says LEN 2",
          sr_len_at(pat, 12, 60) == 2u && sr_len_at(pat, 12, 63) == 2u && sr_len_at(pat, 12, 67) == 2u
          && sr_vel_at(pat, 12, 60) == 100u && sr_vel_at(pat, 12, 67) == 90u && !strcmp(msg_text, MSG_STEP_LEN "2") && sr_k == 12u);
    snap_stepedit("4-step13-len2");
    later(500);
    enc(3, 1);
    check("K2 one click right: every note on step 13 at the longest's (the first of the equal: C4's) velocity + 1, lengths kept",
          sr_vel_at(pat, 12, 60) == 101u && sr_vel_at(pat, 12, 63) == 101u && sr_vel_at(pat, 12, 67) == 101u
          && sr_len_at(pat, 12, 67) == 2u && !strcmp(msg_text, MSG_STEP_VEL "101"));
    na = sr_words(pat, after);
    later(500);
    enc(2, 1);
    for (i = 0, same = sr_words(pat, now) == na; same && i < na; i++)
        same = after[i] == now[i];
    check("K1 in step record: nothing changes; K1..K3 sent no MIDI CC", same && !sr_cc_since(at));
    later(500);
    enc(4, 40);
    check("  K3 far right: up to the pattern's length, tied across the loop point", sr_len_at(pat, 12, 60) == (uint32_t)seq_len(pat)
          && (eng_steps_note((uint32_t)pat, 12, 60) & ENG_NOTE_WRAP));
    later(500);
    enc(4, -40);
    check("  K3 far left: one step, no longer tied round", sr_len_at(pat, 12, 60) == 1u && !(eng_steps_note((uint32_t)pat, 12, 60) & ENG_NOTE_WRAP));

    /* an empty step: the step record defaults; K2 / K3 do nothing there */
    enc(5, -10);
    later(200);
    check("K4 to step 3 (empty): the info line says EMPTY", sr_k == 2u && !strcmp(seq_grid_text[0], MSG_BAR_STEP "3:" MSG_STEP_EMPTY));
    snap_stepedit("5-empty");
    na = sr_notes(pat);
    enc(4, 1);
    check("  K3 there: nothing", sr_notes(pat) == na && !sr_len_at(pat, 2, 65));
    sr_sel_key(K_F4);
    check("SEL + F4 on the empty step: F4 one step at 100", sr_len_at(pat, 2, 65) == 1u && sr_vel_at(pat, 2, 65) == STEP_VEL
          && !strcmp(msg_text, "F4" MSG_NOTE_ADDED "1"));

    /* a chord held: SEL + a key is only the pen */
    sr_down(K_D4);
    na = sr_notes(pat);
    sr_sel_key(K_B3);
    check("keys of a chord held: SEL + a key writes nothing (the pen)", sr_notes(pat) == na && !sr_len_at(pat, 2, 59));
    sr_up(K_D4);

    /* the run is one undo */
    tap(BTN_REC);
    panel_held |= 1u << BTN_SEQ;
    panel_edges(1u << BTN_SEQ, 0);
    tap(BTN_GLO);
    panel_held &= ~(1u << BTN_SEQ);
    panel_edges(0, 1u << BTN_SEQ);
    loop();
    na = sr_words(pat, after);
    for (i = 0, same = na == nb; same && i < na; i++)
        same = after[i] == before[i];
    check("REC, then SEQ + GLO: one undo takes the whole run back (the adds, the delete, the knobs)", !sr_on && same
          && !strcmp(msg_text, MSG_UNDONE));
    sr_empty(pat);
}

static void steprec_suite(void)
{
    int pat, drums, map;
    uint32_t told, y, cx, cy, bt0;
    uint16_t th0;
    while (page != 0u && trail_n)
        tap(BTN_HOME);
    if (eng_transport_running())
        tap(BTN_PLAY);
    check("(step record: <7PH loads, PATTERN is its melodic track)", !load("<7PH") && eng_steps_count() == 2
          && eng_steps_drummap((uint32_t)eng_steps_module(1)) < 0);
    pv_gen++;
    page = 0;
    trail_n = 0;
    screen_idle();
    octave = 0;
    pat = eng_steps_module(1);
    sr_empty(pat);
    seq_select(1);
    page_set(PAGE_SEQ);
    later(1500);
    sr_held = 0;

    /* REC tapped, stopped: step record on step 1, REC again ends it, the transport stays stopped */
    th0 = thru_head;
    tap(BTN_REC);
    check("REC, stopped, on the SEQ page: step record on step 1, the transport stays stopped, nothing recorded live",
          sr_on && sr_k == 0u && !eng_transport_running() && !seq_rec && thru_head == th0);
    check("  REC's LED lit", host_led_mask(fm1_led, 0) >> BTN_REC & 1u);
    tap(BTN_REC);
    check("REC again: step record ends, the page stays, still stopped", !sr_on && page == PAGE_SEQ && !eng_transport_running()
          && !seq_rec && !(host_led_mask(fm1_led, 0) >> BTN_REC & 1u));

    /* start: REC held + the white key of step 3 */
    told = host_track_told;
    th0 = thru_head;
    sr_begin(2);
    later(1100);
    check("REC held + the white key of step 3: step record on step 3, nothing written or heard, the step not switched",
          sr_on && sr_k == 2u && sr_notes(pat) == 0 && host_track_told == told && seq_held < 0 && thru_head == th0
          && !eng_transport_running() && !seq_rec);
    check("  the bar says STEP 3 first, then the roll's pitches", bar_shows(MSG_BAR_STEP "3/16  PATTERN" MSG_BAR_ARM " G#3-D#4 P01", C_ACC));
    cx = seq_grid_x(2) + 5u;
    cy = GRID_Y + GRID_RH * 1u + GRID_CH - 1u;
    check("  the cursor's column: its empty cells tinted, a sky tick under it; the next column plain",
          px(cx, cy) == C_CUR && px(cx, GRID_CUR_Y) == P_SKY && px(seq_grid_x(3) + 5u, cy) != C_CUR && px(seq_grid_x(3) + 5u, GRID_CUR_Y) == C_BG);
    check("  the hint line: SEL+KEY add/del, K2, K3 (the roll); the track line black key 10", !strcmp(seq_grid_text[2], HINT_STEP_ROLL)
          && text_w(&FONT_S, seq_grid_text[2], -1) <= 228u && strstr(seq_grid_text[1], HINT_ROW_SR_BACK));
    check("  drawn in place = drawn whole", sr_whole_same());

    /* a chord, a tie of only the key still held, a key added after the tie (the issue's example) */
    th0 = thru_head;
    sr_down(K_C4);
    sr_down(K_E4);
    sr_down(K_G4);
    check("C4 E4 G4 held: each sounds through the track, nothing written yet", thru_heard(th0, (uint32_t)pat, 60u)
          && thru_heard(th0, (uint32_t)pat, 64u) && thru_heard(th0, (uint32_t)pat, 67u) && sr_notes(pat) == 0 && sr_k == 2u);
    check("  their LEDs bright", (host_led_mask(fm1_led, 14) & (1u << K_C4 | 1u << K_E4 | 1u << K_G4)) == (1u << K_C4 | 1u << K_E4 | 1u << K_G4));
    sr_up(K_E4);
    sr_up(K_G4);
    check("E4 and G4 let go, C4 held: nothing written, the cursor stays", sr_notes(pat) == 0 && sr_k == 2u);
    bt0 = eng_buttons_get();
    tap(BTN_LFO);
    check("LFO with C4 held: the cursor on step 4, C4 goes on through it, E4 and G4 one step", sr_k == 3u
          && sr_len_at(pat, 2, 60) == 2u && sr_len_at(pat, 2, 64) == 1u && sr_len_at(pat, 2, 67) == 1u);
    check("  LFO's patch job not touched (the patch buttons as they were)", eng_buttons_get() == bt0);
    sr_tap_key(K_D4);
    check("D4 pressed and let go while C4 is held: added on the cursor's step (4), the cursor stays", sr_k == 3u
          && sr_len_at(pat, 3, 62) == 0u);
    told = host_track_told;
    sr_up(K_C4);
    check("C4 let go: the chord written (C4 2 steps, E4 G4 on step 3, D4 on step 4), the cursor on step 5, the editor told",
          sr_k == 4u && sr_notes(pat) == 4 && sr_len_at(pat, 2, 60) == 2u && sr_len_at(pat, 2, 64) == 1u && sr_len_at(pat, 2, 67) == 1u
          && sr_len_at(pat, 3, 62) == 1u && sr_vel_at(pat, 2, 60) == STEP_VEL && host_track_told > told);
    check("  the cursor's tick moved to step 5", px(seq_grid_x(4) + 5u, GRID_CUR_Y) == P_SKY && px(seq_grid_x(2) + 5u, GRID_CUR_Y) == C_BG);

    /* a rest, an accent */
    tap(BTN_LFO);
    check("LFO with no key held: a rest, the cursor on step 6", sr_k == 5u && sr_notes(pat) == 4);
    panel_held |= 1u << BTN_ACC;
    sr_tap_key(K_F4);
    panel_held &= ~(1u << BTN_ACC);
    check("FX held + F4: an accented note (127) on step 6, the cursor on step 7", sr_vel_at(pat, 5, 65) == ACCENT_VEL && sr_k == 6u);

    /* K4: the cursor, nothing written; a step replaced */
    told = host_track_told;
    enc(5, -3);
    check("K4 three clicks left: the cursor on step 4, nothing written", sr_k == 3u && host_track_told == told && sr_notes(pat) == 5);
    sr_tap_key(K_B3);
    check("B3 on step 4: the step replaced (D4 gone), C4's tie through it cut, the cursor on step 5",
          sr_len_at(pat, 3, 59) == 1u && !sr_len_at(pat, 3, 62) && sr_len_at(pat, 2, 60) == 1u && sr_k == 4u);

    /* black key 10: back one, that step cleared */
    th0 = thru_head;
    sr_tap_key(SR_BACK);
    check("black key 10: back to step 4, its B3 cleared, the rest kept; it sounds nothing", sr_k == 3u && !sr_len_at(pat, 3, 59)
          && sr_notes(pat) == 4 && thru_head == th0);
    sr_tap_key(SR_BACK);
    check("black key 10 again: back to step 3, its chord cleared", sr_k == 2u && sr_notes(pat) == 1 && sr_len_at(pat, 5, 65) == 1u);

    /* the octave */
    tap(BTN_OCT_UP);
    check("OCT+ in step record: the keys' octave (the page stays)", octave == 1 && seq_pg == 0u && sr_on);
    sr_tap_key(K_C4);
    check("  C4's key at octave +1 writes C5 on step 3", sr_len_at(pat, 2, 72) == 1u && sr_k == 3u);
    tap(BTN_OCT_DOWN);

    /* SEL held + any key in step record, white or black, jumps the roll to that key's pitch (its fixed page when off
     * screen, D-809), as the pen (the owner on the rig, 2026-11-02), and adds that pitch to the cursor's step or deletes it
     * (D-1577); the cursor stays, and SEL's release opens no SONG page */
    {
        int before = sr_notes(pat);
        uint32_t k0 = sr_k;
        later(1100);
        panel_held |= 1u << BTN_SEL;
        panel_edges(1u << BTN_SEL, 0);
        loop();
        steps_inst((uint32_t)pat)->s.stp.hit = 0;
        sr_tap_key(K_G4);
        later(1100);
        check("SEL held + G4's white key in step record: the view on G4's page (E4-B4), the row G4, heard, G4 added on the cursor's step, the cursor stays",
              sr_on && seq_roll_lo == 64u && seq_grid_note(-1, seq_row) == 67u && steps_inst((uint32_t)pat)->s.stp.hit
              && sr_len_at(pat, k0, 67) == 1u && sr_notes(pat) == before + 1 && sr_k == k0
              && bar_shows(MSG_BAR_STEP "4/16  PATTERN" MSG_BAR_ARM " E4-B4 P01", C_ACC));
        sr_tap_key(K_G4);
        check("  SEL + G4 again (now lit): deleted", sr_notes(pat) == before && !sr_len_at(pat, k0, 67));
        sr_tap_key(1u);                                 /* black key 1: F#3 */
        check("  SEL + black key 1: its own pitch (F#3), not a row; the view on C3-G3, F#3 added", seq_roll_lo == 48u
              && seq_grid_note(-1, seq_row) == 54u && sr_len_at(pat, k0, 54) == 1u && sr_k == k0);
        sr_tap_key(1u);
        sr_tap_key(3u);                                 /* G#3: back on G#3-D#4 */
        sr_tap_key(3u);
        panel_held &= ~(1u << BTN_SEL);
        panel_edges(0, 1u << BTN_SEL);
        loop();
        check("  SEL let go: no SONG page, step record goes on (G#3-D#4 again)", page == PAGE_SEQ && sr_on && seq_roll_lo == 56u
              && sr_notes(pat) == before && sr_k == k0);
        check("  drawn in place = drawn whole", sr_whole_same());
        oct_pair();
        enc(0, 1);
        check("  the step record sheet on the roll: SEL + any key jumps to a pitch; every row fits", help_on && help_state() == HS_STEP
              && help_rows_shown(0) && sheet_fits());
        tap(BTN_HOME);
    }

    /* the wrap at the pattern's end, a tie there, then a longer pattern: the view pages with the cursor */
    {
        int32_t len = seq_len(pat);
        enc(5, (int32_t)(len - 1) - (int32_t)sr_k);
        check("K4 to the last step", (int32_t)sr_k == len - 1);
        sr_tap_key(K_E4);
        later(1100);
        check("a note on the last step: the cursor wraps to step 1, the bar says STEP 1; E4 was off the view, which moved to its page (#582)",
              sr_len_at(pat, (uint32_t)len - 1u, 64) == 1u && sr_k == 0u && seq_roll_lo == 64u
              && bar_shows(MSG_BAR_STEP "1/16  PATTERN" MSG_BAR_ARM " E4-B4 P01", C_ACC));
        enc(5, -1);
        sr_down(K_G4);
        tap(BTN_LFO);
        check("keys held + LFO on the last step: the tie goes on across the loop point (D-807 amended), G4 two steps tied round, the cursor on step 1, still held",
              sr_len_at(pat, (uint32_t)len - 1u, 67) == 2u && (eng_steps_note((uint32_t)pat, (uint32_t)len - 1u, 67) & ENG_NOTE_WRAP)
              && !eng_note_drone(eng_steps_note((uint32_t)pat, (uint32_t)len - 1u, 67)) && sr_k == 0u && sr_keys);
        sr_up(K_G4);
        check("  G4 let go then: written so, the cursor on step 2", sr_k == 1u && sr_len_at(pat, (uint32_t)len - 1u, 67) == 2u
              && (eng_steps_note((uint32_t)pat, (uint32_t)len - 1u, 67) & ENG_NOTE_WRAP));
        sr_down(K_E4);
        sr_down(K_G4);
        for (y = 0; y < (uint32_t)len - 1u; y++)
            tap(BTN_LFO);
        check("a chord on step 2 tied on round the loop to step 1: the whole pattern, tied across the loop point, not a drone yet, still held",
              sr_k == 0u && sr_keys && sr_len_at(pat, 1, 64) == (uint32_t)len && (eng_steps_note((uint32_t)pat, 1, 64) & ENG_NOTE_WRAP)
              && !eng_note_drone(eng_steps_note((uint32_t)pat, 1, 64)) && !sr_len_at(pat, (uint32_t)len - 1u, 67));
        tap(BTN_LFO);
        check("  LFO once more, the tie round onto the chord's own step: both notes drones (DRONE), the chord written, the cursor on step 2",
              eng_note_drone(eng_steps_note((uint32_t)pat, 1, 64)) && eng_note_drone(eng_steps_note((uint32_t)pat, 1, 67))
              && sr_notes(pat) == 2 && sr_k == 1u && !sr_keys && !strcmp(msg_text, MSG_DRONE));
        sr_up(K_E4);
        sr_up(K_G4);
        check("  the keys let go then: nothing more (the drones stay, the cursor stays on step 2)", sr_k == 1u && sr_notes(pat) == 2
              && eng_note_drone(eng_steps_note((uint32_t)pat, 1, 64)) && eng_note_drone(eng_steps_note((uint32_t)pat, 1, 67)));
        check("  drawn in place = drawn whole", sr_whole_same());
        enc(5, -1);
        eng_set_param((uint32_t)pat, STEPS_P_LEN, 32 << 16);
        loop();
        enc(5, 17);
        later(1100);
        check("a 32-step track: K4 to step 18, the view shows steps 17-32", seq_len(pat) == 32 && sr_k == 17u && seq_pg == 1u
              && px(seq_grid_x(1) + 5u, GRID_CUR_Y) == P_SKY && bar_shows(MSG_BAR_STEP "18/32  PATTERN" MSG_BAR_ARM " E4-B4 P01", C_ACC));
        enc(5, -2);
        check("  K4 back to step 16: the view shows steps 1-16", sr_k == 15u && seq_pg == 0u && px(seq_grid_x(15) + 5u, GRID_CUR_Y) == P_SKY);
        check("  drawn in place = drawn whole", sr_whole_same());
        eng_set_param((uint32_t)pat, STEPS_P_LEN, len << 16);
        enc(5, 1);
        loop();
        check("  the 16-step track again: the cursor wrapped to step 1", sr_k == 0u && seq_pg == 0u);
    }

    /* while the transport plays (PLAY first, then REC held + a white key): the cursor is not the playhead */
    tap(BTN_HOME);
    tap(BTN_PLAY);
    blocks(200);
    loop();
    sr_begin(0);
    sr_tap_key(K_D4);
    check("running: D4 written on the cursor's step (1), wherever the playhead is", eng_transport_running() && sr_on
          && sr_len_at(pat, 0, 62) == 1u && sr_k == 1u);
    ui_dirty = 2;
    loop();
    snap_to(getenv("PANEL_SNAP_STEPREC"));
    tap(BTN_PLAY);
    check("  PLAY then stops the transport, step record goes on", sr_on && !eng_transport_running() && !seq_rec);
    {   /* K4 with keys held ties them (the owner 2026-12-10, D-807): a long note drawn by turning; back takes ties back */
        uint32_t k0 = sr_k;
        sr_down(K_D4);
        enc(5, 3);
        check("K4 3 clicks right with D4 held: the cursor 3 steps on, D4 tied across 4 steps", sr_k == k0 + 3u
              && sr_len_at(pat, k0, 62) == 4u);
        enc(5, -1);
        check("  K4 1 click back, still held: the last tie taken back, D4 across 3 steps", sr_k == k0 + 2u
              && sr_len_at(pat, k0, 62) == 3u);
        enc(5, -5);
        check("  K4 further back: never before the step it started on", sr_k == k0 && sr_len_at(pat, k0, 62) == 1u);
        enc(5, 3);
        sr_up(K_D4);
        check("  D4 let go: one note across 4 steps, the cursor on after it", sr_len_at(pat, k0, 62) == 4u && sr_k == k0 + 4u);
        enc(5, 2);
        check("  K4 with no key held: the cursor 2 steps on, nothing tied", sr_k == k0 + 6u && sr_len_at(pat, k0, 62) == 4u
              && sr_len_at(pat, k0 + 4u, 62) == 0u);
    }

    /* the controls sheet follows */
    oct_pair();
    check("OCT- + OCT+: the controls sheet says STEP RECORD", help_on && help_state() == HS_STEP && on_screen("STEP RECORD")
          && help_rows_shown(0));
    check("  every row fits the card", sheet_fits() && help_rows(0, (const char **)sr_rows) <= HC_VIS + 5u);   /* (the roll's
                                                        * step editing, D-1577: SEL + a key, K2, K3 for the pen) */
    tap(BTN_HOME);
    check("  HOME closes the sheet; step record goes on", !help_on && sr_on && page == PAGE_SEQ);

    /* leaving: HOME, SEQ, ALGO, REC; REC on refuses it */
    tap(BTN_HOME);
    check("HOME: step record ends, the page stays", !sr_on && page == PAGE_SEQ);
    check("  the piano roll's sheet: REC and REC + a white key, SELECT's pages, SEL + SELECT; every row fits", help_state() == HS_ROLL
          && sheet_fits() && help_rows(0, sr_rows) > 0u);
    later(1100);
    check("  the bar without STEP, the cursor's tick gone", bar_shows("PATTERN" MSG_BAR_ARM " G#3-D#4 P01", C_ACC) && px(seq_grid_x(1) + 5u, GRID_CUR_Y) == C_BG
          && strstr(seq_grid_text[1], HINT_ROW_TRACK));
    tap(BTN_REC);
    check("REC, stopped: step record on the page's first step (1), not the cursor's last step (2)", sr_on && sr_k == 0u
          && !eng_transport_running());
    tap(BTN_HOME);
    {                                                   /* steps 17-32 shown: REC starts on step 17 */
        int32_t len = seq_len(pat);
        eng_set_param((uint32_t)pat, STEPS_P_LEN, 32 << 16);
        loop();
        tap(BTN_REC);
        enc(5, 16);
        tap(BTN_HOME);
        tap(BTN_REC);
        check("REC with steps 17-32 shown: step record on step 17", seq_pg == 1u && sr_on && sr_k == 16u && !eng_transport_running());
        enc(5, 20);
        tap(BTN_HOME);
        check("  (K4 to step 5 (wrapped), HOME: step record ends; the view on steps 1-16)", !sr_on && sr_k == 4u && seq_pg == 0u);
        tap(BTN_REC);
        enc(5, 16);
        tap(BTN_HOME);
        tap(BTN_REC);
        check("  REC again on steps 17-32: step 17, not the cursor's last step (5)", sr_on && sr_k == 16u && seq_pg == 1u);
        enc(5, -16);
        tap(BTN_HOME);
        eng_set_param((uint32_t)pat, STEPS_P_LEN, len << 16);
        loop();
    }
    sr_begin(0);
    tap(BTN_SEQ);
    check("SEQ: step record ends, the page stays", !sr_on && page == PAGE_SEQ);
    sr_begin(0);
    enc(1, 1);
    check("ALGO: another track, step record ends", !sr_on && seq_trk == 0u);
    enc(1, 1);
    sr_begin(0);
    tap(BTN_REC);
    check("REC: step record ends, nothing else (stopped, no recording)", !sr_on && !seq_rec && !eng_transport_running());
    tap(BTN_REC);
    check("  (REC: step record again, on step 1)", sr_on && sr_k == 0u && !eng_transport_running());
    {
        int at = mlen;
        tap(BTN_PLAY);
        check("PLAY in step record: the transport starts (MIDI Start out), step record becomes a live take (the roll's keys its keyboard)",
              !sr_on && seq_rec && eng_transport_running() && sent(at, 0xFAu, 0xFFu, 0xFFu) && seq_kbd()
              && (E.trk_rec >> E.node[pat].trk & 1u) && !strcmp(msg_text, MSG_REC "PATTERN"));
    }
    tap(BTN_REC);
    check("  REC then, running: the live take ends, the transport goes on (as on every page)", !sr_on && !seq_rec && eng_transport_running());
    sr_begin(4);
    check("REC held + a white key while running: step record on that step (5), the transport goes on", sr_on && sr_k == 4u
          && eng_transport_running() && !seq_rec);
    tap(BTN_REC);
    check("  REC: step record ends; running, nothing records", !sr_on && !seq_rec && eng_transport_running());
    tap(BTN_REC);
    check("REC, running, not in step record: a live take as on every page", seq_rec && !sr_on && seq_kbd());
    sr_begin(5);
    loop();
    check("REC held + a white key while a live take records: the take ends, step record on that step (6)", sr_on && sr_k == 5u
          && !seq_rec && !E.trk_rec && eng_transport_running() && !strcmp(msg_text, MSG_REC_OFF_STEP));
    tap(BTN_PLAY);
    check("  PLAY while running in step record: the transport stops, step record goes on", sr_on && !eng_transport_running() && !seq_rec);
    tap(BTN_HOME);
    sr_held = 0;
    sr_begin(0);
    tap(BTN_ENV);
    check("another page: step record ends", !sr_on && page == PAGE_ENV);
    tap(BTN_ENV);

    /* Piano-roll entry preview: a held chord stops sounding, but still writes and ties normally. */
    if (page != PAGE_SEQ)
        page_set(PAGE_SEQ);
    seq_select(1);
    sr_empty(pat);
    sr_begin(0);
    check("step preview starts enabled", sr_preview);
    sr_down(K_C4);
    check("preview on: the held entry note sounds", seq_aud_count(K_C4) == 1u && seq_aud_note(K_C4, 0) == 60u);
    panel_held |= 1u << BTN_SEL;
    panel_edges(1u << BTN_SEL, 0);
    tap(BTN_ACC);
    panel_held &= ~(1u << BTN_SEL);
    panel_edges(0, 1u << BTN_SEL);
    loop();
    check("SEL + FX silences preview without moving or writing", !sr_preview && sr_on && sr_k == 0u && sr_keys
          && !seq_thru_note[K_C4] && !sr_notes(pat) && page == PAGE_SEQ && !strcmp(msg_text, MSG_NOTE_PREVIEW_OFF));
    tap(BTN_LFO);
    sr_up(K_C4);
    check("silenced held note still writes its tie", sr_len_at(pat, 0, 60) == 2u && sr_k == 2u);
    th0 = thru_head;
    sr_down(K_E4);
    sr_down(K_G4);
    sr_up(K_E4);
    sr_up(K_G4);
    check("silent preview writes a chord without any sound event", thru_head == th0 && sr_len_at(pat, 2, 64) == 1u
          && sr_len_at(pat, 2, 67) == 1u && sr_k == 3u && !strcmp(seq_grid_text[2], HINT_STEP_SILENT));
    panel_held |= 1u << BTN_SEL;
    panel_edges(1u << BTN_SEL, 0);
    tap(BTN_ACC);
    panel_held &= ~(1u << BTN_SEL);
    panel_edges(0, 1u << BTN_SEL);
    loop();
    th0 = thru_head;
    sr_tap_key(K_D4);
    check("preview enabled again: new notes sound and write", sr_preview && thru_heard(th0, (uint32_t)pat, 62u)
          && sr_len_at(pat, 3, 62) == 1u && sr_k == 4u && page == PAGE_SEQ);
    tap(BTN_REC);
    steprec_edit_suite(pat);
    sr_preview = 0;                                      /* the preference must not silence drum entry */

    /* a drum grid: the live take's rule (D-805) */
    while (page != 0u && trail_n)
        tap(BTN_HOME);
    check("(the 808 Kit loads: DRUMS into its Drum map)", !load("808 KIT"));
    pv_gen++;
    page = 0;
    trail_n = 0;
    screen_idle();
    drums = eng_steps_module(0);
    map = eng_steps_drummap((uint32_t)drums);
    sr_empty(drums);
    seq_select(0);
    page_set(PAGE_SEQ);
    later(1500);
    sr_begin(0);
    check("the drum grid: REC held + step 1's white key starts step record", sr_on && sr_k == 0u && seq_map() == map);
    sr_stop();
    check("  the drum grid's sheet: every row fits", help_state() == HS_DRUM && sheet_fits());
    sr_begin(0);
    later(1100);
    check("  the drum grid's bar: no pitches", bar_shows(MSG_BAR_STEP "1/16  DRUMS" MSG_BAR_ARM " P01", C_ACC));
    th0 = thru_head;
    sr_down(1);                                         /* black key 1: row 1 (the kick) */
    sr_down(5);                                         /* black key 3: row 3 */
    sr_up(1);
    sr_up(5);
    y = (uint32_t)eng_drummap_note((uint32_t)map, 0);
    check("black keys 1 and 3 together: rows 1 and 3 on step 1, heard, the cursor on step 2", sr_len_at(drums, 0, y) == 1u
          && sr_len_at(drums, 0, (uint32_t)eng_drummap_note((uint32_t)map, 2)) == 1u && sr_notes(drums) == 2 && sr_k == 1u
          && thru_heard(th0, (uint32_t)drums, y));
    sr_tap_key(2);                                      /* a white key: no row (the map does not repeat) */
    check("a white key: silent, nothing written, the cursor stays", !eng_drummap_repeat((uint32_t)map)
          && sr_notes(drums) == 2 && sr_k == 1u);
    panel_held |= 1u << BTN_ACC;
    sr_tap_key(3);                                      /* FX + black key 2: row 2 accented */
    panel_held &= ~(1u << BTN_ACC);
    check("FX + black key 2: row 2 accented on step 2", sr_vel_at(drums, 1, (uint32_t)eng_drummap_note((uint32_t)map, 1)) == ACCENT_VEL
          && sr_k == 2u);
    ui_dirty = 2;
    loop();
    snap_to(getenv("PANEL_SNAP_STEPREC_DRUM"));
    tap(BTN_SEQ);
    check("SEQ: the drum grid's step record ends", !sr_on && page == PAGE_SEQ);
    tap(BTN_REC);
    check("REC, stopped, on the drum grid: step record on the page's first step (1), not the cursor's last (3)", sr_on && sr_k == 0u
          && !eng_transport_running());
    tap(BTN_PLAY);
    check("  PLAY: a live take of the drum track", !sr_on && seq_rec && eng_transport_running() && (E.trk_rec >> E.node[drums].trk & 1u));
    tap(BTN_PLAY);
    check("  PLAY again: the transport stops, REC goes back to step record on the page's first step (D-801)", sr_on == 2u
          && sr_k == 0u && !seq_rec && !eng_transport_running());
    {   /* REC follows the transport (the owner 2026-12-10, D-801): any start makes step record a live take, any stop
         * makes it step record again */
        uint32_t k2;
        eng_transport(1);                               /* (a MIDI Start from USB, TRS or Bluetooth: clock_in.h starts so) */
        blocks(1);
        loop();
        check("a MIDI Start in step record: a live take of the drum track at once", !sr_on && seq_rec && !seq_cin
              && (E.trk_rec >> E.node[drums].trk & 1u));
        eng_transport(0);                               /* (a MIDI Stop) */
        blocks(1);
        loop();
        check("  a MIDI Stop: step record again", sr_on == 2u && !seq_rec);
        eng_transport_at(24u, 0);                       /* (Song Position + Continue) */
        blocks(1);
        loop();
        check("Song Position + Continue in step record: a live take", !sr_on && seq_rec && eng_transport_running());
        eng_transport(0);
        blocks(1);
        loop();
        eng_clock_external(1);                          /* (FM-1 LINK: the leader's led start, D-1859) */
        eng_transport_clk(0u, eng_clock_count() + 1u);
        for (k2 = 0; k2 < 4u; k2++) {
            eng_clock_tick();
            blocks(1);
            loop();
        }
        check("FM-1 LINK's start in step record: a live take", !sr_on && seq_rec && eng_transport_running());
        eng_transport(0);
        eng_clock_external(0);
        blocks(2);
        loop();
        check("  its stop: step record again", sr_on == 2u && !seq_rec);
        cfg.count_in = 1;
        eng_transport(1);
        blocks(1);
        loop();
        check("COUNT-IN 1 BAR: a MIDI Start in step record (a running transport): a live take at once, no count-in (#1893)",
              !sr_on && seq_rec && !seq_cin && (E.trk_rec >> E.node[drums].trk & 1u));
        eng_transport(0);
        blocks(1);
        loop();
        tap(BTN_PLAY);                                  /* #1893: PLAY in step record with COUNT-IN: the count-in first, the
                                                         * transport held, the cursor waiting at step 1 */
        check("COUNT-IN 1 BAR: PLAY in step record counts in with the transport held, nothing records", !sr_on && seq_rec
              && seq_cin == 3u && !eng_transport_running() && eng_once_state() == 1 && eng_steps_pos((uint32_t)drums) < 0);
        {
            uint32_t t0 = eng_ticks(), early = 0;
            int32_t p0 = inst_pool[E.node[drums].inst0].s.stp.pos;   /* (the playhead itself: eng_steps_pos says -1 stopped) */
            for (k2 = 0; !eng_transport_running() && k2 < 4000u; k2++) {
                blocks(1);
                early |= !eng_transport_running() && inst_pool[E.node[drums].inst0].s.stp.pos != p0;
                loop();
            }
            check("  the cursor waits through the bar; the transport starts on its downbeat, at step 1, and the take with it",
                  !early && eng_ticks() - t0 >= 96u && eng_ticks() - t0 <= 97u && eng_steps_pos((uint32_t)drums) == 0
                  && !seq_cin && seq_rec && (E.trk_rec >> E.node[drums].trk & 1u));
        }
        tap(BTN_PLAY);
        check("  PLAY stops it: step record again", sr_on == 2u && !seq_rec && !eng_transport_running());
        tap(BTN_PLAY);                                  /* (PLAY during that count-in: stopped, step record again) */
        blocks(2);
        loop();
        tap(BTN_PLAY);
        blocks(1);
        loop();
        check("  PLAY during the count-in: all stopped, no count-in goes on, step record again", sr_on == 2u && !seq_rec
              && !seq_cin && !eng_transport_running() && eng_once_state() == 0);
        panel_held |= 1u << BTN_SEQ;                    /* (play once: SEQ held + PLAY) */
        panel_edges(1u << BTN_SEQ, 0);
        panel_held |= 1u << BTN_PLAY;
        panel_edges(1u << BTN_PLAY, 0);
        panel_held &= ~(1u << BTN_PLAY | 1u << BTN_SEQ);
        panel_edges(0, 1u << BTN_PLAY | 1u << BTN_SEQ);
        loop();
        check("play once in step record: step record goes on through its count-in", sr_on == 2u && eng_once_state() == 1);
        for (k2 = 0; eng_once_state() == 1 && k2 < 4000u; k2++) {
            blocks(1);
            loop();
        }
        check("  on its downbeat: a live take, no second count-in", !sr_on && seq_rec && !seq_cin && eng_transport_running()
              && (E.trk_rec >> E.node[drums].trk & 1u));
        cfg.count_in = 0;
        tap(BTN_PLAY);
        check("  PLAY stops it: step record again", sr_on == 2u && !seq_rec && !eng_transport_running());
        tap(BTN_HOME);
    }
    {                                                   /* REC held + a black key on the SEQ page: arms as ever, no step record */
        uint64_t was = m64(eng_arm_mask_get());
        panel_held |= 1u << BTN_REC;
        panel_edges(1u << BTN_REC, 0);
        sr_tap_key(1);
        panel_held &= ~(1u << BTN_REC);
        panel_edges(0, 1u << BTN_REC);
        loop();
        check("REC held + a black key on the drum grid: the track disarmed, no step record, REC's release does nothing",
              m64(eng_arm_mask_get()) != was && !sr_on && !seq_rec && !eng_transport_running() && sr_notes(drums) == 3);
        eng_arm_mask(s64(was));
    }
    {                                                   /* black keys 9..11 write rows 9..11 of the 808 Kit's 12 (D-520), the
                                                         * grid showing their bank; black key 10 a row, SEL + black key 10 the
                                                         * step back (D-842) */
        uint32_t r9, r10, r11;
        sr_empty(drums);
        sr_begin(0);
        r9 = seq_list_note(8);
        r10 = seq_list_note(9);
        r11 = seq_list_note(10);
        sr_tap_key(20);
        check("step record, black key 9 on the 808 Kit: row 9 on step 1, the grid on rows 9-12, row 9 picked", sr_len_at(drums, 0, r9) == 1u
              && sr_k == 1u && seq_rl_first() == 8u && seq_row == 0u);
        sr_tap_key(SR_BACK);
        check("  black key 10 (12 rows reach it): row 10 on step 2, not the step back", sr_len_at(drums, 1, r10) == 1u && sr_k == 2u
              && sr_notes(drums) == 2);
        panel_held |= 1u << BTN_SEL;
        panel_edges(1u << BTN_SEL, 0);
        loop();
        sr_tap_key(SR_BACK);
        panel_held &= ~(1u << BTN_SEL);
        panel_edges(0, 1u << BTN_SEL);
        loop();
        check("  SEL + black key 10: back one step, step 2 cleared, SEL's release opens no SONG page", sr_on && sr_k == 1u
              && sr_notes(drums) == 1 && page == PAGE_SEQ);
        sr_tap_key(25);
        check("  black key 11: row 11 on step 2", sr_len_at(drums, 1, r11) == 1u && sr_k == 2u);
        tap(BTN_REC);
        sr_empty(drums);
    }
    tap(BTN_SEQ);
    later(1500);
    sr_held = 0;
    sr_preview = 1;
}
