/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Count Steps while the slot bytes are already in RAM. The palette can show a
 * different patch from the one playing, and drawing must not borrow sl_buf. */
static uint8_t mt_multi[(M1_SLOTS + 7u) / 8u] ENG_LOWRAM;
static inline void mt_index_slot(unsigned slot, const uint8_t *p, unsigned len)
{
    unsigned at = eng_records_at(p, len), tracks = 0;
    if (at) {
        for (unsigned i = 0; i < eng_nmod(p) && eng_rec_ok(p, len, at); i++) {
            if ((p[at] & 127u) == T_STEPS && ++tracks == 2) break;
            at += eng_rec_size(p, at);
        }
    }
    unsigned bit = 1u << (slot & 7u);
    uint8_t *flags = &mt_multi[slot >> 3];
    *flags = (uint8_t)((*flags & ~bit) | (tracks > 1 ? bit : 0u));
}
