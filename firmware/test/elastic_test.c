/* SPDX-License-Identifier: GPL-3.0-only */
/* cc -O1 -Ifirmware/src firmware/test/elastic_test.c -pthread -lm -o build/elastic_test
 * A patch whose lines do not fit as saved (engine.c line_lay): what is shortened, what is parked, what never is, and that
 * the shortened patch plays the same samples. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lanes_host.h"
#include "engine.c"

enum { OUT, STEPS, OSC, PLAY, OFFL, OFFR, REV, WAVE, NMODS };   /* PLAY: an active Delay; OFFL, OFFR: one bypassed effect */
typedef struct {
    int32_t length, off_length, time, off_time, right_time, sync;
    int lock, map, wave;                         /* a P-lock row or MIDI map on this parameter of OFFL, -1 none */
    int tied;
} opt_t;
static const opt_t PLAIN = {700, 500, 203, 250, 250, 0, -1, -1, 0, 0};
static uint8_t patch[1024];
static uint32_t len;

static void byte(uint32_t v) { patch[len++] = (uint8_t)v; }
static uint32_t module(uint32_t type, uint32_t n, const int32_t *v)
{
    uint32_t at = len;
    byte(type);
    byte(n | (DEFS[type & 0x7Fu].cvbase >= 0 ? ENG_REC_TEMPLATE : 0u));
    for (uint32_t i = 0; i < n; i++)
        for (uint32_t b = 0; b < 32u; b += 8u) byte((uint32_t)v[i] >> b);
    len = at + eng_rec_size(patch, at);
    return at;
}
static void delay(uint32_t off, int32_t time, int32_t sync, int32_t length)
{
    int32_t v[] = {time << 16, ENG_ONE / 2, ENG_ONE / 2, sync, 0, 0, 0, length};
    module(T_DELAY | off, 8, v);
}
static void build(opt_t o)
{
    static const uint8_t cables[][4] = {{OSC, OSC_O_OUT, PLAY, DELAY_I_IN}, {PLAY, DELAY_O_OUT, OUT, OUTPUT_I_L}};
    memset(patch, 0, sizeof patch);
    patch[0] = 0xA1;
    patch[1] = ENG_SIDES;
    patch[2] = o.wave ? NMODS : NMODS - 1;
    patch[4] = 2;
    patch[6] = 32;
    patch[7] = ENG_FLAG_FX_BUS >> 8 | (o.lock >= 0 ? ENG_FLAG_LOCKS : 0);
    len = eng_records_at(patch, sizeof patch);
    module(T_OUTPUT, 0, 0);
    module(T_STEPS, 0, 0);
    module(T_OSC, 0, 0);
    delay(0, o.time, 0, o.length);
    delay(0x80, o.off_time, o.sync, o.off_length);
    delay(0x80, o.right_time, 0, 500 << 16);
    module(T_REVERB | 0x80, 0, 0);
    if (o.wave) module(T_WAVETABLE, 0, 0);
    for (uint32_t i = 0; i < 2; i++)
        for (uint32_t b = 0; b < 4; b++) byte(cables[i][b]);
    len += eng_side_width(patch);
    if (o.lock >= 0) { byte(1); byte(STEPS); byte(1); byte(1); byte(OFFL); byte((uint32_t)o.lock); byte(0); }
    if (o.tied) {
        byte(1); byte(1); byte(0); byte(1);      /* one card, one page */
        byte(0); byte(0); byte(1); byte(0); byte(1);
        byte(PLAY); byte(DELAY_P_TIME | ENG_ROW_MORE); byte(0);
        byte(1); byte(OFFL); byte(DELAY_P_TIME); byte(0);
    } else { byte(1); byte(0); byte(OUT); }
    byte(2); byte(0); byte(2); byte(OFFL); byte(OFFR); byte(0); byte(1); byte(REV); byte(0);
    if (o.map >= 0) { byte(1); byte(20); byte(o.tied ? PLAY : OFFL); byte((uint32_t)o.map); byte(0); byte(255); }
}
/* loaded with `less` bytes missing for the lines as saved */
static uint32_t whole;
static int load(uint32_t less)
{
    arena_size = ENG_ARENA;
    assert(!eng_load(patch, len) && eng_delay_trimmed() == -1);
    whole = line_used + (eng_wt ? WT_BYTES : 0u);
    arena_size -= arena_free() - whole + less;
    return eng_load(patch, len);
}
static uint32_t slack(int ms, int to) { return eng_line_need(PLAY, ms) - eng_line_need(PLAY, to); }

static uint64_t play(void)
{
    static int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    uint64_t h = 1469598103934665603u;
    int32_t loud = 0;
    for (uint32_t b = 0; b < 2u * ENG_SR / ENG_BLOCK; b++) {
        eng_render(l, r, ENG_BLOCK);
        for (uint32_t i = 0; i < ENG_BLOCK; i++) {
            h = (h ^ (uint32_t)l[i]) * 1099511628211u;
            loud |= l[i];
        }
    }
    assert(loud);
    return h;
}

int main(void)
{
    for (int ms = DELAY_LENGTH_MIN; ms <= DELAY_LENGTH_MAX; ms++) {   /* the ms read back, and a reserved length's line */
        assert((dly_samples((uint32_t)ms) - 60u) * 1000u / ENG_SR == (uint32_t)ms);
        assert(delay_reserved(delay_reserve(ms)) && !delay_reserved(ms << 16) && dly_ms(delay_reserve(ms)) == (uint32_t)ms);
    }
    opt_t o = PLAIN;
    o.length <<= 16;
    o.off_length <<= 16;
    const opt_t base = o;
    build(o);
    assert(!load(0) && eng_delay_max(PLAY) == 700 && eng_delay_max(OFFL) == 500 && eng_delay_trimmed() == -1);
    uint64_t dry = play();
    uint32_t off = 2u * slack(500, 250), act = slack(700, 210), all = off + act, rev = eng_line_bytes(REV), pair = 2u * eng_line_need(PLAY, 250),
             longer = 2u * slack(500, 400), step = 2u * slack(20, 10);

    /* every shortage, in order: the bypassed pair, the playing Delay's slack, the Reverb, the pair itself */
    for (uint32_t less = 1; less <= all + rev + pair; less += 1531) {
        assert(!load(less));
        int a = eng_delay_max(PLAY), b = eng_delay_max(OFFL);
        assert(b == eng_delay_max(OFFR) && a >= 210 && (!b || b >= 250) && (a == 700 || a % 10 == 0) && b % 10 == 0);
        assert(eng_get_param(PLAY, DELAY_P_LENGTH) == 700 << 16 && eng_get_param(OFFL, DELAY_P_LENGTH) == 500 << 16);
        assert(less > off || (a == 700 && b < 500 && whole - line_used - less < step + 8u));
        assert(less > all || (!eng_line_parked(REV) && !eng_line_parked(OFFL)));
        assert(less <= all || (eng_line_parked(REV) && !eng_line_bytes(REV) && a == 210));
        assert(eng_line_parked(OFFL) == eng_line_parked(OFFR) && eng_line_parked(OFFL) == (less > all + rev));
        assert(line_used <= arena_free() && eng_line_free() == arena_free() - line_used);
    }
    assert(eng_line_parked(OFFL) && play() == dry);  /* the shortest lines, the same samples */
    /* A CPU stop clears echoes only where a line exists. The parked
     * stereo delay and reverb have no storage, even during recovery. */
    inst_t *echo = &inst_pool[E.node[PLAY].inst0];
    echo->s.dly.buf[echo->s.dly.len - 1u] = 123;
    overload_release();
    assert(eng_delay_max(PLAY) == 210 && eng_get_param(PLAY, DELAY_P_LENGTH) == 700 << 16);
    assert(!echo->s.dly.buf[echo->s.dly.len - 1u] && eng_line_parked(REV) && eng_line_parked(OFFL));
    assert(load(all + rev + pair + 4u) == -4 && eng_delay_trimmed() == -1);

    /* a parked effect stays off by every route; the rest switches */
    assert(!load(all + 1u) && eng_line_parked(REV) && eng_delay_trimmed() == PLAY);
    assert(!eng_set_bypass(REV, 0) && !eng_fx_set(1, 1) && eng_bypass(REV) && !eng_fx_on(1));
    E.btn_kind[0] = ENG_BTN_TOGGLE;
    E.btn_n[0] = 2;
    E.btn_first[0] = 0;
    E.btn_list[0] = OFFL;
    E.btn_list[1] = REV;
    E.btn_sw = 1;
    toggles_sync();
    assert((eng_buttons_get() & 1u) && !eng_buttons(0) && (eng_buttons_get() & 1u) && eng_bypass(OFFL) && eng_bypass(REV));
    assert(eng_set_bypass(OFFL, 0) && !eng_bypass(OFFR) && eng_fx_on(0));
    play();

    /* a trimmed Delay takes no value, and no lock, that a load could not give it a line for */
    assert(!load(all));
    assert(eng_delay_max(PLAY) == 210 && eng_set_param(PLAY, DELAY_P_TIME, 210 << 16) && !eng_set_param(PLAY, DELAY_P_TIME, 211 << 16));
    assert(eng_get_param(PLAY, DELAY_P_TIME) == 210 << 16 && !eng_knob_param(0, PLAY, DELAY_P_PINGPONG, ENG_ONE));
    assert(!eng_set_param(PLAY, DELAY_P_SYNC, ENG_ONE) && eng_set_param(PLAY, DELAY_P_FB, ENG_ONE / 4));
    assert(eng_set_param(PLAY, DELAY_P_RATE, ENG_ONE) && eng_set_param(PLAY, DELAY_P_PINGPONG, ENG_ONE));
    assert(!eng_set_param(PLAY, DELAY_P_RATE, 0) && eng_delay_floor(PLAY) == 210);
    assert(eng_lock_set(STEPS, 0, 0, PLAY, DELAY_P_TIME, 0, 6553600, 1) < 0 && !eng_lock_set(STEPS, 0, 0, PLAY, DELAY_P_FB, 0, 0, 1));

    static const uint8_t both[] = {1, PLAY, DELAY_P_TIME};
    assert(eng_delay_pins(PLAY, DELAY_P_NOTE, 0) && eng_delay_pins(OSC, 0, both) && !eng_delay_pins(PLAY, DELAY_P_MIX, 0));

    /* a stored pattern left out of the binary: its lock's row stays, so the next load keeps that Delay whole */
    uint8_t rec[64];
    assert(!load(0) && !eng_lock_set(STEPS, 1, 0, PLAY, DELAY_P_TIME, 0, 6553600, 1) && !eng_lock_set(STEPS, 1, 0, OFFL, DELAY_P_FB, 0, 0, 1));
    assert(eng_locks_record(rec, sizeof rec) == 24);
    eng_patterns_omit(2);
    assert(eng_locks_record(rec, sizeof rec) == 7 && !memcmp(rec, (uint8_t[]){1, STEPS, 1, 1, PLAY, DELAY_P_TIME, 0}, 7));
    assert(eng_lock_drop(STEPS, 1, 0, PLAY, DELAY_P_TIME) == 0 && eng_locks_record(rec, sizeof rec) == 0);

    /* a length set by hand keeps its line and its effect's other one, on or off */
    o.off_length = delay_reserve(500);
    build(o);
    assert(!load(1) && eng_delay_max(OFFL) == 500 && eng_delay_max(OFFR) == 500 && eng_delay_max(PLAY) < 700);
    assert(!load(act + rev) && !eng_line_parked(OFFL) && !eng_line_parked(OFFR) && load(act + rev + 4u) == -4);

    /* the pair keeps the longer side's floor */
    o = base;
    o.right_time = 400;
    build(o);
    assert(!load(longer) && eng_delay_max(OFFL) == 400 && eng_delay_max(OFFR) == 400);

    o.off_length = 300 << 16;
    build(o);
    assert(!load(longer / 2) && eng_delay_max(OFFL) == 300 && eng_delay_max(OFFR) == 400);
    assert(!eng_delay_short(OFFL) && eng_delay_pins(OFFL, DELAY_P_RATE, 0));
    assert(!eng_set_param(OFFL, DELAY_P_SYNC, ENG_ONE) && eng_get_param(OFFL, DELAY_P_SYNC) == 0);
    assert(eng_set_param(OFFL, DELAY_P_TIME, 300 << 16));
    /* what moves the time keeps the whole line; what does not, does not */
    static const struct { int lock, map, sync, whole; } moved[] = {
        {DELAY_P_TIME, -1, 0, 1}, {-1, DELAY_P_TIME, 0, 1}, {-1, -1, 1, 1}, {DELAY_P_FB, -1, 0, 0}, {-1, DELAY_P_MIX, 0, 0}};
    for (uint32_t i = 0; i < sizeof moved / sizeof *moved; i++) {
        o = base;
        o.lock = moved[i].lock;
        o.map = moved[i].map;
        o.sync = moved[i].sync * ENG_ONE;
        build(o);
        assert(!load(1) && (eng_delay_max(OFFL) == 500) == moved[i].whole && (eng_delay_max(PLAY) == 700) != moved[i].whole);
    }

    o = base;
    o.tied = 1;
    o.map = DELAY_P_TIME;
    build(o);
    assert(!load(1) && eng_delay_max(PLAY) == 700 && eng_delay_max(OFFL) == 500 && eng_line_parked(REV));

    /* the Wavetable's tables are kept, or the patch does not load */
    o = base;
    o.wave = 1;
    build(o);
    assert(!load(all + rev) && eng_wt && !eng_wt_short());
    assert(load(all + rev + pair + 4u) < 0 || (eng_wt_short() && eng_delay_trimmed() == -1));
    puts("ok    elastic delay memory");
}
