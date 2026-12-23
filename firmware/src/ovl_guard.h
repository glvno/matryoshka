/* SPDX-License-Identifier: GPL-3.0-only */
/* The overload guard's decision (audio.c, D-362, issue #458), kept apart from the ISR so the host can test it
 * (firmware/test/guard_test.c, tools/guard_test.sh). Fed once per half buffer with the ISR's time (the render plus the
 * key scan and USB nested in it, in ticks) and whether the half was late (the hardware began playing it before its render
 * ended); it says when a part should be dropped.
 *
 * Two rules, each for a different kind of overload:
 * - A load that stays high: the mean ISR time (an average that weights the last halves most, about the last 8, OVL_AVG
 *   shift 3) over OVL_AVG_PCT % of a half. Near 100 % the main loop (the panel, the LCD, the watchdog) gets nearly no
 *   time, and a little more makes every half late. A single heavy half (a note start) moves the mean by an eighth of
 *   its excess only.
 * - Halves that come out late, again and again: a second late half within OVL_LATE_SPAN halves (2 s) of the one before.
 *   A late half is heard (the hardware plays it before it is written, or the ISR misses a half and an old one plays
 *   again). A patch can sit under budget on average and still be late in one block of many: Oracle V's Poly-Mod Bell
 *   on five voices with four notes held ran about 80 % but every 32nd block (the idle fifth voice's check, D-360) up
 *   to 2,921 us, late about once a second (the test rig, issue #458). One late half alone (a note start) is a click,
 *   not a reason to drop a part. A render far over its half is late every time: a part goes every second half, as
 *   before. The first OVL_GRACE halves after a patch load do not count (its first render is the dearest).
 * After a drop the mean starts again below the limit and the late halves are forgotten, so the next part goes only if
 * the overload goes on. */
#pragma once
#include <stdint.h>

#define OVL_AVG_SHIFT 3u           /* the mean's weight: each half moves it by 1/8 of the difference */
#define OVL_AVG_PCT 90u            /* the mean's limit, % of a half */
#define OVL_LATE_SPAN 688u         /* two late halves this close (halves: 2 s) drop a part */
/* Nothing left to drop (ovl_guard_t none: eng_shed found no group with more than one part): the patch plays on, a late half
 * is a click, and only a load that goes on pauses it. A short burst (seven drums hit together, 25 ms over the mean's limit)
 * silenced such a patch until the next load. The pause gives the main loop its time back; it ends by itself (audio.c
 * ovl_poll), and a patch paused OVL_TRIES times within OVL_CLEAN halves of each other is too heavy: it stays muted */
#define OVL_LONG 344u              /* halves with the mean over OVL_AVG_PCT % (1 s) */
#define OVL_FULL 17u               /* ... or over a whole half (50 ms): the main loop gets no time at all */
#define OVL_CLEAN 3440u            /* halves without a pause that forget the pauses before (10 s) */
#define OVL_TRIES 4u
#define OVL_PAUSE_MS 300u          /* the first pause; each one after it twice as long: 4.5 s in all */
#define OVL_GRACE 2u               /* halves after a patch load whose lateness does not count */

typedef struct {
    uint32_t avg;                  /* the mean ISR time, ticks << OVL_AVG_SHIFT */
    uint16_t since;                /* halves since the last late one (OVL_LATE_SPAN: none that counts) */
    uint8_t grace;                 /* halves left whose lateness does not count */
    uint8_t none, tries;           /* nothing left to drop; the pauses since the last OVL_CLEAN halves of play */
    uint16_t over, full, clean;    /* halves in a row over the mean's limit, over a whole half; halves since the last pause */
} ovl_guard_t;

static inline void ovl_guard_reset(ovl_guard_t *g)
{
    g->avg = 0;
    g->since = OVL_LATE_SPAN;
    g->grace = OVL_GRACE;
    g->none = g->tries = 0;
    g->over = g->full = g->clean = 0;
}

/* the mean ISR time in ticks */
static inline uint32_t ovl_guard_mean(const ovl_guard_t *g) { return g->avg >> OVL_AVG_SHIFT; }

/* one half with nothing left to drop. 1: pause now (g->tries: for the how manieth time) */
static inline int ovl_guard_last(ovl_guard_t *g, uint32_t lim, uint32_t half)
{
    uint32_t mean = ovl_guard_mean(g);
    if (g->clean < OVL_CLEAN)
        g->clean++;
    else
        g->tries = 0;
    g->over = (uint16_t)(mean > lim ? g->over + 1u : 0u);
    g->full = (uint16_t)(mean > half ? g->full + 1u : 0u);
    if (g->over < OVL_LONG && g->full < OVL_FULL)
        return 0;
    g->over = g->full = g->clean = 0;
    g->avg = (lim - lim / 8u) << OVL_AVG_SHIFT;
    g->tries++;
    return 1;
}

/* one half: `ticks` its ISR time, `half` a half's length in ticks, `late` 1 when it was late. 1: drop a part now
 * (with none left: pause, ovl_guard_last). */
static inline int ovl_guard_step(ovl_guard_t *g, uint32_t ticks, uint32_t half, int late)
{
    uint32_t lim = half / 100u * OVL_AVG_PCT;
    int again = 0;
    g->avg = g->avg - (g->avg >> OVL_AVG_SHIFT) + ticks;
    if (g->none)
        return ovl_guard_last(g, lim, half);
    if (g->grace) {
        g->grace--;
        late = 0;
    }
    if (late) {
        again = g->since < OVL_LATE_SPAN;
        g->since = 0;
    } else if (g->since < OVL_LATE_SPAN) {
        g->since++;
    }
    if (again || ovl_guard_mean(g) > lim) {
        g->avg = (lim - lim / 8u) << OVL_AVG_SHIFT;   /* a fresh start below the limit: a part more only if it goes on */
        g->since = OVL_LATE_SPAN;
        return 1;
    }
    return 0;
}
