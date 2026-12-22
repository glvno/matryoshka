/* SPDX-License-Identifier: GPL-3.0-only */
/* Every factory patch while its controls move: each block one parameter of one module takes a new value (its whole range,
 * every module and parameter in turn), modules switch off and on, notes come and go, blocks of every length. One checksum
 * per patch and quarter, to compare two engines. Built twice, with -DENGINE for each engine.c. */
#include <stdio.h>
#include <string.h>
#include "../../firmware/test/lanes_host.h"
#include ENGINE
#include PRESETS
static uint32_t rs = 1u;
static uint32_t rnd(void) { return rs = rs * 1664525u + 1013904223u, rs >> 8; }
int main(void)
{
    static int32_t l[128], r[128];
    static uint8_t bin[4096];
    unsigned t, b, k;
    for (t = 0; t < N_PRESETS; t++) {
        uint64_t h = 1469598103934665603ull;
        if (lz_unpack(PRESET_LIST[t].lz, PRESET_LIST[t].lz_len, bin, sizeof bin) != (int32_t)PRESET_LIST[t].len ||
            eng_load(bin, PRESET_LIST[t].len)) { printf("%2u load failed\n", t); continue; }
        rs = 77u + t;
        eng_transport(1);
        for (b = 0; b < 6000; b++) {
            uint32_t n = b % 5u == 4u ? 1u + rnd() % 128u : 128u;
            if (b % 40u == 1u) eng_note_on(36u + rnd() % 60u, 20000 + (int32_t)(rnd() % 45000u), 1);
            if (b % 40u == 31u) for (k = 36; k < 96; k++) eng_note_off(k, 1);
            if (b % 3u == 0u) {
                uint32_t m = rnd() % E.nmod, ty = E.node[m].type, j;
                if (DEFS[ty].npar && ty != T_FM1 && ty != T_STEPS && ty != T_DELAY && ty != T_OUTPUT) {
                    j = rnd() % DEFS[ty].npar;
                    int32_t lo = def_pmin(&DEFS[ty], j), hi = def_pmax(&DEFS[ty], j);
                    int32_t v = b % 2u ? def_pdef(&DEFS[ty], j) : lo + (int32_t)((int64_t)(hi - lo) * (rnd() % 1001u) / 1000);
                    if (rnd() % 4u == 0u) v = 0 < lo ? lo : 0 > hi ? hi : 0;
                    eng_set_param(m, j, v);
                }
            }
            if (b % 97u == 50u) eng_set_bypass(rnd() % E.nmod, 1);
            if (b % 97u == 90u) for (k = 0; k < E.nmod; k++) if (rnd() % 2u) eng_set_bypass(k, 0);
            eng_render(l, r, n);
            for (k = 0; k < n; k++) { h = (h ^ (uint32_t)l[k]) * 1099511628211ull; h = (h ^ (uint32_t)r[k]) * 1099511628211ull; }
            if (b % 1500u == 1499u) printf("%2u.%u %016llx\n", t, b / 1500u, (unsigned long long)h);
        }
    }
    return 0;
}
