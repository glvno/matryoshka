/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MIDI clock in and transport in (D-452, #870, #596, firmware/src/clock_in.h) on the host: a stand-in host sends MIDI
 * clock, Start, Continue, Stop and Song Position at a tempo other than the FM-1's, as a looper does (Reel at a loop's
 * record-to-playback turn: the clock stalls, sends the missed ticks in a burst or not, then Stop / Start or Song Position
 * + Continue). The messages reach clock_in.h at the half buffer they arrive in, the engine renders half buffers as the
 * audio ISR does, and the test checks that the 808 Kit's first Steps track (with the patterns 1.25 gave it) steps on the host's
 * tick 6k after its Start, tick 0 being the first clock after it (the FM-1's own clock out counts the same,
 * clock_out.h), and after a Song Position n step n on the first clock after its Continue. Each step is judged where it
 * is heard: the clock follower (#1776) plays a tick when its clock is due, before it comes. A Song Position + Continue
 * must land every Steps track (its step, its song entry, its passes) where playing from the top puts it, in a pattern,
 * in songs, in every direction and at every rate. CLOCK IN and TRANSPORT IN work alone and together. Last, the steps'
 * timing from jittered, bunched (Bluetooth), ramping and jumping clock (jitter_suite).
 *   tools/clock_in_test.sh [--jitter | --before BASE] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../src/engine.c"
#include "pattern_cases.h"

#define HALF 128u
static struct {
    uint8_t clock_in, transport_in, clock_delay;
} cfg = {1, 1, 0};
#define CIN_DELAY_MAX 200u                          /* (ui.c's) */
static volatile uint32_t fm1_ms;
static uint8_t ui_dirty;
static void leds_play(void) {}
#define FM1_TICKS_PER_US 24u
static uint32_t test_ticks(void);                   /* (TIMER4 from the samples rendered, below) */
#define CIN_LOG_NOW() test_ticks()
#define CIN_ATOMIC(...) __VA_ARGS__                  /* (no interrupts here) */
#include "../src/clock_in.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

/* the host's messages, each at its sample; pos: where the host's playhead is once it is delivered (-9: as the messages say,
 * for a host whose playhead does not follow its own messages: a looper's relocation sent early, clocks that do not move it);
 * stamp: the time the FM-1 gives it (its arrival; a Bluetooth message's send time: jitter_suite) */
#define EVN 400000
static struct {
    double at, stamp;
    uint32_t pkt;
    int pos;
} ev[EVN];
static int ev_w, ev_r, ev_lost;
static double host_t;                               /* the host's time (samples) */
static double host_per;                             /* samples a tick */
static uint32_t host_clocks;                        /* clocks sent */
static void host_send_pos(uint32_t b, uint32_t d1, uint32_t d2, int pos)
{
    if (ev_w < EVN) {
        ev[ev_w].at = ev[ev_w].stamp = host_t;
        ev[ev_w].pkt = (b == 0xF2u ? 3u : 0xFu) | b << 8 | d1 << 16 | d2 << 24;
        ev[ev_w].pos = pos;
        ev_w++;
        host_clocks += b == 0xF8u;
    } else {
        ev_lost++;
    }
}
static void host_send(uint32_t b, uint32_t d1, uint32_t d2) { host_send_pos(b, d1, d2, -9); }
static void host_tempo(double bpm) { host_per = 60.0 * ENG_SR / (bpm * 24.0); }
static void host_ticks(int n)                       /* n ticks, one a period, the first now */
{
    int k;
    for (k = 0; k < n; k++) {
        host_send(0xF8u, 0, 0);
        host_t += host_per;
    }
}
static void host_wait_ms(double ms) { host_t += ms * ENG_SR / 1000.0; }

/* the FM-1: the host's tick count since its Start (-1 before the first: the next tick is tick 0), as delivered */
static uint64_t samples;
static uint32_t test_ticks(void) { return (uint32_t)(samples * 24000000u / ENG_SR); }
static int host_m = -1, host_run;
static int trk_mod, trk_len = 16;
static int last_pos = -1;
#define LOGN 16384
static int log_pos[LOGN], log_n;                    /* each step the track took, and when it is heard (samples) */
static double log_h[LOGN];
/* a half buffer rendered as the audio interrupt renders it: heard a half buffer after now (audio.c eng_clock_heard) */
#define HALF_T ((uint32_t)(HALF * 24000000ull / ENG_SR))
#ifdef BEFORE                                       /* (the firmware before #1776: no follower) */
#define RENDER(l, r) eng_render(l, r, HALF)
#define clk_in_rt(pkt, at) clk_in_rt(pkt)
#else
#define RENDER(l, r) (eng_clock_heard(test_ticks() + HALF_T), eng_render(l, r, HALF))
#endif
/* CLOCK IN DELAY's runs (tr_on): each step the track took, and each change of MIDI clock driving or the transport
 * running, with its sample from the run's start (tr_t0); kind 0 a step (v its position), 1 MIDI clock drives (v 0/1), 2
 * the transport runs (v 0/1) */
#define TRN 8192
typedef struct { uint64_t t; int kind, v; } tr_ev;
static tr_ev tr[TRN], tr0[TRN];                     /* (tr0: the run at 0 ms the delayed run is held against) */
static int tr_n, tr0_n, tr_on, tr_ext, tr_run;
static uint64_t tr_t0;
static void tr_add(int kind, int v)
{
    if (tr_on && tr_n < TRN) {
        tr[tr_n].t = samples - tr_t0;
        tr[tr_n].kind = kind;
        tr[tr_n].v = v;
        tr_n++;
    }
}
/* the host's playhead as its messages set it, each change at its message's time (samples): where each step heard is
 * judged (host_m_at) */
static double tl_at[EVN];
static int tl_m[EVN], tl_n;
static int host_m_at(double t)
{
    int lo = 0, hi = tl_n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (tl_at[mid] <= t)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo ? tl_m[lo - 1] : -1;
}
/* a message reaches the FM-1 at its own time `at` (samples, the USB poll's stamp: midi_queue.h midi_in_at), taken by the
 * drain at the half buffer it arrives in */
static void deliver(uint32_t pkt, int pos, double at)
{
    uint32_t b = (pkt >> 8) & 0xFFu;
    if (b == 0xFAu) {
        host_run = 1;
        host_m = -1;
    } else if (b == 0xFBu) {
        host_run = 1;
    } else if (b == 0xFCu) {
        host_run = 0;
    } else if (b == 0xF2u) {
        host_m = (int)(((pkt >> 16) & 0x7Fu) | ((pkt >> 24) & 0x7Fu) << 7) * 6 - 1;
    } else if (b == 0xF8u && host_run) {
        host_m++;
    }
    if (pos != -9)
        host_m = pos;
    if (tl_n < EVN) {
        tl_at[tl_n] = at;
        tl_m[tl_n++] = host_m;
    }
    clk_in_take(pkt, CIN_T((uint32_t)(uint64_t)(at * 24000000.0 / ENG_SR)));
}
static void sim_to(double t)
{
    static int32_t l[HALF], r[HALF];
    while ((double)samples < t) {
        fm1_ms = (uint32_t)(samples * 1000u / ENG_SR);
        while (ev_r < ev_w && ev[ev_r].at <= (double)samples)
            deliver(ev[ev_r].pkt, ev[ev_r].pos, ev[ev_r].stamp), ev_r++;
        clk_in_idle();
        RENDER(l, r);
        samples += HALF;
        {
            int p = eng_steps_pos((uint32_t)trk_mod);
            if (p != last_pos && p >= 0 && log_n < LOGN) {   /* (heard a half buffer after its block, at its tick) */
                log_h[log_n] = (double)samples + (E.tick_at > 0 ? E.tick_at : 0);
                log_pos[log_n] = p;
                log_n++;
            }
            if (p != last_pos && p >= 0)
                tr_add(0, p);
            last_pos = p;
            if (eng_clock_is_external() != tr_ext)
                tr_add(1, tr_ext = eng_clock_is_external());
            if (eng_transport_running() != tr_run)
                tr_add(2, tr_run = eng_transport_running());
        }
    }
}
static void sim_host(void) { sim_to(host_t); }

/* the steps taken since log entry `from`: how many were off the host's ticks, and the first one's error in ticks. A step
 * is judged against the host's tick nearest the time it is heard (the follower plays a tick before its clock comes). A
 * step up to two ticks past the host's last clock when the host sent nothing near its time (it stalled or went away) is
 * the follower running on before it knew (clock_in.h CIN_AHEAD): counted in ran_ahead, not off */
static int ran_ahead;
static int off_steps(int from, int *err)
{
    int i, bad = 0, span = 6 * trk_len;
    *err = 0;
    ran_ahead = 0;
    for (i = from; i < log_n; i++) {
        double h = log_h[i];
        int e = ((host_m_at(h + host_per / 2) - 6 * log_pos[i]) % span + span) % span;
        if (e >= span / 2)
            e -= span;
        if (e < 0 && e >= -2 && host_m_at(h + host_per * 1.5) == host_m_at(h - host_per / 2)) {
            ran_ahead++;
            continue;
        }
        if (e && !bad++)
            *err = e;
    }
    return bad;
}
static char what[200];
static void expect_in_step(const char *name, int from, int min_steps)
{
    int err, bad = off_steps(from, &err);
    snprintf(what, sizeof what, "%s: %d steps, %d off the host's ticks (the first by %d ticks)%s", name, log_n - from, bad, err,
             ran_ahead ? ", one past its last clock" : "");
    check(what, bad == 0 && ran_ahead <= 1 && log_n - from >= min_steps);
}
/* a case known to fail (Reel's loop point, #870: which sequence Reel sends is not known yet): "xfail" while it fails with
 * the error given, which does not count; "XPASS" when it passes, which does count, so the case is moved to expect_in_step */
static void expect_in_step_xfail(const char *name, int from, int min_steps, int known_err)
{
    int err, bad = off_steps(from, &err);
    int ok = bad == 0 && log_n - from >= min_steps;
    printf("%s %s: %d steps, %d off the host's ticks (the first by %d ticks; known: %d)\n", ok ? "XPASS" : "xfail", name,
           log_n - from, bad, err, known_err);
    if (ok)
        fails++;
    else if (err != known_err)
        check("  (an xfail case fails by another error than it is known for)", 0);
}

/* a fresh start: stopped, the clock let go, the 808 Kit at 120 bpm */
static void reset(void)
{
    host_send(0xFCu, 0, 0);
    host_wait_ms(1200);
    sim_host();
    check("  (stopped, MIDI clock let go)", !eng_transport_running() && !eng_clock_is_external());
}

/* factory patch `name` with the patterns and songs 1.25 gave it (pattern_cases.h PATTERNED_CASES) */
static int factory_load(const char *name)
{
    static uint8_t bin[4096];
    uint32_t k;
    for (k = 0; k < N_PATTERNED_CASES && strcmp(PATTERNED_CASES[k].name, name); k++)
        ;
    if (k == N_PATTERNED_CASES || PATTERNED_CASES[k].patch_len > sizeof bin)
        return -1;
    memcpy(bin, PATTERNED_CASES[k].patch, PATTERNED_CASES[k].patch_len);
    return eng_load(bin, PATTERNED_CASES[k].patch_len) ? -1 : 0;
}

/* the host plays: some clock first (Reel's Send clock), Start with the first tick, `ticks` ticks */
static int host_start(int preroll, int ticks)
{
    int from;
    host_ticks(preroll);
    sim_host();
    from = log_n;
    host_send(0xFAu, 0, 0);
    host_ticks(ticks);
    sim_host();
    return from;
}

/* (#596) every Steps track's state after a Song Position + Continue, against the same tick reached by playing from the
 * top: its step, visit, times round the pattern (from 0 at the start: the test sets it), passes, half ticks, song entry and
 * pattern, and the passes the entry has left (#1899: the song's, counted on the longest track). One MIDI clock a half
 * buffer, so both runs measure the same samples a tick */
#define FF_TRK 16
typedef struct { int32_t pos, visit, count, half, spos, pat, rep; uint32_t loop, pass; } ff_st;
static const int FF_AT[] = {1, 2, 3, 5, 7, 15, 16, 17, 31, 33, 63, 64, 65, 100, 127, 128, 129, 255, 256, 257, 1000, 4095,
                            4096, 9999, 16383};
#define FF_N ((int)(sizeof FF_AT / sizeof FF_AT[0]))
static void ff_get(ff_st *s)
{
    int k;
    for (k = 0; k < eng_steps_count() && k < FF_TRK; k++) {
        int mod = eng_steps_module((uint32_t)k);
        const inst_t *it = &inst_pool[E.node[mod].inst0];
        uint32_t t = E.node[mod].trk;
        s[k].pos = it->s.stp.pos;
        s[k].visit = it->s.stp.visit;
        s[k].count = it->s.stp.count;
        s[k].half = it->s.stp.half;
        s[k].spos = E.trk_spos[t];
        s[k].pat = E.trk_pat[t];
        s[k].loop = it->s.stp.loop;
        s[k].pass = it->s.stp.pass;
        s[k].rep = E.song ? song_rep : 0;
    }
}
static void ff_loops0(void)
{
    int k;
    for (k = 0; k < eng_steps_count(); k++)
        inst_pool[E.node[eng_steps_module((uint32_t)k)].inst0].s.stp.loop = 0;
}
static void ff_send(uint32_t b, uint32_t d1, uint32_t d2) { clk_in_rt((b == 0xF2u ? 3u : 0xFu) | b << 8 | d1 << 16 | d2 << 24, CIN_T(test_ticks())); }
static void ff_clock(void)
{
    static int32_t l[HALF], r[HALF];
    ff_send(0xF8u, 0, 0);
    fm1_ms = (uint32_t)(samples * 1000u / ENG_SR);
    clk_in_idle();
    RENDER(l, r);
    samples += HALF;
}
static void ff_landing(int i)                       /* Stop, then Song Position FF_AT[i] + Continue and its clock */
{
    ff_send(0xFCu, 0, 0);
    ff_clock();
    ff_clock();
    ff_loops0();
    ff_send(0xF2u, (uint32_t)FF_AT[i] & 0x7Fu, (uint32_t)FF_AT[i] >> 7);
    ff_send(0xFBu, 0, 0);
    ff_clock();
}
static void ff_suite(const char *name, int npos)   /* (the first npos of FF_AT) */
{
    static ff_st want[FF_N][FF_TRK], got[FF_TRK];
    int i, k, t, n = eng_steps_count() < FF_TRK ? eng_steps_count() : FF_TRK, bad = 0, bad_at = -1, bad_k = -1;
    ff_send(0xFCu, 0, 0);
    for (k = 0; k < 4; k++)
        ff_clock();
    ff_loops0();
    ff_send(0xFAu, 0, 0);
    ff_clock();                                     /* (tick 0) */
    for (t = 1, i = 0; i < npos; t++) {
        ff_clock();
        if (t == 6 * FF_AT[i])
            ff_get(want[i++]);
    }
    for (i = 0; i < npos; i++) {
        ff_landing(i);
        ff_get(got);
        for (k = 0; k < n; k++)
            if (memcmp(&got[k], &want[i][k], sizeof got[k]) && !bad++) {
                bad_at = i;
                bad_k = k;
            }
    }
    snprintf(what, sizeof what, "%s: Song Position + Continue lands the track where playing from the top puts it, at %d "
             "positions up to %d (%d off)", name, npos, FF_AT[npos - 1], bad);
    check(what, bad == 0 && n > 0);
    if (bad) {
        const ff_st *w = &want[bad_at][bad_k], *g = &got[bad_k];
        ff_landing(bad_at);
        ff_get(got);
        printf("      (the first at Song Position %d, track %d: pos %d / %d, visit %d / %d, count %d / %d, half %d / %d, entry %d / %d, "
               "pattern %d / %d, loop %u / %u, pass %u / %u: Song Position / from the top)\n", FF_AT[bad_at], bad_k, g->pos, w->pos,
               g->visit, w->visit, g->count, w->count, g->half, w->half, g->spos, w->spos, g->pat, w->pat, g->loop, w->loop, g->pass, w->pass);
    }
    ff_send(0xFCu, 0, 0);
    ff_clock();
}

/* the switch (#1899, the owner's rulings on #1899, Q3 and Q11): tracks 1 and 2 from the Start for `ticks` clock ticks, one
 * a tick; at tick ev_at, ev 1 chooses pattern 2, ev 2 cues the song's entry 1 (the SONG page's LFO). at[k] gets each tick
 * on which track k's pattern (what 0) or song entry (what 1) changed, up to 8; *n the counts */
static void sw_run(int ticks, int what, int ev, int ev_at, int at[2][8], int n[2])
{
    int was[2], t, k;
    ff_send(0xFCu, 0, 0);
    for (k = 0; k < 4; k++)
        ff_clock();
    ff_send(0xFAu, 0, 0);
    ff_clock();                                     /* (tick 0) */
    for (k = 0; k < 2; k++) {
        uint32_t mod = (uint32_t)eng_steps_module((uint32_t)k);
        was[k] = what ? eng_song_entry(mod) : eng_pattern_playing(mod);
        n[k] = 0;
    }
    for (t = 1; t <= ticks; t++) {
        if (t == ev_at && ev == 1)
            eng_pattern_set(1);
        else if (t == ev_at && ev == 2)
            (void)eng_song_cue(0);
        ff_clock();
        for (k = 0; k < 2; k++) {
            uint32_t mod = (uint32_t)eng_steps_module((uint32_t)k);
            int v = what ? eng_song_entry(mod) : eng_pattern_playing(mod);
            if (v != was[k] && n[k] < 8)
                at[k][n[k]++] = t;
            was[k] = v;
        }
    }
    ff_send(0xFCu, 0, 0);
    ff_clock();
}
static int sw_at_ticks(const int *at, int n, const int *want, int nw)
{
    return n == nw && !memcmp(at, want, (size_t)nw * sizeof *at);
}

/* (#1132, D-543) song s (0-based, the one playing) from the top: every track starts each entry on its first step (visit
 * 0, whatever the length of the entry before it), on the tick eng_song_ticks gives (the SONG page's PLAY start), or the
 * tick after when the entry's first step falls half a tick after it (after a step of 1/64) */
static void song_starts(const char *name, uint32_t s)
{
    int n = eng_steps_count() < FF_TRK ? eng_steps_count() : FF_TRK, len = eng_song_len(s), k, t, done = 0, bad = 0;
    int seen[FF_TRK], half[FF_TRK], b_k = -1, b_e = -1, b_t = -1, b_want = -1, b_visit = -1;
    ff_send(0xFCu, 0, 0);
    for (k = 0; k < 4; k++)
        ff_clock();
    ff_send(0xFAu, 0, 0);
    for (k = 0; k < n; k++)
        seen[k] = half[k] = 0;
    for (t = 0; t < 100000 && done < n; t++) {
        ff_clock();                                 /* (tick t) */
        for (done = k = 0; k < n; k++) {
            int mod = eng_steps_module((uint32_t)k);
            const inst_t *it = &inst_pool[E.node[mod].inst0];
            int e = E.trk_spos[E.node[mod].trk];
            if (seen[k] < len && e == seen[k]) {
                int want = eng_song_ticks(s, (uint32_t)e);
                if ((it->s.stp.visit != 0 || !(t == want || (t == want + 1 && half[k] > 0))) && !bad++) {
                    b_k = k;
                    b_e = e;
                    b_t = t;
                    b_want = want;
                    b_visit = it->s.stp.visit;
                }
                seen[k]++;
            }
            half[k] = it->s.stp.half;
            done += seen[k] >= len;
        }
    }
    snprintf(what, sizeof what, "%s: every track starts each song entry on its first step, on the tick of eng_song_ticks "
             "(%d off)", name, bad);
    check(what, bad == 0 && done == n && n > 0 && len > 1);
    if (bad)
        printf("      (the first: track %d, entry %d at tick %d (eng_song_ticks %d), on visit %d)\n", b_k, b_e, b_t, b_want, b_visit);
    ff_send(0xFCu, 0, 0);
    ff_clock();
}

/* ---- CLOCK IN DELAY (#870): the FM-1 acts on MIDI clock and transport that many ms later */

/* a run from a fresh start, traced (tr): the host at `bpm` with clock before its Start, four bars, an 800 ms stall and
 * on, an 800 ms stall and the missed clocks in a burst (`gap_ms` apart, 0 at once), a Start while running 10 clocks short
 * of a bar line, Stop, Song Position 20 + Continue, Song Position 8 + Continue while running, the host gone 3 s while
 * the transport runs, Stop, clock while stopped. CLOCK IN DELAY at `ms`, from the middle on (messages waiting) at `ms2`
 * when that is not -1. The trace starts on a half buffer, so two runs meet the same half buffers */
static uint32_t sc_clocks, sc_ticks;                /* the clocks the host sent in the run, the clocks the engine took */
static void scenario_run(int ms, int ms2, double bpm, double gap_ms)
{
    uint32_t c0, k0;
    int n, k;
    cfg.clock_delay = 0;
    reset();
    host_t = (double)samples;
    tr_n = 0;
    tr_on = 1;
    tr_t0 = samples;
    tr_ext = eng_clock_is_external();
    tr_run = eng_transport_running();
    cfg.clock_delay = (uint8_t)ms;
    c0 = host_clocks;
    k0 = clk_ticks;
    host_tempo(bpm);
    host_ticks(24);
    host_send(0xFAu, 0, 0);
    host_ticks(96 * 4);
    host_wait_ms(800);
    host_ticks(96 * 2);
    host_wait_ms(800);
    n = (int)(0.8 * ENG_SR / host_per);
    for (k = 0; k < n; k++) {
        host_send(0xF8u, 0, 0);
        host_t += gap_ms * ENG_SR / 1000.0;
    }
    host_t += host_per;
    host_ticks(96 * 2 - n);
    if (ms2 >= 0) {
        sim_host();
        cfg.clock_delay = (uint8_t)ms2;
    }
    host_ticks(96 - 10);
    host_send(0xFAu, 0, 0);
    host_ticks(96 * 2);
    host_send(0xFCu, 0, 0);
    host_wait_ms(1500);
    host_send(0xF2u, 20, 0);
    host_send(0xFBu, 0, 0);
    host_t += host_per;
    host_ticks(96 * 2);
    host_send(0xF2u, 8, 0);
    host_send(0xFBu, 0, 0);
    host_ticks(96 * 2);
    host_wait_ms(3000);
    host_send(0xFCu, 0, 0);
    host_wait_ms(300);
    host_ticks(48);
    host_wait_ms(1000);
    sim_host();
    tr_on = 0;
    sc_clocks = host_clocks - c0;
    sc_ticks = clk_ticks - k0;
    host_tempo(90);
    cfg.clock_delay = 0;
}
static void trace_keep(void)
{
    memcpy(tr0, tr, sizeof tr);
    tr0_n = tr_n;
}
/* the run just made against the one kept: the same steps and changes, each `ms` later (within a half buffer, which
 * the engine steps on, and a millisecond), on average within a millisecond */
static void trace_shifted(const char *name, int ms)
{
    double d = ms * ENG_SR / 1000.0, sum = 0, worst = 0, ms1 = ENG_SR / 1000.0;
    int i, steps = 0, first = -1;
    for (i = 0; i < tr_n && i < tr0_n; i++) {
        double dt = (double)tr[i].t - (double)tr0[i].t - d;
        if (tr[i].kind != tr0[i].kind || tr[i].v != tr0[i].v) {
            first = i;
            break;
        }
        if ((dt < 0 ? -dt : dt) > (worst < 0 ? -worst : worst))
            worst = dt;
        if (!tr[i].kind) {
            sum += dt;
            steps++;
        }
    }
    sum = steps ? sum / steps : 0;
    snprintf(what, sizeof what, "%s: the same %d steps and changes as at 0 ms (%d), %d ms later: on average %+.2f ms off, "
             "at most %+.2f ms", name, tr_n, tr0_n, ms, sum / ms1, worst / ms1);
    check(what, first < 0 && tr_n == tr0_n && steps > 150 && (sum < 0 ? -sum : sum) <= ms1
          && (worst < 0 ? -worst : worst) <= HALF + ms1);
    if (first >= 0)
        printf("      (the first difference: entry %d, kind %d value %d at %.1f ms, at 0 ms kind %d value %d at %.1f ms)\n", first,
               tr[first].kind, tr[first].v, tr[first].t / ms1, tr0[first].kind, tr0[first].v, tr0[first].t / ms1);
}

/* the queue alone, sample by sample (the device drains between renders, many times a half buffer): each message reaches
 * the engine at its arrival plus the delay; a clock of a burst within a millisecond of its run's first at most a
 * millisecond early. Clocks count in clk_ticks, Start and Continue in top_gen, Stop clears transport_on, Song Position
 * sets midi_spp */
static void release_times(int ms)
{
    enum { M = 80 };
    double at[M], d = ms * ENG_SR / 1000.0, worst_late = 0, worst_early = 0;
    uint32_t pkt[M];
    int n = 0, sent = 0, got = 0, k, bad = 0;
    uint64_t s, end;
    uint32_t ck, tg;
    uint16_t spp;
    uint8_t ton;
    reset();
    cfg.clock_delay = (uint8_t)ms;
    {   /* Start, 30 clocks at 90 bpm (each 0..0.3 ms late), Song Position 37 + Continue together, 10 clocks, a TRS-rate burst
         * of 8 clocks 0.32 ms apart, 5 clocks, Stop */
        double t = (double)samples + 7.3, per = 60.0 * ENG_SR / (90 * 24.0);
        pkt[n] = 0x0Fu | 0xFAu << 8, at[n++] = t;
        for (k = 0; k < 30; k++)
            pkt[n] = 0x0Fu | 0xF8u << 8, at[n++] = t += per + (k * 7 % 13) * 0.025 * ENG_SR / 1000.0;
        pkt[n] = 3u | 0xF2u << 8 | 37u << 16, at[n++] = t += per / 2;
        pkt[n] = 0x0Fu | 0xFBu << 8, at[n++] = t;
        for (k = 0; k < 10; k++)
            pkt[n] = 0x0Fu | 0xF8u << 8, at[n++] = t += per;
        for (k = 0; k < 8; k++)
            pkt[n] = 0x0Fu | 0xF8u << 8, at[n++] = t += 0.32 * ENG_SR / 1000.0;
        for (k = 0; k < 5; k++)
            pkt[n] = 0x0Fu | 0xF8u << 8, at[n++] = t += per;
        pkt[n] = 0x0Fu | 0xFCu << 8, at[n++] = t += per;
        end = (uint64_t)(t + d) + 4410u;
    }
    ck = clk_ticks;
    tg = top_gen;
    ton = transport_on;
    spp = midi_spp = 0;                             /* (an earlier run left Song Position 37) */
    for (s = samples; s < end; s++) {
        samples = s;
        fm1_ms = (uint32_t)(samples * 1000u / ENG_SR);
        while (sent < n && at[sent] <= (double)s) {
            clk_in_take(pkt[sent], CIN_T((uint32_t)(uint64_t)(at[sent] * 24000000.0 / ENG_SR)));
            sent++;
        }
        clk_in_idle();
        for (;;) {                                  /* what reached the engine at this sample, in order */
            uint32_t b;
            double err;
            int seen;
            if (got >= sent)
                break;
            b = (pkt[got] >> 8) & 0xFFu;
            seen = b == 0xF8u ? clk_ticks != ck : b == 0xFAu || b == 0xFBu ? top_gen != tg : b == 0xFCu ? ton && !transport_on
                 : midi_spp != spp;
            if (!seen)
                break;
            if (b == 0xF8u)
                ck++;
            else if (b == 0xFAu || b == 0xFBu)
                tg++;
            else if (b == 0xF2u)
                spp = midi_spp;
            err = ((double)s - (at[got] + d)) / (ENG_SR / 1000.0);   /* ms */
            worst_late = err > worst_late ? err : worst_late;
            worst_early = err < worst_early ? err : worst_early;
            if (err > 0.05 || err < (b == 0xF8u ? -1.05 : -0.05)) {   /* (CIN_T's unit: 43 us) */
                printf("      (message %d, status %02X, %+.3f ms)\n", got, b, err);
                bad++;
            }
            got++;
        }
        ton = transport_on;
    }
    snprintf(what, sizeof what, "%d ms: each of %d messages (clock, Start, Song Position + Continue, a burst, Stop) reaches the engine "
             "%d ms after it came, %+.3f .. %+.3f ms (%d off)", ms, n, ms, worst_early, worst_late, bad);
    check(what, got == n && sent == n && bad == 0 && clk_ticks == ck && cin_dq_r == cin_dq_w);
    {   /* an entry due further ahead than the longest delay: TIMER4 wrapped while nothing drained (an update session) */
        uint32_t now = test_ticks();
        clk_in_take(0x0Fu | 0xF8u << 8, CIN_T(now - 24000u * 300u));
        clk_in_take(0x0Fu | 0xF8u << 8, CIN_T(now + 24000u * 1500u));
        clk_in_idle();
        check("  a message stamped far in the past or more than the longest delay ahead (TIMER4 wrapped) goes at once",
              clk_ticks == ck + 2u && cin_dq_r == cin_dq_w);
    }
    cfg.clock_delay = 0;
    host_t = (double)samples;
}

static int trace_last_step(const tr_ev *t, int n)
{
    while (n-- > 0)
        if (!t[n].kind)
            return t[n].v;
    return -1;
}
/* the run just made ends as the one kept: its last step, and the same changes of MIDI clock driving and the transport */
static int trace_same_end(void)
{
    int i = 0, j = 0;
    for (;;) {
        while (i < tr_n && !tr[i].kind)
            i++;
        while (j < tr0_n && !tr0[j].kind)
            j++;
        if (i == tr_n || j == tr0_n)
            break;
        if (tr[i].kind != tr0[j].kind || tr[i].v != tr0[j].v)
            return 0;
        i++;
        j++;
    }
    return i == tr_n && j == tr0_n && trace_last_step(tr, tr_n) == trace_last_step(tr0, tr0_n) && trace_last_step(tr, tr_n) >= 0;
}
static void delay_suite(void)
{
    check("CLOCK IN DELAY at 0 ms: every case above took the direct path, the queue never used", cin_dq_most == 0u && !cin_dq_early);
    release_times(70);
    release_times(200);
    release_times(1);

    scenario_run(0, -1, 90, 1);
    trace_keep();
    snprintf(what, sizeof what, "the host's run at 0 ms: %d steps and changes, every clock taken (%u of %u)", tr0_n, sc_ticks, sc_clocks);
    check(what, tr0_n > 200 && sc_ticks == sc_clocks);
    cin_dq_most = 0;
    scenario_run(70, -1, 90, 1);
    trace_shifted("70 ms at 90 bpm (steady, stalls, a burst a ms apart, Start while running, Song Position + Continue, "
                  "the host gone, clock while stopped)", 70);
    snprintf(what, sizeof what, "  every clock taken (%u of %u), none early, at most %u entries waiting", sc_ticks, sc_clocks, cin_dq_most);
    check(what, sc_ticks == sc_clocks && !cin_dq_early && cin_dq_r == cin_dq_w);
    scenario_run(200, -1, 90, 1);
    trace_shifted("200 ms at 90 bpm", 200);

    scenario_run(0, -1, 300, 0);
    trace_keep();
    cin_dq_most = 0;
    scenario_run(200, -1, 300, 0);
    trace_shifted("200 ms at 300 bpm (the missed clocks at once)", 200);
    snprintf(what, sizeof what, "  the queue never full: at most %u of %u entries, none early, every clock taken (%u of %u)", cin_dq_most,
             CIN_DQ_N, sc_ticks, sc_clocks);
    check(what, cin_dq_most < CIN_DQ_N && !cin_dq_early && sc_ticks == sc_clocks);
    {   /* the missed clocks a millisecond apart at 300 bpm and 200 ms: more than the queue holds; the newest run takes the
         * rest (they go a little early), none is lost, and the tracks end where they end at 0 ms */
        scenario_run(0, -1, 300, 1);
        trace_keep();
        scenario_run(200, -1, 300, 1);
        snprintf(what, sizeof what, "200 ms at 300 bpm, a burst of 96 clocks a ms apart: every clock taken (%u of %u), none let go "
                 "early, the same last step (%d, at 0 ms %d) and changes of clock and transport", sc_ticks, sc_clocks,
                 trace_last_step(tr, tr_n), trace_last_step(tr0, tr0_n));
        check(what, sc_ticks == sc_clocks && !cin_dq_early && trace_same_end());
    }

    {   /* the delay changed while messages wait: it applies to what comes after; nothing lost or doubled, the track ends
         * where it ends at 0 ms */
        static const int CH[][2] = {{70, 0}, {70, 200}, {200, 30}, {0, 70}};
        int i;
        scenario_run(0, -1, 90, 1);
        trace_keep();
        for (i = 0; i < 4; i++) {
            scenario_run(CH[i][0], CH[i][1], 90, 1);
            snprintf(what, sizeof what, "the delay from %d to %d ms mid-run: every clock taken once (%u of %u), in order, the same last "
                     "step (%d, at 0 ms %d) and changes of clock and transport", CH[i][0], CH[i][1], sc_ticks, sc_clocks,
                     trace_last_step(tr, tr_n), trace_last_step(tr0, tr0_n));
            check(what, sc_ticks == sc_clocks && cin_dq_r == cin_dq_w && !cin_dq_early && trace_same_end());
        }
    }
}

/* ---- jittered and bunched clock (#1776): the steps' timing against the host's, after the scenarios of Optimist's
 * tests/clock_sync_test.c (w0ts/optimist, GPL-3.0-only, at commit 1ef9080). The host plays a two-beat preroll, Start
 * just before its downbeat clock, then `beats` beats; its tempo b0 changes to b1 from beat `at` over `ramp` beats (0: a
 * jump). Its clocks reach the FM-1 as a source carries them:
 *   USB  the host's own jitter (0 .. jit ms late), its 1 ms frames, the FM-1's 0.5 ms poll (the stamp: the poll)
 *   TRS  0.32 ms a byte, the 0.5 ms poll
 *   BLE  each clock stamped with the central's millisecond (its offset to ours arbitrary), held 0 .. `extra` ms by the
 *        central (its own bunching: the #594 spike measured 17 ms standard deviation), then sent at the next connection
 *        event (every `jit` ms), 1 in `resend` of them an event later (a packet the FM-1 did not acknowledge); in order.
 *        The FM-1 gives each its send time (midi_ble_time.h ble_in_time; before #1776: D-1391's hold, midi_ble_space.h)
 * Each step heard (a half buffer after its block, at its tick's sample) against its host clock's time: as the host meant
 * it (ideal) and as it came (arrival). Built with -DBEFORE against the firmware before #1776, the same cases print the
 * old timing (tools/clock_in_test.sh --before BASE). */
#ifdef BEFORE
#include "../src/midi_ble_space.h"
#else
#include "../src/midi_ble_time.h"
#endif
static uint64_t jrnd = 88172645463325252ull;
static double jr(void)                              /* uniform 0 .. 1 */
{
    jrnd ^= jrnd << 13;
    jrnd ^= jrnd >> 7;
    jrnd ^= jrnd << 17;
    return (double)(jrnd % 1000000u) / 1000000.0;
}
/* how the host starts: JS_DOWN Start just before its downbeat clock, after a two-beat preroll of clock (the default);
 * JS_COLD the same with no clock before it (the rig's senders, build/release-1.41.0/prep: Start and the first clock at
 * once); JS_EARLY Start a tick before the downbeat clock, after the preroll (as hosts send it, Optimist's clock_sync.c) */
enum { JS_DOWN, JS_COLD, JS_EARLY };
typedef struct {
    const char *name;
    int src;                                        /* 1 USB, 2 TRS, 3 BLE */
    double b0, b1, at, ramp, jit, extra;
    int resend, beats;
    double lim_mean, lim_sd, lim_max;               /* (vs ideal, ms, from the second beat on) */
    int drop;                                       /* the host's clock `drop` after its Start never comes (a TRS byte lost) */
    double spike;                                   /* .. or comes this many ms late (a late USB frame) */
    int start;                                      /* JS_DOWN, JS_COLD, JS_EARLY (below) */
    double lim_first;                               /* the first step after Start: within this of ideal, ms (0: not judged) */
} jcase;
#define JT 6000
static double jt_id[JT], jt_ar[JT];                 /* each host clock's ideal time, arrival (samples) */
static void jitter_case(const jcase *c)
{
    const double ms = ENG_SR / 1000.0;
    int nt = 48 + c->beats * 24, down = 48, k, from, n = 0, first = 1;
    double t, sum = 0, sum2 = 0, mn = 1e9, mx = -1e9, ar_sum = 0, e_first = 0, isd = 0, last = 0, imean = 0;
    uint32_t off = 3000u;                           /* (the central's clock: ours + 3 s) */
#ifdef BEFORE
    struct bsp sp;
    memset(&sp, 0, sizeof sp);
#else
    struct bin b;
    memset(&b, 0, sizeof b);
#endif
    reset();
    t = (double)samples + 1000.0;
    (void)last;
    for (k = 0; k < nt && k < JT; k++) {            /* the host's clocks: ideal, then as they come */
        double beat = (k - down) / 24.0, f = beat < c->at ? 0 : c->ramp <= 0 ? 1 : (beat - c->at) / c->ramp;
        double bpm = c->b0 + (c->b1 - c->b0) * (f > 1 ? 1 : f), a;
        jt_id[k] = t;
        if (c->src == 1)
            a = ceil((t + jr() * c->jit * ms) / ms) * ms;
        else if (c->src == 2)
            a = t + 0.32 * ms;
        else {
            a = t + jr() * c->extra * ms;
            a = ceil(a / (c->jit * ms)) * (c->jit * ms) + (c->resend && jr() * c->resend < 1.0 ? c->jit * ms : 0);
        }
        if (c->src != 3)
            a = ceil(a / (0.5 * ms)) * (0.5 * ms);  /* (the poll) */
        jt_ar[k] = (k && a < jt_ar[k - 1] ? jt_ar[k - 1] : a) + (c->spike && k == down + 200 ? c->spike * ms : 0);
        t += 60.0 * ENG_SR / (bpm * 24.0);
    }
    for (k = 1; k < nt; k++) {                      /* (the arrivals' spacing: their standard deviation) */
        double d = (jt_ar[k] - jt_ar[k - 1]) / ms;
        imean += d;
        isd += d * d;
    }
    imean /= nt - 1;
    isd = sqrt(isd / (nt - 1) - imean * imean);
    for (k = 0; k < nt && ev_w + 3 < EVN; k++) {
        double st = jt_ar[k];
        int j;
        if (c->start == JS_COLD && k < down)
            continue;                               /* (no clock before the Start) */
        if (c->src == 3) {                          /* (Bluetooth: one packet a connection event, its newest stamp) */
            uint16_t ts = (uint16_t)(((uint32_t)floor(jt_id[k] / ms) + off) & 0x1FFFu), lt = ts;
            (void)lt;
            for (j = k + 1; j < nt && jt_ar[j] == jt_ar[k]; j++)
                lt = (uint16_t)(((uint32_t)floor(jt_id[j] / ms) + off) & 0x1FFFu);
#ifdef BEFORE
            st = (double)((uint32_t)floor(jt_ar[k] / ms) + bsp_delay(&sp, ts, (uint32_t)floor(jt_ar[k] / ms))) * ms;
            if (st < last)
                st = last;
            last = st;
#else
            {
                uint32_t now = (uint32_t)(uint64_t)(jt_ar[k] * 24000000.0 / ENG_SR);
                st = jt_ar[k] - (double)(now - ble_in_time(&b, ts, lt, now)) * ENG_SR / 24000000.0;
            }
#endif
        }
        for (j = 0; j < 3; j++) {                   /* Start before the clock (j 0) or after it (j 2), the clock (j 1) */
            if (j == 0 ? !(k == down && c->start != JS_EARLY) : j == 2 ? !(k == down - 1 && c->start == JS_EARLY)
                       : c->drop && k == down + c->drop)
                continue;
            ev[ev_w].at = jt_ar[k];
            ev[ev_w].stamp = st;
            ev[ev_w].pkt = 0xFu | (j == 1 ? 0xF8u : 0xFAu) << 8 | (uint32_t)c->src << 4;
            ev[ev_w].pos = -9;
#ifdef BEFORE
            if (c->src == 3)
                ev[ev_w].at = st;
#endif
            ev_w++;
        }
    }
    host_per = 60.0 * ENG_SR / (c->b1 * 24.0);
    sim_to((double)samples + 1.0);
    from = log_n;
    sim_to(jt_id[nt - 1] - 1000.0);
    for (k = from; k < log_n; k++) {                /* each step against its clock: the nearest with its position */
        double h = log_h[k], e;
        int lo = 0, hi = nt - 1, j;
        while (lo + 1 < hi) {
            int m = (lo + hi) / 2;
            if (jt_id[m] <= h)
                lo = m;
            else
                hi = m;
        }
        j = h - jt_id[lo] < jt_id[hi] - h ? lo : hi;
        {
            int d = (((j - down) - 6 * log_pos[k]) % 96 + 96) % 96;
            j -= d >= 48 ? d - 96 : d;
        }
        if (j < down || j >= nt)
            continue;
        e = (h - jt_id[j]) / ms;
        if (first) {
            e_first = e;
            first = 0;
        }
        if (j < down + 24)                          /* (the first beat: the lock) */
            continue;
        sum += e;
        sum2 += e * e;
        mn = e < mn ? e : mn;
        mx = e > mx ? e : mx;
        ar_sum += (jt_ar[j] - jt_id[j]) / ms;
        n++;
    }
    {
        double mean = n ? sum / n : 0, sd = n ? sqrt(sum2 / n - mean * mean) : 0, am = n ? ar_sum / n : 0;
        double worst = mx > -mn ? mx : -mn;
        (void)worst;
        printf("%s: %d steps (arrivals spaced %.1f ms sd %.1f)\n      vs ideal: mean %+.2f sd %.2f min %+.2f max %+.2f ms; the clocks "
               "came %+.2f ms late on average: vs arrival %+.2f ms; the first step %+.2f ms\n", c->name, n, imean, isd, mean, sd,
               mn, mx, am, mean - am, e_first);
#ifndef BEFORE
        snprintf(what, sizeof what, "  %s: |mean| <= %.1f, sd <= %.1f, worst <= %.1f ms", c->name, c->lim_mean, c->lim_sd, c->lim_max);
        check(what, n >= c->beats * 4 - 8 && (mean < 0 ? -mean : mean) <= c->lim_mean && sd <= c->lim_sd && worst <= c->lim_max);
        if (c->lim_first > 0) {
            snprintf(what, sizeof what, "  %s: the first step after Start within %.1f ms of its clock", c->name, c->lim_first);
            check(what, (e_first < 0 ? -e_first : e_first) <= c->lim_first);
        }
#endif
    }
    host_t = (double)samples;
}
static void jitter_suite(void)
{
    static const jcase C[] = {
        {"USB 120 bpm, 1 ms frames", 1, 120, 120, 0, 0, 0, 0, 0, 32, 1.5, 1.0, 4, 0, 0, JS_DOWN, 0},
        {"USB 120 bpm, 0..2 ms jitter", 1, 120, 120, 0, 0, 2, 0, 0, 32, 2, 1.0, 4, 0, 0, JS_DOWN, 0},
        {"USB 174 bpm, 0..2 ms jitter", 1, 174, 174, 0, 0, 2, 0, 0, 32, 2, 1.0, 4, 0, 0, JS_DOWN, 0},
        {"TRS 120 bpm", 2, 120, 120, 0, 0, 0, 0, 0, 32, 1.5, 1.0, 4, 0, 0, JS_DOWN, 0},
        {"USB 100 -> 140 bpm ramp over 16 beats", 1, 100, 140, 4, 16, 1, 0, 0, 40, 2, 2, 8, 0, 0, JS_DOWN, 0},
        {"USB 140 -> 90 bpm ramp over 8 beats", 1, 140, 90, 4, 8, 1, 0, 0, 40, 2, 2.5, 10, 0, 0, JS_DOWN, 0},
        {"USB 120 -> 150 bpm jump at beat 8", 1, 120, 150, 8, 0, 1, 0, 0, 32, 2, 3, 25, 0, 0, JS_DOWN, 0},
        {"USB 140 -> 100 bpm jump at beat 8", 1, 140, 100, 8, 0, 1, 0, 0, 32, 2, 3, 25, 0, 0, JS_DOWN, 0},
        {"TRS 120 bpm, one clock lost", 2, 120, 120, 0, 0, 0, 0, 0, 32, 1.5, 1.0, 4, 200, 0, JS_DOWN, 0},
        {"USB 120 bpm, one clock 3 ms late", 1, 120, 120, 0, 0, 1, 0, 0, 32, 2, 1.0, 4, 0, 3, JS_DOWN, 0},
        {"BLE 120 bpm, 7.5 ms events", 3, 120, 120, 0, 0, 7.5, 0, 0, 32, 3, 1.5, 6, 0, 0, JS_DOWN, 0},
        {"BLE 120 bpm, 11.25 ms events, resends", 3, 120, 120, 0, 0, 11.25, 0, 10, 32, 3, 1.5, 6, 0, 0, JS_DOWN, 0},
        {"BLE 120 bpm, 11.25 ms events, bunched 0..40 ms, resends", 3, 120, 120, 0, 0, 11.25, 40, 10, 32, 5, 2, 10, 0, 0, JS_DOWN, 0},
        {"BLE 120 bpm, 7.5 ms events, bunched 0..50 ms, resends", 3, 120, 120, 0, 0, 7.5, 50, 10, 32, 5, 2, 10, 0, 0, JS_DOWN, 0},
        {"BLE 90 -> 130 bpm ramp over 16 beats, bunched 0..40 ms", 3, 90, 130, 4, 16, 11.25, 40, 10, 40, 5, 3, 12, 0, 0, JS_DOWN, 0},
        {"BLE 174 bpm, 11.25 ms events, bunched 0..40 ms, resends", 3, 174, 174, 0, 0, 11.25, 40, 10, 32, 5, 2, 10, 0, 0, JS_DOWN, 0},
        /* the first step after Start (#1842): a host that sends Start a tick before its downbeat clock (Optimist's
         * clock_sync.c: as hosts send it) gets it on time, since the follower knows that clock's time a tick ahead; Start
         * and the first clock at once with no clock before (the rig's senders) can only play the downbeat once it came:
         * one to two half buffers after it (2.9 .. 5.8 ms), and 1.40.0 was the same. Over Bluetooth a Start that comes
         * after its downbeat's time (it waited for a connection event, or a resend) starts at once, late by that */
        {"USB 120 bpm, no clock before Start", 1, 120, 120, 0, 0, 0, 0, 0, 32, 1.5, 1.0, 4, 0, 0, JS_COLD, 7.0},
        {"USB 120 bpm, 0..2 ms jitter, Start a tick early", 1, 120, 120, 0, 0, 2, 0, 0, 32, 2, 1.0, 4, 0, 0, JS_EARLY, 2.0},
        {"TRS 120 bpm, Start a tick early", 2, 120, 120, 0, 0, 0, 0, 0, 32, 1.5, 1.0, 4, 0, 0, JS_EARLY, 1.5},
        {"BLE 120 bpm, 7.5 ms events, Start a tick early", 3, 120, 120, 0, 0, 7.5, 0, 0, 32, 3, 1.5, 6, 0, 0, JS_EARLY, 3.0},
        {"BLE 120 bpm, 30 ms events, resends, no clock before Start", 3, 120, 120, 0, 0, 30, 0, 10, 32, 5, 2, 10, 0, 0, JS_COLD, 0},
        {"BLE 120 bpm, 30 ms events, resends, Start a tick early", 3, 120, 120, 0, 0, 30, 0, 10, 32, 5, 2, 10, 0, 0, JS_EARLY, 0},
    };
    uint32_t i;
    for (i = 0; i < sizeof C / sizeof C[0]; i++)
        jitter_case(&C[i]);
}

/* STEP CLICK (made by the editor's code, format 161): Main at 120 bpm, one Steps track (steps 1, 5, 9 and 13 of 16 on, gate
 * 10 %) whose trig goes straight to the Output, so its trig output is a real buffer (the 808 Kit's tracks play through
 * their sounds and leave it unconnected) */
static const uint8_t STEP_CLICK[] = {
    161, 46, 3, 0, 2, 0, 48, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 120, 0, 41, 0, 0, 16, 0, 0, 0, 4, 0, 0, 0, 50, 0, 154, 25, 0, 0,
    0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12, 0, 128, 0,
    0, 1, 0, 2, 0, 1, 0, 2, 1, 1, 1, 4, 0, 192, 35, 3, 4, 192, 35, 3, 8, 192, 35, 3, 12, 192, 35, 3, 3, 0, 0, 0, 1,
    0, 2, 3, 255, 0, 0, 0, 0, 0, 0, 1, 0, 255, 0, 0, 0, 0, 0, 0, 1, 1, 255, 0, 0, 0, 0, 0, 0, 1, 2
};
/* the downbeat's step itself (#1842): where STEP CLICK's trig output rises, heard a half buffer after its
 * block, against the host's beats from its downbeat clock. The host sends two beats of clock and Start a tick early
 * (the follower knows the downbeat's time; it falls inside a block, START_AT), or Start and the first clock at once with
 * none before; at several phases of the clock against the blocks. Returns the first step's error and the worst of the
 * others' (ms) */
static void downbeat_case(int early, double phase, double *first, double *rest)
{
    static int32_t l[HALF], r[HALF];
    const esig_t *trig;
    double down, ms = ENG_SR / 1000.0, beat;
    int32_t prev = 0;
    int k, n = 0;
    reset();
    host_tempo(120);
    beat = 24.0 * host_per;
    host_t = (double)samples + 1000.0 + phase;
    if (early) {
        host_ticks(47);
        host_send(0xF8u, 0, 0);
        host_send(0xFAu, 0, 0);
        host_t += host_per;
    } else {
        host_send(0xFAu, 0, 0);
    }
    down = host_t;
    host_ticks(24 * 4);
    *first = *rest = 0;
    while ((double)samples < host_t) {
        fm1_ms = (uint32_t)(samples * 1000u / ENG_SR);
        while (ev_r < ev_w && ev[ev_r].at <= (double)samples)
            deliver(ev[ev_r].pkt, ev[ev_r].pos, ev[ev_r].stamp), ev_r++;
        clk_in_idle();
        RENDER(l, r);
        trig = inst_pool[E.node[trk_mod].inst0].out[STEPS_O_TRIG];
        for (k = 0; k < (int)HALF; k++) {
            if (trig[k] >= 32768 && prev < 32768) {
                double h = (double)(samples + HALF) + k, e = (h - down - floor((h - down) / beat + 0.5) * beat) / ms;
                if (!n++)
                    *first = e;
                else if (fabs(e) > fabs(*rest))
                    *rest = e;
            }
            prev = trig[k];
        }
        samples += HALF;
    }
}
static void downbeat_suite(void)
{
    static uint8_t bin[sizeof STEP_CLICK];
    double f, o, worst_e = 0, worst_c = 0, late_c = 1e9, rest = 0;
    int i;
    memcpy(bin, STEP_CLICK, sizeof bin);
    check("STEP CLICK loads", eng_load(bin, sizeof bin) == 0);
    trk_mod = eng_steps_module(0);
    for (i = 0; i < 6; i++) {
        downbeat_case(1, i * 21.3, &f, &o);
        worst_e = fabs(f) > fabs(worst_e) ? f : worst_e;
        rest = fabs(o) > fabs(rest) ? o : rest;
        downbeat_case(0, i * 21.3, &f, &o);
        worst_c = f > worst_c ? f : worst_c;
        late_c = f < late_c ? f : late_c;
        rest = fabs(o) > fabs(rest) ? o : rest;
    }
    printf("the downbeat's step: Start a tick early %+.2f ms at worst; Start with the first clock %+.2f .. %+.2f ms; the "
           "steps after it %+.2f ms at worst\n", worst_e, late_c, worst_c, rest);
#ifndef BEFORE
    check("  Start a tick early: the downbeat's step on its clock (within 0.1 ms, as every step after it), at any phase of "
          "the blocks", fabs(worst_e) <= 0.1 && fabs(rest) <= 0.1);
    check("  Start with the first clock and none before: the downbeat's step one to two half buffers after it came",
          late_c >= 0 && worst_c <= 2.0 * HALF * 1000.0 / ENG_SR + 0.1);
#endif
    check("the 808 Kit loads again", factory_load("808 Kit") == 0);
    trk_mod = eng_steps_module(0);
    host_tempo(90);
}

/* ---- FM-1 LINK (link_sync.h; D-1858 .. D-1860, #1855): the leader's messages as midi_ble.c hands them to this file, over
 * a link modelled as ble_test.c's link_clock measures it. The leader's clock at 120 bpm, each message stamped with its
 * millisecond when it is sent (clock_out.h: when it sounds); on air at the first connection event at least `fl` ms after
 * (the main loop's flush), all of one event in one packet, the follower's RX 0.2 ms after the event and its poll 0.5
 * ms; the follower gives each its send time (midi_ble_time.h). STEP CLICK's trig against the leader's beats */
#define LM 2000
static struct { double send; uint32_t pkt; } lm[LM];
static int lm_n;
static double lk_on[64], lk_click[64];             /* the follower's onsets: its trig's, its click's (samples, heard) */
static int lk_on_n, lk_click_n;
static void lm_add(double send, uint32_t pkt)
{
    if (lm_n < LM) {
        lm[lm_n].send = send;
        lm[lm_n++].pkt = pkt;
    }
}
/* the messages into ev[] as they come: each on air at the first event at least the main loop's flush after it is sent
 * (0.2 .. fl ms, never before an earlier one) */
static void link_deliver(double iv, double ph, double fl)
{
    const double ms = ENG_SR / 1000.0;
    static double evt[LM];
    struct bin b;
    int i, j, k;
    memset(&b, 0, sizeof b);
    for (k = 0; k < lm_n; k++) {
        evt[k] = ph + ceil((lm[k].send + (0.2 + jr() * (fl - 0.2)) * ms - ph) / (iv * ms)) * iv * ms;
        if (k && evt[k] < evt[k - 1])
            evt[k] = evt[k - 1];
    }
    for (i = 0; i < lm_n; i = j) {
        double rx = evt[i] + 0.2 * ms;
        uint16_t lt;
        for (j = i; j < lm_n && evt[j] == evt[i]; j++)
            ;
        lt = (uint16_t)(((uint32_t)floor(lm[j - 1].send / ms) + 3000u) & 0x1FFFu);
        for (k = i; k < j && ev_w < EVN; k++) {
            uint16_t ts = (uint16_t)(((uint32_t)floor(lm[k].send / ms) + 3000u) & 0x1FFFu);
            uint32_t now = (uint32_t)(uint64_t)(rx * 24000000.0 / ENG_SR);
            ev[ev_w].at = ceil(rx / (0.5 * ms)) * (0.5 * ms);
            ev[ev_w].stamp = rx - (double)(now - ble_in_time(&b, ts, lt, now)) * ENG_SR / 24000000.0;
            ev[ev_w].pkt = lm[k].pkt | 3u << 4;
            ev[ev_w].pos = -9;
            ev_w++;
        }
    }
    lm_n = 0;
}
/* render to `until`, keeping the trig's and the click's onsets */
static void lk_run(double until)
{
    static int32_t l[HALF], r[HALF], cl[HALF], cr[HALF];
    const esig_t *trig;
    static int32_t prev;
    static int click_was;
    int k;
    while ((double)samples < until) {
        fm1_ms = (uint32_t)(samples * 1000u / ENG_SR);
        while (ev_r < ev_w && ev[ev_r].at <= (double)samples)
            deliver(ev[ev_r].pkt, ev[ev_r].pos, ev[ev_r].stamp), ev_r++;
        clk_in_idle();
        RENDER(l, r);
        trig = inst_pool[E.node[trk_mod].inst0].out[STEPS_O_TRIG];
        memset(cl, 0, sizeof cl);
        memset(cr, 0, sizeof cr);
        (void)eng_click_mix(cl, cr, HALF);
        for (k = 0; k < (int)HALF; k++) {
            if (trig[k] >= 32768 && prev < 32768 && lk_on_n < 64)
                lk_on[lk_on_n++] = (double)(samples + HALF) + k;
            prev = trig[k];
            if (cl[k] && !click_was && lk_click_n < 64)
                lk_click[lk_click_n++] = (double)(samples + HALF) + k;
            click_was = cl[k] != 0;
        }
        samples += HALF;
    }
}
enum { LK_PLAY, LK_PLAY_OLD, LK_HOST, LK_ONCE, LK_REC_RUN, LK_CATCH, LK_ONCE_END };
/* one run: two beats of the leader's clock (from a cold link: LK_HOST), then its start of kind `how`; the follower's
 * first step and the worst of the next three beats against the leader's beats (ms); its clicks begun, its first click's
 * error and the worst of the rest (ms; LK_ONCE, LK_REC_RUN). LK_ONCE_END: play once to its end, as the leader sends it
 * (clock_out.h, engine.c once_check): a bar's pass of ticks 0 .. 95, no tick 96 (the next pass's tick 0, #1868), the
 * Stop up to a block after where tick 96 would be, and the clock going on; with the stop word when lk_stop_k > 0 (the
 * transport stops on the lk_stop_k-th clock after it: tick 96), sent before the tick that many ticks before it */
static int lk_stop_k;
typedef struct {
    double first, rest, early;                      /* (early: the earliest onset before the downbeat, ms; 0 none) */
    int clicks, steps;
    double click_first, click_rest;
} lk_res;
static lk_res link_case(int how, double iv, double ph, double fl)
{
    const double ms = ENG_SR / 1000.0, P = 60.0 * ENG_SR / (120 * 24.0), L = (iv + 12.0) * ms;
    double t0, tp, down, end, stop = 0;
    int k, k0 = how == LK_HOST ? -48 : -96, nk, i, b, once = how == LK_ONCE || how == LK_ONCE_END;
    lk_res res = {0, 0, 0, 0, 0, 0, 0};
    reset();
    t0 = (double)samples + 3000.0 + ph - k0 * P;    /* (the leader's tick 0 of the clock before: its first in 3000 samples) */
    tp = t0 + (k0 + 60) * P + fmod(ph * 7.31, P);   /* (PLAY: somewhere after a second of clock) */
    nk = 1;
    if (how == LK_PLAY || once) {                   /* the first tick at least the lead after PLAY */
        while (t0 + (k0 + 60 + nk) * P < tp + L)
            nk++;
    } else if (how == LK_HOST) {
        nk = 1;
        tp = t0 + (k0 + 47) * P;
    }
    down = t0 + (double)(how == LK_HOST ? k0 + 48 : k0 + 60 + nk) * P;   /* the start's tick (play once: beat 1's) */
    if (once)
        down += 96 * P;                             /* (the transport on the bar after beat 1) */
    if (how == LK_REC_RUN)
        down = t0 + (k0 + 48) * P;                  /* (the Start; its count-in from run tick 96) */
    if (how == LK_CATCH)
        down = t0 + (k0 + 60) * P;                  /* (the leader's tick 0: the follower joins at its run tick 48) */
    end = (how == LK_REC_RUN ? down + 2 * 96 * P : how == LK_CATCH ? down + 48 * P : down) + 4 * 24 * P;
    if (how == LK_ONCE_END) {                       /* (the pass's end: no tick 96, the Stop up to a block on, the clock */
        stop = end + 128.0 - fmod(ph * 3.7, 128.0); /* going on for half a bar) */
        end += 48 * P;
    }
    for (k = k0; t0 + k * P < end; k++) {
        double tk = t0 + k * P;
        int sk = k == k0 + 60 + nk, kd = k - (k0 + 60 + nk + 96);   /* (the start's tick, or play once's beat 1; play once's
                                                                     * run tick) */
        if ((how == LK_PLAY || once) && tk > tp && t0 + (k - 1) * P <= tp)
            lm_add(tp, 0x0Fu | 0xFDu << 8 | (uint32_t)nk << 16 | (once ? 5u : 0u) << 24);   /* (the word) */
        if (how == LK_ONCE_END && lk_stop_k > 0 && kd == 96 - lk_stop_k + 1)
            lm_add(tk, 0x0Fu | 0xFDu << 8 | (uint32_t)lk_stop_k << 16 | 16u << 24);   /* (the stop word, before its tick) */
        if (how == LK_ONCE_END && kd == 96) {
            lm_add(stop, 0x0Fu | 0xFCu << 8);       /* (no tick 96: the Stop) */
            continue;
        }
        if (((how == LK_PLAY || how == LK_PLAY_OLD) && sk) || (once && kd == 0) || (how == LK_REC_RUN && k == k0 + 48))
            lm_add(tk, 0x0Fu | 0xFAu << 8);         /* (Start, right before its tick 0) */
        lm_add(tk, 0x0Fu | 0xF8u << 8);
        if ((once && k == k0 + 60 + nk - 1) || (how == LK_REC_RUN && k == k0 + 48 + 96 - 1))
            lm_add(tk, 0x0Fu | 0xF9u << 8 | 1u << 16);   /* (a Bar Marker after the tick before the count-in's first) */
        if (how == LK_CATCH && k == k0 + 60 + 6 * 8 - 1) {
            lm_add(tk, 0x03u | 0xF2u << 8 | 8u << 16);   /* (Song Position 8: the next tick is run tick 48) */
            lm_add(tk, 0x0Fu | 0xFBu << 8);
        }
        if (how == LK_HOST && k == k0 + 47)
            lm_add(tk, 0x0Fu | 0xFAu << 8);         /* (a host's Start, a tick before its downbeat) */
    }
    link_deliver(iv, ph, fl);
    lk_on_n = lk_click_n = 0;
    lk_run(end + 2000.0);
    for (i = 0, b = 0; i < lk_on_n; i++) {
        double e = (lk_on[i] - down) / ms, beat = 24 * P / ms, n = floor(e / beat + 0.5);
        if (lk_on[i] < down - 2 * ms) {
            if (res.early == 0 || e < res.early)
                res.early = e;
            continue;
        }
        if (how == LK_CATCH && lk_on[i] < t0 + (k0 + 60 + 48) * P - ms)
            continue;                               /* (before the follower joined) */
        e -= n * beat;
        if (!b++)
            res.first = e;
        else if (b <= 4 && fabs(e) > fabs(res.rest))
            res.rest = e;
    }
    res.steps = b;
    for (i = 0; i < lk_click_n; i++) {
        double cin = once ? down - 96 * P : t0 + (k0 + 48 + 96) * P, e = (lk_click[i] - cin) / ms;
        double beat = 24 * P / ms, n = floor(e / beat + 0.5);
        e -= n * beat;
        if (!res.clicks++)
            res.click_first = e + n * beat;
        else if (fabs(e) > fabs(res.click_rest))
            res.click_rest = e;
    }
    host_t = (double)samples;
    return res;
}
static void link_suite(void)
{
    static uint8_t bin[sizeof STEP_CLICK];
    static const double FL[] = {0.2, 2.0, 5.0};
    lk_res r;
    double worst = 0, worst_old = 0, rest = 0, host_early = 0, host_late = 0, cw = 0, cr = 0;
    int i, j, steps_ok = 1, clicks_ok = 1;
    memcpy(bin, STEP_CLICK, sizeof bin);
    check("STEP CLICK loads (FM-1 LINK)", eng_load(bin, sizeof bin) == 0);
    trk_mod = eng_steps_module(0);
    for (i = 0; i < 10; i++)
        for (j = 0; j < 3; j++) {
            r = link_case(LK_PLAY, 11.25, i * 1.13 * ENG_SR / 1000.0, FL[j]);
            worst = fabs(r.first - r.rest) > fabs(worst) ? r.first - r.rest : worst;
            rest = fabs(r.rest) > fabs(rest) ? r.rest : rest;
            steps_ok &= r.steps >= 4 && r.early == 0;
            r = link_case(LK_PLAY_OLD, 11.25, i * 1.13 * ENG_SR / 1000.0, FL[j]);
            worst_old = r.first - r.rest > worst_old ? r.first - r.rest : worst_old;
            r = link_case(LK_HOST, 30.0, i * 3.01 * ENG_SR / 1000.0, FL[j]);
            host_early = r.early < host_early ? r.early : host_early;
            host_late = r.first - r.rest > host_late ? r.first - r.rest : host_late;
        }
    printf("FM-1 LINK's start (#1855): the follower's first step %+.2f ms from its next steps at worst with the lead "
           "(steps within %.2f ms of the leader's), %+.2f ms without it (1.41.1); a host's Start over a 30 ms link: %+.2f ms "
           "late at worst, %.2f ms early\n", worst, rest, worst_old, host_late, host_early);
    check("  the lead: the follower's first step after PLAY within 1.5 ms of its next steps, at every phase of an 11.25 ms "
          "link and with the main loop's flush up to 0.2 .. 5 ms; the steps within 3 ms of the leader's; none before",
          fabs(worst) <= 1.5 && fabs(rest) <= 3.0 && steps_ok);
    check("  without it (the Start alone, as 1.41.1 sent it) the first step comes late (the test sees #1855)", worst_old > 4.0);
    check("  a host's Start a tick before its downbeat over a 30 ms link, the clock from a cold link (B-ble3): no step "
          "before the downbeat (the 1.41.1 rig's -15 ms)", host_early == 0);
    for (i = 0; i < 6; i++) {
        r = link_case(LK_ONCE, 11.25, i * 1.87 * ENG_SR / 1000.0, FL[i % 3]);
        steps_ok &= r.steps >= 4 && r.early == 0 && fabs(r.first - r.rest) <= 1.5;
        clicks_ok &= r.clicks == 4;
        cw = fabs(r.click_first - r.rest) > fabs(cw) ? r.click_first - r.rest : cw;
        cr = fabs(r.click_rest - r.rest) > fabs(cr) ? r.click_rest - r.rest : cr;
    }
    snprintf(what, sizeof what, "play once on the leader: the follower counts the bar in, four clicks (against its steps: beat 1 "
             "%+.2f ms, the rest within %.2f ms), and starts on the downbeat with the leader", cw, cr);
    check(what, steps_ok && clicks_ok && fabs(cw) <= 1.5 && fabs(cr) <= 1.0);
    check("  the Start that follows the word is not taken twice", cin_lk.twice > 0);
    {   /* play once's end (the 1.42.0 RC's n4: rig B played 5 steps to rig A's 4). The follower runs its clock on up to
         * CIN_AHEAD_BLE past the last clock, so without the stop word it plays tick 96, the next pass's downbeat, before
         * the Stop comes; with it, it takes no tick from the one named on. The word 63 ticks ahead (as the leader sends it
         * for a pass of a bar) and 2 (the least that is more than the lead) */
        static const int KS[3] = {0, 63, 2};
        int lo[3], hi[3];
        for (j = 0; j < 3; j++) {
            lk_stop_k = KS[j];
            lo[j] = 99, hi[j] = 0;
            for (i = 0; i < 6; i++) {
                r = link_case(LK_ONCE_END, 11.25, i * 1.87 * ENG_SR / 1000.0, FL[i % 3]);
                lo[j] = r.steps < lo[j] ? r.steps : lo[j];
                hi[j] = r.steps > hi[j] ? r.steps : hi[j];
            }
        }
        lk_stop_k = 0;
        snprintf(what, sizeof what, "play once's end with the stop word (63 and 2 ticks ahead): the follower plays the pass's "
                 "4 steps, as the leader, at every phase (%d .. %d, %d .. %d)", lo[1], hi[1], lo[2], hi[2]);
        check(what, lo[1] == 4 && hi[1] == 4 && lo[2] == 4 && hi[2] == 4);
        snprintf(what, sizeof what, "  without it (the Stop alone, as 1.42.0 sends it) the follower plays the next pass's "
                 "downbeat too (the test sees the n4 rig check: %d .. %d steps)", lo[0], hi[0]);
        check(what, lo[0] == 5);
    }
    clicks_ok = 1, cw = cr = 0;
    for (i = 0; i < 6; i++) {
        r = link_case(LK_REC_RUN, 11.25, i * 1.87 * ENG_SR / 1000.0, FL[i % 3]);
        clicks_ok &= r.clicks == 4;
        cw = fabs(r.click_first - r.rest) > fabs(cw) ? r.click_first - r.rest : cw;
        cr = fabs(r.click_rest - r.rest) > fabs(cr) ? r.click_rest - r.rest : cr;
    }
    snprintf(what, sizeof what, "REC on the leader while running: the follower clicks the bar of count-in from the same bar line "
             "(against its steps: beat 1 %+.2f ms, the rest within %.2f ms)", cw, cr);
    check(what, clicks_ok && fabs(cw) <= 1.5 && fabs(cr) <= 1.0);
    r = link_case(LK_CATCH, 11.25, 0.0, 2.0);
    snprintf(what, sizeof what, "the catch-up (Song Position and Continue) while stopped: the follower joins on the leader's beats "
             "(%d steps, %+.2f / %+.2f ms)", r.steps, r.first, r.rest);
    check(what, r.steps >= 4 && fabs(r.first) <= 3.0 && fabs(r.rest) <= 3.0);
    reset();
    check("the 808 Kit loads again (FM-1 LINK)", factory_load("808 Kit") == 0);
    trk_mod = eng_steps_module(0);
    host_tempo(90);
}

/* play once's end over a cable (USB, TRS; the 1.42.0 RC's n4 over FM-1 LINK): the leader's clock and transport as it sends
 * them at 120 bpm: Start, ticks 0 .. 95 (STEP CLICK's pass: 16 steps), no tick 96 (#1868), the clock going on; the Stop
 * right after tick 95 (early: as the leader sends it now, engine.c steps_once_ticks), or `late` samples after tick 96's
 * time (1.42.0: in the render where its transport stops). The steps the follower takes from the Start */
static int once_end_case(int early, double late)
{
    int from;
    double t96;
    reset();
    host_tempo(120);
    host_ticks(48);                                 /* (the clock before: the follower locked) */
    sim_host();
    from = log_n;
    host_send(0xFAu, 0, 0);
    host_ticks(96);                                 /* ticks 0 .. 95 */
    t96 = host_t;
    if (early) {
        host_t -= host_per;                         /* (with tick 95) */
        host_send(0xFCu, 0, 0);
    } else {
        host_t += late;
        host_send(0xFCu, 0, 0);
    }
    host_t = t96 + host_per;                        /* (no tick 96) */
    host_ticks(48);
    sim_host();
    sim_to(host_t + 4000.0);
    return log_n - from;
}
static void once_end_suite(void)
{
    static uint8_t bin[sizeof STEP_CLICK];
    int i, lo = 99, hi = 0, old_lo = 99;
    memcpy(bin, STEP_CLICK, sizeof bin);
    check("STEP CLICK loads (play once's end)", eng_load(bin, sizeof bin) == 0);
    trk_mod = eng_steps_module(0);
    for (i = 0; i < 8; i++) {
        int n = once_end_case(1, 0), old = once_end_case(0, 16.0 * i + 1.0);
        lo = n < lo ? n : lo;
        hi = n > hi ? n : hi;
        old_lo = old < old_lo ? old : old_lo;
    }
    snprintf(what, sizeof what, "play once's end over a cable: with the Stop right after the pass's last tick the follower plays the "
             "pass's 16 steps and no more (%d .. %d)", lo, hi);
    check(what, lo == 16 && hi == 16);
    snprintf(what, sizeof what, "  with the Stop up to a block after where tick 96 would be (1.42.0) it plays the next pass's first "
             "step too (the test sees n4: %d steps at least)", old_lo);
    check(what, old_lo == 17);
    check("the 808 Kit loads again (play once's end)", factory_load("808 Kit") == 0);
    trk_mod = eng_steps_module(0);
    host_tempo(90);
}

int main(void)
{
    int from, mid, k;
    check("the 808 Kit loads", factory_load("808 Kit") == 0);
    eng_set_param((uint32_t)eng_find(T_FM1), FM1_P_TEMPO, 120 << 16);
    trk_mod = eng_steps_module(0);
    check("  it has a Steps track", trk_mod >= 0);
    host_tempo(90);
    if (getenv("JITTER_ONLY")) {                    /* (tools/clock_in_test.sh --jitter: the timing alone) */
        jitter_suite();
        downbeat_suite();
        link_suite();
        once_end_suite();
        printf(fails ? "%d FAILED\n" : "all passed\n", fails);
        return fails != 0;
    }

    reset();
    from = host_start(24, 96 * 4);
    expect_in_step("90 bpm, Start with a tick: the steps on the host's ticks over four bars", from, 60);
    for (k = from; k < log_n; k++)
        if (log_pos[k] + 1 > trk_len)
            trk_len = log_pos[k] + 1;

    reset();
    host_tempo(150);
    from = host_start(0, 96 * 2);
    expect_in_step("150 bpm, clock only from Start on", from, 30);
    host_tempo(90);

    reset();
    host_ticks(24);
    sim_host();
    from = log_n;
    host_send(0xFAu, 0, 0);
    host_t += host_per / 2;                         /* the first tick half a tick after Start */
    host_ticks(96 * 2);
    sim_host();
    expect_in_step("Start, then the first tick half a tick later", from, 30);

    {   /* no clock before Start, its first clock a whole tick after it (the 1.21.0 qualification's host): the tracks start
         * on that clock, at a host tempo below and above the FM-1's own 120 */
        static const int bpm[] = {90, 150};
        for (k = 0; k < 2; k++) {
            reset();
            host_tempo(bpm[k]);
            from = log_n;
            host_send(0xFAu, 0, 0);
            host_t += host_per;
            host_ticks(96 * 2);
            sim_host();
            snprintf(what, sizeof what, "%d bpm, no clock before Start, the first a tick after it", bpm[k]);
            expect_in_step(what, from, 30);
        }
        host_tempo(90);
    }

    {   /* (a) the clock stalls and goes on where it was (the host's tape paused too), (b) the missed ticks in a burst */
        static const int ms[] = {120, 300, 480, 800, 2000};
        for (k = 0; k < 5; k++) {
            int burst;
            for (burst = 0; burst < 2; burst++) {
                reset();
                host_start(24, 96 + 40);
                host_wait_ms(ms[k]);
                if (burst) {
                    int n = (int)(ms[k] * ENG_SR / 1000.0 / host_per);
                    double keep = host_per;
                    host_per = 0;
                    host_ticks(n);
                    host_per = keep;
                    sim_to(host_t + HALF);          /* (the burst's own half: several steps at once, judged after it) */
                }
                mid = log_n;
                host_ticks(96 * 2);
                sim_host();
                snprintf(what, sizeof what, "a %d ms stall, then %s", ms[k], burst ? "the missed ticks at once" : "the clock goes on");
                expect_in_step(what, mid, 28);
            }
        }
    }

    {   /* (c) at a loop's end (two bars) the host starts again from its top: Stop + Start, Start alone, Stop + Song Position 0
         * + Continue, Song Position 0 + Continue while running; and the same after a 700 ms stall */
        static const char *how[] = {"Stop and Start", "Start alone", "Stop, Song Position 0, Continue", "Song Position 0, Continue"};
        int stall;
        for (stall = 0; stall < 2; stall++)
            for (k = 0; k < 4; k++) {
                reset();
                host_start(24, 96 * 2 - 10);        /* (the pattern ends 10 ticks short of a bar line: the top is not the next step) */
                if (stall)
                    host_wait_ms(700);
                if (k == 0 || k == 2)
                    host_send(0xFCu, 0, 0);
                if (k == 2 || k == 3)
                    host_send(0xF2u, 0, 0);
                host_send(k < 2 ? 0xFAu : 0xFBu, 0, 0);
                sim_to(host_t + 1);
                mid = log_n;
                host_ticks(96 * 2);
                sim_host();
                snprintf(what, sizeof what, "%sthe host from its top again with %s", stall ? "a 700 ms stall, then " : "", how[k]);
                expect_in_step(what, mid, 30);
            }
    }

    {   /* Reel's loop point (#870, the owner's 1.21.0 check: the FM-1 a sixteenth ahead of Reel after each loop, whatever the
         * tempo or the loop's length). The sequences that give the FM-1 a sixteenth ahead, until a capture (DIAG 140..142,
         * tools/m1_link.py midilog) says which one Reel sends: (a) the relocation one sixteenth (6 clocks) before the loop
         * point, the playhead going on to the loop's end; (b) 6 clocks at the loop point that do not move the playhead. And
         * one that is fixed: (c) a clock in the same block just before a Start is the old run's, not the new one's tick 0 */
        static const char *how[] = {"Start a sixteenth before the loop point", "Song Position 0 + Continue a sixteenth before the loop point",
                                    "Start and the loop's first clock, then 6 clocks at once that do not move the playhead",
                                    "a loop a sixteenth longer in clocks, nothing else sent",
                                    "the old loop's last clock and Start in one block, then the first clock"};
        static const int known[] = {-6, -6, -6, -6};
        for (k = 0; k < 5; k++) {
            int j;
            reset();
            host_start(24, 96 * 2 - (k < 2 ? 6 : k == 4 ? 1 : 0));
            if (k == 0)
                host_send(0xFAu, 0, 0);
            if (k == 1)
                host_send(0xF2u, 0, 0), host_send(0xFBu, 0, 0);
            for (j = 0; j < (k < 2 ? 6 : k == 3 ? 6 : 0); j++) {   /* the old loop's last clocks, the playhead on to its end */
                host_send_pos(0xF8u, 0, 0, 96 * 2 - (k < 2 ? 6 : 0) + j);
                host_t += host_per;
            }
            if (k == 4) {
                host_send_pos(0xF8u, 0, 0, 96 * 2 - 1);
                host_send(0xFAu, 0, 0);
                host_t += host_per;
            }
            if (k == 2)
                host_send(0xFAu, 0, 0);
            host_send_pos(0xF8u, 0, 0, 0);       /* the loop's first clock: the playhead at its start */
            host_t += host_per;
            if (k == 2)
                for (j = 0; j < 6; j++)
                    host_send_pos(0xF8u, 0, 0, 0);
            sim_to(host_t + (k == 2 ? HALF + 1 : 0));   /* (the burst's own half: several steps at once, judged after it) */
            mid = log_n;
            host_ticks(96 * 2);
            sim_host();
            if (k == 4)
                expect_in_step(how[k], mid, 30);
            else
                expect_in_step_xfail(how[k], mid, 30, known[k]);
        }
    }

    {   /* (d) Song Position + Continue (#596): the tracks play from the position, its step on the next clock; after a Stop,
         * and while running (a looper relocating at its loop point, as Reel may), with a 700 ms stall before it or not */
        static const int spp[] = {4, 5, 37, 300, 16383};
        int stall, run;
        for (run = 0; run < 2; run++)
            for (stall = 0; stall < 2; stall++)
                for (k = 0; k < 5; k++) {
                    reset();
                    host_start(24, 96 + 17);        /* (mid-step, mid-bar) */
                    if (stall)
                        host_wait_ms(700);
                    if (!run)
                        host_send(0xFCu, 0, 0);
                    host_send(0xF2u, (uint32_t)spp[k] & 0x7Fu, (uint32_t)spp[k] >> 7);
                    host_send(0xFBu, 0, 0);
                    sim_to(host_t + 1);
                    host_ticks(1);
                    sim_to(host_t - host_per + 3 * HALF);   /* (just after it: the follower takes the next tick before
                                                             * its clock comes) */
                    snprintf(what, sizeof what, "%s%s, Song Position %d, Continue: step %d on the first clock", stall ? "a 700 ms stall, " : "",
                             run ? "running" : "Stop", spp[k], spp[k] % trk_len);
                    check(what, eng_steps_pos((uint32_t)trk_mod) == spp[k] % trk_len && eng_run_ticks() == 6 * spp[k]);
                    mid = log_n;
                    host_ticks(96 * 2);
                    sim_host();
                    expect_in_step("  and on from there", mid, 30);
                }
    }
    check("(the 808 Kit's first track is 16 steps at 1/16)", trk_len == 16);

    {   /* the track lands where playing from the top puts it (#596): the 808 Kit's pattern, its song, then a song of
         * patterns with their own lengths and rates, in every direction, with the track at other lengths and rates */
        uint32_t mod = (uint32_t)trk_mod, p, c;
        static const uint8_t SHAPE[4][2] = {{16, 4}, {7, 1}, {12, 3}, {5, 0}};   /* (steps, the track's rate: 1/16 at most) */
        static const char *const SHAPE_NAME[4] = {"16 steps at 1/16", "7 steps at 1/4T", "12 steps at 1/8T", "5 steps at 1/4"};
        static const char *const DIR_NAME[4] = {"forward", "backward", "ping-pong", "random"};
        static const uint8_t P[] = {0, 1, 1, 2, 0, 3, 2};
        ff_suite("the 808 Kit's pattern", FF_N);
        check("  (the 808 Kit has a song)", eng_song_len(0) > 1);
        eng_song_set(1);
        ff_suite("the 808 Kit's song", FF_N);
        eng_song_set(0);
        for (p = 1; p <= 3u; p++) {                 /* patterns 2..4: made by a step set on each (stopped: it plays at once) */
            eng_pattern_set(p);
            ff_clock();
            eng_steps_toggle(mod, p, 60, 100);
        }
        eng_pattern_set(0);
        ff_clock();
        check("  (patterns 2..4 made: pattern 2 has 12 steps at 1/64 of its own, pattern 3 5 steps, pattern 4 the rate 1/2)",
              eng_pattern_has(mod, 1) && eng_pattern_has(mod, 2) && eng_pattern_has(mod, 3) && eng_pattern_shape(mod, 1, 12, 0xF8u) == 0
              && eng_pattern_shape(mod, 2, 5, 0xFFu) == 0 && eng_pattern_shape(mod, 3, 0, 0xF7u) == 0);
        while (eng_song_len(2) > 0)
            (void)eng_song_delete(2, 0);
        for (p = 0; p < sizeof P; p++)
            (void)eng_song_put(2, p, P[p], (int32_t)p - 3);
        eng_song_set(3);
        for (c = 0; c < 17u; c++) {                 /* song 3 (patterns 1, 2, 2, 3, 1, 4, 3): every direction, four shapes; */
            char name[160];                         /* then the pattern alone, random, 12 steps at 1/8T */
            uint32_t d = c < 16u ? c / 4u : 3u, s = c < 16u ? c % 4u : 2u;
            eng_set_param(mod, STEPS_P_DIR, (int32_t)(d << 16));
            eng_set_param(mod, STEPS_P_LEN, (int32_t)((uint32_t)SHAPE[s][0] << 16));
            eng_set_param(mod, STEPS_P_RATE, (int32_t)((uint32_t)SHAPE[s][1] << 16));
            if (c == 16u)
                eng_song_set(0);
            snprintf(name, sizeof name, "%s, %s, the track %s", c < 16u ? "song 3 of patterns with their own lengths and rates"
                     : "the pattern alone", DIR_NAME[d], SHAPE_NAME[s]);
            if (c < 16u)
                song_starts(name, 2);
            ff_suite(name, c == 7u || c == 13u || c == 16u ? FF_N : 21);   /* (three of them up to 16383, the rest up to 1000) */
        }
        eng_song_set(3);                            /* pattern 2 of 5 steps at 1/64 (7.5 ticks a pass), then pattern 3 at */
        eng_set_param(mod, STEPS_P_DIR, 0);         /* 1/16: its first step half a tick after a tick, the rest on ticks */
        eng_set_param(mod, STEPS_P_LEN, 16 << 16);
        eng_set_param(mod, STEPS_P_RATE, 4 << 16);
        check("  (pattern 2 of 5 steps at 1/64; song 3's patterns 1, 2, 3, 3, 1, 4, 3)", eng_pattern_shape(mod, 1, 5, 0xF8u) == 0
              && eng_song_put(2, 2, 2, -1) == 0 && eng_song_len(2) == sizeof P);
        song_starts("song 3 (1, 2, 3, 3, 1, 4, 3), pattern 2 of 5 steps at 1/64, forward, the track 16 steps at 1/16", 2);
        ff_suite("song 3 (1, 2, 3, 3, 1, 4, 3), pattern 2 of 5 steps at 1/64, forward, the track 16 steps at 1/16", 21);
        eng_song_set(0);
        {   /* the switch (#1899): a 3-step and a 4-step track at 1/16 (fm1.md H-C, H-D: before, each on its own pass) */
            static uint8_t bin[4096];
            static const int PAT[] = {48}, SONG[] = {24, 72, 96, 144}, CUE[] = {24, 48, 72};
            int at[2][8], nn[2], m0, m1, k, ok;
            for (k = 0; k < N_PATTERN_CASES && strcmp(PATTERN_CASES[k].name, "SONGS LINKS"); k++)
                ;
            memcpy(bin, PATTERN_CASES[k].patch, PATTERN_CASES[k].patch_len);
            check("  (SONGS LINKS: two tracks)", eng_load(bin, PATTERN_CASES[k].patch_len) == 0 && eng_steps_count() == 2);
            m0 = eng_steps_module(0);
            m1 = eng_steps_module(1);
            for (k = 0; k < 2; k++) {
                uint32_t m = (uint32_t)(k ? m1 : m0);
                eng_set_param(m, STEPS_P_LEN, (3 + k) << 16);
                eng_set_param(m, STEPS_P_RATE, 4 << 16);
                eng_set_param(m, STEPS_P_DIR, 0);
            }
            eng_song_set(0);
            eng_pattern_set(0);
            ff_clock();
            sw_run(100, 0, 1, 33, at, nn);              /* (pattern 2 chosen at step 5.5) */
            check("pattern 2 chosen at step 5.5 with a 3-step and a 4-step track: both take it at step 8, where the 4-step "
                  "track's pass ends (before #1899: 6 and 8)", sw_at_ticks(at[0], nn[0], PAT, 1) && sw_at_ticks(at[1], nn[1], PAT, 1));
            eng_pattern_set(0);
            ff_clock();
            while (eng_song_len(0) > 0)
                (void)eng_song_delete(0, 0);
            (void)eng_song_put(0, 0, 0, 0);             /* (P1, then P1 twice) */
            (void)eng_song_put(0, 1, 0 | 1u << 6, 0);
            eng_song_set(1);
            sw_run(150, 1, 0, 0, at, nn);
            check("a song of P1, then P1 x2: both tracks move to each entry together, where the 4-step track's passes of it "
                  "end (steps 4, 12, 16, 24)", sw_at_ticks(at[0], nn[0], SONG, 4) && sw_at_ticks(at[1], nn[1], SONG, 4));
            if (!sw_at_ticks(at[0], nn[0], SONG, 4) || !sw_at_ticks(at[1], nn[1], SONG, 4))
                printf("      (track 1: %d changes, the first at %d; track 2: %d, %d)\n", nn[0], at[0][0], nn[1], at[1][0]);
            sw_run(80, 1, 2, 30, at, nn);               /* (entry 01 cued at step 5, entry 02's first pass) */
            check("entry 01 cued on the SONG page while entry 02 (x2) plays: both tracks take it where the 4-step track's pass "
                  "ends (step 8), its second pass left out", sw_at_ticks(at[0], nn[0], CUE, 3) && sw_at_ticks(at[1], nn[1], CUE, 3));
            ok = eng_song_cued() < 0;
            check("  and the cue is spent", ok);
            (void)eng_song_put(0, 2, 1, 2);             /* (then P2, P1 x4) */
            (void)eng_song_put(0, 3, 0 | 2u << 6, -3);
            song_starts("a song of P1, P1 x2, P2, P1 x4, a 3-step and a 4-step track", 0);
            ff_suite("a song of P1, P1 x2, P2, P1 x4, a 3-step and a 4-step track (#1899)", 21);
            eng_set_param((uint32_t)m0, STEPS_P_RATE, 6 << 16);   /* (3 steps of 1/32 against 7 of 1/64: the switch half a */
            eng_set_param((uint32_t)m1, STEPS_P_LEN, 7 << 16);    /* tick after a tick) */
            eng_set_param((uint32_t)m1, STEPS_P_RATE, 8 << 16);
            ff_suite("the same song, 3 steps of 1/32 against 7 of 1/64 (#1899)", 21);
            eng_song_set(0);
        }
        check("the 808 Kit loads again", factory_load("808 Kit") == 0);
        eng_set_param((uint32_t)eng_find(T_FM1), FM1_P_TEMPO, 120 << 16);
        trk_mod = eng_steps_module(0);
        last_pos = -1;
        host_t = (double)samples;                   /* (the suites rendered without the host: its time goes on from here) */
    }

    reset();                                        /* the host goes away while the transport runs: the FM-1 waits for it */
    host_start(24, 96);
    host_wait_ms(3000);
    sim_host();
    check("no clock for 3 s while the transport runs: still on MIDI clock, waiting", eng_transport_running() && eng_clock_is_external());
    {
        int p = eng_steps_pos((uint32_t)trk_mod);
        host_wait_ms(1000);
        sim_host();
        check("  and the steps wait with it", eng_steps_pos((uint32_t)trk_mod) == p);
    }
    eng_transport(0);                               /* PLAY stops it (panel.c) */
    host_wait_ms(100);
    sim_host();
    check("PLAY stops it: the FM-1's own tempo again at once", !eng_clock_is_external());

    reset();                                        /* clock without Start: the tempo follows, half a second after the last
                                                     * tick the FM-1's own again (D-452) */
    host_ticks(48);
    sim_host();
    check("clock while stopped: MIDI clock drives the tempo", eng_clock_is_external() && !eng_transport_running());
    host_wait_ms(400);
    sim_host();
    check("  0.4 s after the last tick: still", eng_clock_is_external());
    host_wait_ms(200);
    sim_host();
    check("  0.6 s after: the FM-1's own tempo again", !eng_clock_is_external());

    reset();                                        /* Start with no clock (a host sending its transport only): after 150 ms
                                                     * waiting for a first clock, the FM-1's own tempo (120 bpm: a sixteenth
                                                     * 125 ms) */
    from = log_n;
    host_send(0xFAu, 0, 0);
    host_wait_ms(140);
    sim_host();
    check("Start with no clock: 140 ms on, still waiting for a first clock", eng_run_ticks() < 0 && log_n == from);
    host_wait_ms(860);
    sim_host();
    snprintf(what, sizeof what, "  then the FM-1's own tempo (%d steps in the second's last 850 ms)", log_n - from);
    check(what, eng_run_ticks() >= 0 && !eng_clock_is_external() && log_n - from >= 7 && log_n - from <= 8);

    reset();                                        /* CLOCK IN and TRANSPORT IN (#596): each alone, both off */
    cfg.transport_in = 0;
    host_start(24, 96);
    check("TRANSPORT IN off: the clock is followed, Start is not", !eng_transport_running() && eng_clock_is_external());
    eng_transport(1);                               /* (PLAY: the FM-1's own transport, on the host's clock) */
    host_ticks(1);
    sim_host();
    mid = log_n;
    host_ticks(96);
    sim_to(host_t - host_per + 3 * HALF);
    check("  PLAY starts it on the host's next clock, and it runs on the host's tempo", eng_transport_running() && eng_clock_is_external()
          && eng_run_ticks() == 96 && log_n - mid >= 15);
    host_send(0xFCu, 0, 0);
    host_ticks(24);
    sim_host();
    check("  the host's Stop is not followed either", eng_transport_running());
    eng_transport(0);
    cfg.transport_in = 1;

    reset();
    cfg.clock_in = 0;
    host_start(24, 0);
    host_wait_ms(10);
    sim_host();
    check("CLOCK IN off: Start is followed at once, on the FM-1's own tempo", eng_transport_running() && eng_run_ticks() >= 0
          && !eng_clock_is_external());
    host_ticks(96);
    sim_host();
    check("  the host's clock is not", !eng_clock_is_external());
    host_send(0xFCu, 0, 0);
    host_send(0xF2u, 37, 0);
    host_send(0xFBu, 0, 0);
    host_wait_ms(10);                               /* (a block stopped, then the start: less than a tick at 120 bpm) */
    sim_host();
    snprintf(what, sizeof what, "  Song Position 37 + Continue: from there at once, step 5 of 16 (run ticks %d, step %d)",
             eng_run_ticks(), eng_steps_pos((uint32_t)trk_mod));
    check(what, eng_transport_running() && eng_run_ticks() == 222 && eng_steps_pos((uint32_t)trk_mod) == 37 % 16);
    host_send(0xFCu, 0, 0);
    host_wait_ms(10);
    sim_host();
    check("  Stop is followed", !eng_transport_running());

    reset();
    cfg.transport_in = 0;                           /* (CLOCK IN still off) */
    host_start(24, 96);
    check("CLOCK IN and TRANSPORT IN off: neither clock nor Start is followed", !eng_transport_running() && !eng_clock_is_external());
    cfg.clock_in = 1;
    cfg.transport_in = 1;

    {   /* the log (DIAG 140..142, tools/m1_link.py midilog): what came in, in order, with its time and the engine's state;
         * steady clocks folded into one entry, an irregular one its own; frozen CIN_LOG_AFTER messages after a Stop,
         * running again with a Start; the newest CIN_LOG_N entries kept */
        uint8_t o[32];
        uint32_t h[8], n, i, k2, ok, clocks, stall_seen = 0;
        cin_ent_t got[CIN_LOG_N];
        reset();
        cin_log_diag(CIN_LOG_PAGE + 2u, o);
        host_send(0xF2u, 3, 0);
        host_send(0xFAu, 0, 0);
        host_ticks(20);
        host_wait_ms(100);                          /* (a stall: the next clock comes late, in an entry of its own) */
        host_ticks(10);
        host_send(0xFCu, 0, 0);
        host_ticks(100);                            /* (clock while stopped: 64 of it logged, then the log waits) */
        sim_host();
#define READ_LOG()                                                                                                     \
        do {                                                                                                           \
            cin_log_diag(CIN_LOG_PAGE, o);                                                                             \
            for (i = 0; i < 8u; i++)                                                                                   \
                h[i] = (uint32_t)o[4 * i] | (uint32_t)o[4 * i + 1] << 8 | (uint32_t)o[4 * i + 2] << 16 | (uint32_t)o[4 * i + 3] << 24; \
            for (n = 0; n < h[2]; n += 4u) {                                                                           \
                cin_log_diag(CIN_LOG_PAGE + 1u, o);                                                                    \
                for (i = 0; i < 4u && n + i < CIN_LOG_N; i++) {                                                        \
                    const uint8_t *p = o + 8u * i;                                                                     \
                    got[n + i].us = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; \
                    got[n + i].v = (uint16_t)(p[4] | p[5] << 8);                                                       \
                    got[n + i].st = p[6];                                                                              \
                    got[n + i].fl = p[7];                                                                              \
                }                                                                                                      \
            }                                                                                                          \
        } while (0)
        READ_LOG();
        snprintf(what, sizeof what, "the MIDI log: %u messages (want 97: Song Position, Start, 30 clocks, Stop, 64 clocks) in %u entries, frozen %u",
                 h[0], h[2], h[3]);
        check(what, h[0] == 97u && h[3] == 1u && h[1] == CIN_LOG_N && h[2] < 16u);
        ok = got[0].st == 0xF2u && got[0].v == 3u && got[1].st == 0xFAu;
        for (i = 2, clocks = 0; i < h[2] && got[i].st == 0xF8u; i++) {
            clocks += 1u + (got[i].fl >> 3);
            if (i > 2u && got[i].us - got[i - 1u].us > 120000u)   /* (100 ms + a tick after the run's last clock) */
                stall_seen = 1;
        }
        ok &= clocks == 30u && i < h[2] && got[i].st == 0xFCu;
        for (k2 = i + 1u, clocks = 0; k2 < h[2]; k2++)
            clocks += got[k2].st == 0xF8u ? 1u + (got[k2].fl >> 3) : 0u;
        check("  in order: Song Position 3, Start, 30 clocks, Stop, 64 clocks; steady ones folded", ok && clocks == 64u);
        check("  the clock after the stall in an entry of its own; the transport seen running on MIDI clock",
              stall_seen && (got[3].fl & 7u) == 7u);
        host_send(0xFAu, 0, 0);                     /* a Start: logging again */
        host_ticks(5);
        sim_host();
        READ_LOG();
        check("  a Start after it: the log runs again (103 messages)", h[0] == 103u && h[3] == 0u);
        for (k2 = 0; k2 < 300u; k2++) {             /* irregular clocks: none folds, the ring goes round */
            host_ticks(1);
            if (k2 & 1u)
                host_wait_ms(15);
        }
        sim_host();
        READ_LOG();
        for (i = 1, ok = 1; i < h[2]; i++)
            ok &= got[i].us > got[i - 1u].us;
        snprintf(what, sizeof what, "  300 irregular clocks: the newest %u entries kept, oldest to newest (%u messages)", h[2], h[0]);
        check(what, h[0] == 403u && h[2] == CIN_LOG_N && ok && got[CIN_LOG_N - 1].st == 0xF8u);
        cin_log_diag(CIN_LOG_PAGE + 2u, o);
        READ_LOG();
        check("  DIAG 142 empties it", h[0] == 0u && h[2] == 0u);
    }


    delay_suite();
    jitter_suite();
    downbeat_suite();
    link_suite();
    once_end_suite();
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
