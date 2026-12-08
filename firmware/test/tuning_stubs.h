/* SPDX-License-Identifier: GPL-3.0-only */
/* What firmware/src/tuning.h needs besides cfg (ch, tun_key, tun_out), for the host tests that include it
 * (tuning_test.c, device_identity_test.c, settings_versions_test.c): the engine's table (engine.c eng_tuning,
 * eng_tuning_get) as a plain array with the last `now`, the USB send recorded, the menu's state and the save's timer. */
#define TUN_MTS 13u                             /* (ui.c's) */
#ifndef ENG_POOL
#define ENG_POOL
#endif
static int16_t eng_tun[12];
static int eng_tun_now = -1, eng_tun_calls;
static void eng_tuning(const int16_t *q, int now)
{
    memcpy(eng_tun, q, sizeof eng_tun);
    eng_tun_now = now;
    eng_tun_calls++;
}
static void eng_tuning_get(int16_t *q) { memcpy(q, eng_tun, sizeof eng_tun); }
static uint8_t sent[64];
static uint32_t sent_n, sent_count;
static int ota_wire_send(const uint8_t *p, uint32_t n)
{
    memcpy(sent, p, n < sizeof sent ? n : sizeof sent);
    sent_n = n;
    sent_count++;
    return 0;
}
static uint32_t fm1_ms, gt_due;
static void gt_changed(uint32_t now) { gt_due = now | 1u; }
enum { PAGE_HOME, PAGE_MENU };
enum { MT_MIDI, MT_PANEL, MT_SYSTEM };
static uint8_t page, menu_tab, menu_page2;
#ifndef TUNING_STUBS_HAVE_UI_DIRTY                /* (a harness with its own ui_dirty defines this) */
static volatile uint8_t ui_dirty;
#endif
#include "../src/tuning.h"
