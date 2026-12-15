/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MIDI clock out and transport out (#473, #596, firmware/src/clock_out.h) on the host: the engine renders half buffers as
 * the audio ISR does, the 2 kHz timer hands the messages on, and the test counts and times the ticks against the tempo:
 * several tempos, a tempo change mid-run, the global tempo against the patch's, Start / Stop with PLAY, Song Position +
 * Continue with PLAY from a SONG page entry, MIDI clock in (no clock out while it drives, the FM-1's own again after its
 * timeout), CLOCK OUT off, TRANSPORT OUT off, MIDI OUT off (none of it changes), a host that stops reading (its ticks
 * still reach Bluetooth, D-1868).
 *   tools/clock_out_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/engine.c"
#include "../src/presets.h"

#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#define FM1_TICKS_PER_US 24u
#define HALF 128u
static struct {
    uint8_t midi_out, clock_out, transport_out;
} cfg = {1, 1, 1};

/* usb.c's MIDI out ring: a host that reads (`reading`) takes every packet at once; the log keeps each byte and its time */
#define MQ 64u
static uint32_t mo_w, mo_r;
static int reading = 1;
static uint32_t now_t;                              /* the simulated TIMER4 (24 MHz) */
#define LOGN 200000
static uint8_t log_b[LOGN];
static uint32_t log_t[LOGN], log_p[LOGN];          /* (the status byte, its time, the whole USB MIDI packet) */
static int log_n;
/* usb.c midi_out_ble: midi_ble.c's ring while FM-1 LINK or a Bluetooth central listens; the clock ticks it got */
static uint32_t ble_ticks;
static void midi_out_ble(uint32_t pkt) { ble_ticks += pkt == (0x0Fu | 0xF8u << 8); }
static void midi_out_event(uint32_t pkt)
{
    midi_out_ble(pkt);
    if (mo_w - mo_r < MQ)
        mo_w++;
    if (log_n < LOGN) {
        log_b[log_n] = (uint8_t)(pkt >> 8);
        log_t[log_n] = now_t;
        log_p[log_n] = pkt;
        log_n++;
    }
}
/* FM-1 LINK's words (midi_ble.c lk_token): logged with their kind (engine.h ENG_TOK_*: 0x10, 0x20, 0x30) as the byte */
static void link_word(uint32_t p)
{
    if (log_n < LOGN) {
        log_b[log_n] = (uint8_t)(p & 0xF0u);
        log_t[log_n] = now_t;
        log_p[log_n] = p;
        log_n++;
    }
}
#define CO_LINK_TOKEN(p) link_word(p)
#include "../src/clock_out.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static int32_t l[HALF], r[HALF];
static uint64_t samples;                            /* samples rendered so far */
static int run_engine = 1;
static void bs_before(uint32_t t0);                 /* (broadcast sync's follower, below: the main loop's passes) */
static void bs_after(uint32_t heard);               /* (.. each tick the render placed, judged) */
static int bs_on;
/* `ms` of audio: a half buffer at a time as the ISR does (its start at the sample clock's time, plus a little jitter of
 * its own as on the device), the timer at 2 kHz between */
static void play_ms(uint32_t ms)
{
    uint64_t end = samples + (uint64_t)ms * ENG_SR / 1000u;
    static uint32_t next_poll;
    while (samples < end) {
        uint32_t t0 = (uint32_t)(samples * 1000000u / ENG_SR * FM1_TICKS_PER_US), t_next;
        now_t = t0 + (uint32_t)(rand() % 20) * FM1_TICKS_PER_US;   /* the ISR starts up to 20 us late */
        if (bs_on)
            bs_before(now_t);
        if (run_engine) {
            if (bs_on)                              /* (audio.c: the half is heard a half buffer after the ISR's start) */
                eng_clock_heard(now_t + (uint32_t)((uint64_t)HALF * 24000000u / ENG_SR));
            eng_render(l, r, HALF);
            if (bs_on)
                bs_after(now_t + (uint32_t)((uint64_t)HALF * 24000000u / ENG_SR));
        }
        clk_out_block(now_t, run_engine);
        samples += HALF;
        t_next = (uint32_t)(samples * 1000000u / ENG_SR * FM1_TICKS_PER_US);
        while ((int32_t)(next_poll - t_next) < 0) {
            now_t = next_poll;
            clk_out_poll(now_t);
            if (reading)
                mo_r = mo_w;
            next_poll += 500u * FM1_TICKS_PER_US;
        }
    }
}

static int count(int from, uint8_t b)
{
    int i, n = 0;
    for (i = from; i < log_n; i++)
        n += log_b[i] == b;
    return n;
}
static int first(int from, uint8_t b)
{
    int i;
    for (i = from; i < log_n; i++)
        if (log_b[i] == b)
            return i;
    return -1;
}
/* the ticks since `from`: their mean period and the largest deviation of a period from it, in us */
static void periods(int from, double *mean, double *dev)
{
    int i, prev = -1, n = 0;
    double sum = 0, worst = 0;
    for (i = from; i < log_n; i++)
        if (log_b[i] == 0xF8u) {
            if (prev >= 0) {
                sum += (double)(uint32_t)(log_t[i] - log_t[prev]) / FM1_TICKS_PER_US;
                n++;
            }
            prev = i;
        }
    *mean = n ? sum / n : 0;
    prev = -1;
    for (i = from; i < log_n; i++)
        if (log_b[i] == 0xF8u) {
            if (prev >= 0) {
                double d = (double)(uint32_t)(log_t[i] - log_t[prev]) / FM1_TICKS_PER_US - *mean;
                if (d < 0)
                    d = -d;
                if (d > worst)
                    worst = d;
            }
            prev = i;
        }
    *dev = worst;
}
/* factory patch k (presets.h, packed) loaded: 0, else -1 */
static int factory_load(uint32_t k)
{
    static uint8_t bin[4096];
    if (lz_unpack(PRESET_LIST[k].lz, PRESET_LIST[k].lz_len, bin, sizeof bin) != (int32_t)PRESET_LIST[k].len)
        return -1;
    return eng_load(bin, PRESET_LIST[k].len) ? -1 : 0;
}
static int load_factory(void)
{
    uint32_t k;
    for (k = 0; k < N_PRESETS; k++)
        if (factory_load(k) == 0 && eng_find(T_FM1) >= 0)
            return (int)k;
    return -1;
}
static void set_tempo(uint32_t bpm) { eng_set_param((uint32_t)eng_find(T_FM1), FM1_P_TEMPO, (int32_t)(bpm << 16)); }
/* PLAY as panel.c play_toggle does it: the request, then the transport */
static void play(int run)
{
    clk_out_play(run ? 0xFAu : 0xFCu, 0u);
    eng_transport(run);
}

/* Bluetooth broadcast sync's follower (ble_sync.h; ble_sync_fw.h bsy_follow, D-1399): the leader's line as the filter
 * holds it, and the main loop's pass every bs_loop_us handing the engine each tick BSY_AHEAD (12 ms) before it is due,
 * as bsy_follow does. Each tick the engine takes is judged where it plays (its sample, heard) against the line. The
 * 1.43.0 rig run (b2, b3) found them up to a block early: the engine put a tick handed before its block on the block's
 * first sample */
#include "../src/ble_sync.h"
static struct bs_fol bf;
static struct bs_play bp;
static uint32_t bs_next, bs_loop_us, bs_starts, bs_stops;
static double bs_worst, bs_sum;
static int bs_n;
static void bs_before(uint32_t t0)
{
    while ((int32_t)(bs_next - t0) < 0) {
        uint32_t now = bs_next, d = bs_plan(&bf, &bp, now, eng_transport_running()), k, s, t = 0, tt = 0, n = 0, from = 0;
        bs_next += bs_loop_us * FM1_TICKS_PER_US;
        if (d & BS_DO_LOCK) {
            eng_clock_follow(0u, 0u, 0u, 0u);
            eng_clock_external(1);
        }
        if (d & BS_DO_STOP) {
            eng_transport(0);
            clk_out_play(0xFCu, 0u);
            bs_stops++;
        }
        for (k = 0; k < 8u && (s = bs_tick(&bf, &bp, now, 12000u * FM1_TICKS_PER_US, &t, &from)); k++) {
            if (s == 2u) {
                eng_transport_at(from, 1);
                clk_out_play(from ? 0xFBu : 0xFAu, from / 6u);
                bs_starts++;
            }
            n = eng_clock_tick();
            tt = t;
        }
        if (k) {
            uint32_t per = bf.p >> 8;
            eng_clock_follow(n, tt, per, (1u + 60000u * FM1_TICKS_PER_US / (per | 1u)) | (cfg.clock_out ? ENG_FOL_RELAY : 0u));
        }
    }
}
/* (the render's ticks are CLOCK OUT's, which the follower relays: each one's sample against the line's nearest tick) */
static void bs_after(uint32_t heard)
{
    uint32_t k;
    for (k = 0; k < cko.n; k++) {
        uint32_t h = heard + (uint32_t)((uint64_t)cko.off[k] * 24000000u / ENG_SR), p = bs_pos_at(&bf, h);
        double e = (double)(int32_t)(h - bs_time_of(&bf, (p + 128u) & ~255u)) / FM1_TICKS_PER_US;
        bs_sum += e;
        bs_n++;
        if ((e < 0 ? -e : e) > bs_worst)
            bs_worst = e < 0 ? -e : e;
    }
}
static void bs_judged(void)
{
    bs_worst = bs_sum = 0;
    bs_n = 0;
}

int main(void)
{
    static const uint32_t TEMPOS[] = {20, 60, 120, 133, 174, 300};
    uint32_t k;
    int at;
    double mean, dev;
    char what[160];
    check("a factory patch with Main loads", load_factory() >= 0);
    eng_tempo_global(0);                            /* TEMPO: PATCH */

    for (k = 0; k < sizeof TEMPOS / sizeof TEMPOS[0]; k++) {   /* stopped: the clock goes out all the time, at the tempo */
        uint32_t bpm = TEMPOS[k], secs = bpm < 60u ? 12u : 6u, want = bpm * 24u * secs / 60u;
        int n;
        set_tempo(bpm);
        play_ms(500);
        at = log_n;
        play_ms(secs * 1000u);
        n = count(at, 0xF8u);
        periods(at, &mean, &dev);
        snprintf(what, sizeof what, "%u bpm, stopped: %d ticks in %u s (want %u +-1), period %.1f us (want %.1f), "
                 "largest deviation %.0f us", bpm, n, secs, want, mean, 60e6 / (bpm * 24.0), dev);
        check(what, abs(n - (int)want) <= 1 && mean > 60e6 / (bpm * 24.0) - 30.0 && mean < 60e6 / (bpm * 24.0) + 30.0
              && dev <= 520.0);
    }

    set_tempo(120);                                 /* a tempo change mid-run */
    play_ms(500);
    at = log_n;
    play_ms(2000);
    set_tempo(180);
    play_ms(2000);
    snprintf(what, sizeof what, "120 then 180 bpm, 2 s each: %d ticks (want %d +-2)", count(at, 0xF8u), 96 + 144);
    check(what, abs(count(at, 0xF8u) - 240) <= 2);
    periods(log_n - 30, &mean, &dev);
    check("after the change the period is 180 bpm's", mean > 13888.9 - 30 && mean < 13888.9 + 30);

    eng_tempo_global(140);                          /* TEMPO: GLOBAL at 140; the patch keeps its own (180) */
    play_ms(300);
    at = log_n;
    play_ms(3000);
    snprintf(what, sizeof what, "the global tempo (140) over the patch's (180): %d ticks in 3 s (want 168 +-1)", count(at, 0xF8u));
    check(what, abs(count(at, 0xF8u) - 168) <= 1);
    eng_tempo_global(0);
    play_ms(300);
    at = log_n;
    play_ms(3000);
    snprintf(what, sizeof what, "TEMPO: PATCH again: the patch's 180, %d ticks in 3 s (want 216 +-1)", count(at, 0xF8u));
    check(what, abs(count(at, 0xF8u) - 216) <= 1);

    set_tempo(120);                                 /* Start: just before the start's tick 0, which is the start's sample */
    play_ms(507);
    at = log_n;
    {
        uint64_t s0 = samples;
        uint32_t want_t;
        int fa, f8;
        play(1);
        play_ms(1000);
        fa = first(at, 0xFAu);
        f8 = fa >= 0 ? first(fa, 0xF8u) : -1;
        want_t = (uint32_t)((s0 + CO_LAT_SAMPLES) * 1000000u / ENG_SR * FM1_TICKS_PER_US);
        check("PLAY: one Start, then a tick", count(at, 0xFAu) == 1 && fa >= 0 && f8 == fa + 1);
        snprintf(what, sizeof what, "the Start and its tick 0 leave together, %.0f us after the start's sample sounds",
                 f8 >= 0 ? (double)(int32_t)(log_t[f8] - want_t) / FM1_TICKS_PER_US : -1.0);
        check(what, f8 >= 0 && log_t[f8] == log_t[fa] && (int32_t)(log_t[f8] - want_t) >= 0
              && (int32_t)(log_t[f8] - want_t) <= 600 * (int32_t)FM1_TICKS_PER_US);
        snprintf(what, sizeof what, "running: 48 ticks a second from the Start's tick 0 (%d in 1 s)", count(fa, 0xF8u));
        check(what, count(fa, 0xF8u) == 48 || count(fa, 0xF8u) == 49);
        check("the ticks out count as the tracks do (tick 0, then the engine's run ticks; the last may still wait)",
              count(fa, 0xF8u) == eng_run_ticks() + 1 || count(fa, 0xF8u) == eng_run_ticks());
    }
    at = log_n;
    play(0);
    play_ms(1000);
    check("PLAY again: one Stop, and the clock goes on", count(at, 0xFCu) == 1 && count(at, 0xFAu) == 0
          && abs(count(at, 0xF8u) - 48) <= 1);
    at = log_n;                                     /* PLAY from a SONG page entry (#596): Song Position, Continue, tick 0 */
    {
        int f2, fb;
        clk_out_play(0xFBu, 300u);                  /* (a position past 127: both data bytes) */
        eng_transport_at(300u * 6u, 0);
        play_ms(1000);
        f2 = first(at, 0xF2u);
        fb = f2 >= 0 ? first(f2, 0xFBu) : -1;
        check("PLAY from a song entry: Song Position 300 (44, 2), Continue and its tick 0 leave together; no Start",
              f2 >= 0 && fb == f2 + 1 && log_b[fb + 1] == 0xF8u && log_t[f2] == log_t[fb] && log_t[fb] == log_t[fb + 1]
              && log_p[f2] == (0x03u | 0xF2u << 8 | 44u << 16 | 2u << 24) && count(at, 0xFAu) == 0);
        snprintf(what, sizeof what, "  the run ticks count from the position: tick 1800 is the Continue's tick 0 (%d after 1 s)", eng_run_ticks());
        check(what, eng_run_ticks() >= 1800 + 47 && eng_run_ticks() <= 1800 + 49);
        play(0);
        play_ms(200);
    }

    at = log_n;                                     /* the ISR before the transport: the Start still goes out with the edge */
    clk_out_play(0xFAu, 0u);
    play_ms(3);
    eng_transport(1);
    play_ms(500);
    check("a Start asked a render early waits for the engine's start", count(at, 0xFAu) == 1 && log_b[first(at, 0xFAu) + 1] == 0xF8u
          && log_t[first(at, 0xFAu)] == log_t[first(at, 0xFAu) + 1]);
    play(0);
    play_ms(200);

    at = log_n;                                     /* no engine (a patch being loaded): Start / Stop still go, a little later */
    run_engine = 0;
    play(1);
    play_ms(100);
    check("no render: no ticks, and the Start goes out after a few halves", count(at, 0xF8u) == 0 && count(at, 0xFAu) == 1);
    play(0);
    play_ms(100);
    run_engine = 1;
    play_ms(100);

    cfg.clock_out = 0;                              /* CLOCK OUT off: no ticks, Start / Stop still go */
    at = log_n;
    play_ms(1000);
    play(1);
    play_ms(500);
    play(0);
    play_ms(100);
    check("CLOCK OUT off: no ticks; Start and Stop still go out", count(at, 0xF8u) == 0 && count(at, 0xFAu) == 1 && count(at, 0xFCu) == 1);
    cfg.clock_out = 1;
    cfg.transport_out = 0;                          /* TRANSPORT OUT off (#596): the clock, no Start / Continue / Stop */
    at = log_n;
    play_ms(500);
    play(1);
    play_ms(500);
    play(0);
    clk_out_play(0xFBu, 4u);
    eng_transport_at(24u, 0);
    play_ms(300);
    play(0);
    play_ms(100);
    snprintf(what, sizeof what, "TRANSPORT OUT off: the clock goes on (%d ticks in 1.4 s, each start's tick 0 too), no Start, "
             "Continue, Song Position or Stop", count(at, 0xF8u));
    check(what, count(at, 0xF8u) >= 66 && count(at, 0xF8u) <= 70 && count(at, 0xFAu) == 0 && count(at, 0xFCu) == 0
          && count(at, 0xFBu) == 0 && count(at, 0xF2u) == 0);
    cfg.transport_out = 1;
    cfg.midi_out = 0;                               /* MIDI OUT off: the panel's controls only (#596), clock and Start / */
    at = log_n;                                     /* Stop go on */
    play_ms(1000);
    play(1);
    play_ms(500);
    play(0);
    play_ms(100);
    check("MIDI OUT off: the clock, Start and Stop still go out (#596)", abs(count(at, 0xF8u) - 77) <= 2 && count(at, 0xFAu) == 1
          && count(at, 0xFCu) == 1);
    cfg.midi_out = 1;

    {                                               /* play once (#632): the engine starts and stops the transport itself */
        int fa;
        for (k = 0; k < N_PRESETS && strcmp(PRESET_LIST[k].name, "808 KIT"); k++)
            ;
        check("the 808 Kit loads (play once)", k < N_PRESETS && factory_load(k) == 0);
        set_tempo(120);
        play_ms(300);
        at = log_n;
        eng_play_once();
        play_ms(1900);
        check("play once: no Start during the count-in (a bar: 2 s at 120 bpm), the clock goes on", count(at, 0xFAu) == 0
              && abs(count(at, 0xF8u) - 91) <= 2);
        play_ms(300);
        fa = first(at, 0xFAu);
        check("play once: then a Start, unasked, and tick 0 with it", count(at, 0xFAu) == 1 && fa >= 0 && log_b[fa + 1] == 0xF8u
              && log_t[fa + 1] == log_t[fa]);
        play_ms(2200);
        check("play once: after the pattern's pass a Stop, unasked, and the transport stopped", count(at, 0xFCu) == 1
              && first(at, 0xFCu) > fa && !eng_transport_running());
        {                                           /* (the ticks from tick 0 to the Stop: the pass's, whole bars, and not the
                                                     * next pass's tick 0, which a follower on this clock would play; the
                                                     * Stop with the pass's last tick, a tick before the transport stops, so an
                                                     * FM-1 that follows has it before it would play that tick 0: n4) */
            int st = first(at, 0xFCu), i, n = 0, nx;
            for (i = fa; st >= 0 && i < st; i++)
                n += log_b[i] == 0xF8u;
            nx = st >= 0 ? first(st, 0xF8u) : -1;
            snprintf(what, sizeof what, "  the Stop right after the pass's last tick: %d ticks from tick 0 (whole bars; a follower plays "
                     "no step of a next pass), due with it, the next tick %.1f ms on (tick 96 not sent)", n,
                     nx >= 0 ? (double)(int32_t)(log_t[nx] - log_t[st]) / FM1_TICKS_PER_US / 1000.0 : 0.0);
            check(what, n > 0 && n % 96 == 0 && log_b[st - 1] == 0xF8u && log_t[st] == log_t[st - 1] && nx >= 0
                  && abs((int32_t)(log_t[nx] - log_t[st]) / (int32_t)FM1_TICKS_PER_US - 41667) < 600);
        }
        at = log_n;
        eng_play_once();
        play_ms(500);
        play(0);                                    /* PLAY in the count-in (this helper asks for its Stop) */
        play_ms(3000);
        check("play once ended in the count-in: no Start, and no Stop but the one PLAY asked for", count(at, 0xFAu) == 0 && count(at, 0xFCu) == 1);
        check("a factory patch with Main loads again", load_factory() >= 0);
    }

    {   /* FM-1 LINK's lead (D-1859, #1855): PLAY starts on a tick of the clock that goes on, at least the lead after it, and
         * the word goes out first with the ticks to it; the Start right before that tick, as before */
        const uint32_t lead = 1026u;                /* (23.25 ms: an 11.25 ms interval and 12 ms) */
        double lead_us = lead * 1e6 / ENG_SR;
        int ph, ok_k = 1, ok_lead = 1, ok_grid = 1, ok_run = 1, worst_lat = 0;
        set_tempo(120);
        eng_start_lead(lead);
        for (ph = 0; ph < 8; ph++) {
            int w, fa, t0, i, n = 0;
            play_ms(503u + 3u * (uint32_t)ph);
            at = log_n;
            play(1);
            {
                uint32_t press = now_t;
                play_ms(1000);
                w = first(at, 0x20u);
                fa = first(at, 0xFAu);
                t0 = fa >= 0 ? first(fa, 0xF8u) : -1;
                if (w < 0 || fa < 0 || t0 < 0) {
                    ok_k = 0;
                    continue;
                }
                for (i = w; i <= t0; i++)
                    n += log_b[i] == 0xF8u;
                ok_k &= n == (int)((log_p[w] >> 8) & 0x3Fu) && t0 == fa + 1 && log_t[fa] == log_t[t0];
                ok_lead &= (double)(int32_t)(log_t[t0] - log_t[w]) / FM1_TICKS_PER_US >= lead_us - 30.0;
                if ((int32_t)(log_t[t0] - press) / (int32_t)FM1_TICKS_PER_US > worst_lat)
                    worst_lat = (int32_t)(log_t[t0] - press) / (int32_t)FM1_TICKS_PER_US;
                periods(at, &mean, &dev);
                ok_grid &= dev <= 520.0 && mean > 20833.3 - 30 && mean < 20833.3 + 30;
                ok_run &= count(t0, 0xF8u) == eng_run_ticks() + 1 || count(t0, 0xF8u) == eng_run_ticks();
            }
            play(0);
            play_ms(100);
        }
        check("lead: PLAY's word, then Start and tick 0 together on the k-th tick after it, at any phase", ok_k);
        check("  the word at least the lead before tick 0", ok_lead);
        snprintf(what, sizeof what, "  the clock unbroken across the start (no tick moved), the run ticks counted from tick 0; "
                 "tick 0 at most %d us after PLAY (the lead and a tick: %.0f)", worst_lat, lead_us + 20833.3 + 3000.0);
        check(what, ok_grid && ok_run && worst_lat <= (int)(lead_us + 20833.3 + 3000.0));

        at = log_n;                                 /* REC from a stop: the word carries its count-in, and the Bar Marker */
        play(1);                                    /* goes between the Start and tick 0 */
        eng_count_in(eng_ticks(), 1u);
        play_ms(1000);
        {
            int w = first(at, 0x20u), fa = first(at, 0xFAu), mk = first(at, 0x10u);
            check("lead: REC from a stop: the word says one bar of count-in; Start, Bar Marker (bar 0), tick 0",
                  w >= 0 && ((log_p[w] >> 14) & 3u) == 1u && !((log_p[w] >> 16) & 1u) && fa >= 0 && mk == fa + 1
                  && log_b[mk + 1] == 0xF8u && ((log_p[mk] >> 8) & 0x7Fu) == 1u);
        }
        at = log_n;                                 /* REC while running: the Bar Marker after the tick before the bar line */
        eng_count_in(eng_ticks(), 2u);
        play_ms(3000);
        {
            int mk = first(at, 0x10u), i, n = 0, start = -1;
            for (i = log_n - 1; i >= 0 && start < 0; i--)
                if (log_b[i] == 0xFAu)
                    start = i + 1;
            for (i = start; i >= 0 && i < mk; i++)
                n += log_b[i] == 0xF8u;
            snprintf(what, sizeof what, "lead: REC while running: a Bar Marker of two bars right before a bar line's tick (run tick %d)", n);
            check(what, mk >= 0 && ((log_p[mk] >> 8) & 0x7Fu) == 2u && log_b[mk + 1] == 0xF8u && n > 0 && n % 96 == 0
                  && count(at, 0x10u) == 1);
        }
        at = log_n;                                 /* the catch-up: Song Position and Continue before a sixteenth's tick */
        eng_link_catch();
        play_ms(300);
        {
            int c = first(at, 0x30u), i, n = 0, start = -1;
            for (i = at - 1; i >= 0 && start < 0; i--)
                if (log_b[i] == 0xFAu)
                    start = i + 1;
            for (i = start; i >= 0 && i < c; i++)
                n += log_b[i] == 0xF8u;
            snprintf(what, sizeof what, "the catch-up while running: Song Position %u, then the tick it names (run tick %d)",
                     c >= 0 ? (log_p[c] >> 8) & 0x3FFFu : 0u, n);
            check(what, c >= 0 && count(at, 0x30u) == 1 && log_b[c + 1] == 0xF8u && (int)((log_p[c] >> 8) & 0x3FFFu) * 6 == n);
        }
        play(0);
        play_ms(200);
        at = log_n;
        eng_link_catch();
        play_ms(300);
        check("  stopped: no catch-up", count(at, 0x30u) == 0);

        for (k = 0; k < N_PRESETS && strcmp(PRESET_LIST[k].name, "808 KIT"); k++)
            ;
        check("the 808 Kit loads (play once, lead)", k < N_PRESETS && factory_load(k) == 0);
        set_tempo(120);
        play_ms(311);
        at = log_n;                                 /* play once: beat 1 on the k-th tick after the word, the Bar Marker */
        eng_play_once();                            /* after the tick before it, the Start a bar of ticks on */
        play_ms(2600);
        {
            int w = first(at, 0x20u), mk = first(at, 0x10u), fa = first(at, 0xFAu), i, n = 0, b1 = -1;
            for (i = w; w >= 0 && i < log_n && b1 < 0; i++)
                if (log_b[i] == 0xF8u && ++n == (int)((log_p[w] >> 8) & 0x3Fu))
                    b1 = i;
            n = 0;
            for (i = b1; b1 >= 0 && fa >= 0 && i < fa; i++)
                n += log_b[i] == 0xF8u;
            periods(at, &mean, &dev);
            snprintf(what, sizeof what, "lead: play once: the word (one bar, play once), the Bar Marker right before beat 1, the "
                     "Start a bar (%d ticks) on; the clock unbroken (%.0f us at worst)", n, dev);
            check(what, w >= 0 && ((log_p[w] >> 14) & 3u) == 1u && ((log_p[w] >> 16) & 1u) && b1 >= 0
                  && (mk == b1 - 1 || (int)((log_p[w] >> 8) & 0x3Fu) == 1) && fa > b1 && log_b[fa + 1] == 0xF8u && n == 96
                  && dev <= 520.0);
        }
        play_ms(2200);
        {                                           /* play once's end ahead (the 1.42.0 RC's n4): the stop word, then the
                                                     * pass's ticks up to the one it names, which is not sent: the Stop */
            int w = first(at, 0x40u), fa = first(at, 0xFAu), st = first(at, 0xFCu), i, n = 0, k1 = -1;
            if (w >= 0)
                k1 = (int)((log_p[w] >> 8) & 0x3Fu);
            for (i = w; w >= 0 && st >= 0 && i < st; i++)
                n += log_b[i] == 0xF8u;
            snprintf(what, sizeof what, "lead: play once's end: the stop word (k %d) after the Start, then %d ticks and the Stop in "
                     "place of the k-th; %.1f ms ahead of it (the lead %.1f)", k1, n,
                     w >= 0 && st >= 0 ? (double)(int32_t)(log_t[st] - log_t[w]) / FM1_TICKS_PER_US / 1000.0 : 0.0, lead_us / 1000.0);
            check(what, w >= 0 && count(at, 0x40u) == 1 && fa >= 0 && w > fa && st > w && n == k1 - 1
                  && (double)(int32_t)(log_t[st] - log_t[w]) / FM1_TICKS_PER_US >= lead_us);
        }
        play(0);
        play_ms(200);
        /* REC's count-in from a stop (#1893): the word (two bars, the transport after them), beat 1 on its k-th tick, PLAY's
         * Start two bars on */
        at = log_n;
        clk_out_play(0xFAu, 0u);
        eng_count_start(2u, 0u);
        play_ms(4600);
        {
            int w = first(at, 0x20u), fa = first(at, 0xFAu), i, n = 0, b1 = -1;
            for (i = w; w >= 0 && i < log_n && b1 < 0; i++)
                if (log_b[i] == 0xF8u && ++n == (int)((log_p[w] >> 8) & 0x3Fu))
                    b1 = i;
            n = 0;
            for (i = b1; b1 >= 0 && fa >= 0 && i < fa; i++)
                n += log_b[i] == 0xF8u;
            snprintf(what, sizeof what, "lead: REC's count-in from a stop: the word (two bars, the transport after), the Start "
                     "two bars (%d ticks) after beat 1, then running on", n);
            check(what, w >= 0 && ((log_p[w] >> 14) & 3u) == 2u && ((log_p[w] >> 16) & 1u) && b1 >= 0 && fa > b1
                  && log_b[fa + 1] == 0xF8u && n == 192 && count(at, 0xFAu) == 1 && count(at, 0xFCu) == 0 && eng_transport_running());
        }
        play(0);
        play_ms(200);
        check("a factory patch with Main loads again (lead)", load_factory() >= 0);
        set_tempo(120);
        eng_start_lead(0);
        at = log_n;
        play(1);
        play_ms(500);
        play(0);
        play_ms(100);
        check("no lead: no word, the Start at once as before", count(at, 0x20u) == 0 && count(at, 0xFAu) == 1);
        eng_start_lead(lead);
        at = log_n;                                 /* following MIDI clock: no words of its own (nothing sent on) */
        eng_clock_external(1);
        eng_link_catch();
        clk_out_play(0xFAu, 0u);
        eng_transport_at(0u, 1);
        for (k = 0; k < 48u; k++) {
            eng_clock_tick();
            play_ms(21);
        }
        eng_transport(0);
        eng_clock_external(0);
        eng_start_lead(0);
        play_ms(600);
        check("following MIDI clock: no lead, Bar Marker or catch-up goes out", count(at, 0x10u) + count(at, 0x20u) + count(at, 0x30u) == 0);
        {                                           /* REC's count-in from a stop (#1893, eng_count_start): PLAY's Start asked
                                                     * at the press waits through the count-in, then the transport runs on */
            int fa2;
            play_ms(300);
            at = log_n;
            clk_out_play(0xFAu, 0u);
            eng_count_start(1u, 0u);
            play_ms(1900);
            check("REC's count-in from a stop: PLAY's Start waits through the bar, the clock goes on", count(at, 0xFAu) == 0
                  && !eng_transport_running() && abs(count(at, 0xF8u) - 91) <= 2);
            play_ms(300);
            fa2 = first(at, 0xFAu);
            check("  then the Start, and tick 0 with it", count(at, 0xFAu) == 1 && fa2 >= 0 && log_b[fa2 + 1] == 0xF8u
                  && log_t[fa2 + 1] == log_t[fa2]);
            play_ms(4000);
            check("  the transport runs on past the pattern's pass: no Stop", count(at, 0xFCu) == 0 && eng_transport_running());
            play(0);
            play_ms(200);
            at = log_n;
            clk_out_play(0xFAu, 0u);
            eng_count_start(1u, 0u);
            play_ms(500);
            clk_out_play(0u, 0u);                   /* (REC off or PLAY in the count-in: the Start asked for is dropped) */
            eng_count_in(0u, 0u);
            play_ms(3000);
            check("  ended in the count-in: no Start, no Stop, stopped", count(at, 0xFAu) == 0 && count(at, 0xFCu) == 0
                  && !eng_transport_running() && eng_once_state() == 0);
            at = log_n;                             /* (on the SONG page: from its entry, Song Position and Continue) */
            clk_out_play(0xFBu, 16u);
            eng_count_start(1u, 96u);
            play_ms(2300);
            check("  from a Song Position: Continue after the bar, the run from there (16 sixteenths in)", count(at, 0xFBu) == 1
                  && count(at, 0xFAu) == 0 && eng_run_ticks() >= 96 && eng_run_ticks() < 96 + 24);
            play(0);
            play_ms(200);
        }
    }

    at = log_n;                                     /* MIDI clock in drives the clock: nothing passed on, no own clock */
    eng_clock_external(1);
    for (k = 0; k < 48u; k++) {
        eng_clock_tick();
        play_ms(21);
    }
    check("while MIDI clock in drives the clock, no clock goes out", count(at, 0xF8u) == 0);
    eng_clock_external(0);                          /* (midi_input.h: 0.5 s without a tick) */
    play_ms(100);
    at = log_n;
    play_ms(1000);
    check("after clock in stops, the FM-1's own clock goes out again at its tempo", abs(count(at, 0xF8u) - 48) <= 1);

    at = log_n;                                     /* a host that stops reading: at most CO_KEEP ticks wait, none pile up */
    reading = 0;
    k = ble_ticks;
    play_ms(3000);
    {
        int sent = count(at, 0xF8u), ble = (int)(ble_ticks - k);
        snprintf(what, sizeof what, "a host that stops reading: %d ticks queued (at most %u), %u dropped", sent, CO_KEEP, co_dropped);
        check(what, sent == (int)CO_KEEP && co_dropped > 100u);
        snprintf(what, sizeof what, "  Bluetooth (FM-1 LINK, a central) still gets every tick: %d in 3 s at 120 bpm (want 144 +-1, D-1868)", ble);
        check(what, abs(ble - 144) <= 1);
    }
    reading = 1;
    mo_r = mo_w;
    at = log_n;
    play_ms(1000);
    check("it reads again: the clock goes on at once", abs(count(at, 0xF8u) - 48) <= 1);

    for (k = 0; k < 6u; k++) {                      /* broadcast sync's follower: three tempos, the main loop every 1 or 4 ms */
        static const double BPM[] = {120.0, 97.3, 174.0};
        double bpm = BPM[k / 2u];
        uint32_t now = (uint32_t)(samples * 1000000u / ENG_SR * FM1_TICKS_PER_US);
        int want = (int)(bpm * 24.0 * 5.0 / 60.0 + 0.5), n;
        memset(&bf, 0, sizeof bf);
        memset(&bp, 0, sizeof bp);
        bf.have = 2;
        bf.leader = 1;
        bf.p = (uint32_t)(60e6 / (bpm * 24.0) * FM1_TICKS_PER_US * 256.0);
        bf.tq = (uint64_t)(now + 777u) << 8;
        bf.pq = 5000u << 8 | 77u;
        bs_loop_us = k % 2u ? 4000u : 1000u;
        bs_next = now;
        bs_starts = bs_stops = 0;
        bs_on = 1;
        play_ms(500);
        bs_judged();
        at = log_n;
        play_ms(5000);
        n = count(at, 0xF8u);
        snprintf(what, sizeof what, "broadcast sync, %.1f bpm, main loop every %u ms, stopped: CLOCK OUT passes %d ticks on in 5 s "
                 "(want %d +-1); each on the leader's sample: mean %+.1f us, worst %.1f us (at most 60)", bpm, bs_loop_us / 1000u, n,
                 want, bs_n ? bs_sum / bs_n : 0.0, bs_worst);
        check(what, abs(n - want) <= 1 && bs_n >= want - 1 && bs_worst <= 60.0);
        bf.run = 1;                                 /* the leader starts (AT ONCE): the follower joins on a tick */
        bf.ng++;
        bs_judged();
        at = log_n;
        play_ms(3000);
        n = (int)(bs_pos_at(&bf, (uint32_t)(samples * 1000000u / ENG_SR * FM1_TICKS_PER_US)) >> 8) - eng_run_ticks();
        snprintf(what, sizeof what, "  the leader starts: one start, Song Position + Continue out, the run %d ticks off the leader's "
                 "(at most 1), its ticks worst %.1f us", n, bs_worst);
        check(what, bs_starts == 1u && eng_transport_running() && count(at, 0xF2u) == 1 && count(at, 0xFBu) == 1
              && count(at, 0xFAu) == 0 && abs(n) <= 1 && bs_worst <= 60.0);
        bf.run = 0;                                 /* .. and stops */
        bf.ng++;
        at = log_n;
        play_ms(300);
        check("  the leader stops: the follower stops, Stop out", bs_stops == 1u && !eng_transport_running() && count(at, 0xFCu) == 1);
        bs_on = 0;
        eng_clock_follow(0u, 0u, 0u, 0u);
        eng_clock_external(0);
        play_ms(200);
    }

    check("the settings record: a record from before reads CLOCK OUT, TRANSPORT IN and TRANSPORT OUT as ON",
          co_set_clock_out(0u) && co_set_clock_out(1u) && co_set_transport_in(0u) && co_set_transport_out(0u)
          && co_set_transport_in(5u) && co_set_transport_out(5u));
    check("  OFF is bit 1 (CLOCK OUT), 3 (TRANSPORT OUT), 4 (TRANSPORT IN) of byte 6; CLOCK IN stays bit 0 for older firmware",
          co_set_byte(1u, 0u, 1u, 1u) == 3u && !co_set_clock_out(co_set_byte(1u, 0u, 1u, 1u)) && (co_set_byte(0u, 0u, 0u, 0u) & 1u) == 0u
          && (co_set_byte(1u, 1u, 0u, 0u) & 1u) == 1u && co_set_clock_out(co_set_byte(0u, 1u, 0u, 0u))
          && co_set_byte(0u, 1u, 1u, 0u) == 8u && co_set_byte(0u, 1u, 0u, 1u) == 16u && !co_set_transport_out(8u)
          && co_set_transport_in(8u) && !co_set_transport_in(16u) && co_set_transport_out(16u) && (co_set_byte(1u, 1u, 0u, 0u) & 4u) == 0u);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
