/* SPDX-License-Identifier: GPL-3.0-only */
/* cc -O1 firmware/test/mt_note_pool_test.c -lm -o build/mt_note_pool_test */
#include <assert.h>
#include <string.h>
#include "../src/engine.c"

static uint8_t patch[4096];
static unsigned record(unsigned at, unsigned type, unsigned bypass)
{
    patch[at] = (uint8_t)(type | bypass << 7);
    patch[at + 1] = DEFS[type].cvbase >= 0 ? ENG_REC_TEMPLATE : 0;
    return at + eng_rec_size(patch, at);
}

/* Steps -> HARM -> ARP per track. Three playable groups; the remaining tracks exercise the full
 * queue and processor indexes. In the fan-out case all Harmonizers hear the first Steps. */
static unsigned fixture(unsigned n, unsigned bypass, int fanout)
{
    memset(patch, 0, sizeof patch);
    patch[0] = 0xa1;
    patch[1] = ENG_CABLE16;
    patch[2] = (uint8_t)(3 * n + 4);
    patch[3] = 3;
    patch[4] = (uint8_t)(2 * n);
    patch[6] = 64;
    unsigned at = 8;
    for (unsigned g = 0; g < 3; g++, at += ENG_GROUP_REC) {
        patch[at] = 1;
        patch[at + 8] = 100;
        patch[at + ENG_GROUP_REC - 4] = (uint8_t)(3 * g + 3);
        patch[at + ENG_GROUP_REC - 1] = 127;
    }
    for (unsigned g = 0; g < 3; g++) patch[at + 3 * n + g] = (uint8_t)(g + 1);
    patch[eng_panel_at(patch, sizeof patch)] = 1u << 6;
    at = eng_records_at(patch, sizeof patch);
    for (unsigned i = 0; i < n; i++) {
        at = record(at, T_STEPS, 0);
        at = record(at, T_HARM, bypass);
        at = record(at, T_ARP, bypass);
    }
    for (unsigned g = 0; g < 3; g++) at = record(at, T_PART, 0);
    at = record(at, T_OUTPUT, 0);
    for (unsigned i = 0; i < n; i++) {
        patch[at++] = fanout ? 0 : (uint8_t)(3 * i);
        patch[at++] = STEPS_O_KEYS;
        patch[at++] = (uint8_t)(3 * i + 1);
        patch[at++] = HARM_I_KEYS;
        patch[at++] = (uint8_t)(3 * i + 1);
        patch[at++] = HARM_O_KEYS;
        patch[at++] = (uint8_t)(3 * i + 2);
        patch[at++] = ARP_I_KEYS;
    }
    at += eng_side_width(patch);
    patch[at + 6] = ENG_BTN_TOGGLE;
    at += ENG_PANEL_BUTTONS;
    patch[at++] = 1;
    patch[at++] = 8;                    /* ARP button controls just the third track */
    return at;
}

static void render_notes(void)
{
    int32_t l[ENG_BLOCK], r[ENG_BLOCK];
    eng_render(l, r, ENG_BLOCK);
    eng_render(l, r, ENG_BLOCK);
}

int main(void)
{
    unsigned len = fixture(ENG_MAX_TRACKS, 1, 0);
    assert(!eng_load(patch, len));
    assert(!E.clocks && !E.voices && branches == 1);
    for (unsigned i = 0; i < 3; i++) eng_steps_thru(3 * i, 60 + i, 100);
    render_notes();
    for (unsigned i = 0; i < 3; i++) {
        pv_t *v = &E.pv[E.grp[i + 1].pv0];
        assert(v->on && v->note == 60 + i);
    }
    eng_buttons(0);
    render_notes();
    assert(E.clocks == 1 && ARP(2).cur == 62 && !E.voices);
    eng_buttons(1u << 6);
    assert(!E.clocks && ARP(2).cur < 0);
    eng_set_bypass(1, 0);             /* first key started while HARM passed it straight through */
    for (unsigned i = 0; i < 3; i++) eng_steps_thru(3 * i, 60 + i, 0);
    render_notes();
    assert(!ARP(0).n && !E.pv[E.grp[1].pv0].on);
    eng_set_bypass(1, 1);
    for (unsigned i = ENG_MAX_TRACKS; i--;) {
        eng_set_param(3 * i + 1, HARM_P_TYPE, ENG_ONE);
        eng_set_bypass(3 * i + 1, 0);
        eng_set_bypass(3 * i + 2, 0);
        eng_steps_thru(3 * i, 48 + i, 127);
        eng_set_param(3 * i + 1, HARM_P_TYPE, 2 * ENG_ONE);
    }
    render_notes();
    for (unsigned i = 0; i < ENG_MAX_TRACKS; i++) {
        assert(eng_steps_harm(3 * i) == (int)(3 * i + 1));
        assert(harm_voice(&HARM(i))->count[52 + i]);
        assert(ARP(i).n == 3 && ARP(i).cur == 48 + (int)i);
    }
    eng_steps_chord_button(6, 1, 1);
    eng_set_bypass(7, 1);              /* release the old chord through the old route */
    eng_steps_chord_button(6, 1, 0);
    render_notes();
    assert(!ARP(2).n && ARP(2).cur < 0 && ARP(1).n == 3);
    eng_set_bypass(7, 0);
    assert(!HARM(2).down && !harm_voice(&HARM(2))->nroots);
    for (unsigned i = 0; i < ENG_MAX_TRACKS; i++) eng_steps_thru(3 * i, 48 + i, 0);
    render_notes();
    for (unsigned i = 0; i < ENG_MAX_TRACKS; i++) assert(!ARP(i).n && !harm_voice(&HARM(i))->nroots);

    len = fixture(3, 0, 1);
    assert(!eng_load(patch, len) && branches == 3);
    for (unsigned i = 0; i < 3; i++) eng_set_param(3 * i + 1, HARM_P_TYPE, (int32_t)i * ENG_ONE);
    eng_steps_thru(0, 60, 90);
    for (unsigned i = 0; i < 3; i++) eng_set_param(3 * i + 1, HARM_P_TYPE, 0);
    render_notes();
    assert(ARP(0).n == 1 && harm_voice(&HARM(1))->count[64] && harm_voice(&HARM(2))->count[63]);
    eng_steps_thru(0, 60, 0);
    render_notes();
    for (unsigned i = 0; i < 3; i++) assert(!ARP(i).n);
    return 0;
}
