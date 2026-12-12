/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/golden.sh: a ratchet on a swung step (#1902, D-1561, D-1562), the C engine alone. The kit golden.ts writes
 * (steps-ratchet-swing-trig.m1p: a 4-step track, step 1 x2 and step 3 x3, its trig straight out on the left) played
 * from the start at swing 50, 62, 75 and 80 %; each trig rise of the second pass is printed in steps from its start
 * (its step 2, on the grid, sets the step's length), and checked.
 * Before #1902 the hits kept the straight spacing from the late start (fm1.md, H-A): at 75 % step 1's second hit fell
 * on step 2 (2.000), at 80 % after it (2.100), and step 3's last hit after the next pass's start (4.167, 4.266). Now
 * a step's hits divide the time from its swung start to the next step's: step 1 at 75 % is 1.500, 1.750. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lanes_host.h"
#include "../src/engine.c"

#define N_RISE 8u                                   /* steps 0, 1 (two hits), 2, 3 (three hits), the next pass's 0 */
static const struct { int swing; double at[N_RISE]; } CASES[] = {
    {50, {0, 1.000, 1.500, 2, 3.000, 3.333, 3.667, 4}},
    {62, {0, 1.240, 1.620, 2, 3.240, 3.493, 3.747, 4}},
    {75, {0, 1.500, 1.750, 2, 3.500, 3.667, 3.833, 4}},
    {80, {0, 1.600, 1.800, 2, 3.600, 3.733, 3.867, 4}},
};

int main(int argc, char **argv)
{
    static int32_t l[1u << 16], r[1u << 16];
    uint8_t *patch;
    long np;
    uint32_t c, i, m, pos;
    int fail = 0;
    FILE *f;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: ratchet_swing_test steps-ratchet-swing-trig.m1p\n");
        return 2;
    }
    fseek(f, 0, SEEK_END);
    np = ftell(f);
    fseek(f, 0, SEEK_SET);
    patch = malloc((size_t)np);
    if (fread(patch, 1, (size_t)np, f) != (size_t)np)
        return 2;
    fclose(f);
    eng_limiter(0);
    for (c = 0; c < sizeof CASES / sizeof CASES[0]; c++) {
        uint32_t rise[16], nr = 0;
        int32_t top = 0;
        if (eng_load(patch, (uint32_t)np))
            return 2;
        for (m = 0; m < (uint32_t)eng_nmodules() && eng_type(m) != T_STEPS; m++)
            ;
        eng_set_param(m, STEPS_P_SWING, CASES[c].swing << 16);
        eng_transport(1);
        for (pos = 0; pos < sizeof l / sizeof l[0]; pos += 128)    /* (a pass at 120 bpm: 4 x 5514 samples) */
            eng_render(l + pos, r + pos, 128);
        for (i = 0; i < sizeof l / sizeof l[0]; i++)
            top = l[i] > top ? l[i] : top;
        for (i = 0; i < sizeof l / sizeof l[0] && nr < 16u; i++)
            if (l[i] > top / 2 && (!i || l[i - 1] <= top / 2))
                rise[nr++] = i;
        printf("swing %d %%:", CASES[c].swing);
        if (nr < 2u * N_RISE - 1u) {                /* (the second pass: the first step starts with the transport, off the grid) */
            printf(" %u rises, %u expected\n", nr, 2u * N_RISE - 1u);
            fail = 1;
            continue;
        }
        for (i = 0; i < N_RISE; i++) {
            const uint32_t *q = rise + N_RISE - 1u;
            double at = 2.0 * (q[i] - q[0]) / (q[3] - q[0]);
            int ok = at > CASES[c].at[i] - 0.002 && at < CASES[c].at[i] + 0.002;
            printf(" %.3f%s", at, ok ? "" : "(!)");
            fail |= !ok;
        }
        printf("\n");
    }
    printf(fail ? "FAIL ratchet_swing_test: a swung step's ratchet hits are not where #1902 puts them\n" : "ok   ratchet_swing_test\n");
    return fail;
}
