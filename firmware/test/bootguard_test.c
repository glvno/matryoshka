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

static uint32_t noinit[128];                    /* what a warm reset keeps */
#define AT(w) ((bootguard_t *)&noinit[w])

/* 1.35.0's .noinit (its app.elf): diag at word 26 (0x068) with rets[22..23] at words 75..76, t5p_un at word 77 (0x134),
 * its record at words 81..83 (0x144). This build's: the record at words 75..77 (0x12C), over 1.35.0's rets[22], rets[23]
 * and t5p_un */
#define W135 81u
#define WNEW 75u
#define T5P_UN 77u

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
    bg_restart(&g);                             /* update_only (MENU > UPDATE MODE) */
    r = bg_boot(&g);
    CHECK(r == BG_SAFE, "reset from update mode within 30 s of a safe boot: %s (the count stays)", NAME[r]);

    /* #1775, as on the test rig: a build of this layout ran and left its record (not pending); 1.35.0 was installed over it
     * and ran (its TIMER5 profile counter t5p_un counting on this layout's `pending`), then this build was installed again
     * from 1.35.0 (1.35.0's commit clears its own record, not this one) */
    memset(noinit, 0, sizeof noinit);
    (void)bg_boot(AT(WNEW));
    bg_alive(AT(WNEW), BOOTGUARD_MS + 1u);
    bg_restart(AT(WNEW));                       /* the install of 1.35.0 */
    noinit[W135] = BOOTGUARD_MAGIC;             /* 1.35.0's own record (magic, failed, pending), cleared by its commit */
    noinit[T5P_UN] = 192585u;                   /* t5p_un++ in 1.35.0's TIMER5 */
    CHECK(old_boot(noinit[WNEW], noinit[WNEW + 1u], noinit[WNEW + 2u]) == BG_SAFE,
          "the unsealed guard (main.c before #1775) takes this for a failed boot: the rig's safe mode");
    r = bg_boot(AT(WNEW));
    CHECK(r == BG_NORMAL, "installed over 1.35.0 after an earlier run of this layout: %s", NAME[r]);
    CHECK(AT(WNEW)->failed == 0u, "no failed boot counted");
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
