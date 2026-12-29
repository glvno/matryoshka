/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define FELUCCA_DEVICE_IDENTITY 1
#define M1_NAME 20u
#define M1_SLOTS 64u
static uint32_t bank_slots = M1_SLOTS;  /* (proto.c's) */
#define M1_PATCH_MAX 7680u
static uint8_t m1_up[M1_PATCH_MAX];
#define ENG_POOL
#include "../src/device_identity.h"
static uint8_t flash[0x100000], saved[0x100000];
static int cut=-1;
static int bad_program;
static int st_read(uint32_t a, void *p, uint32_t n) { assert(a+n<=sizeof flash); memcpy(p,flash+a,n); return 0; }
static int st_erase(uint32_t a) { if(cut==0) return -1; if(cut>0) cut--; memset(flash+a,255,4096); return 0; }
static int st_prog(uint32_t a, const uint8_t *p, uint32_t n) {
    for(uint32_t i=0;i<n;i++) { if(cut==0) return -1; if(cut>0) cut--; flash[a+i]&=p[i]; }
    if (bad_program && n == (uint32_t)bad_program) flash[a] ^= 1u; /* reports success despite a missed bit */
    return 0;
}
static uint16_t m1_crc16(const uint8_t *p,uint32_t n) {
    uint16_t crc=0xffff; for(uint32_t i=0;i<n;i++) { crc^=(uint16_t)p[i]<<8; for(unsigned k=0;k<8;k++) crc=(uint16_t)((crc<<1)^((crc&0x8000)?0x1021:0)); } return crc;
}
static void fm1_wdt_feed(void) {}
#include "../src/slotstore.c"
#include "../src/patstore.c"
#define SET_LEN 16u
static uint8_t flash_ok=1, boot_safe, patches_up=1, ui_dirty;
static void settings_pack(uint8_t *p) { memset(p,0,16); p[0]=1; }
/* the master EQ's settings as main.c's settings extension packs them (master_eq.h meq_pack, meq_unpack, meq_defaults) */
#define MEQ_BYTES 4u
static uint8_t meq[4] = {0, 0, 0, 20};
static void meq_pack(uint8_t *d) { memcpy(d, meq, 4); }
static void meq_unpack(const uint8_t *d) { memcpy(meq, d, 4); }
static void meq_defaults(void) { static const uint8_t flat[4] = {0, 0, 0, 20}; memcpy(meq, flat, 4); }
#include "../src/pad_map.h"
static struct { uint8_t clock_delay, mpe, vel_level, quantize, limiter, bluetooth, row_quiet, ch, tun_key, tun_out, ask_off, clock_in, clock_out, transport_in, transport_out; } cfg = {.limiter = 2};   /* (ui.c's: CLOCK IN DELAY, #870; MPE, #1404; VEL TO LEVEL, D-1460; QUANTIZE, D-843; LIMITER, D-1128; BLUETOOTH, D-1389; ROW PREVIEW, #1636; MIDI CHANNEL; TUNING and TUNING OUT, #1795; ASK TO SAVE, D-908; FM-1 LINK and the FM-1 remembered, #595) */
static uint8_t link_on, link_peer[4];                         /* (ui.c's: FM-1 LINK and the FM-1 it remembers, #595) */
static uint8_t link_sync;                                     /* (ui.c's: broadcast sync's SYNC and GROUP, #1836) */
#define LINK_PEER_ON 1u                                       /* (ui.c's) */
#define LINK_PEER_RANDOM 2u
enum { MPE_OFF, MPE_AUTO, MPE_ON };                           /* (ui.c's) */
#define CIN_DELAY_MAX 200u
#define VEL_LEVEL_STEP 5u
#define TUNING_STUBS_HAVE_UI_DIRTY                             /* (its own, above) */
#include "tuning_stubs.h"
#include "../src/settings_ext.h"
#include "../src/custom_controls.h"
static unsigned image = 1, refreshed, switching;
#define CTL_LAYOUT image
enum { S_OK, S_FLASH, S_WAIT, S_NONE };
static struct { unsigned buttons, pressed, released; } fm1_in;
static int pal_refuse(void) { return switching != 0; }
static void custom_leds(void) { refreshed++; }
#include "../src/custom_store.h"

static void custom_store_test(void)
{
    uint8_t stock[CUSTOM_LEN], map[CUSTOM_LEN], set[SET_LEN], ext[SET_EXT_LEN];
    memset(flash, 255, sizeof flash);
    sl_scan();
    custom_reset(image);
    memcpy(stock, custom_map, sizeof stock);
    memcpy(map, stock, sizeof map);
    map[2] = 5; map[7] = 0; map[23] = CUSTOM_UNDO;
    cfg.ask_off = 0;
    settings_pack(set);
    settings_ext_pack(ext);
    assert(!sl_write_ext(SL_SETTINGS, 0, set, SET_LEN, ext, sizeof ext));
    custom_load();
    assert(!memcmp(custom_map, stock, sizeof stock));
    memcpy(saved, flash, sizeof flash);
    patches_up = 0; assert(m1_controls(0) == S_WAIT && m1_controls(map) == S_WAIT); patches_up = 1;
    boot_safe = 1; assert(m1_controls(map) == S_NONE); boot_safe = 0;
    flash_ok = 0; assert(m1_controls(map) == S_NONE); flash_ok = 1;
    switching = 1; assert(m1_controls(map) == S_WAIT); switching = 0;
    fm1_in.buttons = 1; assert(m1_controls(map) == S_WAIT); fm1_in.buttons = 0;
    fm1_in.pressed = 1; assert(m1_controls(map) == S_WAIT); fm1_in.pressed = 0;
    fm1_in.released = 1; assert(m1_controls(map) == S_WAIT); fm1_in.released = 0;
    assert(!memcmp(saved, flash, sizeof flash) && !memcmp(custom_map, stock, sizeof stock));
    bad_program = SL_SETTINGS_TAIL;
    assert(m1_controls(map) == S_FLASH);
    bad_program = 0;
    sl_scan(); custom_load();
    assert(!memcmp(custom_map, stock, sizeof stock));

    /* Cut every byte through the commit and retirement. A failed SET leaves
     * both the live controls and the rebooted record unchanged. */
    int committed = 0;
    for (int stop = 0; stop <= (int)(sizeof(sl_hdr_t) + SET_LEN + SL_SETTINGS_TAIL + 2u); stop++) {
        memcpy(flash, saved, sizeof flash);
        sl_scan();
        custom_reset(image);
        cfg.ask_off = 1;
        refreshed = 0;
        cut = stop;
        uint32_t status = m1_controls(map);
        cut = -1;
        assert(status == S_FLASH || status == S_OK);
        committed = status == S_OK;
        assert(refreshed == (unsigned)committed && !memcmp(custom_map, committed ? map : stock, sizeof map));
        sl_scan();
        custom_reset(image);
        custom_load();
        settings_ext_load();
        assert(cfg.ask_off == committed && !memcmp(custom_map, committed ? map : stock, sizeof map));
    }
    assert(committed);
    cfg.ask_off = 0;
    assert(!store_write(SL_SETTINGS, 0, set, SET_LEN));
    assert(!sl_move(SL_SETTINGS, SL_SETTINGS));
    sl_scan(); custom_reset(image); custom_load(); settings_ext_load();
    assert(!cfg.ask_off && !memcmp(custom_map, map, sizeof map));
    image = 0; custom_reset(image); custom_load();
    assert(custom_map[1] == 0 && custom_map[2] == 0 && !custom_map[23]);
    image = 1;
    flash[sl_sector_addr(sl_sec[SL_SETTINGS]) + SL_PAYLOAD + SL_MAP_AT + 23] ^= 1; /* still legal, wrong CRC */
    custom_reset(image); custom_load();
    assert(!memcmp(custom_map, stock, sizeof stock));
    assert(m1_controls(map) == S_OK && m1_controls(stock) == S_OK);
    custom_apply(map);
    sl_scan(); custom_load();
    assert(!memcmp(custom_map, stock, sizeof stock));
    puts("Controls: busy, interrupted saves, older settings, relocation, CRC, other image and restore");
}
/* #1107: the settings extension lives beside the settings record, written with it; older firmware sees only the record */
static void settings_ext_test(void)
{
    static const uint8_t mine[4] = {0xFA, 2, 4, 26}, theirs[4] = {6, 0, 0xF0, 3}, flat[4] = {0, 0, 0, 20};
    uint8_t payload[16] = {1, 2, 3}, ext[SET_EXT_LEN], read[16];
    uint32_t n;
    sl_hdr_t h;
    memset(flash, 255, sizeof flash); cut = -1; sl_scan();
    assert(sl_write(SL_SETTINGS, 0, payload, 16) == 0);       /* an older firmware's record: no extension, the EQ flat */
    memcpy(meq, mine, 4); settings_ext_load(); assert(!memcmp(meq, flat, 4) && cfg.mpe == MPE_AUTO);   /* (#1404: MPE at AUTO) */
    memcpy(meq, mine, 4); settings_ext_pack(ext);
    assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN) == 0);
    meq_defaults(); sl_scan(); settings_ext_load();
    assert(!memcmp(meq, mine, 4));                              /* kept across a power cycle (a new scan) */
    pad_set(0, 36); pad_set(23, 51); pad_on = 0; settings_ext_pack(ext);   /* #1067: the pad map, after the EQ */
    assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN) == 0);
    pad_defaults(); sl_scan(); settings_ext_load();
    assert(pad_note[0] == 36 && pad_note[23] == 51 && pad_count() == 2 && !pad_on && !memcmp(meq, mine, 4));
    cfg.clock_delay = 70; cfg.mpe = MPE_OFF; settings_ext_pack(ext);   /* #870: CLOCK IN DELAY, after the pad map */
    assert(ext[1] == MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES + LINK_BYTES + 1u && ext[2 + MEQ_BYTES + PAD_BYTES] == 70 && ext[3 + MEQ_BYTES + PAD_BYTES] == 0);
    assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN) == 0);
    cfg.clock_delay = 0; pad_defaults(); sl_scan(); settings_ext_load();
    assert(cfg.clock_delay == 70 && pad_note[23] == 51 && pad_count() == 2 && !memcmp(meq, mine, 4) && !cfg.mpe);
    cfg.mpe = MPE_ON; settings_ext_pack(ext);                   /* #1404: MPE, after CLOCK IN DELAY: 0 OFF, 1 ON, 2 AUTO */
    assert(ext[3 + MEQ_BYTES + PAD_BYTES] == 1);
    assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN) == 0);
    cfg.mpe = MPE_OFF; sl_scan(); settings_ext_load();
    assert(cfg.mpe == MPE_ON && cfg.clock_delay == 70);
    cfg.mpe = MPE_AUTO; settings_ext_pack(ext);
    assert(ext[3 + MEQ_BYTES + PAD_BYTES] == 2);
    assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN) == 0);
    cfg.mpe = MPE_OFF; sl_scan(); settings_ext_load();
    assert(cfg.mpe == MPE_AUTO && cfg.clock_delay == 70);
    {   /* an extension from before MPE (CLOCK IN DELAY's, 30 bytes): MPE at AUTO */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        settings_ext_pack(old);
        old[1] = MEQ_BYTES + PAD_BYTES + 1u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 1u) == 0);
        sl_scan(); settings_ext_load();
        assert(cfg.mpe == MPE_AUTO && cfg.clock_delay == 70 && pad_note[23] == 51);
    }
    {   /* what the firmware before it (the pad map's) reads of this extension: the CRC over the length byte's bytes holds,
         * and the EQ and the pad map sit where they did */
        uint32_t m = 2u + ext[1];
        assert(m1_crc16(ext, m) == (uint32_t)(ext[m] | ext[m + 1u] << 8) && ext[2 + MEQ_BYTES] == pad_on);
    }
    {   /* an extension from before CLOCK IN DELAY (the pad map's, 29 bytes): its EQ and pad map, the delay at 0 ms; a value
         * past 200 reads as 200 */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        settings_ext_pack(old);
        old[1] = MEQ_BYTES + PAD_BYTES;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 2u) == 0);
        sl_scan(); settings_ext_load();
        assert(cfg.clock_delay == 0 && !cfg.vel_level && pad_note[23] == 51 && !memcmp(meq, mine, 4));
        cfg.clock_delay = 250; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(cfg.clock_delay == CIN_DELAY_MAX);
    }
    {   /* D-1460: VEL TO LEVEL, after MPE: kept across a power cycle; an extension from before it (MPE's, 31 bytes) keeps
         * the delay and MPE and reads off; past 100 reads off, between the steps the step below */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        cfg.clock_delay = 70; cfg.mpe = MPE_ON; cfg.vel_level = 35; settings_ext_pack(old);
        assert(old[3 + MEQ_BYTES + PAD_BYTES] == 1 && old[4 + MEQ_BYTES + PAD_BYTES] == 35);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.vel_level = 0; cfg.mpe = MPE_OFF; cfg.clock_delay = 0; sl_scan(); settings_ext_load();
        assert(cfg.vel_level == 35 && cfg.mpe == MPE_ON && cfg.clock_delay == 70 && pad_note[23] == 51);
        old[1] = MEQ_BYTES + PAD_BYTES + 2u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 1u) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.vel_level && cfg.mpe == MPE_ON && cfg.clock_delay == 70);
        cfg.mpe = MPE_OFF;
        cfg.vel_level = 101; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.vel_level);
        cfg.vel_level = 37; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(cfg.vel_level == 35);
        cfg.vel_level = 0;
    }
    {   /* D-843: QUANTIZE, after VEL TO LEVEL: kept across a power cycle; an extension from before it (VEL TO LEVEL's, 32
         * bytes) keeps VEL TO LEVEL and reads 100 %; past OFF reads 100 % */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        cfg.vel_level = 35; cfg.quantize = 2; settings_ext_pack(old);
        assert(old[5 + MEQ_BYTES + PAD_BYTES] == 2);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.vel_level = 0; cfg.quantize = 0; sl_scan(); settings_ext_load();
        assert(cfg.quantize == 2 && cfg.vel_level == 35);
        old[1] = MEQ_BYTES + PAD_BYTES + 3u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 1u) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.quantize && cfg.vel_level == 35);
        cfg.quantize = 3; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.quantize);
        cfg.vel_level = 0;
    }
    {   /* D-1128: LIMITER, after QUANTIZE: every value (OFF too) kept across a power cycle; an extension from before it
         * (QUANTIZE's, 33 bytes), none, or a value past -12 dB reads -6 dB */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        for (uint8_t v = 0; v <= 4u; v++) {
            cfg.quantize = 1; cfg.limiter = v; settings_ext_pack(old);
            assert(old[6 + MEQ_BYTES + PAD_BYTES] == v);
            assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
            cfg.limiter = 9; cfg.quantize = 0; sl_scan(); settings_ext_load();
            assert(cfg.limiter == v && cfg.quantize == 1);
        }
        old[1] = MEQ_BYTES + PAD_BYTES + 4u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 1u) == 0);
        sl_scan(); settings_ext_load();
        assert(cfg.limiter == 2 && cfg.quantize == 1);
        cfg.limiter = 5; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.limiter = 0; sl_scan(); settings_ext_load();
        assert(cfg.limiter == 2);
        cfg.quantize = 0;
    }
    {   /* D-1389: BLUETOOTH, after LIMITER: ON kept across a power cycle; an extension from before it (LIMITER's, 34 bytes),
         * or a value past ON, reads OFF */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        cfg.bluetooth = 1; settings_ext_pack(old);
        assert(old[7 + MEQ_BYTES + PAD_BYTES] == 1);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.bluetooth = 0; sl_scan(); settings_ext_load();
        assert(cfg.bluetooth == 1 && cfg.limiter == 2);
        old[1] = MEQ_BYTES + PAD_BYTES + 5u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 1u) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.bluetooth && cfg.limiter == 2);
        cfg.bluetooth = 2; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.bluetooth = 1; sl_scan(); settings_ext_load();
        assert(!cfg.bluetooth);
    }
    {   /* #1636: ROW PREVIEW, after BLUETOOTH: OFF kept across a power cycle; an extension from before it (BLUETOOTH's, 35
         * bytes), or a value past OFF, reads ON */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        cfg.bluetooth = 1; cfg.row_quiet = 1; settings_ext_pack(old);
        assert(old[8 + MEQ_BYTES + PAD_BYTES] == 1);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.row_quiet = 0; cfg.bluetooth = 0; sl_scan(); settings_ext_load();
        assert(cfg.row_quiet == 1 && cfg.bluetooth == 1);
        old[1] = MEQ_BYTES + PAD_BYTES + 6u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN - 1u) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.row_quiet && cfg.bluetooth == 1);
        cfg.row_quiet = 2; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.row_quiet = 1; sl_scan(); settings_ext_load();
        assert(!cfg.row_quiet);
        cfg.bluetooth = 0;
    }
    {   /* #1795: TUNING with TUNING OUT, after ROW PREVIEW: JI D with TUNING OUT ON kept across a power cycle and handed to
         * the engine; a tuning received (MTS) keeps its table to within half of 4 octave Q16 steps; an extension from before
         * it (ROW PREVIEW's, 36 bytes) reads EQUAL with TUNING OUT OFF */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc, k;
        int16_t ji[12], mts[12];
        tun_ji(3, ji);
        cfg.tun_out = 1; tun_key(3); settings_ext_pack(old);
        assert(old[9 + MEQ_BYTES + PAD_BYTES] == (3 | 128) && sent_n == 33u);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.tun_key = 0; cfg.tun_out = 0; memset(eng_tun, 0, sizeof eng_tun); sl_scan(); settings_ext_load();
        assert(cfg.tun_key == 3 && cfg.tun_out == 1 && !memcmp(eng_tun, ji, sizeof ji) && eng_tun_now == 0);
        for (k = 0; k < 12; k++) mts[k] = (int16_t)((int32_t)k * 911 - 5400);
        eng_tuning(mts, 1); cfg.tun_key = TUN_MTS; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.tun_key = 0; memset(eng_tun, 0, sizeof eng_tun); sl_scan(); settings_ext_load();
        assert(cfg.tun_key == TUN_MTS && cfg.tun_out == 1);
        for (k = 0; k < 12; k++) assert(eng_tun[k] - mts[k] <= 2 && mts[k] - eng_tun[k] <= 2);
        old[1] = MEQ_BYTES + PAD_BYTES + 7u;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, 4u + old[1]) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.tun_key && !cfg.tun_out);
        for (k = 0; k < 12; k++) assert(!eng_tun[k]);
    }
    {   /* #595: FM-1 LINK and the FM-1 remembered, after TUNING, one byte of flags and the address's three lowest octets:
         * kept across a power cycle; an extension from before them (TUNING's, 55 bytes) reads OFF and none; a memory without
         * its remembered bit reads none; bits 3..7 are broadcast sync's SYNC and GROUP (#1836), and SYNC on leaves FM-1 LINK
         * OFF */
        static const uint8_t peer[4] = {LINK_PEER_ON | LINK_PEER_RANDOM, 0xB2, 0xA1, 3};
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        assert(SET_EXT_LEN == 64u);                             /* (D-908: the flags byte takes the last of the 64 every release reads) */
        cfg.row_quiet = 1; link_on = 1; memcpy(link_peer, peer, 4); settings_ext_pack(old);
        assert(old[LINK_AT] == (1 | (LINK_PEER_ON | LINK_PEER_RANDOM) << 1) && !memcmp(old + LINK_AT + 1, peer + 1, 3));
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        link_on = 0; memset(link_peer, 0, 4); cfg.row_quiet = 0; sl_scan(); settings_ext_load();
        assert(link_on == 1 && !memcmp(link_peer, peer, 4) && cfg.row_quiet == 1);
        old[1] = MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, 4u + old[1]) == 0);
        sl_scan(); settings_ext_load();
        assert(!link_on && !link_peer[0] && !link_peer[1] && cfg.row_quiet == 1);
        link_on = 1; memcpy(link_peer, peer, 4); settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        link_on = 0; memset(link_peer, 0, 4); link_sync = 0x1Fu; sl_scan(); settings_ext_load();
        assert(link_on == 1 && !memcmp(link_peer, peer, 4) && !link_sync);
        old[LINK_AT] |= 2u << 3 | 7u << 5;                      /* (SYNC FOLLOW, GROUP H, #1836) */
        crc = m1_crc16(old, 2u + SET_EXT_N);
        old[2u + SET_EXT_N] = (uint8_t)crc;
        old[3u + SET_EXT_N] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(!link_on && !memcmp(link_peer, peer, 4) && link_sync == (2u | 7u << 2));
        settings_ext_pack(old);
        assert(old[LINK_AT] == ((LINK_PEER_ON | LINK_PEER_RANDOM) << 1 | 2u << 3 | 7u << 5));
        link_on = 1; link_sync = 0;
        link_peer[0] = LINK_PEER_RANDOM; settings_ext_pack(old);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(!link_peer[0] && !link_peer[1] && !link_peer[3]);
        cfg.row_quiet = 0; link_on = 0; link_sync = 0;
    }
    {   /* D-908: ASK TO SAVE, bit 0 of the flags byte after FM-1 LINK's: OFF kept across a power cycle; an extension from
         * before it (FM-1 LINK's, 59 bytes) reads ON; bits 1..7 are ignored and written 0 */
        uint8_t old[SET_EXT_LEN];
        uint32_t crc;
        cfg.row_quiet = 1; cfg.ask_off = 1; settings_ext_pack(old);
        assert(old[1] == MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES + LINK_BYTES + 1u && old[FLAGS_AT] == 1u && FLAGS_AT == 2u + SET_EXT_N - 1u);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        cfg.ask_off = 0; cfg.row_quiet = 0; sl_scan(); settings_ext_load();
        assert(cfg.ask_off == 1 && cfg.row_quiet == 1);
        old[1] = MEQ_BYTES + PAD_BYTES + 7u + TUN_BYTES + LINK_BYTES;
        crc = m1_crc16(old, 2u + old[1]);
        old[2u + old[1]] = (uint8_t)crc;
        old[3u + old[1]] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, 4u + old[1]) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.ask_off && cfg.row_quiet == 1);
        cfg.ask_off = 1; settings_ext_pack(old);
        old[FLAGS_AT] = 0xFEu;
        crc = m1_crc16(old, 2u + SET_EXT_N);
        old[2u + SET_EXT_N] = (uint8_t)crc;
        old[3u + SET_EXT_N] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, SET_EXT_LEN) == 0);
        sl_scan(); settings_ext_load();
        assert(!cfg.ask_off);
        settings_ext_pack(old);
        assert(old[FLAGS_AT] == 0u);
        cfg.row_quiet = 0;
    }
    {                                                           /* an extension from before the pad map (4 bytes): its EQ, the map empty */
        uint8_t old[8] = {SET_EXT_VERSION, MEQ_BYTES};
        uint32_t crc;
        memcpy(old + 2, mine, 4);
        crc = m1_crc16(old, 6);
        old[6] = (uint8_t)crc;
        old[7] = (uint8_t)(crc >> 8);
        assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, old, 8) == 0);
        meq_defaults(); sl_scan(); settings_ext_load();
        assert(!memcmp(meq, mine, 4) && !pad_count() && pad_on && !cfg.clock_delay && !cfg.vel_level && cfg.limiter == 2);
    }
    assert(!sl_head(SL_SETTINGS, &h, 1) && h.len == 16);        /* what an older firmware reads: the 16 bytes, their CRC */
    assert(!sl_read(SL_SETTINGS, read, &n, 0) && n == 16 && !memcmp(read, payload, 16));
    flash[sl_sector_addr(sl_sec[SL_SETTINGS]) + SL_PAYLOAD + SL_EXT_AT + 3] ^= 1;   /* a damaged extension: flat */
    settings_ext_load(); assert(!memcmp(meq, flat, 4));
    memcpy(meq, mine, 4); settings_ext_pack(ext);
    assert(sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN) == 0);
    memcpy(saved, flash, sizeof flash);
    for (int stop = 0; stop <= 80; stop++) {                    /* a cut at any byte: the old EQ or the new one, never a mix */
        memcpy(flash, saved, sizeof flash); cut = -1; sl_scan();
        memcpy(meq, theirs, 4); settings_ext_pack(ext); cut = stop;
        (void)sl_write_ext(SL_SETTINGS, 0, payload, 16, ext, SET_EXT_LEN);
        cut = -1; sl_scan(); settings_ext_load();
        assert(!memcmp(meq, mine, 4) || !memcmp(meq, theirs, 4));
    }
    memcpy(flash, saved, sizeof flash); sl_scan();
    assert(sl_write(SL_SETTINGS, 0, payload, 16) == 0);       /* an older firmware writes the settings again: the EQ flat */
    sl_scan(); memcpy(meq, mine, 4); settings_ext_load(); assert(!memcmp(meq, flat, 4));
    assert(sl_write_ext(SL_SETTINGS, 0, payload, SL_EXT_AT + 1u, ext, SET_EXT_LEN) == -1);   /* (a record over the extension) */
    puts("Settings extension: kept beside the record, older records and damage read flat, atomic with the record");
}
/* midi_ble.c's: this FM-1's address, the link's state, and what ends a link to the FM-1 remembered before */
static uint8_t ble_addr[6], ble_forced;                /* (0 until made: the radio has not started since the boot) */
static void ble_addr_make(void) { static const uint8_t a[6]={0x11,0x22,0x33,0x44,0x55,0xC6}; memcpy(ble_addr,a,6); }
static struct { struct { uint8_t st, sync; } run; } blk;
static int forgot;
static void blk_forget(void) { forgot++; }
#include "../src/device_settings.c"
int main(void) {
    uint8_t p[20]={0}, payload[16]={1,2,3}, read[16]; uint32_t n;
    custom_reset(image);
    memset(flash,255,sizeof flash); sl_scan();
    assert(!di_unpack(p)); /* legacy header has no extension */
    strcpy(di_name,"STAGE"); di_level=73; di_pack(p);
    for(unsigned i=0;i<20;i++) { uint8_t old=p[i]; p[i]^=1; assert(!di_unpack(p)); p[i]=old; }
    assert(di_unpack(p));
    assert(sl_write(SL_SETTINGS,0,payload,16)==0);
    sl_hdr_t h; assert(!sl_head(SL_SETTINGS,&h,1)); assert(h.len==16);
    memset(di_name,0,sizeof di_name); assert(di_unpack((uint8_t*)h.name)); assert(!strcmp(di_name,"STAGE") && di_level==73);
    assert(!sl_read(SL_SETTINGS,read,&n,0) && n==16 && !memcmp(read,payload,16));
    memcpy(saved,flash,sizeof flash);
    /* Every possible interrupted byte of the settings transaction leaves
     * either the old settings/name or the complete new settings/name. */
    for(int stop=0;stop<=66;stop++) {
        memcpy(flash,saved,sizeof flash); cut=-1; sl_scan();
        strcpy(di_name,"DESK"); di_level=0; cut=stop;
        (void)sl_write(SL_SETTINGS,0,payload,16);
        cut=-1; sl_scan(); assert(!sl_head(SL_SETTINGS,&h,1)); assert(di_unpack((uint8_t*)h.name));
        assert((!strcmp(di_name,"STAGE") && di_level==73) || (!strcmp(di_name,"DESK") && di_level==0));
    }
    for(unsigned i=0;i<16;i++) di_serial[i]=(uint8_t)(i+1);
    sl_clear_all(); /* physical serial is outside the erased settings */
    for(unsigned i=0;i<16;i++) assert(di_serial[i]==i+1);
    memcpy(flash,saved,sizeof flash); sl_scan();
    uint8_t request[17]={ 'R','I','G' }, reply[DS_LINK_N]; request[16]=40;
    memcpy(saved,flash,sizeof flash); boot_safe=1;
    assert(m1_device_settings(request,17,reply)==34 && reply[0]==6);
    assert(!memcmp(flash,saved,sizeof flash)); /* safe mode must never touch an unscanned bank */
    boot_safe=0; patches_up=0;
    assert(m1_device_settings(request,17,reply)==34 && reply[0]==6 && !memcmp(flash,saved,sizeof flash));
    patches_up=1; cut=0;
    char before[17]; memcpy(before,di_name,17); uint8_t old_level=di_level;
    assert(m1_device_settings(request,17,reply)==34 && reply[0]==6 && !memcmp(di_name,before,17) && di_level==old_level);
    cut=-1;
    assert(m1_device_settings(request,17,reply)==34 && reply[0]==0 && !strcmp(di_name,"RIG") && di_level==40);
    assert(!sl_head(SL_SETTINGS,&h,1) && di_unpack((uint8_t*)h.name) && !strcmp(di_name,"RIG"));
    {   /* D-1460: the one-byte read (1) adds VEL TO LEVEL after the 34 bytes and writes nothing; D-1128: the read 2 adds LIMITER
         * after it; any other one byte is refused */
        uint8_t more=1, lim=2, other=4;
        memcpy(saved,flash,sizeof flash); cfg.vel_level=35; reply[34]=0xEE; reply[35]=0xEE;
        assert(m1_device_settings(&more,1,reply)==35 && reply[0]==0 && !strcmp((char *)reply+1,"RIG") && reply[17]==40 && reply[34]==35);
        assert(reply[18]==1 && reply[33]==16 && reply[35]==0xEE && !memcmp(flash,saved,sizeof flash));
        cfg.limiter=0;
        assert(m1_device_settings(&lim,1,reply)==36 && reply[0]==0 && reply[34]==35 && reply[35]==0 && !memcmp(flash,saved,sizeof flash));
        cfg.limiter=4;
        assert(m1_device_settings(&lim,1,reply)==36 && reply[35]==4);
        cfg.limiter=2; cfg.vel_level=0;
        assert(m1_device_settings(&more,1,reply)==35 && reply[34]==0);
        reply[34]=0xEE;
        assert(m1_device_settings(&other,1,reply)==34 && reply[0]==1 && reply[34]==0xEE && !memcmp(flash,saved,sizeof flash));
        assert(m1_device_settings(request,0,reply)==34 && reply[0]==0 && reply[17]==40);
    }
    {   /* D-908: the read 3 adds ASK TO SAVE (1 ON) after LIMITER and writes nothing; 3, v sets it (v 1 ON, 0 OFF) and saves
         * it at once; another v, a write in safe mode or before the patches, or a failed save changes nothing */
        uint8_t ask=3, off[2]={3,0}, on[2]={3,1}, bad[2]={3,2}, lim2[2]={2,0};
        memcpy(saved,flash,sizeof flash); cfg.vel_level=35; cfg.limiter=4; cfg.ask_off=0;
        assert(m1_device_settings(&ask,1,reply)==37 && reply[0]==0 && reply[17]==40 && reply[34]==35 && reply[35]==4 && reply[36]==1
               && !memcmp(flash,saved,sizeof flash));
        assert(m1_device_settings(bad,2,reply)==34 && reply[0]==1 && !cfg.ask_off && !memcmp(flash,saved,sizeof flash));
        assert(m1_device_settings(lim2,2,reply)==34 && reply[0]==1 && !memcmp(flash,saved,sizeof flash));
        boot_safe=1;
        assert(m1_device_settings(off,2,reply)==37 && reply[0]==6 && reply[36]==1 && !cfg.ask_off && !memcmp(flash,saved,sizeof flash));
        boot_safe=0; cut=0;
        assert(m1_device_settings(off,2,reply)==37 && reply[0]==6 && reply[36]==1 && !cfg.ask_off);
        cut=-1;
        assert(m1_device_settings(off,2,reply)==37 && reply[0]==0 && reply[36]==0 && cfg.ask_off==1 && !strcmp(di_name,"RIG") && di_level==40);
        assert(m1_device_settings(&ask,1,reply)==37 && reply[36]==0);
        assert(m1_device_settings(on,2,reply)==37 && reply[0]==0 && reply[36]==1 && !cfg.ask_off);
        cfg.vel_level=0; cfg.limiter=2;
    }
    {   /* D-194, D-1962: the two bytes 4, layout (which set the controls layout on branch builds before the two images) are
         * refused, status 1 with the 34 bytes, and write nothing: an image has one layout */
        uint8_t modern[2]={4,1}, classic[2]={4,0};
        memcpy(saved,flash,sizeof flash);
        assert(m1_device_settings(modern,2,reply)==34 && reply[0]==1 && !memcmp(flash,saved,sizeof flash));
        assert(m1_device_settings(classic,2,reply)==34 && reply[0]==1 && !memcmp(flash,saved,sizeof flash));
        assert(!strcmp((char *)reply+1,"RIG") && reply[17]==40);
    }
    {   /* D-1870: the read 5 adds FM-1 LINK's settings and state; 5, role[, address] sets them in one saved change */
        uint8_t ask=5, lead[5]={5,1,0xA1,0xB2,0xC3}, follow[2]={5,2}, off[2]={5,0}, bad[2]={5,3}, bare[2]={5,1}, extra[3]={5,2,0};
        memcpy(saved,flash,sizeof flash); link_sync=2u|5u<<2; blk.run.st=3;
        assert(m1_device_settings(&ask,1,reply)==45 && reply[0]==0 && reply[36]==1 && reply[37]==2u<<4 && reply[38]==3);
        assert(reply[39]==0x11 && reply[40]==0x22 && reply[41]==0x33 && !memcmp(flash,saved,sizeof flash));
        blk.run.sync=1; assert(m1_device_settings(&ask,1,reply)==45 && reply[38]==0); blk.run.sync=0;
        /* refused: an unknown role, a leader with no peer, a follower with more, safe mode, a save that fails */
        assert(m1_device_settings(bad,2,reply)==34 && reply[0]==1);
        assert(m1_device_settings(bare,2,reply)==34 && reply[0]==1);
        assert(m1_device_settings(extra,3,reply)==34 && reply[0]==1);
        boot_safe=1; assert(m1_device_settings(lead,5,reply)==45 && reply[0]==6); boot_safe=0;
        cut=0; assert(m1_device_settings(lead,5,reply)==45 && reply[0]==6); cut=-1;
        assert(!cfg.bluetooth && !link_on && !link_peer[0] && link_sync==(2u|5u<<2) && !cfg.clock_out && !forgot);
        /* lead: that FM-1 and no other, SYNC off with its GROUP kept, the clock and the transport out */
        ble_forced=1;
        assert(m1_device_settings(lead,5,reply)==45 && reply[0]==0 && reply[37]==(DS_LINK_BT|DS_LINK_ON|DS_LINK_PEER));
        assert(!memcmp(reply+42,lead+2,3) && link_peer[0]==(LINK_PEER_ON|LINK_PEER_RANDOM) && link_sync==5u<<2 && !ble_forced);
        assert(cfg.clock_out && cfg.transport_out && !cfg.clock_in && forgot==1);
        assert(m1_device_settings(lead,5,reply)==45 && forgot==1);          /* (the same peer again: its link stays) */
        lead[2]=0xA2; assert(m1_device_settings(lead,5,reply)==45 && forgot==2);
        /* follow: BLUETOOTH on, not leading, the clock and the transport in; off leaves BLUETOOTH */
        assert(m1_device_settings(follow,2,reply)==45 && reply[0]==0 && reply[37]==(DS_LINK_BT|DS_LINK_PEER) && cfg.clock_in && cfg.transport_in);
        assert(m1_device_settings(off,2,reply)==45 && reply[0]==0 && cfg.bluetooth && !link_on);
        cfg.bluetooth=0; link_sync=0; memset(link_peer,0,sizeof link_peer);
    }
    puts("Device identity: legacy payload, CRC, atomic header persistence and reset passed");
    settings_ext_test();
    custom_store_test();
}
