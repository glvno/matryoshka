/* SPDX-License-Identifier: GPL-3.0-only */
/* The firmware's one CRC-16/CCITT-FALSE (polynomial 0x1021, from 0xFFFF, no final XOR): proto.c m1_crc16 (the link's
 * frames, the bank's, the stores' and the settings' records), factory.c (the factory region), device_identity.h,
 * pal_store.h and patstore.c, which read their bytes a piece at a time. The update path's CRC (ota.c ota_crc16, from 0)
 * is Felucca's and stays its own. */
#pragma once
#include <stdint.h>

/* the CRC of p[0..n) continued from c (0xFFFF to start) */
static uint32_t crc16_from(uint32_t c, const uint8_t *p, uint32_t n)
{
    uint32_t k;
    while (n--) {
        c ^= (uint32_t)*p++ << 8;
        for (k = 0; k < 8u; k++)
            c = c & 0x8000u ? ((c << 1) ^ 0x1021u) & 0xFFFFu : (c << 1) & 0xFFFFu;
    }
    return c;
}
