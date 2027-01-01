/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* MTP1: companion length (u16 LE), companion, then commands
 * reconstructing the exact playable binary against the referenced defaults.
 * 0..127: literal length minus one; 128..255: copy length minus four in the
 * low bits, followed by a u16 LE source offset. The API never writes on load.
 * A new revision needs a new delta from the editor, never a guessed rebase. */

/* Recognizing an untouched factory wrapper is not a request to convert it.
 * Only user sources and music that cannot play on the current track need a
 * sidecar. An intervening ordinary load invalidates the previous references. */
static int mt_project_needed(void)
{
    if (mt_gen != pages_gen()) return 0;
    if (mt_live->n) return 1;
    for (unsigned k = 0; k < MT_KEYS; k++)
        if (mt_live->ref[k].user) return 1;
    return 0;
}

static int mt_active_uses(unsigned identity)
{
    mt_order();
    for (unsigned i = 0; i < MT_KEYS; i++)
        if (mt_live->ref[i].user && mt_live->ref[i].id == identity) return 1;
    for (const uint8_t *e = mt_live->event; e < mt_live->event + mt_live->n; e += MT_EVENT(e[2]))
        if (e[3] && (uint32_t)rd32(e + 4) == identity) return 1;
    return 0;
}

/* With identity zero this checks the envelope during the slot scan, before
 * the instrument index exists. Never fetch another sector from this call. */
static int mt_project_uses(const uint8_t *data, unsigned len, unsigned identity)
{
    if (len < 6 + MT_HEADER || len > M1_PATCH_MAX || memcmp(data, "MTP1", 4)) return 1;
    unsigned n = fc_u16(data + 4);
    const uint8_t *c = data + 6;
    if (n < MT_HEADER || n >= len - 6 || memcmp(c, "MTC1", 4)
        || (uint32_t)rd32(c + 4) != ~fc_crc32(~0u, c + 8, n - 8)) return 1;
    for (unsigned k = 0; k < MT_KEYS; k++) {
        const uint8_t *p = c + 12 + k * 16;
        unsigned id = rd32(p), user = rd32(p + 12);
        if (user > 1 || (user && (!id || !rd32(p + 4) || id == identity))) return 1;
    }
    for (unsigned i = MT_HEADER; i < n;) {
        if (n - i < 4 || c[i] >= MT_KEYS || c[i + 1] >= ENG_PATTERNS || c[i + 2] > ENG_LOCK_PAIRS
            || MT_EVENT(c[i + 2]) > n - i || (identity && c[i + 3] && (unsigned)rd32(c + i + 4) == identity)) return 1;
        i += MT_EVENT(c[i + 2]);
    }
    unsigned size = 0;
    for (unsigned i = 6 + n; i < len;) {
        unsigned op = data[i++];
        size += op < 128 ? op + 1 : op - 128 + 4;
        i += op < 128 ? op + 1 : 2;
        if (size > M1_PATCH_MAX || i > len) return 1;
    }
    return size < 8;
}

/* Reuse the track writer for a stable packed baseline. No patch, music or
 * processor is borrowed from the active song. The first source supplies Main
 * and Output, and each later part is appended in physical key order. */
static int mt_defaults(const mt_ref_t *refs)
{
    unsigned len = 0, tracks = 0;
    for (unsigned key = 0; key < MT_KEYS; key++) {
        mt_ref_t r = refs[key];
        if (!r.id) continue;
        int slot = mt_find_ref(r);
        if (slot < 0) return -1;
        if (len) memcpy(m1_up, bank_buf, len);
        int n;
        if (r.user) {
            char name[M1_NAME + 1];
            mt_ref_t found;
            n = mt_user_read(slot, name, sl_buf, sizeof sl_buf, &found);
            if (n <= 0 || memcmp(&found, &r, sizeof r)) return -1;
        } else n = mt_source(slot, sl_buf, sizeof sl_buf);
        if (n <= 0) return -1;
        mt_plan_t q = {.target = tracks++, .add = {.p = sl_buf, .len = n}};
        if (sl_buf[1] < ENG_WIDE && eng_raise(sl_buf, &q.add.len, sizeof sl_buf, ENG_WIDE)) return -1;
        if (!r.user && mt_instrument(&q.add)) return -1;
        q.old.p = len ? m1_up : q.add.p;
        q.old.len = len ? len : q.add.len;
        mt_out_t out = {bank_buf, 0, M1_PATCH_MAX};
        if (mt_plan_build(&q) || mt_core(&out, &q)) return -1;
        for (unsigned i = 0; i < 2; i++)
            if (q.processor[i] && q.incoming[i]) q.old.mm[q.processor[i] - 1] = MT_NONE;
        out.p[6] &= (uint8_t)~16u;
        out.p[7] &= (uint8_t)~(ENG_FLAG_PATTERNS | ENG_FLAG_LOCKS | ENG_FLAG_LINKS);
        if (mt_cards(&out, &q)) return -1;
        len = out.len;
    }
    return (int)len;
}

/* Once mt_defaults has built bank_buf it no longer needs the previous
 * partial graph in m1_up. Use that space for four-byte matches. */
static unsigned mt_bucket(const uint8_t *p)
{
    return ((uint32_t)rd32(p) * 2654435761u >> 20) % (MT_EVENT_CAP / 2);
}

static int mt_encode(unsigned at, unsigned base)
{
    _Static_assert(sizeof m1_up >= MT_EVENT_CAP, "project match table");
    uint8_t *index = m1_up;
    memset(index, 0, MT_EVENT_CAP);
    for (unsigned b = 0; b + 4 <= base; b++) {
        unsigned i = 2 * mt_bucket(bank_buf + b);
        index[i] = b;
        index[i + 1] = b >> 8;
    }
    unsigned literal = 0;
    for (unsigned i = 0; i < m1_cur_len;) {
        unsigned b = 0, n = 0;
        if (i + 4 <= m1_cur_len) {
            b = fc_u16(index + 2 * mt_bucket(m1_cur + i));
            while (n < 131 && b + n < base && i + n < m1_cur_len && bank_buf[b + n] == m1_cur[i + n]) n++;
        }
        if (n >= 4) {
            if (at + 3 > sizeof sl_buf) return -1;
            sl_buf[at++] = 128 + n - 4;
            sl_buf[at++] = b;
            sl_buf[at++] = b >> 8;
            i += n;
            literal = 0;
        } else {
            if (!literal || sl_buf[literal] == 127) {
                if (at + 2 > sizeof sl_buf) return -1;
                literal = at++;
                sl_buf[literal] = 0;
            } else {
                if (at == sizeof sl_buf) return -1;
                sl_buf[literal]++;
            }
            sl_buf[at++] = m1_cur[i++];
        }
    }
    return (int)at;
}

static int mt_project_pack(unsigned slot, const char *name)
{
    /* Fetch all instruments before reusing the slot reader's buffer for
     * the record. sl_store can verify in place after writing both halves. */
    mt_order();
    int base = mt_defaults(mt_live->ref);
    if (base < 0) return -1;
    int n = mt_companion_capture(sl_buf + 6, sizeof sl_buf - 6);
    if (n <= 0) return -1;
    memcpy(sl_buf, "MTP1", 4);
    sl_buf[4] = n;
    sl_buf[5] = n >> 8;
    int len = mt_encode(6 + n, base);
    return len < 0 ? INS_FULL : mt_project_write(slot, name, sl_buf, len);
}

static int mt_project_save(unsigned slot, const char *name)
{
#ifdef UI_PREVIEW_LIB
    if (!mt_edit_ready() || !host_steps_sync()) return -1;
    return mt_project_pack(slot, name);
#else
    if (!mt_edit_ready() || mt_recording_now()) return -1;
    bank_claim();
    /* A spill can leave private patterns in the store. An MTP1 has no
     * external pattern dependencies: capture every note, lock and song,
     * without detaching any links from the running patch, even on error. */
    unsigned links, len = m1_cur_len, edited = m1_edited;
    const uint8_t *e = pl_links(&links);
    for (; links; links--, e += 3)
        if (!pl_has(*e)) return -1;
    memcpy(mt_events, m1_cur, len);
    int rc = pl_relink(0) ? mt_project_pack(slot, name) : INS_FULL;
    memcpy(m1_cur, mt_events, len);
    m1_cur_len = len;
    m1_edited = edited;
    pages_build();
    if (!rc) mt_index_slot(slot, m1_cur, len);
    return rc;
#endif
}

/* The caller already read and verified the project into sl_buf. Return the
 * length of the playable binary in m1_up, leaving the companion in sl_buf. */
static __attribute__((noinline)) int mt_project_decode(unsigned slot)
{
    unsigned len;
    const uint8_t *c = sl_buf + 6;
    /* Instrument reads overwrite sl_buf. Keep only the references while
     * building defaults, then reread the same slot in this synchronous load. */
    mt_ref_t refs[MT_KEYS];
    for (unsigned k = 0; k < MT_KEYS; k++) refs[k] = mt_read_ref(c, k);
    int base = mt_defaults(refs);
    if (base < 0 || mt_project_read(slot, sl_buf, &len)) return -1;
    unsigned side = fc_u16(sl_buf + 4), n = 0;
    for (unsigned i = 6 + side; i < len;) {
        unsigned op = sl_buf[i++], count = op < 128 ? op + 1 : op - 128 + 4;
        if (op < 128) {
            memcpy(m1_up + n, sl_buf + i, count);
            i += count;
        } else {
            unsigned from = fc_u16(sl_buf + i);
            if (from + count > (unsigned)base) return -1;
            memcpy(m1_up + n, bank_buf + from, count);
            i += 2;
        }
        n += count;
    }
    if (fc_fnv32(0x811C9DC5u, m1_up, n) != (uint32_t)rd32(c + 8) || (m1_up[7] & ENG_FLAG_LINKS)) return -1;
#ifdef UI_PREVIEW_LIB
    if (!eng_maps_at(m1_up, n)) return -1;
#else
    if (!m1_valid(m1_up, n)) return -1;
#endif
    /* Before touching the instrument graph, make sure every referenced or
     * parked track exists. Assignments explicitly stamp their physical keys. */
    unsigned keys = 0, rec = eng_records_at(m1_up, n);
    for (unsigned m = 0; m < eng_nmod(m1_up); m++, rec += eng_rec_size(m1_up, rec)) {
        if ((m1_up[rec] & 127u) != T_STEPS) continue;
        unsigned k = eng_track_key(m1_up, n, m);
        if (k < MT_KEYS) keys |= 1u << k;
        else if (!keys) keys = 1; /* untouched factory wrapper */
    }
    for (unsigned k = 0; k < MT_KEYS; k++)
        if (rd32(c + 12 + 16 * k) && !(keys & (1u << k))) return -1;
    for (unsigned i = MT_HEADER; i < side; i += MT_EVENT(c[i + 2]))
        if (!(keys & (1u << c[i]))) return -1;
    return (int)n;
}

#ifdef UI_PREVIEW_LIB
static int mt_project_load(unsigned slot)
{
    unsigned len;
    if (!mt_edit_ready() || mt_project_read(slot, sl_buf, &len)) return -1;
    int n = mt_project_decode(slot);
    if (n < 0) return -1;
    const uint8_t *c = sl_buf + 6;
    unsigned side = fc_u16(sl_buf + 4);
    /* The baseline is dead. Protect the sidecar from pattern reads. */
    memcpy(bank_buf, c, side);
    if (m1_cur_len && !host_steps_sync()) return -1;
    if (eng_load(m1_up, n) || eng_wt_short()) {
        if (m1_cur_len) eng_load(m1_cur, m1_cur_len);
        return -1;
    }
    memcpy(m1_cur, m1_up, n);
    m1_cur_len = n;
    pv_gen++;
    m1_pat_load();
    if (mt_companion_restore(bank_buf, side)) return -1;
    m1_edited = 0;
    panel_patch_follow();
    ui_full = 1;
    return 0;
}
#else
/* Only after the decoder has validated the whole graph. A palette switch
 * has already faded out; either caller resumes after the final pattern load.
 * Keep the old patch, slot and companion until the replacement actually fits. */
static int mt_project_apply(unsigned len)
{
    unsigned side = fc_u16(sl_buf + 4);
    memcpy(mt_events, sl_buf + 6, side);
    eng_run = 0;
    __asm__ volatile("" ::: "memory");
    drw_play_t *play = FM1_OPAQUE((drw_play_t *)(void *)(sl_buf + DRW_PLAY_AT));
    uint64_t priv = pl_priv;
    int solo = -1;
    if (patches_up) {
        solo = seq_solo_capture();
        drw_removed = 0;
        drw_capture(play);
    }
    if (m1_engine_load(bank_buf, len) || eng_wt_short()) {
        if (!patches_up || m1_engine_load(m1_cur, m1_cur_len)) {
            fallback_boot();
        } else {
            m1_pat_load();
            pl_priv = priv;
            drw_restore(play, 1);
            seq_solo_restore(solo, -1);
            pages_build();
        }
        return -1;
    }
    m1_set_current(bank_buf, len);
    mt_companion_install(mt_events, side);
    return 0;
}
#endif
