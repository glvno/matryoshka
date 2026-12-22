/* SPDX-License-Identifier: GPL-3.0-only */
/* The RAM sections, packed by tools/pack_ram.py and checked against the linked bytes there with this very decoder.
 * The dictionary is the part of the app which runs in place, then the RAM bytes already decoded. Matches and literals
 * are in pairs of bytes: a pi32v2 instruction is two, four or six bytes. No call here can depend on initialized RAM. */
#pragma once
#include "crc16.h"
#include "rc_bit.h"

typedef struct {
    rc_t rc;
    const uint8_t *p;
    uint32_t i, size;
    uint16_t prob[128 + 5 * 256];
} ram_reader_t;

static uint32_t ram_bit(ram_reader_t *s, uint32_t k)
{
    uint32_t b = rc_bit(&s->rc, s->prob + k);
    while (s->rc.range < 1u << 24) {
        s->rc.range <<= 8;
        s->rc.code = s->rc.code << 8 | (s->i < s->size ? s->p[s->i] : 0u);
        s->i++;
    }
    return b;
}

/* Count leading ones to get the number of bits after the leading 1. A sixteenth one is invalid. */
static uint32_t ram_number(ram_reader_t *s, uint32_t k)
{
    uint32_t n = 0, v = 1;
    while (n < 16u && ram_bit(s, k + n))
        n++;
    while (n)
        v = v * 2u + ram_bit(s, k + 16u + --n);
    return v;
}

static uint32_t ram_literal(ram_reader_t *s, uint32_t tree)
{
    uint32_t v = 1;
    while (v < 256u)
        v = v * 2u + ram_bit(s, 128u + tree * 256u + v);
    return v - 256u;
}

/* The packed stream starts at text[n], after the code and constants that stay in flash. The little-endian header
 * gives its byte count and the CRC of the original RAM sections. Return 1 only for a complete, matching image. */
static __attribute__((noinline)) int ram_unpack(const uint8_t *text, uint32_t n, uint32_t room, uint8_t *out, uint32_t len)
{
    const uint8_t *h = text + n;
    ram_reader_t s;
    uint32_t k, at = 0;
    if (room < 8u || (len & 1u))
        return 0;
    s.size = h[0] | (uint32_t)h[1] << 8;
    if (s.size < 4u || s.size > room - 4u)
        return 0;
    s.p = h + 4;
    s.rc.range = 0xFFFFFFFFu;
    s.rc.code = 0;
    for (s.i = 0; s.i < 4u; s.i++)
        s.rc.code = s.rc.code << 8 | s.p[s.i];
    for (k = 0; k < sizeof s.prob / sizeof s.prob[0]; k++)
        s.prob[k] = 0x8001u;
    while (at < len) {
        if (!ram_bit(&s, 0)) {
            uint32_t hi = ram_literal(&s, 0);
            out[at++] = (uint8_t)ram_literal(&s, 1u + (hi >> 6));
            out[at++] = (uint8_t)hi;
        } else {
            uint32_t count = (ram_number(&s, 2) + 1u) * 2u;
            const uint8_t *from;
            if (count > len - at)
                return 0;
            if (ram_bit(&s, 1)) {
                uint32_t back = 2u * ram_number(&s, 34);
                if (back > at)
                    return 0;
                from = out + (at - back);
            } else {
                uint32_t pos = 0;
                for (k = 0; k < 19u; k++)
                    pos = pos * 2u + ram_bit(&s, 66u + k);
                if (2u * pos + count > n)
                    return 0;
                from = text + 2u * pos;
            }
            while (count--)
                out[at++] = *from++;             /* a RAM match can overlap its own output */
        }
    }
    return s.i == s.size && crc16_from(0xFFFFu, out, len) == (h[2] | (uint32_t)h[3] << 8);
}
