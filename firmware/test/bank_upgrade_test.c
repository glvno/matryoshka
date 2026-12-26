/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Factory updates reach untouched slots (firmware/src/bank_upgrade.h, D-887 amended 2026-11-19) on the host: the bank
 * (slotstore.c) over RAM that behaves like NOR, the firmware tier and today's factory region merged (factory_host.h,
 * factory.c) with their released copies, and the released copies of released_cases.h (legacy-factory.ts: one firmware-tier
 * patch and one factory-region patch as a release wrote them, unlike today's). Checked:
 *   - every released copy in the images belongs to a factory patch of today's and is unlike today's bytes of it;
 *   - an untouched released copy under its name gets today's patch, in its slot, under its name;
 *   - these stay as they are, not written: an edited copy (one byte changed), a renamed copy, a copy of one factory patch
 *     under another factory patch's name, today's patch, a patch of the owner's under a factory name;
 *   - a second run writes nothing;
 *   - with the firmware tier alone only the tier's copies count; the region installed later (the editor while the FM-1
 *     runs: factory.c rescans, main.c factory_installed runs it again) brings the region's;
 *   - an update from 1.36.x, whose firmware tier had nine patches (D-185 cut it): with 1.36.x's region (argv[1], v1.36.4's
 *     image, layout 6: this firmware reads layout 7 alone, D-1705, so the firmware tier alone plays until the editor
 *     installs today's) and then today's, and without a region and then today's, main.c factory_sync (bank_upgrade.h,
 *     then bank_new.h's plan) never changes a slot the bank held: today's region places the patches new to it in empty
 *     slots, and a patch that left the tier is never placed twice;
 *   - the same for an update from 1.37.x, whose firmware tier had five patches (D-187: 1.38 keeps the 808 Kit, the 909
 *     Kit and Io 4), with 1.37.x's region (argv[2], v1.37.0's layout 6 image, the one the editor keeps for 1.37);
 *   - a power cut after every byte the run programs, and at every erase: each slot holds the old patch or the new one,
 *     every other slot is intact, and the run from there finishes with the same bank.
 *   tools/bank_upgrade_test.sh */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/engine.h"

#define M1_NAME 20u
#define M1_SLOTS 64u
#define M1_PATCH_MAX 7680u
#define ENG_POOL
enum { S_OK, S_RANGE, S_CRC, S_LOAD, S_FLASH, S_CMD, S_NONE, S_FULL, S_MISSING, S_USED };
static uint32_t bank_slots = M1_SLOTS;          /* (proto.c's) */
static uint8_t m1_up[M1_PATCH_MAX];             /* (proto.c's: the store's scan keeps half its table there) */
static uint8_t flash_ok = 1;
static uint16_t m1_crc16(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFu, k;
    while (n--) {
        c ^= (uint32_t)*p++ << 8;
        for (k = 0; k < 8u; k++)
            c = c & 0x8000u ? ((c << 1) ^ 0x1021u) & 0xFFFFu : (c << 1) & 0xFFFFu;
    }
    return (uint16_t)c;
}
static void fm1_wdt_feed(void) {}

#include "factory_host.h"

/* the bank's sectors and the pattern store's (0x97000 .. 0xE0000) as RAM NOR; the region's through factory_host.h. A
 * program can be cut after n bytes and an erase refused (the power goes) */
#define FLASH_LO 0x97000u
#define FLASH_HI 0xE0000u
static uint8_t flash[FLASH_HI];
static long cut_after = -1;                     /* bytes the next programs may write before the power goes, -1 no cut */
static int cut_hit;
static uint32_t programmed;                     /* bank bytes programmed since the count was cleared */
static int st_read(uint32_t off, void *dst, uint32_t n)
{
    const uint8_t *f = host_fr(off, n);
    if (f) {
        memcpy(dst, f, n);
        return 0;
    }
    if (off < FLASH_LO || off + n > FLASH_HI)
        return -8;
    memcpy(dst, flash + off, n);
    return 0;
}
static int st_erase(uint32_t off)
{
    uint8_t *f = host_fr(off, 0x1000u);
    if (f) {
        memset(f, 0xFF, 0x1000u);
        return 0;
    }
    if (cut_after == 0) {
        cut_hit = 1;
        return -9;
    }
    if (off < FLASH_LO || off + 0x1000u > FLASH_HI || (off & 0xFFFu))
        return -8;
    memset(flash + off, 0xFF, 0x1000u);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    uint8_t *f = host_fr(off, n);
    uint32_t i;
    if (f) {
        for (i = 0; i < n; i++)
            f[i] &= s[i];
        return 0;
    }
    if (off < FLASH_LO || off + n > FLASH_HI)
        return -8;
    for (i = 0; i < n; i++) {
        if (cut_after == 0) {
            cut_hit = 1;
            return -9;
        }
        if (cut_after > 0)
            cut_after--;
        flash[off + i] &= s[i];
        programmed++;
    }
    return 0;
}

#include "../src/factory.c"
#include "../src/slotstore.c"
#include "../src/patstore.c"
#include "../src/bank_upgrade.h"
#include "../src/bank_new.h"
#include "released_cases.h"
#include "../src/lz_unpack.h"                  /* (the released copies are LZ packed) */

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        fails++;
}

/* a power-on: the RAM state as after a reset, then the boot's sl_scan and pt_claim */
static void boot(void)
{
    cut_after = -1;
    cut_hit = 0;
    sl_next = 0;
    sl_seq = 0;
    sl_layout(0);
    bank_mask = 0;
    pt_on = 0;
    pt_scanned = 0;
    pt_seq = pt_nextid = 0;
    memset(pt_tail, 0, sizeof pt_tail);
    sl_scan();
    pt_claim();
    if (pt_on)
        pt_scan();
}

/* name padded to M1_NAME bytes */
static const char *nm(const char *s)
{
    static char b[4][M1_NAME];
    static uint32_t k;
    char *d = b[k++ & 3u];
    memset(d, 0, M1_NAME);
    memcpy(d, s, strlen(s) < M1_NAME ? strlen(s) : M1_NAME);
    return d;
}

/* merged factory patch named `name`, -1 none */
static int factory_index(const char *name)
{
    char n[M1_NAME + 1];
    uint32_t i;
    n[M1_NAME] = 0;
    for (i = 0; i < fc_npatches(); i++)
        if (!fc_patch_info(i, n, 0, 0) && !strcmp(n, name))
            return (int)i;
    return -1;
}

static uint8_t today[2][M1_PATCH_MAX], old[2][M1_PATCH_MAX], edited[M1_PATCH_MAX], mine[M1_PATCH_MAX];
static uint32_t today_len[2], old_len[2];
static uint32_t own[2];                         /* each case's own slot (FACTORY RESET's) */
enum { S_EDITED = 30, S_RENAMED, S_CROSS, S_TODAY, S_MINE, S_WIDE };

/* slot s holds len bytes p under name: its sequence number, else -1 */
static long holds(uint32_t s, const char *name, const uint8_t *p, uint32_t len)
{
    sl_hdr_t h;
    if (sl_head(s, &h, 1) || h.len != len || memcmp(sl_buf, p, len) || memcmp(h.name, nm(name), M1_NAME))
        return -1;
    return (long)h.seq;
}

/* the bank before the update: both cases' released copies in their own slots, and the slots that must stay */
static void old_bank(void)
{
    uint32_t c;
    memset(flash + FLASH_LO, 0xFF, FLASH_HI - FLASH_LO);
    boot();
    for (c = 0; c < 2u; c++)
        (void)sl_write(own[c], nm(RELEASED_CASES[c].name), old[c], old_len[c]);
    (void)sl_write(S_EDITED, nm(RELEASED_CASES[0].name), edited, old_len[0]);
    (void)sl_write(S_RENAMED, nm("MY PATCH"), old[0], old_len[0]);
    (void)sl_write(S_CROSS, nm(RELEASED_CASES[0].name), old[1], old_len[1]);   /* (case 1's bytes under case 0's name) */
    (void)sl_write(S_TODAY, nm(RELEASED_CASES[1].name), today[1], today_len[1]);
    (void)sl_write(S_MINE, nm(RELEASED_CASES[1].name), mine, old_len[1]);
    boot();
}

/* the slots that stay, as old_bank wrote them */
static int kept(void)
{
    return holds(S_EDITED, RELEASED_CASES[0].name, edited, old_len[0]) >= 0 &&
           holds(S_RENAMED, "MY PATCH", old[0], old_len[0]) >= 0 &&
           holds(S_CROSS, RELEASED_CASES[0].name, old[1], old_len[1]) >= 0 &&
           holds(S_TODAY, RELEASED_CASES[1].name, today[1], today_len[1]) >= 0 &&
           holds(S_MINE, RELEASED_CASES[1].name, mine, old_len[1]) >= 0;
}

static uint8_t buf[M1_PATCH_MAX];

/* ---- an update from 1.36.x (D-185) or 1.37.x (D-187) */

/* 1.36.x's and 1.37.x's firmware tiers (D-179, D-187): what each first boot wrote without a region */
static const char *const TIER_136[] = { "MONOLITH D", "SILVER BOX", "EXPANDER S", "IO 4", "CANVAS", "SHUSH 101", "808 KIT",
                                        "909 KIT", "VERONA DRUM 1" };
#define SET_136 0xC8ED42u                       /* 1.35.0 .. 1.36.4's factory set */
static const char *const TIER_137[] = { "IO 4", "CANVAS", "808 KIT", "909 KIT", "VERONA DRUM 1" };
#define SET_137 0x4A1AC0u                       /* 1.37.0's factory set (v31) */
enum { S_OWN_EDIT = 40 };
static uint8_t snap[M1_SLOTS][M1_PATCH_MAX];
static sl_hdr_t snap_h[M1_SLOTS];
static uint64_t snap_mask;

/* the region's bytes: a file's (an older release's image), else blank; rescanned */
static int region_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint32_t n;
    host_fr_blank();
    n = f ? (uint32_t)fread(host_fr_flash, 1, HOST_FR_SIZE, f) : 0u;
    if (f)
        fclose(f);
    fc_scan();
    return n > FC_HDR;
}

/* an older release's bank (its firmware tier `tier`, nt names): today's patches of `names` (n of them; that release's
 * bytes, as its factory set is today's but for the tier's names) in their own slots, and two of the owner's: an edited
 * `edit` (a patch that left the tier) and a patch of their own in the own slot of a region patch that tier lacked. Today's
 * region must be scanned (it has every factory patch) */
static void bank_old(const char *const *tier, uint32_t nt, const char *edit, const char *const *names, uint32_t n)
{
    uint32_t k, slot, mine_slot = M1_SLOTS;
    int32_t len;
    int i;
    char name[M1_NAME + 1u];
    for (i = 0; mine_slot == M1_SLOTS && i < (int)fc_npatches(); i++) {   /* (a region patch the old tier lacked: its own slot) */
        name[M1_NAME] = 0;
        for (k = 0; !fc_patch_info((uint32_t)i, name, 0, &slot) && k < nt && strcmp(name, tier[k]); k++)
            ;
        if (k == nt)
            mine_slot = slot;
    }
    memset(flash + FLASH_LO, 0xFF, FLASH_HI - FLASH_LO);
    boot();
    for (k = 0; k < n; k++)
        if ((i = factory_index(names[k])) >= 0 && !fc_patch_info((uint32_t)i, (char *)buf, 0, &slot) &&
            (len = fc_patch((uint32_t)i, buf, sizeof buf)) > 0)
            (void)sl_write(slot, nm(names[k]), buf, (uint32_t)len);
    if ((i = factory_index(edit)) >= 0 && (len = fc_patch((uint32_t)i, buf, sizeof buf)) > 0) {
        buf[len - 1] ^= 1u;
        (void)sl_write(S_OWN_EDIT, nm(edit), buf, (uint32_t)len);
    }
    if (mine_slot < M1_SLOTS)
        (void)sl_write(mine_slot, nm("MINE"), mine, old_len[1]);
    boot();
}

/* every factory patch of today's (scanned) in its own slot: a bank an older release with its region wrote */
static void bank_all(const char *const *tier, uint32_t nt, const char *edit)
{
    const char *all[FC_PATCHES];
    static char names[FC_PATCHES][M1_NAME + 1u];
    uint32_t k, n = 0;
    for (k = 0; k < fc_npatches() && n < FC_PATCHES; k++)
        if (!fc_patch_info(k, names[n], 0, 0)) {
            names[n][M1_NAME] = 0;
            all[n] = names[n];
            n++;
        }
    bank_old(tier, nt, edit, all, n);
}

/* every used slot's header and bytes */
static void snapshot(void)
{
    uint32_t s;
    snap_mask = bank_mask;
    for (s = 0; s < M1_SLOTS; s++)
        if ((snap_mask >> s & 1u) && !sl_head(s, &snap_h[s], 1))
            memcpy(snap[s], sl_buf, snap_h[s].len);
}

/* the slots the snapshot had: each still holds its name and bytes */
static int unchanged(void)
{
    sl_hdr_t h;
    uint32_t s;
    for (s = 0; s < M1_SLOTS; s++)
        if ((snap_mask >> s & 1u) && (!(bank_mask >> s & 1u) || sl_head(s, &h, 1) || h.len != snap_h[s].len ||
            memcmp(h.name, snap_h[s].name, M1_NAME) || memcmp(sl_buf, snap[s], h.len)))
            return 0;
    return 1;
}

/* slots holding a patch named `name` */
static uint32_t named_slots(const char *name)
{
    sl_hdr_t h;
    uint32_t s, c = 0;
    for (s = 0; s < M1_SLOTS; s++)
        c += (bank_mask >> s & 1u) && !sl_head(s, &h, 0) && !memcmp(h.name, nm(name), M1_NAME);
    return c;
}

/* main.c factory_sync's writes for a bank brought to factory set `was`, the format aside (a format change runs it at the same
 * set): bank_upgrade.h, then bank_add's plan (bank_new.h) written as factory_write does. Nothing without a region. The
 * patches placed */
static uint32_t sync(uint32_t was)
{
    static bn_plan_t p;
    char name[M1_NAME];
    uint64_t named = 0;
    uint32_t s, i;
    int32_t len;
    sl_hdr_t h;
    if (!fc_region)
        return 0;
    (void)bu_run(buf, sizeof buf);
    for (s = 0; s < bank_slots; s++)
        for (i = 0; (bank_mask >> s & 1u) && !sl_head(s, &h, 0) && i < fc_npatches(); i++)
            if (!fc_patch_info(i, name, 0, 0) && bu_same(h.name, name))
                named |= (uint64_t)1 << i;
    bn_plan(was, bank_mask, named, bank_slots, &p);
    for (i = 0; i < fc_npatches(); i++)
        if (p.slot[i] != BN_NONE && !fc_patch_info(i, name, 0, 0) && (len = fc_patch(i, buf, sizeof buf)) > 0)
            (void)sl_write(p.slot[i], name, buf, (uint32_t)len);
    return p.placed;
}

static void update_136(const char *old)
{
    uint32_t placed;
    int i;
    printf("an update from 1.36.x (D-185: its firmware tier had nine patches, today's has %u)\n", (unsigned)ft.npatch);
    host_fr_load();
    fc_scan();
    bank_old(TIER_136, sizeof TIER_136 / sizeof *TIER_136, "MONOLITH D", TIER_136, sizeof TIER_136 / sizeof *TIER_136);
    snapshot();
    check("  without a region: 1.36.x's tier bank; today's firmware tier is smaller and holds the 808 Kit and the 909 Kit",
          region_file("") == 0 && !fc_region && ft.npatch < sizeof TIER_136 / sizeof *TIER_136 &&
          factory_index("808 KIT") >= 0 && factory_index("909 KIT") >= 0 && factory_index("MONOLITH D") < 0);
    programmed = 0;
    check("  without a region nothing is written: every slot keeps its bytes", !sync(FC_TIER_SET) && !programmed && unchanged());
    host_fr_load();
    fc_scan();                                  /* (the editor installs today's region: FACT_COMMIT rescans) */
    placed = sync(FC_TIER_SET);
    check("  today's region then: every slot the bank held keeps its name and bytes, the patches new to it placed in empty slots",
          placed > 0 && unchanged());
    check("  a patch that left the tier is not placed again: one MONOLITH D besides the owner's edit, one SILVER BOX",
          named_slots("MONOLITH D") == 2u && named_slots("SILVER BOX") == 1u && named_slots("SHUSH 101") == 1u &&
          named_slots("EXPANDER S") == 1u);
    boot();
    programmed = 0;
    check("  a second run writes nothing", !sync(fc_set()) && !programmed);

    /* with 1.36.x's region: every factory patch in its own slot, factory set SET_136 */
    host_fr_load();
    fc_scan();
    bank_all(TIER_136, sizeof TIER_136 / sizeof *TIER_136, "MONOLITH D");
    snapshot();
    if (!region_file(old)) {
        check("  1.36.x's region image (tools/bank_upgrade_test.sh: v1.36.4's) is there", 0);
        return;
    }
    check("  with 1.36.x's region (layout 6): refused, the firmware tier alone plays (FACTORY SOUNDS MISSING)",
          fc_state == FC_NEWER && !fc_region && fc_npatches() == ft.npatch && factory_index("808 KIT") >= 0);
    programmed = 0;
    check("  main.c factory_sync writes nothing without a region: every slot keeps its bytes",
          !sync(SET_136) && !programmed && unchanged());
    host_fr_load();
    fc_scan();
    i = factory_index("MONOLITH D");
    programmed = 0;
    check("  today's region then: the patches that left the tier are region patches; nothing new, nothing written, every slot kept",
          i >= 0 && fc_patch_region((uint32_t)i) && fc_set() != SET_136 && !sync(SET_136) && !programmed && unchanged());
}

/* an update from 1.37.x, whose firmware tier had five patches (D-187: 1.38 keeps the 808 Kit, the 909 Kit and Io 4), with
 * 1.37.x's region (`old`: v1.37.0's layout 6 image, the one the editor keeps for it) and then today's, and without a region
 * and then today's: as update_136, no slot the bank held changes, and Canvas and Verona Drum 1 are never placed twice */
static void update_137(const char *old)
{
    uint32_t placed;
    int i, j;
    printf("an update from 1.37.x (D-187: its firmware tier had five patches, today's has %u)\n", (unsigned)ft.npatch);
    host_fr_load();
    fc_scan();
    bank_old(TIER_137, sizeof TIER_137 / sizeof *TIER_137, "CANVAS", TIER_137, sizeof TIER_137 / sizeof *TIER_137);
    snapshot();
    check("  without a region: 1.37.x's tier bank; today's firmware tier holds the 808 Kit, the 909 Kit and Io 4 alone",
          region_file("") == 0 && !fc_region && ft.npatch == 3u && factory_index("808 KIT") >= 0 &&
          factory_index("909 KIT") >= 0 && factory_index("IO 4") >= 0 && factory_index("CANVAS") < 0 && factory_index("VERONA DRUM 1") < 0);
    programmed = 0;
    check("  without a region nothing is written: every slot keeps its bytes", !sync(FC_TIER_SET) && !programmed && unchanged());
    host_fr_load();
    fc_scan();                                  /* (the editor installs today's region: FACT_COMMIT rescans) */
    placed = sync(FC_TIER_SET);
    check("  today's region then: every slot the bank held keeps its name and bytes, the patches new to it placed in empty slots",
          placed > 0 && unchanged());
    check("  a patch that left the tier is not placed again: one CANVAS besides the owner's edit, one VERONA DRUM 1",
          named_slots("CANVAS") == 2u && named_slots("VERONA DRUM 1") == 1u);
    boot();
    programmed = 0;
    check("  a second run writes nothing", !sync(fc_set()) && !programmed);

    host_fr_load();
    fc_scan();
    bank_all(TIER_137, sizeof TIER_137 / sizeof *TIER_137, "CANVAS");
    snapshot();
    if (!region_file(old)) {
        check("  1.37.x's region image (web/public/firmware/factory/matryoshka-factory-v31-4a1ac0.bin) is there", 0);
        return;
    }
    check("  with 1.37.x's region (layout 6): refused, the firmware tier alone plays (FACTORY SOUNDS MISSING)",
          fc_state == FC_NEWER && !fc_region && fc_npatches() == ft.npatch && factory_index("IO 4") >= 0);
    programmed = 0;
    check("  main.c factory_sync writes nothing without a region: every slot keeps its bytes",
          !sync(SET_137) && !programmed && unchanged());
    host_fr_load();
    fc_scan();
    i = factory_index("CANVAS");
    j = factory_index("VERONA DRUM 1");
    programmed = 0;
    check("  today's region then: the patches that left the tier are region patches; nothing new, nothing written, every slot kept",
          i >= 0 && j >= 0 && fc_patch_region((uint32_t)i) && fc_patch_region((uint32_t)j) && fc_set() != SET_137 &&
          !sync(SET_137) && !programmed && unchanged());
}

int main(int argc, char **argv)
{
    uint32_t c, k, i, len, fnv, crc, bad = 0, total, cuts = 0, mixed = 0;
    long seq[2];
    uint64_t up;
    int idx;

    printf("the released copies in the images\n");
    host_fr_load();
    fc_scan();
    for (k = 0; k < fc_ncopies(); k++) {
        int32_t n;
        if ((idx = fc_copy(k, &len, &fnv, &crc)) < 0 || (n = fc_patch((uint32_t)idx, buf, sizeof buf)) <= 0 ||
            ((uint32_t)n == len && bu_is(buf, len, fnv, crc)))
            bad++;
    }
    check("the region lists released copies, the tier's patches' too (1.37, flash plan C); the tier none", ft.ncopy == 0 && ft.nreleased == 0 && fr.ncopy > 0);
    check("each released copy belongs to one of today's factory patches and is unlike today's bytes of it", !bad);

    for (c = 0; c < 2u; c++) {
        uint32_t slot;
        old_len[c] = (uint32_t)lz_unpack(RELEASED_CASES[c].lz, RELEASED_CASES[c].lz_len, old[c], M1_PATCH_MAX);
        idx = factory_index(RELEASED_CASES[c].name);
        if (idx < 0 || old_len[c] != RELEASED_CASES[c].len || fc_patch_info((uint32_t)idx, (char *)buf, 0, &slot)) {
            check("released_cases.h names today's factory patches (run web/scripts/legacy-factory.ts)", 0);
            return 1;
        }
        own[c] = slot;
        today_len[c] = (uint32_t)fc_patch((uint32_t)idx, today[c], M1_PATCH_MAX);
        check(c ? "  the region's case is a region patch" : "  the tier's case is a firmware-tier patch",
              fc_patch_region((uint32_t)idx) == (int)c);
        check("  its released copy is unlike today's", today_len[c] != old_len[c] || memcmp(today[c], old[c], old_len[c]));
    }
    memcpy(edited, old[0], old_len[0]);
    edited[old_len[0] - 1u] ^= 1u;
    for (i = 0; i < sizeof mine; i++)
        mine[i] = (uint8_t)(i * 37u + 11u);

    printf("an update with the factory region\n");
    old_bank();
    check("  a two-sector owner patch under the factory name fits", !sl_write(S_WIDE, nm(RELEASED_CASES[0].name), mine, sizeof mine));
    seq[0] = holds(S_TODAY, RELEASED_CASES[1].name, today[1], today_len[1]);
    up = bu_run(buf, sizeof buf);
    for (c = 0; c < 2u; c++)
        check(c ? "  the region patch's untouched copy has today's patch, its slot and name"
                : "  the tier patch's untouched copy has today's patch, its slot and name",
              holds(own[c], RELEASED_CASES[c].name, today[c], today_len[c]) >= 0);
    check("  the edited, renamed and cross-named copies, today's patch and the owner's patch stay", kept());
    check("  today's patch is not written again", holds(S_TODAY, RELEASED_CASES[1].name, today[1], today_len[1]) == seq[0]);
    check("  the run says which slots it rewrote", up == ((uint64_t)1 << own[0] | (uint64_t)1 << own[1]));
    boot();
    check("  both sectors of the owner's patch survive the upgrade and reboot",
          holds(S_WIDE, RELEASED_CASES[0].name, mine, sizeof mine) >= 0);
    programmed = 0;
    check("  a second run writes nothing", !bu_run(buf, sizeof buf) && !programmed);

    printf("the firmware tier alone (main.c factory_sync never runs then: nothing to read), then the region installed while the FM-1 runs\n");
    host_fr_blank();
    fc_scan();
    old_bank();
    up = bu_run(buf, sizeof buf);
    check("  without the region no copy is known, every slot waits", !up && fc_ncopies() == 0 &&
          holds(own[0], RELEASED_CASES[0].name, old[0], old_len[0]) >= 0 && holds(own[1], RELEASED_CASES[1].name, old[1], old_len[1]) >= 0);
    host_fr_load();
    fc_scan();                                  /* (what FACT_COMMIT does) */
    up = bu_run(buf, sizeof buf);
    check("  with the region installed the tier patch's and the region patch's copies have today's patch",
          up == ((uint64_t)1 << own[0] | (uint64_t)1 << own[1]) && holds(own[0], RELEASED_CASES[0].name, today[0], today_len[0]) >= 0 &&
          holds(own[1], RELEASED_CASES[1].name, today[1], today_len[1]) >= 0 && kept());

    printf("a power cut during the run\n");
    old_bank();
    programmed = 0;
    (void)bu_run(buf, sizeof buf);
    total = programmed;
    for (k = 0; k <= total; k++) {
        old_bank();
        cut_after = (long)k;
        (void)bu_run(buf, sizeof buf);
        if (!cut_hit)
            continue;
        cuts++;
        boot();                                 /* (the power comes back) */
        for (c = 0; c < 2u; c++) {
            seq[c] = holds(own[c], RELEASED_CASES[c].name, today[c], today_len[c]);
            if (seq[c] < 0 && holds(own[c], RELEASED_CASES[c].name, old[c], old_len[c]) < 0)
                mixed++;
        }
        if (!kept())
            mixed++;
        (void)bu_run(buf, sizeof buf);          /* (the next boot: the settings record still has the old set) */
        if (holds(own[0], RELEASED_CASES[0].name, today[0], today_len[0]) < 0 ||
            holds(own[1], RELEASED_CASES[1].name, today[1], today_len[1]) < 0 || !kept())
            mixed++;
    }
    printf("  %u cuts over %u bytes programmed\n", cuts, total);
    check("  every cut leaves each slot with its old patch or today's, the others intact, and the next run finishes",
          cuts > 0 && !mixed);

    update_136(argc > 1 ? argv[1] : "build/factory-region-v1.36.4.bin");
    update_137(argc > 2 ? argv[2] : "web/public/firmware/factory/matryoshka-factory-v31-4a1ac0.bin");

    printf(fails ? "bank upgrade: %d FAILED\n" : "bank upgrade: all ok\n", fails);
    return fails ? 1 : 0;
}
