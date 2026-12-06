/* SPDX-License-Identifier: GPL-3.0-only
 * From X0X (github.com/charlesvestal/fm1-x0x, Charles Vestal, commit ca2d377), firmware/hal; after what Melodee (keremimo)
 * and Jangada (zednaked) found. Changed for Matryoshka (#271): the stacks are app.ld's (_c1_ustack.._c1_sstack_top, at
 * the bottom of core 0's main stack area, not .bss), the mark covers the whole user stack (FM1_C1_STACK_WORDS gone),
 * fm1_cpu1_halt is Melodee's safe hold (fm1_core1_stop.h: the bus traps masked while core 1 stops), the idle loop pauses between two looks at the mailbox (after Melodee), and the helpers after fm1_cpu1_wait (the
 * stack used, a job with a wrong check word for the fallback's test) are ours. */
/* The AC79's second core (docs/plans/2026-10-04-dual-core-and-clock.md), with what Melodee's
 * dual-core audio (github.com/keremimo/melodee, GPL-3.0) found on the device.
 *
 * Start (the AC79 SDK's EnableOtherCpu): core 1's interrupt bank off (0x1EEF300..), its entry
 * address into the word at 0x01C7FFF8, bit 3 of 0x10008 held while it starts, C1_CON (0x1EEE004)
 * bit 3 set (enabled) and bit 1 cleared (out of hold). It boots through the chip's ROM, which the
 * PC limits refuse, so they are open until it has reported in from fm1_c1_main. Hold is bit 1
 * set, then bit 3 cleared.
 *
 * Work: one job at a time, a function and an argument; core 0 hands it over (mb.job) and waits
 * for it (mb.done), single writer each way, csync around each (the cores share the caches).
 *
 * Units that cannot run it (fm1-x0x#10, measured by Jangada, github.com/zednaked/jangada): on some
 * FM-1s core 1 reads words that are not in RAM (0x00200000 where core 0 reads 0), idle now and then,
 * often under load. So core 1 runs only the next job, and only when its check word (the function,
 * the argument and the job's number, written before the job) matches; the jobs it finished stay in a
 * register (Melodee's, keremimo/melodee#21: a stale function read as the next job fails the check).
 * Anything else it counts (mb.bad) and leaves, and core 0 holds it at the first one (fm1_cpu1_wait):
 * one core from then on. The mailbox keeps each core's writes on cache lines of their own
 * (Jangada's layout).
 *
 * Flash: the waiting loop is in RAM (.c1_text), so an idle core 1 never fetches from the flash;
 * it works only for the audio interrupt, which waits for it before it returns, and core 0 turns
 * the flash off only with interrupts off. So the flash is never off under it. */
#pragma once
#include <stdint.h>
#ifndef FM1_CPU1_HOST_TEST                     /* firmware/test/cpu1_test.c gives its own (#1702) */
#include "fm1_core1_stop.h"
#define FM1_C1_CON (*(volatile uint32_t *)0x1EEE004u)
#define FM1_C1_CLK (*(volatile uint32_t *)0x00010008u)
#define FM1_C1_T4 (*(volatile uint32_t *)0x10804u)       /* TIMER4, 24 MHz */
#define FM1_C1_SYNC() __asm__ volatile("csync" ::: "memory")
#define FM1_C1_SECTION(s) __attribute__((section(s)))
#endif
#define FM1_C1_RELAX 16u                         /* idle core 1: 16 x 4 nops between two looks at its mailbox (Matryoshka;
                                                 * short: the render hands it jobs and waits for them) */

extern void fm1_c1_entry(void);
extern uint32_t _c1_ustack[], _c1_ustack_top[], _c1_sstack_top[];   /* app.ld */
#define FM1_C1_MARK 0x43314D4Bu                  /* "C1MK": how deep core 1's stack has gone */
typedef struct {
    volatile uint32_t job, arg;                 /* core 0: job + 1 hands fn(arg) over */
    void (*volatile fn)(uint32_t);
    volatile uint32_t check;                    /* FM1_C1_CHECK of fn, arg and job */
    uint32_t pad0[12];
    volatile uint32_t alive, done;              /* core 1: started; the last job it finished */
    volatile uint32_t bad, bad_job, bad_done, bad_fn;   /* jobs it would not run: how many, the last one */
    uint32_t pad1[10];
} fm1_c1_mb_t;
static fm1_c1_mb_t fm1_c1_mb __attribute__((aligned(64)));
volatile uint32_t fm1_c1_trace;                 /* breadcrumbs (fm1_cpu1.S, fm1_c1_main) */
static uint8_t fm1_c1_on;                       /* started and answering: core 0 may hand it work */
#define FM1_C1_CHECK(fn, arg, job) ((uint32_t)(uintptr_t)(fn) ^ (arg) ^ (job) * 0x9E3779B1u)
/* why core 0 gave core 1 up (fm1_c1_gave_up, the bar's why: #1702): it refused a job (a wrong check word), did not finish one
 * in 8 ms, was barred already at the start (a bar from before a warm reset: the bar keeps the first reason), answered the
 * self-test wrong (main.c c1_test), or core 0 crashed beside it (main.c fm1_fault) */
enum { FM1_C1_REFUSED = 1, FM1_C1_LATE, FM1_C1_BARRED, FM1_C1_WRONG, FM1_C1_CRASH };
static uint8_t fm1_c1_gave_up;                  /* an FM1_C1_*; 0 while it runs (or was never started) */
/* one core until power-off (after Melodee 1.0.2): set when core 1 is given up or core 0 crashes beside it;
 * .noinit survives a warm reset, power-off clears it. With it what was going on (#1702): the reason (an FM1_C1_*), the
 * job on hand (the mailbox's function and argument: bt_c1_job is a render lane's job, its argument the poly group or the
 * schedule's node; c1_job the self-test's), and when, in the boot that set it: fm1_ms and the audio halves rendered
 * (eng_halves; modular.c declares both ahead of this). DIAG page 115 reads it. Not inlined: fm1_cpu1_poll is, at every
 * lane hook. Not static: see fm1_crash (fm1_irq.h) */
#define FM1_C1_BAR_MAGIC 0x43314241u            /* "C1BA" */
struct { uint32_t magic, barred, why, fn, arg, ms, halves; } fm1_c1_bar FM1_C1_SECTION(".noinit");
static __attribute__((noinline)) void fm1_cpu1_bar(uint32_t why)
{
    fm1_c1_bar.why = why;
    fm1_c1_bar.fn = (uint32_t)(uintptr_t)fm1_c1_mb.fn;
    fm1_c1_bar.arg = fm1_c1_mb.arg;
    fm1_c1_bar.ms = fm1_ms;
    fm1_c1_bar.halves = eng_halves;
    fm1_c1_bar.magic = FM1_C1_BAR_MAGIC;
    fm1_c1_bar.barred = 1;
    fm1_c1_gave_up = (uint8_t)why;
}
static int fm1_cpu1_barred(void) { return fm1_c1_bar.magic == FM1_C1_BAR_MAGIC && fm1_c1_bar.barred == 1u; }

void fm1_c1_main(void);
void FM1_C1_SECTION(".c1_text") __attribute__((noreturn, used)) fm1_c1_main(void)
{
    /* its own guards, as Melodee sets them (its fm1_core1_main): a stack limit in core 1's EMU bank
     * (core 0's is at 0x1EEF0D0) over both its stacks less the lowest 256 bytes, and EMU_CON bit 2
     * and bits 16..20 off, bit 3 (the stack limit) on */
    uint32_t lo = (uint32_t)(uintptr_t)_c1_ustack + 256u, hi = (uint32_t)(uintptr_t)_c1_sstack_top - 1u;
    uint32_t done, last_bad = 0xFFFFFFFFu;
    *(volatile uint32_t *)0x1EEF2D8u = hi;
    *(volatile uint32_t *)0x1EEF2DCu = lo;
    *(volatile uint32_t *)0x1EEF2E0u = hi;
    *(volatile uint32_t *)0x1EEF2E4u = lo;
    *(volatile uint32_t *)0x1EEF2D0u = (*(volatile uint32_t *)0x1EEF2D0u & ~((1u << 2) | (0x1Fu << 16))) | (1u << 3);
    fm1_c1_trace = 0xC1000002;
    done = fm1_c1_mb.done;
    fm1_c1_mb.alive = 1;
    FM1_C1_SYNC();
    for (;;) {
        uint32_t j = fm1_c1_mb.job;
        FM1_C1_SYNC();
        if (j == done) {
            /* idle: a pause in registers before the next look (Melodee's fm1_aw_relax; #271): polling the mailbox
             * back to back slowed core 0's audio by 4-5 % on the test rig (the shared bus and caches) */
            uint32_t r;
            for (r = 0; r < FM1_C1_RELAX; r++)
                __asm__ volatile("nop\n\tnop\n\tnop\n\tnop" ::: "memory");
            continue;
        }
        if (j == done + 1u) {
            void (*fn)(uint32_t) = fm1_c1_mb.fn;
            uint32_t arg = fm1_c1_mb.arg;
            if (fn && fm1_c1_mb.check == FM1_C1_CHECK(fn, arg, j)) {
                fn(arg);                        /* the work itself runs from the flash */
                done = j;
                FM1_C1_SYNC();
                fm1_c1_mb.done = j;
                FM1_C1_SYNC();
                continue;
            }
            fm1_c1_mb.bad_fn = (uint32_t)(uintptr_t)fn;
        }
        if (j != last_bad) {                    /* each wrong value once (it stays until core 0 holds it) */
            last_bad = j;
            fm1_c1_mb.bad_job = j;
            fm1_c1_mb.bad_done = done;
            FM1_C1_SYNC();
            fm1_c1_mb.bad++;
            FM1_C1_SYNC();
        }
    }
}

/* hold core 1, registers only: also first thing at boot, before the RAM it may still be reading is
 * cleared (after a reset that did not hold it) */
static inline void fm1_cpu1_halt(void)
{
    fm1_core1_stop();
}

static void fm1_cpu1_hold(void)
{
    fm1_cpu1_halt();
    fm1_c1_on = 0;
}

/* 0 = core 1 runs and answered; else it is held again. The top of RAM must be writable
 * (fm1_guard_unlock_top) and the PC limits open (fm1_guard_pc_open): the caller's */
static int fm1_cpu1_start(void)
{
    uint32_t saved, t0, i;
    if (fm1_c1_on)
        return 0;
    fm1_cpu1_hold();
    if (fm1_cpu1_barred()) {
        fm1_c1_gave_up = FM1_C1_BARRED;
        return -1;
    }
    for (i = 0; _c1_ustack + i < _c1_ustack_top; i++)
        _c1_ustack[i] = FM1_C1_MARK;
    fm1_c1_mb.alive = 0;
    fm1_c1_trace = 0;
    fm1_c1_mb.done = fm1_c1_mb.job;
    fm1_c1_mb.fn = 0;
    FM1_C1_SYNC();
    for (i = 0; i < 32u; i++)                   /* its interrupt bank: all off (core 0's is at 0x1EEF100) */
        *(volatile uint32_t *)(0x1EEF300u + 4u * i) = 0;
    *(volatile uint32_t *)0x01C7FFF8u = (uint32_t)(uintptr_t)&fm1_c1_entry;
    saved = FM1_C1_CLK;
    FM1_C1_CLK = saved | 0x8u;
    FM1_C1_SYNC();
    FM1_C1_CON |= 0x8u;
    FM1_C1_CON &= ~0x2u;
    t0 = FM1_C1_T4;
    while (!fm1_c1_mb.alive && FM1_C1_T4 - t0 < 24000u * 20u)   /* 20 ms */
        FM1_C1_SYNC();
    FM1_C1_CLK = saved;
    if (!fm1_c1_mb.alive) {
        fm1_cpu1_hold();
        return -1;
    }
    fm1_c1_on = 1;
    return 0;
}

/* test only (tools/c1_race.sh, #271): ticks of TIMER4 to wait between writing a job and publishing its number, which
 * widens the window in which an interrupt can come between the two; 0 (always, outside that test) waits nothing */
static volatile uint32_t fm1_c1_race_ticks;

/* hand core 1 a job: 1 = it took it (fm1_cpu1_wait before touching what it works on) */
static inline int fm1_cpu1_run(void (*fn)(uint32_t), uint32_t arg)
{
    uint32_t job;
    if (!fm1_c1_on)
        return 0;
    job = fm1_c1_mb.job + 1u;
    fm1_c1_mb.fn = fn;
    fm1_c1_mb.arg = arg;
    fm1_c1_mb.check = FM1_C1_CHECK(fn, arg, job);
    if (fm1_c1_race_ticks) {
        uint32_t t = FM1_C1_T4;
        while (FM1_C1_T4 - t < fm1_c1_race_ticks)
            ;
    }
    FM1_C1_SYNC();
    fm1_c1_mb.job = job;
    FM1_C1_SYNC();
    return 1;
}

/* one look at the job handed over at t0 (#802: core 0 polls it while it waits for the second core's progress inside the
 * job): 1 = done; 0 = still working; -1 = it read a wrong job or has not finished 8 ms after the hand-off: core 1 is held
 * from now on (the caller does the rest of the work), or it was held already */
static inline int fm1_cpu1_poll(uint32_t t0)
{
    FM1_C1_SYNC();
    if (!fm1_c1_on)
        return -1;
    if (fm1_c1_mb.bad) {                        /* a unit that cannot run it: one core */
        fm1_cpu1_hold();
        fm1_cpu1_bar(FM1_C1_REFUSED);
        return -1;
    }
    if (fm1_c1_mb.done == fm1_c1_mb.job)
        return 1;
    if (FM1_C1_T4 - t0 > 24000u * 8u) {         /* 8 ms: far past any stretch (or it faulted) */
        fm1_cpu1_hold();
        fm1_cpu1_bar(FM1_C1_LATE);
        return -1;
    }
    return 0;
}

/* 0 = done; -1 = it read a wrong job or did not finish in time: core 1 is held from now on (the
 * caller does the work) */
static inline int fm1_cpu1_wait(void)
{
    uint32_t t0 = FM1_C1_T4;
    int rc;
    while (!(rc = fm1_cpu1_poll(t0)))
        ;
    return rc > 0 ? 0 : -1;
}

/* a word the two cores share while a job runs (#802: each lane's progress): its writer's stores before it are out first,
 * and its reader's loads after it come after it (csync; the cores share the caches) */
static inline void fm1_cpu1_put(volatile uint32_t *p, uint32_t x)
{
    FM1_C1_SYNC();
    *p = x;
    FM1_C1_SYNC();
}
static inline uint32_t fm1_cpu1_get(const volatile uint32_t *p)
{
    uint32_t x = *p;
    FM1_C1_SYNC();
    return x;
}

/* ---- Matryoshka's (#271) */

/* the bytes of core 1's user stack it has used since its start (the mark fm1_cpu1_start leaves) */
static uint32_t fm1_cpu1_stack_used(void)
{
    const uint32_t *p = _c1_ustack;
    while (p < _c1_ustack_top && *p == FM1_C1_MARK)
        p++;
    return (uint32_t)((uintptr_t)_c1_ustack_top - (uintptr_t)p);
}

/* a job handed over and not finished yet (the main loop's self-test, when the audio interrupt wants core 1: #271) */
static inline int fm1_cpu1_busy(void)
{
    FM1_C1_SYNC();
    return fm1_c1_on && fm1_c1_mb.done != fm1_c1_mb.job;
}

/* fm1_cpu1_run with a wrong check word (DIAG page 113: the fallback's test): core 1 must refuse the job, count it
 * (mb.bad) and run nothing; fm1_cpu1_wait then gives core 1 up */
static inline int fm1_cpu1_run_mischecked(void (*fn)(uint32_t), uint32_t arg)
{
    uint32_t job;
    if (!fm1_c1_on)
        return 0;
    job = fm1_c1_mb.job + 1u;
    fm1_c1_mb.fn = fn;
    fm1_c1_mb.arg = arg;
    fm1_c1_mb.check = ~FM1_C1_CHECK(fn, arg, job);
    FM1_C1_SYNC();
    fm1_c1_mb.job = job;
    FM1_C1_SYNC();
    return 1;
}
