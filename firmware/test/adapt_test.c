/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 michael glaviano */
/* Adaptive just intonation (#1834) in the C engine on the host: engine.c ad_block, ad_find, ad_table and the glide.
 * The chord progression I - vi - ii - V - I in C under ADAPT (zero-sum) and ADAPT C (anchored): every chord pure over its
 * root, zero-sum chords averaging to equal temperament, the anchored tonic never moving, a held common tone gliding the
 * comma in steps of AD_STEP, and the last I tuned exactly as the first (no comma pump). A passing note does not move the
 * chord, nor does a chord shorter than AD_HOLD blocks; a Steps track's chord counts, a Drum map track's does not. The
 * parts are set directly (E.pv), the way the allocator leaves them, and each block runs ad_block alone.
 *   tools/adapt_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/engine.c"

/* chord root r, shape k as ad.cur holds it (+ 1: 0 is none) */
#define CH(r, k) ((r) * 8 + (k) + 1)

static int fails;
static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

/* the notes held: parts 1.. play them (a new note starts where the table is, as note_pitch gives it); the rest let go */
static void hold(const uint8_t *notes, uint32_t n)
{
    uint32_t i;
    for (i = 1; i < ENG_NPV; i++) {
        uint32_t j, kept = 0;
        for (j = 0; j < n; j++)
            kept |= E.pv[i].on && E.pv[i].note == notes[j];
        if (!kept)
            E.pv[i].on = 0;
    }
    for (i = 0; i < n; i++) {
        uint32_t v, have = 0;
        for (v = 1; v < ENG_NPV; v++)
            have |= E.pv[v].on && E.pv[v].note == notes[i];
        for (v = 1; !have && v < ENG_NPV; v++)
            if (!E.pv[v].on) {
                E.pv[v].on = 1;
                E.pv[v].note = notes[i];
                E.pv[v].pitch = note_pitch(notes[i]);
                have = 1;
            }
    }
}
/* every sounding part's pitch is its note in equal temperament plus its pitch class's entry now (held notes glide) */
static int parts_follow(void)
{
    uint32_t i;
    for (i = 1; i < ENG_NPV; i++)
        if (E.pv[i].note < 128u && E.pv[i].pitch != note_pitch(E.pv[i].note))
            return 0;
    return 1;
}
/* n blocks; *tonic_moved set when tun_q[0] is ever not 0 */
static int tonic_moved;
static void blocks(uint32_t n)
{
    while (n--) {
        ad_block();
        if (tun_q[0])
            tonic_moved = 1;
    }
}
/* every note of the chord (root r, its notes) pure over the root: tun_q[pc] - tun_q[r] = AD_PURE[pc - r] */
static int pure(const uint8_t *notes, uint32_t n)
{
    uint32_t i, r = notes[0] % 12u;
    for (i = 1; i < n; i++)
        if (tun_q[notes[i] % 12u] - tun_q[r] != AD_PURE[(notes[i] % 12u + 12u - r) % 12u])
            return 0;
    return 1;
}
static int32_t chord_sum(const uint8_t *notes, uint32_t n)
{
    int32_t s = 0;
    uint32_t i;
    for (i = 0; i < n; i++)
        s += tun_q[notes[i] % 12u];
    return s;
}

static const uint8_t I[3] = {60, 64, 67}, VI[3] = {57, 60, 64}, II[3] = {62, 65, 69}, V[3] = {67, 71, 74};
static const uint8_t *const PROG[5] = {I, VI, II, V, I};
static const char *const NAME[5] = {"I (C E G)", "vi (A C E)", "ii (D F A)", "V (G B D)", "I again"};

static void reset(uint32_t mode)
{
    uint32_t i;
    for (i = 0; i < ENG_NPV; i++) {
        E.pv[i].on = 0;
        E.pv[i].note = 255;
    }
    E.ntrk = 0;
    memset(tun_q, 0, sizeof tun_q);
    ad.cur = ad.cand = 0;
    ad.mask = 0;
    ad_want = 0;
    ad.mode = (uint8_t)mode;
    tonic_moved = 0;
}

int main(void)
{
    int16_t first[12];
    uint32_t k, settle = AD_HOLD + 2u * AD_COMMA / AD_STEP + 8u;
    char what[160];

    check("the glide: about a comma in 100 ms (AD_STEP per 128-frame block)", AD_STEP >= 30 && AD_STEP <= 36);

    /* zero-sum (ADAPT): each chord pure, its notes summing to equal temperament (within rounding), the last I as the first */
    reset(1);
    for (k = 0; k < 5u; k++) {
        hold(PROG[k], 3);
        blocks(settle);
        if (!k)
            memcpy(first, tun_q, sizeof first);
        snprintf(what, sizeof what, "ADAPT %s: pure over its root, the chord's offsets sum to 0 (%d), held parts follow", NAME[k], (int)chord_sum(PROG[k], 3));
        check(what, pure(PROG[k], 3) && chord_sum(PROG[k], 3) >= -2 && chord_sum(PROG[k], 3) <= 2 && parts_follow());
    }
    check("ADAPT: the last I tuned exactly as the first (no comma pump)", !memcmp(first, tun_q, sizeof first));

    /* anchored on C (ADAPT C): the tonic never moves; ii takes D at 10/9 (F and A just), V D at 9/8; the held D glides */
    reset(2);
    for (k = 0; k < 5u; k++) {
        hold(PROG[k], 3);
        if (k == 3u) {                           /* (ii to V with D held through: D's part glides from 10/9 to 9/8) */
            uint8_t gd[4] = {67, 71, 74, 62};
            int32_t before, worst = 0, last;
            uint32_t b, v = 0;
            hold(gd, 4);                         /* (D 62 still held from ii, as the V comes in) */
            for (b = 1; b < ENG_NPV; b++)
                if (E.pv[b].on && E.pv[b].note == 62)
                    v = b;
            before = last = E.pv[v].pitch;
            for (b = 0; b < settle; b++) {
                int32_t step;
                blocks(1);
                step = E.pv[v].pitch - last;
                worst = step > worst ? step : -step > worst ? -step : worst;
                last = E.pv[v].pitch;
            }
            snprintf(what, sizeof what, "ADAPT C ii -> V: the held D glides the comma (%d up) in steps of at most %d", (int)(last - before), (int)AD_STEP);
            check(what, last - before == AD_COMMA && worst <= AD_STEP && worst > 0);
        }
        blocks(settle);
        if (!k)
            memcpy(first, tun_q, sizeof first);
        snprintf(what, sizeof what, "ADAPT C %s: pure over its root, held parts follow", NAME[k]);
        check(what, pure(PROG[k], 3) && parts_follow());
        if (k == 2u)
            check("  ii: D at 10/9 (-961), F at 4/3 (-107), A at 5/3 (-854): the chord's notes nearest their just places", tun_q[2] == -961 && tun_q[5] == -107 && tun_q[9] == -854);
        if (k == 3u)
            check("  V: D at 9/8 (214), G at 3/2, B at 15/8 (to a step: sums of rounded ratios)", tun_q[2] == 214 && tun_q[7] == 107 && tun_q[11] >= -642 && tun_q[11] <= -640);
    }
    check("ADAPT C: C stayed at 0 in every block", !tonic_moved);
    check("ADAPT C: the last I tuned exactly as the first (no comma pump)", !memcmp(first, tun_q, sizeof first));

    /* hysteresis: a passing note over C E G does not move the chord; neither does a chord shorter than AD_HOLD blocks */
    reset(1);
    hold(I, 3);
    blocks(settle);
    {
        uint8_t pass[4] = {60, 64, 67, 62}, fpass[4] = {60, 64, 67, 65};
        uint8_t c = ad.cur;
        hold(pass, 4);
        blocks(settle);
        check("a passing D over C E G: still C major", ad.cur == c);
        hold(fpass, 4);
        blocks(settle);
        check("a passing F over C E G: still C major", ad.cur == c);
        hold(II, 3);
        blocks(AD_HOLD - 1u);
        hold(I, 3);
        blocks(settle);
        check("D F A for AD_HOLD - 1 blocks, then C E G: never taken", ad.cur == c);
        hold(II, 3);
        blocks(AD_HOLD);
        check("D F A for AD_HOLD blocks: taken (D minor)", ad.cur == CH(2, 1));
        hold(0, 0);
        blocks(settle);
        check("every note let go: the last chord stays", ad.cur == CH(2, 1));
        hold(pass + 1, 2);                       /* (E G: no shape) */
        blocks(settle);
        check("two notes that make no chord: the last chord stays", ad.cur == CH(2, 1));
    }

    /* Steps chords: a track's sounding notes count as held; a track that plays a Drum map does not */
    reset(1);
    E.ntrk = 1;
    E.trk_drum[0] = 0;
    E.trk_nsnd[0] = 3;
    for (k = 0; k < 3u; k++) {
        E.trk_snd[0][k].key = VI[k];
        E.trk_snd[0][k].cnt = 1000;
    }
    blocks(settle);
    check("a Steps track sounding A C E: A minor, tuned pure", ad.cur == CH(9, 1) && pure(VI, 3));
    E.trk_drum[0] = 1;
    for (k = 0; k < 3u; k++)
        E.trk_snd[0][k].key = V[k];
    blocks(settle);
    check("the same track on a Drum map sounding G B D: not heard, still A minor", ad.cur == CH(9, 1));
    E.trk_drum[0] = 0;
    blocks(settle);
    check("  off the Drum map: G major", ad.cur == CH(7, 0));

    /* drums: with a Drum map on Main's keys, the shared keyboard's part (a kit played from the keys) does not count */
    reset(1);
    hold(I, 3);
    blocks(settle);
    {
        static node_t one[1];
        E.node = one;
    }
    E.nmod = 1;
    E.node[0].type = T_DRUMMAP;
    E.node[0].ksrc = 1;
    E.pv[0].on = 1;
    E.pv[0].note = 57;                           /* (A: with C E G it would make A minor seventh) */
    blocks(settle);
    check("a kit on Main's keys plays A over C E G: still C major", ad.cur == CH(0, 0));
    E.node[0].ksrc = 0;                          /* (the same Drum map fed by nothing: the keyboard's part is a note) */
    blocks(settle);
    check("  no Drum map on the keys: the A counts (A minor seventh)", ad.cur == CH(9, 3));
    E.nmod = 0;
    E.pv[0].on = 0;

    /* a real-time tuning received under a semitone away glides (eng_tuning now 2): a step a block, the parts with it */
    reset(0);
    hold(I, 3);
    {
        int16_t to[12], worst = 0;
        int32_t before, b;
        memset(to, 0, sizeof to);
        to[4] = -747;                            /* (E a 5/4 over C) */
        before = E.pv[2].pitch;
        eng_tuning(to, 2);
        tun_take();                              /* (eng_render's: a glide waits for ad_block) */
        check("received, gliding: nothing moves at the render's start", tun_q[4] == 0 && tun_due == 3u);
        for (b = 0; b < (int32_t)settle; b++) {
            int16_t was = tun_q[4];
            blocks(1);
            worst = (int16_t)(was - tun_q[4] > worst ? was - tun_q[4] : worst);
        }
        snprintf(what, sizeof what, "  E glides to -747 in steps of at most %d, its part with it", (int)AD_STEP);
        check(what, tun_q[4] == -747 && worst <= AD_STEP && worst > 0 && parts_follow() && E.pv[2].pitch != before);
        to[4] = 0;
        eng_tuning(to, 1);
        tun_take();
        check("  a table now (a semitone or more away, or the panel): at once", tun_q[4] == 0 && tun_due == 0 && parts_follow());
    }

    /* adapt off: nothing in the table moves, whatever plays */
    reset(0);
    hold(II, 3);
    blocks(settle);
    {
        static const int16_t zero[12];
        check("adapt off and no adapt scale: no analysis, the table stays as set", !ad.cur && !memcmp(tun_q, zero, sizeof zero));
        for (k = 0; k < settle; k++) {           /* (an adapt scale runs each block: the analysis runs, the table stays) */
            ENG_FLAG_SET(ad_want);
            ad_block();
        }
        check("  an adapt scale running: the chord is found, the table still as set", ad.cur == CH(2, 1) && !memcmp(tun_q, zero, sizeof zero));
    }

    printf(fails ? "adapt: %d FAILED\n" : "adapt: all ok\n", fails);
    return fails != 0;
}
