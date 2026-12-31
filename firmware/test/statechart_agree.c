/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The controls statechart's agreement run (D-1966; web/scripts/controls-chart/agree.ts): the panel core as panel_test.c
 * builds it (its fixtures and helpers: ct_enter), MODERN, from a fixture (`fixture` below: a page of a factory patch),
 * driven through a tree of the model's transitions. Each node of the tree is one event after its parent's (a button pressed or let go, a
 * key, a knob's click, or time to a timer's end); a node's siblings run in forked copies of the process, so every
 * transition the model enumerates runs once from the state the model says it starts in. After each event the FM-1's
 * state is printed, the input layer (page, cards, the held step, the clear's question, the cursor, the lock, the used marks)
 * and what the effects touched (the pattern, locks, mutes, octave, drum bank, arms, parameters, notes out, patch).
 *   statechart_agree TREE SHARD SHARDS FIXTURE   (TREE lines: id parent event dt [look]; output: O id fields..)
 *   statechart_agree - FIXTURE   (stdin: depth id event dt, in depth-first order; restore siblings in memory)
 * The feedback audit (web/scripts/controls-chart/feedback.ts): with AGREE_LOOK=1 a node whose TREE line ends in 1 is
 * also looked at. Two copies of the process run on from the node's parent for 2 s, one with the node's event and one
 * without it, and their LCD and LEDs are compared pass by pass: a V line says when the two first differ (or -1), whether
 * only the LEDs did, where on the LCD the event's own moment differs, whether the settings changed, the notes sent and
 * whether a parameter's value changed. AGREE_SNAP=dir writes both copies' LCD and LEDs for the nodes looked at. */
#define HOST_LED_HOOKS                                  /* (the LEDs as main.c lights them: leds_play .. below) */
#define FB_NO_PIXEL_COUNTS                             /* Replay and feedback read the pixels, never panel_test's send/change counts. */
#define main panel_test_main
#include "panel_test.c"
#undef main
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

/* the LEDs as main.c lights them (wasm/fm1_ui.c's copy, without the page): PLAY red stopped, green breathing running;
 * panel buttons lit while held, GLO and ENV on their pages; HOME and available buttons glow */
static void leds_play(void)
{
    int run = eng_transport_running();
    fm1_led_key(BTN_PLAY, !run);
    host_led_set(fm1_led_breath, BTN_PLAY, run);
}
static void leds_panel(void)
{
    uint32_t b, mask = panel_lights();
    for (b = 0; b < ENG_PANEL_BUTTONS; b++)
        fm1_led_key(PANEL_BTN_ID[b], (int)(mask >> b & 1u) || (b == BTN_GLO_IDX && page == PAGE_MENU) || (b == BTN_ENV_IDX && page == PAGE_ENV));
}
static void leds_avail(void)
{
    int on = cfg.leds != 0;
    uint32_t b, used = panel_used();
    host_led_set(fm1_led_dim, BTN_HOME, on);
    for (b = 0; b < ENG_PANEL_BUTTONS; b++)
        host_led_set(fm1_led_dim, PANEL_BTN_ID[b], on && (used >> b & 1u));
    leds_panel();
}

static uint32_t held_btn, held_keys;
static uint32_t W1, W2, B1;                             /* the keys: steps 3 and 4's white keys, the first black key */
static int mod0 = -1;
static int replacing;
static uint32_t original, source;

static int sb_keep;                                     /* sandbox mode: the editor's LIVE keeps coming (sandbox_live) */

/* one pass of main.c's loop, as dispatch_diff.c's the_loop */
static void pass(uint32_t p, uint32_t rel, const int32_t *turn)
{
    int32_t st[7] = {0};
    if (turn)
        memcpy(st, turn, sizeof st);
    if (sb_keep)
        sb_until = fm1_ms + SB_HOLD_MS;
    panel_status();
    panel_held = held_btn;                              /* (each poll starts from the buttons scanned, as main.c's keys_poll,
                                                         * buttons_poll and knobs_poll do: a locked layer's bit that
                                                         * panel_edges ORs in is not held for the keys or the knobs) */
    panel_keys(held_keys);
    panel_held = held_btn;
    panel_edges(p, rel);
    panel_held = held_btn;
    panel_encoders(st);
    seq_poll();
    panel_draw();
}
static void run_ms(uint32_t ms)
{
    while (ms) {
        uint32_t s = ms > 10u ? 10u : ms;
        fm1_ms += s;
        ms -= s;
        pass(0, 0, 0);
    }
}
/* the chart's names of the controls: buttons by matrix id (dispatch_diff.c's BTN_NAMES), knobs as panel_encoders' st[] */
static const char *const BTN_ID[14] = {"OCT-", "OCT+", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"};
static const char *const KNOB_ID[7] = {"SELECT", "ALGO", "K1", "K2", "K3", "K4", "PRESET"};
static int name_ix(const char *const *names, int n, const char *s)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(names[i], s))
            return i;
    fprintf(stderr, "statechart_agree: no control %s\n", s);
    exit(2);
}
static int btn_of(const char *s) { return name_ix(BTN_ID, 14, s); }
static uint32_t key_of(const char *s) { return s[0] == 'B' ? ct_black(s[1] - '1') : !strcmp(s, "W1") ? W1 : W2; }

static int64_t expected_swap_notes(void);
static int64_t swap_notes = -1;

/* event ev ("press SEQ", "down W1", "turn K2", "after T") after dt ms */
static void apply(const char *ev, uint32_t dt)
{
    char verb[16], what[16];
    int32_t st[7] = {0};
    swap_notes = -1;
    if (sscanf(ev, "%15[^_]_%15s", verb, what) != 2)
        return;
    mlen = 0;
    if (!strcmp(verb, "after")) {
        run_ms(dt);
        fm1_ms += 1u;                                   /* (and a pass, as below) */
        pass(0, 0, 0);
        return;
    }
    if (dt > 1u)
        run_ms(dt - 1u);
    fm1_ms += 1u;
    mlen = 0;
    if (!strcmp(verb, "press") || !strcmp(verb, "release")) {
        uint32_t b = 1u << btn_of(what);
        int press = verb[0] == 'p';
        if (!press && b == (1u << BTN_ENV) && mt_turn_key >= 0 && mt_pending >= -1)
            swap_notes = expected_swap_notes();
        held_btn = press ? held_btn | b : held_btn & ~b;
        pass(press ? b : 0, press ? 0 : b, 0);
    } else if (!strcmp(verb, "down") || !strcmp(verb, "up")) {
        uint32_t k = 1u << key_of(what);
        held_keys = verb[0] == 'd' ? held_keys | k : held_keys & ~k;
        pass(0, 0, 0);
    } else if (!strcmp(verb, "turn")) {
        st[name_ix(KNOB_ID, 7, what)] = 1;
        pass(0, 0, st);
    }
    fm1_ms += 1u;                                       /* one more pass of the loop, nothing new: what a binding of the
                                                         * buttons' table does every pass (erase, a page of keys let go)
                                                         * has run once after the event, as the model's
                                                         * eventless transitions have */
    pass(0, 0, 0);
}

static uint32_t fnv32(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n--)
        h = (h ^ *b++) * 0x01000193u;
    return h;
}
/* Predict the post-swap hash from the live words BEFORE release, not from the rewritten
 * patch. Only the target track's drum pitches move. Preserve every other bit, including
 * the order of simultaneous hits and their condition and timing words. */
static int64_t expected_swap_notes(void)
{
    uint8_t incoming[sizeof sl_buf], pitch[128];
    int retune = 0;
    if (mt_pending >= 0) {
        int len = mt_source(mt_pending, incoming, sizeof incoming);
        if (len <= 0)
            return -1;
        /* The plan reads current-format drum names. Older fixtures must be
         * widened on a copy, without changing the patch under test. */
        uint8_t current[sizeof pv_bin];
        memcpy(current, pv_bin, pv_len);
        mt_plan_t q = { .target = seq_trk, .old = { .p = current, .len = pv_len },
                        .add = { .p = incoming, .len = (unsigned)len } };
        if ((current[1] < ENG_WIDE && eng_raise(current, &q.old.len, sizeof current, ENG_WIDE))
            || (incoming[1] < ENG_WIDE && eng_raise(incoming, &q.add.len, sizeof incoming, ENG_WIDE))
            || mt_plan_build(&q))
            return -1;
        retune = mt_pitches(&q, pitch);
    }
    uint32_t nh = 0x811C9DC5u;
    for (int k = 0; k < eng_steps_count(); k++) {
        const uint32_t *ws;
        int n = eng_steps_notes(eng_steps_module(k), &ws);
        uint32_t h = 0x811C9DC5u;
        if (retune && (unsigned)k == seq_trk) {
            for (int i = 0; i < n; i++) {
                uint32_t w = (ws[i] & ~(127u << 12)) | (uint32_t)pitch[NW_NOTE(ws[i])] << 12;
                h = fnv32(h, &w, sizeof w);
            }
        } else
            h = fnv32(h, ws, (uint32_t)n * sizeof *ws);
        nh = fnv32(nh, &h, sizeof h);
    }
    return nh;
}

static uint32_t pattern_hash(uint32_t pattern)
{
    const uint32_t *notes = 0;
    int count = eng_pattern_notes((uint32_t)mod0, pattern, &notes);
    return count > 0 ? fnv32(0x811C9DC5u, notes, (uint32_t)count * 4u) : 0;
}

/* SEQ + REC twice removes just the selected step's locks, or just the displayed rows of it.
 * Count the records independently of the erase handler. The fixtures have no crossing curves. */
static int target_lock_count(uint32_t mod, uint32_t pat)
{
    if (!seq_lpg)
        return eng_locks_step(mod, pat, (uint32_t)seq_held);
    const ppage_t *p = seq_lock_page();
    if (!p)
        return 0;
    uint8_t locks[7 * ENG_PAT_LOCKS];
    int n = eng_locks_list(mod, pat, locks, sizeof locks), count = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *l = locks + 7 * i;
        if ((l[0] & 63) != seq_held)
            continue;
        for (uint32_t j = 0; j < p->nrows && j < 4; j++)
            if (p->mod[j] == l[1] && p->par[j] == (l[2] & 31)) {
                count++;
                break;
            }
    }
    return count;
}

static void observe(int64_t id)
{
    uint32_t sh = 0x811C9DC5u, sk1, sk2, wipe;
    int sj;
    const uint32_t *ws = 0;
    uint32_t rows[4] = {0}, k, notes = 0, nh = 0x811C9DC5u, mh, ah, ons = 0, track_mutes = 0;
    uint32_t other = 0x811C9DC5u;
    int step = 0, lock, pg, track_pattern = -1, selected_notes = 0, selected_locks = 0;
    int target_locks = 0;
    eng_mset_t am = eng_arm_mask_get();
    pg = page == 0u ? 0 : page == PAGE_SEQ ? 1 : page == PAGE_ENV ? 2 : page == PAGE_SONG ? 3 : page == PAGE_MENU ? 4 : 9;
    if (seq_held < 0)
        step = 0;
    else if (page != PAGE_SEQ)
        step = 8;                                       /* (a step held off its page: stale) */
    else if (hand_on())
        step = seq_held == seq_white(W1) + seq_pg * 16 ? 5 : seq_held == seq_white(W2) + seq_pg * 16 ? 6 : 7;
    else if (seq_held_key == (uint8_t)W1)
        step = seq_held_tap ? 1 : 2;
    else if (seq_held_key == (uint8_t)W2)
        step = seq_held_tap ? 3 : 4;
    else
        step = 7;
    lock = !lay_lock_bit ? 0 : lay_lock_bit == 1u << BTN_SEQ ? 1 : lay_lock_bit == 1u << BTN_ENV ? 2 : lay_lock_bit == 1u << BTN_REC ? 3
        : lay_lock_bit == 1u << BTN_SEL ? 4 : 9;
    /* Hash each track in order, independent of selection. The note words include timing and conditions. */
    for (k = 0; k < (uint32_t)eng_steps_count(); k++) {
        uint32_t mod = (uint32_t)eng_steps_module(k);
        int n = eng_steps_notes(mod, &ws);
        uint32_t h = fnv32(0x811C9DC5u, ws, (uint32_t)n * sizeof *ws);
        notes += (uint32_t)n;
        nh = fnv32(nh, &h, sizeof h);
        if (k == seq_trk) {
            track_pattern = eng_pattern_playing(mod);
            selected_notes = n;
            /* Count this pattern's own locks: clearing an inherited pattern leaves its source intact. */
            selected_locks = eng_locks_list(mod, (uint32_t)track_pattern, 0, 0);
            if (selected_locks && hand_on())
                target_locks = target_lock_count(mod, (uint32_t)track_pattern);
        } else {
            uint8_t locks[7 * ENG_PAT_LOCKS];
            uint32_t p = (uint32_t)eng_pattern_slice(mod);
            int count = eng_locks_list(mod, p, locks, sizeof locks);
            other = fnv32(other, &mod, sizeof mod);
            other = fnv32(other, &p, sizeof p);
            other = fnv32(other, &h, sizeof h);
            other = fnv32(other, locks, 7u * (uint32_t)count);
        }
        if (eng_steps_muted(mod))
            track_mutes |= 1u << k;
    }
    if (mod0 >= 0)
        (void)eng_steps_row_mutes_get((uint32_t)mod0, rows);
    mh = fnv32(0x811C9DC5u, rows, sizeof rows);
    mh = fnv32(mh, &track_mutes, sizeof track_mutes);
    ah = fnv32(0x811C9DC5u, &am, sizeof am);
    for (k = 0; k < (uint32_t)mlen; k++)
        ons += (mlog[k][0] & 0xF0u) == 0x90u;
    for (sj = 0; sj < song_len(); sj++) {              /* (the song shown: its entries) */
        int e = eng_song_get(song_sel, (uint32_t)sj);
        sh = fnv32(sh, &e, sizeof e);
    }
    sk1 = song_pg * 16u + (uint32_t)seq_white(W1);     /* (the entries W1 and W2 stand for on SONG, a verb's OCT aside) */
    sk2 = song_pg * 16u + (uint32_t)seq_white(W2);
    wipe = fnv32(fnv32(0x811C9DC5u, pad_note, sizeof pad_note), &(int[2]){host_updates, host_defaults}, 2 * sizeof(int));   /* (S7's armed rows) */
#define SONG_AT(x) ((x) < 0 ? 0u : (uint32_t)(x) == sk1 ? 1u : (uint32_t)(x) == sk2 ? 2u : (uint32_t)(x) == 1u ? 4u : 3u)
    uint32_t dest = replacing ? pattern_hash(0) : 0;
    /* Read the target independently of song_knob_entry, including the cursor when no key or selection owns it. */
    int target = song_held >= 0 ? song_held : song_hand >= 0 ? song_hand : song_cx;
    int entry = pg == 3 && target < song_len() ? eng_song_get(song_sel, (uint32_t)target) : -1;
    /* A motion point and a manual lock both count towards the total. Observe the manual lock separately. */
    const ppage_t *dev = pg == 0 && seq_rec && mod0 >= 0 ? pages_now() : 0;
    int k1_lock = dev && dev->nrows && eng_lock_get(mod0, seq_lock_pat(mod0), eng_steps_pos(mod0), dev->mod[0], dev->par[0], 0);
    /* Widen once so negative sentinels and unsigned hashes share the same decimal writer. */
    const int64_t fields[] = {
             id, pg,
             help_on == HELP_SHEET ? 1u : help_on == HELP_ASK ? 2u : help_on == HELP_QUICK ? 3u : help_on ? 4u : 0u, (unsigned)sr_on,
             (unsigned)seq_rec, step, (unsigned)(seq_clear_at != 0), (int)sr_k, lock, (unsigned)g1s.verb_pg,
             (unsigned)seq_held_used, (unsigned)rec_held_used, (unsigned)home_turned, (unsigned)env_held_used, (unsigned)(oct_used & 3u),
             (unsigned)notes, (unsigned)nh, (unsigned)eng_locks_count(), (unsigned)mh, (int)octave, (unsigned)drum_bank, (unsigned)ah,
             param_now, ons, presets_stepped, eng_pattern(), (unsigned)(pal_timing | (pal_key != PAL_KEY_NONE && pal_fired) << 1), (unsigned)fm1_ms,
             (unsigned)eng_transport_running(), (unsigned)play_turned, (unsigned)((oct_used & OU_SAVE) != 0), (unsigned)((oct_used & OU_GLO) != 0),
             (unsigned)seq_fill, lay_lock_bit ? (unsigned)bind_btn(lay_lock_bit) : 15u, (unsigned)(glo_t0 & 3u), (unsigned)g1s.lay_pg,
             (unsigned)((oct_used & OU_FX) != 0), (unsigned)seq_trk, (unsigned)((oct_used & OU_LFO) != 0), (unsigned)learn_live(),
             (unsigned)(pg_cur_dev * 64u + pg_cur_page), (unsigned)trail_n,
             SONG_AT(song_held), (unsigned)song_used, SONG_AT(song_hand), (unsigned)(song_del_at != 0), (unsigned)song_rec,
             (unsigned)song_len(), (unsigned)song_row, (unsigned)sh, (unsigned)song_pg,
             (unsigned)song_sel, sk1 < (uint32_t)song_len() ? (unsigned)(eng_song_get(song_sel, sk1) & 63) : 255u,
             sk2 < (uint32_t)song_len() ? (unsigned)(eng_song_get(song_sel, sk2) & 63) : 255u, eng_once_state(), (unsigned)menu_pg,
             menu_armed != MR_COUNT && fm1_ms - (update_arm & ~1u) <= MENU_ARM_MS
             && page == (menu_armed == MR_CLEAR_ALL ? PAGE_ENV : PAGE_MENU) ? (unsigned)menu_armed : 255u, (unsigned)wipe, (unsigned)sb_on,
             (unsigned)pal_saves, (unsigned)pal_requests,
             erase_key < 0 ? 0u : (uint32_t)erase_key == W1 ? 1u : (uint32_t)erase_key == W2 ? 2u : (uint32_t)erase_key == B1 ? 3u : 9u,
             replacing && msg_until && strstr(msg_text, "REPLACE?"), dest == original ? 0 : dest == source ? 1 : 2,
             sr_on ? seq_len(seq_module()) : 0, target, entry, (unsigned)(song_pen | (uint8_t)song_pen_sh << 8), k1_lock,
             !!perf_stage, !!(oct_used & OU_ARP), perf_stage >= 2u, !!(perf_keys & key_sounding),
             perf_stage && perf_target[PF_ARP] != 255u && pal_next == PAL_NONE, eng_steps_count(), track_mutes,
             track_pattern, selected_notes, selected_locks, other, eng_undo_state(), target_locks,
             pages_gen(), mt_turn_key < 0 ? 0 : mt_pending + 2, /* 0 idle, 1 None, 2+ factory slot */
             seq_trk < (unsigned)eng_steps_count() && mt_gen == pages_gen() ? mt_slots[seq_trk] + 2 : 0, swap_notes,
             msg_until && !strcmp(msg_text, "CAN'T SEPARATE TRACK"), mod0 >= 0 && mset_has(am, (uint32_t)mod0)
    };
    /* Build backwards: at most a space, a sign and ten digits per 32-bit field. Keep one write per observation,
     * including in forked children, without parsing a long printf format on every transition. */
    char line[2 + 21 + 12 * (sizeof fields / sizeof fields[0] - 1)];  /* replay ids can exceed 32 bits */
    char *end = line + sizeof line, *p = end;
    *--p = '\n';
    for (size_t i = sizeof fields / sizeof fields[0]; i; i--) {
        int64_t value = fields[i - 1];
        uint64_t n = (uint64_t)(value < 0 ? -value : value);
        do {
            *--p = (char)('0' + n % 10u);
            n /= 10u;
        } while (n);
        if (value < 0)
            *--p = '-';
        *--p = ' ';
    }
    *--p = 'O';
    if (write(1, p, (size_t)(end - p)) != end - p)
        exit(2);
}

/* the feedback audit: what the player sees, the LCD's pixels and the buttons' and keys' LEDs */
static int look_on;
static const char *snap_dir;
static uint16_t *look_fb0;                              /* (shared: the copy without the event's LCD at the event's moment) */
#define LOOK_N 81                                       /* the moments looked at: the event's, every 10 ms to 0.5 s, every 50 ms to 2 s */
static uint32_t look_dt(int j) { return j == 0 ? 0u : j <= 50 ? 10u : 50u; }
static uint64_t led_hash(void)
{
    uint64_t h = 0xCBF29CE484222325ull;
    uint32_t i;
    for (i = 0; i < FM1_NCOL; i++)
        h = (h ^ ((uint64_t)fm1_led[i] | (uint64_t)fm1_led_dim[i] << 8 | (uint64_t)fm1_led_mid[i] << 16
                  | (uint64_t)fm1_led_breath[i] << 24)) * 0x100000001B3ull;
    return h;
}
static uint64_t fb_hash(void)
{
    uint64_t h = 0xCBF29CE484222325ull, w;
    uint32_t i;
    for (i = 0; i < sizeof fb / 8u; i++) {
        memcpy(&w, (const uint8_t *)fb + 8u * i, 8);
        h = (h ^ w) * 0x100000001B3ull;
    }
    return h;
}
static uint32_t par_hash(void)                         /* every module's parameter values (param_now counts sends) */
{
    uint32_t h = 0x811C9DC5u, m, q;
    for (m = 0; m < (uint32_t)eng_nmodules(); m++)
        for (q = 0; q < 64u; q++) {
            int32_t v = eng_get_param(m, q);
            h = fnv32(h, &v, sizeof v);
        }
    return h;
}
static uint32_t set_hash(void)                         /* the settings (ui.c's cfg) and the global tempo */
{
    uint32_t t = eng_tempo_global_get();
    return fnv32(fnv32(0x811C9DC5u, &cfg, sizeof cfg), &t, sizeof t);
}
static void look_snap(int id, const char *who, int ms)
{
    char path[512];
    FILE *f;
    if (!snap_dir)
        return;
    snprintf(path, sizeof path, "%s/%d-%s%d.ppm", snap_dir, id, who, ms);
    snap_to(path);
    snprintf(path, sizeof path, "%s/%d-%s%d.led", snap_dir, id, who, ms);
    if ((f = fopen(path, "w"))) {
        fprintf(f, "%u %u %u %u %u %u %u %u\n", host_led_mask(fm1_led, 0), host_led_mask(fm1_led, 32), host_led_mask(fm1_led_dim, 0),
                host_led_mask(fm1_led_dim, 32), host_led_mask(fm1_led_mid, 0), host_led_mask(fm1_led_mid, 32),
                host_led_mask(fm1_led_breath, 0), host_led_mask(fm1_led_breath, 32));
        fclose(f);
    }
}
/* node i's event and the same time without it, from here (its parent's state), each in its own copy, in step: the copy
 * with the event asks for the next moment's hashes of the one without, and stops it once they first differ */
static void apply(const char *ev, uint32_t dt);
static void advance(int j) { if (look_dt(j) == 10u) run_ms(10); else { fm1_ms += 50u; pass(0, 0, 0); } }
static pid_t spawn_copy(void)
{
    pid_t pid = fork();
    if (pid < 0) {
        perror("statechart_agree: fork");
        exit(2);
    }
    return pid;
}
static void join_copy(pid_t pid)
{
    int status;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr, "statechart_agree: worker %d failed\n", (int)pid);
        exit(2);
    }
}
static void look(int id, const char *ev, uint32_t dt)
{
    pid_t pc, pe;
    int j, up[2], down[2];
    uint64_t h[2];
    if (pipe(up) || pipe(down))
        exit(2);
    if ((pc = spawn_copy()) == 0) {                     /* without: the same passes as apply's, no input */
        char b;
        close(up[0]);
        close(down[1]);
        if (dt > 1u)
            run_ms(dt - 1u);
        fm1_ms += 1u;
        pass(0, 0, 0);
        fm1_ms += 1u;
        pass(0, 0, 0);
        memcpy(look_fb0, fb, sizeof fb);
        look_snap(id, "c", 0);
        for (j = 0; j < LOOK_N; j++) {
            if (j) {
                if (read(down[0], &b, 1) != 1)
                    break;
                advance(j);
            }
            h[0] = led_hash();
            h[1] = fb_hash();
            if (write(up[1], h, sizeof h) != (ssize_t)sizeof h)
                break;
            if (j == 50)
                look_snap(id, "c", 500);
        }
        _exit(0);
    }
    if ((pe = spawn_copy()) == 0) {                     /* with the event */
        char line[200];
        uint32_t s0 = set_hash(), s1, p0 = par_hash(), p1, x0 = 240u, x1 = 0u, y0 = 240u, y1 = 0u, k, npx = 0, ms = 0, ons = 0;
        int first = -1, ledonly = 0;
        close(up[1]);
        close(down[0]);
        apply(ev, dt);
        s1 = set_hash() != s0;
        p1 = par_hash() != p0;
        for (k = 0; k < (uint32_t)mlen; k++)
            ons += (mlog[k][0] & 0xF0u) == 0x90u;
        look_snap(id, "e", 0);
        for (j = 0; j < LOOK_N; j++) {
            if (j) {
                (void)!write(down[1], "n", 1);
                advance(j);
                ms += look_dt(j);
            }
            if (read(up[0], h, sizeof h) != (ssize_t)sizeof h)
                break;
            if (!j)                                     /* (the copy without has its LCD of this moment in look_fb0 now) */
                for (k = 0; k < 240u * 240u; k++)
                    if (fb[k] != look_fb0[k]) {
                        npx++;
                        x0 = k % 240u < x0 ? k % 240u : x0;
                        x1 = k % 240u > x1 ? k % 240u : x1;
                        y0 = k / 240u < y0 ? k / 240u : y0;
                        y1 = k / 240u > y1 ? k / 240u : y1;
                    }
            if (first < 0) {
                int fd = fb_hash() != h[1], ld = led_hash() != h[0];
                if (fd || ld) {
                    first = (int)ms;
                    ledonly = !fd;
                }
            }
            if (j == 50)
                look_snap(id, "e", 500);
            if (first >= 0 && !snap_dir)
                break;
        }
        snprintf(line, sizeof line, "V %d %d %d %u %u %u %u %u %u %u %u\n", id, first, ledonly, npx, x0, y0, x1, y1, s1, ons, p1);
        size_t len = strlen(line);
        if (write(1, line, len) != (ssize_t)len)
            _exit(2);
        _exit(0);
    }
    close(up[0]);
    close(up[1]);
    close(down[0]);
    close(down[1]);
    join_copy(pe);
    join_copy(pc);
}

/* the tree */
typedef struct { int id, parent; char ev[24]; uint32_t dt; int kid0, nkids, look; } tnode_t;
static tnode_t *nodes;
static int *kids, n_nodes;
static int node_ix(int id)
{
    int lo = 0, hi = n_nodes - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (nodes[m].id == id) return m;
        if (nodes[m].id < id) lo = m + 1; else hi = m - 1;
    }
    return -1;
}
static void dfs(int i)
{
    int c;
    if (look_on && nodes[i].look)
        look(nodes[i].id, nodes[i].ev, nodes[i].dt);
    apply(nodes[i].ev, nodes[i].dt);
    observe(nodes[i].id);
    for (c = 0; c < nodes[i].nkids; c++) {
        int j = kids[nodes[i].kid0 + c];
        if (c + 1 < nodes[i].nkids) {
            pid_t pid = spawn_copy();
            if (pid == 0) {
                dfs(j);
                _exit(0);
            }
            join_copy(pid);
        } else
            dfs(j);                                     /* (the last child: this process, no copy needed) */
    }
}

/* the fixtures: where a slice's run starts (a controls sheet state and variant for ct_enter); its keys W1, W2 (white:
 * steps CT_STEP + 1 and + 2) and B1 (the first black key); whether every step gets a lock (for SEQ + REC's clear of a
 * step in hand's locks) */
static const struct { const char *name; uint32_t hs, v; int locks, run, quick; } FIXTURES[] = {
    {"steprec-roll", HS_STEP, 0, 0, 0, 0},              /* step record on <7PH's empty roll (preview on) */
    {"steprec-drum", HS_STEP, 1, 0, 0, 0},              /* .. on the 808 Kit's empty drum grid */
    {"steprec-quick", HS_STEP, 1, 0, 0, 1},
    {"steprec-live", HS_DRUM, 0, 0, 0, 0},              /* .. the 808 Kit, begun with the transport running (below) */
    {"menu", HS_MENU, 6, 0, 0, 0},                      /* Silver Box: a Delay to open from MEMORY. Other menu fixtures: <7PH. */
    {"menu-quick", HS_MENU, 0, 0, 0, 1},
    {"menu-run", HS_MENU, 0, 0, 1, 0},
    {"menu-update", HS_MENU, 0, 0, 0, 0},               /* .. on SYSTEM > UPDATE, nothing armed */
    {"cards", HS_DEVICE, 0, 0, 0, 0},                   /* ORACLE V's device page: the palette's host (S8) */
    {"cards-quick", HS_DEVICE, 0, 0, 0, 1},
    {"cards-run", HS_DEVICE, 0, 0, 1, 0},
    {"sandbox", HS_SANDBOX, 0, 0, 0, 0},                /* <7PH in sandbox mode, from its device page */
    {"sandbox-quick", HS_SANDBOX, 0, 0, 0, 1},
    {"take-drum", HS_DRUM, 4, 1, 0, 0},                 /* a live take on the 808 Kit's drum grid (PLAY, REC) */
    {"take-roll", HS_LIVE, 1, 1, 0, 0},                 /* .. on <7PH's roll, a note on every step */
    {"take-device", HS_DEVICE, 9, 0, 0, 0},             /* .. the 808 Kit's drums recording, a K1 lock on every step */
    {"take-tracks", HS_ENV, 1, 1, 1, 0},                /* .. on TRACKS: the 808 Kit, its drums armed (below) */
    {"song", HS_SONG, 0, 0, 0, 0},                      /* <7PH's song 1 on SONG: 12 entries of P02 (the fixture's below) */
    {"song-run", HS_SONG, 0, 0, 1, 0},
    {"song-quick", HS_SONG, 0, 0, 0, 1},
    {"song-row", HS_SONG, 0, 0, 0, 0},                  /* .. 12 entries of P01, the selected row */
    {"song-short", HS_SONG, 0, 0, 0, 0},                /* .. 3 entries of P01: W1's the last */
    {"song-empty", HS_SONG, 0, 0, 0, 0},                /* .. no entry */
    {"device", HS_DEVICE, 0, 0, 0, 0},                  /* ORACLE V's assembly, its second page (one Steps track) */
    {"device-quick", HS_DEVICE, 0, 0, 0, 1},
    {"device-run", HS_DEVICE, 0, 0, 1, 0},
    {"device-tracks", HS_DEVICE, 2, 0, 0, 0},           /* <7PH on DEVICE: two tracks for PLAY and EDIT */
    {"device-fx", HS_DEVICE, 4, 0, 0, 0},               /* a patch with an FX drawer: FX opens it */
    {"device-learn", HS_DEVICE, 5, 0, 0, 0},            /* ORACLE V in learn mode, waiting for a knob */
    {"steps-drum", HS_DRUM, 0, 1, 0, 0},                /* the 808 Kit's drum grid on STEPS */
    {"steps-drum-run", HS_DRUM, 0, 1, 1, 0},            /* .. the transport running */
    {"steps-drum-quick", HS_DRUM, 0, 1, 0, 1},          /* .. under the quick start (the boot's card, D-247) */
    {"steps-roll", HS_ROLL, 0, 1, 0, 0},                /* <7PH's melodic track on STEPS: the piano roll */
    {"steps-roll-run", HS_ROLL, 0, 1, 1, 0},
    {"tracks", HS_ENV, 1, 1, 0, 0},                     /* the 808 Kit on TRACKS */
    {"tracks-multi", HS_ENV, 0, 1, 0, 0},               /* <7PH: PRESET can move from DRUMS to PATTERN */
    {"tracks-replace", HS_ENV, 1, 0, 0, 0},             /* P02 shown, P01 occupied */
    {"tracks-run", HS_ENV, 1, 1, 1, 0},
    {"tracks-quick", HS_ENV, 1, 1, 0, 1},
};
static void setup(const char *fixture)
{
    uint32_t i, fx;
    for (fx = 0; fx < sizeof FIXTURES / sizeof FIXTURES[0] && strcmp(FIXTURES[fx].name, fixture); fx++)
        ;
    if (fx == sizeof FIXTURES / sizeof FIXTURES[0]) {
        fprintf(stderr, "statechart_agree: no fixture %s\n", fixture);
        exit(2);
    }
    for (i = 0; i < PAL_N; i++) {                       /* (a palette whose every position holds a patch: controls_suite) */
        memset(&pal_ix[i], 0, sizeof pal_ix[i]);
        pal_ix[i].state = PAL_OK;
        snprintf(pal_ix[i].name, sizeof pal_ix[i].name, "ENTRY %u", (unsigned)i + 1u);
    }
    cfg.layout = 1;
    host_pt_init();
    if (!ct_enter(FIXTURES[fx].hs, FIXTURES[fx].v)) {
        fprintf(stderr, "statechart_agree: fixture %s does not open\n", fixture);
        exit(2);
    }
    mod0 = seq_module();
    replacing = !strcmp(fixture, "tracks-replace");
    if (replacing) {
        original = pattern_hash(0);
        if (!original || pl_copy(0, 1, 1))
            exit(2);
        eng_pattern_set_copy(1, 0);
        eng_steps_toggle((uint32_t)mod0, 0, seq_grid_note(seq_map(), seq_row), STEP_VEL);
        seq_sync(mod0);
        source = pattern_hash(1);
        if (!source || source == original || eng_pattern() != 1)
            exit(2);
    }
    if (FIXTURES[fx].locks) {                           /* a lock on every step (ct_enter's live-lock fixture, v 9) */
        uint16_t l[PG_PAGES];
        uint32_t n = seq_lock_pages(l, PG_PAGES), q, s;
        int32_t x, w;
        int p;
        const ppage_t *pgp = 0;
        for (q = 0; q < n && !pgp; q++)
            if (pages_lock_turn(&pg_page[l[q]], 0, 0, 1, 0, &x) >= 0)
                pgp = &pg_page[l[q]];
        if (pgp && (p = eng_locks_pattern((uint32_t)mod0)) >= 0) {
            w = eng_get_param(pgp->mod[0], pgp->par[0]);
            if (pages_lock_turn(pgp, 0, w, 1, 0, &x) < 0 || x == w)
                (void)pages_lock_turn(pgp, 0, w, -1, 0, &x);
            for (s = 0; s < 16u; s++)
                (void)eng_lock_set((uint32_t)mod0, (uint32_t)p, s, pgp->mod[0], pgp->par[0], 0, x, 1);
        }
    }
    if (FIXTURES[fx].hs == HS_SONG) {                   /* (SONG: 12 entries, every one P02, the selected row P01, a white key's
                                                         * switch replaces; song-row: P01, a
                                                         * switch deletes; song-short: 3 of P01; song-empty: none) */
        uint32_t n = !strcmp(fixture, "song-short") ? 3u : !strcmp(fixture, "song-empty") ? 0u : 12u;
        uint32_t pat = !strcmp(fixture, "song-row") || !strcmp(fixture, "song-short") ? 0u : 1u;
        while (song_len())
            (void)eng_song_delete(song_sel, 0);
        for (i = 0; i < n; i++)
            (void)eng_song_put(song_sel, i, pat, 0);
        song_row = 0;
        song_sync();
    }
    W1 = ct_white(CT_STEP);
    W2 = ct_white(CT_STEP + 1);
    B1 = ct_black(0);
    bank_mask = ((uint64_t)1 << N_PRESETS) - 1u;        /* (GLO + PRESET: a patch to go to) */
    m1_edited = 1;                                      /* (edited: SAVE CHANGES? asks) */
    panel_held = held_btn = 0;
    held_keys = 0;
    panel_keys(0);
    if (FIXTURES[fx].run && !eng_transport_running())
        play_toggle();
    booting = 0;                                        /* (main.c's boot ends: a closed layer's area is drawn again) */
    leds_play();                                        /* (as main.c's boot lights them) */
    leds_avail();
    run_ms(3000);
    if (!strcmp(fixture, "take-tracks")) {              /* (REC tapped on TRACKS with the transport running: the take) */
        tap(BTN_REC);
        run_ms(100);
    }
    if (!strcmp(fixture, "steprec-live")) {             /* (step record begun running: sr_on 1, as REC + a white key then) */
        play_toggle();
        run_ms(100);
        sr_start((int)sr_k, -1);
    }
    sb_keep = FIXTURES[fx].hs == HS_SANDBOX;
    if (FIXTURES[fx].hs == HS_MENU) {                   /* (the page GLO opens; a pad mapped, for CLEAR ALL to clear) */
        menu_go(strcmp(fixture, "menu-update") ? MP_TEMPO : MP_UPDATE);
        pad_note[0] = 36;
        panel_draw();
    }
    if (FIXTURES[fx].quick)
        help_open(HELP_QUICK);
    mlen = 0;
    /* The chart's data conditions. FX has a destination or not, independent of legacy assignments. */
    pages_ensure();
    uint32_t e = fx_target();
    printf("F fxTarget %d\n", e != UINT32_MAX && pages_dev_of(eng_fx_device(e)) < pg_ndev);
    uint32_t md, mg;
    printf("F memRow %d\n", mem_target(&md, &mg));
    printf("F tracks %d\n", eng_steps_count() > 1);
    printf("F steps %d\n", eng_steps_count() > 0);
    printf("F firstTrack %d\n", seq_trk == 0);
    printf("F repeat %d\n", seq_map() >= 0 && eng_drummap_repeat((uint32_t)seq_map()));
}

/* The panel, engine and host stubs here are one translation unit. Like the FM-1 they keep all mutable state in
 * static storage (including function-local statics), not the heap. Save that whole image on descent, restore it
 * for each sibling; the walker and its snapshots live only on the stack and heap. No draw, clock pass or observation
 * is skipped. Feedback still uses fork: it has two live copies, pipes and a shared display. */
#ifdef __APPLE__
extern unsigned char state_start[] __asm("section$start$__DATA$__data");
extern unsigned char state_end[] __asm("segment$end$__DATA");
#else
extern unsigned char state_start[] __asm__("__data_start");
extern unsigned char state_end[] __asm__("_end");
#endif

static int replay(const char *fixture)
{
    const size_t bytes = (uintptr_t)state_end - (uintptr_t)state_start;
    unsigned char **stack = NULL;
    int n = 0, last = -1;
    char line[128], ev[24];
    setup(fixture);
    if (fflush(stdout))
        return 2;
    observe(-1);
    while (fgets(line, sizeof line, stdin)) {
        int depth;
        long long id;
        uint32_t dt;
        if (sscanf(line, "%d %lld %23s %u", &depth, &id, ev, &dt) != 4 || id < 0 || depth < 0 || depth > last + 1)
            return 2;
        if (depth == n) {
            stack = realloc(stack, (size_t)(n + 1) * sizeof *stack);
            if (!stack || !(stack[n] = malloc(bytes)))
                return 2;
            n++;
        }
        __asm__ volatile("" ::: "memory");
        if (depth > last)
            memcpy(stack[depth], state_start, bytes);
        else
            memcpy(state_start, stack[depth], bytes);
        __asm__ volatile("" ::: "memory");
        last = depth;
        apply(ev, dt);
        observe(id);
    }
    return ferror(stdin) ? 2 : 0;
}

int main(int argc, char **argv)
{
    FILE *f;
    char line[128];
    int i, shard, shards, cap = 1 << 16;
    if (argc == 3 && !strcmp(argv[1], "-"))
        return replay(argv[2]);
    if (argc < 5 || !(f = fopen(argv[1], "r")))
        return 2;
    shard = atoi(argv[2]);
    shards = atoi(argv[3]);
    nodes = malloc((size_t)cap * sizeof *nodes);
    while (fgets(line, sizeof line, f)) {
        tnode_t *nd;
        if (n_nodes == cap)
            nodes = realloc(nodes, (size_t)(cap *= 2) * sizeof *nodes);
        nd = &nodes[n_nodes];
        nd->look = 0;
        if (sscanf(line, "%d %d %23s %u %d", &nd->id, &nd->parent, nd->ev, &nd->dt, &nd->look) >= 4)
            n_nodes++;
    }
    fclose(f);
    if (getenv("AGREE_LOOK")) {
        look_on = 1;
        snap_dir = getenv("AGREE_SNAP");
        look_fb0 = mmap(0, sizeof fb, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    }
    {                                                   /* children by parent, in file order (ids ascending) */
        int *cnt = calloc((size_t)n_nodes + 1u, sizeof(int)), nroots = 0, r;
        kids = malloc((size_t)n_nodes * sizeof(int));
        for (i = 0; i < n_nodes; i++) {
            int p = nodes[i].parent < 0 ? -1 : node_ix(nodes[i].parent);
            nodes[i].nkids = 0;
            if (p >= 0) cnt[p]++;
            else nroots++;
        }
        for (i = 0, r = 0; i < n_nodes; i++) { nodes[i].kid0 = r; r += cnt[i]; }
        for (i = 0; i < n_nodes; i++) {
            int p = nodes[i].parent < 0 ? -1 : node_ix(nodes[i].parent);
            if (p >= 0) kids[nodes[p].kid0 + nodes[p].nkids++] = i;
        }
        free(cnt);
        setup(argv[4]);
        observe(-1);                                    /* (the state every tree starts from) */
        fflush(stdout);
        for (i = 0, r = 0; i < n_nodes; i++) {
            pid_t pid;
            if (nodes[i].parent >= 0 || r++ % shards != shard)
                continue;
            if ((pid = spawn_copy()) == 0) {
                dfs(i);
                _exit(0);
            }
            join_copy(pid);
        }
    }
    return 0;
}
