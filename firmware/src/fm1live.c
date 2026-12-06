/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* FM-1 Live over USB (#1716): apps on a computer that show and play the FM-1. Each part is silent until an app asks.
 *   Big Screen (pfkellogg/fm1_open, BIG_SCREEN.md; screen_mirror.c, MIT, included unchanged): the app sends
 *     F0 7D 'F' 'S' 00 F7 about once a second (01: and the whole screen again; 02: only the sound's name). The FM-1 sends
 *     every row it paints (lcd.c lcd_blit and lcd_fill_raw call mir_rows) and the sound playing (sm_name), and stops 3 s
 *     after the last hello (screen_mirror.c's own timer).
 *   The firmware's name for fm1-mirror: F0 7D 'F' 'L' 01 F7 is answered F0 7D 'F' 'L' 01 "MATRYOSHKA v1.37.0" F7.
 * The messages go out through the editor link's SysEx ring (usb.c) and never wait for it: live_send refuses a message the
 * ring has no room for whole, and a screen row also waits while notes are queued behind SysEx, so MIDI out keeps flowing.
 * Big Screen's rows queue in bank_buf, borrowed (main.c; 0 B of RAM of its own): only while bank_buf holds nothing (no
 * palette switch, rebuilt drawer or SLOT_GET in it, no preset glide under way), and given back at once when its owner
 * claims it (bank_claim, m1_glide_area: mir_drop). Rows that could not be queued, or were dropped, mean the whole screen
 * again once the queue has emptied (mir_lost). A row that does not fit waits for USB inside the draw (sm_poll and
 * lcd_service in turn), at most MIR_WAIT_MS; after a wait that ran out, nothing waits until the queue has emptied
 * (mir_slow), so a host that stops reading never slows the FM-1 for long.
 * Included by main.c (after bank_buf, m1_glide_area, pal_label and panel_repaint, before host_frame.h);
 * firmware/test/fm1live_test.c drives it on the host. */

#define SM_BUFFER M1_PATCH_MAX              /* screen_mirror.c's queue is bank_buf itself (a second tentative definition */
#define sm_buffer bank_buf                  /* of the same static array, its section kept: the file stays as upstream) */
#include "screen_mirror.c"
#undef sm_buffer

#define MIR_WAIT_MS 100u                    /* the longest a row waits for room in the queue */
#define MIR_NAME_MS 100u                    /* the sound's name looked at this often (screen_mirror.c sends a change) */
static uint8_t mir_have;                    /* the mirror holds bank_buf */
static uint8_t mir_lost;                    /* rows were not queued: the whole screen again once the queue has emptied */
static uint8_t mir_slow;                    /* a wait for room ran out: no row waits until the queue has emptied */
static uint8_t mir_up;                      /* the main loop runs (not the boot screens, the crash screen, an update) */
static uint32_t mir_name_t;

/* the SysEx ring takes all n bytes now, without waiting (usb.c ota_wire_send would wait for room) */
static int live_room(uint32_t n)
{
    return *(volatile uint8_t *)&usb.config && !usb.suspended && !sx_cut && SXQ - (so_w - so_r) >= (n + 2u) / 3u;
}
/* one F0..F7 message to the host: 0 sent, -2 no room now (try later), -1 no host */
static int live_send(const uint8_t *p, unsigned n)
{
    if (!*(volatile uint8_t *)&usb.config || usb.suspended)
        return -1;
    if (!live_room(n))
        return -2;
    return ota_wire_send(p, n) ? -2 : 0;
}
/* a screen row: also waits while notes are queued behind SysEx (usb.c ep1_tx sends SysEx first) */
static int mir_send(const uint8_t *p, unsigned n)
{
    if (mo_r != mo_w && so_r != so_w)
        return -2;
    return live_send(p, n);
}

/* bank_buf holds nothing of its owners: no palette switch or rebuilt drawer waits in it, no SLOT_GET borrow, no preset
 * load writing or gliding in it (engine.c's gl: a glide is over when its slots, holds and dip are) */
static int mir_bank_idle(void)
{
    return pal_next == PAL_NONE && !drw_len && !slot_bk && (gl.a != (gl_area_t *)bank_buf ||
                                                           (!gl.lock && !gl.n && !gl.nh && !gl.dir));
}
/* bank_buf for the mirror's queue: 1 when it has it */
static int mir_take(void)
{
    if (mir_have)
        return 1;
    if (!mir_bank_idle())
        return 0;
    eng_preset_snap();                      /* (a glide over: the area back from the engine, which reads it no more) */
    mir_have = 1;
    return 1;
}
/* bank_buf's owner takes it back (main.c bank_claim, m1_glide_area): the queue goes; rows not sent yet mean the whole
 * screen again (the queue's counts are screen_mirror.c's own: one compilation unit) */
static void mir_drop(void)
{
    if (!mir_have)
        return;
    if (sm_sent < sm_length)
        mir_lost = 1;
    sm_length = sm_sent = 0;
    mir_have = 0;
}
/* the mirror off at once (a crash, an update, update mode): nothing queued or sent from here */
static void mir_stop(void)
{
    mir_up = 0;
    mir_on = 0;
    mir_drop();
}

/* wait for room: one turn of sending and the main thread's MIDI (lcd_service draws nothing); 0 once MIR_WAIT_MS ran out */
static int mir_wait(uint32_t t0)
{
    if (mir_slow || fm1_ms - t0 >= MIR_WAIT_MS) {
        mir_slow = 1;
        return 0;
    }
    sm_poll(fm1_ms, mir_send);
    if (lcd_service)
        lcd_service();
    return sm_on();
}

/* lcd.c: h rows of w pixels at (x, y) go to the LCD from px (big endian, in lcd_line: swapped here and back in place) */
static void mir_rows(uint16_t *px, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i, n = w * h, t0 = fm1_ms;
    int ok = 0;
    if (!mir_on || !mir_up)
        return;
    while (!mir_take())                     /* (a glide ends within ~50 ms: waited; a palette switch or a drawer longer) */
        if (pal_next != PAL_NONE || drw_len || slot_bk || !mir_wait(t0)) {
            mir_lost = 1;
            return;
        }
    for (i = 0; i < n; i++)
        px[i] = (uint16_t)(px[i] >> 8 | px[i] << 8);
    while (!(ok = sm_rows(px, x, y, w, h)) && mir_wait(t0))
        ;
    for (i = 0; i < n; i++)
        px[i] = (uint16_t)(px[i] >> 8 | px[i] << 8);
    if (!ok)
        mir_lost = 1;
}

/* fm1-mirror's question: the firmware's name, as MENU > VERSION shows it */
static void live_info(void)
{
    static const uint8_t head[] = {0xF0, 0x7D, 'F', 'L', 1};
    static const char name[] = "MATRYOSHKA " FELUCCA_VERSION;
    uint8_t m[sizeof head + sizeof name];
    uint32_t i;
    for (i = 0; i < sizeof head; i++)
        m[i] = head[i];
    for (i = 0; name[i]; i++)
        m[sizeof head + i] = (uint8_t)name[i] & 0x7Fu;
    m[sizeof head + i] = 0xF7;
    (void)live_send(m, sizeof head + i + 1u);
}

/* a received frame (the bytes between F0 and F7): 1 if it was FM-1 Live's (host_frame.h, before the editor's) */
static int live_frame(const uint8_t *p, uint32_t n)
{
    if (n < 3u || p[0] != 0x7Du || p[1] != 'F')
        return 0;
    if (p[2] == 'S') {                      /* (Big Screen's: a hello is exactly F0 7D 'F' 'S' cmd F7) */
        if (n == 4u) {
            const uint8_t m[6] = {0xF0, 0x7D, 'F', 'S', p[3], 0xF7};
            (void)sm_sysex(m, 6u);
        }
        return 1;
    }
    if (p[2] == 'L' && n == 4u && p[3] == 1u) {
        live_info();
        return 1;
    }
    return 0;
}

/* the main loop's turn: what is queued goes out, a new viewer or dropped rows ask for the whole screen, the sound's name */
static void live_poll(void)
{
    mir_up = 1;
    sm_poll(fm1_ms, mir_send);
    mir_on = (uint8_t)sm_on();
    if (sm_length == 0u)
        mir_slow = 0;
    if (sm_take_full_request() || (mir_lost && mir_on && sm_length == 0u && mir_bank_idle())) {
        mir_lost = 0;
        panel_repaint();                    /* (the whole screen, every pixel: panel.c) */
    }
    if (!mir_on) {
        if (mir_have)
            mir_drop();                     /* (nobody watching: bank_buf back) */
        mir_lost = 0;
    }
    if (fm1_ms - mir_name_t >= MIR_NAME_MS && (sm_name_hello || sm_name_live)) {   /* (screen_mirror.c's: an app asks) */
        char s[PAL_LABEL];
        mir_name_t = fm1_ms;
        if (pal_cur != PAL_NONE)
            (void)pal_label(s, pal_cur, 0xFFFFu);
        else
            s[0] = 0;
        sm_name(s[0] ? s : m1_patch_name(), fm1_ms, live_send);
    }
}
