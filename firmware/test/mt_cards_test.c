/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the binary tail alone with the host's actual engine walkers. */
#include <assert.h>
#define main unused_preview_main
#include "ui_preview.c"
#undef main
#include "../src/mt_plan.h"
#include "../src/mt_plan_build.h"
#include "../src/mt_core.h"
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

/* Two hidden poly filters, an oscillator and a routed filter share a
 * device. Silent tracks force that run to split across the bank boundary. */
static unsigned boundary_patch(uint8_t *p)
{
    const uint8_t head[] = {
        0xa1, ENG_PACKED, 254, 130, 0,0, 32|8|1, ENG_FLAG_CABLES3|ENG_FLAG_MORPH_MODULES|ENG_FLAG_EXTRAS,
        3,0,0,0, 3,0,0,127,0,
        2,0,0,0, 4,0,0,127,0
    };
    memcpy(p, head, sizeof head);
    p[sizeof head + 2] = 1;      /* group 1 leaves with the first track */
    p[sizeof head + 125] = 0x22;
    unsigned at = eng_records_at(p, 2048);
    for (unsigned m = 0; m < 254; m++) {
        unsigned type = !m ? T_FM1 : m == 1 ? T_OUTPUT : m < 4 ? T_STEPS :
                        m == 252 ? T_OSC : m >= 250 ? T_FILTER : T_NOISE;
        p[at] = type;
        p[at + 1] = (DEFS[type].cvbase >= 0 ? ENG_REC_TEMPLATE : 0) | (type == T_FILTER);
        at += eng_rec_size(p, at);
    }
    at += 127 + eng_side_width(p); /* no cables */
    p[at + 31] = 0x2c;
    at += 32;
    for (unsigned m = 250; m <= 253; m++) if (m != 252) {
        p[at++] = 1;
        eng_put32(p + at, m);
        at += 4;
    }
    p[at++] = 1;
    p[at++] = 253;
    p[at++] = FILTER_I_CV;
    p[at] = 1;
    at += eng_mask_bytes(&DEFS[T_FILTER], p[1]);
    const uint8_t tail[] = {
        3, 0,2, 0,3, 0,252,
        3, ENG_NO_TRACK,0,0,0,0,0,0,1,2, ENG_NO_TRACK,0,0,0,0,0,0,1,3,
        1,1,0,0,0,0,0, ENG_MEMBER_RUN|4,250
    };
    memcpy(p + at, tail, sizeof tail);
    return at + sizeof tail;
}

static void wide_tracks(void)
{
    uint8_t a[2048] = {0}, b[2048];
    unsigned len = boundary_patch(a);
    assert(!eng_load(a, len));
    int16_t tol[4];
    memcpy(tol, inst_pool[E.node[252].inst0].s.osc.tol, sizeof tol);
    static const uint8_t keys[] = {0,5,7,9};
    for (unsigned pass = 0; pass < 4; pass++) {
        mt_plan_t q = {.old = {a, len}, .target = pass < 2 ? 2 + pass : pass == 2 ? 0 : 2,
                       .silent = pass < 2, .remove = pass >= 2, .keys = keys + (pass == 3)};
        mt_out_t o = {b, 0, sizeof b};
        assert(!mt_plan_build(&q));
        assert(!mt_core(&o, &q) && !mt_cards(&o, &q));
        static const int counts[] = {255,256,254,253}, tracks[] = {3,4,3,2};
        assert(!eng_load(b, o.len) && eng_nmodules() == counts[pass] && eng_steps_count() == tracks[pass]);
        int track = pass < 2 ? 1 : 0, group = track + 1;
        assert(E.ngrp == group && E.grp[group].src == eng_steps_module(track) + 1 && E.grp[group].parts == 2);
        if (pass >= 2) assert(eng_track_key(b, o.len, eng_steps_module(track)) == 5);
        unsigned end, n, run, from;
        unsigned x = drw_extra_at(b, o.len, track + 1, &end);
        assert(x && b[x] == track && mt_device_members(b, x, &n, &run, &from) == end && n == 4);
        for (unsigned k = 0; k < 4; k++) {
            unsigned m = eng_member_id(b, from, run, k);
            if (k == 2) {
                assert(eng_type(m) == T_OSC && !memcmp(tol, inst_pool[E.node[m].inst0].s.osc.tol, sizeof tol));
                continue;
            }
            int bad;
            unsigned at = eng_b_at(b, o.len, m, &bad);
            assert(!bad && at && b[at] == 1 && rd32(b + at + 1) == 250 + k);
            if (k == 3) assert(m < ENG_NMOD8_MAX && E.node[m].input_map[FILTER_I_CV] == 1);
            else assert(E.node[m].grp == group && E.node[m].ninst == 2);
        }
        if (pass == 1) {
            /* No remaining eligible processor: never steal a route target. */
            mt_plan_t full = {.old = {b, o.len}, .target = 4, .silent = 1};
            assert(!mt_plan_build(&full) && mt_partition(&full) == -1);
        }
        len = o.len;
        memcpy(a, b, len);
    }
}

/* The old Arp has an edited B value; the incoming one has no parameters
 * stored. Its Steps has a B side, but the surviving Steps does not. */
static void swap_b(void)
{
    uint8_t in[2][128] = {0}, out[256];
    mt_plan_t q = {0};
    for (unsigned i = 0; i < 2; i++) {
        uint8_t *p = in[i];
        const uint8_t header[] = {0xa1, ENG_PACKED,4,128,0,0,33,
                                  ENG_FLAG_CABLES3|ENG_FLAG_MORPH_MODULES|ENG_FLAG_EXTRAS};
        memcpy(p, header, sizeof header);
        unsigned at = eng_records_at(p, 128);
        const uint8_t types[] = {T_FM1,T_OUTPUT,T_STEPS,T_ARP};
        for (unsigned m = 0; m < 4; m++) {
            p[at] = types[m];
            p[at + 1] = (DEFS[types[m]].cvbase >= 0 ? ENG_REC_TEMPLATE : 0) | (m == 3 - i);
            at += eng_rec_size(p, at);
        }
        at += 2 + eng_side_width(p);
        const uint8_t tail[] = {
            1u << (3 - i), 1,0,0,1,0,
            2, 0,2, 0,3,
            2, ENG_NO_TRACK,0,0,0,0,0,0,1,2, 0,0,0,0,0,0,0,1,3
        };
        memcpy(p + at, tail, sizeof tail);
        mt_input_t *a = i ? &q.add : &q.old;
        a->p = p;
        a->len = at + sizeof tail;
        assert(!eng_load(p, a->len));
    }
    mt_out_t o = {out, 0, sizeof out};
    assert(!mt_plan_build(&q) && !mt_core(&o, &q) && !mt_cards(&o, &q));
    assert(!eng_load(out, o.len) && eng_find(T_ARP) >= 0 && eng_steps_count() == 1);
    int bad;
    unsigned b = eng_b_at(out, o.len, eng_find(T_ARP), &bad);
    assert(b && !bad && out[b] == 1 && rd32(out + b + 1) == ENG_ONE);
    assert(!eng_b_at(out, o.len, eng_steps_module(0), &bad) && !bad);
}

int main(void)
{
    wide_cards();
    wide_tracks();
    swap_b();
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
