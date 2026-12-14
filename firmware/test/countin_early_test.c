/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/golden.sh: a note played just before a count-in's downbeat (#1918), the C engine alone. The kit golden.ts writes
 * (steps-countin-early.m1p: an 8-step track at 120 bpm, 1/16 steps of 5514 samples) records with REC's count-in from a
 * stop (eng_count_start), or play once's (eng_play_once), and a key is played into it some time before the downbeat,
 * where the transport starts. A key reaches the engine at the start of the next block of 128 samples, so a key played
 * 1 ms before the downbeat arrives on it, one played 10 ms before arrives 3 blocks before it (384 samples), 25 ms 8
 * blocks (1024), 60 ms 20 blocks (2560: under half a step, 2757) and 65 ms 22 blocks (2816: over it).
 * Each case checks what the take hands out (eng_steps_took): within half a step before the downbeat the note goes on
 * step 1, one step long unless held longer, its micro timing as QUANTIZE keeps it (100 % snapped; OFF all of its distance
 * in 24ths of a step, 50 % half of it); earlier, or with REC off before the downbeat, nothing.
 * Before #1918 every one of these notes was dropped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lanes_host.h"
#include "../src/engine.c"

#define BLK 128u
#define NOTE 60u

static const struct {
    const char *name;
    uint32_t blocks;   /* blocks before the downbeat the key arrives (0: on the downbeat's block) */
    int32_t held;      /* blocks it is held (from its press) */
    uint32_t quant;    /* ENG_QUANT_* */
    int how;           /* 0 REC's count-in, 1 bar; 1 two bars; 2 play once's; 3 REC off before the downbeat */
    int took;          /* notes recorded */
    int32_t micro;     /* their micro timing (ENG_MICRO_KEEP: snapped) */
    uint32_t len;      /* and length in steps */
} CASES[] = {
    {"1 ms early, 100 %", 0, 4, ENG_QUANT_FULL, 0, 1, ENG_MICRO_KEEP, 1},
    {"10 ms early, 100 %", 3, 4, ENG_QUANT_FULL, 0, 1, ENG_MICRO_KEEP, 1},
    {"25 ms early, 100 %", 8, 4, ENG_QUANT_FULL, 0, 1, ENG_MICRO_KEEP, 1},
    {"1 ms early, OFF", 0, 4, ENG_QUANT_OFF, 0, 1, 0, 1},
    {"10 ms early, OFF", 3, 4, ENG_QUANT_OFF, 0, 1, -2, 1},
    {"25 ms early, OFF", 8, 4, ENG_QUANT_OFF, 0, 1, -4, 1},
    {"25 ms early, 50 %", 8, 4, ENG_QUANT_HALF, 0, 1, -2, 1},
    {"60 ms early, OFF", 20, 4, ENG_QUANT_OFF, 0, 1, -11, 1},
    {"65 ms early (over half a step)", 22, 4, ENG_QUANT_OFF, 0, 0, 0, 0},
    {"500 ms early (an earlier beat)", 172, 4, ENG_QUANT_FULL, 0, 0, 0, 0},
    {"10 ms early, held two steps", 3, 3u + 2u * 5514u / BLK, ENG_QUANT_FULL, 0, 1, ENG_MICRO_KEEP, 2},
    {"25 ms early, two bars", 8, 4, ENG_QUANT_FULL, 1, 1, ENG_MICRO_KEEP, 1},
    {"10 ms early, play once", 3, 4, ENG_QUANT_OFF, 2, 1, -2, 1},
    {"10 ms early, REC off before", 3, 2, ENG_QUANT_FULL, 3, 0, 0, 0},
};

static int32_t l[BLK], r[BLK];

/* the patch loaded, recording on track module m, and the count-in asked for (the case's) */
static void begin(const uint8_t *patch, long np, uint32_t m, uint32_t quant, int how)
{
    if (eng_load(patch, (uint32_t)np))
        exit(2);
    eng_rec_quantize(quant);
    eng_steps_rec(m, 1);
    if (how == 2)
        eng_play_once();
    else
        eng_count_start(how == 1 ? 2u : 1u, 0u);
}

int main(int argc, char **argv)
{
    uint8_t *patch;
    long np;
    uint32_t c, m, down[2];
    int fail = 0;
    FILE *f;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: countin_early_test steps-countin-early.m1p\n");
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
    if (eng_load(patch, (uint32_t)np))
        return 2;
    for (m = 0; m < (uint32_t)eng_nmodules() && eng_type(m) != T_STEPS; m++)
        ;
    for (c = 0; c < 2u; c++) {                   /* the downbeat's block with one bar and with two counted in */
        begin(patch, np, m, ENG_QUANT_FULL, (int)c);
        for (down[c] = 0; !eng_transport_running(); down[c]++)
            eng_render(l, r, BLK);
        down[c]--;
    }
    for (c = 0; c < sizeof CASES / sizeof CASES[0]; c++) {
        uint32_t b, at, press, word, mod, n = 0, len = 0, end = down[CASES[c].how == 1] + 2u * 5514u / BLK + 64u;
        int32_t micro = 0;
        int ok;
        begin(patch, np, m, CASES[c].quant, CASES[c].how);
        at = CASES[c].how == 1 ? down[1] : down[0];
        press = at - CASES[c].blocks;
        for (b = 0; b < end; b++) {
            if (b == press)
                eng_steps_thru(m, NOTE, 100u);
            if (b == press + (uint32_t)CASES[c].held)
                eng_steps_thru(m, NOTE, 0u);
            if (CASES[c].how == 3 && b == at - 1u)
                eng_steps_rec(m, 0);
            eng_render(l, r, BLK);
            if (b == at && !eng_transport_running())
                fail = 1, printf("the transport did not start on block %u\n", at);
        }
        while (eng_steps_took(&mod, &word, &micro)) {
            n++;
            len = NW_LEN(word);
            ok = mod == m && NW_AT(word) == 0u && NW_NOTE(word) == NOTE;
            if (!ok)
                printf("  recorded on step %u (note %u)\n", NW_AT(word) + 1u, NW_NOTE(word));
            fail |= !ok;
        }
        ok = (int)n == CASES[c].took && (!n || (micro == CASES[c].micro && len == CASES[c].len));
        printf("%-34s %u recorded", CASES[c].name, n);
        if (n)
            printf(", micro %d, %u step%s", micro == ENG_MICRO_KEEP ? 0 : micro, len, len == 1u ? "" : "s");
        printf("%s\n", ok ? "" : " (!)");
        fail |= !ok;
        eng_transport(0);
    }
    printf(fail ? "FAIL countin_early_test: a note just before a count-in's downbeat does not land on step 1 (#1918)\n" : "ok   countin_early_test\n");
    return fail;
}
