/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The statechart spike's firmware interpreter: what panel.c's bind_edges / bind_knobs / bind_keys and the timing in effect
 * code (ring_poll, the clear's window, hl_poll's moment) would become if a layout were a chart (web/scripts/statechart).
 * The tables (SC_ROWS etc.) come from encode.ts. One call per event: every rule of the event whose region is in a `from`
 * state and whose guard holds in the configuration before the event takes its region to `to` and fires its effects (the
 * effect code stays C: sc_fire); then eventless rules until nothing changes; sc_poll turns time into timer events.
 * RAM: the configuration (a byte a region) and a start time per timer. Built for size with the app's flags
 * (tools/build.py) by web/scripts/statechart/size.sh; with -DSC_HOST it is a host program that replays events from
 * stdin and prints each configuration, for the differential test against the TypeScript model (sc-diff.ts). */
#include <stdint.h>

typedef struct { uint8_t region, to; uint16_t from, guard; uint8_t fx, exit; } sc_row_t;
typedef struct { uint8_t region; uint16_t states, ms, paused; uint8_t event; } sc_timer_t;
#include SC_TABLES

uint8_t sc_cfg[SC_NREG];                                /* the configuration */
static uint32_t sc_t0[SC_NTIMER];                       /* each timer's start (now - elapsed, paused time excluded), 0 off */
extern int sc_cond(uint32_t c);                         /* a data condition or setting (panel.c bind_if's kind) */
extern void sc_fire(uint32_t effect);                   /* an effect (panel.c's cases) */
extern void sc_exit(uint32_t exit);                     /* the gesture left the slice */

static int sc_guard(uint32_t at, const uint8_t *c)
{
    uint8_t st[16];
    uint32_t sp = 0, op;
    if (at == 0xFFFFu)
        return 1;
    while ((op = SC_GUARD[at++]) != 0u) {
        if (op & 0x80u) {                               /* In(region, states) */
            uint32_t m = SC_GUARD[at] | (uint32_t)SC_GUARD[at + 1u] << 8;
            at += 2u;
            st[sp++] = (uint8_t)(m >> c[op & 0x7Fu] & 1u);
        } else if (op & 0x40u)
            st[sp++] = (uint8_t)(sc_cond(op & 0x3Fu) != 0);
        else if (op == 0x23u) {                         /* a shared subexpression */
            st[sp++] = (uint8_t)sc_guard(SC_GUARD[at] | (uint32_t)SC_GUARD[at + 1u] << 8, c);
            at += 2u;
        } else if (op == 0x20u)
            st[sp - 1u] ^= 1u;
        else {                                          /* 0x21 and, 0x22 or */
            sp--;
            st[sp - 1u] = op == 0x21u ? st[sp - 1u] & st[sp] : st[sp - 1u] | st[sp];
        }
    }
    return st[0];
}

/* one macro-step's rules of event e against the configuration before it; 1 when a rule fired */
static int sc_rules(uint32_t e)
{
    uint8_t pre[SC_NREG];
    uint32_t i, f, fired = 0, done = 0;                 /* (done: the regions that took a rule: one each) */
    for (i = 0; i < SC_NREG; i++)
        pre[i] = sc_cfg[i];
    for (i = SC_FIRST[e]; i < SC_FIRST[e + 1u]; i++) {
        const sc_row_t *r = &SC_ROWS[i];
        if ((done >> r->region & 1u) || !(r->from >> pre[r->region] & 1u) || !sc_guard(r->guard, pre))
            continue;
        done |= 1u << r->region;
        fired = 1;
        if (r->to != 0xFFu)
            sc_cfg[r->region] = r->to;
        for (f = r->fx; SC_FX[f] != 0xFFu; f++)
            sc_fire(SC_FX[f]);
        if (r->exit)
            sc_exit(r->exit);
    }
    return (int)fired;
}

static void sc_timers(const uint8_t *pre, uint32_t now, int fired_timer)
{
    uint32_t i;
    for (i = 0; i < SC_NTIMER; i++) {
        const sc_timer_t *t = &SC_TIMERS[i];
        uint32_t was = t->states >> pre[t->region] & 1u, in = t->states >> sc_cfg[t->region] & 1u;
        if (in && (!was || fired_timer == (int)i))
            sc_t0[i] = now | 1u;
        else if (!in)
            sc_t0[i] = 0;
    }
}

/* event e (an index of the events' list) at time now */
void sc_event(uint32_t e, uint32_t now)
{
    uint8_t pre[SC_NREG];
    uint32_t i, n;
    int timer = -1;
    for (i = 0; i < SC_NREG; i++)
        pre[i] = sc_cfg[i];
    for (i = 0; i < SC_NTIMER; i++)
        if (SC_TIMERS[i].event == e)
            timer = (int)i;
    (void)sc_rules(e);
    for (n = 0; n < 16u && sc_rules(SC_ALWAYS); n++)
        ;
    sc_timers(pre, now, timer);
}

/* every pass: a timer at its end is its event; a paused one's start moves with the time (dt since the last poll) */
void sc_poll(uint32_t now, uint32_t dt)
{
    uint32_t i;
    for (i = 0; i < SC_NTIMER; i++) {
        const sc_timer_t *t = &SC_TIMERS[i];
        if (!sc_t0[i])
            continue;
        if (t->paused != 0xFFFFu && sc_guard(t->paused, sc_cfg))
            sc_t0[i] += dt;
        else if (now - (sc_t0[i] & ~1u) >= t->ms)
            sc_event(t->event, now);
    }
}

void sc_init(void)
{
    uint32_t i;
    for (i = 0; i < SC_NREG; i++)
        sc_cfg[i] = SC_INIT[i];
    for (i = 0; i < SC_NTIMER; i++)
        sc_t0[i] = 0;
}

#ifdef SC_HOST
#include <stdio.h>
static uint32_t conds;
int sc_cond(uint32_t c) { return (int)(conds >> c & 1u); }
void sc_fire(uint32_t e) { printf(" f%u", (unsigned)e); }
void sc_exit(uint32_t x) { printf(" x%u", (unsigned)x); }
/* stdin: "c CONDBITS" then lines of event indices (-1: reset); stdout: each event's effects and the configuration after */
int main(void)
{
    int e;
    uint32_t i;
    if (scanf(" c %u", &conds) != 1)
        return 2;
    sc_init();
    while (scanf("%d", &e) == 1) {
        if (e < 0) {
            sc_init();
            continue;
        }
        printf("e%d", e);
        sc_event((uint32_t)e, 0);
        printf(" :");
        for (i = 0; i < SC_NREG; i++)
            printf(" %u", (unsigned)sc_cfg[i]);
        printf("\n");
    }
    return 0;
}
#endif
