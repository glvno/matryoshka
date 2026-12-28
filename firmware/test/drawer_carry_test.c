/* SPDX-License-Identifier: GPL-3.0-only */
/* #2167: real drawer, pattern store, engine and fade. Compare the sequencer and clock, not the audio: a
 * replacement drops live keys and sounding voices. Host renders are contiguous, not a measure of load time. */
#include <assert.h>
#define main unused_preview_main
#define drw_switch preview_switch
#include "ui_preview.c"
#undef drw_switch
#undef main
#include "../src/pal_fade.h"
#include "../src/factory_tier.h"

#define bank_buf host_drw_buf
#define m1_cur pv_bin
#define m1_cur_len pv_len
#define PAL_LEAD_SAMPLES (20u * ENG_SR / 1000u)
static int m1_engine_load(const uint8_t *p, uint32_t n)
{
    assert(!eng_run);
    return eng_load(p, n);
}
static void fallback_boot(void)
{
    assert(!m1_engine_load(FALLBACK_PATCH, sizeof FALLBACK_PATCH));
    eng_resume();
}
static uint32_t notes[ENG_MAX_NOTES], count, pulses, catches;
static void check_resume(void)
{
    assert(!eng_run && E.nnotes == count && !memcmp(notes, E.trk_note, count * sizeof *notes));
    assert(m1_pat_clean() == 6 && pl_priv == 2);
    assert(eng_steps_muted(E.trk_node[1]) && eng_steps_row_muted(E.trk_node[2], 103));
    assert(!E.kdown[2] && !E.arm_wait && !E.trk_nsnd[0] && !E.trk_nsnd[1] && !E.trk_nsnd[2]);
    pal_fade_resume();
}
#define pal_fade_resume check_resume
#include "../src/drawer_switch.h"
#undef pal_fade_resume

static void load(const char *name)
{
    FILE *f = fopen(name, "rb");
    assert(f);
    pv_len = fread(pv_bin, 1, sizeof pv_bin, f);
    assert(fgetc(f) == EOF);
    fclose(f);
    assert(!eng_load(pv_bin, pv_len) && E.ntrk == 3);
}
static void setup(void)
{
    assert(!preview_logo_region());
    host_pt_init();
    load("build/drawer-carry/none.bin");
    count = E.nnotes;
    memcpy(notes, E.trk_note, count * sizeof *notes);
    for (uint32_t p = 1; p <= 2; p++) {
        pl_out_t s = { m1_up, sizeof m1_up, 0, PT_FNV0 };
        uint32_t id = 0;
        pl_encode(p, &s);
        assert(!pt_put(&id, "TRACKS", m1_up, s.n, 0) && id == p);
    }
    load("build/drawer-carry/every.bin");
    assert(E.nnotes < count && !eng_pattern_has(E.trk_node[0], 1));
    m1_pat_load();
    assert(E.nnotes == count && !memcmp(notes, E.trk_note, count * sizeof *notes));
    pl_priv = 2;
}
static void render(void)
{
    int32_t l[128], r[128];
    assert(eng_run);
    eng_render(l, r, 128);
    if (pal_fade_st)
        pal_fade_half(l, r, 128);
}
static void trace(void)
{
    uint32_t off[8] = {0}, at = 0;
    int32_t edge;
    uint32_t ticks = eng_clock_out(off, 8, &edge), token = eng_link_token(&at);
    assert(ticks <= 1);
    pulses += ticks;
    catches += token != 0;
    printf("%u %u %d %u %u %d %u %u %d %d %d %d", ticks, off[0], edge, token, token ? at : 0,
           eng_run_ticks(), eng_ticks(), E.tick_acc, eng_song(), eng_song_left(), eng_song_cued(), eng_pattern());
    for (uint32_t t = 0; t < E.ntrk; t++) {
        uint32_t m = E.trk_node[t];
        const inst_t *it = steps_inst(m);
        printf(" : %d %d %d %d %d %u %d %u %d %d %u %d %d", eng_song_entry(m), eng_pattern_playing(m),
               eng_pattern_queued(m), eng_steps_pos(m), it->s.stp.count, it->s.stp.visit, E.trk_shift[t], it->s.stp.rep,
               it->s.stp.pend, it->s.stp.half, it->s.stp.pass, eng_steps_muted(m), eng_steps_row_muted(m, 103));
    }
    printf(" hits %u\n", steps_nhits[2]);
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    int ext = !strcmp(argv[1], "external"), pattern = !strcmp(argv[1], "pattern"), cue = !strcmp(argv[1], "cue");
    int stopped = !strcmp(argv[1], "stopped"), reference = !strcmp(argv[2], "reference"), rollback = !strcmp(argv[2], "rollback");
    int frame = 0, bar = 192;
    uint32_t end, len, miss, fresh;
    setup();
    if (pattern)
        eng_song_set(0);
    eng_tempo_global(137);
    eng_meter(2);
    eng_clock_external(ext);
    eng_transport(!stopped);
    while (!stopped && eng_run_ticks() < bar - 30) {
        assert(frame < 4096);
        if (ext && !(frame % 7)) eng_clock_tick();
        frame++;
        render();
    }
    uint32_t old = E.trk_node[0], first = eng_fx_device(eng_rack_first(0));
    uint32_t keep = rd32(pv_bin + drw_extra_at(pv_bin, pv_len, first, &end) + 1u);
    assert(!drw_build(pv_bin, pv_len, bank_buf, &len, sizeof bank_buf, eng_rack_owner(0), &keep, 1, &miss, &fresh));
    if (reference)
        pal_fade_arm(stopped ? -1 : bar);
    else
        drw_switch(len);
    memset(ps_vbuf, 0, sizeof ps_vbuf);           /* drawer builder's borrowed maps do not survive the wait */
    while (eng_run) {
        assert(frame < 4096);
        if (ext && !(frame % 7)) eng_clock_tick();
        frame++;
        if (eng_run_ticks() == bar - 2) {
            if (cue) assert(!eng_song_cue(2));
            if (pattern) eng_pattern_set(1);
        }
        render();
    }
    assert(pal_fade_stopped());
    if (cue) assert(eng_song_cued() == 2);
    if (pattern) assert(eng_pattern_queued(old) == 1);
    if (!stopped && !pattern) assert(eng_song_entry(old) == 1 && eng_song_left() > 0);
    eng_steps_mute(E.trk_node[1], 1);
    eng_steps_row_mute(E.trk_node[2], 103, 1);
    eng_note_on(67, ENG_ONE, 0);
    eng_mset_t arms = eng_arms(old);
    mset_put(&arms, E.trk_node[2]);
    eng_arm_mask(arms);
    assert(E.arm_wait && E.kdown[2]);
    if (ext) eng_clock_tick();                  /* received after the last render, before the load */
    if (!strcmp(argv[2], "double-failure")) {
        bank_buf[0] = pv_bin[0] = 0;
        drw_poll();
        assert(eng_run && E.loaded && !E.ntrk && !pal_fade_st && !drw_len && !m1_edited);
        render();
        return 0;
    }
    if (reference)
        pal_fade_resume();
    else {
        if (rollback) bank_buf[0] = 0;
        drw_poll();
        assert(eng_run && !drw_len && !!m1_edited == !rollback && (E.trk_node[0] == old) == rollback);
        arms = eng_arms(E.trk_node[0]);
        mset_put(&arms, E.trk_node[2]);
        assert(mset_eq(arms, eng_arm_mask_get()));
    }
    eng_note_off(67, 0);
    for (int i = 0; i < 900; i++) {
        if (i == 0 || i == 450) eng_link_catch();
        if (ext && i && !(i % 7)) eng_clock_tick();
        render();
        trace();
    }
    if (!stopped && !ext) assert(pulses && catches == 2);
    /* The ordinary load used by palette switches must not inherit a previous drawer's carry. */
    eng_run = 0;
    assert(!m1_engine_load(pv_bin, pv_len));
    assert(!mset_any(eng_arm_mask_get()) && !eng_steps_muted(E.trk_node[1]) && eng_steps_pos(E.trk_node[0]) == -1);
    assert(eng_song_entry(E.trk_node[0]) == -1 && eng_song_cued() == -1 && eng_pattern_queued(E.trk_node[0]) == -1);
    return 0;
}
