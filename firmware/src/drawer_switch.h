/* SPDX-License-Identifier: GPL-3.0-only */
/* main.c: unlike a palette switch this keeps the same tracks. Arms can
 * change during the fade. Save which devices go and which of the first
 * 254 survivors moved high; both banks preserve their relative order. */
static uint32_t drw_len ENG_POOL;
static uint32_t drw_removed ENG_POOL, drw_high[8] ENG_POOL;
static void drw_switch(uint32_t len)
{
    int32_t bar = eng_run ? eng_next_bar(PAL_LEAD_SAMPLES) : -1;
    drw_removed = 0;
    for (unsigned d = 0; d < DRW_DEVS; d++)
        if (drw_dm[d] == 255u) drw_removed |= 1u << d;
    memset(drw_high, 0, sizeof drw_high);
    for (unsigned m = 0, j = 0; m < E.nmod; m++)
        if (drw_mm[m] != DRW_GONE) {
            if (j < ENG_NMOD8_MAX && drw_mm[m] >= ENG_NMOD8_MAX) drw_high[j / 32u] |= 1u << (j & 31u);
            j++;
        }
    drw_len = len;
    if (eng_run || pal_fade_st)
        pal_fade_arm(bar);                          /* (armed already: the earlier bar line stays) */
}
/* the waiting rebuild dropped: the old patch comes back up (it was never unloaded) unless a palette switch has the fade */
static void drw_unwait(void)
{
    if (!drw_len)
        return;
    drw_len = 0;
    if (pal_next == PAL_NONE)
        pal_fade_cancel();
}

/* Only while stopped, in one main-loop call. pt_read_at and pt_scan use the start of sl_buf; its word-aligned
 * tail is free even then. No track array on the stack under eng_load or m1_pat_load. */
typedef struct {
    __typeof__(inst_pool[0].s.stp) step;
    uint8_t pat, q, src, qsrc, once, pre, last, nhits;
    int8_t spos, shift, early;
} drw_track_t;
typedef struct {
    drw_track_t track[ENG_MAX_TRACKS];
    hit_t hits[STEPS_HITS];
    eng_mset_t arms, mapped;
    uint32_t seen;
    uint16_t rec;
    uint8_t n, pat, song, rep, ask, hits_pending;
    int8_t cue;
} drw_play_t;
#define DRW_PLAY_AT (sizeof sl_buf - sizeof(drw_play_t))
_Static_assert(DRW_PLAY_AT % 4u == 0 && PT_NAME + PT_MAX + sizeof(drw_maps_t) <= DRW_PLAY_AT
               && 2u * PT_TAB + sizeof(drw_play_t) <= sizeof sl_buf, "drawer playback state fits after pattern store scratch");

static void drw_capture(drw_play_t *s)
{
    s->arms = eng_arm_mask_get();                  /* includes a requested change waiting for key-up */
    eng_mset_t removed = mset_none();
    for (unsigned d = 0; d < DRW_DEVS; d++)
        if (drw_removed & (1u << d)) {
            unsigned end, at = drw_extra_at(m1_cur, m1_cur_len, d, &end);
            unsigned n = drw_ids(m1_cur, at, drw_maps.ids);
            for (unsigned i = 0; i < n; i++) mset_put(&removed, drw_maps.ids[i]);
        }
    s->mapped = mset_none();
    for (unsigned m = 0, j = 0, lo = 0, hi = ENG_NMOD8_MAX; m < E.nmod; m++)
        if (!mset_has(removed, m)) {
            unsigned next = j >= ENG_NMOD8_MAX || (drw_high[j / 32u] >> (j & 31u) & 1u) ? hi++ : lo++;
            if (mset_has(s->arms, m)) mset_put(&s->mapped, next);
            j++;
        }
    s->seen = E.clk_seen;                         /* eng_load samples the input counter, not the last tick consumed */
    s->rec = E.trk_rec;
    s->pat = E.pat_sel;
    s->song = E.song;
    s->rep = song_rep;
    s->ask = sw_ask;
    s->cue = sw_k;
    s->n = E.ntrk;
    s->hits_pending = 0;
    for (uint32_t t = 0; t < s->n; t++) {
        drw_track_t *x = &s->track[t];
        x->step = steps_inst(E.trk_node[t])->s.stp;
        x->pat = E.trk_pat[t];
        x->q = E.trk_q[t];
        x->src = E.trk_src[t];
        x->qsrc = E.trk_qsrc[t];
        x->spos = E.trk_spos[t];
        x->shift = E.trk_shift[t];
        x->once = E.trk_once[t];
        x->pre = E.trk_pre[t];
        x->last = E.trk_last[t];
        x->early = steps_early[t];
        x->nhits = steps_nhits[t];
        s->hits_pending |= x->nhits;
    }
    if (s->hits_pending)
        memcpy(s->hits, steps_hits, sizeof steps_hits);    /* future ratchets, flams and micro-timed notes only */
}

static void drw_restore(const drw_play_t *s, int rollback)
{
    E.clk_seen = s->seen;
    E.trk_rec = s->rec;
    E.pat_sel = s->pat;
    E.song = s->song;
    song_rep = s->rep;
    sw_ask = s->ask;
    sw_k = s->cue;
    for (uint32_t t = 0; t < s->n; t++) {
        const drw_track_t *x = &s->track[t];
        inst_t *it = steps_inst(E.trk_node[t]);
        it->s.stp = x->step;
        it->s.stp.gap = it->s.stp.hit = 0;        /* no sounding notes, live keys or pending panel strike */
        E.trk_pat[t] = x->pat;
        E.trk_q[t] = x->q;
        E.trk_src[t] = x->src;
        E.trk_qsrc[t] = x->qsrc;
        E.trk_spos[t] = x->spos;
        E.trk_shift[t] = x->shift;
        E.trk_once[t] = x->once;
        E.trk_pre[t] = x->pre;
        E.trk_last[t] = x->last;
        steps_early[t] = x->early;
        steps_nhits[t] = x->nhits;
    }
    if (s->hits_pending)
        memcpy(steps_hits, s->hits, sizeof steps_hits);
    eng_arm_mask(rollback ? s->arms : s->mapped);
}

/* The main loop, beside pal_switch_poll. Both the replacement and a rollback must have their linked patterns
 * and runtime state before the first render. A failed rollback must never expose a partially loaded engine. */
static __attribute__((noinline)) void drw_poll(void)
{
    drw_play_t *s;
    uint64_t priv;
    uint32_t len = drw_len;
    int rc, faded;
    if (!len)
        return;
    if (pal_next != PAL_NONE) {
        drw_len = 0;
        return;
    }
    if (!pal_fade_stopped() && (eng_run || pal_fade_st))
        return;
    drw_len = 0;
    faded = pal_fade_stopped();
    __asm__ volatile("" ::: "memory");
    priv = pl_priv;
    s = FM1_OPAQUE((drw_play_t *)(void *)(sl_buf + DRW_PLAY_AT));
    drw_capture(s);
#ifdef MT_CONTROLS
    int solo_row = seq_solo_capture();
#endif
    rc = m1_engine_load(bank_buf, len);
    if (!rc && E.ntrk != s->n) rc = -1;
    if (!rc && eng_wt_short()) rc = -4;
    if (rc) {
        if (m1_engine_load(m1_cur, m1_cur_len) || E.ntrk != s->n) {
            pal_fade_st = PAL_FADE_IDLE;              /* no old patch to fade back in */
            fallback_boot();
            return;
        }
    } else {
        memcpy(m1_cur, bank_buf, len);
        m1_cur_len = len;
    }
    m1_pat_load();
    pl_priv = priv;
    drw_restore(s, rc);
#ifdef MT_CONTROLS
    seq_solo_restore(solo_row, -1);
#endif
    __asm__ volatile("" ::: "memory");
    if (faded)
        pal_fade_resume();
    else
        eng_resume();
    if (rc) {
        ui_msg(rc == -4 ? "AUDIO MEMORY FULL" : MSG_DRAWER_KEPT, 1500);
        return;
    }
    m1_edited = 1;
    drw_commit();
    ui_full = 1;
}
