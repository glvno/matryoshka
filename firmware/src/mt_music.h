/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Match the bank's drum roles, not its row numbers. The first eight are the
 * default Drum map rows. Verona's groove hat is HI HAT 1 (groove-pair.ts). */
enum { MT_KICK, MT_SNARE, MT_CLAP, MT_HAT, MT_OPEN, MT_LOW, MT_RIM, MT_BELL, MT_MID, MT_HIGH, MT_ACCENT, MT_ROLES };
static unsigned mt_role(const uint8_t *name, unsigned len)
{
    static const struct { char name[ENG_DRUM_NAME + 1]; uint8_t role; } labels[] = {
        {"KICK", MT_KICK}, {"BD", MT_KICK}, {"SNARE", MT_SNARE}, {"SD", MT_SNARE},
        {"CLAP", MT_CLAP}, {"CP", MT_CLAP}, {"CP/MA", MT_CLAP}, {"CL HAT", MT_HAT},
        {"CH", MT_HAT}, {"HI HAT 1", MT_HAT}, {"METAL", MT_HAT}, {"OP HAT", MT_OPEN},
        {"OH", MT_OPEN}, {"HH 1 CL", MT_OPEN}, {"LOW TOM", MT_LOW}, {"LT/LC", MT_LOW},
        {"RIM", MT_RIM}, {"RS/CL", MT_RIM}, {"COWBELL", MT_BELL}, {"CB", MT_BELL},
        {"MID TOM", MT_MID}, {"MT/MC", MT_MID}, {"HI TOM", MT_HIGH}, {"HT/HC", MT_HIGH},
        {"ACCENT", MT_ACCENT}, {"AC", MT_ACCENT}
    };
    for (unsigned i = 0; i < sizeof labels / sizeof *labels; i++)
        if (!labels[i].name[len] && !memcmp(labels[i].name, name, len)) return labels[i].role;
    return MT_ROLES;
}

#ifdef MT_USER_SOURCES
#include "mt_park.h"
#else
static void mt_roles(const mt_input_t *in, int incoming, uint8_t *keys)
{
    const uint8_t *p = in->p;
    unsigned names = names_at(p, in->len), rec = eng_records_at(p, in->len);
    memset(keys, 0, MT_ROLES);
    for (unsigned m = 0; m < eng_nmod(p); m++, rec += eng_rec_size(p, rec)) {
        if ((in->mm[m] != MT_NONE) != incoming || (p[rec] & 127u) != T_DRUMMAP) continue;
        unsigned at = names + 1, n = names ? p[names] : 0;
        for (; n && p[at] != m; n--) at += names_entry(p, in->len, at);
        unsigned mask = n ? p[at + 1] : 0;
        at += 2;
        for (unsigned r = 0; r < ENG_DRUM_ROWS; r++) {
            unsigned role = r;
            if (mask & (1u << r)) {
                unsigned len = p[at++];
                role = mt_role(p + at, len);
                at += len;
            }
            if (role == MT_ROLES || keys[role]) continue;
            int v = round_q16(r < eng_rec_npar(p, rec) ? eng_rec_get(p, rec, r) : def_pdef(&DEFS[T_DRUMMAP], r));
            if (v > 0 && v <= 127) keys[role] = (uint8_t)v;
        }
    }
}

/* Exchange pitches rather than overwriting one. Even an unrecognised hit
 * on the same step as a matched one must remain a distinct note. */
static int mt_pitches(const mt_plan_t *q, uint8_t *pitch)
{
    uint8_t a[MT_ROLES], b[MT_ROLES];
    if (!q->add.len || q->steps == MT_NONE) return 0;
    mt_roles(&q->old, 0, a);
    mt_roles(&q->add, 1, b);
    for (unsigned i = 0; i < 128; i++) pitch[i] = (uint8_t)i;
    for (unsigned r = 0; r < MT_ROLES; r++) if (a[r] && b[r]) {
        unsigned i = 0;
        while (pitch[i] != b[r]) i++;
        pitch[i] = pitch[a[r]];
        pitch[a[r]] = b[r];
    }
    return 1;
}

#endif

/* Only the validated old patch contributes music. A stored pattern refers
 * to track ordinals and a lock layout: the caller must inline it first. */
static int mt_music(mt_out_t *o, const mt_plan_t *q)
{
    const uint8_t *p = q->old.p;
    const uint16_t *mm = q->old.mm;
    if (p[7] & ENG_FLAG_LINKS) return -1;
    unsigned at = eng_section_at(p, q->old.len, ENG_SEC_NOTES);
#ifdef MT_USER_SOURCES
    mt_park_begin(q);
#else
    uint8_t pitch[128];
    int retune = ((p[6] & 16u) || (p[7] & ENG_FLAG_PATTERNS)) && mt_pitches(q, pitch);
#endif
    for (unsigned sec = ENG_SEC_NOTES; sec <= ENG_SEC_LOCKS; sec++) {
        int pat = sec == ENG_SEC_PATTERNS, locks = sec == ENG_SEC_LOCKS;
        int present = locks ? p[7] & ENG_FLAG_LOCKS : pat ? p[7] & ENG_FLAG_PATTERNS : p[6] & 16u;
#ifdef MT_USER_SOURCES
        int pending = !q->remove && q->steps != MT_NONE && !pat;
        if (!present && !pending) continue;
#else
        if (!present) continue;
#endif
        unsigned h = pat ? 3 : 1;
        uint8_t *head = mt_put(o, present ? p + at : 0, h);
        if (!head) return -2;
        if (present) at += h;
        for (unsigned tracks = head[h - 1]; tracks; tracks--) {
            unsigned start = at, m = p[at++], np = 1;
            int drop = q->remove && m == q->steps;
            if (drop) head[h - 1]--;
            else if (mm[m] >= ENG_NMOD8_MAX) return -1;
            if (pat) {
                np = p[at] & 127u;
                at += p[at] & ENG_PAT_8THS ? 9 : 1;
            } else if (locks) {
                for (unsigned rows = p[at++]; rows; rows--) at += 1 + 2 * p[at];
                np = p[at++];
            }
#ifdef MT_USER_SOURCES
            /* Pattern zero is absent from the binary when entirely parked.
             * Reinsert it before any later track (eng_load checks order). */
            if (pending && !locks && m > q->steps) {
                uint8_t step = q->out_steps;
                if (!mt_put(o, &step, 1)) return -2;
                int written = mt_park_notes(o, q, 0, 0, 0, 4);
                if (written < 0) return written;
                if (written) (*head)++;
                else o->len--;
                pending = 0;
            }
            if (pending && m == q->steps) {
                pending = 0;
                if (locks) {
                    int written = mt_park_locks(o, q, p + start);
                    if (written < 0) return written;
                    if (!written) (*head)--;
                    for (; np; np--) at += 2 + 6 * p[at + 1];
                    continue;
                }
            }
            unsigned patterns = np;
#endif
            if (!drop) {
                uint8_t *t = mt_put(o, p + start, at - start);
                if (!t) return -2;
                *t = (uint8_t)mm[m];
                /* Rows can span several modules and even other tracks. Keep
                 * every pair or refuse; never rebind to a replacement. */
                if (locks) {
                    unsigned rows = t[1];
                    t += 2;
                    while (rows--)
                        for (unsigned pairs = *t++; pairs; pairs--, t += 2) {
                            unsigned mod = mm[*t];
                            if (mod >= ENG_NMOD8_MAX) return -1;
                            *t = (uint8_t)mod;
                        }
                }
            }
            for (; np; np--) {
                unsigned b, n = 0, width = 0;
                start = at;
                if (locks) at += 2 + 6 * p[at + 1];
                else if (pat && p[at] == 255) at++;
                else {
                    n = eng_count_at(p, at, &b);
                    at += b;
                    width = pat && (p[at] & 128u) ? 2 : 4;
                    if (pat) at += 2;
                    at += n * width;
                }
                if (drop) continue;
#ifdef MT_USER_SOURCES
                if (!locks && m == q->steps && width) {
                    int rc = mt_park_notes(o, q, pat ? patterns - np + 1 : 0, p + at - n * width, n, width);
                    if (rc < 0) return rc;
                    if (!rc && !pat) { o->len--; (*head)--; }
                    continue;
                }
                if (!mt_put(o, p + start, at - start)) return -2;
#else
                uint8_t *s = mt_put(o, p + start, at - start);
                if (!s) return -2;
                if (!retune || m != q->steps) continue;
                /* Condition and timing words carry the very same pitch bits. */
                s += at - start - n * width;
                for (; n; n--, s += width) {
                    if (width == 2) s[1] = (uint8_t)((s[1] & 128u) | pitch[s[1] & 127u]);
                    else {
                        uint32_t w = (uint32_t)rd32(s);
                        eng_put32(s, (int32_t)((w & ~(127u << 12)) | (uint32_t)pitch[NW_NOTE(w)] << 12));
                    }
                }
#endif
            }
        }
#ifdef MT_USER_SOURCES
        if (pending) {
            if (!locks && !mt_put(o, &((uint8_t){q->out_steps}), 1)) return -2;
            int written = locks ? mt_park_locks(o, q, 0) : mt_park_notes(o, q, 0, 0, 0, 4);
            if (written < 0) return written;
            if (written) (*head)++;
            else if (!locks) o->len--;
        }
        if (locks && *head) o->p[7] |= ENG_FLAG_LOCKS;
        if (!locks && !pat && *head) o->p[6] |= 16u;
#endif
        if (pat) {
            unsigned start = at;
            for (unsigned songs = p[at++]; songs; songs--) at += 1 + 2 * p[at];
            if (!mt_put(o, p + start, at - start)) return -2;
        } else if (!*head) {
            o->len--;
            if (locks) o->p[7] &= (uint8_t)~ENG_FLAG_LOCKS;
            else o->p[6] &= (uint8_t)~16u;
        }
    }
#ifdef MT_USER_SOURCES
    return mt_park_end(q);
#else
    return 0;
#endif
}
