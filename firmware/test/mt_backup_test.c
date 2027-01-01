/* SPDX-License-Identifier: GPL-3.0-only */
/* POSIX host only, with the same generated fixtures as mt_assign_test.c:
 * cc -O1 -Wno-macro-redefined firmware/test/mt_backup_test.c -o build/mt_backup_test
 * build/mt_backup_test build/glass.ins build/drums.ins build/poly.ins */
#include <assert.h>
#include <sys/wait.h>
#include <unistd.h>
#define M1_INSTRUMENT_STORE_TEST 1
#define main standard_panel_main
#include "panel_test.c"
#undef main
#include "../src/instrument_link.h"

/* Slot-indexed logical archive. INS1 includes its own name and preset bank.
 * No sector addresses, sequence numbers, spare space or flash headers. */
typedef struct {
    unsigned len;
    char name[M1_NAME + 1];
    uint8_t data[M1_PATCH_MAX];
} backup_record_t;
static backup_record_t records[M1_SLOTS];
static uint8_t upload[M1_PATCH_MAX];
static uint64_t sources, projects;
static uint32_t checksum;

static uint32_t archive_crc(void)
{
    uint32_t crc = fc_crc32(~0u, (const uint8_t *)&sources, sizeof sources);
    crc = fc_crc32(crc, (const uint8_t *)&projects, sizeof projects);
    for (unsigned i = 0; i < M1_SLOTS; i++) if ((sources | projects) >> i & 1u) {
        const backup_record_t *r = records + i;
        crc = fc_crc32(crc, (const uint8_t *)&r->len, sizeof r->len);
        crc = fc_crc32(crc, (const uint8_t *)r->name, M1_NAME);
        crc = fc_crc32(crc, r->data, r->len);
    }
    return ~crc;
}

static int backup(void)
{
    sources = instrument_mask;
    projects = 0;
    for (unsigned i = 0; i < bank_slots; i++) {
        if (!((sources | bank_mask) >> i & 1u)) continue;
        sl_hdr_t h;
        if (sl_head(i, &h, 1)) return INS_FLASH;
        if (sl_project(h.magic)) projects |= UINT64_C(1) << i;
        else if (!sl_instrument(h.magic)) continue;
        backup_record_t *r = records + i;
        r->len = h.len;
        memcpy(r->name, h.name, M1_NAME);
        memcpy(r->data, sl_buf, h.len);
    }
    checksum = archive_crc();
    return 0;
}

static int identical(unsigned slot, const backup_record_t *r, int project)
{
    sl_hdr_t h;
    return !sl_head(slot, &h, 1) && (project ? sl_project(h.magic) : sl_instrument(h.magic)) &&
           h.len == r->len && !memcmp(h.name, r->name, M1_NAME) && !memcmp(sl_buf, r->data, h.len);
}

/* An active user reference carries a revision and graph hash. MTC1 parked
 * events carry only identity: bind them to the unique archived INS1, never
 * satisfy a missing dependency with an unrelated destination record. */
static int dependencies(const backup_record_t *r, uint64_t installed)
{
    if (mt_project_uses(r->data, r->len, 0)) return INS_BAD;
    const uint8_t *c = r->data + 6;
    for (unsigned k = 0; k < MT_KEYS; k++) {
        const uint8_t *p = c + 12 + k * 16;
        mt_ref_t ref = {fc_u32(p), fc_u32(p + 4), fc_u32(p + 8), fc_u32(p + 12)};
        if (!ref.id) continue;
        int s = mt_find_ref(ref);
        if (s < 0 || (ref.user && !(installed >> (s - MT_SOURCES) & 1u))) return INS_BAD;
    }
    for (unsigned i = MT_HEADER; i < fc_u16(r->data + 4); i += MT_EVENT(c[i + 2])) {
        unsigned id = fc_u32(c + i + 4);
        if (!c[i + 3]) {
            if (id && (id > MT_SOURCES || !mt_name(id - 1))) return INS_BAD;
            continue;
        }
        if (c[i + 3] != 1) return INS_BAD;
        unsigned s = 0;
        while (s < bank_slots && (!(installed >> s & 1u) || instrument_meta[s].identity != id)) s++;
        if (s == bank_slots) return INS_BAD;
    }
    return 0;
}

static int apply_archive(int rehearsal)
{
    uint64_t installed = 0;
    for (unsigned i = 0; i < M1_SLOTS; i++) if (sources >> i & 1u) {
        const backup_record_t *r = records + i;
        instrument_view_t v;
        if (instrument_parse(r->data, r->len, &v)) return INS_BAD;
        int rc = instrument_samples(&v);
        if (rc) return rc;
        unsigned id = instrument_identity(v.id, v.id_len);
        int slot = -1;
        for (unsigned s = 0; s < bank_slots; s++) {
            if (!(instrument_mask >> s & 1u) || instrument_meta[s].identity != id) continue;
            if (slot >= 0 || (installed >> s & 1u) || !identical(s, r, 0)) return INS_CONFLICT;
            slot = s;
        }
        if (slot < 0) {
            slot = instrument_install(r->data, r->len, 0);
            if (slot < 0) return slot;
            if (!identical(slot, r, 0)) return INS_BAD;
        }
        installed |= UINT64_C(1) << slot;
    }
    uint64_t claimed = 0;
    for (unsigned i = 0; i < M1_SLOTS; i++) if (projects >> i & 1u) {
        const backup_record_t *r = records + i;
        if (rehearsal && dependencies(r, installed)) return INS_BAD;
        unsigned slot = i;
        /* First-free instrument allocation can occupy a source project slot.
         * Remap only those collisions; never replace unrelated content. */
        if (i >= bank_slots || (installed >> i & 1u)) {
            slot = bank_slots;
            for (unsigned s = 0; s < bank_slots; s++) {
                if ((projects | claimed) >> s & 1u) continue;
                if ((bank_mask >> s & 1u) && identical(s, r, 1)) { slot = s; break; }
                if (slot == bank_slots && !(sl_used() >> s & 1u)) slot = s;
            }
            if (slot == bank_slots) return INS_FULL;
        }
        if (sl_used() >> slot & 1u) {
            if (!identical(slot, r, 1)) return INS_CONFLICT;
        } else {
            int rc = mt_project_write(slot, r->name, r->data, r->len);
            if (rc) return rc;
            if (!identical(slot, r, 1)) return INS_BAD;
        }
        claimed |= UINT64_C(1) << slot;
        if (rehearsal && mt_project_load(slot)) return INS_BAD;
    }
    return 0;
}

/* Rehearse on a private copy-on-write host process. This exercises the real
 * allocator (including two-part records and reserves) and full delta decoder
 * without programming the destination or disturbing its running engine. */
static int restore(void)
{
    if (sources & projects) return INS_BAD;
    for (unsigned i = 0; i < M1_SLOTS; i++)
        if (((sources | projects) >> i & 1u) && records[i].len > M1_PATCH_MAX) return INS_BAD;
    if (archive_crc() != checksum) return INS_BAD;
    pid_t pid = fork();
    if (pid < 0) return INS_FLASH;
    if (!pid) {
        host_bank_budget = -1;
        _exit(-apply_archive(1));
    }
    int status;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) return INS_FLASH;
    if (WEXITSTATUS(status)) return -WEXITSTATUS(status);
    return apply_archive(0);
}

#ifdef FM1_MODERN146
#define PICK BTN_GLO
#else
#define PICK BTN_ENV
#endif

static void assign_user(unsigned slot)
{
    ct_down(PICK);
    for (unsigned i = 0; mt_pending != MT_SOURCES + slot && i <= MT_TOTAL; i++) enc(6, 1);
    ct_up(PICK);
    assert(mt_library_slot(mt_tone_device()) == (int)slot);
}

static const uint32_t low_note = NW(7, 3, 43, 78, 0), high_note = NW(1, 2, 61, 97, 0);
static uint32_t kick_note;
static char preset_label[18];

static void make_source(char **paths)
{
    host_bank_init();
    assert(!ct_load_factory("MONOLITH D"));
    for (unsigned i = 0; i < 3; i++) {
        FILE *f = fopen(paths[i], "rb");
        assert(f);
        unsigned n = fread(upload, 1, sizeof upload, f);
        assert(fgetc(f) == EOF && !ferror(f));
        fclose(f);
        eng_put32(upload + 4, 7 + i);
        assert(instrument_install(upload, n, 0) == (int)i);
    }
    assign_user(0);
    eng_steps_set_notes(seq_module(), &low_note, 1);
    eng_pattern_set_notes(seq_module(), 2, &high_note, 1);
    const uint8_t *row = pg_dev[mt_tone_device()].rows;
    assert(!eng_lock_set(seq_module(), 0, 5, row[0], row[1], 0, ENG_ONE, 1));
    assign_user(1);
    assert(!sr_notes(seq_module()) && !eng_locks_count() && mt_live->n);
    kick_note = NW(2, 1, eng_drummap_note(seq_map(), 0), STEP_VEL, 0);
    eng_steps_set_notes(seq_module(), &kick_note, 1);
    assert(!mt_project_save(7, "PARKED"));
    assert(!ct_load_factory("SILVER BOX"));
    assign_user(2);
    enc(6, 1);
    enc(6, 1);
    assert(dn_label(mt_tone_device(), preset_label) && !strchr(preset_label, '*'));
    assert(!mt_project_save(8, "CHORDS"));
    host_bank_boot();
    assert(!backup() && sources == 7 && projects == 0x180);
    assert(!ct_load_factory("SILVER BOX"));
}

static void verify_ref(unsigned slot)
{
    mt_ref_t ref = mt_ref(0);
    assert(ref.user && ref.id == instrument_meta[slot].identity && ref.revision == instrument_meta[slot].revision
           && ref.fnv == instrument_meta[slot].fnv);
}

static void verify_restore(unsigned offset)
{
    host_bank_boot();
    assert(instrument_mask == (sources << offset));
    for (unsigned i = 0; i < 3; i++) {
        assert(identical(i + offset, records + i, 0));
        assert(instrument_meta[i + offset].revision == 7 + i && instrument_preset_count(i + offset) == 2);
    }
    assert(identical(7, records + 7, 1) && identical(8, records + 8, 1));
    assert(!mt_project_load(8) && E.ngrp);
    verify_ref(offset + 2);
    char label[18];
    assert(dn_label(mt_tone_device(), label) && !strcmp(label, preset_label));
    assert(!mt_project_load(7) && mt_live->n);
    verify_ref(offset + 1);
    assert(eng_steps_note(seq_module(), 2, NW_NOTE(kick_note)) == kick_note);
    assign_user(offset);
    verify_ref(offset);
    assert(eng_steps_note(seq_module(), 7, 43) == low_note);
    const uint32_t *notes;
    assert(eng_pattern_notes(seq_module(), 2, &notes) == 1 && notes[0] == high_note);
    const uint8_t *row = pg_dev[mt_tone_device()].rows;
    int32_t value;
    assert(eng_lock_get(seq_module(), 0, 5, row[0], row[1], &value) == 1 && value == ENG_ONE);
    assert(!ct_load_factory("SILVER BOX"));
}

static const uint8_t piece[] = {11, 22, 33, 44, 55}, settings[] = {9, 8, 7, 6};
static uint8_t patch[M1_PATCH_MAX];
static unsigned patch_len;

static void seed_destination(void)
{
    host_bank_init();
    patch_len = pv_len;
    memcpy(patch, pv_bin, patch_len);
    assert(!sl_write(0, 0, patch, patch_len));
    assert(!sl_put(1, SL_MAGIC_SMP, 0, piece, sizeof piece, 0, 0));
    assert(!sl_write(SL_SETTINGS, 0, settings, sizeof settings));
}

static void untouched(void)
{
    sl_hdr_t h;
    assert((bank_mask & 1) && smp_mask == 2);
    assert(!sl_head(0, &h, 1) && h.len == patch_len && !memcmp(sl_buf, patch, patch_len));
    assert(!sl_head(1, &h, 1) && h.len == sizeof piece && !memcmp(sl_buf, piece, h.len));
    assert(!sl_head(SL_SETTINGS, &h, 1) && h.len == sizeof settings && !memcmp(sl_buf, settings, h.len));
}

static void refused(int error)
{
    unsigned seq = sl_seq;
    host_bank_budget = 0;
    assert(restore() == error && !host_bank_cut && sl_seq == seq);
    host_bank_budget = -1;
    untouched();
}

/* Private test pipe: serve read-only inventory and record requests, then
 * discard the source and take the editor's MTA1 file as our only backup.
 * Keep the independent checksum so even a self-consistent omission fails. */
static void receive_archive(void)
{
    uint8_t req[8], reply[9 + INS_READ_BYTES];
    while (fread(req, 1, sizeof req, stdin) == sizeof req) {
        if (!memcmp(req, "MTA1", 4)) break;
        assert(req[0] == INS_INVENTORY || req[0] == INS_RECORD);
        unsigned n = instrument_reply(req, sizeof req, reply);
        assert(n && n <= sizeof reply);
        putchar(n & 255);
        putchar(n >> 8);
        assert(fwrite(reply, 1, n, stdout) == n);
        fflush(stdout);
    }
    assert(!feof(stdin) && !ferror(stdin));
    host_bank_init();
    memset(records, 0, sizeof records);
    memcpy(&sources, req + 4, 4);
    assert(fread((uint8_t *)&sources + 4, 1, 4, stdin) == 4);
    assert(fread(&projects, 1, 8, stdin) == 8);
    for (unsigned i = 0; i < M1_SLOTS; i++) if ((sources | projects) >> i & 1u) {
        backup_record_t *r = records + i;
        assert(fread(&r->len, 1, 4, stdin) == 4 && r->len <= M1_PATCH_MAX);
        assert(fread(r->name, 1, M1_NAME, stdin) == M1_NAME);
        assert(fread(r->data, 1, r->len, stdin) == r->len);
    }
    uint32_t received;
    assert(fread(&received, 1, 4, stdin) == 4 && received == checksum && received == archive_crc());
}

#ifndef MT_WHOLE_BANK
static void round_trip(void)
{
    receive_archive();
    assert(getchar() == EOF);
    assert(!restore());
    verify_restore(0);
}

int main(int argc, char **argv)
{
    assert(argc == 4 || (argc == 5 && !strcmp(argv[4], "--archive")));
    host_ps_init();
    fc_scan();
    cfg.layout = 1;
    make_source(argv + 1);
    if (argc == 5) {
        round_trip();
        return 0;
    }
    host_bank_init();
    assert(!restore());
    verify_restore(0);

    seed_destination();
    sources &= ~UINT64_C(1); /* glass is only referenced by parked events */
    checksum = archive_crc();
    refused(INS_BAD);
    sources |= 1;
    records[2].len--; /* truncated preset with a recomputed archive checksum */
    checksum = archive_crc();
    refused(INS_BAD);
    records[2].len++;
    eng_put32(records[2].data + 4, 10);
    checksum = archive_crc();
    refused(INS_BAD);
    eng_put32(records[2].data + 4, 9);
    checksum = archive_crc();
    records[8].data[records[8].len - 1] ^= 1;
    refused(INS_BAD);
    checksum = archive_crc(); /* valid archive checksum, damaged project delta */
    refused(INS_BAD);
    records[8].data[records[8].len - 1] ^= 1;
    checksum = archive_crc();
    assert(!sl_write(8, 0, patch, patch_len));
    refused(INS_CONFLICT);
    seed_destination();
    memcpy(upload, records[2].data, records[2].len);
    upload[INS_HEADER + upload[10]] = 'X'; /* same ID and revision, different bytes */
    assert(instrument_install(upload, records[2].len, 0) == 2);
    refused(INS_CONFLICT);
    seed_destination();
    for (unsigned s = 2; s < bank_slots - 3; s++)
        if (s != 7 && s != 8) assert(!sl_write(s, 0, piece, sizeof piece));
    refused(INS_FULL); /* five slots, but drums alone needs two sectors */

    seed_destination();
    host_bank_budget = 100000;
    assert(!restore());
    int cost = 100000 - host_bank_budget;
    verify_restore(2);
    untouched();
    int cuts[] = {1, (int)records[0].len + 100, cost - 1};
    for (unsigned i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
        seed_destination();
        host_bank_budget = cuts[i];
        assert(restore() == INS_FLASH && host_bank_cut);
        host_bank_boot();
        untouched();
        if (i == 1) assert(instrument_mask == 4);
        if (i == 2) assert(instrument_mask == 28 && identical(7, records + 7, 1) && !(bank_mask >> 8 & 1u));
        assert(!restore());
        verify_restore(2);
        untouched();
        host_bank_budget = 0;
        assert(!restore() && !host_bank_cut); /* completed retry writes nothing */
    }
    /* The first free instrument slots now coincide with both project slots.
     * A reboot and retry must find the relocated projects, not duplicate them. */
    seed_destination();
    for (unsigned s = 2; s < 7; s++) assert(!sl_write(s, 0, piece, sizeof piece));
    assert(!restore());
    host_bank_boot();
    assert(identical(10, records + 7, 1) && identical(11, records + 8, 1));
    assert(!mt_project_load(10));
    verify_ref(8);
    host_bank_budget = 0;
    assert(!restore() && !host_bank_cut);
    untouched();
    puts("RAM backup: 3 instruments, 6 presets, 2 projects; preflight and interrupted retries passed");
    return 0;
}
#endif
