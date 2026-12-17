/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* Needs slotstore.c (sl_ext, SL_EXT_MAX), m1_crc16 (proto.c), the master EQ's meq_pack, meq_unpack, meq_defaults and
 * MEQ_BYTES (master_eq.h), the pad map's pad_pack, pad_unpack, pad_defaults and PAD_BYTES (pad_map.h), cfg.clock_delay
 * with CIN_DELAY_MAX, cfg.mpe, cfg.vel_level with VEL_LEVEL_STEP, cfg.quantize, cfg.limiter, cfg.bluetooth,
 * cfg.row_quiet, cfg.ask_off, link_on, link_peer with LINK_PEER_ON and LINK_PEER_RANDOM, and link_sync with LSYNC_* (ui.c), tun_pack, tun_unpack and TUN_BYTES
 * (tuning.h). Included by main.c;
 * firmware/test/device_identity_test.c checks it on the flash, and firmware/test/settings_versions_test.c checks it
 * against every older release's reader and writer (#1765). */
/* The settings record's extension (slotstore.c sl_write_ext, #1107): settings the 16-byte record has no room for, in
 * the same sector, written with every settings record. Byte 0 its version (SET_EXT_VERSION), byte 1 how many bytes
 * follow before the CRC (later settings append, and an older reader takes the bytes it knows), then the master EQ
 * (master_eq.h meq_pack: LOW, MID, HIGH, MID FREQ), then the pad map (pad_map.h pad_pack: PAD MAP, the 24 rows' notes,
 * #1067), then CLOCK IN DELAY in ms (#870, clock_in.h), then MPE (#1404: 0 OFF, 1 ON, 2 AUTO), then VEL TO LEVEL in %
 * (D-1460), then QUANTIZE (D-843: 0 100 %, 1 50 %, 2 OFF), then LIMITER (D-1128: 0 OFF, k = 1..4 -3k dB), then BLUETOOTH
 * (D-1389: 0 OFF, 1 ON), then ROW PREVIEW (#1636: 0 ON, 1 OFF), then TUNING's 19 bytes (#1795, tuning.h tun_pack: TUNING
 * and TUNING OUT, then the table a received tuning plays), then FM-1 LINK's 4 bytes (#595, LINK_BYTES: bit 0 FM-1 LINK
 * ON, bit 1 an FM-1 remembered, bit 2 its address random, bits 3..4 SYNC and bits 5..7 GROUP (#1836, D-1476: ui.c
 * link_sync; a release before it ignores those bits and writes them 0, so going back to it leaves SYNC OFF); then the
 * remembered FM-1's three lowest address octets, least significant first, ble_link.h), then the flags byte (D-908: bit 0
 * ASK TO SAVE OFF; bits 1..7 free for later two-valued settings, 0 meaning as made: this firmware ignores them and
 * writes them 0), then the CRC-16 of everything before it. A settings
 * record without one (an older firmware's: the erased flash reads 0xFF) or with a bad CRC leaves the master EQ flat, the
 * pad map empty, CLOCK IN DELAY at 0, MPE at AUTO, VEL TO LEVEL off, QUANTIZE at 100 %, LIMITER at -6 dB, BLUETOOTH OFF,
 * ROW PREVIEW ON, TUNING EQUAL, TUNING OUT OFF, FM-1 LINK OFF, no FM-1 remembered, SYNC OFF and GROUP A, ASK TO SAVE ON; one from before the pad map (4 bytes) keeps its EQ and leaves the rest
 * as made, one from before
 * CLOCK IN DELAY (29 bytes) leaves it at 0, one from before MPE (30 bytes) leaves MPE at AUTO, one from before VEL TO
 * LEVEL (31 bytes) leaves it off, one from before QUANTIZE (32 bytes) leaves it at 100 %, one from before LIMITER (33
 * bytes) leaves it at -6 dB, one from before BLUETOOTH (34 bytes) leaves it OFF, one from before ROW PREVIEW (35 bytes)
 * leaves it ON, one from before TUNING (36 bytes) leaves it EQUAL with TUNING OUT OFF, one from before FM-1 LINK (55
 * bytes) leaves it OFF with no FM-1 remembered, and SYNC OFF in GROUP A, and one from before the flags byte (59 bytes)
 * leaves ASK TO SAVE ON. A record with SYNC on leaves FM-1 LINK OFF
 * (they exclude each other). An MPE byte written before AUTO
 * existed keeps its choice: 0 stays OFF, 1 stays ON. A firmware before
 * AUTO reads 2 as off. A firmware before the extension never reads there, and a settings record it writes has none. (The
 * caller hands VEL TO LEVEL, QUANTIZE and LIMITER to the engine: main.c vel_level_apply, quantize_apply, limiter_apply;
 * the main loop's ble_poll reads BLUETOOTH, FM-1 LINK and the FM-1 remembered, midi_ble.c; seq_ui.c seq_key reads ROW PREVIEW; help_ui.c
 * ask_first reads ASK TO SAVE; tun_unpack hands TUNING's table to the engine.)
 * Across releases (#1765, D-188): the one settings record, version 1, 16 bytes, with this extension after it; a later
 * setting only ever appends bytes here, so every older release reads the bytes it knows from the newest record. The
 * extension's 64 bytes (SL_EXT_MAX, which every older release reads at most) are all taken: a later two-valued setting
 * takes a free bit of the flags byte, anything else needs a new scheme (D-1396, D-908). */
#define SET_EXT_VERSION 1u
#define LINK_BYTES 4u
#define LINK_AT (9u + MEQ_BYTES + PAD_BYTES + TUN_BYTES)   /* (FM-1 LINK's bytes in the extension) */
#define FLAGS_AT (LINK_AT + LINK_BYTES)                     /* (the flags byte: bit 0 ASK TO SAVE OFF, D-908) */
#define SET_EXT_N (MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES + LINK_BYTES + 1u)
#define SET_EXT_LEN (2u + SET_EXT_N + 2u)
_Static_assert(SET_EXT_LEN <= SL_EXT_MAX, "the extension fits what every release reads (SL_EXT_MAX)");
static void settings_ext_pack(uint8_t *d)
{
    uint32_t crc;
    d[0] = SET_EXT_VERSION;
    d[1] = SET_EXT_N;
    meq_pack(d + 2);
    pad_pack(d + 2 + MEQ_BYTES);
    d[2u + MEQ_BYTES + PAD_BYTES] = cfg.clock_delay;
    d[3u + MEQ_BYTES + PAD_BYTES] = cfg.mpe == MPE_ON ? 1u : cfg.mpe == MPE_AUTO ? 2u : 0u;
    d[4u + MEQ_BYTES + PAD_BYTES] = cfg.vel_level;
    d[5u + MEQ_BYTES + PAD_BYTES] = cfg.quantize;
    d[6u + MEQ_BYTES + PAD_BYTES] = cfg.limiter;
    d[7u + MEQ_BYTES + PAD_BYTES] = cfg.bluetooth;
    d[8u + MEQ_BYTES + PAD_BYTES] = cfg.row_quiet;
    tun_pack(d + 9u + MEQ_BYTES + PAD_BYTES);
    d[LINK_AT] = (uint8_t)((link_on ? 1u : 0u) | (link_peer[0] & (LINK_PEER_ON | LINK_PEER_RANDOM)) << 1 | (uint32_t)link_sync << 3);
    memcpy(d + LINK_AT + 1u, link_peer + 1, LINK_BYTES - 1u);
    d[FLAGS_AT] = cfg.ask_off ? 1u : 0u;
    crc = m1_crc16(d, 2u + SET_EXT_N);
    d[2u + SET_EXT_N] = (uint8_t)crc;
    d[3u + SET_EXT_N] = (uint8_t)(crc >> 8);
}
/* the settings record's extension into the settings (patch_boot, after the record) */
static void settings_ext_load(void)
{
    uint8_t d[SL_EXT_MAX];
    uint32_t n;
    meq_defaults();
    pad_defaults();
    cfg.clock_delay = 0;
    cfg.mpe = MPE_AUTO;
    cfg.vel_level = 0;
    cfg.quantize = 0;
    cfg.limiter = 2;
    cfg.bluetooth = 0;
    cfg.row_quiet = 0;
    tun_unpack(d, 0);                           /* (TUNING EQUAL, TUNING OUT OFF) */
    link_on = 0;
    memset(link_peer, 0, sizeof link_peer);
    link_sync = 0;
    cfg.ask_off = 0;
    if (sl_ext(SL_SETTINGS, d, SL_EXT_MAX) || d[0] != SET_EXT_VERSION || d[1] < MEQ_BYTES || (n = 2u + d[1]) + 2u > SL_EXT_MAX
        || m1_crc16(d, n) != (uint32_t)(d[n] | d[n + 1u] << 8))
        return;
    meq_unpack(d + 2);
    if (d[1] >= MEQ_BYTES + PAD_BYTES)
        pad_unpack(d + 2 + MEQ_BYTES);
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 1u)
        cfg.clock_delay = d[2u + MEQ_BYTES + PAD_BYTES] > CIN_DELAY_MAX ? (uint8_t)CIN_DELAY_MAX : d[2u + MEQ_BYTES + PAD_BYTES];
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 2u) {
        uint32_t b = d[3u + MEQ_BYTES + PAD_BYTES];
        cfg.mpe = b == 1u ? MPE_ON : b == 2u ? MPE_AUTO : MPE_OFF;
    }
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 3u && d[4u + MEQ_BYTES + PAD_BYTES] <= 100u)   /* (anything else: off) */
        cfg.vel_level = (uint8_t)(d[4u + MEQ_BYTES + PAD_BYTES] / VEL_LEVEL_STEP * VEL_LEVEL_STEP);
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 4u && d[5u + MEQ_BYTES + PAD_BYTES] <= 2u)   /* (anything else: 100 %) */
        cfg.quantize = d[5u + MEQ_BYTES + PAD_BYTES];
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 5u && d[6u + MEQ_BYTES + PAD_BYTES] <= 4u)   /* (anything else: -6 dB) */
        cfg.limiter = d[6u + MEQ_BYTES + PAD_BYTES];
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 6u)
        cfg.bluetooth = d[7u + MEQ_BYTES + PAD_BYTES] == 1u;   /* (anything else: OFF) */
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 7u)
        cfg.row_quiet = d[8u + MEQ_BYTES + PAD_BYTES] == 1u;   /* (anything else: ON) */
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 8u)
        tun_unpack(d + 9u + MEQ_BYTES + PAD_BYTES, d[1] - (MEQ_BYTES + PAD_BYTES + 7u) < TUN_BYTES ? d[1] - (MEQ_BYTES + PAD_BYTES + 7u) : TUN_BYTES);
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES + LINK_BYTES) {   /* (the bits it does not know: ignored) */
        link_on = d[LINK_AT] & 1u;
        link_sync = (uint8_t)(d[LINK_AT] >> 3);
        if (link_sync & 3u)
            link_on = 0;
        if (d[LINK_AT] >> 1 & LINK_PEER_ON) {
            link_peer[0] = (uint8_t)(d[LINK_AT] >> 1 & (LINK_PEER_ON | LINK_PEER_RANDOM));
            memcpy(link_peer + 1, d + LINK_AT + 1u, LINK_BYTES - 1u);
        }
    }
    if (d[1] >= MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES + LINK_BYTES + 1u)   /* (the bits it does not know: ignored) */
        cfg.ask_off = d[FLAGS_AT] & 1u;
}
