/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* Build the graph in its final packed form. Both patches remain readable throughout;
 * ps_vbuf holds group membership, then cable cursors, never a patch or a third graph. */
static const mt_input_t *mt_graph_input(const mt_plan_t *q, unsigned i)
{
    return i ? &q->add : &q->old;
}

static unsigned mt_player(const mt_plan_t *q, unsigned k)
{
    if (q->incoming[k]) return q->add.mm[q->incoming[k] - 1u];
    if (q->processor[k]) return q->old.mm[q->processor[k] - 1u];
    return MT_NONE;
}

static int mt_rechain(const mt_plan_t *q)
{
    return (q->processor[0] && !q->incoming[0]) || (q->processor[1] && !q->incoming[1]);
}

static unsigned mt_keys_output(const mt_plan_t *q, int drum)
{
    unsigned arp = mt_player(q, 0), harm = mt_player(q, 1);
    if (arp != MT_NONE) return arp;
    /* A Drum map can take Steps or ARP but never HARM. Keep the
     * downstream harmonizer on the track for the next melodic sound. */
    if (!drum && !q->pre_harm && harm != MT_NONE) return harm;
    return q->out_steps;
}

/* Groups travel whole. Skip an allocator only when all its members leave; a
 * surviving allocator cannot use a note source from the removed instrument. */
static int mt_groups(mt_out_t *o, const mt_plan_t *q)
{
    unsigned ng = 0, voices = 0;
    uint8_t *group = (uint8_t *)ps_vbuf;
    memset(group, 0, q->nmod);
    for (unsigned i = 0; i <= !!q->add.len; i++) {
        const mt_input_t *a = mt_graph_input(q, i);
        const uint8_t *p = a->p;
        for (unsigned g = 0; g < eng_ngrp(p); g++) {
            unsigned keep = 0, drop = 0;
            for (unsigned m = 0; m < eng_nmod(p); m++) {
                if (eng_member(p, a->len, m) != g + 1u) continue;
                if (a->mm[m] == MT_NONE) drop = 1;
                else {
                    keep = 1;
                    group[a->mm[m]] = (uint8_t)(ng + 1u);
                }
            }
            if (!keep) continue;
            if (drop) return -1;
            if (++ng > ENG_MAX_GROUPS) return -MT_GROUPS;
            const uint8_t *r = p + eng_group_at(p, a->len, g);
            voices += r[0] & 15u;
            if (voices > POLY_MAX_VOICES) return -MT_VOICES;
            const uint8_t *f = r + 4u, *s = r + ENG_GROUP_REC - 4u;
            unsigned n = ENG_MAX_PARTS;
            if (eng_packed(p)) {
                f = r + 9u;
                s = r + 4u;
                n = r[8];
            } else {
                while (n && !rd32(f + 5u * n - 5u) && f[5u * n - 1u] == 100u) n--;
            }
            uint8_t *d = mt_put(o, r, 4u);
            if (!d || !mt_put(o, s, 4u) || !mt_put(o, 0, 1u) || !mt_put(o, f, n * 5u)) return -2;
            d[8] = (uint8_t)n;
            if (*s) {
                unsigned src = i && mt_rechain(q) ? mt_keys_output(q, 0) : a->mm[*s - 1u];
                if (src >= ENG_NMOD8_MAX) return -1;
                d[4] = (uint8_t)(src + 1u);
            }
        }
    }
    o->p[3] = (uint8_t)(128u | ng);
    if (ng) {
        uint8_t *d = mt_put(o, 0, (q->nmod + 1u) / 2u);
        if (!d) return -2;
        for (unsigned k = 0; k < q->nmod; k++)
            d[k / 2u] |= (uint8_t)(group[k] << (4u * (k & 1u)));
    }
    return 0;
}

/* Two passes over both sources. Count and size each destination, then scatter
 * in source order. Side entries are sparse and sorted by the NEW cable index. */
typedef struct { uint16_t index[ENG_MAX_MODULES], pos[ENG_MAX_MODULES]; } mt_cursors_t;
_Static_assert(sizeof(mt_cursors_t) <= sizeof ps_vbuf, "cable cursors fit drawer scratch");
static int mt_cables(mt_out_t *o, const mt_plan_t *q, unsigned main_mod)
{
    mt_cursors_t *t = FM1_OPAQUE((mt_cursors_t *)(void *)ps_vbuf);
    unsigned n = 0, ns = 0, side = 0, w = 1;
    memset(t, 0, sizeof *t);
    for (unsigned pass = 0; pass < 2u; pass++) {
        unsigned arp = mt_player(q, 0), harm = mt_player(q, 1);
        int chain = mt_rechain(q);
        for (unsigned i = 0; i <= !!q->add.len; i++) {
            const mt_input_t *a = mt_graph_input(q, i);
            const uint8_t *p = a->p;
            unsigned at = eng_records_end(p, a->len, 0), sw = eng_side_width(p);
            unsigned s = eng_cables_only(p, a->len, at), left = eng_side_word(p, s, sw);
            s += sw;
            cab_t it;
            cab_open(&it, p, at);
            unsigned count = drw_ncab(p);
            unsigned extra = !i && (q->silent || chain) ? 1u + (arp != MT_NONE) + (harm != MT_NONE) : 0;
            for (unsigned k = 0; k < count + extra; k++) {
                uint16_t c[4];
                const uint8_t *flags = 0;
                if (k >= count) {
                    unsigned j = k - count;
                    if (!j) {
                        c[0] = q->pre_harm ? harm : main_mod;
                        c[2] = q->out_steps;
                        c[3] = STEPS_I_KEYS;
                    } else if (j == 1 && harm != MT_NONE) {
                        c[0] = q->pre_harm ? main_mod : q->out_steps;
                        c[2] = harm;
                        c[3] = HARM_I_KEYS;
                    } else {
                        c[0] = !q->pre_harm && harm != MT_NONE ? harm : q->out_steps;
                        c[2] = arp;
                        c[3] = ARP_I_KEYS;
                    }
                    c[1] = c[0] == main_mod ? FM1_O_KEYS : c[0] == harm ? HARM_O_KEYS : STEPS_O_KEYS;
                } else {
                    cab_next(&it, c);
                    if (left && eng_side_word(p, s, sw) == k) {
                        flags = p + s + sw;
                        s += eng_side_size(sw, *flags);
                        left--;
                    }
                    /* The incoming player chain owns Keys. In particular a
                     * harmonizer must not compete with the old direct Keys. */
                    if (!i && (c[0] == q->steps || (c[2] == q->steps && c[3] == STEPS_I_KEYS))) continue;
                    c[0] = a->mm[c[0]];
                    c[2] = a->mm[c[2]];
                    if (chain && ((c[2] == q->out_steps && c[3] == STEPS_I_KEYS)
                                  || (c[2] == arp && c[3] == ARP_I_KEYS)
                                  || (c[2] == harm && c[3] == HARM_I_KEYS))) continue;
                    if (c[0] == MT_NONE || c[2] == MT_NONE) {
                        if (i) return -1;
                        continue;
                    }
                }
                unsigned m = c[2], src = c[0], input = drw_input(&src, c[3]);
                if (!pass) {
                    if (++n > ENG_MAX_CABLES) return -MT_CABLES;
                    t->index[m]++;
                    t->pos[m] += 2u + (c[1] >= 15u) + (input == 15u);
                    continue;
                }
                unsigned j = t->index[m]++, b = t->pos[m];
                o->p[b++] = src;
                o->p[b++] = (uint8_t)(drw_nib(c[1]) << 4 | input);
                if (c[1] >= 15u) o->p[b++] = c[1];
                if (input == 15u) o->p[b++] = c[3];
                t->pos[m] = (uint16_t)b;
                if (flags) {
                    unsigned r = side + w, size = eng_side_size(w, *flags);
                    while (r < o->len && eng_side_word(o->p, r, w) < j)
                        r += eng_side_size(w, o->p[r + w]);
                    if (drw_gap(o->p, &o->len, o->cap, r, size)) return -2;
                    drw_count(o->p, r, w - 1u, j);
                    memcpy(o->p + r + w, flags, size - w);
                    ns++;
                }
            }
        }
        if (pass) break;
        drw_count(o->p, 4u, 1u, n);
        if (q->nmod <= ENG_NMOD8_MAX)
            o->p[1] = n > 255u || mix_stored(o->p, o->len) ? ENG_CABLE16 : ENG_PACKED;
        w = eng_side_width(o->p);
        uint8_t *d = mt_put(o, 0, (q->nmod + 1u) / 2u);
        if (!d) return -2;
        unsigned j = 0;
        for (unsigned m = 0; m < q->nmod; m++) {
            unsigned count = t->index[m];
            d[m / 2u] |= (uint8_t)(drw_nib(count) << (4u * (m & 1u)));
            if (count >= 15u) {
                if (!mt_put(o, 0, w)) return -2;
                drw_count(o->p, o->len - w, w - 1u, count);
            }
            t->index[m] = (uint16_t)j;
            j += count;
        }
        side = o->len;
        for (unsigned m = 0; m < q->nmod; m++) {
            unsigned size = t->pos[m];
            t->pos[m] = (uint16_t)side;
            side += size;
        }
        if (side + w > o->cap) return -2;
        o->len = side + w;
    }
    drw_count(o->p, side, w - 1u, ns);
    return 0;
}

static int mt_card_refs(const mt_input_t *in, eng_mset_t *refs);

/* Keep byte-addressed controls and seeded modules in the first bank.
 * Move just enough internal signal processors to the tail. Stable within
 * both banks, including the B set. Shared modules use the same translation. */
static int mt_partition(mt_plan_t *q)
{
    eng_mset_t eligible = mset_none();
    for (unsigned i = 0; i <= !!q->add.len; i++) {
        const mt_input_t *a = mt_graph_input(q, i);
        const uint8_t *p = a->p;
        eng_mset_t refs = mset_none();
        if (mt_card_refs(a, &refs)) return -1;
        unsigned at = eng_records_at(p, a->len);
        for (unsigned m = 0; m < eng_nmod(p); m++, at += eng_rec_size(p, at))
            if (a->mm[m] != MT_NONE && !mset_has(refs, m) && drw_movable(p[at] & 127u))
                mset_put(&eligible, a->mm[m]);
    }
    /* Fill from the end so existing high members stay high. Appending a
     * silent track should displace just one low processor, not both banks. */
    uint16_t *map = (uint16_t *)(void *)ps_vbuf;
    unsigned lo = ENG_NMOD8_MAX, hi = q->nmod;
    for (unsigned m = q->nmod; m--;) {
        if (hi > ENG_NMOD8_MAX && mset_has(eligible, m)) map[m] = --hi;
        else if (lo) map[m] = --lo;
        else return -1;
    }
    for (unsigned i = 0; i <= !!q->add.len; i++) {
        mt_input_t *a = i ? &q->add : &q->old;
        for (unsigned m = 0; m < eng_nmod(a->p); m++)
            if (a->mm[m] != MT_NONE) a->mm[m] = map[a->mm[m]];
    }
    if (q->out_steps != MT_NONE) q->out_steps = map[q->out_steps];
    return 0;
}

static int mt_core(mt_out_t *o, mt_plan_t *q)
{
    const uint8_t *old = q->old.p;
    unsigned flags = old[6] | (q->add.len ? q->add.p[6] : 0u);
    if (old[1] < ENG_WIDE || (q->add.len && q->add.p[1] < ENG_WIDE)) return -1;
    if (!mt_put(o, old, 8u)) return -2;
    /* The cable pass narrows this again when no format-83 fields remain. */
    unsigned wide = q->nmod > ENG_NMOD8_MAX;
    o->p[1] = wide ? ENG_NMOD9 : ENG_CABLE16;
    o->p[2] = (uint8_t)(wide ? q->nmod - 255u : q->nmod);
    o->p[6] |= (uint8_t)(flags & 13u);
    o->p[7] |= ENG_FLAG_CABLES3 | ((flags & 1u) ? ENG_FLAG_MORPH_MODULES : 0u);
    drw_claim();
    if (wide && mt_partition(q)) return -1;
    int rc = mt_groups(o, q);
    if (rc) return rc;
    unsigned panel = eng_panel_at(old, q->old.len);
    if (!mt_put(o, old + panel, eng_panel_bytes(old, q->old.len, panel))) return -2;
    unsigned main_mod = MT_NONE, nm = 0;
    for (unsigned bank = 0; bank <= wide; bank++) {
        unsigned track = 0;
        for (unsigned i = 0; i <= !!q->add.len; i++) {
            const mt_input_t *a = mt_graph_input(q, i);
            const uint8_t *p = a->p;
            unsigned r = eng_records_at(p, a->len), size;
            for (unsigned m = 0; m < eng_nmod(p); m++, r += size) {
                size = eng_rec_size(p, r);
                unsigned key = 255u;
                if (!i && q->keys && (p[r] & 127u) == T_STEPS) {
#ifdef MT_USER_SOURCES
                    /* A companion is addressed by key even after a rename. */
                    key = q->keys[track++];
#else
                    if (q->remove) key = q->keys[track++];
#endif
                }
                if (a->mm[m] == MT_NONE || (a->mm[m] >= ENG_NMOD8_MAX) != bank || a->mm[m] < nm) continue;
                unsigned start = o->len;
                if (a->mm[m] != nm++) return -1;
                unsigned type = p[r] & 127u;
                if (type == T_FM1) main_mod = a->mm[m];
                /* Older selectors crossed 16 parameters without gaining a matrix.
                 * A module record needs the mask width only for an explicit matrix. */
                if (DEFS[type].cvbase >= 0 && !(p[r + 1] & ENG_REC_TEMPLATE)
                    && eng_mask_bytes(&DEFS[type], p[1]) != eng_mask_bytes(&DEFS[type], ENG_PACKED)) return -1;
                unsigned which = type == T_HARM;
                if (i && q->incoming[which] == m + 1u && q->processor[which]) {
                    unsigned rec = eng_rec_at(old, q->old.len, q->processor[which] - 1u);
                    unsigned len = eng_rec_size(old, rec);
                    if (eng_packed(old)) {
                        if (!mt_put(o, old + rec, len)) return -2;
                    } else {
                        if (drw_pack(0, old + rec, len) > o->cap - o->len) return -2;
                        o->len += drw_pack(o->p + o->len, old + rec, len);
                    }
                } else if (eng_packed(p)) {
                    if (!mt_put(o, p + r, size)) return -2;
                } else {
                    unsigned bytes = drw_pack(0, p + r, size);
                    if (bytes > o->cap - o->len) return -2;
                    o->len += drw_pack(o->p + o->len, p + r, size);
                }
                if (!i && eng_seeded(type) && (m != a->mm[m] || key < 11)) {
                    if (m >= ENG_NMOD8_MAX && !(eng_presence(p, r) & ENG_PRES_SEED)) return -1;
                    if (eng_keep_identity(o->p, &o->len, o->cap, start, m != a->mm[m] ? m : ENG_MAX_MODULES, key)) return -2;
                }
                if (type == T_DRUMMAP) {
                    uint8_t *s = o->p + o->len - DRUMMAP_NDATA;
                    if (*s >= 2u) {
                        unsigned src = i && mt_rechain(q) ? mt_keys_output(q, 1) : a->mm[*s - 2u];
                        if (src >= ENG_NMOD8_MAX) return -1;
                        *s = (uint8_t)(src + 2u);
                    }
                }
            }
        }
        if (!bank && q->silent && q->steps == MT_NONE) {
            uint8_t *d = mt_put(o, 0, 2u + STEPS_NDATA);
            if (!d) return -2;
            d[0] = T_STEPS;
            d[1] = ENG_REC_TEMPLATE;
            nm++;
        }
    }
    if (nm != q->nmod || main_mod == MT_NONE) return -1;
    rc = mt_cables(o, q, main_mod);
    if (rc) return rc;
    /* The replacement owns the cables. Its surviving players keep their
     * original records, B values, side-input settings and locks. */
    for (unsigned k = 0; k < 2; k++) if (q->processor[k] && q->incoming[k])
        q->old.mm[q->processor[k] - 1] = q->add.mm[q->incoming[k] - 1];
    if (!(flags & 13u)) return 0;

    /* Reuse the cable cursors to scatter B spans by final module. Visit
     * the old patch last: even an absent B overrides a factory duplicate. */
    mt_cursors_t *b = FM1_OPAQUE((mt_cursors_t *)(void *)ps_vbuf);
    unsigned starts[2];
    if (flags & 1u) memset(b->pos, 0, nm * sizeof *b->pos);
    for (unsigned i = 1 + !!q->add.len; i--;) {
        const mt_input_t *a = mt_graph_input(q, i);
        const uint8_t *p = a->p;
        unsigned at = eng_cables_to(p, a->len, eng_records_end(p, a->len, 0));
        if (flags & 1u) {
            unsigned r = eng_records_at(p, a->len), mk = at;
            if (p[6] & 1u) at += (eng_nmod(p) + 7u) / 8u;
            for (unsigned m = 0; m < eng_nmod(p); m++, r += eng_rec_size(p, r)) {
                unsigned d = a->mm[m], size = 0;
                int present = (p[6] & 1u) && (p[mk + m / 8u] & (1u << (m & 7u)));
                if (present) {
                    unsigned n = eng_rec_npar(p, r);
                    size = (n + 7u) / 8u + 4u * eng_bits(p + at, n);
                }
                if (d != MT_NONE) {
                    b->pos[d] = present ? at : 0;
                    b->index[d] = (size << 1) | i;
                }
                at += size;
            }
        }
        starts[i] = at;
    }
    if (flags & 1u) {
        uint8_t *mask = mt_put(o, 0, (nm + 7u) / 8u);
        if (!mask) return -2;
        for (unsigned d = 0; d < nm; d++) if (b->pos[d]) {
            unsigned span = b->index[d];
            mask[d / 8u] |= (uint8_t)(1u << (d & 7u));
            if (!mt_put(o, mt_graph_input(q, span & 1u)->p + b->pos[d], span >> 1)) return -2;
        }
    }
    if (flags & 4u) {
        /* Tables and scales use global slots, not module indices. */
        unsigned i = !(old[6] & 4u);
        const mt_input_t *a = mt_graph_input(q, i);
        const uint8_t *p = a->p;
        if ((!i && q->add.len && (q->add.p[6] & 4u)) || p[1] < ENG_WTABS) return -1;
        unsigned at = starts[i], end = eng_wtab_end(p, a->len, at);
        if (!mt_put(o, p + at, end - at) || (p[1] < ENG_SCALES && !mt_put(o, 0, 1u))) return -2;
        starts[i] = end;
    }
    if (flags & 8u) {
        uint8_t *count = mt_put(o, 0, 1u);
        if (!count) return -2;
        for (unsigned i = 0; i <= !!q->add.len; i++) {
            const mt_input_t *a = mt_graph_input(q, i);
            const uint8_t *p = a->p;
            if (!(p[6] & 8u)) continue;
            unsigned at = starts[i];
            for (unsigned k = p[at++]; k; k--) {
                unsigned m = p[at], type = eng_type_at(p, a->len, m);
                unsigned size = 2u + eng_mask_bytes(&DEFS[type], p[1]);
                if (a->mm[m] != MT_NONE) {
                    if (a->mm[m] >= ENG_NMOD8_MAX) return -1;
                    uint8_t *d = mt_put(o, p + at, size);
                    if (!d || ++*count == 0u) return -2;
                    d[0] = a->mm[m];
                    unsigned extra = 2u + eng_mask_bytes(&DEFS[type], ENG_PACKED) - size;
                    if (extra && !mt_put(o, 0, extra)) return -2;
                }
                at += size;
            }
        }
    }
    return 0;
}
