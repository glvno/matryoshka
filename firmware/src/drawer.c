/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The FX drawer rebuild on the FM-1 (Q1/Q1b, #1544) and the effect definitions it takes (Q17, #1546; docs/ledger
 * patches-and-presets.md D-1685..D-1690, D-1236, D-1237).
 *
 * A v2 drawer preset (presetstore.c, its DRAWER section) names the effects of its instrument's drawer in chain order. When
 * the drawer holds others, loading it rebuilds the drawer as the editor's rebuildDrawer does (D-1216, D-1236): drw_build
 * makes a copy of the running patch whose drawer holds exactly the preset's effects. Each of them keeps the drawer's first
 * effect of its structure not kept yet, whole (its modules where they are, every setting, every reference to them); the
 * others come from their definitions (an EFD1 record, web/src/effect-def.ts): the Library's factory effects come with the
 * factory sounds (the factory region's layout 5, factory.c fc_effect, written by export-defs), the user's own are in the
 * effect store (patstore.c EFX1 records, the editor's EFFECTS PUT). Lookup is by structure, built in first. The copy:
 *   - the kept effects leave the chain (drw_unplug: the cables on their chain jacks from outside them, fx-drawer.ts
 *     chainCables);
 *   - a walk over every section (drw_remap) takes the other old effects out and makes room for the new ones: their
 *     devices' pages, extras and rack entries go, every module and device index after them moves (two maps: old index ->
 *     new, DRW_GONE gone; a kept effect's device -> its place in the chain), the cables, MIDI maps, macro ranges, routes,
 *     toggles and page buttons on what goes go with it; then their records (membership bytes, B set entries, mask bytes);
 *   - in chain order, a kept effect's pages, extras and rack entries turn to its place (drw_place); a new effect's modules
 *     go before the wide tail (the body's members, their records and B entries, and the cables between them
 *     with their side entries), its device goes in at its place among the drawer's devices (pages and extras entries, its
 *     module indices the patch's), its rack entry at its place in the drawer;
 *   - the chain is wired taps -> E1 -> .. -> En -> destinations as fx-drawer.ts applyChain wires it (side cables where a
 *     one-module stereo effect meets its neighbours, the jack-pair rule).
 * drw_preset then gives each new effect the preset's SETTINGS (every parameter and bypass of its modules, drw_settings)
 * before the row walker sets every row, so nothing a preset holds comes from a definition's defaults.
 * The taps and the destinations are read off the old chain: the cables into its first effect's chain inputs and out of its
 * last one's chain outputs (their definitions say which jacks those are). Packed cables are grouped by destination.
 * A patch this does not take apart is refused (DRW_SHAPE) and the preset loads as the drawer lets it (drw_partial, the bar
 * says FX DRAWER NOT REBUILT): an empty drawer (no chain to read the ends off), an old effect with no definition, and
 * the rare references to a module of an effect that goes that cannot simply go: a P-lock, a pattern origin, a Drum map's
 * row names, a Steps track, a poly group's note source, a device page of the module alone (D-1686).
 * Everything works in the caller's buffer and the borrowed scratch below; the patch it copies is never written.
 *
 * The scratch has no pool of its own (1.35's pool sharing): it borrows two buffers that hold nothing between main-loop
 * calls, inside one call (drw_preset, drw_partial, the EFFECTS hooks), never across two:
 *   - slotstore.c's sl_buf: the definition being read (drw_rec, at PT_NAME: patstore.c pt_fx_get reads a record into
 *     sl_buf with its name first, so the store's definition is read in place), then the cables with their side flags
 *     (drw_cb), then the drawer the preset names (drw_st). The gains and offsets share the definition's room while the
 *     cables come out and go back, and live at the end of the copy's buffer in between (drw_cab_take).
 *   - presetstore.c's ps_vbuf (the record read last): the maps, the chain jacks and the cable table's sizes, once the
 *     preset's values (pages_ui.c pr_vals) and its DRAWER section (drw_st) are copied out. drw_claim says ps_vbuf no
 *     longer holds that record (ps_rv = 0: a reader reads the record again, as after main.c's PRESET_GET2). */

#define DRW_REC_MAX PT_MAX                  /* an EFD1 record's longest */
#define DRW_SCALES (8u * ENG_MAX_CABLES)    /* one gain and one offset at most, each four bytes */
#define DRW_CB_MAX (sizeof(drw_cable_t) * ENG_MAX_CABLES)
#define DRW_ENDS 16u                        /* endpoints one channel of a chain jack holds at most (a drum kit's voices) */
#define DRW_DEVS 32u                        /* the devices a binary lists (patchbin.ts MAX_DEVICES) */
enum { DRW_OK = 0, DRW_MISSING = -1, DRW_ROOM = -2, DRW_SHAPE = -3, DRW_SIDES = -4 };
enum { DRW_IN_L, DRW_IN_R, DRW_OUT_L, DRW_OUT_R };
#define EFD1_MAGIC 0x31444645u

#define DRW_GONE UINT16_MAX
typedef struct { uint16_t src, dst; uint8_t out, in : 4, flags : 4; } drw_cable_t;
typedef struct { uint16_t m[2][DRW_ENDS]; uint8_t n[2], q[2][DRW_ENDS]; } drw_jack_t;
typedef struct {
    uint8_t *end;                           /* gains and offsets grow down from here, in cable order */
    uint16_t mm[ENG_MAX_MODULES];           /* old index -> new, DRW_GONE an old effect's */
    union {
        struct {
            drw_jack_t from, to, ji, jo, prev;
            uint8_t ma[256];                /* a definition's byte-sized members */
        };
        uint16_t counts[ENG_MAX_MODULES];   /* after wiring, the jacks are no longer needed */
    };
    uint16_t ncab, nx;
    uint8_t full;
} drw_scratch_t;
/* While definitions are live the scales are in the copy, not sl_buf. The device map and
 * definition sizes must survive scale transfers, so follow drw_st outside this overlay. */
typedef struct {
    uint16_t map[ENG_MAX_MODULES], ids[257];
    uint8_t mb[ENG_MAX_MODULES];
    uint16_t identity[DRW_DEVS];
} drw_maps_t;
#define drw_maps (*FM1_OPAQUE((drw_maps_t *)(void *)(sl_buf + PT_NAME + DRW_REC_MAX)))
_Static_assert(sizeof(drw_scratch_t) <= sizeof ps_vbuf, "the rebuild's maps and jacks fit in ps_vbuf");
_Static_assert(PT_NAME + DRW_REC_MAX + sizeof(drw_maps_t) <= DRW_SCALES && DRW_SCALES + DRW_CB_MAX + 5u * ENG_FX_EFFECTS + 2u * DRW_DEVS <= sizeof sl_buf
               && (DRW_SCALES + DRW_CB_MAX) % 4u == 0u, "the definition or scales, cables and word-aligned drawer fit in sl_buf");
/* the rebuild's scratch through a pointer the compiler keeps in a register or on the stack, not a 6-byte address load at
 * each use (about 250 B of drw_build's code and its helpers') */
#define drw_ps (*FM1_OPAQUE((drw_scratch_t *)(void *)ps_vbuf))
#define drw_rec (sl_buf + PT_NAME)
#define drw_cb (sl_buf + DRW_SCALES)
#define drw_st ((uint32_t *)(void *)(drw_cb + DRW_CB_MAX))
#define drw_sizes (drw_cb + DRW_CB_MAX + 4u * ENG_FX_EFFECTS)
#define drw_map (drw_maps.map)
#define drw_mm (drw_ps.mm)
#define drw_dm ((uint16_t *)(void *)(drw_sizes + ENG_FX_EFFECTS))
#define drw_ma (drw_ps.ma)
#define drw_mb (drw_maps.mb)
#define drw_from (drw_ps.from)
#define drw_to (drw_ps.to)
#define drw_nx (drw_ps.nx)
#define drw_full (drw_ps.full)
/* ps_vbuf is the rebuild's from here on (drw_parse and drw_build call it before they write the maps) */
static void drw_claim(void) { ps_rv = 0; }

typedef struct {
    const uint8_t *b;                       /* the body (a patch binary) */
    uint32_t blen, nports, nt, nm;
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
    at += eng_text_size(p, at);
    if (more == 1u)
        return at + 1u;
    if (more == 2u) {
        at += 1u + 2u * p[at];
        if (p[at] & ENG_NAMES_BUILT)                     /* (format 77, rule C: u8 type, u8 parameter) */
            return at + 3u;
        for (k = p[at++]; k; k--)
            at += eng_text_size(p, at);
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
        return at + 2u + eng_text_size(p, at + 2u);
    at++;
    at += eng_text_size(p, at);
    for (np = p[at++], g = 0; g < np; g++) {
        at += eng_text_size(p, at);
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
    uint32_t at = eng_section_at(p, len, ENG_SEC_DEVICES), i, n;
    if (!at || at >= len)
        return 0;
    at = eng_devs_first(p, at, &n);                     /* (past format 77's text table) */
    if (k >= n)
        return 0;
    for (i = 0; i < k; i++)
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
static uint32_t drw_ids(const uint8_t *p, uint32_t at, uint16_t *out)
{
    uint32_t n, run, from, k;
    at += 6u + p[at + 5u];
    at += 1u + 2u * p[at];
    (void)eng_members(p, at, &n, &run, &from);
    for (k = 0; k < n; k++)
        out[k] = eng_member_id(p, from, run, k);
    return n;
}
/* EFD1 bodies are plain, byte-addressed binaries. */
static uint32_t drw_members(const uint8_t *p, uint32_t at, uint8_t *out)
{
    unsigned n = drw_ids(p, at, drw_maps.ids);
    for (unsigned k = 0; k < n; k++)
        out[k] = drw_maps.ids[k] < ENG_NMOD8_MAX ? drw_maps.ids[k] : 255u;
    return n;
}
/* cable i of p (any form): from module, from output, to module, to input */
static void drw_cable(const uint8_t *p, uint32_t len, uint32_t i, uint16_t *c)
{
    eng_cable_get(p, eng_records_end(p, len, 0), i, c);
}
/* Offset of cable i's side flags (not the index), 0 if none. */
static uint32_t drw_side_of(const uint8_t *p, uint32_t len, uint32_t i)
{
    if (p[1] < ENG_SIDES)
        return 0;
    uint32_t at = eng_cables_only(p, len, eng_records_end(p, len, 0)), w = eng_side_width(p);
    uint32_t n = eng_side_word(p, at, w);
    for (at += w; n; n--, at += eng_side_size(w, p[at + w]))
        if (eng_side_word(p, at, w) == i)
            return at + w;
    return 0;
}
static int drw_stereo(const uint8_t *p, uint32_t len, uint32_t m)
{
    uint32_t at = eng_rec_at(p, len, m);
    return at && (p[at + 1u] & ENG_REC_STEREO);
}

/* ---- the definitions */

/* a built-in definition of this structure (the factory region's, factory.c fc_effect) */
static int drw_builtin(uint32_t structure)
{
    uint32_t k, s, n;
    for (k = 0; !fc_effect_at(k, &s, &n); k++)
        if (s == structure)
            return 1;
    return 0;
}

/* the EFD1 record r (n bytes) of `structure` read into d; 0 ok, -1 not one (a body this code cannot splice) */
static int drw_parse(const uint8_t *r, uint32_t n, uint32_t structure, drw_def_t *d)
{
    uint32_t at, k, cnt;
    const uint8_t *b;
    drw_claim();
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
    if (d->blen < 8u || b[0] != 0xA1u || b[1] != r[8] || b[1] < 66u || b[1] > ENG_PATCH_VERSION || eng_packed(b) || !eng_flags_ok(b)
        || !(b[6] & 32u) || !(b[7] & ENG_FLAG_EXTRAS) || !(at = eng_section_at(b, d->blen, ENG_SEC_DEVICES))
        || (b[at] & ENG_DEV_TABLE) || !(at = eng_devices_end(b, d->blen, at)) || !eng_extras_end(b, d->blen, at))
        return -1;
    cnt = b[at++];
    for (k = 0; k < cnt && (uint32_t)rd32(b + at + 1u) != structure; k++) at = drw_extra_next(b, at);
    if (k == cnt || !(d->page = drw_page_at(b, d->blen, k, &d->page_end)) || b[d->page] != 1u) return -1;
    d->ext = at;
    d->ext_end = drw_extra_next(b, at);
    memset(drw_map, 0xFF, sizeof drw_map);
    for (d->nm = cnt = drw_members(b, d->ext, drw_ma), k = 0; k < cnt; k++)
        if (drw_ma[k] >= b[2] || !drw_map[drw_ma[k]])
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
    int32_t n = fc_effect(structure, drw_rec, DRW_REC_MAX);
    if (n < 0)
        n = pt_fx_get(structure, drw_rec, DRW_REC_MAX);   /* (in place: drw_rec is sl_buf's payload) */
    return n < 0 ? -1 : drw_parse(drw_rec, (uint32_t)n, structure, d);
}

/* ---- editing the copy */

static int drw_gap(uint8_t *p, uint32_t *len, uint32_t cap, uint32_t at, uint32_t n)
{
    if (*len + n > cap)
        return -1;
    eng_gap(p, len, at, n);
    return 0;
}
static void drw_count(uint8_t *p, uint32_t at, uint32_t wide, uint32_t n)   /* a section's count (u8, or u16 LE) */
{
    p[at] = (uint8_t)n;
    if (wide)
        p[at + 1u] = (uint8_t)(n >> 8);
}
/* bytes [a, b) of p turned so that [m, b) comes first (three reversals: no room of its own) */
static void drw_rev(uint8_t *p, uint32_t a, uint32_t b)
{
    while (a + 1u < b) {
        uint8_t t = p[a];
        p[a++] = p[--b];
        p[b] = t;
    }
}
static void drw_rot(uint8_t *p, uint32_t a, uint32_t m, uint32_t b)
{
    drw_rev(p, a, m);
    drw_rev(p, m, b);
    drw_rev(p, a, b);
}

/* Cables stay unpacked outside the copy until the last step. A side travels with its cable, so changing format or
 * regrouping never has to edit a stored cable index. Only gain and offset bytes take room in the copy meanwhile. */
static uint32_t drw_cbn(void) { return drw_ps.ncab; }
static __attribute__((noinline)) drw_cable_t *drw_cab(uint32_t i) { return (drw_cable_t *)(void *)drw_cb + i; }
static uint32_t drw_scale_bytes(uint32_t b) { return eng_side_size(0, b) - 1u; }

static void drw_cab_del(uint32_t q)
{
    uint32_t size = drw_scale_bytes(drw_cab(q)->flags), k, x = drw_nx;
    if (size) {
        for (k = 0; k <= q; k++)
            x -= drw_scale_bytes(drw_cab(k)->flags);
        eng_open_gap(drw_ps.end - drw_nx, x, 0, size);
        drw_nx -= size;
    }
    eng_close_gap(drw_cb, sizeof(drw_cable_t) * drw_cbn(), sizeof(drw_cable_t) * q, sizeof(drw_cable_t));
    drw_ps.ncab--;
}
/* An effect's scale bytes go below the previous cable's, never into the growing patch. Chain cables have none. */
static int drw_cab_add(const uint16_t *c, uint32_t sb, const uint8_t *x, uint32_t room)
{
    uint32_t size = drw_scale_bytes(sb);
    if (drw_cbn() >= ENG_MAX_CABLES || drw_nx + size > room || c[3] >= MAX_IN || c[1] >= MAX_OUT)
        return -1;
    *drw_cab(drw_ps.ncab++) = (drw_cable_t){c[0], c[2], c[1], c[3], sb};
    if (size) {
        drw_nx += size;
        memcpy(drw_ps.end - drw_nx, x, size);
    }
    return 0;
}
/* Leave the copy a valid empty cable table, including the count in its own format. The removed section always
 * frees at least the gain and offset bytes, which can now occupy the end of the copy's buffer. */
static int drw_cab_take(uint8_t *p, uint32_t *len, uint32_t cap)
{
    side_info_t side;
    uint32_t n = drw_ncab(p), at = eng_records_end(p, *len, 0), w = eng_side_width(p), k, s, size;
    uint32_t e = eng_cables_checked(p, *len, at, &side);
    if (!e || p[1] < ENG_SIDES)
        return -1;
    drw_ps.ncab = n;
    drw_nx = 0;
    cab_t cables;
    cab_open(&cables, p, at);
    for (k = 0; k < n; k++) {
        uint16_t c[4];
        cab_next(&cables, c);
        if (c[0] >= eng_nmod(p) || c[2] >= eng_nmod(p) || c[3] >= MAX_IN) return -1;
        *drw_cab(k) = (drw_cable_t){c[0], c[2], c[1], c[3], 0};
    }
    for (s = side.at + w; s < e; s += size) {
        uint32_t b = p[s + w];
        drw_cab(eng_side_word(p, s, w))->flags = (uint8_t)b;
        s += w + 1u;
        size = drw_scale_bytes(b);
        drw_nx += size;
        memcpy(drw_cb - drw_nx, p + s, size);
    }
    /* Wide walkers always expect the per-destination counts, even for zero cables. */
    if (p[1] >= ENG_NMOD9) w += (eng_nmod(p) + 1u) / 2u;
    else p[7] &= (uint8_t)~ENG_FLAG_CABLES3;
    eng_cut(p, len, at + w, e - at - w);
    memset(p + at, 0, w);
    p[4] = p[5] = 0;
    drw_ps.end = p + cap;
    memcpy(drw_ps.end - drw_nx, drw_cb - drw_nx, drw_nx);
    return 0;
}
/* Emit cables and sides together in destination order when grouping saves room, else in their existing order.
 * With no more definitions to load, the scale bytes can leave the copy's buffer before we open the final gap. */
static uint32_t drw_nib(uint32_t v) { return v > 15u ? 15u : v; }
/* Inputs 11..14 signal sources 256 and up. Source bit 7 selects inputs 4..7. */
static unsigned drw_input(unsigned *src, unsigned in)
{
    if (*src < 256u) return drw_nib(in);
    *src -= 256u;
    if (in >= 8u) return 15u;
    *src |= (in & 4u) << 5;
    return 11u + (in & 3u);
}
static __attribute__((noinline)) int drw_cab_put(uint8_t *p, uint32_t *len, uint32_t cap)
{
    uint32_t n = drw_cbn(), nb = (eng_nmod(p) + 1u) / 2u, g = nb < 2u * n, k, t, i, at, s, w, bytes, ns = 0;
    uint32_t packed = eng_packed(p), extra = 0;
    uint16_t *cnt = drw_ps.counts;
    if (n > 255u && p[1] < ENG_CABLE16 && eng_raise(p, len, cap - drw_nx, ENG_CABLE16))
        return -1;
    at = eng_records_end(p, *len, 0);
    if (n <= 255u && p[1] == ENG_CABLE16 && !mix_stored(p, *len)) {
        eng_cut(p, len, at, 1u);
        p[1] = ENG_CABLE16 - 1u;
    }
    w = eng_side_width(p);
    memset(cnt, 0, sizeof drw_ps.counts);
    for (k = 0; k < n; k++) {
        const drw_cable_t *c = drw_cab(k);
        if (++cnt[c->dst] == 15u) extra += w;
        extra += (c->out > 14u) + (c->src >= 256u && c->in >= 8u);
        g &= c->out < 16u && cnt[c->dst] < 16u;
        ns += c->flags != 0;
    }
    g |= packed;
    s = g ? nb + 2u * n + (packed ? extra : 0u) : 4u * n;
    bytes = s + ns * (w + 1u) + drw_nx - (p[1] >= ENG_NMOD9 ? nb : 0u);
    if (*len + bytes > cap)
        return -1;
    memcpy(drw_cb - drw_nx, drw_ps.end - drw_nx, drw_nx);
    eng_gap(p, len, at, bytes);
    s += at;
    drw_count(p, s, w - 1u, ns);
    s += w;
    if (g) {
        for (k = 0; k < nb; k++)
            p[at++] = (uint8_t)(drw_nib(cnt[2u * k]) | drw_nib(cnt[2u * k + 1u]) << 4);
        for (k = 0; packed && k < eng_nmod(p); k++)
            if (cnt[k] >= 15u) {
                drw_count(p, at, w - 1u, cnt[k]);
                at += w;
            }
        p[7] |= ENG_FLAG_CABLES3;
    }
    for (k = 0, t = 0; k < n; t++) {
        const uint8_t *x = drw_cb;
        for (i = 0; i < n; i++) {
            const drw_cable_t *c = drw_cab(i);
            uint32_t size = drw_scale_bytes(c->flags);
            x -= size;
            if (g && c->dst != t)
                continue;
            if (g) {
                unsigned src = c->src, in = drw_input(&src, c->in);
                p[at++] = src;
                p[at++] = (uint8_t)(drw_nib(c->out) << 4 | in);
                if (packed && c->out >= 15u) p[at++] = c->out;
                if (in == 15u) p[at++] = c->in;
            } else {
                p[at++] = c->src;
                p[at++] = c->out;
                p[at++] = c->dst;
                p[at++] = c->in;
            }
            if (c->flags) {
                drw_count(p, s, w - 1u, k);
                s += w;
                p[s++] = c->flags;
                memcpy(p + s, x, size);
                s += size;
            }
            k++;
        }
    }
    drw_count(p, 4u, 1u, n);
    return 0;
}

/* a module index through map m (0xFF stays: none); -1 when it goes */
static int drw_mv(uint8_t *v, const uint16_t *m)
{
    if (*v == 0xFFu)
        return 0;
    unsigned id = m[*v];
    if (m == drw_map) drw_mb[*v] = 1;        /* identity pass: these slots must stay low */
    if (m != drw_dm && id != DRW_GONE && id >= ENG_NMOD8_MAX) drw_full = 1;
    *v = (uint8_t)id;
    return *v == 0xFFu ? -1 : 0;
}

/* the page entry at p[at] (*end past it): its module indices through mm, a row or a further parameter on a module that
 * goes leaves, a display on one goes to none. -1 a plain device of one */
static int drw_page_fix(uint8_t *p, uint32_t *len, uint32_t at, uint32_t *end, const uint16_t *mm)
{
    uint32_t g, r, np, nr, cnt, k;
    if (p[at] == 0u || p[at] == ENG_DEV_NAMED) {
        *end = drw_page_next(p, at);
        return drw_mv(&p[at + 1u], mm);
    }
    at++;
    at += eng_text_size(p, at);
    for (np = p[at++], g = 0; g < np; g++) {
        uint32_t pg;
        at += eng_text_size(p, at);
        pg = at;                                        /* (part, parts, display, rows) */
        if (p[at + 2u]) {
            p[at + 2u]--;
            (void)drw_mv(p + at + 2u, mm);
            p[at + 2u]++;
        }
        nr = p[at + 3u];
        at += 4u;
        for (r = 0; r < nr; r++) {
            uint32_t more = (p[at + 1u] & ENG_ROW_MORE) && !(p[at + 1u] & 0x80u), x;
            if (drw_mv(&p[at], mm)) {
                eng_cut(p, len, at, drw_row_next(p, at) - at);
                p[pg + 3u]--;
                continue;
            }
            if (more) {
                x = at + 2u + eng_text_size(p, at + 2u);   /* (the further parameters: u8 n, n x (module, parameter)) */
                for (cnt = p[x], k = 0; k < cnt;)
                    if (drw_mv(&p[x + 1u + 2u * k], mm)) {
                        eng_cut(p, len, x + 1u + 2u * k, 2u);
                        p[x]--;
                        cnt--;
                    } else
                        k++;
            }
            at = drw_row_next(p, at);
        }
    }
    *end = at;
    return 0;
}
/* Repack members after a drawer or track edit. A run can cross 253;
 * a split run containing high IDs needs little-endian pairs. */
static unsigned drw_encode_ids(uint8_t *out, const uint8_t *p, unsigned at, const uint16_t *mm, unsigned limit)
{
    unsigned n, form, from, count = 0, first = 0, run = 1, wide = 0;
    (void)eng_members(p, at, &n, &form, &from);
    for (unsigned k = 0; k < n; k++) {
        unsigned id = eng_member_id(p, from, form, k);
        if (id >= ENG_MAX_MODULES || (limit && id >= eng_nmod(p))) return 0;
        id = mm[id];
        if (!limit && id == DRW_GONE) continue;
        if (id >= ENG_MAX_MODULES || (limit && id >= limit)) return 0;
        if (!count) first = id;
        if (id != first + count) run = 0;
        if (id >= ENG_NMOD8_MAX) wide = 1;
        drw_count(out, 3u + 2u * count++, 1u, id);
    }
    /* Match the editor: two low IDs stay explicit. The pair 253,254
     * crosses the byte boundary and can still use a run. */
    form = run && (count > 2 || wide) && first < ENG_NMOD8_MAX ? 1u : wide * 2u;
    unsigned head = count >= 128u || form == 2 ? 3u : 1u;
    out[0] = head == 3u ? ENG_MEMBER_WIDE : count | (form << 7);
    out[1] = count;
    out[2] = form;
    if (form == 2) return 3u + 2u * count;
    if (form) count = 1;
    for (unsigned i = 0; i < count; i++) out[head + i] = out[3u + 2u * i];
    return head + count;
}
static int drw_extra_fix(uint8_t *p, uint32_t *len, uint32_t at, uint32_t *end, const uint16_t *mm)
{
    at += 6u + p[at + 5u];
    for (unsigned n = p[at++]; n; n--, at += 2u)
        if (drw_mv(p + at, mm)) p[at + 1u] = 0xFFu;
    unsigned old = eng_members_size(p, at);
    uint8_t *out = (uint8_t *)(void *)drw_maps.ids;
    unsigned size = drw_encode_ids(out, p, at, mm, 0);
    if (!size) return -1;
    if (size > old) {
        if (drw_gap(p, len, drw_ps.end - p - drw_nx, at, size - old)) return -1;
    } else if (size < old) eng_cut(p, len, at, old - size);
    memcpy(p + at, out, size);
    *end = at + size;
    return 0;
}

/* where the macro ranges start (flag bit 1), past the rack */
static uint32_t drw_ranges_at(const uint8_t *p, uint32_t len)
{
    uint32_t at = eng_section_at(p, len, ENG_SEC_FX);
    return at ? eng_rack_end(p, len, at) : 0u;
}

/* a list section at p[at] whose entries name a module: MIDI maps (5 bytes, the module second), macro ranges (5), pattern
 * origins (u16 count, 6), Drum map row names, notes, routes (sized as they say). The module through mm; an entry on one
 * that goes leaves (maps, ranges, routes) or refuses (-1: origins, names, notes) */
enum { DRW_L_MAPS, DRW_L_RANGES, DRW_L_ROUTES, DRW_L_ORIGINS, DRW_L_NAMES, DRW_L_NOTES };
static int drw_list(uint8_t *p, uint32_t *len, uint32_t at, uint32_t kind, const uint16_t *mm)
{
    uint32_t w = kind == DRW_L_ORIGINS, n = w ? drw_rd16(p + at) : p[at], e = at + 1u + w, o = kind == DRW_L_MAPS, k, sz, b;
    int ty;
    for (k = 0; k < n; k++) {
        if (kind <= DRW_L_RANGES)
            sz = 5u;
        else if (kind == DRW_L_ORIGINS)
            sz = 6u;
        else if (kind == DRW_L_NAMES)
            sz = names_entry(p, *len, e);
        else if (kind == DRW_L_NOTES)
            sz = eng_count_at(p, e + 1u, &b), sz = 1u + b + 4u * sz;
        else if ((ty = eng_type_at(p, *len, p[e])) < 0)          /* (the routes: the records are still the old ones) */
            return -1;
        else
            sz = 2u + eng_mask_bytes(&DEFS[ty], p[1]);
        if (!drw_mv(&p[e + o], mm)) {
            e += sz;
            continue;
        }
        if (kind >= DRW_L_ORIGINS)
            return -1;
        eng_cut(p, len, e, sz);
        drw_count(p, at, w, (w ? drw_rd16(p + at) : p[at]) - 1u);
    }
    return 0;
}

/* Walk every module index through mm (DRW_GONE removes it), every device through dm (0xFF removes it). What
 * names one that goes leaves with it or refuses (-1, the file's header). The records, their B set and mask bytes stay
 * (drw_rec_del). The sections from the last to the first, each found past the ones before it, which are not touched yet
 * (the routes' walk asks each route's module for its type) */
static int drw_remap(uint8_t *p, uint32_t *len, const uint16_t *mm, const uint16_t *dm)
{
    uint32_t at, n, k, e, c, t, r;
    if ((at = eng_maps_at(p, *len)) && at < *len) {                       /* MIDI maps */
        (void)drw_list(p, len, at, DRW_L_MAPS, mm);
        if (!p[at])
            eng_cut(p, len, at, 1u);                  /* (no section: no mappings) */
    }
    if ((p[6] & 2u) && (at = drw_ranges_at(p, *len)))
        (void)drw_list(p, len, at, DRW_L_RANGES, mm);
    if ((p[7] & (ENG_FLAG_FX_BUS >> 8)) && (at = eng_section_at(p, *len, ENG_SEC_FX))) {   /* the rack */
        for (n = p[at], e = at + 1u, k = 0; k < n;) {
            if (dm[p[e]] == 0xFFu) {                    /* (its effect: out of the list and its drawer) */
                uint32_t dr = at + 1u, j;
                eng_cut(p, len, e, 2u + p[e + 1u]);
                p[at] = (uint8_t)--n;
                for (j = 0; j < n; j++)
                    dr += 2u + p[dr + 1u];
                for (t = p[dr++], j = 0; j < t; j++, dr += 3u)
                    if (p[dr + 1u] > k)
                        p[dr + 1u]--;
                    else if (p[dr + 1u] + p[dr + 2u] > k)
                        p[dr + 2u]--;
                continue;
            }
            p[e] = dm[p[e]];
            for (c = 0; c < p[e + 1u];)
                if (drw_mv(&p[e + 2u + c], mm)) {
                    eng_cut(p, len, e + 2u + c, 1u);
                    p[e + 1u]--;
                } else
                    c++;
            e += 2u + p[e + 1u];
            k++;
        }
        for (n = p[e++], k = 0; k < n; k++, e += 3u)    /* (the drawers' owners) */
            if (p[e] != ENG_RACK_OUTPUT && (p[e] = dm[p[e]]) == 0xFFu)
                return -1;
    }
    if ((p[7] & ENG_FLAG_ORIGINS) && (at = eng_section_at(p, *len, ENG_SEC_ORIGINS)) && drw_list(p, len, at, DRW_L_ORIGINS, mm))
        return -1;
    if ((p[6] & 128u) && (at = eng_section_at(p, *len, ENG_SEC_NAMES)) && drw_list(p, len, at, DRW_L_NAMES, mm))
        return -1;
    if ((p[6] & 64u) && (at = eng_section_at(p, *len, ENG_SEC_BUTTONS)))   /* the Toggles' modules, the Page buttons' devices */
        for (e = at + ENG_PANEL_BUTTONS, k = 0; k < ENG_PANEL_BUTTONS; k++) {
            uint32_t w = p[at + k] == ENG_BTN_PAGE ? 2u : 1u;
            const uint16_t *m = w == 2u ? dm : mm;
            if (p[at + k] != ENG_BTN_TOGGLE && w == 1u)
                continue;
            for (c = 0; c < p[e];)
                if (drw_mv(&p[e + 1u + w * c], m)) {
                    eng_cut(p, len, e + 1u + w * c, w);
                    p[e]--;
                } else
                    c++;
            e += 1u + w * p[e];
        }
    if ((p[7] & ENG_FLAG_EXTRAS) && (at = eng_section_at(p, *len, ENG_SEC_EXTRAS)))
        for (n = p[at], e = at + 1u, k = 0; k < n; k++) {
            if (dm[k] == 0xFFu) {
                eng_cut(p, len, e, drw_extra_next(p, e) - e);
                p[at]--;
                continue;
            }
            if ((t = p[e]) < ENG_KEYS_UNREACHED) {       /* (the track byte: a device, its flag) */
                c = dm[t & 0x7Fu];
                p[e] = (uint8_t)(c != 0xFFu ? (t & ENG_KEYS_UNREACHED_TRACK) | c : t & ENG_KEYS_UNREACHED_TRACK ? ENG_KEYS_UNREACHED : ENG_NO_TRACK);
            }
            if (drw_extra_fix(p, len, e, &e, mm))
                return -1;
        }
    if ((p[6] & 32u) && (at = eng_section_at(p, *len, ENG_SEC_DEVICES)))
        for (e = eng_devs_first(p, at, &n), k = 0; k < n; k++) {   /* (the count keeps ENG_DEV_TABLE; the table stays) */
            if (dm[k] == 0xFFu) {
                eng_cut(p, len, e, drw_page_next(p, e) - e);
                p[at]--;
            } else if (drw_page_fix(p, len, e, &e, mm))
                return -1;
        }
    if ((p[7] & ENG_FLAG_LOCKS) && (at = eng_section_at(p, *len, ENG_SEC_LOCKS)))   /* a track or a locked row on one: refused */
        for (n = p[at], e = at + 1u, k = 0; k < n; k++) {
            uint32_t rows = p[e + 1u];
            if (drw_mv(&p[e], mm))
                return -1;
            for (e += 2u, r = 0; r < rows; r++) {
                for (c = 0; c < p[e]; c++)
                    if (drw_mv(&p[e + 1u + 2u * c], mm))
                        return -1;
                e += 1u + 2u * p[e];
            }
            for (t = p[e++], r = 0; r < t; r++)
                e += 2u + 6u * p[e + 1u];
        }
    if ((p[7] & ENG_FLAG_PATTERNS) && (at = eng_section_at(p, *len, ENG_SEC_PATTERNS))) {
        uint32_t np, q, b;
        for (n = p[at + 2u], e = at + 3u, k = 0; k < n; k++) {
            if (drw_mv(&p[e], mm))
                return -1;
            np = p[e + 1u] & ~ENG_PAT_8THS;
            e += (p[e + 1u] & ENG_PAT_8THS) ? 10u : 2u;
            for (q = 0; q < np; q++) {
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
    if ((p[6] & 16u) && (at = eng_section_at(p, *len, ENG_SEC_NOTES)) && drw_list(p, len, at, DRW_L_NOTES, mm))
        return -1;
    if ((p[6] & 8u) && eng_section_at(p, *len, ENG_SEC_NOTES)) {         /* the routes end where the notes would start */
        r = eng_cables_end(p, *len);
        if ((p[6] & 4u))
            r = p[1] >= ENG_WTABS ? eng_wtab_end(p, *len, r) : r + eng_nmod(p);
        if (drw_list(p, len, r, DRW_L_ROUTES, mm))
            return -1;
    }
    for (k = drw_cbn(); k-- > 0u;) {                                      /* the cables (drw_cb) */
        drw_cable_t *q = drw_cab(k);
        if (mm[q->src] == DRW_GONE || mm[q->dst] == DRW_GONE)
            drw_cab_del(k);
        else
            q->src = mm[q->src], q->dst = mm[q->dst];
    }
    for (k = 0; k < eng_ngrp(p); k++) {                                   /* a poly group's note source: 1 + its module */
        uint8_t *s = p + eng_group_at(p, *len, k) + (eng_packed(p) ? 4u : 44u);
        if (*s) {
            (*s)--;
            if (drw_mv(s, mm)) return -1;
            (*s)++;
        }
    }
    for (at = eng_records_at(p, *len), k = 0; k < eng_nmod(p); k++, at += eng_rec_size(p, at))   /* a Drum map's keys source: 2 + its module */
        if ((p[at] & 0x7Fu) == T_DRUMMAP) {
            uint8_t *s = p + at + eng_rec_size(p, at) - DRUMMAP_NDATA;
            if (*s >= 2u) {
                *s -= 2u;
                if (drw_mv(s, mm)) *s = 0u;
                else *s += 2u;
            }
        }
    return 0;
}

/* Shift group numbers and B-set bits with their records: 0 remove, 1 insert a zero, 2 rotate m to n - 1. */
static void drw_shift(uint8_t *p, uint32_t *len, unsigned at, unsigned n, unsigned m, unsigned bits, unsigned add)
{
    unsigned mask = (1u << bits) - 1u;
    unsigned end = n * bits, start = m * bits, carry = 0;
    if (add == 1u && !(end & 7u)) {
        eng_gap(p, len, at + (end >> 3), 1u);
        p[at + (end >> 3)] = 0;
    }
    uint8_t *q = p + at;
    if (add == 2u) carry = (q[start >> 3] >> (start & 7u)) & mask;
    for (unsigned k = start; k < end + (add == 1u ? bits : 0u); k += bits) {
        unsigned i = add == 1u ? k : end - bits - (k - start);
        unsigned shift = i & 7u, old = q[i >> 3];
        q[i >> 3] = (old & ~(mask << shift)) | carry << shift;
        carry = (old >> shift) & mask;
    }
    if (!add && !((end - bits) & 7u)) eng_cut(p, len, at + ((end - bits) >> 3), 1u);
}

/* The empty grouped table is mandatory above 254 modules. Its count bytes
 * move with each record; both sides of the boundary use 16-bit side counts. */
static void drw_resize(uint8_t *p, uint32_t *len, unsigned m, unsigned add, unsigned rend)
{
    unsigned n = eng_nmod(p), next = n + 2u * add - 1u;
    unsigned before = n > ENG_NMOD8_MAX ? (n + 1u) / 2u : 0u;
    unsigned after = next > ENG_NMOD8_MAX ? (next + 1u) / 2u : 0u;
    if (before < after) {
        eng_gap(p, len, rend, after - before);
        memset(p + rend, 0, after - before);
    } else if (before > after) eng_cut(p, len, rend, before - after);
    if (eng_ngrp(p))
        drw_shift(p, len, eng_group_at(p, *len, eng_ngrp(p)), n, m, eng_packed(p) ? 4u : 8u, add);
    if (before || after) {
        p[1] = after ? ENG_NMOD9 : ENG_CABLE16;
        if (after) p[7] |= ENG_FLAG_CABLES3;
        else p[7] &= ~ENG_FLAG_CABLES3;
    }
    p[2] = after ? next - 255u : next;
}
/* the plain record at rec (rlen bytes) as a packed one into out (0: only its size): its size */
static uint32_t drw_pack(uint8_t *out, const uint8_t *rec, uint32_t rlen)
{
    uint32_t np = rec[1] & ENG_REC_COUNT, w = 2u + (np + 3u) / 4u, j, c, k;
    uint8_t b[5];
    if (out)
        memset(out, 0, w), out[0] = rec[0], out[1] = rec[1];
    for (j = 0; j < np; j++) {
        c = eng_val_put(b, rd32(rec + 2u + 4u * j), def_pdef(&DEFS[rec[0] & 0x7Fu], j));
        if (out)
            out[2u + j / 4u] |= (uint8_t)(c << (2u * (j & 3u)));
        for (k = eng_val_bytes(c, b); k; k--)
            if (out)
                out[w + k - 1u] = b[k - 1u];
        w += eng_val_bytes(c, b);
    }
    if (out)
        memcpy(out + w, rec + 2u + 4u * np, rlen - 2u - 4u * np);
    return w + rlen - 2u - 4u * np;
}

/* module m's record leaves the copy, with its membership byte, B entry and disabled-input mask byte (nothing names it:
 * drw_remap took the references) */
static void drw_rec_del(uint8_t *p, uint32_t *len, uint32_t m)
{
    uint32_t n = eng_nmod(p), rec = eng_rec_at(p, *len, m), rsz = eng_rec_size(p, rec), bmask = 0, bent = 0, bsz = 0,
             rend = eng_records_end(p, *len, 0), at = eng_cables_to(p, *len, rend);   /* (the B set's mask, or what follows the cables) */
    if (p[6] & 1u) {
        bmask = at;
        if ((bent = eng_bset_walk(p, *len, at, m)) != 0u) {
            uint32_t np = eng_rec_npar(p, rec);
            bsz = (np + 7u) / 8u + 4u * eng_bits(p + bent, np);
        }
        at = eng_bset_walk(p, *len, at, ENG_MAX_MODULES);
    }
    if ((p[6] & 4u) && p[1] < ENG_WTABS)
        eng_cut(p, len, at + m, 1u);
    if (bent)
        eng_cut(p, len, bent, bsz);
    if (bmask) drw_shift(p, len, bmask, n, m, 1u, 0u);
    eng_cut(p, len, rec, rsz);
    drw_resize(p, len, m, 0u, rend - rsz);
}

/* Where the B values of module m would start, even if it has none. */
static unsigned drw_b_at(const uint8_t *p, unsigned len, unsigned mask, unsigned m)
{
    while (m < eng_nmod(p) && !(p[mask + m / 8u] & (1u << (m & 7u)))) m++;
    return eng_bset_walk(p, len, mask, m);
}

/* Insert record rec and its optional B entry before survivor m. */
static __attribute__((noinline)) int drw_mod_add(uint8_t *p, uint32_t *len, uint32_t cap, unsigned m, const uint8_t *rec, uint32_t rlen, const uint8_t *b, uint32_t blen)
{
    uint32_t n = eng_nmod(p), rend, at, bmask = 0, bend = 0, msk = 0, grow, raw = rlen;
    if (n == ENG_NMOD8_MAX && p[1] < ENG_CABLE16 && eng_raise(p, len, cap, ENG_CABLE16)) return -1;
    if (eng_packed(p))                                          /* (a body's records are plain, drw_parse) */
        rlen = drw_pack(0, rec, raw);
    rend = eng_records_end(p, *len, 0);
    at = eng_cables_to(p, *len, rend);
    if (!at) return -1;
    if (b && !(p[6] & 1u)) {                                    /* (a B side in a patch with none: its empty B set first) */
        if (drw_gap(p, len, cap, at, (n + 7u) / 8u))
            return -1;
        memset(p + at, 0, (n + 7u) / 8u);
        p[6] |= 1u;
        p[7] |= ENG_FLAG_MORPH_MODULES;
    }
    if (p[6] & 1u) bmask = at;
    if ((p[6] & 4u) && p[1] < ENG_WTABS)
        msk = (bmask ? eng_bset_walk(p, *len, bmask, ENG_MAX_MODULES) : at) + m;
    if (b) bend = drw_b_at(p, *len, bmask, m);
    grow = (bmask && !(n & 7u) ? 1u : 0u);
    if (n >= ENG_NMOD8_MAX && !(n & 1u)) grow += n == ENG_NMOD8_MAX ? 128u : 1u;
    if (*len + rlen + (b ? blen : 0u) + grow + (msk ? 1u : 0u) + (eng_ngrp(p) ? 1u : 0u) > cap)
        return -1;
    if (msk) {
        eng_gap(p, len, msk, 1u);
        p[msk] = 0;
    }
    if (b) {
        eng_gap(p, len, bend, blen);
        memcpy(p + bend, b, blen);
    }
    if (bmask) drw_shift(p, len, bmask, n, m, 1u, 1u);
    if (b) p[bmask + m / 8u] |= (uint8_t)(1u << (m & 7u));
    at = m == n ? rend : eng_rec_at(p, *len, m);
    eng_gap(p, len, at, rlen);
    if (eng_packed(p))
        (void)drw_pack(p + at, rec, raw);
    else
        memcpy(p + at, rec, rlen);
    drw_resize(p, len, m, 1u, rend + rlen);
    return 0;
}

/* the body's effect device goes in as device d of the copy (its module indices drw_map's; drw_remap made its room in the
 * device indices); 0 ok, -1 no room */
static int drw_dev_add(uint8_t *p, uint32_t *len, uint32_t cap, uint32_t d, const drw_def_t *f)
{
    uint32_t at, sec, k;
    if (*len + (f->page_end - f->page) + (f->ext_end - f->ext) > cap)
        return -1;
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
    if (drw_extra_fix(p, len, at, &k, drw_map)) return -1;
    p[sec]++;
    sec = eng_section_at(p, *len, ENG_SEC_DEVICES);
    for (at = eng_devs_first(p, sec, &k), k = 0; k < d; k++)
        at = drw_page_next(p, at);
    eng_gap(p, len, at, f->page_end - f->page);
    memcpy(p + at, f->b + f->page, f->page_end - f->page);
    (void)drw_page_fix(p, len, at, &k, drw_map);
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

static int drw_has_end(const drw_jack_t *j, uint32_t ch, uint32_t m, uint32_t q)
{
    uint32_t k;
    for (k = 0; k < j->n[ch]; k++)
        if (j->m[ch][k] == m && j->q[ch][k] == q)
            return 1;
    return 0;
}
static void drw_end_add(drw_jack_t *j, uint32_t ch, uint32_t m, uint32_t q)
{
    if (drw_has_end(j, ch, m, q))
        return;
    if (j->n[ch] >= DRW_ENDS) {
        drw_full = 1;
        return;
    }
    j->m[ch][j->n[ch]] = (uint16_t)m;
    j->q[ch][j->n[ch]++] = (uint8_t)q;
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
/* the same endpoints on both channels, every one a stereo module (one jack carries both) */
static int drw_stereo_jack(const uint8_t *p, uint32_t len, const drw_jack_t *j)
{
    uint32_t k;
    if (!drw_same(j) || !j->n[0])
        return 0;
    for (k = 0; k < j->n[0]; k++)
        if (!drw_stereo(p, len, j->m[0][k]))
            return 0;
    return 1;
}
/* the effect's chain jacks (its definition's endpoints through drw_map) */
static void drw_jacks(const drw_def_t *f, drw_jack_t *in, drw_jack_t *out)
{
    uint32_t k;
    memset(in, 0, sizeof *in);
    memset(out, 0, sizeof *out);
    for (k = 0; k < f->nports; k++) {
        const uint8_t *e = f->ports + 3u * k;
        drw_end_add(e[0] < DRW_OUT_L ? in : out, e[0] & 1u, drw_map[e[1]], e[2]);
    }
}
/* the right input of module m's pair when q is its left one (DEF_RIN), else q */
static uint32_t drw_rin(const uint8_t *p, uint32_t len, uint32_t m, uint32_t q)
{
    int ty = eng_type_at(p, len, m), r = ty >= 0 && ty != T_STUTIL ? DEF_RIN((uint32_t)ty) : -1;
    return r >= 0 && q == 0u ? (uint32_t)r : q;
}
/* fx-drawer.ts applyChain's step: from's jacks into to's, channel by channel. Where one side is a stereo jack and the
 * other is not (mode 1: to, mode 2: from), the other side's endpoint on one channel only takes a side cable (L / R) and
 * one on both a whole one; else L into L, R into R, but not a mono source's R into the right jack of a pair whose left
 * jack it feeds (fx-drawer.ts pairRight), except at the chain's end (drw_to: an effect's one jack, a send form, feeds
 * both). A cable the copy has already is not doubled */
static int drw_step(uint8_t *p, uint32_t *len, uint32_t cap, const drw_jack_t *from, const drw_jack_t *to)
{
    uint32_t ch, i, j, k, n, sb, mode = drw_stereo_jack(p, *len, to) && !drw_same(from) ? 1u
                                       : drw_stereo_jack(p, *len, from) && !drw_same(to) ? 2u : 0u;
    int fs = drw_same(from);
    uint16_t c[4];
    for (ch = 0; ch < 2u; ch++)
        for (i = 0; i < from->n[ch]; i++)
            for (j = 0; j < to->n[ch]; j++) {
                c[0] = from->m[ch][i], c[1] = from->q[ch][i], c[2] = to->m[ch][j], c[3] = to->q[ch][j];
                sb = 0;
                if (mode) {
                    const drw_jack_t *x = mode == 1u ? from : to;
                    const uint16_t *e = mode == 1u ? c : c + 2;
                    if (drw_has_end(x, ch ^ 1u, e[0], e[1])) {
                        if (ch)
                            continue;
                    } else
                        sb = ch + 1u;
                } else if (ch && fs && to != &drw_to && c[3] != 0u && drw_rin(p, *len, c[2], 0u) == c[3] && drw_has_end(to, 0, c[2], 0u))
                    continue;
                for (k = 0, n = drw_cbn(); k < n; k++) {
                    const drw_cable_t *a = drw_cab(k);
                    if (a->src == c[0] && a->out == c[1] && a->dst == c[2] && a->in == c[3]) break;
                }
                if (k == n && drw_cab_add(c, sb, 0, cap - *len))
                    return -1;
            }
    return 0;
}

/* the effect device dev of p and its definition f: drw_map takes the body's members to the patch's (the body's members, in
 * order, are the patch's), drw_mb marks the patch's, drw_ps.ji / .jo its chain jacks. 0; -1 no definition, another shape */
static int drw_own(const uint8_t *p, uint32_t len, uint32_t dev, drw_def_t *f)
{
    uint32_t at, end, n, k;
    if (!(at = drw_extra_at(p, len, dev, &end)) || drw_load((uint32_t)rd32(p + at + 1u), f)
        || (n = drw_ids(p, at, drw_maps.ids)) != f->nm)
        return -1;
    memset(drw_mb, 0, sizeof drw_mb);
    for (k = 0; k < n; k++) {
        drw_map[drw_ma[k]] = drw_maps.ids[k];
        drw_mb[drw_maps.ids[k]] = 1;
    }
    drw_jacks(f, &drw_ps.ji, &drw_ps.jo);
    return 0;
}
static int drw_on(const drw_jack_t *j, uint32_t m, uint32_t q) { return drw_has_end(j, 0, m, q) || drw_has_end(j, 1, m, q); }

/* an effect the rebuild keeps (device dev of the old drawer, drw_mm: DRW_GONE the drawer's modules, 1 the instrument's) leaves
 * the chain as fx-drawer.ts chainCables counts it: the cables into its chain inputs from outside it, and out of its chain
 * outputs to outside the instrument and its drawer (drw_build wires it again). 0; -1 no definition */
static int drw_unplug(const uint8_t *p, uint32_t len, uint32_t dev)
{
    drw_def_t f;
    uint32_t q;
    if (drw_own(p, len, dev, &f))
        return -1;
    for (q = drw_cbn(); q-- > 0u;) {
        const drw_cable_t *c = drw_cab(q);
        if ((!drw_mb[c->src] && drw_on(&drw_ps.ji, c->dst, c->in)) || (!drw_mb[c->dst] && !drw_mm[c->dst] && drw_on(&drw_ps.jo, c->src, c->out)))
            drw_cab_del(q);
    }
    return 0;
}

/* the chain's ends off the old drawer (devices d0 .. d0 + cnt - 1, its modules drw_mm's DRW_GONE): the cables into its first
 * effect's chain inputs and out of its last one's chain outputs (their definitions name the jacks), into drw_from, drw_to.
 * 0 ok, -1 no ends */
static __attribute__((noinline)) int drw_ends(const uint8_t *p, uint32_t len, uint32_t d0, uint32_t cnt)
{
    drw_def_t f;
    drw_jack_t *ji = &drw_ps.ji, *jo = &drw_ps.jo, t;
    uint32_t k, q, r, side, ch, edge;
    const drw_cable_t *c;
    memset(&drw_from, 0, sizeof drw_from);
    memset(&drw_to, 0, sizeof drw_to);
#ifdef MT_CONTROLS
    /* An empty instrument drawer has no first/last definition. The dry
     * assembly's direct Output cables are its taps. Leave other tracks alone. */
    if (!cnt) {
        for (q = drw_cbn(); q-- > 0u;) {
            c = drw_cab(q);
            if (drw_mm[c->src] != 1u || eng_type_at(p, len, c->dst) != T_OUTPUT) continue;
            if (c->in > OUTPUT_I_R || (c->flags & ~3u)) return -1;
            drw_end_add(&drw_from, c->in, c->src, c->out);
            drw_end_add(&drw_to, c->in, c->dst, c->in);
            drw_cab_del(q);
        }
    }
#endif
    for (edge = 0; cnt && edge < 2u; edge++) {                 /* (0: the first effect's inputs, 1: the last's outputs) */
        const drw_jack_t *j = edge ? jo : ji;
        int st, split;
        if (drw_own(p, len, d0 + (edge ? cnt - 1u : 0u), &f))
            return -1;
        st = drw_stereo_jack(p, len, j);
        split = !drw_same(j);                                   /* (L and R apart: an endpoint on both, a jack's `also`, names
                                                                 * no channel; the ones on one do) */
        for (q = 0; q < drw_cbn(); q++) {
            c = drw_cab(q);
            unsigned mine = edge ? c->src : c->dst, other = edge ? c->dst : c->src;
            unsigned port = edge ? c->out : c->in;
            if (drw_mm[other] == DRW_GONE || (split && drw_has_end(j, 0, mine, port) && drw_has_end(j, 1, mine, port)))
                continue;                                       /* (inside the drawer, or a shared endpoint) */
            side = c->flags & 3u;
            for (ch = 0; ch < 2u; ch++)
                if (drw_has_end(j, ch, mine, port) && (!st || !side || side == ch + 1u))
                    drw_end_add(edge ? &drw_to : &drw_from, ch, other, edge ? c->in : c->out);
        }
    }
    t = drw_to;                                                 /* (one end into both jacks of a pair, a send drawer's
                                                                 * one-jack return: the left one on L only, the right on R
                                                                 * only, as fx-drawer.ts endsOf reads them) */
    memset(&drw_to, 0, sizeof drw_to);
    for (ch = 0; ch < 2u; ch++)
        for (k = 0; k < t.n[ch]; k++) {
            r = drw_rin(p, len, t.m[ch][k], 0u);
            if (!r || t.q[ch][k] != (ch ? 0u : r) || !drw_has_end(&t, ch, t.m[ch][k], ch ? r : 0u))
                drw_end_add(&drw_to, ch, t.m[ch][k], t.q[ch][k]);
        }
    if (!drw_from.n[0] || !drw_to.n[0])
        return -1;
    if (!drw_from.n[1])                                          /* (the source copied to an R that had none) */
        drw_from.n[1] = drw_from.n[0], memcpy(drw_from.m[1], drw_from.m[0], sizeof drw_from.m[0]), memcpy(drw_from.q[1], drw_from.q[0], DRW_ENDS);
    if (!drw_to.n[1])                                            /* (the jack-pair rule left R free: its right jack) */
        for (k = 0; k < drw_to.n[0]; k++)
            drw_end_add(&drw_to, 1, drw_to.m[0][k], drw_rin(p, len, drw_to.m[0][k], drw_to.q[0][k]));
    return 0;
}

/* ---- the rebuild */

/* Internal processors that can leave the byte-addressed control bank. */
static int drw_movable(unsigned type)
{
    switch (type) {
    case T_FILTER: case T_LADDER: case T_SHAPE: case T_CRUSH: case T_EQ:
    case T_MIXER: case T_XFADE: case T_SELECT: case T_SCALE: case T_MATH:
    case T_RANGE: case T_RATIO: case T_PAN: case T_VCA: case T_CONST:
    case T_ADSR: case T_ENV: case T_ENV8: case T_RATEENV: case T_COMP:
    case T_LFO: case T_QUANT: case T_GLIDE: case T_LOGIC: case T_LPG:
    case T_PULSE: case T_SH: case T_CLKDIV: case T_VOWEL: case T_COMB:
        return 1;
    default: return 0;
    }
}

/* the kept effect the drawer's devices d .. d + r hold last (r: the kept effects before it in the old order that are not
 * placed yet) to device d, its rack entry from place e + r to e: its pages, extras and rack entries turned to the front of
 * theirs */
static void drw_place(uint8_t *p, uint32_t len, uint32_t d, uint32_t e, uint32_t r)
{
    uint32_t a, m, end, k, x = 0;
    a = drw_page_at(p, len, d, &end);
    m = drw_page_at(p, len, d + r, &end);
    drw_rot(p, a, m, end);
    a = drw_extra_at(p, len, d, &end);
    m = drw_extra_at(p, len, d + r, &end);
    drw_rot(p, a, m, end);
    for (k = 0, a = eng_section_at(p, len, ENG_SEC_FX) + 1u; k < e + r; k++, a += 2u + p[a + 1u])
        if (k == e)
            x = a;
    drw_rot(p, x, a, a + 2u + p[a + 1u]);
}

/* Assign in record order, not the card's member order. */
static int drw_new(unsigned structure, drw_def_t *f, unsigned *base)
{
    if (drw_load(structure, f)) return -1;
    for (unsigned m = 0; m < f->b[2]; m++)
        if (!drw_map[m]) drw_map[m] = (*base)++;
    return 0;
}

/* the running patch src (slen bytes) with instrument device `own`'s drawer holding the n effects of structures st[], in
 * that order, into p (cap; *len). Each of them keeps the drawer's first effect of its structure not kept yet (D-1236): its
 * modules keep their settings and references, its device and rack entry move to its place,
 * only its chain cables go; the drawer's other effects go; the rest come from their definitions, their modules in
 * chain order before any wide tail (bit k of *fresh: effect k came so). DRW_OK; DRW_MISSING: no definition
 * of st[*miss]; DRW_ROOM: past the patch's room or the binary's limits; DRW_SHAPE: a patch this does not take apart (the
 * file's header); DRW_SIDES: the first effect would take a stereo instrument's two sides on one jack that is no stereo
 * one (a send form, D-1523), after which no rebuild could tell them apart again (fx-drawer.ts applyChain keeps it so) */
static int drw_build(const uint8_t *src, uint32_t slen, uint8_t *p, uint32_t *len, uint32_t cap, uint32_t own,
                     const uint32_t *st, uint32_t n, uint32_t *miss, uint32_t *fresh)
{
    drw_def_t f;
    drw_jack_t *ji = &drw_ps.ji, *jo = &drw_ps.jo, *prev = &drw_ps.prev;
    uint32_t at, e, k, i, nd, r, first, cnt, d0 = 0, need = ENG_SIDES, runs = 0, nmod, ndev, end;
    unsigned added = 0, base, insert, low;
    drw_claim();
    if (n > ENG_FX_EFFECTS || slen > cap || slen < 8u || src[1] < 66u || src[1] > ENG_PATCH_VERSION || eng_nmod(src) > ENG_MAX_MODULES
        || !(src[7] & (ENG_FLAG_FX_BUS >> 8)))
        return DRW_SHAPE;
    for (k = 0; k < n; k++) {
        if (drw_load(st[k], &f)) {
            *miss = k;
            return DRW_MISSING;
        }
        drw_sizes[k] = f.nm;
        if (f.b[1] > need)
            need = f.b[1];
    }
    memcpy(p, src, slen);
    *len = slen;
    if ((p[1] < need && eng_raise(p, len, cap, need)) || drw_cab_take(p, len, cap))
        return DRW_ROOM;
    at = eng_section_at(p, *len, ENG_SEC_FX);                   /* the drawer: its effects' devices, d0 on */
    for (k = 0, e = at + 1u; k < p[at]; k++)
        e += 2u + p[e + 1u];
    for (nd = p[e++], r = 0; r < nd && p[e + 3u * r] != own; r++)
        ;
    if (r == nd) return DRW_SHAPE;
    cnt = p[e + 3u * r + 2u];
#ifdef MT_CONTROLS
    if (!cnt) d0 = own + 1u;
#else
    if (!cnt) return DRW_SHAPE;
#endif
    first = p[e + 3u * r + 1u];
    for (k = 0, e = at + 1u; k < first + cnt; k++, e += 2u + p[e + 1u])
        if (k == first)
            d0 = p[e];
        else if (k > first && p[e] != d0 + k - first)
            return DRW_SHAPE;
    nmod = eng_nmod(p);
    ndev = p[eng_section_at(p, *len, ENG_SEC_DEVICES)] & ~ENG_DEV_TABLE & 0xFFu;
    if (ndev > DRW_DEVS || ndev - cnt + n > DRW_DEVS || d0 + cnt > ndev)
        return DRW_ROOM;
    memset(drw_mm, 0, sizeof drw_mm);                           /* the maps: 1 the instrument's modules, DRW_GONE the drawer's */
    if (!(at = drw_extra_at(p, *len, own, &end)))
        return DRW_SHAPE;
    for (e = drw_ids(p, at, drw_maps.ids), i = 0; i < e; i++)
        drw_mm[drw_maps.ids[i]] = 1u;
    for (k = 0; k < cnt; k++) {
        if (!(at = drw_extra_at(p, *len, d0 + k, &end)))
            return DRW_SHAPE;
        for (e = drw_ids(p, at, drw_maps.ids), i = 0; i < e; i++)
            drw_mm[drw_maps.ids[i]] = DRW_GONE;
    }
    for (k = 0; k < DRW_DEVS; k++)
        drw_dm[k] = (uint8_t)(k < d0 || k >= ndev ? k : k < d0 + cnt ? 0xFFu : k - cnt + n);
    for (*fresh = 0, k = 0; k < n; k++) {                       /* (a kept one's device: its place in the chain) */
        for (i = 0; i < cnt && (drw_dm[d0 + i] != 0xFFu || (uint32_t)rd32(p + drw_extra_at(p, *len, d0 + i, &end) + 1u) != st[k]); i++)
            ;
        if (i < cnt)
            drw_dm[d0 + i] = (uint8_t)(d0 + k);
        else {
            *fresh |= 1u << k;
            added += drw_sizes[k];
        }
    }
    drw_full = 0;
    if (drw_ends(p, *len, d0, cnt) || drw_full)
        return DRW_SHAPE;
    for (k = 0; k < cnt; k++)                                   /* (the kept ones off the chain, then their modules stay) */
        if (drw_dm[d0 + k] != 0xFFu && drw_unplug(p, *len, d0 + k))
            return DRW_SHAPE;
    for (k = 0; k < cnt; k++)
        if (drw_dm[d0 + k] != 0xFFu)
            for (e = drw_ids(p, drw_extra_at(p, *len, d0 + k, &end), drw_maps.ids), i = 0; i < e; i++)
                drw_mm[drw_maps.ids[i]] = 0;
    for (k = 0, i = 0; k < nmod; k++)
        if (drw_mm[k] != DRW_GONE) drw_mm[k] = i++;
    if (added > ENG_NMOD8_MAX || i + added > ENG_MAX_MODULES) return DRW_ROOM;
    low = i > ENG_NMOD8_MAX ? ENG_NMOD8_MAX : i;
    insert = low;
    if (added && i + added > ENG_NMOD8_MAX) {
        /* Mark every byte reference with the ordinary walk and identity maps.
         * Only unreferenced processors can vacate slots for new effects. */
        if (!eng_packed(p)) return DRW_ROOM;
        memset(drw_mb, 0, sizeof drw_mb);
        for (k = 0; k < ENG_MAX_MODULES; k++) drw_map[k] = k;
        for (k = 0; k < DRW_DEVS; k++) drw_maps.identity[k] = k;
        if (drw_remap(p, len, drw_map, drw_maps.identity)) return DRW_SHAPE;
        for (k = nmod; k-- && insert + added > ENG_NMOD8_MAX;)
            if (drw_mm[k] < low && !drw_mb[k] && drw_movable(eng_type_at(p, *len, k))) {
                drw_mb[k] = 2;
                insert--;
            }
        if (insert + added > ENG_NMOD8_MAX) return DRW_ROOM;
        unsigned hi = ENG_NMOD8_MAX, lo = 0;
        for (k = 0; k < nmod; k++)
            if (drw_mm[k] != DRW_GONE)
                drw_mm[k] = drw_mm[k] >= low || drw_mb[k] == 2 ? hi++ : lo++;
    } else insert = i;
    if (drw_remap(p, len, drw_mm, drw_dm) || drw_full)
        return DRW_SHAPE;
    for (k = nmod; k-- > 0u;)
        if (drw_mm[k] == DRW_GONE)
            drw_rec_del(p, len, k);
    /* The survivors are already dense. Stamp their former positions
     * before inserting the new effects, which get their own fresh seeds. */
    at = eng_records_at(p, *len);
    for (k = 0; k < nmod; k++) {
        if (drw_mm[k] == DRW_GONE) continue;
        if (drw_mm[k] != k && eng_seeded(p[at] & 127u)) {
            if ((p[1] < ENG_CABLE16 && eng_raise(p, len, cap - drw_nx, ENG_CABLE16))
                || eng_keep_identity(p, len, cap - drw_nx, at, k, 255u)) return DRW_ROOM;
        }
        at += eng_rec_size(p, at);
    }
    /* Stable partition of the low bank. Move records, group numbers, B
     * masks and their values together, before changing the module count. */
    if (insert < low) {
        unsigned j = eng_nmod(p), to = low;
        for (k = nmod; k-- && to > insert;) {
            if (drw_mm[k] == DRW_GONE) continue;
            if (--j >= low || drw_mm[k] < ENG_NMOD8_MAX) continue;
            if (j + 1u < to) {
                unsigned a = eng_rec_at(p, *len, j), rend = eng_records_end(p, *len, 0);
                if (p[6] & 1u) {
                    unsigned mask = eng_cables_to(p, *len, rend);
                    if (p[mask + j / 8u] & (1u << (j & 7u)))
                        drw_rot(p, drw_b_at(p, *len, mask, j), drw_b_at(p, *len, mask, j + 1u), drw_b_at(p, *len, mask, to));
                    drw_shift(p, len, mask, to, j, 1u, 2u);
                }
                drw_rot(p, a, a + eng_rec_size(p, a), to == eng_nmod(p) ? rend : eng_rec_at(p, *len, to));
                if (eng_ngrp(p)) drw_shift(p, len, eng_group_at(p, *len, eng_ngrp(p)), to, j, 4u, 2u);
            }
            to--;
        }
    }
    for (k = 0; k < 2u * DRW_ENDS; k++) {                       /* (the ends are outside the drawer: they stay) */
        drw_from.m[k / DRW_ENDS][k % DRW_ENDS] = drw_mm[drw_from.m[k / DRW_ENDS][k % DRW_ENDS]];
        drw_to.m[k / DRW_ENDS][k % DRW_ENDS] = drw_mm[drw_to.m[k / DRW_ENDS][k % DRW_ENDS]];
    }
    /* Complete all insertions before walking sections whose member indices
     * already refer to the new tail. Definitions share one read buffer. */
    base = insert;
    for (k = 0; k < n; k++) {
        unsigned bm, rec;
        if (!(*fresh >> k & 1u)) continue;
        if (drw_new(st[k], &f, &base)) return DRW_MISSING;
        for (bm = 0, rec = eng_records_at(f.b, f.blen); bm < f.b[2]; rec += eng_rec_size(f.b, rec), bm++) {
            uint32_t bo = 0, bl = 0, np = eng_rec_npar(f.b, rec);
            if (drw_map[bm] == DRW_GONE)
                continue;
            if ((f.b[6] & 1u) && (bo = eng_bset_walk(f.b, f.blen, eng_cables_to(f.b, f.blen, eng_records_end(f.b, f.blen, 0)), bm)))
                bl = (np + 7u) / 8u + 4u * eng_bits(f.b + bo, np);
            if (drw_mod_add(p, len, cap - drw_nx, drw_map[bm], f.b + rec, eng_rec_size(f.b, rec), bo ? f.b + bo : 0, bl))
                return DRW_ROOM;
            if ((f.b[rec] & 0x7Fu) == T_DRUMMAP) {                 /* (a keys source names the body's modules) */
                uint32_t ra = eng_rec_at(p, *len, drw_map[bm]);
                uint8_t *ks = p + ra + eng_rec_size(p, ra) - DRUMMAP_NDATA;
                *ks = *ks >= 2u && drw_map[*ks - 2u] != DRW_GONE ? (uint8_t)(drw_map[*ks - 2u] + 2u) : (*ks >= 2u ? 0u : *ks);
            }
        }
    }
    at = eng_section_at(p, *len, ENG_SEC_FX);                    /* (the other effects' targets count against the runs) */
    if (!at) return DRW_SHAPE;
    for (k = 0, e = at + 1u; k < p[at]; k++) {
        runs += p[e + 1u];
        e += 2u + p[e + 1u];
    }
    base = insert;
    *prev = drw_from;
    for (k = 0; k < n; k++) {                                    /* the effects in chain order */
        if (!(*fresh >> k & 1u)) {                               /* (a kept one to place k, its jacks off its definition) */
            for (i = 0, e = 0; drw_dm[d0 + i] != d0 + k; i++)
                e += drw_dm[d0 + i] != 0xFFu && drw_dm[d0 + i] > d0 + k;
            if (e)
                drw_place(p, *len, d0 + k, first + k, e);
            if (drw_own(p, *len, d0 + k, &f))
                return DRW_SHAPE;
            goto chain;
        }
        if (drw_new(st[k], &f, &base)) return DRW_MISSING;
        for (i = 0; i < drw_ncab(f.b); i++) {                    /* the cables between its modules */
            uint16_t c[4];
            uint32_t s;
            drw_cable(f.b, f.blen, i, c);
            if (c[0] >= f.b[2] || c[2] >= f.b[2]) return DRW_SHAPE;
            if (drw_map[c[0]] == DRW_GONE || drw_map[c[2]] == DRW_GONE)
                continue;
            c[0] = drw_map[c[0]];
            c[2] = drw_map[c[2]];
            s = drw_side_of(f.b, f.blen, i);
            if (drw_cab_add(c, s ? f.b[s] : 0u, s ? f.b + s + 1u : 0, cap - *len))
                return DRW_ROOM;
        }
        if (drw_dev_add(p, len, cap - drw_nx, d0 + k, &f) || drw_rack_add(p, len, cap - drw_nx, r, first + k, d0 + k, &f, &runs))
            return DRW_ROOM;
        drw_jacks(&f, ji, jo);
    chain:
        if (drw_full) return DRW_SHAPE;
        if (!k && !drw_same(prev) && drw_same(ji) && !drw_stereo_jack(p, *len, ji))
            return DRW_SIDES;
        if (drw_step(p, len, cap, prev, ji))
            return DRW_ROOM;
        *prev = *jo;
    }
    return drw_step(p, len, cap, prev, &drw_to) || drw_cab_put(p, len, cap) ? DRW_ROOM : DRW_OK;
}

/* ---- loading a drawer preset (pages_ui.c dp_load) */

/* the room the editor's budget keeps in patch p (len bytes) for preset names (patchbin.ts presetNames, D-284): what
 * DEV_TEXT_MAX leaves of the name of each device that can be an engine, a card (a device with a structure) outside every
 * FX drawer. The FM-1 cannot tell an engine from another card, so it keeps the room for each (#1735, D-1807) */
static uint32_t drw_reserve(const uint8_t *p, uint32_t len)
{
    uint32_t at = eng_section_at(p, len, ENG_SEC_FX), k, e, fx = 0, r = 0, end;
    for (k = 0, e = at + 1u; k < p[at]; k++, e += 2u + p[e + 1u])
        fx |= 1u << (p[e] & 31u);                       /* (drw_build took at most DRW_DEVS devices) */
    for (k = 0; (e = drw_extra_at(p, len, k, &end)) != 0; k++)
        if (!(fx >> k & 1u) && (p[e + 1u] | p[e + 2u] | p[e + 3u] | p[e + 4u]))
            r += DEV_TEXT_MAX - p[e + 5u];
    return r;
}

static char drw_name[PS_NAME + 1u] UI_POOL;         /* a rebuild waiting for its switch: its device's preset name, key */
static uint32_t drw_dev UI_POOL, drw_key UI_POOL;   /* (drw_dev: the device + 1, 0 none) */

/* the preset (values pr_at, n; its drawer st, ns effects) where the drawer cannot be rebuilt (fw-contract.md (b)): the
 * instrument's rows, then the effects the drawer holds that match the preset's in order (each one's rows and on/off), up
 * to the first whose rows the FM-1 cannot count (no definition and not in the drawer). Not inlined: its dp_at_t and
 * definition off drw_preset's frame, which drw_build and the factory decoder (factory.c fc_mc) run under (#1814, D-373) */
static __attribute__((noinline)) void drw_partial(uint32_t d, const uint32_t *st, uint32_t ns, int n)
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

/* the preset's SETTINGS section (D-1237; w, nw words) into the rebuilt patch s: each effect the rebuild added (bit k of
 * fresh: the preset's effect k) takes its block, member by member, every parameter it holds (one its definition sets when
 * the patch loads too: the patch is not loaded yet; a module of more parameters than its block holds, a later firmware's,
 * keeps the rest as its definition has them) and its bypass. A block of another member count is left out; a kept effect
 * keeps its own (drw_build) */
static void drw_settings(dp_at_t *s, const int32_t *w, uint32_t nw, uint32_t fresh)
{
    uint32_t first, cnt, k, at = 0, h, j, i, n, mod, np, par, dev;
    if (!ds_drawer(s, ds_bin(s), &first, &cnt))
        return;
    for (k = 0; k < cnt && at < nw; k++) {
        h = (uint32_t)w[at++];
        j = at;
        at += h & 0xFFFFu;
        if (at > nw)
            return;
        dev = ds_fx_device(s, first + k);
        if (!(fresh >> k & 1u) || (pb_member(s, dev, 0, &n), n != h >> 16))
            continue;
        for (i = 0; i < n && j < at; i++, j += 1u + np) {
            mod = pb_member(s, dev, i, &n);
            np = (uint32_t)w[j] & 0xFFFFu;
            if (j + 1u + np > at)
                break;
            for (par = 0; par < np && par < DEFS[s->type[mod]].npar; par++)
                pb_put(s, mod, par, w[j + 1u + par]);
            pb_bypass(s, mod, (int)((uint32_t)w[j] >> 16 & 1u));
        }
    }
}

/* drw_preset's rebuilt drawer (buf: len of cap bytes; fresh: the effects drw_build added) takes the preset's SETTINGS (sw
 * words at pr_vals' end) and its n values, and becomes the running patch, named nm under key: 0; -1 the row walker does
 * not take it (the caller loads the preset as the drawer lets it). Not inlined: its dp_at_t off drw_preset's frame, which
 * drw_build and the factory decoder (factory.c fc_mc) run under (#1814, D-373) */
static __attribute__((noinline)) int drw_take(uint32_t d, const char *nm, int n, uint8_t *buf, uint32_t len, uint32_t cap,
                                              uint32_t sw, uint32_t fresh, uint32_t key)
{
    dp_at_t s;
    uint32_t k;
    if (dp_pb_open(&s, buf, &len, cap, pg_dev[d].bin, pg_dev[d].structure) || !(k = (uint32_t)ds_check(&s, n)))
        return -1;
    n = (int)k;                                         /* (ds_check's count: a 1.33 record's with its dc rows) */
    drw_settings(&s, pr_vals + PS_MAXV - sw, sw, fresh);
    (void)dp_rows(&s, n, 1);
    pb_name(&s, nm);
    for (k = 0; k < PS_NAME && nm[k]; k++)
        drw_name[k] = nm[k];
    drw_name[k] = 0;
    drw_dev = d + 1u;
    drw_key = key;
    dp_name_set(d, nm);                                 /* (named now: the next PRESET turn steps on from it) */
    pg_pstructure[d] = key;
    drw_switch(len);
    return 0;
}

/* list entry k of device d is a v2 drawer preset (dp_entry read it: values pr_at, n; its DRAWER section) whose drawer is
 * not the device's: the drawer is rebuilt in drw_buf's buffer (the effects that stay keep theirs, D-1236), the effects it
 * adds take the preset's SETTINGS (drw_settings), the preset's values go into it (the row walker, as the palette's next
 * sound takes them), and drw_switch makes it the running patch on the bar with the palette's fades (Q1b; drw_take). A
 * drawer that cannot be rebuilt: drw_partial, the bar says why. 0; -1 a malformed section */
static __attribute__((noinline)) int drw_preset(uint32_t d, const char *nm, int n)   /* (not inlined: off dp_load's frame, #1745) */
{
    uint32_t *st = drw_st;                              /* (sl_buf's: the DRAWER section out of ps_vbuf before the build) */
    const int32_t *sec;
    const uint8_t *src;
    uint32_t w, k, ns, cap = 0, len = 0, miss = 0, slen, key = pr_key, older, sw = 0, fresh = 0;
    uint8_t *buf;
    int rc;
    char m[32];
    if (!(sec = ps_section(PS_SEC_DRAWER, &w)) || !w || (ns = (uint32_t)sec[0]) + 1u != w || ns > ENG_FX_EFFECTS)
        return -1;
    for (k = 0; k < ns; k++)
        st[k] = (uint32_t)sec[1u + k];
    older = dp_dc_swap(st, ns, DO_DC_WAS, DO_DC_NOW);   /* (a 1.33 Drive / Overdrive rebuilt as today's, D-1684) */
    if ((sec = ps_section(PS_SEC_SETTINGS, &sw)) == 0 || (uint32_t)n + sw > PS_MAXV   /* (at pr_vals' end: the record's
                                                     * words fit past its values even with a row a translation inserts
                                                     * per effect, and the build takes ps_vbuf; a 1.33 record's dc
                                                     * rows too, or it loads without them) */
        || (older && (uint32_t)n + sw + ns + 11u > PS_MAXV))
        sw = 0;
    for (k = 0; k < sw; k++)
        pr_vals[PS_MAXV - sw + k] = sec[k];
    src = pages_src(&slen);
    buf = src ? drw_buf(&cap) : 0;
    rc = buf ? drw_build(src, slen, buf, &len, cap, pg_dev[d].bin, st, ns, &miss, &fresh) : DRW_SHAPE;
    if (rc == DRW_OK && len + drw_reserve(buf, len) > cap)   /* (the instrument's new name always fits: the copy holds
                                                     * its old one, D-284) */
        rc = DRW_ROOM;
    if (rc == DRW_OK && !drw_take(d, nm, n, buf, len, cap, sw, fresh, key))
        return 0;
    if (older)
        (void)dp_dc_swap(st, ns, DO_DC_NOW, DO_DC_WAS);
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
        put0(m, MSG_DRAWER_KEPT);
    ui_msg(m, 2000);
    dp_kept = 1;                                        /* (the bar says why: dev_preset_step leaves it) */
    return 0;
}

/* the rebuilt patch is the running one now (the includer's switch loaded it): its device's preset name and key, the editor
 * told (EFFECTS DRAWER_NOW: it rebuilds its copy from the same preset) */
static void drw_commit(void)
{
    uint32_t d = drw_dev - 1u;                          /* (none: UINT32_MAX) */
    drw_dev = 0;
    pg_built_at = 0xFFFFFFFFu;                          /* (the pages read again, the focus kept) */
    pages_ensure();
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    line_notice(d == UINT32_MAX && drw_key ? (int)drw_key - 1 : eng_delay_trimmed());
#endif
    if (d >= pg_ndev)
        return;
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
    if (!drw_key) {
        uint32_t first, cnt;
        if (dp_drawer(d, &first, &cnt) && cnt) pages_focus(pages_dev_of(eng_fx_device(first)), 0);
        return;
    }
#endif
    dp_name_set(d, drw_name);
    pg_pstructure[d] = drw_key;
    m1_drawer_now(pg_dev[d].bin, drw_key, drw_name);
}

/* a live preset's DRAWER section names this structure (the store keeps its definition: drw_fx_gc) */
static int drw_fx_used(uint32_t structure)
{
    uint8_t slots[PS_SLOTS];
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
 * others go. After every preset delete and at boot, with the pattern store's pl_gc (a cut replacement's twin keeps its id:
 * the store's scan settles it). The built-ins are never in the store */
static void drw_fx_gc(void)
{
    pt_hdr_t h;
    uint32_t k = 0, structure;
    while (!pt_fx_at(k, &structure, &h))
        if (drw_fx_used(structure))
            k++;
        else if (pt_fx_del(structure))
            return;
}
