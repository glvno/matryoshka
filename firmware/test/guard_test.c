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

static void later(ovl_guard_t *g) { ovl_guard_reset(g); g->grace = 0; }
/* nothing left to drop, as audio.c plays it: a request pauses for OVL_PAUSE_MS (103 halves of 2.9 ms) and plays on, more than
 * OVL_TRIES of them for good. Halves paused; *dead: the half it stayed muted at, 0 never */
static uint32_t alone(uint32_t n, uint32_t (*us)(uint32_t k), int *pauses, uint32_t *dead)
{
    ovl_guard_t g;
    uint32_t k, quiet = 0, off = 0;
    later(&g);
    *pauses = 0;
    *dead = 0;
    for (k = 0; k < n; k++) {
        uint32_t t = us(k);
        if (off) {
            off--;
            quiet++;
            continue;
        }
        if (!ovl_guard_step(&g, t * TPU, HALF_US * TPU, t > HALF_US))
            continue;
        if (!g.none) {
            g.none = 1;
            continue;
        }
        ++*pauses;
        if (g.tries > OVL_TRIES) {
            *dead = k;
            return quiet;
        }
        off = (OVL_PAUSE_MS << (g.tries - 1u)) * 1000u / HALF_US;
    }
    return quiet;
}
/* Scrounge on the rig (1.45, MODERN): seven drums hit together every second, one half late at 2,947 us, 13 at 96 %, 68 % else */
static uint32_t drums(uint32_t k) { uint32_t p = k % 344u; return p == 103u ? 2947u : p >= 100u && p < 114u ? 2790u : 1970u; }
/* 2 s at 104 %, then 70 %: a scene that passes */
static uint32_t passes(uint32_t k) { return k < 688u ? 3020u : 2030u; }
/* a burst of 0.6 s at 104 % every 15 s */
static uint32_t bursts(uint32_t k) { return k % 5160u < 206u ? 3020u : 2030u; }

int main(void)
{
    ovl_guard_t g;
    uint32_t first = 0;
    int n;

    ovl_guard_reset(&g);
    n = run(&g, 344, steady_101, &first);           /* one second */
    CHECK(n >= 1, "a steady 101 %% load must drop a part (dropped %d)", n);
    CHECK(first <= 4, "a late half every time drops within a few halves (first at half %u)", first);

    ovl_guard_reset(&g);
    n = run(&g, 344, steady_96, &first);
    CHECK(n >= 1 && first < 40, "a steady 96 %% load drops a part within 40 halves (dropped %d, first at %u)", n, first);

    ovl_guard_reset(&g);
    n = run(&g, 3440, steady_86, NULL);             /* ten seconds */
    CHECK(n == 0, "a steady 86 %% load plays on (dropped %d)", n);

    ovl_guard_reset(&g);
    n = run(&g, 3440, steady_80, NULL);
    CHECK(n == 0, "80 %% plays on (dropped %d)", n);

    ovl_guard_reset(&g);
    n = run(&g, 8, far_over, &first);
    CHECK(n == 3 && first == 3, "a render far over its half drops a part at the second half after the load's two (dropped %d in 8, first at %u)", n, first);

    ovl_guard_reset(&g);
    n = run(&g, 3440, peaks, NULL);
    CHECK(n == 0, "single late halves (note starts) drop nothing (dropped %d)", n);

    ovl_guard_reset(&g);
    n = run(&g, 344, load_then_note, NULL);
    CHECK(n == 0, "the load's first render and a late note start drop nothing (dropped %d)", n);

    ovl_guard_reset(&g);
    n = run(&g, 3440, idle_wake, &first);
    CHECK(n >= 1 && first < 800, "a late half once a second drops a part within 2 s (dropped %d, first at %u)", n, first);

    ovl_guard_reset(&g);
    n = run(&g, 344, chord, NULL);
    CHECK(n == 0, "a chord's four heavy halves at 98 %% drop nothing (dropped %d)", n);

    ovl_guard_reset(&g);
    n = run(&g, 344, alt, &first);
    CHECK(n >= 1 && first <= 6, "a late half every other half drops a part (dropped %d, first at %u)", n, first);

    /* after a drop the load falls: no second drop */
    {
        int k, sheds = 0;
        ovl_guard_reset(&g);
        for (k = 0; k < 3440; k++) {
            uint32_t t = sheds ? 2200u : 2923u;     /* a part less: 76 % */
            sheds += ovl_guard_step(&g, t * TPU, HALF_US * TPU, t > HALF_US);
        }
        CHECK(sheds == 1, "one drop, then the lighter load plays on (dropped %d)", sheds);
    }
    /* after a drop the load stays at 96 %: a second part goes, not at once */
    {
        int k, sheds = 0, at[4] = {0};
        ovl_guard_reset(&g);
        for (k = 0; k < 344 && sheds < 2; k++) {
            uint32_t t = sheds ? 2790u : 2923u;
            if (ovl_guard_step(&g, t * TPU, HALF_US * TPU, t > HALF_US))
                at[sheds++] = k;
        }
        CHECK(sheds == 2 && at[1] - at[0] >= 2, "a second drop comes later if the overload goes on (%d drops, at %d and %d)", sheds, at[0], at[1]);
    }

    /* nothing left to drop */
    {
        int p;
        uint32_t dead, quiet;
        later(&g);
        n = run(&g, 344, drums, &first);
        CHECK(n == 1 && first >= 100 && first < 114, "the drums' burst asks for a part (what muted Scrounge for good; asked %d times, first at %u)", n, first);
        quiet = alone(34400, drums, &p, &dead);
        CHECK(!p && !quiet && !dead, "with none to drop the burst plays on, 100 s long (paused %d times, muted at %u)", p, dead);
        quiet = alone(34400, steady_86, &p, &dead);
        CHECK(!p && !dead, "a steady 86 %% plays on (paused %d times)", p);
        quiet = alone(34400, passes, &p, &dead);
        CHECK(p >= 1 && !dead && quiet < 1100u, "2 s far over: paused, then it plays (paused %d times for %u halves, muted at %u)", p, quiet, dead);
        quiet = alone(344000, bursts, &p, &dead);
        CHECK(p >= 60 && !dead, "a short overload every 15 s pauses each time, never for good (paused %d times, muted at %u)", p, dead);
        quiet = alone(34400, steady_96, &p, &dead);
        CHECK(p == (int)OVL_TRIES + 1 && dead && dead < 3600u, "a steady 96 %% is muted after %u pauses, in 10 s (paused %d times, muted at %u)", OVL_TRIES, p, dead);
        quiet = alone(34400, far_over, &p, &dead);
        CHECK(p == (int)OVL_TRIES + 1 && dead && dead < 1800u, "a render far over its half is muted in 5 s (paused %d times, muted at %u)", p, dead);
    }

    printf(fails ? "guard_test: %d failed\n" : "guard_test: ok\n", fails);
    return fails ? 1 : 0;
}
