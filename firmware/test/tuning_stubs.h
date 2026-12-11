/* SPDX-License-Identifier: GPL-3.0-only */
/* What firmware/src/tuning.h needs besides cfg (ch, tun_key, tun_out), for the host tests that include it
 * (tuning_test.c, device_identity_test.c, settings_versions_test.c): the engine's table (engine.c eng_tuning,
 * eng_tuning_get) as a plain array with the last `now`, its adapt mode, chord count and chord table (#1834), the USB
 * send recorded, the menu's state and the save's timer. */
#define TUN_MTS 13u                             /* (ui.c's) */
#define TUN_ADAPT 14u
#define TUN_LAST 26u
#ifndef ENG_POOL
#define ENG_POOL
#endif
static int16_t eng_tun[12];
static int eng_tun_now = -1, eng_tun_calls;
static uint32_t eng_tun_adapt, eng_ad_seq;
static void eng_tuning(const int16_t *q, int now)
{
    memcpy(eng_tun, q, sizeof eng_tun);
    eng_tun_now = now;
    eng_tun_calls++;
    eng_tun_adapt = 0;                          /* (engine.c: a table turns adapt off) */
}
static void eng_tuning_get(int16_t *q) { memcpy(q, eng_tun, sizeof eng_tun); }
/* adaptive (#1834): the mode set last, the chord count and the table the engine would want (set by a test) */
static int16_t eng_ad_table[12];
static void eng_tuning_adapt(uint32_t mode) { eng_tun_adapt = mode; }
static uint32_t eng_ad_out, eng_ad_out_ms;
static uint32_t eng_adapt_out(uint32_t ms, uint32_t gap)   /* (engine.c's rule, eng_ad_seq the chord taken) */
{
    if (gap && (eng_ad_seq == eng_ad_out || (uint16_t)(ms - eng_ad_out_ms) < gap))
        return 0;
    eng_ad_out = eng_ad_seq;
    eng_ad_out_ms = (uint16_t)ms;
    return 1;
}
static void eng_adapt_table(int16_t *q) { memcpy(q, eng_ad_table, sizeof eng_ad_table); }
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
enum { MP_TUNING = 9 };                         /* (ui.c's) */
static uint8_t page, menu_pg;
#ifndef TUNING_STUBS_HAVE_UI_DIRTY                /* (a harness with its own ui_dirty defines this) */
static volatile uint8_t ui_dirty;
#endif
#include "../src/tuning.h"
