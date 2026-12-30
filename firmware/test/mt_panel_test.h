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
    ct_pick_track(1);
    int base = eng_nmodules() - 1;
    int added = eng_steps_count() == 2 && mt_focus_key() == 1 && seq_module() == eng_steps_module(1);
    check("ENV + black 2 adds one silent Steps track and selects it without playing or switching patches",
          added && eng_fx_count() == 0 && eng_rack_count() == 1 && mt_tone_device() < 0 && !sr_notes(seq_module())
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

    /* The compact track starts dry. A sound brings in its own inserts;
     * requesting FX explicitly restores the complete editable rack. */
    enc(6, 1);
    enc(6, 1);
    check("A wet Monolith preset adds only its active inserts, without losing focus or music",
          eng_fx_count() == 1 && eng_fx_on(0) && mt_panel_home(1, "MONOLITH D")
          && eng_steps_note(seq_module(), 3, 67) == lead && eng_song_len(0) == 1);
    char label[18];
    unsigned tone = mt_tone_device();
    int clean = dn_label(tone, label) && !strchr(label, '*');
    eng_fx_set(0, 0);
    int marked = dn_label(tone, label) && strchr(label, '*');
    eng_fx_set(0, 1);
    check("The compact preset's star follows an insert edit and clears when restored",
          clean && marked && dn_label(tone, label) && !strchr(label, '*'));
    enc(6, -1);
    check("Returning to the dry sound releases its inserts", !eng_fx_count() && mt_focus_key() == 1);
    check("A dry compact preset loads without a star", dn_label(mt_tone_device(), label) && !strchr(label, '*'));
    tap(BTN_ACC);
    check("FX on an empty drawer opens the factory controls without switching effects on",
          eng_fx_count() && !eng_fx_on(0) && pg_cur_dev == pages_dev_of(eng_fx_device(0)));
    ct_pick_track(1);

    /* A PRESET turn on a silent instrument must not make the playing track
     * re-evaluate its unchanged parameters on every block of the glide. */
    eng_steps_set_notes(seq_module(), 0, 0);
    eng_transport(1);
    blocks(16);
    int playing = eng_steps_module(0);
    const inst_t *steps = &inst_pool[E.node[playing].inst0];
    int isolated = steps->effok;
    uint32_t generation = eng_generation();
    for (int turn = 0; turn < 3; turn++) {
        enc(6, 1);
        isolated &= gl.n || gl.nh;
        for (int block = 0; block < GL_BLOCKS; block++) {
            blocks(1);
            isolated &= steps->effok;
        }
    }
    check("Scrolling Monolith presets without a phrase leaves the playing Silver Box track cached",
          isolated && eng_transport_running() && eng_generation() == generation && !sr_notes(seq_module())
          && eng_steps_note(playing, 1, 42) == bass);
    eng_transport(0);
    eng_steps_set_notes(seq_module(), &lead, 1);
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
    eng_mset_t layer = eng_arms(eng_steps_module(0)), second = eng_arms(seq_module());
    mset_or(&layer, &second);
    seq_arm_set(layer);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Assigning the instrument again brings back the same phrase", mt_tone_device() >= 0
          && eng_steps_note(seq_module(), 3, 67) == lead && sr_notes(seq_module()) == 1);
    check("Changing one instrument keeps both tracks armed and the second in view",
          mt_focus_key() == 1 && seq_mod_armed(eng_steps_module(0)) && seq_mod_armed(seq_module()));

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

    /* P03 is still an unedited copy of P02, not a copy of P01. */
    eng_pattern_set_notes(seq_module(), 1, &lead, 1);
    seq_pattern_to(1);
    blocks(2);
    seq_pattern_to(2);
    seq_arm_set(mset_none());
    ct_down(BTN_ENV);
    enc(6, -1);
    ct_up(BTN_ENV);
    blocks(2);
    check("Removing the instrument keeps an unarmed track unarmed", mt_tone_device() < 0
          && !mset_any(eng_arm_mask_get()));
    check("Switching to None keeps the selected pattern and its unedited source",
          eng_pattern() == 2 && eng_pattern_playing(seq_module()) == 2 && eng_pattern_slice(seq_module()) == 1
          && !eng_pattern_has(seq_module(), 2) && eng_steps_note(seq_module(), 3, 67) == lead);

    /* Algo Four has no bare bank to fall back to when the compact rack differs. */
    ct_down(BTN_ENV);
    enc(6, 7);
    ct_up(BTN_ENV);
    enc(6, 1);
    tone = mt_tone_device();
    clean = mt_label(1) && !strcmp(mt_label(1), "ALGO FOUR") && dn_label(tone, label) && !strchr(label, '*');
    if (clean) {
        const uint8_t *row = pg_dev[tone].rows;
        int value = eng_get_param(row[0], row[1]);
        eng_set_param(row[0], row[1], value ? 0 : ENG_ONE);
    }
    check("A compact Algo Four preset gains a star after editing its instrument",
          clean && dn_label(tone, label) && strchr(label, '*'));

    /* A live edit can outgrow the note counts of the original kit's format.
     * The selected pattern and the off-screen cowbell must both survive. */
    if (ct_load("808 KIT")) {
        check("808 Kit loads for the drum swap", 0);
        goto done;
    }
    uint32_t hits[ENG_NOTES_1_26 + 1u], bell = NW(10, 1, 65, 100, 0);
    unsigned count = sizeof hits / sizeof *hits;
    for (unsigned i = 0; i < count; i++)
        hits[i] = NW(i / 9, 1, 80 + i % 9, 97, 0);
    eng_steps_set_notes(seq_module(), &bell, 1);
    eng_pattern_set_notes(seq_module(), 1, hits, count);
    seq_pattern_to(1);
    blocks(2);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Changing kits keeps a long live pattern selected and remaps the other pattern",
          !strcmp(mt_label(0), "909 KIT") && eng_pattern() == 1
          && eng_steps_notes(seq_module(), &notes) == (int)count && !memcmp(notes, hits, sizeof hits)
          && eng_pattern_notes(seq_module(), 0, &notes) == 1 && NW_NOTE(notes[0]) == 69);
    ct_down(BTN_ENV);
    enc(6, -1);
    ct_up(BTN_ENV);
    check("Returning to the 808 restores the original drum pitches",
          !strcmp(mt_label(0), "808 KIT") && eng_pattern_notes(seq_module(), 0, &notes) == 1 && notes[0] == bell);
done:
    ct_reset();
    cfg.layout = 0;
}
