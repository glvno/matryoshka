/* SPDX-License-Identifier: GPL-3.0-only */
/* #2066: the last two cables play Oscillator -> left copy of a stereo Mixer -> Output, in reverse module
 * order. The rest send zero to distinct Mixer inputs. At 512 every sum and every side entry is in use. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "engine.c"

typedef struct {
    uint8_t p[8292];
    uint32_t len, sides, last;
} fixture_t;

static void put(fixture_t *f, uint32_t value, uint32_t bytes)
{
    assert(f->len + bytes <= sizeof f->p);
    while (bytes--) {
        f->p[f->len++] = (uint8_t)value;
        value >>= 8;
    }
}

static void fixture(fixture_t *f, unsigned version, unsigned count, int grouped, int full)
{
    unsigned width = version >= 83 ? 2 : 1;
    memset(f, 0, sizeof *f);
    f->p[0] = 0xA1;
    f->p[1] = (uint8_t)version;
    f->p[2] = 90;
    f->p[4] = (uint8_t)count;
    f->p[5] = (uint8_t)(count >> 8);
    f->p[7] = grouped ? ENG_FLAG_CABLES3 : 0;
    f->len = 13;                                 /* header and empty panel */
    for (unsigned m = 0; m < 90; m++) {
        unsigned t = m == 0 || m == 89 ? T_CONST : m == 86 ? T_OUTPUT : m == 88 ? T_OSC : T_MIXER;
        unsigned held = full && m >= 1 && m <= 49 ? 4 : 0;   /* real values to reach exactly 7,680 bytes */
        put(f, t, 1);
        put(f, (DEFS[t].cvbase < 0 ? 0 : ENG_REC_TEMPLATE) | (m == 87 ? ENG_REC_STEREO : 0) | held, 1);
        while (held--) put(f, ENG_ONE / 4, 4);
    }
    unsigned counts = f->len;
    if (grouped) f->len += 45;
    for (unsigned c = 0; c < count; c++) {
        unsigned src = c == count - 1 ? 88 : c == count - 2 ? 87 : 0;
        unsigned dst = src ? src - 1 : 1 + c / 6;
        put(f, src, 1);
        if (grouped) f->p[counts + dst / 2] += 1u << (4 * (dst % 2));
        else { put(f, 0, 1); put(f, dst, 1); }
        put(f, src ? 0 : c % 6, 1);
    }
    f->sides = f->len;
    put(f, count, width);
    for (unsigned c = 0; c < count; c++) {
        unsigned audible = c >= count - 2;
        unsigned fields = audible || full ? ENG_SIDE_GAIN | ENG_SIDE_OFFSET : (c & 1) ? ENG_SIDE_GAIN : ENG_SIDE_OFFSET;
        f->last = f->len;
        put(f, c, width);
        put(f, fields | audible, 1);
        if (fields & ENG_SIDE_GAIN) put(f, ENG_ONE / 2, 4);
        if (fields & ENG_SIDE_OFFSET) put(f, audible ? ENG_ONE / 128 : 1, 4);
    }
}

/* One packed input summing the eight outputs of each of 64 Math modules, scaled at the last cable. */
static void fan_in(void)
{
    fixture_t f = {.p = {0xA1, ENG_CABLE16, 65, 0x80, 0, 2, 0, ENG_FLAG_CABLES3}, .len = 13};
    for (unsigned i = 0; i < 65; i++) {
        unsigned type = i ? T_MATH : T_OUTPUT;
        put(&f, type, 1);
        put(&f, DEFS[type].cvbase < 0 ? 0 : ENG_REC_TEMPLATE, 1);
    }
    f.p[f.len] = 15;
    f.len += 33;
    unsigned count = f.len;
    put(&f, 512, 2);
    for (unsigned i = 0; i < 512; i++) {
        put(&f, 1 + i / 8, 1);
        put(&f, (i % 8) << 4, 1);
    }
    put(&f, 1, 2);
    put(&f, 511, 2);
    put(&f, ENG_SIDE_GAIN, 1);
    put(&f, ENG_ONE * 3 / 8, 4);
    assert(eng_load(f.p, f.len) == 0 && E.nsrc == 512 && E.nsum == 1 && E.nscab == 1);
    assert(E.sclw[512] == ENG_ONE * 3 / 8);
    f.p[count] = 1;                               /* 513 sources in the group, 512 in the patch */
    assert(eng_load(f.p, f.len) < 0);
}

/* The widest output and input arrays, the Selector's last gate and an outputless sink.
 * They must still play in the old copy budget, including with 64-bit host pointers. */
static void wide_ports(void)
{
    const uint8_t p[] = {
        0xA1, ENG_CABLE16, 3, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0,
        T_FM1, 0, T_SELECT, ENG_REC_TEMPLATE | 2, 0, 0, 8, 0, 0, 0, 8, 0, T_OUTPUT, 0,
        0, FM1_O_FOOT, 1, SELECT_I_P2, 1, SELECT_O_G8, 2, OUTPUT_I_L, 0, 0
    };
    int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    unsigned fixed = sizeof(grp_t) + 3 * ENG_NODE_BYTES + 4 + 8 * (FM1_NPAR + SELECT_NPAR + OUTPUT_NPAR) + 2 * ENG_BUF_BYTES;
    arena_size = fixed + 4 * ARENA_INST_BUDGET;
    assert(!eng_load(p, sizeof p));
    eng_render(l, r, ENG_BLOCK);
    assert(l[ENG_BLOCK - 1] > 0);
    arena_size = ENG_ARENA;
}

static void morph(fixture_t *f)
{
    f->p[6] |= 1u;
    f->p[7] |= ENG_FLAG_MORPH_MODULES;
    put(f, 1, 12);                               /* B set for module 0, whose record holds no parameters */
}

static void packed_fixture(fixture_t *f, unsigned version, unsigned count)
{
    memset(f, 0, sizeof *f);
    f->p[0] = 0xA1;
    f->p[1] = version;
    f->p[2] = 34;
    f->p[3] = 0x80;
    f->p[4] = 2 * count;
    f->p[7] = ENG_FLAG_CABLES3;
    f->len = 13;
    for (unsigned i = 0; i < 34; i++) {
        unsigned type = i < 2 ? T_OUTPUT : T_MATH;
        put(f, type, 1);
        put(f, DEFS[type].cvbase < 0 ? 0 : ENG_REC_TEMPLATE, 1);
    }
    f->p[f->len] = count < 15 ? count * 17 : 255;
    f->len += 17;
    unsigned width = version == 83 ? 2 : 1;
    if (count >= 15) { put(f, count, width); put(f, count, width); }
    for (unsigned dest = 0; dest < 2; dest++)
        for (unsigned i = 0; i < count; i++) {
            put(f, 2 + i / 8, 1);
            put(f, (i % 8) << 4, 1);
        }
    put(f, 2, width);
    for (unsigned dest = 0; dest < 2; dest++) {
        put(f, (dest + 1) * count - 1, width);
        put(f, ENG_SIDE_GAIN, 1);
        put(f, (dest + 1) * ENG_ONE / 4, 4);
    }
    f->p[6] = 1;
    f->p[7] |= ENG_FLAG_MORPH_MODULES;
    put(f, 1, 5);
}

static void packed_migrations(void)
{
    const unsigned counts[] = {14, 15, 16, 127};
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; i++) {
        fixture_t f, want, old;
        packed_fixture(&f, 82, counts[i]);
        packed_fixture(&want, 83, counts[i]);
        assert(eng_load(f.p, f.len) == 0);
        old = f;
        assert(eng_raise(f.p, &f.len, want.len - 1, 83) == -1);
        assert(f.len == old.len && !memcmp(f.p, old.p, sizeof f.p));
        assert(eng_raise(f.p, &f.len, want.len, 83) == 0);
        assert(f.len == want.len && !memcmp(f.p, want.p, f.len));
        assert(eng_cables_end(f.p, f.len) == f.len && eng_load(f.p, f.len) == 0);
        assert(eng_ncables() == (int)(2 * counts[i]));
        uint32_t from, fp, to, tp;
        eng_cable(2 * counts[i] - 1, &from, &fp, &to, &tp);
        assert(from == 2 + (counts[i] - 1) / 8 && fp == (counts[i] - 1) % 8 && to == 1 && tp == 0);
    }
}

static void migrations(void)
{
    fixture_t f, want, old;
    for (int grouped = 0; grouped <= 1; grouped++) {
        fixture(&f, 82, 255, grouped, !grouped);
        fixture(&want, 83, 255, grouped, !grouped);
        morph(&f);
        morph(&want);
        assert(grouped || f.len > 3840);         /* a larger binary does not require wide indices */
        assert(eng_load(f.p, f.len) == 0);
        old = f;
        assert(eng_raise(f.p, &f.len, want.len, ENG_NMOD9) == -1);
        assert(f.len == old.len && !memcmp(f.p, old.p, sizeof f.p));
        assert(eng_raise(f.p, &f.len, want.len - 1, ENG_CABLE16) == -1);
        assert(f.len == old.len && !memcmp(f.p, old.p, f.len));
        assert(eng_raise(f.p, &f.len, want.len, ENG_CABLE16) == 0);
        assert(f.len == want.len && !memcmp(f.p, want.p, f.len));
        assert(eng_cables_end(f.p, f.len) == f.len && eng_load(f.p, f.len) == 0);
        assert(eng_raise(f.p, &f.len, f.len, ENG_MOTION_FMT) == 0 && f.p[1] == 83);
    }
    for (unsigned v = 63; v <= 82; v++) {        /* old panel, no table, or an empty one */
        uint8_t p[128] = {0xA1, (uint8_t)v, 1};
        uint32_t n = v < 64 ? 8 + ENG_PANEL_BYTES : 13;
        p[n++] = T_CONST;
        p[n++] = DEFS[T_CONST].cvbase < 0 ? 0 : ENG_REC_TEMPLATE;
        if (v >= 67) p[n++] = 0;
        if (v >= 64) {
            uint32_t before = n;
            assert(eng_raise(p, &n, 16, 83) == -1 && n == before && p[1] == v);
        }
        assert(eng_raise(p, &n, sizeof p, 83) == 0 && n == 17 && !p[15] && !p[16]);
        assert(eng_load(p, n) == 0);
    }
}

static void malformed(fixture_t *f)
{
    assert(f->len == 7680);
    assert(eng_load(f->p, f->len - 1) == -3);    /* truncated offset */
    assert(eng_load(f->p, f->sides + 1) == -3);  /* truncated count */
    assert(eng_load(f->p, f->last + 1) == -3);   /* truncated index */
    f->p[f->last + 2] |= 2;                     /* both sides */
    assert(eng_load(f->p, f->len) == -3);
    f->p[f->last + 2] &= ~2u;
    f->p[f->last] = 254;                        /* duplicate 510 */
    assert(eng_load(f->p, f->len) == -3);
    f->p[f->last] = 0; f->p[f->last + 1] = 2;   /* index 512 */
    assert(eng_load(f->p, f->len) == -3);
    f->p[f->last] = 255; f->p[f->last + 1] = 1;
    f->p[f->sides] = 1;                         /* 513 entries */
    assert(eng_load(f->p, f->len) == -3);
    fixture(f, 83, 513, 0, 0);
    assert(!eng_cables_end(f->p, f->len) && eng_load(f->p, f->len) == -2);
    fixture(f, 82, 256, 0, 0);
    f->len = f->sides + 1;                      /* empty u8 table cannot authorize more than 255 cables */
    assert(!eng_cables_end(f->p, f->len) && eng_load(f->p, f->len) == -2);
    assert(!eng_ncables());
    int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    eng_render(l, r, ENG_BLOCK);
    for (unsigned i = 0; i < ENG_BLOCK; i++) assert(!l[i] && !r[i]);
}

/* A single audible path: oscillator 0 through unity Attenuverters to the last module, Output.
 * The same sound must cross both boundaries, including literal source 255 and encoded source 256. */
static void module_chain(fixture_t *f, unsigned n)
{
    memset(f, 0, sizeof *f);
    f->p[0] = 0xA1;
    f->p[1] = n < 255 ? 83 : 84;
    f->p[2] = n < 255 ? n : n - 255;
    f->p[3] = 0x80;
    f->p[4] = (uint8_t)(n - 1);
    f->p[5] = (n - 1) >> 8;
    f->p[7] = ENG_FLAG_CABLES3;
    f->len = 13;
    for (unsigned m = 0; m < n; m++) {
        unsigned type = !m ? T_OSC : m == n - 1 ? T_OUTPUT : T_SCALE;
        put(f, type, 1);
        put(f, type == T_OUTPUT ? 0 : ENG_REC_TEMPLATE | (type == T_SCALE), 1);
        if (type == T_SCALE) {
            put(f, 1, 1);
            put(f, 49, 1);                       /* packed whole number +1 */
        }
    }
    unsigned counts = f->len;
    f->len += (n + 1) / 2;
    for (unsigned m = 1; m < n; m++) {
        f->p[counts + m / 2] |= 1u << (4 * (m % 2));
        put(f, m - 1, 1);
        put(f, m - 1 >= 256 ? 11 : 0, 1);
    }
    f->sides = f->len;
    put(f, 0, 2);
}

static void wide_modules(void)
{
    const unsigned counts[] = {254, 255, 256, 257, 319, 320};
    fixture_t f;
    int32_t a[ENG_BLOCK], b[ENG_BLOCK], l[ENG_BLOCK], r[ENG_BLOCK];
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; i++) {
        unsigned n = counts[i];
        module_chain(&f, n);
        assert(eng_cables_end(f.p, f.len) == f.len && eng_load(f.p, f.len) == 0);
        assert(eng_nmodules() == (int)n && eng_ncables() == (int)n - 1);
        assert(eng_type_at(f.p, f.len, n - 1) == T_OUTPUT);
        for (unsigned c = 0; c < n - 1; c++) {
            uint32_t from, fp, to, tp;
            eng_cable(c, &from, &fp, &to, &tp);
            assert(from == c && to == c + 1 && !fp && !tp);
        }
        eng_render(l, r, ENG_BLOCK);
        if (!i) {
            memcpy(a, l, sizeof a);
            memcpy(b, r, sizeof b);
            int32_t lo = a[0], hi = a[0];
            for (unsigned k = 1; k < ENG_BLOCK; k++) { if (a[k] < lo) lo = a[k]; if (a[k] > hi) hi = a[k]; }
            assert(hi - lo > 256);
        } else assert(!memcmp(a, l, sizeof l) && !memcmp(b, r, sizeof r));
    }

    f.p[2] = 66;                                /* 321 modules */
    assert(eng_load(f.p, f.len) == -2);
    module_chain(&f, 255);
    f.p[1] = 83; f.p[2] = 255;                  /* same cable bytes; only 84 may represent 255 */
    assert(eng_load(f.p, f.len) < 0);
    f.p[1] = 84; f.p[2] = 0;
    f.p[3] = 0;
    assert(eng_load(f.p, f.len) < 0);
    f.p[3] = 0x80; f.p[7] = 0;
    assert(eng_load(f.p, f.len) < 0);
    f.p[7] = ENG_FLAG_CABLES3;
    f.p[f.sides - 2] = 255;                     /* source does not exist */
    assert(eng_load(f.p, f.len) < 0);
    f.p[f.sides - 2] = 253;
    f.p[eng_records_end(f.p, f.len, 0) + 127] |= 0x10;
    assert(eng_load(f.p, f.len) < 0);            /* odd count: last nibble unused */

    module_chain(&f, 320);
    f.p[6] = 1;
    f.p[7] |= ENG_FLAG_MORPH_MODULES;
    f.p[f.len + 31] = 128;                      /* B side at 255: not the end-of-set sentinel */
    f.p[f.len + 39] = 64;                       /* and at 318 */
    f.len += 40;
    put(&f, 1, 1); put(&f, ENG_ONE / 2, 4);
    put(&f, 1, 1); put(&f, ENG_ONE / 4, 4);
    assert(eng_cables_end(f.p, f.len) == f.len && eng_load(f.p, f.len) == 0);
    assert(eng_rec_grow(f.p, &f.len, sizeof f.p, 318, 2) == 0);
    assert(eng_b_keep(f.p, &f.len, sizeof f.p, 318, 1) == 0);
    assert(eng_cables_end(f.p, f.len) == f.len && eng_load(f.p, f.len) == 0);
}

/* Source 319, output 18, every input on destination 256. Check both extensions' order
 * and that the high selector bit never aliases another source on an escaped input. */
static void wide_endpoints(void)
{
    fixture_t f = {.p = {0xA1, 84, 65, 0x81, 11, 0, 0, ENG_FLAG_CABLES3, 1}, .len = 17 + 160 + 5};
    f.p[17 + 128] = 1;                          /* destination in group 1, no stored flaws */
    for (unsigned i = 0; i < 320; i++) {
        unsigned type = i == 319 ? T_FM1 : i == 256 ? T_SELECT : T_CONST;
        put(&f, type, 1);
        put(&f, DEFS[type].cvbase < 0 ? 0 : ENG_REC_TEMPLATE, 1);
    }
    unsigned at = f.len;
    f.p[at + 128] = 11;
    f.len += 160;
    for (unsigned i = 0; i < 11; i++) {
        put(&f, i >= 4 && i < 8 ? 191 : 63, 1);
        put(&f, i < 8 ? 0xFB + i % 4 : 0xFF, 1);
        put(&f, 18, 1);
        if (i >= 8) put(&f, i, 1);
    }
    unsigned last = f.len - 4;
    put(&f, 0, 2);
    assert(eng_cables_end(f.p, f.len) == f.len);
    assert(!eng_load(f.p, f.len) && E.node[256].grp == 1);
    for (unsigned i = 0; i < 11; i++) {
        uint16_t o[4];
        eng_cable_get(f.p, at, i, o);
        assert(o[0] == 319 && o[1] == 18 && o[2] == 256 && o[3] == i);
    }
    for (unsigned len = at; len < f.len; len++)
        assert(!eng_cables_to(f.p, len, at));
    f.p[last] = 64;                             /* source 320 */
    assert(!eng_cables_to(f.p, f.len, at));
    f.p[last] = 191;
    assert(!eng_cables_to(f.p, f.len, at));
    f.p[last] = 63; f.p[last + 2] = 14;
    assert(!eng_cables_to(f.p, f.len, at));
    f.p[last + 2] = 18; f.p[last + 3] = 7;
    assert(!eng_cables_to(f.p, f.len, at));
    f.p[last + 3] = 11;
    assert(!eng_cables_to(f.p, f.len, at));

    /* Same high destination, escaped group count, final scaled entry. */
    f.p[4] = 0; f.p[5] = 2;
    f.p[at + 128] = 15;
    f.len = at + 160;
    put(&f, 512, 2);
    for (unsigned i = 0; i < 512; i++) {
        put(&f, i % 256, 1);
        put(&f, i / 256, 1);
    }
    put(&f, 1, 2); put(&f, 511, 2); put(&f, ENG_SIDE_GAIN, 1); put(&f, ENG_ONE / 2, 4);
    assert(eng_cables_end(f.p, f.len) == f.len);
    uint16_t o[4];
    eng_cable_get(f.p, at, 511, o);
    assert(o[0] == 255 && o[1] == 0 && o[2] == 256 && o[3] == 1);
    f.p[at + 160] = 1;
    assert(!eng_cables_to(f.p, f.len, at));
}

/* No control may silently land on another module, either in slot upload's walk or at playback. */
static void rejected(fixture_t *f)
{
    assert(!eng_maps_at(f->p, f->len));
    assert(eng_load(f->p, f->len) < 0);
}

static void wide_controls(void)
{
    fixture_t f;
    module_chain(&f, 320);
    unsigned tail = f.len;
    assert(eng_rec_at(f.p, f.len, 319) && !eng_rec_at(f.p, f.len, 320));
    assert(!eng_load(f.p, f.len));
    assert(eng_set_range(253, 0, 0, 1, 0, 255));
    for (unsigned m = 254; m < 320; m++) {
        assert(!eng_set_range(m, 0, 0, 1, 0, 255));
        assert(!eng_map_edit(f.p, &f.len, sizeof f.p, 1, m, 0, 0, 255, 1));
        assert(f.len == tail);
    }
    assert(eng_map_edit(f.p, &f.len, sizeof f.p, 1, 253, 0, 0, 255, 1));
    assert(!eng_load(f.p, f.len));
    f.p[tail + 2] = 254;
    rejected(&f);
    f.len = tail;
    f.p[6] = 32 | 64 | 2;
    f.p[7] |= ENG_FLAG_EXTRAS;
    const uint8_t sections[] = {
        1, 1,0,1, 0,0,1,254,1, 253,ENG_ROW_MORE,0,1,253,0,0,  /* display + 1, row, linked row */
        1, ENG_NO_TRACK,0,0,0,0,0, 2,253,0,255,255, ENG_MEMBER_WIDE,2,2,253,0,63,1,
        ENG_BTN_TOGGLE,0,0,0,0,0,0, 1,253,
        1,253,0,0,0,255
    };
    memcpy(f.p + tail, sections, sizeof sections);
    f.len += sizeof sections;
    assert(eng_maps_at(f.p, f.len) == f.len && !eng_load(f.p, f.len));
    const unsigned refs[] = {7, 9, 13, 24, 43, 45};
    for (unsigned i = 0; i < sizeof refs / sizeof *refs; i++) {
        uint8_t *b = &f.p[tail + refs[i]];
        (*b)++;
        rejected(&f);
        (*b)--;
    }
}

/* The Arpeggiator and Harmonizer need low addresses, but not low copy numbers.
 * A poly module pushes both copies past 255; bypass gives the note pools back. */
static void wide_processors(void)
{
    fixture_t f = {.p = {0xA1, 84, 0, 0x81, 0, 0, 0, ENG_FLAG_CABLES3, 8}, .len = 17 + 128 + 5};
    f.p[17] = 1;
    for (unsigned m = 0; m < 254; m++) {
        unsigned t = m == 252 ? T_ARP : m == 253 ? T_HARM : T_CONST;
        put(&f, t, 1);
        put(&f, DEFS[t].cvbase < 0 ? 0 : ENG_REC_TEMPLATE, 1);
    }
    const unsigned last = f.len;
    const unsigned types[] = {T_ARP, T_HARM, T_NOUT, T_STEPS, T_DRUMMAP, T_DX7, T_OSC, T_RANDOM, T_SHREG};
    for (unsigned i = 0; i < sizeof types / sizeof *types; i++) {
        unsigned t = types[i];
        f.len = last;
        put(&f, t, 1);
        put(&f, DEFS[t].cvbase < 0 ? 0 : ENG_REC_TEMPLATE, 1);
        f.len += DEFS[t].ndata + 128 + 2;
        rejected(&f);
    }
    f.len = last;
    put(&f, T_OSC, 1);
    put(&f, 0, 1);
    put(&f, ENG_PRES_SEED, 1);
    put(&f, 253, 1);
    f.len += 128 + 2;
    assert(eng_maps_at(f.p, f.len) == f.len && !eng_load(f.p, f.len));
    assert(sin_full && E.arp_inst[0] > 255 && E.harm_inst[0] > 255);
    unsigned used = arena_size - arena_free();
    for (unsigned cached = 0; cached <= 1; cached++) {
        arena_size = used + (1024u + cached) * sizeof(int32_t);
        assert(!eng_load(f.p, f.len) && !!sin_full == cached);
        eng_note_on(72, ENG_ONE, 1);
        assert(ARP(0).n == 1 && harm_voice(&HARM(0))->nroots == 1);
        eng_all_notes_off();
        assert(!ARP(0).n && !harm_voice(&HARM(0))->nroots);
        for (unsigned m = 252; m <= 253; m++) {
            eng_set_bypass(m, 1);
            eng_set_bypass(m, 0);
        }
        eng_note_on(73, ENG_ONE, 1);
        assert(ARP(0).held[0].note == 73 && harm_voice(&HARM(0))->root[0] == 73);
        eng_all_notes_off();
        if (cached)
            for (unsigned k = 0; k <= 1024; k++) assert(sin_full[k] == sin_q30(k));
    }
    arena_size = ENG_ARENA;
    f.p[last + 3] = 254;
    rejected(&f);
    assert(!sin_full);
    eng_note_on(72, ENG_ONE, 1);
    eng_note_off(72, 1);
    assert(!ARP(0).n);
    eng_set_bypass(252, 1);                    /* no pool exists for a partially loaded processor */
    assert(!eng_bypass(252));
    assert(steps_sw_at(ENG_BLOCK) == -1 && !steps_once_ticks()); /* no internal-clock track */
}

/* Sixteen eight-part cards add 112 copies. The last copy drives Output 0; the
 * Reverb kernel uses the last spare schedule entry at 431. For both lanes build
 * with -include firmware/test/lanes_host.h -pthread and run with HOST_CORES=2. */
static void wide_copies(void)
{
    const unsigned counts[] = {383, 384, 412, 431, 432};
    int32_t l[ENG_BLOCK], r[ENG_BLOCK], ref[ENG_BLOCK];
    for (unsigned k = 0; k < sizeof counts / sizeof *counts; k++) {
        unsigned n = counts[k] - 112, nb = (n + 1) / 2;
        fixture_t f = {.p = {0xA1, 84, n - 255, 0x81, 2,0,0,ENG_FLAG_CABLES3, 8}, .len = 17 + nb + 5};
        for (unsigned m = 0; m < n; m++) {
            if (m >= 1 && m <= 16) f.p[17 + m / 2] |= 1u << (4 * (m % 2));
            unsigned type = !m ? T_OUTPUT : m == 17 ? T_OSC : m == 18 ? T_REVERB : m == n - 1 ? T_SCALE : T_CONST;
            put(&f, type, 1);
            put(&f, DEFS[type].cvbase < 0 ? 0 : ENG_REC_TEMPLATE | (type == T_SCALE), 1);
            if (type == T_SCALE) { put(&f, 1, 1); put(&f, 49, 1); }
        }
        f.p[f.len] = 1;
        f.p[f.len + (n - 1) / 2] = 1u << (4 * ((n - 1) % 2));
        f.len += nb;
        put(&f, n - 1, 1); put(&f, 11, 1);
        put(&f, 17, 1); put(&f, 0, 1);
        put(&f, 0, 2);
        if (counts[k] == 432) {
            assert(eng_load(f.p, f.len) == -7);
            continue;
        }
        assert(!eng_load(f.p, f.len) && E.ninst == counts[k]);
        eng_render(l, r, ENG_BLOCK);
        if (!k) {
            assert(l[0] != l[ENG_BLOCK / 2]);
            memcpy(ref, l, sizeof ref);
        } else assert(!memcmp(ref, l, sizeof ref));
    }
}

static void routing_lifetime(void)
{
    uint8_t p[] = {
        0xA1, 83, 2, 0x80, 1,0,0,ENG_FLAG_CABLES3,
        0,0,0,0,0,
        T_STEPS, ENG_REC_TEMPLATE, 0,0,0,0,0,0,0,0,
        T_HARM, 0,
        0x10, 0, STEPS_O_KEYS << 4 | HARM_I_KEYS, 0,0
    };
    assert(!eng_load(p, sizeof p) && eng_steps_entry_memory());
    p[7] |= ENG_FLAG_LOCKS;                    /* truncated after the routing buffers are reserved */
    assert(eng_load(p, sizeof p) == -3 && !eng_steps_entry_memory());
    p[7] = ENG_FLAG_CABLES3;
    assert(!eng_load(p, sizeof p) && eng_steps_entry_memory());
}

int main(void)
{
    fixture_t f;
    enum { N = 4 * ENG_BLOCK };
    int32_t a[N], b[N], l[N], r[N];
    migrations();
    packed_migrations();
    fixture(&f, 82, 2, 0, 0);
    assert(eng_load(f.p, f.len) == 0);
    eng_render(a, b, N);
    int32_t lo = a[0], hi = a[0];
    for (int i = 1; i < N; i++) { if (a[i] < lo) lo = a[i]; if (a[i] > hi) hi = a[i]; }
    assert(hi - lo > 256);
    const unsigned counts[] = {255, 256, 257, 511, 512};
    for (int grouped = 0; grouped <= 1; grouped++) {
        for (unsigned i = 0; i < sizeof counts / sizeof *counts; i++) {
            unsigned n = counts[i];
            fixture(&f, n == 255 ? 82 : 83, n, grouped, n == 512 && grouped);
            assert(eng_cables_end(f.p, f.len) == f.len && eng_load(f.p, f.len) == 0);
            assert(eng_ncables() == (int)n && E.nscab == n && E.nsum == n && E.nsrc == n);
            uint32_t from, fp, to, tp;
            eng_cable(n - 1, &from, &fp, &to, &tp);
            assert(from == 88 && fp == 0 && to == 87 && tp == 0);
            eng_render(l, r, N);
            assert(!memcmp(l, a, sizeof l) && !memcmp(r, b, sizeof r));
        }
    }
    malformed(&f);
    fan_in();
    wide_ports();
    wide_modules();
    wide_endpoints();
    wide_controls();
    wide_processors();
    wide_copies();
    routing_lifetime();
    printf("PASS wide cables, migration and rejection; arena %u, load scratch %zu\n",
           (unsigned)ENG_ARENA, sizeof(load_scratch_t));
    return 0;
}
