/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The panel's dispatch, the same input to two builds (#552, tools/dispatch_diff.sh): the panel core of this checkout and
 * of a base revision are each built with this file and fed the same streams of input from the same seeds, and each writes
 * what the FM-1 did after every pass of the main loop. The two logs must be equal, so a change to how the panel dispatches
 * its controls (the binding table, controls.ts) changes nothing a person or another device can tell.
 *   dispatch_diff SEEDS PASSES OUT.log [COVER.txt]
 * A pass is main.c's loop: panel_status, the key edges, the button edges, the knobs, seq_poll, panel_draw. The input is
 * random but follows the hands: a button's press and release (both in one pass too, as during a long redraw), several
 * buttons in one pass, buttons held while others are pressed, knobs (several in one pass), keys, and time (holds of up to
 * 2.5 s). Each seed starts from one factory patch and an opening that puts the FM-1 somewhere (the SEQ page, step record,
 * SONG, the menu, the environment, sandbox mode ...), then runs PASSES passes.
 * Each pass's line: the input, then hashes of the screen's pixels, the panel's state, the engine (its state and a block of
 * audio), the LEDs, the stores (patch binary, preset and pattern store, settings), and the MIDI out of the pass.
 * COVER.txt: what the input exercised, as gestures (a button pressed or let go with the buttons held then, a knob, a key)
 * by the controls sheet's state (help_ui.c help_state); with BIND_COUNT (a build whose panel.c dispatches from the binding
 * table) also how often each row of the table fired. */
#define UI_PREVIEW_LIB
#define CTL_FROZEN                                      /* (both builds CLASSIC as 1.43 had it: no CONTROLS row to switch, none in
                                                         * INFO: menu.c, pages_ui.c; so a BASE that has the row is pinned too) */
#ifdef DD_BIND_COUNT                                    /* (the table build: panel.c counts each row as it fires) */
#define BIND_COUNT
#endif
#include "ui_preview.c"

static volatile uint32_t eng_shed_count;
static uint32_t h_ev;                                   /* what the panel told the editor and the stores this pass (FNV-1a) */
static uint32_t fnv(uint32_t h, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 4u; i++)
        h = (h ^ (v >> (8u * i) & 0xFFu)) * 0x01000193u;
    return h;
}
static uint32_t fnv_bytes(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n--)
        h = (h ^ *b++) * 0x01000193u;
    return h;
}
static void ev(uint32_t tag, uint32_t a, uint32_t b, uint32_t c) { h_ev = fnv(fnv(fnv(fnv(h_ev, tag), a), b), c); }
static void m1_focus_now(uint32_t d, uint32_t g) { ev(1, d, g, 0); }
static void m1_param_now(uint32_t mod, uint32_t par, int32_t v) { ev(2, mod, par, (uint32_t)v); }
static void m1_panel_on(uint32_t mask) { ev(3, mask, 0, 0); }
static void m1_patch_bypass(uint32_t mod, int on) { ev(4, mod, (uint32_t)on, 0); }
static void m1_patch_param(uint32_t mod, uint32_t par, int32_t v) { ev(5, mod, par, (uint32_t)v); }
#include "../src/pal_ui.c"
#if __has_include("../src/held_ui.c")                   /* (a base revision with #1952's held layers) */
#include "../src/held_ui.c"
#endif
static uint32_t pal_request(uint32_t pos, uint32_t *aux) { ev(6, pos, 0, 0); if (aux) *aux = 0; return 0; }
static void pal_save(uint32_t pos) { ev(7, pos, 0, 0); }
static uint32_t pal_preset(uint32_t pos, char *out) { (void)pos; out[0] = 0; return 0; }
static int pal_here(uint32_t pos) { (void)pos; return 0; }
#include "../src/panel.c"
static uint32_t h_midi;                                 /* the pass's MIDI out */
static uint32_t n_midi;
static void leds_play(void) { ev(8, (uint32_t)eng_transport_running(), 0, 0); }
static void leds_panel(void) { ev(9, page, 0, 0); }
static void midi_send(uint32_t status, uint32_t d1, uint32_t d2) { h_midi = fnv(fnv(fnv(h_midi, status), d1), d2); n_midi++; }
static void midi_send_play(uint32_t b, uint32_t spp) { h_midi = fnv(fnv(h_midi, 0x100u | b), spp); n_midi++; }
static void m1_info(void) { ev(10, 0, 0, 0); }
#ifdef BIND_COUNT
/* each row of the layout: how often it fired, and the rows that never did */
static void bind_cover(FILE *f)
{
    /* The generated list starts with LEGACY; MODERN is never selected in this comparison. */
    const ctl_layout_t *l = &CTL_LAYOUT_CLASSIC;
    uint32_t i, n = l->n_edges + l->n_knobs + l->n_keys, hit = 0;
    for (i = 0; i < n; i++)
        hit += bind_hits[i] != 0;
    fprintf(f, "binding rows fired: %u of %u\n", (unsigned)hit, (unsigned)n);
    for (i = 0; i < n; i++)
        fprintf(f, "  %7u  %s\n", (unsigned)bind_hits[i], BIND_WHAT[i]);
}
#endif
#include "../src/live.c"
static int load_at(uint32_t p);
static void preset_step(int32_t d)
{
    uint32_t n;
    ev(11, (uint32_t)d, 0, 0);
    if (live_holds_preset())
        return;
    n = (uint32_t)(((int32_t)cur_preset + d % (int32_t)N_PRESETS + (int32_t)N_PRESETS) % (int32_t)N_PRESETS);
    (void)load_at(n);
    cur_preset = n;
    pv_gen++;
    screen_patch();
}
static uint32_t preset_peek(int32_t d, char *name)
{
    uint32_t n = (uint32_t)(((int32_t)cur_preset + d % (int32_t)N_PRESETS + (int32_t)N_PRESETS) % (int32_t)N_PRESETS);
    strncpy(name, PRESET_LIST[n].name, 20);
    name[20] = 0;
    return n;
}
static uint32_t saves;
static void save_state(void)
{
    saves++;
    m1_edited = 0;
    ui_msg("SAVED", 1500);
}
static uint32_t settings_saves;
static void settings_store(void) { settings_saves++; }
#include "../src/poly_edit.h"
static int poly_row_set(uint32_t mod, uint32_t field, int32_t v)
{
    ev(12, mod, field, (uint32_t)v);
    return poly_patch_set(pv_bin, pv_len, mod, field, v, eng_load);
}
static int load_at(uint32_t p)
{
    if (p >= N_PRESETS)
        return -1;
    if (lz_unpack(PRESET_LIST[p].lz, PRESET_LIST[p].lz_len, pv_bin, sizeof pv_bin) != (int32_t)PRESET_LIST[p].len)
        return -1;
    pv_len = PRESET_LIST[p].len;
    if (eng_load(pv_bin, pv_len))
        return -1;
    patch_label = PRESET_LIST[p].name;
    return 0;
}

/* ---- the input */

static uint64_t dd_rng;
static uint32_t rnd(uint32_t n)                         /* 0 .. n - 1 (splitmix64) */
{
    uint64_t z = (dd_rng += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return n ? (uint32_t)(z % n) : 0u;
}
static const char *const BTN_NAMES[14] = {"OCT-", "OCT+", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"};
static const char *const KNOB_NAMES[7] = {"SELECT", "ALGO", "K1", "K2", "K3", "K4", "PRESET"};

/* one pass's input */
typedef struct {
    uint32_t p, rel;                                    /* button edges */
    int32_t st[7];                                      /* knob clicks */
    uint8_t key[8], kdown[8], nkey;                     /* key edges in order */
    uint32_t ms;                                        /* time before it */
} pass_t;

static uint32_t held_btn, held_keys;                    /* what the hands hold now */
static uint32_t pass_no;
static int32_t audio_l[128], audio_r[128];

/* the coverage: gesture x state, each counted once (an open-addressed set; a gesture is never 0) */
#define COV_N (1u << 18)
static uint32_t cov_set[COV_N];
static uint32_t cov_n, cov_kind[6], cov_state[16];
static void cov_add(uint32_t g)
{
    uint32_t k = (g * 2654435761u) % COV_N;
    while (cov_set[k] && cov_set[k] != g)
        k = (k + 1u) % COV_N;
    if (cov_set[k] || cov_n >= COV_N / 2u)
        return;
    cov_set[k] = g;
    cov_n++;
    cov_kind[g >> 28]++;
    cov_state[g & 15u]++;
}
/* a gesture as one number: kind (1 press, 2 release, 3 knob, 4 key down, 5 key up), its control, the modifiers held
 * (the buttons, a step's or row's key not counted), the sheet's state */
#define MODS ((1u << 14) - 1u)
static uint32_t gesture(uint32_t kind, uint32_t id, uint32_t held) { return kind << 28 | id << 22 | (held & MODS) << 4 | help_state(); }

static void the_loop(const pass_t *in)
{
    uint32_t i, st_any = 0;
    int32_t st[7];
    panel_status();
    panel_held = held_btn;                              /* (main.c: the buttons as they are now, before the keys) */
    for (i = 0; i < in->nkey; i++) {
        cov_add(gesture(in->kdown[i] ? 4u : 5u, in->key[i], held_btn));
        (void)panel_key(in->key[i], in->kdown[i], 0);
    }
    panel_keys(held_keys);
    for (i = 0; i < 14u; i++) {
        if (in->p >> i & 1u)
            cov_add(gesture(1u, i, held_btn & ~(1u << i)));
        if (in->rel >> i & 1u)
            cov_add(gesture(2u, i, held_btn));
    }
    panel_edges(in->p, in->rel);
    for (i = 0; i < 7u; i++) {
        st[i] = in->st[i];
        st_any |= (uint32_t)st[i];
        if (st[i])
            cov_add(gesture(3u, i, held_btn));
    }
    panel_encoders(st);
    seq_poll();
    panel_draw();
    (void)st_any;
}

/* time passing: the engine runs (a block of audio, hashed), the loop comes round every 10 ms with nothing new */
static uint32_t h_audio;
static void run(uint32_t ms)
{
    static const pass_t none;
    while (ms) {
        uint32_t s = ms > 10u ? 10u : ms;
        fm1_ms += s;
        ms -= s;
        if (s == 10u) {
            eng_render(audio_l, audio_r, 128);
            h_audio = fnv_bytes(fnv_bytes(h_audio, audio_l, sizeof audio_l), audio_r, sizeof audio_r);
        }
        the_loop(&none);
    }
}

/* a pass of input from the hands' state */
static void make_pass(pass_t *in)
{
    uint32_t r = rnd(100), b, i, n;
    memset(in, 0, sizeof *in);
    in->ms = 1u + rnd(40);
    if (r < 34) {                                       /* a button pressed or let go (a third of the time two in the pass) */
        n = 1u + (rnd(3) == 0);
        for (i = 0; i < n; i++) {
            b = rnd(14);
            if (held_btn >> b & 1u)
                in->rel |= 1u << b;
            else if (__builtin_popcount(held_btn) >= 3)
                in->rel |= held_btn & (0u - held_btn);
            else
                in->p |= 1u << b;
        }
    } else if (r < 42) {                                /* a tap within one pass (a press and its release: a long redraw),
                                                         * with another button pressed or let go in it half the time */
        b = rnd(14);
        if (!(held_btn >> b & 1u))
            in->p |= in->rel |= 1u << b;
        b = rnd(14);
        if (rnd(2) && !((in->p | in->rel) >> b & 1u))
            *(held_btn >> b & 1u ? &in->rel : &in->p) |= 1u << b;
    } else if (r < 64) {                                /* knobs */
        n = 1u + (rnd(8) == 0);
        for (i = 0; i < n; i++) {
            uint32_t k = rnd(7);
            int32_t c = (int32_t)(rnd(5) ? 1u : 1u + rnd(4));
            in->st[k] = rnd(2) ? c : -c;
        }
    } else if (r < 84) {                                /* keys */
        n = 1u + (rnd(5) == 0);
        for (i = 0; i < n && in->nkey < 6u; i++) {
            uint32_t k = rnd(27);
            if (rnd(3) == 0 && held_keys)               /* (a held one let go) */
                for (k = rnd(27); !(held_keys >> k & 1u); k = (k + 1u) % 27u)
                    ;
            in->key[in->nkey] = (uint8_t)k;
            in->kdown[in->nkey++] = !(held_keys >> k & 1u);
            if (rnd(6) == 0) {                          /* (a tap within the pass) */
                in->key[in->nkey] = (uint8_t)k;
                in->kdown[in->nkey++] = held_keys >> k & 1u;
            }
        }
    } else if (r < 92) {                                /* time: a hold (a moment, 400 ms, 1 s, 2 s) */
        static const uint32_t T[] = {150, 450, 700, 1100, 2100, 2600};
        in->ms = T[rnd(6)];
    } else if (r < 97) {                                /* every hand off */
        in->rel = held_btn;
        for (i = 0; i < 27u; i++)
            if ((held_keys >> i & 1u) && in->nkey < 8u) {
                in->key[in->nkey] = (uint8_t)i;
                in->kdown[in->nkey++] = 0;
            }
    } else
        in->ms = 3000u + rnd(4000);                     /* a pause: messages end, the transport plays */
}

static void apply(const pass_t *in, FILE *log)
{
    uint32_t i;
    run(in->ms);
    held_btn = (held_btn | in->p) & ~in->rel;
    for (i = 0; i < in->nkey; i++)
        held_keys = in->kdown[i] ? held_keys | 1u << in->key[i] : held_keys & ~(1u << in->key[i]);
    h_midi = 0x811C9DC5u;
    n_midi = 0;
    h_ev = 0x811C9DC5u;
    fm1_ms += 1u;
    the_loop(in);
    pass_no++;
    if (log) {
        uint32_t hs = 0x811C9DC5u, he = 0x811C9DC5u, hl, hd, t;
        char what[96], *w = what;
        w += sprintf(w, "%u", (unsigned)fm1_ms);
        for (i = 0; i < 14u; i++) {
            if (in->p >> i & 1u)
                w += sprintf(w, " +%s", BTN_NAMES[i]);
            if (in->rel >> i & 1u)
                w += sprintf(w, " -%s", BTN_NAMES[i]);
        }
        for (i = 0; i < 7u; i++)
            if (in->st[i])
                w += sprintf(w, " %s%+d", KNOB_NAMES[i], (int)in->st[i]);
        for (i = 0; i < in->nkey && w < what + 80; i++)
            w += sprintf(w, " k%u%c", (unsigned)in->key[i] + 1u, in->kdown[i] ? 'v' : '^');
        /* the panel's state: pages, focus, cards, the sequencer's pages and modes, the buttons' bookkeeping */
        hs = fnv(hs, page); hs = fnv(hs, menu_pg); hs = fnv(hs, help_on); hs = fnv(hs, help_tab); hs = fnv(hs, help_top);
        hs = fnv(hs, (uint32_t)octave); hs = fnv(hs, drum_bank); hs = fnv(hs, pg_cur_dev); hs = fnv(hs, pg_cur_page);
        hs = fnv(hs, (uint32_t)pg_list_btn); hs = fnv(hs, pg_list_step); hs = fnv(hs, seq_trk); hs = fnv(hs, seq_row);
        hs = fnv(hs, (uint32_t)seq_pg); hs = fnv(hs, (uint32_t)seq_held); hs = fnv(hs, sr_on); hs = fnv(hs, seq_rec);
        hs = fnv(hs, song_sel); hs = fnv(hs, song_cur); hs = fnv(hs, (uint32_t)learn_live()); hs = fnv(hs, sb_on);
        hs = fnv(hs, trail_n); hs = fnv(hs, cur_preset); hs = fnv(hs, m1_edited); hs = fnv(hs, seq_fill); hs = fnv(hs, seq_erase);
        hs = fnv(hs, seq_held_used); hs = fnv(hs, rec_held_used); hs = fnv(hs, env_held_used); hs = fnv(hs, home_turned);
        hs = fnv(hs, sel_used); hs = fnv(hs, oct_used); hs = fnv(hs, play_turned); hs = fnv(hs, seq_pen_ms);
        hs = fnv(hs, (uint32_t)seq_br_at); hs = fnv(hs, help_state()); hs = fnv(hs, msg_until); hs = fnv(hs, toast_until);
        /* the engine: the transport, the pattern and song, every module's parameters, every track's notes and mutes */
        he = fnv(he, (uint32_t)eng_transport_running()); he = fnv(he, (uint32_t)eng_pattern()); he = fnv(he, (uint32_t)eng_song());
        for (t = 0; t < E.nmod; t++) {
            uint32_t k;
            for (k = 0; k < DEFS[E.node[t].type].npar; k++)
                he = fnv(he, (uint32_t)eng_get_param(t, k));
        }
        for (t = 0; t < (uint32_t)eng_steps_count(); t++) {
            int mod = eng_steps_module(t), nn;
            const uint32_t *nw;
            if (mod < 0)
                continue;
            nn = eng_steps_notes((uint32_t)mod, &nw);
            he = fnv_bytes(fnv(he, (uint32_t)nn), nw, (uint32_t)nn * 4u);
            he = fnv(he, (uint32_t)eng_steps_muted(t));
        }
        he = fnv(he, h_audio);
        hl = fnv_bytes(fnv_bytes(fnv_bytes(fnv_bytes(0x811C9DC5u, fm1_led, sizeof fm1_led), fm1_led_dim, sizeof fm1_led_dim),
                                 fm1_led_mid, sizeof fm1_led_mid), fm1_led_breath, sizeof fm1_led_breath);
        hd = fnv_bytes(fnv_bytes(fnv_bytes(fnv(0x811C9DC5u, pv_len), pv_bin, pv_len), host_ps_flash, sizeof host_ps_flash),
                       host_pt_flash, sizeof host_pt_flash);
        hd = fnv(fnv(fnv(fnv(hd, saves), settings_saves), host_preset_stored), (uint32_t)(host_updates << 8 | host_defaults));
#ifdef ctl_modern                                   /* (the settings main had: the layout, #552, is the build's own) */
        if (ctl_modern) {                               /* (a comparison of CLASSIC alone: MODERN reached is a broken pin) */
            fprintf(stderr, "dispatch_diff: pass %u reached the MODERN layout; the comparison is of CLASSIC alone\n", (unsigned)pass_no);
            exit(3);
        }
        hd = fnv_bytes(hd, &cfg, (uint32_t)((const uint8_t *)&cfg.layout - (const uint8_t *)&cfg));
#else
        hd = fnv_bytes(hd, &cfg, sizeof cfg);
#endif
        fprintf(log, "%u %s | scr %08x ui %08x eng %08x led %08x store %08x told %08x midi %u:%08x\n", (unsigned)pass_no, what,
                (unsigned)fnv_bytes(0x811C9DC5u, fb, sizeof fb), (unsigned)hs, (unsigned)he, (unsigned)hl, (unsigned)hd,
                (unsigned)h_ev, (unsigned)n_midi, (unsigned)h_midi);
    }
}

static void tap(uint32_t b, FILE *log)
{
    pass_t in;
    memset(&in, 0, sizeof in);
    in.ms = 60;
    in.p = 1u << b;
    apply(&in, log);
    memset(&in, 0, sizeof in);
    in.ms = 80;
    in.rel = 1u << b;
    apply(&in, log);
}
static void hold(uint32_t b, int down, FILE *log)
{
    pass_t in;
    memset(&in, 0, sizeof in);
    in.ms = 60;
    if (down)
        in.p = 1u << b;
    else
        in.rel = 1u << b;
    apply(&in, log);
}
static void turn(uint32_t k, int32_t c, FILE *log)
{
    pass_t in;
    memset(&in, 0, sizeof in);
    in.ms = 120;
    in.st[k] = c;
    apply(&in, log);
}

/* the openings: where a seed starts */
enum { OP_DEVICE, OP_SEQ, OP_SEQ_STEPREC, OP_SONG, OP_MENU, OP_ENV, OP_LEARN, OP_SANDBOX, OP_SEQ_HELD, OP_LIVE, OP_BROWSER,
       OP_ROLL_STEPREC, OP_LOCK, OP_PAGE_LIST, OP_N };
static void key(uint32_t k, int down, FILE *log)
{
    pass_t in;
    memset(&in, 0, sizeof in);
    in.ms = 50;
    in.nkey = 1;
    in.key[0] = (uint8_t)k;
    in.kdown[0] = (uint8_t)down;
    apply(&in, log);
}
/* where the patch's button section goes in pv_bin (panel_test.c's) */
static uint32_t panel_buttons_at(void)
{
    uint32_t at = eng_cables_end(pv_bin, pv_len);
    if (pv_bin[6] & 4u) at += pv_bin[2];
    if (pv_bin[6] & 8u) at = eng_routes_end(pv_bin, pv_len, at);
    at = eng_steps_end(pv_bin, pv_len, at);
    if (pv_bin[6] & 32u) at = eng_devices_end(pv_bin, pv_len, at);
    if (pv_bin[7] & ENG_FLAG_EXTRAS) at = eng_extras_end(pv_bin, pv_len, at);
    return at;
}
/* the SEQ page on a melodic track (the piano roll), if the patch has one */
static void seq_roll(FILE *log)
{
    uint32_t i;
    tap(BTN_SEQ, log);
    for (i = 0; i < 8u && !hc_roll(); i++)
        turn(1, 1, log);
}
static void opening(uint32_t o, FILE *log)
{
    switch (o) {
    case OP_SEQ: tap(BTN_SEQ, log); break;
    case OP_SEQ_STEPREC: tap(BTN_SEQ, log); tap(BTN_REC, log); break;
    case OP_SONG: tap(BTN_SEQ, log); tap(BTN_SEL, log); break;
    case OP_MENU: tap(BTN_GLO, log); turn(0, (int32_t)rnd(5), log); turn(1, (int32_t)rnd(3), log); break;
    case OP_ENV: tap(BTN_ENV, log); break;
    case OP_LEARN: hold(BTN_HOME, 1, log); tap(BTN_SEL, log); hold(BTN_HOME, 0, log); break;
    case OP_SANDBOX: sandbox_live(1, 5000); break;
    case OP_SEQ_HELD: tap(BTN_SEQ, log); key(0, 1, log); break;
    case OP_LIVE: tap(BTN_PLAY, log); tap(BTN_SEQ, log); tap(BTN_REC, log); break;
    case OP_BROWSER:                                /* (a kept copy first: the store is empty) */
        tap(BTN_SEQ, log);
        hold(BTN_ACC, 1, log);
        tap(BTN_SAVE, log);
        hold(BTN_ACC, 0, log);
        hold(BTN_SEQ, 1, log);
        tap(BTN_SEL, log);
        hold(BTN_SEQ, 0, log);
        turn(6, 1, log);
        break;
    case OP_ROLL_STEPREC: seq_roll(log); tap(BTN_REC, log); break;
    case OP_LOCK: tap(BTN_SEQ, log); key(0, 1, log); turn(1, 1, log); break;
    case OP_PAGE_LIST: {                            /* LFO a Page button (controls_test.h ct_page_button's section) */
        static const uint8_t sec[] = {0, 0, 0, 3, 0, 0, 0, 2, 1, 0, 1, 1};
        uint32_t at = panel_buttons_at();
        memmove(pv_bin + at + sizeof sec, pv_bin + at, pv_len - at);
        memcpy(pv_bin + at, sec, sizeof sec);
        pv_len += sizeof sec;
        pv_bin[6] |= 64u;
        pv_gen++;
        if (!eng_load(pv_bin, pv_len))
            tap(BTN_LFO, log);
        break;
    }
    default: break;
    }
}

int main(int argc, char **argv)
{
    uint32_t seeds, passes, s, i, n_bind = 0;
    FILE *log, *cov;
    if (argc < 4) {
        fprintf(stderr, "usage: dispatch_diff SEEDS PASSES OUT.log [COVER.txt]\n");
        return 2;
    }
    seeds = (uint32_t)atoi(argv[1]);
    passes = (uint32_t)atoi(argv[2]);
    log = fopen(argv[3], "w");
    if (!log)
        return 2;
#ifdef FC_HELP_SIG_LEGACY
    /* The host's dual-layout region does not contain the device image's HELP section. */
    if (preview_logo_region() || !fc_help()) {
        fprintf(stderr, "dispatch_diff: no matching LEGACY help in %s\n", PREVIEW_LOGO_IMG);
        return 2;
    }
#endif
    for (s = 0; s < seeds; s++) {
        pass_t in;
        uint32_t o;
        /* power-on, as main.c: this seed's factory patch; the stores empty, the pattern store on */
        dd_rng = 0x5EEDull * (s + 1u);
        fm1_ms = 1000u;
        host_ps_init();
        host_pt_init();
        o = s % OP_N;
        cur_preset = (s / OP_N * 5u + s) % N_PRESETS;
        if (load_at(cur_preset))
            return 1;
        gt_apply();
        booting = 0;
        screen_idle();
        held_btn = held_keys = 0;
        panel_held = 0;
        fprintf(log, "seed %u %s, opening %u\n", (unsigned)s, PRESET_LIST[cur_preset].name, (unsigned)o);
        the_loop(&(pass_t){0});
        opening(o, log);
        for (i = 0; i < passes; i++) {
            make_pass(&in);
            apply(&in, log);
        }
        memset(&in, 0, sizeof in);                     /* (every hand off, so the next seed starts clean) */
        in.rel = held_btn;
        for (i = 0; i < 27u; i++)
            if ((held_keys >> i & 1u) && in.nkey < 8u) {
                in.key[in.nkey] = (uint8_t)i;
                in.kdown[in.nkey++] = 0;
            }
        apply(&in, log);
        held_keys = 0;
        if (help_on)
            help_close();
        run(3000);
        if (sb_on)
            sandbox_live(0, 0);
        run(6000);
        page_show(0u);
        run(100);
    }
    fclose(log);
    if (argc > 4 && (cov = fopen(argv[4], "w")) != 0) {
        fprintf(cov, "gestures x states exercised: %u (button presses %u, releases %u, knobs %u, key downs %u, key ups %u)\n",
                (unsigned)cov_n, (unsigned)cov_kind[1], (unsigned)cov_kind[2], (unsigned)cov_kind[3], (unsigned)cov_kind[4], (unsigned)cov_kind[5]);
        for (i = 0; i < HS_COUNT; i++)
            fprintf(cov, "  %-12s %u\n", HS_NAME[i], (unsigned)cov_state[i]);
#ifdef BIND_COUNT
        bind_cover(cov);
#endif
        (void)n_bind;
        fclose(cov);
    }
    return 0;
}
