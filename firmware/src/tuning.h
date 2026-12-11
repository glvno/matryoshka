/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* The global tuning (#1795): an offset per pitch class that every patch plays in (engine.h eng_tuning), never a patch's.
 * GLO > SYSTEM 3/4 TUNING: EQUAL, JI C .. JI B (5-limit just intonation on that key), ADAPT and ADAPT C .. ADAPT B
 * (adaptive just intonation, #1834: each chord tuned pure as it sounds, zero-sum or anchored on the key; engine.h
 * eng_tuning_adapt) or MTS (a tuning received); TUNING OUT: the panel's TUNING goes out over USB, under ADAPT each chord
 * the engine takes (tun_poll, at most one message per TUN_GAP_MS). Kept without SAVE in the settings extension
 * (settings_ext.h).
 *   in   the MIDI Tuning Standard's scale/octave tuning, F0 7E|7F <any device> 08 08|09 <channels> <12 offsets> F7, from
 *        USB (host_frame.h, through fm1live.c live_frame) and Bluetooth (midi_ble.c: tun_ble_in collects it in the BLE
 *        interrupt, ble_poll hands it here), when its channel bits include MIDI CHANNEL (OMNI: any). Real time (7F) moves
 *        the sounding notes too (gliding when no pitch class moves a semitone or more, #1834), non-real time only the
 *        notes after it. It shows as MTS (all offsets 0: EQUAL) and is
 *        never sent on, so a chain of FM-1s never loops.
 *   out  TUNING turned on the panel (or TUNING OUT switched on) sends its table over USB as the 2-byte real-time form, to
 *        every device (7F) and all 16 channels, while TUNING OUT is on (OFF as made). A tuning received is not sent.
 *        Under ADAPT the table sent is the chord's, as the engine glides to it. The FM-1 that leads FM-1 LINK sends
 *        the same message to the other FM-1 over Bluetooth whatever TUNING OUT says (tun_link_on, midi_ble.c lk_idle,
 *        D-1858); a tuning received (MTS) is not sent there either.
 * Needs cfg, TUN_MTS, page, menu_tab, menu_page2, ui_dirty (ui.c), gt_changed (tempo_glo.h), ota_wire_send (usb.c),
 * fm1_ms, ENG_POOL. Included by modular.c before midi_ble.c; firmware/test/tuning_test.c checks it. web/src/tuning.ts is
 * the editor's side (the same table and message). */

/* 5-limit just intonation above the root, octaves Q16 minus equal temperament: 1/1 16/15 9/8 6/5 5/4 4/3 45/32 3/2 8/5
 * 5/3 9/5 15/8 (web/src/tuning.ts JI_Q16, the same) */
static const int16_t JI_Q16[12] = {0, 641, 214, 854, -747, -107, -534, 107, 747, -854, 961, -641};

/* TUNING k's table: JI on key k - 1 for k = 1..12, else every offset 0 */
static void tun_ji(uint32_t k, int16_t *q)
{
    uint32_t pc;
    for (pc = 0; pc < 12u; pc++)
        q[pc] = k && k < TUN_MTS ? JI_Q16[(pc + 13u - k) % 12u] : 0;
}

/* the table as the 2-byte real-time form, to every device (7F) and all 16 channels: 8192 + offset x 3 / 2 rounded half
 * away from 0 (TUNING OUT over USB; FM-1 LINK's leader, link_sync.h) */
static void tun_frame(const int16_t *q, uint8_t *m)
{
    uint32_t i;
    m[0] = 0xF0u, m[1] = m[2] = 0x7Fu, m[3] = 0x08u, m[4] = 0x09u, m[5] = 0x03u, m[6] = m[7] = 0x7Fu;
    for (i = 0; i < 12u; i++) {
        int32_t v = 8192 + (3 * q[i] + (q[i] < 0 ? -1 : 1)) / 2;
        v = v < 0 ? 0 : v > 16383 ? 16383 : v;
        m[8u + 2u * i] = (uint8_t)(v >> 7);
        m[9u + 2u * i] = (uint8_t)(v & 127);
    }
    m[32] = 0xF7;
}
/* FM-1 LINK (link_sync.h): its leader sends the tuning when tun_link_due (a new one), and leads it now while tun_link_on.
 * A received tuning (MTS) is never sent on */
static uint8_t tun_link_due ENG_POOL, tun_link_on ENG_POOL;
/* the table out over USB (TUNING OUT); FM-1 LINK told */
static void tun_send(const int16_t *q)
{
    uint8_t m[33];
    tun_link_due = 1;
    if (!cfg.tun_out)
        return;
    tun_frame(q, m);
    (void)ota_wire_send(m, sizeof m);
}

/* TUNING OUT under ADAPT (#1834): at most one chord every TUN_GAP_MS (the engine keeps what went out: eng_adapt_out) */
#define TUN_GAP_MS 100u
/* TUNING set on the panel to k (0 EQUAL, 1..12 JI C .. B, TUN_ADAPT ADAPT, then ADAPT C .. B): the sounding notes move
 * (under ADAPT they glide to the chord's table), and it goes out with TUNING OUT on */
static void tun_key(uint32_t k)
{
    int16_t q[12];
    cfg.tun_key = (uint8_t)k;
    if (k >= TUN_ADAPT) {
        eng_tuning_adapt(k - TUN_MTS);
        eng_adapt_table(q);
        (void)eng_adapt_out(fm1_ms, 0);             /* (this chord's table counts as sent) */
    } else {
        tun_ji(k, q);
        eng_tuning(q, 1);
    }
    tun_send(q);
}
/* the main loop: under ADAPT the table of each chord the engine takes, the latest one at most once every TUN_GAP_MS (a
 * fast passage does not flood USB or the link), with TUNING OUT on or while FM-1 LINK's leader */
static void tun_poll(void)
{
    int16_t q[12];
    if (cfg.tun_key < TUN_ADAPT || !(cfg.tun_out || tun_link_on) || !eng_adapt_out(fm1_ms, TUN_GAP_MS))
        return;
    eng_adapt_table(q);
    tun_send(q);
}
/* FM-1 LINK's leader: the tuning as it plays now, the chord's under ADAPT (0: a received one, which is not sent on) */
static int tun_link_table(int16_t *q)
{
    if (cfg.tun_key == TUN_MTS)
        return 0;
    if (cfg.tun_key >= TUN_ADAPT)
        eng_adapt_table(q);
    else
        tun_ji(cfg.tun_key, q);
    return 1;
}

/* a real-time tuning received that moves no pitch class by a semitone or more (octaves Q16) glides, a syntonic comma per
 * 100 ms (engine.h eng_tuning now 2): FM-1s following a leader's ADAPT glide with it; a larger change lands at once */
#define TUN_GLIDE_MAX 5461
/* a received frame (the bytes between F0 and F7): 1 if it is a scale/octave tuning (taken when its channel bits name MIDI
 * CHANNEL, any when that is OMNI; a wrong length or another channel is dropped), 0 if it is something else */
static int mts_frame(const uint8_t *p, uint32_t n)
{
    int16_t q[12], cur[12];
    uint32_t i, two, ch, any = 0, far = 0;
    if (n < 4u || (p[0] | 1u) != 0x7Fu || p[2] != 8u || (p[3] != 8u && p[3] != 9u))
        return 0;
    two = p[3] == 9u;
    if (n != (two ? 31u : 19u))
        return 1;
    ch = (uint32_t)p[6] | (uint32_t)p[5] << 7 | (uint32_t)(p[4] & 3u) << 14;   /* (the channel bits: 1..16 as bits 0..15) */
    if (cfg.ch ? !(ch >> (cfg.ch - 1u) & 1u) : !ch)
        return 1;
    for (i = 0; i < 12u; i++) {
        int32_t d = two ? ((int32_t)p[7u + 2u * i] << 7 | p[8u + 2u * i]) - 8192 : (int32_t)p[7u + i] - 64;
        /* the 2-byte form: 100 / 8192 cent a step, 2 / 3 of an octave Q16 step; the 1-byte form: a cent, 8192 / 150 */
        q[i] = (int16_t)(two ? (2 * d + (d < 0 ? -1 : 1)) / 3 : (8192 * d + (d < 0 ? -75 : 75)) / 150);
        any |= (uint32_t)q[i];
    }
    eng_tuning_get(cur);                        /* (real time and under a semitone from the table now: it glides, #1834) */
    for (i = 0; i < 12u; i++)
        far |= q[i] - cur[i] >= TUN_GLIDE_MAX || cur[i] - q[i] >= TUN_GLIDE_MAX;
    eng_tuning(q, p[0] != 0x7Fu ? 0 : far ? 1 : 2);
    cfg.tun_key = any ? (uint8_t)TUN_MTS : 0u;
    gt_changed(fm1_ms);                         /* (kept 5 s later, as LIMITER) */
    if (page == PAGE_MENU && menu_tab == MT_SYSTEM && menu_page2 == 2u)
        ui_dirty = 1;                           /* (GLO > SYSTEM 3/4 on screen: TUNING shows it) */
    return 1;
}

/* Bluetooth (midi_ble.c, the BLE interrupt): a SysEx packet (USB-MIDI CIN 4..7) collected into ble_sx; a whole frame that
 * fits waits in ble_sx_n for the main loop (ble_poll), which looks at it with mts_frame. A frame longer than a tuning, or
 * one that comes while the last waits, is dropped */
static uint8_t ble_sx[31] ENG_POOL;
static uint8_t ble_sx_at ENG_POOL;              /* bytes collected; 0xFF: none until the next F0 */
static volatile uint8_t ble_sx_n ENG_POOL;      /* a frame's length, until the main loop took it */
static void tun_ble_in(uint32_t pkt)
{
    uint32_t cin = pkt & 15u, k, b;
    for (k = 0; k < (cin == 4u ? 3u : cin - 4u); k++) {
        b = (pkt >> (8u + 8u * k)) & 0xFFu;
        if (b == 0xF0u)
            ble_sx_at = ble_sx_n ? 0xFFu : 0u;
        else if (b == 0xF7u) {
            if (ble_sx_at <= sizeof ble_sx && !ble_sx_n)
                ble_sx_n = ble_sx_at;
            ble_sx_at = 0xFFu;
        } else if (ble_sx_at < sizeof ble_sx)
            ble_sx[ble_sx_at++] = (uint8_t)b;
        else
            ble_sx_at = 0xFFu;
    }
}

/* the settings extension's TUNING bytes (settings_ext.h): TUNING with TUNING OUT in bit 7, then the table as 12 offsets of
 * 12 bits (octaves Q16 / 4, two in three bytes), which a TUNING of MTS plays after a power cycle */
#define TUN_BYTES 19u
static void tun_pack(uint8_t *d)
{
    int16_t q[12];
    uint32_t i, a, b;
    eng_tuning_get(q);
    d[0] = (uint8_t)(cfg.tun_key | (cfg.tun_out ? 128u : 0u));
    for (i = 0; i < 12u; i += 2u) {
        a = (uint32_t)((q[i] + 2) >> 2) & 0xFFFu;
        b = (uint32_t)((q[i + 1u] + 2) >> 2) & 0xFFFu;
        d[1u + 3u * i / 2u] = (uint8_t)a;
        d[2u + 3u * i / 2u] = (uint8_t)(a >> 8 | b << 4);
        d[3u + 3u * i / 2u] = (uint8_t)(b >> 4);
    }
}
/* n: how many of the TUNING bytes the record holds (0: none, from before #1795: EQUAL, TUNING OUT off). Firmware before
 * #1834 reads ADAPT and ADAPT C .. B (above TUN_MTS) as EQUAL */
static void tun_unpack(const uint8_t *d, uint32_t n)
{
    int16_t q[12];
    uint32_t i, k = n ? d[0] & 127u : 0u;
    cfg.tun_out = n && d[0] >> 7;
    cfg.tun_key = (uint8_t)(k > TUN_LAST || (k == TUN_MTS && n < TUN_BYTES) ? 0u : k);   /* (anything else: EQUAL) */
    tun_ji(cfg.tun_key, q);
    if (cfg.tun_key == TUN_MTS)
        for (i = 0; i < 12u; i += 2u) {
            uint32_t b0 = d[1u + 3u * i / 2u], b1 = d[2u + 3u * i / 2u], b2 = d[3u + 3u * i / 2u];
            q[i] = (int16_t)(((int32_t)((b0 | (b1 & 15u) << 8) << 20) >> 20) * 4);
            q[i + 1u] = (int16_t)(((int32_t)((b1 >> 4 | b2 << 4) << 20) >> 20) * 4);
        }
    eng_tuning(q, 0);
    if (cfg.tun_key >= TUN_ADAPT)
        eng_tuning_adapt(cfg.tun_key - TUN_MTS);
}
