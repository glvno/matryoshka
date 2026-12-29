/* SPDX-License-Identifier: GPL-3.0-only */
/* Drive the same panel as panel_test.c with the optional MODERN shortcut map. */
#define main standard_panel_main
#include "panel_test.c"
#undef main

static void track_chords(void)
{
    if (ct_load_factory("SILVER BOX")) {
        check("MODERN 1.46: Silver Box loads", 0);
        return;
    }
    int requests = pal_requests, patches = presets_stepped;
    held_down(BTN_GLO, HL_VIEW_MS + 100u);
    check("GLO offers tracks, not the palette", !pal_view && on_screen("track"));
    ct_key(ct_black(1), 1);
    ct_key(ct_black(1), 0);
    held_up(BTN_GLO);
    check("GLO + black 2 adds a silent track without loading a patch",
          eng_steps_count() == 2 && mt_focus_key() == 1 && mt_tone_device() < 0 && !page && requests == pal_requests);
    ct_down(BTN_GLO);
    enc(6, 1);
    ct_up(BTN_GLO);
    check("GLO + PRESET assigns the new track on release", mt_focus_key() == 1 && mt_label(1)
          && !strcmp(mt_label(1), "MONOLITH D") && presets_stepped == patches && !page);
    ct_down(BTN_GLO);
    tap(BTN_LFO);
    ct_up(BTN_GLO);
    check("GLO + LFO asks before deleting", on_screen("DELETE TRACK?") && eng_steps_count() == 2);
    tap(BTN_HOME);
    ct_down(BTN_GLO);
    tap(BTN_REC);
    later(100);
    tap(BTN_REC);
    ct_up(BTN_GLO);
    check("GLO + REC twice asks before clearing music", on_screen("CLEAR MUSIC?") && !seq_rec);
    tap(BTN_HOME);
}

static void mix_chords(void)
{
    if (!ct_enter(HS_ENV, 0)) {
        check("MODERN 1.46: TRACKS opens", 0);
        return;
    }
    int first = eng_steps_module(0), other = eng_steps_module(1);
    held_key(BTN_PLAY, ct_white(0));
    check("PLAY white is not a second solo shortcut", !eng_steps_muted(other) && !eng_transport_running());
    held_key(BTN_SEL, ct_black(0));
    check("SEL black solos a track", eng_steps_muted(other) && !eng_steps_muted(first));
    held_key(BTN_SEL, ct_black(0));
    check("SEL black restores the track mix", !eng_steps_muted(other));
    tap(BTN_ENV);
    check("ENV returns from TRACKS to the drum grid", page == PAGE_SEQ && seq_map() >= 0);
    held_key(BTN_SEL, ct_black(1));
    check("SEL black solos a kit row", seq_row_soloed(1) && !eng_steps_muted(other));
    held_key(BTN_SEL, ct_black(1));
    tap(BTN_SEQ);
    eng_song_set(0);
    eng_song_put(0, 0, 0, 0);
    eng_song_put(0, 1, 1, 0);
    held_key(BTN_PLAY, ct_black(0));
    check("PLAY black selects the song without starting playback", page == PAGE_SONG && eng_song() == 1 && !eng_transport_running());
    held_key(BTN_SEQ, ct_black(1));
    check("SEQ black mutes on SONG without choosing another song", eng_steps_muted(other) && eng_song() == 1);
    eng_transport(1);
    blocks(16);
    held_key(BTN_PLAY, ct_white(1));
    check("PLAY white cues an entry without stopping playback", eng_song_cued() == 1 && eng_transport_running());
    eng_transport(0);
}

int main(void)
{
    host_pt_init();
    cfg.layout = 1;
    track_chords();
    mix_chords();
    if (ct_enter(HS_DRUM, 0)) {
        bank_mask = ((uint64_t)1 << N_PRESETS) - 1u;
        cur_preset = preset_at("<7PH") - 1u;
        preset_loads = 1;
        held_down(BTN_ENV, HL_VIEW_MS + 100u);
        check("ENV shows the palette", pal_view && hl_b == HL_ENV);
        enc(6, 1);
        held_up(BTN_ENV);
        later(100u);
        check("ENV + PRESET loads a patch, not an instrument", !strcmp(patch_label, "<7PH") && page == PAGE_SEQ && !pal_view);
    } else check("MODERN 1.46: drum grid opens", 0);
    for (int i = 0; i < 4; i++) {
        if (!ct_enter(HS_ENV, 0)) return 1;
        uint32_t mod = (uint32_t)eng_steps_module(0), hit = NW(0, 1, 42, 100, 0);
        eng_steps_set_notes(mod, &hit, 1);
        enc(1, 1);
        enc(5, 1);
        check("TRACKS CLEAR ALL asks for GLO", on_screen("HOLD GLO"));
        ct_down(BTN_GLO);
        if (i == 0) enc(6, 1);
        else if (i == 1) { ct_key(ct_black(0), 1); ct_key(ct_black(0), 0); }
        else tap(i == 2 ? BTN_LFO : BTN_REC);
        later(2400u);
        check("A track chord cannot also confirm CLEAR ALL", eng_steps_note(mod, 0, 42) == hit);
        ct_up(BTN_GLO);
    }
    return failed != 0;
}
