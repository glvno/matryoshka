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

/* fm1-mirror's question: the firmware's name, as GLO > SYSTEM > INFO > VERSION shows it */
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

/* Key Lights and the remote panel (BIG_SCREEN.md, MIT messages, written from it; D-1373, D-1382), only while an app asks
 * for the screen. Key Lights: F0 7D 'F' 'S' 05 keys (4 x 7 bits) buttons (2) glowing keys (4) glowing buttons (2) F7, from
 * the LEDs as the scan lights them (lit: fm1_led; glowing: the glow, a breath or the mid level, not lit), when they change
 * (at most every KL_MS) and every KL_EVERY_MS anyway. The remote panel: 04 e n turns encoder e by n clicks (7-bit signed),
 * 07 id down presses or lets go of button id (0..13) or key id - 14, through the device test mode's paths (main.c
 * m1_test_turn, m1_test_key: the scan's debounce, the panel's code, UPDATE MODE and FACTORY RESET refused meanwhile). Big
 * Screen's ids are the HAL's. 06 (MASTER) is taken and ignored: the app never reaches MASTER. What the app holds is let go
 * when its hellos stop. */
#define KL_MS 20u
#define KL_EVERY_MS 1000u
static int m1_test_key(uint32_t id, int down);
static int m1_test_turn(uint32_t enc, int32_t clicks);
static uint32_t kl_sent[4], kl_t;           /* keys, buttons, glowing keys, glowing buttons as last sent; when */
static uint8_t kl_new = 1;                  /* a new viewer: Key Lights at once */
static uint32_t rp_btn, rp_key;             /* what the app holds: buttons, keys */

static void kl_read(uint32_t *l)            /* the lights now: l[0] keys, l[1] buttons, l[2] glowing keys, l[3] glowing buttons */
{
    uint32_t p, r;
    l[0] = l[1] = l[2] = l[3] = 0;
    for (p = 0; p < FM1_NCOL; p++)
        for (r = 1; r < 5u; r++) {
            int32_t id = FM1_KEYMAP[r][p];
            uint32_t bit = 1u << r, glow = (uint32_t)(fm1_led_dim[p] | fm1_led_breath[p] | fm1_led_mid[p]) & bit;
            if (id < 0)
                continue;
            if (fm1_led[p] & bit)
                l[id < 14 ? 1 : 0] |= 1u << (id < 14 ? id : id - 14);
            else if (glow)
                l[id < 14 ? 3 : 2] |= 1u << (id < 14 ? id : id - 14);
        }
}
static void kl_poll(void)
{
    uint32_t l[4], i;
    uint8_t m[18];
    if (!kl_new && fm1_ms - kl_t < KL_MS)
        return;
    kl_read(l);
    if (!kl_new && l[0] == kl_sent[0] && l[1] == kl_sent[1] && l[2] == kl_sent[2] && l[3] == kl_sent[3] &&
        fm1_ms - kl_t < KL_EVERY_MS)
        return;
    m[0] = 0xF0, m[1] = 0x7D, m[2] = 'F', m[3] = 'S', m[4] = 5, m[17] = 0xF7;
    for (i = 0; i < 4u; i++) {
        m[5u + i] = (uint8_t)(l[0] >> (7u * i) & 127u);
        m[11u + i] = (uint8_t)(l[2] >> (7u * i) & 127u);
    }
    m[9] = (uint8_t)(l[1] & 127u), m[10] = (uint8_t)(l[1] >> 7 & 127u);
    m[15] = (uint8_t)(l[3] & 127u), m[16] = (uint8_t)(l[3] >> 7 & 127u);
    if (live_send(m, sizeof m) == 0) {
        for (i = 0; i < 4u; i++)
            kl_sent[i] = l[i];
        kl_t = fm1_ms;
        kl_new = 0;
    }
}
/* the app's presses let go (its hellos stopped) */
static void rp_release(void)
{
    uint32_t id;
    for (id = 0; id < FM1_NKEY; id++)
        if (id < 14u ? rp_btn >> id & 1u : rp_key >> (id - 14u) & 1u)
            (void)m1_test_key(id, 0);
    rp_btn = rp_key = 0;
}
static void rp_frame(const uint8_t *p)      /* 7D 'F' 'S' cmd a b, while an app asks */
{
    if (!sm_on())
        return;
    if (p[3] == 4u)
        (void)m1_test_turn(p[4], p[5] < 64u ? (int32_t)p[5] : (int32_t)p[5] - 128);
    else if (p[3] == 7u && p[4] < FM1_NKEY && !m1_test_key(p[4], p[5] != 0)) {
        uint32_t *h = p[4] < 14u ? &rp_btn : &rp_key, bit = 1u << (p[4] < 14u ? p[4] : p[4] - 14u);
        *h = p[5] ? *h | bit : *h & ~bit;
    }
}

/* PANEL OUT (PolarPatch, docs/PANEL_OUT.md, CC0; panel_out.c, MIT, included unchanged; D-1380): an app that sends
 * F0 7D 50 4F 01 01 F7 every ~2 s hears what the hands do: buttons and keys down, the octave, each knob as it turns, MASTER.
 * po_frame below, po_knob from main.c knobs_poll, po_tick from the main loop; silent 5 s after the last HELLO */
#define PO_NAME "MATRYOSHKA " FELUCCA_VERSION
#include "panel_out.c"
static int po_wire_send(const uint8_t *p, uint32_t n) { return live_send(p, n) ? -1 : 0; }
static const uint8_t PO_KNOB_ID[7] = {4, 5, 0, 1, 2, 3, 6};   /* the HAL's encoder -> PANEL OUT's knob id */

/* The screen reader (charlesvestal/fm1-reader, PROTOCOL.md; announce.c from fm1-base 12f0a0d, MPL-2.0, included unchanged;
 * D-1381): a page that sends F0 7D 53 52 01 01 F7 every ~2 s is sent what the screen says, as the screen says it, and
 * speaks it with the words file whose link the HELLO answer gives (firmware/words.tsv, tools/gen_words.py: ann_words.h,
 * web/public/words/). rdr_poll reads screen_text.h's table (#291), with no marks of its own: a hash of its texts and one
 * of their rows. The whole screen (a new reader, WHERE, or new rows or most texts new: another page, card or menu) is said
 * at once when asked, else once it has stood RDR_SETTLE_MS, in reading order, in as many SAYs as it takes (each at most
 * ANN_MAX, one a pass, each only when the SysEx ring has room for it whole); a readout changed in place (a knob) is said as
 * its row's label and the new text once it has stood RDR_KNOB_MS (ann_later). The texts placed since the screen was last
 * said (scr_band) are what changed. Silent with no reader. */
#define ANN_NAME "MATRYOSHKA " FELUCCA_VERSION
#define ANN_MAX 120u
#include "ann_words.h"
#include "announce.c"
#include "reader_text.h"
static int ann_wire_send(const uint8_t *p, uint32_t n) { return live_send(p, n) ? -1 : 0; }

#define RDR_MS 20u                          /* the table looked at this often */
#define RDR_SETTLE_MS 200u                  /* a new screen is said once it has stood this long */
#define RDR_KNOB_MS 120u                    /* a readout, likewise */
#define RDR_DONE 0xFFu
#define RDR_FULL 0xFFFFFFFFu                /* rdr_add: the text does not fit */
static uint32_t rdr_sum, rdr_rows, rdr_t, rdr_due;   /* the table's hash and its rows' when last looked at */
static uint16_t rdr_band;                   /* scr_band when the screen was last said: texts of later bands are new */
static uint8_t rdr_at = RDR_DONE, rdr_now;  /* the next text of the whole screen to say (reading order); its SAY cuts off */

static int rdr_new(const scr_text_t *t) { return (int16_t)(t->band - rdr_band) > 0; }
static int rdr_row(const scr_text_t *a, const scr_text_t *b) { return a->y < b->y + b->h && b->y < a->y + a->h; }
/* text b after o[0..k) (a: the text before it, set when k): a space on the same row, else ", ". Returns the new length:
 * k when b says nothing, RDR_FULL (o as it was) when it does not fit whole after something */
static uint32_t rdr_add(char *o, uint32_t k, const scr_text_t *a, const scr_text_t *b)
{
    uint32_t j = k, e;
    if (k) {
        if (!rdr_row(a, b))
            o[j++] = ',';
        o[j++] = ' ';
    }
    e = rdr_text(o, j, ANN_MAX, b->s);
    if (e == j || (e == ANN_MAX && k)) {
        o[k] = 0;
        return e == j ? k : RDR_FULL;
    }
    return e;
}
static void rdr_poll(void)
{
    uint8_t idx[SCR_N];
    char o[ANN_MAX + 1u];
    uint32_t n, i, k = 0, e, sum = 2166136261u, rows = 2166136261u, fresh = 0, w;
    const scr_text_t *p = 0;
    const char *s;
    if (!ann_on()) {
        rdr_at = RDR_DONE;
        return;
    }
    if (fm1_ms - rdr_t < RDR_MS)
        return;
    rdr_t = fm1_ms;
    w = (uint32_t)ann_where();
    n = scr_list(idx);
    for (i = 0; i < n; i++) {
        const scr_text_t *t = &scr_text[idx[i]];
        rows = (rows ^ t->y) * 16777619u;
        sum = (sum ^ ((uint32_t)t->x << 8 | t->y)) * 16777619u;
        for (s = t->s; *s; s++)
            sum = (sum ^ (uint8_t)*s) * 16777619u;
        fresh += (uint32_t)rdr_new(t);
    }
    if (w || (sum != rdr_sum && (rows != rdr_rows || 2u * fresh > n))) {
        rdr_at = 0;                         /* the whole screen: at once when asked, else once it stands */
        rdr_now = 1;
        rdr_due = fm1_ms + (w ? 0u : RDR_SETTLE_MS);
    } else if (sum != rdr_sum && rdr_at == RDR_DONE) {
        for (i = 0; i < n; i++) {           /* a readout: what is new, after its row's label */
            const scr_text_t *t = &scr_text[idx[i]], *a = i ? &scr_text[idx[i - 1u]] : 0;
            if (!rdr_new(t))
                continue;
            if (a && a != p && !rdr_new(a) && rdr_row(a, t) && (e = rdr_add(o, k, p, a)) != RDR_FULL)
                k = e, p = a;
            if ((e = rdr_add(o, k, p, t)) == RDR_FULL)
                break;
            k = e, p = t;
        }
        if (k)
            ann_later(o, ANN_NOW, RDR_KNOB_MS, fm1_ms);
        rdr_band = scr_band;
    }
    rdr_sum = sum;
    rdr_rows = rows;
    if (rdr_at == RDR_DONE || (int32_t)(fm1_ms - rdr_due) < 0)
        return;
    for (i = rdr_at; i < n && (e = rdr_add(o, k, p, &scr_text[idx[i]])) != RDR_FULL; i++)
        if (e != k)                         /* (as many texts as one SAY holds) */
            k = e, p = &scr_text[idx[i]];
    if (k && !live_room(k + 9u))
        return;                             /* (no room for it whole: the next pass) */
    ann.later_set = 0;                      /* (a readout still waiting is part of the screen being said) */
    if (k)
        ann_say(o, 0, rdr_now ? ANN_NOW : 0u);
    rdr_now = 0;
    rdr_at = (uint8_t)i;
    if (i >= n) {
        rdr_at = RDR_DONE;
        rdr_band = scr_band;
    }
}

/* a received frame (the bytes between F0 and F7): 1 if it was FM-1 Live's or a MIDI Tuning Standard scale/octave tuning
 * (tuning.h mts_frame, #1795) (host_frame.h, before the editor's). Not inlined:
 * host_poll is fast text (tools/build.py FAST_TEXT, in NOINIT), which has no room for FM-1 Live's protocols */
static __attribute__((noinline)) int live_frame(const uint8_t *p, uint32_t n)
{
    if (po_frame(p, n, fm1_ms) || ann_frame(p, n, fm1_ms) || mts_frame(p, n))
        return 1;
    if (n < 3u || p[0] != 0x7Du || p[1] != 'F')
        return 0;
    if (p[2] == 'S') {                      /* (Big Screen's: a hello is exactly F0 7D 'F' 'S' cmd F7) */
        if (n == 4u) {
            const uint8_t m[6] = {0xF0, 0x7D, 'F', 'S', p[3], 0xF7};
            (void)sm_sysex(m, 6u);
        } else if (n == 6u)
            rp_frame(p);
        return 1;
    }
    if (p[2] == 'L' && n == 4u && p[3] == 1u) {
        live_info();
        return 1;
    }
    return 0;
}

/* the main loop's turn: what is queued goes out, a new viewer or dropped rows ask for the whole screen, the sound's name */
static __attribute__((noinline)) void live_poll(void)   /* (not inlined: off fm1_main's frame, #1745) */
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
        kl_new = 1;
        if (rp_btn | rp_key)
            rp_release();
    } else
        kl_poll();
    if (fm1_ms - mir_name_t >= MIR_NAME_MS && (sm_name_hello || sm_name_live)) {   /* (screen_mirror.c's: an app asks) */
        char s[PAL_LABEL];
        mir_name_t = fm1_ms;
        if (pal_cur != PAL_NONE)
            (void)pal_label(s, pal_cur);
        else
            s[0] = 0;
        sm_name(s[0] ? s : m1_patch_name(), fm1_ms, live_send);
    }
    ann_tick(fm1_ms);
    rdr_poll();
}
