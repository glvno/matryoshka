/* SPDX-License-Identifier: GPL-3.0-only */
/* The global tuning's firmware side (firmware/src/tuning.h, #1795) on the host: the MIDI Tuning Standard scale/octave
 * tuning in all four forms (1-byte and 2-byte, real time and not), any device ID, the channel bits against MIDI CHANNEL
 * (OMNI: any), wrong lengths and other messages; TUNING on the panel sent with TUNING OUT on, the 2-byte real-time form,
 * which reads back as the same table; a received tuning never sent on; Bluetooth's SysEx packets collected into a frame;
 * the settings extension's TUNING bytes; ADAPT (#1834): its settings values, and TUNING OUT's rate-limited chords.
 *   tools/tuning_test.sh */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static struct { uint8_t ch, tun_key, tun_out; } cfg;   /* (ui.c's) */
#include "tuning_stubs.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

/* a scale/octave frame's bytes between F0 and F7: rt 7F or 7E, two the 2-byte form, the channel bytes, the 12 offsets
 * (cents x 100 for the 2-byte form as its 14-bit value; cents for the 1-byte one) */
static uint32_t frame(uint8_t *f, uint8_t rt, uint8_t dev, int two, uint8_t ff, uint8_t gg, uint8_t hh, const int32_t *v)
{
    uint32_t n = 0, i;
    f[n++] = rt;
    f[n++] = dev;
    f[n++] = 8;
    f[n++] = two ? 9 : 8;
    f[n++] = ff;
    f[n++] = gg;
    f[n++] = hh;
    for (i = 0; i < 12u; i++) {
        if (two) {
            f[n++] = (uint8_t)(v[i] >> 7);
            f[n++] = (uint8_t)(v[i] & 127);
        } else
            f[n++] = (uint8_t)v[i];
    }
    return n;
}
static int table_is(const int16_t *want)
{
    return !memcmp(eng_tun, want, sizeof eng_tun);
}

int main(void)
{
    uint8_t f[40];
    int32_t v[12];
    int16_t want[12], ji[12];
    uint32_t n, i;

    /* the 2-byte form, real time, device 7F, every channel: 100 / 8192 cent a step, 2 / 3 of an octave Q16 step, rounded
     * half away from zero */
    for (i = 0; i < 12u; i++) {
        int32_t d = ((int32_t)i - 6) * 1000;
        v[i] = 8192 + d;
        want[i] = (int16_t)((2 * d + (d < 0 ? -1 : 1)) / 3);
    }
    n = frame(f, 0x7F, 0x7F, 1, 3, 0x7F, 0x7F, v);
    check("2-byte real time: a scale/octave frame, taken; every class under a semitone from the table now: it glides (#1834)", mts_frame(f, n) == 1 && table_is(want) && eng_tun_now == 2);
    check("  TUNING shows MTS, kept 5 s later (the save's timer), not sent on", cfg.tun_key == TUN_MTS && gt_due && !sent_count);
    /* non-real time: new notes only */
    n = frame(f, 0x7E, 0x05, 1, 3, 0x7F, 0x7F, v);
    check("2-byte non-real time, any device ID: new notes only", mts_frame(f, n) == 1 && eng_tun_now == 0 && table_is(want));
    /* the 1-byte form: cents, 64 = 0 */
    for (i = 0; i < 12u; i++) {
        int32_t d = (int32_t)i * 5 - 30;
        v[i] = 64 + d;
        want[i] = (int16_t)((8192 * d + (d < 0 ? -75 : 75)) / 150);
    }
    n = frame(f, 0x7F, 0x10, 0, 3, 0x7F, 0x7F, v);
    check("1-byte real time: a cent a step (65536 / 1200), gliding", mts_frame(f, n) == 1 && table_is(want) && eng_tun_now == 2 && want[0] == -1638);
    n = frame(f, 0x7E, 0x10, 0, 3, 0x7F, 0x7F, v);
    check("1-byte non-real time", mts_frame(f, n) == 1 && eng_tun_now == 0);
    for (i = 0; i < 12u; i++)                   /* C from -30 cents to +99: a semitone or more lands at once */
        v[i] = 8192 + (i ? 0 : 8110);
    n = frame(f, 0x7F, 0x7F, 1, 3, 0x7F, 0x7F, v);
    check("2-byte real time moving one class by a semitone or more: at once, not gliding", mts_frame(f, n) == 1 && eng_tun_now == 1);
    for (i = 0; i < 12u; i++)                   /* (the 1-byte non-real-time frame again, for the channel checks) */
        v[i] = 64 + (int32_t)i * 5 - 30;
    n = frame(f, 0x7E, 0x10, 0, 3, 0x7F, 0x7F, v);
    /* channels: MIDI CHANNEL 9 (gg bit 1), 16 (ff bit 1), 1 (hh bit 0); OMNI takes any bit, none takes nothing */
    memset(eng_tun, 0, sizeof eng_tun);
    eng_tun_calls = 0;
    cfg.ch = 9;
    n = frame(f, 0x7F, 0x7F, 0, 0, 0x7D, 0x7F, v);
    check("MIDI CHANNEL 9, its bit clear: dropped (but claimed)", mts_frame(f, n) == 1 && !eng_tun_calls);
    n = frame(f, 0x7F, 0x7F, 0, 0, 0x02, 0, v);
    check("MIDI CHANNEL 9, its bit alone: taken", mts_frame(f, n) == 1 && eng_tun_calls == 1);
    cfg.ch = 16;
    n = frame(f, 0x7F, 0x7F, 0, 2, 0, 0, v);
    check("MIDI CHANNEL 16: ff bit 1", mts_frame(f, n) == 1 && eng_tun_calls == 2);
    cfg.ch = 1;
    n = frame(f, 0x7F, 0x7F, 0, 2, 0x7F, 0x7E, v);
    check("MIDI CHANNEL 1, every bit but its own: dropped", mts_frame(f, n) == 1 && eng_tun_calls == 2);
    cfg.ch = 0;
    n = frame(f, 0x7F, 0x7F, 0, 0, 0, 0, v);
    check("OMNI, no channel bit: dropped", mts_frame(f, n) == 1 && eng_tun_calls == 2);
    n = frame(f, 0x7F, 0x7F, 0, 0, 0x10, 0, v);
    check("OMNI, any one bit: taken", mts_frame(f, n) == 1 && eng_tun_calls == 3);
    /* lengths and other messages */
    n = frame(f, 0x7F, 0x7F, 1, 3, 0x7F, 0x7F, v);
    check("2-byte form a byte short: claimed, dropped", mts_frame(f, n - 1u) == 1 && eng_tun_calls == 3);
    n = frame(f, 0x7F, 0x7F, 0, 3, 0x7F, 0x7F, v);
    check("1-byte form a byte long: claimed, dropped", mts_frame(f, n + 1u) == 1 && eng_tun_calls == 3);
    {
        static const uint8_t ident[] = {0x7E, 0x7F, 0x06, 0x01}, single[] = {0x7F, 0x7F, 0x08, 0x02, 0, 1, 60, 60, 0, 0},
                             editor[] = {0x7D, 'M', '1', 1};
        check("other universal SysEx (identity request, single-note tuning) and the editor's: not claimed",
              !mts_frame(ident, sizeof ident) && !mts_frame(single, sizeof single) && !mts_frame(editor, sizeof editor)
              && !mts_frame(ident, 3u) && eng_tun_calls == 3);
    }
    /* every offset 0: EQUAL */
    for (i = 0; i < 12u; i++)
        v[i] = 8192;
    n = frame(f, 0x7F, 0x7F, 1, 3, 0x7F, 0x7F, v);
    memset(want, 0, sizeof want);
    check("a received equal temperament shows EQUAL", mts_frame(f, n) == 1 && cfg.tun_key == 0 && table_is(want));
    /* the menu on SYSTEM 3/4 redraws */
    page = PAGE_MENU, menu_tab = MT_SYSTEM, menu_page2 = 2, ui_dirty = 0;
    mts_frame(f, n);
    check("GLO > SYSTEM 3/4 on screen: redrawn", ui_dirty == 1);

    /* TUNING on the panel: JI D; out only with TUNING OUT on, as the 2-byte real-time form to every device and channel */
    cfg.tun_out = 0;
    sent_count = 0;
    tun_key(3);
    tun_ji(3, ji);
    check("TUNING JI D: just intonation on D to the engine, sounding notes too; TUNING OUT off: nothing sent",
          cfg.tun_key == 3 && table_is(ji) && eng_tun_now == 1 && !sent_count && ji[2] == 0 && ji[6] == JI_Q16[4]);
    cfg.tun_out = 1;
    tun_key(3);
    {
        static const uint8_t head[8] = {0xF0, 0x7F, 0x7F, 0x08, 0x09, 0x03, 0x7F, 0x7F};
        int16_t back[12];
        /* D (pc 2) is the root: 8192 = 40 00; F# (pc 6) 5/4 = -747: 8192 - 1120.5 rounded away = 7071 = 37 1F */
        check("TUNING OUT on: 33 bytes, F0 7F 7F 08 09 03 7F 7F .. F7", sent_count == 1 && sent_n == 33u && !memcmp(sent, head, 8)
              && sent[32] == 0xF7 && sent[8 + 4] == 0x40 && sent[9 + 4] == 0 && sent[8 + 12] == 0x37 && sent[9 + 12] == 0x1F);
        memcpy(back, ji, sizeof back);
        memset(eng_tun, 0, sizeof eng_tun);
        mts_frame(sent + 1, sent_n - 2u);
        check("  read back by an FM-1 (mts_frame): the same table, exactly", table_is(back) && cfg.tun_key == TUN_MTS);
        sent_count = 0;
        mts_frame(sent + 1, sent_n - 2u);
        check("  a received tuning is never sent on", !sent_count);
        tun_key(0);
        memset(want, 0, sizeof want);
        check("TUNING EQUAL: every offset 0, sent (all 40 00)", table_is(want) && sent_count == 1 && sent[8] == 0x40 && sent[31] == 0);
    }

    /* Bluetooth: SysEx in USB-MIDI packets (CIN 4 three bytes, 5 / 6 / 7 the end with 1 / 2 / 3), one frame at a time */
    {
        uint8_t m[33];
        uint32_t k;
        int16_t back[12];
        tun_ji(8, back);
        cfg.tun_out = 1;
        tun_key(8);
        memcpy(m, sent, 33);
        for (k = 0; k + 3u < 33u; k += 3u)   /* (30 bytes in ten CIN 4 packets, then F7 .. as CIN 6: 2 bytes) */
            tun_ble_in(4u | (uint32_t)m[k] << 8 | (uint32_t)m[k + 1u] << 16 | (uint32_t)m[k + 2u] << 24);
        tun_ble_in(6u | (uint32_t)m[30] << 8 | (uint32_t)m[31] << 16);
        check("Bluetooth: an unfinished frame waits", !ble_sx_n);
        tun_ble_in(5u | (uint32_t)m[32] << 8);
        check("Bluetooth: F0 .. F7 over 12 packets: a 31-byte frame for the main loop", ble_sx_n == 31u && !memcmp(ble_sx, m + 1, 31));
        memset(eng_tun, 0, sizeof eng_tun);
        check("  taken as from USB", mts_frame(ble_sx, ble_sx_n) == 1 && table_is(back));
        tun_ble_in(4u | 0xF0u << 8 | 0x7Fu << 16 | 0x7Fu << 24);
        tun_ble_in(6u | 0x08u << 8 | 0xF7u << 16);
        check("  another frame while one waits: dropped", ble_sx_n == 31u && ble_sx[2] == 8);
        ble_sx_n = 0;
        for (k = 0; k < 11u; k++)            /* a SysEx of 33 data bytes: longer than any tuning */
            tun_ble_in(4u | (k ? 0x11u : 0xF0u) << 8 | 0x11u << 16 | 0x11u << 24);
        tun_ble_in(7u | 0x11u << 8 | 0x11u << 16 | 0xF7u << 24);
        check("  a SysEx longer than a tuning: dropped", !ble_sx_n);
        tun_ble_in(4u | 0xF0u << 8 | 0x7Eu << 16 | 0x7Fu << 24);
        tun_ble_in(7u | 0x06u << 8 | 0x01u << 16 | 0xF7u << 24);
        check("  a short one (identity request) waits, and mts_frame leaves it", ble_sx_n == 4u && !mts_frame(ble_sx, ble_sx_n));
        ble_sx_n = 0;
    }

    /* the settings extension's 19 bytes: TUNING | TUNING OUT << 7, the table in 12 bits a step of 4 */
    {
        uint8_t d[TUN_BYTES];
        int16_t mts[12];
        uint32_t k;
        int ok = 1;
        for (k = 0; k < 12u; k++)
            mts[k] = (int16_t)((int32_t)k * 993 - 5461);
        eng_tuning(mts, 1);
        cfg.tun_key = TUN_MTS;
        cfg.tun_out = 1;
        tun_pack(d);
        cfg.tun_key = cfg.tun_out = 0;
        memset(eng_tun, 0, sizeof eng_tun);
        tun_unpack(d, TUN_BYTES);
        for (k = 0; k < 12u; k++)
            ok &= eng_tun[k] - mts[k] <= 2 && mts[k] - eng_tun[k] <= 2;
        check("settings: MTS and its table (-100 .. +99 cents) back to within 2 steps, TUNING OUT on, to new notes", ok && d[0] == (TUN_MTS | 128u)
              && cfg.tun_key == TUN_MTS && cfg.tun_out == 1 && eng_tun_now == 0);
        tun_unpack(d, TUN_BYTES - 1u);
        memset(want, 0, sizeof want);
        check("settings: MTS without its whole table reads EQUAL", cfg.tun_key == 0 && table_is(want));
        d[0] = 7;
        tun_unpack(d, 1u);
        tun_ji(7, ji);
        check("settings: JI F# needs only its byte (TUNING OUT off)", cfg.tun_key == 7 && !cfg.tun_out && table_is(ji));
        d[0] = 27;
        tun_unpack(d, TUN_BYTES);
        check("settings: a value past ADAPT B reads EQUAL", cfg.tun_key == 0 && table_is(want) && !eng_tun_adapt);
        d[0] = TUN_ADAPT | 128u;
        tun_unpack(d, 1u);
        check("settings: ADAPT (#1834) needs only its byte: zero-sum adapt on, from equal temperament", cfg.tun_key == TUN_ADAPT && cfg.tun_out
              && eng_tun_adapt == 1u && table_is(want));
        d[0] = TUN_ADAPT + 10u;
        tun_unpack(d, 1u);
        check("settings: ADAPT A: adapt anchored on A (mode 2 + 9)", cfg.tun_key == TUN_ADAPT + 10u && eng_tun_adapt == 11u);
        tun_unpack(d, 0);
        check("settings: none (from before #1795): EQUAL, TUNING OUT off", cfg.tun_key == 0 && !cfg.tun_out && table_is(want) && !eng_tun_adapt);
    }

    /* ADAPT on the panel (#1834): the engine's adapt mode; TUNING OUT sends the chord's table at once, then each chord the
     * engine takes, the latest at most every TUN_GAP_MS */
    {
        uint32_t k, n0;
        for (k = 0; k < 12u; k++)
            eng_ad_table[k] = (int16_t)(k * 50);
        cfg.tun_out = 1;
        fm1_ms = 1000;
        n0 = sent_count;
        tun_key(TUN_ADAPT + 1u);
        check("ADAPT C: adapt anchored on C, its table sent at once, no table handed over", eng_tun_adapt == 2u && sent_count == n0 + 1u
              && sent[0] == 0xF0 && sent[4] == 9);
        tun_poll();
        check("  no chord taken since: nothing more", sent_count == n0 + 1u);
        eng_ad_seq++;
        fm1_ms += 40;
        tun_poll();
        check("  a chord 40 ms later waits", sent_count == n0 + 1u);
        eng_ad_seq++;
        eng_ad_table[0] = -400;
        fm1_ms += 60;
        tun_poll();
        check("  100 ms after the last: the latest chord's table, once", sent_count == n0 + 2u && sent[8] == (8192 - 600) >> 7 && sent[9] == ((8192 - 600) & 127));
        tun_poll();
        check("  then nothing until the next chord", sent_count == n0 + 2u);
        eng_ad_seq++;
        fm1_ms += 100;
        cfg.tun_out = 0;
        tun_poll();
        check("  TUNING OUT off: nothing", sent_count == n0 + 2u);
        cfg.tun_out = 1;
        tun_key(3);
        check("JI D after ADAPT: a table handed over turns adapt off", !eng_tun_adapt && cfg.tun_key == 3);
        eng_ad_seq++;
        fm1_ms += 200;
        n0 = sent_count;
        tun_poll();
        check("  and TUNING OUT sends no chords", sent_count == n0);
        /* FM-1 LINK's leader (D-1858): TUNING OUT off, each chord still goes to the other FM-1 (tun_link_on), as it plays
         * now; a received tuning (MTS) never does */
        cfg.tun_out = 0;
        tun_key(TUN_ADAPT);
        tun_link_due = 0;
        tun_link_on = 1;
        n0 = sent_count;
        eng_ad_seq++;
        eng_ad_table[5] = 123;
        fm1_ms += 200;
        tun_poll();
        {
            int16_t q[12];
            check("FM-1 LINK leading, TUNING OUT off: ADAPT's chord due for the link (nothing to USB), its table as it plays",
                  tun_link_due && sent_count == n0 && tun_link_table(q) && q[5] == 123);
            tun_link_due = 0;
            tun_link_on = 0;
            eng_ad_seq++;
            fm1_ms += 200;
            tun_poll();
            check("  not leading: nothing due", !tun_link_due);
            tun_key(4);
            check("  TUNING JI D#: due, its table", tun_link_due && tun_link_table(q) && !memcmp(q, (tun_ji(4, ji), ji), sizeof q));
            cfg.tun_key = TUN_MTS;
            check("  a received tuning (MTS): none to send on", !tun_link_table(q));
            cfg.tun_key = 0;
        }
    }
    printf(fails ? "tuning: %d FAILED\n" : "tuning: all ok\n", fails);
    return fails != 0;
}
