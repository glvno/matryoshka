/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* #1213, part of panel_test.c (its helpers and controls_test.h's): P-lock paging with a step held on a drum grid, the
 * owner's rulings of 2026-11-25. P1: the note's stop (K2 velocity, SELECT chance) stays ALGO's first stop. P2: ALGO, the
 * button that pages a device, pages the device the track plays, and each stop shows that device's real page (its
 * layout, pixel for pixel, its rows at the held step's values), K1..K4 locking its rows on the step. P3: letting go
 * returns to the grid at the steps, row and track it showed, the device page in focus as it was. Every other held-step
 * combination of the controls table (web/src/controls.ts: held-velocity, held-chance-select, held-cond, held-ratchet,
 * held-micro, lock-pages, lock-rows) and the step's own tap, the accent (FX held + a step) and the tie (LFO held + a
 * step) still do exactly what they did, on the note's stop and, where they are not the page's knobs, on a lock page */

static int pk_mod;                                      /* the track the suite edits */
static uint32_t pk_step, pk_key, pk_note;               /* the held step (the second 16), its white key, its row's note */

static uint32_t pk_word(void) { return eng_steps_note((uint32_t)pk_mod, pk_step, pk_note); }
static uint32_t pk_vel(void) { return (pk_word() >> 19) & 127u; }
static uint32_t pk_chance(void) { return (pk_word() >> 26) & 31u; }
static uint32_t pk_time(void)                          /* (no word: ratchet 1, micro 0, as the bar names it) */
{
    uint32_t x = eng_steps_time((uint32_t)pk_mod, pk_step, pk_note);
    return x ? x : 32u << 6;
}
static void pk_hold(void) { ct_key(pk_key, 1); }
static void pk_let_go(void) { ct_key(pk_key, 0); }
/* the track's notes as one number */
static uint32_t pk_notes(void)
{
    const uint32_t *w;
    int i, nn = eng_steps_notes((uint32_t)pk_mod, &w);
    uint32_t h = 0x811c9dc5u;
    for (i = 0; i < nn; i++)
        h = ct_fnv(h, w[i]);
    return ct_fnv(h, (uint32_t)nn);
}

/* the 808 Kit's drum track at 32 steps, its second 16 shown, row 3 picked, a note on the held step */
static int pk_setup(void)
{
    int map;
    if (ct_load("808 KIT"))
        return 0;
    ct_seq(0, 1, 0);
    pk_mod = seq_module();
    map = seq_map();
    if (pk_mod < 0 || map < 0)
        return 0;
    tap(BTN_OCT_UP);
    enc(0, 3);
    later(1500);
    pk_step = 16u + (uint32_t)CT_STEP;
    pk_key = ct_white(CT_STEP);
    pk_note = seq_grid_note(map, seq_row);
    if (!eng_steps_note((uint32_t)pk_mod, pk_step, pk_note))
        eng_steps_toggle((uint32_t)pk_mod, pk_step, pk_note, STEP_VEL);
    seq_sync(pk_mod);
    ui_dirty = 2;
    later(200);
    return seq_pg == 1u && seq_row == 3u;
}

/* the first row of page pg a lock can take, -1 none */
static int pk_lock_row(const ppage_t *pg)
{
    uint32_t k;
    int32_t v;
    for (k = 0; k < pg->nrows; k++)
        if (pages_lock_turn(pg, k, 0, 1, 0, &v) >= 0)
            return (int)k;
    return -1;
}

static void plock_suite(void)
{
    uint16_t l[PG_PAGES];
    uint32_t n, dev0, pg0, trk0, row0, spg0, locks0, d, g;
    static uint16_t lv_fb[240 * 240];
    printf("p-lock paging (#1213)\n");
    if (!pk_setup()) {
        check("p-lock paging: the 808 Kit's drum grid at its second 16 steps, row 3", 0);
        return;
    }
    n = seq_lock_pages(l, PG_PAGES);
    check("the drum track drives a device with pages to lock", n >= 2u);
    if (n < 2u)
        return;
    trk0 = seq_trk;
    row0 = seq_row;
    spg0 = seq_pg;
    pages_ensure();
    dev0 = pg_cur_dev;
    pg0 = pg_cur_page;

    /* P1: the hold starts on the note's stop, the grid; its combinations as before */
    pk_hold();
    check("P1: a step held: the note's stop, the grid shown with the held hint", seq_held == (int)pk_step && seq_lpg == 0u
          && !seq_lv && page == PAGE_SEQ && !dev_like() && !strcmp(seq_grid_text[2], HINT_HELD_DRUM));
    {
        uint32_t v = pk_vel(), c = pk_chance(), t = pk_time();
        int cond = eng_steps_cond((uint32_t)pk_mod, pk_step, pk_note);
        enc(3, 1);
        check("  held step + K2 (held-velocity): its velocity, one up", pk_vel() == v + 1u && !seq_lv);
        enc(0, -1);
        check("  held step + SELECT (held-chance-select): its chance", pk_chance() != c && seq_row == row0 && !seq_lv);
        enc(0, 1);
        enc(5, 1);
        check("  held step + K4 (held-cond): its trig condition", eng_steps_cond((uint32_t)pk_mod, pk_step, pk_note) != cond && !seq_lv);
        enc(5, -1);
        enc(6, 1);
        check("  held step + PRESET (held-ratchet, D-833): its ratchet X2, the pattern as it was",
              ENG_TIME_RATCHET(pk_time()) == ENG_TIME_RATCHET(t) + 1u && eng_pattern() == 0 && !seq_lv);
        enc(6, -1);
        tap(BTN_OCT_UP);
        check("  held step + OCT+ (held-micro, D-833): its micro timing +1/24, the steps shown as they were",
              ENG_TIME_MICRO(pk_time()) == ENG_TIME_MICRO(t) + 1 && seq_pg == spg0 && octave == 0 && !seq_lv);
        tap(BTN_OCT_DOWN);
        check("  held step + OCT-: back, the steps shown as they were", ENG_TIME_MICRO(pk_time()) == ENG_TIME_MICRO(t) && seq_pg == spg0);
    }

    /* P2: ALGO, the device's page button, to its first page: the real page, the focus moved there */
    enc(1, 1);
    later(1500);                                        /* (LOCK name's message over: the header back) */
    {
        const ppage_t *pg = seq_lock_page();
        bar_t b;
        int k;
        int32_t normal, lv;
        check("P2: held step + ALGO (lock-pages): its first lock page, after the note's stop", seq_lpg == 1u && pg == &pg_page[l[0]]);
        check("  the SEQ page shows that device page: its header and footer, the focus on it", page == PAGE_SEQ && seq_lv && dev_like()
              && pg_plain && pages_now() == pg && seq_held == (int)pk_step);
        pages_row(pg, 0, &b);
        check("  its first row on screen as the device page draws it", b.used && ct_shows(b.name));
        k = pk_lock_row(pg);
        check("  a row a lock can take", k >= 0);
        if (k < 0)
            return;
        normal = eng_get_param(pg->mod[k], pg->par[k]);
        locks0 = (uint32_t)eng_locks_count();
        enc(2u + (uint32_t)k, 1);
        check("  K on that row (lock-rows): locked on the held step, the row's normal value as it was",
              (uint32_t)eng_locks_count() == locks0 + 1u
              && eng_lock_get((uint32_t)pk_mod, seq_lock_pat(pk_mod), pk_step, pg->mod[k], pg->par[k], &lv) && lv != normal
              && eng_get_param(pg->mod[k], pg->par[k]) == normal);
        later(1500);
        {
            char num[16], unit[8];
            uint32_t base, live;
            int32_t v = 0;
            pages_row(pg, (uint32_t)k, &b);
            row_show(pg, (uint32_t)k, num, unit, BAR_W, &base, &live);
            check("  its bar shows the lock's value, drawn on the page", seq_lock_value(pg->mod[k], pg->par[k], &v) && v == lv
                  && !strcmp(b.num, num) && ct_shows(b.num));
        }
        {                                               /* the held step's other combinations on a lock page */
            uint32_t c = pk_chance(), t = pk_time();
            enc(0, -1);
            check("  on the lock page SELECT is still its chance", pk_chance() != c && seq_lv);
            enc(0, 1);
            enc(6, 1);
            check("  PRESET still its ratchet", ENG_TIME_RATCHET(pk_time()) == ENG_TIME_RATCHET(t) + 1u && seq_lv);
            enc(6, -1);
            tap(BTN_OCT_UP);
            check("  OCT+ still its micro timing, the view stays", ENG_TIME_MICRO(pk_time()) == ENG_TIME_MICRO(t) + 1 && seq_pg == spg0 && seq_lv);
            tap(BTN_OCT_DOWN);
        }
        enc(1, 1);
        later(1500);
        for (d = 0; d + 1u < pg_ndev && (uint32_t)l[1] >= (uint32_t)pg_dev[d].pg0 + pg_dev[d].npg; d++)
            ;
        g = (uint32_t)l[1] - pg_dev[d].pg0;
        check("  ALGO again: the next page, shown and in focus", seq_lpg == 2u && seq_lv && pages_now() == &pg_page[l[1]]
              && pg_cur_dev == d && pg_cur_page == g);
        enc(1, -1);
        enc(1, -1);
        later(1500);
        check("  ALGO back to the note's stop: the grid again, the focus as it was", seq_lpg == 0u && !seq_lv && !dev_like()
              && seq_grid_ok && pg_cur_dev == dev0 && pg_cur_page == pg0 && seq_held == (int)pk_step);
        {
            uint32_t v = pk_vel();
            enc(3, 1);
            check("  there K2 is the velocity again, not a lock", pk_vel() == v + 1u && (uint32_t)eng_locks_count() == locks0 + 1u);
        }
        enc(3, -1);
        enc(1, 1);
        later(1500);
    }

    /* P3: let go on a lock page: the grid as it was */
    {
        uint32_t w = pk_word();
        pk_let_go();
        later(200);
        check("P3: let go on a lock page: the SEQ grid, drawn whole", page == PAGE_SEQ && seq_held < 0 && !seq_lv && !dev_like()
              && seq_grid_ok && !strcmp(seq_grid_text[2], HINT_DRUM_LONG));
        check("  at the same steps, row and track", seq_pg == spg0 && seq_row == row0 && seq_trk == trk0);
        check("  the device page in focus as before the hold", pg_cur_dev == dev0 && pg_cur_page == pg0);
        check("  the step not switched by the release (it was used), its lock kept", pk_word() == w
              && (uint32_t)eng_locks_count() == locks0 + 1u && eng_locks_step((uint32_t)pk_mod, seq_lock_pat(pk_mod), pk_step));
    }
    {
        uint32_t w = pk_word();
        pk_hold();
        check("  the next hold starts on the note's stop (P1), the grid", seq_lpg == 0u && !seq_lv && seq_held == (int)pk_step);
        pk_let_go();
        check("  let go with nothing turned (a tap): the step switched off as ever", !pk_word() && w);
        pk_hold();
        pk_let_go();
        check("  tapped again: on again", pk_word() != 0u);
    }
    {
        uint32_t acc = pk_vel();
        ct_down(BTN_ACC);
        pk_hold();
        pk_let_go();
        ct_up(BTN_ACC);
        check("FX held + the step (accent): its accent switched, no lock view", pk_vel() != acc && !seq_lv && seq_held < 0);
        ct_down(BTN_ACC);
        pk_hold();
        pk_let_go();
        ct_up(BTN_ACC);
    }
    {
        uint32_t sum = pk_notes();
        ct_down(BTN_LFO);
        pk_hold();
        pk_let_go();
        ct_up(BTN_LFO);
        check("LFO held + the step (tie): the notes changed, no held step, no lock view", seq_held < 0 && !seq_lv && pk_notes() != sum);
        ct_down(BTN_LFO);
        pk_hold();
        pk_let_go();
        ct_up(BTN_LFO);
    }

    /* P2's "exactly like": the lock view of a step without locks is the device page drawn on its own, pixel for pixel */
    {
        const ppage_t *pg;
        uint32_t k, same = 1, at;
        pk_step = 16u + (uint32_t)CT_STEP + 1u;     /* (a step with no locks) */
        pk_key = ct_white(CT_STEP + 1);
        pk_hold();
        enc(1, 1);
        later(1500);
        pg = seq_lock_page();
        memcpy(lv_fb, fb, sizeof lv_fb);
        at = (uint32_t)(pg - pg_page);
        pk_let_go();
        later(200);
        for (d = 0; d + 1u < pg_ndev && at >= (uint32_t)pg_dev[d].pg0 + pg_dev[d].npg; d++)
            ;
        page_show(0);
        (void)pages_focus(d, at - pg_dev[d].pg0);
        ui_full = 1;
        later(1500);
        later(3000);                                    /* (page 0's own message over, its header back) */
        for (k = 0; k < 240u * 240u; k++)
            same &= lv_fb[k] == fb[k];
        check("  the lock view of a step without locks is that device page as page 0 draws it, pixel for pixel", pg && same);
        page_show(PAGE_SEQ);
    }
    ct_reset();
}

/* #519 Q2, #2131: the live knob is heard until it rests. Only turns make motion points. Erasing still visits each step. */
static int lr_mod;
static const ppage_t *lr_pg;
/* the engine on until the track's step changes (at most n blocks): the new step */
static int lr_next_step(uint32_t n)
{
    int was = eng_steps_pos((uint32_t)lr_mod), pos = was;
    while (n-- && pos == was) {
        blocks(1);
        pos = eng_steps_pos((uint32_t)lr_mod);
    }
    return pos;
}
static int lr_lock(int pos, int32_t *v) { return eng_lock_get((uint32_t)lr_mod, seq_lock_pat(lr_mod), (uint32_t)pos, lr_pg->mod[0], lr_pg->par[0], v); }
static uint32_t lr_tick(void) { return 8u * (uint32_t)eng_steps_pos(lr_mod) + eng_motion_phase(lr_mod); }
static int lr_point(uint32_t tick, int32_t *v)
{
    return eng_lock_get(lr_mod, seq_lock_pat(lr_mod), ENG_MOTION | (tick >> 3), lr_pg->mod[0], lr_pg->par[0] | ((tick & 7u) << 5), v);
}

/* Feed the same recorder as the panel precise turns on the eighth grid, independent of the tempo and encoder acceleration. */
static void lr_shape(uint32_t p)
{
    lrec_t *s = &seq_lrec[0];
    uint32_t m = lr_pg->mod[0], j = lr_pg->par[0], t = lr_tick(), len = (uint32_t)eng_steps_len(lr_mod) * 8u;
    const def_t *d = &DEFS[eng_type(m)];
    int32_t v = 0, x, step = (int32_t)(((int64_t)DEF_TOP(d, j) - def_pmin(d, j)) / 512);
    int ok;
    eng_locks_clear(p);
    enc(2, 1);
    ok = lr_point(t, &v) == 1 && step > 0;
    if ((int64_t)v + 256 * (int64_t)step > DEF_TOP(d, j))
        step = -step;
    for (uint32_t i = 1; i <= 63u; i++)
        ok &= seq_lrec_write(s, (t + i) % len, v + (int32_t)i * step);
    check("  a straight sweep of 64 turns fits in two points, joined only forward",
          ok && eng_locks_count() == 2 && lr_point(t, &x) == 2 && x == v
          && lr_point((t + 63u) % len, &x) == 1 && x == v + 63 * step);
    check("  replacing the last eighth with a reversal restores the peak that was simplified out",
          seq_lrec_write(s, (t + 63u) % len, v + 61 * step) && eng_locks_count() == 3
          && lr_point((t + 62u) % len, &x) == 2 && x == v + 62 * step
          && lr_point((t + 63u) % len, &x) == 1 && x == v + 61 * step);
    check("  a jump holds right up to its destination instead of ramping across the gap",
          seq_lrec_write(s, (t + 69u) % len, v + 200 * step) && lr_point((t + 63u) % len, &x) == 1
          && !lr_point((t + 68u) % len, &x) && eng_locks_count() == 4
          && lr_point((t + 69u) % len, &x) == 1 && x == v + 200 * step);
    later(LREC_MS + 1u);
    eng_locks_clear(p);

    /* A manual lock and a point can share a step. Leave room for the start but not its destination. */
    for (uint32_t i = 0; i < ENG_PAT_LOCKS - 1u; i++)
        (void)eng_lock_set(lr_mod, p, i, m, j, 0, v, 1);
    enc(2, 1);
    ok = lr_point(t, &x) == 1;
    int32_t far = (int64_t)x - def_pmin(d, j) > (int64_t)DEF_TOP(d, j) - x ? def_pmin(d, j) : DEF_TOP(d, j);
    check("  a refused jump leaves no stray hold or outgoing link and keeps the manual lock",
          ok && !seq_lrec_write(s, (t + 4u) % len, far) && eng_locks_count() == ENG_PAT_LOCKS
          && lr_point(t, &v) == 1 && v == x && !lr_point((t + 3u) % len, &v) && lr_lock(0, &v));
    later(LREC_MS + 1u);
    eng_locks_clear(p);
}
/* Punch into a rising line. At REC off the old slope resumes at the next eighth, not at the next stored point.
 * With REC left on, it must instead stay out of the way all the way to the loop boundary. */
static void lr_overdub(uint32_t p)
{
    uint32_t m = lr_pg->mod[0], j = lr_pg->par[0], t, pass = eng_motion_pass(lr_mod);
    int32_t v, held, base = eng_get_param(m, j);
    uint32_t before = host_locks_told;
    lrec_t *s = &seq_lrec[0];
    (void)eng_lock_set(lr_mod, p, ENG_MOTION | ENG_JOIN, m, j, 0, base, 1);
    (void)eng_lock_set(lr_mod, p, ENG_MOTION | 12u, m, j, 0, base + 96, 1);
    blocks(1);
    t = lr_tick();
    enc(2, 1);
    held = s->v;
    later(LREC_MS + 1u);
    lr_next_step(200);
    blocks(1);
    loop();
    check("  a slow turn replaces a ramp without changing the portion before it",
          lr_point(t - 1u, &v) == 1 && v == base + (int32_t)t - 1
          && eng_motion_get(lr_mod, m, j, &v) && v == held);
    uint32_t resume = lr_tick() + 1u;
    tap(BTN_REC);
    check("  REC off: the original ramp comes back just after the playhead, and syncs",
          !seq_rec && lr_point(resume, &v) == 2 && v == base + (int32_t)resume && host_locks_told >= before + 2u);
    tap(BTN_REC);
    blocks(1);
    enc(2, 1);
    held = s->v;
    later(LREC_MS + 1u);
    int ok = 1;
    for (int k = 0; k <= eng_steps_len(lr_mod) && pass == eng_motion_pass(lr_mod); k++) {
        lr_next_step(200);
        loop();
        if (pass == eng_motion_pass(lr_mod))
            ok &= eng_motion_get(lr_mod, m, j, &v) && v == held;
    }
    blocks(1);
    check("  a hands-off overdub holds to loop end, removes the old tail, then replays from the start",
          ok && pass != eng_motion_pass(lr_mod) && !lr_point(96u, &v)
          && eng_motion_get(lr_mod, m, j, &v) && v == base && eng_get_param(m, j) == base);
    eng_locks_clear(p);
}
static void lrec_feedback_suite(void)
{
    cfg.layout = 1;
    if (!ct_enter(HS_DEVICE, 8)) {
        check("MODERN: kit starts a take for the erase feedback", 0);
        cfg.layout = 0;
        return;
    }
    lr_pg = pages_now();
    lr_mod = seq_module();
    uint32_t m = lr_pg->mod[0], j = lr_pg->par[0], p = (uint32_t)eng_locks_pattern(lr_mod);
    int32_t base = eng_get_param(m, j), v;
    eng_set_param(lr_mod, STEPS_P_LEN, 64 << 16);
    blocks(1);
    uint32_t pos = (uint32_t)eng_steps_pos(lr_mod), next = (pos + 1u) % 64u;
    (void)eng_lock_set(lr_mod, p, next, m, j, 0, base, 1);
    (void)eng_lock_set(lr_mod, p, ENG_MOTION | next, m, j, 0, base, 1);
    ct_down(BTN_HOME);
    ct_down(BTN_LFO);
    enc(2, 1);
    check("MODERN: HOME re-held on the recording device points to LFO alone, never changes the row",
          on_screen("HOLD LFO ALONE") && eng_get_param(m, j) == base && eng_locks_count() == 2);
    ct_up(BTN_LFO);
    ct_up(BTN_HOME);
    ct_down(BTN_LFO);
    check("  LFO alone warns on the device before a turn", on_screen("ERASE?") && eng_locks_count() == 2);
    enc(2, 1);
    check("  turn on an empty step: still hold through the loop", on_screen("1/64") && on_screen("HOLD LFO"));
    held_snap("erase-start");
    ct_up(BTN_LFO);
    lr_next_step(200);
    loop();
    check("  early release reports no change and leaves the next step intact",
          on_screen("1/64") && on_screen("NO CHANGE") && lr_lock(next, &v) && lr_point(next * 8u, &v));
    ct_down(BTN_LFO);
    enc(2, 1);
    later(LREC_MS + 1u);
    enc(2, -1);
    lr_next_step(200);
    loop();
    ct_up(BTN_LFO);
    check("  a second click does not lose the first step's lock and motion receipt",
          on_screen("2/64") && on_screen("CUT LOCKS+MOTION") && !eng_locks_count());
    held_snap("erase-cut");
    tap(BTN_SEQ);
    ct_down(BTN_HOME);
    ct_down(BTN_LFO);
    (void)eng_lock_set(lr_mod, p, 63, m, j, 0, base, 1);
    enc(2, 1);
    for (int i = 0; i < 65; i++) {
        lr_next_step(200);
        loop();
    }
    check("  under HOME the hold reaches 64 distinct steps and stays there past wrap",
          on_screen("64/64") && on_screen("HOLD LFO") && !eng_locks_count());
    held_snap("erase-loop");
    ct_up(BTN_HOME);
    check("  HOME up reports only the manual locks removed, on the grid",
          !home_view() && on_screen("64/64") && on_screen("CUT LOCKS") && !on_screen("MOTION"));
    ct_up(BTN_LFO);
    ct_reset();
    cfg.layout = 0;
}
static void motion_remove_suite(void)
{
    if (ct_load("808 KIT")) return;
    ct_seq(0, 0, 0);
    uint32_t mod = seq_module(), m = 0, j = 0;
    while (m < E.nmod && (!lock_ok(m, 0) || !lock_ok(m, 1))) m++;
    check("motion removal has two parameter targets", m < E.nmod);
    if (m == E.nmod) return;
    int32_t a = eng_get_param(m, j), b = eng_get_param(m, j + 1u), v;
    for (uint32_t mode = 0; mode < 3; mode++) {
        eng_locks_clear(0);
        eng_lock_set(mod, 0, ENG_MOTION, m, j, 0, a, 1);
        eng_lock_set(mod, 0, ENG_MOTION, m, j + 1u, 0, b, 1);
        if (mode == 0)
            seq_unlock(mod, 0, 0, m, j);
        else
            eng_motion_clear(mod, 0, m, j, mode == 1 ? 0 : 8, mode == 1 ? 128 : 4, 0);
        check("erase and rollback remove only the requested parameter, including a wrapped span",
              !eng_lock_get(mod, 0, ENG_MOTION, m, j, &v)
              && eng_lock_get(mod, 0, ENG_MOTION, m, j + 1u, &v) && v == b && eng_locks_count() == 1);
    }
    eng_locks_clear(0);
    eng_lock_set(mod, 0, ENG_MOTION, m, j, 0, a, 1);
    eng_lock_set(mod, 0, ENG_MOTION | 2u, m, j, 0, a, 1);
    eng_lock_set(mod, 0, ENG_MOTION | 2u, m, j + 1u, 0, b, 1);
    eng_motion_latch(mod, 0, m, j, 0);
    eng_motion_splice(mod, 0, m, j, 24);
    eng_motion_finish(mod, 0);
    check("trim retains its recording anchor and the neighboring parameter",
          eng_lock_get(mod, 0, ENG_MOTION, m, j, &v) && v == a
          && !eng_lock_get(mod, 0, ENG_MOTION | 2u, m, j, &v)
          && eng_lock_get(mod, 0, ENG_MOTION | 2u, m, j + 1u, &v) && v == b);
    ct_reset();
}

static void lrec_suite(void)
{
    uint16_t l[PG_PAGES];
    uint32_t n, q, d, s, before, tick, tick2, told, m, j;
    int32_t normal, v = 0, w, x;
    int pos, pos2, p, len;
    const uint32_t *ws;
    printf("live P-lock recording (#519 Q2)\n");
    lr_pg = 0;
    if (ct_load("808 KIT"))
        return;
    ct_seq(0, 0, 0);
    lr_mod = seq_module();
    n = seq_lock_pages(l, PG_PAGES);
    for (q = 0; q < n && !lr_pg; q++)
        if (pages_lock_turn(&pg_page[l[q]], 0, 0, 1, 0, &x) >= 0 && pages_lock_turn(&pg_page[l[q]], 0, eng_get_param(pg_page[l[q]].mod[0], pg_page[l[q]].par[0]), 1, 0, &x) >= 0
            && x != eng_get_param(pg_page[l[q]].mod[0], pg_page[l[q]].par[0])
            && !eng_motion_stepped(pg_page[l[q]].mod[0], pg_page[l[q]].par[0])
            && !pages_lock_turn(&pg_page[l[q]], 0, x, 1, 0, &w) && w != x)
            lr_pg = &pg_page[l[q]];
    check("the 808 Kit's drums drive a page whose K1 locks (one click up moves it)", lr_mod >= 0 && lr_pg);
    if (lr_mod < 0 || !lr_pg)
        return;
    for (d = 0; d + 1u < pg_ndev && (uint32_t)(lr_pg - pg_page) >= (uint32_t)pg_dev[d].pg0 + pg_dev[d].npg; d++)
        ;
    page_show(0);
    (void)pages_focus(d, (uint32_t)(lr_pg - pg_page) - pg_dev[d].pg0);
    later(500);
    m = lr_pg->mod[0];
    j = lr_pg->par[0];
    normal = eng_get_param(m, j);
    check("REC off: no live recording on the device page", !hc_live_rec());
    tap(BTN_PLAY);
    tap(BTN_REC);
    blocks(40);
    later(100);
    check("PLAY, REC: the device page of the armed drums records (live_rec)", seq_rec && hc_live_rec() && page == 0u);
    before = (uint32_t)eng_locks_count();
    told = host_locks_told;
    pos = eng_steps_pos((uint32_t)lr_mod);
    tick = lr_tick();
    enc(2, 1);
    check("K1: a point in the eighth playing, a click from normal, no manual lock or change to normal",
          (uint32_t)eng_locks_count() == before + 1u && lr_point(tick, &v) == 1 && v != normal
          && !lr_lock(pos, &x) && eng_get_param(m, j) == normal && !strncmp(msg_text, "LOCK ", 5));
    pos2 = lr_next_step(200);
    eng_note_on(36, ENG_ONE, 1);
    blocks(1);
    eng_note_off(36, 1);
    loop();
    check("  a step boundary and an incoming note cannot pull back the live knob or add a point",
          pos2 != pos && eng_motion_get(lr_mod, m, j, &x) && x == v && (uint32_t)eng_locks_count() == before + 1u);
    p = eng_locks_pattern((uint32_t)lr_mod);
    (void)eng_lock_set(lr_mod, p, pos2, m, j, 0, normal, 1);
    tick2 = lr_tick();
    enc(2, 1);
    check("  the next turn joins the first to the new point, leaving a manual lock on the same step intact",
          lr_point(tick2, &w) == 1 && w != v && lr_point(tick, &x) == 2 && x == v
          && lr_lock(pos2, &x) && x == normal && (uint32_t)eng_locks_count() == before + 3u);
    blocks(1);
    check("  while turning, hear the knob even on the manually locked step", eng_motion_get(lr_mod, m, j, &x) && x == w);
    later(LREC_MS + 10u);
    blocks(1);
    check("  after idle the manual value plays again and the editor received one completed sweep",
          eng_motion_get(lr_mod, m, j, &x) && x == normal && host_locks_told == told + 1u);
    pos = lr_next_step(200);
    loop();
    check("  after a pause and a manual exception, the last turn holds without extra points",
          pos != pos2 && eng_motion_get(lr_mod, m, j, &x) && x == w
          && !lr_lock(pos, &x) && (uint32_t)eng_locks_count() == before + 3u);
    lr_shape((uint32_t)p);
    lr_overdub((uint32_t)p);

    /* A full pattern: another row of the track's pages on 64 steps. */
    {
        const ppage_t *o = 0;
        uint32_t r = 0, kk;
        int32_t y = 0;
        for (q = 0; q < n && !o; q++)
            for (kk = 0; kk < pg_page[l[q]].nrows && !o; kk++)
                if ((pg_page[l[q]].mod[kk] != lr_pg->mod[0] || pg_page[l[q]].par[kk] != lr_pg->par[0])
                    && pages_lock_turn(&pg_page[l[q]], kk, 0, 1, 0, &x) >= 0) {
                    o = &pg_page[l[q]];
                    r = kk;
                }
        if (o) {
            (void)pages_lock_turn(o, r, eng_get_param(o->mod[r], o->par[r]), 1, 0, &y);
            for (s = 0; s < ENG_PAT_LOCKS; s++)
                (void)eng_lock_set((uint32_t)lr_mod, (uint32_t)p, s, o->mod[r], o->par[r], 0, y, 1);
        }
        check("  (a pattern of 64 locks on another row)", o && eng_locks_step((uint32_t)lr_mod, (uint32_t)p, 63u) == 1);
    }
    later(LREC_MS + 10u);
    before = (uint32_t)eng_locks_count();
    pos = eng_steps_pos((uint32_t)lr_mod);
    enc(2, 1);
    check("a full pattern: K1 refused, NO ROOM FOR MORE LOCKS, nothing changed", (uint32_t)eng_locks_count() == before
          && !lr_lock(pos, &x) && !lr_point(lr_tick(), &x) && !eng_motion_get(lr_mod, m, j, &x)
          && !strcmp(msg_text, "NO ROOM FOR MORE LOCKS") && eng_get_param(m, j) == normal);
    eng_locks_clear((uint32_t)p);

    for (s = 0; s < 16u; s++)                           /* the erase: K1's row locked on every step */
        (void)eng_lock_set((uint32_t)lr_mod, (uint32_t)p, s, lr_pg->mod[0], lr_pg->par[0], 0, v, 1);
    later(LREC_MS + 10u);
    pos = eng_steps_pos((uint32_t)lr_mod);
    len = eng_steps_len(lr_mod);
    tick = (uint32_t)((pos + len - 1) % len) * 8u;
    tick2 = (uint32_t)((pos + 2) % len) * 8u;
    (void)eng_lock_set(lr_mod, p, ENG_MOTION | ENG_JOIN | (tick >> 3), m, j, 0, v, 1);
    (void)eng_lock_set(lr_mod, p, ENG_MOTION | ENG_JOIN | (uint32_t)pos, m, j | (5u << 5), 0, v, 1);
    (void)eng_lock_set(lr_mod, p, ENG_MOTION | (tick2 >> 3), m, j, 0, v, 1);
    before = (uint32_t)eng_locks_count();
    ct_down(BTN_SEQ);
    enc(2, 1);
    pos2 = lr_next_step(200);
    loop();
    ct_up(BTN_SEQ);
    later(50);
    check("SEQ held + K1: the row's lock erased on the step playing and the next one it reached, ERASE ... LOCKS",
          before == 19u && !lr_lock(pos, &x) && !lr_lock(pos2, &x) && (uint32_t)eng_locks_count() == before - 3u && strstr(msg_text, "LOCKS"));
    check("  erase removes the point inside the step and cuts the incoming curve, keeping the next untouched point",
          !lr_point((uint32_t)pos * 8u + 5u, &x) && lr_point(tick, &x) == 1 && lr_point(tick2, &x) == 1);
    check("  SEQ's release opened no SEQ page; the normal value as it was", page == 0u && eng_get_param(lr_pg->mod[0], lr_pg->par[0]) == normal);

    len = eng_steps_len((uint32_t)lr_mod);              /* the notes' erase (#1900, D-1564): a note on every step */
    for (s = 0; s < (uint32_t)len; s++)
        eng_steps_set((uint32_t)lr_mod, s, 1u);
    ct_down(BTN_SEQ);
    ct_down(BTN_LFO);
    check("SEQ held + LFO while REC records: ERASE NOTES, the step playing empty at once", seq_erase && !strcmp(msg_text, "ERASE NOTES")
          && eng_steps_get((uint32_t)lr_mod, (uint32_t)eng_steps_pos((uint32_t)lr_mod)) == 0);
    ct_up(BTN_SEQ);
    for (s = 0; s < (uint32_t)len + 1u; s++) {
        (void)lr_next_step(200);
        loop();
    }
    check("  SEQ let go, LFO still down: a pass later every step is empty, the page stays", eng_steps_notes((uint32_t)lr_mod, &ws) == 0
          && page == 0u && seq_rec);
    ct_up(BTN_LFO);
    for (s = 0; s < (uint32_t)len; s++)
        eng_steps_set((uint32_t)lr_mod, s, 1u);
    for (s = 0; s < (uint32_t)len + 1u; s++) {
        (void)lr_next_step(200);
        loop();
    }
    check("  LFO let go: the erase ends, a pass later the notes put since are all there", !seq_erase
          && eng_steps_notes((uint32_t)lr_mod, &ws) == len);

    later(LREC_MS + 10u);
    eng_locks_clear(p);
    enc(2, 1);
    check("  a fresh turn is monitored", eng_motion_get(lr_mod, m, j, &v) && v != normal);
    pos = eng_steps_pos((uint32_t)lr_mod);
    (void)eng_lock_set(lr_mod, p, pos, m, j, 0, normal, 1);
    tap(BTN_REC);
    blocks(1);
    check("  ending the take immediately lets the manual lock through", eng_motion_get(lr_mod, m, j, &x) && x == normal);
    pos2 = lr_next_step(200);
    check("  the recorded value plays again after the manual lock", pos2 > pos && eng_motion_get(lr_mod, m, j, &x) && x == v);
    before = (uint32_t)eng_locks_count();
    enc(2, 1);
    check("REC off: K1 moves the row as ever, no lock", !seq_rec && !hc_live_rec() && (uint32_t)eng_locks_count() == before
          && eng_get_param(lr_pg->mod[0], lr_pg->par[0]) != normal);
    ct_reset();
    lrec_feedback_suite();
    motion_remove_suite();
}
