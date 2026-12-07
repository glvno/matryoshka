/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Bluetooth MIDI in, spaced by its BLE-MIDI timestamps (#1767, D-1391). A central sends what it played since the last
 * connection event in one packet, so the messages arrive bunched (the #594 spike: clock 17 ms standard deviation at
 * 120 BPM). Each message carries the central's time in 13 bits of milliseconds. Its arrival time less that stamp, modulo
 * 8192, is the two clocks' difference plus the message's own latency; the largest seen lately (the base) is the most
 * any message waited. Every message is held until it has waited that long, so all keep the central's spacing, in their
 * order, at one latency (at most BSP_MAX_MS more than without it). The base drops a millisecond each BSP_DECAY_MS (the
 * clocks drift, and a late packet's extra wait passes); a message stamped more than BSP_MAX_MS after the base (the
 * central's clock jumped, or its first message after a quiet spell) starts the base again.
 * midi_ble.c: the BLE interrupts call bsp_delay as each message arrives; tools/ble_test.sh tests it on the host. */
#ifndef MIDI_BLE_SPACE_H
#define MIDI_BLE_SPACE_H
#include <stdint.h>

#define BSP_MAX_MS 100u                 /* the most a message is held */
#define BSP_DECAY_MS 1000u              /* the base drops 1 ms this often */

struct bsp {
    uint32_t decay_at;                  /* when the base drops next (ms) */
    uint16_t base;                      /* the largest arrival less stamp lately, modulo 8192 (ms) */
    uint16_t max_delay, resyncs;        /* (DIAG 215) the longest hold since the radio started; the base's restarts */
    uint8_t on;                         /* a base is set */
};

static void bsp_reset(struct bsp *s) { s->on = 0; }   /* a new connection: a new central's clock */

/* how long (ms, 0..BSP_MAX_MS) to hold a message stamped ts (13 bits) arriving at now (ms) */
static uint32_t bsp_delay(struct bsp *s, uint16_t ts, uint32_t now)
{
    uint32_t d = (now - ts) & 0x1FFFu, late;
    int32_t delay;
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
        return 0;
    }
    delay = (int32_t)((s->base - d + 4096u) & 0x1FFFu) - 4096;   /* (signed, 13 bits) */
    if (delay < 0) {                    /* the longest wait yet: the new base, sent at once */
        s->base = (uint16_t)d;
        return 0;
    }
    if (delay > (int32_t)BSP_MAX_MS) {
        s->resyncs++;
        s->base = (uint16_t)d;
        return 0;
    }
    if ((uint32_t)delay > s->max_delay)
        s->max_delay = (uint16_t)delay;
    return (uint32_t)delay;
}

#endif
