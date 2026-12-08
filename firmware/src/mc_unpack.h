/* SPDX-License-Identifier: GPL-3.0-only */
/* The factory patches' coder from the factory region's layout 6 on (factory.c fc_patch; web/scripts/factory-coder.ts codes
 * them, export-defs writes the firmware tier and the region with it). A patch is coded on its own, every model starting
 * fresh, with the boot logo's binary range decoder (rc_bit.h: LZMA's, 12-bit probabilities, each kept << 4 with its shift,
 * which rises 1 -> 4). Each byte, in order:
 *   while a match holds (mp: a position in the bytes already out), one bit, probability min(its length so far, 7), says
 *     0: the byte is the one at mp (mp and the length step on), 1: it is not (the match ends);
 *   otherwise the byte's 8 bits, high first, down a 255-node tree (probability MC_FLAGS - 1 + node);
 *   then, from the second byte on, the hash of the last two bytes (MC_HASH_OF) gives the position after where they last
 *     were: with no match holding, one starts there when the two bytes before it are these two. The position after these
 *     goes into the hash.
 * The output is the dictionary, so the coded bytes may sit at the end of the output buffer and be decoded in place (the
 * coder checks the output never reaches input not yet read: factory-coder.ts mcCheckInPlace). The scratch is the
 * caller's (factory.c: on the stack while one patch decodes), about 1.5 KB. */
#pragma once
#include <stdint.h>
#include "rc_bit.h"

#define MC_FLAGS 8u                             /* the match flag's probabilities */
#define MC_NP (MC_FLAGS + 255u)                 /* ... and the byte tree's */
#define MC_HASH 512u
#define MC_HASH_OF(a, b) (((uint32_t)(a) << 8 | (uint32_t)(b)) * 0x9E3779B1u >> 23)

typedef struct {
    uint16_t p[MC_NP];                          /* each probability << 4 | its shift */
    uint16_t at[MC_HASH];                       /* the last two bytes' hash: the position after them, 0 none */
    const uint8_t *src;
    uint32_t n, i;                              /* the coded bytes: n, i read so far (past n: read as 0) */
    rc_t rc;
} mc_scratch_t;

static uint32_t mc_bit(mc_scratch_t *s, uint32_t k)   /* a bit with probability k */
{
    uint32_t b = rc_bit(&s->rc, &s->p[k]);
    while (s->rc.range < 1u << 24) {
        s->rc.range <<= 8;
        s->rc.code = s->rc.code << 8 | (s->i < s->n ? s->src[s->i] : 0u);
        s->i++;
    }
    return b;
}

/* src[0..n) decoded into dst[0..len) (src may be dst's end: see the top): 0, or -1 when the decoder read past src's n
 * bytes (cut short or damaged) */
static int mc_unpack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t len, mc_scratch_t *s)
{
    uint32_t o, k, b, h, q, mp = 0, ml = 0;
    for (k = 0; k < MC_NP; k++)
        s->p[k] = 0x8001u;                      /* probability 1/2, shift 1 */
    for (k = 0; k < MC_HASH; k++)
        s->at[k] = 0;
    s->src = src;
    s->n = n;
    s->rc.range = 0xFFFFFFFFu;
    for (s->i = 0, s->rc.code = 0; s->i < 4u; s->i++)
        s->rc.code = s->rc.code << 8 | (s->i < n ? src[s->i] : 0u);
    for (o = 0; o < len; o++) {
        if (mp && !mc_bit(s, ml < MC_FLAGS - 1u ? ml : MC_FLAGS - 1u)) {
            b = dst[mp++];
            ml++;
        } else {
            mp = ml = 0;
            for (b = 1; b < 256u;)
                b = b * 2u + mc_bit(s, MC_FLAGS - 1u + b);
            b -= 256u;
        }
        dst[o] = (uint8_t)b;
        if (o) {
            h = MC_HASH_OF(dst[o - 1u], b);
            q = s->at[h];
            if (!mp && q && dst[q - 1u] == b && dst[q - 2u] == dst[o - 1u])
                mp = q;
            s->at[h] = (uint16_t)(o + 1u);
        }
    }
    return s->i <= n ? 0 : -1;
}
