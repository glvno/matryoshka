/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 morgulbrut */
/* The panel core: what the FM-1's knobs, keys and buttons do, apart from the HAL. main.c's polls read the hardware and
 * hand it in (panel_held, panel_encoders, panel_keys, panel_edges), and its loop calls panel_status / panel_draw;
 * a host build (firmware/test/panel_test.c, the editor's emulator) drives the same functions with no hardware. What the
 * core asks of the outside are the hooks below (main.c on the device, stubs on a host): LEDs, the bank, SAVE, MIDI out,
 * a poly group's setting (the running patch's record). Needs ui.c, pages_ui.c, menu.c, seq_ui.c before it; panel_held
 * (the buttons held now, matrix ids as bits) is ui.c's. */

/* hooks */
static void leds_octave(void);
static void leds_play(void);
static void leds_panel(void);
static void leds_avail(void);
static void midi_send(uint32_t status, uint32_t d1, uint32_t d2);
static void midi_send_play(uint32_t b, uint32_t spp);   /* PLAY's Start 0xFA, Continue 0xFB after Song Position spp, Stop 0xFC
                                                         * (0: the one still waiting for its edge is dropped) */
static void preset_step(int32_t d);                     /* PRESET: the next / previous patch */
static void save_state(void);                           /* SAVE */
static void settings_store(void);                       /* the settings record now, alone (HOME + SAVE on the quick start) */
static int poly_row_set(uint32_t mod, uint32_t field, int32_t v);

static uint8_t knob_touched, button_touched;  /* the knob (1..6) / patch button (1..7) last moved: the bar shows it */
static uint8_t seq_held_used;                 /* SEQ is held and a black key muted a track, a white key soloed one (D-849), a
                                               * knob shifted the pattern (D-848) or erased P-locks (#519 Q2): its release
                                               * does not switch the page */
#define BTN_GLO_IDX 5u                /* GLO among the patch buttons (PANEL_BTN_ID): the FM-1's own page, never switching */
#define BTN_SEL_IDX 1u                /* SEL (#197): fixed, one level deeper; its jack a Gate */
#define BTN_ENV_IDX 2u                /* ENV (#197): fixed, the environment; its jack a Gate */
#define FIXED_BTNS ((1u << BTN_GLO_IDX) | (1u << BTN_SEL_IDX) | (1u << BTN_ENV_IDX))
static uint8_t play_turned;                   /* PRESET turned the tempo while PLAY was held: its release does not start / stop */
static uint8_t play_hinted;                   /* PLAY held alone a moment: the bar said where the tempo is (#582, CLASSIC); a combination
                                               * that uses PLAY sets play_turned, which keeps it from showing */
static uint32_t play_down_ms;                 /* fm1_ms of PLAY's press */
#define PLAY_HINT_MS 600u
static uint8_t play_auto;                     /* leds_play is told of a start or stop play once made itself (#632; the editor's
                                               * FM-1 tab plays its own play once, fm1_ui.c) */
static uint8_t play_once_asked;               /* SEQ held + PLAY started play once: counts up (fm1_ui.c tells the page) */
static uint8_t home_turned;                   /* PRESET turned the patch, or K1..K4 turned fine, while HOME was held: its release does
                                               * not go back (#395, #340) */
/* OCT- and OCT+ act when let go (D-245): a release changes the octave or the step page only if the other OCT was not
 * pressed while it was held; both down opens the controls sheet. The bits (matrix ids 0, 1) of the OCTs whose release
 * does nothing; MODERN's SAVE and GLO used since their press (OU_*: their release then does nothing of its own); OU_KEYS,
 * MODERN: the held keys used since the first went down (a button pressed, a knob turned, or a key taken by a row of
 * the layout), so a key let go on the roll's selected step adds or deletes nothing (the cancel rule, D-1917, D-2008) */
static uint8_t oct_used;
#define OU_FX 0x04u
#define OU_LFO 0x08u
#define OU_ARP 0x10u
#define OU_KEYS 0x20u
#define OU_SAVE 0x40u
#define OU_GLO 0x80u

static const uint8_t PANEL_BTN_ID[ENG_PANEL_BUTTONS] = {2, 3, 4, 5, 6, 7, 10};   /* (SEQ 11 and REC 13: the step page, seq_ui.c) */

/* The device's own buttons (matrix ids, M-VAVE's fm1_open order): OCT- 0, OCT+ 1: octave; SAVE 9: write the patch into its slot
 * (in the menu: and close it); HOME 8: tap = the device's first page, then the patch's home page, out of a dive back
 * along the trail (home_tap); PLAY 12: the transport. The others are the patch's (PANEL_BTN_ID). */
#define BTN_OCT_DOWN 0u
#define BTN_OCT_UP 1u
#define BTN_HOME 8u
#define BTN_SEL 3u                    /* SEL (SCL in Felucca's table): arms the device in focus (#395) */
#define BTN_GLO 7u
/* the buttons that act on the FM-1 itself in sandbox mode (sandbox_ui.c); the others only go out as MIDI */
#define SB_OWN_BTNS ((1u << BTN_OCT_DOWN) | (1u << BTN_OCT_UP) | (1u << BTN_HOME) | (1u << BTN_PLAY) | (1u << BTN_GLO))
/* the buttons whose work is done in the editor in sandbox mode: a nudge says so (D-232, D-249), they still go out as MIDI */
#define SB_NUDGE_BTNS ((1u << BTN_SAVE) | (1u << BTN_REC) | (1u << BTN_SEQ) | (1u << BTN_ENV) | (1u << BTN_SEL))

/* Nudges (D-249): a control that cannot act where it is pressed says why in the header, in at most 26 characters. Only
 * from a button or a knob: a key edge never draws (D-228), so a key in sandbox mode asks for the MIDI OUT nudge with
 * sb_mout_due and panel_status shows it */
#define NUDGE_MS 1500u
static uint8_t sb_mout_due;
static void sb_mout_nudge(void) { ui_msg(MSG_MIDI_OUT_OFF, NUDGE_MS); }   /* (26 characters) */
static void sb_nudge(uint32_t p)                    /* SAVE, REC, SEQ, ENV or SEL pressed in sandbox mode: where that is done */
{
    if (!cfg.midi_out) {                            /* (nothing reaches the editor without it) */
        sb_mout_nudge();
        return;
    }
    ui_msg(p & (1u << BTN_SAVE) ? MSG_SANDBOX_SAVE : p & (1u << BTN_REC) ? MSG_SANDBOX_REC
           : p & (1u << BTN_SEQ) ? MSG_SANDBOX_SEQ : p & (1u << BTN_ENV) ? MSG_SANDBOX_ENV
           : MSG_SANDBOX_ARM, NUDGE_MS);
}

/* HOME held + PRESET (#395), and PRESET in the menu: the next / previous patch, its name over the bars (#170); HOME's
 * release then does not go back. In sandbox mode the editor's Live holds it (live.c). An empty bank: a nudge (D-249).
 * Unsaved changes: Save changes? first (ask_first), the turn held back until it is answered */
static void patch_turn(int32_t d)
{
    if (panel_held >> BTN_HOME & 1u)
        home_turned = 1;
    if (!sb_on && !bank_mask) {
        ui_msg(MSG_BANK_EMPTY, NUDGE_MS);
        return;
    }
    if (ask_first()) {
        ask_open(d, PAL_NONE);
        return;
    }
    if (!sb_on)
        pages_patch_ask();
    preset_step(d);
}

/* MIDI out (#115, GLO > MIDI > NOTES > MIDI OUT; docs/ARCHITECTURE.md "MIDI out map"): every panel control as it is touched, whatever
 * it does here, so a host can mirror or replay the panel. Buttons: CC 127 on the press, 0 on the release (by matrix id
 * below); SELECT / ALGO / PRESET: relative CCs (1..63 up, 127..65 down, two's complement); MASTER: CC 7; PLAY also Start /
 * Stop when it starts / stops the transport; keys as notes; K1..K4 as CC 16..19 (their rows' positions). */
static const uint8_t BTN_CC[14] = {92, 93, 80, 81, 82, 83, 84, 85, 87, 88, 86, 89, 91, 90};
#define CC_SELECT 20u
#define CC_ALGO 21u
#define CC_PRESET 23u
#define CC_MASTER 7u
static const uint8_t ENC_CC[7] = {CC_SELECT, CC_ALGO, 0, 0, 0, 0, CC_PRESET};

/* clicks of an encoder as a relative CC value (two's complement, at most 63 a message) */
static uint32_t rel_cc(int32_t c) { return c > 0 ? (uint32_t)(c > 63 ? 63 : c) : 128u - (uint32_t)(c < -63 ? 63 : -c); }

/* the MASTER pot moved (0..1023, smoothed): CC 7 when its 7-bit value changes by more than the pot's jitter */
static void panel_master(uint32_t adc)
{
    static int32_t sent = -1;
    int32_t v = (int32_t)(adc > 1023u ? 1023u : adc);
    if (sent >= 0 && (v >> 3) == (sent >> 3))
        return;
    if (sent >= 0 && v - sent < 6 && sent - v < 6 && v >> 3 != 0 && v >> 3 != 127)
        return;
    sent = v;
    midi_send(0xB0u, CC_MASTER, (uint32_t)v >> 3);
}

/* a patch button pressed / let go (index into PANEL_BTN_ID): a switching one flips on the press, the others act while held;
 * a switch is kept in the patch (SAVE stores it). A Toggle (#116) bypasses its modules while on. The same for the panel
 * and CC 80..86 coming in. */
static void panel_button_set(uint32_t b, int down);
static void panel_button(uint32_t b, int down) { panel_button_set(b, down); }
static void page_button(uint32_t b, int down);
static void page_set(uint32_t p);
static void page_mask(void);
static void screen_back(void);                 /* (below: one step back on the trail) */
static uint32_t glo_t0;                        /* fm1_ms | 1 of a GLO press in the menu, 0: none; bit 1: its 2 s hold fired (menu_fire) */
static int fx_button(uint32_t b, int down);
static void panel_patch_follow(void);
static void panel_button_set(uint32_t b, int down)
{
    const uint8_t *pn;
    panel_patch_follow();
    if (ctl_modern && b != BTN_GLO_IDX)
        return;                                     /* no patch actions, including incoming button CCs */
    if (fx_button(b, down))
        return;
    if (eng_button_kind(b) == ENG_BTN_PAGE && !(FIXED_BTNS >> b & 1u)) {   /* a page list (#117): its own press / hold rules */
        page_button(b, down);
        return;
    }
    if (b == BTN_GLO_IDX) {                        /* GLO (#118, #395): the menu on TIME > TEMPO (#1861); in the menu a tap goes back
                                                     * and a 2 s hold does an armed row (glo_t0, panel_edges). Its jack as a Gate.
                                                     * MODERN (G1, D-1917): its own job when it is let go after a tap (held, its
                                                     * bar: held_ui.c); held 2 s, an armed row, in the menu or TRACKS' CLEAR ALL */
        int open = 0;
        if (down && page != PAGE_MENU && !ctl_modern)
            open = 1;
        else if (down)
            glo_t0 = (fm1_ms & ~3u) | 1u;
        else if (glo_t0) {
            if (!(glo_t0 & 2u) && !(oct_used & OU_GLO)) {   /* (MODERN: OU_GLO, used or its bar showed) */
                if (page == PAGE_MENU || !ctl_modern)
                    screen_back();
                else
                    open = 1;
            }
            glo_t0 = 0;
        }
        if (open) {
            menu_open();                            /* (on TIME > TEMPO; HOME back from the environment it opened keeps the
                                                     * page it was on, D-249) */
            page_set(PAGE_MENU);
        }
    }
    if (ctl_modern)
        return;
    pn = m1_panel();
    uint32_t tog = pn ? ((uint32_t)pn[0] | (uint32_t)pn[1] << 8) & ~FIXED_BTNS : 0u, mask = eng_buttons_get(), was = mask;
    if (tog >> b & 1u) {
        if (down)
            mask ^= 1u << b;
    } else {
        mask = down ? mask | 1u << b : mask & ~(1u << b);
    }
    if (mask == was || (((tog >> b) & 1u || eng_button_kind(b) == ENG_BTN_TOGGLE) && pal_refuse()))
        return;                                     /* (a palette switch waits: what SAVE keeps stays as it is) */
    if (!eng_buttons(mask)) {                       /* (a Toggle bypasses its modules, engine.c) */
        ui_msg(MSG_FX_MEMORY, 1500);
        return;
    }
    mask = eng_buttons_get();
    if (eng_button_kind(b) == ENG_BTN_TOGGLE) {     /* ... in the running binary too: SAVE keeps a switched one */
        const uint8_t *t;
        uint32_t k, n = eng_button_targets(b, &t);
        for (k = 0; k < n; k++)
            m1_patch_bypass(t[k], (int)(mask >> b & 1u));
    }
    if (tog >> b & 1u)
        m1_panel_on(mask & tog);
    leds_panel();
    if (down && !(FIXED_BTNS >> b & 1u) && panel_btn_job(b)) {   /* (GLO, SEL, ENV say what they do themselves: no "SEL ON";
                                                     * a button with no job gives a nudge instead, panel_edges) */
        button_touched = (uint8_t)(b + 1u);
        ui_rows();
    }
}

/* The trail (#114): every screen change by a button (SEQ, opening the menu; page buttons and GLO later) leaves a step
 * of where it came from; a HOME tap on such a screen goes back one (home_tap). ALGO / SELECT / HOME moving on the device
 * pages are no steps. The oldest step goes when the trail is full. */
#define TRAIL_MAX 8u
static struct { uint8_t page, dev, pg; int8_t lbtn; uint8_t lstep; } trail[TRAIL_MAX];   /* (lbtn: a page list on, -1 none) */
static uint8_t trail_n;

/* a step on the trail: where we are now (the oldest step goes when it is full) */
static void trail_push(void)
{
    if (trail_n == TRAIL_MAX) {
        uint32_t i;
        for (i = 1; i < TRAIL_MAX; i++)
            trail[i - 1u] = trail[i];
        trail_n--;
    }
    trail[trail_n].page = page;
    trail[trail_n].dev = (uint8_t)pg_cur_dev;
    trail[trail_n].pg = (uint8_t)pg_cur_page;
    trail[trail_n].lbtn = pg_list_btn;
    trail[trail_n].lstep = pg_list_step;
    trail_n++;
}

static void page_show(uint32_t p)
{
    page = (uint8_t)p;
    pg_strip_dirty = 1;
    if (page != PAGE_SEQ) {                         /* (leaving the SEQ page: REC goes on, #395; seq_leave) */
        seq_leave();
        seq_leds_off();
    } else
        seq_arm_shown(1);                           /* (the SEQ page arms the track it shows, #395) */
    if (dev_like() && !sb_on && !eng_overload && !load_err && pal_next == PAL_NONE)   /* (NEXT: is ui.c's bar, #1196) */
        msg_until = 0;                              /* (the device page and GLO's draw their header with the rest) */
    else
        header_draw();
    leds_play();
    leds_panel();                                   /* (GLO is lit while its page shows) */
    if (page == PAGE_ENV && !ctl_modern) {          /* its rows are drawn whole, edge to edge: only the strips above and
                                                     * below them are cleared (the menu, SEQ and SONG pages clear their
                                                     * own ground when drawn whole) */
        lcd_fill(0, BAR_H, 240, ENV_Y0 - BAR_H, C_BG);
        lcd_fill(0, ENV_Y0 + ENV_ROWS * ENV_ROW_H, 240, 240u - ENV_Y0 - ENV_ROWS * ENV_ROW_H, C_BG);
    }
    view_draw(1);
}

/* HOME tapped: one step back along the trail (the device page in focus then, if it moved); nothing when the trail is empty */
static void screen_back(void)
{
    if (!trail_n)
        return;
    trail_n--;
    pg_list_btn = trail[trail_n].lbtn;
    pg_list_step = trail[trail_n].lstep;
    pg_list_peek = 0;
    pg_strip_dirty = 1;
    uint32_t d = trail[trail_n].dev;
    int restore = trail[trail_n].page == 0u || trail[trail_n].page == PAGE_ENV;
#ifdef MT_CONTROLS
    /* Keep the way out of a menu or FX dive, not a device on a track we left. */
    if (ctl_modern && restore && d < pg_ndev && mt_owner[d] < pg_ndev && mt_owner[d] != pages_track_device(seq_module()))
        restore = 0;
#endif
    if (restore && pages_focus(d, trail[trail_n].pg) && pg_cur_dev < pg_ndev)
        m1_focus_now(pg_cur_dev, pg_cur_page);
    page_show(trail[trail_n].page);
    page_mask();
}

/* ---- MODERN's jumps (D-1914, D-1932, D-1981): SEQ to STEPS (the grid of the track in view), on STEPS to SONG, on SONG
 * back; ENV on STEPS or SONG to TRACKS and back (tracks_jump); HOME from STEPS to the track's instrument.
 * TRACKS, STEPS and SONG need a Steps track. A jump with SEQ is no dive: it leaves no step on the trail */
static void set_go(uint32_t p)
{
    if (p && !eng_steps_count()) {
        ui_msg(MSG_NO_STEPS, NUDGE_MS);
        return;
    }
    trail_n = 0;
    pg_list_btn = -1;
    if (p == page)
        return;
    if (p == PAGE_SONG)
        song_prep();
    df_pg = 0;
    page_show(p);
    if (p == PAGE_ENV)
        seq_arm_shown(1);                           /* (TRACKS: the keys play the track in view, as on STEPS) */
}
/* ENV tapped on STEPS or SONG: TRACKS, a step on the trail (the keys play the track in view, as on STEPS); on TRACKS, back
 * (the environment: the patch's tracks, armed there) */
static void tracks_jump(void)
{
    if (page == PAGE_ENV) {
        if (trail_n)
            screen_back();
        else
            set_go(PAGE_SEQ);
    } else if (eng_steps_count()) {
        df_pg = 0;
        page_set(PAGE_ENV);
        seq_arm_shown(1);
    }
}

/* HOME tapped (#391, #365, D-243). A device page: its device's first page; a device's first page: the patch's home page
 * (pages_home: the first device that is no frame), drawn as SELECT / ALGO draw a page; the home page itself: nothing. A
 * move between device pages is no step on the trail, and landing on the home page clears it. The menu: its area's first
 * page, from there one step back (#1861, menu_home). A dive (the menu, SEQ, SONG, the environment), a Page button's list
 * showing on a device page, and sandbox mode (the page is the editor's): one step back along the trail. MODERN: a Page
 * button held and peeking, its peek ends as its release would end it, and the release then does nothing (the owner
 * 2026-12-20, page_peek_test.h) */
static void page_peek_drop(void);
static void home_tap(void)
{
    uint32_t home;
    if (page == PAGE_MENU && menu_home())
        return;
    if (ctl_modern && pg_list_peek) {
        page_peek_drop();
        return;
    }
    if (ctl_modern && !sb_on && page != 0u && (page == PAGE_SEQ || !trail_n)) {
        /* STEPS is a jump even when the editor followed it onto the trail. SEQ keeps its track and cursor. */
        trail_n = 0;
        pg_list_btn = -1;
        pages_ensure();
        if (page == PAGE_SEQ ? pages_track_home(seq_module(), 0, 0) : pages_focus(pages_home(), 0))
            m1_focus_now(pg_cur_dev, pg_cur_page);
        page_show(0);
        page_mask();
        return;
    }
    if (page != 0u || sb_on || pg_list_btn >= 0) {
        if (!trail_n && page == 0u && !sb_on) {     /* (the list's step gone off a full trail: HOME still leaves it) */
            pg_list_btn = -1;
            pg_strip_dirty = 1;
            page_mask();
            ui_dirty = 2;
        }
        screen_back();
        return;
    }
    pages_ensure();
    home = pages_home();
    if (pg_cur_page != 0u ? pages_focus(pg_cur_dev, 0) : pg_cur_dev != home && pages_focus(home, 0)) {
        pages_moved();
        if (pg_cur_dev < pg_ndev)
            m1_focus_now(pg_cur_dev, pg_cur_page);
        ui_rows();
    }
    if (pg_cur_dev == home && pg_cur_page == 0u)
        trail_n = 0;
}

/* a button opens screen p: a step on the trail; the same button again (p showing) goes back */
static void page_set(uint32_t p)
{
    if (page == p) {
        screen_back();
        return;
    }
    trail_push();
    page_show(p);
}

/* FX on a device page or the environment (the FX drawer, 1.26.3): the effect the rack has for here (pages_ui.c
 * fx_target: the drawer of the instrument on show, else of the armed one, else the Output drawer) on its first page, a
 * step on the trail; FX again from there goes back. A patch with an FX rack (an effect or a drawer, ui.c fx_rack) shadows
 * its own FX button job, as the master FX bus did; one with none keeps it (a Toggle, a Page button, a Gate with a cable),
 * and FX set to Nothing there, like a drawer with no effect for here, says NO FX IN THE RACK. The SEQ and SONG pages keep
 * FX's jobs there (D-946). On GLO > SOUND > MEMORY it opens the row picked (memory_view.h) */
static uint8_t fx_step;                             /* trail_n just after FX's step on the trail, 0 none */
static int fx_takes(uint32_t b)
{
    int mem = page == PAGE_MENU && menu_pg == MP_MEMORY;
    return b == 0u && !sb_on && (page == 0u || mem || (!ctl_modern && page == PAGE_ENV))
        && (ctl_modern || mem || fx_rack() || (eng_button_kind(0) == ENG_BTN_NOTHING && !panel_btn_job(0)));
}
static int fx_button(uint32_t b, int down)
{
    uint32_t e, d, g;
    if (!fx_takes(b))
        return 0;
    if (!down)
        return 1;
    pages_ensure();
    if (page == PAGE_MENU) {
        if (!mem_target(&d, &g)) {
            ui_msg("NOT ON A PAGE", 1500);
            return 1;
        }
        goto open;
    }
    e = fx_target();
    if (e == UINT32_MAX || (d = pages_dev_of(eng_fx_device(e))) >= pg_ndev) {
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        if (ctl_modern && mt_open_fx()) return 1;
#endif
        ui_msg(MSG_NO_FX, 1500);
        return 1;
    }
    g = fx_first_page(d, e);
    if (page == 0u && pg_list_btn < 0 && pg_cur_dev == d && pg_cur_page == g) {   /* there already: back, when FX came */
        if (fx_step && fx_step == trail_n)
            screen_back();
        return 1;
    }
open:
    trail_push();
    fx_step = page == PAGE_MENU ? 0u : trail_n;     /* (from MEMORY: FX there is no way back) */
    pg_list_btn = -1;                               /* (a Page button's list leaves, as SELECT leaves it) */
    pg_list_peek = 0;
    pg_strip_dirty = 1;
    pages_focus(d, g);
    m1_focus_now(pg_cur_dev, pg_cur_page);
    if (page != 0u)
        page_show(0);
    else {
        pages_moved();
        leds_panel();
        ui_rows();
    }
    page_mask();
    return 1;
}

/* ---- Page buttons (#117): a press puts the next page of the button's list on K1..K4 (round the list; the first press
 * a step on the trail, so HOME goes back to where you were); held, its first page shows while it is down. While one of
 * its pages shows the button is engaged (lit, its jack high) and the top bar names it. ALGO steps the list, HOME leaves it
 * (home_tap), SELECT too as it moves the device. */
#define PAGE_HOLD_MS 400u
static int8_t page_held = -1;                       /* the Page button down now, -1 none */
static uint8_t page_used;                           /* MODERN: another button pressed while it is down, its release then
                                                     * does nothing of its own (the cancel rule, D-1917) */
static uint32_t page_t0;                            /* fm1_ms of its press */
static int8_t peek_btn;                             /* what showed before a hold peeked: the list, its step, the focus */
static uint8_t peek_step, peek_dev, peek_pg;

/* the Page buttons' jacks: high while held or while their list shows (the other buttons' bits stay) */
static void page_mask(void)
{
    uint32_t b, mask = eng_buttons_get(), was = mask;
    for (b = 0; b < ENG_PANEL_BUTTONS; b++)
        if (eng_button_kind(b) == ENG_BTN_PAGE) {
            int on = page_held == (int8_t)b || pg_list_btn == (int8_t)b;
            mask = on ? mask | 1u << b : mask & ~(1u << b);
        }
    if (mask != was) {
        eng_buttons(mask);
        leds_panel();
    }
}

/* the list's page in focus (the first while a hold peeks) */
static void list_focus(void)
{
    const uint8_t *l;
    uint32_t n = pg_list_btn >= 0 ? pages_list((uint32_t)pg_list_btn, &l) : 0u, k;
    if (!n)
        return;
    k = pg_list_peek ? 0u : pg_list_step % n;
    if (pages_focus(l[2u * k], l[2u * k + 1u]))
        m1_focus_now(pg_cur_dev, pg_cur_page);
    pg_strip_dirty = 1;
    ui_dirty = 2;
}

/* a hold's peek at a list ends: back to what showed before it */
static void page_peek_end(void)
{
    pg_list_peek = 0;
    pg_list_btn = peek_btn;
    pg_list_step = peek_step;
    if (pages_focus(peek_dev, peek_pg) && pg_cur_dev < pg_ndev)
        m1_focus_now(pg_cur_dev, pg_cur_page);
    pg_strip_dirty = 1;
    ui_dirty = 2;
}

static void page_button(uint32_t b, int down)
{
    const uint8_t *l;
    uint32_t n = pages_list(b, &l);
    if (down) {
        page_held = (int8_t)b;
        page_used = 0;
        page_t0 = fm1_ms;
        page_mask();
        return;
    }
    if (page_held != (int8_t)b)
        return;
    page_held = -1;
    if (pg_list_peek) {                             /* the hold ends: back to what showed before it */
        page_peek_end();
    } else if (n && !page_used) {                   /* a tap: the next page of the list, or into it */
        if (pg_list_btn == (int8_t)b && page == 0u) {
            pg_list_step = (uint8_t)((pg_list_step + 1u) % n);
        } else {
            trail_push();
            pg_list_btn = (int8_t)b;
            pg_list_step = 0;
            if (page != 0u)
                page_show(0);
        }
        list_focus();
    }
    page_mask();
}

/* MODERN: HOME tapped while a Page button peeks (home_tap): the hold ends as if the button were let go */
static void page_peek_drop(void)
{
    page_held = -1;
    page_peek_end();
    page_mask();
}

/* a Page button held long enough: its first page shows until it is let go (from panel_edges, every pass) */
static void page_hold_poll(void)
{
    const uint8_t *l;
    if (page_held < 0 || pg_list_peek || fm1_ms - page_t0 < PAGE_HOLD_MS || page != 0u || !pages_list((uint32_t)page_held, &l))
        return;
    peek_btn = pg_list_btn;
    peek_step = pg_list_step;
    peek_dev = (uint8_t)pg_cur_dev;
    peek_pg = (uint8_t)pg_cur_page;
    pg_list_btn = page_held;
    pg_list_peek = 1;
    list_focus();
}

#include "performance_ui.c"
#ifdef MT_CONTROLS
#include "multitrack_controls.h"
#endif

/* A card can take over before ARP comes up. Keys and buttons already taken stay masked until release. */
static void perf_end(void)
{
    dev_gate_up(27u);
    perf_close();
}

/* Another patch became current: proto.c m1_set_current counts every load (PRESET, a program change, a palette switch,
 * the editor's upload, a SLOT_GET borrow and its end, the fallback). A button or key held through the load lets go of
 * what it did in the patch before, and its release does nothing (#1339): a Page button's hold (its jack, its peek of the
 * list; a button the new patch makes a Toggle would keep it for good) and a held step (its tap, its lock view:
 * seq_hold_drop). The trail's steps keep no page list of the patch before. The new patch's pages are read first
 * (pages_ensure: its home page, no list). Every panel input and every draw looks here first */
static uint32_t panel_gen;
/* set by the first load followed, the boot's: it keeps the octave the settings record restored (D-902), the loads after
 * it set the octave back (D-1456) */
static uint8_t panel_booted;
static void panel_patch_follow(void)
{
    uint32_t i;
    if (panel_gen == pages_gen())
        return;
    panel_gen = pages_gen();
#ifdef MT_CONTROLS
    mt_forget();
#endif
    if (ctl_modern) perf_close();
    if (help_on == HELP_ASK)                       /* another patch loaded meanwhile (a program change, the editor): Save
                                                     * changes? has nothing left to ask (#1931) */
        help_close();
    drum_bank = seq_view = 0;                      /* a load: the keys' octave (after the boot's load), drum bank and DX7
                                                     * operator picker start over (the owner, 2026-11-27, D-1456), before
                                                     * the new pages are read; a Live parameter edit is no load (PARAM
                                                     * changes no pages_gen) */
    dx7_op = 0;
    dx7_opname[3] = '1';
    pages_ensure();
    page_held = -1;
#ifdef MT_CONTROLS
    if (ctl_modern)
        fx_step = 0;
#endif
    for (i = 0; i < trail_n; i++) {
        trail[i].lbtn = -1;
#ifdef MT_CONTROLS
        if (ctl_modern) {                          /* previous patch's device numbers are no longer meaningful */
            trail[i].dev = (uint8_t)pg_cur_dev;
            trail[i].pg = (uint8_t)pg_cur_page;
        }
#endif
    }
    seq_hold_drop();
    if (ctl_modern) {                              /* (MODERN: STEPS' cursor back on step 1, its 16 on screen, D-1998) */
        sr_k = 0;
        seq_pg = 0;
        home_end();
        lfo_mode = 0;
        erase_key = -1;
        copy_cancel();
    }
    page_mask();
    if (octave && panel_booted) {
        octave = 0;
        leds_octave();
    }
    panel_booted = 1;
}

static void play_toggle(void)                       /* PLAY: the transport (the Main module's run output and clock); a stop
                                                     * ends recording too (#395: PLAY stops everything). A start in step
                                                     * record makes it a live take: REC records (the owner, 2026-11-02,
                                                     * D-804; seq_rec_press ends step record), with COUNT-IN after the
                                                     * count-in, the transport held (seq_count_start, #1893). On the SONG
                                                     * page a start plays from the cursor's entry (MODERN: the dotted
                                                     * frame's, else the first), with Song Position and Continue (#596) */
{
    int was = eng_transport_running(), run = !was && eng_once_state() != 1, take = run && sr_on;   /* (in a count-in from a
                                                     * stop, play once's or REC's: it stops, #632) */
    uint32_t spp, top;
    if (run && ctl_modern && page == PAGE_SONG && !song_rec && eng_song() != song_sel + 1 && (song_len() || eng_song()) && !pal_refuse())
        song_turn_on();                             /* (MODERN's SONG: a start plays the song shown, SONG 1 OFF too; an empty
                                                     * one shown, the pattern, another song turned off, D-2045; a palette
                                                     * switch waiting: as it was) */
    spp = run ? song_play_spp() : 0u;
    top = run && ctl_modern && page == PAGE_SONG && eng_song() == song_sel + 1;
    if (take && seq_count_start())
        seq_rec_press();
    else {
        /* (asked first: main.c sends it with the render that starts or stops; a count-in from a stop ended: the Start
         * REC's asked for is dropped, 0) */
        midi_send_play(!run ? (was ? 0xFCu : 0u) : spp ? 0xFBu : 0xFAu, spp);
        if (spp || top)                             /* (MODERN's SONG, the song on: from the entry in the dotted frame, else
                                                     * from its first, D-1983) */
            eng_transport_at(spp * 6u, 0);
        else
            eng_transport(run);
        if (!eng_transport_running() && seq_rec)
            seq_rec_off();
        if (take && eng_transport_running())
            seq_rec_press();
    }
    leds_play();
    ui_rows();
}


/* SEQ held + PLAY (#632, the owner's rulings of 2026-11-04 and 2026-11-07, D-820): play once. Stopped:
 * one bar is counted in with a click on each beat (the engine's, on the analog output only, D-820), then the pattern or the song
 * plays once and the transport stops by itself (eng_play_once); a whole take into a recorder without touching the
 * transport. Running, or counting in: it stops, as PLAY. Step record started stopped becomes a live take on its
 * downbeat (seq_ui.c seq_take: REC follows the transport, D-801) */
static void play_once_press(void)
{
    if (eng_transport_running() || eng_once_state()) {
        play_toggle();
        return;
    }
    if (!eng_steps_count()) {
        ui_msg(MSG_NO_STEPS, NUDGE_MS);
        return;
    }
    eng_play_once();
    play_once_asked++;
    ui_msg(MSG_COUNT_IN " 1", 4000);                /* (panel_status names each beat) */
    leds_play();
    ui_rows();
}

/* a turn of `clicks` on knob slot `s` (0 the tempo, 1 a step's value, 2..5 K1..K4) is a fast one: KNOB ACCEL on, within
 * 80 ms of the slot's last click and the same way as it. A reversal is always a single step, so a turn right and then
 * left lands on the values between (#340) */
static int knob_fast(uint32_t s, int32_t clicks)
{
    static uint32_t last_ms[6];
    static int8_t last_dir[6];
    int8_t dir = clicks > 0 ? 1 : -1;
    int fast = cfg.accel && fm1_ms - last_ms[s] < 80u && last_dir[s] == dir;
    last_ms[s] = fm1_ms;
    last_dir[s] = dir;
    return fast;
}

/* learn mode (D-939, midi_learn.c learn_mode): a knob turned on a device page or the environment picks its row for MIDI
 * learn, which does not move, also while a drum row waits for a pad. sel_used: SEL went into HOME + SEL, so its release
 * arms and opens nothing */
static uint8_t sel_used;
static void learn_knob(int32_t *st)
{
    uint32_t k;
    if (!learn_keys() || (page != 0u && page != PAGE_ENV) || !(st[2] | st[3] | st[4] | st[5]))
        return;
    for (k = 0; k < 3u && !st[2u + k]; k++)
        ;
    learn_row(k);
    st[2] = st[3] = st[4] = st[5] = 0;
}

/* the tempo changed (PLAY held + PRESET: by `bpm` clicks, relative; the tap tempo, D-1463: to `bpm`): the Main module's,
 * or with TEMPO GLOBAL the global tempo, which Main's shows (D-907), within 20..300 bpm. In sandbox mode (D-232) the
 * editor's, from PRESET's CC (the tap sends the clicks it takes), never the muted patch's own; under MIDI clock nothing,
 * and the bar says so */
static void tempo_change(int32_t bpm, int relative)
{
    int panel = eng_find(T_FM1);
    char m[16];
    if (sb_on) {
        int32_t c = relative ? bpm : bpm - (int32_t)sb.tempo;
        if (!cfg.midi_out) {                     /* (without MIDI OUT the editor hears nothing) */
            sb_mout_nudge();
            return;
        }
        if (!relative && sb_have && sb.tempo)
            for (int32_t r = c; r; r -= r > 63 ? 63 : r < -63 ? -63 : r)
                midi_send(0xB0u, CC_PRESET, rel_cc(r));
        bpm = sandbox_tempo(c);
        if (!bpm) {
            ui_msg(MSG_SANDBOX_TEMPO, NUDGE_MS);
            return;
        }
    } else if (panel < 0)
        return;
    else if (eng_clock_is_external()) {
        ui_msg(MSG_TEMPO_MIDI_CLOCK, 1000);
        return;
    } else if (!eng_tempo_row((uint32_t)panel, FM1_P_TEMPO) && pal_refuse()) {
        return;                                 /* (TEMPO IS PATCH: the patch's tempo stays while a palette switch waits) */
    } else {
        bpm = clampi(relative ? ((eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16) + bpm : bpm, 20, 300);
        eng_set_param((uint32_t)panel, FM1_P_TEMPO, bpm << 16);
        m1_patch_param((uint32_t)panel, FM1_P_TEMPO, bpm << 16);
    }
    put_int(put(m, MSG_TEMPO), bpm);
    if (!ctl_modern)                            /* (MODERN: the footer, GLO's TEMPO cap, the settings row, D-1945, D-1976) */
        ui_msg(m, 1000);
    ui_rows();
}

#define FILL_TWICE_MS 400u                     /* the FILL latch (SEQ held + FX twice): FX's second press after a held fill's release that latches it (#1903) */
static uint32_t fill_up_ms;                    /* fm1_ms | 1 of a held fill's release, 0: none */

/* the tap tempo (D-1463): PLAY held + GLO tapped. The tempo is the average interval of the last 2..4 taps; a tap more than
 * TAP_GAP_MS after the one before starts again (the bar says TAP: TAP AGAIN). Its binding marks PLAY used, so PLAY's
 * release neither starts nor stops, and takes GLO's press, so GLO opens nothing */
#define TAP_GAP_MS 2000u
#define TAP_MAX 4u
static uint32_t tap_ms[TAP_MAX];
static uint8_t tap_n;
static __attribute__((noinline)) void tap_tempo(void)
{
    uint32_t i, span;
    if (tap_n && fm1_ms - tap_ms[tap_n - 1u] > TAP_GAP_MS)
        tap_n = 0;
    if (tap_n == TAP_MAX) {
        for (i = 1; i < TAP_MAX; i++)
            tap_ms[i - 1u] = tap_ms[i];
        tap_n--;
    }
    tap_ms[tap_n++] = fm1_ms;
    if (tap_n < 2u) {
        if (!sb_on && eng_clock_is_external())
            ui_msg(MSG_TEMPO_MIDI_CLOCK, 1000);
        else
            ui_msg(MSG_TAP, 1500);
        return;
    }
    span = tap_ms[tap_n - 1u] - tap_ms[0];
    tempo_change((int32_t)((60000u * (tap_n - 1u) + span / 2u) / (span ? span : 1u)), 0);
}
/* MODERN: name the missing half of the pattern gesture (D-2052). */
static void patterns_where(uint32_t ms)
{
    ui_msg((panel_held >> BTN_SEQ & 1u) ? MSG_PATTERNS_KEYS_M : MSG_PATTERNS_M, ms);
}
static void bind_knobs(int32_t *st);                /* (the layout's knobs, keys and buttons: below) */
static uint32_t tap_t0;                             /* (MODERN's tap rule, D-2041: tap_use below) */
static void tap_use(uint32_t btns, int key);
static int bind_keys(uint32_t n, int down);
/* the encoders turned: st[0..6] = SELECT, ALGO, K1..K4, PRESET (clicks since the last call; the array is used up) */
static void panel_encoders(int32_t *st)
{
    uint32_t k;
    if (ctl_modern) panel_held &= ~(uint32_t)perf_mask;
    int fine = panel_held >> BTN_HOME & 1u;         /* HOME held + K1..K4: fine turns (#340); HOME's release then goes nowhere */
    panel_patch_follow();
    if (ctl_modern && (st[0] | st[1] | st[2] | st[3] | st[4] | st[5] | st[6]))
        tap_use(panel_held, 0);                     /* (a turn uses every control held, the tap rule, D-2041) */
    if (ctl_modern && (st[2] | st[3] | st[4] | st[5]))
        sr_keys_use();                              /* like FX, ARP and OCT, even under a card: no write on key release */
    if (help_on == HELP_QUICK && (st[0] | st[1] | st[2] | st[3] | st[4] | st[5] | st[6]))
        help_close();                               /* the quick start: a knob turned closes it and then does its job (#582,
                                                     * D-247; PLAY held + PRESET the tempo at once) */
    if (help_on) {                                  /* a card shows (help_ui.c, D-245): SELECT scrolls the sheet, ALGO switches
                                                     * its tabs, the rest does nothing; none of it goes out as MIDI (in sandbox
                                                     * mode the editor would act on it). Save changes? (#1931): HOME held +
                                                     * PRESET again is no cancel at HOME's release */
        if (help_on == HELP_ASK && st[6] && fine)
            home_turned = 1;
        help_knobs_turn(st[0], st[1]);
        return;
    }
    if (ctl_modern && (st[0] | st[1] | st[2] | st[3] | st[4] | st[5] | st[6])) {
#ifdef MT_CONTROLS
        mt_cancel_clear();
        if (!st[6] || !((panel_held | lay_lock_bit) >> BTN_TRACKS & 1u))
            mt_stop_turn();
#endif
        hl_combo(HL_BAR);
        if (st[1] | st[2] | st[3] | st[4] | st[5])
            hl_knob_bar(HL_GLO);
    }
    else if ((panel_held >> BTN_HOME & 1u) && (st[0] | st[1] | st[2] | st[3] | st[4] | st[5] | st[6]))
        pal_combo();                                /* CLASSIC: HOME held + a knob (fine K1..K4, PRESET's patches): the palette's
                                                     * overview goes, the knob does its job (#1196) */
    for (k = 0; k < 7u; k++)                        /* MIDI out: the encoders as they turn, before anything uses them */
        if (ENC_CC[k] && st[k])
            midi_send(0xB0u, ENC_CC[k], rel_cc(st[k]));
    if (sb_on && page == 0u && !cfg.midi_out && (st[0] | st[1] | st[2] | st[3] | st[4] | st[5]))
        sb_mout_nudge();                            /* sandbox mode: SELECT, ALGO and K1..K4 drive the editor only over MIDI out
                                                     * (D-232, D-249) */
    for (k = 0; k < 7u; k++)                        /* a turn while a clear asks: not done (#231, #1178); a knob but PRESET
                                                     * closes the stored patterns' browser (#1202 G8) */
        if (st[k]) {
            seq_clear_cancel();
            seq_all_cancel();
            if (k != 6u)
                seq_br_close();
        }
    if (!ctl_modern || !(panel_held >> BTN_ARP & 1u))
        learn_knob(st);
    if (page == PAGE_SEQ && seq_held >= 0 && (st[0] | st[1] | st[2] | st[3] | st[4] | st[5] | st[6]))
        seq_held_tap = 0;                           /* any knob turned with a step held: the step used, its release switches
                                                     * nothing (the owner's 1.9.0 device check, 2026-11-03) */
    bind_knobs(st);
}

static uint8_t key_note[27];                     /* the note each held key started, so a release (or an octave change in between) ends the right one */
static uint8_t drum_white_due;                   /* a white key the Drum map gives no note (#582): panel_status says where drums are */
static uint32_t drum_white_ms;                   /* (when it last said so: once in DRUM_WHITE_MS) */
#define DRUM_WHITE_MS 8000u
static uint8_t key_eng[27];                      /* the note it played in the engine: key_note, a Drum map row's (eng_keys_drummap), */
#define KEY_SILENT 0xFFu                         /* or none (a white key on a Drum map) */
static uint32_t key_sounding;                    /* bit n: key n started a note (not a key pressed on the SEQ page) */
static uint8_t key_chord_track[10];              /* by button (chord_button_of): only Side buttons can own a recording track */
static uint32_t key_chord;                       /* bit n: key n went down as a Harmonizer's chord button or inversion key (#598, #1311) */
static int8_t chord_due = -1;                    /* a chord button moved: panel_status names the chord of this Harmonizer */
#define CHORD_KEYS 7u                            /* the seven lowest keys, F3..B3 at OCT 0: the Side layout's buttons */
#define INV_KEY0 24u                             /* the three highest keys, F5..G5 at OCT 0: the inversion keys (#1311) */
/* the button key n is to Harmonizer h (0..6 a chord button, 7..9 an inversion key while its INVKEYS row is on), -1 none:
 * engine.c harm_button_of for the FM-1's keys, whatever the octave */
static int chord_button_of(uint32_t n, int h)
{
    if (h < 0)
        return -1;
    if (n < CHORD_KEYS)
        return (int)n;
    return n >= INV_KEY0 && eng_get_param((uint32_t)h, HARM_P_INVKEYS) >= ENG_ONE / 2 ? (int)(n - INV_KEY0 + CHORD_KEYS) : -1;
}
static uint8_t rec_hinted;                       /* REC held alone a moment: the bar named the tracks' black keys (#582) */
static uint32_t rec_down_ms;                     /* fm1_ms of REC's press */
static uint8_t rec_held_used;                    /* REC is held and a black key armed a track: its release does not record */
/* the keys as the panel last took them (bit n: key n down) */
static uint32_t keys_now;
static uint8_t fx_key_frame;                     /* a key edge reached the panel before this poll's button edges */
static uint8_t step_where_said;                  /* MODERN: SELECT A STEP said in this held keys' gesture (D-2036) */
/* every key edge the panel takes goes to the editor (#549: KEYS_NOW, main.c), so its copy of the panel logic takes the
 * same keys; a build without the hook (the FM-1 tab's copy, the host tests) reports nothing */
#ifdef M1_KEYS_NOW
static void m1_keys_now(uint32_t n, int down);
#else
#define m1_keys_now(n, down) ((void)0)
#endif
/* one key edge (key n pressed or let go), shifted by the octave, -> the engine, the SEQ page. quick: from inside a redraw
 * (panel_draw's yield, #230), where nothing may draw: a REC / SEQ held + black key (an arm, a mute: a message, a row
 * redrawn) is then not taken (0, nothing done) and waits for the loop's pass. All else here only changes state and asks
 * for a redraw (ui_dirty; a header_draw waits for the end of the redraw: ui_yielding). An edge that changes nothing is
 * taken. */
static int panel_key(uint32_t n, int down, int quick)
{
    panel_patch_follow();
    (void)sr_guard();
    uint32_t bit = 1u << n;
    if (n >= 27u || !(keys_now & bit) == !down)
        return 1;
    if (ctl_modern) panel_held &= ~(uint32_t)perf_mask;
    if (quick && down && !sb_on && !help_on && ((ctl_modern && ((panel_held | lay_lock_bit) & (PAGER_BTNS | 1u << BTN_ENV | 1u << BTN_GLO | 1u << BTN_ARP)))
                                                || (seq_black(n) >= 0 && (panel_held & (1u << BTN_REC | 1u << BTN_SEQ | 1u << BTN_HOME)))
                                                || (seq_white(n) >= 0 && (panel_held >> BTN_SEQ & 1u))))
        return 0;
    keys_now ^= bit;
    if (ctl_modern)
        fx_key_frame = 1;
    if (!keys_now)
        step_where_said = 0;                        /* (the keys all let go: the next held key's gesture says it again) */
    else if (keys_now == bit && down)
        oct_used &= (uint8_t)~OU_KEYS;              /* (a new gesture) */
    if (down && ctl_modern) {                       /* (a key pressed uses every control held before it, D-2041) */
        tap_t0 = fm1_ms;
#if defined(FM1_MODERN146) && defined(MT_CONTROLS)
        /* PLAY + a song key or SEQ + mute in one scan must not also toggle transport or leave SONG. */
        mt_frame_used |= panel_held & (1u << BTN_PLAY | 1u << BTN_SEQ | 1u << BTN_SEL);
#endif
        tap_use(panel_held, seq_white(n) >= 0 ? 2 : 1);
    }
    m1_keys_now(n, down);
#ifdef MT_CONTROLS
    if (down)
        mt_cancel_clear();
    if (down && help_on == HELP_TRACK) {
        mt_keys_taken |= bit;
        return 1;
    }
    if (!down && (mt_keys_taken & bit)) {
        mt_keys_taken &= ~bit;
        return 1;
    }
#endif
    if (down && ctl_modern)
        hl_combo(HL_KEYS);                          /* a button held + a key: its held layer keeps its key side alone (D-1901) */
    if (down) {                                     /* a key while a clear asks: not done (#231, #1178); the stored patterns'
                                                     * browser closes (#1202 G8) */
        seq_clear_cancel();
        seq_all_cancel();
        seq_br_close();
    } else if (g1s.copy_ask && seq_black(n) != ((g1s.copy_ask - 1) & 7))
        copy_cancel();                              /* (only the key that asked may come up before the second press) */
    if (down && sb_on && !cfg.midi_out && !help_on && !(panel_held >> BTN_HOME & 1u))
        sb_mout_due = 1;                            /* (sandbox mode: the note reaches nothing; panel_status nudges, D-228) */
    eng_midi_channel(cfg.ch);
    if (bind_keys(n, down)) {                       /* a key with a button held (the layout's) */
        if (down && ctl_modern)
            oct_used |= OU_KEYS;                    /* (a key a row took: the gesture used, D-1917) */
        return 1;
    }
    /* Under a card, a new key plays. Still release a pitch held before the card opened, without editing it. */
    if (ctl_modern && hand_on() && hc_roll() && (down ? !help_on : (vp_keys & bit))) {   /* MODERN: a step in hand on
                                                    * the roll, a key adds its pitch to the step or deletes it (an added
                                                    * note heard once), as REC + a key in step record (the owner 2026-12-19),
                                                    * when it is let go after a tap: held while anything else was used, it
                                                    * does neither (OU_KEYS, D-1917, D-2008) */
        vp_pitch(n, down, !down && !help_on && !(oct_used & OU_KEYS) && !pal_refuse());
        return 1;
    }
    if (down && (n < CHORD_KEYS || n >= INV_KEY0) && !sb_on
        && chord_button_of(n, sr_on ? eng_steps_harm((uint32_t)seq_module()) : eng_keys_harm()) >= 0) {   /* the keys reach a Harmonizer
                                                     * (#598): its Side layout, the lowest keys its chord buttons whatever the
                                                     * octave (black maj min dim, white sus2 sus4 7 9), and with its INVKEYS row
                                                     * on the three highest its 1st..3rd inversion (#1311); MIDI out sends the
                                                     * button's key around the split (split - 7 + n), so a Harmonizer the FM-1
                                                     * plays into does the same */
        int h = sr_on ? eng_steps_harm((uint32_t)seq_module()) : eng_keys_harm();
        uint32_t b = (uint32_t)chord_button_of(n, h);
        int32_t z = ((eng_get_param((uint32_t)h, HARM_P_SPLIT) + 32768) >> 16) - (int32_t)CHORD_KEYS + (int32_t)n;
        key_eng[n] = (uint8_t)(z < 0 ? 0 : z > 127 ? 127 : z);
        key_chord |= bit;
        key_sounding |= bit;
        key_chord_track[b] = sr_on ? (uint8_t)(seq_module() + 1) : 0;
        if (key_chord_track[b]) eng_steps_chord_button(key_chord_track[b] - 1u, b, 1);
        else eng_chord_button(b, 1);
        midi_send(0x90u, key_eng[n], 100u);
        chord_due = (int8_t)h;
        return 1;
    }
    if (!down && (key_chord & bit)) {
        uint32_t b = n < CHORD_KEYS ? n : n - INV_KEY0 + CHORD_KEYS;
        key_chord &= ~bit;
        key_sounding &= ~bit;
        if (key_chord_track[b]) eng_steps_chord_button(key_chord_track[b] - 1u, b, 0);
        else eng_chord_button(b, 0);
        midi_send(0x80u, key_eng[n], 0u);
        key_chord_track[b] = 0;
        chord_due = (int8_t)eng_keys_harm();
        return 1;
    }
    if (!(key_sounding & bit) && ((page == PAGE_SEQ && !seq_play_keys() && !help_on) || !down)) {   /* the SEQ page: steps and tracks
                                                     * (under a card the keys play: D-245) */
        if (page == PAGE_SEQ && !seq_play_keys()) {
            if (pal_next != PAL_NONE && !sr_on && seq_white(n) >= 0) {
                if (down ? pal_refuse() : seq_held_tap && pal_refuse())
                    seq_held_tap = 0;               /* (a palette switch waits: a step's key changes no step; one held
                                                     * from before lets go without its switch) */
                if (down)
                    return 1;
            } else if (sr_on && pal_refuse())       /* (step record's keys write nothing) */
                return 1;
            seq_key(n, down);
        }
        else if (ctl_modern && page == PAGE_SONG)
            song_key_up(n);                         /* (MODERN's SONG: a white key held let go, its entry switched) */
        else
            seq_thru_up(n);                         /* (a black key held on a drum track's page, let go elsewhere: #368) */
        return 1;
    }

    if (down) {
        int32_t note = 53 + (int32_t)n + 12 * octave;
        /* into an armed track at the default velocity (FX held on its keyboard, a live take: the accent's), so a take
         * records what a step entered would be; else at full velocity as always */
        uint32_t vel = eng_armed() < 0 ? 127u : seq_play_keys() && seq_accent() ? ACCENT_VEL : STEP_VEL;
        int map = seq_play_keys() || sb_on ? -1 : eng_keys_drummap(), b = seq_black(n);   /* (sandbox mode: the plain notes) */
        if (seq_play_keys() && (panel_held >> BTN_SEL & 1u)) {
            seq_pen_ms = fm1_ms | 1u;
            seq_roll_show(clampi(note, 0, 127), 0);
            ui_rows();
        }
        key_note[n] = (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note);
        /* the keys reach a Drum map (the owner, 2026-10-23; banks 2026-11-19, 11 keys 2026-11-27, D-520): black keys 1..11
         * play 11 rows from the keys' bank of the rows of every Drum map they reach, at any octave, the white keys nothing, or
         * their own note when the first map repeats its rows (#184: the repeat picks the row); MIDI out sends what plays:
         * the row's note, the key's own, nothing for a silent key, so a recording played back into a Drum map hits the same
         * rows */
        if (map < 0) {
            key_eng[n] = key_note[n];
            if (learn_keys())                       /* (learn mode: a key learns a pad only on a kit, #1067) */
                ui_msg(MSG_PAD_KIT, 1500);
        } else {
            uint8_t rm[ENG_DRUM_LIST], rr[ENG_DRUM_LIST];
            uint32_t rn = eng_keys_rows(rm, rr);
            int i = drum_key_row(rn, b);
            key_eng[n] = i >= 0 ? (uint8_t)eng_drummap_note(rm[i], rr[i])
                : eng_drummap_repeat((uint32_t)map) ? key_note[n] : KEY_SILENT;
            if (i >= 0 && learn_keys())
                pad_pick((uint32_t)i);              /* (learn mode: the drum key's row waits for a pad, the global pad map) */
        }
        key_sounding |= bit;
        if (key_eng[n] == KEY_SILENT && map >= 0)
            drum_white_due = 1;                     /* (a key handler: state only, the bar is the loop's, D-228) */
        eng_harm_zone(0);                           /* (the panel's keys are roots for a Harmonizer, under its split too: the
                                                     * chord buttons are the keys above) */
        if (key_eng[n] != KEY_SILENT)
            eng_note_on(key_eng[n], vel == 127u ? ENG_ONE : (int32_t)((vel << 16) / 127u), cfg.ch ? cfg.ch : 1u);   /* the panel plays on the device's channel */
        eng_harm_zone(1);
        if (key_eng[n] != KEY_SILENT)
            midi_send(0x90u, key_eng[n], seq_play_keys() ? vel : 100u);
        if (seq_play_keys())
            seq_kbd_key(n, 1);
    } else {
        key_sounding &= ~bit;
        eng_harm_zone(0);
        if (key_eng[n] != KEY_SILENT)
            eng_note_off(key_eng[n], cfg.ch ? cfg.ch : 1u);
        eng_harm_zone(1);
        if (key_eng[n] != KEY_SILENT)
            midi_send(0x80u, key_eng[n], 0u);
        seq_kbd_key(n, 0);
    }
    return 1;
}

/* the 27 keys now held (bit 0 = F3 = MIDI 53): each one that changed, from key 0 up */
static void panel_keys(uint32_t now)
{
    uint32_t n;
    for (n = 0; n < 27u; n++)
        if ((now ^ keys_now) >> n & 1u)
            (void)panel_key(n, (int)(now >> n & 1u), 0);
#ifdef MT_CONTROLS
    mt_drain_key();
#endif
}

/* the latched key edges (the HAL's queue, main.c keys_poll; #230) through panel_key in order, while it takes them: peek
 * gives the oldest (key | 0x80 pressed, -1 none), pop takes it. So a press and its release within one pass both count. */
static void panel_key_queue(int (*peek)(void), void (*pop)(void), int quick)
{
    int e;
    while ((e = peek()) >= 0 && panel_key((uint32_t)e & 31u, e >> 7 & 1, quick))
        pop();
}

/* fm1_ms of SEL's press (its release on the SEQ page: the SONG page unless a key was the pen since) */
static uint32_t sel_down_ms;

/* ENV held and SAVE pressed meanwhile: its release opens nothing */
static uint8_t env_held_used;

/* SEL (#197; arming: #395). A device page: arms its device, the others disarmed, or takes it out when armed; an
 * environment row: its device into the armed set or out of it (a layer); a device that takes no keys: the armed set as
 * it was, NOTHING HERE TAKES KEYS. An effect's device page (in an FX drawer, or on the canvas taking no keys,
 * fx_sel_effect): the effect on or off instead (D-947, its Toggles follow and the running patch keeps their state as a
 * press would). On the SONG page: back */
static void sel_open(void)
{
    uint32_t e;
    pages_ensure();
    if (page == PAGE_ENV) {
        dev_arm(1);
        ui_rows();          /* (its row) */
    } else if (page == PAGE_SONG) {
        screen_back();
    } else if (page == 0 && (e = fx_sel_effect()) != UINT32_MAX) {
        const uint8_t *pn = m1_panel();
        if (pal_refuse())                           /* (a palette switch waits: the effect stays on or off) */
            return;
        uint32_t tog = pn ? ((uint32_t)pn[0] | (uint32_t)pn[1] << 8) & ~FIXED_BTNS : 0u, was = eng_buttons_get();
        fx_sel_switch(e);
        if ((eng_buttons_get() ^ was) & tog)
            m1_panel_on(eng_buttons_get() & tog);
        leds_panel();
        ui_rows();          /* (the footer) */
    } else if (page == 0) {
        dev_arm(0);
        ui_rows();          /* (the footer) */
    }
}

/* Use exactly the list shown for this hold: playable destinations, effects or devices to save. */
static void dev_key(uint32_t n, uint32_t verb)
{
    uint32_t d = (uint32_t)seq_bk(n), was = pg_cur_dev, wp = pg_cur_page;
    pages_ensure();
#ifdef MT_CONTROLS
    d = (uint32_t)(verb == BTN_SAVE ? mt_device((int)d) : mt_play_device((int)d, verb == BTN_ACC));
#endif
    if (d >= pg_ndev)
        return;                                     /* (a key past the devices: grey on the key side) */
    if (verb == BTN_SAVE) {
        dp_store(d);
        return;
    }
    pg_cur_dev = d;
    pg_cur_page = 0;
    if (verb == BTN_ACC)
        sel_open();
    else
        dev_arm(0);
    pg_cur_dev = was;
    pg_cur_page = wp;
    ui_rows();
}

/* ENV held + SAVE (#194): the focused device's values as its preset */
static void preset_store_focused(void)
{
    dp_store(pg_cur_dev);
    if (page == PAGE_ENV)
        ui_dirty = 2;
}

#define OCT_BTNS ((1u << BTN_OCT_DOWN) | (1u << BTN_OCT_UP))
/* the buttons whose press went out as MIDI: their release goes too (while a card shows most presses do not) */
static uint32_t midi_btn_sent;

/* OCT- / OCT+ (d -1 / +1) picking the drum bank (D-520, D-521), clamped at the first and the last bank: on a device page
 * and the environment the keys' (black keys 1..11 the next or previous 11 rows from 8 on), on the SEQ page (SEL held) the
 * grid's 8 rows and the keys' bank with it, the selected row staying within the bank; a nudge names the rows and the first
 * of them ("ROWS 9-16: MID TOM CRASH..", D-249: 26 characters at most) */
#define DRUM_BANK_MSG 26u
static void drum_bank_step(int32_t d)
{
    uint8_t map[ENG_DRUM_LIST], row[ENG_DRUM_LIST];
    uint32_t n = drum_rows_now(map, row), i = 0, end;
    char m[40], name[16], *q;
    if (!drum_shown(n, &i))
        return;
    drum_bank = seq_view = (uint8_t)clampi((int32_t)(page == PAGE_SEQ ? seq_view_in(n) : drum_bank_in(n)) + d, 0,
        (int32_t)((n - 1u) / ENG_DRUM_ROWS));
    if (page == PAGE_SEQ)                           /* (drum_rows_now loaded the grid's rows: seq_map) */
        seq_row = (uint8_t)clampi(seq_row, 0, (int32_t)seq_bank_rows() - 1);
    ui_rows();             /* (the footer; the SEQ page's names and cells, the keys' lights) */
    (void)drum_bank_label(m);
    q = str_end(m);
    *q++ = ':';
    for (end = drum_shown(n, &i); i < end; i++) {
        drum_row_name(map, row, i, name);
        if ((uint32_t)(q - m) + 1u + str_len(name) + (i + 1u < end ? 2u : 0u) > DRUM_BANK_MSG) {
            q = put(q, "..");
            break;
        }
        *q++ = ' ';
        q = put(q, name);
    }
    *q = 0;
    ui_msg(m, NUDGE_MS);
}

/* a button let go while a card shows: nothing it does on a release, but what it holds ends (a Gate's jack, a Page
 * button's hold, GLO's 2 s hold), and the flags its next press would clear are cleared */
static void panel_release_quiet(uint32_t rel)
{
    uint32_t b;
    for (b = 0; b < ENG_PANEL_BUTTONS; b++) {
        if (!(rel >> PANEL_BTN_ID[b] & 1u))
            continue;
        if (eng_button_kind(b) == ENG_BTN_PAGE && !(FIXED_BTNS >> b & 1u)) {
            if (page_held == (int8_t)b) {
                page_held = -1;
                if (pg_list_peek)
                    page_peek_end();
                page_mask();
            }
            continue;
        }
        if (b == BTN_GLO_IDX)
            glo_t0 = 0;
        panel_button_set(b, 0);                     /* (a held one's jack goes low; a switched one stays) */
    }
    if (rel & (1u << BTN_SEQ))
        seq_held_used = 0;
    if (rel & (1u << BTN_REC))
        rec_held_used = 0;
    if ((rel >> BTN_ACC & 1u) && (!ctl_modern || seq_fill == 1u)) {   /* FX up under a card ends a held fill, never latches */
        if (seq_fill == 1u)
            eng_fill(0);
        seq_fill = 0;
    }
    if (rel >> BTN_LFO & 1u)                        /* (the erase let go under a card, #1900) */
        seq_erase = 0;
}

/* Save changes? answered (help_edges): SAVE saves as SAVE does, then the patch change it held back goes on (a save that
 * failed leaves the changes and loads nothing: its message stays); REC goes on without saving. HOME's and REC's
 * releases afterwards go nowhere (REC records on its release) */
static void ask_answer(int save)
{
    int32_t d = help_ask_turn;
    uint32_t pos = help_ask_pal;
    help_close();
    home_turned = 1;
    if (save) {
        if (ctl_modern)
            oct_used |= OU_SAVE;                    /* (MODERN: SAVE answered the card, its release saves nothing more, D-2041) */
        save_state();
        if (m1_edited)
            return;
    } else
        rec_held_used = 1;
    if (pos < PAL_N)
        pal_go(pos);
    else {
        pages_patch_ask();
        preset_step(d);
    }
}

/* the buttons while a card shows (help_ui.c; pair: OCT- + OCT+ just went down together). The sheet: HOME closes it. The
 * quick start: HOME closes it, HOME + SAVE closes it and turns it off for good (stored at once, D-247), OCT- + OCT+ opens
 * the sheet in its place; any other button closes it and then does its job (panel_edges, #582). Save changes? (#1931):
 * SAVE saves and goes on, REC goes on, HOME cancels; the pair opens nothing over it. On the sheet and Save changes? PLAY
 * starts and stops; every other button does nothing */
static void help_edges(uint32_t p, uint32_t rel, int pair)
{
    if (pair && help_on != HELP_ASK)
        help_open(HELP_SHEET);
    if (p & (1u << BTN_HOME))
        home_turned = 0;
    if (p & (1u << BTN_PLAY))
        play_turned = 0;
    if ((rel & (1u << BTN_PLAY)) && !play_turned)
        play_toggle();
    if (help_on == HELP_ASK && (p & (1u << BTN_SAVE | 1u << BTN_REC))) {
        ask_answer((p >> BTN_SAVE & 1u) != 0);
    } else if (help_on == HELP_QUICK && (p & (1u << BTN_SAVE)) && (panel_held >> BTN_HOME & 1u)) {
        if (ctl_modern)
            oct_used |= OU_SAVE;                    /* SAVE dismissed the card; its release must not save the patch */
        cfg.quick = 0;
        settings_store();
        help_msg = MSG_QUICK_START_OFF;             /* (in the header as the card goes) */
        help_msg_ms = 2500;
        help_close();
        home_turned = 1;                            /* (HOME's release then does nothing) */
    } else if ((rel & (1u << BTN_HOME)) && !home_turned) {
        help_close();
        home_turned = 1;
    }
    panel_release_quiet(rel & ~(1u << BTN_HOME));
}

/* HOME + OCT- + OCT+ held 2 s, on any page (#631, D-925): GLO > SOUND > OUTPUT > 3.5MM OUT on / off, and a toast says which.
 * Three buttons for 2 s, so it is not hit by chance. With HOME down first the OCT pair does not open the controls sheet
 * (panel_edges); with a card open (the pair first) the card closes as it turns over. HOME's release then goes nowhere,
 * and the OCTs' do nothing (oct_used). Returns rel without HOME's release when that is the case */
#define OUT_BTNS (OCT_BTNS | 1u << BTN_HOME)
#define OUT_HOLD_MS 2000u
static uint32_t out_t0;                             /* fm1_ms | 1 as the three were all down (bit 1: turned over); 0: not all down */
static uint8_t out_home;                            /* the three were all down since HOME's press */
static uint32_t out_combo(uint32_t p, uint32_t rel)
{
    if (p & (1u << BTN_HOME))
        out_home = 0;
    if ((panel_held & OUT_BTNS) != OUT_BTNS) {
        out_t0 = 0;
    } else if (!out_t0) {
        out_t0 = (fm1_ms | 1u) & ~2u;
        out_home = 1;
    } else if (!(out_t0 & 2u) && fm1_ms - (out_t0 & ~3u) >= OUT_HOLD_MS) {
        const char *m;
        out_t0 |= 2u;
        out_off = (uint8_t)!out_off;
        m = out_off ? MSG_OUT35_OFF : MSG_OUT35_ON;
        if (help_on) {                              /* (the toast in the bar once the card has gone) */
            help_msg = m;
            help_msg_ms = 2000;
            help_close();
        } else {
            ui_msg(m, 2000);
        }
        ui_rows();         /* (the footer's mark) */
    }
    if (out_home && (rel & (1u << BTN_HOME))) {
        out_home = 0;
        rel &= ~(1u << BTN_HOME);
    }
    return rel;
}

/* ---- The layout (#552): the buttons, the knobs and the keys held with a button dispatch from the binding table that
 * export-defs writes from web/src/controls-layout.ts (controls.h): bind_edges, bind_knobs and bind_keys walk its rows in
 * order, each row's trigger, held button, pages and condition (bind_if) deciding whether its effect (the cases below)
 * runs. The layout is read at run time: a table the compiler sees whole is turned back into code, row by row, which takes
 * more room (#552's prototype). CLASSIC is 1.43's order and effects, the same in every case (tools/dispatch_diff.sh). */
static const ctl_layout_t *ctl_lay(void) { return ctl_modern ? &CTL_LAYOUT_MODERN : &CTL_LAYOUT_CLASSIC; }   /* (the
                                                     * layout in use: the image's, ui.c CTL_LAYOUT) */
/* an effect (BF_*) or a condition (BI_*) with no row in the layout in use is never reached: its case starts with this
 * test, which a device image (one layout, CTL_LAYOUT a constant, D-1962) settles when it compiles, leaving out the code
 * only the other layout reaches (controls.h CTL_BF_USERS, CTL_BI_USERS). Not on a case another falls into */
#define BF_ON(f) ((uint32_t)CTL_BF_USERS[f] >> CTL_LAYOUT & 1u)
#define BF_CASE(f) case f: if (!BF_ON(f)) break;
#define BI_CASE(c) case c: if (!((uint32_t)CTL_BI_USERS[c] >> CTL_LAYOUT & 1u)) return 0;
#ifdef BIND_COUNT
static uint32_t bind_hits[BIND_N];                  /* (dispatch_diff.c: how often each row of CLASSIC fired) */
#endif

/* ---- MODERN's own (#552 stage 2): the layer lock */
static void bind_mark(uint32_t b);
static uint32_t bind_btn(uint32_t m);

/* the layer button held (HL_BTN but HOME), its HL index; -1 none */
static int lay_held(void)
{
    uint32_t b;
    for (b = 0; b < HL_NB; b++)
        if (b != HL_HOME && b != HL_LFO && !(b == HL_FX && seq_fill == 1u) && (panel_held >> HL_BTN[b] & 1u))
            return (int)b;
    return -1;
}
/* Closing a layer spends its button's tap, whether tapped shut or still held through HOME again (D-2041).
 * Only reset the mark if the button was already let go while locked and its release was swallowed. */
static void bind_fresh(uint32_t b);
/* A confirmation can consume the last paging button's release or close its locked layer. */
static void pager_released(void)
{
    if (!((panel_held | lay_lock_bit) & PAGER_BTNS) && g1s.verb_pg) {
        g1s.verb_pg = 0;
        leds_octave();
    }
}
static void lay_unlock(int down)
{
    uint32_t b = bind_btn(lay_lock_bit);
    if (!lay_lock_bit)
        return;
    lay_msg_end();
    lay_lock_bit = 0;
    panel_held &= ~(1u << b);
    if ((1u << b) & PAGER_BTNS)
        leds_octave();
    if (down)
        bind_mark(b);
    else
        bind_fresh(b);
    hl_close();
    hl_cand = HL_NONE;
}
#ifndef FM1_LAYOUT
/* the layout switched where both are built (the host tests, the editor's Emu FM-1; a device image has one, D-1962): what the
 * other layout left behind is set aside, and a linked editor hears the layout (INFO's flags bit 4) */
static void ctl_switched(void)
{
    uint32_t k;
#ifdef MT_CONTROLS
    mt_forget();
    if (!ctl_modern && pg_cur_dev == MT_MIXER)
        pages_focus(pages_home(), 0);
#endif
    editor_info_due = 1;
    perf_close();
    lay_unlock(0);
    home_end();
    erase_key = -1;
    lfo_mode = 0;
    dev_gate_up(27u);
    pg_list_btn = page_held = -1;
    pg_list_peek = 0;
    seq_lpg = 0;
    g1s.verb_pg = 0;
    hand_drop();
    for (k = 0; k < trail_n; k++)                   /* (TRACKS is MODERN's, the environment CLASSIC's: back to the device
                                                     * page instead) */
        if (trail[k].page == PAGE_ENV)
            trail[k].page = 0;
    if (page == PAGE_ENV)
        page_show(0);
    leds_play();
    ui_dirty = 2;
}
#endif

/* MODERN: a key held on the roll is a note, not a step: K1..K4 and FX then do nothing, and the bar says how to select a
 * step, once while keys are held (the owner 2026-12-20, D-2036) */
/* MODERN: a knob that turns nothing says why, once a gesture: not again while the same words still show (D-2004) */
static void knob_say(const char *m)
{
    if (!(msg_until && fm1_ms < msg_until && str_eq(msg_text, m)))
        ui_msg(m, NUDGE_MS);
}
static void step_where(void)
{
    if (!step_where_said) {
        step_where_said = 1;
        ui_msg(MSG_STEP_WHERE_M, 1500);
    }
}

/* a binding's condition (controls-layout.ts BIND_CONDITIONS), as 0 or 1 */
static int bind_if(uint32_t c)
{
    switch (c) {                                    /* (hc_*: the controls sheet's own, help_ui.c) */
    BI_CASE(BI_SB) return sb_on != 0;
    BI_CASE(BI_FILL) return seq_fill != 0;
    BI_CASE(BI_FX_FILL) return seq_fill == 1u;
    BI_CASE(BI_SEQ_REC) return seq_rec != 0;
    BI_CASE(BI_ERASE) return seq_erase != 0;
    BI_CASE(BI_BROWSER) return seq_br_at != 0;
    BI_CASE(BI_OCT_BANKS) return hc_oct_banks();
    BI_CASE(BI_DRUM_BANKS) return hc_drum_banks();
    BI_CASE(BI_SR) return sr_on != 0;
    BI_CASE(BI_SR_MAPLESS) return sr_on && seq_map() < 0;
    BI_CASE(BI_DRUM_NSR) return seq_map() >= 0 && !sr_on;
#ifdef FM1_MODERN146
    BI_CASE(BI_DRUM) return seq_map() >= 0;
#endif
    BI_CASE(BI_PLAY_KEYS) return seq_play_keys();
    BI_CASE(BI_NPK_NSR) return !seq_play_keys() && !sr_on;
    BI_CASE(BI_NPK_NSR_HELD) return !seq_play_keys() && !sr_on && seq_held >= 0;
    BI_CASE(BI_KEEP) return !sr_on && pt_on;
    BI_CASE(BI_UNDO) return !sb_on && eng_steps_count();
    BI_CASE(BI_LEARNING) return learn_live() != 0;
    BI_CASE(BI_HELD_STEP) return seq_held >= 0;
    BI_CASE(BI_HELD_STEP_NSR) return seq_held >= 0 && !sr_on;
    BI_CASE(BI_NO_STEP_NSR) return seq_held < 0 && !sr_on;
    BI_CASE(BI_LOCK_PAGE) return seq_held >= 0 && !sr_on && seq_lock_page();
    BI_CASE(BI_HELD_DRUM) return seq_held >= 0 && !hc_roll();
    BI_CASE(BI_HELD_ROLL) return seq_held >= 0 && hc_roll();
    BI_CASE(BI_ROLL) return hc_roll();
    BI_CASE(BI_MODULE) return seq_module() >= 0;
    BI_CASE(BI_SR_ROLL) return sr_on && hc_roll();
    BI_CASE(BI_SR_CHORD) return lfo_mode == 1u && sr_on && sr_keys;
    BI_CASE(BI_MENU_PAGE) return hc_menu_page();
    BI_CASE(BI_LIST) return pg_list_btn >= 0 && !pg_list_peek;
    BI_CASE(BI_LIVE_KEYS) return !sb_on && !help_on;
    BI_CASE(BI_REC_WHITE) return !sb_on && !help_on && !(panel_held >> BTN_SEQ & 1u);
    BI_CASE(BI_HELP) return help_on != 0;
    BI_CASE(BI_LAYER_HELD) return !lay_lock_bit && lay_held() >= 0;   /* (MODERN, #552 stage 2) */
    BI_CASE(BI_LOCKED) return lay_lock_bit != 0u;
    BI_CASE(BI_STEP_ON) return (seq_held >= 0 || sr_on) && seq_module() >= 0;
    BI_CASE(BI_LOCK_PAGE_M) return (seq_held >= 0 || sr_on) && seq_lock_page();
    BI_CASE(BI_TAKE) return hc_taking();
    BI_CASE(BI_HOME_VIEW) return home_ready();
    BI_CASE(BI_PAGED) return g1s.verb_pg != 0u;            /* (G1: OCT turned a held verb's keys to their next things) */
    BI_CASE(BI_VERB_HELD) return (panel_held & PAGER_BTNS) != 0u;
    BI_CASE(BI_HAND) return hand_on() || song_hand >= 0;   /* (a step in hand, D-1930; SONG's entry) */
    BI_CASE(BI_KEYS_FREE) return !(panel_held & 0x3FFFu) && !help_on && !sb_on;   /* (a key alone: no button held, D-1982) */
    BI_CASE(BI_ROLL_KEY) return keys_now && seq_held < 0 && seq_play_keys();   /* (a note held on the roll, no step, D-2036) */
    default: return 1;
    }
}

static uint8_t tap_bit(uint32_t b)
{
    return b == BTN_ACC ? OU_FX : b == BTN_LFO ? OU_LFO : b == BTN_SAVE ? OU_SAVE
        : b == BTN_GLO ? OU_GLO : b == BTN_ARP ? OU_ARP : 0u;
}

/* button b (a matrix id) used while held: its release then does nothing of its own (OCT: its release is not taken) */
static void bind_mark(uint32_t b)
{
    switch (b) {
    case BTN_SEQ: seq_held_used = 1; break;
    case BTN_REC: rec_held_used = 1; break;
    case BTN_ENV: env_held_used = 1; break;
    case BTN_HOME: home_turned = 1; break;
    case BTN_SEL: sel_used = 1; break;
    case BTN_PLAY: play_turned = 1; break;
    case BTN_OCT_DOWN: case BTN_OCT_UP: oct_used |= (uint8_t)(1u << b); break;
    default: oct_used |= tap_bit(b); break;
    }
}

/* MODERN, the owner's tap rule (D-2041): a button's or a key's own job happens on its release only after a tap. Anything
 * else pressed or turned while it is down uses it, and so does a hold of HL_VIEW_MS, the moment a held layer shows,
 * whether a layer shows or not. Only the control pressed last can still be unused, so one time serves: tap_t0, the last
 * press of a button or a key (panel_status: past HL_VIEW_MS, all held are used). btns: the buttons used; key: 0 none (a
 * button pressed, a knob turned, the time), 1 a black key pressed, 2 a white key, which switches a held drum step at once
 * instead (seq_key, the owner's 1.9.0 device check, D-501). The keys used: the held drum step (seq_held_tap), the held
 * SONG entry (song_used), the keys held on the roll's selected step (OU_KEYS: a key pressed there is a chord's, D-2008);
 * step record's keys are D-2031's (sr_keys_use) */
static void tap_use(uint32_t btns, int key)
{
    uint32_t b;
    for (b = 0; b < 14u; b++)
        if (btns >> b & 1u)
            bind_mark(b);
    if (page_held >= 0 && (btns >> PANEL_BTN_ID[page_held] & 1u))
        page_used = 1;                              /* (a Page button: its own mark, page_button) */
    if (key != 2)
        seq_held_tap = 0;
    if (!key)
        oct_used |= OU_KEYS;                        /* (the roll's selected step: the keys' own rule for a key, D-2008) */
    song_used = 1;
}

/* button b not used yet (bind_edges' BF_EDGES_FRESH) */
static void bind_fresh(uint32_t b)
{
    switch (b) {
    case BTN_SEL: sel_down_ms = fm1_ms; sel_used = 0; break;
    case BTN_ENV: env_held_used = 0; break;
    case BTN_SEQ: seq_held_used = 0; break;
    case BTN_REC: rec_held_used = 0; break;
    case BTN_HOME: home_turned = 0; break;
    case BTN_PLAY: play_turned = 0; break;
    case BTN_ACC: case BTN_LFO:
        if (panel_held & ~(1u << b))
            oct_used |= tap_bit(b);
        else
            oct_used &= (uint8_t)~tap_bit(b);
        break;
    default: oct_used &= (uint8_t)~tap_bit(b); break;
    }
}

/* the lowest button of a mask (a trigger of one button) */
static uint32_t bind_btn(uint32_t m)
{
    uint32_t b = 0;
    while (m && !(m >> b & 1u))
        b++;
    return b;
}

/* row r, set off by t (its trigger's bits, 0 for every pass), on page pg (BP_*): held, pages, unless and condition hold;
 * then what it uses is marked (BU_HELD, BU_TRIG, BU_PEN) */
static int bind_match(const ctl_bind_t *r, uint32_t t, uint32_t pg)
{
    uint32_t held = r->hpc & 15u, pages = r->hpc >> 4 & 63u, cond = r->hpc >> 10;   /* (cond: 6 bits) */
    if (held != CB_NONE && !(panel_held >> held & 1u))
        return 0;
    if (pages && !(pages & pg))
        return 0;
    if (r->uses & BU_UNLESS) {
        uint32_t b = bind_btn(t);
        if (b == BTN_SEQ ? seq_held_used : b == BTN_REC ? rec_held_used : b == BTN_ENV ? env_held_used : b == BTN_HOME ? home_turned
            : b == BTN_SEL ? sel_used : b == BTN_PLAY ? play_turned : 0)
            return 0;
        if (ctl_modern && (oct_used & tap_bit(b)))
            return 0;
    }
    if (cond && bind_if(cond) == !!(r->uses & BU_NOT))
        return 0;
#ifdef FM1_MODERN146
    /* Even a refused track command spends the GLO hold. It must not also confirm
     * an armed CLEAR ALL on TRACKS while the player is choosing an instrument. */
    if (r->fire == BF_KEYS_TRACK_KEY || r->fire == BF_KNOBS_TRACK_INSTRUMENT
        || r->fire == BF_EDGES_TRACK_DELETE || r->fire == BF_EDGES_MUSIC_CLEAR)
        glo_t0 = 0;
#endif
    if (r->uses & BU_HELD)
        bind_mark(held);
    if (r->uses & BU_TRIG)
        bind_mark(bind_btn(t));
    if (r->uses & BU_PEN)
        seq_pen_ms = fm1_ms | 1u;
    return 1;
}

/* the next row of a table that fires: its trigger's bits in *t; *chain: whether the row before fired (BU_ELSE). on, off:
 * the trigger bits of BK_ON and BK_OFF rows */
static const ctl_bind_t *bind_next(const ctl_bind_t *r, const ctl_bind_t *end, uint32_t on, uint32_t off, uint32_t *t, int *chain)
{
    uint32_t pg = page == 0 ? BP_DEVICE : page == PAGE_MENU ? BP_MENU : page == PAGE_SEQ ? BP_SEQ : page == PAGE_ENV ? BP_ENV
                : page == PAGE_SONG ? BP_SONG : BP_OTHER;   /* (no row changes the page before the next fires) */
    for (; r < end; r++) {
        uint32_t k = r->on_hi >> 6, m = r->on | (r->on_hi & 63u) << 8;
        if ((r->uses & BU_ELSE) && *chain)
            continue;
        *t = k == BK_ON ? on & m : k == BK_OFF ? off & m : 0u;
        *chain = (k == BK_PASS || *t) && bind_match(r, *t, pg);
        if (*chain)
            return r;
    }
    return 0;
}

/* the bindings whose effect edits the running patch: while a palette switch waits their row does nothing (ui.c
 * pal_refuse, the owner 2026-12-20). p: the buttons pressed. Edits reached from several bindings are refused where they
 * are done instead (seq_clear_press, dp_store, tempo_change, ..) */
static int pal_edit_fire(uint32_t f, uint32_t p)
{
    switch (f) {
    case BF_EDGES_ERASE_NOTES: case BF_EDGES_PATTERN_DOUBLE: case BF_EDGES_PATTERN_HALVE: case BF_EDGES_DRONE:
    case BF_EDGES_SR_LFO: case BF_EDGES_MICRO: case BF_EDGES_ROW_OFFSET: case BF_EDGES_PATTERN_COPY: case BF_EDGES_UNDO:
    case BF_EDGES_RATCHET_BTN: case BF_EDGES_UNDO_ONLY: case BF_EDGES_REDO:
    case BF_KNOBS_ENV_PRESET: case BF_KNOBS_LEVEL: case BF_KNOBS_RATCHET: case BF_KNOBS_LOCK: case BF_KNOBS_HELD_KNOBS:
    case BF_KNOBS_EDIT_KNOBS: case BF_KNOBS_SHIFT: case BF_KNOBS_CHANCE: case BF_KNOBS_STEP_VALUE: case BF_KNOBS_CONDITION:
    case BF_KNOBS_SR_STEP: case BF_KNOBS_SWING_NOTE: case BF_KNOBS_TRACK_KNOBS: case BF_KNOBS_ERASE_LOCKS:
    case BF_KNOBS_PATTERN:
    case BF_KEYS_STEP_RECORD_AT: case BF_KEYS_ERASE_KEY: case BF_KEYS_SR_NOTE: case BF_KEYS_COPY_KEY: case BF_KEYS_PATTERN_COPY: case BF_KEYS_LOOP_KEY:
    case BF_KEYS_CUE_KEY:
        return 1;
#ifdef MT_CONTROLS
    case BF_KNOBS_TRACK_PRESET: case BF_KNOBS_TRACK_INSTRUMENT: case BF_EDGES_TRACK_DELETE: case BF_EDGES_MUSIC_CLEAR:
        return 1;
#endif
    case BF_KNOBS_DEVICE_PRESET: return !sb_on;          /* (sandbox mode: the editor's presets) */
    case BF_EDGES_RECORD: return !seq_rec;               /* (a take's start; its end goes on) */
    case BF_EDGES_STEP_RECORD: return !sr_on;
    case BF_EDGES_SONG_TAKE: return !song_rec;
    case BF_EDGES_BROWSER_BUTTONS: return (int)(p >> BTN_SEL & 1u);   /* (SEL: the stored pattern loaded) */
    default: return 0;
    }
}

static void modern_fill(uint8_t mode)
{
    seq_fill = mode;
    eng_fill(mode);
    if (mode == 1u)
        ui_msg("FILL", 600);
    else if (mode)
        ui_msg("FILL TO END OF PASS", 900);
}

/* the buttons (panel_edges, after the cards and sandbox mode took theirs): p pressed, rel let go (OCT's only when its
 * release is not used: oct_rel) */
static __attribute__((noinline)) void bind_edges(uint32_t p, uint32_t rel, uint32_t scanned, int clear_cancelled)
{
    const ctl_layout_t *l = ctl_lay();
    panel_held |= lay_lock_bit;                     /* (a layer locked open, MODERN: its button held) */
    const ctl_bind_t *r = l->edges, *end = r + l->n_edges;
    uint32_t t;
    int chain = 0;
    for (; (r = bind_next(r, end, p, rel, &t, &chain)) != 0; r++) {
        int32_t dir = (int32_t)(t >> BTN_OCT_UP & 1u) - (int32_t)(t >> BTN_OCT_DOWN & 1u);
#ifdef BIND_COUNT
        bind_hits[r - l->edges]++;
#endif
        if (pal_edit_fire(r->fire, p) && pal_refuse()) {   /* (a palette switch waits: the row does nothing) */
            if (r->fire == BF_EDGES_ROW_OFFSET)
                rel &= ~(uint32_t)OCT_BTNS;         /* (its OCT then changes no octave either) */
        } else
        switch (r->fire) {
        BF_CASE(BF_EDGES_FILL)                       /* FILL while FX is held (#674, D-830); FX again within FILL_TWICE_MS
                                                     * of its release latches it: each track's fill plays to the end of
                                                     * its pass (#1903, engine.c); FX is no accent */
            if (fill_up_ms && fm1_ms - fill_up_ms < FILL_TWICE_MS) {
                seq_fill = 2;
                eng_fill(2);
                ui_msg("FILL TO END OF PASS", 900);
            } else {
                seq_fill = 1;
                eng_fill(1);
                ui_msg("FILL", 600);
            }
            fill_up_ms = 0;
            break;
        BF_CASE(BF_EDGES_FILL_HOLD)                  /* a fill on: FX is its, a held fill ends at FX's release (a latched
                                                     * one held again becomes a held one) */
            p &= ~(1u << BTN_ACC);
            if (rel >> BTN_ACC & 1u) {
                if (seq_fill == 1u) {
                    eng_fill(0);
                    fill_up_ms = fm1_ms | 1u;
                }
                seq_fill = 0;
                rel &= ~(1u << BTN_ACC);
            }
            break;
        BF_CASE(BF_EDGES_ERASE_NOTES)                /* while REC records (#1900, D-1564): the notes the playhead passes go
                                                     * while LFO is down (seq_take) */
            seq_erase = 1;
            ui_msg("ERASE NOTES", 600);
            break;
        BF_CASE(BF_EDGES_ERASE_HOLD)
            p &= ~(1u << BTN_LFO);
            if (rel >> BTN_LFO & 1u) {
                seq_erase = 0;
                rel &= ~(1u << BTN_LFO);
            }
            break;
        BF_CASE(BF_EDGES_CANCEL_ASKS)                /* the track's clear asks: another button, or SEQ let go, and it is not
                                                     * cleared (#231); clear all's too, HOME again confirming it (#1178) */
            if ((p & ~(1u << BTN_REC)) || (rel & (1u << BTN_SEQ)))
                seq_clear_cancel();
            if ((p & ~(1u << BTN_HOME)) || (rel & (1u << BTN_SEQ)))
                seq_all_cancel();
            break;
        BF_CASE(BF_EDGES_BROWSER_BUTTONS)            /* the stored patterns' browser (#1202 G8, seq_ui.c seq_br_open): SEL
                                                     * loads the cursor's entry, HOME closes it, neither then doing its own
                                                     * job (nor its release); any other button closes it and does its own */
            if (p & (1u << BTN_SEL)) {
                seq_br_load();
                sel_used = 1;
                seq_pen_ms = fm1_ms | 1u;
                p &= ~(1u << BTN_SEL);
            } else if (p & (1u << BTN_HOME)) {
                seq_br_close();
                home_turned = 1;
                p &= ~(1u << BTN_HOME);
            } else
                seq_br_close();
            break;
        BF_CASE(BF_EDGES_CLEAR)                      /* (asked first, #231) */
            seq_clear_press();
            if (ctl_modern)
                bind_mark(BTN_REC);                 /* (MODERN: REC's release then starts no step record, D-1948) */
            break;
        BF_CASE(BF_EDGES_SONG_DELETE) song_del_press(); break;
        BF_CASE(BF_EDGES_PATTERN_DOUBLE) seq_resize_press(0); break;   /* (D-838) */
        BF_CASE(BF_EDGES_PATTERN_HALVE) seq_resize_press(1); break;    /* (D-841) */
        BF_CASE(BF_EDGES_DRUM_BANK) drum_bank_step(dir); break;        /* (D-520, D-521) */
        BF_CASE(BF_EDGES_PREVIEW) sr_preview_toggle(); break;
        BF_CASE(BF_EDGES_DRONE) seq_row_drone(); break;                /* (#384, D-819) */
        BF_CASE(BF_EDGES_SONG_CUE) song_cue_press(); break;            /* (#1899) */
        BF_CASE(BF_EDGES_SR_LFO)
            if (!ctl_modern || lfo_mode == 1u)
                sr_lfo();
            break;
        BF_CASE(BF_EDGES_MICRO) seq_timing(0, dir); break;             /* (#677) */
        BF_CASE(BF_EDGES_ROW_OFFSET)                 /* a drum row's black key held: that row's offset (D-844) */
            if (seq_row_offset(dir))
                rel &= ~(uint32_t)OCT_BTNS;
            break;
        BF_CASE(BF_EDGES_STEPS_PAGE)                 /* a long track's steps, 16 at a time (one page of steps: nothing to
                                                     * page to, D-249); CLASSIC's alone: MODERN's ALGO moves the cursor
                                                     * (D-1998) */
            if (ctl_modern)
                break;
            if (seq_module() >= 0 && seq_len(seq_module()) <= 16)
                ui_msg(MSG_ALL_STEPS_SHOWN, NUDGE_MS);
            else if (t & (1u << BTN_OCT_DOWN))
                seq_page_step(-1);
            if (t & (1u << BTN_OCT_UP))
                seq_page_step(1);
            break;
        BF_CASE(BF_EDGES_BACK) screen_back(); break;
        BF_CASE(BF_EDGES_SR_STOP)                    /* (#532, D-808: the page stays; MODERN says so, D-2023) */
            sr_stop();
            if (ctl_modern)
                seq_msg_due = MSG_SR_OFF;
            break;
        BF_CASE(BF_EDGES_OPEN_SEQ)                   /* from a Steps track's device page: that track's steps (#196) */
            if (page == 0 && pages_focus_track() >= 0)
                seq_select((uint32_t)pages_focus_track());
            page_set(PAGE_SEQ);
            break;
        BF_CASE(BF_EDGES_FRESH)                      /* a button that acts on release went down (SEQ, REC: let go): not used
                                                     * yet (set at the release, not the press, for SEQ and REC: panel_keys
                                                     * runs first in a pass, #179) */
            while (t) {
                bind_fresh(bind_btn(t));
                t &= t - 1u;
            }
            break;
        BF_CASE(BF_EDGES_BROWSE) seq_br_open(); break;   /* (#1202 G8) */
        BF_CASE(BF_EDGES_SONG_PAGE)                  /* SEL tapped on the SEQ page, no key as the pen since its press (#375,
                                                     * D-541) */
            if (!(seq_pen_ms && (int32_t)((seq_pen_ms & ~1u) - (sel_down_ms & ~1u)) >= 0) && eng_steps_count()) {
                song_prep();
                page_set(PAGE_SONG);
            }
            break;
        BF_CASE(BF_EDGES_SEL) sel_open(); break;
        BF_CASE(BF_EDGES_ENV)                        /* (#197; again: back) */
            if (page != PAGE_ENV)
                env_open();
            page_set(PAGE_ENV);
            break;
        BF_CASE(BF_EDGES_STEP_RECORD) sr_rec_tap(); break;   /* (D-548, D-804) */
        BF_CASE(BF_EDGES_RECORD)                     /* stopped: the transport starts (as PLAY) and it records, with
                                                     * COUNT-IN after the count-in (#1893); running: it records; recording:
                                                     * it ends, the transport goes on */
            if (!seq_rec && !eng_transport_running() && !seq_count_start())
                play_toggle();
            seq_rec_press();
            break;
        BF_CASE(BF_EDGES_SONG_TAKE)                  /* MODERN's SONG: a take of the patterns played, or its end (D-1995);
                                                     * stopped with COUNT-IN off, the transport starts as PLAY starts it */
            if (song_take_tap())
                play_toggle();
            break;
        BF_CASE(BF_EDGES_OCTAVE) {                     /* (on release: D-245) */
            char m[12], *q = m;
            if (t & (1u << BTN_OCT_DOWN))
                octave = octave > -3 ? octave - 1 : octave;
            if (t & (1u << BTN_OCT_UP))
                octave = octave < 3 ? octave + 1 : octave;
            leds_octave();
            ui_rows();     /* (the SEQ page's keys follow the octave) */
            q = put(q, MSG_OCTAVE);
            if (octave > 0)
                *q++ = '+';
            put_int(q, octave);
            if (!ctl_modern)                        /* (MODERN: +1 by the tempo, on STEPS by the track, D-1977) */
                ui_msg(m, 1000);
            break;
        }
        BF_CASE(BF_EDGES_STORE) preset_store_focused(); break;   /* (#194) */
        BF_CASE(BF_EDGES_PATTERN_COPY) seq_copy_press(); break;  /* (#1177) */
        BF_CASE(BF_EDGES_PATTERN_KEEP) seq_pattern_keep(); break;   /* (#901, #1202 P1) */
        BF_CASE(BF_EDGES_SAVE) {                       /* in the menu: saved (the settings too), and the menu closes */
            int menu = page == PAGE_MENU;
            save_state();
            if (menu)
                screen_back();
            break;
        }
        BF_CASE(BF_EDGES_UNDO) seq_undo_press(); break;   /* (#333) */
        BF_CASE(BF_EDGES_TAP_TEMPO) tap_tempo(); break;   /* (D-1463) */
        BF_CASE(BF_EDGES_PATCH_BUTTONS) {              /* the patch's buttons; one with no job in the patch names itself
                                                     * (D-249); FX and LFO have the SEQ and SONG pages' jobs there, FX says
                                                     * NO FX IN THE RACK itself (fx_button) */
            uint32_t b;
            if (ctl_modern) {
                if ((rel >> BTN_ACC & 1u) && !(oct_used & OU_FX)) {
                    if (!fx_button(0, 1) && page && !sr_on && !hc_taking())
                        ui_msg(MSG_FX_WHERE_M, NUDGE_MS);
                }
                if ((rel >> BTN_LFO & 1u) && !(oct_used & OU_LFO) && !sr_on && !hc_taking())
                    ui_msg(MSG_LFO_WHERE_M, NUDGE_MS);
                if ((p | rel) >> BTN_GLO & 1u)
                    panel_button(BTN_GLO_IDX, (int)(p >> BTN_GLO & 1u));
                break;
            }
            for (b = 0; b < ENG_PANEL_BUTTONS; b++) {
                if ((p >> PANEL_BTN_ID[b] & 1u) && !(FIXED_BTNS >> b & 1u) && !panel_btn_job(b) && !fx_takes(b)
                    && !((page == PAGE_SEQ || page == PAGE_SONG) && (PANEL_BTN_ID[b] == BTN_ACC || PANEL_BTN_ID[b] == BTN_LFO))) {
                    char m[28];
                    put_ab0(m, PANEL_BTN_NAME[b], MSG_NOT_USED);
                    ui_msg(m, NUDGE_MS);
                }
                if (p >> PANEL_BTN_ID[b] & 1u)
                    panel_button(b, 1);
                if (rel >> PANEL_BTN_ID[b] & 1u)
                    panel_button(b, 0);
            }
            break;
        }
        BF_CASE(BF_EDGES_PAGE_HOLD) page_hold_poll(); break;
        BF_CASE(BF_EDGES_GLO_HOLD)                   /* GLO held 2 s in the menu: the armed SYSTEM row (#395); its release
                                                     * then does not go back */
            if (glo_t0 && !(glo_t0 & 2u) && (panel_held >> BTN_GLO & 1u) && fm1_ms - (glo_t0 & ~3u) > 2000u) {
                glo_t0 |= 2u;
                menu_fire();
            }
            break;
#ifdef MT_CONTROLS
        BF_CASE(BF_EDGES_TRACK_DELETE)
        BF_CASE(BF_EDGES_MUSIC_CLEAR)
            mt_question(r->fire == BF_EDGES_MUSIC_CLEAR);
            if (help_on == HELP_TRACK) {
                lay_unlock(1);            /* The card consumed the locked gesture, even after physical release. */
                pager_released();
            }
            break;
#endif
        BF_CASE(BF_EDGES_CLEAR_ALL) seq_clear_all_press(); break;   /* (#1178, asked first) */
        BF_CASE(BF_EDGES_LEARN) learn_mode(!learn_live()); break;   /* (D-939) */
        BF_CASE(BF_EDGES_LEARN_END) learn_mode(0); break;           /* (D-243, D-939: the page stays) */
        BF_CASE(BF_EDGES_HOME) home_tap(); break;
        BF_CASE(BF_EDGES_PLAY_ONCE) play_once_press(); break;       /* (#632) */
        BF_CASE(BF_EDGES_PLAY) play_toggle(); break;
        /* (MODERN, #552; G1, D-1914..D-1921) */
        BF_CASE(BF_EDGES_POLL)                       /* live erase and the held keyboard's bank */
            erase_poll();
            pager_released();
            break;
        BF_CASE(BF_EDGES_PAGE_KEYS) {                  /* OCT under a held verb: its keys' next things (D-1919), its key side at
                                                     * once (the verbs held are used: tap_use) */
            int32_t v = (int32_t)g1s.verb_pg + dir;
            if (v >= 0 && v <= 3)
                g1s.verb_pg = (uint8_t)v;
            leds_octave();
            hl_show_now();
            break;
        }
        BF_CASE(BF_EDGES_STEP_WHERE) step_where(); break;   /* (MODERN: a key held on the roll + FX, D-2036) */
        BF_CASE(BF_EDGES_NONE)
            if (ctl_modern && (t & OCT_BTNS) && (panel_held >> BTN_HOME & 1u))
                ui_msg("UNDO/REDO: EDIT + OCT", NUDGE_MS);
            else if (ctl_modern && (t & OCT_BTNS))  /* (OCT let go in the settings: the octave is the pages') */
                ui_msg(MSG_OCT_WHERE_M, NUDGE_MS);
            break;
        BF_CASE(BF_EDGES_FX_FILL)                    /* PLAY + FX: start now. The scan may already include FX up. */
            oct_used &= (uint8_t)~OU_FX;
            modern_fill(rel >> BTN_ACC & 1u ? 2u : 1u);
            rel &= ~(1u << BTN_ACC);
            break;
        BF_CASE(BF_EDGES_FX_HOLD)                    /* only FX's release ends or latches it, even after PLAY comes up */
            if (rel >> BTN_ACC & 1u) {
                modern_fill(oct_used & OU_FX ? 0u : 2u);
                rel &= ~(1u << BTN_ACC);            /* never also ratchet or open the effects */
            }
            break;
        BF_CASE(BF_EDGES_RATCHET_BTN) {             /* FX tapped after the step or pitch, not FX held for accent */
            int h = vp_hold();
            seq_timing(1, 0);
            vp_unhold(h);
            break;
        }
        BF_CASE(BF_EDGES_PERF_START)
            if (panel_held == (1u << BTN_ARP)) {
                bind_fresh(BTN_ARP);
                perf_stage = 1;
                perf_select(0);
            } else
                bind_mark(BTN_ARP);
            break;
        BF_CASE(BF_EDGES_PERF_TAP) perf_switch(PF_ARP, 0); break;
        BF_CASE(BF_EDGES_SEQ_SET) set_go(page == PAGE_SEQ ? PAGE_SONG : PAGE_SEQ); break;   /* SEQ: STEPS, on STEPS SONG */
        BF_CASE(BF_EDGES_TRACKS_JUMP) tracks_jump(); break;   /* ENV on STEPS or SONG: TRACKS; again, back */
        BF_CASE(BF_EDGES_HAND_DROP) hand_drop(); break;   /* HOME: the step in hand let go (D-1930) */
        BF_CASE(BF_EDGES_CLEAR_CANCEL)               /* the press answered the question, not a fill or performance gesture */
            if (clear_cancelled) {
                if (p >> BTN_ACC & 1u)
                    oct_used |= OU_FX;
                if (p >> BTN_ARP & 1u)
                    oct_used |= OU_ARP;
                p &= ~(1u << BTN_ACC | 1u << BTN_ARP);
            }
            break;
        BF_CASE(BF_EDGES_UNLOCK) lay_unlock(scanned & lay_lock_bit); break;
        BF_CASE(BF_EDGES_LOCK) {                       /* a layer held + HOME: locked open, its button held until HOME again */
            int b = lay_held();
            char m[32], nm[5] = {0};
            if (b < 0)
                break;
            lay_lock_bit = 1u << HL_BTN[b];
            bind_mark(HL_BTN[b]);
            hl_lock((uint32_t)b);
            memcpy(nm, &HL_NAMES[4u * (uint32_t)b], 4);
            put_ab0(m, nm, " LOCKED: HOME AGAIN CLOSES");
            ui_msg(m, 2000);
            g1s.lock_until = msg_until;
            break;
        }
        BF_CASE(BF_EDGES_UNDO_ONLY) seq_undo_only(0); break;
        BF_CASE(BF_EDGES_REDO) seq_undo_only(1); break;
        default: break;
        }
        if ((r->uses & BU_EAT) && r->on_hi >> 6 == BK_OFF)   /* (nothing after it sees the button) */
            rel &= ~t;
        else if (r->uses & BU_EAT)
            p &= ~t;
    }
}

/* the knobs (panel_encoders, after the cards, MIDI out, learn mode): st[0..6] = SELECT, ALGO, K1..K4, PRESET. A row's
 * BU_EAT takes its knobs' turns, BU_STOP ends the pass's knobs */
static __attribute__((noinline)) void bind_knobs(int32_t *st)
{
    const ctl_layout_t *l = ctl_lay();
    panel_held |= lay_lock_bit;                     /* (a layer locked open, MODERN: its button held) */
    const ctl_bind_t *r = l->knobs, *end = r + l->n_knobs;
    uint32_t t, k, on, fb = ctl_modern ? BTN_OCT_DOWN : BTN_HOME;
    int chain = 0;
    int fine = panel_held >> fb & 1u;               /* HOME held + K1..K4 (MODERN, G1: OCT-): fine turns (#340); its release
                                                     * then does nothing */
    for (;; r++) {
        for (on = 0, k = 0; k < 7u; k++)
            on |= (st[k] != 0) << k;
        if ((r = bind_next(r, end, on, 0, &t, &chain)) == 0)
            return;
#ifdef BIND_COUNT
        bind_hits[l->n_edges + (r - l->knobs)]++;
#endif
        if (pal_edit_fire(r->fire, 0) && pal_refuse())
            ;                                       /* (a palette switch waits: the row does nothing) */
        else
        switch (r->fire) {
        BF_CASE(BF_KNOBS_PERF_KNOBS) perf_knobs(st); break;
        BF_CASE(BF_KNOBS_MENU_KNOBS) {                 /* the menu (#395, #1861): SELECT the area, ALGO its page, K1..K4 the
                                                     * GUIDE's scroll (menu.c); PRESET steps the patches, PLAY held + PRESET
                                                     * the tempo as everywhere; a page of settings' K1..K4 go on, as a device
                                                     * page's */
            int tempo = st[6] && (panel_held >> BTN_PLAY & 1u);
            menu_knobs(st);
            if (st[6] && !tempo && !ctl_modern)     /* (MODERN: PRESET is no patches here, HOME + PRESET is) */
                patch_turn(st[6]);
            st[0] = st[1] = 0;
            if (!tempo)
                st[6] = 0;
            if (!menu_page() && !tempo)
                return;
            break;
        }
        BF_CASE(BF_KNOBS_TEMPO)                      /* 1 bpm a click (5 turned fast; in sandbox mode the editor adds PRESET's
                                                     * clicks as they went out) */
            tempo_change(sb_on ? st[6] : st[6] * (knob_fast(0, st[6]) ? 5 : 1), 1);
            break;
        BF_CASE(BF_KNOBS_BROWSER_STEP) seq_br_step(st[6]); break;   /* (#1202 G8) */
        BF_CASE(BF_KNOBS_PATCH) patch_turn(st[6]); break;           /* (#395) */
        BF_CASE(BF_KNOBS_PATTERN)                    /* (#375, D-541; CLASSIC's alone: MODERN picks it with PLAY + a black key) */
            if (!ctl_modern)
                seq_pattern_step(st[6]);
            break;
#ifdef MT_CONTROLS
        BF_CASE(BF_KNOBS_TRACK_INSTRUMENT) mt_instrument_turn(st[6]); break;
#endif
        BF_CASE(BF_KNOBS_TRACK_PRESET)
        BF_CASE(BF_KNOBS_LEVEL)
#ifdef MT_CONTROLS
            /* A modified or blocked tone turn must not fall through to the
             * old track selector: it would move the recording destination. */
            if (ctl_modern && page != PAGE_SONG) {
                if (!mt_panel_tone(st[6]) && (panel_held & (1u << BTN_SEQ)))
                    patterns_where(1000);
                break;
            }
#endif
            seq_level(st[6]);
            break;
        BF_CASE(BF_KNOBS_DEVICE_PRESET)              /* the focused device's presets (#198; a module has none), loaded as it
                                                     * turns; in sandbox mode the editor's Live holds it */
#ifdef MT_CONTROLS
            if (mt_panel_tone(st[6]))
                break;
#endif
            if (sb_on)
                preset_step(st[6]);
            else if (dev_preset_step(st[6]))
                ui_rows();   /* (the rows that changed: #229) */
            break;
        BF_CASE(BF_KNOBS_SANDBOX_KNOBS)              /* sandbox mode: SELECT / ALGO went out as MIDI (the editor's page
                                                     * follows), K1..K4 turn the editor's rows from the positions it sent
                                                     * (sandbox_ui.c); the muted patch is never edited (D-232) */
            for (k = 0; k < 4u; k++) {
                int32_t v = sandbox_knob(k, st[2u + k], st[2u + k] ? knob_fast(2u + k, st[2u + k]) : 0);
                if (v >= 0) {
                    midi_send(0xB0u, 16u + k, (uint32_t)v);
                    ui_rows();
                }
            }
            break;
        BF_CASE(BF_KNOBS_SONG_KNOBS) song_knobs(st); break;   /* (#375) */
        case BF_KNOBS_RATCHET:                      /* (#675) */
        case BF_KNOBS_LOCK_PAGE:                    /* (#524, P-locks) */
        case BF_KNOBS_LOCK_DEV:
        case BF_KNOBS_LOCK:
        case BF_KNOBS_HELD_KNOBS: {                 /* (MODERN: step record's cursor is the held step) */
            int h = vp_hold();                      /* (BF_ON: the effects of the layout in use alone, as BF_CASE) */
            if (BF_ON(BF_KNOBS_RATCHET) && r->fire == BF_KNOBS_RATCHET)
                seq_timing(st[6], 0);
            else if (BF_ON(BF_KNOBS_LOCK_PAGE) && r->fire == BF_KNOBS_LOCK_PAGE)
                seq_lock_step(st[1], 0);
            else if (BF_ON(BF_KNOBS_LOCK_DEV) && r->fire == BF_KNOBS_LOCK_DEV)
                seq_lock_step(st[0], 1);           /* (MODERN: SELECT, the lock stops' next device, D-1932) */
            else if (BF_ON(BF_KNOBS_LOCK) && r->fire == BF_KNOBS_LOCK) {
                for (k = 0; k < 4u; k++)
                    if (st[2u + k])
                        seq_lock_turn(k, st[2u + k], knob_fast(2u + k, st[2u + k]));
            } else if (BF_ON(BF_KNOBS_HELD_KNOBS) && vp_ready()) {
                                                    /* MODERN: K1 move (OCT- held: micro timing), K2 velocity, K3 length,
                                                     * K4 chance or condition. On the roll, a selection or step-record cursor
                                                     * edits all notes starting there unless one lit pitch is held. */
                if (st[2] && fine)
                    seq_timing(0, st[2]);
                else if (st[2])
                    vp_move(st[2]);
                if ((st[3] || st[4]) && seq_map() < 0)
                    sr_step_knob(st[4], st[3], knob_fast(3u, st[3]));
                else if (st[3])
                    seq_value(0, st[3], knob_fast(3u, st[3]));
                if (st[4] && seq_map() >= 0)
                    vp_len(st[4]);
                if (st[5])
                    vp_chance(st[5]);
            }
            vp_unhold(h);
            break;
        }
        BF_CASE(BF_KNOBS_LAYER_KNOBS)                /* MODERN: GLO held, K1..K4 set what its bar names, the page staying:
                                                     * TIME > TEMPO's rows, ALGO turned TIME > RECORD's and K4 ONCE (right:
                                                     * play once) */
            for (k = 0; k < 4u; k++)
                if (st[2u + k] && MENU_ROWS_M[g1s.lay_pg][k] != MR_COUNT) {
                    uint32_t row = MENU_ROWS_M[g1s.lay_pg][k];
                    setting_step(row, row == MR_BPM && knob_fast(2u + k, st[2u + k]) ? st[2u + k] * 5 : st[2u + k]);
                } else if (st[2u + k] > 0 && g1s.lay_pg)
                    play_once_press();
            break;
        BF_CASE(BF_KNOBS_LAY_PAGE)                   /* MODERN: ALGO with GLO or EDIT held, its bar's other four */
            g1s.lay_pg = (uint8_t)(st[1] > 0);
            break;
        BF_CASE(BF_KNOBS_EDIT_KNOBS)                 /* MODERN (G1): EDIT held on STEPS, the pattern's tools: K1 SHIFT, K2 ROW,
                                                     * K3 SWING NOTE, K4 SIZE (right doubles, left halves); ALGO turned, K1
                                                     * LOAD (the pattern store) and K2 KEEP (right: a copy into it) */
            if (edit_pg()) {
                if (st[2])
                    seq_pattern_load(st[2]);
                if (st[3] > 0 && !sr_on)
                    seq_pattern_keep();
                break;
            }
            if (st[2])
                seq_shift_turn(st[2], 0);
            if (st[3])
                seq_shift_turn(st[3], 1);
            if (st[4])
                seq_swing_note(st[4]);
            if (st[5])
                seq_resize_press(st[5] < 0);
            break;
        BF_CASE(BF_KNOBS_TRACK_WALK)                 /* MODERN: ALGO on TRACKS, the track's first four or its second (SWING
                                                     * NOTE, CLEAR ALL), D-1932 */
            if ((uint32_t)(st[1] > 0) != df_pg) {
                df_pg = (uint8_t)(st[1] > 0);
                ui_dirty = 2;
            }
            break;
        BF_CASE(BF_KNOBS_TRACK_PICK) {                 /* MODERN: SELECT on TRACKS, the next track down the list (on its first
                                                     * four); the keys play it */
            uint32_t n = (uint32_t)eng_steps_count();
            if (!n)
                break;
            seq_select((seq_trk + n * 8u + (uint32_t)st[0]) % n);   /* (armed, its first four: seq_select) */
            break;
        }
        BF_CASE(BF_KNOBS_CURSOR) sr_move(seq_module(), st[1]); break;   /* MODERN: ALGO on STEPS, the cursor a step a click,
                                                     * the page following it (D-1998) */
        BF_CASE(BF_KNOBS_SR_SELECT) sr_knob(st[1]); break;    /* (MODERN: ALGO is step record's cursor) */
        BF_CASE(BF_KNOBS_SHIFT)                      /* (D-848) */
            if (st[1])
                seq_shift_turn(st[1], 0);
            if (st[0])
                seq_shift_turn(st[0], 1);
            break;
        BF_CASE(BF_KNOBS_TRACK)
            if (eng_steps_count())
                seq_select((uint32_t)((seq_trk + (uint32_t)eng_steps_count() * 8u + (uint32_t)st[1]) % (uint32_t)eng_steps_count()));
            break;
        BF_CASE(BF_KNOBS_CHANCE) seq_chance(t & 1u ? st[0] : st[4]); break;
        BF_CASE(BF_KNOBS_ROW) {                        /* no step held: the row (REC on or off); the roll's view a page of 8
                                                     * pitches, with SEL held a pitch (D-809; SEL's release then opens no SONG
                                                     * page, as after the pen). MODERN (G1): ALGO, the row and the grid
                                                     * follows, eight rows at a time (the black keys' bank with it); on the
                                                     * roll a pitch */
            int f = ctl_modern ? hc_roll() : hc_roll() && (panel_held >> BTN_SEL & 1u);
            if (f && !ctl_modern)
                seq_pen_ms = fm1_ms | 1u;
            seq_row_step(st[0], f);
            if (ctl_modern && seq_map() >= 0)
                drum_bank = seq_view;
            break;
        }
        BF_CASE(BF_KNOBS_STEP_VALUE) seq_value(st[2], st[3], knob_fast(1, st[2] ? st[2] : st[3])); break;
        BF_CASE(BF_KNOBS_CONDITION) seq_cond(st[5]); break;    /* (#674) */
        BF_CASE(BF_KNOBS_SR_CURSOR) sr_knob(st[5]); break;     /* (#532) */
        BF_CASE(BF_KNOBS_SR_STEP)
            if (!ctl_modern || vp_ready())
                sr_step_knob(st[4], st[3], st[3] && knob_fast(3u, st[3]));
            break;
        BF_CASE(BF_KNOBS_SWING_NOTE) seq_swing_note(st[4]); break;   /* (#1930, D-1499) */
        BF_CASE(BF_KNOBS_STEP_WHERE)                 /* (MODERN: a key held on the roll + K1..K4, D-2036; OCT- held: used, its
                                                     * release then changes no octave, D-1917) */
            step_where();
            if (fine)
                bind_mark(fb);
            break;
        BF_CASE(BF_KNOBS_TRACK_KNOBS)                /* the shown track's LEN, RATE, SWING, GATE (D-1462; HOME held: fine) */
            for (k = 0; k < 4u; k++)
                if (st[2u + k]) {
                    seq_track_knob(k, st[2u + k], knob_fast(2u + k, st[2u + k]), fine, 0);
                    if (fine)
                        bind_mark(fb);
                }
            break;
        BF_CASE(BF_KNOBS_ENV_ROW)
            if (pages_select(st[0])) {
                m1_focus_now(pg_cur_dev, pg_cur_page);
                ui_rows();   /* (the old and the new row: #229) */
            }
            break;
        BF_CASE(BF_KNOBS_ENV_PRESET)
            if (dev_preset_step(st[1]))
                ui_rows();
            break;
        BF_CASE(BF_KNOBS_LEAVE_LIST)                 /* SELECT inside a page list: leaves it */
            pg_list_btn = -1;
            pg_strip_dirty = 1;
            page_mask();
            break;
        BF_CASE(BF_KNOBS_LIST_PAGE) {                  /* ALGO inside a page list: its steps */
            const uint8_t *pl;
            uint32_t n = pages_list((uint32_t)pg_list_btn, &pl);
            if (n) {
                pg_list_step = (uint8_t)(((int32_t)pg_list_step + st[1] % (int32_t)n + (int32_t)n) % (int32_t)n);
                list_focus();
            }
            break;
        }
        BF_CASE(BF_KNOBS_DEVICE_FOCUS) {               /* SELECT: the device, ALGO: its page (the editor follows); the header
                                                     * shows which, the page is drawn in passes (#298) */
            int dev = pages_select(st[0]), pg = pages_page(st[1]);
            if (dev | pg) {
                pages_moved();
                if (pg_cur_dev < pg_ndev)
                    m1_focus_now(pg_cur_dev, pg_cur_page);
                ui_rows();
            }
            break;
        }
        BF_CASE(BF_KNOBS_ERASE_LOCKS)                /* MODERN: LFO must have gone down during this take. A refused
                                                     * erase never becomes a turn of the parameter itself. */
            if (ctl_modern && page == PAGE_SEQ && !home_ready()) {
                knob_say("HOLD HOME THEN LFO");
                break;
            }
            if (ctl_modern && !page && lfo_mode != 2u && hc_taking()) {
                knob_say("HOLD LFO ALONE");
                break;
            }
            if (ctl_modern && (lfo_mode != (home_view() ? 3u : 2u) || !hc_taking() || !hc_live_rec() || sb_on)) {
                knob_say(MSG_TRACK_NOT_RECORDING);
                break;
            }
            goto page_rows;
        BF_CASE(BF_KNOBS_HOME_KNOBS)
            home_move(st[0], st[1]);
            if (!home_view()) {
                knob_say("NO ARMED DEVICE");
                break;
            }
            /* fall through */
        case BF_KNOBS_PAGE_ROWS:                    /* K1..K4: the rows of the page in focus, relative */
        page_rows:
            for (k = 0; k < 4u; k++) {
                uint32_t mod, par;
                int32_t v, c = st[2u + k], rr;
                int fast;
                if (!c)
                    continue;
                if (fine)
                    bind_mark(fb);
                if (pages_edits(k) && pal_refuse()) /* (a palette switch waits: a row of the patch stays; a setting moves) */
                    continue;
                fast = knob_fast(2u + k, c);        /* (once a turn: it keeps the knob's last click) */
#ifdef MT_CONTROLS
                /* Like fine turns, this depends on the row in focus. Dispatch each click only once. */
                if (r->fire == BF_KNOBS_PAGE_ROWS && !page && (panel_held >> BTN_EDIT & 1u) && line_turn(k, c, fast)) {
                    bind_mark(BTN_EDIT);
                    continue;
                }
#endif
                if ((rr = seq_lrec_turn(k, c, fast)) != 0) {   /* a device page while REC records: a P-lock on the step
                                                     * playing, not the row's normal value (#519 Q2); LFO or LEGACY SEQ erases */
                    if (rr == 2)
                        bind_mark(ctl_modern ? BTN_LFO : BTN_SEQ);   /* (the erase's held button: its release does nothing) */
                    continue;
                }
                if (ctl_modern && r->fire == BF_KNOBS_ERASE_LOCKS) {
                    knob_say(MSG_NO_ROW_M);
                    continue;
                }
                if ((rr = pages_turn(k, c, fast, fine, &mod, &par, &v)) < 0) {
                    if (ctl_modern && rr == PAGE_NO_ROW)
                        knob_say(MSG_NO_ROW_M);     /* (no row on this knob here, D-1940's dash) */
                    continue;
                }
                if (rr == 2) {                      /* the menu: an FM-1 setting (pages_turn set it) */
                    ui_rows();
                    continue;
                }
                if (rr == 1) {
                    if (poly_row_set(mod, par & 0x7Fu, v))
                        continue;                 /* rejected: keep the old value in the editor too */
                } else {
                    eng_knob_param(k, mod, par, v);   /* (over 20 ms, #405) */
                    m1_patch_param(mod, par, v);
                    pages_also(k, v);               /* (the parameters the row also sets, #357) */
                }
                m1_param_now(mod, par, rr == 1 ? v << 16 : v);   /* the editor follows (Live) */
                if (page == PAGE_ENV && !ctl_modern)
                    env_knob_msg(k);
                midi_send(0xB0u, 16u + k, pages_cc(k));
                ui_rows();
            }
            break;
        default: break;
        }
        if (r->uses & BU_EAT)                       /* (nothing after it sees the knob's turn) */
            for (k = 0; k < 7u; k++)
                if (t >> k & 1u)
                    st[k] = 0;
        if (r->uses & BU_STOP)
            return;
    }
}

/* a key edge with the buttons held (panel_key, before the Harmonizer's chord keys, the SEQ page and the notes): taken
 * (1) when a row stops there */
static __attribute__((noinline)) int bind_keys(uint32_t n, int down)
{
    const ctl_layout_t *l = ctl_lay();
    panel_held |= lay_lock_bit;                     /* (a layer locked open, MODERN: its button held) */
    const ctl_bind_t *r = l->keys, *end = r + l->n_keys;
    uint32_t t, c = BK_ANY | (seq_black(n) >= 0 ? BK_BLACK : 0u) | (seq_white(n) >= 0 ? BK_WHITE : 0u);
    int chain = 0;
    for (; (r = bind_next(r, end, down ? c : 0u, down ? 0u : c, &t, &chain)) != 0; r++) {
#ifdef BIND_COUNT
        bind_hits[l->n_edges + l->n_knobs + (r - l->keys)]++;
#endif
        if (down && pal_edit_fire(r->fire, 0) && pal_refuse())
            ;                                       /* (a palette switch waits: the row does nothing) */
        else
        switch (r->fire) {
        BF_CASE(BF_KEYS_ARM) seq_arm_key(n); break;             /* (#139) */
        BF_CASE(BF_KEYS_MUTE) seq_mute_key(n); break;
        BF_CASE(BF_KEYS_SOLO) seq_solo_key(n); break;           /* (D-849) */
        BF_CASE(BF_KEYS_STEP_RECORD_AT) sr_rec_white(n); break;   /* (D-804: the key writes and sounds nothing) */
#ifdef MT_CONTROLS
        BF_CASE(BF_KEYS_TRACK_KEY)
            mt_frame_used |= 1u << BTN_TRACKS;
            mt_keys_taken |= 1u << n;
            mt_request = (int8_t)seq_black(n);
            break;
#endif
        BF_CASE(BF_KEYS_PALETTE)                     /* (#1196) taken, nothing sounds or goes out (every key, sandbox mode too);
                                                     * black keys 1..8 are the palette's: a tap switches, a 1 s hold saves
                                                     * (pal_ui.c, from panel_status); the button's release then goes nowhere */
#ifdef MT_CONTROLS
            if (ctl_modern)
                mt_frame_used |= 1u << BTN_PALETTE;
#endif
            if (pal_key_down(n))
                bind_mark(BTN_PALETTE);
            break;
        /* (MODERN; G1: a verb held + key n, thing n of the set on screen, D-1915) */
        BF_CASE(BF_KEYS_ERASE_KEY)
            if (lfo_mode == 2u && keys_now == (1u << n))
                erase_key_down(n);
            break;
        BF_CASE(BF_KEYS_SR_NOTE)
            if (lfo_mode == 1u && !sr_keys) {
                sr_pitch_edit(seq_module(), n, sr_k);
                ui_rows();
            }
            break;
        BF_CASE(BF_KEYS_PERF_KEY)
            perf_keys |= 1u << n;
            if (perf_stage) {
                perf_stage = 2;
                perf_switch((uint32_t)seq_black(n), n);
            }
            break;
        BF_CASE(BF_KEYS_KEY_UP)
            dev_gate_up(n);
            if (ctl_modern && (perf_keys >> n & 1u)) {
                perf_keys &= ~(1u << n);
                if (perf_stage) perf_stage = 2;
                return 1;
            }
            if (erase_key == (int8_t)n) {
                erase_key = -1;
                return 1;
            }
            if (pal_key_up(n))
                return 1;
            break;
        BF_CASE(BF_KEYS_NONE) {
            uint32_t held = r->hpc & 15u;
            if (held == BTN_SEQ && (page == PAGE_SEQ || page == PAGE_ENV))
                ui_msg(sr_on ? MSG_END_STEP_M : MSG_PATTERNS_KEYS_M, NUDGE_MS);
            else if (held == BTN_LFO)
                ui_msg(MSG_LFO_WHERE_M, NUDGE_MS);
            else if (held == BTN_REC && page != PAGE_SONG)
                ui_msg(hc_taking() ? "END TAKE FIRST" : MSG_ARM_WHERE_M, NUDGE_MS);
            else if (held == BTN_ACC && seq_fill != 1u)
                ui_msg("DEVICES: BLACK KEYS", NUDGE_MS);
            break;
        }
        BF_CASE(BF_KEYS_CUE_KEY) song_cue_key(n); break;     /* SONG: cue an entry */
        BF_CASE(BF_KEYS_LOOP_KEY) song_loop_key(n); break;   /* choose a song or pattern */
        BF_CASE(BF_KEYS_SONG_KEY)                    /* SONG, a key alone: white key n held, entry n the knob row's (let go:
                                                     * switched); black key n, row n selected (D-1982) */
            if (seq_white(n) >= 0)
                song_white(n);
            else
                song_black(n);
            break;
        BF_CASE(BF_KEYS_PATTERN_COPY) seq_copy_key(n); break;   /* SAVE + black key n: the pattern to pattern n */
        BF_CASE(BF_KEYS_COPY_KEY)                    /* SAVE + white key n: the selected step to step n (roll: the chord
                                                     * or one held pitch); SONG: the selected entry to place n outside a take */
            if (page != PAGE_SONG)
                vp_copy_to(n);
            else if (!song_rec)
                song_copy_to(n);
            break;
        BF_CASE(BF_KEYS_DEV_KEY) dev_key(n, r->hpc & 15u); break;   /* a device page: SEL, FX or SAVE */
        BF_CASE(BF_KEYS_SAVE_WHERE)                  /* MODERN: SAVE + a key with no SAVE job here: where it has one (D-2004;
                                                     * a sequencer page's white key: the black keys copy patterns there) */
            ui_msg(seq_white(n) < 0 ? MSG_STORE_WHERE_M : page && page != PAGE_MENU ? MSG_COPY_KEYS_M : MSG_COPY_WHERE_M, 1500);
            break;
        BF_CASE(BF_KEYS_HAND)                        /* SEL + white key n: STEPS step n in hand (D-1930), SONG entry n */
            if (page == PAGE_SONG)
                song_hand_take(n);
            else
                hand_take(n);
            break;
        BF_CASE(BF_KEYS_SR_JUMP) sr_jump(n); break;   /* (MODERN: SEL + white key n in step record, the cursor on step n) */
        BF_CASE(BF_KEYS_PALETTE_UP)                  /* (CLASSIC: a key taken so let go: no note to end; the palette key's tap) */
            if (pal_key_up(n))
                return 1;
            break;
        default: break;
        }
        if (r->uses & BU_STOP)
            return 1;
    }
    return 0;
}

/* buttons pressed (p) and let go (rel) since the last call, matrix ids as bits; call it often, also with no edges: a
 * GLO held in the menu does its armed row after 2 s, HOME + OCT- + OCT+ turns 3.5MM OUT over after 2 s */
static void panel_edges(uint32_t p, uint32_t rel)
{
    uint32_t oct_rel, accent = 0;
    int pair = 0;
    panel_patch_follow();
#ifdef MT_CONTROLS
    uint32_t key_combo = mt_frame_used & p;
#ifdef FM1_MODERN146
    /* The physical release commits the preview even if the GLO layer stays locked. */
    int track_up = rel >> BTN_TRACKS & 1u;
#endif
    mt_frame_used = 0;
    /* An unlock press is still an intervening press. A locked layer can
     * consume both track button edges before the command dispatcher sees them. */
    if ((p & ~(1u << BTN_REC)) || (rel >> BTN_TRACKS & 1u))
        mt_cancel_clear();
#endif
    /* D-1948: cancel on the physical edge, before a locked layer or the OCT pair can take it. */
    int clear_cancelled = ctl_modern && ((p & ~(1u << BTN_REC)) || (rel & (1u << BTN_SEQ))) && seq_clear_cancel();
    if (ctl_modern) {
        /* Eat both edges even when ARP comes up before the other button. The scan supplies the raw mask anew. */
        if (perf_stage && p) {
            perf_mask |= (uint16_t)p;
            oct_used |= OU_ARP;
        }
        panel_held &= ~(uint32_t)perf_mask;
        p &= ~(uint32_t)perf_mask;
        uint32_t up = rel & perf_mask;
        rel &= ~up;
        perf_mask ^= (uint16_t)up;
    }
    if (g1s.copy_ask && (p | rel))
        copy_cancel();
    if (ctl_modern) {
        /* Keys are polled first. A key already taken with FX down in this scan was an accent, not a
         * held pitch to edit. A pitch released before FX must not redirect the tap to the whole chord. */
        if (fx_key_frame && ((panel_held | rel) >> BTN_ACC & 1u) && seq_fill != 1u) {
            oct_used |= OU_FX;
            if (!(panel_held >> BTN_PLAY & 1u))
                accent = p & (1u << BTN_ACC);
        }
        fx_key_frame = 0;
        if (!page && ((p | rel) >> BTN_LFO & 1u || (p && lfo_mode == 2u)))
            ui_rows();                              /* ERASE? replaces only reachable knob values */
        if (p >> BTN_LFO & 1u)
            lfo_mode = sr_on ? 1u : !hc_taking() ? 0u : home_ready() ? 3u : 2u;
        /* An accent can stay down when the chord is tied. It never enables a rest or an erase. */
        uint32_t others = (panel_held | lay_lock_bit) & ~(1u << BTN_LFO);
        if (sr_on && sr_keys && (p >> BTN_LFO & 1u))
            others &= ~(1u << BTN_ACC);
        if (lfo_mode == 3u && home_ready())
            others &= ~(1u << BTN_HOME);
        if (help_on || others || (lfo_mode == 1u && !sr_on) || (lfo_mode >= 2u && !hc_taking())
            || (lfo_mode == 3u && !home_ready())) {
            lfo_mode = 0;
            erase_key = -1;
        }
        if (rel >> BTN_LFO & 1u)
            erase_key = -1;
    }
    if (ctl_modern && (p & ~accent)) {              /* the tap rule (D-2041): a press uses every control held before it (a
                                                     * locked layer's button is used already: BF_EDGES_LOCK) */
        tap_t0 = fm1_ms;
        tap_use(panel_held & ~p, 0);
    }
    uint32_t scanned = panel_held;                  /* HOME needs the physical buttons before adding the locked one */
    if (lay_lock_bit) {                             /* MODERN: a layer locked open (#552): its button counts as held; its own
                                                     * release is not one, its tap closes it */
        panel_held |= lay_lock_bit;
        if ((rel & lay_lock_bit) >> BTN_GLO & 1u)
            glo_t0 = 0;                             /* (GLO let go with its layer locked: its press spent, no 2 s hold and
                                                     * nothing left for after HOME closes the layer) */
        rel &= ~lay_lock_bit;
        if (p & lay_lock_bit) {
            p &= ~lay_lock_bit;
            lay_unlock(1);
        }
    }
    if (p & OCT_BTNS) {                             /* an OCT down while the other is (or both at once): the pair (D-245) */
        if ((panel_held & OCT_BTNS) == OCT_BTNS) {
            oct_used |= (uint8_t)OCT_BTNS;          /* (both OCTs used; MODERN's SAVE and GLO marks kept) */
            pair = !(panel_held >> BTN_HOME & 1u);  /* (HOME held: 3.5MM OUT's hold instead, out_combo) */
        } else
            oct_used &= (uint8_t)~(p & OCT_BTNS);
    }
    if (ctl_modern && (p & ~accent & (1u << BTN_ACC | 1u << BTN_ARP | OCT_BTNS)))
        sr_keys_use();                              /* (keys held in step record + FX, ARP or OCT: their release writes nothing) */
    oct_rel = rel & OCT_BTNS & ~(uint32_t)oct_used;
    if (help_on == HELP_QUICK && !pair && (p & ~(OCT_BTNS | 1u << BTN_HOME | 1u << BTN_SAVE))) {
        help_close();                               /* the quick start: a button other than HOME, SAVE and the OCT pair closes
                                                     * it and then does its job (#582, D-247) */
        oct_rel = 0;                                /* (an OCT let go in the same pass was the card's) */
    }
    {                                               /* MIDI out: every button, raw, before anything uses it. While a card shows
                                                     * only OCT, PLAY and the sheet's HOME (a mirror of the panel runs the same
                                                     * rules), and a release only if its press went out */
        uint32_t id, out = help_on || pair ? OCT_BTNS | 1u << BTN_PLAY | (help_on == HELP_QUICK ? 0u : 1u << BTN_HOME) : ~0u;
        uint32_t po = p & out, ro = help_on || pair ? rel & midi_btn_sent : rel;
        for (id = 0; (po | ro) >> id && id < 14u; id++) {
            if (po >> id & 1u)
                midi_send(0xB0u, BTN_CC[id], 127u);
            if (ro >> id & 1u)
                midi_send(0xB0u, BTN_CC[id], 0u);
        }
        midi_btn_sent = (midi_btn_sent | po) & ~rel;
    }
    if (ctl_modern) {
        hl_press(p);                                /* the held layers (held_ui.c, D-1900, MODERN): a button held alone a moment
                                                     * shows one; another button meanwhile keeps its
                                                     * bar alone; the release closes it, before the button's own job draws */
        hl_release(rel);
        if ((p | rel) & PAGER_BTNS)
            leds_octave();
    } else {
        if (p & (1u << BTN_HOME))                   /* CLASSIC (D-1912): the palette's overview (#1196, pal_ui.c): HOME held alone
                                                     * shows it; the first edge of another button while HOME is held closes it
                                                     * (that combo does its own job), and HOME's release */
            pal_home_down();
        if ((p & ~(1u << BTN_HOME)) && (panel_held >> BTN_HOME & 1u))
            pal_combo();
    }
    if (rel & (1u << BTN_PALETTE))
        pal_home_up();
#ifdef MT_CONTROLS
    if (ctl_modern) {
        if (p)
            mt_stop_turn();
#ifdef FM1_MODERN146
        if (track_up)
#else
        if (rel >> BTN_TRACKS & 1u)
#endif
            mt_finish_turn();
        if (help_on == HELP_TRACK) {
            pager_released();
            panel_release_quiet(rel);
            if (p) {
                tap_use(p, 0);
                mt_answer(p);
            }
            return;
        }
    }
#endif
    if (!ctl_modern) {
        if (p & (1u << BTN_SEQ))                    /* SEQ's sidebar (help_ui.c, D-1489): SEQ held alone a moment shows it; its
                                                     * release closes it, before SEQ's own job draws */
            seq_down_ms = fm1_ms;
        if (rel & (1u << BTN_SEQ))
            seq_side_close();
        rel = out_combo(p, rel);                    /* (MODERN: 3.5MM OUT only in GLO > SOUND > OUTPUT) */
    }
    if (help_on || pair) {                          /* a card shows, or the pair opens the sheet */
        if (ctl_modern) {
            erase_key = -1;
            lfo_mode = 0;
            pager_released();
        }
        help_edges(p, rel, pair);
        return;
    }
    if (sb_on) {                                    /* sandbox mode: the buttons went out as MIDI for the editor's patch; here only
                                                     * the FM-1's own (OCT, HOME, PLAY, GLO) and the menu's. SAVE, REC, SEQ, ENV
                                                     * and SEL: a nudge, from the menu too, where SAVE keeps its job (D-249);
                                                     * the SEQ, environment and SONG pages do not open (D-232) */
        uint32_t own = page == PAGE_MENU ? ~(SB_NUDGE_BTNS & ~(1u << BTN_SAVE)) : SB_OWN_BTNS;
        if (p & SB_NUDGE_BTNS & ~own)
            sb_nudge(p & SB_NUDGE_BTNS & ~own);
        if (ctl_modern && ((rel & ~own) >> BTN_SEQ & 1u))
            seq_held_used = 0;                      /* (MODERN: SEQ's and REC's marks end with their release, also one taken
                                                     * here, as their release rows `fresh` do: the tap rule, D-2041) */
        if (ctl_modern && ((rel & ~own) >> BTN_REC & 1u))
            rec_held_used = 0;
        p &= own;
        rel &= own;
    }
    bind_edges(p & ~accent, (rel & ~(uint32_t)OCT_BTNS) | oct_rel, scanned, clear_cancelled);
#ifdef MT_CONTROLS
    if (key_combo)
        tap_use(key_combo, 1);                      /* a same-scan press's fresh row cleared the key's mark */
#ifdef FM1_MODERN146
    if ((p >> BTN_GLO & 1u) && (oct_used & OU_GLO))
        glo_t0 = 0;                                /* the press cannot restart a hold spent earlier in this scan */
#endif
#endif
    if (ctl_modern && (rel >> BTN_ARP & 1u) && perf_stage)
        perf_end();
    if (p & (1u << BTN_REC)) {                      /* REC's and PLAY's hints (#582, panel_status): timed from the press */
        rec_hinted = 0;
        rec_down_ms = fm1_ms;
    }
    if (p & (1u << BTN_PLAY)) {
        play_hinted = 0;
        play_down_ms = fm1_ms;
    }
}

/* the loop's bookkeeping before the inputs are read: what was just moved, the beat, the overload guard, the toasts
 * ending, the live ticks of modulated rows */
static __attribute__((noinline)) void panel_status(void)   /* (not inlined: off fm1_main's frame, #1452) */
{
    static uint8_t ovl_seen;
    static uint32_t shed_seen;
    sandbox_poll();                                 /* (no LIVE for 5 s: the FM-1 sounds again) */
    if (sb_home_due) {                              /* sandbox mode began: its page, unless the FM-1's own settings show */
        sb_home_due = 0;
        if (sb_on && page != 0u && page != PAGE_MENU)
            page_show(0u);
        if (sb_on && page == PAGE_MENU && trail_n) {   /* (the settings stay; their way back is the sandbox page, not the
                                                     * SEQ, environment or SONG page they were opened from: D-232) */
            trail_n = 1;
            trail[0].page = 0;
            trail[0].lbtn = -1;
            trail[0].lstep = 0;
        }
        sb_mout_due = sb_on && !cfg.midi_out;       /* (MIDI OUT off: the nudge at once) */
    }
    if (sb_mout_due) {                              /* a key in sandbox mode with MIDI OUT off (panel_key), or sandbox mode began */
        sb_mout_due = 0;
        if (sb_on && !cfg.midi_out && !help_on)
            sb_mout_nudge();
    }
    if (pal_poll((panel_held & 0x3FFFu) == 1u << BTN_HOME))   /* the palette (#1196): a key's tap or hold; CLASSIC's overview */
        home_turned = 1;                            /* (the overview opened: HOME's release only closes it) */
    if (pal_refused_due) {                          /* an edit refused while a palette switch waits (ui.c pal_refuse) */
        pal_refused_due = 0;
        if (pal_next != PAL_NONE)
            ui_msg(MSG_PAL_NO_EDIT, NUDGE_MS);
    }
    {                                               /* play once (#632): the transport as the engine starts and stops it (the
                                                     * PLAY LED, the editor's FM-1 tab); the count-in's beats in the bar */
        static int8_t run_seen = -1;
        static uint8_t beat_seen = 0xFFu;
        int run = eng_transport_running(), st = eng_once_state();
        if (run != run_seen) {
            run_seen = (int8_t)run;
            play_auto = 1;
            leds_play();
            play_auto = 0;
            ui_rows();
        }
        if (st == 1 && !help_on && seq_cin != 3u) {   /* (REC's count-in from a stop: seq_cin_poll names its beats) */
            uint32_t b = eng_once_ticks() / eng_beat_ticks();
            if (b != beat_seen && b < eng_bar_ticks() / eng_beat_ticks()) {   /* (the time signature's beats, #1011: 7 at most) */
                char m[] = MSG_COUNT_IN " 1";
                m[sizeof m - 2u] = (char)('1' + b);
                ui_msg(m, 4000);
            }
            beat_seen = (uint8_t)b;
        } else if (beat_seen != 0xFFu) {         /* the count-in is over: playing once, or it ended (PLAY) */
            if (st == 2)
                ui_msg(MSG_PLAY_ONCE, 1500);
            else
                ui_msg_clear();
            beat_seen = 0xFFu;
        }
    }
    if (ctl_modern) {                               /* a button held alone a moment: its held layer (held_ui.c, D-1900) */
        if (perf_stage && help_on)                  /* pal_poll can open SAVE CHANGES? during an ARP hold */
            perf_end();
        (void)hl_poll();
        if (perf_stage == 1u && fm1_ms - tap_t0 >= HL_VIEW_MS)
            perf_stage = 2;
        if (fm1_ms - tap_t0 >= HL_VIEW_MS)          /* (held its layer's moment, shown or not: used, the tap rule, D-2041) */
            tap_use(panel_held, 0);
    } else {                                        /* CLASSIC (D-1912): 1.43's hints and SEQ's sidebar */
        if (!(panel_held >> BTN_PLAY & 1u))             /* (up: no hint until the next press's edge, panel_edges, sets its time;
                                                         * knobs_poll can see a press before buttons_poll takes its edge) */
            play_hinted = 1;
        if (!(panel_held >> BTN_REC & 1u))
            rec_hinted = 1;
        if ((panel_held >> BTN_PLAY & 1u) && !play_turned && !play_hinted && !help_on && !sb_on
            && fm1_ms - play_down_ms >= PLAY_HINT_MS) {   /* PLAY held alone a moment (#582): the tempo, and how it changes */
            int panel = eng_find(T_FM1);
            play_hinted = 1;
            if (panel >= 0 && !eng_clock_is_external()) {
                char m[32], num[8];
                fmt_int(num, (eng_get_param((uint32_t)panel, FM1_P_TEMPO) + 32768) >> 16);
                put(put(put(m, MSG_TEMPO), num), MSG_TURN_PRESET)[0] = 0;   /* (22 characters at most) */
                ui_msg(m, 1500);
            }
        }
        if ((panel_held >> BTN_REC & 1u) && !rec_held_used && !rec_hinted && !help_on && !sb_on && eng_steps_count()
            && !(panel_held >> BTN_SEQ & 1u) && fm1_ms - rec_down_ms >= PLAY_HINT_MS) {   /* REC held alone a moment (#582):
                                                         * which black key arms which track, the armed ones marked
                                                         * (MODERN: each name after its arm mark, no ARM:, D-1979) */
            char m[40], name[TRACK_NAME_MAX + 8], *q = ctl_modern ? m : put(m, "ARM:");
            int t;
            rec_hinted = 1;
            for (t = 0; t < eng_steps_count() && t < 8; t++) {
                uint32_t w;
                seq_name((uint32_t)t, name);
                w = 3u + str_len(name) + (seq_mod_armed(eng_steps_module((uint32_t)t)) ? 1u : 0u);
                if ((uint32_t)(q - m) + w > 26u)   /* (as a nudge: 26 characters, D-249) */
                    break;
                if (q > m || !ctl_modern)
                    *q++ = ' ';
                *q++ = (char)('1' + t);
                *q++ = ' ';
                if (ctl_modern)
                    *q++ = seq_mod_armed(eng_steps_module((uint32_t)t)) ? ARM_ON[0] : ARM_OFF[0];
                q = put(q, name);
                if (!ctl_modern && seq_mod_armed(eng_steps_module((uint32_t)t)))
                    *q++ = '*';
            }
            *q = 0;
            ui_msg(m, 2000);
        }
        seq_side_poll((panel_held & 0x3FFFu) == 1u << BTN_SEQ && !seq_held_used);   /* SEQ held alone a moment (D-1486): its
                                                         * combinations along the right edge (help_ui.c) */
    }
    if (chord_due >= 0) {                           /* a chord button moved (#598): the chord it plays now, or the root alone */
        char m[32], name[24];
        eng_harm_name((uint32_t)chord_due, name);
        chord_due = -1;
        if (!help_on) {
            put_ab0(m, str_len(name) + sizeof MSG_CHORD - 1u > 26u ? "" : MSG_CHORD, name[0] ? name : MSG_CHORD_NONE);   /* (at
                                                     * most 26 characters, D-249: a name too long for CHORD: before it, such
                                                     * as MAJ ADD2 ADD4 ADD9 INV3, shows alone) */
            ui_msg(m, NUDGE_MS);
        }
    }
    if (drum_white_due) {                           /* a key silent on a Drum map (#582): the drums are on black keys 1..k,
                                                     * the rows they reach (D-520) */
        drum_white_due = 0;
        if (!help_on && (!drum_white_ms || fm1_ms - drum_white_ms >= DRUM_WHITE_MS)) {
            uint8_t rm[ENG_DRUM_LIST], rr[ENG_DRUM_LIST];
            uint32_t n = drum_rows_now(rm, rr), k = n - drum_bank_in(n) * ENG_DRUM_ROWS;
            char m[28];
            drum_white_ms = fm1_ms | 1u;
            fmt_int(put(m, MSG_DRUMS_BLACK_KEYS), (int32_t)(k < DRUM_KEYS ? k : DRUM_KEYS));
            ui_msg(m, NUDGE_MS);
        }
    }
    if (knob_touched || button_touched) {           /* what was just moved, in the bar for a second */
        char m[40], name[16], num[12], *q = m;
        (void)num;
        int sc = 0;                                 /* a kit's SC OUT on ARP: SIDECHAIN OUT ON / OFF on any page, as only
                                                     * its LED told before (owner ruling G, #1511); ON names where its
                                                     * messages go: USB, BT MIDI, FM-1 LINK, or NOT CONNECTED (D-1464) */
        if (!knob_touched) {
            uint32_t b = button_touched - 1u, k;
            const uint8_t *t;
            uint32_t n = eng_button_targets(b, &t);
            for (k = 0; k < n && eng_type(t[k]) == T_NOUT; k++)
                ;
            if ((sc = n && k == n))
                put0(name, MSG_SIDECHAIN_OUT);
            else if (!m1_panel_label(b, name))
                put0(name, PANEL_BTN_NAME[b]);
            q = put(q, name);
            q = put(q, panel_lights() >> b & 1u ? MSG_ON : MSG_OFF);
            if (sc && panel_lights() >> b & 1u) {   /* and where its messages go now (D-1464): what is connected */
                uint32_t d = midi_out_dests();
                q = put(q, MSG_SENDS_TO);
                if (d & MIDI_OUT_USB)
                    q = put(q, MSG_TO_USB);
                if (d & (MIDI_OUT_BT | MIDI_OUT_LINK))
                    q = put_ab(q, d & MIDI_OUT_USB ? MSG_TO_AND : "", d & MIDI_OUT_LINK ? MSG_TO_LINK : MSG_TO_BT);
                if (!d)
                    q = put(q, MSG_TO_NONE);
            }
        }
        *q = 0;
        if (((page == 0 && !ctl_modern) || sc) && !knob_touched)   /* (MODERN: the button's light; SC OUT names where, D-1976) */
            ui_msg(m, 1000);
        knob_touched = button_touched = 0;
    }
    {                                               /* the beat on the player screen while the transport runs */
        static uint32_t beat_seen;
        uint32_t beat = eng_transport_running() ? eng_ticks() / 6u : 0u;
        if (beat != beat_seen && page == 0) {
            beat_seen = beat;
            ui_rows();
        }
    }
    if (eng_limiter_muted() != (eng_overload == 2u)) {   /* the ear guard muted the patch (engine.c ear_guard, D-1128): the engine
                                                     * stops as after an overload, TOO LOUD on the top bar, until a patch loads;
                                                     * LIMITER OFF lets it play again */
        if (eng_limiter_muted()) {
            eng_run = 0;
            eng_overload = 2;
        } else if (eng_overload == 2u) {
            eng_overload = 0;
            eng_resume();
        }
    }
    if (eng_overload != ovl_seen) {                 /* audio.c's overload guard: muted, or a part fewer */
        ovl_seen = eng_overload;
        shed_seen = eng_shed_count;               /* don't cover the mute with an earlier voice drop */
        header_draw();
    } else if (eng_shed_count != shed_seen) {
        shed_seen = eng_shed_count;
        if (shed_seen && !eng_overload)
            ui_msg("OVERLOAD: A PART LESS", 1500);
    }
    if (dev_like() && pages_expired())            /* PRESET's toast ended: the page comes back */
        ui_rows();
    {                                               /* the live ticks of modulated rows, ten times a second */
        static uint32_t tick_ms;
        if (dev_like() && !ui_dirty && fm1_ms - tick_ms >= 100u) {
            tick_ms = fm1_ms;
            pages_ticks();
        }
    }
}

/* knobs_poll or keys_yield can see a new press after buttons_poll. Don't time that hold against the previous
 * press's clock. keys_poll reads the live buttons again, so a simultaneous key still uses its modifier (#179). */
static void panel_scan_status(uint32_t pending)
{
    if (ctl_modern)
        panel_held &= ~pending;
    panel_status();
}

/* the whole screen again, every pixel (fm1live.c: Big Screen's new viewer, or rows it could not send): cleared now, and
 * the header, the page, the footer's battery and a card on show drawn whole at the next panel_draw */
static void panel_repaint(void)
{
    lcd_fill(0, 0, 240, 240, C_BG);
    ui_full = 1;
    batt_drawn = BATT_NONE;
    if (help_on)
        help_due = 2;
    if (ctl_modern) {
        hl_due = hl_side;
        pal_due = pal_view;
    } else
        seq_side_due = seq_side;
}

/* the keys while a redraw runs (#230): a full page is ~0.15 s of LCD transfers, and a note waited for all of it. main.c
 * (the tests) set panel_yield: the key edges latched so far, through panel_key_queue quick. panel_draw hands it to the LCD
 * (lcd_yield: lcd.c calls it while a transfer runs) for its own time only, so a key is never taken in the middle of
 * the loop's other work. Not again from inside itself; a header_draw asked for meanwhile waits for the redraw's end. */
static void (*panel_yield)(void);
static void panel_draw_yield(void)
{
    lcd_yield = 0;
    ui_yielding = 1;
    panel_yield();
    ui_yielding = 0;
    lcd_yield = panel_draw_yield;
}

static void panel_draw_now(void);
/* the loop's drawing after the inputs: the message ends, the page is redrawn when something changed */
static __attribute__((noinline)) void panel_draw(void)   /* (not inlined: off fm1_main's frame, #1452) */
{
    lcd_yield = panel_yield ? panel_draw_yield : 0;
    panel_draw_now();
    lcd_yield = 0;
    if (ui_header_due) {                            /* a key's header_draw while the redraw ran */
        ui_header_due = 0;
        header_draw();
    }
    batt_draw();                                    /* the battery's cell, LOW BATTERY, its menu row (menu.c) */
}
/* Sample after knobs_poll, while pg_row_dirty still records this turn. A hit holds for a second;
 * repeated hits earn one explanation, not a redraw per audio block. */
static void mix_clip_poll(void)
{
    static uint32_t seen, since, last;
    uint32_t serial = mix_clip_serial, now = fm1_ms;
    uint8_t phase = now - last >= 1000u ? CLIP_CLEAR : clip_phase;
    if (serial != seen) {
        seen = serial;
        last = now;
        if (!phase) {
            since = now;
            phase = CLIP_HIT;
        } else if (!page && phase == CLIP_HIT && now - since >= 500u) {
            since = now;
            phase = CLIP_ADVICE;
        }
    }
    if (phase == CLIP_ADVICE && (pg_row_dirty || now - since >= 1500u))
        phase = CLIP_ADJUST;
    if (eng_overload || load_err || sb_on)
        phase = CLIP_CLEAR;
    if (clip_phase != phase) {
        clip_phase = phase;
        if (!page)
            ui_rows();
    }
}

static uint8_t fill_lit;                            /* MODERN: FX's light shows a fill (ui.c panel_lights) */
static uint32_t msg_sig;                            /* MODERN: the header under the message on show (head_sig, D-2042) */
static void panel_draw_now(void)
{
    int win;
    if (ctl_modern)
        mix_clip_poll();
    if (ctl_modern && (seq_fill != 0) != fill_lit) {   /* (a fill begun or ended: FX's light follows) */
        fill_lit ^= 1u;
        leds_panel();
    }
    if (hl_b == HL_NONE && hs_want())               /* (MODERN: a step taken in hand this pass: its bar opens before the page
                                                     * draws, so the frame shows it and not the grid's hint under it) */
        (void)hl_poll();
    panel_patch_follow();
    pal_follow();                                   /* the palette's overview (pal_ui.c) and its NEXT: bar, as the card */
    if (ctl_modern && perf_stage >= 2u) {
        if (perf_stage == 2u || hl_due || lcd_ovl != OVL_HELD)
            perf_draw();
    } else if (hl_due)
        hl_draw();                                  /* a held layer's key side and bar (held_ui.c, D-1901) */
    if (seq_side_due)
        seq_side_draw();                            /* SEQ's sidebar (help_ui.c, D-1489, CLASSIC) */
    seq_lock_follow();                              /* the SEQ page's lock view: on or off as the held step asks (#1213) */
    help_follow();                                  /* a card first (help_ui.c), then the page: under it, a dim frame */
#ifdef MT_CONTROLS
    if (help_due && help_on == HELP_TRACK)
        mt_question_draw();
#endif
    if (help_due)
        help_draw();
    if (ctl_modern && msg_until && !help_on) {   /* a message ends when the header it covers
                                                     * changes: the header as the page shows it, taken at the first draw
                                                     * after the message, so the gesture's own change stays under it (D-2042) */
        uint32_t s = head_sig();
        if (msg_sig_due)
            msg_sig = s;
        else if (s != msg_sig)
            msg_until = fm1_ms;
        msg_sig_due = 0;
    }
    if (msg_until && fm1_ms >= msg_until) {
        if (msg_then) {                             /* (a message that follows it: main.c's FACTORY SOUNDS MISSING, #915) */
            ui_msg(msg_then, msg_then_ms);
            msg_then = 0;
        } else
            ui_msg_clear();
    }
    win = lcd_win_due && !ui_full && !booting;     /* (a whole redraw due: that instead) */
    if (ui_full) {                                  /* (a message still on show, such as the boot's, stays) */
        uint32_t left = msg_until && fm1_ms < msg_until ? msg_until - fm1_ms : 0u;
        ui_full = 0;
        ui_dirty = 0;
        screen_idle();
        leds_octave();                              /* (a kit's drum bank on the OCT lights follows the page, D-1495) */
        if (left)
            ui_msg(msg_text, left);
    }
    fx_head_follow();                               /* an effect's on/off in its page's header (#1323) */
    if (ui_dirty) {
        int full = ui_dirty > 1;
        ui_dirty = 0;
        view_draw(full);
        leds_octave();                              /* (the bank, the page, the focus or the patch may have changed) */
    }
    if (lcd_win_due) {                              /* a held layer's side went or shrank (held_ui.c hl_set, D-1972): the
                                                     * page where it was, alone, after the page's own changes: the window
                                                     * draws the page's lines as drawn, so one changed this pass, drawn
                                                     * through it first, stayed old outside it */
        if (win) {
            lcd_win = 1;
            view_draw(1);
            lcd_win = 0;
        }
        lcd_win_due = 0;
        lcd_win_kx = 240u;
        lcd_win_ky1 = OVL_SY0;
        lcd_win_by = 240u;
    }
    if (ctl_modern && !help_on)
        toast_over();                               /* (PRESET's toast over STEPS and SONG, after their draw, D-1934) */
    if (pl_short) {
        pl_short = 0;
        ui_msg("PATTERN PARTLY LOADED", 3000);
    }
    if (msg_wt_sine) {                              /* (after the load's redraw, so the bar keeps it: D-1475) */
        msg_wt_sine = 0;
        ui_msg(MSG_WT_SINE, 3000);
    }
}

/* The FM-1 tab's copy of the panel logic put back in line with the FM-1 it follows (#549): g is the FM-1's GUIDE_NOW
 * (help_ui.c guide_state). Only what differs is set, and quietly: no control's edge is played and nothing is told (the
 * copy never drives the FM-1 or the editor, D-457). The buttons held are taken as they are (one the copy held and the
 * FM-1 does not: let go without its release's job); the page, the device page in focus, the SEQ page's track and the
 * menu's tab; step record and its cursor; the controls sheet, its tab and first row; the keys' octave. REC's recording
 * and the transport follow the editor's (D-457), the quick start is the FM-1's own (after power-on). Only in the builds
 * that follow an FM-1 (PANEL_ALIGN: the FM-1 tab's copy, the host tests) */
#ifdef PANEL_ALIGN
static void panel_align(const uint8_t *g)
{
    uint32_t held = ((uint32_t)g[7] | (uint32_t)g[8] << 8) & 0x3FFFu, off = panel_held & ~held, on = held & ~panel_held;
    uint32_t want = g[1];
    int sr = (g[2] & 1u) != 0, sheet = (g[2] & 16u) != 0;
    if ((held & ~panel_held) >> BTN_SEL & 1u)
        sel_down_ms = fm1_ms;                       /* (as its press: a key since is the pen) */
    if (!ctl_modern && (on >> BTN_HOME & 1u))
        pal_home_down();                            /* (as its press: CLASSIC's palette overview may show) */
    if (!ctl_modern && (on >> BTN_SEQ & 1u))
        seq_down_ms = fm1_ms;                       /* (as its press: SEQ's sidebar may show) */
    panel_held = (panel_held & ~0x3FFFu) | held;
    if (ctl_modern) {
        hl_press(on);                               /* (as its press: its held layer may show) */
#if defined(MT_CONTROLS) && !defined(MT_EDITOR_ONLY)
        le.k = 0;                                   /* (a copy applies nothing) */
#endif
        hl_release(off);
    }
    if (off >> BTN_SEQ & 1u)
        seq_held_used = 0;
    if (off >> BTN_REC & 1u)
        rec_held_used = 0;
    if (off & OCT_BTNS)
        oct_used &= (uint8_t)~(off & OCT_BTNS);
#ifdef MT_CONTROLS
    if (off >> BTN_TRACKS & 1u)
        mt_forget();
#endif
    if (off >> BTN_PALETTE & 1u)
        pal_home_up();                              /* (the palette's overview goes, a palette key's hold is no longer timed) */
    if (sr_on && !sr)                               /* (before the page: step record ends with it) */
        sr_stop();
    if (want == PAGE_SEQ && g[5] != seq_trk)
        seq_select(g[5]);
    if (want == 0u && (g[3] != pg_cur_dev || g[4] != pg_cur_page) && pages_focus(g[3], g[4]))
        ui_dirty = 2;
    for (uint32_t k = 0; want == PAGE_MENU && k < MP_COUNT; k++)
        if (MENU_PG_WIRE[k] == g[15] && k != menu_pg) {
            menu_pg = (uint8_t)k;                   /* (the menu's page, #1861: byte 15; the editor fills it from an older
                                                     * FM-1's byte 6, protocol.ts parseGuideNow) */
            ui_dirty = 2;
        }
    if (want != page) {
        if (want == PAGE_SONG)
            song_prep();
        else if (want == PAGE_ENV && !ctl_modern)
            env_open();
        if (want != 0u)
            trail_push();
        page_show(want);
    }
    if ((g[9] | (uint32_t)g[10] << 8) & ((1u << HC_ROLL_PREVIEW) | (1u << HC_ROLL_SILENT))) {
        int preview = !((g[9] | (uint32_t)g[10] << 8) & (1u << HC_ROLL_SILENT));
        if (sr_preview != preview)
            sr_preview_toggle();
    }
    if (sr && page == PAGE_SEQ && (!sr_on || sr_k != g[13]))
        sr_start(g[13], -1);
    if (sheet && help_on != HELP_SHEET)
        help_open(HELP_SHEET);
    else if (!sheet && help_on == HELP_SHEET)
        help_close();
    if (help_on == HELP_SHEET && (help_tab != ((g[2] & 64u) != 0) || help_top != g[11])) {
        help_tab = (uint8_t)((g[2] & 64u) != 0);
        help_top = g[11];
        help_due = 1;
    }
    if (octave != (int8_t)g[12]) {
        octave = (int8_t)g[12];
        leds_octave();
    }
    ui_dirty = 2;
}
#endif
