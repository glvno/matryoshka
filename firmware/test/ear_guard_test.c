/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/ear_guard_test.sh: the engine's ear guard (engine.c ear_guard, D-1128) and its parameter clamp (par_fit, D-1129).
 * The cap holds a block's RMS at -3k dB of full scale with no delay and comes back up over its release; LIMITER OFF passes
 * the block untouched; a block pinned at the clamp for 250 ms mutes (and not before), as does a float kernel's state gone
 * non-finite (nf_check, which puts it back at rest); a patch load or OFF lifts the mute. A factory patch whose Output level
 * holds 13483 (the 2026-12-05 blast) loads at the level's default, and its Attenuverter's gain of 15.6 (past -4..4 on
 * purpose, PAR_LIMITS) loads as it is; a set past a range is held to it. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "lanes_host.h"
#include "../src/engine.c"
#include "../src/presets.h"

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

/* the block's RMS in dB of full scale (both sides) */
static double rms_db(const int32_t *l, const int32_t *r, uint32_t n)
{
    double a = 0;
    uint32_t i;
    for (i = 0; i < n; i++)
        a += (double)l[i] * l[i] + (double)r[i] * r[i];
    return 10.0 * log10(a / (2.0 * n) / 4294967296.0 + 1e-30);
}

/* a block of a sine at amplitude `amp` (full scale 1.0), its phase kept across blocks, or a square at +-1.0 */
static uint32_t ph;
static void block(int32_t *l, int32_t *r, double amp, int square)
{
    uint32_t i;
    for (i = 0; i < ENG_BLOCK; i++, ph++) {
        double s = square ? (ph / 50u % 2u ? -1.0 : 1.0) : sin(ph * (6.283185307179586 / 64.0));   /* (two periods a block) */
        l[i] = r[i] = (int32_t)lrint(s * amp * ENG_ONE);
    }
}

static uint8_t buf[4096];

int main(void)
{
    int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    uint32_t k, b, at, i, t, out_at = 0, scale_at = 0;
    int ok;
    double db;

    /* the cap: a 0 dBFS sine (-3 dB RMS) at each setting */
    for (k = 1; k <= 4; k++) {
        eng_limiter(0);
        eng_limiter(k);
        ok = 1;
        for (b = 0; b < 200; b++) {
            block(l, r, 1.0, 0);
            ear_guard(l, r, ENG_BLOCK);
            db = rms_db(l, r, ENG_BLOCK);
            ok &= fabs(db - (k == 1 ? -3.01 : -3.0 * k)) < 0.1;   /* (-3 dB: the sine, -3.01 dB RMS, is under it) */
        }
        printf("     cap -%u dB: the sine's last block %.2f dB RMS\n", 3u * k, db);
        check("the cap holds a 0 dBFS sine at its level from the first block", ok);
    }
    eng_limiter(2);
    for (b = 0; b < 400; b++) {                        /* quiet now: the gain comes back up within the release */
        block(l, r, 0.1, 0);
        ear_guard(l, r, ENG_BLOCK);
    }
    check("a quiet sine after the loud one plays at its own level again (-23 dB RMS)", fabs(rms_db(l, r, ENG_BLOCK) + 23.0) < 0.3);
    for (b = 0; b < 50; b++) {
        block(l, r, 0.3, 0);
        ear_guard(l, r, ENG_BLOCK);
    }
    check("under the cap (-13.5 dB RMS) a block passes untouched", eg.g == ENG_ONE && fabs(rms_db(l, r, ENG_BLOCK) + 13.47) < 0.1);
    eng_limiter(0);
    block(l, r, 1.0, 1);
    memcpy(buf, l, sizeof l);
    ear_guard(l, r, ENG_BLOCK);
    check("LIMITER OFF: a full-scale square passes untouched", !memcmp(buf, l, sizeof l));

    /* the mute: pinned at the clamp for EG_PIN_BLOCKS blocks */
    eng_limiter(2);
    for (b = 1; b < EG_PIN_BLOCKS; b++) {
        block(l, r, 1.0, 1);
        ear_guard(l, r, ENG_BLOCK);
    }
    check("pinned for 85 blocks: not muted yet", !eng_limiter_muted() && EG_PIN_BLOCKS == 86u);
    block(l, r, 1.0, 1);
    ear_guard(l, r, ENG_BLOCK);
    check("the 86th pinned block (250 ms) mutes, fading over that block", eng_limiter_muted() && l[0] != 0 && abs(l[ENG_BLOCK - 1]) < 256);
    block(l, r, 1.0, 1);
    ear_guard(l, r, ENG_BLOCK);
    for (ok = 1, i = 0; i < ENG_BLOCK; i++)
        ok &= l[i] == 0 && r[i] == 0;
    check("muted: silent", ok);
    eng_limiter(3);
    check("another cap keeps the mute", eng_limiter_muted());
    eng_limiter(0);
    eng_limiter(2);
    check("OFF lifts the mute", !eng_limiter_muted());
    {
        float st[4] = {1.0f, NAN, 0.5f, 0.0f}, fine[3] = {1e30f, -2.0f, 0.0f};
        nf_check(fine, 3);
        block(l, r, 0.3, 0);
        ear_guard(l, r, ENG_BLOCK);
        check("finite float states: no mute", !eng_limiter_muted() && fine[0] == 1e30f);
        nf_check(st, 4);
        check("a NaN in a float state: the state back at rest", st[0] == 0.0f && st[1] == 0.0f && st[2] == 0.0f);
        block(l, r, 0.3, 0);
        ear_guard(l, r, ENG_BLOCK);
        check("... and the output muted", eng_limiter_muted());
        st[3] = INFINITY;
        eg_reset();
        nf_check(st, 4);
        block(l, r, 0.3, 0);
        ear_guard(l, r, ENG_BLOCK);
        check("an infinity mutes too", eng_limiter_muted() && st[3] == 0.0f);
    }

    /* the clamp: factory Hera 6 with its Output level at 13483 */
    for (t = 0; t < N_PRESETS && strcmp(PRESET_LIST[t].name, "HERA 6"); t++)
        ;
    check("Hera 6 is a factory patch", t < N_PRESETS && lz_unpack(PRESET_LIST[t].lz, PRESET_LIST[t].lz_len, buf, sizeof buf) == (int32_t)PRESET_LIST[t].len);
    at = eng_records_at(buf, PRESET_LIST[t].len);
    for (i = 0; i < buf[2]; i++) {                     /* (p[2]: the modules) the Output's level and the first Attenuverter's gain */
        uint32_t type = buf[at] & 0x7Fu;
        if (type == T_OUTPUT && eng_rec_npar(buf, at) > OUTPUT_P_LEVEL && !out_at)
            out_at = at + eng_rec_head(buf[1]) + 4u * OUTPUT_P_LEVEL;
        if (type == T_SCALE && eng_rec_npar(buf, at) > SCALE_P_GAIN && !scale_at)
            scale_at = at + eng_rec_head(buf[1]) + 4u * SCALE_P_GAIN;
        at += eng_rec_size(buf, at);
    }
    check("its Output level and an Attenuverter's gain are in the binary", out_at && scale_at);
    {
        const int32_t blast = 13483 * ENG_ONE, wide = (int32_t)(15.6 * ENG_ONE);
        int out, sc;
        memcpy(buf + out_at, &blast, 4);
        memcpy(buf + scale_at, &wide, 4);
        check("the poked patch loads", eng_load(buf, PRESET_LIST[t].len) == 0);
        out = eng_find(T_OUTPUT);
        for (sc = 0; sc < (int)E.nmod && E.node[sc].type != T_SCALE; sc++)
            ;
        check("the Output level of 13483 loads as its default (0.15), never full volume", out >= 0 && eng_get_param((uint32_t)out, OUTPUT_P_LEVEL) == def_pdef(&DEFS[T_OUTPUT], OUTPUT_P_LEVEL));
        check("the Attenuverter's gain of 15.6 loads as it is (PAR_LIMITS: +-16)", eng_get_param((uint32_t)sc, SCALE_P_GAIN) == wide);
        eng_set_param((uint32_t)sc, SCALE_P_GAIN, 40 * ENG_ONE);
        check("a set past +-16 is held to 16", eng_get_param((uint32_t)sc, SCALE_P_GAIN) == 16 * ENG_ONE);
        eng_set_param((uint32_t)sc, SCALE_P_GAIN, -40 * ENG_ONE);
        check("... and to -16 below", eng_get_param((uint32_t)sc, SCALE_P_GAIN) == -16 * ENG_ONE);
        eng_knob_param(0, (uint32_t)out, OUTPUT_P_LEVEL, 2 * ENG_ONE);
        check("a knob set of the Output level past its top goes to its default", eng_get_param((uint32_t)out, OUTPUT_P_LEVEL) == def_pdef(&DEFS[T_OUTPUT], OUTPUT_P_LEVEL));
        eng_set_param((uint32_t)out, OUTPUT_P_LEVEL, -ENG_ONE);
        check("below its bottom it is held to 0", eng_get_param((uint32_t)out, OUTPUT_P_LEVEL) == 0);
    }
    check("par_fit: an LFO rate of 100 Hz is kept (PAR_LIMITS), 150 Hz held to 100", par_fit(T_LFO, LFO_P_RATE, 100 * ENG_ONE) == 100 * ENG_ONE && par_fit(T_LFO, LFO_P_RATE, 150 * ENG_ONE) == 100 * ENG_ONE);
    check("par_fit: a Chorus depth of 5 is held to its top", par_fit(T_CHORUS, CHORUS_P_DEPTH, 5 * ENG_ONE) == DEF_TOP(&DEFS[T_CHORUS], CHORUS_P_DEPTH));
    check("par_fit: a Delay's time reaches its longest length", par_fit(T_DELAY, DELAY_P_TIME, 0x7FFFFFFF) == DELAY_TIME_TOP);
    puts(fails ? "ear guard: FAILED" : "ear guard: the cap, the mute and the clamp as made");
    return fails != 0;
}
