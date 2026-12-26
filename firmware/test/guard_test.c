// SPDX-License-Identifier: GPL-3.0-only
/* Host test of the overload guard's decision (firmware/src/ovl_guard.h, issue #458): which loads drop a part and how soon.
 * A half is 2,902 us; ISR times are given in us and fed in ticks (24 per us), as audio.c does.
 *   tools/guard_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include "../src/ovl_guard.h"

#define TPU 24u
#define HALF_US 2901u              /* audio.c: HALF_FRAMES * 1000000 / FS */
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* run `n` halves of `us` microseconds each (late when over a half); the halves at which a part was dropped */
static int run(ovl_guard_t *g, uint32_t n, uint32_t (*us)(uint32_t k), uint32_t *first)
{
    int sheds = 0;
    uint32_t k;
    for (k = 0; k < n; k++) {
        uint32_t t = us(k);
        if (ovl_guard_step(g, t * TPU, HALF_US * TPU, t > HALF_US)) {
            if (!sheds && first)
                *first = k;
            sheds++;
        }
    }
    return sheds;
}

/* a guard past the load's grace: the two rules */
static void later(ovl_guard_t *g) { ovl_guard_reset(g); g->grace = 0; }
/* a load's start: 0.4 s at 98 % with every eighth half late (the emulator's groovebox trios: up to 3,505 us), then 82 % */
static uint32_t start_spike(uint32_t k) { return k < 138u ? k % 8u ? 2650u : 3505u : 2380u; }
/* the same peaks, never ending */
static uint32_t spikes(uint32_t k) { return k % 8u ? 2450u : 3200u; }

static uint32_t steady_101(uint32_t k) { (void)k; return 2923; }            /* Poly-Mod Bell at four voices (#458) */
static uint32_t steady_96(uint32_t k) { (void)k; return 2790; }
static uint32_t steady_86(uint32_t k) { (void)k; return 2490; }             /* Io 4 Ensemble Pad at four parts (#461) */
static uint32_t steady_80(uint32_t k) { (void)k; return 2320; }
static uint32_t far_over(uint32_t k) { (void)k; return 4000; }              /* a render far over its half */
/* note starts: 80 % with one half at 110 % (late) every 1,000 halves (2.9 s); the first half after a load at 110 % too */
static uint32_t peaks(uint32_t k) { return k % 1000u == 0u ? 3200u : 2320u; }
/* the first render after a load (late), then a note start late 0.3 s later */
static uint32_t load_then_note(uint32_t k) { return k == 0u || k == 100u ? 3200u : 2320u; }
/* Poly-Mod Bell on five voices, four notes (#458, the rig): 80 %, every 32nd half up to 2,921 us, of those about one in
 * twelve late (once a second) */
static uint32_t idle_wake(uint32_t k) { return k % 32u ? 2320u : k % 384u ? 2890u : 2921u; }
/* a chord: four heavy halves in a row at 98 % (voices starting), then 84 % */
static uint32_t chord(uint32_t k) { return k >= 50u && k < 54u ? 2850u : 2440u; }
/* alternating heavy and light halves, the heavy one late: the mean is 85 %, but every other half crackles */
static uint32_t alt(uint32_t k) { return k & 1u ? 2930u : 2000u; }

int main(void)
{
    ovl_guard_t g;
    uint32_t first = 0;
    int n;

    later(&g);
    n = run(&g, 344, steady_101, &first);           /* one second */
    CHECK(n >= 1, "a steady 101 %% load must drop a part (dropped %d)", n);
    CHECK(first <= 4, "a late half every time drops within a few halves (first at half %u)", first);

    later(&g);
    n = run(&g, 344, steady_96, &first);
    CHECK(n >= 1 && first < 40, "a steady 96 %% load drops a part within 40 halves (dropped %d, first at %u)", n, first);

    later(&g);
    n = run(&g, 3440, steady_86, NULL);             /* ten seconds */
    CHECK(n == 0, "a steady 86 %% load plays on (dropped %d)", n);

    later(&g);
    n = run(&g, 3440, steady_80, NULL);
    CHECK(n == 0, "80 %% plays on (dropped %d)", n);

    later(&g);
    n = run(&g, 8, far_over, &first);
    CHECK(n == 4 && first == 1, "a render far over its half drops a part every second half (dropped %d in 8, first at %u)", n, first);

    later(&g);
    n = run(&g, 3440, peaks, NULL);
    CHECK(n == 0, "single late halves (note starts) drop nothing (dropped %d)", n);

    ovl_guard_reset(&g);
    n = run(&g, 344, load_then_note, NULL);
    CHECK(n == 0, "the load's first render and a late note start drop nothing (dropped %d)", n);

    later(&g);
    n = run(&g, 3440, idle_wake, &first);
    CHECK(n >= 1 && first < 800, "a late half once a second drops a part within 2 s (dropped %d, first at %u)", n, first);

    later(&g);
    n = run(&g, 344, chord, NULL);
    CHECK(n == 0, "a chord's four heavy halves at 98 %% drop nothing (dropped %d)", n);

    later(&g);
    n = run(&g, 344, alt, &first);
    CHECK(n >= 1 && first <= 6, "a late half every other half drops a part (dropped %d, first at %u)", n, first);

    /* after a drop the load falls: no second drop */
    {
        int k, sheds = 0;
        later(&g);
        for (k = 0; k < 3440; k++) {
            uint32_t t = sheds ? 2200u : 2923u;     /* a part less: 76 % */
            sheds += ovl_guard_step(&g, t * TPU, HALF_US * TPU, t > HALF_US);
        }
        CHECK(sheds == 1, "one drop, then the lighter load plays on (dropped %d)", sheds);
    }
    /* after a drop the load stays at 96 %: a second part goes, not at once */
    {
        int k, sheds = 0, at[4] = {0};
        later(&g);
        for (k = 0; k < 344 && sheds < 2; k++) {
            uint32_t t = sheds ? 2790u : 2923u;
            if (ovl_guard_step(&g, t * TPU, HALF_US * TPU, t > HALF_US))
                at[sheds++] = k;
        }
        CHECK(sheds == 2 && at[1] - at[0] >= 2, "a second drop comes later if the overload goes on (%d drops, at %d and %d)", sheds, at[0], at[1]);
    }

    /* the grace after a load */
    ovl_guard_reset(&g);
    n = run(&g, 3440, start_spike, NULL);
    CHECK(n == 0, "a load's start with late halves drops nothing (dropped %d)", n);
    ovl_guard_reset(&g);
    n = run(&g, 3440, spikes, &first);
    CHECK(n >= 1 && first >= OVL_GRACE && first < OVL_GRACE + 16u, "peaks that go on drop a part once the grace is over (dropped %d, first at %u)", n, first);
    ovl_guard_reset(&g);
    n = run(&g, 344, far_over, &first);
    CHECK(n >= 3 && first < 16, "a patch the FM-1 cannot play drops parts within the grace, in 50 ms (dropped %d, first at %u)", n, first);
    ovl_guard_reset(&g);
    n = run(&g, 3440, steady_96, &first);
    CHECK(n >= 1 && first >= OVL_GRACE && first < OVL_GRACE + 40u, "a steady 96 %% drops a part once the grace is over (dropped %d, first at %u)", n, first);

    ovl_guard_reset(&g);
    for (uint32_t i = 0; i < OVL_WARMUP; i++)
        CHECK(!ovl_guard_step(&g, 3100 * TPU, HALF_US * TPU, 1), "first idle checks shed at %u", i);
    CHECK(!ovl_guard_step(&g, 3000 * TPU, HALF_US * TPU, 1), "one late render after warmup");
    CHECK(ovl_guard_step(&g, 3000 * TPU, HALF_US * TPU, 1), "sustained misses escaped startup grace");
    ovl_guard_reset(&g);
    g.grace = 2;
    CHECK(!ovl_guard_step(&g, 3100 * TPU, HALF_US * TPU, 1), "single grace miss");
    CHECK(!ovl_guard_step(&g, 2200 * TPU, HALF_US * TPU, 0), "last half of grace");
    CHECK(!ovl_guard_step(&g, 3100 * TPU, HALF_US * TPU, 1), "grace miss leaked into playback");

    /* A burst at the end of a cool window must not immediately hand a part back. */
    later(&g);
    for (uint32_t i = 0; i < OVL_LATE_SPAN - 1; i++)
        CHECK(!ovl_recover(&g, 1900, HALF_US, 0), "early recovery at %u", i);
    CHECK(!ovl_recover(&g, 1900, HALF_US, 1), "recovery during a missed deadline");
    for (uint32_t i = 0; i < OVL_LATE_SPAN - 1; i++)
        CHECK(!ovl_recover(&g, 1900, HALF_US, 0), "early recovery after lateness at %u", i);
    CHECK(!ovl_recover(&g, 2600, HALF_US, 0), "recovery during a hot block");
    g.avg = 2300u << OVL_AVG_SHIFT;
    for (uint32_t i = 0; i < OVL_LATE_SPAN; i++)
        CHECK(!ovl_recover(&g, 1900, HALF_US, 0), "recovery at 79 percent");
    g.avg = 1900u << OVL_AVG_SHIFT;
    for (uint32_t i = 1; i <= 2 * OVL_LATE_SPAN; i++)
        CHECK(ovl_recover(&g, 1900, HALF_US, 0) == (i % OVL_LATE_SPAN == 0), "wrong recovery cadence at %u", i);

    printf(fails ? "guard_test: %d failed\n" : "guard_test: ok\n", fails);
    return fails ? 1 : 0;
}
