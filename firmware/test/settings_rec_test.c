/* SPDX-License-Identifier: GPL-3.0-only */
/* The settings record's byte 4 bit 7 (D-1962): the layout of the image that wrote it, 0 LEGACY (as every release before
 * the two images wrote it), 1 MODERN; it leaves byte 4's other settings alone, and nothing reads it, so a record either
 * image wrote reads the same in both (an image has one layout, D-194). Builds firmware/src/settings_rec.h, main.c's own,
 * with the few things it reads stubbed */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
static void check(const char *what, int ok)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}
static int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
enum { ENG_CLICK_OFF, ENG_CLICK_COUNT_IN, ENG_CLICK_ALWAYS };
static uint32_t click = ENG_CLICK_COUNT_IN;
static uint32_t eng_click_get(void) { return click; }
static void eng_click_mode(uint32_t m) { click = m; }
static uint8_t co_set_byte(uint8_t in, uint8_t out, uint8_t tin, uint8_t tout) { return (uint8_t)(in | !out << 1 | !tout << 3 | !tin << 4); }
static uint8_t co_set_clock_out(uint8_t d) { return !(d >> 1 & 1u); }
static uint8_t co_set_transport_out(uint8_t d) { return !(d >> 3 & 1u); }
static uint8_t co_set_transport_in(uint8_t d) { return !(d >> 4 & 1u); }
static void gt_pack(uint8_t *d) { d[5] = 120; d[7] = 0; }
static void gt_unpack(const uint8_t *d, uint32_t len) { (void)d; (void)len; }
static struct {
    uint8_t leds, accel, quick, editor_ignore, clock_in, clock_out, transport_in, transport_out, ch, midi_out, count_in;
} cfg;
static uint32_t image;                          /* (ui.c CTL_LAYOUT: the image's layout, 0 LEGACY, 1 MODERN) */
#define CTL_LAYOUT image
static uint32_t cur_preset, sel, bank_set;
static uint8_t bank_fmt, out_mono, out_off;
static int32_t octave;
#include "../src/settings_rec.h"

int main(void)
{
    uint8_t d[SET_LEN], was[SET_LEN];
    uint32_t slot, module;
    cfg.leds = 1;
    cfg.accel = 1;
    cfg.quick = 1;
    cfg.editor_ignore = 1;
    out_mono = 2;
    click = ENG_CLICK_OFF;
    settings_pack(d);
    check("LEGACY writes byte 4 bit 7 clear (as every release before the two images wrote it)", !(d[4] & 0x80u));
    memcpy(was, d, sizeof d);
    image = 1;
    settings_pack(d);
    check("MODERN writes bit 7, the rest of the record as LEGACY wrote it", (d[4] & 0x80u) && (d[4] & 0x7Fu) == (was[4] & 0x7Fu)
          && !memcmp(d, was, 4) && !memcmp(d + 5, was + 5, SET_LEN - 5));
    for (image = 0; image < 2u; image++) {         /* (either image reads what either wrote the same: bit 7 is not read) */
        uint8_t back[SET_LEN];
        cfg.accel = 0;
        settings_unpack(d, SET_LEN, &slot, &module);
        settings_pack(back);
        check(image ? "  MODERN reads MODERN's record: byte 4's settings as written" : "  LEGACY reads MODERN's record: byte 4's settings as written",
              cfg.accel == 1u && cfg.quick == 1u && cfg.editor_ignore == 1u && out_mono == 2u && click == ENG_CLICK_OFF
              && (back[4] & 0x7Fu) == (d[4] & 0x7Fu) && (back[4] >> 7) == image);
    }
    printf(fails ? "settings record test FAILED\n" : "settings record test: all ok\n");
    return fails != 0;
}
