// SPDX-License-Identifier: GPL-3.0-only
/* Host test of the boot guard (firmware/src/bootguard.h, issue #1775): which resets count as failed boots, and that words
 * another firmware left where this one keeps its record never do. The .noinit RAM is an array of words that a warm reset
 * keeps; a firmware's record is three of them at its own place.
 *   tools/bootguard_test.sh */
#include <stdio.h>
#include <string.h>
#include "../src/bootguard.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t noinit[256];                    /* what a warm reset keeps: word k at 0x01C7C000 + 4 k */
#define AT(w) ((bootguard_t *)&noinit[w])
#define WNEW 75u                                /* this build's record: 0x01C7C12C (build/matryoshka.elf) */

/* Every firmware release's .noinit (its app.elf, llvm-nm): where its own record is, and what it writes, while it runs,
 * over the three words of this build's record (0x12C magic, 0x130 failed, 0x134 pending). KEEP: never written there */
#define KEEP 0xFFFFFFFFu
static const struct {
    const char *name;
    uint32_t own;                               /* the word of its own record (magic, failed, pending) */
    uint32_t and0;                              /* the magic word ANDed with this (a byte it clears) */
    uint32_t w[3];                              /* what it leaves in the three words, or KEEP */
    int collides;                               /* the unsealed guard read it as a failed boot */
} OLDER[] = {
    /* 1.13.0, 1.14.0: their record at 0x10C; nothing of theirs at 0x12C..0x137 */
    {"1.13.0..1.14.0", 67u, ~0u, {KEEP, KEEP, KEEP}, 0},
    /* 1.15.0..1.19.0: their record at 0x124, its pending (0 once committed) on this magic; fm1_c1_bar's magic and barred */
    {"1.15.0..1.19.0", 73u, ~0u, {0u, 0x43314252u, 0u}, 0},
    /* 1.20.0..1.32.0: their record at 0x244; steps_hits[14..15] here. eng_load zeroes every slot's `hits` byte, the low
     * byte of this magic, at each patch load; a playing Steps ratchet writes slot 15's cnt and every */
    {"1.20.0..1.32.0", 145u, ~0xFFu, {KEEP, 3u, 6000u}, 0},
    /* 1.33.0..1.37.0 (1.34.1, 1.36.3 too): their record at 0x144; diag.rets[22], rets[23] (written only by a stall of
     * 23 samples or more) and t5p_un, TIMER5's profile counter, counting all the time: the test rig's safe mode */
    {"1.33.0..1.37.0", 81u, ~0u, {KEEP, KEEP, 192585u}, 1},
};

static const char *const NAME[] = {"normal", "safe mode", "update mode"};

/* the guard before #1775 (main.c fm1_cstart, an unsealed {magic, failed, pending}): what it chose */
static int old_boot(uint32_t magic, uint32_t failed, uint32_t pending)
{
    if (magic != BOOTGUARD_MAGIC)
        failed = pending = 0;
    if (pending)
        failed++;
    return failed >= 2u ? BG_UPDATE : failed ? BG_SAFE : BG_NORMAL;
}

int main(void)
{
    bootguard_t g;
    uint32_t i;
    int r;

    /* power-on: whatever the RAM holds is no record */
    for (i = 0; i < 3; i++)
        ((uint32_t *)&g)[i] = 0xA5A5A5A5u * (i + 1u);
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "power-on garbage: %s", NAME[r]);
    CHECK(g.pending == 1u && g.failed == 0u && g.seal == bg_seal(0, 1), "power-on: pending, sealed");

    /* a crash in the first 30 s counts: safe mode, then a second one update mode, then a normal boot again */
    memset(&g, 0, sizeof g);
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "first boot: %s", NAME[r]);
    r = bg_boot(&g);
    CHECK(r == BG_SAFE && g.failed == 1u, "one crash in the first 30 s: %s", NAME[r]);
    r = bg_boot(&g);
    CHECK(r == BG_UPDATE && g.failed == 0u && g.pending == 0u, "two in a row: %s", NAME[r]);
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "after update mode: %s", NAME[r]);

    /* past 30 s a crash does not count; before, the main loop leaves it pending */
    bg_put(&g, 0, 0);
    (void)bg_boot(&g);
    bg_alive(&g, BOOTGUARD_MS);
    CHECK(g.pending == 1u, "at 30 s still pending");
    bg_alive(&g, BOOTGUARD_MS + 1u);
    CHECK(g.pending == 0u && g.seal == BOOTGUARD_MAGIC, "past 30 s: not pending, sealed");
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "a crash after 30 s: %s", NAME[r]);
    /* safe mode's boot that gets through 30 s clears the count */
    r = bg_boot(&g);
    CHECK(r == BG_SAFE, "a crash in the first 30 s: %s", NAME[r]);
    bg_alive(&g, BOOTGUARD_MS + 1u);
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "after safe mode got through 30 s, a crash: %s", NAME[r]);

    /* a deliberate restart in the first 30 s (an update's commit, the chip's boot mode) never counts: install, then the
     * factory content and the font straight away (no restart), then another install or a restart within 30 s */
    bg_put(&g, 0, 0);
    (void)bg_boot(&g);
    bg_restart(&g);                             /* ota_commit: the install */
    r = bg_boot(&g);                            /* the new firmware, written by the loader */
    CHECK(r == BG_NORMAL, "the boot after an install: %s", NAME[r]);
    bg_restart(&g);                             /* installed again within 30 s */
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "the boot after a second install within 30 s: %s", NAME[r]);
    bg_restart(&g);
    r = bg_boot(&g);
    CHECK(r == BG_NORMAL, "the next boot: %s", NAME[r]);

    /* update mode, reached from safe mode's boot, is not pending: a watchdog reset there starts normally */
    bg_put(&g, 0, 1);
    r = bg_boot(&g);
    CHECK(r == BG_SAFE, "safe mode: %s", NAME[r]);
    bg_restart(&g);                             /* update_only (GLO > SYSTEM > UPDATE > UPDATE MODE) */
    r = bg_boot(&g);
    CHECK(r == BG_SAFE, "reset from update mode within 30 s of a safe boot: %s (the count stays)", NAME[r]);

    /* #1775, as on the test rig: a build of this layout ran and left its record (not pending), an older release was
     * installed over it and ran, then this build was installed again from it (the older one's commit clears only its own
     * record). With 1.33.0..1.37.0 the unsealed guard took that boot for a failed one */
    for (i = 0; i < sizeof OLDER / sizeof OLDER[0]; i++) {
        uint32_t k;
        memset(noinit, 0, sizeof noinit);
        (void)bg_boot(AT(WNEW));
        bg_alive(AT(WNEW), BOOTGUARD_MS + 1u);
        bg_restart(AT(WNEW));                   /* the install of the older release */
        noinit[OLDER[i].own] = BOOTGUARD_MAGIC; /* its own record, run past 30 s, committed */
        noinit[OLDER[i].own + 1u] = 0u;
        noinit[OLDER[i].own + 2u] = 0u;
        noinit[WNEW] &= OLDER[i].and0;
        for (k = 0; k < 3u; k++)
            if (OLDER[i].w[k] != KEEP)
                noinit[WNEW + k] = OLDER[i].w[k];
        r = old_boot(noinit[WNEW], noinit[WNEW + 1u], noinit[WNEW + 2u]);
        CHECK((r == BG_SAFE) == OLDER[i].collides, "over %s the unsealed guard: %s", OLDER[i].name, NAME[r]);
        r = bg_boot(AT(WNEW));
        CHECK(r == BG_NORMAL && AT(WNEW)->failed == 0u, "installed over %s after an earlier run of this layout: %s",
              OLDER[i].name, NAME[r]);
    }
    /* an older build's idle record of this layout (the old magic word is the seal of 0 failed, not pending) is read */
    memset(noinit, 0, sizeof noinit);
    noinit[WNEW] = BOOTGUARD_MAGIC;
    r = bg_boot(AT(WNEW));
    CHECK(r == BG_NORMAL && AT(WNEW)->pending == 1u, "an older build's idle record: %s", NAME[r]);
    /* any one field another firmware changed breaks the seal (an odd multiple of a nonzero change is never 0 mod 2^32) */
    for (i = 0; i < 3u; i++) {
        static const uint32_t DV[] = {1u, 2u, 192585u, 0x80000000u, 0xFFFFFFFFu, BOOTGUARD_MAGIC};
        uint32_t k;
        for (k = 0; k < sizeof DV / sizeof DV[0]; k++) {
            bg_put(&g, 0, 1);
            ((uint32_t *)&g)[i] += DV[k];
            CHECK(g.seal != bg_seal(g.failed, g.pending), "field %u changed by %08x still sealed", i, DV[k]);
        }
    }

    if (fails) {
        printf("bootguard_test: %d failed\n", fails);
        return 1;
    }
    printf("bootguard_test: ok\n");
    return 0;
}
