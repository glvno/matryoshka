/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* Host test of FM-1 Live's Big Screen (firmware/src/fm1live.c, #1716) through the real LCD driver (lcd.c, behind a model
 * of the panel) and the real screen_mirror.c:
 *   - silent until a hello: nothing is sent while no app asks, and editor frames are not taken;
 *   - what the app rebuilds from the rows it gets is the LCD's picture, pixel for pixel: fills, text, scanlines with every
 *     pixel different, the overlay under a card (dimmed, split around it), with the host reading at USB speed;
 *   - a host that stops reading: a draw waits at most MIR_WAIT_MS, then nothing waits; once the queue has gone, the whole
 *     screen again (panel_repaint);
 *   - bank_buf borrowed: a claim drops the queue and asks for the whole screen; a preset glide in it is waited for, then
 *     handed back (eng_preset_snap); a palette switch waiting in it drops the rows without a wait;
 *   - screen rows wait while notes are queued behind SysEx;
 *   - rows stop 3 s after the last hello;
 *   - the sound's name after a name-only hello (02), with no rows; fm1-mirror's firmware-name question answered.
 *   tools/fm1live_test.sh */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

/* ---- the panel: an ST7789 model behind lcd.c's HAL calls (CASET, RASET, RAMWR; big-endian pixels) ---- */
static uint16_t lcd_fb[240 * 240];
static uint8_t lc_cmd, lc_par[8], lc_np, lc_hi, lc_odd;
static uint32_t lc_x0, lc_x1, lc_y0, lc_y1, lc_x, lc_y;
static void fm1_lcd_hw_init(void) {}
static void fm1_lcd_baud(uint32_t b) { (void)b; }
static void fm1_lcd_backlight(uint32_t on) { (void)on; }
static void fm1_lcd_wait(void) {}
static void fm1_lcd_deselect(void) {}
static void fm1_lcd_send_cmd(uint8_t c)
{
    lc_cmd = c;
    lc_np = 0;
    lc_odd = 0;
    if (c == 0x2C) {
        lc_x = lc_x0;
        lc_y = lc_y0;
    }
}
static void fm1_lcd_send_data(const void *p, uint32_t n)
{
    const uint8_t *b = p;
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (lc_cmd == 0x2A || lc_cmd == 0x2B) {
            if (lc_np < 4u)
                lc_par[lc_np++] = b[i];
            if (lc_np == 4u && lc_cmd == 0x2A)
                lc_x0 = (uint32_t)lc_par[0] << 8 | lc_par[1], lc_x1 = (uint32_t)lc_par[2] << 8 | lc_par[3];
            if (lc_np == 4u && lc_cmd == 0x2B)
                lc_y0 = (uint32_t)lc_par[0] << 8 | lc_par[1], lc_y1 = (uint32_t)lc_par[2] << 8 | lc_par[3];
        } else if (lc_cmd == 0x2C) {
            if (!lc_odd) {
                lc_hi = b[i];
                lc_odd = 1;
                continue;
            }
            lc_odd = 0;
            if (lc_x < 240u && lc_y < 240u)
                lcd_fb[lc_y * 240u + lc_x] = (uint16_t)(lc_hi << 8 | b[i]);
            if (++lc_x > lc_x1) {
                lc_x = lc_x0;
                lc_y++;
            }
        }
    }
}
#include "../src/lcd.c"
#include "../src/font5x7.c"

/* ---- usb.c's SysEx ring, as the mirror sees it; the host reads host_rate packets a millisecond ---- */
#define SXQ 64u
static struct { uint8_t config, suspended; } usb = {1, 0};
static uint32_t so_w, so_r, mo_w, mo_r;
static uint8_t sx_cut;
static uint32_t host_rate = 16u;
static uint8_t wire[1u << 21];          /* every message sent, in order */
static uint32_t wire_n;
static int ota_wire_send(const uint8_t *p, uint32_t n)
{
    CHECK(SXQ - (so_w - so_r) >= (n + 2u) / 3u, "a message sent without room for it");
    CHECK(wire_n + n <= sizeof wire, "the wire log is full");
    memcpy(wire + wire_n, p, n);
    wire_n += n;
    so_w += (n + 2u) / 3u;
    return 0;
}

/* ---- main.c, ui.c, engine.c: what fm1live.c reads ---- */
static volatile uint32_t fm1_ms = 1000u;
#define M1_PATCH_MAX 3840u
static uint8_t bank_buf[M1_PATCH_MAX] __attribute__((aligned(4)));
#define PAL_NONE 0xFFu
#define PAL_LABEL 66u
static uint8_t pal_next = PAL_NONE, pal_cur = PAL_NONE;
static uint32_t drw_len;
static uint8_t slot_bk;
typedef struct { uint8_t bytes[928]; } gl_area_t;
static struct { gl_area_t *a; uint8_t n, nh, lock; int8_t dir; } gl;
static uint32_t snaps, glide_end;       /* eng_preset_snap calls; the glide under way ends at this fm1_ms (0: none) */
static void eng_preset_snap(void)
{
    gl.a = 0;
    gl.n = gl.nh = gl.lock = 0;
    gl.dir = 0;
    snaps++;
}
static uint8_t ui_full;
static void panel_repaint(void) { ui_full = 1; }   /* (panel.c's: the whole screen at the next draw; panel_test checks it) */
static char *pal_label(char *out, uint32_t pos, uint32_t px)
{
    (void)pos;
    (void)px;
    strcpy(out, "BRIGHT PAD | HERA 6");
    return out + strlen(out);
}
static const char *m1_patch_name(void) { return "TEST PATCH"; }
#define FELUCCA_VERSION "v1.37.0"
/* hal/fm1_input.h's matrix and LEDs, main.c's device test mode (what the remote panel drives) */
#define FM1_NCOL 11u
#define FM1_NKEY 41u
static const int8_t FM1_KEYMAP[6][FM1_NCOL] = {
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    { 5, 11,  4, 10,  3,  9,  2,  8, -1, -1, -1},
    {34, 35, 36, 37, 38, 40, 39, 13,  7,  6, 12},
    {23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33},
    { 0,  1, 15, 14, 17, 16, 19, 18, 20, 21, 22},
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
};
static uint8_t fm1_led[FM1_NCOL], fm1_led_dim[FM1_NCOL], fm1_led_breath[FM1_NCOL], fm1_led_mid[FM1_NCOL];
static void led_set(uint8_t *a, uint32_t id, int on)   /* (hal's fm1_led_key, on any of the four) */
{
    uint32_t p, r;
    for (p = 0; p < FM1_NCOL; p++)
        for (r = 1; r < 5u; r++)
            if (FM1_KEYMAP[r][p] == (int8_t)id)
                a[p] = (uint8_t)(on ? a[p] | 1u << r : a[p] & ~(1u << r));
}
static uint32_t held_btn, held_note;
static int32_t turned[7];
static int m1_test_key(uint32_t id, int down)
{
    if (id >= FM1_NKEY)
        return -1;
    if (id < 14u)
        held_btn = down ? held_btn | 1u << id : held_btn & ~(1u << id);
    else
        held_note = down ? held_note | 1u << (id - 14u) : held_note & ~(1u << (id - 14u));
    return 0;
}
static int m1_test_turn(uint32_t enc, int32_t clicks)
{
    if (enc >= 7u)
        return -1;
    turned[enc] += clicks;
    return 0;
}
static int mts_frame(const uint8_t *p, uint32_t n) { (void)p, (void)n; return 0; }   /* (tuning.h: no tuning frames here) */
#include "../src/fm1live.c"

/* ---- time: lcd.c's lcd_service runs during every transfer, and fm1live.c's wait calls it: a millisecond each ---- */
static void tick(void)
{
    uint32_t k = host_rate;
    fm1_ms++;
    while (k-- && so_r != so_w)
        so_r++;
    if (so_r == so_w)
        mo_r = mo_w;                    /* (usb.c ep1_tx: notes once the SysEx has gone) */
    if (glide_end && (int32_t)(fm1_ms - glide_end) >= 0) {
        gl.n = 0;
        glide_end = 0;
    }
}
static uint8_t app_on;                  /* the app says hello once a second (in the main loop's passes: host_poll) */
static uint32_t app_hello_t;
static void hello(uint8_t cmd)
{
    const uint8_t f[4] = {0x7D, 'F', 'S', cmd};
    CHECK(live_frame(f, 4), "a hello %u is taken", cmd);
    app_hello_t = fm1_ms;
}
static void pump(uint32_t ms)           /* main-loop passes, a millisecond apart */
{
    while (ms--) {
        tick();
        if (app_on && fm1_ms - app_hello_t >= 1000u)
            hello(0);
        live_poll();
    }
}

/* ---- the app: the picture rebuilt from the rows it got (F0 7D 'F' 'S' 01 row col runs F7) ---- */
static uint16_t app_fb[240 * 240];
static uint32_t app_at, app_rows, app_names, app_bad;
static char app_name[64];
static void app_read(void)
{
    while (app_at < wire_n) {
        uint32_t s = app_at, e = s;
        while (e < wire_n && wire[e] != 0xF7)
            e++;
        app_at = e + 1u;
        if (e - s >= 5u && wire[s] == 0xF0 && wire[s + 1] == 0x7D && wire[s + 2] == 'F' && wire[s + 3] == 'S' &&
            wire[s + 4] == 1u) {
            uint32_t y = wire[s + 5] | wire[s + 6] << 7, x = wire[s + 7] | wire[s + 8] << 7, k;
            app_rows++;
            for (k = s + 9u; k + 4u <= e; k += 4u) {
                uint32_t n = wire[k], c = wire[k + 1] | wire[k + 2] << 7 | (uint32_t)wire[k + 3] << 14;
                while (n--) {
                    if (x < 240u && y < 240u)
                        app_fb[y * 240u + x] = (uint16_t)c;
                    else
                        app_bad++;
                    x++;
                }
            }
            if (k != e)
                app_bad++;
        } else if (e - s >= 5u && wire[s] == 0xF0 && wire[s + 2] == 'F' && wire[s + 3] == 'S' && wire[s + 4] == 2u) {
            uint32_t i;
            for (i = 0; i + s + 5u < e && i < sizeof app_name - 1u; i++)
                app_name[i] = (char)wire[s + 5u + i];
            app_name[i] = 0;
            app_names++;
        }
    }
}
static uint32_t kl_count(uint32_t from, uint32_t *last)   /* Key Lights messages sent since `from` (the last's offset) */
{
    uint32_t i, n = 0;
    for (i = from; i + 18u <= wire_n; i++)
        if (wire[i] == 0xF0 && wire[i + 1] == 0x7D && wire[i + 2] == 'F' && wire[i + 3] == 'S' && wire[i + 4] == 5 &&
            wire[i + 17] == 0xF7)
            *last = i, n++;
    return n;
}
/* PANEL OUT: main.c's po_tick each millisecond with the panel as it is; the messages since `from` (cmd, args) */
static uint32_t po_btns, po_keys;
static int32_t po_oct, po_master = 127;
static void po_pump(uint32_t ms)
{
    while (ms--) {
        pump(1);
        po_tick(fm1_ms, po_btns, po_keys, po_oct, (uint32_t)(53 + 12 * po_oct), po_master);
    }
}
typedef struct { uint32_t t; uint8_t a[48]; uint32_t n; } po_msg_t;
static po_msg_t po_got[256];
static uint32_t po_n, po_at;
static void po_read(void)              /* (every PANEL OUT message since the last read, with the time it was read at) */
{
    while (po_at < wire_n) {
        uint32_t s = po_at, e = s;
        while (e < wire_n && wire[e] != 0xF7)
            e++;
        po_at = e + 1u;
        if (e - s >= 4u && wire[s] == 0xF0 && wire[s + 1] == 0x7D && wire[s + 2] == 0x50 && wire[s + 3] == 0x4F && po_n < 256u) {
            po_got[po_n].t = fm1_ms;
            po_got[po_n].n = e - s - 4u < 48u ? e - s - 4u : 48u;
            memcpy(po_got[po_n].a, wire + s + 4u, po_got[po_n].n);
            po_n++;
        }
    }
}
static void po_step(uint32_t ms) { while (ms--) { po_pump(1); po_read(); } }
static uint32_t picture_diff(void)
{
    uint32_t i, d = 0;
    app_read();
    for (i = 0; i < 240u * 240u; i++)
        d += app_fb[i] != lcd_fb[i];
    return d;
}

/* ---- what the UI draws: fills, text, scanlines of every pixel different, a small fill ---- */
static void scene(uint32_t seed)
{
    uint32_t y, i;
    pump(1);                            /* (the main loop's pass before the draw: the hellos, live_poll) */
    lcd_fill(0, 0, 240, 240, (uint16_t)(0x0841u * (seed & 3u)));
    text5x7(10, 10, "BIG SCREEN", 2, 0xFFFFu, 0x0000u);
    text5x7(10, 40, "MATRYOSHKA", 1, 0xF800u, 0x001Fu);
    for (y = 100; y < 130u; y++) {
        for (i = 0; i < 240u; i++)
            lcd_line[i] = (uint16_t)((i * 97u + y * 31u + seed) * 2654435761u >> 16);
        lcd_line_out(0, y, 240);
    }
    lcd_fill(200, 200, 30, 25, 0x07E0u);
    lcd_fill(5, 230, 1, 10, 0xFFE0u);
}
static void drain(void)                 /* until the queue has gone (the host reading) */
{
    uint32_t guard = 0;
    while ((sm_length || so_r != so_w) && guard++ < 100000u)
        pump(1);
}
/* the screen reader: the SAYs (F0 7D 53 52 10 flags text F7) sent since `from`, their texts and flags; returns how many */
static uint32_t sr_said(uint32_t from, char (*t)[ANN_MAX + 1u], uint8_t *fl, uint32_t max)
{
    uint32_t i, n = 0, k;
    for (i = from; i + 6u <= wire_n; i++)
        if (wire[i] == 0xF0 && wire[i + 1] == 0x7D && wire[i + 2] == 0x53 && wire[i + 3] == 0x52 && wire[i + 4] == 16u) {
            for (k = 0; i + 6u + k < wire_n && wire[i + 6u + k] != 0xF7 && k < ANN_MAX; k++)
                if (n < max)
                    t[n][k] = (char)wire[i + 6u + k];
            if (n < max) {
                t[n][k] = 0;
                fl[n] = wire[i + 5];
            }
            n++;
        }
    return n;
}
static uint32_t sr_bytes(uint32_t from)         /* screen reader messages since `from` */
{
    uint32_t i, n = 0;
    for (i = from; i + 4u <= wire_n; i++)
        n += wire[i] == 0xF0 && wire[i + 1] == 0x7D && wire[i + 2] == 0x53 && wire[i + 3] == 0x52;
    return n;
}
static void sr_page(void)                       /* a device page: a label and its readout on a row, two rows below */
{
    lcd_fill(0, 0, 240, 240, 0);
    text5x7(10, 10, "VOL", 1, 0xFFFFu, 0);
    text5x7(80, 10, "0.66", 1, 0xFFFFu, 0);
    text5x7(10, 30, "LFO 1 > CUTO", 1, 0xFFFFu, 0);
    text5x7(10, 50, "INIT *", 1, 0xFFFFu, 0);
    text5x7(10, 70, ">", 1, 0xFFFFu, 0);
}

int main(void)
{
    uint32_t t0, t_draw, sent;
    static const uint8_t info[] = {0xF0, 0x7D, 'F', 'L', 1, 'M', 'A', 'T', 'R', 'Y', 'O', 'S', 'H', 'K', 'A', ' ',
                                   'v', '1', '.', '3', '7', '.', '0', 0xF7};

    lcd_service = tick;                 /* (main.c: midi_yield) */
    /* silent until asked */
    pump(10);
    t0 = fm1_ms;
    scene(1);
    t_draw = fm1_ms - t0;               /* a draw's own time, a millisecond a transfer here, with nobody watching */
    pump(10);
    CHECK(wire_n == 0u, "nothing sent before a hello (%u bytes)", (unsigned)wire_n);
    {
        const uint8_t ed[4] = {0x7D, 0x4D, 0x31, 0x01};
        CHECK(!live_frame(ed, 4), "an editor frame is not FM-1 Live's");
    }
    printf("%s  silent until an app asks; editor frames go on to the editor\n", fails ? "FAIL" : "ok  ");

    /* a viewer: the whole screen, then what the UI draws, as the LCD has it */
    app_on = 1;
    hello(1);
    pump(1);
    CHECK(ui_full == 1, "a new viewer asks for the whole screen");
    ui_full = 0;
    scene(2);
    drain();
    CHECK(!mir_lost, "no row lost with the host reading");
    CHECK(picture_diff() == 0u, "the app's picture is the LCD's (%u pixels differ)", (unsigned)picture_diff());
    CHECK(!app_bad, "every row inside the screen and whole (%u bad)", (unsigned)app_bad);
    lcd_ovl = 1;                        /* a card shows: the page dimmed around it, nothing over the card */
    scene(3);
    lcd_ovl = 0;
    drain();
    CHECK(picture_diff() == 0u, "under a card: the app's picture is the LCD's (%u pixels differ)", (unsigned)picture_diff());
    printf("%s  the app's picture is the LCD's: fills, text, busy scanlines, the overlay under a card (%u rows)\n",
           fails ? "FAIL" : "ok  ", (unsigned)app_rows);

    /* a host that stops reading */
    hello(0);
    host_rate = 0;
    t0 = fm1_ms;
    scene(4);
    scene(5);
    CHECK(fm1_ms - t0 < 2u * t_draw + MIR_WAIT_MS + 10u, "a host that stopped reading holds two draws at most ~%u ms "
          "beyond their own %u (%u)", (unsigned)MIR_WAIT_MS, (unsigned)(2u * t_draw), (unsigned)(fm1_ms - t0));
    CHECK(mir_lost && mir_slow, "rows were dropped, and nothing waits");
    host_rate = 16u;
    drain();
    pump(2);
    CHECK(ui_full == 1, "once the queue has gone: the whole screen again");
    ui_full = 0;
    scene(5);
    drain();
    CHECK(picture_diff() == 0u, "after the repaint the app's picture is the LCD's (%u)", (unsigned)picture_diff());
    printf("%s  a host that stops reading: the draw waits at most %u ms, then the whole screen again\n",
           fails ? "FAIL" : "ok  ", (unsigned)MIR_WAIT_MS);

    /* bank_buf borrowed: a claim drops the queue; a glide is waited for; a palette switch drops the rows */
    hello(0);
    host_rate = 1u;
    scene(6);
    CHECK(mir_have && sm_length, "rows wait in bank_buf");
    mir_drop();                         /* main.c bank_claim */
    CHECK(!mir_have && !sm_length && mir_lost, "a claim takes bank_buf back and asks for the whole screen");
    host_rate = 16u;
    drain();
    pump(2);
    CHECK(ui_full == 1, "after a claim: the whole screen again");
    ui_full = 0;
    mir_drop();
    gl.a = (gl_area_t *)bank_buf;       /* a preset load's glide in it (m1_glide_area), over in 30 ms */
    gl.n = 1;
    glide_end = fm1_ms + 30u;
    snaps = 0;
    scene(7);
    CHECK(!mir_lost && snaps == 1u && !gl.a, "a glide is waited for, then bank_buf is the mirror's (lost %u, snaps %u)",
          mir_lost, (unsigned)snaps);
    drain();
    CHECK(picture_diff() == 0u, "after a glide the app's picture is the LCD's (%u)", (unsigned)picture_diff());
    mir_drop();
    mir_lost = 0;
    pal_next = 3;                       /* a palette switch waits in bank_buf */
    t0 = fm1_ms;
    scene(8);
    CHECK(mir_lost && !mir_have, "a palette switch in bank_buf: the rows dropped");
    CHECK(fm1_ms - t0 < t_draw + 10u, "... without a wait (%u ms, the draw's own %u)", (unsigned)(fm1_ms - t0),
          (unsigned)t_draw);
    pump(5);
    CHECK(!ui_full, "no repaint while bank_buf is held");
    pal_next = PAL_NONE;
    pump(2);
    CHECK(ui_full == 1, "bank_buf free again: the whole screen");
    ui_full = 0;
    scene(8);
    drain();
    CHECK(picture_diff() == 0u, "after a palette switch the app's picture is the LCD's (%u)", (unsigned)picture_diff());
    printf("%s  bank_buf borrowed: a claim drops the queue, a glide is waited for, a palette switch drops the rows\n",
           fails ? "FAIL" : "ok  ");

    /* notes first */
    {
        const uint8_t m[6] = {0xF0, 0x7D, 'F', 'S', 1, 0xF7};
        so_w = so_r + 1u;
        mo_w = mo_r + 1u;
        CHECK(mir_send(m, 6) == -2, "a row waits while notes are queued behind SysEx");
        CHECK(live_send(m, 6) == 0, "... other messages do not");
        so_r = so_w;
        mo_r = mo_w;
        CHECK(mir_send(m, 6) == 0, "the ring empty: the row goes");
        usb.config = 0;
        CHECK(mir_send(m, 6) == -1, "no host: refused");
        usb.config = 1;
    }
    printf("%s  rows let notes out first\n", fails ? "FAIL" : "ok  ");

    /* Key Lights and the remote panel */
    {
        const uint8_t turn_ccw[6] = {0x7D, 'F', 'S', 4, 2, 125}, turn_cw[6] = {0x7D, 'F', 'S', 4, 5, 3};
        const uint8_t edit_down[6] = {0x7D, 'F', 'S', 7, 6, 1}, key_down[6] = {0x7D, 'F', 'S', 7, 14 + 26, 1};
        const uint8_t master[6] = {0x7D, 'F', 'S', 6, 0x7F, 7};
        uint32_t at, last = 0, n;
        app_on = 0;
        pump(3100);                            /* (nobody asks) */
        CHECK(live_frame(turn_cw, 6) && turned[5] == 0, "a turn while no app asks does nothing");
        app_on = 1;
        hello(0);
        led_set(fm1_led, 6, 1);                /* EDIT lit */
        led_set(fm1_led, 14 + 3, 1);           /* key 3 lit */
        led_set(fm1_led_dim, 8, 1);            /* HOME glowing */
        led_set(fm1_led_breath, 14 + 26, 1);   /* key 26 breathing */
        led_set(fm1_led_dim, 6, 1);            /* (EDIT lit and in the glow: lit) */
        at = wire_n;
        pump(2);
        n = kl_count(at, &last);
        CHECK(n == 1u, "Key Lights at once for a new viewer (%u)", (unsigned)n);
        if (n) {
            uint32_t k = wire[last + 5] | wire[last + 6] << 7 | wire[last + 7] << 14 | (uint32_t)wire[last + 8] << 21;
            uint32_t b = wire[last + 9] | wire[last + 10] << 7;
            uint32_t gk = wire[last + 11] | wire[last + 12] << 7 | wire[last + 13] << 14 | (uint32_t)wire[last + 14] << 21;
            uint32_t gb = wire[last + 15] | wire[last + 16] << 7;
            CHECK(k == 1u << 3 && b == 1u << 6 && gk == 1u << 26 && gb == 1u << 8,
                  "lit key 3 and EDIT, glowing key 26 and HOME (%x %x %x %x)", k, b, gk, gb);
        }
        at = wire_n;
        pump(500);
        CHECK(kl_count(at, &last) == 0u, "no Key Lights while nothing changes, within a second");
        led_set(fm1_led, 0, 1);                /* OCT- lit: sent within 20 ms */
        pump(25);
        CHECK(kl_count(at, &last) == 1u && wire[last + 9] == (1u | 1u << 6), "a change sent at once");
        at = wire_n;
        pump(1000);
        CHECK(kl_count(at, &last) == 1u, "and once a second anyway");
        CHECK(live_frame(turn_ccw, 6) && turned[2] == -3, "04 2 125: K1 turned 3 clicks back (%d)", (int)turned[2]);
        CHECK(live_frame(turn_cw, 6) && turned[5] == 3, "04 5 3: K4 turned 3 clicks on (%d)", (int)turned[5]);
        CHECK(live_frame(edit_down, 6) && held_btn == 1u << 6, "07 6 1: EDIT pressed");
        CHECK(live_frame(key_down, 6) && held_note == 1u << 26, "07 40 1: key G5 pressed");
        CHECK(live_frame(master, 6) && held_btn == 1u << 6 && held_note == 1u << 26 && !turned[0] && !turned[1] &&
              !turned[6], "06: MASTER taken and ignored (D-1373)");
        app_on = 0;
        pump(3100);
        CHECK(!held_btn && !held_note, "what the app held is let go when its hellos stop");
        led_set(fm1_led, 0, 0), led_set(fm1_led, 6, 0), led_set(fm1_led, 17, 0);
        led_set(fm1_led_dim, 8, 0), led_set(fm1_led_breath, 40, 0), led_set(fm1_led_dim, 6, 0);
    }
    printf("%s  Key Lights (lit and glowing, on change, once a second) and the remote panel (turns, presses, MASTER "
           "ignored, let go at the end)\n", fails ? "FAIL" : "ok  ");

    /* PANEL OUT: PolarPatch's tests/panel_out_test.py, its checks against po_* as main.c drives them */
    {
        const uint8_t po_hello[5] = {0x7D, 0x50, 0x4F, 1, 1}, po_bye[4] = {0x7D, 0x50, 0x4F, 2};
        uint32_t i, hellos = 0, k1 = 0, k1_ok = 1, last_k1 = 0, sel = 0, mst = 0, edit = 0, keys5 = 0, keys0 = 0, oct65 = 0;
        int first_state = 0;
        po_at = wire_n;
        po_n = 0;
        po_btns = 1u << 6;                     /* EDIT held, a knob turned: nothing sent before a HELLO */
        po_knob(2, 5);
        po_step(500);
        po_btns = 0;
        CHECK(po_n == 0u, "panel out: nothing sent before a HELLO (%u)", (unsigned)po_n);
        CHECK(live_frame(po_hello, 5), "panel out: a HELLO is taken");
        po_step(500);
        po_btns = 1u << 6;                     /* EDIT */
        po_step(100);
        po_keys = 5;                           /* keys 0 and 2 */
        po_step(200);
        po_keys = 0;
        po_step(200);
        po_knob(0, 5), po_step(5), po_knob(0, 3);   /* KNOB 1: 5, then 3 within 20 ms */
        po_step(195);
        po_knob(4, -2);                        /* SELECT */
        po_step(200);
        po_oct = 1;                            /* OCT+ */
        po_step(600);
        CHECK(live_frame(po_hello, 5), "panel out: a second HELLO");
        po_step(2000);
        CHECK(live_frame(po_hello, 5), "panel out: a third HELLO");
        po_step(500);
        for (i = 0; i < po_n; i++) {
            const uint8_t *a = po_got[i].a;
            if (a[0] == 1) {
                hellos++;
                if (hellos == 1u)
                    CHECK(po_got[i].n > 6u && a[1] == 1 && a[2] == 53 && a[3] == 64 && a[4] == 27 && a[5] == 14 &&
                          !memcmp(a + 6, "MATRYOSHKA", 10), "panel out: the HELLO's answer: version 1, key 0 F3 (53) at "
                          "octave 0, 27 keys, 14 buttons, the name");
            } else if (a[0] == 16) {
                if (!first_state++)
                    CHECK(!a[1] && !a[2] && !a[3] && !a[4] && !a[5] && !a[6] && a[7] == 64, "panel out: STATE after the "
                          "HELLO: nothing down, octave 0");
                edit |= a[1] == 64;
                keys5 |= a[3] == 5;
                keys0 |= keys5 && a[3] == 0;
                oct65 |= a[7] == 65;
            } else if (a[0] == 17) {
                if (a[1] == 0) {
                    k1 += (uint32_t)(a[3] - 64);
                    k1_ok &= a[2] == 0 && (!last_k1 || po_got[i].t - last_k1 >= 20u);
                    last_k1 = po_got[i].t;
                }
                sel |= a[1] == 4 && a[3] == 62;
                mst |= a[1] == 7 && a[2] == 1 && a[3] == 127;
            }
        }
        CHECK(hellos == 3u, "panel out: an answer to each HELLO (%u)", (unsigned)hellos);
        CHECK(edit, "panel out: EDIT down: bit 6");
        CHECK(keys5 && keys0, "panel out: keys 0 and 2 down, then up");
        CHECK(oct65, "panel out: OCT+: the octave + 1 (65)");
        CHECK(k1 == 8u && k1_ok, "panel out: KNOB 1: 8 steps in all, relative, no two messages within 20 ms (%u)", (unsigned)k1);
        CHECK(sel, "panel out: SELECT: id 4, -2");
        CHECK(mst, "panel out: MASTER: its place after the HELLO (id 7, absolute, 127 here)");
        CHECK(live_frame(po_bye, 4), "panel out: BYE taken");
        i = po_n;
        po_btns = 1u << 6, po_knob(3, 4);
        po_step(500);
        CHECK(po_n == i, "panel out: BYE: silent");
        CHECK(live_frame(po_hello, 5), "panel out: HELLO again");
        po_step(5100);
        i = po_n;
        po_btns = 0;
        po_step(500);
        CHECK(po_n == i, "panel out: an app not heard from for 5 s: silent");
        po_oct = 0;
    }
    printf("%s  PANEL OUT: PolarPatch's checks (HELLO answer, STATE, knobs at most every 20 ms, MASTER, BYE, 5 s)\n",
           fails ? "FAIL" : "ok  ");

    /* 3 s after the last hello */
    app_on = 0;
    hello(0);
    pump(2999);
    CHECK(sm_on() && mir_on, "still on 2.999 s after the hello");
    pump(2);
    CHECK(!sm_on() && !mir_on && !mir_have, "off 3 s after the last hello, bank_buf back");
    sent = wire_n;
    scene(9);
    pump(100);
    CHECK(wire_n == sent, "nothing sent once it stopped (%u bytes)", (unsigned)(wire_n - sent));
    printf("%s  rows stop 3 s after the last hello\n", fails ? "FAIL" : "ok  ");

    /* the sound's name; the firmware's name */
    app_read();
    app_names = 0;
    hello(2);
    pump(MIR_NAME_MS + 1u);
    CHECK(!sm_on(), "a name-only hello sends no rows");
    app_read();
    CHECK(app_names == 1u && !strcmp(app_name, "TEST PATCH"), "the sound's name after a name-only hello (%u, '%s')",
          (unsigned)app_names, app_name);
    pal_cur = 0;
    pump(MIR_NAME_MS + 1u);
    app_read();
    CHECK(app_names == 2u && !strcmp(app_name, "BRIGHT PAD | HERA 6"), "a new name is sent ('%s')", app_name);
    pump(4000);
    sent = wire_n;
    pal_cur = PAL_NONE;
    pump(500);
    CHECK(wire_n == sent, "no name once nobody asks");
    {
        const uint8_t q[4] = {0x7D, 'F', 'L', 1};
        sent = wire_n;
        CHECK(live_frame(q, 4), "fm1-mirror's question is taken");
        CHECK(wire_n - sent == sizeof info && !memcmp(wire + sent, info, sizeof info), "answered with the firmware's name");
    }
    printf("%s  the sound's name (02) and the firmware's name (F0 7D 'F' 'L' 01 F7)\n", fails ? "FAIL" : "ok  ");

    /* the screen reader (announce.c, speak): silent with no reader; a HELLO is answered and the whole screen said; a
     * readout changed in place is said with its row's label once it stands; another page is said whole once it stands,
     * in SAYs of at most ANN_MAX; a reader not heard for 5 s: silent */
    {
        static const uint8_t sr_hello[5] = {0x7D, 0x53, 0x52, 1, 1}, sr_where[4] = {0x7D, 0x53, 0x52, 3};
        static char said[16][ANN_MAX + 1u];
        uint8_t fl[16];
        uint32_t n, i, len;
        char all[400];
        sent = wire_n;
        sr_page();
        pump(500);
        CHECK(sr_bytes(sent) == 0u, "reader: nothing sent with no reader");
        sent = wire_n;
        CHECK(live_frame(sr_hello, 5), "reader: a HELLO is taken");
        len = 6u + sizeof ANN_NAME + sizeof ANN_WORDS_URL;
        CHECK(wire_n - sent == len && wire[sent + 4] == 1u && wire[sent + 5] == 1u &&
                  !memcmp(wire + sent + 6, "MATRYOSHKA v1.37.0", sizeof "MATRYOSHKA v1.37.0") &&
                  !memcmp(wire + sent + 6 + sizeof ANN_NAME, ANN_WORDS_URL, sizeof ANN_WORDS_URL - 1u) &&
                  !strncmp(ANN_WORDS_URL, "https://matryoshka.lol/words/", 29),
              "reader: the HELLO answer: version 1, the firmware's name, 0, the words file's link (%s)", ANN_WORDS_URL);
        sent = wire_n;
        pump(RDR_MS + 1u);
        n = sr_said(sent, said, fl, 16);
        CHECK(n == 1u && fl[0] == ANN_NOW && !strcmp(said[0], "VOL 0.66, LFO 1 to CUTO, INIT edited"),
              "reader: a new reader hears the whole screen at once, in reading order, its marks put plainly (%u: '%s')",
              (unsigned)n, n ? said[0] : "");
        sent = wire_n;
        pump(300);
        CHECK(sr_bytes(sent) == 0u, "reader: an unchanged screen is not said again");

        lcd_fill(80, 10, 30, 7, 0);                                       /* K1 turned: the readout drawn again */
        text5x7(80, 10, "0.70", 1, 0xFFFFu, 0);
        sent = wire_n;
        pump(RDR_KNOB_MS / 2u);                                           /* (turned again before it stood) */
        CHECK(sr_bytes(sent) == 0u, "reader: a readout waits until it stands");
        lcd_fill(80, 10, 30, 7, 0);
        text5x7(80, 10, "0.71", 1, 0xFFFFu, 0);
        pump(RDR_KNOB_MS + RDR_MS + 2u);
        n = sr_said(sent, said, fl, 16);
        CHECK(n == 1u && fl[0] == ANN_NOW && !strcmp(said[0], "VOL 0.71"),
              "reader: a readout changed in place: its row's label and the newest value, once (%u: '%s')", (unsigned)n,
              n ? said[0] : "");

        sent = wire_n;                                                    /* another page: many rows */
        lcd_fill(0, 0, 240, 240, 0);
        for (i = 0; i < 12u; i++) {
            char s[24];
            snprintf(s, sizeof s, "ROW %u PARAMETER", (unsigned)i + 1u);
            text5x7(10, 10 + 18 * i, s, 1, 0xFFFFu, 0);
        }
        pump(RDR_SETTLE_MS - 10u);
        CHECK(sr_bytes(sent) == 0u, "reader: another page waits until it stands");
        pump(200);
        n = sr_said(sent, said, fl, 16);
        all[0] = 0;
        for (i = 0; i < n && i < 16u; i++) {
            CHECK(strlen(said[i]) <= ANN_MAX && fl[i] == (i ? 0u : ANN_NOW), "reader: SAY %u: %u characters, flags %u",
                  (unsigned)i, (unsigned)strlen(said[i]), fl[i]);
            strcat(all, i ? ", " : "");
            strcat(all, said[i]);
        }
        CHECK(n >= 2u && !strncmp(all, "ROW 1 PARAMETER, ROW 2 PARAMETER", 32) && strstr(all, "ROW 11 PARAMETER, ROW 12 PARAMETER"),
              "reader: another page is said whole once it stands, in SAYs of at most %u (%u: '%s')", ANN_MAX, (unsigned)n, all);

        sent = wire_n;
        CHECK(live_frame(sr_where, 4), "reader: WHERE is taken");
        pump(300);
        n = sr_said(sent, said, fl, 16);
        CHECK(n >= 2u && fl[0] == ANN_NOW && !strncmp(said[0], "ROW 1 PARAMETER", 15), "reader: WHERE: the whole screen again");

        pump(ANN_GONE_MS);
        sent = wire_n;
        sr_page();
        pump(500);
        CHECK(!ann_on() && sr_bytes(sent) == 0u, "reader: silent 5 s after the last HELLO");
    }
    printf("%s  the screen reader (HELLO answer, the whole screen, a readout, another page in SAYs of %u, WHERE, 5 s)\n",
           fails ? "FAIL" : "ok  ", ANN_MAX);

    if (fails) {
        printf("fm1live test FAILED (%d)\n", fails);
        return 1;
    }
    printf("fm1live test passed\n");
    return 0;
}
