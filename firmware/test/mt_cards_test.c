/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the binary tail alone with the host's actual engine walkers. */
#include <assert.h>
#define main unused_preview_main
#include "ui_preview.c"
#undef main
#include "../src/mt_plan.h"
#include "../src/mt_cards.h"

static unsigned prefix(uint8_t *p, unsigned modules, unsigned version)
{
    memset(p, 0, 2048);
    p[0] = 0xa1;
    p[1] = version;
    if (version >= ENG_NMOD9) {
        p[2] = modules - 255;
        p[3] = 128;
        p[7] = ENG_FLAG_CABLES3;
    } else p[2] = modules;
    unsigned at = eng_section_at(p, 2048, ENG_SEC_DEVICES);
    assert(at && at < 2048);
    return at;
}

static void input(mt_input_t *in, uint8_t *p, unsigned base)
{
    unsigned at = prefix(p, 2, base ? 82 : 77);
    uint8_t ch = base ? 'B' : 'A';
    /* Both dictionaries use reference zero, but the words differ. Include
     * a linked row, a choice label, one target and one drawer per input. */
    uint8_t bytes[] = {
        ENG_DEV_TABLE | 2, 1, 2, ch, ch,
        1, 128, 1, 128, 0, 1, 1, 1, 0, ENG_ROW_MORE, 128, 1, 1, 0, 1, 128,
        ENG_DEV_NAMED, 1, 128,
        2, 0, 1,0,0,0, 0, 1, 0,0, 1,0,
        ENG_NO_TRACK, 2,0,0,0, 0, 0, 1,1,
        ENG_BTN_PAGE, ENG_BTN_TOGGLE, 0,0,0,0,0, 1,0,0, 1,1,
        1, 0,1,1,ch,
        1, 1,1,1, 1,0,0,1,
        1, 0,2,0,4,5,
        1, ch,1,0,0,255
    };
    p[6] = 32 | 64 | 128 | 2;
    p[7] = ENG_FLAG_EXTRAS | (ENG_FLAG_FX_BUS >> 8);
    memcpy(p + at, bytes, sizeof bytes);
    in->p = p;
    in->len = at + sizeof bytes;
    in->mm[0] = in->dm[0] = base;
    in->mm[1] = in->dm[1] = base + 1;
    assert(eng_maps_at(p, in->len) == in->len - 6);
}

static void wide_cards(void)
{
    uint8_t a[2048], b[2048];
    unsigned at = prefix(a, 7, 82);
    /* Display, row, linked parameter and preset row refer to four distinct
     * modules. Only the three hidden members are free to move above 253. */
    const uint8_t tail[] = {
        1, 1,0,1, 0,0,1,1,1, 1,ENG_ROW_MORE,0,1,2,0,0,
        1, ENG_NO_TRACK,0,0,0,0,0, 1,3,0, ENG_MEMBER_RUN | 3,4
    };
    a[6] = 32;
    a[7] = ENG_FLAG_EXTRAS;
    memcpy(a + at, tail, sizeof tail);
    mt_plan_t q = { .ndev = 1, .nmod = 320, .old = { .p = a, .len = at + sizeof tail,
                    .mm = { 3,2,1,0,253,254,255 } } };
    eng_mset_t refs = mset_one(7);
    assert(!mt_card_refs(&q.old, &refs));
    assert(refs.w[0] == 0x8f);
    unsigned start = prefix(b, q.nmod, ENG_NMOD9), end;
    mt_out_t o = { b, start, sizeof b };
    assert(!mt_cards(&o, &q));
    at = drw_page_at(b, o.len, 0, &end);
    assert(at && b[at + 6] == 4 && b[at + 8] == 2 && b[at + 12] == 1);
    at = drw_extra_at(b, o.len, 0, &end);
    assert(at && b[at + 7] == 0 && end == at + 11 && b[at + 9] == (ENG_MEMBER_RUN | 3) && b[at + 10] == 253);

    q.old.mm[4] = 254;
    q.old.mm[5] = 255;
    q.old.mm[6] = 256;
    o.len = start;
    assert(!mt_cards(&o, &q));
    assert(!memcmp(b + at + 9, (uint8_t[]){ ENG_MEMBER_WIDE,3,2,254,0,255,0,0,1 }, 9));
    q.old.mm[4] = 4;
    q.old.mm[6] = 319;
    o.len = start;
    assert(!mt_cards(&o, &q));
    assert(!memcmp(b + at + 9, (uint8_t[]){ ENG_MEMBER_WIDE,3,2,4,0,255,0,63,1 }, 9));
    assert(eng_maps_at(b, o.len) == o.len);
    unsigned len = o.len;
    o.cap = len - 1;
    o.len = start;
    assert(mt_cards(&o, &q) == -2);
    o.cap = sizeof b;
    for (unsigned k = 0; k < 4; k++) {
        q.old.mm[k] = 255;
        o.len = start;
        assert(mt_cards(&o, &q) == -1);
        q.old.mm[k] = 3 - k;
    }
    o.len = start;
    assert(!mt_cards(&o, &q) && o.len == len);

    /* Read the extended list back into an ordinary byte list. */
    q.old.p = b;
    q.old.len = o.len;
    q.old.mm[4] = 6;
    q.old.mm[255] = 4;
    q.old.mm[319] = 5;
    q.nmod = 7;
    o.p = a;
    start = prefix(a, q.nmod, 82);
    o.len = start;
    assert(!mt_cards(&o, &q));
    at = drw_extra_at(a, o.len, 0, &end);
    assert(at && end == at + 13 && !memcmp(a + at + 9, (uint8_t[]){3,6,4,5}, 4));
    q.old.mm[319] = MT_NONE;
    o.len = start;
    assert(mt_cards(&o, &q) == -1);
    q.old.mm[319] = 5;
    q.old.len--;
    o.len = start;
    assert(mt_cards(&o, &q) == -1);
    q.old.len++;
    b[len - 2] = 64; /* member 320, just past the last module */
    o.len = start;
    assert(mt_cards(&o, &q) == -1);
}

int main(void)
{
    wide_cards();
    uint8_t a[2048], b[2048], p[2048];
    mt_plan_t q = { .ndev = 4, .nmod = 4 };
    input(&q.old, a, 0);
    input(&q.add, b, 2);
    unsigned start = prefix(p, 4, 82);
    mt_out_t o = { p, start, sizeof p };
    assert(!mt_cards(&o, &q));
    const uint8_t *table = eng_text_table(p, start);
    unsigned end;
    for (unsigned d = 0; d < 4; d++) {
        unsigned at = drw_page_at(p, o.len, d, &end);
        const char *s;
        assert(at && eng_text(table, p + at + 1 + (d & 1), -1, &s) == 2);
        assert(s[0] == 'A' + d / 2 && s[0] == s[1]);
        if (!(d & 1)) {
            assert(p[at + 6] == d + 1 && p[at + 8] == d && p[at + 12] == d + 1);
            assert(eng_text(table, p + end - 1, -1, &s) == 2 && s[0] == 'A' + d / 2);
        }
        at = drw_extra_at(p, o.len, d, &end);
        assert(at && p[end - 1] == d && ((d & 1) || (p[at] == d && p[at + 7] == d)));
    }
    unsigned at = eng_section_at(p, o.len, ENG_SEC_BUTTONS) + ENG_PANEL_BUTTONS;
    assert(!memcmp(p + at, (uint8_t[]){2,0,0,2,0, 2,1,3}, 8));
    at = eng_section_at(p, o.len, ENG_SEC_NAMES);
    assert(!memcmp(p + at, (uint8_t[]){2,0,1,1,'A',2,1,1,'B'}, 9));
    at = eng_section_at(p, o.len, ENG_SEC_FX);
    assert(!memcmp(p + at, (uint8_t[]){2,1,1,1,3,1,3, 2,0,0,1,2,1,1}, 14));
    at = drw_ranges_at(p, o.len);
    assert(p[at] == 2 && p[at + 6] == 2);
    const uint8_t *maps;
    assert(eng_maps(p, o.len, &maps) == 2 && maps[1] == 1 && maps[6] == 3);
    o.cap = o.len - 1;
    o.len = start;
    assert(mt_cards(&o, &q) == -2);
    o.cap = sizeof p;
    o.len = start;
    b[q.add.len - 5] = 'A';
    assert(mt_cards(&o, &q) == -1); /* conflicting MIDI source */
    q.add.len = 0;
    q.silent = 1;
    q.out_steps = 2;
    q.ndev = q.nmod = 3;
    o.len = prefix(p, 3, 82);
    assert(!mt_cards(&o, &q));
    at = drw_page_at(p, o.len, 2, &end);
    assert(at && !p[at] && p[at + 1] == 2);
    at = drw_extra_at(p, o.len, 2, &end);
    assert(at && p[at] == ENG_NO_TRACK && drw_members(p, at, drw_ma) == 1 && drw_ma[0] == 2);
    return 0;
}
