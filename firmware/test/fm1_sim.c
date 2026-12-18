/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The FM-1 on the host for onboarding tests (tools/fm1_sim/): the panel, the screen and the engine of the firmware, as
 * panel_test.c builds them, driven by a list of actions from power-on. Each run replays the whole list, so a session is
 * the list alone (nothing kept between runs) and a run can be repeated exactly.
 *   fm1_sim ACTIONS OUT.ppm STATE.json [HEARD.txt [SETTLED.ppm]]
 * ACTIONS: one per line
 *   press NAME        a button tapped (OCT- OCT+ FX SEL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC)
 *   down NAME / up NAME   a button held / let go
 *   turn KNOB N       a knob turned N clicks (SELECT ALGO K1 K2 K3 K4 PRESET; + clockwise)
 *   keydown K / keyup K   a key (1..27, left to right, F3 up at octave 0) held / let go
 *   keysdown K,K,.. / keysup K,K,..   keys held / let go together, as a hand plays a chord (one pass of the loop)
 *   wait MS           time passing (the engine runs)
 *   listen MS         as wait, and what is heard goes to HEARD.txt
 * Every action takes at least 50 ms (ACTION_MS) with the engine running before the next one.
 * OUT.ppm is the LCD after the last action; STATE.json what the grader reads (never shown to the player): the patch, the
 * page, each track's patterns and notes, the songs, recording, the fill, the undo, the settings, the pattern store, and a
 * trace of what changed when (tools/fm1_sim/grade.py reads it). With FM1_SIM_WAV (a path) and FM1_SIM_WAV_FROM (a line
 * number), what the output played from that line on is written there as a WAV file (none for silence). */
#include <sys/wait.h>
#include <unistd.h>
#include <math.h>
#define UI_PREVIEW_LIB
#define SCR_CH 95u                                  /* (screen_text.h: each text whole, for the owner's glance and read) */
#define CTL_GESTURES                                /* (controls.h: the rows' gestures and effects, controls_effect.h) */
#define HOST_LED_HOOKS                              /* the panel's LEDs lit as main.c lights them (below) */
#include "ui_preview.c"

static volatile uint32_t eng_shed_count;
static void m1_focus_now(uint32_t d, uint32_t g) { (void)d; (void)g; }
static void m1_param_now(uint32_t mod, uint32_t par, int32_t v) { (void)mod; (void)par; (void)v; }
static void m1_patch_param(uint32_t mod, uint32_t par, int32_t v) { (void)mod; (void)par; (void)v; }
static void m1_panel_on(uint32_t mask) { (void)mask; }
static void m1_patch_bypass(uint32_t mod, int on) { (void)mod; (void)on; }
#include "../src/pal_ui.c"                          /* the palette's keys and overview (#1196): this simulator keeps no
                                                     * palette, so every position reads empty and nothing is saved */
#include "../src/held_ui.c"                         /* the held layers (D-1900) */
static uint32_t pal_request(uint32_t pos, uint32_t *aux) { (void)pos; if (aux) *aux = 0; return 0; }
static void pal_save(uint32_t pos) { (void)pos; }
static uint32_t pal_preset(uint32_t pos, char *out) { (void)pos; out[0] = 0; return 0; }
static int pal_here(uint32_t pos) { (void)pos; return 0; }
#include "../src/panel.c"
/* the LEDs, as main.c lights them (leds_play, leds_panel, leds_octave, leds_avail) into the host's LED arrays
 * (host_ui.h fm1_led, fm1_led_breath, fm1_led_dim), which STATE.json reports as the owner sees them; as the WebAssembly
 * build does (firmware/wasm/fm1_ui.c), PLAY's green LED is its breath */
static void leds_play(void)
{
    int run = eng_transport_running();
    fm1_led_key(BTN_PLAY, !run);                    /* stopped: PLAY's red LED; running: the green one breathes */
    host_led_set(fm1_led_breath, BTN_PLAY, run);
}
static void leds_panel(void)                        /* a patch button's LED: lit while it is held or switched on */
{
    uint32_t b, mask = panel_lights();
    for (b = 0; b < ENG_PANEL_BUTTONS; b++)
        fm1_led_key(PANEL_BTN_ID[b], (int)(mask >> b & 1u) || (b == BTN_GLO_IDX && page == PAGE_MENU) || (b == BTN_ENV_IDX && page == PAGE_ENV));
}
static void leds_avail(void)                        /* HOME and the patch buttons the patch uses glow dimly (GLO > SYSTEM > PANEL > LEDS) */
{
    int on = cfg.leds != 0;
    uint32_t b, used = panel_used();
    host_led_set(fm1_led_dim, BTN_HOME, on);
    for (b = 0; b < ENG_PANEL_BUTTONS; b++)
        host_led_set(fm1_led_dim, PANEL_BTN_ID[b], on && (used >> b & 1u));
    leds_panel();
}
/* MIDI out: the messages in order, as panel_test.c logs them (controls_effect.h reads them: a row whose effect is a note
 * or a control change sent) */
static uint8_t mlog[256][3];
static int mlen;
static void midi_send(uint32_t status, uint32_t d1, uint32_t d2)
{
    if (mlen < 256) {
        mlog[mlen][0] = (uint8_t)status;
        mlog[mlen][1] = (uint8_t)d1;
        mlog[mlen][2] = (uint8_t)d2;
        mlen++;
    }
}
static void midi_send_play(uint32_t b, uint32_t spp) { (void)b; (void)spp; }
static void m1_info(void) {}
#include "../src/live.c"
static int load_at(uint32_t p);
static int presets_stepped;                         /* PRESET's patch steps (controls_effect.h CE_PATCH) */
static void preset_step(int32_t d)
{
    uint32_t n;
    if (live_holds_preset())
        return;
    n = (uint32_t)(((int32_t)cur_preset + d % (int32_t)N_PRESETS + (int32_t)N_PRESETS) % (int32_t)N_PRESETS);
    (void)load_at(n);
    cur_preset = n;
    presets_stepped++;
    pv_gen++;
    screen_patch();
}
/* the slot PRESET turned d would load and its name (main.c's, for Save changes?) */
static uint32_t preset_peek(int32_t d, char *name)
{
    uint32_t n = (uint32_t)(((int32_t)cur_preset + (d > 0 ? 1 : -1) + (int32_t)N_PRESETS) % (int32_t)N_PRESETS);
    strncpy(name, PRESET_LIST[n].name, 20);
    name[20] = 0;
    return n;
}
static int saves;
static void save_state(void)                        /* main.c's, without the flash: its messages */
{
    saves++;
    m1_edited = 0;
    ui_msg("SAVED", 1500);
}
static void settings_store(void) {}
#include "../src/poly_edit.h"
static int poly_row_set(uint32_t mod, uint32_t field, int32_t v)
{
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
    leds_avail();                                   /* (main.c: the patch buttons it uses) */
    leds_octave();
    return 0;
}

/* what happened over the run, for the grader (STATE.json "trace"): each change of the transport, the pattern and song
 * entry each track plays, its passes, the song, the cue, the fill, recording, the undo and the page, with its time */
static uint32_t keys_held;
#define TRACE_MAX 6000u
static struct { uint32_t ms; char kind[6]; int a, b; } trace[TRACE_MAX];
static uint32_t trace_n, trace_lost, fill_free_ms, fill_free_at;
static uint32_t line_ms[4096];                          /* the time each action line began (its first: line 1) */
static void trace_add(const char *kind, int a, int b)
{
    if (trace_n >= TRACE_MAX) {
        trace_lost++;
        return;
    }
    trace[trace_n].ms = fm1_ms;
    strncpy(trace[trace_n].kind, kind, 5);
    trace[trace_n].a = a;
    trace[trace_n++].b = b;
}
static void trace_poll(void)
{
    static int was[13] = {-9, -9, -9, -9, -9, -9, -9, -9, -9, -9, -9, -9, -9}, pat[16], ent[16], pos[16], first = 1;
    int now[13], t, i, n = eng_steps_count();
    static const char *const K[13] = {"run", "song", "cue", "fill", "rec", "sr", "cin", "undo", "page", "pat", "arm", "quant", "once"};
    now[0] = eng_transport_running();
    now[1] = eng_song();
    now[2] = eng_song_cued();
    now[3] = eng_fill_on();
    now[4] = seq_rec;
    now[5] = sr_on;
    now[6] = seq_cin;
    now[7] = eng_undo_state();
    now[8] = page;
    now[9] = eng_pattern() + 1;
    now[10] = eng_armed();
    now[11] = (int)eng_rec_quantize_get();
    now[12] = eng_once_state();                         /* play once (SEQ + PLAY): 1 its count-in, 2 playing once */
    for (i = 0; i < 13; i++)
        if (now[i] != was[i]) {
            trace_add(K[i], now[i], i == 3 ? (panel_held || keys_held) : 0);
            was[i] = now[i];
        }
    if (now[3] == 2 && !panel_held && !keys_held) {     /* a latched fill playing with the hands off the panel */
        if (fill_free_at)
            fill_free_ms += fm1_ms - fill_free_at;
        fill_free_at = fm1_ms;
    } else
        fill_free_at = 0;
    for (t = 0; t < n && t < 16; t++) {
        static uint32_t hash[16], mute[16];
        int mod = eng_steps_module((uint32_t)t), p, e, q, nn, sel = eng_pattern();
        const uint32_t *w;
        uint32_t h = 2166136261u, m, r, nr;
        uint8_t rm[ENG_DRUM_LIST], rr[ENG_DRUM_LIST];
        if (mod < 0)
            continue;
        p = eng_pattern_playing((uint32_t)mod) + 1;
        e = eng_song_entry((uint32_t)mod);
        q = eng_steps_pos((uint32_t)mod);
        if (first || p != pat[t])
            trace_add("tpat", t, p);
        if (first || e != ent[t])
            trace_add("entry", t, e);
        if (now[0] && q >= 0 && pos[t] >= 0 && q < pos[t])
            trace_add("pass", t, p);                    /* (the playhead went round: a pass of the pattern it plays now) */
        pat[t] = p;
        ent[t] = e;
        pos[t] = q;
        nn = eng_pattern_notes((uint32_t)mod, sel > 0 && eng_pattern_has((uint32_t)mod, (uint32_t)sel) ? (uint32_t)sel : 0u, &w);
        for (i = 0; i < nn; i++)                        /* the selected pattern's notes changed (a hash of them) */
            h = (h ^ w[i]) * 16777619u;
        h = (h ^ (uint32_t)sel) & 0x7FFFFFFFu;
        if (first || h != hash[t])
            trace_add("notes", t, (int)h);
        hash[t] = h;
        m = eng_steps_muted((uint32_t)mod) ? 1u : 0u;      /* the track muted (bit 0) and its drum rows muted (bit 1 + row) */
        nr = eng_steps_drummap((uint32_t)mod) >= 0 ? eng_steps_rows((uint32_t)mod, rm, rr) : 0u;
        for (r = 0; r < nr && r < 30u; r++) {
            int note = eng_drummap_note(rm[r], rr[r]);
            if (note >= 0 && eng_steps_row_muted((uint32_t)mod, (uint32_t)note))
                m |= 2u << r;
        }
        if (first || m != mute[t])
            trace_add("mute", t, (int)m);
        mute[t] = m;
    }
    first = 0;
}

/* one turn of the main loop (as fm1_main) */
static void loop(void)
{
    panel_status();
    panel_edges(0, 0);
    seq_poll();
    panel_draw();
    trace_poll();
}

/* what is heard: the notes the tracks start, in order, and whether the output sounds */
static FILE *heard;
static int listening;
static int last_pos[16];
static int64_t beat_block = -1000000;            /* the last block a running track played an unmuted note (play along's heard beat) */
static uint32_t heard_n, blocks_done;
static double feel_late[512];                      /* each note heard: how late it sounds, in steps (feel_words) */
static uint8_t feel_odd[512];
static int32_t feel_bar[512];                      /* ... and the bar it falls in (transport bars) */
static uint32_t feel_n;
/* the timing of the notes heard i0 .. i1 - 1: 0 too few to tell, 1 even, 2 swung (every second note late), 3 loose */
static int feel_of(uint32_t i0, uint32_t i1)
{
    uint32_t i, odd = 0, odd_late = 0, even_off = 0, off = 0;
    if (i1 - i0 < 3u)
        return 0;
    for (i = i0; i < i1; i++) {
        double d = feel_late[i] < 0 ? -feel_late[i] : feel_late[i];
        off += d >= .08;
        if (feel_odd[i])
            odd++, odd_late += feel_late[i] >= .1 && feel_late[i] <= .7;
        else
            even_off += d >= .08;
    }
    if (!off)
        return 1;
    return odd && odd_late * 4u >= odd * 3u && even_off * 4u <= (i1 - i0 - odd) ? 2 : 3;
}
/* the timing a person hears in a listen's notes: one verdict when every bar sounds the same, else bar by bar (a roll
 * in the last bar is no shuffle in the groove) */
static const char *feel_words(void)
{
    static const char *const LONG[4] = {0, "even, every note on the beat grid", "swung: every second note comes late (a shuffle)",
                                        "loose: some notes come early or late"};
    static const char *const SHORT[4] = {"too few notes", "even", "swung", "loose"};
    static char out[400];
    uint32_t i0, i1, n = 0;
    int f[64], all = feel_of(0, feel_n), same = 1;
    char *p = out;
    for (i0 = 0; i0 < feel_n && n < 64u; i0 = i1, n++) {   /* (the notes come in order: each bar's are together) */
        for (i1 = i0; i1 < feel_n && feel_bar[i1] == feel_bar[i0]; i1++)
            ;
        f[n] = feel_of(i0, i1);
        same &= !n || f[n] == f[0];
    }
    if (n <= 1u || same)
        return LONG[n ? f[0] : all] ? LONG[n ? f[0] : all] : LONG[all];
    p += snprintf(p, sizeof out, "bar by bar");
    for (i0 = 0; i0 < n && p < out + sizeof out - 24; i0++)
        p += snprintf(p, (size_t)(out + sizeof out - p), "%s bar %u %s", i0 ? "," : ":", (unsigned)i0 + 1u, SHORT[f[i0]]);
    return out;
}
static void hear_tracks(void)
{
    (void)blocks_done;
    int t, n = eng_steps_count();
    for (t = 0; t < n && t < 16; t++) {
        int mod = eng_steps_module((uint32_t)t), pos, i, nn;
        const uint32_t *w;
        if (mod < 0)
            continue;
        pos = eng_steps_pos((uint32_t)mod);
        if (pos == last_pos[t])
            continue;
        last_pos[t] = pos;
        if (!eng_transport_running() || pos < 0)
            continue;
        nn = eng_steps_notes((uint32_t)mod, &w);
        for (i = 0; i < nn; i++)
            if ((int)(w[i] & 63u) == pos && (w[i] >> 19 & 127u) && !ENG_IS_TIME(w[i])) {   /* (a note: not its condition or timing word) */
                static const char *const NM[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
                uint32_t p = (w[i] >> 12) & 127u;
                if (!eng_steps_muted((uint32_t)mod) && !eng_steps_row_muted((uint32_t)mod, p))
                    beat_block = (int64_t)blocks_done;   /* (the running sequence played a note: a beat a person can count) */
                if (!listening)
                    continue;
                if (heard && heard_n < 512u) {
                    uint32_t tw = eng_steps_time((uint32_t)mod, (uint32_t)pos, p);
                    double late = (tw ? ENG_TIME_MICRO(tw) / 24.0 : 0.0)   /* where it sounds, in steps off the straight grid: */
                                + (pos & 1 ? steps_swing_of(steps_inst((uint32_t)mod), E.node[mod].trk) / (50.0 * ENG_ONE) : 0.0);   /* its micro timing, and swing on every second step */
                    if (feel_n < 512u) {
                        int32_t rt = eng_run_ticks();
                        feel_bar[feel_n] = rt >= 0 && eng_bar_ticks() ? rt / (int32_t)eng_bar_ticks() : 0;
                        feel_late[feel_n] = late, feel_odd[feel_n++] = (uint8_t)(pos & 1);
                    }
                    fprintf(heard, "%s%s%d", heard_n++ ? " " : "", NM[p % 12u], (int)p / 12 - 1);
                }
            }
    }
}
static double out_peak, out_energy;
/* what the output plays, for a person to hear (FM1_SIM_WAV): the actions from line FM1_SIM_WAV_FROM on, as 16-bit
 * stereo at the FM-1's rate, at USB audio's level (audio.c: MASTER's default gain and << 6 to 24 bit, then >> 8) */
static int16_t *wav_buf;
static uint32_t wav_n, wav_cap, wav_from;
static int cur_line;
static double wav_peak;
static void wav_add(const int32_t *l, const int32_t *r, uint32_t n)
{
    uint32_t j;
    if (!wav_from || cur_line < (int)wav_from)
        return;
    if (wav_n + n > wav_cap) {
        wav_cap = (wav_n + n) * 2u;
        wav_buf = realloc(wav_buf, wav_cap * 4u);
    }
    for (j = 0; j < n; j++, wav_n++) {
        int32_t a = l[j] >> 3, b = r[j] >> 3;
        double m = fabs((double)l[j]) + fabs((double)r[j]);
        if (m > wav_peak)
            wav_peak = m;
        wav_buf[2u * wav_n] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
        wav_buf[2u * wav_n + 1u] = (int16_t)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
    }
}
static void wav_write(const char *path)
{
    static const uint32_t RATE = 44118u;                /* (the FM-1's 44117.6 Hz) */
    uint8_t h[44];
    uint32_t bytes = wav_n * 4u, i;
    FILE *o;
    const uint32_t v[] = {0x46464952u, 36u + bytes, 0x45564157u, 0x20746d66u, 16u, 0x00020001u, RATE, RATE * 4u, 0x00100004u, 0x61746164u, bytes};
    if (!wav_n || wav_peak <= 1000.0 || !(o = fopen(path, "wb")))   /* (silence: no file, as listen says it) */
        return;
    for (i = 0; i < 11u; i++) {
        h[4u * i] = (uint8_t)v[i];
        h[4u * i + 1u] = (uint8_t)(v[i] >> 8);
        h[4u * i + 2u] = (uint8_t)(v[i] >> 16);
        h[4u * i + 3u] = (uint8_t)(v[i] >> 24);
    }
    fwrite(h, 1, 44, o);
    fwrite(wav_buf, 4, wav_n, o);
    fclose(o);
}
#define ACTION_MS 50u                                   /* the least time an action takes (main) */
/* the clock a person hears (play along, `phrase`): the sample the last tick fell on, the samples a tick, and the last
 * block that sounded */
static int64_t tick_last = -1;
static int32_t tick_len_now;
static int64_t loud_block = -1000000;           /* (none yet) */
/* how busy the sequence sounds (server.py's hits a bar): each note the tracks started while listening, from the engine's
 * own keys out (a muted track or drum row, or a trig condition that fails, starts none; each hit of a ratchet is one),
 * with the run tick of the block it sounded in, and the run ticks the window heard (busy_from -1: the transport started
 * in it, at tick 0) */
#define BUSY_MAX 2048u
static int32_t busy_tick[BUSY_MAX], busy_from = -2, busy_to = -1;
static uint8_t busy_trk[BUSY_MAX], busy_key[BUSY_MAX];
static uint32_t busy_n;
static void busy_reset(void)
{
    busy_n = 0;
    busy_from = -2, busy_to = -1;
}
static void busy_block(int32_t r0, int32_t r1)
{
    uint32_t e;
    if (r1 < 0)
        return;
    if (busy_from == -2 || r1 < busy_to)               /* (the first running block heard, or the transport started again:
                                                         * only the newest run counts) */
        busy_n = 0, busy_from = r0 >= 0 && r0 <= r1 ? r0 : -1;
    busy_to = r1;
    for (e = 0; e < E.nkev && busy_n < BUSY_MAX; e++)
        if (E.kev[e][1] & 0x80u)
            busy_tick[busy_n] = r1, busy_trk[busy_n] = E.kev[e][0] & 15u, busy_key[busy_n++] = E.kev[e][1] & 0x7Fu;
}
static void busy_write(FILE *f)
{
    uint32_t i;
    if (!f)
        return;
    fprintf(f, "ticks: %d %d %u\nhits:", busy_from == -2 ? 0 : busy_from, busy_to, (unsigned)eng_bar_ticks());
    for (i = 0; i < busy_n; i++)
        fprintf(f, " %d:%u:%u", (int)busy_tick[i], (unsigned)busy_trk[i], (unsigned)busy_key[i]);
    fprintf(f, "%s\n", busy_n ? "" : " (none)");
}

/* one block of 128 samples: the engine, the click, what is heard; the main loop's pass every 4th (i: the block's place) */
static void one_block(uint32_t i)
{
    static int32_t l[128], r[128];
    uint32_t j;
    int32_t r0 = eng_run_ticks();
    eng_render(l, r, 128);
    if (listening)
        busy_block(r0, eng_run_ticks());
    if (E.tick_off >= 0 && E.tick_n > 0) {
        tick_last = (int64_t)blocks_done * 128 + E.tick_off + (int64_t)(E.tick_n - 1) * E.tick_len;
        tick_len_now = E.tick_len;
    } else if (eng_once_state() == 1 && E.tick_n > 0 && E.tick_at >= 0) {   /* (a count-in from a stop: its ticks, the
                                                     * transport held, as its clicks fall: the clock's own, D-358) */
        tick_last = (int64_t)blocks_done * 128 + E.tick_at + (int64_t)(E.tick_n - 1) * E.tick_len;
        tick_len_now = E.tick_len;
    }
    (void)eng_click_mix(l, r, 128);                /* a count-in's click: on the speaker, as audio.c adds it (D-820) */
    for (j = 0; j < 128u; j++) {
        double a = fabs((double)l[j]) + fabs((double)r[j]);
        if (a > 1000.0)
            loud_block = (int64_t)blocks_done;
        if (listening && a > out_peak)
            out_peak = a;
        if (listening)
            out_energy += a * a;
    }
    wav_add(l, r, 128u);
    blocks_done++;
    hear_tracks();
    if (i % 4u == 3u) {
        fm1_ms += 10u;
        loop();
    }
}
static void run_ms(uint32_t ms)
{
    uint32_t blocks = ms * 48u / 128u, i;
    for (i = 0; i < blocks; i++)
        one_block(i);
    fm1_ms += 1u;
    loop();
}

/* a listen of ms: *whole its peak; how many separate sounds a person hears, read from the state (a sound made of the
 * output alone cannot be split by device): while it sounds, each armed device is one (an instrument and the track that
 * feeds it count once), and with none armed the keys' cables make one */
static uint32_t sounds_heard(double *whole);
static uint32_t count_sounds(uint32_t ms, double *whole)
{
    listening = 1;
    out_peak = out_energy = 0;
    run_ms(ms);
    return sounds_heard(whole);
}
static uint32_t sounds_heard(double *whole)         /* (since `listening` began: its peak, its sounds) */
{
    uint32_t d, n = 0;
    *whole = out_peak;
    if (out_peak <= 1000.0)
        return 0;
    pages_ensure();
    for (d = 0; d < pg_ndev; d++) {                     /* an armed instrument whose own track is armed too is that one sound */
        uint32_t tr = pg_dev[d].track;
        if (!mset_any(env_listeners(d)) || !env_armed(d))
            continue;
        n += !(tr < pg_ndev && tr != d && env_armed(tr));
    }
    return n ? n : 1u;
}

/* Playing along (tools/fm1_sim/server.py play_along): a phrase of keys at beats, played as a person in time plays it.
 * The person comes in where they hear the bar line: the count-in's (its clicks, and the screen counting) or, the transport
 * running, the next bar line of what plays (a note the sequence played in the last 1.7 s); with no beat to hear (stopped,
 * or running silent: an empty pattern, a muted track, a cancelled count-in's clicks), at once, counting the
 * tempo the screen shows. This reads the engine's clock only to know when that heard bar line falls, never what any
 * track holds: each note goes in as a key press at its time, and the firmware records it as it records a hand. Each press
 * and release lands a little early or late (about +-10 ms, at most 25), and now and then (1 in 20) a fumble of 40 to 70
 * ms, deterministic for the line (a replay plays it the same).
 *   phrase START B:L:K,K;B:L:K,K;...   START bar | now; B the beat (1 the bar's first, quarters in 4/4), L its length in
 *                                      beats, K the keys (1..27) */
static const char *phrase_came_in = "";           /* how the last phrase began (STATE.json "phrase_start") */
static uint32_t phrase_rng;
static double phrase_jitter(void)                 /* a person's timing error, in ms */
{
    double g = 0;
    int i;
    if (getenv("FM1_SIM_STEADY"))                   /* (a perfect hand: the self test's check of the clock alone) */
        return 0;
    for (i = 0; i < 4; i++) {                       /* (about normal: the sum of four uniforms) */
        phrase_rng = phrase_rng * 1664525u + 1013904223u;
        g += (double)(phrase_rng >> 8) / 16777216.0 - .5;
    }
    g *= 17.3;                                      /* (sd about 10 ms) */
    phrase_rng = phrase_rng * 1664525u + 1013904223u;
    if ((phrase_rng >> 8) % 20u == 0u) {
        phrase_rng = phrase_rng * 1664525u + 1013904223u;
        return (g < 0 ? -1 : 1) * (40.0 + (double)((phrase_rng >> 8) % 31u));
    }
    return g < -25 ? -25 : g > 25 ? 25 : g;
}
static int phrase(const char *spec, int line_no, uint32_t *ran)
{
    struct { int64_t at; int key, down; } ev[256];
    int n = 0, i, j, bars;
    char start[8] = "";
    const char *c;
    int64_t now = (int64_t)blocks_done * 128, grid0, until;
    double beat, spt;                               /* samples a beat, a tick */
    uint32_t bar = eng_bar_ticks(), bt = eng_beat_ticks(), k = 0, t0 = blocks_done;
    int panel = eng_find(T_FM1);
    int bpm = panel >= 0 ? (eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16 : 120;
    while (*spec == ' ')
        spec++;
    if (sscanf(spec, "%7s", start) != 1 || (strcmp(start, "bar") && strcmp(start, "now")))
        return -1;
    c = spec + strlen(start);
    phrase_rng = 2166136261u ^ (uint32_t)line_no * 16777619u;
    spt = (double)ENG_SR * 60.0 / ((clock_bpm() > 0 ? clock_bpm() : (uint32_t)(bpm > 0 ? bpm : 120)) * 24.0);   /* samples a
                                                     * tick, as the clock counts them (a remainder carried: not E.tick_len) */
    beat = spt * bt;
    bars = seq_cin == 3 ? seq_cin_bars : 1;
    if (!strcmp(start, "now")) {
        grid0 = now, phrase_came_in = "now";
    } else if (eng_once_state() == 1 && !eng_transport_running() && tick_last >= 0) {
        grid0 = tick_last + (int64_t)(((int64_t)bars * bar - eng_once_ticks()) * spt);   /* the count-in's downbeat: */
        grid0 = (grid0 / 128 + 1) * 128;            /* (the engine starts the transport with the block after its last tick) */
        phrase_came_in = "count-in";
    } else if (eng_transport_running() && tick_last >= 0 && (int64_t)blocks_done - loud_block < 600
               && (int64_t)blocks_done - beat_block < 600) {   /* (heard in the last 1.7 s, and a note of the running sequence among
                                                     * it: a click or a tail from before the transport started gives no bar line) */
        int32_t rt = eng_run_ticks();
        grid0 = tick_last + (int64_t)((bar - (uint32_t)rt % bar) * spt);   /* the next bar line */
        phrase_came_in = "bar";
    } else {
        grid0 = now, phrase_came_in = "no beat";
    }
    while (*c == ' ')
        c++;
    while (*c && n < 250) {
        double b, len;
        int used = 0, keys[10], nk = 0;
        if (sscanf(c, "%lf:%lf:%n", &b, &len, &used) < 2 || !used || b < 1 || b > 65 || len <= 0 || len > 16)
            return -1;
        c += used;
        while (nk < 10 && *c >= '0' && *c <= '9') {
            keys[nk] = atoi(c);
            if (keys[nk] < 1 || keys[nk] > 27)
                return -1;
            nk++;
            while (*c >= '0' && *c <= '9')
                c++;
            if (*c == ',')
                c++;
        }
        if (!nk || (*c && *c != ';' && *c != '\n' && *c != ' '))
            return -1;
        while (*c == ';' || *c == ' ' || *c == '\n')
            c++;
        for (i = 0; i < nk && n < 254; i++) {
            int64_t on = grid0 + (int64_t)((b - 1) * beat + phrase_jitter() * 48.0);   /* (48 samples: the simulator's ms) */
            int64_t off = grid0 + (int64_t)((b - 1 + len) * beat + phrase_jitter() * 48.0) - 600;   /* (let go a hair early) */
            if (on < now)
                on = now;
            if (off <= on)
                off = on + 128;
            ev[n].at = on, ev[n].key = keys[i], ev[n++].down = 1;
            ev[n].at = off, ev[n].key = keys[i], ev[n++].down = 0;
        }
    }
    for (i = 1; i < n; i++)                         /* in time order (a release before a press at the same time) */
        for (j = i; j > 0 && (ev[j - 1].at > ev[j].at || (ev[j - 1].at == ev[j].at && ev[j - 1].down && !ev[j].down)); j--) {
            int64_t a = ev[j].at; int kk = ev[j].key, d = ev[j].down;
            ev[j].at = ev[j - 1].at, ev[j].key = ev[j - 1].key, ev[j].down = ev[j - 1].down;
            ev[j - 1].at = a, ev[j - 1].key = kk, ev[j - 1].down = d;
        }
    until = n ? ev[n - 1].at : now;
    for (i = 0; i < n;) {
        while ((int64_t)blocks_done * 128 <= ev[i].at)   /* (the block the press falls in rendered first: it comes in
                                                          * after that block began, within 2.9 ms of its time) */
            one_block(k++);
        loop();                                     /* (the main loop runs between the blocks on the FM-1: it has seen the
                                                     * transport start, as it would before a hand's key) */
        for (; i < n && ev[i].at < (int64_t)blocks_done * 128; i++) {
            if (ev[i].down)
                keys_held |= 1u << (ev[i].key - 1);
            else
                keys_held &= ~(1u << (ev[i].key - 1));
            (void)panel_key((uint32_t)ev[i].key - 1u, ev[i].down, 0);
        }
        loop();
    }
    (void)until;
    *ran = (blocks_done - t0) * 128u / 48u;
    return 0;
}

/* which row of the controls table each action triggered (STATE.json "rows", tools/fm1_sim/measures.py): the row's effect
 * as panel_test.c checks it (controls_effect.h), on a snapshot before and after the action */
static int ct_step;                                 /* the step of the white key held (CE_STEP_RECORD_AT) */
#define CT_STEP ct_step
static int pal_requests, pal_saves;                 /* (no palette here: its counts stay 0) */
#define saved saves
static int sent(int from, uint32_t s, uint32_t a, uint32_t b)
{
    int i;
    for (i = from; i < mlen; i++)
        if (mlog[i][0] == s && mlog[i][1] == a && mlog[i][2] == b)
            return 1;
    return 0;
}
#include "controls_effect.h"
#undef saved

/* row i works in state s now: a line of either tab of s's sheet (listed, or left out of it) is the row's, and its
 * condition holds (as controls_test.h ct_applies) */
static int row_here(uint32_t i, uint32_t s)
{
    uint32_t t, u, c;
    const uint8_t *l;
    for (t = 0; t < 2u; t++)
        for (u = 0; u < 2u; u++)
            for (l = u ? CTL_UNLISTED[CTL_LAYOUT][t][s] : CTL_SHEET[CTL_LAYOUT][t][s]; *l != CTL_END; l++)
                if (CTL_LINE_ROW[*l] == i && (!((c = CTL_COND[*l]) & 127u) || !HC_FN[c & 127u]() != !(c >> 7)))
                    return 1;
    return 0;
}

/* an action line, as the rows' gestures name it: what it touched (a button's matrix id, an encoder, keys) and what was
 * held when it began */
typedef struct { int kind, id; uint32_t keys, held, keys_held; } ra_t;   /* kind: 0 none, 1 button down, 2 button up, 3 a tap,
                                                     * 4 a turn, 5 keys down, 6 keys up, 7 time (wait / listen), 8 a phrase */
static int part_matches(const ctl_part_t *p, const ra_t *x)
{
    uint32_t k, white = 0, black = 0, n = 0;
    if (p->kind == CK_BUTTON)
        return (x->kind >= 1 && x->kind <= 3) && x->id == p->id;
    if (p->kind == CK_ENCODER)
        return x->kind == 4 && x->id == p->id;
    if (p->kind == CK_KNOBS)
        return x->kind == 4 && x->id >= 2 && x->id <= 5 && (p->id >> (x->id - 2) & 1u);
    if (x->kind != 5 && x->kind != 6 && x->kind != 8)
        return 0;
    for (k = 0; k < 27u; k++)
        if (x->keys >> k & 1u) {
            n++;
            white |= seq_white(k) >= 0;
            black |= seq_black(k) >= 0 && (!p->n || seq_black(k) == p->n - 1);
        }
    switch (p->kind) {
    case CK_WHITE: return white;
    case CK_BLACK: return black;
    case CK_CHORD: return n >= 2u || x->kind == 8;
    case CK_TOP: return (x->keys >> 24) != 0;
    default: return n > 0u || x->kind == 8;   /* (CK_ANY, CK_KEYS) */
    }
}
static int row_matches(const ctl_row_t *r, const ra_t *x)
{
    uint32_t k, held = x->held, white_held = 0, black_held = 0;
    for (k = 0; k < 27u; k++)
        if (x->keys_held >> k & 1u) {
            white_held |= seq_white(k) >= 0;
            black_held |= seq_black(k) >= 0;
        }
    if (r->how == CW_HELD)                          /* (its button held while keys play: the keys are the action) */
        return (x->kind == 5 || x->kind == 8) && r->alt[0].kind == CK_BUTTON && (held >> r->alt[0].id & 1u);
    if (x->kind == 7)                               /* (time passing: a hold's rows, while their button is down) */
        return (r->how == CW_HOLD2S || r->how == CW_HOLD1S) && r->alt[0].kind == CK_BUTTON && (held >> r->alt[0].id & 1u);
    if (r->all) {                                   /* (buttons together: the last of them, the others held) */
        int mine = 0;
        for (k = 0; k < r->all; k++)
            if (part_matches(&r->alt[k], x))
                mine = 1;
            else if (r->alt[k].kind != CK_BUTTON || !(held >> r->alt[k].id & 1u))
                return 0;
        return mine;
    }
    for (k = 0; k < r->nalt; k++)
        if (part_matches(&r->alt[k], x))
            break;
    if (k == r->nalt)
        return 0;
    if (x->kind >= 1 && x->kind <= 3)
        held &= ~(1u << x->id);                     /* (the button itself) */
    if (r->hold == CH_NONE)
        return !held;
    if (r->hold == CH_STEP)
        return white_held;
    if (r->hold == CH_ROW)
        return black_held;
    return (held >> r->hold & 1u) != 0;
}
#define ROWS_MAX 4096u
static struct { uint16_t line, row; } rows_hit[ROWS_MAX];
static uint32_t rows_n;
static ct_snap_t row_before;
static uint32_t row_state;
static ra_t row_act;
static void rows_begin(const ra_t *x)                /* before an action line: the snapshot and the state it began in */
{
    uint32_t k;
    row_act = *x;
    ct_mod = seq_module();
    ct_step = -1;
    for (k = 0; k < 27u; k++)
        if ((x->keys_held | x->keys) >> k & 1u && seq_white(k) >= 0) {
            ct_step = seq_white(k);
            break;
        }
    row_state = help_state();
    ct_pre_dev = pg_cur_dev, ct_pre_pg = pg_cur_page;
    ct_held_lpg = seq_lpg;
    ct_take(&row_before);
}
/* the screen each action left (STATE.json "screens", for lostness: Smith 1996): the controls sheet's state, the page,
 * the device in focus and its page, and the card showing; one entry each time it changes */
#define SCREENS_MAX 4096u
static struct { uint16_t line; uint8_t st, page, dev, dpg, card; } screens[SCREENS_MAX];
static uint32_t screens_n;
static void screen_note(int line)
{
    uint8_t st = (uint8_t)help_state(), pg = (uint8_t)page, dv, dp, cd = help_on;
    pages_ensure();
    dv = (uint8_t)pg_cur_dev, dp = (uint8_t)pg_cur_page;
    if (screens_n && screens[screens_n - 1].st == st && screens[screens_n - 1].page == pg && screens[screens_n - 1].dev == dv
        && screens[screens_n - 1].dpg == dp && screens[screens_n - 1].card == cd)
        return;
    if (screens_n < SCREENS_MAX) {
        screens[screens_n].line = (uint16_t)line;
        screens[screens_n].st = st, screens[screens_n].page = pg, screens[screens_n].dev = dv;
        screens[screens_n].dpg = dp, screens[screens_n++].card = cd;
    }
}
static void rows_end(int line)                       /* after it: each row that works there, whose gesture it was, and
                                                     * whose effect happened */
{
    ct_snap_t after;
    uint32_t i;
    screen_note(line);
    if (!row_act.kind)
        return;
    ct_take(&after);
    for (i = 0; i < CTL_NROWS && rows_n < ROWS_MAX; i++) {
        const ctl_row_t *r = &CTL_ROW[i];
        if (row_matches(r, &row_act) && row_here(i, row_state) && ct_effect(r->effect, &row_before, &after)) {
            rows_hit[rows_n].line = (uint16_t)line;
            rows_hit[rows_n++].row = (uint16_t)i;
        }
    }
}

/* the texts on the screen as the firmware drew them (screen_text.h, the link's SCREEN command), for the owner's glance
 * (tools/fm1_sim/perceive.py): each text's box (h: its font's height), its ink and paper from the frame buffer inside
 * that box (the two commonest colours there), the screen's commonest colour, the card showing (the quick start, the
 * controls sheet, the GUIDE) and how long the top bar's message and a toast still show */
static uint32_t lum565(uint16_t c)
{
    return ((c >> 11 & 31u) * 255u / 31u * 299u + (c >> 5 & 63u) * 255u / 63u * 587u + (c & 31u) * 255u / 31u * 114u) / 1000u;
}
static uint16_t box_colours(uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint16_t *ink)
{
    static uint16_t col[64];
    static uint32_t cnt[64];
    uint32_t n = 0, x, y, k, a = 0, b = 0;
    for (y = y0; y < y0 + h && y < 240u; y++)
        for (x = x0; x < x0 + w && x < 240u; x++) {
            uint16_t c = fb[y * 240u + x];
            for (k = 0; k < n && col[k] != c; k++)
                ;
            if (k == n && n < 64u)
                col[n] = c, cnt[n++] = 0;
            if (k < n)
                cnt[k]++;
        }
    for (k = 1; k < n; k++)
        if (cnt[k] > cnt[a])
            a = k;
    b = a;
    for (k = 0; k < n; k++)                         /* (the ink: the commonest colour of those most unlike the paper) */
        if (k != a && (b == a || cnt[k] * (1u + (uint32_t)abs((int)lum565(col[k]) - (int)lum565(col[a])))
                                 > cnt[b] * (1u + (uint32_t)abs((int)lum565(col[b]) - (int)lum565(col[a])))))
            b = k;
    *ink = n ? col[b] : 0;
    return n ? col[a] : 0;
}
static void json_str(FILE *f, const char *s);
static void drawn_write(const char *path)
{
    uint8_t idx[SCR_N];
    uint32_t n = scr_list(idx), i, bgl;
    uint16_t ink, paper, bg = box_colours(0, 0, 240, 240, &ink);
    FILE *f = path ? fopen(path, "w") : 0;
    if (!f)
        return;
    bgl = lum565(bg);
    fprintf(f, "{\"bg\": %u, \"card\": \"%s\", \"msg_ms\": %d, \"toast_ms\": %d, \"msg\": ", (unsigned)bgl,
            help_on == HELP_QUICK ? "quick start" : help_on == HELP_SHEET ? "controls sheet" : page == PAGE_MENU && menu_pg == MP_GUIDE ? "guide" : "",
            msg_until && fm1_ms < msg_until ? (int)(msg_until - fm1_ms) : 0, toast_until && fm1_ms < toast_until ? (int)(toast_until - fm1_ms) : 0);
    json_str(f, msg_until && fm1_ms < msg_until ? msg_text : "");
    fprintf(f, ", \"texts\": [");
    for (i = 0; i < n; i++) {
        const scr_text_t *t = &scr_text[idx[i]];
        paper = box_colours(t->x, t->y, t->w, t->h, &ink);
        fprintf(f, "%s\n  {\"x\": %u, \"y\": %u, \"w\": %u, \"h\": %u, \"ink\": %u, \"paper\": %u, \"s\": ", i ? "," : "", (unsigned)t->x,
                (unsigned)t->y, (unsigned)t->w, (unsigned)t->h, (unsigned)lum565(ink), (unsigned)lum565(paper));
        json_str(f, t->s);
        fprintf(f, "}");
    }
    fprintf(f, "\n]}\n");
    fclose(f);
}

static const char *const BTN_NAMES[14] = {"OCT-", "OCT+", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"};
static int btn_id(const char *s)
{
    int i;
    for (i = 0; i < 14; i++)
        if (!strcmp(s, BTN_NAMES[i]))
            return i;
    return -1;
}
static const char *const KNOB_NAMES[7] = {"SELECT", "ALGO", "K1", "K2", "K3", "K4", "PRESET"};
static int knob_id(const char *s)
{
    int i;
    for (i = 0; i < 7; i++)
        if (!strcmp(s, KNOB_NAMES[i]))
            return i;
    return -1;
}

static void btn(int id, int down)
{
    if (down) {
        panel_held |= 1u << id;
        panel_edges(1u << id, 0);
    } else {
        panel_held &= ~(1u << id);
        panel_edges(0, 1u << id);
    }
    loop();
}

/* device d's preset now, by name ("" none or no presets) */
static const char *dev_preset(uint32_t d)
{
    static char nm[17];
    uint32_t n = dp_list(d);
    int c = n ? dp_current(d, n) : -1;
    nm[0] = 0;
    if (c >= 0 && dp_entry(pr_list[c], nm) < 0)
        nm[0] = 0;
    return nm;
}

static void write_ppm(const char *path)
{
    FILE *o = fopen(path, "wb");
    uint32_t i;
    if (!o)
        return;
    fprintf(o, "P6\n240 240\n255\n");
    for (i = 0; i < 240u * 240u; i++) {
        uint16_t c = fb[i];
        fputc((c >> 11 & 31) * 255 / 31, o);
        fputc((c >> 5 & 63) * 255 / 63, o);
        fputc((c & 31) * 255 / 31, o);
    }
    fclose(o);
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++)
        if (*s == '"' || *s == '\\')
            fprintf(f, "\\%c", *s);
        else if ((unsigned char)*s >= 32u)
            fputc(*s, f);
    fputc('"', f);
}

/* a pattern's notes as the grader reads them: step, length in steps, pitch, velocity, chance code (31: a condition),
 * condition (track.ts COND_*: 0 none, 1 FILL, 65 NOT FILL, bits 0..2 A - 1 and 3..5 B - 1 of A:B), ratchet (6: a flam)
 * and micro timing in 24ths of a step */
static void write_notes(FILE *f, const uint32_t *w, int nn)
{
    int i, j, k = 0;
    fputc('[', f);
    for (i = 0; i < nn; i++) {
        uint32_t x = w[i], cond = 0, ratchet = 1;
        int32_t micro = 0;
        if (!(x >> 19 & 127u) || ENG_IS_TIME(x))
            continue;                                   /* (a condition or timing word: its note's) */
        for (j = i + 1; j < nn && j <= i + 2; j++) {
            if (((w[j] ^ x) & 0x7F03Fu) || (w[j] >> 19 & 127u))
                break;
            if (ENG_IS_TIME(w[j])) {
                ratchet = ENG_TIME_RATCHET(w[j]);
                micro = ENG_TIME_MICRO(w[j]);
            } else
                cond = ENG_COND_OF(w[j]);
        }
        fprintf(f, "%s{\"s\": %u, \"l\": %u, \"n\": %u, \"v\": %u, \"ch\": %u, \"c\": %u, \"r\": %u, \"m\": %d}", k++ ? ", " : "",
                (unsigned)(x & 63u), (unsigned)((x >> 6 & 63u) + 1u), (unsigned)(x >> 12 & 127u), (unsigned)(x >> 19 & 127u),
                (unsigned)(x >> 26 & 31u), (unsigned)cond, (unsigned)ratchet, (int)micro);
    }
    fputc(']', f);
}

/* the sequencer as the grader reads it: each track's own rows, its patterns (their own length, rate and swing, and what
 * they play), the songs, recording, the fill, the undo, the settings and the pattern store */
static void write_seq(FILE *f)
{
    static const char *const RATE[9] = {"1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/2", "1/64"};
    int t, s, k, n = eng_steps_count();
    uint32_t d, p;
    fprintf(f, "  \"tracks\": [");
    for (t = 0; t < n; t++) {
        int mod = eng_steps_module((uint32_t)t), nn, map, trk;
        int32_t tl, tr, ts;
        const uint32_t *w;
        const char *name = "";
        char nm[40];
        uint8_t rm[ENG_DRUM_LIST], rr[ENG_DRUM_LIST];
        uint32_t nrows, r;
        if (mod < 0)
            continue;
        for (d = 0; d < pg_ndev; d++)
            if (pg_dev[d].module == mod) {
                uint32_t c;
                for (c = 0; c < pg_dev[d].nlen && c < sizeof nm - 1u; c++)
                    nm[c] = pg_dev[d].name[c];
                nm[c] = 0;
                name = nm;
            }
        map = eng_steps_drummap((uint32_t)mod);
        trk = E.node[mod].trk;
        tl = clampi(round_q16(steps_inst((uint32_t)mod)->eff[STEPS_P_LEN]), 1, TRACK_STEPS);   /* (as it plays: a macro's */
        tr = clampi(round_q16(steps_inst((uint32_t)mod)->eff[STEPS_P_RATE]), 0, 8);          /* row, the 909 Kit's SHUFFLE, */
        ts = round_q16(steps_inst((uint32_t)mod)->eff[STEPS_P_SWING]);                         /* moves them there) */
        fprintf(f, "%s\n    {\"index\": %d, \"module\": %d, \"name\": ", t ? "," : "", t, mod);
        json_str(f, name);
        fprintf(f, ", \"kind\": \"%s\", \"length\": %d, \"rate\": \"%s\", \"swing\": %d, \"gate\": %d, \"dir\": %d,\n     \"muted\": %d, \"playing\": %d, \"queued\": %d, \"pos\": %d, \"song_entry\": %d,\n     \"rows\": [",
                map >= 0 ? "drum" : "roll", tl, RATE[tr], (int)ts, (int)round_q16(eng_get_param((uint32_t)mod, STEPS_P_GATE)),
                (int)round_q16(eng_get_param((uint32_t)mod, STEPS_P_DIR)), eng_steps_muted((uint32_t)mod), eng_pattern_playing((uint32_t)mod) + 1,
                eng_pattern_queued((uint32_t)mod) + 1, eng_steps_pos((uint32_t)mod), eng_song_entry((uint32_t)mod));
        nrows = map >= 0 ? eng_steps_rows((uint32_t)mod, rm, rr) : 0u;
        for (r = 0; r < nrows; r++) {
            int note = eng_drummap_note(rm[r], rr[r]);
            char rn[24];
            drum_row_name(rm, rr, r, rn);
            fprintf(f, "%s{\"note\": %d, \"name\": ", r ? ", " : "", note);
            json_str(f, rn);
            fprintf(f, ", \"muted\": %d}", note >= 0 ? eng_steps_row_muted((uint32_t)mod, (uint32_t)note) : 0);
        }
        fprintf(f, "],\n     \"patterns\": {");
        for (p = 0, k = 0; p < ENG_PATTERNS; p++) {
            uint32_t own_len, own_rt, own_sw;
            if (p && !eng_pattern_has((uint32_t)mod, p))
                continue;
            own_len = p ? E.pat_len[trk][p] : 0u;
            own_rt = p ? E.pat_rate[trk][p] & 15u : 15u;
            own_sw = p ? (uint32_t)E.pat_rate[trk][p] >> 4 : 15u;
            nn = eng_pattern_notes((uint32_t)mod, p, &w);
            fprintf(f, "%s\n      \"%u\": {\"own_length\": %u, \"own_rate\": %s%s%s, \"own_swing\": %d, \"length\": %d, \"rate\": \"%s\", \"swing\": %d, \"swing8\": %d, \"notes\": ",
                    k++ ? "," : "", (unsigned)p + 1u, (unsigned)own_len, own_rt < 9u ? "\"" : "", own_rt < 9u ? RATE[own_rt] : "null", own_rt < 9u ? "\"" : "",
                    own_sw < ENG_SWINGS ? (int)ENG_SWING_PCT(own_sw) : 0, own_len ? (int)own_len : (int)tl,
                    RATE[own_rt < 9u ? own_rt : (uint32_t)tr], own_sw < ENG_SWINGS ? (int)ENG_SWING_PCT(own_sw) : (int)ts,
                    eng_swing8((uint32_t)mod, p) > 0);   /* (SWING NOTE 8THS: the swing moves the off-beat eighths, #1930) */
            write_notes(f, w, nn > 0 ? nn : 0);
            fputc('}', f);
        }
        fprintf(f, "}}");
    }
    fprintf(f, "\n  ],\n  \"song\": %d, \"song_shown\": %d, \"song_cued\": %d,\n  \"songs\": [", eng_song(), (int)song_sel + 1, eng_song_cued());
    for (s = 0; s < ENG_SONGS; s++) {
        fprintf(f, "%s[", s ? ", " : "");
        for (k = 0; k < eng_song_len((uint32_t)s); k++) {
            int e = eng_song_get((uint32_t)s, (uint32_t)k);
            fprintf(f, "%s{\"pattern\": %u, \"shift\": %d, \"repeat\": %u}", k ? ", " : "", ENG_SONG_PAT((uint32_t)e & 255u) + 1u,
                    (int)(int8_t)(e >> 8), ENG_SONG_REP((uint32_t)e & 255u));
        }
        fputc(']', f);
    }
    fprintf(f, "],\n  \"recording\": %d, \"step_record\": %d, \"count_in_now\": %d, \"fill\": %d, \"undo\": \"%s\",\n", seq_rec, sr_on, seq_cin,
            eng_fill_on(), (const char *const[]){"none", "undo", "redo", "too big"}[eng_undo_state() & 3]);
    fprintf(f, "  \"phrase_start\": \"%s\",\n", phrase_came_in);
    fprintf(f, "  \"quantize\": \"%s\", \"count_in\": %u, \"armed_module\": %d,\n  \"store\": [", cfg.quantize == ENG_QUANT_OFF ? "OFF" : cfg.quantize == ENG_QUANT_HALF ? "50%" : "100%",
            (unsigned)cfg.count_in, eng_armed());
    {
        pt_info_t in;
        uint32_t after = 0;
        k = 0;
        while (pt_on && k < 200 && !pt_next(after, &in)) {
            fprintf(f, "%s", k++ ? ", " : "");
            json_str(f, in.name);
            after = in.id;
        }
    }
    fprintf(f, "],\n");
}
/* the panel's LEDs as the owner sees them (host_ui.h's arrays, lit as main.c lights them): each one not dark, by name
 * (the buttons; KEY n for the keys' LEDs, 1..27): "lit", "breathing" (PLAY: "green, breathing" while the transport runs;
 * lit alone, it is red), "half lit", "glowing dimly" */
static void write_leds(FILE *f)
{
    uint32_t id, k = 0;
    fprintf(f, "  \"leds\": {");
    for (id = 0; id < 41u; id++) {
        uint32_t p = id % FM1_NCOL, bit = 1u << (id / FM1_NCOL + 1u);
        const char *st = fm1_led[p] & bit ? (id == BTN_PLAY ? "red" : "lit") : fm1_led_breath[p] & bit ? (id == BTN_PLAY ? "green, breathing" : "breathing")
                       : fm1_led_mid[p] & bit ? "half lit" : fm1_led_dim[p] & bit ? "glowing dimly" : 0;
        char nm[12];
        if (!st)
            continue;
        if (id < 14u)
            snprintf(nm, sizeof nm, "%s", BTN_NAMES[id]);
        else
            snprintf(nm, sizeof nm, "KEY %u", (unsigned)(id - 13u));
        fprintf(f, "%s\"%s\": \"%s\"", k++ ? ", " : "", nm, st);
    }
    fprintf(f, "},\n");
}
static void write_trace(FILE *f)
{
    uint32_t i;
    fprintf(f, "  \"fill_hands_off_ms\": %u, \"trace_lost\": %u,\n  \"trace\": [", (unsigned)fill_free_ms, (unsigned)trace_lost);
    for (i = 0; i < trace_n; i++)
        fprintf(f, "%s[%u, \"%s\", %d, %d]", i ? ", " : "", (unsigned)trace[i].ms, trace[i].kind, trace[i].a, trace[i].b);
    fprintf(f, "],\n  \"line_ms\": [");
    for (i = 0; i < (uint32_t)cur_line && i < 4096u; i++)
        fprintf(f, "%s%u", i ? ", " : "", (unsigned)line_ms[i]);
    fprintf(f, "]\n");
}

static void write_state(const char *path, int ok_lines, int bad_line)
{
    FILE *f = fopen(path, "w");
    uint32_t d;
    if (!f)
        return;
    pages_ensure();
    fprintf(f, "{\n  \"layout\": \"%s\",\n  \"actions_applied\": %d,\n  \"bad_action_line\": %d,\n  \"patch_slot\": %u,\n  \"patch\": ", CTL_LAYOUT_NAME[CTL_LAYOUT],
            ok_lines, bad_line, (unsigned)cur_preset + 1u);   /* (layout: the controls in use, FM1_SIM_LAYOUT) */
    json_str(f, patch_label);
    fprintf(f, ",\n  \"page\": %u,\n  \"card\": %u,\n  \"menu_page\": %u,\n  \"octave\": %d,\n", (unsigned)page, (unsigned)help_on, (unsigned)menu_pg, (int)octave);
    {
        int panel = eng_find(T_FM1);
        fprintf(f, "  \"tempo\": %d,\n", panel >= 0 ? (eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16 : -1);
    }
    fprintf(f, "  \"tempo_global\": %u,\n  \"transport_running\": %d,\n  \"pattern\": %d,\n  \"saves\": %d,\n", (unsigned)eng_tempo_global_get(), eng_transport_running(), eng_pattern() + 1, saves);
    fprintf(f, "  \"focus_device\": ");
    if (pg_cur_dev < pg_ndev)
        fprintf(f, "%u", (unsigned)pg_cur_dev);
    else
        fprintf(f, "null");
    fprintf(f, ",\n  \"devices\": [");
    for (d = 0; d < pg_ndev; d++) {
        char nm[40];
        uint32_t k;
        for (k = 0; k < pg_dev[d].nlen && k < sizeof nm - 1u; k++)
            nm[k] = pg_dev[d].name[k];
        nm[k] = 0;
        fprintf(f, "%s\n    {\"name\": ", d ? "," : "");
        json_str(f, nm);
        fprintf(f, ", \"fed_by\": %d", pg_dev[d].track < pg_ndev && pg_dev[d].track != d ? (int)pg_dev[d].track : -1);
        fprintf(f, ", \"type\": %d, \"key_source\": %d, \"armed\": %d, \"preset\": ", pg_dev[d].module >= 0 ? eng_type((uint32_t)pg_dev[d].module) : -1,
                pg_dev[d].module >= 0 && (eng_type((uint32_t)pg_dev[d].module) == T_STEPS || eng_type((uint32_t)pg_dev[d].module) == T_ARP), env_armed(d));
        json_str(f, dev_preset(d));
        fputc('}', f);
    }
    fprintf(f, "\n  ],\n");
    write_seq(f);
    write_leds(f);
    {                                                   /* the rows each action line triggered (rows_end) */
        uint32_t i;
        fprintf(f, "  \"rows\": [");
        for (i = 0; i < rows_n; i++)
            fprintf(f, "%s[%u, \"%s\"]", i ? ", " : "", (unsigned)rows_hit[i].line, CTL_ROW[rows_hit[i].row].id);
        fprintf(f, "],\n  \"screens\": [");
        for (i = 0; i < screens_n; i++)
            fprintf(f, "%s[%u, \"%s/%u/%u/%u/%u\"]", i ? ", " : "", (unsigned)screens[i].line, HS_NAME[screens[i].st], (unsigned)screens[i].page,
                    (unsigned)screens[i].dev, (unsigned)screens[i].dpg, (unsigned)screens[i].card);
        fprintf(f, "],\n");
    }
    write_trace(f);
    fprintf(f, "}\n");
    fclose(f);
}

/* one action line, numbered lineno: 0 done, 1 nothing to do (a blank line, a comment), -1 refused (it did nothing) */
static int n_ok;
static int do_line(const char *line, int lineno)
{
    char verb[16] = "", arg[32] = "";
    long num = 0;
    int k, got;
    uint32_t ran = 0;                                   /* the engine time this action ran (a wait's, a listen's) */
    cur_line = lineno;
    if (lineno <= 4096)
        line_ms[lineno - 1] = fm1_ms;
    got = sscanf(line, "%15s %31s %ld", verb, arg, &num);
    if (got < 1 || verb[0] == '#')
        return 1;
    {                                                   /* (which row of the controls table it triggers: rows_end below) */
        ra_t x = {0, -1, 0, panel_held, keys_held};
        if (!strcmp(verb, "press") || !strcmp(verb, "down") || !strcmp(verb, "up"))
            x.kind = verb[0] == 'p' ? 3 : verb[0] == 'd' ? 1 : 2, x.id = btn_id(arg);
        else if (!strcmp(verb, "turn"))
            x.kind = 4, x.id = knob_id(arg);
        else if (!strncmp(verb, "key", 3)) {
            const char *c = arg;
            x.kind = strstr(verb, "down") ? 5 : 6;
            while (*c) {
                int kk = atoi(c);
                if (kk >= 1 && kk <= 27)
                    x.keys |= 1u << (kk - 1);
                while (*c >= '0' && *c <= '9')
                    c++;
                if (*c)
                    c++;
            }
        } else if (!strcmp(verb, "wait") || !strcmp(verb, "listen"))
            x.kind = 7;
        else if (!strcmp(verb, "phrase"))
            x.kind = 8;
        if (x.kind >= 1 && x.kind <= 4 && x.id < 0)
            x.kind = 0;
        rows_begin(&x);
    }
    if (!strcmp(verb, "phrase")) {                      /* (heard while it plays, as a listen: the owner's ears are on) */
        double whole = 0;
        uint32_t sounds;
        heard_n = feel_n = 0, busy_reset();
        listening = 1;
        out_peak = out_energy = 0;
        if (heard)
            fprintf(heard, "notes: ");
        fflush(heard);
        if (phrase(line + 6, lineno, &ran) < 0)
            return -1;
        sounds = sounds_heard(&whole);
        if (heard)
            fprintf(heard, "%s\npeak: %.0f\nsounds: %u\nfeel: %s\n", heard_n ? "" : "(none)", whole, (unsigned)sounds, feel_words() ? feel_words() : "-");
        busy_write(heard);
        listening = 0;
    } else if (!strcmp(verb, "press") && (k = btn_id(arg)) >= 0) {
        btn(k, 1);
        fm1_ms += 60u;
        btn(k, 0);
    } else if (!strcmp(verb, "down") && (k = btn_id(arg)) >= 0) {
        btn(k, 1);
    } else if (!strcmp(verb, "up") && (k = btn_id(arg)) >= 0) {
        btn(k, 0);
    } else if (!strcmp(verb, "turn") && (k = knob_id(arg)) >= 0 && got == 3 && num != 0) {
        int32_t st[7] = {0};
        long s = num > 0 ? 1 : -1, i;
        for (i = 0; i != num; i += s) {                 /* one click a turn, 120 ms apart: no acceleration */
            memset(st, 0, sizeof st);
            st[k] = (int32_t)s;
            fm1_ms += 120u;
            panel_encoders(st);
            loop();
        }
    } else if ((!strcmp(verb, "keydown") || !strcmp(verb, "keyup")) && (k = atoi(arg)) >= 1 && k <= 27) {
        int down = verb[3] == 'd';
        if (down)
            keys_held |= 1u << (k - 1);
        else
            keys_held &= ~(1u << (k - 1));
        (void)panel_key((uint32_t)k - 1u, down, 0);
        loop();
    } else if ((!strcmp(verb, "keysdown") || !strcmp(verb, "keysup")) && got >= 2) {
        int down = verb[4] == 'd', ks[27], nk = 0, i;
        const char *c = arg;
        while (*c && nk < 27) {                         /* (the list checked first: a bad one presses nothing) */
            ks[nk] = atoi(c);
            if (ks[nk] < 1 || ks[nk] > 27)
                break;
            nk++;
            while (*c >= '0' && *c <= '9')
                c++;
            if (*c != ',' && *c)
                break;
            if (*c)
                c++;
        }
        if (*c || !nk)
            return -1;
        for (i = 0; i < nk; i++) {
            if (down)
                keys_held |= 1u << (ks[i] - 1);
            else
                keys_held &= ~(1u << (ks[i] - 1));
            (void)panel_key((uint32_t)ks[i] - 1u, down, 0);
        }
        loop();
    } else if ((!strcmp(verb, "wait") || !strcmp(verb, "listen")) && (k = atoi(arg)) > 0 && k <= 60000) {
        heard_n = feel_n = 0, busy_reset();
        ran = (uint32_t)k;
        if (verb[0] == 'l') {
            double whole = 0;
            uint32_t sounds;
            if (heard)
                fprintf(heard, "notes: ");
            fflush(heard);
            sounds = count_sounds((uint32_t)k, &whole);
            if (heard)
                fprintf(heard, "%s\npeak: %.0f\nsounds: %u\nfeel: %s\n", heard_n ? "" : "(none)", whole, (unsigned)sounds, feel_words() ? feel_words() : "-");
            busy_write(heard);
        } else {
            listening = 0;
            run_ms((uint32_t)k);
        }
        listening = 0;
    } else
        return -1;
    n_ok++;
    rows_end(lineno);
    if (ran < ACTION_MS)                                /* (#582: every action at least ACTION_MS of time, the engine running,
                                                         * before the next: no hand is faster, and a key in the same pass as
                                                         * the SEL that armed its device found it not yet armed) */
        run_ms(ACTION_MS - ran);
    return 0;
}

/* after the last line: the screen, the state, the sound, what is heard going on and the settled screen (their paths: the
 * screen's, the state's, the settled screen's (0 none), and FM1_SIM_DRAWN, _DRAWN_SETTLED, _WAV, _NOW); returns the exit
 * code. It moves the session's time on (20 ms, and the settle): --serve runs it in a copy of the process */
static int finish(const char *ppm, const char *state, const char *settled, int bad)
{
    run_ms(20);
    write_ppm(ppm);
    drawn_write(getenv("FM1_SIM_DRAWN"));
    write_state(state, n_ok, bad);
    if (wav_from)
        wav_write(getenv("FM1_SIM_WAV"));
    wav_from = 0;                                       /* (the settled screen below is only shown, never heard) */
    if (getenv("FM1_SIM_NOW")) {                        /* what a person hears going on after the action (a person hears all
                                                         * the time): the next 2 s, in a copy of this run, so the settled
                                                         * screen below is the same with it or without */
        pid_t pid;
        fflush(0);                                      /* (nothing buffered for both copies to write) */
        pid = fork();
        if (pid == 0) {
            double whole = 0;
            uint32_t sounds;
            if (heard)
                fclose(heard);
            heard = fopen(getenv("FM1_SIM_NOW"), "w");
            heard_n = feel_n = 0, busy_reset();
            if (heard)
                fprintf(heard, "notes: ");
            sounds = count_sounds(1500u, &whole);
            if (heard)
                fprintf(heard, "%s\npeak: %.0f\nsounds: %u\nfeel: %s\n", heard_n ? "" : "(none)", whole, (unsigned)sounds, feel_words() ? feel_words() : "-");
            {                                           /* ... and its last half second: a tail dying away ends silent */
                FILE *h = heard;
                double end = 0;
                heard = 0;
                (void)count_sounds(500u, &end);
                if (h)
                    fprintf(h, "end_peak: %.0f\n", end), busy_write(h), fclose(h);   /* (how busy: over the whole 2 s) */
            }
            _exit(0);
        }
        if (pid > 0)
            waitpid(pid, 0, 0);
    }
    if (settled) {                                      /* the screen settled: messages and banners gone, nothing touched
                                                         * (only shown: the session's own time does not move on) */
        static uint16_t was[240 * 240];
        uint32_t t, still = 0;
        FILE *h = heard;
        heard = 0;
        for (t = 0; t < 6000u && still < 300u; t += 100u) {
            memcpy(was, fb, sizeof fb);
            run_ms(100);
            still = (!msg_until || fm1_ms >= msg_until) && (!toast_until || fm1_ms >= toast_until) && !memcmp(was, fb, sizeof fb)
                  ? still + 100u : 0u;                  /* (the top bar's message, a toast such as the patch's banner) */
        }
        heard = h;
        write_ppm(settled);
        drawn_write(getenv("FM1_SIM_DRAWN_SETTLED"));
    }
    if (heard)
        fclose(heard);
    heard = 0;
    return bad ? 3 : 0;
}

/* a field of a --serve command: key=value among the tab-separated words of cmd ('' when absent) */
static const char *serve_arg(const char *cmd, const char *key, char *out, size_t size)
{
    size_t n = strlen(key);
    const char *c = cmd;
    out[0] = 0;
    while ((c = strchr(c, '\t'))) {
        c++;
        if (!strncmp(c, key, n) && c[n] == '=') {
            size_t k = strcspn(c + n + 1, "\t\n");
            if (k >= size)
                k = size - 1;
            memcpy(out, c + n + 1, k);
            out[k] = 0;
            break;
        }
    }
    return out;
}
static void serve_env(const char *name, const char *v)
{
    if (v[0])
        setenv(name, v, 1);
    else
        unsetenv(name);
}

/* fm1_sim --serve: the session kept running in one process, so each step plays only its own lines (tools/fm1_sim/server.py).
 * stdin, one step at a time:
 *   @begin<TAB>heard=PATH<TAB>wav=PATH     (the step's heard file and sound: each empty for none)
 *   ACTION LINES                            (as a replay's, numbered on from the last step's)
 *   @end<TAB>ppm=..<TAB>state=..<TAB>settled=..<TAB>now=..<TAB>drawn=..<TAB>drawn_settled=..
 * after @end a copy of the process writes what a replay of every line so far writes (finish: it moves time on, so the
 * session itself does not), and "@ok RC" goes to stdout (RC as a replay's exit code). A refused line ends the process
 * after its "@ok 3": the lines before it in the step have played, so the caller replays the session without the step.
 * @end with ppm empty writes nothing: a step of lines already played, to catch up. */
static int serve(void)
{
    static char line[65536];
    char v[4096], ppm[4096], state[4096], settled[4096];
    int lineno = 0, bad = 0;
    while (fgets(line, sizeof line, stdin)) {
        if (!strncmp(line, "@begin", 6)) {
            bad = 0;
            if (heard)
                fclose(heard);
            heard = serve_arg(line, "heard", v, sizeof v)[0] ? fopen(v, "w") : 0;
            serve_env("FM1_SIM_WAV", serve_arg(line, "wav", v, sizeof v));
            wav_from = v[0] ? (uint32_t)lineno + 1u : 0u;
            wav_n = 0, wav_peak = 0;
        } else if (!strncmp(line, "@end", 4)) {
            int rc = bad ? 3 : 0, status = 0;
            if (serve_arg(line, "ppm", ppm, sizeof ppm)[0]) {
                pid_t pid;
                serve_arg(line, "state", state, sizeof state);
                serve_arg(line, "settled", settled, sizeof settled);
                serve_env("FM1_SIM_NOW", serve_arg(line, "now", v, sizeof v));
                serve_env("FM1_SIM_DRAWN", serve_arg(line, "drawn", v, sizeof v));
                serve_env("FM1_SIM_DRAWN_SETTLED", serve_arg(line, "drawn_settled", v, sizeof v));
                fflush(0);
                pid = fork();
                if (pid == 0)
                    _exit(finish(ppm, state, settled[0] ? settled : 0, bad));
                if (pid > 0)
                    waitpid(pid, &status, 0);
            }
            if (heard)
                fclose(heard);
            heard = 0, wav_from = 0, wav_n = 0;
            printf("@ok %d\n", rc);
            fflush(stdout);
            if (bad)
                return 3;
        } else if (!bad && do_line(line, ++lineno) < 0)
            bad = lineno;
    }
    return 0;
}

int main(int argc, char **argv)
{
    FILE *a;
    char line[4096];
    int bad = 0, lineno = 0, serving = argc > 1 && !strcmp(argv[1], "--serve");
    if (argc < 4 && !serving) {
        fprintf(stderr, "usage: fm1_sim ACTIONS OUT.ppm STATE.json [HEARD.txt [SETTLED.ppm]] | fm1_sim --serve\n");
        return 2;
    }
    if (argc > 4 && !serving)
        heard = fopen(argv[4], "w");
    if (getenv("FM1_SIM_WAV") && getenv("FM1_SIM_WAV_FROM") && !serving)
        wav_from = (uint32_t)atoi(getenv("FM1_SIM_WAV_FROM"));   /* (the audio of the actions from that line on) */
    {                                                   /* the controls layout (#552): MODERN, the image the installer puts on
                                                         * with its legacy box unticked (D-1962); FM1_SIM_LAYOUT=legacy LEGACY.
                                                         * The host build keeps both, cfg.layout picks, as the host tests do */
        const char *l = getenv("FM1_SIM_LAYOUT");
        cfg.layout = l && !strcmp(l, "legacy") ? 0u : 1u;
    }
    host_pt_init();                                     /* the pattern store on and empty, as a new FM-1's (#901) */
    /* power-on, as main.c: the bank's first patch, the quick start over its first page (D-247) */
    if (load_at(0))
        return 1;
    cur_preset = 0;
    gt_apply();                                         /* TEMPO: GLOBAL at the boot patch's tempo (main.c, D-907) */
    booting = 0;                                        /* the splash over (main.c): the pages draw */
    help_open(HELP_QUICK);
    leds_play();                                        /* (main.c: the LEDs as the boot leaves them) */
    leds_avail();
    leds_octave();
    screen_idle();
    loop();
    {                                                   /* the page must be drawn under the card (a dim frame round it) */
        uint32_t i, lit = 0;
        for (i = 0; i < 240u * 16u; i++)
            lit += fb[i] != 0;
        if (!lit) {
            fprintf(stderr, "fm1_sim: nothing drawn at power-on\n");
            return 1;
        }
    }
    screen_note(0);                                     /* (the screen at power-on: line 0) */
    if (serving)
        return serve();
    a = fopen(argv[1], "r");
    while (a && fgets(line, sizeof line, a)) {
        if (do_line(line, ++lineno) < 0) {
            bad = lineno;
            break;
        }
    }
    if (a)
        fclose(a);
    return finish(argv[2], argv[3], argc > 5 ? argv[5] : 0, bad);
}
