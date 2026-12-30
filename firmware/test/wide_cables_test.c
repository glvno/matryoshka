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
        assert(eng_raise(f.p, &f.len, want.len - 1, ENG_PATCH_VERSION) == -1);
        assert(f.len == old.len && !memcmp(f.p, old.p, f.len));
        assert(eng_raise(f.p, &f.len, want.len, ENG_PATCH_VERSION) == 0);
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
    printf("PASS wide cables, migration and rejection; arena %u, load scratch %zu\n",
           (unsigned)ENG_ARENA, sizeof(load_scratch_t));
    return 0;
}
