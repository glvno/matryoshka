/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* FM-1 LINK's shared state (D-1858 .. D-1862): the messages one FM-1 sends the other besides clock, transport and notes,
 * and how they are written and read. The FM-1 whose own clock runs sends them (it leads); an FM-1 that MIDI clock drives
 * takes them (it follows); nothing taken is sent on, so two FM-1s never loop. midi_ble.c sends and takes them, over
 * Bluetooth only, never USB.
 *   Bar Marker        F0 7F 7F 03 01 lo hi F7: the MIDI standard's (Notation Information): the next clock begins a bar;
 *                     a count-in bar is 0 or less (bar 1 - n: n bars of count-in). In order with the clock, after the
 *                     clock before the count-in's first (clock_out.h: the engine's word ENG_TOK_MARK).
 *   Time Signature    F0 7F 7F 03 02 04 nn dd cc 08 F7: the standard's: nn / 2^dd, cc clocks a click (the meter's
 *                     METER_BEAT), 8 32nds a quarter. All eight FM-1 meters; another one is not taken.
 *   tuning            the MIDI Tuning Standard's real-time scale/octave form, as TUNING OUT sends it (tuning.h).
 *   lead              F0 7D 4D 31 0E 00 k b lo hi F7 (the editor's SysEx head, command 0E LINK_SYNC, op 0): on the k-th
 *                     clock after it the transport starts (from Song Position lo | hi << 7, in sixteenths; 0 the top),
 *                     or, b bit 2 (play once), a count-in of b & 3 bars begins there and the transport after it; b & 3
 *                     with bit 2 clear: REC's count-in of that many bars from the start. Sent by an FM-1 that leads, in
 *                     order with its clock, at least a connection interval before that clock (engine.h eng_start_lead),
 *                     so the other FM-1 starts on it at its time; the Start or Continue and the Bar Marker still go
 *                     right before it, as for any device.
 *   palette switch    F0 7D 4D 31 0E 01 e lo hi F7 (op 1): the other FM-1's own palette entry e (0..7) on bar line
 *                     lo | hi << 7 (bars from the song's top), 0x3FFF at once.
 *   stop              F0 7D 4D 31 0E 02 k F7 (op 2, D-1862): play once's passes end on the k-th clock after it (1..63), the
 *                     clock the leader does not send; the follower runs its clock no further than the one before it
 *                     until the Stop comes, so it plays no step of a next pass. Sent with the lead on, in order with
 *                     the clock, once a play once's end is 63 clocks off or nearer (engine.c steps_once_ticks); an FM-1
 *                     before it ignores op 2.
 *   catch-up          Song Position and Continue (standard), in order with the clock, before a clock that begins a
 *                     sixteenth: at link-up while the transport runs, so the other FM-1 joins mid-song.
 * Included by midi_ble.c and firmware/test/ble_test.c; needs defs.h's METER_*. */
#ifndef LINK_SYNC_H
#define LINK_SYNC_H

#define LK_CMD 0x0Eu
#define LK_AT_ONCE 0x3FFFu
enum { LK_NONE, LK_MARK, LK_LEAD, LK_TS, LK_PAL, LK_STOP };
/* a message read: MARK a = bars of count-in (0: a bar that is not one); LEAD a = k, b = its b byte, v = Song Position; TS a
 * = the meter (METER_NAME's index); PAL a = the entry, v = the bar line; STOP a = k */
typedef struct {
    uint8_t kind, a, b;
    uint16_t v;
} lk_msg;

static uint32_t lk_head(uint8_t *m, uint32_t op)
{
    m[0] = 0xF0u, m[1] = 0x7Du, m[2] = 0x4Du, m[3] = 0x31u, m[4] = LK_CMD, m[5] = (uint8_t)op;
    return 6u;
}

/* the engine's word (engine.h ENG_TOK_MARK / ENG_TOK_LEAD / ENG_TOK_STOP) as its frame, F0 .. F7; its length (0: not one) */
static uint32_t lk_tok_frame(uint32_t tok, uint8_t *m)
{
    uint32_t v;
    if ((tok & 0xF0u) == ENG_TOK_MARK) {
        v = (1u - ((tok >> 8) & 0x7Fu)) & 0x3FFFu;
        m[0] = 0xF0u, m[1] = 0x7Fu, m[2] = 0x7Fu, m[3] = 0x03u, m[4] = 0x01u, m[5] = (uint8_t)(v & 0x7Fu), m[6] = (uint8_t)(v >> 7),
        m[7] = 0xF7u;
        return 8u;
    }
    if ((tok & 0xF0u) == ENG_TOK_LEAD) {
        v = (tok >> 17) & 0x3FFFu;
        lk_head(m, 0u);
        m[6] = (uint8_t)((tok >> 8) & 0x3Fu), m[7] = (uint8_t)((tok >> 14) & 7u), m[8] = (uint8_t)(v & 0x7Fu),
        m[9] = (uint8_t)(v >> 7), m[10] = 0xF7u;
        return 11u;
    }
    if ((tok & 0xF0u) == ENG_TOK_STOP) {
        lk_head(m, 2u);
        m[6] = (uint8_t)((tok >> 8) & 0x3Fu), m[7] = 0xF7u;
        return 8u;
    }
    return 0;
}

/* the Time Signature of meter `meter` */
static uint32_t lk_ts_frame(uint32_t meter, uint8_t *m)
{
    uint32_t q = meter < 4u;
    m[0] = 0xF0u, m[1] = 0x7Fu, m[2] = 0x7Fu, m[3] = 0x03u, m[4] = 0x02u, m[5] = 0x04u;
    m[6] = (uint8_t)(METER_BAR[meter] / (q ? 24u : 12u)), m[7] = (uint8_t)(q ? 2u : 3u), m[8] = METER_BEAT[meter];
    m[9] = 0x08u, m[10] = 0xF7u;
    return 11u;
}

/* the palette switch: entry e on bar line `bar` (LK_AT_ONCE: at once) */
static uint32_t lk_pal_frame(uint32_t e, uint32_t bar, uint8_t *m)
{
    lk_head(m, 1u);
    m[6] = (uint8_t)(e & 7u), m[7] = (uint8_t)(bar & 0x7Fu), m[8] = (uint8_t)((bar >> 7) & 0x7Fu), m[9] = 0xF7u;
    return 10u;
}

/* a frame (F0 .. F7, n bytes) as USB-MIDI event packets (CIN 4, then 5 / 6 / 7 for its last one to three); their count */
static uint32_t lk_packets(const uint8_t *m, uint32_t n, uint32_t *out)
{
    uint32_t i = 0, k = 0, left;
    while (n - i > 3u) {
        out[k++] = 4u | (uint32_t)m[i] << 8 | (uint32_t)m[i + 1u] << 16 | (uint32_t)m[i + 2u] << 24;
        i += 3u;
    }
    left = n - i;
    out[k++] = (4u + left) | (uint32_t)m[i] << 8 | (left > 1u ? (uint32_t)m[i + 1u] << 16 : 0u) |
               (left > 2u ? (uint32_t)m[i + 2u] << 24 : 0u);
    return k;
}

/* a frame received (the bytes between F0 and F7) read into *g: 1 when it is one of the above, else 0 (the tuning and the
 * link hello are read elsewhere) */
static int lk_parse(const uint8_t *p, uint32_t n, lk_msg *g)
{
    uint32_t i;
    g->kind = LK_NONE;
    g->a = g->b = 0;
    g->v = 0;
    if (n >= 4u && p[0] == 0x7Fu && p[2] == 0x03u) {
        if (n == 6u && p[3] == 0x01u) {         /* (the bar as 14 bits, two's complement: 0 and below a count-in) */
            int32_t b = (int32_t)(p[4] | (uint32_t)p[5] << 7);
            b = b >= 0x2000 ? b - 0x4000 : b;
            g->kind = LK_MARK;
            g->a = (uint8_t)(b <= 0 ? (1 - b < 127 ? 1 - b : 127) : 0);
            return 1;
        }
        if (n == 9u && (p[3] == 0x02u || p[3] == 0x42u) && p[4] == 0x04u) {   /* (42: at the next bar line, taken now) */
            for (i = 0; i < METER_N; i++)
                if (p[5] == METER_BAR[i] / (i < 4u ? 24u : 12u) && p[6] == (i < 4u ? 2u : 3u)) {
                    g->kind = LK_TS;
                    g->a = (uint8_t)i;
                    return 1;
                }
        }
        return 0;
    }
    if (n < 6u || p[0] != 0x7Du || p[1] != 0x4Du || p[2] != 0x31u || p[3] != LK_CMD)
        return 0;
    if (p[4] == 0u && n == 9u) {
        g->kind = LK_LEAD;
        g->a = p[5], g->b = (uint8_t)(p[6] & 7u), g->v = (uint16_t)(p[7] | (uint32_t)p[8] << 7);
        return g->a != 0u;
    }
    if (p[4] == 1u && n == 8u) {
        g->kind = LK_PAL;
        g->a = (uint8_t)(p[5] & 7u), g->v = (uint16_t)(p[6] | (uint32_t)p[7] << 7);
        return 1;
    }
    if (p[4] == 2u && n == 6u) {
        g->kind = LK_STOP;
        g->a = p[5];
        return g->a != 0u && g->a < 64u;
    }
    return 0;
}
#endif
