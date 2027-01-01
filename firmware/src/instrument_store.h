/* SPDX-License-Identifier: GPL-3.0-only */
/* Include after factory.c, presetstore.c and slotstore.c. Older firmware sees
 * occupied slots but cannot protect dependencies from explicit overwrite, erase or reset.
 * INS1 is one commit, including the presets: no changes to the active patch or the structure-keyed preset store.
 * LE revision:u32, patch bytes:u16, id bytes:u8, presets:u8, name bytes:u8, id, name, patch, then for each preset
 * bytes:u16, structure:u32, name[16], preset-v2 words. Length excludes its own two bytes. See instrument-record.ts. */
#pragma once
#ifndef SL_INSTRUMENTS
#error "Instrument-aware slot storage required"
#endif
/* Bit 2 explicitly permits the ordinary bank backup only when it is complete.
 * A missing bit on an instrument-aware image is not proof of an empty library. */
static unsigned instrument_features(void) { return (instrument_mask || project_mask) ? 1u : 5u; }
#include "crc16.h"
#define MT_USER_SOURCES M1_SLOTS
#define INS_HEADER 13u
#define INS_PRESET_HEADER (4u + PS_NAME)
static int mt_source_valid(const uint8_t *p, unsigned len);

typedef struct {
    const uint8_t *id, *name, *patch, *presets;
    uint32_t id_len, name_len, patch_len, preset_count, revision;
} instrument_view_t;

/* Scan indexes all 64 ids before the bank layout is chosen. Cache the shorter patch offset;
 * presets start immediately after the patch. Each UTF-16 unit of a factory id takes at most
 * three UTF-8 bytes; the other id forms are shorter. */
#define INS_FACTORY_UNITS 60u
_Static_assert(INS_HEADER + 2 + 3 * INS_FACTORY_UNITS + M1_NAME <= UINT8_MAX, "instrument patch offset");
typedef struct {
    uint32_t identity, revision, fnv;
    uint16_t patch_len;
    uint8_t patch_at, preset_count;
} instrument_meta_t;
_Static_assert(sizeof(instrument_meta_t) <= 16, "instrument index RAM per slot");
/* Read only for bits of instrument_mask rebuilt by sl_scan. */
static instrument_meta_t instrument_meta[M1_SLOTS] ENG_NOINIT;

enum { INS_BAD = -1, INS_CONFLICT = -2, INS_FULL = -3, INS_FLASH = -4, INS_SAMPLE = -8, INS_IN_USE = -9 };
static int mt_active_uses(unsigned identity);

/* The project and its reference/edits section live in one atomic record. Its payload is never sent to eng_load. */
static int mt_project_write(unsigned slot, const char *name, const uint8_t *data, unsigned len)
{
    if (slot >= bank_slots || !data || len < 6 || len > M1_PATCH_MAX || memcmp(data, "MTP1", 4) ||
        fc_u16(data + 4) > len - 6 || mt_project_uses(data, len, 0)) return INS_BAD;
    if (!sl_room(slot, len)) return INS_FULL;
    char label[M1_NAME] = {0};
    for (unsigned i = 0; name && i < M1_NAME && name[i]; i++) label[i] = name[i];
    return sl_store(slot, SL_PROJECT, label, data, len, 0, 0, 0) ? INS_FLASH : 0;
}

static int mt_project_read(unsigned slot, uint8_t *dst, unsigned *len)
{
    sl_hdr_t h;
    if (slot >= bank_slots || !(bank_mask >> slot & 1u) || sl_head(slot, &h, 1) || !sl_project(h.magic)) return INS_BAD;
    if (dst != sl_buf) memcpy(dst, sl_buf, h.len);
    *len = h.len;
    return 0;
}

static int instrument_in_use(uint32_t identity)
{
    if (mt_active_uses(identity)) return 1;
    for (unsigned i = 0; i < bank_slots; i++) {
        sl_hdr_t h;
        if (!(bank_mask >> i & 1u)) continue;
        if (sl_head(i, &h, 0)) return 1;
        if (sl_project(h.magic) && (sl_head(i, &h, 1) || mt_project_uses(sl_buf, h.len, identity))) return 1;
    }
    return 0;
}

static uint32_t instrument_identity(const uint8_t *id, uint32_t n)
{
    uint32_t hash = fc_fnv32(0x811C9DC5u, id, n);
    return hash ? hash : 1u;
}

/* validInstrumentId in patch.ts. The factory suffix limit counts UTF-16 units, not bytes. */
static int instrument_id_ok(const uint8_t *p, unsigned n)
{
    if (n < 3 || p[1] != ':') return 0;
    if (p[0] == 'f') {
        unsigned units = 0;
        for (unsigned i = 2; i < n;) {
            uint32_t c = p[i++];
            if (c >= 128) {
                if (c < 0xC2 || c > 0xF4) return 0;
                unsigned extra = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
                if (i + extra > n) return 0;
                c &= 0x3Fu >> extra;
                for (unsigned j = 0; j < extra; j++) {
                    if ((p[i] & 0xC0) != 0x80) return 0;
                    c = (c << 6) | (p[i++] & 63);
                }
                if ((extra == 2 && c < 0x800) || (extra == 3 && c <= UINT16_MAX) || c > 0x10FFFF ||
                    (c >= 0xD800 && c <= 0xDFFF)) return 0;
            }
            if (c < 32 || c == 127 || c == 0x2028 || c == 0x2029) return 0;
            units += 1 + (c > UINT16_MAX);
        }
        return units <= INS_FACTORY_UNITS;
    }
    if (!(p[0] == 's' ? n == 10 : p[0] == 'u' && n >= 6 && n <= 26)) return 0;
    for (unsigned i = 2; i < n; i++)
        if (!(p[i] >= '0' && p[i] <= '9') && !(p[i] >= 'a' && p[i] <= (p[0] == 's' ? 'f' : 'z'))) return 0;
    return 1;
}

static int instrument_name_ok(const uint8_t *p, unsigned n)
{
    int visible = 0;
    for (unsigned i = 0; i < n; i++) {
        if (p[i] < 32 || p[i] > 126) return 0;
        visible |= p[i] != ' ';
    }
    return visible;
}

/* Accept only the two sound sections, in writer order. A malformed FX block must not get as far as a drawer load. */
/* Keep the aligned preset copy off the graph validator's stack. */
static __attribute__((noinline)) int instrument_words_ok(const uint8_t *p, unsigned n)
{
    int32_t w[PS_MAXW];
    if (!n || n > PS_MAXW) return 0;
    for (unsigned i = 0; i < n; i++) w[i] = (int32_t)fc_u32(p + 4 * i);
    if (!ps_body_ok(w, n)) return 0;
    unsigned at = 1 + (w[0] & 1023u);
    if (at == n) return 1;
    uint32_t head = w[at++];
    if ((head & 65535) != PS_SEC_DRAWER || !(head >> 16)) return 0;
    uint32_t fx = w[at];
    if (fx > 32 || fx + 1 != head >> 16) return 0;
    at += fx + 1;
    if (at == n) return 1;
    head = w[at++];
    if ((head & 65535) != PS_SEC_SETTINGS || (head >> 16) != n - at) return 0;
    for (unsigned i = 0; i < fx; i++) {
        if (at >= n) return 0;
        uint32_t block = w[at++], end = at + (block & 65535);
        if (end > n || block >> 24) return 0;
        for (unsigned m = 0; m < (block >> 16); m++) {
            if (at >= end || (uint32_t)w[at] >> 17) return 0;
            at += 1 + (w[at] & 65535);
        }
        if (at != end) return 0;
    }
    return at == n;
}

static void instrument_view(const uint8_t *p, instrument_view_t *v)
{
    v->revision = fc_u32(p + 4);
    v->patch_len = fc_u16(p + 8);
    v->id_len = p[10];
    v->preset_count = p[11];
    v->name_len = p[12];
    v->id = p + INS_HEADER;
    v->name = v->id + v->id_len;
    v->patch = v->name + v->name_len;
    v->presets = v->patch + v->patch_len;
}

static int instrument_parse(const uint8_t *p, uint32_t len, instrument_view_t *v)
{
    if (!p || len < INS_HEADER || len > M1_PATCH_MAX || memcmp(p, "INS1", 4) || !fc_u32(p + 4) ||
        !fc_u16(p + 8) || p[12] > M1_NAME || INS_HEADER + p[10] + p[12] + fc_u16(p + 8) > len) return INS_BAD;
    instrument_view(p, v);
    if (!instrument_id_ok(v->id, v->id_len) || !instrument_name_ok(v->name, v->name_len)) return INS_BAD;
    const uint8_t *at = v->presets, *end = p + len;
    for (unsigned i = 0; i < v->preset_count; i++) {
        if (end - at < 2) return INS_BAD;
        unsigned bytes = fc_u16(at);
        if (bytes < INS_PRESET_HEADER + 4 || bytes % 4 || bytes + 2 > (unsigned)(end - at)) return INS_BAD;
        const uint8_t *name = at + 6;
        unsigned n = PS_NAME;
        while (n && !name[n - 1]) n--;
        if (!instrument_name_ok(name, n)) return INS_BAD;
        for (const uint8_t *q = v->presets; q < at; q += 2 + fc_u16(q))
            if (ps_name_eq((const char *)q + 6, (const char *)name)) return INS_BAD;
        if (!instrument_words_ok(at + 2 + INS_PRESET_HEADER, (bytes - INS_PRESET_HEADER) / 4)) return INS_BAD;
        at += 2 + bytes;
    }
    return at == end && mt_source_valid(v->patch, v->patch_len) ? 0 : INS_BAD;
}

/* sl_scan validates before comparing sequence numbers. sl_mark indexes only a verified winning record. */
static int instrument_check(const sl_hdr_t *h, int index)
{
    instrument_view_t v;
    if (index) {
        instrument_view(sl_buf, &v);
        instrument_meta[h->id] = (instrument_meta_t){ instrument_identity(v.id, v.id_len), v.revision,
            fc_fnv32(0x811C9DC5u, v.patch, v.patch_len), v.patch_len, v.patch - sl_buf, v.preset_count };
        return 0;
    }
    if (instrument_parse(sl_buf, h->len, &v) || memcmp(h->name, v.name, v.name_len)) return INS_BAD;
    for (unsigned i = v.name_len; i < M1_NAME; i++) if (h->name[i]) return INS_BAD;
    return 0;
}

/* Pointers remain valid until the next use of sl_buf. */
static int instrument_read(uint32_t slot, instrument_view_t *v)
{
    sl_hdr_t h;
    if (slot >= bank_slots || !(instrument_mask >> slot & 1u) || sl_head(slot, &h, 1) || !sl_instrument(h.magic))
        return INS_BAD;
    instrument_view(sl_buf, v);
    return 0;
}

static int instrument_sample_ok(int32_t value)
{
    /* Selector zero is "none", not a slot. Bound the Q16 word before rounding. */
    if (value < 0 || value > (int32_t)(ENG_SMP_MAX << 16)) return 0;
    unsigned num = round_q16(value);
    return !num || eng_smp[num - 1].p0;
}

/* mt_source_valid checked the extras. Their canonical rows, not the page layout or the
 * membership list, bind preset values even for a selector promoted from a nested card.
 * A drawer preset also starts with those rows and carries the same base structure. */
static int instrument_preset_samples(const instrument_view_t *v, eng_mset_t samplers)
{
    const uint8_t *p = v->patch;
    unsigned at = eng_section_at(p, v->patch_len, ENG_SEC_EXTRAS);
    for (unsigned d = p[at++]; d; d--) {
        uint32_t structure = fc_u32(p + at + 1);
        at += 6 + p[at + 5];
        unsigned rows = p[at++];
        for (unsigned i = 0; i < rows; i++, at += 2) {
            if (p[at + 1] != SAMPLER_P_SAMPLE || !mset_has(samplers, p[at])) continue;
            const uint8_t *q = v->presets;
            for (unsigned k = 0; k < v->preset_count; k++, q += 2 + fc_u16(q)) {
                if (fc_u32(q + 2) != structure) continue;
                const uint8_t *words = q + 2 + INS_PRESET_HEADER;
                if (i < (fc_u32(words) & 1023u) && !instrument_sample_ok(rd32(words + 4 * (i + 1))))
                    return INS_SAMPLE;
            }
        }
        at += eng_members_size(p, at);
    }
    return 0;
}

/* Check both morph sides before installing. A missing sample must not make a previously committed instrument
 * disappear during scan: at that point the engine's sample table has not yet been rebuilt. */
static int instrument_samples(const instrument_view_t *v)
{
    const uint8_t *p = v->patch;
    unsigned at = eng_records_at(p, v->patch_len);
    eng_mset_t samplers = mset_none();
    _Static_assert(SAMPLER_P_SAMPLE == 0, "first explicit morph value");
    for (unsigned m = 0; m < eng_nmod(p); m++, at += eng_rec_size(p, at)) {
        if ((p[at] & 127u) != T_SAMPLER) continue;
        mset_put(&samplers, m);
        unsigned n = eng_rec_npar(p, at);
        int32_t value = n ? eng_rec_get(p, at, SAMPLER_P_SAMPLE) : def_pdef(&DEFS[T_SAMPLER], SAMPLER_P_SAMPLE);
        int bad;
        unsigned bm = eng_b_at(p, v->patch_len, m, &bad);
        if (bad) return INS_BAD;
        for (;;) {
            if (!instrument_sample_ok(value)) return INS_SAMPLE;
            if (!bm || !n || !(p[bm] & 1u)) break;
            unsigned b = bm + (n + 7) / 8;
            if (b + 4 > v->patch_len) return INS_BAD;
            value = rd32(p + b);
            bm = 0;
        }
    }
    return v->preset_count && mset_any(samplers) ? instrument_preset_samples(v, samplers) : 0;
}

/* The upload must stay in its own buffer. Zero expected revision means new only; every replacement checks the exact
 * id and the version the sender saw. A fresh slot is never selected on a conflict or an unreadable old record. */
static int instrument_install(const uint8_t *record, uint32_t len, uint32_t expected_revision)
{
    instrument_view_t v, old;
    if (instrument_parse(record, len, &v)) return INS_BAD;
    int samples = instrument_samples(&v);
    if (samples) return samples;
    uint32_t identity = instrument_identity(v.id, v.id_len), slot = bank_slots;
    for (unsigned i = 0; i < bank_slots; i++) {
        if (!(instrument_mask >> i & 1u) || instrument_meta[i].identity != identity) continue;
        if (slot != bank_slots || instrument_read(i, &old) || old.id_len != v.id_len || memcmp(old.id, v.id, v.id_len)
            || old.revision != expected_revision || v.revision <= old.revision) return INS_CONFLICT;
        slot = i;
    }
    if (slot != bank_slots && instrument_in_use(identity)) return INS_IN_USE;
    if (slot == bank_slots) {
        if (expected_revision) return INS_CONFLICT;
        for (slot = 0; slot < bank_slots && sl_sec[slot] != SL_NONE; slot++)
            ;
    }
    if (!sl_space(slot, len)) return INS_FULL;
    char name[M1_NAME] = {0};
    memcpy(name, v.name, v.name_len);
    return sl_store(slot, SL_INS, name, record, len, 0, 0, 0) ? INS_FLASH : (int)slot;
}

static int instrument_remove(uint32_t slot, uint32_t identity, uint32_t revision)
{
    instrument_view_t v;
    if (instrument_read(slot, &v) || instrument_identity(v.id, v.id_len) != identity || v.revision != revision)
        return INS_CONFLICT;
    if (instrument_in_use(identity)) return INS_IN_USE;
    return sl_remove(slot) ? INS_FLASH : 0;
}

/* Index is a bank id, not the ordinal in a list that can change while browsing. Metadata reads touch only headers. */
static int mt_user_source(unsigned index, char *name, uint8_t *dst, unsigned cap, uint32_t *fnv,
                          uint32_t *identity, uint32_t *revision)
{
    sl_hdr_t h;
    if (index >= bank_slots || !(instrument_mask >> index & 1u) || sl_head(index, &h, dst != 0) || !sl_instrument(h.magic))
        return -1;
    const instrument_meta_t *m = &instrument_meta[index];
    if (dst) {
        instrument_view_t v;
        instrument_view(sl_buf, &v);
        if (v.patch_len > cap || v.patch_len != m->patch_len || v.revision != m->revision ||
            instrument_identity(v.id, v.id_len) != m->identity || fc_fnv32(0x811C9DC5u, v.patch, v.patch_len) != m->fnv ||
            instrument_samples(&v))
            return -1;
        /* The track writer can use sl_buf itself as its destination. */
        for (unsigned i = 0; i < v.patch_len; i++) dst[i] = v.patch[i];
    }
    if (name) {
        memcpy(name, h.name, M1_NAME);
        name[M1_NAME] = 0;
    }
    if (fnv) *fnv = m->fnv;
    if (identity) *identity = m->identity;
    if (revision) *revision = m->revision;
    return (int)m->patch_len;
}

static unsigned instrument_preset_count(uint32_t slot)
{
    return slot < bank_slots && (instrument_mask >> slot & 1u) ? instrument_meta[slot].preset_count : 0;
}

/* No sl_buf here: the panel can ask for a preset during a redraw while another operation owns the bank scratch. */
static int instrument_slice(uint32_t s, unsigned at, uint8_t *dst, unsigned n)
{
    if (at < SL_HALF) {
        unsigned first = n < SL_HALF - at ? n : SL_HALF - at;
        if (st_read(sl_sector_addr(s) + SL_PAYLOAD + at, dst, first)) return -1;
        at += first;
        dst += first;
        n -= first;
    }
    if (!n) return 0;
    s = sl_tail(s);
    return s == SL_NONE ? -1 : st_read(sl_sector_addr(s) + SL_PAYLOAD + at - SL_HALF, dst, n);
}

static int instrument_preset(uint32_t slot, unsigned index, uint32_t *structure, char *name, int32_t *words)
{
    sl_hdr_t h;
    if (index >= instrument_preset_count(slot) || sl_head(slot, &h, 0) || !sl_instrument(h.magic)) return -1;
    const instrument_meta_t *m = &instrument_meta[slot];
    unsigned s = sl_sec[slot], at = m->patch_at + m->patch_len, bytes;
    uint8_t data[2 + INS_PRESET_HEADER];
    for (;;) {
        if (at + sizeof data > h.len || instrument_slice(s, at, data, index ? 2 : sizeof data)) return -1;
        bytes = fc_u16(data);
        if (bytes < INS_PRESET_HEADER + 4 || bytes % 4 || at + 2 + bytes > h.len) return -1;
        if (!index--) break;
        at += 2 + bytes;
    }
    unsigned n = (bytes - INS_PRESET_HEADER) / 4;
    if (n > PS_MAXW) return -1;
    if (words) {
        /* Committed bytes were validated at scan. Check their integrity again before loading a sound. */
        uint8_t buf[128];
        uint32_t crc = 0xFFFFu;
        for (unsigned off = 0; off < h.len; off += sizeof buf) {
            unsigned take = h.len - off < sizeof buf ? h.len - off : sizeof buf;
            if (instrument_slice(s, off, buf, take)) return -1;
            crc = crc16_from(crc, buf, take);
        }
        if (crc != h.crc || instrument_slice(s, at + sizeof data, (uint8_t *)words, n * 4)) return -1;
    }
    if (structure) *structure = fc_u32(data + 2);
    if (name) {
        memcpy(name, data + 6, PS_NAME);
        name[PS_NAME] = 0;
    }
    return (int)n;
}
