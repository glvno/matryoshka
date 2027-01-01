/* SPDX-License-Identifier: GPL-3.0-only */
/* Included after controls_test.h. PANEL_SNAP_MIXER=file.ppm captures the first bank. */
static void mt_mixer_suite(void)
{
    cfg.layout = 1;
    if (ct_load_factory("SILVER BOX")) {
        check("MIXER: Silver Box loads", 0);
        goto done;
    }
    ct_pick_track(3);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    ct_pick_track(10);
    ct_pick_track(5);
    ct_pick_track(0);
    later(2000);
    if (eng_steps_count() != 4 || mt_ordinal(3) != 1 || mt_ordinal(10) != 2 || mt_ordinal(5) != 3) {
        check("MIXER: sparse tracks 1, 4, 11, 6 load in that order", 0);
        goto done;
    }
    uint8_t list[PG_DEVS];
    uint32_t count = mt_list(list), params = ct_params(), m, j;
    int32_t v;
    int sent = param_now;
    for (uint32_t i = 0; i < count && pg_cur_dev != MT_MIXER; i++)
        enc(0, 1);
    check("SELECT reaches MIXER after the real devices without adding a numbered shortcut",
          pg_cur_dev == MT_MIXER && mt_device((int)count) < 0 && on_screen("MIXER") && on_screen("1-4")
          && on_screen("1 SILVER") && on_screen("4 MONO") && on_screen_whole("%"));
    if (pg_cur_dev != MT_MIXER)
        goto done;
    eng_mset_t arms = eng_arm_mask_get();
    int first = eng_steps_module(0), fourth = eng_steps_module(1);
    held_key(BTN_PLAY, ct_black(3));
    check("MIXER: black 4 mutes the second instrument, even with no notes",
          eng_steps_muted(fourth) && !eng_steps_muted(first) && !sr_notes(fourth));
    held_key(BTN_PLAY, ct_white(3));
    held_key(BTN_PLAY, ct_black(1));
    held_key(BTN_PLAY, ct_white(2));
    check("MIXER: white 4 solos through the gaps; both empty keys leave the solo alone",
          eng_steps_muted(first) && !eng_steps_muted(fourth) && eng_steps_count() == 4);
    held_key(BTN_PLAY, ct_white(0));
    held_key(BTN_PLAY, ct_white(0));
    check("MIXER: moving and releasing solo restores the original mute without moving focus, arming or starting",
          !eng_steps_muted(first) && eng_steps_muted(fourth) && !eng_steps_muted(eng_steps_module(2))
          && !eng_steps_muted(eng_steps_module(3)) && pg_cur_dev == MT_MIXER && mt_focus_key() == 0
          && mset_eq(arms, eng_arm_mask_get()) && !eng_transport_running());
    held_key(BTN_PLAY, ct_black(3));
    later(2000);
    enc(2, -25);
    enc(5, -42);
    check("K1 and K4 change only their own levels, not the instrument parameters",
          mix_level(0) == 75 && mix_level(1) == 58 && on_screen_whole("75") && on_screen_whole("58")
          && mt_focus_key() == 0 && ct_params() == params && param_now == sent + 2);
    snap_to(getenv("PANEL_SNAP_MIXER"));
    mix_clip_serial++;
    loop();
    later(950);
    check("A short clip replaces the footer, leaving the mixer levels visible",
          on_screen_whole("MIX CLIP") && on_screen_whole("75") && !on_screen("HELP: OCT-+OCT+"));
    snap_to(getenv("PANEL_SNAP_CLIP"));
    later(100);
    check("The normal footer returns after a second without another hit",
          !on_screen("MIX CLIP") && on_screen("HELP: OCT-+OCT+"));
    mix_clip_serial++;
    loop();
    mix_clip_serial++;
    later(600);
    check("Repeated clipping suggests lowering the tracks", on_screen_whole("MIX CLIP: LOWER TRACKS"));
    snap_to(getenv("PANEL_SNAP_CLIP_ADVICE"));
    enc(2, -1);
    check("Turning a mixer knob shortens the warning immediately", on_screen_whole("MIX CLIP") && on_screen_whole("74"));
    enc(2, 1);
    sent += 2;
    mix_clip_serial++;
    later(700);
    check("More hits extend the warning without repeating the advice", on_screen_whole("MIX CLIP"));
    eng_overload = 1;
    loop();
    check("Recovery takes priority over mix clipping", on_screen("OVERLOAD: RECOVERING") && !on_screen("MIX CLIP"));
    eng_overload = 0;
    loop();
    enc(3, -10);
    enc(4, -10);
    enc(1, 1);
    later(2000);
    enc(3, -15);
    check("ALGO bank 5-8 keeps key 6 on K2 and empty positions do not move another level",
          on_screen("5-8") && on_screen("6 NONE") && mix_level(0) == 75 && mix_level(1) == 58
          && mix_level(2) == 100 && mix_level(3) == 85);
    enc(1, 1);
    later(2000);
    enc(4, -110);
    enc(5, -30);
    later(2000);
    check("ALGO bank 9-11 puts key 11 on K3, clamps to zero and leaves K4 empty",
          on_screen("9-11") && on_screen("11 NONE") && mix_level(2) == 0 && mix_level(3) == 85
          && mix_level(0) == 75 && mix_level(1) == 58 && ct_params() == params && param_now == sent + 4);
    enc(1, 1);
    learn_mode(1);
    enc(2, -1);
    check("MIXER wraps and offers no MIDI learn or ordinary CC parameter target",
          learn_live() == 1 && mix_level(0) == 75 && pages_set_unit(0, 0, &m, &j, &v) < 0);
    learn_mode(0);
    tap(BTN_PLAY);
    tap(BTN_REC);
    held_key(BTN_PLAY, ct_white(3));
    check("A live take keeps running on the armed track while another instrument is soloed",
          seq_rec && eng_transport_running() && eng_steps_muted(first) && !eng_steps_muted(fourth)
          && mset_eq(arms, eng_arm_mask_get()) && mt_focus_key() == 0 && pg_cur_dev == MT_MIXER);
    held_key(BTN_PLAY, ct_white(3));
    enc(2, -1);
    check("A live take cannot record a mixer turn as motion or change its level",
          seq_rec && mix_level(0) == 75 && !seq_lrec[0].on && param_now == sent + 4);
    tap(BTN_REC);
    tap(BTN_PLAY);
    enc(0, 1);
    check("SELECT after MIXER wraps to the first real device without changing track",
          pg_cur_dev == list[0] && pages_now() && mt_focus_key() == 0);
    for (int i = 0; i < 6; i++) {
        mix_clip_serial++;
        later(600);
        if (i == 1)
            check("Another clip episode on a device page offers advice again", on_screen_whole("MIX CLIP: LOWER TRACKS"));
    }
    check("Continuous clipping returns to the compact warning even without a turn", on_screen_whole("MIX CLIP"));
    snap_to(getenv("PANEL_SNAP_CLIP_DEVICE"));
    later(1100);
    ct_pick_track(3);
    enc(6, 1);
    check("PRESET keeps the mixer level", mix_level(1) == 58);
    ct_down(BTN_ENV);
    enc(6, -1);
    ct_up(BTN_ENV);
    check("Removing the instrument leaves the track fader in place", mt_tone_device() < 0 && mix_level(1) == 58);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Installing an instrument keeps this and the other tracks' levels",
          mt_tone_device() >= 0 && mix_level(0) == 75 && mix_level(1) == 58 && mix_level(2) == 0 && mix_level(3) == 85);
    check("Reloading the saved patch preserves the level of each sparse key",
          !eng_load(pv_bin, pv_len) && mix_level(0) == 75 && mix_level(1) == 58 && mix_level(2) == 0 && mix_level(3) == 85);
    pv_gen++;
    check("A level in the eight-byte TRACK 11 name keeps its key", mt_ordinal(10) == 2);
done:
    ct_reset();
    cfg.layout = 0;
}
