/* SPDX-License-Identifier: GPL-3.0-only */
/* cc -O1 -Ifirmware/src firmware/test/mt_voice_pool.c -pthread -lm -o build/mt_voice_pool */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lanes_host.h"
#include "engine.c"

/* Each channel plays its own Part -> ADSR. All envelopes feed one shared Output. */
static uint8_t patch[1024];
static unsigned fixture(unsigned groups, const uint8_t *parts, int packed)
{
    memset(patch, 0, sizeof patch);
    patch[0] = 0xa1;
    patch[1] = ENG_CABLE16;
    patch[2] = 2 * groups + 1;
    patch[3] = groups | (packed ? 0x80 : 0);
    patch[4] = 2 * groups;
    unsigned at = 8;
    for (unsigned g = 1; g <= groups; g++) {
        patch[at] = parts[g - 1];
        unsigned src = at + (packed ? 4 : ENG_GROUP_REC - 4);
        patch[src + 1] = g;
        patch[src + 3] = 127;
        if (!packed)
            for (unsigned v = 0; v < ENG_MAX_PARTS; v++) patch[at + 8 + 5 * v] = 100;
        at += packed ? 9 : ENG_GROUP_REC;
    }
    for (unsigned g = 1; g <= groups; g++) {
        if (packed) patch[at++] = g * 17;
        else { patch[at++] = g; patch[at++] = g; }
    }
    at += 6;                                     /* shared Output's membership and empty panel */
    for (unsigned g = 0; g < groups; g++) {
        patch[at++] = T_PART;
        patch[at++] = 0;
        patch[at++] = T_ADSR;
        patch[at++] = ENG_REC_TEMPLATE;
    }
    patch[at++] = T_OUTPUT;
    patch[at++] = 0;
    for (unsigned g = 0; g < groups; g++) {
        patch[at++] = 2 * g;
        patch[at++] = PART_O_GATE;
        patch[at++] = 2 * g + 1;
        patch[at++] = ADSR_I_GATE;
        patch[at++] = 2 * g + 1;
        patch[at++] = ADSR_O_ENV;
        patch[at++] = 2 * groups;
        patch[at++] = OUTPUT_I_L;
    }
    return at + 2;                               /* no side records */
}

static void boundary(unsigned groups, const uint8_t *parts, int packed)
{
    unsigned len = fixture(groups, parts, packed);
    assert(!eng_load(patch, len) && eng_groups() == (int)groups);
    assert(cap_poly == (1u << groups) - 1u);
    int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    eng_render(l, r, ENG_BLOCK);
    uint32_t checked = 0;
    for (unsigned b = 0; b < IDLE_CHECK; b++) {
        eng_render(l, r, ENG_BLOCK);
        unsigned probes = 0;
        for (unsigned i = 1; i <= POLY_MAX_VOICES; i++) {
            assert(E.pv[i].idle);
            if (!E.pv[i].skip) {
                probes++;
                checked |= 1u << (i - 1);
            }
        }
        assert(probes == 1);
    }
    assert(checked == UINT32_MAX);
    unsigned next = 1;
    for (unsigned g = 1; g <= groups; g++) {
        assert(E.grp[g].pv0 == next && E.grp[g].parts == parts[g - 1]);
        for (unsigned v = 0; v < parts[g - 1]; v++, next++) {
            eng_note_on(40 + next, ENG_ONE, g);
            assert(E.pv[next].on && E.pv[next].note == 40 + next);
        }
    }
    assert(next == 33 && cap_full(32) && cap_count() == 32);
    eng_render(l, r, ENG_BLOCK);
    /* Release only the last part. Its tail fades on bit 31, then clears without
     * silencing a neighbour or walking a short group's non-existent copies. */
    const node_t *env = &E.node[2 * groups - 1];
    inst_t *last = &inst_pool[env->inst0 + env->ninst - 1];
    esig_t *out = last->out[ADSR_O_ENV], *other = (last - 1)->out[ADSR_O_ENV];
    assert(out[ENG_BLOCK - 1] > 0 && other[ENG_BLOCK - 1] > 0);
    eng_note_off(72, groups);
    assert(!cap_full(32) && cap_count() == 32);
    voice_cap(ENG_BLOCK, 31);
    assert(cap_cut == (1u << 31) && cap_count() == 31 && E.pv[32].idle);
    assert(out[0] > 0 && !out[ENG_BLOCK - 1]);
    voice_cap(ENG_BLOCK, 0);
    assert(!cap_cut && other[ENG_BLOCK - 1] > 0 && E.pv[31].on);
    for (unsigned i = 0; i < ENG_BLOCK; i++) assert(!out[i]);
    if (groups > 4) {
        patch[8 + (groups - 1) * (packed ? 9 : ENG_GROUP_REC)]++;
        assert(eng_load(patch, len) == -7 && !eng_groups());  /* 33rd part */
    }
}

static void malformed(void)
{
    const uint8_t parts[] = {1,1,1,1,1,1,1,1,1,1,1,1};
    unsigned len = fixture(12, parts, 1);
    assert(eng_load(patch, len) == -1 && !eng_groups());
    len = fixture(11, parts, 1);
    for (unsigned i = 0; i < 8 + 11 * 9; i++)
        assert(eng_load(patch, i) < 0 && !eng_groups());
    arena_size = 12 * sizeof(grp_t) + ENG_INST_BYTES - 1;
    assert(eng_load(patch, len) == -7 && !eng_groups());
    arena_size = ENG_ARENA;
    len = fixture(4, parts, 1);
    patch[8] = 0;
    assert(eng_load(patch, len) == -3);
    patch[8] = 9;
    assert(eng_load(patch, len) == -3);
    patch[8] = 1;
    patch[16] = 9;                                /* malformed packed flaw count */
    assert(eng_load(patch, len) == -3);
    patch[16] = 1;
    assert(eng_load(patch, 21) == -3);            /* truncated flaw */
    patch[16] = 0;
    patch[8 + 4 * 9] = 0x51;                      /* unknown group in the high nibble */
    assert(eng_load(patch, len) == -3 && !eng_groups());
}

static void held_keys(void)
{
    const uint8_t parts[] = {1};
    unsigned len = fixture(1, parts, 1);
    patch[13] = 0;                                /* take every member channel */
    assert(!eng_load(patch, len));
    eng_mpe(15);
    for (unsigned note = 0; note < 128; note++) eng_note_on(note, note ? 0xabcdu : ENG_ONE, 16);
    eng_note_on(127, 0x1234, 2);                  /* full list: oldest drops, other member remains */
    eng_note_off(127, 2);
    assert(E.pv[1].note == 127 && E.pv[1].ch == 16 && E.pv[1].vel == 0xabcd);
    for (unsigned note = 127; note; note--) eng_note_off(note, 16);
    assert(!E.pv[1].on);
    eng_note_on(60, ENG_ONE, 16);
    assert(E.pv[1].vel == ENG_ONE && E.pv[1].ch == 16);
    eng_note_on(65, 0x1234, 2);
    eng_note_off(65, 2);
    assert(E.pv[1].legato && E.pv[1].note == 60 && E.pv[1].vel == ENG_ONE && E.pv[1].ch == 16);

    patch[8] = 2;                                /* poly -> unison retains both member channels */
    assert(!eng_load(patch, len));
    eng_note_on(60, ENG_ONE, 16);
    eng_note_on(65, 0x1234, 2);
    unison_switch(&E.grp[1], 1);
    assert(E.pv[1].note == 65 && E.pv[1].ch == 2 && E.pv[1].vel == 0x1234);
    eng_note_off(65, 2);
    assert(E.pv[2].note == 60 && E.pv[2].ch == 16 && E.pv[2].vel == ENG_ONE);
    eng_mpe(0);
}

int main(void)
{
    const uint8_t four[] = {8,8,8,8}, five[] = {8,8,8,4,4}, eleven[] = {3,3,3,3,3,3,3,3,3,3,2};
    eng_mpe(0);                                  /* device setup can precede the first patch */
    for (int packed = 0; packed <= 1; packed++) {
        boundary(4, four, packed);
        boundary(5, five, packed);
        boundary(11, eleven, packed);
    }
    malformed();
    held_keys();
    puts("ok   group and voice limits, independent tails, held velocities and MPE channels");
    return 0;
}
