/* SPDX-License-Identifier: GPL-3.0-only */
/* The boot guard (main.c fm1_cstart), kept apart so the host can test it (firmware/test/bootguard_test.c,
 * tools/bootguard_test.sh). Its record lives in .noinit (modular.c), which a warm reset keeps: the failed boots in a row,
 * and whether this boot is still in its first BOOTGUARD_MS. A boot that resets while still pending (a crash, a hang the
 * watchdog ends) counts as failed: one failed boot starts the next in safe mode, two in a row in update mode. A deliberate
 * restart (an update session's commit, the chip's boot mode) and update mode clear `pending` first (bg_restart), so they
 * never count.
 *
 * The record is sealed (#1775): its first word depends on the other two (bg_seal), and a record whose seal does not match
 * is not read, as after a power-on. Another firmware's .noinit has another layout: where this one keeps its record, that
 * one may keep a counter. 1.35.0's TIMER5 profile counter t5p_un lay on this build's `pending`, under a magic word left
 * there by an earlier run of this layout, and the first boot after installing over 1.35.0 came up in safe mode. With the
 * seal, a word the other firmware wrote over any field breaks it (each field's change moves the seal by a multiple of an
 * odd constant, never by 0 mod 2^32), and that boot starts normally. */
#pragma once
#include <stdint.h>

#define BOOTGUARD_MAGIC 0x42475244u    /* "BGRD": the seal of the record 0 failed, not pending */
#define BOOTGUARD_MS 30000u            /* a reset in the first 30 s of a boot counts as a failed boot */

typedef struct { uint32_t seal, failed, pending; } bootguard_t;
enum { BG_NORMAL, BG_SAFE, BG_UPDATE };

static inline uint32_t bg_seal(uint32_t failed, uint32_t pending)
{
    return BOOTGUARD_MAGIC ^ failed * 0x9E3779B1u ^ pending * 0x85EBCA77u;
}

static inline void bg_put(bootguard_t *g, uint32_t failed, uint32_t pending)
{
    g->failed = failed;
    g->pending = pending;
    g->seal = bg_seal(failed, pending);
}

/* first thing at boot: the record read (unsealed: none) and this boot marked pending. BG_SAFE after one failed boot,
 * BG_UPDATE after two in a row (the record cleared: update mode is not pending) */
static inline int bg_boot(bootguard_t *g)
{
    uint32_t failed = g->seal == bg_seal(g->failed, g->pending) ? g->failed + (g->pending != 0u) : 0u;
    if (failed >= 2u) {
        bg_put(g, 0, 0);
        return BG_UPDATE;
    }
    bg_put(g, failed, 1);
    return failed ? BG_SAFE : BG_NORMAL;
}

/* before a deliberate reset, and in update mode: this boot did not fail (a watchdog reset from here starts normally) */
static inline void bg_restart(bootguard_t *g)
{
    bg_put(g, g->failed, 0);
}

/* the main loop, from BOOTGUARD_MS on: this boot got through, the count starts again */
static inline void bg_alive(bootguard_t *g, uint32_t ms)
{
    if (ms > BOOTGUARD_MS && g->pending)
        bg_put(g, 0, 0);
}
