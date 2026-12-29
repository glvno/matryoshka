/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

/* One layout per device. Wire order: version, base, physical -> logical ids,
 * then shortcut flags. Swaps are their own inverse (LEDs and keycaps). */
#define CUSTOM_LEN 24u
#define CUSTOM_UNDO 16u
#define CUSTOM_RESIZE 32u
static uint8_t custom_map[CUSTOM_LEN]
#ifdef ENG_LOWRAM
    ENG_LOWRAM
#endif
    ;

static inline int custom_pairs(const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (p[i] >= n || p[p[i]] != i)
            return 0;
    return 1;
}
static inline int custom_valid(const uint8_t *p, unsigned base)
{
    return base <= 1u && p[0] == 1u && p[1] == base && !(p[23] & ~(15u | (base ? CUSTOM_UNDO : CUSTOM_RESIZE)))
        && custom_pairs(p + 2, 14) && custom_pairs(p + 16, 7);
}
static inline void custom_reset(unsigned base)
{
    custom_map[0] = 1;
    custom_map[1] = (uint8_t)base;
    for (unsigned i = 0; i < 14; i++) custom_map[2 + i] = (uint8_t)i;
    for (unsigned i = 0; i < 7; i++) custom_map[16 + i] = (uint8_t)i;
    custom_map[23] = 0;
}
static inline void custom_apply(const uint8_t *p)    /* validated before persistence / preview */
{
    for (unsigned i = 0; i < CUSTOM_LEN; i++) custom_map[i] = p[i];
}
static inline unsigned custom_flags(void) { return custom_map[0] ? custom_map[23] : 0u; }
static inline unsigned custom_button(unsigned id) { return custom_map[0] ? custom_map[2 + id] : id; }
static inline unsigned custom_knob(unsigned id) { return custom_map[0] ? custom_map[16 + id] : id; }
static inline uint32_t custom_buttons(uint32_t bits)
{
    uint32_t out = bits & ~0x3FFFu;
    if (!custom_map[0]) return bits;
    for (bits &= 0x3FFFu; bits; bits &= bits - 1u)
        out |= 1u << custom_map[2 + __builtin_ctz(bits)];
    return out;
}
