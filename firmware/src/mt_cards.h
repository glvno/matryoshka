/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* Both input tables die with their patches. Count just the surviving texts,
 * then emit a single dictionary. A word outside the index stays literal.
 * Offsets use 13 bits (M1_PATCH_MAX); bit 13 selects the factory input. */
typedef struct {
    uint16_t word[320];
    uint8_t gain[320];
    unsigned n;
    const mt_plan_t *q;
    const uint8_t *src, *tab;
    mt_out_t *out;
    unsigned from, pages;
} mt_words_t;
_Static_assert(sizeof(mt_words_t) <= sizeof ps_vbuf && M1_PATCH_MAX <= 8192, "card dictionary scratch");

static const uint8_t *mt_word(const mt_words_t *w, unsigned i)
{
    unsigned pos = w->word[i];
    return (pos & 8192u ? w->q->add.p : w->q->old.p) + (pos & 8191u);
}

/* Copy through the text, leaving type tokens and rule P shorthand intact. */
static int mt_text(mt_words_t *w, unsigned at, unsigned label)
{
    if (!w) return 0;
    const uint8_t *p = w->src, *s = p + label;
    unsigned i, n;
    uint8_t ref;
    if (*s & ENG_TEXT_REF) {
        const char *str;
        eng_text(w->tab, s, -1, &str);
        s = (const uint8_t *)str - 1;
    }
    n = eng_text_size(s, 0);
    if (n > 1) {
        for (i = 0; i < w->n; i++) {
            const uint8_t *a = mt_word(w, i);
            if (*a == *s && !memcmp(a, s, n)) break;
        }
        if (!w->out) {
            if (i < w->n) {
                unsigned gain = w->gain[i] + *s;
                w->gain[i] = gain > 255 ? 255 : gain;
            } else if (i < sizeof w->gain) {
                w->word[i] = (unsigned)(s - p) | (p == w->q->add.p ? 8192u : 0u);
                w->gain[w->n++] = 0;
            }
        } else if (i < w->n) {
            ref = ENG_TEXT_REF | i;
            s = &ref;
            n = 1;
        }
    }
    if (w->out && s != p + at) {
        if (!mt_put(w->out, p + w->from, at - w->from) || !mt_put(w->out, s, n)) return -2;
        w->from = at + eng_text_size(p, at);
    }
    return 0;
}

/* Mark source IDs for the reorder, or rewrite them alongside the labels.
 * Display IDs are stored plus one. No wide map passes through drw_page_fix. */
static int mt_page_ref(mt_words_t *w, const mt_input_t *in, eng_mset_t *refs, unsigned at, unsigned display)
{
    unsigned m = in->p[at] - display;
    if (m >= ENG_NMOD8_MAX || m >= eng_nmod(in->p)) return -1;
    if (refs) mset_put(refs, m);
    else if (w->out) {
        unsigned id = in->mm[m];
        if (id >= ENG_NMOD8_MAX) return -1;
        if (id != m) {
            uint8_t b = id + display;
            if (!mt_put(w->out, in->p + w->from, at - w->from) || !mt_put(w->out, &b, 1)) return -2;
            w->from = at + 1;
        }
    }
    return 0;
}

static int mt_page(mt_words_t *w, const mt_input_t *in, unsigned at, unsigned end, eng_mset_t *refs)
{
    const uint8_t *p = in->p;
    unsigned label = at + 1;
    int rc;
    if (w) w->from = at;
    if (p[at] != 1) {
        if ((rc = mt_page_ref(w, in, refs, at + 1, 0))) return rc;
        if (w && !w->out) {
            int type = eng_type_at(p, in->len, p[at + 1]);
            if (type < 0) return -1;
            w->pages += type == T_DX7 ? DX7_NPAGES : (DEFS[type].npar + PG_ROWS - 1) / PG_ROWS;
        }
        if (p[at] && mt_text(w, at + 2, at + 2)) return -2;
    } else {
        if (mt_text(w, label, label)) return -2;
        at = label + eng_text_size(p, label);
        unsigned pages = p[at++];
        if (w && !w->out) w->pages += pages;
        for (unsigned g = 0; g < pages; g++) {
            unsigned head = at + eng_text_size(p, at);
            /* Before rule P an empty continuation used the device's name. */
            int inherit = p[1] < ENG_LABELS && g && p[head] && !p[at];
            if (inherit && !p[label]) return -1;
            if (mt_text(w, at, inherit ? label : at)) return -2;
            if (p[head + 2] && (rc = mt_page_ref(w, in, refs, head + 2, 1))) return rc;
            at = head + 4;
            for (unsigned r = p[head + 3]; r; r--) {
                if ((rc = mt_page_ref(w, in, refs, at, 0))) return rc;
                if (mt_text(w, at + 2, at + 2)) return -2;
                if ((p[at + 1] & (128u | ENG_ROW_MORE)) == ENG_ROW_MORE) {
                    unsigned x = at + 2 + eng_text_size(p, at + 2);
                    for (unsigned k = p[x++]; k; k--, x += 2)
                        if ((rc = mt_page_ref(w, in, refs, x, 0))) return rc;
                    if (!(p[x] & ENG_NAMES_BUILT))
                        for (unsigned k = p[x++]; k; k--, x += eng_text_size(p, x))
                            if (mt_text(w, x, x)) return -2;
                }
                at = drw_row_next(p, at);
            }
        }
    }
    if (w && w->out && !mt_put(w->out, p + w->from, end - w->from)) return -2;
    return 0;
}

static int mt_extra(mt_out_t *o, const mt_input_t *in, unsigned at, eng_mset_t *refs)
{
    const uint8_t *p = in->p;
    unsigned rows = at + 6 + p[at + 5], members = rows + 1 + 2 * p[rows];
    uint8_t *e = refs ? 0 : mt_put(o, p + at, members - at);
    if (!refs && !e) return -2;
    for (unsigned x = rows + 1; x < members; x += 2) {
        unsigned m = p[x];
        if (m == 255) continue;
        if (m >= ENG_NMOD8_MAX || m >= eng_nmod(p)) return -1;
        if (refs) mset_put(refs, m);
        else {
            if (in->mm[m] >= ENG_NMOD8_MAX) return -1;
            e[x - at] = in->mm[m];
        }
    }
    if (refs) return 0;
    if (*e < ENG_KEYS_UNREACHED) {
        unsigned d = *e & 127u;
        if (d >= DRW_DEVS || in->dm[d] == 255) return -1;
        *e = (*e & ENG_KEYS_UNREACHED_TRACK) | in->dm[d];
    }
    /* Reuse the dead dictionary for little-endian pairs. A low run may
     * cross the byte boundary; a split run needs every ID explicitly. */
    uint8_t *m = (uint8_t *)(void *)ps_vbuf;
    _Static_assert(sizeof ps_vbuf >= 2 * UINT8_MAX, "card members scratch");
    unsigned n, form, from, first = 0, wide = 0;
    (void)eng_members(p, members, &n, &form, &from);
    unsigned run = n > 1;
    for (unsigned k = 0; k < n; k++) {
        unsigned id = eng_member_id(p, from, form, k);
        if (id >= eng_nmod(p) || id >= ENG_MAX_MODULES) return -1;
        id = in->mm[id];
        if (id >= eng_nmod(o->p) || id >= ENG_MAX_MODULES) return -1;
        if (!k) first = id;
        if (id != first + k) run = 0;
        if (id >= ENG_NMOD8_MAX) wide = 1;
        m[2 * k] = id;
        m[2 * k + 1] = id >> 8;
    }
    if (run && first < ENG_NMOD8_MAX) form = 1;
    else if (wide) form = 2;
    else {
        form = 0;
        for (unsigned k = 1; k < n; k++) m[k] = m[2 * k];
    }
    uint8_t count[] = { ENG_MEMBER_WIDE, n, form };
    if (n < 128 && form != 2) count[0] = n | (form ? ENG_MEMBER_RUN : 0);
    return mt_put(o, count, count[0] == ENG_MEMBER_WIDE ? 3 : 1) &&
           mt_put(o, m, form == 1 ? 1 : form == 2 ? 2 * n : n) ? 0 : -2;
}

/* Only direct byte references constrain the order, never membership. */
static int mt_card_refs(const mt_input_t *in, eng_mset_t *refs)
{
    const uint8_t *p = in->p;
    unsigned n, at = eng_section_at(p, in->len, ENG_SEC_DEVICES);
    if (!at || !(p[6] & 32u) || !(p[7] & ENG_FLAG_EXTRAS)) return -1;
    unsigned x = eng_devices_end(p, in->len, at);
    if (!x || !eng_extras_end(p, in->len, x)) return -1;
    at = eng_devs_first(p, at, &n);
    if (n > DRW_DEVS || n != p[x++]) return -1;
    for (unsigned d = 0; d < n; d++) {
        unsigned end = drw_page_next(p, at);
        if (in->dm[d] != 255 && (mt_page(0, in, at, end, refs) || mt_extra(0, in, x, refs))) return -1;
        at = end;
        x = drw_extra_next(p, x);
    }
    if (p[6] & 2u) {
        at = drw_ranges_at(p, in->len);
        for (unsigned k = p[at++]; k; k--, at += 5) mset_put(refs, p[at]);
    }
    at = eng_maps_at(p, in->len);
    if (at && at < in->len)
        for (unsigned k = p[at++]; k; k--, at += 5) mset_put(refs, p[at + 1]);
    if (p[6] & 64u) {
        unsigned kinds = eng_section_at(p, in->len, ENG_SEC_BUTTONS);
        at = kinds + ENG_PANEL_BUTTONS;
        for (unsigned b = 0; b < ENG_PANEL_BUTTONS; b++) {
            unsigned kind = p[kinds + b];
            if (kind == ENG_BTN_PAGE) at += 1 + 2 * p[at];
            if (kind == ENG_BTN_TOGGLE)
                for (unsigned k = p[at++]; k; k--) mset_put(refs, p[at++]);
        }
    }
    if (p[7] & (ENG_FLAG_FX_BUS >> 8)) {
        at = eng_section_at(p, in->len, ENG_SEC_FX);
        for (unsigned e = p[at++]; e; e--) {
            at++;
            for (unsigned k = p[at++]; k; k--) mset_put(refs, p[at++]);
        }
    }
    if (p[7] & ENG_FLAG_LOCKS) {
        at = eng_section_at(p, in->len, ENG_SEC_LOCKS);
        for (unsigned tracks = p[at++]; tracks; tracks--) {
            at++;
            for (unsigned rows = p[at++]; rows; rows--)
                for (unsigned k = p[at++]; k; k--, at += 2) mset_put(refs, p[at]);
            for (unsigned patterns = p[at++]; patterns; patterns--) at += 2 + 6 * p[at + 1];
        }
    }
    return 0;
}

/* Counting, writing pages, writing extras. The maps specify the final order,
 * not the track ordinal. */
static int mt_card_devices(mt_out_t *o, const mt_plan_t *q)
{
    mt_words_t *w = (mt_words_t *)(void *)ps_vbuf;
    drw_claim();
    w->q = q;
    w->pages = q->silent ? (DEFS[T_STEPS].npar + PG_ROWS - 1) / PG_ROWS : 0;
    w->out = 0;
    w->n = 0;
    for (unsigned pass = 0; pass < 3; pass++) {
        unsigned next = 0;
        if (pass) {
            uint8_t *count = mt_put(o, 0, 1);
            if (!count) return -2;
            *count = q->ndev;
            if (pass == 1) {
                unsigned k = 0;
                while (k < 127) {
                    unsigned best = k;
                    for (unsigned j = k; j < w->n; j++)
                        if (w->gain[j] > w->gain[best]) best = j;
                    if (k == w->n || w->gain[best] <= 1) break;
                    const uint8_t *s = mt_word(w, best);
                    if (!k) {
                        *count |= ENG_DEV_TABLE;
                        count = mt_put(o, 0, 1);
                        if (!count) return -2;
                    }
                    if (!mt_put(o, s, 1u + *s)) return -2;
                    uint16_t word = w->word[best];
                    w->gain[best] = w->gain[k];
                    w->word[best] = w->word[k];
                    w->word[k++] = word;
                    *count = k;
                }
                w->n = k;
                w->out = o;
            }
        }
        for (unsigned i = 0; i <= !!q->add.len; i++) {
            const mt_input_t *in = i ? &q->add : &q->old;
            const uint8_t *p = in->p;
            unsigned n, at = eng_section_at(p, in->len, pass == 2 ? ENG_SEC_EXTRAS : ENG_SEC_DEVICES);
            if (!at || !(p[6] & 32u) || !(p[7] & ENG_FLAG_EXTRAS)) return -1;
            if (pass == 2) {
                if (!eng_extras_end(p, in->len, at)) return -1;
                n = p[at++];
            } else {
                w->src = p;
                w->tab = eng_text_table(p, at);
                at = eng_devs_first(p, at, &n);
            }
            if (n > DRW_DEVS) return -1;
            for (unsigned d = 0; d < n; d++) {
                unsigned end = pass == 2 ? drw_extra_next(p, at) : drw_page_next(p, at);
                if (in->dm[d] != 255) {
                    if (in->dm[d] != next++) return -1;
                    int rc = pass == 2 ? mt_extra(o, in, at, 0) : mt_page(w, in, at, end, 0);
                    if (rc) return rc;
                }
                at = end;
            }
        }
        if (q->silent && next < q->ndev) {
            if (q->out_steps >= ENG_NMOD8_MAX || q->out_steps >= q->nmod) return -1;
            uint8_t step[] = { ENG_NO_TRACK, 0, 0, 0, 0, 0, 0, 1, q->out_steps };
            if (pass == 1) step[7] = 0;
            if (pass && !mt_put(o, step + (pass == 1 ? 7 : 0), pass == 1 ? 2 : 9)) return -2;
            next++;
        }
        if (next != q->ndev) return -1;
        if (!pass && w->pages > PG_PAGES) return -MT_PAGES;
    }
    return 0;
}

static int mt_buttons(mt_out_t *o, const mt_plan_t *q)
{
    const uint8_t *kind[2] = {0}, *list[2] = {0};
    unsigned used = 0;
    for (unsigned i = 0; i <= !!q->add.len; i++) {
        const mt_input_t *in = i ? &q->add : &q->old;
        if (!(in->p[6] & 64u)) continue;
        kind[i] = in->p + eng_section_at(in->p, in->len, ENG_SEC_BUTTONS);
        list[i] = kind[i] + ENG_PANEL_BUTTONS;
    }
    if (!kind[0] && !kind[1]) return 0;
    o->p[6] |= 64u;
    uint8_t *out = mt_put(o, kind[0] ? kind[0] : kind[1], ENG_PANEL_BUTTONS);
    if (!out) return -2;
    for (unsigned b = 0; b < ENG_PANEL_BUTTONS; b++) {
        uint8_t *n = 0;
        for (unsigned i = 0; i < 2; i++) {
            if (!kind[i]) continue;
            unsigned k = kind[i][b], page = k == ENG_BTN_PAGE;
            if (!page && k != ENG_BTN_TOGGLE) continue;
            const mt_input_t *in = i ? &q->add : &q->old;
            if (!n && !(n = mt_put(o, 0, 1))) return -2;
            if (!*n) out[b] = k;
            for (unsigned left = *list[i]++; left; left--, list[i] += 1 + page) {
                unsigned id = *list[i];
                if (page ? id >= DRW_DEVS : id >= ENG_NMOD8_MAX || id >= eng_nmod(in->p)) return -1;
                unsigned mapped = page ? in->dm[id] : in->mm[id];
                if (mapped == (page ? 255 : MT_NONE)) continue;
                if (!page && mapped >= ENG_NMOD8_MAX) return -1;
                if (out[b] != k) return -1;
                if (*n == 255 || (!page && ++used > ENG_BTN_TARGETS)) return -MT_BUTTONS;
                uint8_t *t = mt_put(o, list[i], 1 + page);
                if (!t) return -2;
                *t = mapped;
                ++*n;
            }
        }
    }
    return 0;
}

static int mt_rack(mt_out_t *o, const mt_plan_t *q)
{
    unsigned runs = 0, effects = 0, drawers = 0, start = o->len;
    /* The two effect lists precede both sets of drawer ranges. */
    for (unsigned pass = 0; pass < 2; pass++) {
        unsigned first = 0;
        uint8_t *count = 0;
        for (unsigned i = 0; i <= !!q->add.len; i++) {
            const mt_input_t *in = i ? &q->add : &q->old;
            const uint8_t *p = in->p;
            if (!(p[7] & (ENG_FLAG_FX_BUS >> 8))) continue;
            if (!count && !(count = mt_put(o, 0, 1))) return -2;
            unsigned at = eng_section_at(p, in->len, ENG_SEC_FX);
            uint8_t *pos = drw_ma;
            pos[0] = first;
            unsigned ne = p[at++];
            for (unsigned e = 0; e < ne; e++, at += 2 + p[at + 1]) {
                if (p[at] >= DRW_DEVS) return -1;
                unsigned dev = in->dm[p[at]], n = p[at + 1];
                pos[e + 1] = first += dev != 255;
                if (pass || dev == 255) continue;
                if (++effects > ENG_FX_EFFECTS || (runs += n) > ENG_FX_RUNS) return -MT_FX;
                uint8_t *t = mt_put(o, p + at, 2 + n);
                if (!t) return -2;
                *t = dev;
                for (unsigned k = 2; k < 2 + n; k++) {
                    unsigned m = t[k];
                    if (m >= ENG_NMOD8_MAX || m >= eng_nmod(p) || in->mm[m] >= ENG_NMOD8_MAX) return -1;
                    t[k] = in->mm[m];
                }
            }
            if (pass) for (unsigned d = p[at++]; d; d--, at += 3) {
                unsigned owner = p[at], a = p[at + 1], n = p[at + 2];
                if (owner == ENG_RACK_OUTPUT) {
                    if (i && n) return -1;
                    if (i) continue;
                } else {
                    if (owner >= DRW_DEVS) return -1;
                    if (!i && q->owner == owner + 1u) owner = q->replacement - 1u;
                    else {
                        owner = in->dm[owner];
                        if (i && q->replacement == owner + 1u && !n) continue;
                    }
                    if (owner == 255) {
                        if (pos[a + n] != pos[a]) return -1;
                        continue;
                    }
                }
                if (pos[a + n] != pos[a] + n) return -1;
                if (++drawers > ENG_FX_DRAWERS) return -MT_FX;
                uint8_t entry[] = { owner, pos[a], n };
                if (!mt_put(o, entry, 3)) return -2;
            }
            *count = pass ? drawers : effects;
        }
    }
    if (effects || drawers) o->p[7] |= ENG_FLAG_FX_BUS >> 8;
    else o->len = start;
    return 0;
}

static int mt_card_list(mt_out_t *o, const mt_plan_t *q, unsigned kind)
{
    unsigned wide = kind == DRW_L_ORIGINS, offset = kind == DRW_L_MAPS, n = 0;
    uint8_t *count = 0;
    for (unsigned i = 0; i <= !!q->add.len && !(i && wide); i++) {
        const mt_input_t *in = i ? &q->add : &q->old;
        const uint8_t *p = in->p;
        unsigned at;
        if (kind == DRW_L_NAMES) {
            if (!(p[6] & 128u)) continue;
            at = eng_section_at(p, in->len, ENG_SEC_NAMES);
        } else if (wide) {
            if (!(p[7] & ENG_FLAG_ORIGINS)) continue;
            at = eng_section_at(p, in->len, ENG_SEC_ORIGINS);
        } else if (kind == DRW_L_RANGES) {
            if (!(p[6] & 2u)) continue;
            at = drw_ranges_at(p, in->len);
        } else {
            at = eng_maps_at(p, in->len);
            if (at == in->len) continue;
            if (!at || at + 1 + 5u * p[at] != in->len) return -1;
        }
        unsigned left = wide ? drw_rd16(p + at) : p[at];
        at += 1 + wide;
        while (left--) {
            unsigned size = kind == DRW_L_NAMES ? names_entry(p, in->len, at) : 5 + wide;
            if (p[at + offset] >= ENG_NMOD8_MAX || p[at + offset] >= eng_nmod(p)) return -1;
            unsigned m = in->mm[p[at + offset]];
            if (m != MT_NONE) {
                if (m >= ENG_NMOD8_MAX) return -1;
                if (!count && !(count = mt_put(o, 0, 1 + wide))) return -2;
                if (offset) {
                    if (n >= ENG_MAPS_MAX) return -MT_MAPS;
                    for (unsigned j = 0; j < n; j++) {
                        const uint8_t *e = count + 1 + 5 * j;
                        if (*e == p[at] || (e[1] == m && e[2] == p[at + 2])) return -1;
                    }
                }
                if (kind == DRW_L_RANGES && n >= ENG_MAX_RANGES) return -MT_RANGES;
                if (!wide && n == UINT8_MAX) return -1;
                uint8_t *t = mt_put(o, p + at, size);
                if (!t) return -2;
                t[offset] = m;
                n++;
            }
            at += size;
        }
    }
    if (n) {
        drw_count(count, 0, wide, n);
        if (wide) o->p[7] |= ENG_FLAG_ORIGINS;
        if (kind == DRW_L_NAMES) o->p[6] |= 128u;
        if (kind == DRW_L_RANGES) o->p[6] |= 2u;
    }
    return 0;
}

static int mt_cards(mt_out_t *o, const mt_plan_t *q)
{
    o->p[6] = (o->p[6] & ~(2u | 64u | 128u)) | 32u;
    o->p[7] = (o->p[7] & ~(ENG_FLAG_ORIGINS | (ENG_FLAG_FX_BUS >> 8))) | ENG_FLAG_EXTRAS;
    int rc = mt_card_devices(o, q);
    if (!rc) rc = mt_buttons(o, q);
    if (!rc) rc = mt_card_list(o, q, DRW_L_NAMES);
    if (!rc) rc = mt_card_list(o, q, DRW_L_ORIGINS);
    if (!rc) rc = mt_rack(o, q);
    if (!rc) rc = mt_card_list(o, q, DRW_L_RANGES);
    if (!rc) rc = mt_card_list(o, q, DRW_L_MAPS);
    return rc;
}
