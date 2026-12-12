/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/golden.sh: a latched fill (#1903), the C engine alone. The kit golden.ts writes (steps-fill-latch-trig.m1p: a
 * 4-step track at 120 bpm, a note on step 1 and a FILL note on step 3, its trig straight out on the left) is played for
 * five passes in each case below; the FILL note's hits are counted per pass and checked:
 *   - held for the whole render (eng_fill 1): every pass;
 *   - latched (eng_fill 2) half way through step 2 of pass 1: pass 1 only (the pass it was latched in, then it ends);
 *   - latched on pass 3's step 4, after its FILL note: no pass (it ends with that pass);
 *   - latched while stopped, then started: pass 1 only (the start is no pass's end);
 *   - latched and then ended before step 3 (held, let go: eng_fill 1 then 0): no pass;
 *   - latched before step 3, stopped and started again: no pass (a stop ends it);
 * and eng_fill_on says 2 while it is latched and 0 once the pass ended. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lanes_host.h"
#include "../src/engine.c"

#define STEP 5514u                                  /* (one step, 1/16 at 120 bpm) */
#define PASSES 5u
#define TOTAL (PASSES * 4u * STEP + 4u * STEP)

static int32_t l[TOTAL + 128u], r[TOTAL + 128u];

/* render from sample `from` to `to` (whole blocks) */
static uint32_t render_to(uint32_t from, uint32_t to)
{
    for (; from < to; from += 128u)
        eng_render(l + from, r + from, 128u);
    return from;
}

/* the FILL note's hits in each pass (steps counted from sample `start`, where the transport started) */
static void count(uint32_t *fills, uint32_t start)
{
    int32_t top = 0;
    uint32_t i;
    memset(fills, 0, PASSES * sizeof *fills);
    for (i = 0; i < TOTAL; i++)
        top = l[i] > top ? l[i] : top;
    for (i = start; i < TOTAL; i++)
        if (l[i] > top / 2 && (i == start || l[i - 1] <= top / 2)) {
            uint32_t k = (i - start + STEP / 2u) / STEP;
            if (k % 4u == 2u && k / 4u < PASSES)
                fills[k / 4u]++;
        }
}

int main(int argc, char **argv)
{
    static const struct { const char *name; uint32_t want; } CASES[] = {
        {"held", 0x1Fu}, {"latched in pass 1", 0x01u}, {"latched after pass 3's fill note", 0}, {"latched stopped", 0x01u},
        {"latched, then held and let go", 0}, {"latched, stopped, started", 0},
    };
    uint8_t *patch;
    long np;
    uint32_t c, p, at;
    int fail = 0;
    FILE *f;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: fill_latch_test steps-fill-latch-trig.m1p\n");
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
        uint32_t fills[PASSES], got = 0, start = 0;
        int ok = 1;
        memset(l, 0, sizeof l);
        if (eng_load(patch, (uint32_t)np))
            return 2;
        eng_fill(0);
        at = 0;
        switch (c) {
        case 0:
            eng_fill(1);
            eng_transport(1);
            break;
        case 1:
            eng_transport(1);
            at = render_to(at, STEP + STEP / 2u);
            eng_fill(2);
            at = render_to(at, at + 128u);
            ok &= eng_fill_on() == 2;
            break;
        case 2:
            eng_transport(1);
            at = render_to(at, 2u * 4u * STEP + 3u * STEP + STEP / 2u);
            eng_fill(2);
            break;
        case 3:
            eng_fill(2);
            at = start = render_to(at, 1024u);
            ok &= eng_fill_on() == 2;
            eng_transport(1);
            break;
        case 4:
            eng_transport(1);
            eng_fill(2);
            at = render_to(at, STEP);
            eng_fill(1);
            at = render_to(at, at + 128u);
            eng_fill(0);
            break;
        case 5:
            eng_transport(1);
            at = render_to(at, STEP);
            eng_fill(2);
            at = render_to(at, at + 128u);
            eng_transport(0);
            at = render_to(at, at + 1024u);
            memset(l, 0, sizeof l);
            start = at;
            eng_transport(1);
            break;
        }
        render_to(at, TOTAL);
        if (c != 0)
            ok &= eng_fill_on() == 0;
        count(fills, start);
        printf("%-34s", CASES[c].name);
        for (p = 0; p < PASSES; p++) {
            printf(" %u", fills[p]);
            got |= (fills[p] != 0) << p;
            ok &= fills[p] <= 1u;
        }
        ok &= got == CASES[c].want;
        printf("%s\n", ok ? "" : " (!)");
        fail |= !ok;
        eng_transport(0);
    }
    printf(fail ? "FAIL fill_latch_test: a latched fill does not end with its pass (#1903)\n" : "ok   fill_latch_test\n");
    return fail;
}
