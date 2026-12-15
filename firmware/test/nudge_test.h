/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* #450, part of panel_test.c (its helpers): the nudges (D-249). A control that cannot act where it is pressed says why in
 * the header, in at most 26 characters: a patch button with no job, PRESET with an empty bank, OCT on a SEQ page of 16
 * steps or fewer, SEL on a device whose keys input no cable reaches (#215), SAVE / REC / SEQ / ENV / SEL in sandbox mode,
 * and MIDI OUT off in sandbox mode. ENV in the settings menu opens the environment. Then teach_suite (#748): the tempo's
 * hints, and <7PH's keys with DRUMS, then DRUMS and PATTERN armed. Each nudge ends with the screen as a
 * whole redraw leaves it, and a key edge never draws one (D-228). NUDGE_SNAP=dir writes the screens as PPMs. */

/* the header shows nudge s now, whole, in at most 26 characters */
static int nudged(const char *s)
{
    return !strcmp(msg_text, s) && strlen(s) <= 26u && msg_until > fm1_ms && on_screen(s);
}

/* the nudge ends; the screen then = the same drawn whole */
static int nudge_ends_whole(void)
{
    static uint16_t was[240 * 240];
    uint32_t i, n = 0, f = 0;
    later(NUDGE_MS + 100u);
    loop();
    memcpy(was, fb, sizeof was);
    ui_full = 1;
    loop();
    for (i = 0; i < 240u * 240u; i++)
        if (was[i] != fb[i] && !n++)
            f = i;
    if (n)
        printf("      (%u pixels differ, the first at x %u y %u)\n", (unsigned)n, (unsigned)(f % 240u), (unsigned)(f / 240u));
    return !n && !msg_until;
}

/* NUDGE_SNAP=dir: the screen now as dir/2026-11-01-nudge-<name>.ppm */
static void nudge_snap(const char *name)
{
    char path[512];
    const char *d = getenv("NUDGE_SNAP");
    if (!d)
        return;
    snprintf(path, sizeof path, "%s/2026-11-01-nudge-%s.ppm", d, name);
    snap_to(path);
}

/* the loudest sample of the next n blocks */
static int32_t peak_blocks(uint32_t n)
{
    static int32_t l[128], r[128];
    int32_t top = 0;
    uint32_t i;
    while (n--) {
        eng_render(l, r, 128);
        for (i = 0; i < 128u; i++) {
            int32_t a = l[i] < 0 ? -l[i] : l[i], c = r[i] < 0 ? -r[i] : r[i];
            top = a > top ? a : top;
            top = c > top ? c : top;
        }
    }
    return top;
}

/* the loudest sample while key n is held 40 blocks (about 0.12 s); then the key let go and 400 blocks for its tail */
static int32_t key_peak(uint32_t n)
{
    int32_t top;
    panel_keys(1u << n);
    loop();
    top = peak_blocks(40u);
    panel_keys(0);
    loop();
    blocks(400);
    return top;
}

/* the environment's cursor onto the first device whose SEL arms module mod (env_listeners); 0 when none does */
static int env_onto(int mod)
{
    uint32_t d;
    pages_ensure();
    for (d = 0; d < pg_ndev; d++)
        if (mod >= 0 && mset_has(env_listeners(d), (uint32_t)mod))
            break;
    while (d < pg_ndev && pg_cur_dev != d) {
        uint32_t was = pg_cur_dev;
        enc(0, pg_cur_dev < d ? 1 : -1);
        if (pg_cur_dev == was)
            break;
    }
    return d < pg_ndev && pg_cur_dev == d;
}

/* #582 / #748: what the naive-owner runs found hard. PLAY held alone shows the tempo and how to change it (D-920). On <7PH
 * a white key with DRUMS and PATTERN both armed plays PATTERN's Silver Box; with DRUMS armed alone it plays nothing and
 * says where the drums are (D-249) */
static void teach_suite(void)
{
    int panel, drums, pat;
    int32_t bpm0, idle, p;
    char want[96];

    check("(<7PH: DRUMS into its Drum map, PATTERN into the Silver Box)", load("<7PH") == 0 && eng_steps_count() == 2
          && eng_steps_drummap((uint32_t)eng_steps_module(0)) >= 0 && eng_steps_drummap((uint32_t)eng_steps_module(1)) < 0);
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    if (eng_transport_running())
        tap(BTN_PLAY);
    eng_arm_mask(s64(0));
    loop();
    panel = eng_find(T_FM1);
    drums = eng_steps_module(0);
    pat = eng_steps_module(1);
    check("(Main, stopped, on the device page)", panel >= 0 && !eng_transport_running() && page == 0u);
    bpm0 = (eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16;
    eng_set_param((uint32_t)panel, FM1_P_TEMPO, 97 << 16);
    ui_full = 1;                                        /* (the footer shows the tempo: drawn whole with it) */
    loop();

    help_open(HELP_QUICK);                              /* the quick start lists it (D-247) */
    loop();
    check("the quick start: a PLAY + PRESET tempo row", help_on == HELP_QUICK && on_screen("PLAY") && on_screen("tempo"));
    tap(BTN_HOME);
    check("  HOME closes it", !help_on && page == 0u);
    later(NUDGE_MS + 100u);

    panel_held |= 1u << BTN_PLAY;                       /* PLAY held alone: the hint after 0.6 s, not before */
    panel_edges(1u << BTN_PLAY, 0);
    later(PLAY_HINT_MS - 100u);
    check("PLAY held 0.5 s: no hint yet", !strstr(msg_text, MSG_TURN_PRESET));
    later(200u);
<<<<<<< HEAD
    check("PLAY held 0.7 s: its bar alone across the foot (PRESET tempo, GLO tap tempo), TEMPO 97 in the top bar (D-920)",
          hl_b == HL_PLAY && hl_side == HL_BAR && lcd_ovl == OVL_HELD && on_screen("PLAY +") && on_screen("tempo")
          && on_screen("tap tempo") && nudged(MSG_TEMPO "97"));
=======
    check("PLAY held 0.7 s: TEMPO 97: TURN PRESET in the header (D-920)", nudged(MSG_TEMPO "97" MSG_TURN_PRESET));
>>>>>>> origin/classic-held-1432
    nudge_snap("play-held");
    check("  the hint ends: the screen as a whole redraw", nudge_ends_whole());
    panel_held &= ~(1u << BTN_PLAY);
    panel_edges(0, 1u << BTN_PLAY);
    loop();
    check("  PLAY let go: the transport starts, as PLAY does", eng_transport_running());
    tap(BTN_PLAY);
    blocks(400);
    later(NUDGE_MS + 100u);
    panel_held |= 1u << BTN_PLAY;                       /* PRESET turned within the 0.6 s: the tempo, never the hint */
    panel_edges(1u << BTN_PLAY, 0);
    later(200u);
    enc(6, 1);
    later(PLAY_HINT_MS);
    check("PLAY held + PRESET before 0.6 s: the tempo a click up, no hint after it",
          ((eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16) == 98 && !strstr(msg_text, MSG_TURN_PRESET));
    panel_held &= ~(1u << BTN_PLAY);
    panel_edges(0, 1u << BTN_PLAY);
    loop();
    check("  PLAY let go: the transport stays stopped", !eng_transport_running());
    eng_set_param((uint32_t)panel, FM1_P_TEMPO, bpm0 << 16);
    m1_patch_param((uint32_t)panel, FM1_P_TEMPO, bpm0 << 16);
    later(NUDGE_MS + 100u);
    tap(BTN_PLAY);                                      /* a tap: no hint */
    check("a PLAY tap: no hint", !strstr(msg_text, MSG_TURN_PRESET));
    tap(BTN_PLAY);
    blocks(800);
    later(NUDGE_MS + 100u);

    idle = peak_blocks(40u);
    printf("      (<7PH idle: peak %d)\n", (int)idle);
    p = key_peak(0u);
    snprintf(want, sizeof want, "nothing armed (WIRED): key 1 (F3) plays the bass (D-333) (peak %d)", (int)p);
    check(want, p > 1000 && p > 16 * idle);

    tap(BTN_ENV);                                       /* the environment: SEL adds a device to the armed set (D-235) */
    check("ENV, SEL on DRUMS' device: DRUMS alone armed", page == PAGE_ENV && env_onto(drums)
          && (tap(BTN_SEL), m64(eng_arm_mask_get()) == (uint64_t)1 << drums));
    tap(BTN_HOME);
    later(NUDGE_MS + 100u);
    check("  the keys reach the Drum map only", page == 0u && eng_keys_drummap() >= 0);
    p = key_peak(0u);
    loop();
    {
        uint8_t km[ENG_DRUM_LIST], kr[ENG_DRUM_LIST];
        uint32_t k = eng_keys_rows(km, kr);
        char dm[28];
        snprintf(dm, sizeof dm, MSG_DRUMS_BLACK_KEYS "%u", (unsigned)(k < DRUM_KEYS ? k : DRUM_KEYS));
        snprintf(want, sizeof want, "DRUMS armed: key 1 (F3, white) plays nothing (peak %d), the header says %s", (int)p, dm);
        check(want, p <= idle && nudged(dm));
    }
    check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
    p = key_peak(1u);
    check("  black key 1 (F#3) plays the Drum map's first row", p > 1000 && p > 16 * idle);

    tap(BTN_ENV);
    check("ENV, SEL on PATTERN's device: DRUMS and PATTERN both armed", page == PAGE_ENV && env_onto(pat)
          && (tap(BTN_SEL), m64(eng_arm_mask_get()) == ((uint64_t)1 << drums | (uint64_t)1 << pat)));
    tap(BTN_HOME);
    later(DRUM_WHITE_MS + 100u);
    check("  the keys play notes: a track into no Drum map hears them (eng_keys_drummap none)", page == 0u && eng_keys_drummap() < 0);
    msg_text[0] = 0;
    msg_until = 0;
    p = key_peak(0u);
    loop();
    snprintf(want, sizeof want, "DRUMS and PATTERN armed: key 1 (F3) plays PATTERN's Silver Box (peak %d), no nudge", (int)p);
    check(want, p > 1000 && p > 16 * idle && !strstr(msg_text, MSG_DRUMS_BLACK_KEYS));
    panel_keys(1u);                                     /* a key held through an arm change keeps sounding (#1518, D-1554) */
    loop();
    blocks(40);
    eng_arm_mask(s64((uint64_t)1 << drums));
    blocks(600);
    p = peak_blocks(40u);
    snprintf(want, sizeof want, "  F3 held, then DRUMS alone armed: the bass the key held keeps sounding (peak %d after 1.7 s), DRUMS shown armed", (int)p);
    check(want, p > 16 * idle + 64 && m64(eng_arm_mask_get()) == (uint64_t)1 << drums && eng_hears_keys((uint32_t)pat));
    panel_keys(0);
    loop();
    blocks(400);
    check("  let go: the arm takes (PATTERN no longer hears the keys)", m64(eng_arm_mask_get()) == (uint64_t)1 << drums && !eng_hears_keys((uint32_t)pat));

    eng_arm_mask(s64(0));
    loop();
    later(NUDGE_MS + 100u);
}

/* text s on the screen, as the screen's texts keep it: its first SCR_CH characters */
static int on_screen_start(const char *s)
{
    char t[SCR_CH + 1u];
    snprintf(t, sizeof t, "%s", s);
    return on_screen(t);
}

/* SEQ held down alone (as panel_edges takes its press), held for ms */
static void seq_hold(uint32_t ms)
{
    panel_held |= 1u << BTN_SEQ;
    panel_edges(1u << BTN_SEQ, 0);
    later(ms);
}
static void seq_let_go(void)
{
    panel_held &= ~(1u << BTN_SEQ);
    panel_edges(0, 1u << BTN_SEQ);
    loop();
}

/* the owner's rulings of 2026-12-13 (D-1486, D-1487, D-1488) on <7PH (two tracks): a device page's hint line names
 * PRESET's jobs; SEQ held alone a moment lists its combinations that work where the FM-1 is, beside the page, through a
 * combination, and SEQ's release still does SEQ's own job; a settings page names PRESET's patches; the SONG page names
 * LFO's cue while its song plays */
static void seq_side_suite(void)
{
    int drums;
    uint32_t i, n;
    check("(<7PH)", load("<7PH") == 0 && eng_steps_count() == 2);
    drums = eng_steps_module(0);
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    if (eng_transport_running())
        tap(BTN_PLAY);
    later(NUDGE_MS + 100u);
    check("a device page: the hint line names PRESET alone, HOME + PRESET and PLAY + PRESET (D-1487)",
          page == 0u && on_screen_start(hc_dev_presets() ? HINT_DEVICE : HINT_DEVICE_PLAIN)
          && strstr(HINT_DEVICE, "HOME+ patch") && strstr(HINT_DEVICE, "PLAY+ tempo") && strstr(HINT_DEVICE_PLAIN, "HOME+ patch"));
    nudge_snap("device-hint");

    seq_hold(SS_VIEW_MS - 100u);
    check("SEQ held 0.5 s on a device page: no sidebar yet", !seq_side && !on_screen(MSG_SEQ_HELD));
    later(200u);
<<<<<<< HEAD
    check("SEQ held 0.7 s: its key side (mute, solo) and its bar, both over the page (D-1486, D-1901)",
          hl_b == HL_SEQ && hl_side == (HL_KEYS | HL_BAR) && lcd_ovl == OVL_HELD && on_screen("SEQ +"));
    check("  it lists mute and solo on the keys, play once, fill, the latched fill and undo in the bar, no row of the SEQ page",
=======
    check("SEQ held 0.7 s: its sidebar along the right edge, the page beside it plain (D-1486)",
          seq_side && lcd_ovl == OVL_SIDE && on_screen(MSG_SEQ_HELD) && bar_w == BAR_W_SIDE);
    for (i = 0, n = 0; i < SIDE_N; i++)
        n += on_screen(SIDE_WORD[i]) != 0;
    check("  it lists mute, solo, play once, fill, the latched fill and undo, and no row of the SEQ page",
>>>>>>> origin/classic-held-1432
          on_screen("mute") && on_screen("solo") && on_screen("play once") && on_screen("latch fill") && on_screen("undo")
          && !on_screen("copy") && !on_screen("double"));
    printf("      (%u of its %u words on screen)\n", (unsigned)n, (unsigned)SIDE_N);
    check("  the hint line steps aside for it", !on_screen("PRESET: "));
    nudge_snap("seq-held-device");
    panel_keys(1u << 1);                                /* SEQ held + black key 1 while it shows: track 1 muted, it stays */
    loop();
    panel_keys(0);
    loop();
<<<<<<< HEAD
    check("  SEQ + black key 1: DRUMS' row muted; the bar closes, the keys stay (rule C)",
          (eng_steps_muted((uint32_t)drums) || rows_any((uint32_t)drums)) && hl_side == HL_KEYS && lcd_ovl == OVL_HELD
          && lcd_ovl_by == 240u && !on_screen("play once"));
    check("  .. its key grey", px(239u, KS_Y0 + KS_P - KS_BT / 2u + 1u) == P_DIM);
=======
    check("  SEQ + black key 1 while it shows: DRUMS muted, the sidebar stays", (eng_steps_muted((uint32_t)drums) || rows_any((uint32_t)drums)) && seq_side);
>>>>>>> origin/classic-held-1432
    panel_keys(1u << 1);
    loop();
    panel_keys(0);
    loop();
    check("  again: unmuted", !eng_steps_muted((uint32_t)drums) && !rows_any((uint32_t)drums) && seq_side);
    seq_let_go();
<<<<<<< HEAD
    check("  SEQ let go: the layer goes, the page whole again, no SEQ page (a combination was used)",
          hl_b == HL_NONE && lcd_ovl == OVL_NONE && page == 0u && !on_screen("SEQ +"));
=======
    check("  SEQ let go: the sidebar goes, the page whole again, no SEQ page (a combination was used)",
          !seq_side && lcd_ovl == OVL_NONE && bar_w == BAR_W_FULL && page == 0u && !on_screen(MSG_SEQ_HELD));
>>>>>>> origin/classic-held-1432
    later(NUDGE_MS + 100u);
    check("  the hint line back", on_screen_start(hc_dev_presets() ? HINT_DEVICE : HINT_DEVICE_PLAIN));

    panel_held |= 1u << BTN_SEQ;                        /* a combination before the moment: no sidebar at all */
    panel_edges(1u << BTN_SEQ, 0);
    later(100u);
    tap(BTN_GLO);
    later(SS_VIEW_MS);
    check("SEQ + GLO within the moment (undo): no sidebar after it", !seq_side && strstr(msg_text, "UNDO") != 0);
    seq_let_go();
    check("  SEQ let go: still the device page", page == 0u);
    later(NUDGE_MS + 100u);

    seq_hold(SS_VIEW_MS + 100u);                        /* SEQ held a moment, nothing else: its release opens the SEQ page */
    check("SEQ held 0.7 s alone, then let go: the sidebar showed", seq_side);
    seq_let_go();
    check("  its release still opens the SEQ page, the sidebar gone", page == PAGE_SEQ && !seq_side && lcd_ovl == OVL_NONE);
    later(NUDGE_MS + 100u);
    seq_hold(SS_VIEW_MS + 100u);
    check("SEQ held 0.7 s on the SEQ page: the SEQ page's rows too (copy, double, halve, shift, clear, clear all, K3 swing note)",
          seq_side && on_screen("mute") && on_screen("copy") && on_screen("double") && on_screen("halve") && on_screen("shift")
          && on_screen("clear track") && on_screen("clear all") && on_screen("swing note"));
    nudge_snap("seq-held-seq");
<<<<<<< HEAD
    enc(1, 1);                                          /* SEQ + ALGO: the pattern shifted; the keys close, the bar re-flows */
    check("  SEQ + ALGO (shift): the key side closes, the bar alone across the whole foot (rule C)",
          hl_side == HL_BAR && lcd_ovl == OVL_HELD && lcd_ovl_kx == 240u && px(4u, lcd_ovl_by) == P_SKY && !on_screen("mute") && on_screen("double"));
    nudge_snap("seq-held-seq-knob");
    enc(1, -1);
=======
>>>>>>> origin/classic-held-1432
    seq_let_go();
    check("  let go: back to the device page, as SEQ on the SEQ page", page == 0u && !seq_side);
    later(NUDGE_MS + 100u);

    tap(BTN_GLO);                                       /* the settings menu: PRESET still steps the patches */
    later(NUDGE_MS + 100u);
    check("a settings page: the hint line names PRESET's patches (D-1487)", page == PAGE_MENU && menu_page() && on_screen_start(HINT_MENU)
          && strstr(HINT_MENU, "PRESET patches"));
    nudge_snap("menu-hint");
    tap(BTN_GLO);
    later(NUDGE_MS + 100u);

    tap(BTN_SEQ);                                       /* the SONG page: LFO's cue named while the song plays (D-1488) */
    tap(BTN_SEL);
    later(NUDGE_MS + 100u);
    check("the SONG page, stopped: its second line as before", page == PAGE_SONG && on_screen_start(HINT_SONG_2));
    if (!song_len())
        enc(2, 1);                                      /* (K1 on END: an entry) */
    if (eng_song() != song_sel + 1)
        enc(5, 1);                                      /* (K4 right: the song plays) */
    tap(BTN_PLAY);
    blocks(40);
    later(100u);
    check("  the song playing: LFO next in the delete's place (D-1491)", eng_transport_running() && song_playing() >= 0
          && on_screen_start(HINT_SONG_2_RUNS) && strstr(HINT_SONG_2_RUNS, "LFO next") && !strstr(HINT_SONG_2_RUNS, "SEQ+REC"));
    nudge_snap("song-runs");
    tap(BTN_PLAY);
    later(100u);
    check("  stopped again: the delete back", on_screen_start(HINT_SONG_2));
    page_show(0);
    screen_patch();
    later(NUDGE_MS + 100u);
}

static void nudge_suite(void)
{
    uint32_t p, b = 0, d, k, found = 0;
    int stepped, sv;
    uint64_t bank0 = bank_mask, arm0;
    char want[96];
    static const uint8_t B[4] = {0, 3, 4, 6};          /* FX, LFO, EDIT, ARP */

    for (p = 0; p < N_PRESETS && !found; p++) {        /* a factory patch with a patch button that has no job (not FX: with
                                                     * no job it says NO FX IN THE RACK itself, fx_suite) */
        uint32_t i;
        if (load_at(p))
            continue;
        for (i = 1; i < 4u && !found; i++)
            if (!panel_btn_job(B[i])) {
                b = B[i];
                found = 1;
            }
    }
    check("(a factory patch with a patch button that has no job)", found);
    p--;
    patch_label = PRESET_LIST[p].name;
    cur_preset = p;
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    if (eng_transport_running())
        tap(BTN_PLAY);
    put(put(want, PANEL_BTN_NAME[b]), MSG_NOT_USED)[0] = 0;
    tap(PANEL_BTN_ID[b]);
    printf("      (%s: %s)\n", PRESET_LIST[p].name, want);
    check("a patch button with no job: it names itself, NOT USED IN PATCH (D-249)", nudged(want));
    nudge_snap("button");
    check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
    {                                                   /* a button with a job says what it did, as before (FX in a patch
                                                     * with an FX rack goes to the effects instead: fx_suite) */
        uint32_t i, j = 4u;
        for (i = 1; i < 4u; i++)
            if (panel_btn_job(B[i]))
                j = i;
        if (j < 4u) {
            tap(PANEL_BTN_ID[B[j]]);
            check("  a patch button with a job: no nudge, its state", strstr(msg_text, MSG_NOT_USED) == 0
                  && (strstr(msg_text, MSG_ON) || strstr(msg_text, MSG_OFF)));
            tap(PANEL_BTN_ID[B[j]]);
            later(1500);
        }
    }

    stepped = presets_stepped;                          /* PRESET with an empty bank (#212) */
    bank_mask = 0;
    patch_enc(1);
    loop();
    check("HOME + PRESET, the bank empty: BANK EMPTY, no patch stepped", presets_stepped == stepped && nudged(MSG_BANK_EMPTY));
    nudge_snap("bank-empty");
    check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
    tap(BTN_GLO);
    enc(6, 1);
    check("  PRESET in the menu, the bank empty: BANK EMPTY", page == PAGE_MENU && presets_stepped == stepped && nudged(MSG_BANK_EMPTY));
    later(NUDGE_MS + 100u);
    bank_mask = bank0;

    enc(0, -1);                                         /* (TIME back round to SYSTEM, ALGO back round to GUIDE) */
    enc(1, -1);
    check("(the menu's SYSTEM > GUIDE)", page == PAGE_MENU && menu_pg == MP_GUIDE);
    nudge_snap("guide-env-before");
    tap(BTN_ENV);                                       /* ENV in the settings menu: the environment (D-249) */
    check("ENV in the settings menu opens the environment", page == PAGE_ENV && trail_n == 2);
    tap(BTN_HOME);
    check("  HOME: back to the menu, on the page it was on", page == PAGE_MENU && menu_pg == MP_GUIDE && on_screen("PRESS OCT- + OCT+"));
    tap(BTN_HOME);
    check("  HOME: SYSTEM's first page", page == PAGE_MENU && menu_pg == MP_PANEL);
    tap(BTN_HOME);
    check("  HOME: the device page", page == 0u);

    check("(808 KIT for the SEQ page)", load("808 KIT") == 0);
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    if (eng_transport_running())
        tap(BTN_PLAY);
    tap(BTN_SEQ);
    later(300);
    {
        int oct = octave, pg = seq_pg;
        check("(the SEQ page on a track of 16 steps or fewer)", page == PAGE_SEQ && seq_module() >= 0 && seq_len(seq_module()) <= 16);
        tap(BTN_OCT_UP);
        check("OCT+ on a SEQ page of 16 steps: ALL 16 STEPS SHOWN, no page, no octave", nudged(MSG_ALL_STEPS_SHOWN)
              && seq_pg == pg && octave == oct);
        nudge_snap("seq-16");
        tap(BTN_OCT_DOWN);
        check("  OCT- the same", nudged(MSG_ALL_STEPS_SHOWN) && seq_pg == pg && octave == oct);
        check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
    }
    tap(BTN_SEQ);

    check("(the arm-unreached fixture: two Voicings, one on Main's keys, a Drum map with no keys cable)",
          load_fixture("build/panel-fixtures/arm-unreached.m1p") == 0);
    patch_label = "ARM UNREACHED";
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    pages_ensure();
    {
        uint32_t reach = 0, none = 0;
        for (d = 0; d < pg_ndev; d++) {
            int m = pg_dev[d].module, t = m >= 0 ? eng_type((uint32_t)m) : -1;
            if (t != T_DRUMMAP && t != T_MIXER)
                continue;
            pages_focus(d, 0);
            loop();
            later(1500);
            arm0 = m64(eng_arm_mask_get());
            tap(BTN_SEL);
            if (t == T_MIXER) {
                check("SEL on a device with no keys input: NOTHING HERE TAKES KEYS (D-235), the armed set kept",
                      nudged(MSG_NOTHING_TAKES_KEYS) && m64(eng_arm_mask_get()) == arm0);
                none++;
            } else {
                check("SEL on a Drum map no keys cable reaches: NO KEYS REACH THIS DEVICE (#215), the armed set kept",
                      !m64(env_listeners(d)) && nudged(MSG_NO_KEYS_REACH) && m64(eng_arm_mask_get()) == arm0);
                nudge_snap("no-keys");
                check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
                reach++;
            }
        }
        check("  (each kind seen: the Drum map, the Mixer)", reach == 1u && none == 1u);
        tap(BTN_ENV);                                   /* the same on an environment row */
        for (d = 0; d < pg_ndev; d++)
            if (pg_dev[d].module >= 0 && eng_type((uint32_t)pg_dev[d].module) == T_DRUMMAP)
                break;
        while (pg_cur_dev != d && pg_cur_dev < pg_ndev) {
            uint32_t was = pg_cur_dev;
            enc(0, pg_cur_dev < d ? 1 : -1);
            if (pg_cur_dev == was)
                break;
        }
        tap(BTN_SEL);
        check("  on its environment row too", page == PAGE_ENV && pg_cur_dev == d && nudged(MSG_NO_KEYS_REACH));
        tap(BTN_HOME);
    }

    check("(the engine-unreached fixture: Monolith D and basic poly, no keys cable into either)",
          load_fixture("build/panel-fixtures/engine-unreached.m1p") == 0);
    patch_label = "ENGINE UNREACHED";
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    pages_ensure();
    {
        uint32_t mono = 0, poly = 0, main = 0;
        for (d = 0; d < pg_ndev; d++) {
            int m = pg_dev[d].module;
            if (m >= 0 && eng_type((uint32_t)m) == T_FM1) {
                check("Main carries no mark (the extras' track byte 0xFF)", !pg_dev[d].unreached);
                main++;
                continue;
            }
            if (m >= 0)
                continue;
            check("  an engine no keys cable reaches carries the editor's mark (ENG_KEYS_UNREACHED, D-905)", pg_dev[d].unreached
                  && pg_dev[d].track == ENG_NO_TRACK);
            pages_focus(d, 0);
            loop();
            later(1500);
            arm0 = m64(eng_arm_mask_get());
            {
                uint64_t grp = 0;                       /* (a poly engine: its modules keep their group, D-905) */
                for (k = 0; k < pg_dev[d].nmem; k++)
                    grp |= m64(eng_arms(pg_mem(d, k)));
                tap(BTN_SEL);
                check(grp ? "SEL on a poly engine no keys cable reaches: NO KEYS REACH THIS DEVICE (D-905), the armed set kept"
                          : "SEL on a mono engine no keys cable reaches: NO KEYS REACH THIS DEVICE (#215), the armed set kept",
                      !m64(env_listeners(d)) && !env_armed(d) && nudged(MSG_NO_KEYS_REACH) && m64(eng_arm_mask_get()) == arm0);
                if (grp) {
                    poly++;
                } else {
                    nudge_snap("no-keys-engine");
                    check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
                    mono++;
                }
            }
        }
        check("  (each kind seen: Main, a mono engine, a poly engine)", main == 1u && mono == 1u && poly == 1u);
        tap(BTN_ENV);                                   /* the same on each engine's environment row, mono and poly */
        for (d = 0; d < pg_ndev; d++) {
            if (!pg_dev[d].unreached)
                continue;
            for (k = 0; k < PG_DEVS && pg_cur_dev != d; k++)
                enc(0, pg_cur_dev < d ? 1 : -1);
            arm0 = m64(eng_arm_mask_get());
            later(1500);
            tap(BTN_SEL);
            check("  on its environment row too, the armed set kept", page == PAGE_ENV && pg_cur_dev == d
                  && nudged(MSG_NO_KEYS_REACH) && m64(eng_arm_mask_get()) == arm0);
        }
        tap(BTN_HOME);
    }

    check("(the engine-tracked fixture: basic poly, a Steps track's pitch into its cutoff, no keys cable into it, #633)",
          load_fixture("build/panel-fixtures/engine-tracked.m1p") == 0);
    patch_label = "ENGINE TRACKED";
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    pages_ensure();
    {
        uint32_t seen = 0;
        for (d = 0; d < pg_ndev; d++) {
            uint32_t tr = pg_dev[d].track;
            uint64_t grp = 0;
            if (pg_dev[d].module >= 0)
                continue;
            check("  the engine carries the mark and keeps its track (ENG_KEYS_UNREACHED_TRACK, D-295)", pg_dev[d].unreached
                  && tr < pg_ndev && pg_dev[tr].module >= 0 && eng_type((uint32_t)pg_dev[tr].module) == T_STEPS);
            for (k = 0; k < pg_dev[d].nmem; k++)
                grp |= m64(eng_arms(pg_mem(d, k)));
            check("  (a poly engine: its modules keep their group)", grp != 0u);
            pages_focus(d, 0);
            loop();
            later(1500);
            arm0 = m64(eng_arm_mask_get());
            tap(BTN_SEL);
            check("SEL on a poly engine a track drives through other cables: NO KEYS REACH THIS DEVICE (#633), the armed set kept",
                  !m64(env_listeners(d)) && !env_armed(d) && nudged(MSG_NO_KEYS_REACH) && m64(eng_arm_mask_get()) == arm0);
            seen++;
        }
        check("  (the engine seen)", seen == 1u);
        tap(BTN_HOME);
    }

    check("(ORACLE V for sandbox mode)", load("ORACLE V") == 0);   /* sandbox mode's nudges (D-232) */
    patch_label = "ORACLE V";
    pv_gen++;
    trail_n = 0;
    page_show(0);
    screen_patch();
    later(2000);
    cfg.midi_out = 1;
    m1_live(1);
    loop();
    check("(sandbox mode)", sb_on && page == 0u);
    {
        static const struct { uint32_t id; const char *say; } SBN[5] = {
            {BTN_SEQ, MSG_SANDBOX_SEQ}, {BTN_ENV, MSG_SANDBOX_ENV}, {BTN_REC, MSG_SANDBOX_REC},
            {BTN_SAVE, MSG_SANDBOX_SAVE}, {BTN_SEL, MSG_SANDBOX_ARM}};
        uint32_t i;
        for (i = 0; i < 5u; i++) {
            int from = mlen;
            sv = saved;
            m1_live(1);
            tap(SBN[i].id);
            snprintf(want, sizeof want, "%s in sandbox mode: %s, its CC out, nothing here", i == 3u ? "SAVE" : i == 4u ? "SEL"
                     : i == 2u ? "REC" : i == 1u ? "ENV" : "SEQ", SBN[i].say);
            check(want, nudged(SBN[i].say) && sent(from, 0xB0u, BTN_CC[SBN[i].id], 127u) && page == 0u && saved == sv
                  && !seq_rec && sb_on);
            if (i == 0u)
                nudge_snap("sandbox-seq");
        }
        m1_live(1);
        check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
        m1_live(1);
        tap(BTN_GLO);                                   /* the menu in sandbox mode: ENV nudges, SAVE keeps its job */
        tap(BTN_ENV);
        check("  ENV in the menu in sandbox mode: the nudge, the environment does not open (D-232)", page == PAGE_MENU
              && nudged(MSG_SANDBOX_ENV));
        sv = saved;
        tap(BTN_SAVE);
        check("  SAVE in the menu in sandbox mode: saves and closes it", saved == sv + 1 && page == 0u);
    }
    later(NUDGE_MS + 100u);
    m1_live(1);
    cfg.midi_out = 0;                                   /* MIDI OUT off: nothing reaches the editor */
    tap(BTN_SEQ);
    check("SEQ in sandbox mode, MIDI OUT off: TURN ON MIDI OUT: GLO>MIDI", nudged(MSG_MIDI_OUT_OFF));
    nudge_snap("midi-out");
    later(NUDGE_MS + 100u);
    m1_live(1);
    msg_text[0] = 0;
    msg_until = 0;
    panel_keys(1u);                                     /* a key: the nudge waits for the loop (D-228) */
    check("  a key: no nudge drawn by the key edge", msg_text[0] == 0);
    panel_keys(0u);
    loop();
    check("  ... the loop shows it", nudged(MSG_MIDI_OUT_OFF));
    later(NUDGE_MS + 100u);
    m1_live(1);
    enc(2, 1);
    check("  K1: the nudge", nudged(MSG_MIDI_OUT_OFF));
    m1_live(1);
    check("  the nudge ends: the screen as a whole redraw", nudge_ends_whole());
    m1_live(0);
    loop();
    check("(sandbox mode ends)", !sb_on);
    m1_live(1);                                         /* sandbox mode begins with MIDI OUT off: the nudge at once */
    loop();
    check("sandbox mode begins, MIDI OUT off: the nudge at once", sb_on && nudged(MSG_MIDI_OUT_OFF));
    m1_live(0);
    loop();
    cfg.midi_out = 1;
    later(NUDGE_MS + 100u);

    teach_suite();
    seq_side_suite();
}
