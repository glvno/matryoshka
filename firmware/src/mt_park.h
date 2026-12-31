/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* A role is an alias code or an exact, zero-padded eight-byte drum name.
 * Zero denotes melodic notes. Ambiguous hits return only to their source. */
/* Both inputs stay live throughout mt_music. Keep only an alias or a
 * length-prefixed name's offset; parked events still own all eight bytes. */
typedef struct { const uint8_t *patch; uint16_t role[128]; } mt_map_t;
_Static_assert(M1_PATCH_MAX + MT_ROLES < UINT16_MAX, "drum name offsets fit");
/* Rebuilt in full by mt_park_begin before the first lookup. */
static mt_map_t mt_before ENG_NOINIT, mt_after ENG_NOINIT;
static uint64_t mt_visited ENG_NOINIT;

static void mt_map_roles(mt_map_t *map, const mt_input_t *in, int add)
{
    memset(map, 0, sizeof *map);
    if (!in->len) return;
    const uint8_t *p = in->p;
    unsigned rec = eng_records_at(p, in->len), names = names_at(p, in->len);
    for (unsigned m = 0; m < eng_nmod(p); m++, rec += eng_rec_size(p, rec)) {
        if ((in->mm[m] != MT_NONE) != add || (p[rec] & 127u) != T_DRUMMAP) continue;
        map->patch = p;
        unsigned at = names + 1, count = names ? p[names] : 0;
        for (; count && p[at] != m; count--) at += names_entry(p, in->len, at);
        unsigned mask = count ? p[at + 1] : 0;
        at += 2;
        for (unsigned r = 0; r < ENG_DRUM_ROWS; r++) {
            unsigned role = r + 1;
            if (mask & (1u << r)) {
                unsigned n = 0;
                while (n < p[at] && p[at + 1 + n]) n++;
                if (n) {
                    unsigned id = mt_role(p + at + 1, n);
                    role = id < MT_ROLES ? id + 1 : MT_ROLES + at;
                }
                at += 1 + p[at];
            }
            int key = round_q16(r < eng_rec_npar(p, rec) ? eng_rec_get(p, rec, r) : def_pdef(&DEFS[T_DRUMMAP], r));
            if (key <= 0 || key > 127) continue;
            map->role[key] = map->role[key] ? UINT16_MAX : role;
        }
    }
}

static uint64_t mt_role_value(const mt_map_t *map, unsigned note)
{
    unsigned id = map->role[note];
    if (id <= MT_ROLES) return id;
    if (id == UINT16_MAX) return UINT64_MAX;
    const uint8_t *name = map->patch + (id - MT_ROLES);
    uint64_t role = 0;
    for (unsigned i = 0; i < *name && name[i + 1]; i++)
        ((uint8_t *)&role)[i] = name[i + 1];
    return role;
}

static int mt_pitch(const mt_map_t *map, uint64_t role, unsigned note)
{
    if (!map->patch) return role ? -1 : (int)note;
    if (!role || role == UINT64_MAX) return -1;
    int result = -1;
    for (unsigned i = 1; i < 128; i++) if (map->role[i] && mt_role_value(map, i) == role) {
        if (result >= 0) return -1;
        result = (int)i;
    }
    return result;
}

static int mt_matches(const uint8_t *e)
{
    mt_ref_t ref = mt_edit_ref;
    return ref.id && e[3] == ref.user && (uint32_t)rd32(e + 4) == ref.id;
}

static int mt_keep_event(const uint8_t *e)
{
    unsigned size = MT_EVENT(e[2]);
    if (size > MT_EVENT_CAP - mt_parked) return -MT_PARK;
    memcpy(mt_events + mt_parked, e, size);
    mt_parked += size;
    return 0;
}

static void mt_park_begin(const mt_plan_t *q)
{
    mt_visited = 0;
    mt_map_roles(&mt_before, &q->old, 0);
    mt_map_roles(&mt_after, &q->add, 1);
}

static int mt_park_end(const mt_plan_t *q)
{
    for (const uint8_t *e = mt_live->event; e < mt_live->event + mt_live->n; e += MT_EVENT(e[2])) {
        if (e[0] == mt_edit_key && (q->remove || e[2] || (mt_visited >> e[1] & 1u))) continue;
        if (mt_keep_event(e)) return -MT_PARK;
    }
    return 0;
}

static int mt_park_notes(mt_out_t *o, const mt_plan_t *q, unsigned pat, const uint8_t *src, unsigned n, unsigned width)
{
    uint32_t *words = (uint32_t *)(void *)ps_vbuf;
    _Static_assert(sizeof ps_vbuf >= TRACK_NOTES_MAX * sizeof *words, "one pattern fits");
    mt_visited |= (uint64_t)1 << pat;
    unsigned used = 0;
    for (unsigned i = 0; i < n; i++) {
        const uint8_t *s = src + width * i;
        uint32_t w = width == 4 ? (uint32_t)rd32(s) : NW(s[0] & 15u, (s[0] >> 4) + 1u, s[1] & 127u,
                                                         s[1] & 128u ? ACCENT_VEL : STEP_VEL, 0);
        unsigned note = NW_NOTE(w);
        uint64_t role = mt_role_value(&mt_before, note);
        if (mt_before.patch && mt_pitch(&mt_before, role, note) < 0) role = UINT64_MAX;
        int key = mt_pitch(&mt_after, role, note);
        if (key < 0) {
            uint8_t *e = mt_event(pat, 0);
            if (!e) return -MT_PARK;
            memcpy(e + 8, &role, sizeof role);
            eng_put32(e + 16, w);
        } else words[used++] = (w & ~(127u << 12)) | (unsigned)key << 12;
    }
    for (const uint8_t *e = mt_live->event; e < mt_live->event + mt_live->n; e += MT_EVENT(e[2])) {
        if (e[0] != mt_edit_key || e[1] != pat || e[2]) continue;
        uint64_t role;
        memcpy(&role, e + 8, sizeof role);
        uint32_t w = rd32(e + 16);
        int key = mt_pitch(&mt_after, role, NW_NOTE(w));
        if (role == UINT64_MAX && mt_matches(e)) key = NW_NOTE(w);
        if (key < 0 || q->silent) {
            if (mt_keep_event(e)) return -MT_PARK;
            continue;
        }
        if (used >= TRACK_NOTES_MAX) return -MT_PARK;
        words[used++] = (w & ~(127u << 12)) | (unsigned)key << 12;
    }
    if (!used && !pat) return 0;
    unsigned sh = pat && eng_notes_short(words, used), b = 1 + (used >= ENG_COUNT_ESC);
    uint8_t *out = mt_put(o, 0, b + (pat ? 2 : 0) + (sh ? 2 : 4) * used);
    if (!out) return -MT_BYTES;
    *out++ = b == 2 ? ENG_COUNT_ESC : used;
    if (b == 2) *out++ = used - ENG_COUNT_ESC;
    if (pat) {
        *out++ = (src[-2] & 127u) | (sh << 7);
        *out++ = src[-1];
    }
    for (unsigned i = 0; i < used; i++) {
        uint32_t w = words[i];
        if (sh) {
            *out++ = NW_AT(w) | (NW_LEN(w) - 1u) << 4;
            *out++ = NW_NOTE(w) | (NW_VEL(w) == ACCENT_VEL ? 128u : 0u);
        } else {
            eng_put32(out, w);
            out += 4;
        }
    }
    return (int)used;
}

/* Locks use the original card's structure and member, not a page index.
 * Refuse an ambiguous binding rather than guessing which copy was edited. */
static int mt_address(const mt_input_t *in, uint8_t *addr, uint8_t *pair, int restore)
{
    if (!in->len) return 0;
    unsigned at = eng_section_at(in->p, in->len, ENG_SEC_EXTRAS), found = 0;
    for (unsigned d = 0, ndev = in->p[at++]; d < ndev; d++) {
        unsigned n, run, first;
        uint32_t structure = rd32(in->p + at + 1);
        at = mt_device_members(in->p, at, &n, &run, &first);
        if (!structure || (restore && structure != (uint32_t)rd32(addr))) continue;
        for (unsigned j = 0; j < n; j++) {
            unsigned m = eng_member_id(in->p, first, run, j);
            if (restore ? j != addr[4] : m != pair[0]) continue;
            unsigned type = eng_type_at(in->p, in->len, m);
            if (restore) {
                if (in->mm[m] >= ENG_NMOD8_MAX || type != addr[5] || addr[6] >= DEFS[type].npar) continue;
                pair[0] = in->mm[m];
                pair[1] = addr[6];
            } else {
                eng_put32(addr, structure);
                addr[4] = j;
                addr[5] = type;
                addr[6] = pair[1];
                addr[7] = 0;
            }
            found++;
        }
    }
    return found == 1;
}

typedef struct {
    uint8_t n, row[ENG_LOCK_TARGETS][1 + 2 * ENG_LOCK_PAIRS];
    uint8_t map[ENG_LOCK_TARGETS];
    const uint8_t *old[ENG_LOCK_TARGETS];
} mt_rows_t;

static int mt_park_locks(mt_out_t *o, const mt_plan_t *q, const uint8_t *p)
{
    mt_rows_t *r = (mt_rows_t *)(void *)ps_vbuf;
    _Static_assert(sizeof *r <= sizeof ps_vbuf, "lock row scratch");
    r->n = 0;
    unsigned patterns = 0;
    if (p) {
        unsigned count = p[1];
        p += 2;
        for (unsigned i = 0; i < count; i++, p += 1 + 2 * *p) {
            r->old[i] = p;
            uint8_t *row = r->row[r->n];
            *row = *p;
            unsigned j = 0;
            for (; j < *p; j++) {
                unsigned m = q->old.mm[p[1 + 2 * j]];
                if (m >= ENG_NMOD8_MAX) break;
                row[1 + 2 * j] = m;
                row[2 + 2 * j] = p[2 + 2 * j];
            }
            r->map[i] = j < *p ? 255 : r->n++;
        }
        patterns = *p++;
    }
    /* Emit the patterns first, then open one gap for their row dictionary. */
    unsigned start = o->len, np = 0;
    for (unsigned pat = 0; pat < ENG_PATTERNS; pat++) {
        unsigned before = o->len;
        const uint8_t *at = p;
        for (unsigned i = 0; i < patterns; i++, at += 2 + 6 * at[1]) {
            if (at[0] != pat) continue;
            for (unsigned j = 0; j < at[1]; j++) {
                const uint8_t *lock = at + 2 + j * 6;
                unsigned id = lock[1] & 31u;
                if (r->map[id] != 255) {
                    uint8_t *dst = mt_put(o, lock, 6);
                    if (!dst) return -MT_BYTES;
                    dst[1] = (lock[1] & 224u) | r->map[id];
                    continue;
                }
                const uint8_t *row = r->old[id];
                uint8_t *e = mt_event(pat, *row);
                if (!e) return -MT_PARK;
                memcpy(e + 8, lock, 6);
                for (unsigned k = 0; k < *row; k++) {
                    uint8_t pair[] = { row[1 + 2 * k], row[2 + 2 * k] };
                    if (!mt_address(&q->old, e + 14 + 8 * k, pair, 0)) return -MT_PARK;
                }
            }
        }
        for (uint8_t *e = mt_live->event; e < mt_live->event + mt_live->n; e += MT_EVENT(e[2])) {
            if (e[0] != mt_edit_key || e[1] != pat || !e[2]) continue;
            uint8_t row[1 + 2 * ENG_LOCK_PAIRS] = { e[2] };
            unsigned k = 0;
            if (mt_matches(e) || !rd32(e + 4))
                for (; k < *row && mt_address(&q->add, e + 14 + 8 * k, row + 1 + 2 * k, 1); k++);
            if (k != *row) {
                if (mt_keep_event(e)) return -MT_PARK;
                continue;
            }
            unsigned size = 1 + 2 * k, id = 0;
            while (id < r->n && memcmp(r->row[id], row, size)) id++;
            if (id == ENG_LOCK_TARGETS) return -MT_PARK;
            if (id == r->n) memcpy(r->row[r->n++], row, size);
            uint8_t *dst = mt_put(o, e + 8, 6);
            if (!dst) return -MT_BYTES;
            dst[1] = (dst[1] & 224u) | id;
        }
        unsigned count = (o->len - before) / 6;
        if (!count) continue;
        if (count > ENG_PAT_LOCKS) return -MT_PARK;
        if (drw_gap(o->p, &o->len, o->cap, before, 2)) return -MT_BYTES;
        o->p[before] = pat;
        o->p[before + 1] = count;
        np++;
    }
    if (!np) return 0;
    unsigned bytes = 3;
    for (unsigned i = 0; i < r->n; i++) bytes += 1 + 2 * r->row[i][0];
    if (drw_gap(o->p, &o->len, o->cap, start, bytes)) return -MT_BYTES;
    uint8_t *dst = o->p + start;
    *dst++ = q->out_steps;
    *dst++ = r->n;
    for (unsigned i = 0; i < r->n; i++) {
        unsigned size = 1 + 2 * r->row[i][0];
        memcpy(dst, r->row[i], size);
        dst += size;
    }
    *dst = np;
    return 1;
}
