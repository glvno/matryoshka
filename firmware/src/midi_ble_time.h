/* SPDX-License-Identifier: GPL-3.0-only */
/* Bluetooth MIDI's send times (#1776, D-1397): ble_in_time of w0ts/optimist's firmware/src/io/midi/midi_ble.c
 * (GPL-3.0-only, at commit 1ef9080). Matryoshka (glvno) changed: the state is a struct its caller keeps and the time now
 * an argument (the host test, firmware/test/ble_test.c); a new link starts it again (midi_ble.c); it keeps how late
 * the latest message came after the time it gives, and how often the offset started again (DIAG 215).
 *
 * A central sends what it played since the last connection event in one packet, so its messages come bunched (the #594
 * spike: 17 ms standard deviation at 120 BPM). Each carries the central's time in 13 bits of milliseconds. A message's
 * time on our clock (TIMER4) is the central's millisecond (ts, unwrapped into s, the packet's newest last_ts at most 8 s
 * on) plus the offset o of the least delayed message lately: o follows each earlier one at once and drifts up 1/4096 of
 * the time since (the two clocks' drift, about 250 ppm). A central whose times do not move (some send 0) or a gap of
 * 4 s: o from this one (its arrival, less how much older than the packet's newest it is). A late message keeps o (a
 * packet lost waits for the next connection event); only BIN_LATE_N in a row more than BIN_LATE_MS late take o from the
 * last one. The clock follower (clock_in.h, clock_follow.h) takes a Bluetooth clock at this time, so the bunching is
 * gone and a millisecond's grain is left for its filter. */
#ifndef MIDI_BLE_TIME_H
#define MIDI_BLE_TIME_H
#include <stdint.h>

#define BIN_MS (1000u * FM1_TICKS_PER_US)
#define BIN_LATE_MS 100u
#define BIN_LATE_N 24u                          /* (a beat of clocks) */
struct bin {
    uint32_t s, o, at;                          /* the central's time unwrapped, ms; the offset, TIMER4; our last arrival */
    uint16_t ts;
    uint8_t ok, late;                           /* late: messages in a row more than BIN_LATE_MS late */
    uint16_t late_max, restarts;                /* (DIAG 215) the latest one, ms; the offset taken afresh (since the radio
                                                 * started) */
};

static void bin_reset(struct bin *b) { b->ok = 0; }   /* a new link: a new central's clock */

/* the time on TIMER4 of a message stamped ts in a packet whose newest stamp is last_ts, arriving now */
static __attribute__((noinline)) uint32_t ble_in_time(struct bin *b, uint16_t ts, uint16_t last_ts, uint32_t now)
{
    uint32_t arr, t, rise, l;
    uint32_t back = (uint32_t)(uint16_t)(last_ts - ts) & 0x1FFFu;   /* ms older than the packet's newest */
    arr = now - back * BIN_MS;                  /* (the arrival, less that) */
    if (b->ok && now - b->at < 4000u * BIN_MS) {
        b->s += (uint32_t)(uint16_t)(ts - b->ts) & 0x1FFFu;
    } else {
        b->s = 0, b->o = arr, b->ok = 1;
        b->restarts++;
    }
    rise = (now - b->at) >> 12;
    b->ts = ts;
    b->at = now;
    t = arr - b->s * BIN_MS;                    /* the offset this message gives */
    if ((int32_t)(t - (b->o + rise)) < 0)
        b->o = t;                               /* less delayed: the offset */
    else
        b->o += rise;
    t = b->o + b->s * BIN_MS;
    b->late = (int32_t)(now - t) > (int32_t)(BIN_LATE_MS * BIN_MS) ? (uint8_t)(b->late + 1u) : 0u;
    if (b->late >= BIN_LATE_N || (int32_t)(t - now) > 0) {
        b->s = 0;                               /* late a beat long, or ahead of now: from this one */
        b->o = arr;
        b->late = 0;
        b->restarts++;
        t = arr;
    }
    l = (now - t) / BIN_MS;
    if (l > b->late_max)
        b->late_max = (uint16_t)(l < 65535u ? l : 65535u);
    return t;
}
#endif
