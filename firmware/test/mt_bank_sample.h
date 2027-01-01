/* SPDX-License-Identifier: GPL-3.0-only */
/* Combined bank backup: the editor's packed sample in the panel test's RAM bank. */
#include <stddef.h>
#define SMP_XIP(off) host_flash((off), SL_HALF)
#include "../src/samplestore.c"
#undef SMP_XIP
#include "adpcm_cases.h"

_Static_assert(ADPCM_NPIECES == 2, "the combined bank reserves slots 11 and 12");
static const char bank_sample_name[M1_NAME] = ADPCM_SAMPLE_NAME;

static void bank_sample_seed(void)
{
    smp_reset();
    smp_scan(1);
    assert(!smp_begin(ADPCM_SAMPLE_NUM, ADPCM_NPIECES));
    for (unsigned k = 0; k < ADPCM_NPIECES; k++) {
        /* smp_put stamps the write ID in the upload buffer. */
        memcpy(m1_up, adpcm_pieces[k], adpcm_piece_len[k]);
        assert(!smp_put(11 + k, bank_sample_name, m1_up, adpcm_piece_len[k]));
    }
    assert(!smp_end());
}

static void bank_sample_verify(void)
{
    /* host_bank_boot scanned the slots and patterns. Finish the boot without
     * reusing the source's sample index or engine pointers. */
    smp_info_t info;
    char name[M1_NAME + 1];
    uint32_t count, lengths[ADPCM_NPIECES];
    const uint8_t *pieces[ADPCM_NPIECES];
    smp_reset();
    smp_next_uid = 1;
    smp_scan(1);
    assert(!smp_get(ADPCM_SAMPLE_NUM, &info, name, &count));
    assert(count == ADPCM_NPIECES && !strcmp(name, bank_sample_name));
    assert(!memcmp(&info, adpcm_pieces[0] + sizeof(smp_piece_t), sizeof info));
    for (unsigned k = 0; k < count; k++) {
        sl_hdr_t h;
        assert(smp_piece_slot(ADPCM_SAMPLE_NUM, k) == 11 + k);
        assert(!sl_head(11 + k, &h, 0) && h.len == adpcm_piece_len[k]);
        assert(!memcmp(h.name, bank_sample_name, M1_NAME));
        lengths[k] = h.len;
        pieces[k] = smp_xip_piece(ADPCM_SAMPLE_NUM, k);
        assert(pieces[k] && !memcmp(pieces[k], adpcm_pieces[k], offsetof(smp_piece_t, uid)));
    }
    assert(!eng_sample_set(ADPCM_SAMPLE_NUM, pieces, lengths, count));

    /* Decode straight across the piece boundary, without rendering audio.
     * The editor hashes each signed frame low byte first (FNV-1a). */
    smp_voice_t v = {.num = ADPCM_SAMPLE_NUM, .frames = info.frames, .on = 1};
    uint32_t hash = 0x811c9dc5u;
    smp_seek(&v, 0, (adpcm_t){0, 0}, 0);
    for (unsigned f = 0; f < info.frames; f++) {
        assert(v.on);
        uint16_t frame = (uint16_t)v.s0;
        hash = (hash ^ (frame & 255u)) * 0x01000193u;
        hash = (hash ^ (frame >> 8)) * 0x01000193u;
        smp_dec(&v);
    }
    assert(hash == ADPCM_SAMPLE_HASH);
}
