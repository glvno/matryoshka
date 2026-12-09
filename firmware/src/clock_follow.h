/* SPDX-License-Identifier: GPL-3.0-only */
/* MIDI clock's follower (#1776): the tracking filter of w0ts/optimist's firmware/src/io/midi/clock_sync.c (GPL-3.0-only,
 * at commit 1ef9080), whose tempo filter is SLOOP's (isod89/sloop-fm1) and whose clock input follows Melodee's (Kerem
 * Kilic, keremimo/melodee). Matryoshka (glvno) changed: the filter alone is here, on the main thread (clock_in.h calls
 * cf_tick for each clock it takes, and tells the engine the result: engine.c eng_clock_follow); Optimist's source choice,
 * transport, display and offsets are not taken; a clock more than three periods late (the host stalled) starts the
 * filter's phase again from it at once, keeping the period and the memory; the division is the runtime's (div64.c).
 *
 * Each clock comes with its time on TIMER4 (24 MHz): when it came into the MIDI ring, or a Bluetooth clock's
 * reconstructed send time (midi_ble.c ble_in_time). An expanding memory alpha-beta filter (Brookner, "Tracking and
 * Kalman filtering made easy", ch. 1: the least-squares line through the last N ticks, recursively) smooths the times
 * and estimates the period:
 *   e = arrival - (t' + P),  t' += P + a e,  P += b e,  a = 2 (2N - 1) / (N (N + 1)),  b = 6 / (N (N + 1))
 * N grows by one each tick from 2 (exact through the first two ticks: a fast lock) to CF_NMAX (a narrow loop: jitter
 * filtered about 5 times). A tempo change shows as residuals of one sign: their mean (1/4 EMA) above CF_BTH / 4 = 1.5 x
 * the noise (EMA of |e|) + 0.05 ms halves N (a wider loop until it has caught up) and for CF_MAN ticks fits a quadratic
 * instead (a steady acceleration: a tempo ramp). A clock off by more than 4 x the noise (at least 0.4 ms) is held as a
 * suspect and not used: the next tick decides (back on time: it was an outlier, a late USB frame; off again: the tempo
 * jumped, the filter starts again from the last two clocks). One a period late: a clock was lost (a dropped TRS byte),
 * and cf_tick says so, so it is counted. */
#ifndef CLOCK_FOLLOW_H
#define CLOCK_FOLLOW_H
#include <stdint.h>

#define CF_US FM1_TICKS_PER_US
#define CF_NMAX 250u                            /* the filter's longest memory, ticks */
#define CF_BTH 6                                /* a tempo change: |mean residual| > CF_BTH / 4 x noise */
#define CF_COOL 2u                              /* .. then ticks before the next halving */
#define CF_MAN 96u                              /* .. and ticks of tracking it as a ramp */
#define CF_PMIN (8000u * CF_US)                 /* periods accepted: 8 .. 130 ms (312 .. 19 bpm) */
#define CF_PMAX (130000u * CF_US)
#ifndef CF_MEM
#define CF_MEM
#endif
static struct {
    uint64_t tq;                                /* the filtered time of the last tick (TIMER4 Q8; its low 32 bits wrap) */
    uint32_t p;                                 /* the period, TIMER4 Q8 */
    uint32_t last;                              /* the last tick's time */
    int32_t m, bias;                            /* the noise: EMA of |e|; a tempo change: EMA of e (TIMER4) */
    int32_t acc;                                /* a ramp: the period's change a tick, TIMER4 Q16 */
    uint8_t have;                               /* ticks seen: 0, 1, 2 = locked (a period) */
    uint8_t nm, cool, man;                      /* the memory N; ticks before N may halve again; ticks left of a ramp */
    uint8_t suspect;                            /* the last tick was off: not used yet */
} cf CF_MEM;

static void cf_period(uint32_t p)
{
    cf.p = p < CF_PMIN << 8 ? CF_PMIN << 8 : p >= CF_PMAX << 8 ? (CF_PMAX << 8) - 1u : p;
}
static void cf_restart(uint32_t t, uint32_t p)  /* the filter from a tick and a period */
{
    cf_period(p);
    cf.tq = (uint64_t)t << 8;
    cf.acc = 0;
    cf.nm = 2;
    cf.bias = 0;
    cf.suspect = 0;
    cf.have = 2;
    cf.m = 1000 * (int32_t)CF_US;               /* (the noise unknown again: a wide gate) */
}

/* a tick at TIMER4 time t; returns 1 when a tick was lost before it (it came a period late), else 0 */
static __attribute__((noinline)) uint32_t cf_tick(uint32_t t)
{
    uint32_t dt = t - cf.last, pred, gate, lost = 0;
    int32_t e, ae;
    cf.last = t;
    if (cf.have < 2u) {
        if (cf.have && dt >= CF_PMIN && dt < CF_PMAX)
            cf_restart(t, dt << 8);
        else
            cf.have = 1;
        return 0;
    }
    cf.tq += cf.p;                              /* the prediction: one period on */
    cf.tq += (uint64_t)(int64_t)(cf.acc >> 9);  /* (and the ramp's) */
    cf_period((uint32_t)((int32_t)cf.p + (cf.acc >> 8)));
    pred = (uint32_t)(cf.tq >> 8);
    e = (int32_t)(t - pred);
    if (e > (int32_t)(cf.p >> 7)) {             /* more than 3 periods since the last: the host stalled; the phase from */
        cf.tq = (uint64_t)t << 8;               /* here, the period and the memory kept */
        cf.acc = 0;
        cf.bias = 0;
        cf.suspect = 0;
        return 0;
    }
    ae = e < 0 ? -e : e;
    gate = (uint32_t)(4 * cf.m) > 400u * CF_US ? (uint32_t)(4 * cf.m) : 400u * CF_US;
    if ((uint32_t)ae > gate && cf.nm >= 8u && (uint32_t)(e - (int32_t)(cf.p >> 8)) + gate <= 2u * gate) {
        lost = 1;                               /* a period late: a tick was lost */
        cf.tq += cf.p;
        e -= (int32_t)(cf.p >> 8);
        ae = e < 0 ? -e : e;
    }
    if ((uint32_t)ae > gate && cf.nm >= 8u) {
        if (!cf.suspect) {                      /* held: the next tick decides */
            cf.suspect = 1;
            return lost;
        }
        if (dt >= CF_PMIN && dt < CF_PMAX)      /* off twice: the tempo jumped */
            cf_restart(t, dt << 8);
        else
            cf.tq = (uint64_t)t << 8;
        return lost;
    }
    cf.suspect = 0;
    if (cf.nm >= 3u && cf.man) {                /* a ramp: the quadratic through the last N */
        uint32_t n = cf.nm, d = n * (n + 1u) * (n + 2u);
        int32_t g = (int32_t)((3u * (3u * n * n - 3u * n + 2u) << 12) / d);   /* Q12 */
        int32_t h = (int32_t)((18u * (2u * n - 1u) << 16) / d);
        int32_t k2 = (int32_t)((60u << 26) / d);   /* Q26 (d >= 60) */
        cf.tq += (uint64_t)(((int64_t)e * g) >> 4);
        cf_period((uint32_t)((int32_t)cf.p + (int32_t)(((int64_t)e * h) >> 8)));
        cf.acc += (int32_t)(((int64_t)e * k2) >> 10);   /* Q16 */
        cf.man--;
    } else {
        uint32_t n = cf.nm, d = n * (n + 1u);
        int32_t a = (int32_t)((2u * (2u * n - 1u) << 16) / d), b = (int32_t)((6u << 16) / d);
        cf.acc -= cf.acc >> 3;                  /* (no ramp: its estimate fades) */
        cf.tq += (uint64_t)(((int64_t)e * a) >> 8);
        cf_period((uint32_t)((int32_t)cf.p + (int32_t)(((int64_t)e * b) >> 8)));
    }
    {
        int32_t dv = e - cf.bias;               /* the noise: around the mean, not the lag */
        cf.m += ((dv < 0 ? -dv : dv) - cf.m) >> 4;
    }
    cf.bias += (e - cf.bias) >> 2;
    if (cf.cool)
        cf.cool--;
    if (cf.nm < CF_NMAX)
        cf.nm++;
    ae = cf.bias < 0 ? -cf.bias : cf.bias;
    if (cf.nm >= 8u && !cf.cool && ae > ((cf.m * CF_BTH) >> 2) + 50 * (int32_t)CF_US) {
        cf.nm = (uint8_t)(cf.nm / 2u);          /* a tempo change: a wider loop */
        cf.cool = CF_COOL;
        cf.man = CF_MAN;
        cf.bias = 0;
    }
    return lost;
}
#endif
