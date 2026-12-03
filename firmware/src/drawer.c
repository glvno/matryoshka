/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The FX drawer rebuild on the FM-1 (Q1/Q1b, #1544) and the effect definitions it takes (Q17, #1546; docs/ledger
 * patches-and-presets.md D-1685..D-1690).
 *
 * A v2 drawer preset (presetstore.c, its DRAWER section) names the effects of its instrument's drawer in chain order. When
 * the drawer holds others, loading it rebuilds the drawer as the editor's applyDrawerPreset does (D-1216): drw_build makes
 * a copy of the running patch whose drawer holds exactly the preset's effects. Each effect comes from its definition (an
 * EFD1 record, web/src/effect-def.ts): the Library's factory effects are compiled in (fx_builtin.h, export-defs), the
 * user's own are in the effect store (patstore.c EFX1 records, the editor's EFFECTS PUT). Lookup is by structure, built in
 * first. The copy:
 *   - the old effects go: their devices (pages, extras, rack entries; device indices after them move down), their modules
 *     (records, membership bytes, B set entries, the cables to and from them; every module index after them moves down);
 *   - each new effect's modules are appended (its body's members, their records and B entries, the cables between them
 *     with their side entries), its device goes in where the drawer's devices are (pages and extras entries, its module
 *     indices the patch's), its rack entry goes in at its place in the drawer;
 *   - the chain is wired taps -> E1 -> .. -> En -> destinations as fx-drawer.ts applyChain wires it (side cables where a
 *     one-module stereo effect meets its neighbours, the jack-pair rule).
 * The taps and the destinations are read off the old chain: the cables into its first effect's chain inputs and out of its
 * last one's chain outputs (their definitions say which jacks those are); an empty drawer's are its instrument's cables into
 * the Output. A patch this cannot take apart (an effect module a Steps track, a P-lock or a poly group names, an old
 * effect with no definition, a chain with no ends) is refused (DRW_SHAPE) and the preset loads as the drawer lets it.
 * Everything works in the caller's buffer and drw_rec; the patch it copies is never written. */
#include "lz_unpack.h"
#include "fx_builtin.h"

#define DRW_REC_MAX 2048u                   /* an EFD1 record's longest (patstore.c PT_MAX) */
#define DRW_ENDS 8u                         /* endpoints one channel of a chain jack holds at most */
#define DRW_DEVS 32u                        /* the devices a binary lists (patchbin.ts MAX_DEVICES) */
enum { DRW_OK = 0, DRW_MISSING = -1, DRW_ROOM = -2, DRW_SHAPE = -3 };
enum { DRW_IN_L, DRW_IN_R, DRW_OUT_L, DRW_OUT_R };
#define EFD1_MAGIC 0x31444645u

static uint8_t drw_rec[DRW_REC_MAX] UI_POOL;   /* the definition being read (a built-in unpacked, or the store's) */
static uint8_t drw_map[256] UI_POOL;           /* a body's module -> the patch's (0xFF: not the effect's) */
static uint8_t drw_ma[256] UI_POOL;            /* the members of a device of the patch */
static uint8_t drw_mb[256] UI_POOL;            /* ... of a body's effect device */

typedef struct { uint8_t n[2], m[2][DRW_ENDS], q[2][DRW_ENDS]; } drw_jack_t;   /* per channel: endpoints (module, port) */
static drw_jack_t drw_from, drw_to;          /* the chain's taps and destinations while the patch is rebuilt */

typedef struct {
    const uint8_t *b;                       /* the body (a patch binary) */
    uint32_t blen, nports, nt;
    const uint8_t *ports, *targets;         /* (jack, module, port) x nports; ntargets modules */
    uint32_t page, page_end, ext, ext_end;  /* the body's effect device: its pages and extras entries */
} drw_def_t;

/* ---- reading a binary (one eng_load would take: the walkers trust its bytes) */

static uint32_t drw_rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t drw_ncab(const uint8_t *p) { return drw_rd16(p + 4); }
/* past the page row at p[at] */
static uint32_t drw_row_next(const uint8_t *p, uint32_t at)
{
    uint32_t more = p[at + 1u] & ENG_ROW_MORE ? (p[at + 1u] & 0x80u ? 1u : 2u) : 0u, k;
    at += 2u;
    at += 1u + p[at];
    if (more == 1u)
        return at + 1u;
    if (more == 2u) {
        at += 1u + 2u * p[at];
        for (k = p[at++]; k; k--)
            at += 1u + p[at];
    }
    return at;
}
/* past the device pages entry at p[at] */
static uint32_t drw_page_next(const uint8_t *p, uint32_t at)
{
    uint32_t g, r, np, nr;
    if (p[at] == 0u)
        return at + 2u;
    if (p[at] == ENG_DEV_NAMED)
        return at + 3u + p[at + 2u];
    at++;
    at += 1u + p[at];
    for (np = p[at++], g = 0; g < np; g++) {
        at += 1u + p[at];
        nr = p[at + 3u];
        at += 4u;
        for (r = 0; r < nr; r++)
            at = drw_row_next(p, at);
    }
    return at;
}
/* past the device extras entry at p[at] */
static uint32_t drw_extra_next(const uint8_t *p, uint32_t at)
{
    at += 6u + p[at + 5u];
    at += 1u + 2u * p[at];
    return at + eng_members_size(p, at);
}
/* device k's pages entry (*end past it), 0 none */
static uint32_t drw_page_at(const uint8_t *p, uint32_t len, uint32_t k, uint32_t *end)
{
    uint32_t at = eng_section_at(p, len, ENG_SEC_DEVICES), i;
    if (!at || at >= len || k >= p[at])
        return 0;
    for (at++, i = 0; i < k; i++)
        at = drw_page_next(p, at);
    *end = drw_page_next(p, at);
    return at;
}
static uint32_t drw_extra_at(const uint8_t *p, uint32_t len, uint32_t k, uint32_t *end)
{
    uint32_t at = eng_section_at(p, len, ENG_SEC_EXTRAS), i;
    if (!at || at >= len || k >= p[at])
        return 0;
    for (at++, i = 0; i < k; i++)
        at = drw_extra_next(p, at);
    *end = drw_extra_next(p, at);
    return at;
}
/* the members of the extras entry at p[at] into out (their count) */
static uint32_t drw_members(const uint8_t *p, uint32_t at, uint8_t *out)
{
    uint32_t n, run, from, k;
    at += 6u + p[at + 5u];
    at += 1u + 2u * p[at];
    (void)eng_members(p, at, &n, &run, &from);
    for (k = 0; k < n; k++)
        out[k] = (uint8_t)(run ? p[from] + k : p[from + k]);
    return n;
}
/* cable i of p (any form): from module, from output, to module, to input */
static void drw_cable(const uint8_t *p, uint32_t len, uint32_t i, uint8_t *c)
{
    uint32_t at = eng_records_end(p, len, 0), g, n = 0, k;
    if (eng_cables_grouped(p)) {
        for (g = 0; g < p[2] && i >= n + (k = p[at + (g >> 1)] >> (4u * (g & 1u)) & 15u); g++)
            n += k;
        at += (p[2] + 1u) / 2u + 2u * i;
        c[0] = p[at];
        c[1] = p[at + 1u] >> 4;
        c[2] = (uint8_t)g;
        c[3] = p[at + 1u] & 15u;
    } else {
        at += 4u * i;
        for (k = 0; k < 4u; k++)
            c[k] = p[at + k];
    }
}
/* where p's side section starts (its count byte; ENG_SIDES) */
static uint32_t drw_side_at(const uint8_t *p, uint32_t len)
{
    uint32_t at = eng_records_end(p, len, 0);
    return at + (eng_cables_grouped(p) ? (p[2] + 1u) / 2u + 2u * drw_ncab(p) : 4u * drw_ncab(p));
}
static uint32_t drw_side_size(const uint8_t *p, uint32_t b)
{
    return 2u + (p[1] >= ENG_SCALED && (b & ENG_SIDE_GAIN) ? 4u : 0u) + (p[1] >= ENG_SCALED && (b & ENG_SIDE_OFFSET) ? 4u : 0u);
}
/* cable i's side entry in p, 0 none */
static uint32_t drw_side_of(const uint8_t *p, uint32_t len, uint32_t i)
{
    uint32_t at = drw_side_at(p, len), n = p[at++], k;
    for (k = 0; k < n; k++, at += drw_side_size(p, p[at + 1u]))
        if (p[at] == i)
            return at;
    return 0;
}
static int drw_stereo(const uint8_t *p, uint32_t len, uint32_t m)
{
    uint32_t at = eng_rec_at(p, len, m);
    return at && (p[at + 1u] & ENG_REC_STEREO);
}

/* ---- the definitions */

/* a definition of this structure: built in, else in the effect store */
static int drw_has(uint32_t structure)
{
    uint32_t i;
    pt_hdr_t h;
    for (i = 0; i < FX_BUILTIN_N; i++)
        if (FX_BUILTIN[i].structure == structure)
            return 1;
    return pt_fx_find(structure, &h) >= 0;
}

/* the EFD1 record r (n bytes) of `structure` read into d; 0 ok, -1 not one (a body this code cannot splice) */
static int drw_parse(const uint8_t *r, uint32_t n, uint32_t structure, drw_def_t *d)
{
    uint32_t at, k, end, cnt;
    const uint8_t *b;
    if (n < 30u || (uint32_t)rd32(r) != EFD1_MAGIC || (uint32_t)rd32(r + 4) != structure)
        return -1;
    d->nt = r[10];
    d->nports = r[11];
    d->ports = r + 28;
    d->targets = r + 28u + 3u * d->nports;
    at = 28u + 3u * d->nports + d->nt;
    if (at + 2u > n || at + 2u + drw_rd16(r + at) != n)
        return -1;
    b = d->b = r + at + 2u;
    d->blen = drw_rd16(r + at);
    if (d->blen < 8u || b[0] != 0xA1u || b[1] != r[8] || b[1] < ENG_SIDES || b[1] > ENG_PATCH_VERSION || !eng_flags_ok(b)
        || !(b[6] & 32u) || !(b[7] & ENG_FLAG_EXTRAS) || !eng_records_end(b, d->blen, 0)
        || !eng_cables_to(b, d->blen, eng_records_end(b, d->blen, 0)) || !(at = eng_section_at(b, d->blen, ENG_SEC_DEVICES))
        || !eng_devices_end(b, d->blen, at) || !(at = eng_section_at(b, d->blen, ENG_SEC_EXTRAS)) || !eng_extras_end(b, d->blen, at))
        return -1;
    for (cnt = b[at], k = 0; k < cnt; k++)
        if (drw_extra_at(b, d->blen, k, &end) && (uint32_t)rd32(b + drw_extra_at(b, d->blen, k, &end) + 1u) == structure)
            break;
    if (k == cnt || !(d->ext = drw_extra_at(b, d->blen, k, &d->ext_end)) || !(d->page = drw_page_at(b, d->blen, k, &d->page_end))
        || b[d->page] != 1u)
        return -1;
    for (k = 0; k < 256u; k++)
        drw_map[k] = 0xFFu;
    for (cnt = drw_members(b, d->ext, drw_ma), k = 0; k < cnt; k++)
        if (drw_ma[k] >= b[2])
            return -1;
        else
            drw_map[drw_ma[k]] = 0;                 /* (marked: a member) */
    for (k = 0; k < d->nports; k++)
        if (d->ports[3u * k] > DRW_OUT_R || drw_map[d->ports[3u * k + 1u]])
            return -1;
    for (k = 0; k < d->nt; k++)
        if (drw_map[d->targets[k]])
            return -1;
    return 0;
}

/* the definition of `structure` into drw_rec and d; 0 ok, -1 none or not readable */
static int drw_load(uint32_t structure, drw_def_t *d)
{
    uint32_t i;
    int32_t n = -1;
    for (i = 0; i < FX_BUILTIN_N && n < 0; i++)
        if (FX_BUILTIN[i].structure == structure)
            n = lz_unpack(FX_BUILTIN[i].lz, FX_BUILTIN[i].lz_len, drw_rec, sizeof drw_rec) == FX_BUILTIN[i].len ? FX_BUILTIN[i].len : -2;
    if (n == -1)
        n = pt_fx_get(structure, drw_rec, sizeof drw_rec);
    return n < 0 ? -1 : drw_parse(drw_rec, (uint32_t)n, structure, d);
}

/* ---- editing the copy (it stays one eng_load takes after every step but the module cut's middle) */

static int drw_gap(uint8_t *p, uint32_t *len, uint32_t cap, uint32_t at, uint32_t n)
{
    if (*len + n > cap)
        return -1;
    eng_gap(p, len, at, n);
    return 0;
}

/* cables (ungrouped: 4 bytes each). Delete cable q, its side entry with it */
static void drw_cab_del(uint8_t *p, uint32_t *len, uint32_t q)
{
    uint32_t at = drw_side_at(p, *len), n = p[at], k, e = at + 1u, sz;
    for (k = 0; k < n; k++) {
        sz = drw_side_size(p, p[e + 1u]);
        if (p[e] == q) {
            eng_cut(p, len, e, sz);
            p[at]--;
            continue;
        }
        if (p[e] > q)
            p[e]--;
        e += sz;
    }
    eng_cut(p, len, eng_records_end(p, *len, 0) + 4u * q, 4u);
    k = drw_ncab(p) - 1u;
    p[4] = (uint8_t)k;
    p[5] = (uint8_t)(k >> 8);
}
/* insert cable c (from, out, to, in) after the last one into a module up to c's (the cables stay in the order their
 * grouped form needs), its side byte sb (0 none) and that entry's gain / offset bytes x; 0 ok, -1 no room */
static int drw_cab_add(uint8_t *p, uint32_t *len, uint32_t cap, const uint8_t *c, uint32_t sb, const uint8_t *x)
{
    uint32_t n = drw_ncab(p), cab = eng_records_end(p, *len, 0), q, at, e, k, cnt, sz = sb ? drw_side_size(p, sb) : 0u;
    for (q = n; q > 0u && p[cab + 4u * (q - 1u) + 2u] > c[2]; q--)
        ;
    if (n >= 255u || *len + 4u + sz > cap)
        return -1;
    at = cab + 4u * n;                                  /* (the side section) */
    for (cnt = p[at], e = at + 1u, k = 0; k < cnt && p[e] < q; k++)
        e += drw_side_size(p, p[e + 1u]);
    for (at = e; k < cnt; k++) {
        p[at]++;
        at += drw_side_size(p, p[at + 1u]);
    }
    if (sb) {
        eng_gap(p, len, e, sz);
        p[e] = (uint8_t)q;
        p[e + 1u] = (uint8_t)sb;
        for (k = 2; k < sz; k++)
            p[e + k] = x[k - 2u];
        p[cab + 4u * n]++;
    }
    eng_gap(p, len, cab + 4u * q, 4u);
    for (k = 0; k < 4u; k++)
        p[cab + 4u * q + k] = c[k];
    p[4] = (uint8_t)(n + 1u);
    p[5] = (uint8_t)((n + 1u) >> 8);
    return 0;
}
/* a grouped cable section as 4-byte cables, in its order (the side places stay); scratch: drw_rec */
static int drw_ungroup(uint8_t *p, uint32_t *len, uint32_t cap)
{
    uint32_t n = drw_ncab(p), at = eng_records_end(p, *len, 0), nb = (p[2] + 1u) / 2u, k;
    uint8_t c[4];
    if (!eng_cables_grouped(p))
        return 0;
    if (4u * n > sizeof drw_rec || *len + 4u * n - nb - 2u * n > cap)
        return -1;
    for (k = 0; k < n; k++) {
        drw_cable(p, *len, k, c);
        drw_rec[4u * k] = c[0], drw_rec[4u * k + 1u] = c[1], drw_rec[4u * k + 2u] = c[2], drw_rec[4u * k + 3u] = c[3];
    }
    if (4u * n >= nb + 2u * n)
        eng_gap(p, len, at, 4u * n - nb - 2u * n);
    else
        eng_cut(p, len, at, nb + 2u * n - 4u * n);
    for (k = 0; k < 4u * n; k++)
        p[at + k] = drw_rec[k];
    p[7] &= (uint8_t)~ENG_FLAG_CABLES3;
    return 0;
}
/* the 4-byte cables grouped again when they can be (in order of the module they go into, ports under 16, at most 15 into
 * a module) and it saves bytes, as the editor writes them (patchbin.ts cablesGrouped) */
static void drw_regroup(uint8_t *p, uint32_t *len)
{
    uint32_t n = drw_ncab(p), at = eng_records_end(p, *len, 0), nb = (p[2] + 1u) / 2u, k, t;
    for (k = 0; k < sizeof drw_rec && k < nb; k++)
        drw_rec[k] = 0;
    for (k = 0; k < n; k++) {
        const uint8_t *c = p + at + 4u * k;
        if (c[1] > 15u || c[3] > 15u || (k && c[2] < c[-2]) || nb + 2u * n > sizeof drw_rec)
            return;
        t = c[2];
        if ((drw_rec[t >> 1] >> (4u * (t & 1u)) & 15u) == 15u)
            return;
        drw_rec[t >> 1] = (uint8_t)(drw_rec[t >> 1] + (1u << (4u * (t & 1u))));
        drw_rec[nb + 2u * k] = c[0];
        drw_rec[nb + 2u * k + 1u] = (uint8_t)(c[1] << 4 | c[3]);
    }
    if (nb + 2u * n >= 4u * n)
        return;
    eng_cut(p, len, at, 4u * n - nb - 2u * n);
    for (k = 0; k < nb + 2u * n; k++)
        p[at + k] = drw_rec[k];
    p[7] |= ENG_FLAG_CABLES3;
}

/* a module index: kept above m moved down; -1 when it is m (the caller drops what holds it) */
static int drw_down(uint8_t *v, uint32_t m)
{
    if (*v == m)
        return -1;
    if (*v > m && *v != 0xFFu)
        (*v)--;
    return 0;
}
static void drw_jack_down(drw_jack_t *j, uint32_t m)
{
    uint32_t c, k;
    for (c = 0; c < 2u; c++)
        for (k = 0; k < j->n[c]; k++)
            (void)drw_down(&j->m[c][k], m);
}

/* the page entry at p[at] (*end past it): rows on module m leave, indices past m move down (op 0); or every module index
 * becomes drw_map's (op 1, a body's entry put in). 0 ok, -1 a plain device of m (op 0) */
static int drw_page_fix(uint8_t *p, uint32_t *len, uint32_t at, uint32_t *end, int op, uint32_t m)
{
    uint32_t g, r, np, nr, cnt, k;
    if (p[at] == 0u || p[at] == ENG_DEV_NAMED) {
        if (op)
            p[at + 1u] = drw_map[p[at + 1u]];
        else if (drw_down(&p[at + 1u], m))
            return -1;
        *end = drw_page_next(p, at);
        return 0;
    }
    at++;
    at += 1u + p[at];
    for (np = p[at++], g = 0; g < np; g++) {
        uint32_t pg;
        at += 1u + p[at];
        pg = at;                                        /* (part, parts, display, rows) */
        if (p[at + 2u]) {
            uint8_t e = (uint8_t)(p[at + 2u] - 1u);
            if (op)
                e = drw_map[e];
            p[at + 2u] = (uint8_t)(op ? e + 1u : drw_down(&e, m) ? 0u : e + 1u);
        }
        nr = p[at + 3u];
        at += 4u;
        for (r = 0; r < nr; r++) {
            uint32_t next = drw_row_next(p, at), more = (p[at + 1u] & ENG_ROW_MORE) && !(p[at + 1u] & 0x80u), x;
            if (op)
                p[at] = drw_map[p[at]];
            else if (p[at] == m) {
                eng_cut(p, len, at, next - at);
                p[pg + 3u]--;
                continue;
            } else
                (void)drw_down(&p[at], m);
            if (more) {
                x = at + 2u + 1u + p[at + 2u];             /* (the further parameters: u8 n, n x (module, parameter)) */
                for (cnt = p[x], k = 0; k < cnt;) {
                    uint8_t *v = p + x + 1u + 2u * k;
                    if (op) {
                        *v = drw_map[*v];
                        k++;
                    } else if (*v == m) {
                        eng_cut(p, len, x + 1u + 2u * k, 2u);
                        p[x]--;
                        cnt--;
                    } else {
                        (void)drw_down(v, m);
                        k++;
                    }
                }
                next = drw_row_next(p, at);
            }
            at = next;
        }
    }
    *end = at;
    return 0;
}
/* the extras entry at p[at]: as drw_page_fix (a row on m becomes "not got", m leaves the members); -1 when m sits inside
 * a run of members */
static int drw_extra_fix(uint8_t *p, uint32_t *len, uint32_t at, uint32_t *end, int op, uint32_t m)
{
    uint32_t n, run, from, k;
    at += 6u + p[at + 5u];
    for (n = p[at++], k = 0; k < n; k++, at += 2u)
        if (p[at] != 0xFFu) {
            if (op)
                p[at] = drw_map[p[at]];
            else if (p[at] == m)
                p[at] = p[at + 1u] = 0xFFu;
            else
                (void)drw_down(&p[at], m);
        }
    (void)eng_members(p, at, &n, &run, &from);
    if (run) {
        if (op)
            p[from] = drw_map[p[from]];
        else if (m >= p[from] && m < p[from] + n)
            return -1;
        else if (p[from] > m)
            p[from]--;
    } else
        for (k = 0; k < n;) {
            if (op) {
                p[from + k] = drw_map[p[from + k]];
                k++;
            } else if (p[from + k] == m) {
                eng_cut(p, len, from + k, 1u);
                if (p[at] == ENG_MEMBER_WIDE)
                    p[at + 1u]--;
                else
                    p[at]--;
                n--;
            } else
                (void)drw_down(&p[from + k++], m);
        }
    *end = at + eng_members_size(p, at);
    return 0;
}

/* where the macro ranges start (flag bit 1), past the rack */
static uint32_t drw_ranges_at(const uint8_t *p, uint32_t len)
{
    uint32_t at = eng_section_at(p, len, ENG_SEC_FX);
    return at ? eng_rack_end(p, len, at) : 0u;
}

/* every reference to module m after the cables leaves (or refuses: -1), every index past it moves down; the records,
 * the cables and the B set stay as they are. The sections from the last to the first, each found past the ones before it,
 * which are not touched yet (the routes' walk asks each route's module for its type) */
static int drw_refs_down(uint8_t *p, uint32_t *len, uint32_t m)
{
    uint32_t at, n, k, e, end, t, c;
    if ((at = eng_maps_at(p, *len)) && at < *len) {                       /* MIDI maps: u8 n, 5 bytes each */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++)
            if (p[e + 1u] == m) {
                eng_cut(p, len, e, ENG_MAP_BYTES);
                p[at]--;
            } else
                (void)drw_down(&p[e + 1u], m), e += ENG_MAP_BYTES;
        if (!p[at])
            eng_cut(p, len, at, 1u);                  /* (no section: no mappings) */
    }
    if ((p[6] & 2u) && (at = drw_ranges_at(p, *len))) {                   /* macro ranges: u8 n, 5 bytes each */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++)
            if (p[e] == m) {
                eng_cut(p, len, e, 5u);
                p[at]--;
            } else
                (void)drw_down(&p[e], m), e += 5u;
    }
    if ((p[7] & (ENG_FLAG_FX_BUS >> 8)) && (at = eng_section_at(p, *len, ENG_SEC_FX)))   /* the rack's targets */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++) {
            for (c = 0; c < p[e + 1u];)
                if (p[e + 2u + c] == m) {
                    eng_cut(p, len, e + 2u + c, 1u);
                    p[e + 1u]--;
                } else
                    (void)drw_down(&p[e + 2u + c++], m);
            e += 2u + p[e + 1u];
        }
    if ((p[7] & ENG_FLAG_ORIGINS) && (at = eng_section_at(p, *len, ENG_SEC_ORIGINS))) {   /* u16 n, (module, pattern, u32) */
        for (n = drw_rd16(p + at), e = at + 2u, k = 0; k < n; k++)
            if (p[e] == m) {
                eng_cut(p, len, e, 6u);
                t = drw_rd16(p + at) - 1u;
                p[at] = (uint8_t)t, p[at + 1u] = (uint8_t)(t >> 8);
            } else
                (void)drw_down(&p[e], m), e += 6u;
    }
    if ((p[6] & 128u) && (at = eng_section_at(p, *len, ENG_SEC_NAMES)))   /* Drum map row names: per map its module */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++) {
            uint32_t sz = names_entry(p, *len, e);
            if (p[e] == m) {
                eng_cut(p, len, e, sz);
                p[at]--;
            } else
                (void)drw_down(&p[e], m), e += sz;
        }
    if ((p[6] & 64u) && (at = eng_section_at(p, *len, ENG_SEC_BUTTONS))) {   /* the Toggles' modules */
        const uint32_t kinds = at;
        for (e = at + ENG_PANEL_BUTTONS, k = 0; k < ENG_PANEL_BUTTONS; k++) {
            if (p[kinds + k] == ENG_BTN_TOGGLE) {
                for (c = 0; c < p[e];)
                    if (p[e + 1u + c] == m) {
                        eng_cut(p, len, e + 1u + c, 1u);
                        p[e]--;
                    } else
                        (void)drw_down(&p[e + 1u + c++], m);
            }
            if (p[kinds + k] == ENG_BTN_TOGGLE || p[kinds + k] == ENG_BTN_PAGE)
                e += 1u + (p[kinds + k] == ENG_BTN_PAGE ? 2u : 1u) * p[e];
        }
    }
    if ((p[7] & ENG_FLAG_EXTRAS) && (at = eng_section_at(p, *len, ENG_SEC_EXTRAS)))
        for (n = p[at], e = at + 1u, k = 0; k < n; k++, e = end)
            if (drw_extra_fix(p, len, e, &end, 0, m))
                return -1;
    if ((p[6] & 32u) && (at = eng_section_at(p, *len, ENG_SEC_DEVICES)))
        for (n = p[at], e = at + 1u, k = 0; k < n; k++, e = end)
            if (drw_page_fix(p, len, e, &end, 0, m))
                return -1;
    if ((p[7] & ENG_FLAG_LOCKS) && (at = eng_section_at(p, *len, ENG_SEC_LOCKS)))   /* a track or a locked row on m: refused */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++) {
            uint32_t rows = p[e + 1u], r;
            if (drw_down(&p[e], m))
                return -1;
            for (e += 2u, r = 0; r < rows; r++) {
                for (c = 0; c < p[e]; c++)
                    if (drw_down(&p[e + 1u + 2u * c], m))
                        return -1;
                e += 1u + 2u * p[e];
            }
            for (t = p[e++], r = 0; r < t; r++)
                e += 2u + 6u * p[e + 1u];
        }
    if ((p[7] & ENG_FLAG_PATTERNS) && (at = eng_section_at(p, *len, ENG_SEC_PATTERNS))) {
        uint32_t np, q, b;
        for (n = p[at + 2u], e = at + 3u, k = 0; k < n; k++) {
            if (drw_down(&p[e], m))
                return -1;
            for (np = p[e + 1u], e += 2u, q = 0; q < np; q++) {
                if (p[e] == 0xFFu) {
                    e++;
                    continue;
                }
                c = eng_count_at(p, e, &b);
                e += b;
                e += 2u + c * ((p[e] & 0x80u) ? 2u : 4u);
            }
        }
    }
    if ((p[6] & 16u) && (at = eng_section_at(p, *len, ENG_SEC_NOTES))) {
        uint32_t b;
        for (n = p[at], e = at + 1u, k = 0; k < n; k++) {
            if (drw_down(&p[e], m))
                return -1;
            c = eng_count_at(p, e + 1u, &b);
            e += 1u + b + 4u * c;
        }
    }
    if ((p[6] & 8u) && (at = eng_section_at(p, *len, ENG_SEC_NOTES))) {   /* the routes end where the notes would start */
        uint32_t r = eng_cables_end(p, *len);
        if ((p[6] & 4u))
            r = p[1] >= ENG_WTABS ? eng_wtab_end(p, *len, r) : r + p[2];
        for (n = p[r], e = r + 1u, k = 0; k < n; k++) {
            int ty = eng_type_at(p, *len, p[e]);
            uint32_t sz = 2u + (ty < 0 ? 0u : eng_mask_bytes(&DEFS[ty], p[1]));
            if (ty < 0)
                return -1;
            if (p[e] == m) {
                eng_cut(p, len, e, sz);
                p[r]--;
            } else
                (void)drw_down(&p[e], m), e += sz;
        }
    }
    return 0;
}

/* module m leaves the copy: every reference to it (drw_refs_down), its cables, then its record, membership byte, B
 * entry and disabled-input mask byte together; the taps and destinations follow. 0 ok, -1 refused */
static int drw_mod_del(uint8_t *p, uint32_t *len, uint32_t m)
{
    uint32_t n = p[2], g = p[3], at, q, rec, rsz, bmask = 0, bent = 0, bsz = 0, msk = 0, k;
    uint8_t *c;
    if (drw_refs_down(p, len, m))
        return -1;
    for (q = drw_ncab(p); q-- > 0u;) {
        c = p + eng_records_end(p, *len, 0) + 4u * q;
        if (c[0] == m || c[2] == m)
            drw_cab_del(p, len, q);
    }
    at = eng_records_end(p, *len, 0);
    for (q = 0; q < drw_ncab(p); q++)
        (void)drw_down(&p[at + 4u * q], m), (void)drw_down(&p[at + 4u * q + 2u], m);
    for (k = 0; k < g; k++) {                                   /* a poly group's note source: 1 + its module */
        uint8_t *src = p + 8u + ENG_GROUP_REC * k + 44u;
        if (*src == m + 1u)
            return -1;
        if (*src > m + 1u)
            (*src)--;
    }
    for (rec = eng_records_at(p, *len), k = 0; k < n; k++) {   /* a Drum map's keys source: 2 + its module */
        if ((p[rec] & 0x7Fu) == T_DRUMMAP) {
            uint8_t *ks = p + rec + eng_rec_size(p, rec) - DRUMMAP_NDATA;
            if (*ks == m + 2u)
                *ks = 0;
            else if (*ks > m + 2u)
                (*ks)--;
        }
        if (k == m)
            at = rec;
        rec += eng_rec_size(p, rec);
    }
    rec = at;
    rsz = eng_rec_size(p, rec);
    at = eng_cables_to(p, *len, eng_records_end(p, *len, 0));   /* (the B set's mask, or what follows the cables) */
    if (p[6] & 1u) {
        bmask = at;
        if ((bent = eng_bset_walk(p, *len, at, m)) != 0u) {
            uint32_t np = eng_rec_npar(p, rec);
            bsz = (np + 7u) / 8u + 4u * eng_bits(p + bent, np);
        }
        at = eng_bset_walk(p, *len, at, 0xFFu);
    }
    if ((p[6] & 4u) && p[1] < ENG_WTABS)
        msk = at + m;
    if (msk)
        eng_cut(p, len, msk, 1u);
    if (bent)
        eng_cut(p, len, bent, bsz);
    if (bmask) {                                                /* the mask's bits past m move down one */
        for (k = m; k + 1u < n; k++) {
            uint32_t bit = p[bmask + ((k + 1u) >> 3)] >> ((k + 1u) & 7u) & 1u;
            p[bmask + (k >> 3)] = (uint8_t)((p[bmask + (k >> 3)] & ~(1u << (k & 7u))) | bit << (k & 7u));
        }
        p[bmask + ((n - 1u) >> 3)] &= (uint8_t)~(1u << ((n - 1u) & 7u));
        if ((n - 1u + 7u) / 8u < (n + 7u) / 8u)
            eng_cut(p, len, bmask + (n + 7u) / 8u - 1u, 1u);
    }
    eng_cut(p, len, rec, rsz);
    if (g)
        eng_cut(p, len, 8u + ENG_GROUP_REC * g + m, 1u);
    p[2] = (uint8_t)(n - 1u);
    drw_jack_down(&drw_from, m);
    drw_jack_down(&drw_to, m);
    return 0;
}

/* the record rec (rlen bytes) appended as module p[2], its B entry b (blen bytes, 0 none); 0 ok, -1 no room */
static int drw_mod_add(uint8_t *p, uint32_t *len, uint32_t cap, const uint8_t *rec, uint32_t rlen, const uint8_t *b, uint32_t blen)
{
    uint32_t n = p[2], g = p[3], rend, at, bmask = 0, bend = 0, msk = 0, grow;
    if (n >= ENG_MAX_MODULES)
        return -1;
    rend = eng_records_end(p, *len, 0);
    at = eng_cables_to(p, *len, rend);
    if (b && !(p[6] & 1u)) {                                    /* (a B side in a patch with none: its empty B set first) */
        if (drw_gap(p, len, cap, at, (n + 7u) / 8u))
            return -1;
        memset(p + at, 0, (n + 7u) / 8u);
        p[6] |= 1u;
        p[7] |= ENG_FLAG_MORPH_MODULES;
    }
    if (p[6] & 1u) {
        bmask = at;
        at = bend = eng_bset_walk(p, *len, at, 0xFFu);
    }
    if ((p[6] & 4u) && p[1] < ENG_WTABS)
        msk = at + n;
    grow = (bmask && !(n & 7u) ? 1u : 0u);
    if (*len + rlen + (b ? blen : 0u) + grow + (msk ? 1u : 0u) + (g ? 1u : 0u) > cap)
        return -1;
    if (msk) {
        eng_gap(p, len, msk, 1u);
        p[msk] = 0;
    }
    if (b) {
        eng_gap(p, len, bend, blen);
        memcpy(p + bend, b, blen);
    }
    if (grow) {
        eng_gap(p, len, bmask + n / 8u, 1u);
        p[bmask + n / 8u] = 0;
    }
    if (b)
        p[bmask + n / 8u] |= (uint8_t)(1u << (n & 7u));
    eng_gap(p, len, rend, rlen);
    memcpy(p + rend, rec, rlen);
    if (g) {
        eng_gap(p, len, 8u + ENG_GROUP_REC * g + n, 1u);
        p[8u + ENG_GROUP_REC * g + n] = 0;
    }
    p[2] = (uint8_t)(n + 1u);
    return 0;
}

/* the device references after the devices at d and up move by one (ins) or down past d (d itself: -1 when it is a
 * drawer's owner; its rack entry goes, the drawers close the gap) */
static int drw_devs_shift(uint8_t *p, uint32_t *len, uint32_t d, int ins)
{
    uint32_t at, n, k, e, nd, end;
    if ((p[7] & (ENG_FLAG_FX_BUS >> 8)) && (at = eng_section_at(p, *len, ENG_SEC_FX))) {
        for (n = p[at], e = at + 1u, k = 0; k < n;) {
            if (!ins && p[e] == d) {                    /* (its effect: out of the list and its drawer) */
                uint32_t dr = at + 1u, j, i;
                eng_cut(p, len, e, 2u + p[e + 1u]);
                p[at]--;
                n--;
                for (j = 0; j < n; j++)
                    dr += 2u + p[dr + 1u];
                for (nd = p[dr++], i = 0; i < nd; i++, dr += 3u)
                    if (p[dr + 1u] > k)
                        p[dr + 1u]--;
                    else if (p[dr + 1u] + p[dr + 2u] > k)
                        p[dr + 2u]--;
                continue;
            }
            if (p[e] >= d + (ins ? 0u : 1u))
                p[e] = (uint8_t)(ins ? p[e] + 1u : p[e] - 1u);
            e += 2u + p[e + 1u];
            k++;
        }
        for (nd = p[e++], k = 0; k < nd; k++, e += 3u)
            if (p[e] != ENG_RACK_OUTPUT) {
                if (!ins && p[e] == d)
                    return -1;
                if (p[e] >= d + (ins ? 0u : 1u))
                    p[e] = (uint8_t)(ins ? p[e] + 1u : p[e] - 1u);
            }
    }
    if ((p[6] & 64u) && (at = eng_section_at(p, *len, ENG_SEC_BUTTONS))) {   /* the Page buttons' devices */
        for (e = at + ENG_PANEL_BUTTONS, k = 0; k < ENG_PANEL_BUTTONS; k++) {
            uint32_t kind = p[at + k], c;
            if (kind == ENG_BTN_PAGE) {
                for (c = 0; c < p[e];)
                    if (!ins && p[e + 1u + 2u * c] == d) {
                        eng_cut(p, len, e + 1u + 2u * c, 2u);
                        p[e]--;
                    } else {
                        uint8_t *v = p + e + 1u + 2u * c++;
                        if (*v >= d + (ins ? 0u : 1u))
                            *v = (uint8_t)(ins ? *v + 1u : *v - 1u);
                    }
            }
            if (kind == ENG_BTN_TOGGLE || kind == ENG_BTN_PAGE)
                e += 1u + (kind == ENG_BTN_PAGE ? 2u : 1u) * p[e];
        }
    }
    if ((p[7] & ENG_FLAG_EXTRAS) && (at = eng_section_at(p, *len, ENG_SEC_EXTRAS)))   /* the track bytes */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++, e = end) {
            uint32_t t = p[e], flag = t < ENG_KEYS_UNREACHED ? t & ENG_KEYS_UNREACHED_TRACK : 0u, v = t < ENG_KEYS_UNREACHED ? t & 0x7Fu : 0xFFu;
            end = drw_extra_next(p, e);
            if (v == 0xFFu)
                continue;
            if (!ins && v == d)
                p[e] = flag ? ENG_KEYS_UNREACHED : ENG_NO_TRACK;
            else if (v >= d + (ins ? 0u : 1u))
                p[e] = (uint8_t)(flag | (ins ? v + 1u : v - 1u));
        }
    return 0;
}
/* device d (its pages and extras entries, its rack entry) leaves the copy; 0 ok, -1 refused */
static int drw_dev_del(uint8_t *p, uint32_t *len, uint32_t d)
{
    uint32_t at, end;
    if (drw_devs_shift(p, len, d, 0) || !(at = drw_extra_at(p, *len, d, &end)))
        return -1;
    eng_cut(p, len, at, end - at);
    p[eng_section_at(p, *len, ENG_SEC_EXTRAS)]--;
    if (!(at = drw_page_at(p, *len, d, &end)))
        return -1;
    eng_cut(p, len, at, end - at);
    p[eng_section_at(p, *len, ENG_SEC_DEVICES)]--;
    return 0;
}
/* the body's effect device goes in as device d of the copy (its module indices drw_map's); 0 ok, -1 no room */
static int drw_dev_add(uint8_t *p, uint32_t *len, uint32_t cap, uint32_t d, const drw_def_t *f)
{
    uint32_t at, end, sec, n, k, e;
    sec = eng_section_at(p, *len, ENG_SEC_DEVICES);
    if (!sec || (n = p[sec]) >= DRW_DEVS || d > n || *len + (f->page_end - f->page) + (f->ext_end - f->ext) > cap)
        return -1;
    (void)drw_devs_shift(p, len, d, 1);
    sec = eng_section_at(p, *len, ENG_SEC_EXTRAS);
    for (at = sec + 1u, k = 0; k < d; k++)
        at = drw_extra_next(p, at);
    eng_gap(p, len, at, f->ext_end - f->ext);
    memcpy(p + at, f->b + f->ext, f->ext_end - f->ext);
    if (p[at] < ENG_KEYS_UNREACHED)                          /* (the body's track byte names the body's devices) */
        p[at] = ENG_NO_TRACK;
    if (p[at + 5u]) {                                        /* (no preset name: a new effect is set to none) */
        eng_cut(p, len, at + 6u, p[at + 5u]);
        p[at + 5u] = 0;
    }
    (void)drw_extra_fix(p, len, at, &e, 1, 0);
    p[sec]++;
    sec = eng_section_at(p, *len, ENG_SEC_DEVICES);
    for (at = sec + 1u, k = 0; k < d; k++)
        at = drw_page_next(p, at);
    eng_gap(p, len, at, f->page_end - f->page);
    memcpy(p + at, f->b + f->page, f->page_end - f->page);
    (void)drw_page_fix(p, len, at, &end, 1, 0);
    p[sec]++;
    return 0;
}
/* a rack entry for device dev (targets: the body's, drw_map's) at place e of the effects, in drawer r (its last) */
static int drw_rack_add(uint8_t *p, uint32_t *len, uint32_t cap, uint32_t r, uint32_t e, uint32_t dev, const drw_def_t *f, uint32_t *runs)
{
    uint32_t at = eng_section_at(p, *len, ENG_SEC_FX), k, x, nd, nt = f->nt;
    if (p[at] >= ENG_FX_EFFECTS)
        return -1;
    if (*runs + nt > ENG_FX_RUNS)                            /* (past the runs of all effects: ordinary bypass, rack-plan.ts) */
        nt = 0;
    *runs += nt;
    for (x = at + 1u, k = 0; k < e; k++)
        x += 2u + p[x + 1u];
    if (drw_gap(p, len, cap, x, 2u + nt))
        return -1;
    p[x] = (uint8_t)dev;
    p[x + 1u] = (uint8_t)nt;
    for (k = 0; k < nt; k++)
        p[x + 2u + k] = drw_map[f->targets[k]];
    p[at]++;
    for (x = at + 1u, k = 0; k < p[at]; k++)
        x += 2u + p[x + 1u];
    for (nd = p[x++], k = 0; k < nd; k++, x += 3u)
        if (k == r)
            p[x + 2u]++;
        else if (p[x + 1u] >= e && (p[x + 1u] > e || p[x + 2u]))
            p[x + 1u]++;
    return 0;
}

/* ---- the chain */

static void drw_end_add(drw_jack_t *j, uint32_t ch, uint32_t m, uint32_t q)
{
    uint32_t k;
    for (k = 0; k < j->n[ch]; k++)
        if (j->m[ch][k] == m && j->q[ch][k] == q)
            return;
    if (j->n[ch] < DRW_ENDS) {
        j->m[ch][j->n[ch]] = (uint8_t)m;
        j->q[ch][j->n[ch]++] = (uint8_t)q;
    }
}
static int drw_has_end(const drw_jack_t *j, uint32_t ch, uint32_t m, uint32_t q)
{
    uint32_t k;
    for (k = 0; k < j->n[ch]; k++)
        if (j->m[ch][k] == m && j->q[ch][k] == q)
            return 1;
    return 0;
}
static int drw_same(const drw_jack_t *j)                 /* both channels the same endpoints (fx-drawer.ts sameEnds) */
{
    uint32_t k;
    if (j->n[0] != j->n[1])
        return 0;
    for (k = 0; k < j->n[0]; k++)
        if (!drw_has_end(j, 1, j->m[0][k], j->q[0][k]))
            return 0;
    return 1;
}
static int drw_all_stereo(const uint8_t *p, uint32_t len, const drw_jack_t *j, uint32_t ch)
{
    uint32_t k;
    for (k = 0; k < j->n[ch]; k++)
        if (!drw_stereo(p, len, j->m[ch][k]))
            return 0;
    return j->n[ch] > 0u;
}
/* the effect's chain jacks (its definition's endpoints through drw_map) */
static void drw_jacks(const drw_def_t *f, drw_jack_t *in, drw_jack_t *out)
{
    uint32_t k;
    in->n[0] = in->n[1] = out->n[0] = out->n[1] = 0;
    for (k = 0; k < f->nports; k++) {
        const uint8_t *e = f->ports + 3u * k;
        drw_end_add(e[0] < DRW_OUT_L ? in : out, e[0] & 1u, drw_map[e[1]], e[2]);
    }
}
/* a cable from (fm, fq) to (tm, tq), side sb (0 whole, 1 L, 2 R), unless the copy has it */
static int drw_link(uint8_t *p, uint32_t *len, uint32_t cap, uint32_t fm, uint32_t fq, uint32_t tm, uint32_t tq, uint32_t sb)
{
    uint32_t at = eng_records_end(p, *len, 0), k, n = drw_ncab(p);
    uint8_t c[4];
    for (k = 0; k < n; k++)
        if (p[at + 4u * k] == fm && p[at + 4u * k + 1u] == fq && p[at + 4u * k + 2u] == tm && p[at + 4u * k + 3u] == tq)
            return 0;
    c[0] = (uint8_t)fm, c[1] = (uint8_t)fq, c[2] = (uint8_t)tm, c[3] = (uint8_t)tq;
    return drw_cab_add(p, len, cap, c, sb, 0);
}
/* t (on channel R) is the right jack of an input pair whose left jack `to` lists on channel L (fx-drawer.ts pairRight) */
static int drw_pair_right(const uint8_t *p, uint32_t len, const drw_jack_t *to, uint32_t m, uint32_t q)
{
    int ty = eng_type_at(p, len, m), r = ty >= 0 && ty != T_STUTIL ? DEF_RIN((uint32_t)ty) : -1;
    return r >= 0 && q == (uint32_t)r && drw_has_end(to, 0, m, 0);
}
/* fx-drawer.ts applyChain's step: from's jacks into to's */
static int drw_step(uint8_t *p, uint32_t *len, uint32_t cap, const drw_jack_t *from, const drw_jack_t *to)
{
    uint32_t i, j, rc = 0;
    int fs = drw_same(from), ts = drw_same(to);
    if (ts && drw_all_stereo(p, *len, to, 0) && !fs) {
        for (i = 0; i < from->n[0]; i++)
            for (j = 0; j < to->n[0]; j++)
                rc |= (uint32_t)drw_link(p, len, cap, from->m[0][i], from->q[0][i], to->m[0][j], to->q[0][j],
                                         drw_has_end(from, 1, from->m[0][i], from->q[0][i]) ? 0u : 1u);
        for (i = 0; i < from->n[1]; i++)
            if (!drw_has_end(from, 0, from->m[1][i], from->q[1][i]))
                for (j = 0; j < to->n[0]; j++)
                    rc |= (uint32_t)drw_link(p, len, cap, from->m[1][i], from->q[1][i], to->m[0][j], to->q[0][j], 2u);
    } else if (fs && drw_all_stereo(p, *len, from, 0) && !ts) {
        for (j = 0; j < to->n[0]; j++)
            for (i = 0; i < from->n[0]; i++)
                rc |= (uint32_t)drw_link(p, len, cap, from->m[0][i], from->q[0][i], to->m[0][j], to->q[0][j],
                                         drw_has_end(to, 1, to->m[0][j], to->q[0][j]) ? 0u : 1u);
        for (j = 0; j < to->n[1]; j++)
            if (!drw_has_end(to, 0, to->m[1][j], to->q[1][j]))
                for (i = 0; i < from->n[1]; i++)
                    rc |= (uint32_t)drw_link(p, len, cap, from->m[1][i], from->q[1][i], to->m[1][j], to->q[1][j], 2u);
    } else {
        for (i = 0; i < from->n[0]; i++)
            for (j = 0; j < to->n[0]; j++)
                rc |= (uint32_t)drw_link(p, len, cap, from->m[0][i], from->q[0][i], to->m[0][j], to->q[0][j], 0u);
        for (j = 0; j < to->n[1]; j++)
            if (!fs || !drw_pair_right(p, *len, to, to->m[1][j], to->q[1][j]))
                for (i = 0; i < from->n[1]; i++)
                    rc |= (uint32_t)drw_link(p, len, cap, from->m[1][i], from->q[1][i], to->m[1][j], to->q[1][j], 0u);
    }
    return rc ? -1 : 0;
}

/* the chain's ends off the old drawer (its first effect's inputs, its last one's outputs; their definitions name the jacks),
 * or off an empty drawer's instrument (its cables into the Output, which go): drw_from, drw_to. dv: the old effects'
 * devices (cnt), own: the instrument's device; in: the old effects' modules (bit set). 0 ok, -1 no ends */
static int drw_ends(uint8_t *p, uint32_t *len, const uint8_t *dv, uint32_t cnt, uint32_t own, const uint8_t *in)
{
    drw_def_t f;
    drw_jack_t ji, jo;
    uint32_t at, end, k, q, n, side, ch, edge;
    uint8_t c[4];
    drw_from.n[0] = drw_from.n[1] = drw_to.n[0] = drw_to.n[1] = 0;
    if (!cnt) {
        if (!(at = drw_extra_at(p, *len, own, &end)))
            return -1;
        n = drw_members(p, at, drw_ma);
        for (q = drw_ncab(p); q-- > 0u;) {
            drw_cable(p, *len, q, c);
            for (k = 0; k < n && drw_ma[k] != c[0]; k++)
                ;
            if (k == n || eng_type_at(p, *len, c[2]) != T_OUTPUT || c[3] > OUTPUT_I_R)
                continue;
            drw_end_add(&drw_from, c[3], c[0], c[1]);
            drw_end_add(&drw_to, c[3], c[2], c[3]);
            drw_cab_del(p, len, q);
        }
    } else
        for (edge = 0; edge < 2u; edge++) {                     /* (0: the first effect's inputs, 1: the last's outputs) */
            uint32_t e = dv[edge ? cnt - 1u : 0u], structure;
            if (!(at = drw_extra_at(p, *len, e, &end)))
                return -1;
            structure = (uint32_t)rd32(p + at + 1u);
            n = drw_members(p, at, drw_ma);
            if (drw_load(structure, &f))
                return -1;
            {                                                   /* (the body's members, in order, are the patch's) */
                uint32_t bn = drw_members(f.b, f.ext, drw_mb), i;
                if (bn != n)
                    return -1;
                for (i = 0; i < 256u; i++)
                    drw_map[i] = 0xFFu;
                for (i = 0; i < n; i++)
                    if (eng_type_at(f.b, f.blen, drw_mb[i]) != eng_type_at(p, *len, drw_ma[i]))
                        return -1;
                    else
                        drw_map[drw_mb[i]] = drw_ma[i];
            }
            drw_jacks(&f, &ji, &jo);
            {
                const drw_jack_t *j = edge ? &jo : &ji;
                int st = drw_same(j) && drw_all_stereo(p, *len, j, 0);
                for (q = 0; q < drw_ncab(p); q++) {
                    uint32_t mine = edge ? 0u : 2u, other = edge ? 2u : 0u, s;
                    drw_cable(p, *len, q, c);
                    if (in[c[other] >> 3] >> (c[other] & 7u) & 1u)
                        continue;                               /* (inside the drawer) */
                    s = drw_side_of(p, *len, q);
                    side = s ? p[s + 1u] & 3u : 0u;
                    for (ch = 0; ch < 2u; ch++) {
                        if (!drw_has_end(j, ch, c[mine], c[mine + 1u]))
                            continue;
                        if (st && side && side != ch + 1u)
                            continue;
                        drw_end_add(edge ? &drw_to : &drw_from, ch, c[other], c[other + 1u]);
                    }
                }
            }
        }
    if (!drw_from.n[0] || !drw_to.n[0])
        return -1;
    for (ch = 0; ch < 2u; ch++)                                 /* (the source copied to an R that had none) */
        if (!drw_from.n[1])
            for (k = 0; k < drw_from.n[0]; k++)
                drw_end_add(&drw_from, 1, drw_from.m[0][k], drw_from.q[0][k]);
    if (!drw_to.n[1])                                            /* (the jack-pair rule left R free: its right jack) */
        for (k = 0; k < drw_to.n[0]; k++) {
            int ty = eng_type_at(p, *len, drw_to.m[0][k]), r = ty >= 0 && ty != T_STUTIL ? DEF_RIN((uint32_t)ty) : -1;
            drw_end_add(&drw_to, 1, drw_to.m[0][k], r >= 0 && drw_to.q[0][k] == 0u ? (uint32_t)r : drw_to.q[0][k]);
        }
    return 0;
}

/* ---- the rebuild */

/* the running patch src (slen bytes) with instrument device `own`'s drawer holding the n effects of structures st[], in
 * that order, into p (cap; *len). DRW_OK; DRW_MISSING: no definition of st[*miss]; DRW_ROOM: past the patch's room or
 * the binary's limits; DRW_SHAPE: a patch this does not take apart (the file's header) */
static int drw_build(const uint8_t *src, uint32_t slen, uint8_t *p, uint32_t *len, uint32_t cap, uint32_t own,
                     const uint32_t *st, uint32_t n, uint32_t *miss)
{
    static uint8_t dv[ENG_FX_EFFECTS] UI_POOL, in[32] UI_POOL;
    drw_def_t f;
    drw_jack_t ji, jo, prev;
    uint32_t at, k, nd, r = 0, first = 0, cnt = 0, need = ENG_SIDES, grouped, place, e, runs = 0, i, end, nm;
    if (n > ENG_FX_EFFECTS)
        return DRW_ROOM;
    for (k = 0; k < n; k++)
        if (!drw_has(st[k])) {
            *miss = k;
            return DRW_MISSING;
        }
    if (slen > cap || slen < 8u || src[1] < 66u || !(src[7] & (ENG_FLAG_FX_BUS >> 8)))
        return DRW_SHAPE;
    memcpy(p, src, slen);
    *len = slen;
    for (k = 0; k < n; k++) {
        if (drw_load(st[k], &f)) {
            *miss = k;
            return DRW_MISSING;
        }
        if (f.b[1] > need)
            need = f.b[1];
    }
    if (p[1] < need && eng_raise(p, len, cap, need))
        return DRW_SHAPE;
    grouped = eng_cables_grouped(p);
    if (drw_ungroup(p, len, cap))
        return DRW_ROOM;
    at = eng_section_at(p, *len, ENG_SEC_FX);                   /* the drawer: its effects' devices */
    for (k = 0, e = at + 1u; k < p[at]; k++)
        e += 2u + p[e + 1u];
    for (nd = p[e++]; r < nd && p[e + 3u * r] != own; r++)
        ;
    if (r == nd)
        return DRW_SHAPE;
    first = p[e + 3u * r + 1u];
    cnt = p[e + 3u * r + 2u];
    for (k = 0, e = at + 1u; k < first + cnt; k++) {
        if (k >= first)
            dv[k - first] = p[e];
        e += 2u + p[e + 1u];
    }
    memset(in, 0, sizeof in);
    for (k = 0; k < cnt; k++) {
        if (!(at = drw_extra_at(p, *len, dv[k], &end)) || (k && dv[k] != dv[k - 1u] + 1u))
            return DRW_SHAPE;
        for (nm = drw_members(p, at, drw_ma), i = 0; i < nm; i++)
            in[drw_ma[i] >> 3] |= (uint8_t)(1u << (drw_ma[i] & 7u));
    }
    place = cnt ? dv[0] : own + 1u;                              /* (the drawer's devices follow its instrument's) */
    if (drw_ends(p, len, dv, cnt, own, in))
        return DRW_SHAPE;
    for (k = cnt; k-- > 0u;) {                                   /* the old effects go: their devices, then their modules */
        if (!(at = drw_extra_at(p, *len, dv[k], &end)))
            return DRW_SHAPE;
        nm = drw_members(p, at, drw_ma);
        if (drw_dev_del(p, len, dv[k]))
            return DRW_SHAPE;
        for (i = 0; i < nm; i++) {                               /* (highest first: the rest keep their indices) */
            uint32_t j, top = 0, ti = 0;
            for (j = 0; j < nm; j++)
                if (drw_ma[j] != 0xFFu && drw_ma[j] >= top)
                    top = drw_ma[j], ti = j;
            drw_ma[ti] = 0xFFu;
            if (drw_mod_del(p, len, top))
                return DRW_SHAPE;
        }
    }
    at = eng_section_at(p, *len, ENG_SEC_FX);                    /* (the other effects' targets count against the runs) */
    for (k = 0, e = at + 1u; k < p[at]; k++) {
        runs += p[e + 1u];
        e += 2u + p[e + 1u];
    }
    prev = drw_from;
    for (k = 0; k < n; k++) {                                    /* the new effects in chain order */
        uint32_t bm, rec, base = p[2];
        if (drw_load(st[k], &f))
            return DRW_MISSING;
        for (bm = 0, i = 0; bm < f.b[2]; bm++)                   /* (drw_parse marked the members 0) */
            if (!drw_map[bm])
                drw_map[bm] = (uint8_t)(base + i++);
        if (base + i > ENG_MAX_MODULES)
            return DRW_ROOM;
        for (bm = 0, rec = eng_records_at(f.b, f.blen); bm < f.b[2]; rec += eng_rec_size(f.b, rec), bm++) {
            uint32_t bo = 0, bl = 0, np = eng_rec_npar(f.b, rec);
            if (drw_map[bm] == 0xFFu)
                continue;
            if ((f.b[6] & 1u) && (bo = eng_bset_walk(f.b, f.blen, eng_cables_to(f.b, f.blen, eng_records_end(f.b, f.blen, 0)), bm)))
                bl = (np + 7u) / 8u + 4u * eng_bits(f.b + bo, np);
            if (drw_mod_add(p, len, cap, f.b + rec, eng_rec_size(f.b, rec), bo ? f.b + bo : 0, bl))
                return DRW_ROOM;
            if ((f.b[rec] & 0x7Fu) == T_DRUMMAP) {                 /* (a keys source names the body's modules) */
                uint32_t ra = eng_rec_at(p, *len, drw_map[bm]);
                uint8_t *ks = p + ra + eng_rec_size(p, ra) - DRUMMAP_NDATA;
                *ks = *ks >= 2u && drw_map[*ks - 2u] != 0xFFu ? (uint8_t)(drw_map[*ks - 2u] + 2u) : (*ks >= 2u ? 0u : *ks);
            }
        }
        for (i = 0; i < drw_ncab(f.b); i++) {                    /* the cables between its modules */
            uint8_t c[4];
            uint32_t s;
            drw_cable(f.b, f.blen, i, c);
            if (drw_map[c[0]] == 0xFFu || drw_map[c[2]] == 0xFFu)
                continue;
            c[0] = drw_map[c[0]];
            c[2] = drw_map[c[2]];
            s = drw_side_of(f.b, f.blen, i);
            if (drw_cab_add(p, len, cap, c, s ? f.b[s + 1u] : 0u, s ? f.b + s + 2u : 0))
                return DRW_ROOM;
        }
        if (drw_dev_add(p, len, cap, place + k, &f) || drw_rack_add(p, len, cap, r, first + k, place + k, &f, &runs))
            return DRW_ROOM;
        drw_jacks(&f, &ji, &jo);
        if (drw_step(p, len, cap, &prev, &ji))
            return DRW_ROOM;
        prev = jo;
    }
    if (drw_step(p, len, cap, &prev, &drw_to))
        return DRW_ROOM;
    if (grouped)
        drw_regroup(p, len);
    return DRW_OK;
}

/* ---- loading a drawer preset (pages_ui.c dp_load) */

static uint8_t dp_said;                             /* the load put its own message on the bar (dev_preset_step leaves it) */
static char drw_name[PS_NAME + 1u];                 /* a rebuild waiting for its switch: its device's preset name, key */
static uint32_t drw_dev = UINT32_MAX, drw_key;

/* the preset (values pr_at, n; its drawer st, ns effects) where the drawer cannot be rebuilt (fw-contract.md (b)): the
 * instrument's rows, then the effects the drawer holds that match the preset's in order (each one's rows and on/off), up
 * to the first whose rows the FM-1 cannot count (no definition and not in the drawer) */
static void drw_partial(uint32_t d, const uint32_t *st, uint32_t ns, int n)
{
    dp_at_t s;
    drw_def_t f;
    uint32_t first, cnt, i, e, cur = 0, at = pg_dev[d].nrows, rows, own = pg_dev[d].bin;
    if ((uint32_t)n < pg_dev[d].nrows + 4u || !ds_rows_ok(dp_eng(&s, d), 0))
        return;
    (void)ds_walk(&s, 0, pg_dev[d].nrows, 0);
    if (!dp_drawer(d, &first, &cnt))
        return;
    for (i = 0; i < ns; i++) {
        for (e = first + cur; e < first + cnt && pg_dev[pages_dev_of(eng_fx_device(e))].structure != st[i]; e++)
            ;
        if (e < first + cnt) {
            uint32_t ed = pages_dev_of(eng_fx_device(e));
            rows = pg_dev[ed].nrows;
            if (at + 1u + rows + 4u > (uint32_t)n)
                break;
            if ((pr_at[at] == 0 || pr_at[at] == 65536) && ds_point(&s, pg_dev[ed].bin) && ds_rows_ok(&s, at + 1u)) {
                (void)ds_walk(&s, at + 1u, rows, 1);
                ds_fx_switch(&s, e, pr_at[at] != 0);
            }
            (void)ds_point(&s, own);
            cur = e - first + 1u;
        } else if (!drw_load(st[i], &f))
            rows = f.b[f.ext + 6u + f.b[f.ext + 5u]];
        else
            break;
        at += 1u + rows;
    }
}

/* list entry k of device d is a v2 drawer preset (dp_entry read it: values pr_at, n; its DRAWER section) whose drawer is
 * not the device's: the drawer is rebuilt in drw_buf's buffer, the preset's values go into it (the row walker, as the
 * palette's next sound takes them), and drw_switch makes it the running patch on the bar with the palette's fades (Q1b).
 * A drawer that cannot be rebuilt: drw_partial, the bar says why. 0; -1 a malformed section */
static int drw_preset(uint32_t d, const char *nm, int n)
{
    static uint32_t st[ENG_FX_EFFECTS] UI_POOL;
    const int32_t *sec;
    const uint8_t *src;
    uint32_t w, k, ns, cap = 0, len = 0, miss = 0, slen, key = pr_key;
    dp_at_t s;
    uint8_t *buf;
    int rc;
    char m[32];
    if (!(sec = ps_section(PS_SEC_DRAWER, &w)) || !w || (ns = (uint32_t)sec[0]) + 1u != w || ns > ENG_FX_EFFECTS)
        return -1;
    for (k = 0; k < ns; k++)
        st[k] = (uint32_t)sec[1u + k];
    src = pages_src(&slen);
    buf = src ? drw_buf(&cap) : 0;
    rc = buf ? drw_build(src, slen, buf, &len, cap, pg_dev[d].bin, st, ns, &miss) : DRW_SHAPE;
    if (rc == DRW_OK && (dp_pb_open(&s, buf, &len, cap, pg_dev[d].bin, pg_dev[d].structure) || !ds_check(&s, n)))
        rc = DRW_SHAPE;
    if (rc == DRW_OK) {
        (void)dp_rows(&s, n, 1);
        pb_name(&s, nm);
        for (k = 0; k < PS_NAME && nm[k]; k++)
            drw_name[k] = nm[k];
        drw_name[k] = 0;
        drw_dev = d;
        drw_key = key;
        dp_name_set(d, nm);                             /* (named now: the next PRESET turn steps on from it) */
        pg_pstructure[d] = key;
        drw_switch(len);
        return 0;
    }
    drw_partial(d, st, ns, n);
    dp_name_set(d, nm);
    pg_pstructure[d] = key;
    if (rc == DRW_MISSING) {                           /* (the FM-1 has no name for an effect it has no definition of) */
        static const char hex[] = "0123456789ABCDEF";
        char *q = put(m, MSG_EFFECT_MISSING);
        for (k = 0; k < 8u; k++)
            *q++ = hex[st[miss] >> (28u - 4u * k) & 15u];
        *q = 0;
    } else
        put(m, MSG_DRAWER_KEPT)[0] = 0;
    ui_msg(m, 2000);
    dp_said = 1;
    return 0;
}

/* the rebuilt patch is the running one now (the includer's switch loaded it): its device's preset name and key, the editor
 * told (EFFECTS DRAWER_NOW: it rebuilds its copy from the same preset) */
static void drw_commit(void)
{
    uint32_t d = drw_dev;
    drw_dev = UINT32_MAX;
    pg_built_at = 0xFFFFFFFFu;                          /* (the pages read again, the focus kept) */
    pages_ensure();
    if (d >= pg_ndev)
        return;
    dp_name_set(d, drw_name);
    pg_pstructure[d] = drw_key;
    m1_drawer_now(pg_dev[d].bin, drw_key, drw_name);
}

/* a live preset's DRAWER section names this structure (EFFECTS DEL answers S_USED; the store keeps its definition) */
static int drw_fx_used(uint32_t structure)
{
    static uint8_t slots[PS_SLOTS] UI_POOL;
    uint32_t j, ns, w, st, nv;
    const int32_t *sec;
    char nm[PS_NAME + 1u];
    for (ns = ps_list(0, slots, PS_SLOTS), j = 0; j < ns && j < PS_SLOTS; j++)
        if (!ps_read(slots[j], &st, nm, &nv) && (sec = ps_section(PS_SEC_DRAWER, &w)) != 0)
            for (nv = 1; nv < w; nv++)
                if ((uint32_t)sec[nv] == structure)
                    return 1;
    return 0;
}

/* the effect store keeps a definition while a live preset's DRAWER section names its structure (fw-contract.md (b)); the
 * others go, so does an older twin of one (a cut between a put's commit and its kill). After every preset store or delete
 * and at boot, with the pattern store's pl_gc. The built-ins are never in the store */
static void drw_fx_gc(void)
{
    pt_hdr_t h, o, x;
    uint32_t k = 0, j, structure, at;
    while (!pt_fx_at(k, &structure, &h)) {
        if (pt_fx_find(structure, &o) >= 0 && o.seq == h.seq && drw_fx_used(structure)) {
            k++;
            continue;
        }
        for (at = 0, j = 0; !pt_iter(&at, &x); at += pt_size(x.len))   /* (the k-th: killed by its place) */
            if (x.magic == PT_EMAGIC && x.len >= 8u && j++ == k) {
                if (pt_kill(at))
                    return;
                break;
            }
    }
}
