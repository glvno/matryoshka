/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* A linked SAVE pairs these bytes with the playable delta in one slot.
 * Never attach side data to a different project, even at the same bank slot.
 * Each event begins with key, pattern, pair count (zero for notes), user flag,
 * source identity. Notes have a role and a full note word. Locks have six
 * bytes of motion data and a device-relative address for each target. */
#define MT_KEYS 11u
#define MT_HEADER (12u + MT_KEYS * 16u)
#define MT_EVENT(n) ((n) ? 14u + 8u * (n) : 20u)
#define MT_EVENT_CAP (M1_PATCH_MAX - MT_HEADER)
typedef struct {
    mt_ref_t ref[MT_KEYS];
    unsigned n;
    uint8_t event[MT_EVENT_CAP];
} mt_companion_t;
static mt_companion_t mt_bank ENG_POOL;
static mt_companion_t *const mt_live = &mt_bank;

/* Assignment changes just one reference. From mt_music through eng_load the
 * main loop doesn't consult the derived page table. Borrow its bytes for
 * parked events; rebuild on rollback or follow the new patch on success. */
static uint8_t *const mt_events = pg_cache.transaction;
static unsigned mt_parked;
static mt_ref_t mt_edit_ref;
static unsigned mt_edit_key;

static void mt_companion_commit(void)
{
    mt_live->ref[mt_edit_key] = mt_edit_ref;
    mt_live->n = mt_parked;
    memcpy(mt_live->event, mt_events, mt_parked);
}

static void mt_clear_parked(void) { mt_live->n = 0; }

static void mt_companion_clear(void)
{
    mt_clear_parked();
    memset(mt_live->ref, 0, sizeof mt_live->ref);
}

/* A pristine factory track can be identified by its complete binary. Its
 * display label alone may position the dial but cannot create a reference. */
static void mt_factory_ref(void)
{
    unsigned hash = fc_fnv32(0x811C9DC5u, m1_cur, m1_cur_len);
    for (unsigned i = 0; i < MT_SOURCES; i++) if (mt_name(i) && hash == MT_PARTS[i].fnv) {
        mt_live->ref[mt_keys[0]] = (mt_ref_t){i + 1u, 0, hash, 0};
        mt_slots[0] = i;
        return;
    }
}

static mt_ref_t mt_ref(int key)
{
    mt_order();
    return (unsigned)key < MT_KEYS ? mt_live->ref[key] : (mt_ref_t){0};
}

static int mt_find_ref(mt_ref_t ref)
{
    if (!ref.id) return -2;
    if (!ref.user) {
        unsigned s = ref.id - 1u;
        return s < MT_SOURCES && mt_name(s) && ref.fnv == MT_PARTS[s].fnv ? (int)s : -2;
    }
    for (unsigned i = MT_SOURCES; i < MT_TOTAL; i++) {
        char name[M1_NAME + 1];
        mt_ref_t r;
        if (mt_user_read(i, name, 0, 0, &r) > 0 && !memcmp(&r, &ref, sizeof r)) return (int)i;
    }
    return -2;
}

/* -1 is an ordinary card, -2 an unavailable reference. Never substitute a
 * factory or legacy preset of the same structure for a missing user bank. */
static int mt_library_slot(unsigned d)
{
    if (d >= pg_ndev || pg_dev[d].track >= pg_ndev || fx_drawer_at(pg_dev[d].bin) != UINT32_MAX) return -1;
    int m = pg_track_mod(pg_dev[d].track);
    for (int t = 0; t < eng_steps_count(); t++) {
        if (eng_steps_module(t) != m) continue;
        mt_ref_t ref = mt_ref(mt_key_of(t));
        if (!ref.user) break;
        int slot = mt_slots[t];
        char name[M1_NAME + 1];
        mt_ref_t r;
        if (slot < (int)MT_SOURCES || mt_user_read(slot, name, 0, 0, &r) < 0 || memcmp(&r, &ref, sizeof r))
            slot = mt_slots[t] = mt_find_ref(ref);
        return slot < 0 ? -2 : slot - (int)MT_SOURCES;
    }
    return -1;
}

static unsigned mt_project_hash(void)
{
    return fc_fnv32(0x811C9DC5u, m1_cur, m1_cur_len);
}

static int mt_companion_capture(uint8_t *dst, unsigned cap)
{
    mt_order();
    unsigned n = MT_HEADER + mt_live->n;
    if (cap < n) return -1;
    memcpy(dst, "MTC1", 4);
    eng_put32(dst + 8, mt_project_hash());
    for (unsigned k = 0; k < MT_KEYS; k++) {
        mt_ref_t r = mt_live->ref[k];
        uint8_t *p = dst + 12 + k * 16;
        eng_put32(p, r.id);
        eng_put32(p + 4, r.revision);
        eng_put32(p + 8, r.fnv);
        eng_put32(p + 12, r.user);
    }
    memcpy(dst + MT_HEADER, mt_live->event, mt_live->n);
    eng_put32(dst + 4, ~fc_crc32(~0u, dst + 8, n - 8));
    return (int)n;
}

static mt_ref_t mt_read_ref(const uint8_t *src, unsigned k)
{
    const uint8_t *p = src + 12 + 16 * k;
    return (mt_ref_t){rd32(p), rd32(p + 4), rd32(p + 8), rd32(p + 12)};
}

/* The project reader validates the sidecar against the decoded graph before
 * loading it. A palette entry may then change the tempo and pattern. */
static void mt_companion_install(const uint8_t *src, unsigned len)
{
    mt_order();
    for (unsigned k = 0; k < MT_KEYS; k++) mt_live->ref[k] = mt_read_ref(src, k);
    mt_live->n = len - MT_HEADER;
    memcpy(mt_live->event, src + MT_HEADER, mt_live->n);
    for (int t = 0; t < eng_steps_count(); t++) mt_slots[t] = mt_find_ref(mt_ref(mt_key_of(t)));
    memset(dn_sig, 0, sizeof dn_sig);
}

#ifdef UI_PREVIEW_LIB
static int mt_companion_restore(const uint8_t *src, unsigned len)
{
    mt_order();
    if (len < MT_HEADER || len > M1_PATCH_MAX || memcmp(src, "MTC1", 4)
        || (uint32_t)rd32(src + 8) != mt_project_hash()
        || (uint32_t)rd32(src + 4) != ~fc_crc32(~0u, src + 8, len - 8)) return -1;
    for (unsigned k = 0; k < MT_KEYS; k++) {
        mt_ref_t r = mt_read_ref(src, k);
        if (r.user > 1 || (r.user && (!r.id || !r.revision)) || (r.id && mt_ordinal(k) < 0)) return -1;
    }
    for (unsigned i = MT_HEADER; i < len;) {
        if (len - i < 4 || src[i] >= MT_KEYS || mt_ordinal(src[i]) < 0 || src[i + 1] >= ENG_PATTERNS
            || src[i + 2] > ENG_LOCK_PAIRS || MT_EVENT(src[i + 2]) > len - i) return -1;
        i += MT_EVENT(src[i + 2]);
    }
    mt_companion_install(src, len);
    return 0;
}
#endif

static uint8_t *mt_event(unsigned pat, unsigned pairs)
{
    unsigned size = MT_EVENT(pairs);
    if (size > MT_EVENT_CAP - mt_parked) return 0;
    uint8_t *e = mt_events + mt_parked;
    mt_parked += size;
    e[0] = mt_edit_key;
    e[1] = pat;
    e[2] = pairs;
    e[3] = mt_live->ref[mt_edit_key].user;
    eng_put32(e + 4, mt_live->ref[mt_edit_key].id);
    return e;
}
