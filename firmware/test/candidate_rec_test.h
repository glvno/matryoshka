/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN: ordered recording gestures. Included after steprec_test.h and controls_test.h. */
static void candidate_arm(void)
{
    static const uint8_t cases[][2] = {
        {HS_ENV, 0}, {HS_DRUM, 2}, {HS_ROLL, 0}, {HS_STEP, 0}, {HS_STEP, 1}, {HS_LIVE, 0}, {HS_DRUM, 4}
    };
    for (uint32_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        if (!ct_enter(cases[i][0], cases[i][1])) {
            check("MODERN: recording page opens for arming", 0);
            continue;
        }
        int t = eng_steps_count() > 1 ? 1 - seq_trk : 0, mod = eng_steps_module((uint32_t)t);
        int focus = seq_module(), armed = seq_mod_armed(mod), run = eng_transport_running();
        int step = sr_on, rec = seq_rec, cursor = sr_k, notes = sr_notes(focus);
        uint32_t key = ct_black(t);
        eng_mset_t mask = eng_arm_mask_get();
        ct_down(BTN_REC);
        sr_down(key);
        int once = seq_mod_armed(mod) != armed;
        sr_down(key);                                  /* a repeated scan, not a new edge */
        later(2500u);
        if (i & 1u) ct_up(BTN_REC);
        sr_up(key);
        if (!(i & 1u)) ct_up(BTN_REC);
        char label[128];
        snprintf(label, sizeof label, "MODERN page %u/%u: REC + black held 2.5 s toggles only the arm, once", cases[i][0], cases[i][1]);
        check(label, once && seq_mod_armed(mod) != armed && seq_module() == focus && sr_notes(focus) == notes
              && sr_k == cursor && sr_on == step && seq_rec == rec && eng_transport_running() == run);
        ct_down(BTN_REC);
        sr_tap_key(key);
        sr_tap_key(ct_black(8));                     /* outside these patches' tracks */
        if (rec) sr_tap_key(ct_white(3));            /* not a step-record start in a live take */
        ct_up(BTN_REC);
        check("  press again restores the arms; unavailable track and live REC + white do not write or switch modes",
              mset_eq(eng_arm_mask_get(), mask) && seq_module() == focus && sr_notes(focus) == notes && sr_k == cursor
              && sr_on == step && seq_rec == rec && eng_transport_running() == run);
    }
}

static void candidate_step(void)
{
    for (int drum = 0; drum < 2; drum++) {
        if (!ct_enter(HS_STEP, (uint32_t)drum)) {
            check("MODERN: step record opens for LFO", 0);
            continue;
        }
        int mod = seq_module();
        uint32_t key = drum ? ct_black(0) : K_C4, pitch = (uint32_t)sr_pitch(seq_map(), key);
        uint32_t last = (uint32_t)seq_len(mod) - 1u, at = sr_k;
        eng_steps_toggle((uint32_t)mod, at, pitch, STEP_VEL);
        held_down(BTN_LFO, 600u);
        held_up(BTN_LFO);
        int kept = sr_k == at && sr_len_at(mod, at, pitch) == 1u;
        held_down(BTN_LFO, 599u);
        kept &= sr_k == at && sr_len_at(mod, at, pitch) == 1u;
        held_up(BTN_LFO);
        check("MODERN: LFO held 600 ms does nothing; at 599 ms the rest clears and advances only on release",
              kept && sr_k == at + 1 && !sr_notes(mod));
        sr_move(mod, (int32_t)last - sr_k);
        sr_down(key);
        ct_down(BTN_LFO);
        uint32_t word = eng_steps_note((uint32_t)mod, last, pitch);
        int tied = !sr_k && (word & ENG_NOTE_WRAP) && sr_len_at(mod, last, pitch) == 2u;
        sr_up(key);
        ct_up(BTN_LFO);
        check("MODERN: note before LFO ties across the loop on press; note up first adds no rest",
              tied && sr_k == 1u && sr_notes(mod) == 1 && eng_steps_note((uint32_t)mod, last, pitch) == word);
        ct_down(BTN_LFO);
        sr_tap_key(ct_black(1));
        ct_up(BTN_LFO);
        check("  LFO first: black key edits only a roll pitch, never a drum hit, tie or rest",
              sr_on && sr_k == 1u && sr_notes(mod) == (drum ? 1 : 2) && sr_len_at(mod, 1, 56) == (drum ? 0u : 1u));
    }
    if (!ct_enter(HS_ROLL, 0)) {
        check("MODERN: roll opens for cursor jumps", 0);
        return;
    }
    int mod = seq_module();
    sr_empty(mod);
    sr_begin(3);
    sr_tap_key(K_C4);
    sr_begin(7);
    check("MODERN: REC + white jumps in step record without writing",
          sr_k == 7u && sr_on && sr_notes(mod) == 1 && sr_len_at(mod, 3, 60) == 1u);
    ct_down(BTN_ACC);
    sr_down(K_E4);
    tap(BTN_LFO);
    check("  with FX still down, LFO ties the accented E4 and advances once",
          sr_k == 8u && sr_len_at(mod, 7, 64) == 2u && sr_vel_at(mod, 7, 64) == ACCENT_VEL);
    sr_up(K_E4);
    ct_up(BTN_ACC);
    sr_begin(7);
    ct_down(BTN_LFO);
    sr_down(K_G4);
    ct_up(BTN_LFO);
    sr_up(K_G4);
    check("  LFO + pitch inherits the accented tie and stays on the step",
          sr_on && sr_k == 7u && sr_notes(mod) == 3 && sr_len_at(mod, 7, 67) == 2u
          && sr_vel_at(mod, 7, 67) == ACCENT_VEL && sr_len_at(mod, 7, 64) == 2u);
    ct_down(BTN_LFO);
    sr_tap_key(K_E4);
    ct_up(BTN_LFO);
    check("  LFO + a lit pitch removes it without advancing or shortening the other pitch",
          sr_k == 7u && sr_notes(mod) == 2 && !sr_len_at(mod, 7, 64) && sr_len_at(mod, 7, 67) == 2u);
    tap(BTN_REC);
    ct_down(BTN_EDIT);
    tap(BTN_OCT_DOWN);
    ct_up(BTN_EDIT);
    check("  one undo takes back the entire step-record run across both jumps", !sr_on && !sr_notes(mod));

    /* The roll points at the shorter C4. K2 and K3 start from the longer E4 unless C4 is held. */
    uint32_t chord[] = {NW(0, 1, 60, 63, 0), NW(0, 5, 64, 92, 0)};
    (void)eng_steps_set_notes((uint32_t)mod, chord, 2);
    seq_roll_show(60, 0);
    held_key(BTN_SEL, ct_white(0));
    int all = song_cap(2, "92") && song_cap(3, "5");
    sr_down(K_C4);
    int one = song_cap(2, "63") && song_cap(3, "1");
    enc(3, 1);
    sr_up(K_C4);
    check("  the selected chord shows the longest note's velocity and length except while a lit pitch is held",
          all && one && song_cap(2, "92") && song_cap(3, "5") && sr_vel_at(mod, 0, 60) > 63u);
    tap(BTN_HOME);
}

static void candidate_fill(void)
{
    static const uint8_t pages[][2] = {{HS_DEVICE, 2}, {HS_ENV, 0}, {HS_SONG, 0}, {HS_STEP, 0}};
    uint32_t fx = 1u << BTN_ACC, both = fx | 1u << BTN_PLAY;
    for (uint32_t i = 0; i < sizeof pages / sizeof pages[0]; i++) {
        if (!ct_enter(pages[i][0], pages[i][1])) {
            check("MODERN: page opens for PLAY + FX", 0);
            continue;
        }
        uint32_t start = page, focus = pg_cur_dev, cursor = sr_k, step = sr_on;
        panel_held = both;
        panel_edges(both, 0);
        int ok = eng_fill_on() == 1;
        later(HL_VIEW_MS);
        panel_held = 0;
        panel_edges(0, both);
        loop();
        ok &= !eng_fill_on() && !eng_transport_running();
        ct_down(BTN_PLAY);
        panel_edges(fx, fx);                         /* both FX edges latched between two polls */
        ct_up(BTN_PLAY);
        check("MODERN: simultaneous PLAY + FX holds a fill; a quick FX tap under PLAY latches without moving focus or transport",
              ok && eng_fill_on() == 2 && !eng_transport_running() && page == start && pg_cur_dev == focus
              && sr_k == cursor && sr_on == step);
    }
}

/* An FX tap needs a stable edit target. The same physical buttons in the opposite order play an accent. */
static void candidate_rhythm(void)
{
    if (!ct_enter(HS_STEP, 0)) {
        check("MODERN: roll opens for FX tap order", 0);
        return;
    }
    int mod = seq_module();
    sr_move(mod, -(int32_t)sr_k);
    uint32_t notes[] = {NW(0, 1, 60, 90, 0), NW(0, 1, 64, 80, 0), NW(1, 1, 67, 70, 0), NW(2, 1, 60, 80, 0)};
    (void)eng_steps_set_notes((uint32_t)mod, notes, 4);
    uint32_t before = rs_notes_sig();
    sr_down(K_E4);
    ct_down(BTN_ACC);
    sr_up(K_E4);
    ct_up(BTN_ACC);
    check("MODERN: E4 up before FX cancels the tap, not a ratchet on all notes or a new entry",
          sr_k == 0u && rs_notes_sig() == before);
    held_down(BTN_ACC, 600u);
    held_up(BTN_ACC);
    held_down(BTN_ACC, 599u);
    int unchanged = rs_notes_sig() == before;
    held_up(BTN_ACC);
    check("  a 600 ms hold does not ratchet; a 599 ms tap changes the chord only on release",
          unchanged && sr_k == 0u && rf_ratchet(0, 60) == 2u && rf_ratchet(0, 64) == 2u);
    before = rs_notes_sig();
    ct_down(BTN_ACC);
    oct_pair();
    ct_up(BTN_ACC);
    tap(BTN_HOME);
    check("  opening the sheet during FX cancels the pending cursor edit", !help_on && sr_on && rs_notes_sig() == before);
    ct_down(BTN_ACC);
    sr_down(K_D4);
    ct_up(BTN_ACC);
    sr_up(K_D4);
    check("  FX then D4, FX up first replaces the chord with an accented D4 and advances once",
          sr_k == 1u && rf_count(0) == 1u && sr_vel_at(mod, 0, 62) == ACCENT_VEL && rf_ratchet(0, 62) == 1u
          && eng_steps_note((uint32_t)mod, 1, 67) == notes[2]);
    /* As on the FM-1: the key reads the new button mask before the button edges are delivered. */
    panel_held |= 1u << BTN_ACC;
    panel_keys(1u << K_E4);
    panel_edges(1u << BTN_ACC, 0);
    loop();
    panel_keys(0);
    loop();
    ct_up(BTN_ACC);
    check("  FX and E4 in one poll record an accent, without ratcheting the next step",
          sr_k == 2u && sr_vel_at(mod, 1, 64) == ACCENT_VEL && rf_ratchet(1, 64) == 1u && rf_ratchet(2, 60) == 1u);

    if (!ct_enter(HS_DRUM, 0)) {
        check("MODERN: drum grid opens for FX tap order", 0);
        return;
    }
    mod = seq_module();
    sr_empty(mod);
    uint32_t note = seq_grid_note(seq_map(), seq_row), key = ct_white(CT_STEP);
    ct_down(BTN_ACC);
    sr_down(key);
    ct_up(BTN_ACC);
    sr_up(key);
    check("MODERN drum grid: FX then white key accents without also ratcheting",
          sr_vel_at(mod, CT_STEP, note) == ACCENT_VEL && rf_ratchet(CT_STEP, note) == 1u);
    sr_down(key);
    tap(BTN_ACC);
    sr_up(key);
    check("  white key then FX ratchets without toggling the hit or its accent",
          sr_vel_at(mod, CT_STEP, note) == ACCENT_VEL && rf_ratchet(CT_STEP, note) == 2u);
    rs_hand(CT_STEP);
    before = rs_notes_sig();
    ct_down(BTN_PLAY);
    tap(BTN_ACC);
    ct_up(BTN_PLAY);
    check("  PLAY + FX takes precedence over the selected step and keeps playback stopped",
          eng_fill_on() == 2 && !eng_transport_running() && hand_on() && rs_notes_sig() == before);
    tap(BTN_ACC);
    check("  a fresh FX tap edits the selected step while the latched fill waits",
          eng_fill_on() == 2 && rf_ratchet(CT_STEP, note) == 3u);
    held_key(BTN_ACC, ct_white(CT_STEP + 1));
    check("  a fresh FX accent also works while latched", eng_fill_on() == 2 && sr_vel_at(mod, CT_STEP + 1, note) == ACCENT_VEL);
}

/* Advance the real playhead by one step without sampling the panel in between. */
static int candidate_next(uint32_t mod)
{
    int pos = eng_steps_pos(mod);
    for (int i = 0; i < 200 && eng_steps_pos(mod) == pos; i++)
        blocks(1);
    loop();
    return eng_steps_pos(mod);
}

static void candidate_erase(void)
{
    enum { PITCH_UP, LFO_UP, DISARM, FOCUS, STOP };
    for (int end = PITCH_UP; end <= STOP; end++) {
        if (!ct_enter(HS_LIVE, 0)) {
            check("MODERN: roll live take starts for selective erase", 0);
            continue;
        }
        uint32_t mod = (uint32_t)seq_module(), other = (uint32_t)eng_steps_module(0);
        uint32_t len = (uint32_t)seq_len((int)mod), pos = (uint32_t)eng_steps_pos(mod);
        uint32_t before = (pos + len - 1u) % len, next = (pos + 1u) % len, after = (pos + 2u) % len;
        uint32_t sustain = NW(before, 4, 60, 90, 0) | (before + 4u > len ? ENG_NOTE_WRAP : 0u);
        uint32_t notes[] = {sustain, NW(pos, 1, 60, 100, 0), NW(pos, 2, 67, 65, 0),
                            NW(next, 1, 60, 100, 0), NW(after, 1, 60, 100, 0)};
        ct_down(BTN_REC);
        sr_tap_key(ct_black(0));                     /* a second armed track with the very same starts */
        ct_up(BTN_REC);
        eng_mset_t both = eng_arm_mask_get();
        int ok = seq_mod_armed((int)other) && eng_steps_put_notes(mod, notes, 5) && eng_steps_put_notes(other, notes, 5);
        ct_down(BTN_LFO);
        ok &= sr_notes((int)mod) == 5;
        sr_down(K_C4);
        ok &= !eng_steps_note(mod, pos, 60) && eng_steps_note(mod, next, 60);
        ok &= candidate_next(mod) == (int)next && !eng_steps_note(mod, next, 60);
        if (end == PITCH_UP) sr_up(K_C4);
        if (end == LFO_UP) ct_up(BTN_LFO);
        if (end == DISARM) {
            seq_arm_set(eng_arms(other));
            loop();
            seq_arm_set(both);                      /* rearming cannot restart an erase */
        }
        if (end == FOCUS) {
            seq_select(0);
            seq_arm_set(both);                      /* the old track still records */
        }
        if (end == STOP) {
            eng_transport(0);
            loop();
            ok &= sr_on && !seq_rec;
        } else
            ok &= candidate_next(mod) == (int)after && seq_rec;
        if (end != LFO_UP) ct_up(BTN_LFO);
        if (end != PITCH_UP) sr_up(K_C4);
        static const char *const why[] = {"pitch up", "LFO up", "disarm", "focus change", "transport stop"};
        char label[128];
        snprintf(label, sizeof label, "MODERN: selective erase stops on %s; keep prior sustain, chord and other track", why[end]);
        check(label, ok && eng_steps_note(mod, before, 60) == sustain && sr_len_at((int)mod, pos, 67) == 2u
              && eng_steps_note(mod, after, 60) && sr_notes((int)mod) == 3 && sr_notes((int)other) == 5);
    }
    if (ct_enter(HS_LIVE, 0)) {
        uint32_t other = (uint32_t)eng_steps_module(0), pos = (uint32_t)eng_steps_pos(other);
        uint32_t note = NW(pos, 1, 36, 100, 0);
        seq_arm_set(eng_arms(other));
        (void)eng_steps_set_notes(other, &note, 1);
        ct_down(BTN_LFO);
        sr_tap_key(ct_black(0));
        ct_up(BTN_LFO);
        check("MODERN: unarmed focus refuses LFO erase instead of falling back to the recording drums",
              seq_rec && eng_steps_note(other, pos, 36) == note && !strcmp(msg_text, MSG_TRACK_NOT_RECORDING));
    } else
        check("MODERN: live take starts for unarmed focus", 0);
    if (ct_enter(HS_DEVICE, 9)) {
        uint32_t mod = (uint32_t)seq_module(), pos = (uint32_t)eng_steps_pos(mod), key = ct_black(0);
        uint32_t note = (uint32_t)sr_pitch(seq_map(), key), hit = NW(pos, 1, note, 100, 0);
        int locks = eng_locks_count();
        (void)eng_steps_set_notes(mod, &hit, 1);
        ct_down(BTN_LFO);
        sr_tap_key(key);
        ct_up(BTN_LFO);
        check("MODERN: LFO + drum key on DEVICE erases that hit, not its locks",
              seq_rec && !eng_steps_note(mod, pos, note) && locks && eng_locks_count() == locks);
    } else
        check("MODERN: device take with locks opens", 0);
}

/* A press predating an external transport start must not become an erase. The next press can erase two
 * pitches in the same take, with just one undo even though the keys came up separately. */
static void candidate_take(void)
{
    if (!ct_enter(HS_STEP, 0)) {
        check("MODERN: step record opens for external start", 0);
        return;
    }
    uint32_t mod = (uint32_t)seq_module(), chord[] = {NW(0, 1, 60, 90, 0), NW(0, 1, 64, 80, 0)};
    (void)eng_steps_set_notes(mod, chord, 2);
    ct_down(BTN_LFO);
    eng_transport(1);
    blocks(1);
    loop();
    sr_tap_key(K_C4);
    ct_up(BTN_LFO);
    check("MODERN: external start cancels pending LFO; no rest or erase in the new mode",
          seq_rec && !sr_on && eng_steps_pos(mod) == 0 && eng_steps_note(mod, 0, 60) == chord[0]);
    ct_down(BTN_LFO);
    sr_tap_key(K_C4);
    sr_tap_key(K_E4);
    ct_up(BTN_LFO);
    int erased = seq_rec && !sr_notes((int)mod);
    tap(BTN_REC);
    ct_down(BTN_EDIT);
    tap(BTN_OCT_DOWN);
    ct_up(BTN_EDIT);
    check("MODERN: one undo restores both live erasures without stopping playback",
          erased && !seq_rec && eng_transport_running() && eng_steps_note(mod, 0, 60) == chord[0]
          && eng_steps_note(mod, 0, 64) == chord[1]);
}
static void candidate_sheet(void)
{
    if (ct_load("BASIC POLY")) {
        check("MODERN: piano roll opens for the controls sheet", 0);
        return;
    }
    ct_seq(0, 0, 0);
    int mod = seq_module(), sv = saved;
    eng_mset_t arms = eng_arm_mask_get();
    ct_down(BTN_SEL);
    sr_tap_key(ct_white(2));
    ct_up(BTN_SEL);
    int notes = sr_notes(mod);
    int ok = hand_on() && seq_held == 2 && !eng_pattern_has((uint32_t)mod, 1);
    sr_down(K_E4);
    oct_pair();
    sr_up(K_E4);
    sr_down(K_C4);
    ok &= !vp_keys && (key_sounding & (1u << K_C4)) != 0;
    sr_up(K_C4);
    check("MODERN: a selected pitch released under the sheet edits nothing; a new note plays and stops",
          ok && help_on == HELP_SHEET && !key_sounding && sr_notes(mod) == notes);
    ct_down(BTN_REC);
    sr_tap_key(ct_black(0));
    sr_tap_key(ct_white(7));
    ct_up(BTN_REC);
    ct_down(BTN_SAVE);
    sr_tap_key(ct_black(1));
    ct_up(BTN_SAVE);
    ct_down(BTN_SEQ);
    sr_tap_key(ct_black(1));
    ct_up(BTN_SEQ);
    check("MODERN: no hidden arm, record, copy or switch while reading the sheet",
          help_on == HELP_SHEET && !sr_on && mset_eq(eng_arm_mask_get(), arms) && eng_pattern() == 0
          && !eng_pattern_has((uint32_t)mod, 1) && !g1s.copy_ask && saved == sv && sr_notes(mod) == notes);
    tap(BTN_HOME);
    check("  HOME closes just the sheet and keeps step 3 selected", !help_on && hand_on() && seq_held == 2);
}

/* <7PH: two tracks, the kit reached through a Drum map and the Silver Box played directly. */
static void candidate_track_home(void)
{
    if (ct_load("<7PH")) {
        check("MODERN: <7PH opens for track HOME", 0);
        return;
    }
    g1_set(3, 1);
    enc(1, 1);
    uint32_t cursor = sr_k, row = seq_row;
    tap(BTN_HOME);
    uint32_t bass = pg_cur_dev;
    enc(1, 1);
    tap(BTN_SEQ);
    check("MODERN: SEQ from Silver Box page 2 returns to PATTERN at the same cursor and pitch",
          page == PAGE_SEQ && seq_trk == 1u && cursor && sr_k == cursor && seq_row == row && pg_cur_page == 1u);
    tap(BTN_ENV);
    enc(0, -1);
    tap(BTN_ENV);
    tap(BTN_HOME);
    uint32_t kit = pg_cur_dev;
    check("  HOME on DRUMS goes past the Drum map to the kit, starting on its first page",
          page == 0u && !pg_cur_page && kit != bass && pg_dev[kit].module < 0 && pg_dev[kit].track < pg_ndev
          && pg_track_mod(pg_dev[kit].track) == eng_steps_module(0));
    enc(1, 1);
    tap(BTN_SEQ);
    tap(BTN_ENV);
    focus_dev = focus_pg = -1;                       /* selecting PATTERN restores its editor page */
    enc(0, 1);
    tap(BTN_ENV);
    ct_down(BTN_SEL);
    sr_tap_key(ct_white(2));
    ct_up(BTN_SEL);
    int held = hand_on();
    tap(BTN_HOME);
    check("  HOME releases a selected step without leaving PATTERN", held && !hand_on() && page == PAGE_SEQ && seq_trk == 1u);
    tap(BTN_HOME);
    check("  HOME again restores Silver Box page 2, including in the editor",
          page == 0u && pg_cur_dev == bass && pg_cur_page == 1u && focus_dev == (int)bass && focus_pg == 1);
    tap(BTN_SEQ);
    tap(BTN_ENV);
    enc(0, -1);
    tap(BTN_ENV);
    tap(BTN_HOME);
    check("  the kit remembers its own second page", page == 0u && pg_cur_dev == kit && pg_cur_page == 1u);

    if (!ct_enter(HS_LIVE, 0)) {
        check("MODERN: PATTERN live take starts after reloading the patch", 0);
        return;
    }
    eng_mset_t arms = eng_arm_mask_get();
    int mod = seq_module();
    tap(BTN_HOME);
    check("  patch load forgets page 2; HOME opens the recording instrument without rearming or stopping",
          page == 0u && pg_cur_dev == bass && !pg_cur_page && mset_eq(arms, eng_arm_mask_get())
          && seq_rec && eng_transport_running() && seq_lrec_track() == mod);
    tap(BTN_SEQ);
    check("  SEQ returns to the same recording roll", page == PAGE_SEQ && seq_module() == mod && seq_kbd()
          && mset_eq(arms, eng_arm_mask_get()) && seq_rec && eng_transport_running());
}

static void candidate_home_hold(void)
{
    if (!ct_enter(HS_ROLL, 0)) {
        check("MODERN: PATTERN opens for HOME held", 0);
        return;
    }
    seq_arm_key(ct_black(0));
    eng_mset_t both = eng_arm_mask_get();
    uint32_t cursor = sr_k, row = seq_row;
    int pat = seq_module(), drums = eng_steps_module(0);
    held_down(BTN_HOME, HL_VIEW_MS + 1u);
    head_t h;
    head_layout(&h);
    uint32_t bass = pg_cur_dev;
    char name[20];
    caps(name, pg_dev[bass].name, pg_dev[bass].nlen, 16);
    check("MODERN: HOME held on the roll shows the armed Silver Box header and knobs over the same grid",
          page == PAGE_SEQ && !lcd_ovl && hv_krow() == HL_HOME && home_mod == pat && h.nd == 2u
          && !strcmp(h.a, name) && seq_row == row && sr_k == cursor && !fb_stale());
    enc(1, -1);
    uint32_t last = pg_dev[bass].npg - 1u;
    int wrapped = last && pg_cur_page == last;
    enc(1, 1);
    check("  ALGO wraps both ways on that instrument alone", wrapped && !pg_cur_page && pg_cur_dev == bass);
    enc(0, 1);
    uint32_t kit = pg_cur_dev;
    int picked = kit != bass && home_mod == drums && focus_dev == (int)kit && !pg_cur_page;
    enc(0, 1);
    check("  SELECT cycles the two armed instruments without changing the grid, cursor or arms",
          picked && pg_cur_dev == bass && seq_module() == pat && sr_k == cursor && seq_row == row
          && mset_eq(both, eng_arm_mask_get()));
    enc(1, 1);
    held_up(BTN_HOME);
    check("  release after a turn restores the grid header and track knobs, not a device page",
          page == PAGE_SEQ && hv_krow() == HV_DEF && !home_view() && !fb_stale());
    held_down(BTN_HOME, HL_VIEW_MS + 1u);
    check("  the next hold remembers the instrument page", home_view() && pg_cur_dev == bass && pg_cur_page == 1u);
    held_up(BTN_HOME);
    check("  even without a turn a deliberate hold returns to the original roll",
          !home_view() && page == PAGE_SEQ && seq_module() == pat && sr_k == cursor && seq_row == row && hv_krow() == HV_DEF);
    held_down(BTN_HOME, HL_VIEW_MS + 1u);
    seq_arm_set(eng_arms((uint32_t)drums));
    loop();
    enc(0, 1);
    check("  disarming PATTERN leaves only the kit, even while HOME is held",
          home_view() && home_count == 1u && pg_cur_dev == kit && home_mod == drums && seq_module() == pat);
    seq_arm_set(mset_none());
    uint32_t before = ct_params();
    int sent = param_now;
    enc(2, 1);
    check("  no arms: no unrelated device, no change to the patch or track, and a refusal",
          !home_view() && !strcmp(msg_text, "NO ARMED DEVICE") && ct_params() == before && sent == param_now);
    held_up(BTN_HOME);
    seq_arm_set(both);
    ct_down(BTN_HOME);
    tap(BTN_OCT_UP);
    later(HL_VIEW_MS + 10u);
    check("  another button cancels the hold instead of opening the instrument", !home_view() && page == PAGE_SEQ);
    ct_up(BTN_HOME);
    ct_down(BTN_HOME);
    enc(1, -1);
    check("  a turn before the hold timeout acts on the remembered page at once", home_view() && pg_cur_dev == bass && !pg_cur_page);
    ct_up(BTN_HOME);
    ct_down(BTN_SEL);
    sr_tap_key(ct_white(2));
    ct_up(BTN_SEL);
    held_down(BTN_HOME, HL_VIEW_MS + 1u);
    held_up(BTN_HOME);
    check("  a step in hand keeps its knobs; only a tap lets go", hand_on() && !home_view() && hv_krow() == HL_STEP);
    tap(BTN_HOME);
    tap(BTN_REC);
    held_down(BTN_HOME, HL_VIEW_MS + 1u);
    check("  step record keeps its own knobs", sr_on && !home_view() && hv_krow() == HL_STEP);
    held_up(BTN_HOME);
}

static void candidate_home_live(void)
{
    if (!ct_enter(HS_DEVICE, 8)) {
        check("MODERN: the kit opens for HOME motion", 0);
        return;
    }
    const ppage_t *pg = pages_now();
    uint32_t d = pg_cur_dev, g = pg_cur_page, m = pg->mod[0], j = pg->par[0];
    int mod = seq_module(), locks = eng_locks_count();
    int32_t v, base = eng_get_param(m, j);
    int dir = !pages_lock_turn(pg, 0, base, 1, 0, &v) && v != base ? 1 : -1;
    tap(BTN_SEQ);
    ct_down(BTN_HOME);
    enc(2, dir);
    check("MODERN: HOME + K1 during a take records the kit's motion, not a track edit or an erase",
          home_view() && pg_cur_dev == d && pg_cur_page == g && seq_lrec_track() == mod
          && eng_motion_get((uint32_t)mod, m, j, &v) && v != base && eng_get_param(m, j) == base
          && eng_locks_count() > locks && seq_rec && !sr_on);
    ct_up(BTN_HOME);
    check("  HOME release keeps the take on its original grid", page == PAGE_SEQ && !home_view() && seq_rec && seq_module() == mod);
    tap(BTN_HOME);
    tap(BTN_REC);
    uint32_t before = ct_params();
    locks = eng_locks_count();
    ct_down(BTN_LFO);
    enc(2, dir);
    int refused = !seq_rec && ct_params() == before && eng_locks_count() == locks;
    tap(BTN_REC);
    blocks(2);
    enc(2, dir);
    check("  LFO before REC can neither edit the base row nor erase in the next take",
          refused && seq_rec && ct_params() == before && eng_locks_count() == locks);
    ct_up(BTN_LFO);
    seq_arm_set(mset_none());
    ct_down(BTN_LFO);
    enc(2, dir);
    check("  a disarmed device refuses an erase without falling through to its base row",
          seq_rec && ct_params() == before && eng_locks_count() == locks && !strcmp(msg_text, MSG_TRACK_NOT_RECORDING));
    ct_up(BTN_LFO);
}

static void candidate_home_erase(void)
{
    for (int home_first = 0; home_first < 2; home_first++) {
        if (!ct_enter(HS_DEVICE, 9)) {
            check("MODERN: the kit opens with locks to erase", 0);
            return;
        }
        uint32_t mod = (uint32_t)seq_module(), d = pg_cur_dev, g = pg_cur_page;
        int locks = eng_locks_count(), notes = sr_notes((int)mod);
        uint32_t before = ct_params();
        tap(BTN_SEQ);
        ct_down(BTN_HOME);
        if (home_first)
            later(HL_VIEW_MS + 1u);
        ct_down(BTN_LFO);
        if (!home_first)
            held_snap("home-erase-ready");
        check("  adding LFO warns on the instrument knobs without erasing yet",
              home_view() && pg_cur_dev == d && pg_cur_page == g && eng_locks_count() == locks
              && song_cap(1, "ERASE?") && !on_screen_whole("ERASE"));
        if (home_first) {
            ct_up(BTN_LFO);
            check("  LFO released before a turn: values return, no lock lost",
                  home_view() && !on_screen("ERASE") && eng_locks_count() == locks && !fb_stale());
            ct_down(BTN_LFO);
        }
        enc(2, 1);
        later(100);
        if (!home_first)
            held_snap("home-erase-active");
        check("  HOME + LFO + K1 erases just the playing lock and marks its knob on the grid",
              eng_locks_count() == locks - 1 && song_cap(1, "ERASE") && !on_screen_whole("ERASE?")
              && hv_krow() == HL_HOME && !fb_stale());
        for (int i = 0; i < 20; i++) {
            blocks(10);
            later(29);
        }
        int remaining = eng_locks_count();
        check("  one turn keeps erasing through several steps, without changing notes or base values",
              remaining > 0 && remaining < locks - 2 && ct_params() == before && sr_notes((int)mod) == notes);
        ct_up(home_first ? BTN_HOME : BTN_LFO);
        blocks(100);
        later(300);
        check(home_first ? "  HOME up stops erasing and restores the grid" : "  LFO up stops erasing but keeps the instrument",
              eng_locks_count() == remaining && home_view() == !home_first && !on_screen("ERASE")
              && page == PAGE_SEQ && seq_rec && !fb_stale());
        if (!home_first) {
            enc(2, 1);
            check("  the next HOME turn records again", eng_locks_count() > remaining && ct_params() == before);
        }
        ct_up(home_first ? BTN_LFO : BTN_HOME);
        check("  both releases keep the take on the same grid", page == PAGE_SEQ && seq_module() == (int)mod && seq_rec);
    }
    ct_down(BTN_LFO);
    ct_down(BTN_HOME);
    uint32_t untouched = ct_params();
    int saved_locks = eng_locks_count();
    enc(2, -1);
    check("  LFO before HOME refuses the erase without shortening the pattern",
          !home_view() && ct_params() == untouched && eng_locks_count() == saved_locks && !strcmp(msg_text, "HOLD HOME THEN LFO"));
    ct_up(BTN_HOME);
    ct_up(BTN_LFO);
    ct_down(BTN_HOME);
    sr_tap_key(ct_white(0));
    ct_down(BTN_LFO);
    untouched = ct_params();
    saved_locks = eng_locks_count();
    enc(3, 1);
    check("  a drum step cancels HOME; the erase cannot change the track rate",
          !home_view() && ct_params() == untouched && eng_locks_count() == saved_locks && !strcmp(msg_text, "HOLD HOME THEN LFO"));
    ct_up(BTN_LFO);
    ct_up(BTN_HOME);
    tap(BTN_REC);
    uint32_t before = ct_params();
    int locks = eng_locks_count();
    ct_down(BTN_HOME);
    ct_down(BTN_LFO);
    enc(2, 1);
    check("  a refused HOME erase outside a take never changes the instrument or the track",
          !seq_rec && home_view() && !on_screen("ERASE") && ct_params() == before && eng_locks_count() == locks);
    ct_up(BTN_LFO);
    ct_up(BTN_HOME);
}

static void candidate_rec_suite(void)
{
    cfg.layout = 1;
    candidate_arm();
    candidate_step();
    candidate_fill();
    candidate_rhythm();
    candidate_erase();
    candidate_take();
    candidate_sheet();
    candidate_track_home();
    candidate_home_hold();
    candidate_home_live();
    candidate_home_erase();
    ct_reset();
    cfg.layout = 0;
}
