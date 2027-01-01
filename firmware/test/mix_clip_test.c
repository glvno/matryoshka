/* SPDX-License-Identifier: GPL-3.0-only */
/* cc -O1 firmware/test/mix_clip_test.c -o /tmp/mix_clip_test && /tmp/mix_clip_test */
#include <assert.h>
#include "../src/engine.c"

/* Feed the real Output kernels directly: a one-bit overshoot must be
 * distinguishable from full scale, even when only one frame clips. */
static esig_t signal_in[3][2][ENG_BLOCK];
static int32_t left[ENG_BLOCK], right[ENG_BLOCK];

int main(void)
{
    static node_t nodes[5];
    static uint16_t outputs[] = {0, 1, 2};
    static const esig_t *inputs[3][2];
    static int32_t levels[3][OUTPUT_P_LEVEL + 1];
    E.node = nodes;
    E.outputs = outputs;
    for (unsigned k = 0; k < 3; k++) {
        nodes[k].inst0 = k + 1;
        nodes[k].conn = 1u << OUTPUT_I_R;
        inputs[k][OUTPUT_I_L] = signal_in[k][0];
        inputs[k][OUTPUT_I_R] = signal_in[k][1];
        inst_pool[k + 1].in = inputs[k];
        inst_pool[k + 1].eff = levels[k];
        levels[k][OUTPUT_P_LEVEL] = ENG_ONE;
    }
    E.nout = 1;
    for (unsigned i = 0; i < ENG_BLOCK; i++) {
        signal_in[0][0][i] = ENG_ONE;
        signal_in[0][1][i] = -ENG_ONE;
    }
    out_block(left, right, ENG_BLOCK);
    assert(!mix_clip_serial && left[0] == ENG_ONE && right[0] == -ENG_ONE);
    signal_in[0][0][0]++;
    out_block(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 1 && left[0] == ENG_ONE);
    signal_in[0][0][0]--;
    signal_in[0][1][ENG_BLOCK - 1]--;
    out_block(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 2 && right[ENG_BLOCK - 1] == -ENG_ONE);

    /* Two individually clean tracks. A third can cancel the overage. */
    E.nout = 2;
    for (unsigned k = 0; k < 3; k++) {
        int32_t a = (k == 2 ? -3 : 3) * ENG_ONE / 4;
        for (unsigned i = 0; i < ENG_BLOCK; i++) {
            signal_in[k][0][i] = a;
            signal_in[k][1][i] = -a;
        }
    }
    out_block(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 3 && left[0] == ENG_ONE && right[0] == -ENG_ONE);
    E.nout = 3;
    out_block(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 3 && left[0] == 3 * ENG_ONE / 4 && right[0] == -left[0]);
    E.nout = 2;
    vl_g = ENG_ONE;
    out_block_vel(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 4 && left[0] == ENG_ONE && right[0] == -ENG_ONE);

    static grp_t groups[2];
    E.grp = groups;
    E.ngrp = groups[1].parts = 1;
    E.pv[0].on_stamp = 1;
    E.pv[0].vel = vl_g = ENG_ONE / 2;
    vl_set = ENG_ONE;
    out_block_vel(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 4 && left[0] == 3 * ENG_ONE / 4 && right[0] == -left[0]);

    /* The two stereo writers at settled 50% track levels. */
    static esig_t *ports[2][2];
    E.ntrk = 2;
    for (unsigned t = 0; t < 2; t++) {
        nodes[3 + t].inst0 = 4 + t;
        nodes[3 + t].mix_owner = t + 1;
        nodes[3 + t].mix_exit = 3;
        ports[t][0] = signal_in[t][0];
        ports[t][1] = signal_in[t][1];
        inst_pool[4 + t].out = ports[t];
        mix_set(t, 50);
        mix.gain[t] = mix_gain(50);
    }
    mix_block(ENG_BLOCK);
    for (unsigned t = 0; t < 2; t++)
        mix_part(3 + t, 0, ENG_BLOCK);
    out_block(left, right, ENG_BLOCK);
    assert(mix_clip_serial == 4);
    for (unsigned i = 0; i < ENG_BLOCK; i++)
        assert(left[i] == 3 * ENG_ONE / 4 && right[i] == -left[i]);
    return 0;
}
