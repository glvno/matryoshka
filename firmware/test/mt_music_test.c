/* SPDX-License-Identifier: GPL-3.0-only */
/* cc -O1 -Wno-macro-redefined firmware/test/mt_music_test.c -o /tmp/mt_music_test */
#include <assert.h>
#define UI_PREVIEW_LIB
#include "ui_preview.c"
#include "../src/mt_plan.h"
#include "../src/mt_music.h"

static unsigned module(uint8_t *p, unsigned at, unsigned type, unsigned key)
{
    p[2]++;
    p[at] = (uint8_t)type;
    p[at + 1] = (uint8_t)((DEFS[type].cvbase >= 0 ? ENG_REC_TEMPLATE : 0) | !!key);
    if (key) eng_put32(p + at + 2, (int32_t)(key << 16));
    return at + eng_rec_size(p, at);
}

/* The first Steps plays a GM map, the second has two-target motion. The
 * replacement's kick is named BD and its own sequence must never come in. */
static unsigned prefix(uint8_t *p, int old, int remove, int silent)
{
    memset(p, 0, 256);
    p[0] = 0xA1;
    p[1] = ENG_MOTION_FMT;
    p[6] = 16;
    p[7] = ENG_FLAG_PATTERNS | ENG_FLAG_LOCKS;
    unsigned at = eng_records_at(p, 256);
    if (!remove) at = module(p, at, T_STEPS, 0);
    if (old) at = module(p, at, T_DRUMMAP, 0);
    at = module(p, at, T_STEPS, 0);
    at = module(p, at, T_OUTPUT, 0);
    if (!old && !remove && !silent) at = module(p, at, T_DRUMMAP, 53);
    return at + eng_side_width(p);
}

#define HIT(k) NW(3, 2, k, 95, ENG_NOTE_COND)
#define WORD(w) (uint8_t)(w), (uint8_t)((w) >> 8), (uint8_t)((w) >> 16), (uint8_t)((w) >> 24)
int main(void)
{
    static const uint8_t music[] = {
        2, 0, 4, WORD(HIT(36)), WORD(ENG_COND_WORD(HIT(36), 65)), WORD(ENG_TIME_WORD(HIT(36), 3, -7)),
        WORD(NW(3, 1, 53, 88, 0)), 2, 1, WORD(NW(1, 1, 36, 100, 0)),
        2, 1, 1, 0, ENG_PAT_8THS | 2, 5,0,0,0,0,0,0,0, 255, 1, 128 | 16, ENG_RT(4, 3), 4, 128 | 36,
        1, 1, 2 | 64, 253,
        1, 2, 1, 2, 3, OUTPUT_P_LEVEL, 2, STEPS_P_GATE, 1, 0, 1, ENG_MOTION | 3, 5 << 5, WORD(12345u)
    };
    static const uint8_t factory[] = {1, 0, 1, WORD(NW(2, 1, 65, 90, 0)), 1, 3, 1, 2, 'B', 'D'};
    uint8_t old[256], add[256], dst[256];
    unsigned a = prefix(old, 1, 0, 0), b = prefix(add, 0, 0, 0);
    memcpy(old + a, music, sizeof music);
    memcpy(add + b, factory, sizeof factory);
    add[6] |= 128;
    add[7] = 0;
    mt_plan_t q = {.old = {old, a + sizeof music, {0,MT_NONE,1,2}, {0}},
                   .add = {add, b + sizeof factory, {0,1,2,3}, {0}}};
    assert(!eng_load(old, q.old.len) && !eng_load(add, q.add.len));
    mt_out_t o = {dst, b, sizeof dst};
    prefix(dst, 0, 0, 0);
    assert(!mt_music(&o, &q) && !eng_load(dst, o.len));
    assert(E.nnotes == 6 && E.trk_note[0] == HIT(53) && E.trk_note[1] == ENG_COND_WORD(HIT(53), 65));
    assert(E.trk_note[2] == ENG_TIME_WORD(HIT(53), 3, -7) && NW_NOTE(E.trk_note[3]) == 36);
    assert(NW_NOTE(E.trk_note[4]) == 36 && NW_NOTE(E.trk_note[5]) == 53 && NW_VEL(E.trk_note[5]) == ACCENT_VEL);
    assert(E.pat_len[0][2] == (16 | ENG_LEN_8THS) && E.pat_rate[0][2] == 0x34);
    assert(E.pat_sel == 2 && E.song == 1 && E.song_pat[0][0] == 66 && E.song_shift[0][0] == -3);
    assert(E.nlk == 1 && E.lk[0].phase == 5 && E.lk[0].v == 12345 && E.lt[0].mod[0] == 2 && E.lt[0].mod[1] == 1);
    o.cap = o.len - 1;
    o.len = b;
    assert(mt_music(&o, &q) == -2);
    o.cap = sizeof dst;
    q.add.len = 0;
    q.silent = 1;
    o.len = prefix(dst, 0, 0, 1);
    assert(!mt_music(&o, &q) && !eng_load(dst, o.len));
    assert(E.nnotes == 6 && E.trk_note[0] == HIT(36) && NW_NOTE(E.trk_note[5]) == 36);
    q.silent = 0;
    q.remove = 1;
    q.old.mm[0] = MT_NONE;
    q.old.mm[2] = 0;
    q.old.mm[3] = 1;
    o.len = prefix(dst, 0, 1, 0);
    assert(!mt_music(&o, &q) && !eng_load(dst, o.len));
    assert(E.nnotes == 1 && E.trk_note[0] == NW(1, 1, 36, 100, 0) && E.song_pat[0][0] == 66);
    assert(E.nlk == 1 && E.lk[0].trk == 0 && E.lt[0].mod[0] == 1 && E.lt[0].mod[1] == 0);
    assert(!memcmp(old + a, music, sizeof music));
    /* Music indices stay byte-sized, even when hidden modules use wide IDs. */
    q.old.mm[2] = ENG_NMOD8_MAX;
    o.len = prefix(dst, 0, 1, 0);
    assert(mt_music(&o, &q) == -1);
    q.old.mm[2] = 0;
    q.old.mm[3] = 257;
    o.len = prefix(dst, 0, 1, 0);
    assert(mt_music(&o, &q) == -1);
    q.old.mm[3] = 1;
    /* A surviving track's second lock target belongs to the removed map. */
    unsigned locks = eng_section_at(old, q.old.len, ENG_SEC_LOCKS);
    old[locks + 6] = 1;
    o.len = prefix(dst, 0, 1, 0);
    assert(mt_music(&o, &q) == -1);
    return 0;
}
