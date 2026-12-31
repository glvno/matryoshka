/* SPDX-License-Identifier: GPL-3.0-only */
/* POSIX RAM only. Pair the editor's exact MTA1 with a same-layout snapshot of
 * the other stores. Never replay a device identity, firmware or font region. */
#define MT_WHOLE_BANK
#include "mt_backup_test.c"
#include "mt_bank_sample.h"
#include "../src/settings_ext.h"

/* The host pipe uses little-endian lengths. Only these two stores retain their
 * layout: their IDs and the references inside ordinary patches must not move. */
static uint8_t aux[7 * 4096 + 13 * 4096 + 49 * (24 + M1_PATCH_MAX) + SL_EXT_MAX];
static unsigned size;
static const int32_t knobs[] = {0, ENG_ONE, 3 * ENG_ONE, 7 * ENG_ONE};
static const uint8_t panel[16] = {1, 5, 8, 2, 128, 120, 0, 0, 3, 1};
static unsigned kept_id, kept_len, kept_hash;
static const char ordinary[M1_NAME] = "MY MONO";

static void seed(char **paths)
{
    make_source(paths);
    assert(pt_on && pt_nsec == 13 && bank_slots == 48);
    assert(!ct_load_factory("MONOLITH D"));
    patch_len = pv_len;
    memcpy(patch, pv_bin, patch_len);
    assert(!sl_write(5, ordinary, patch, patch_len));
    assert(!ps_put(0x5e5e0001, "TONE", knobs, 4));
    assert(eng_pattern_set_notes(seq_module(), 2, &high_note, 1));
    pl_out_t s = {m1_up, sizeof m1_up, 0, PT_FNV0};
    pl_encode(2, &s);
    assert(!pt_put(&kept_id, "MY P03", m1_up, s.n, 1));
    kept_hash = fc_crc32(0, m1_up, s.n);
    kept_len = s.n;
    uint8_t ext[SL_EXT_MAX];
    cfg.clock_delay = 31;
    cfg.vel_level = 65;
    settings_ext_pack(ext);
    assert(!sl_write_ext(SL_SETTINGS, 0, panel, sizeof panel, ext, SET_EXT_LEN));
    bank_sample_seed();
    host_bank_boot();
    bank_sample_verify();
    assert(!backup());
}

static void bank_append(const void *p, unsigned n)
{
    assert(n <= sizeof aux - size);
    memcpy(aux + size, p, n);
    size += n;
}

static void capture(void)
{
    size = 0;
    assert(pt_on && bank_slots == 48 && pt_nsec == 13);
    bank_append(host_ps_flash, sizeof host_ps_flash);
    bank_append(host_flash(PT_BASE, PT_NSEC * PT_SEC), PT_NSEC * PT_SEC);
    for (unsigned i = 0; i <= SL_SETTINGS; ++i) {
        if (sl_sec[i] == SL_NONE || (i < SL_SETTINGS && ((sources | projects) >> i & 1u))) continue;
        sl_hdr_t h;
        assert(!sl_head(i, &h, 1));
        assert(h.magic == SL_MAGIC || h.magic == SL_MAGIC_SMP);
        uint8_t head[24] = {i, h.magic == SL_MAGIC_SMP, h.len, h.len >> 8};
        if (i != SL_SETTINGS) memcpy(head + 4, h.name, M1_NAME);
        bank_append(head, sizeof head);
        bank_append(sl_buf, h.len);
        if (i == SL_SETTINGS) {
            uint8_t ext[SL_EXT_MAX];
            assert(!sl_ext(i, ext, sizeof ext));
            bank_append(ext, sizeof ext);
        }
    }
}

/* Fresh destinations only. A failed rehearsal cannot touch the parent bank. */
static int apply_bank(int rehearsal)
{
    if (bank_slots != 48 || !pt_on || pt_nsec != 13 || sl_used() || sl_sec[SL_SETTINGS] != SL_NONE) return INS_CONFLICT;
    pt_info_t p;
    if (ps_list(0, 0, 0) || !pt_next(0, &p)) return INS_CONFLICT;
    unsigned at = sizeof host_ps_flash + PT_NSEC * PT_SEC;
    if (size < at) return INS_BAD;
    memcpy(host_ps_flash, aux, sizeof host_ps_flash);
    memcpy(host_flash(PT_BASE, PT_NSEC * PT_SEC), aux + sizeof host_ps_flash, PT_NSEC * PT_SEC);
    ps_scan();
    pt_scan();
    while (at < size) {
        if (size - at < 24) return INS_BAD;
        const uint8_t *h = aux + at;
        unsigned slot = h[0], n = fc_u16(h + 2);
        at += 24;
        if (slot > SL_SETTINGS || !n || n > size - at || h[1] > 1 || sl_sec[slot] != SL_NONE) return INS_BAD;
        if (slot == SL_SETTINGS) {
            if (h[1] || n > SL_EXT_AT || size - at - n != SL_EXT_MAX ||
                sl_write_ext(slot, 0, aux + at, n, aux + at + n, SL_EXT_MAX)) return INS_BAD;
            at += SL_EXT_MAX;
        } else {
            if (slot >= bank_slots || ((sources | projects) >> slot & 1u)) return INS_BAD;
            if (sl_put(slot, h[1] ? SL_MAGIC_SMP : SL_MAGIC, (const char *)h + 4, aux + at, n, 0, 0)) return INS_BAD;
        }
        at += n;
    }
    smp_reset();
    smp_scan(0);
    if (smp_live != smp_mask) return INS_BAD;
    for (unsigned num = 1; num <= SMP_MAX; num++) {
        unsigned count = smp_count(num);
        if (!count) continue;
        const uint8_t *pieces[M1_SLOTS];
        uint32_t lengths[M1_SLOTS];
        for (unsigned k = 0; k < count; k++) {
            sl_hdr_t h;
            if (sl_head(smp_piece_slot(num, k), &h, 1) || !(pieces[k] = smp_xip_piece(num, k))) return INS_BAD;
            lengths[k] = h.len;
        }
        if (eng_sample_set(num, pieces, lengths, count)) return INS_BAD;
    }
    /* A fresh bank must preserve holes too. Unlike merging an instrument
     * library, assigning the first free slot can break palette references. */
    if ((sources & projects) || (sources | projects) >> bank_slots) return INS_BAD;
    for (unsigned i = 0; i < bank_slots; i++) if (sources >> i & 1u) {
        const backup_record_t *r = records + i;
        instrument_view_t v;
        if (!sl_space(i, r->len) || instrument_parse(r->data, r->len, &v) || instrument_samples(&v) ||
            v.name_len > M1_NAME || memcmp(v.name, r->name, v.name_len)) return INS_BAD;
        if (sl_store(i, SL_INS, r->name, r->data, r->len, 0, 0, 0)) return INS_FLASH;
    }
    return apply_archive(rehearsal);
}

static int restore_bank(uint32_t crc)
{
    if (archive_crc() != checksum || fc_crc32(checksum, aux, size) != crc) return INS_BAD;
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) _exit(-apply_bank(1));
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    return WEXITSTATUS(status) ? -WEXITSTATUS(status) : apply_bank(0);
}

int main(int argc, char **argv)
{
    assert(argc == 4 || (argc == 5 && !strcmp(argv[4], "--capture")));
    host_ps_init();
    fc_scan();
    cfg.layout = 1;
    seed(argv + 1);
    capture();
    uint32_t expected = fc_crc32(checksum, aux, size);
    if (argc == 5) {
        assert(fwrite(&size, 4, 1, stdout) == 1 && fwrite(aux, 1, size, stdout) == size);
        return 0;
    }
    memset(aux, 0, sizeof aux);
    host_ps_init();
    host_bank_init();
    smp_reset();
    cfg.clock_delay = cfg.vel_level = 0;
    receive_archive();
    assert(fread(&size, 4, 1, stdin) == 1 && size <= sizeof aux && fread(aux, 1, size, stdin) == size && getchar() == EOF);
    aux[size - 1] ^= 1;
    assert(restore_bank(expected) == INS_BAD && !sl_used());
    aux[size - 1] ^= 1;
    assert(!ps_put(42, "EXISTING", knobs, 4));
    assert(restore_bank(expected) == INS_CONFLICT && ps_find(42, "EXISTING") >= 0 && !sl_used());
    host_ps_init();
    /* Valid outer checksum, but one piece from a different sample write. */
    unsigned piece_at = sizeof host_ps_flash + PT_NSEC * PT_SEC;
    while (piece_at < size && aux[piece_at] != 12) piece_at += 24 + fc_u16(aux + piece_at + 2);
    assert(piece_at + 24 + sizeof(smp_piece_t) <= size);
    unsigned uid = piece_at + 24 + offsetof(smp_piece_t, uid);
    aux[uid] ^= 1;
    assert(restore_bank(fc_crc32(checksum, aux, size)) == INS_BAD && !sl_used() && !ps_list(0, 0, 0));
    aux[uid] ^= 1;
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        records[14] = records[2];
        sources ^= (1u << 2) | (1u << 14);
        checksum = archive_crc();
        assert(!restore_bank(fc_crc32(checksum, aux, size)));
        host_bank_boot();
        assert(instrument_mask == sources && !mt_project_load(8));
        verify_ref(14);
        _exit(0);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(!restore_bank(expected));
    host_bank_boot();
    ps_scan();
    bank_sample_verify();
    unsigned n, structure;
    char label[M1_NAME + 1];
    assert(!sl_read(5, upload, &n, label) && n == patch_len && !memcmp(upload, patch, n) && !strcmp(label, ordinary));
    assert(!sl_read(SL_SETTINGS, upload, &n, 0) && n == sizeof panel && !memcmp(upload, panel, n));
    settings_ext_load();
    assert(cfg.vel_level == 65 && cfg.clock_delay == 31);
    assert(!ps_read(ps_find(0x5e5e0001, "TONE"), &structure, label, &n));
    assert(n == 4 && !memcmp(ps_vals(), knobs, sizeof knobs));
    pt_info_t info;
    assert(!pt_read(kept_id, upload, sizeof upload, &info) && info.kept && info.len == kept_len &&
           !strcmp(info.name, "MY P03") && fc_crc32(0, upload, info.len) == kept_hash);
    verify_restore(0);
    fprintf(stderr, "Combined RAM bank: patch, kept pattern, user preset, two-piece sample, settings and linked projects restored\n");
    return 0;
}
