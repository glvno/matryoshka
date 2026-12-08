/* SPDX-License-Identifier: GPL-3.0-only */
/* One bit of the binary range decoder the boot logo (splash.c) and the factory patches (mc_unpack.h) are coded with
 * (LZMA's: 12-bit probabilities, each kept << 4 with its shift, which rises 1 -> 4). The caller refills range and code
 * from its own bytes while range is below 2^24. One copy for both (not inlined): the logo and the patches decode
 * bit-identically to their two copies before 1.40 (tools/splash_test.sh, tools/factory_test.sh). */
#pragma once
#include <stdint.h>

typedef struct {
    uint32_t range, code;
} rc_t;

static __attribute__((noinline)) uint32_t rc_bit(rc_t *r, uint16_t *pp)   /* a bit with probability *pp */
{
    uint32_t v = *pp, p = v >> 4, sh = v & 15u, bound = (r->range >> 12) * p, b = r->code >= bound;
    if (b) {
        r->code -= bound;
        r->range -= bound;
        p -= p >> sh;
    } else {
        r->range = bound;
        p += (4096u - p) >> sh;
    }
    *pp = (uint16_t)(p << 4 | (sh < 4u ? sh + 1u : 4u));
    return b;
}
