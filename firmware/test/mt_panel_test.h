/* SPDX-License-Identifier: GPL-3.0-only */
/* MODERN, with the installed factory images. Included by panel_test.c after controls_test.h. */
static int mt_panel_home(int key, const char *name)
{
    char label[24];
    if (page || mt_focus_key() != key || pg_cur_dev >= pg_ndev || pg_dev[pg_cur_dev].track >= pg_ndev)
        return 0;
    caps(label, pg_dev[pg_cur_dev].name, pg_dev[pg_cur_dev].nlen, sizeof label - 1u);
    return !strcmp(label, name) && pg_track_mod(pg_dev[pg_cur_dev].track) == seq_module()
        && seq_mod_armed(seq_module());
}

static void mt_panel_suite(void)
{
    static uint8_t before[sizeof pv_bin];
    const uint32_t bass = NW(1, 2, 42, 97, 0), lead = NW(3, 4, 67, 83, 0);
    int stepped = presets_stepped, requests = pal_requests;
    cfg.layout = 1;
    if (ct_load_factory("SILVER BOX") || eng_steps_count() != 1) {
        check("MODERN tracks: factory Silver Box loads with one track", 0);
        goto done;
    }
    int base = eng_nmodules();
    ct_pick_track(1);
    int added = eng_steps_count() == 2 && mt_focus_key() == 1 && seq_module() == eng_steps_module(1);
    check("ENV + black 2 adds one silent Steps track and selects it without playing or switching patches",
          added && eng_nmodules() == base + 1 && mt_tone_device() < 0 && !sr_notes(seq_module())
          && !key_sounding && !page && pal_requests == requests && presets_stepped == stepped);
    if (!added)
        goto done;

    /* Unsaved edits, including a pattern not on screen. The swap must carry them into the new graph. */
    eng_steps_set_notes(eng_steps_module(0), &bass, 1);
    eng_steps_set_notes(seq_module(), &lead, 1);
    eng_pattern_set_notes(seq_module(), 1, &bass, 1);
    eng_song_put(0, 0, 1, 0);
    loop();
    uint32_t len = pv_len;
    memcpy(before, pv_bin, len);
    ct_down(BTN_ENV);
    enc(6, 1);
    check("ENV + PRESET names Monolith D but leaves the silent track alone until ENV comes up",
          msg_until && !strcmp(msg_text, "MONOLITH D") && mt_tone_device() < 0 && pv_len == len
          && !memcmp(before, pv_bin, len) && presets_stepped == stepped);
    ct_up(BTN_ENV);
    int assigned = eng_steps_count() == 2 && eng_nmodules() > base + 1 && mt_tone_device() >= 0;
    check("Releasing ENV installs Monolith D on black 2 with the phrase already written there",
          assigned && mt_label(1) && !strcmp(mt_label(1), "MONOLITH D") && mt_focus_key() == 1
          && eng_steps_note(seq_module(), 3, 67) == lead && eng_song_len(0) == 1 && presets_stepped == stepped);
    if (!assigned)
        goto done;

    ct_pick_track(0);
    check("Black 1 brings the keyboard and SOUND back to Silver Box", mt_panel_home(0, "SILVER BOX")
          && !seq_mod_armed(eng_steps_module(1)) && eng_steps_note(seq_module(), 1, 42) == bass);
    ct_pick_track(1);
    check("Black 2 brings the keyboard and SOUND back to Monolith D", mt_panel_home(1, "MONOLITH D")
          && !seq_mod_armed(eng_steps_module(0)));
    uint32_t home = pg_cur_dev, other = pages_track_device(eng_steps_module(0)), turns = 0;
    int local = 1;
    do {
        enc(0, 1);
        local &= pg_cur_dev != other && pg_dev[pg_cur_dev].track != other;
    } while (++turns <= pg_ndev && pg_cur_dev != home);
    check("SELECT visits this track and shared devices, never the other instrument or its Steps page",
          local && turns > 1 && pg_cur_dev == home && mt_focus_key() == 1);

    /* Oracle V is in the region, not the firmware tier. Lose it between the preview and the actual load. */
    len = pv_len;
    memcpy(before, pv_bin, len);
    uint32_t params = ct_params();
    ct_down(BTN_ENV);
    enc(6, 1);
    int preview = msg_until && !strcmp(msg_text, "ORACLE V");
    host_fr_blank();
    fc_scan();
    ct_up(BTN_ENV);
    host_fr_load();
    fc_scan();
    check("A missing factory instrument leaves the running sound, focus, music and save image intact",
          preview && msg_until && !strcmp(msg_text, "CHECK FACTORY SOUNDS")
          && pv_len == len && !memcmp(before, pv_bin, len) && ct_params() == params
          && mt_panel_home(1, "MONOLITH D") && eng_steps_note(seq_module(), 3, 67) == lead && eng_song_len(0) == 1);

    ct_down(BTN_ENV);
    enc(6, -1);
    preview = msg_until && !strcmp(msg_text, "None") && mt_tone_device() >= 0;
    ct_up(BTN_ENV);
    const uint32_t *notes;
    check("None removes just the instrument: the silent track keeps both phrases and the song",
          preview && eng_steps_count() == 2 && eng_nmodules() == base + 1 && mt_focus_key() == 1 && mt_tone_device() < 0
          && eng_steps_note(seq_module(), 3, 67) == lead && eng_song_len(0) == 1 && eng_song_get(0, 0) == 1
          && eng_pattern_notes(seq_module(), 1, &notes) == 1 && notes[0] == bass);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Assigning the instrument again brings back the same phrase", mt_tone_device() >= 0
          && eng_steps_note(seq_module(), 3, 67) == lead && sr_notes(seq_module()) == 1);

    ct_pick_track(0);
    ct_down(BTN_ENV);
    tap(BTN_LFO);
    ct_up(BTN_ENV);
    check("ENV + LFO asks before removing Silver Box", on_screen("DELETE TRACK?") && eng_steps_count() == 2
          && eng_steps_note(seq_module(), 1, 42) == bass);
    tap(BTN_SEL);
    check("Delete removes black 1 and its music, leaving black 2 on its original key with the song",
          !help_on && eng_steps_count() == 1 && !mt_label(0) && mt_key_of(0) == 1
          && eng_steps_note(eng_steps_module(0), 3, 67) == lead && sr_notes(eng_steps_module(0)) == 1
          && eng_song_len(0) == 1);
    check("Saved track keeps its keyboard position and phrase after loading the rebuilt binary",
          !eng_load(pv_bin, pv_len) && (++pv_gen, mt_ordinal(1) == 0) && mt_ordinal(0) < 0
          && eng_steps_note(eng_steps_module(0), 3, 67) == lead);
    panel_patch_follow();
    ct_pick_track(1);
    int modules = eng_nmodules();
    ct_down(BTN_ENV);
    tap(BTN_REC);
    later(100u);
    tap(BTN_REC);
    ct_up(BTN_ENV);
    check("ENV + REC twice asks before clearing music, without starting a take", on_screen("CLEAR MUSIC?")
          && !seq_rec && eng_steps_note(seq_module(), 3, 67) == lead && eng_song_len(0) == 1);
    tap(BTN_SEL);
    check("Clear music empties the phrase and song but keeps Monolith D playable on black 2",
          !help_on && eng_steps_count() == 1 && eng_nmodules() == modules && mt_panel_home(1, "MONOLITH D")
          && !sr_notes(seq_module()) && !eng_pattern_notes(seq_module(), 1, &notes) && !eng_song_len(0));
done:
    ct_reset();
    cfg.layout = 0;
}
