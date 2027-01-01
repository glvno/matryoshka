/* SPDX-License-Identifier: GPL-3.0-only */
/* cc -O1 -Wno-macro-redefined firmware/test/mt_assign_test.c -o build/mt_assign_test
 * build/mt_assign_test --assign build/glass.ins build/drums.ins build/poly.ins */
#include <assert.h>
#define M1_INSTRUMENT_STORE_TEST 1
#define main standard_panel_main
#include "panel_test.c"
#undef main

#ifdef FM1_MODERN146
#define PICK BTN_GLO
#else
#define PICK BTN_ENV
#endif

static int install_record(const char *path)
{
    static uint8_t record[M1_PATCH_MAX];
    FILE *f = fopen(path, "rb");
    assert(f);
    unsigned n = fread(record, 1, sizeof record, f);
    assert(!ferror(f) && fgetc(f) == EOF);
    fclose(f);
    int slot = instrument_install(record, n, 0);
    if (slot < 0) fprintf(stderr, "%s: install returned %d\n", path, slot);
    assert(slot >= 0);
    instrument_view_t v;
    instrument_view(record, &v);
    assert(!mt_source_valid(v.patch, v.patch_len - 1));
    return slot;
}

static void pick(int key)
{
    ct_down(PICK);
    ct_key(ct_black(key), 1);
    ct_key(ct_black(key), 0);
    ct_up(PICK);
    assert(mt_focus_key() == key);
}

static void preview(int slot)
{
    ct_down(PICK);
    for (unsigned i = 0; mt_pending != slot && i <= MT_TOTAL; i++) enc(6, 1);
    assert(mt_pending == slot);
}

static void assign(int slot)
{
    int key = mt_focus_key();
    preview(slot);
    ct_up(PICK);
    if (mt_slots[mt_ordinal(key)] != slot) fprintf(stderr, "Assignment refused: %s\n", msg_text);
    assert(mt_focus_key() == key && mt_slots[mt_ordinal(key)] == slot);
}

static void reopen(void)
{
    static uint8_t companion[M1_PATCH_MAX];
    assert(host_steps_sync());
    int n = mt_companion_capture(companion, sizeof companion);
    assert(n > 0);
    static uint8_t before[M1_PATCH_MAX];
    unsigned old = pv_len;
    memcpy(before, pv_bin, pv_len);
    assert(!mt_project_save(7, "SESSION"));
    assert(sl_erase(7) != 0); /* a generic SLOT_ERASE cannot remove a linked project */
    unsigned stored;
    assert(!mt_project_read(7, sl_buf, &stored));
    printf("project: %u bytes, flattened: %u, companion: %d\n", stored, old, n);
    mt_mix_set(1, 80);
    host_bank_budget = 11;
    assert(mt_project_save(7, "INTERRUPTED") == INS_FLASH && host_bank_cut);
    host_bank_boot();
    assert(!ct_load_factory("SILVER BOX"));
    assert(!mt_project_load(7));
    assert(pv_len == old && !memcmp(pv_bin, before, old));
    companion[n - 1] ^= 1;
    assert(mt_companion_restore(companion, n) < 0);
    companion[n - 1] ^= 1;
    assert(!mt_companion_restore(companion, n));
    panel_patch_follow();
}

int main(int argc, char **argv)
{
    assert(argc >= 3 && !strcmp(argv[1], "--assign"));
    host_bank_init();
    host_ps_init();
    fc_scan();
    cfg.layout = 1;
    assert(!ct_load_factory("MONOLITH D"));
    pick(0);
    assert(!mt_project_needed());    /* recognizing a factory sound must not convert its slot */
    unsigned old = pv_len;
    uint8_t saved[M1_PATCH_MAX];
    memcpy(saved, pv_bin, old);
    int glass = install_record(argv[2]);
    int drums = argc > 3 ? install_record(argv[3]) : -1;
    int poly = argc > 4 ? install_record(argv[4]) : -1;
    host_bank_boot();
    assert(pv_len == old && !memcmp(pv_bin, saved, old));
    int arp = eng_find(T_ARP), harm = eng_find(T_HARM);
    eng_set_param(arp, ARP_P_MODE, ENG_ONE);
    m1_patch_param(arp, ARP_P_MODE, ENG_ONE);
    eng_set_bypass(harm, 0);
    m1_patch_bypass(harm, 0);
    assign(MT_SOURCES + glass);
    assert(eng_get_param(eng_find(T_ARP), ARP_P_MODE) == ENG_ONE && !eng_bypass(eng_find(T_HARM)));
    assert(eng_fx_count() && mt_library_slot(mt_tone_device()) == glass);
    assert(mt_project_needed());     /* even before the first note or track edit */
    const uint32_t high = NW(1, 2, 61, 97, 0), low = NW(7, 3, 43, 78, 0);
    eng_steps_set_notes(seq_module(), &high, 1);
    pick(2);
    assert(mt_ordinal(1) < 0 && mt_ordinal(2) == 1);
    eng_steps_set_notes(seq_module(), &low, 1);
    eng_pattern_set_notes(seq_module(), 2, &high, 1);
    mt_mix_set(1, 37);
    assign(MT_SOURCES + glass);
    assert(mt_library_slot(mt_tone_device()) == glass && dp_list(mt_tone_device()) == 2);
    assert(eng_steps_note(seq_module(), 7, 43) == low && mix_level(1) == 37);
    enc(6, 1);
    char name[18];
    assert(dn_label(mt_tone_device(), name) && !strchr(name, '*'));
    enc(6, 1);
    char other[18];
    assert(dn_label(mt_tone_device(), other) && strcmp(name, other));
    mt_ref_t ref = mt_ref(0);
    assert(instrument_remove(glass, ref.id, ref.revision) == INS_IN_USE);
    reopen();
    pick(2);
    assert(mt_library_slot(mt_tone_device()) == glass && mix_level(1) == 37);
    assert(dn_label(mt_tone_device(), name) && !strcmp(name, other));
    if (drums >= 0) {
        const uint8_t *row = pg_dev[mt_tone_device()].rows;
        assert(!eng_lock_set(seq_module(), 0, 5, row[0], row[1], 0, ENG_ONE, 1));
        uint32_t decorated[] = {low, ENG_COND_WORD(low, 65), ENG_TIME_WORD(low, 3, -7)};
        eng_steps_set_notes(seq_module(), decorated, 3);
        assign(MT_SOURCES + drums);
        assert(seq_map() >= 0 && !sr_notes(seq_module()) && !eng_locks_count());
        assert(!strcmp(msg_text, "3 EVENTS KEPT SILENT"));
        assert(eng_steps_note(eng_steps_module(0), 1, 61) == high);
        uint32_t kick = NW(2, 1, eng_drummap_note(seq_map(), 0), STEP_VEL, 0);
        eng_steps_set_notes(seq_module(), &kick, 1);
        reopen();
        pick(2);
        assign(MT_SOURCES + glass);
        const uint32_t *notes;
        assert(eng_steps_note(seq_module(), 7, 43) == low && mix_level(1) == 37);
        assert(eng_pattern_notes(seq_module(), 2, &notes) == 1 && notes[0] == high);
        row = pg_dev[mt_tone_device()].rows;
        int32_t value;
        assert(eng_lock_get(seq_module(), 0, 5, row[0], row[1], &value) == 1 && value == ENG_ONE);
        assign(MT_SOURCES + drums);
        assert(eng_steps_note(seq_module(), 2, NW_NOTE(kick)) == kick);
        seq_clear_all(1);
        assert(mt_library_slot(mt_tone_device()) == drums && mix_level(1) == 37);
        assign(MT_SOURCES + glass);
        assert(!sr_notes(seq_module()) && !eng_pattern_notes(seq_module(), 2, &notes) && !eng_locks_count());
        assign(MT_SOURCES + drums);
        assert(!sr_notes(seq_module()));
    }
    if (drums >= 0) {
        /* Two names agree on seven bytes. A full-width custom drum name
         * must survive parking and cannot match two destination pitches. */
        const uint8_t names[] = {0, 8, 'M','E','T','A','L',' ','0','1', 8, 'M','E','T','A','L',' ','0','2'};
        mt_map_t map = {.patch = names, .role = {[41] = MT_ROLES + 1, [47] = MT_ROLES + 10}};
        uint64_t custom;
        memcpy(&custom, names + 1 + 1, sizeof custom);
        assert(mt_pitch(&map, custom, 41) == 41);
        map.role[47] = map.role[41];
        assert(mt_pitch(&map, custom, 41) < 0);
        map.role[41] = UINT16_MAX;
        assert(mt_role_value(&map, 41) == UINT64_MAX && mt_pitch(&map, custom, 41) == 47);
        /* The 909 uses the cowbell's pitch for its high tom. Only the
         * high tom may play there; never turn a cowbell into a crash. */
        assert(!ct_load_factory("808 KIT"));
        pick(0);
        assign(MT_SOURCES + drums);
        uint32_t hits[] = {NW(3, 1, 69, 99, 0), NW(3, 1, 65, 87, 0), NW(6, 1, 100, 87, 0)};
        eng_steps_set_notes(seq_module(), hits, 3);
        unsigned slot = 0;
        while (slot < MT_SOURCES && (!mt_name(slot) || strcmp(mt_name(slot), "909 KIT"))) slot++;
        assert(slot < MT_SOURCES);
        assign(slot);
        assert(eng_steps_note(seq_module(), 3, 65) == NW(3, 1, 65, 99, 0) && sr_notes(seq_module()) == 1);
        assert(mt_project_needed()); /* factory sound again, but two user hits are parked */
        assert(!mt_project_save(8, "909"));
        host_bank_boot();
        assert(!ct_load_factory("SILVER BOX") && !mt_project_needed());
        assert(!mt_project_load(8) && mt_project_needed());
        pick(0);
        assert(!mt_ref(0).user && mt_ref(0).id == slot + 1);
        assign(MT_SOURCES + drums);
        assert(eng_steps_note(seq_module(), 3, 69) == hits[0] && eng_steps_note(seq_module(), 3, 65) == hits[1]
               && eng_steps_note(seq_module(), 6, 100) == hits[2]);
    }
    if (poly >= 0) {
        assert(!ct_load_factory("SILVER BOX"));
        pick(0);
        eng_steps_set_notes(seq_module(), &high, 1);
        assign(MT_SOURCES + poly);
        assert(E.ngrp && eng_steps_note(seq_module(), 1, 61) == high);
    }
    /* A project not currently open also protects its sources. A second
     * bank containing only a newer revision cannot silently play the song. */
    assert(!ct_load_factory("SILVER BOX"));
    assert(instrument_remove(glass, ref.id, ref.revision) == INS_IN_USE);
    unsigned bytes;
    uint8_t project[M1_PATCH_MAX];
    assert(!mt_project_read(7, project, &bytes));
    sl_hdr_t header;
    assert(!sl_head(glass, &header, 1));
    static uint8_t newer[M1_PATCH_MAX];
    memcpy(newer, sl_buf, header.len);
    eng_put32(newer + 4, ref.revision + 1);
    assert(instrument_install(newer, header.len, ref.revision) == INS_IN_USE);
    host_bank_init();
    assert(!mt_project_write(7, "RESTORED", project, bytes));
    old = pv_len;
    memcpy(saved, pv_bin, old);
    assert(mt_project_load(7) < 0 && pv_len == old && !memcmp(saved, pv_bin, old));
    assert(instrument_install(newer, header.len, 0) >= 0);
    assert(mt_project_load(7) < 0 && pv_len == old && !memcmp(saved, pv_bin, old));
    host_bank_init();
    glass = install_record(argv[2]);
    pick(0);
    preview(MT_SOURCES + glass);
    assert(!instrument_remove(glass, ref.id, ref.revision));
    ct_up(PICK);
    assert(!strcmp(msg_text, "CHECK USER INSTRUMENT") && pv_len == old && !memcmp(saved, pv_bin, old));
    /* Two independent banks with the same card, name and first preset. */
    glass = install_record(argv[2]);
    assert(!sl_head(glass, &header, 1));
    memcpy(newer, sl_buf, header.len);
    instrument_view_t v;
    instrument_view(newer, &v);
    newer[INS_HEADER + v.id_len - 1] = 'x';
    newer[11] = 1;
    int forked = instrument_install(newer, (unsigned)(v.presets - newer) + 2 + fc_u16(v.presets), 0);
    assert(forked >= 0 && forked != glass);
    assign(MT_SOURCES + glass);
    pick(2);
    assign(MT_SOURCES + forked);
    assert(dp_list(mt_tone_device()) == 1);
    pick(0);
    assert(dp_list(mt_tone_device()) == 2 && mt_ref(0).id != mt_ref(2).id);
    if (drums >= 0) {
        /* Exact MTC1 limit: track zero's parked music must survive both a
         * refused edit on track two and a successful one at full capacity. */
        drums = install_record(argv[3]);
        pick(2);
        eng_steps_set_notes(seq_module(), &high, 1);
        assert(host_steps_sync());
        assert(mt_companion_capture(project, sizeof project) == MT_HEADER);
        memset(project + MT_HEADER, 0, sizeof project - MT_HEADER);
        unsigned at = MT_HEADER;
        for (unsigned i = 0; i < 6; i++, at += MT_EVENT(1)) project[at + 2] = 1;
        for (; at + MT_EVENT(0) <= sizeof project; at += MT_EVENT(0)) eng_put32(project + at + 16, low);
        assert(at == sizeof project);
        eng_put32(project + 4, ~fc_crc32(~0u, project + 8, at - 8));
        assert(!mt_companion_restore(project, at));
        old = pv_len;
        memcpy(saved, pv_bin, old);
        preview(MT_SOURCES + drums);
        ct_up(PICK);
        assert(!strcmp(msg_text, "CAN'T PARK MUSIC"));
        assert(pv_len == old && !memcmp(saved, pv_bin, old));
        assert(mt_companion_capture(saved, sizeof saved) == at && !memcmp(saved, project, at));
        assert(mt_focus_key() == 2 && dp_list(mt_tone_device()) == 1);
        assert(eng_steps_note(seq_module(), 1, 61) == high);
        eng_steps_set_notes(seq_module(), 0, 0);
        assign(MT_SOURCES + drums);
        assert(mt_companion_capture(saved, sizeof saved) == at);
        assert(!memcmp(saved + MT_HEADER, project + MT_HEADER, at - MT_HEADER));
    }
    return 0;
}
