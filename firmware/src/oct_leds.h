/* SPDX-License-Identifier: GPL-3.0-only */
/* OCT- / OCT+ show the keys' octave (D-1494, D-1495): the LED in the shift's direction lights steadily, brighter the
 * further from 0, the other stays dark: 1 octave the glow (hal/fm1_input.h fm1_led_dim, the glow GLO > SYSTEM > PANEL >
 * LEDS sets), 2 the mid level over the glow (fm1_led_mid, lit 1 frame in 8), 3 lit. These are levels the scan already
 * gives each LED; nothing breathes, so PLAY's breath keeps its one speed. Needs led_bit (seq_ui.c) and fm1_led_key. */
#pragma once

static void leds_octave(void)
{
    uint32_t b, m = (uint32_t)(octave < 0 ? -octave : octave);
    for (b = 0; b < 2u; b++) {                      /* BTN_OCT_DOWN 0, BTN_OCT_UP 1 */
        uint32_t lv = (b ? octave > 0 : octave < 0) ? m : 0u;
        led_bit(fm1_led_dim, b, lv == 1u || lv == 2u);
        led_bit(fm1_led_mid, b, lv == 2u);
        fm1_led_key(b, lv >= 3u);
    }
}
