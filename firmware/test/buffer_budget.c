/* SPDX-License-Identifier: GPL-3.0-only */
/* Offline allocation evidence for #824. Includes the production loader and lane hooks; never contacts hardware. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "lanes_host.h"
#include "engine.c"

int main(int argc, char **argv)
{
    uint8_t data[16384];
    int32_t left[ENG_BLOCK], right[ENG_BLOCK];
    const uint32_t notes[] = {60, 64, 67, 71, 72, 76, 79, 83};
    uint64_t hash = 1469598103934665603ull;
    uint32_t peak = 0, compiled_rendered = 0;
    FILE *f;
    if (argc != 2 || !(f = fopen(argv[1], "rb"))) return 2;
    size_t n = fread(data, 1, sizeof data, f);
    if (ferror(f) || !feof(f)) { fclose(f); return 2; }
    fclose(f);
#if ENG_AOT && !ENG_BUF_REUSE
    aot_enabled = 0;  /* independent interpreter reference in the compiled build's non-resting order */
#endif
    int rc = eng_load(data, (uint32_t)n);
    if (rc) { fprintf(stderr, "eng_load %s failed: %d\n", argv[1], rc); return 1; }
    printf("{\"values\":%u,\"physical\":%u,\"arenaBeforeLines\":%u,\"compiledGuard\":%d",
           E.nbuf, E.nphys, arena_free(), aot_buffer_guard(data, (uint32_t)n));
    printf(",\"allocationRule\":%u,\"lineBytes\":[", ENG_BUFFER_ALLOCATION);
    for (uint32_t m = 0; m < (uint32_t)E.nmod; m++) printf("%s%u", m ? "," : "", eng_line_bytes(m));
    printf("]");
#if ENG_AOT
    uint32_t lines = 0;
    for (uint32_t m = 0; m < E.nmod; m++)
        lines += eng_line_bytes(m);
    uint32_t tables = eng_wt ? WT_BYTES : 0u;
    uint32_t sine = sin_full ? 1025u * sizeof(*sin_full) : 0u;
    uint32_t scratch = aot_m ? (uint32_t)sizeof(aot_mem_t) : 0;
    uint32_t offset = aot_m ? (uint32_t)((uint8_t *)aot_m - ((uint8_t *)eng_arena + ar_lo)) : 0;
    uint32_t alignment = (8u - ((ar_lo + lines + tables + sine) & 7u)) & 7u;
    printf(",\"sineCacheBytes\":%u", sine);
    printf(",\"compiledInstances\":%u,\"lineArenaBytes\":%u,\"wtTablesBytes\":%u,\"compiledScratchBytes\":%u,\"compiledScratchOffset\":%u,\"compiledAlignmentBytes\":%u",
           aot_nx, lines, tables, scratch, offset, alignment);
#endif
    /* Chord, stealing, release, idle/wake, partial blocks, and another chord. */
    for (uint32_t b = 0; b < 400; b++) {
        if (b == 2 || b == 330) for (uint32_t k = 0; k < 8; k++) eng_note_on(notes[k], 52000, 1);
        if (b == 120 || b == 370) for (uint32_t k = 0; k < 8; k++) eng_note_off(notes[k], 1);
        uint32_t frames = b % 19 == 0 ? 17 : ENG_BLOCK;
        eng_render(left, right, frames);
#if ENG_AOT
        for (uint32_t x = 0; x < aot_nx; x++) compiled_rendered |= aot_x[x].on;
#endif
        for (uint32_t k = 0; k < frames; k++) {
            hash = (hash ^ (uint32_t)left[k]) * 1099511628211ull;
            hash = (hash ^ (uint32_t)right[k]) * 1099511628211ull;
            uint32_t a = (uint32_t)llabs(left[k]), c = (uint32_t)llabs(right[k]);
            if (a > peak) peak = a;
            if (c > peak) peak = c;
        }
    }
    printf(",\"audioHash\":\"%016llx\",\"peak\":%u,\"laneJobs\":%ld,\"compiledRendered\":%u}\n", (unsigned long long)hash, peak, lh_jobs, compiled_rendered);
    return 0;
}
