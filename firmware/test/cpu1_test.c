// SPDX-License-Identifier: GPL-3.0-only
/* Host test of the second core's give-up and bar (firmware/hal/fm1_cpu1.h, #271; the bar's record, #1702): a job refused or
 * late holds core 1 and bars it with the reason, the job on hand and the time; a second look keeps the first record; a
 * warm reset (the record kept, the rest of RAM cleared) starts on one core and keeps the first reason; power-off clears
 * it. The registers, the hold and the timer are this file's.
 *   tools/cpu1_test.sh */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static uint32_t con, clk, t4, holds;
#define FM1_CPU1_HOST_TEST 1
#define FM1_C1_CON con
#define FM1_C1_CLK clk
#define FM1_C1_T4 t4
#define FM1_C1_SYNC() ((void)0)
#define FM1_C1_SECTION(s)
static void fm1_core1_stop(void) { holds++; }
static volatile uint32_t fm1_ms, eng_halves;            /* (modular.c's, ahead of the header) */
uint32_t _c1_ustack[64], _c1_ustack_top[1], _c1_sstack_top[1];
void fm1_c1_entry(void) {}
#include "../hal/fm1_cpu1.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void job_a(uint32_t arg) { (void)arg; }
static void job_b(uint32_t arg) { (void)arg; }

/* core 1 started and answering, its mailbox idle; RAM other than .noinit as a boot leaves it */
static void started(void)
{
    fm1_c1_on = 1;
    fm1_c1_gave_up = 0;
    memset(&fm1_c1_mb, 0, sizeof fm1_c1_mb);
    holds = 0;
}

int main(void)
{
    uint32_t t0;
    memset(&fm1_c1_bar, 0xA5, sizeof fm1_c1_bar);   /* power-on: .noinit holds anything */
    CHECK(!fm1_cpu1_barred(), "barred at power-on");

    /* a job back in time: done, nothing barred */
    started();
    t0 = t4 = 1000u;
    CHECK(fm1_cpu1_run(job_a, 7u) == 1, "run refused");
    t4 += 24000u * 2u;
    CHECK(fm1_cpu1_poll(t0) == 0, "still working: not 0");
    fm1_c1_mb.done = fm1_c1_mb.job;                 /* (core 1 finished it) */
    CHECK(fm1_cpu1_poll(t0) == 1 && fm1_c1_on && !holds && !fm1_cpu1_barred() && !fm1_c1_gave_up, "a job back in time gave core 1 up");

    /* a render lane's job not back 8 ms after the hand-off: held, barred, why late, the job and the time kept */
    t0 = t4;
    fm1_ms = 61234u;
    eng_halves = 21100u;
    CHECK(fm1_cpu1_run(job_b, 3u) == 1, "run refused");
    t4 += 24000u * 8u + 1u;
    CHECK(fm1_cpu1_poll(t0) == -1, "late job not given up");
    CHECK(!fm1_c1_on && holds == 1u && fm1_c1_gave_up == FM1_C1_LATE, "on %u holds %u gave_up %u", fm1_c1_on, holds, fm1_c1_gave_up);
    CHECK(fm1_cpu1_barred() && fm1_c1_bar.why == FM1_C1_LATE, "why %u", fm1_c1_bar.why);
    CHECK(fm1_c1_bar.job == 2u && fm1_c1_bar.fn == (uint32_t)(uintptr_t)job_b && fm1_c1_bar.arg == 3u,
          "job %u fn %#x arg %u", fm1_c1_bar.job, fm1_c1_bar.fn, fm1_c1_bar.arg);
    CHECK(fm1_c1_bar.ms == 61234u && fm1_c1_bar.halves == 21100u, "ms %u halves %u", fm1_c1_bar.ms, fm1_c1_bar.halves);

    /* a later look (the self-test, the next lane job) neither hands work over nor writes the record again */
    fm1_ms = 70000u;
    fm1_c1_mb.bad = 1u;
    CHECK(fm1_cpu1_run(job_a, 9u) == 0 && fm1_cpu1_poll(t4) == -1 && fm1_cpu1_wait() == -1, "held core 1 took work");
    CHECK(fm1_c1_bar.why == FM1_C1_LATE && fm1_c1_bar.ms == 61234u && holds == 1u, "record rewritten: why %u ms %u", fm1_c1_bar.why, fm1_c1_bar.ms);

    /* a warm reset: .noinit kept, the rest cleared; the start holds core 1 and stays on one core, the first reason kept */
    fm1_c1_on = 0;
    fm1_c1_gave_up = 0;
    holds = 0;
    CHECK(fm1_cpu1_start() == -1 && !fm1_c1_on && fm1_c1_gave_up == FM1_C1_BARRED && holds == 1u, "warm reset started core 1");
    CHECK(fm1_cpu1_barred() && fm1_c1_bar.why == FM1_C1_LATE && fm1_c1_bar.ms == 61234u, "warm reset lost the reason");

    /* power-off clears it; then a job core 1 refuses (a wrong check word, DIAG page 113): why refused */
    memset(&fm1_c1_bar, 0, sizeof fm1_c1_bar);
    CHECK(!fm1_cpu1_barred(), "barred after power-off");
    started();
    fm1_ms = 812u;
    eng_halves = 280u;
    CHECK(fm1_cpu1_run_mischecked(job_a, 0xBEEFu) == 1, "mischecked run refused");
    fm1_c1_mb.bad = 1u;                             /* (core 1 counted it and ran nothing) */
    CHECK(fm1_cpu1_wait() == -1 && !fm1_c1_on && holds == 1u && fm1_c1_gave_up == FM1_C1_REFUSED, "refused job not given up");
    CHECK(fm1_cpu1_barred() && fm1_c1_bar.why == FM1_C1_REFUSED && fm1_c1_bar.job == 1u && fm1_c1_bar.arg == 0xBEEFu
          && fm1_c1_bar.fn == (uint32_t)(uintptr_t)job_a && fm1_c1_bar.ms == 812u && fm1_c1_bar.halves == 280u,
          "why %u job %u arg %#x ms %u halves %u", fm1_c1_bar.why, fm1_c1_bar.job, fm1_c1_bar.arg, fm1_c1_bar.ms, fm1_c1_bar.halves);

    /* main.c's own reasons (a wrong self-test answer, a crash beside it) go through the same record */
    memset(&fm1_c1_bar, 0, sizeof fm1_c1_bar);
    started();
    fm1_cpu1_hold();
    fm1_cpu1_bar(FM1_C1_WRONG);
    CHECK(fm1_cpu1_barred() && fm1_c1_bar.why == FM1_C1_WRONG && fm1_c1_gave_up == FM1_C1_WRONG && !fm1_c1_on, "wrong answer");
    (void)fm1_cpu1_stack_used;                      /* (core 1's stack mark: not this test's) */

    if (fails)
        printf("cpu1_test: %d failed\n", fails);
    else
        printf("cpu1_test: the give-up, the bar and its record (#271, #1702) ok\n");
    return fails != 0;
}
