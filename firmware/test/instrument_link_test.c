/* SPDX-License-Identifier: GPL-3.0-only */
/* A private pipe, never MIDI. Build the two halves as separate translation units (scripts/instrument-link-test.ts):
 * the real protocol codec, and the panel/engine with the RAM bank. A zero between frames simulates disconnection and
 * reboot. An unsolicited patch command or any change to the running graph fails the harness. */
#include <assert.h>
#ifdef INSTRUMENT_CODEC
#include "preset_pattern_proto_bridge.c"
unsigned ins_pack(const uint8_t *src, unsigned n, uint8_t *dst) { return m1_pack7(src, n, dst); }
unsigned ins_unpack(const uint8_t *src, unsigned n, uint8_t *dst, unsigned cap) { return m1_unpack7(src, n, dst, cap); }
#elif defined(INSTRUMENT_LEGACY)
/* The 1.47 and 1.49 slot readers share the same format and allocator. No instrument support in this translation
 * unit. Return the changed RAM image for re-upgrade, including any records moved by the layout claim. */
#define main unused_sample_main
#include "samplestore_test.c"
#undef main
void ins_legacy_scan(uint8_t *bank, unsigned size, unsigned wide)
{
    assert(size == FLASH_HI - FLASH_LO);
    memcpy(flash + FLASH_LO, bank, size);
    boot();
    assert(bank_slots == 48 && bank_mask == 15 && !smp_mask);
    for (unsigned id = 0; id < 4; id++) {
        sl_hdr_t h;
        unsigned s = sl_sec[id];
        assert(s < SL_L48.nsec && sl_live[s] && !sl_head(id, &h, 1));
        assert(!memcmp(sl_buf, id < 2 ? "INS1" : "MTP1", 4));
        if (wide >> id & 1u) {
            assert(h.magic == SL_HEAD && sl_tail(s) < SL_L48.nsec && sl_live[sl_tail(s)]);
        } else assert(h.magic == SL_MAGIC && sl_tail(s) == SL_NONE);
    }
    /* Fill the bank, then cycle a replacement through the spares. Neither half may be reclaimed. */
    unsigned id;
    for (id = 4; id < bank_slots && !patch_put(id, id); id++)
        ;
    assert(id == 48 - popc(wide));
    for (unsigned i = 0; i < SL_L48.nsec; i++) assert(!patch_put(4, 100 + i));
    boot();
    memcpy(bank, flash + FLASH_LO, size);
}
#else
#define INSTRUMENT_LINK_TEST 1
#include "instrument_store_test.c" /* panel, exact-size INS1 writer and byte-for-byte verifier */
#include "../src/instrument_link.h"
unsigned ins_pack(const uint8_t *src, unsigned n, uint8_t *dst);
unsigned ins_unpack(const uint8_t *src, unsigned n, uint8_t *dst, unsigned cap);
void ins_legacy_scan(uint8_t *bank, unsigned size, unsigned wide);

static void removal_refused(unsigned slot, int reason)
{
    sl_hdr_t h;
    assert(!sl_head(slot, &h, 0));
    uint8_t frame[16] = {INS_REMOVE, slot, 0, 0, h.len, h.len >> 8, h.crc, h.crc >> 8};
    eng_put32(frame + 8, instrument_meta[0].identity);
    eng_put32(frame + 12, instrument_meta[0].revision);
    assert(instrument_reply(frame, sizeof frame, frame) == 9 && frame[8] == -reason);
}

static void downgrade(void)
{
    sl_hdr_t h;
    assert(!sl_head(0, &h, 1) && sl_instrument(h.magic));
    memcpy(upload, sl_buf, h.len);
    host_bank_init();
    host_ps_init();
    fc_scan();
    cfg.layout = 1;
    assert(!ct_load_factory("MONOLITH D"));
    /* Force an old boot to relocate every record before formatting its pattern store. */
    sl_layout(&SL_L60);
    sl_next = 53;
    sized(SL_HALF, 1);
    assert(instrument_install(replacement, SL_HALF, 0) == 0);
    unsigned last = INS_HEADER + replacement[10] - 1;
    uint8_t fork = replacement[last] == 'a' ? 'b' : 'a';
    replacement[last] = fork;
    assert(instrument_install(replacement, SL_HALF, 0) == 1);

    /* Make two equivalent projects: the normal delta, and the same binary in small literal commands. */
    ct_pick_track(2);
    ct_down(BTN_ENV);
    for (unsigned i = 0; mt_pending != MT_SOURCES && i <= MT_TOTAL; i++) enc(6, 1);
    ct_up(BTN_ENV);
    assert(mt_library_slot(mt_tone_device()) == 0);
    removal_refused(0, INS_IN_USE); /* active only */
    assert(!mt_project_save(2, "SESSION"));
    removal_refused(2, INS_MISSING); /* never a project */
    static uint8_t compact[M1_PATCH_MAX], literal[M1_PATCH_MAX], playing[M1_PATCH_MAX];
    unsigned len, music = pv_len;
    memcpy(playing, pv_bin, music);
    assert(!mt_project_read(2, compact, &len) && len <= SL_HALF);
    assert(!mt_project_write(3, "SESSION", compact, len));
    unsigned n = 6 + fc_u16(compact + 4);
    memcpy(literal, compact, n);
    for (unsigned i = 0; i < music;) {
        unsigned bytes = n <= SL_HALF ? 1 : music - i > 128 ? 128 : music - i;
        assert(n + 1 + bytes <= sizeof literal);
        literal[n++] = bytes - 1;
        memcpy(literal + n, playing + i, bytes);
        n += bytes;
        i += bytes;
    }
    assert(n > SL_HALF);
    assert(!ct_load_factory("SILVER BOX") && !mt_project_needed());
    removal_refused(0, INS_IN_USE); /* saved projects only */
    memcpy(snapshot, host_bank_flash, sizeof snapshot);
    /* Tail only, partial head magic, committed duplicate, and completed retirement. Let the old reader
     * be the first to see each interrupted image, not a repaired image from a new boot. */
    unsigned ins_commit = M1_PATCH_MAX + 2 * (sizeof(sl_hdr_t) + 1);
    unsigned project_commit = ins_commit + 1 + n + 2 * (sizeof(sl_hdr_t) + 1);
    unsigned cuts[] = {SL_HALF + sizeof(sl_hdr_t) + 1, ins_commit - 1, ins_commit,
                       ins_commit + 1 + n - SL_HALF + sizeof(sl_hdr_t) + 1,
                       project_commit - 1, project_commit, project_commit + 1};
    for (unsigned k = 0; k < sizeof cuts / sizeof cuts[0]; k++) {
        memcpy(host_bank_flash, snapshot, sizeof snapshot);
        sl_layout(&SL_L60);
        sl_scan();
        sl_next = 57;
        sized(M1_PATCH_MAX, 2);
        replacement[last] = fork;
        host_bank_budget = cuts[k];
        int wide_ins = cuts[k] >= ins_commit, wide_project = cuts[k] >= project_commit;
        assert(instrument_install(replacement, M1_PATCH_MAX, 1) == (wide_ins ? 1 : INS_FLASH));
        if (!host_bank_cut)
            assert(mt_project_write(3, "SESSION", literal, n) == (wide_project ? 0 : INS_FLASH));
        assert(host_bank_cut == (cuts[k] <= project_commit));
        ins_legacy_scan(host_bank_flash, sizeof host_bank_flash, (wide_ins << 1) | (wide_project << 3));
        host_bank_boot();
        assert(instrument_mask == 3 && (bank_mask & 15) == 12);
        sized(SL_HALF, 1);
        verify(0, replacement, SL_HALF);
        if (wide_ins) sized(M1_PATCH_MAX, 2);
        replacement[last] = fork;
        verify(1, replacement, wide_ins ? M1_PATCH_MAX : SL_HALF);
        for (unsigned id = 0; id < 4; id++) {
            assert(!sl_head(id, &h, 1) && eng_load(sl_buf, h.len) < 0);
            assert(sl_read(id, readback, &h.len, 0));
        }
        for (unsigned id = 2; id < 4; id++) {
            unsigned bytes;
            int large = id == 3 && wide_project;
            assert(!mt_project_read(id, readback, &bytes) && bytes == (large ? n : len));
            assert(!memcmp(readback, large ? literal : compact, bytes));
            assert(!ct_load_factory("SILVER BOX") && !mt_project_load(id));
            assert(pv_len == music && !memcmp(pv_bin, playing, music));
        }
    }
    fprintf(stderr, "Legacy RAM downgrade: INS1 and MTP1 single/wide, cut, relocation, full bank and re-upgrade passed.\n");
}

int main(void)
{
    host_bank_init();
    assert(!ct_load_factory("SILVER BOX"));
    unsigned before = pv_len, writes = host_patch_wrote, edited = m1_edited;
    uint8_t playing[M1_PATCH_MAX];
    memcpy(playing, pv_bin, before);
    /* As on the device, the unframed reply replaces the request. A read or malformed request
     * between chunks must not leave an installable prefix, or return bytes from an older frame. */
    uint8_t wire[512], reply[8 + INS_CHUNK_BYTES];
    _Static_assert(9 + INS_READ_BYTES <= sizeof reply, "GET fits the shared buffer");
    for (unsigned n = 7; n <= 9; n++) {
        uint8_t start[] = {INS_CHUNK, 255, 0, 0, INS_HEADER, 0, 0, 0, 0xFE};
        memcpy(reply, start, sizeof start);
        assert(instrument_reply(reply, sizeof start, reply) == 9 && !reply[8]);
        const uint8_t list[] = {INS_LIST, 255, 0, 0, 0, 0, 0, 0};
        memcpy(reply, list, sizeof list);
        unsigned size = instrument_reply(reply, n, reply);
        if (n == 7) assert(!size);
        if (n == 8) assert(size == 17 && !reply[8]);
        if (n == 9) assert(size == 9 && reply[8] == -INS_BAD);
        start[2] = 1;
        memcpy(reply, start, sizeof start);
        assert(instrument_reply(reply, sizeof start, reply) == 9 && reply[8] == -INS_INTERRUPTED);
    }
    for (;;) {
        int c = getchar();
        if (c == EOF) {
            if (instrument_mask & 1u) downgrade();
            return 0;
        }
        if (c == 0) {
            ins_received = 0;
            host_bank_boot();
            continue;
        }
        assert(c == 0xF0);
        unsigned n = 0;
        while ((c = getchar()) != 0xF7) {
            assert(c >= 0 && c < 128 && n < sizeof wire);
            wire[n++] = (uint8_t)c;
        }
        assert(n >= 4 && wire[0] == 0x7D && wire[1] == 0x4D && wire[2] == 0x31);
        unsigned bytes = ins_unpack(wire + 4, n - 4, reply, sizeof reply);
        assert(bytes <= sizeof reply);
        unsigned size;
        if (wire[3] == 1) {
            /* Advertise the RAM adapter's transfer support. */
            assert(!bytes);
            memset(reply, 0, 36);
            reply[0] = 1;
            reply[3] = 3;
            reply[15] = bank_slots;
            reply[35] = instrument_features();
            size = 36;
            wire[3] = 0x41;
        } else {
            assert(wire[3] == INS_REQUEST);
            size = instrument_reply(reply, bytes, reply);
            wire[3] = INS_REPLY;
        }
        assert(size && size <= sizeof reply);
        assert(pv_len == before && !memcmp(pv_bin, playing, before) && host_patch_wrote == writes && m1_edited == edited);
        unsigned packed = ins_pack(reply, size, wire + 4);
        putchar(0xF0);
        assert(fwrite(wire, 1, 4 + packed, stdout) == 4 + packed);
        putchar(0xF7);
        fflush(stdout);
    }
}
#endif
