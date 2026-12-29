/* SPDX-License-Identifier: GPL-3.0-only */
/* MODERN, with the installed factory images. Included after mt_panel_test.h. */
static int mt_capacity_empty(void)
{
    if (ct_load_factory("SILVER BOX") || eng_steps_count() != 1)
        return 0;
    ct_pick_track(0);
    ct_down(BTN_ENV);
    tap(BTN_LFO);
    ct_up(BTN_ENV);
    tap(BTN_SEL);
    return !help_on && !eng_steps_count() && mt_focus_key() < 0;
}

static uint32_t mt_capacity_note(int key)
{
    return NW(key, 1, 48 + key, 93, 0);
}

static void mt_capacity_keys(void)
{
    /* The last key is also the last Steps module, but the others are deliberately out of order. */
    static const int order[] = { 9, 0, 7, 2, 5, 4, 1, 8, 3, 6, 10 };
    int empty = mt_capacity_empty();
    check("Deleting the only track leaves all eleven black keys available", empty);
    if (!empty)
        return;
    int base = eng_nmodules();
    for (int i = 0; i < 11; i++) {
        int key = order[i];
        ct_pick_track(key);
        if (eng_steps_count() != i + 1 || eng_nmodules() != base + i + 1 || mt_focus_key() != key
            || seq_module() != eng_steps_module(i) || mt_tone_device() >= 0 || sr_notes(seq_module()) || key_sounding) {
            check("ENV + black adds exactly one empty, silent Steps track at the chosen key", 0);
            return;
        }
        uint32_t note = mt_capacity_note(key);
        eng_steps_set_notes(seq_module(), &note, 1);
        if (i == 1) {
            host_steps_sync();
            if (eng_load(pv_bin, pv_len)) {
                check("Sparse tracks reload", 0);
                return;
            }
            pv_gen++;
            panel_patch_follow();
            check("Black 10 and black 1 survive reload without filling the gap",
                  mt_ordinal(9) == 0 && mt_ordinal(0) == 1 && mt_ordinal(1) < 0 && mt_ordinal(10) < 0);
        }
    }
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Black 11 takes Monolith D at full track count", eng_steps_count() == 11 && mt_panel_home(10, "MONOLITH D"));
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Replacing the last instrument with Oracle V keeps eleven tracks", eng_steps_count() == 11 && mt_panel_home(10, "ORACLE V"));
    if (eng_load(pv_bin, pv_len)) {
        check("Eleven-track save image reloads", 0);
        return;
    }
    pv_gen++;
    panel_patch_follow();
    int ok = 1;
    for (int key = 0; key < 11; key++) {
        ct_pick_track(key);
        ok &= eng_steps_count() == 11 && mt_focus_key() == key && seq_mod_armed(seq_module())
           && eng_steps_note(seq_module(), key, 48 + key) == mt_capacity_note(key)
           && (key == 10 ? mt_panel_home(key, "ORACLE V") : mt_tone_device() < 0);
    }
    check("After reload each black key recalls its own phrase and only black 11 has an instrument", ok);
}

static void mt_capacity_instruments(void)
{
    static uint8_t before[sizeof pv_bin];
    int maps[MT_SOURCES];
    for (unsigned slot = 0; slot < MT_SOURCES; slot++) {
        if (!mt_name(slot)) continue;
        if (ct_load_factory(mt_name(slot))) {
            check("Original factory patch loads for the keyboard comparison", 0);
            return;
        }
        maps[slot] = seq_map() >= 0;
    }
    if (!mt_capacity_empty()) {
        check("Single-track instrument browser starts from an empty patch", 0);
        return;
    }
    ct_pick_track(0);
    const uint32_t note = NW(2, 1, 36, 97, 0);
    eng_steps_set_notes(seq_module(), &note, 1);
    int turns = 1;
    for (unsigned slot = 0; slot < MT_SOURCES; slot++) {
        const char *name = mt_name(slot);
        if (!name)
            continue;
        char what[96];
        snprintf(what, sizeof what, "ENV + PRESET installs %s alone and keeps the track's phrase", name);
        uint32_t len = pv_len;
        memcpy(before, pv_bin, len);
        ct_down(BTN_ENV);
        enc(6, turns);
        int preview = msg_until && !strcmp(msg_text, name) && pv_len == len && !memcmp(before, pv_bin, len);
        ct_up(BTN_ENV);
        const char *label = mt_label(0);
        int installed = label && !strcmp(label, name);
        check(what, preview && installed && eng_steps_count() == 1 && mt_focus_key() == 0
              && mt_tone_device() >= 0 && (seq_map() >= 0) == maps[slot]
              && eng_steps_note(seq_module(), 2, 36) == note && sr_notes(seq_module()) == 1);
        /* A refusal leaves the dial at the previous sound. Still exercise the rest of the catalogue. */
        turns = installed ? 1 : turns + 1;
    }
    uint32_t len = pv_len;
    memcpy(before, pv_bin, len);
    int tone = mt_tone_device();
    uint32_t params = ct_params();
    tap(BTN_PLAY);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("A swap during playback is refused without changing the instrument, music or save image",
          eng_transport_running() && msg_until && !strcmp(msg_text, "STOP BEFORE SWAPPING")
          && pv_len == len && !memcmp(before, pv_bin, len) && mt_focus_key() == 0
          && tone >= 0 && mt_tone_device() == tone && ct_params() == params
          && eng_steps_note(seq_module(), 2, 36) == note);
    tap(BTN_PLAY);
}

/* The factory mixer's eight tracks share audio paths. A ninth track doesn't
 * own any of them, even when we later replace or delete its instrument. */
static void mt_capacity_shared(void)
{
    if (ct_load_factory("SCROUNGE") || eng_steps_count() != 8) {
        check("Shared mixer fixture loads", 0);
        return;
    }
    int modules = eng_nmodules(), cables = eng_ncables();
    uint32_t note = mt_capacity_note(3);
    eng_steps_set_notes(eng_steps_module(0), &note, 1);
    eng_song_put(0, 0, 1, 0);
    ct_pick_track(8);
    int added = eng_steps_count() == 9 && mt_focus_key() == 8 && mt_tone_device() < 0
             && eng_nmodules() == modules + 1 && eng_ncables() == cables + 1;
    check("An empty track can sit beside a shared mixer", added);
    if (!added) return;
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("The independent track can take an instrument", mt_tone_device() >= 0 && eng_steps_count() == 9);
    mt_delete(8);
    check("Removing just the independent track preserves the shared mixer, notes and song",
          eng_steps_count() == 8 && eng_nmodules() == modules && eng_ncables() == cables
          && eng_steps_note(eng_steps_module(0), 3, 51) == note && eng_song_get(0, 0) == 1);
    mt_delete(0);
    check("Removing one of the shared tracks is refused without changing its music",
          !strcmp(msg_text, "CAN'T SEPARATE TRACK") && eng_steps_count() == 8 && eng_ncables() == cables
          && eng_steps_note(eng_steps_module(0), 3, 51) == note && eng_song_get(0, 0) == 1);
}

static void mt_capacity_suite(void)
{
    cfg.layout = 1;
    mt_capacity_keys();
    mt_capacity_instruments();
    mt_capacity_shared();
    ct_reset();
    cfg.layout = 0;
}
