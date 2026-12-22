/* SPDX-License-Identifier: GPL-3.0-only */
/* build/ab/fb.m1p with its switch and mixer levels moving every few blocks: a checksum every 200 blocks, and how often a source was fed back */
#include <stdio.h>
#include "../../firmware/test/lanes_host.h"
#include ENGINE
int main(void)
{
    static uint8_t bin[4096];
    static int32_t l[128], r[128];
    FILE *f = fopen("build/ab/fb.m1p", "rb");
    uint32_t len = (uint32_t)fread(bin, 1, sizeof bin, f), b, k, sel = 0, mix = 0, s = 9;
    uint64_t h = 1469598103934665603ull;
    int rc = eng_load(bin, len);
    if (rc) { printf("load %d\n", rc); return 1; }
    for (k = 0; k < E.nmod; k++) {
        if (E.node[k].type == T_SELECT) sel = k;
        if (E.node[k].type == T_MIXER) mix = k;
    }
    for (b = 0; b < 4000; b++) {
        s = s * 1664525u + 1013904223u;
        if (b % 3 == 0) eng_set_param(sel, SELECT_P_POS, (int32_t)(1u + (s >> 16) % 3u) << 16);
        if (b % 5 == 0) eng_set_param(mix, MIXER_P_L2, (s >> 12) & 1u ? 0 : 20000);
        eng_render(l, r, 128);
        for (k = 0; k < 128; k++) h = (h ^ (uint32_t)l[k]) * 1099511628211ull;
        if (b % 200 == 199) printf("%016llx\n", (unsigned long long)h);
    }
    return 0;
}
