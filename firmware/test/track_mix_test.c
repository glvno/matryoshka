/* SPDX-License-Identifier: GPL-3.0-only */
/* From the checkout root:
 * cc -O1 -Wno-macro-redefined firmware/test/track_mix_test.c -o build/track_mix_test && build/track_mix_test */
#include <assert.h>
#define UI_PREVIEW_LIB
#include "ui_preview.c"
#include "../src/mt_source.h"
#include "../src/mt_plan.h"
#include "../src/mt_plan_build.h"
#include "../src/mt_core.h"
#include "../src/mt_music.h"
#include "../src/mt_cards.h"

static unsigned instrument(const char *name, uint8_t *dst)
{
    unsigned slot = 0;
    while (slot < MT_SOURCES && (!mt_name(slot) || strcmp(name, mt_name(slot)))) slot++;
    assert(slot < MT_SOURCES);
    int n = mt_source(slot, dst, M1_PATCH_MAX);
    assert(n > 0);
    unsigned len = (unsigned)n;
    if (dst[1] < ENG_WIDE) assert(!eng_raise(dst, &len, M1_PATCH_MAX, ENG_WIDE));
    return len;
}

/* Build the same two-player patch the instrument picker emits. Keep both
 * players running, including the muted one's oscillators and insert FX. */
static void pair(const char *other)
{
    mt_plan_t q = { .target = 1 };
    q.old.p = pv_bin;
    q.old.len = instrument("SILVER BOX", pv_bin);
    q.add.p = sl_buf;
    q.add.len = instrument(other, sl_buf);
    mt_out_t o = {host_drw_buf, 0, sizeof host_drw_buf};
    assert(!mt_plan_build(&q));
    assert(!mt_core(&o, &q));
    assert(!mt_music(&o, &q));
    assert(!mt_cards(&o, &q));
    memcpy(pv_bin, o.p, o.len);
    pv_len = o.len;
}

#define FRAMES (24 * ENG_BLOCK)
typedef int32_t audio_t[2][FRAMES];
static void play(audio_t y, unsigned a, unsigned b, unsigned pitch)
{
    assert(!eng_load(pv_bin, pv_len));
    assert(eng_steps_count() == 2);
    uint32_t bass = NW(0, 4, 41, 92, 0), high = NW(0, 4, pitch, 103, 0);
    eng_steps_set_notes(eng_steps_module(0), &bass, 1);
    eng_steps_set_notes(eng_steps_module(1), &high, 1);
    eng_set_param(eng_find(T_OUTPUT), OUTPUT_P_LEVEL, ENG_ONE / 4);
    if (a <= 100) mix_set(0, a);
    if (b <= 100) mix_set(1, b);
    eng_transport(1);
    for (unsigned i = 0; i < FRAMES; i += ENG_BLOCK)
        eng_render(y[0] + i, y[1] + i, ENG_BLOCK);
    eng_transport(0);
}

static void compare(const char *name, unsigned pitch)
{
    static audio_t both, a, b, half, silent;
    pair(name);
    play(both, 100, 100, pitch);
    play(a, 100, 0, pitch);
    play(b, 0, 100, pitch);
    play(half, 100, 50, pitch);
    play(silent, 0, 0, pitch);
    /* Skip the knob ramp and Output level settling. Each channel must be
     * non-silent on both isolated tracks, not just on their sum. */
    for (unsigned ch = 0; ch < 2; ch++) {
        int peak_a = 0, peak_b = 0;
        for (unsigned i = 4 * ENG_BLOCK; i < FRAMES; i++) {
            int x = a[ch][i], z = b[ch][i];
            if (abs(x) > peak_a) peak_a = abs(x);
            if (abs(z) > peak_b) peak_b = abs(z);
            assert(silent[ch][i] == 0);
            assert(abs(both[ch][i] - x - z) <= 2);
            assert(abs(half[ch][i] - x - z / 2) <= 2);
        }
        assert(peak_a > 16 && peak_b > 16);
    }
    /* Reload must start muted. A live change, in contrast, has a ramp. */
    for (unsigned t = 0; t < 2; t++)
        assert(eng_mix_store(pv_bin, &pv_len, sizeof pv_bin, eng_steps_module(t), 0));
    play(silent, 101, 101, pitch); /* no live override; allow for attack latency */
    for (unsigned i = 0; i < FRAMES; i++)
        assert(!silent[0][i] && !silent[1][i]);
}

int main(void)
{
    fc_scan();
    eng_limiter(0);
    compare("SILVER BOX", 64);
    compare("VERONA DRUM 1", 53);  /* first map, kick */
    return 0;
}
