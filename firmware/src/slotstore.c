/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The bank: the patch slots and one record of panel settings (id SL_SETTINGS, 64), log-structured over 66 flash sectors
 * of 4 KiB: 0x97000 and 0x98000 (the old patch store) and 0xA0000 .. 0xDFFFF, all in Felucca's data region, which the
 * update loader never erases. Each sector has a 48-byte header (magic, id, sequence number, length, CRC-16, name) and
 * data from offset 256. A patch over SL_HALF takes two sectors anywhere in the bank. Its continuation is written first;
 * both headers carry the whole length and CRC and the same checked pair of addresses. Only the first can commit.
 * Writing a record (#74) takes free sectors, erases each and programs its data then its header (magic last), checks the
 * whole record, then erases the old one: a cut at any point leaves the old record or the new one (both valid: the
 * higher sequence number wins at the next scan, the other is erased).
 * The pattern store (patstore.c, #901, #1202) takes the bank's last sectors, and the bank keeps its first ones: in the
 * layout of 1.26 (SL_L48) 48 slots in sectors 0..49 and the store in the last 13 (53..65, 0xD3000 .. 0xDFFFF), sectors
 * 50..52 (0xD0000 .. 0xD2FFF) the screen font's (#602, #1203: neither the bank's nor the store's; the claim moves the
 * bank's records out of them, and only then does INFO say 48 slots); in the
 * layout of 1.16 .. 1.25 (SL_L60) 60 slots in sectors 0..61 and the store in the last 4 (62..65, 0xDC000 .. 0xDFFFF). At
 * boot pt_claim takes the 48-slot layout when the bank uses 48 slots or fewer, else the 60-slot one when it uses 60
 * or fewer: the patches of the ids at and above the layout's slots move into the first empty slots below, and the
 * records in the store's sectors move into the bank's. A write keeps room for settings and a spare. Replacing a
 * two-sector patch with another needs two free sectors before the write. The scan still reads all 66 (records an older
 * firmware wrote there move at the next claim). A bank using more than 60 slots keeps the 64 slots and 66 sectors (65 used
 * at most), and the store stays off until slots are freed. The ids stay 0..63 (M1_SLOTS) for the records of before.
 * A slot can hold one piece of a stored sample instead of a patch (D-1601): the same header with the magic "M1SM",
 * under the slot's id. smp_mask says which; bank_mask stays the patches only. A patch write over a piece is refused
 * (D-1606), and the claim moves a piece as a piece. samplestore.c reads and writes the pieces.
 * Needs st_read / st_erase / st_prog (storage_hw.c), m1_crc16 (proto.c), and patstore.c after it. */
#define SL_NSEC 66u
typedef struct { uint8_t slots, nsec, pt_nsec; } sl_layout_t;   /* the slots, the bank's sectors (from 0), the store's
                                                                  * sectors (the last of the 66) */
static const sl_layout_t SL_L48 = { 48u, 50u, 13u };            /* 1.26 (#1202): about 49 KB of patterns */
static const sl_layout_t SL_L60 = { 60u, 62u, 4u };             /* 1.16 .. 1.25 (#901): 16 KB of patterns */
#define SL_MAGIC 0x3253314Du            /* "M1S2" */
#define SL_MAGIC_SMP 0x4D53314Du        /* "M1SM": one piece of a stored sample (D-1601), ids below M1_SLOTS only */
#define SL_PAYLOAD 256u
#define SL_HEAD 0x4857314Du             /* "M1WH": a two-sector patch */
#define SL_TAIL 0x5457314Du             /* "M1WT": never a record on its own */
#define SL_HALF 3840u
_Static_assert(SL_PAYLOAD + SL_HALF == 4096u && M1_PATCH_MAX == 2u * SL_HALF, "patch sector size");
#define SL_SETTINGS 64u                 /* the record id of the panel settings (main.c); never the slot count */
#define SL_NONE 0xFFu

typedef struct {
    uint32_t magic, id, seq, len, crc;
    char name[M1_NAME];
    uint32_t rsv[2];
} sl_hdr_t;
_Static_assert(sizeof(sl_hdr_t) == 48u, "slot header");

static uint8_t sl_buf[M1_PATCH_MAX] ENG_POOL __attribute__((aligned(4)));   /* (word aligned: pages_ui.c dp_body) */
static uint8_t sl_sec[SL_SETTINGS + 1];          /* the sector of each record, SL_NONE: none */
static uint8_t sl_live[SL_NSEC];                 /* 0 free, 1 single or continuation, otherwise continuation index + 2 */
static uint32_t sl_seq;                          /* the next sequence number */
static uint32_t sl_next;                         /* where the search for a free sector starts (spreads the wear) */
static uint64_t bank_mask;                       /* bit n: slot n holds a patch */
static uint64_t smp_mask;                        /* bit n: slot n holds a piece of a stored sample (samplestore.c) */
/* These are logical types, never flash magics. 1.47/1.49 keep ordinary M1S2 and M1WH/M1WT records
 * occupied and copy their payloads on relocation. INS1 and MTP1 cannot pass the engine's 0xA1 patch check.
 * Old firmware can still deliberately overwrite or erase such a slot (including factory reset). */
#if defined(M1_INSTRUMENT_STORE_TEST) && !defined(HOST_INSTRUMENT_RAM)
#error "Test instrument records require the isolated host flash"
#endif
#if defined(M1_INSTRUMENTS) || defined(M1_INSTRUMENT_STORE_TEST)
#define SL_INSTRUMENTS 1
static uint64_t project_mask;
#define SL_INS 0x31534E49u                      /* INS1 */
#define SL_PROJECT 0x3150544Du                  /* MTP1 */
static int sl_project(uint32_t magic) { return magic == SL_PROJECT; }
static int mt_project_uses(const uint8_t *data, unsigned len, unsigned identity);
static uint64_t instrument_mask;
static int sl_instrument(uint32_t magic) { return magic == SL_INS; }
static int instrument_check(const sl_hdr_t *h, int index);
#else
#define instrument_mask ((uint64_t)0)
#define project_mask ((uint64_t)0)
#define sl_instrument(magic) 0
#define sl_project(magic) 0
#endif
static uint64_t sl_used(void) { return bank_mask | smp_mask | instrument_mask; }
static uint32_t bank_slots;                      /* the slots there are: 48 (60 in the layout of 1.25) when the pattern
                                                  * store is on, else 64 (proto.c defines it, 64 until pt_claim, ahead of its
                                                  * slot checks) */
static uint32_t sl_nbank = SL_NSEC;              /* the sectors a write may take: the bank's (pt_claim) */
static uint8_t pt_on;                            /* patstore.c's: the pattern store is claimed (pt_claim) */
static uint32_t pt_nsec;                         /* patstore.c's: its sectors, the last pt_nsec of the 66 (pt_claim) */
static int pt_sec_ok(uint32_t sec);              /* patstore.c: store sector sec has a valid header */
static int pt_format(uint32_t sec);              /* patstore.c: erase and format store sector sec */

static uint32_t sl_nalloc(void) { return sl_nbank; }
/* the layout l from now on (its slots, the sectors a write may take, the store's sectors; the store stays off until the
 * claim sets pt_on), 0 the 64 slots without a store */
static void sl_layout(const sl_layout_t *l)
{
    bank_slots = l ? l->slots : M1_SLOTS;
    sl_nbank = l ? l->nsec : SL_NSEC;
    pt_nsec = l ? l->pt_nsec : 0u;
}

static uint32_t sl_sector_addr(uint32_t i) { return i < 2u ? 0x97000u + i * 0x1000u : 0xA0000u + (i - 2u) * 0x1000u; }

/* the screen font's sectors (#602, #1203) in the 48-slot layout: between the bank's and the store's, neither's */
#define SL_FONT_LO 0xD0000u
#define SL_FONT_N 3u
_Static_assert(SL_FONT_LO == 0xA0000u + (50u - 2u) * 0x1000u && 50u + SL_FONT_N + 13u == SL_NSEC, "the font area: sectors 50..52");
/* the font may live in its sectors: the claim of the 48-slot layout got through (the store on), and no bank record is
 * left there. 0 in the 60- and 64-slot layouts, whose bank may write there */
static int sl_font_room(void)
{
    uint32_t s;
    if (!pt_on || bank_slots != SL_L48.slots)
        return 0;
    for (s = SL_L48.nsec; s < SL_L48.nsec + SL_FONT_N; s++)
        if (sl_live[s])
            return 0;
    return 1;
}

static uint32_t sl_tail(uint32_t s) { return sl_live[s] > 1u ? sl_live[s] - 2u : SL_NONE; }

#if FM1_LAYOUT
#include "mt_palette.h"
#endif
static void sl_mark(uint32_t s, const sl_hdr_t *h)
{
#if FM1_LAYOUT
    /* Both scan and write have just verified this record into sl_buf. */
    if (h->id < M1_SLOTS && h->magic != SL_MAGIC_SMP && !sl_instrument(h->magic) && !sl_project(h->magic))
        mt_index_slot(h->id, sl_buf, h->len);
#endif
#ifdef SL_INSTRUMENTS
    if (h->id < M1_SLOTS) {
        uint64_t bit = (uint64_t)1 << h->id;
        project_mask = sl_project(h->magic) ? project_mask | bit : project_mask & ~bit;
    }
    if (sl_instrument(h->magic)) {
        (void)instrument_check(h, 1);
        instrument_mask |= (uint64_t)1 << h->id;
    } else if (h->id < M1_SLOTS)
        instrument_mask &= ~((uint64_t)1 << h->id);
#endif
    sl_live[s] = 1;
    if (h->len > SL_HALF) {
        uint32_t t = h->rsv[0] & 255u;
        sl_live[t] = 1;
        sl_live[s] = (uint8_t)(t + 2u);
    }
}

/* Erase the commit first. Follow only the verified in-memory map; an orphan is free even if its erase failed. */
static int sl_retire(uint32_t s)
{
    uint32_t t = sl_tail(s);
    int rc = st_erase(sl_sector_addr(s));
    if (rc)
        return rc;
    sl_live[s] = 0;
    if (t != SL_NONE) {
        sl_live[t] = 0;
        (void)st_erase(sl_sector_addr(t));
    }
    return 0;
}

static uint32_t sl_meta_crc(const sl_hdr_t *h)
{
    return m1_crc16((const uint8_t *)h + 4u, sizeof *h - 8u);
}

/* the header of sector i as a record of this store, with check != 0 also its data's CRC (the data go to sl_buf); 0 = a
 * valid record */
static int sl_check(uint32_t i, sl_hdr_t *h, int check)
{
    uint32_t a = sl_sector_addr(i), first;
    if (st_read(a, h, sizeof *h) || !h->len)
        return -1;
    first = h->len;
    if (h->magic == SL_HEAD) {
        sl_hdr_t other;
        uint32_t t = h->rsv[0] & 255u;
        if (h->id >= M1_SLOTS || first <= SL_HALF || first > M1_PATCH_MAX || t >= SL_NSEC || t == i ||
            h->rsv[0] >> 8 != i || h->rsv[1] != sl_meta_crc(h) ||
            st_read(sl_sector_addr(t), &other, sizeof other) || other.magic != SL_TAIL ||
            memcmp((uint8_t *)&other + 4u, (const uint8_t *)h + 4u, sizeof other - 4u))
            return -1;
        if (check && st_read(sl_sector_addr(t) + SL_PAYLOAD, sl_buf + SL_HALF, first - SL_HALF))
            return -1;
        first = SL_HALF;
    } else if (first > SL_HALF || (h->magic == SL_MAGIC_SMP ? h->id >= M1_SLOTS :
                                  h->magic != SL_MAGIC || h->id > SL_SETTINGS)) {
        return -1;
    }
#if FELUCCA_DEVICE_IDENTITY
    if (h->id == SL_SETTINGS && !di_record_valid((const uint8_t *)h->name)) return -1;
#endif
    if (check && (st_read(a + SL_PAYLOAD, sl_buf, first) || m1_crc16(sl_buf, h->len) != h->crc))
        return -1;
#ifdef SL_INSTRUMENTS
    /* Header-only callers must see the same type without disturbing sl_buf. A legacy claim rewrites the
     * reserved words of a single as zeros, so only the CRC-covered payload identifies the type. */
    if (h->id < M1_SLOTS && h->magic != SL_MAGIC_SMP && first >= 4) {
        uint32_t type;
        if (check)
            memcpy(&type, sl_buf, sizeof type);
        else if (st_read(a + SL_PAYLOAD, &type, sizeof type))
            return -1;
        if (sl_instrument(type) || sl_project(type)) {
            if (h->magic == SL_MAGIC && (h->rsv[0] || h->rsv[1]) && (h->rsv[0] != i || h->rsv[1] != sl_meta_crc(h)))
                return -1;
            h->magic = type;
        }
    }
#endif
    return 0;
}

/* find the records: the newest valid one of each id; older copies (a write cut after its commit) are erased */
static void sl_scan(void)
{
    sl_hdr_t h, o;
    uint32_t i;
    bank_mask = smp_mask = 0;
#ifdef SL_INSTRUMENTS
    instrument_mask = project_mask = 0;
#endif
    sl_seq = 1;
    memset(sl_live, 0, sizeof sl_live);                  /* a continuation may come before or after its head */
    for (i = 0; i <= SL_SETTINGS; i++)
        sl_sec[i] = SL_NONE;
    for (i = 0; i < SL_NSEC; i++) {
        fm1_wdt_feed();
        if (sl_check(i, &h, 1))
            continue;
#ifdef SL_INSTRUMENTS
        /* Validate before choosing the newest record. New writes go through
         * the same parsers before sl_store. A panel redraw needs only the
         * indexed header, not the graph validator on its nested stack. */
        if ((sl_instrument(h.magic) && instrument_check(&h, 0)) ||
            (sl_project(h.magic) && mt_project_uses(sl_buf, h.len, 0)))
            continue;
#endif
        if (h.seq >= sl_seq)
            sl_seq = h.seq == ~0u ? ~0u : h.seq + 1u;
        if (sl_sec[h.id] != SL_NONE) {
            uint32_t j = sl_sec[h.id];
            (void)sl_check(j, &o, 0);
            if (o.seq >= h.seq) {
                (void)st_erase(sl_sector_addr(i));
                continue;
            }
            (void)sl_retire(j);
        }
        sl_sec[h.id] = (uint8_t)i;
        sl_mark(i, &h);
    }
    for (i = 0; i < M1_SLOTS; i++)                         /* the masks from the records that won */
        if (sl_sec[i] != SL_NONE && !sl_check(sl_sec[i], &h, 0)) {
            if (h.magic == SL_MAGIC_SMP)
                smp_mask |= (uint64_t)1 << i;
            else if (!sl_instrument(h.magic))
                bank_mask |= (uint64_t)1 << i;
        }
}

/* the header of slot (or the settings record) if it is valid; with check != 0 also its data's CRC (data in sl_buf) */
static int sl_head(uint32_t id, sl_hdr_t *h, int check)
{
    if (id > SL_SETTINGS || sl_sec[id] == SL_NONE)
        return -1;
    return sl_check(sl_sec[id], h, check) || h->id != id ? -1 : 0;
}

/* a record into dst (name: M1_NAME + 1 bytes, may be 0); 0 = ok */
static int sl_read(uint32_t id, uint8_t *dst, uint32_t *len, char *name)
{
    sl_hdr_t h;
    uint32_t i;
    if (sl_head(id, &h, 1) || sl_instrument(h.magic) || sl_project(h.magic))
        return -1;
    for (i = 0; i < h.len; i++)
        dst[i] = sl_buf[i];
    *len = h.len;
    if (name) {
        for (i = 0; i < M1_NAME; i++)
            name[i] = h.name[i];
        name[M1_NAME] = 0;
    }
    return 0;
}

/* the settings record's extension (main.c settings_ext, #1107): its own bytes at this offset of the data, past the
 * record's 16, in the same sector. sl_write_ext programs them with the data, before the header (the commit), so they
 * stand or fall with the record. A firmware before it reads only the record's len bytes and writes no extension: its
 * own settings record has none (the erased flash reads 0xFF) */
#define SL_EXT_AT 3776u
#define SL_EXT_MAX 64u
/* Before a patch or sample write: enough free sectors to commit, and after retiring the old copy still one spare
 * and room for settings (even if not written yet). No flash or scratch-buffer access. */
static int sl_space(uint32_t id, uint32_t len)
{
    uint32_t i, free = 0, width = 1u + (len > SL_HALF), old;
    if (id >= bank_slots || !len || len > M1_PATCH_MAX || sl_seq == ~0u)
        return 0;
    old = sl_sec[id] == SL_NONE ? 0u : 1u + (sl_tail(sl_sec[id]) != SL_NONE);
    for (i = 0; i < sl_nalloc(); i++)
        free += !sl_live[i];
    return free >= width && free + old >= width + 1u + (sl_sec[SL_SETTINGS] == SL_NONE);
}

static int sl_room(uint32_t id, uint32_t len)
{
    return sl_space(id, len) && !((smp_mask | instrument_mask) >> id & 1u);
}

/* The fields first, magic last: a cut in the fields leaves no magic, not a record with half a name. */
static int sl_program(uint32_t s, const sl_hdr_t *h, const uint8_t *p, uint32_t len, const uint8_t *ext, uint32_t extn)
{
    uint32_t a = sl_sector_addr(s);
    int rc = st_erase(a);
    if (!rc)
        rc = st_prog(a + SL_PAYLOAD, p, len);
    if (!rc && extn)
        rc = st_prog(a + SL_PAYLOAD + SL_EXT_AT, ext, extn);
    if (!rc)
        rc = st_prog(a + 4u, (const uint8_t *)h + 4u, sizeof *h - 4u);
    return rc ? rc : st_prog(a, (const uint8_t *)h, 4u);
}

/* sl_put checks the budget for writes; the claim counts its moves (sl_count) before moving anything. */
static int sl_store(uint32_t id, uint32_t magic, const char *name, const uint8_t *p, uint32_t len,
                    const uint8_t *ext, uint32_t extn, int renumber)
{
    sl_hdr_t h, c;
    uint32_t i, s = SL_NONE, t = SL_NONE, old, n = sl_nalloc();
    int rc;
    if (sl_seq == ~0u)
        return -1;
    for (i = 0; i < n; i++) {
        uint32_t k = (sl_next + i) % n;
        if (sl_live[k])
            continue;
        if (id == SL_SETTINGS && k >= SL_L48.nsec) {     /* prefer below 50: 1.26 .. 1.38 move settings without the extension */
            if (s == SL_NONE)
                s = k;
            continue;
        }
        if (len > SL_HALF && s != SL_NONE) {
            t = k;
            break;
        }
        s = k;
        if (len <= SL_HALF)
            break;
    }
    if (s == SL_NONE)
        return -1;
    if (len > SL_HALF && t == SL_NONE) {
        /* At the smaller layout's limit, a high id may already have both halves inside it. Borrow the next sector
         * of the old bank for this copy only. The claim moves the pair back inside once the old id is erased. */
        if (!renumber || n >= SL_NSEC || sl_live[n])
            return -1;
        t = n;
    }
    sl_next = ((t == SL_NONE ? s : t) + 1u) % n;
    h.magic = magic;
#ifdef SL_INSTRUMENTS
    if (sl_instrument(magic) || sl_project(magic))
        h.magic = SL_MAGIC;
#endif
    h.id = id;
    h.seq = sl_seq++;
    h.len = len;
    h.crc = m1_crc16(p, len);
    for (i = 0; i < M1_NAME; i++)
        h.name[i] = name ? name[i] : 0;
    h.rsv[0] = h.rsv[1] = 0;
#if FELUCCA_DEVICE_IDENTITY
    if (id == SL_SETTINGS) di_pack((uint8_t *)h.name);
#endif
    if (t != SL_NONE) {
        h.magic = SL_TAIL;
        h.rsv[0] = s << 8 | t;
        h.rsv[1] = sl_meta_crc(&h);
        if (sl_program(t, &h, p + SL_HALF, len - SL_HALF, 0, 0))
            return -1;
        h.magic = SL_HEAD;
        len = SL_HALF;
#ifdef SL_INSTRUMENTS
    } else if (magic == SL_INS || magic == SL_PROJECT) {
        h.rsv[0] = s;
        h.rsv[1] = sl_meta_crc(&h);
#endif
    }
    rc = sl_program(s, &h, p, len, ext, extn);
    if (!rc && (sl_check(s, &c, 1) || c.seq != h.seq))
        rc = -1;
    if (rc)
        return rc;                               /* the old record (if any) is untouched */
#ifdef DEVICE_IDENTITY_COMMIT
    if (id == SL_SETTINGS) DEVICE_IDENTITY_COMMIT();
#endif
    old = sl_sec[id];
    sl_sec[id] = (uint8_t)s;
    sl_mark(s, &c);
    if (old != SL_NONE)
        (void)sl_retire(old);
    if (id < M1_SLOTS && !sl_instrument(magic)) {
        if (magic == SL_MAGIC_SMP) {
            smp_mask |= (uint64_t)1 << id;
            bank_mask &= ~((uint64_t)1 << id);
        } else {
            bank_mask |= (uint64_t)1 << id;
            smp_mask &= ~((uint64_t)1 << id);
        }
    }
    return 0;
}

static int sl_put(uint32_t id, uint32_t magic, const char *name, const uint8_t *p, uint32_t len, const uint8_t *ext,
                  uint32_t extn)
{
    if (id == SL_SETTINGS) {
        if (magic != SL_MAGIC || !len || len > SL_HALF || extn > SL_EXT_MAX || (extn && len > SL_EXT_AT))
            return -1;
    } else if (extn || (magic == SL_MAGIC_SMP ? len > SL_HALF || !sl_space(id, len) || (instrument_mask >> id & 1u) :
                        magic != SL_MAGIC || !sl_room(id, len))) {
        return -1;
    }
#ifdef SL_INSTRUMENTS
    /* Reserved payloads must go through their validating writers, never a generic patch upload. */
    if (id != SL_SETTINGS && magic == SL_MAGIC && len >= 4 && (!memcmp(p, "INS1", 4) || !memcmp(p, "MTP1", 4)))
        return -1;
#endif
    return sl_store(id, magic, name, p, len, ext, extn, 0);
}

/* a patch (or the settings record) into id; refused over a sample piece (D-1606: delete the sample first) */
static int sl_write_ext(uint32_t id, const char *name, const uint8_t *p, uint32_t len, const uint8_t *ext, uint32_t extn)
{
    return sl_put(id, SL_MAGIC, name, p, len, ext, extn);
}

static int sl_write(uint32_t id, const char *name, const uint8_t *p, uint32_t len)
{
    return sl_write_ext(id, name, p, len, 0, 0u);
}

/* n bytes of record id's extension (sl_write_ext) into out, as the flash holds them (0xFF where none was written); 0 = ok */
static int sl_ext(uint32_t id, uint8_t *out, uint32_t n)
{
    sl_hdr_t h;
    if (n > SL_EXT_MAX || sl_head(id, &h, 0))
        return -1;
    return st_read(sl_sector_addr(sl_sec[id]) + SL_PAYLOAD + SL_EXT_AT, out, n) ? -1 : 0;
}

static int sl_remove(uint32_t id)
{
    int rc = 0;
    if (id > SL_SETTINGS)
        return -1;
    if (sl_sec[id] != SL_NONE) {
        rc = sl_retire(sl_sec[id]);
        if (!rc)
            sl_sec[id] = SL_NONE;
    }
    if (!rc && id < M1_SLOTS) {
        bank_mask &= ~((uint64_t)1 << id);
        smp_mask &= ~((uint64_t)1 << id);
#ifdef SL_INSTRUMENTS
        instrument_mask &= ~((uint64_t)1 << id);
        project_mask &= ~((uint64_t)1 << id);
#endif
    }
    return rc;
}

static int sl_erase(uint32_t id)
{
    if (id < M1_SLOTS && ((instrument_mask | project_mask) >> id & 1u))
        return -1;
    return sl_remove(id);
}

/* the bank's sectors erased (FACTORY RESET): about three seconds. The bank is empty then, so the pattern store takes the
 * sectors of the 48-slot layout (main.c's pt_clear_all formats them next); while the store was off or smaller they held
 * bank records and are erased here too */
static void sl_clear_all(void)
{
    uint32_t i, n = sl_nalloc();
    for (i = 0; i < n; i++) {
        fm1_wdt_feed();
        (void)st_erase(sl_sector_addr(i));
        sl_live[i] = 0;
    }
    for (i = 0; i <= SL_SETTINGS; i++)
        sl_sec[i] = SL_NONE;
    bank_mask = smp_mask = 0;                    /* (FACTORY RESET erases the stored samples too: D-1606) */
#ifdef SL_INSTRUMENTS
    instrument_mask = project_mask = 0;
#endif
    sl_layout(&SL_L48);
    pt_on = 1;
}

/* Commit `from` as `to`, then erase the old one. A sample piece stays a piece. Settings take their extension along
 * (#1765), read past the record as the flash holds it (0xFF unwritten, which programs nothing). */
_Static_assert(SL_EXT_AT + SL_EXT_MAX <= SL_HALF, "the extension fits in the settings sector");
static int sl_move(uint32_t from, uint32_t to)
{
    sl_hdr_t h;
    uint32_t extn = from == SL_SETTINGS ? SL_EXT_MAX : 0u;
    if (sl_head(from, &h, 1) || (extn && sl_ext(from, sl_buf + SL_EXT_AT, extn)))
        return -1;
    if (sl_store(to, h.magic, h.name, sl_buf, h.len, sl_buf + SL_EXT_AT, extn, from != to))
        return -1;
    return from == to ? 0 : sl_remove(from);
}

/* The slot below `below` that holds the same record as h (a cut moved it but left the old id), else the first empty
 * one; `below` none. At boot before pt_scan, m1_up and sl_buf are free to compare both records, including their tails. */
static uint32_t sl_twin(const sl_hdr_t *h, uint32_t below)
{
    sl_hdr_t o;
    uint32_t s;
    for (s = 0; s < below; s++)
        if (!sl_head(s, &o, 0) && o.len == h->len && o.crc == h->crc && o.magic == h->magic &&
            !memcmp(o.name, h->name, M1_NAME) && !sl_head(s, &o, 1)) {
            memcpy(m1_up, sl_buf, h->len);
            if (!sl_head(h->id, &o, 1) && !memcmp(m1_up, sl_buf, h->len))
                return s;
        }
    for (s = 0; s < below && (sl_used() >> s & 1u); s++)
        ;
    return s;
}

/* the slots the bank's patches and sample pieces take, with layout l's slots (one at or above them with a twin below
 * counts once) */
static uint32_t sl_count(uint32_t slots)
{
    sl_hdr_t h;
    uint64_t used = sl_used();
    uint32_t id, s, n = 0;
    for (id = 0; id < M1_SLOTS; id++)
        if ((used >> id & 1u) && (id < slots || sl_head(id, &h, 0) || (s = sl_twin(&h, slots)) == slots
                                  || !(used >> s & 1u)))
            n += 1u + (sl_tail(sl_sec[id]) != SL_NONE);
    return n;
}

/* boot, after sl_scan and before the factory patches are placed (main.c): the layout the bank's patches fit, 48 slots or
 * else 60 (the header comment). The patches of the ids at and above its slots move into the first empty slots below (a
 * twin there: a cut after the copy; only the old id is erased), the records in the sectors past the bank's move into
 * the bank's, and each store sector that holds no bank record and no valid store header is formatted (a store of 1.25
 * keeps its 4 sectors and their records: they are the last 4 of the larger store). Every step is an sl_write and an
 * erase, so a cut leaves what this finishes at the next boot. More than 60 slots used: nothing moves, the store stays off
 * (bank_slots 64) */
static void pt_claim(void)
{
    const sl_layout_t *l = sl_count(SL_L48.slots) <= SL_L48.slots ? &SL_L48 : sl_count(SL_L60.slots) <= SL_L60.slots ? &SL_L60 : 0;
    sl_hdr_t h;
    uint32_t id, s;
    pt_on = 0;
    sl_layout(l);                                        /* (from here sl_write takes the bank's sectors only) */
    if (!l)
        return;
    for (id = l->slots; id < M1_SLOTS; id++) {
        if (sl_head(id, &h, 0))
            continue;
        s = sl_twin(&h, l->slots);
        if (s == l->slots || ((sl_used() >> s & 1u) ? sl_remove(id) : sl_move(id, s)))
            goto off;
    }
    for (id = 0; id <= SL_SETTINGS; id++) {
        s = sl_sec[id];
        if (s != SL_NONE && (s >= l->nsec || (sl_tail(s) != SL_NONE && sl_tail(s) >= l->nsec)) && sl_move(id, id))
            goto off;
    }
    for (s = SL_NSEC - l->pt_nsec; s < SL_NSEC; s++)
        if (!sl_live[s] && !pt_sec_ok(s - (SL_NSEC - l->pt_nsec)) && pt_format(s - (SL_NSEC - l->pt_nsec)))
            goto off;
    pt_on = 1;
    return;
off:
    sl_layout(0);
}
