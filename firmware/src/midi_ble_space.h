/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Bluetooth MIDI clock in, spaced by its BLE-MIDI timestamps (#1767, D-1391). A central sends what it played since the
 * last connection event in one packet, so clock arrives bunched (the #594 spike: 17 ms standard deviation at 120 BPM).
 * Each message carries the central's time in 13 bits of milliseconds. Its arrival time less that stamp, modulo 8192, is
 * the two clocks' difference plus the message's own latency; the largest seen lately (the base) is the most any clock
 * waited. Each clock (and Start / Continue / Stop, in order with it) is held until it has waited that long, so the
 * clock keeps the central's spacing at one latency (at most BSP_MAX_MS more than without it). A burst that comes late
 * after a radio gap (its first message waited longer than any lately) starts the base on it: that one plays at once and
 * the rest at their stamps' spacing behind it, held up to BSP_MAX_MS. Each held message is due at least 1 ms after the
 * one before it, so none share a millisecond (clocks stamped together: a sender that stalled) and none play before the
 * one ahead of it after a restart of the base (the part of a burst more than BSP_MAX_MS late comes 1 ms apart), except
 * at the most hold, where it plays with the one before. Notes and every other message pass at once. The base drops a
 * millisecond each BSP_DECAY_MS (the clocks drift, and a late packet's extra wait passes); a message stamped more than
 * BSP_MAX_MS after the base (the central's clock jumped, its first message after a quiet spell, or a burst's tail later
 * than the window) starts the base again.
 * midi_ble.c: the BLE interrupts call bsp_delay as each clock or transport message arrives; tools/ble_test.sh tests it
 * on the host. */
#ifndef MIDI_BLE_SPACE_H
#define MIDI_BLE_SPACE_H
#include <stdint.h>

#define BSP_MAX_MS 100u                 /* the most a message is held */
#define BSP_DECAY_MS 1000u              /* the base drops 1 ms this often */

struct bsp {
    uint32_t decay_at;                  /* when the base drops next (ms) */
    uint32_t last;                      /* when the last held message is due (ms) */
    uint16_t hist[16];                  /* (DIAG 216, read clears) the holds given, by 8 ms */
    uint16_t base;                      /* the largest arrival less stamp lately, modulo 8192 (ms) */
    uint16_t max_delay, resyncs;        /* (DIAG 215) the longest hold since the radio started; the base's restarts */
    uint8_t on;                         /* a base is set */
};

static void bsp_reset(struct bsp *s) { s->on = 0; }   /* a new connection: a new central's clock */

/* a USB-MIDI event packet the spacing holds: clock, Start, Continue, Stop (the real-time messages midi_ble.c takes) */
static int bsp_held(uint32_t pkt)
{
    uint32_t st = (pkt >> 8) & 0xFFu;
    return (pkt & 15u) == 0xFu && (st == 0xF8u || (st >= 0xFAu && st <= 0xFCu));
}

/* how long (ms, 0..BSP_MAX_MS) to hold a message stamped ts (13 bits) arriving at now (ms) */
static uint32_t bsp_delay(struct bsp *s, uint16_t ts, uint32_t now)
{
    uint32_t d = (now - ts) & 0x1FFFu, late, due;
    int32_t delay = 0;
    if (s->on && (int32_t)(late = now - s->decay_at) >= 0) {
        uint32_t k = late / BSP_DECAY_MS + 1u;
        if (k > BSP_MAX_MS)
            s->on = 0;                  /* (quiet so long the base says nothing) */
        else {
            s->base = (uint16_t)((s->base - k) & 0x1FFFu);
            s->decay_at += k * BSP_DECAY_MS;
        }
    }
    if (!s->on) {
        s->on = 1;
        s->base = (uint16_t)d;
        s->decay_at = now + BSP_DECAY_MS;
    } else {
        delay = (int32_t)((s->base - d + 4096u) & 0x1FFFu) - 4096;   /* (signed, 13 bits) */
        if (delay < 0) {                /* later than any lately (a late burst's first): the new base, sent at once */
            s->base = (uint16_t)d;
            delay = 0;
        } else if (delay > (int32_t)BSP_MAX_MS) {
            s->resyncs++;
            s->base = (uint16_t)d;
            delay = 0;
        }
    }
    due = now + (uint32_t)delay;
    if ((int32_t)(s->last + 1u - due) > 0)     /* after the one held before it, never in its millisecond ... */
        due = s->last + 1u - (s->last - now >= BSP_MAX_MS);   /* (... unless that would hold it past the most) */
    s->last = due;
    if (due - now > s->max_delay)
        s->max_delay = (uint16_t)(due - now);
    s->hist[(due - now) >> 3]++;
    return due - now;
}

#endif
