/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* Idle parts' checks are staggered (#434): an idle part runs every IDLE_CHECK-th block to check it is still silent, and no
 * two idle parts run their check in the same block (the FM-1's POLY_MAX_VOICES parts fit IDLE_CHECK slots).
 *   idle_test NAME.m1p NAME.ev        (tools/golden.sh runs it on the idle-stagger kit)
 * .ev as host_test reads it: "frame on NOTE VEL [CH]" / "frame off NOTE [CH]", frames multiples of ENG_BLOCK, "end FRAMES". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/engine.c"

static int32_t l[ENG_BLOCK], r[ENG_BLOCK];

/* The two eight-part groups of idle-stagger play the same chord. Release a middle
 * note on the second instrument only. No held key should disappear with that tail. */
static int elastic(const uint8_t *patch, uint32_t len)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        if (eng_load(patch, len) || E.ngrp != 2)
            return 1;
        grp_t *a = &E.grp[1], *b = &E.grp[2];
        b->assign = (uint8_t)mode;
        for (unsigned i = 0; i < 8; i++) {
            group_on(a, 60 + i, ENG_ONE);
            group_on(b, 60 + i, ENG_ONE);
        }
        for (int i = 0; i < 10; i++)
            eng_render(l, r, ENG_BLOCK);
        group_off(b, 63);
        eng_render(l, r, ENG_BLOCK);
        if (!eng_shed())
            return 1;
        eng_render(l, r, ENG_BLOCK);
        pv_t *tail = &E.pv[b->pv0 + 3];
        if (a->shed || b->shed != 8 || !tail->skip || tail->on)
            return 1;
        for (unsigned i = 0; i < 40; i++) {
            group_on(b, 70 + i, ENG_ONE);
            eng_render(l, r, ENG_BLOCK);
            if (tail->on || !tail->skip)
                return 1;
        }
        eng_restore_part();
        eng_render(l, r, ENG_BLOCK);
        if (tail->on || b->shed)
            return 1;
        group_on(b, 115, ENG_ONE);
        eng_render(l, r, ENG_BLOCK);
        if (!tail->on || tail->note != 115 || tail->skip)
            return 1;
        for (int i = 0; i < 14; i++) {
            if (!eng_shed())
                return 1;
            eng_render(l, r, ENG_BLOCK);
        }
        if (eng_shed() || a->available != 1 || b->available != 1)
            return 1;
        /* The last voices still play when overload mutes the output. Their releases
         * must not keep the silent retry over budget or cost the next note a voice. */
        overload_release();
        eng_render(l, r, ENG_BLOCK);
        if (cap_count() || a->available != 1 || b->available != 1)
            return 1;
        for (unsigned u = 1; u <= 2; u++) {
            unison_switch(b, u);
            group_on(b, 120, ENG_ONE);
            eng_render(l, r, ENG_BLOCK);
            for (unsigned j = 0; j < b->parts; j++)
                if (!!E.pv[b->pv0 + j].on == !!(b->shed >> j & 1u))
                    return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    FILE *f;
    long np, frame, pos = 0, total = 0, blk = 0, checks = 0, worst = 0;
    uint8_t *patch, was[ENG_NPV];
    uint16_t last[ENG_NPV];
    char kind[16];
    unsigned note, vel;
    uint32_t k, v;
    int rc;
    if (argc < 3) {
        fprintf(stderr, "usage: idle_test NAME.m1p NAME.ev\n");
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    np = ftell(f);
    fseek(f, 0, SEEK_SET);
    patch = malloc((size_t)np);
    if (fread(patch, 1, (size_t)np, f) != (size_t)np)
        return 2;
    fclose(f);
    if ((rc = eng_load(patch, (uint32_t)np)) != 0) {
        fprintf(stderr, "eng_load failed (%d)\n", rc);
        return 1;
    }
    for (k = 0; k < ENG_NPV; k++)
        last[k] = 0xFFFFu;
    f = fopen(argv[2], "r");
    if (!f)
        return 2;
    for (;;) {
        int more = fscanf(f, "%ld %15s", &frame, kind) == 2;
        if (!more)
            break;
        if (!strcmp(kind, "end"))
            total = frame;
        for (; pos < frame; pos += ENG_BLOCK, blk++) {
            long n = 0;
            for (k = 0; k < ENG_NPV; k++)
                was[k] = E.pv[k].idle;
            eng_render(l, r, ENG_BLOCK);
            for (k = 1; k <= E.ngrp; k++)
                for (v = 0; v < E.grp[k].parts; v++) {
                    uint32_t i = E.grp[k].pv0 + v;
                    if (!was[i] || E.pv[i].gate) {              /* not idle, or woken by a note: its checks start again */
                        last[i] = 0xFFFFu;
                        continue;
                    }
                    if (E.pv[i].skip)
                        continue;
                    n++;
                    if (last[i] != 0xFFFFu && blk - last[i] != (long)IDLE_CHECK) {
                        printf("FAIL block %ld: part %u checked %ld blocks after its last check\n", blk, (unsigned)i, blk - last[i]);
                        return 1;
                    }
                    last[i] = (uint16_t)blk;
                }
            checks += n;
            if (n > worst)
                worst = n;
            if (n > 1) {
                printf("FAIL block %ld: %ld idle parts run their check\n", blk, n);
                return 1;
            }
        }
        if (!strcmp(kind, "on")) {
            if (fscanf(f, "%u %u", &note, &vel) == 2)
                eng_note_on(note, (int32_t)(vel * 65536u / 127u), 1);
        } else if (!strcmp(kind, "off")) {
            if (fscanf(f, "%u", &note) == 1)
                eng_note_off(note, 1);
        }
        while ((rc = fgetc(f)) != EOF && rc != '\n')
            ;
    }
    fclose(f);
    if (!total || !checks) {
        printf("FAIL: %ld frames, %ld checks\n", total, checks);
        return 1;
    }
    printf("ok   idle checks: %ld in %ld blocks, at most %ld in a block\n", checks, blk, worst);
    if (elastic(patch, (uint32_t)np)) {
        puts("FAIL elastic polyphony: tail selection, temporary capacity, recovery or unison");
        return 1;
    }
    puts("ok   elastic polyphony: four allocation modes, both unison modes and one voice left per group");
    free(patch);
    return 0;
}
