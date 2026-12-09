/* SPDX-License-Identifier: GPL-3.0-only */
/* The Wavetable's tables built at load (engine.c wt_build, D-190) and the sine without room (D-1475), on the host
 * (tools/wt_build_test.sh):
 *   - wt_build gives the tables tools/gen_wavetables.py writes (wt_tables.h), every frame, every level, sample for sample;
 *   - with patches (a golden kit with a Wavetable, one without): the load builds the tables after the lines; with the
 *     arena made smaller by a word than the tables need, the patch still loads and plays the sine (eng_wt_short), and at
 *     exactly their size they are built again; a patch without a Wavetable builds none and says nothing.
 *   wt_build_test [WAVETABLE.m1p OTHER.m1p] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lanes_host.h"
#include "../src/engine.c"
#include "wt_tables.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL  "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint8_t *slurp(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    if (!f) {
        perror(path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)*n + 1);
    if (fread(b, 1, (size_t)*n, f) != (size_t)*n)
        exit(2);
    fclose(f);
    return b;
}

/* a block rendered with a note held: the largest sample (the patch plays) */
static int32_t play(void)
{
    static int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    int32_t peak = 0;
    uint32_t b, i;
    eng_note_on(60, 65536, 1);
    for (b = 0; b < 64u; b++) {
        eng_render(l, r, ENG_BLOCK);
        for (i = 0; i < ENG_BLOCK; i++)
            peak = l[i] > peak ? l[i] : -l[i] > peak ? -l[i] : peak;
    }
    eng_note_off(60, 1);
    return peak;
}

int main(int argc, char **argv)
{
    static int16_t t[WT_TOTAL];
    struct timespec a, b;
    uint32_t k, reps = 200;
    memset(t, 0x55, sizeof t);
    wt_build(t);
    for (k = 0; k < WT_TOTAL && t[k] == WT_T[k]; k++)
        ;
    CHECK(k == WT_TOTAL, "wt_build: sample %u is %d, the tables' %d", k, k < WT_TOTAL ? t[k] : 0, k < WT_TOTAL ? WT_T[k] : 0);
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (k = 0; k < reps; k++)
        wt_build(t);
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("ok    wt_build: %u frames x %u levels, %u bytes, as wt_tables.h's; %.0f us a build on this host; the recipe %u B\n",
           WT_FRAMES, WT_MIPS, WT_BYTES, ((double)(b.tv_sec - a.tv_sec) * 1e9 + (double)(b.tv_nsec - a.tv_nsec)) / 1e3 / reps,
           (unsigned)(sizeof WT_CMASK + sizeof WT_CVAL + sizeof WT_FIX));
    if (argc > 2) {
        long nw, no;
        uint8_t *w = slurp(argv[1], &nw), *o = slurp(argv[2], &no);
        uint32_t lines, spare, full = arena_size;
        int32_t built, sine;
        CHECK(eng_load(w, (uint32_t)nw) == 0 && eng_wt && !eng_wt_short(), "%s: loads and builds the tables", argv[1]);
        if (eng_wt) {
            CHECK(!memcmp(eng_wt, WT_T, WT_BYTES), "%s: the tables it built are wt_tables.h's", argv[1]);
            lines = (uint32_t)((const uint8_t *)eng_wt - ((const uint8_t *)eng_arena + ar_lo));
            spare = arena_free() - lines - WT_BYTES;
            built = play();
            arena_size = full - spare - 4u;          /* (a word short of the tables) */
            CHECK(eng_load(w, (uint32_t)nw) == 0 && !eng_wt && eng_wt_short(), "%s: a word short of room, it loads and plays the sine",
                  argv[1]);
            sine = play();
            CHECK(sine > 0 && sine != built, "%s: the sine plays (peak %d; with the tables %d)", argv[1], sine, built);
            arena_size = full - spare;               /* (room for the tables exactly) */
            CHECK(eng_load(w, (uint32_t)nw) == 0 && eng_wt && !eng_wt_short() && play() == built,
                  "%s: with room for the tables exactly, it builds them and plays as before", argv[1]);
            printf("ok    %s: the tables after %u B of lines, %u B of the arena left after them\n", argv[1], lines, spare);
            arena_size = full;
        }
        CHECK(eng_load(o, (uint32_t)no) == 0 && !eng_wt && !eng_wt_short(), "%s: no Wavetable, no tables, nothing said", argv[2]);
    }
    printf("%s  wt_build: %d of %d checks\n", fails ? "FAIL" : "ok", checks - fails, checks);
    return fails ? 1 : 0;
}
