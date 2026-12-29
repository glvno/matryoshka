/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* MODERN, included by panel.c. The held key belongs to the gesture through its release,
 * even if the track button is let go first or the change replaces the whole patch. */
#define HELP_TRACK 4u
static uint32_t mt_keys_taken, mt_clear_at;
/* Keys are scanned before button edges. PLAY and SEQ are above bit 7. */
#ifdef FM1_MODERN146
static uint16_t mt_frame_used;
#else
static uint8_t mt_frame_used;
#endif
static int8_t mt_request = -1, mt_delete_key, mt_turn_key = -1;

static int mt_focus_key(void)
{
    int t = mt_current();
    return t < 0 ? -1 : mt_key_of((uint32_t)t);
}

static void mt_stop_turn(void)
{
    if (mt_turn_key >= 0) {
        mt_turn_key = -1;
        mt_cancel();
    }
}

static void mt_cancel_clear(void)
{
    if (mt_clear_at && msg_until && ((msg_until - 3000u) | 1u) == mt_clear_at)
        msg_until = fm1_ms;
    mt_clear_at = 0;
}

static void mt_forget(void)
{
    mt_stop_turn();
    mt_cancel_clear();
    mt_request = -1;
    if (help_on == HELP_TRACK)
        help_close();
}

static int mt_recording_now(void)
{
    return seq_rec || song_rec || sr_on || hc_taking();
}

/* A key scan never draws, nor may it rebuild the patch inside an LCD yield. Drain the
 * request once the latched edges and the current keyboard scan have both arrived. */
static void mt_drain_key(void)
{
    int key = mt_request;
    if (key < 0)
        return;
    mt_request = -1;
    mt_stop_turn();
    if (mt_recording_now())
        ui_msg(sr_on ? MSG_END_STEP_M : "END TAKE FIRST", 1200);
    else if (!pal_refuse())
        mt_choose(key);
}

static void mt_instrument_turn(int32_t delta)
{
    int key = mt_focus_key();
    if (mt_turn_key != key)
        mt_stop_turn();
    if (learn_live()) {
        mt_stop_turn();
        ui_msg("HOME: END MIDI LEARN", 1500);
    } else if (mt_recording_now() || eng_transport_running()) {
        mt_stop_turn();
        ui_msg("STOP BEFORE SWAPPING", 1200);
    } else if (key < 0)
        ui_msg(MSG_TRACK_BTN " + BLACK: ADD TRACK", 1200);
    else {
        mt_turn_key = (int8_t)key;
        mt_turn(delta);
    }
}

static void mt_finish_turn(void)
{
    if (mt_turn_key < 0)
        return;
    if (help_on || sb_on || learn_live() || pal_refuse() || mt_recording_now() || eng_transport_running() || mt_focus_key() != mt_turn_key)
        mt_stop_turn();
    else {
        /* Reloading the graph resets the patch UI. We are still editing the same
         * Steps track, but a lock page from the old instrument is no longer valid. */
        uint32_t gen = pages_gen();
        uint8_t cursor = sr_k, key = seq_held_key;
        int held = seq_held;
        mt_turn_key = -1;
        mt_commit();
        if (page == PAGE_SEQ && gen != pages_gen()) {
            sr_k = cursor;
            seq_clamp();
            if (held >= 0 && held < seq_len(seq_module())) {
                seq_held = (int8_t)held;
                seq_held_key = key;
                seq_held_turned = 1;
                seq_lpg = 0;
            }
        }
    }
}

/* Retain the device's own PRESET when there is no track instrument and retain SONG,
 * pattern browser, held step and modified turns. A live take must not change tracks. */
static int mt_panel_tone(int32_t delta)
{
    if (!ctl_modern || panel_held || sb_on || page == PAGE_SONG || seq_br_at || (page == PAGE_SEQ && seq_held >= 0))
        return 0;
    if (mt_recording_now()) {
        ui_msg(sr_on ? MSG_END_STEP_M : "END TAKE FIRST", 1200);
        return 1;
    }
    int d = mt_tone_device();
    if (d < 0 && mt_current() >= 0) {
        ui_msg(MSG_INSTRUMENT_M, 1500);
        return 1;
    }
    int result = mt_tone_step((uint32_t)d, delta);
    if (result > 0)
        ui_rows();
    return result >= 0;
}

static void mt_question(int clear)
{
    mt_stop_turn();
    if (mt_recording_now() || eng_transport_running()) {
        mt_clear_at = 0;
        ui_msg(clear ? "STOP BEFORE CLEAR" : "STOP BEFORE DELETE", 1200);
        return;
    }
    if (clear && (!mt_clear_at || fm1_ms - (mt_clear_at & ~1u) >= 3000u)) {
        mt_clear_at = fm1_ms | 1u;
        ui_msg("REC AGAIN: CLEAR MUSIC?", 3000);
        return;
    }
    mt_cancel_clear();
    mt_delete_key = clear ? -1 : (int8_t)mt_focus_key();
    if (!clear && mt_delete_key < 0) {
        ui_msg("NO TRACK SELECTED", 1200);
        return;
    }
    hl_close();
    help_open(HELP_TRACK);
}

static void mt_answer(uint32_t p)
{
    if (p & (1u << BTN_HOME)) {
        help_close();
        return;
    }
    if (p != (1u << BTN_SEL) || (panel_held & 0x3FFFu) != (1u << BTN_SEL))
        return;
    help_close();
    if (sb_on || pal_refuse() || mt_recording_now() || eng_transport_running())
        return;
    if (mt_delete_key < 0)
        mt_clear();
    else if (mt_focus_key() == mt_delete_key)
        mt_delete(mt_delete_key);
}

static void mt_question_draw(void)
{
    int clear = mt_delete_key < 0;
    char where[40];
    if (clear)
        put0(where, "ALL TRACKS");
    else {
        char *p = put(put_int(put(where, "TRACK "), mt_delete_key + 1), "  ");
        const char *name = mt_label(mt_delete_key);
        if (name)
            caps(p, name, str_len(name), 26);
        else
            *p = 0;
        fit(where, &FONT_S, HC_IW - 8u);
    }
    help_due = 0;
    lcd_ovl_self = 1;
    help_ground();
    lcd_fill(HC_IX, HC_M + 2u, HC_IW, 20, P_SKY);
    text_bc(&FONT_M, HC_IX, HC_M + 3u, clear ? "CLEAR MUSIC?" : "DELETE TRACK?", P_NIGHT, P_SKY, HC_IW, TA_CENTER);
    text_bc(&FONT_S, HC_IX, HC_M + 32u, where, P_INK, P_PANEL, HC_IW, TA_CENTER);
    text_bc(&FONT_S, HC_IX, HC_M + 52u, clear ? "Clear all patterns and songs." : "Erase its sound and music.", P_INK, P_PANEL, HC_IW, TA_CENTER);
    text_bc(&FONT_S, HC_IX, HC_M + 68u, clear ? "Keep instruments and mix." : "Other tracks stay in place.", P_INK, P_PANEL, HC_IW, TA_CENTER);
    help_row(HC_X0 + 40u, HC_M + 108u, clear ? "k:SEL~Clear" : "k:SEL~Delete", HC_X0 + 96u, 1);
    help_row(HC_X0 + 40u, HC_M + 132u, "k:HOME~" MSG_ASK_CANCEL, HC_X0 + 96u, 1);
    text_bc(&FONT_S, HC_IX, HC_M + 182u, "RELEASE BUTTONS FIRST", P_DIM, P_PANEL, HC_IW, TA_CENTER);
    lcd_ovl_self = 0;
}
