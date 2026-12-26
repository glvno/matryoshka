/* SPDX-License-Identifier: GPL-3.0-only */
/* #1765 (D-188): the FM-1's settings across firmware versions. This firmware's store (slotstore.c, patstore.c's claim)
 * and settings extension (settings_ext.h) run on a flash image against a model of every older release's settings
 * reader and writer, read off each release tag's firmware/src (main.c settings_pack / settings_unpack, settings_ext.h,
 * device_identity.h, slotstore.c sl_check / sl_put / sl_move / pt_claim):
 *
 *   - every release keeps one settings record, id 64 ("M1S2", 64 = M1_SLOTS before 1.16), its 16 bytes (12 before 1.7,
 *     read by every release from 12 up) at offset 256 of a 4 KiB sector of the bank, the newest sequence number winning;
 *   - from 1.13 the header's 20-byte name holds the device name and USB RETURN (D-932), checked by its CRC, all zero
 *     before (still valid);
 *   - from 1.22 the settings extension at offset 256 + 3776: version 1, its length, the bytes, a CRC-16; each later
 *     release appends (OLDER[].ext), and every reader takes the bytes it knows;
 *   - the bank's sectors a release writes in: all 66 before 1.16, the first 62 in 1.16 .. 1.25, the first 50 from 1.26;
 *     from 1.16 the boot's claim rewrites a record past them into the bank, the settings record without its extension.
 *
 * The ruling (michael glaviano, 2026-12-07 decision form): an upgrade carries every setting the old release had; a
 * downgrade keeps whatever the older release understands, and that release's later changes win; each firmware reads the
 * newest record it understands, so nothing reverts silently. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define FELUCCA_DEVICE_IDENTITY 1
#define M1_NAME 20u
#define M1_SLOTS 64u
static uint32_t bank_slots = M1_SLOTS;  /* (proto.c's) */
#define M1_PATCH_MAX 7680u
static uint8_t m1_up[M1_PATCH_MAX];
#define ENG_POOL
#include "../src/device_identity.h"
static uint8_t flash[0x100000];
static int st_read(uint32_t a, void *p, uint32_t n) { assert(a + n <= sizeof flash); memcpy(p, flash + a, n); return 0; }
static int st_erase(uint32_t a) { memset(flash + a, 255, 4096); return 0; }
static int st_prog(uint32_t a, const uint8_t *p, uint32_t n) { for (uint32_t i = 0; i < n; i++) flash[a + i] &= p[i]; return 0; }
static uint16_t m1_crc16(const uint8_t *p, uint32_t n) { return (uint16_t)crc16_from(0xFFFFu, p, n); }
static void fm1_wdt_feed(void) {}
#include "../src/slotstore.c"
#include "../src/patstore.c"
/* the master EQ's bytes as master_eq.h packs them (meq_pack, meq_unpack, meq_defaults) */
#define MEQ_BYTES 4u
static uint8_t meq[4] = {0, 0, 0, 20};
static void meq_pack(uint8_t *d) { memcpy(d, meq, 4); }
static void meq_unpack(const uint8_t *d) { memcpy(meq, d, 4); }
static void meq_defaults(void) { static const uint8_t flat[4] = {0, 0, 0, 20}; memcpy(meq, flat, 4); }
#include "../src/pad_map.h"
static struct { uint8_t clock_delay, mpe, vel_level, quantize, limiter, bluetooth, row_quiet, ch, tun_key, tun_out, ask_off; } cfg;   /* (ui.c's) */
static uint8_t link_on, link_peer[4], link_sync;   /* (ui.c's) */
enum { LSYNC_OFF, LSYNC_LEAD, LSYNC_FOLLOW, LSYNC_LEAD_TOGETHER };   /* (ui.c's) */
#define LINK_PEER_ON 1u                                       /* (ui.c's) */
#define LINK_PEER_RANDOM 2u
enum { MPE_OFF, MPE_AUTO, MPE_ON };                           /* (ui.c's) */
#define CIN_DELAY_MAX 200u
#define VEL_LEVEL_STEP 5u
#include "tuning_stubs.h"
#include "../src/settings_ext.h"

/* an older release's settings: the record's length, the extension bytes it writes and reads (0: none), whether the
 * header holds the device name, the bank's sectors it writes in (its claim moves a record past them, from 1.16), and
 * the bits of FM-1 LINK's byte it knows (0: all it has; 1.41 and 1.42 know bits 0..2, not SYNC and GROUP, #1836) */
typedef struct { const char *rel; uint32_t len, ext, ident, nsec, claim, lbits; } older_t;
#define X(k) (MEQ_BYTES + PAD_BYTES + (k))
static const older_t OLDER[] = {
    {"1.0.0 .. 1.6.0", 12u, 0u, 0, SL_NSEC, 0},
    {"1.7.0 .. 1.12.0", 16u, 0u, 0, SL_NSEC, 0},
    {"1.13.0 .. 1.15.0", 16u, 0u, 1, SL_NSEC, 0},
    {"1.16.0 .. 1.21.0", 16u, 0u, 1, 62u, 1},
    {"1.22.0, 1.23.0", 16u, MEQ_BYTES, 1, 62u, 1},
    {"1.24.0, 1.24.1", 16u, X(0), 1, 62u, 1},
    {"1.25.0", 16u, X(1), 1, 62u, 1},
    {"1.26.0 .. 1.30.1", 16u, X(1), 1, 50u, 1},
    {"1.31.0, 1.32.0", 16u, X(3), 1, 50u, 1},
    {"1.33.0 .. 1.36.2", 16u, X(4), 1, 50u, 1},
    {"1.36.3 .. 1.37.1", 16u, X(5), 1, 50u, 1},
    {"1.38.0", 16u, X(6), 1, 50u, 1},
    {"1.39.0, 1.39.1", 16u, X(7), 1, 50u, 1},
    {"1.40.0", 16u, X(7) + TUN_BYTES, 1, 50u, 1},
    {"1.41.0 .. 1.42.0", 16u, X(7) + TUN_BYTES + LINK_BYTES, 1, 50u, 1, 7u},
    {"1.43.0 .. 1.44.0", 16u, X(7) + TUN_BYTES + LINK_BYTES, 1, 50u, 1, 0},
};
#define N_OLDER (sizeof OLDER / sizeof OLDER[0])
_Static_assert(SET_EXT_N == X(7) + TUN_BYTES + LINK_BYTES + 1u, "this firmware appends the flags byte (ASK TO SAVE, D-908) to 1.44's extension");
_Static_assert(SET_EXT_LEN == SL_EXT_MAX, "the flags byte takes the last of the 64 bytes every release reads");
#define FLAGS_RAW (FLAGS_AT - 2u)        /* (the flags byte among the extension's bytes past its head) */
#define LINK_RAW (LINK_AT - 2u)          /* (FM-1 LINK's byte among the extension's bytes past its head) */
/* the extension's bytes as release o has them: FM-1 LINK's byte without the bits it does not know (its load ignores
 * them, its pack writes them 0) */
static void as_older(const older_t *o, const uint8_t *raw, uint8_t *out)
{
    memcpy(out, raw, SET_EXT_N);
    if (o->lbits)
        out[LINK_RAW] &= (uint8_t)o->lbits;
}

/* ---- settings values: the extension's bytes past its two-byte head (SET_EXT_N), and the record's bytes */
static uint8_t DEF[SET_EXT_N];           /* as made */
static void values(int v)                /* v 0: as made; 1..3: every setting off its default, each set its own */
{
    static const uint8_t EQ[4][4] = {{0, 0, 0, 20}, {2, 0xFC, 6, 10}, {0xF8, 8, 0xFE, 30}, {4, 4, 4, 5}};
    memcpy(meq, EQ[v], 4);
    pad_defaults();
    if (v) {
        pad_on = 0;
        for (uint32_t r = 0; r < PAD_ROWS; r++) pad_set(r, 30u * (uint32_t)v + r);
    }
    cfg.clock_delay = v ? (uint8_t)(50u * (uint32_t)v + 20u) : 0u;
    cfg.mpe = v == 0 ? MPE_AUTO : v == 2 ? MPE_OFF : MPE_ON;
    cfg.vel_level = v ? (uint8_t)(25u * (uint32_t)v + 10u) : 0u;
    cfg.quantize = v ? (uint8_t)(v == 1 ? 2u : 1u) : 0u;
    cfg.limiter = v == 0 ? 2u : v == 1 ? 3u : v == 2 ? 0u : 4u;
    cfg.bluetooth = v != 0;
    cfg.row_quiet = v != 0;
    cfg.tun_key = v ? TUN_MTS : 0u;      /* (#1795: a received tuning, its table's every packed byte off 0) */
    cfg.tun_out = v != 0;
    for (uint32_t k = 0; k < 12u; k++) eng_tun[k] = (int16_t)(v ? 4 * (0x111 * v + (int)k) : 0);
    link_on = v != 0;
    cfg.ask_off = v != 0;                /* (D-908: ASK TO SAVE OFF) */
    link_sync = (uint8_t)((uint32_t)v << 2);   /* (#1836: GROUP B .. D, SYNC OFF: FM-1 LINK stays ON beside it) */
    for (uint32_t i = 0; i < 4u; i++)                         /* (every byte off as made: a remembered FM-1, random or not) */
        link_peer[i] = v ? (uint8_t)(i ? 40u * (uint32_t)v + i : v == 2 ? LINK_PEER_ON : LINK_PEER_ON | LINK_PEER_RANDOM) : 0u;
}
static void raw_now(uint8_t *raw)        /* this firmware's settings as the extension's bytes */
{
    uint8_t ext[SET_EXT_LEN];
    settings_ext_pack(ext);
    memcpy(raw, ext + 2, SET_EXT_N);
}
static void base_of(int v, uint8_t *b)   /* a settings record's 16 bytes, version 1 */
{
    for (uint32_t i = 0; i < 16u; i++) b[i] = (uint8_t)(i ? 16u * (uint32_t)v + i : 1u);
}

/* ---- the flash as every release reads it */
static uint32_t seq_next(void)           /* the sequence number the next write takes (every release: the highest + 1) */
{
    uint32_t s = 1;
    for (uint32_t i = 0; i < SL_NSEC; i++) {
        sl_hdr_t h;
        st_read(sl_sector_addr(i), &h, sizeof h);
        if ((h.magic == SL_MAGIC || h.magic == SL_MAGIC_SMP) && h.seq >= s) s = h.seq + 1u;
    }
    return s;
}
/* sector i holds a settings record release o reads (its sl_check: magic, id, length, CRC, the name from 1.13) */
static int old_valid(const older_t *o, uint32_t i, sl_hdr_t *h)
{
    uint8_t d[16];
    st_read(sl_sector_addr(i), h, sizeof *h);
    if (h->magic != SL_MAGIC || h->id != SL_SETTINGS || h->len < 12u || h->len > 16u) return 0;
    st_read(sl_sector_addr(i) + SL_PAYLOAD, d, h->len);
    return m1_crc16(d, h->len) == h->crc && (!o->ident || di_record_valid((const uint8_t *)h->name));
}
static int old_find(const older_t *o)    /* the sector of the newest settings record release o reads, -1 none */
{
    int best = -1;
    uint32_t seq = 0;
    for (uint32_t i = 0; i < SL_NSEC; i++) {
        sl_hdr_t h;
        if (old_valid(o, i, &h) && (best < 0 || h.seq > seq)) best = (int)i, seq = h.seq;
    }
    return best;
}
static uint32_t settings_records(void)   /* the valid settings records in the flash (any release's reading) */
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < SL_NSEC; i++) {
        sl_hdr_t h;
        n += old_valid(&OLDER[0], i, &h);
    }
    return n;
}
/* a settings record into sector i as release o writes it: the payload, its extension (the first o->ext bytes of raw, its
 * own length and CRC), the header with the name (from 1.13) and the next sequence number; then its old one erased */
static void old_put(const older_t *o, uint32_t i, const uint8_t *base, const uint8_t *raw, const char *name, uint8_t level)
{
    uint32_t a = sl_sector_addr(i);
    int was = old_find(o);
    sl_hdr_t h;
    memset(&h, 0, sizeof h);
    h.magic = SL_MAGIC; h.id = SL_SETTINGS; h.seq = seq_next(); h.len = o->len; h.crc = m1_crc16(base, o->len);
    if (o->ident) {
        memset(di_name, 0, sizeof di_name);
        strcpy(di_name, name); di_level = level;
        di_pack((uint8_t *)h.name);
    }
    st_erase(a);
    st_prog(a + SL_PAYLOAD, base, o->len);
    if (o->ext) {
        uint8_t ext[SL_EXT_MAX];
        uint32_t crc;
        uint8_t own[SET_EXT_N];
        as_older(o, raw, own);
        ext[0] = SET_EXT_VERSION; ext[1] = (uint8_t)o->ext;
        memcpy(ext + 2, own, o->ext);
        crc = m1_crc16(ext, 2u + o->ext);
        ext[2u + o->ext] = (uint8_t)crc; ext[3u + o->ext] = (uint8_t)(crc >> 8);
        st_prog(a + SL_PAYLOAD + SL_EXT_AT, ext, o->ext + 4u);
    }
    st_prog(a, (const uint8_t *)&h, sizeof h);
    if (was >= 0 && (uint32_t)was != i) st_erase(sl_sector_addr((uint32_t)was));
}
static uint32_t old_free(const older_t *o, uint32_t from)   /* a sector release o may write, free, from `from` round */
{
    for (uint32_t k = 0; k < o->nsec; k++) {
        uint32_t i = (from + k) % o->nsec;
        sl_hdr_t h;
        st_read(sl_sector_addr(i), &h, sizeof h);
        if (h.magic != SL_MAGIC && h.magic != SL_MAGIC_SMP) return i;
    }
    assert(0);
    return 0;
}
/* release o's boot: its claim (from 1.16) moves a settings record past its sectors into the first free one, its 16 bytes
 * and name, no extension (sl_move: sl_read, then sl_write) */
static void old_boot(const older_t *o)
{
    int s = old_find(o);
    if (o->claim && s >= 0 && (uint32_t)s >= o->nsec) {
        uint8_t base[16];
        sl_hdr_t h;
        older_t bare = *o;
        st_read(sl_sector_addr((uint32_t)s), &h, sizeof h);
        st_read(sl_sector_addr((uint32_t)s) + SL_PAYLOAD, base, h.len);
        (void)di_unpack((const uint8_t *)h.name);
        bare.ext = 0;
        old_put(&bare, old_free(o, 0), base, 0, di_name, di_level);
    }
}
/* what release o reads: the record's bytes (true when found), the name, and the extension's bytes it knows (the rest as
 * made, as that release has them) */
static int old_read(const older_t *o, uint8_t *base, uint8_t *raw, char *name, uint8_t *level)
{
    int s = old_find(o);
    sl_hdr_t h;
    uint8_t d[SL_EXT_MAX];
    uint32_t n;
    memcpy(raw, DEF, SET_EXT_N);
    name[0] = 0; *level = 50;
    if (s < 0) return 0;
    st_read(sl_sector_addr((uint32_t)s), &h, sizeof h);
    st_read(sl_sector_addr((uint32_t)s) + SL_PAYLOAD, base, h.len);
    if (o->ident && di_unpack((const uint8_t *)h.name)) strcpy(name, di_name), *level = di_level;
    st_read(sl_sector_addr((uint32_t)s) + SL_PAYLOAD + SL_EXT_AT, d, SL_EXT_MAX);
    if (o->ext && d[0] == SET_EXT_VERSION && d[1] >= MEQ_BYTES && (n = 2u + d[1]) + 2u <= SL_EXT_MAX
        && m1_crc16(d, n) == (uint32_t)(d[n] | d[n + 1u] << 8)) {
        memcpy(raw, d + 2, d[1] < o->ext ? d[1] : o->ext);
        as_older(o, raw, raw);
    }
    return 1;
}

/* ---- this firmware */
static void cur_boot(void)               /* main.c: device_identity_boot, then patch_boot's sl_scan, pt_claim, settings_ext_load */
{
    sl_hdr_t h;
    memset(di_name, 0, sizeof di_name); di_level = 50;
    sl_next = 0;                        /* a real boot starts with a zeroed wear cursor, independent of earlier cases */
    sl_scan();
    if (!sl_head(SL_SETTINGS, &h, 0)) (void)di_unpack((const uint8_t *)h.name);
    pt_claim();
    values(1); values(3);                /* (anything: the load sets every setting) */
    settings_ext_load();
}
static void cur_write(const uint8_t *base)   /* main.c store_write: the record with its extension */
{
    uint8_t ext[SET_EXT_LEN];
    settings_ext_pack(ext);
    assert(!sl_write_ext(SL_SETTINGS, 0, base, 16u, ext, SET_EXT_LEN));
}
static void cur_check(const uint8_t *base, uint32_t len, const uint8_t *raw, uint32_t known, const char *name, uint8_t level)
{
    uint8_t got[16], now[SET_EXT_N];
    uint32_t n;
    assert(!sl_read(SL_SETTINGS, got, &n, 0) && n == len && !memcmp(got, base, len));
    raw_now(now);
    for (uint32_t k = 0; k < SET_EXT_N; k++) assert(now[k] == (k < known ? raw[k] : DEF[k]));
    assert(!strcmp(di_name, name) && di_level == level);
    assert(settings_records() == 1u);   /* (nothing older left to come back) */
}

static void wipe(void) { memset(flash, 255, sizeof flash); }

int main(void)
{
    uint8_t v1[SET_EXT_N], v2[SET_EXT_N], v3[SET_EXT_N], b1[16], b2[16], b3[16];
    values(0); raw_now(DEF);
    values(1); raw_now(v1);
    values(2); raw_now(v2);
    values(3); raw_now(v3);
    for (uint32_t k = 0; k < SET_EXT_N; k++) assert(v1[k] != DEF[k] && v2[k] != DEF[k] && v3[k] != DEF[k]);
    base_of(1, b1); base_of(2, b2); base_of(3, b3);

    for (uint32_t r = 0; r < N_OLDER; r++) {
        const older_t *o = &OLDER[r];
        const char *named = o->ident ? "OLD STAGE" : "";
        uint8_t lvl = o->ident ? 33u : 50u, o1[SET_EXT_N], o2[SET_EXT_N], o3[SET_EXT_N];
        as_older(o, v1, o1); as_older(o, v2, o2); as_older(o, v3, o3);
        /* an upgrade: what the older release wrote, at the first and at the last sector it writes in (past this
         * firmware's 50: its claim moves the record, the extension with it), comes back whole; what it never had is as made */
        for (int end = 0; end < 2; end++) {
            wipe();
            old_put(o, end ? o->nsec - 1u : 0u, b1, v1, "OLD STAGE", 33u);
            cur_boot();
            cur_check(b1, o->len, o1, o->ext, named, lvl);
            assert(sl_sec[SL_SETTINGS] < SL_L48.nsec);
        }
        /* a downgrade: the older release reads this firmware's record as far as it understands it (its claim too); then
         * its own changes win at the next upgrade, and what it does not keep is as made */
        {
            uint8_t base[16], raw[SET_EXT_N], lv;
            char nm[17];
            wipe();
            cur_boot();
            values(2);
            memset(di_name, 0, sizeof di_name); strcpy(di_name, "NEW STAGE"); di_level = 77;
            cur_write(b2);
            old_boot(o);
            assert(old_read(o, base, raw, nm, &lv) && !memcmp(base, b2, o->len));
            for (uint32_t k = 0; k < SET_EXT_N; k++) assert(raw[k] == (k < o->ext ? o2[k] : DEF[k]));
            assert(o->ident ? !strcmp(nm, "NEW STAGE") && lv == 77 : !nm[0] && lv == 50);
            old_put(o, old_free(o, 37u), b3, v3, o->ident ? nm : "", lv);   /* (SAVE there: its record, its name kept) */
            cur_boot();
            cur_check(b3, o->len, o3, o->ext, o->ident ? "NEW STAGE" : "", o->ident ? 77u : 50u);
        }
        printf("%-18s upgrade keeps all it had; downgrade reads what it knows; its later changes win\n", o->rel);
    }

    {   /* a write cut after its commit, before the replaced record was erased: the newest wins, the other goes */
        const older_t *o = &OLDER[N_OLDER - 1u];
        uint8_t keep[4096];
        uint32_t was;
        wipe();
        cur_boot();
        values(2);
        cur_write(b2);
        was = sl_sec[SL_SETTINGS];
        memcpy(keep, flash + sl_sector_addr(was), sizeof keep);
        old_put(o, old_free(o, was + 1u), b3, v3, "", 50u);
        memcpy(flash + sl_sector_addr(was), keep, sizeof keep);   /* (the cut: this firmware's record still there) */
        assert(settings_records() == 2u);
        cur_boot();
        {
            uint8_t o3[SET_EXT_N];
            as_older(o, v3, o3);
            cur_check(b3, 16u, o3, o->ext, "", 50u);
        }
        puts("a cut write: the newest record wins, the older copy is erased");
    }

    {   /* more than 48 patches (the 60-slot layout): the settings record goes below sector 50 while one is free there, so a
         * release from 1.26 to 1.39 that claims the 48-slot layout (a patch deleted since) keeps its extension */
        const older_t *o = &OLDER[N_OLDER - 1u];
        uint8_t patch[16] = {7}, base[16], raw[SET_EXT_N], lv;
        char nm[17];
        wipe();
        cur_boot();
        sl_layout(&SL_L60);
        for (uint32_t id = 0; id < 49u; id++) {       /* (each its own: two alike past slot 48 count once, sl_twin) */
            patch[1] = (uint8_t)id;
            assert(!sl_write(id, "P", patch, sizeof patch));
        }
        cur_boot();
        assert(bank_slots == SL_L60.slots);
        sl_next = 55u;                                /* (the wear spread pointing past sector 50) */
        values(1);
        cur_write(b1);
        assert(sl_sec[SL_SETTINGS] < SL_L48.nsec);    /* (the one sector left there) */
        cur_write(b1);                                /* none left below 50: where there is room */
        assert(sl_sec[SL_SETTINGS] >= SL_L48.nsec && sl_sec[SL_SETTINGS] < SL_L60.nsec);
        assert(!sl_erase(48u));                       /* a patch deleted: room below 50 again */
        values(2);
        cur_write(b2);
        assert(sl_sec[SL_SETTINGS] < SL_L48.nsec);
        old_boot(o);                                  /* (1.39's claim: 48 patches, the 48-slot layout) */
        assert(old_read(o, base, raw, nm, &lv) && !memcmp(base, b2, 16));
        {
            uint8_t o2[SET_EXT_N];
            as_older(o, v2, o2);
            for (uint32_t k = 0; k < SET_EXT_N; k++) assert(raw[k] == (k < o->ext ? o2[k] : DEF[k]));
        }
        puts("60-slot layout: the settings record stays below sector 50 while there is room");
    }
    {   /* broadcast sync (#1836, D-1476): SYNC and GROUP in bits 3..7 of FM-1 LINK's byte; every value comes back, SYNC on
         * leaves FM-1 LINK OFF, and a 1.41 or 1.42 that saves the settings leaves SYNC OFF in GROUP A, FM-1 LINK as it was */
        const older_t *o = &OLDER[N_OLDER - 2u];
        uint8_t base[16], raw[SET_EXT_N], lv;
        char nm[17];
        for (uint32_t m = 0; m < 4u; m++)
            for (uint32_t g = 0; g < 8u; g++) {
                wipe();
                cur_boot();
                values(1);
                link_sync = (uint8_t)(m | g << 2);
                if (m)
                    link_on = 0;            /* (menu.c: SYNC on turns FM-1 LINK OFF) */
                cur_write(b1);
                values(0);
                link_on = 1;                /* (anything: the load sets it) */
                cur_boot();
                assert(link_sync == (m | g << 2) && link_on == (m == 0u) && !memcmp(link_peer + 1, "\x29\x2A\x2B", 3));
            }
        wipe();
        cur_boot();
        values(1);
        link_sync = (uint8_t)(LSYNC_FOLLOW | 5u << 2), link_on = 1;   /* (a record that says both: SYNC wins) */
        cur_write(b1);
        cur_boot();
        assert(link_sync == (LSYNC_FOLLOW | 5u << 2) && !link_on);
        link_sync = (uint8_t)(LSYNC_LEAD_TOGETHER | 6u << 2);
        cur_write(b2);
        old_boot(o);
        assert(old_read(o, base, raw, nm, &lv) && raw[LINK_RAW] == (link_peer[0] << 1));   /* (1.42: FM-1 LINK OFF, its
                                                                                       * FM-1 remembered, nothing else) */
        old_put(o, old_free(o, 37u), b3, raw, nm, lv);   /* (1.42 saves its settings) */
        cur_boot();
        assert(link_sync == 0u && !link_on && (link_peer[0] & LINK_PEER_ON));
        puts("broadcast sync: SYNC and GROUP come back, SYNC on keeps FM-1 LINK OFF, 1.41 / 1.42 leave SYNC OFF");
    }
    {   /* ASK TO SAVE (D-908): bit 0 of the flags byte, the extension's last. OFF comes back; ON as made writes the byte 0;
         * the free bits 1..7 are ignored and written 0; 1.43 / 1.44 read the rest of this firmware's record whole, and a
         * save there leaves ASK TO SAVE ON with every other setting as it was */
        const older_t *o = &OLDER[N_OLDER - 1u];
        uint8_t base[16], raw[SET_EXT_N], lv, ext[SET_EXT_LEN], o1[SET_EXT_N];
        uint32_t crc;
        char nm[17];
        wipe();
        cur_boot();
        assert(!cfg.ask_off);                                 /* (an empty store: ON) */
        values(0);
        raw_now(raw);
        assert(raw[FLAGS_RAW] == 0u);
        values(1);
        cfg.ask_off = 1;
        raw_now(raw);
        assert(raw[FLAGS_RAW] == 1u);
        cur_write(b1);
        cfg.ask_off = 0;
        cur_boot();
        assert(cfg.ask_off == 1u);
        settings_ext_pack(ext);                               /* (a later release's bits 1..7 beside it: ignored) */
        ext[FLAGS_AT] = 0xFEu;
        crc = m1_crc16(ext, 2u + SET_EXT_N);
        ext[2u + SET_EXT_N] = (uint8_t)crc; ext[3u + SET_EXT_N] = (uint8_t)(crc >> 8);
        assert(!sl_write_ext(SL_SETTINGS, 0, b1, 16u, ext, SET_EXT_LEN));
        cfg.ask_off = 1;
        cur_boot();
        assert(!cfg.ask_off);
        ext[FLAGS_AT] = 0xFFu;
        crc = m1_crc16(ext, 2u + SET_EXT_N);
        ext[2u + SET_EXT_N] = (uint8_t)crc; ext[3u + SET_EXT_N] = (uint8_t)(crc >> 8);
        assert(!sl_write_ext(SL_SETTINGS, 0, b1, 16u, ext, SET_EXT_LEN));
        cur_boot();
        raw_now(raw);
        assert(cfg.ask_off == 1u && raw[FLAGS_RAW] == 1u);
        values(1);                                            /* (OFF, every other setting off its default) */
        cur_write(b2);
        old_boot(o);
        assert(old_read(o, base, raw, nm, &lv) && !memcmp(base, b2, 16));
        as_older(o, v1, o1);
        assert(!memcmp(raw, o1, o->ext));                     /* (1.44 reads all it knows) */
        old_put(o, old_free(o, 37u), b3, raw, nm, lv);       /* (1.44 saves its settings: no flags byte) */
        cur_boot();
        raw_now(raw);
        assert(!cfg.ask_off && !memcmp(raw, o1, o->ext) && raw[FLAGS_RAW] == 0u);
        puts("ASK TO SAVE: OFF comes back, later bits ignored, 1.43 / 1.44 read the rest and a save there reads ON");
    }
    puts("Settings across versions (#1765): upgrade, downgrade and back, cut writes, the claim");
    return 0;
}
