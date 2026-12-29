/* SPDX-License-Identifier: GPL-3.0-only */
/* Included after controls_test.h. The same kit under a track solo and a row solo. */
static void solo_mix_suite(void)
{
    cfg.layout = 1;
    if (ct_load("<7PH") || eng_steps_count() != 2) {
        check("PLAY mix: DRUMS and PATTERN load", 0);
        goto done;
    }
    ct_seq(0, 0, 1);
    int drums = seq_module(), other = eng_steps_module(1);
    if (seq_map() < 0 || seq_rl_n < 3u) {
        check("PLAY mix: first track has a kit", 0);
        goto done;
    }
    uint32_t first = seq_list_note(0), second = seq_list_note(1), third = seq_list_note(2);
    uint32_t notes[] = {NW(0, 64, first, 100, 0) | ENG_NOTE_WRAP, NW(0, 64, second, 100, 0) | ENG_NOTE_WRAP};
    eng_steps_set_notes(drums, notes, 2);
    eng_steps_row_mute(drums, third, 1);
    page_set(PAGE_ENV);
    held_key(BTN_PLAY, ct_white(0));
    page_set(PAGE_SEQ);
    eng_transport(1);
    blocks(16);
    check("PLAY: both drones start on the soloed track", E.trk_nsnd[0] == 2 && eng_steps_muted(other) && !eng_steps_muted(drums));
    held_key(BTN_PLAY, ct_white(1));
    blocks(200);
    check("PLAY: isolating row 2 releases the other sounding drone, keeping the track solo and transport",
          E.trk_nsnd[0] == 1 && E.trk_snd[0][0].key == second && seq_row_soloed(1)
          && seq_solo == 0 && eng_steps_muted(other) && eng_transport_running());
    held_key(BTN_PLAY, ct_white(0));
    page_set(PAGE_ENV);
    held_key(BTN_PLAY, ct_white(0));
    check("PLAY: ending track solo leaves the moved row solo intact", !eng_steps_muted(other) && seq_solo_active()
          && !eng_steps_row_muted(drums, first) && eng_steps_row_muted(drums, second));
    page_set(PAGE_SEQ);
    held_key(BTN_PLAY, ct_white(0));
    check("PLAY: same row restores the pre-solo kit mix", !seq_solo_active() && !eng_steps_row_muted(drums, first)
          && !eng_steps_row_muted(drums, second) && eng_steps_row_muted(drums, third));
done:
    ct_reset();
    cfg.layout = 0;
}
