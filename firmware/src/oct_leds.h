/* SPDX-License-Identifier: GPL-3.0-only */
/* OCT- / OCT+ show what they shift (D-1494, D-1495): the keys' octave, or on a device page or the environment of a kit
 * whose black keys reach more than 11 rows the drum bank they pick (D-520), as a shift up from the first bank. The LED
 * in the shift's direction lights steadily, brighter the further from 0, the other stays dark: 1 the glow (hal/fm1_input.h
 * fm1_led_dim, the glow GLO > SYSTEM > PANEL > LEDS sets), 2 the mid level over the glow (fm1_led_mid, lit 1 frame in
 * 8), 3 and up lit. These are levels the scan already gives each LED; nothing breathes, so PLAY's breath keeps its one
 * speed. Called on every change of the octave and on every redraw (panel.c), which follows each bank, page, focus or
 * patch change. Needs led_bit, drum_rows_now and drum_bank_in (seq_ui.c) and fm1_led_key. */
#pragma once

static void leds_octave(void)
{
    uint8_t map[ENG_DRUM_LIST], row[ENG_DRUM_LIST];
    uint32_t b;
    int32_t s = octave;
    if (ctl_modern && ((panel_held | lay_lock_bit) & PAGER_BTNS))
        s = g1s.verb_pg;                            /* the numbered layer's bank, including its first (both dark) */
    else if (page == 0 || page == PAGE_ENV) {
        uint32_t n = drum_rows_now(map, row);
        if (n > DRUM_KEYS)
            s = (int32_t)drum_bank_in(n);
    }
    uint32_t m = (uint32_t)(s < 0 ? -s : s);
    for (b = 0; b < 2u; b++) {                      /* BTN_OCT_DOWN 0, BTN_OCT_UP 1 */
        uint32_t lv = (b ? s > 0 : s < 0) ? m : 0u;
        uint32_t id = custom_button(b);
        led_bit(fm1_led_dim, id, lv == 1u || lv == 2u);
        led_bit(fm1_led_mid, id, lv == 2u);
        fm1_led_key(id, lv >= 3u);
    }
}
