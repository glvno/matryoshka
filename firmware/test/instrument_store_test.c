/* SPDX-License-Identifier: GPL-3.0-only */
/* After generating the panel fixtures, build like panel_test.c. --record PATH takes an INS1 written by instrument-record.ts.
 * No device I/O. A cut is injected before each sector erase and each programmed byte, including the final commit. */
#include <assert.h>
#define M1_INSTRUMENT_STORE_TEST 1
#define main unused_panel_main
#include "panel_test.c"
#undef main

static uint8_t upload[M1_PATCH_MAX + 1], replacement[M1_PATCH_MAX + 1], readback[M1_PATCH_MAX];
static uint8_t snapshot[sizeof host_bank_flash];
#ifndef INSTRUMENT_LINK_TEST
static const uint8_t song[] = {0xA1, 83, 1, 2, 3, 4, 5, 6, 7};
static const uint8_t piece[] = {11, 22, 33, 44, 55};
static const uint8_t panel_settings[] = {9, 8, 7, 6};

static void untouched(void)
{
    sl_hdr_t h;
    assert(bank_mask == 1 && smp_mask == 2);
    assert(!sl_head(0, &h, 1) && h.len == sizeof song && !memcmp(sl_buf, song, h.len));
    assert(!sl_head(1, &h, 1) && h.len == sizeof piece && !memcmp(sl_buf, piece, h.len));
    assert(!sl_head(SL_SETTINGS, &h, 1) && h.len == sizeof panel_settings && !memcmp(sl_buf, panel_settings, h.len));
}

static unsigned fixture(const char *path)
{
    if (path) {
        FILE *file = fopen(path, "rb");
        assert(file);
        unsigned n = fread(upload, 1, sizeof upload, file);
        assert(!ferror(file) && n <= M1_PATCH_MAX);
        fclose(file);
        return n;
    }
    /* Take a sound from the real factory catalogue, not a dummy graph. */
    memcpy(upload, "INS1\1\0\0\0\0\0\7\0\5u:glassGlass", 25);
    for (unsigned i = 0; i < MT_SOURCES; i++) {
        int n = mt_source(i, upload + 25, M1_PATCH_MAX - 25);
        if (n > 0 && mt_source_valid(upload + 25, n)) {
            upload[8] = n;
            upload[9] = n >> 8;
            return 25 + n;
        }
    }
    fprintf(stderr, "No empty factory graph; use --record PATH with a compiled instrument.\n");
    exit(1);
}

#endif
static void verify(unsigned slot, const uint8_t *p, unsigned len)
{
    uint32_t fnv, identity, revision;
    char name[M1_NAME + 1];
    instrument_view_t v;
    instrument_view(p, &v);
    memset(sl_buf, 0x5C, sizeof sl_buf);
    assert(mt_user_source(slot, name, 0, 0, &fnv, &identity, &revision) == (int)v.patch_len);
    assert(strlen(name) == v.name_len && !memcmp(name, v.name, v.name_len));
    assert(identity == instrument_identity(v.id, v.id_len) && revision == v.revision);
    assert(fnv == fc_fnv32(0x811C9DC5u, v.patch, v.patch_len));
    assert(instrument_preset_count(slot) == v.preset_count);
    const uint8_t *at = v.presets;
    for (unsigned i = 0; i < v.preset_count; i++) {
        uint32_t structure;
        int32_t words[PS_MAXW];
        int n = instrument_preset(slot, i, &structure, name, words);
        assert(n > 0 && 4u * n + INS_PRESET_HEADER == fc_u16(at));
        assert(structure == fc_u32(at + 2) && !memcmp(name, at + 6, PS_NAME) && !name[PS_NAME]);
        assert(!memcmp(words, at + 2 + INS_PRESET_HEADER, 4 * n));
        at += 2 + fc_u16(at);
    }
    assert(at == p + len && instrument_preset(slot, v.preset_count, 0, 0, 0) < 0);
    for (unsigned i = 0; i < sizeof sl_buf; i++) assert(sl_buf[i] == 0x5C);
    assert(mt_user_source(slot, name, readback, v.patch_len - 1, 0, 0, 0) < 0);
    assert(mt_user_source(slot, name, readback, sizeof readback, 0, 0, 0) == (int)v.patch_len);
    assert(!memcmp(v.patch, readback, v.patch_len) && !memcmp(sl_buf, p, len));
    assert(mt_user_source(slot, name, sl_buf, sizeof sl_buf, 0, 0, 0) == (int)v.patch_len);
    assert(!memcmp(v.patch, sl_buf, v.patch_len));
}

/* Fill a record to an exact sector boundary with real v2 value blocks. Vary the display name to take up odd bytes. */
static void sized(unsigned size, unsigned rev)
{
    instrument_view_t v;
    instrument_view(upload, &v);
    unsigned first = INS_HEADER + v.id_len + v.patch_len;
    assert(size >= first + 30);
    unsigned count = (size - first + 1429) / 1430;
    unsigned names = 1 + ((size - first - 26 * count - 1) % 4);
    unsigned values = (size - first - names - 26 * count) / 4;
    memcpy(replacement, upload, INS_HEADER + v.id_len);
    memcpy(replacement + 4, &rev, 4);
    replacement[11] = count;
    replacement[12] = names;
    memset(replacement + INS_HEADER + v.id_len, 'G', names);
    memcpy(replacement + INS_HEADER + v.id_len + names, v.patch, v.patch_len);
    unsigned at = first + names;
    for (unsigned i = 0; i < count; i++) {
        unsigned nv = values < PS_MAXV ? values : PS_MAXV, bytes = 24 + 4 * nv;
        values -= nv;
        memset(replacement + at, 0, bytes + 2);
        replacement[at] = bytes;
        replacement[at + 1] = bytes >> 8;
        replacement[at + 2] = 77;
        snprintf((char *)replacement + at + 6, PS_NAME, "Glass %u", i);
        replacement[at + 22] = nv;
        replacement[at + 23] = nv >> 8;
        replacement[at + 25] = 2;
        at += 2 + bytes;
    }
    assert(at == size);
}

#ifndef INSTRUMENT_LINK_TEST
/* Scan must index slot 64 before the layout is chosen, then follow the instrument as space opens up. */
static void larger_banks(void)
{
    host_bank_init();
    sl_layout(0);
    for (unsigned i = 0; i < M1_SLOTS - 1; i++) {
        uint8_t patch[] = {0xA1, i, 1, 2};
        assert(!sl_write(i, 0, patch, sizeof patch));
    }
    sized(SL_HALF, 1);
    assert(instrument_install(replacement, SL_HALF, 0) == M1_SLOTS - 1);
    const unsigned layouts[] = {M1_SLOTS, SL_L60.slots, SL_L48.slots};
    for (unsigned i = 0; i < 3; i++) {
        unsigned last = layouts[i] - 1;
        for (unsigned s = last; s < bank_slots - 1; s++) assert(!sl_erase(s));
        host_bank_boot();
        assert(bank_slots == layouts[i] && instrument_mask == ((uint64_t)1 << last));
        verify(last, replacement, SL_HALF);
    }
}

static void cuts(unsigned len, unsigned rev)
{
    sized(SL_HALF + 1, rev + 1);
    memcpy(snapshot, host_bank_flash, sizeof snapshot);
    unsigned cut;
    for (cut = 0; cut < SL_HALF + 128; cut++) {
        memcpy(host_bank_flash, snapshot, sizeof snapshot);
        host_bank_boot();
        host_bank_budget = cut;
        int result = instrument_install(replacement, SL_HALF + 1, rev);
        int lost = host_bank_cut;
        host_bank_boot();
        sl_hdr_t h;
        assert(instrument_mask == 4 && !sl_head(2, &h, 1));
        if (fc_u32(sl_buf + 4) == rev) {
            assert(lost && result < 0 && h.len == len && !memcmp(sl_buf, upload, len));
        } else {
            assert(result == 2 && h.len == SL_HALF + 1 && !memcmp(sl_buf, replacement, h.len));
        }
        untouched();
        if (!lost) break;
    }
    assert(cut == SL_HALF + 1 + 2 * (sizeof(sl_hdr_t) + 1) + 1 + (len > SL_HALF));
    printf("%u interruption points: old or new record whole, patch/sample/settings intact\n", cut);
    verify(2, replacement, SL_HALF + 1);
}

static void refused(unsigned len, unsigned rev)
{
    memcpy(snapshot, host_bank_flash, sizeof snapshot);
    assert(instrument_install(upload, len, 0) == INS_CONFLICT);
    assert(instrument_install(upload, len, rev) == INS_CONFLICT);
    assert(sl_write(2, 0, song, sizeof song) && sl_put(2, SL_MAGIC_SMP, 0, piece, sizeof piece, 0, 0));
    assert(sl_erase(2));
    assert(sl_write(3, 0, upload, len) && sl_write(3, 0, (const uint8_t *)"MTP1", 4));
    assert(instrument_remove(2, 0, rev) == INS_CONFLICT);
    assert(instrument_install(upload, len - 1, rev) == INS_BAD);
    assert(instrument_install(upload, M1_PATCH_MAX + 1, rev) == INS_BAD);
    sized(M1_PATCH_MAX, rev + 1);
    instrument_view_t v;
    instrument_view(replacement, &v);
    unsigned patch = v.patch - replacement, at = v.presets - replacement;
    replacement[patch] = 0;
    assert(instrument_install(replacement, M1_PATCH_MAX, rev) == INS_BAD);
    replacement[patch] = 0xA1;
    unsigned next = at + 2 + fc_u16(replacement + at);
    memcpy(replacement + next + 6, replacement + at + 6, PS_NAME);
    replacement[next + 6] = 'g';
    assert(instrument_install(replacement, M1_PATCH_MAX, rev) == INS_BAD);
    sized(M1_PATCH_MAX, rev + 1);
    replacement[at + 25] = 1;
    assert(instrument_install(replacement, M1_PATCH_MAX, rev) == INS_BAD);
    assert(!memcmp(snapshot, host_bank_flash, sizeof snapshot));
}

static void samples(const char *path)
{
    /* One complete two-frame sample per number, registered through the engine's piece reader. */
    static const unsigned required[] = {1, 3, 4}; /* A, B, second preset only */
    enum { count = sizeof required / sizeof required[0] };
    uint8_t pieces[count][ENG_SMP_HDR + ENG_SMP_INFO + 1] = {0};
    const uint32_t bytes = sizeof pieces[0];
    host_bank_init();
    unsigned len = fixture(path);
    memcpy(snapshot, host_bank_flash, sizeof snapshot);
    for (unsigned i = 0; i < count; i++) {
        unsigned num = required[i];
        uint8_t *p = pieces[i];
        p[0] = num;
        p[2] = 1;
        p[8] = 1;
        p[ENG_SMP_HDR] = p[ENG_SMP_HDR + 12] = 2;
        const uint8_t *piece0 = p;
        assert(!eng_sample_set(num, &piece0, &bytes, 1));
    }
    host_bank_budget = 0;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *piece0 = pieces[i];
        assert(!eng_sample_set(required[i], 0, 0, 0));
        assert(instrument_install(upload, len, 0) == INS_SAMPLE);
        assert(!host_bank_cut && !instrument_mask && !memcmp(snapshot, host_bank_flash, sizeof snapshot));
        assert(!eng_sample_set(required[i], &piece0, &bytes, 1));
    }
    host_bank_budget = -1;
    assert(instrument_install(upload, len, 0) == 0);
    verify(0, upload, len);
    assert(!eng_sample_set(4, 0, 0, 0));
    host_bank_boot();
    assert(instrument_mask == 1 && instrument_preset_count(0) == 2);
    assert(mt_user_source(0, 0, readback, sizeof readback, 0, 0, 0) < 0);
    puts("Missing A, morph B and nested preset samples refused before writes; complete instrument installed");
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--samples")) {
        samples(argv[2]);
        return 0;
    }
    assert(argc == 1 || (argc == 3 && !strcmp(argv[1], "--record")));
    host_bank_init();
    assert(bank_slots == 48 && sl_nalloc() == 50);
    assert(!sl_write(0, 0, song, sizeof song));
    assert(!sl_put(1, SL_MAGIC_SMP, 0, piece, sizeof piece, 0, 0));
    assert(!sl_write(SL_SETTINGS, 0, panel_settings, sizeof panel_settings));
    unsigned len = fixture(argc == 3 ? argv[2] : 0);
    assert(instrument_install(upload, len, 0) == 2);
    host_bank_boot();
    verify(2, upload, len);
    untouched();
    unsigned rev = fc_u32(upload + 4);
    printf("INS1 %u bytes (%u graph, %u presets), %u sector(s), index + mask %zu bytes\n",
           len, fc_u16(upload + 8), upload[11], 1 + (len > SL_HALF), sizeof instrument_meta + sizeof instrument_mask);
    if (rev > UINT32_MAX - 5 || INS_HEADER + upload[10] + fc_u16(upload + 8) + 30 > SL_HALF) return 0;
    refused(len, rev);
    cuts(len, rev);
    sized(SL_HALF, rev + 2);
    assert(instrument_install(replacement, SL_HALF, rev + 1) == 2);
    host_bank_boot();
    verify(2, replacement, SL_HALF);
    assert(sl_tail(sl_sec[2]) == SL_NONE);
    sized(M1_PATCH_MAX, rev + 3);
    assert(instrument_install(replacement, M1_PATCH_MAX, rev + 2) == 2);
    host_bank_boot();
    verify(2, replacement, M1_PATCH_MAX);
    assert(sl_tail(sl_sec[2]) != SL_NONE);
    /* Damage each of the two headers and each payload independently. Never interpret the orphan as a patch. */
    memcpy(snapshot, host_bank_flash, sizeof snapshot);
    for (unsigned i = 0; i < 4; i++) {
        unsigned s = i < 2 ? sl_sec[2] : sl_tail(sl_sec[2]);
        host_flash(sl_sector_addr(s), 4096)[i % 2 ? SL_PAYLOAD + 12 : 8] ^= 1;
        host_bank_boot();
        assert(!instrument_mask && sl_sec[2] == SL_NONE);
        untouched();
        memcpy(host_bank_flash, snapshot, sizeof snapshot);
        host_bank_boot();
    }
    for (unsigned i = 3; i < 47; i++) assert(!sl_write(i, 0, song, sizeof song));
    assert(!sl_space(47, sizeof song));
    sized(M1_PATCH_MAX, rev + 4);
    memcpy(snapshot, host_bank_flash, sizeof snapshot);
    assert(instrument_install(replacement, M1_PATCH_MAX, rev + 3) == INS_FULL);
    assert(!memcmp(snapshot, host_bank_flash, sizeof snapshot));
    assert(!sl_erase(46));
    assert(instrument_install(replacement, M1_PATCH_MAX, rev + 3) == 2);
    host_bank_boot();
    verify(2, replacement, M1_PATCH_MAX);
    assert(!instrument_remove(2, instrument_meta[2].identity, rev + 4));
    host_bank_boot();
    assert(!instrument_mask && sl_space(2, M1_PATCH_MAX));
    larger_banks();
    puts("3840/3841/7680 boundaries, corrupt pairs, conflicts and 64/60/48-slot banks OK");
    return 0;
}
#endif
