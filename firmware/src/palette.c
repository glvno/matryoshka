/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 glvno */
/* The palette on the device (#1196): switching to an entry at the next bar line, saving the running sound to a
 * position, and the link's PALETTE command. Included by main.c after preset_load and m1_store; the record is
 * pal_store.h's, the fade at the bar audio.c's (pal_fade.h), the presets written into the slot's bytes pages_ui.c's
 * (pal_presets_into; the tempo: pal_tempo_of, pal_tempo_into), the overview and the gestures pal_ui.c's and panel.c's.
 *
 * A switch is prepared in bank_buf before the bar line, while the old sound plays: the slot, the entry's presets
 * written into its bytes, its tempo (v2) into Main's TEMPO row and its pattern selected (the song off). The audio
 * interrupt fades the old sound out so that it ends on the bar's sample and stops the engine there; pal_switch_poll then
 * loads the prepared patch (the gap is eng_load's time) and the new sound fades in over one half. Stopped, it switches
 * at once after a 5 ms fade.
 *
 * A scene (#1481, D-1800) of the patch playing loads no patch: its devices' presets are resolved when it is asked for
 * (pages_ui.c pal_scene_resolve), and on the bar line (or at once) the main loop loads them into the running patch in one
 * pass (pal_scene_load: no fade, no gap, the pattern and the song go on). A scene of another patch is a switch. */
#include "pal_store.h"

#define PAL_LEAD_SAMPLES (20u * ENG_SR / 1000u)  /* a bar line at least this far ahead (the fade plus margin) */
#define PAL_LINK_LEAD_SAMPLES (150u * ENG_SR / 1000u)   /* ... while leading FM-1 LINK: the other FM-1 hears of it in time */
#define PAL_DRAW_HOLD 2646u                      /* the redraw waits while the stop is due within 60 ms */
#define PAL_SC_HALF 128u                         /* a scene loads once its bar line is within the next audio half */

static uint32_t pal_buf_len;                     /* the prepared patch in bank_buf: its length, slot and name */
static uint8_t pal_buf_slot;
#ifdef M1_INSTRUMENTS
static unsigned pal_buf_seq;
static int pal_buf_project;
#endif
static char pal_buf_name[M1_NAME + 1];
static char pal_live_name[PAL_NAME + 1];         /* PALETTE NAME: the editor's name for the patch it sent under Live */
static uint8_t pal_defer, pal_now_due;           /* a link command answers first: PALETTE_NOW after its ACK */

static int32_t pal_last_rt = -1;                 /* the last switch: the run tick at its load (-1: stopped), the bar's */
static uint32_t pal_last_bar, pal_switches;      /* ticks then, switches since power-on (DIAG page 202) */

/* a scene waiting to load in place (#1481): pal_next is it while pal_sc is 1; its bar line's run tick (-1 at once), its
 * resolved devices (their binary index and list entry, pages_ui.c pal_scene_resolve), how many it names, how many of
 * them wait staged in bank_buf (pal_stage_area, #1816), and the preset store's counts when it was resolved (a preset
 * stored or deleted meanwhile calls it off) */
static uint8_t pal_sc ENG_POOL, pal_sc_n ENG_POOL, pal_sc_all ENG_POOL, pal_sc_ns ENG_POOL;
static int32_t pal_sc_bar ENG_POOL;
static uint32_t pal_sc_sig ENG_POOL;
static uint8_t pal_sc_bin[PAL_DEVS] ENG_POOL;
static uint16_t pal_sc_ent[PAL_DEVS] ENG_POOL;
static uint32_t pal_sc_dg[5] ENG_POOL;           /* the last scene's DIAG 202 words 3..7 (pal_diag) */
static uint8_t *pal_stage_area(void);            /* main.c: bank_buf for a waiting scene's staged presets, 0 while held */
#define PAL_STAGE_CAP (M1_PATCH_MAX - ENG_GLIDE_BYTES)   /* (past the glide area the scene's own load glides in) */
/* a switch FM-1 LINK's leader asked for (pal_link_in, D-1861): its bar line's run tick + 1, -1 at once, 0 none */
static int32_t pal_link_bar ENG_POOL;
/* the bar line a switch or scene asked for now lands on: the first far enough ahead (further while this FM-1 leads FM-1
 * LINK), or the leader's when that is later; -1 at once (stopped) */
static int32_t pal_bar_ahead(void)
{
    int32_t b;
    if (!eng_run || pal_link_bar < 0)
        return -1;
    b = eng_next_bar(lk_leads() ? PAL_LINK_LEAD_SAMPLES : PAL_LEAD_SAMPLES);
    return b >= 0 && pal_link_bar - 1 > b ? pal_link_bar - 1 : b;
}

/* DIAG page 202 (main.c m1_diag): the last switch's run tick at the load (a bar line's when it waited for one), the bar's
 * ticks then, the switches since power-on; then the scenes loaded in place since power-on, the last one's bar line (its
 * run tick, -1 at once), the samples from the next audio half's start to it when its pass began, the microseconds from
 * the pass's start until every device's values were in the engine (the scene heard), and the audio halves rendered in
 * that time | its devices loaded << 8 | left out << 16 | the audio halves rendered during the whole pass (the running
 * binary and the names after the engine) << 24: eight u32 LE (tools/m1_link.py, the scenarios check a switch lands on a
 * bar and a scene within a half of it) */
static uint32_t pal_diag(uint8_t *out)
{
    uint32_t w[8] = { (uint32_t)pal_last_rt, pal_last_bar, pal_switches, pal_sc_dg[0], pal_sc_dg[1], pal_sc_dg[2], pal_sc_dg[3],
                      pal_sc_dg[4] }, i;
    for (i = 0; i < 32u; i++)
        out[i] = (uint8_t)(w[i / 4u] >> (8u * (i % 4u)));
    return 32;
}
static int pal_slot_name(uint32_t slot, char *name, uint32_t *len)
{
    sl_hdr_t h;
    uint32_t i;
    if (!slot_used(slot) || sl_head(slot, &h, 0))
        return -1;
    for (i = 0; i < PAL_NAME; i++)
        name[i] = h.name[i];
    name[PAL_NAME] = 0;
    *len = h.len;
    return 0;
}
/* palette.h: the entry's device presets' names joined with " + " (N1), read from the record (pal_capture writes them in
 * page order); a name that would pass PAL_PJOIN characters is left out with those after it. A scene: its name */
static uint32_t pal_preset(uint32_t pos, char *out)
{
    uint8_t e[PAL_ENTRY_MAX];
    uint32_t at, n = 0, w = 0, i, k, nl, ndev = 0, mk = 0;
    if (pos < PAL_N && pal_ix[pos].state != PAL_EMPTY && !pal_at(pos, &at, &n) && n >= PAL_FIXED + 11u && n <= PAL_ENTRY_MAX
        && !st_read(at + 2u, e, n))
        ndev = e[PAL_FIXED - 1u];
    if (ndev && (pal_ix[pos].rsv & PAL_IX_SCENE) && pal_devs_end(e, n, &mk) && mk)
        ndev = 1;                                /* (the marker's name alone) */
    for (at = mk ? mk : PAL_FIXED, k = 0; k < ndev && at + 10u <= n; k++, at += 10u + nl) {
        nl = e[at + 9u];
        if (!nl || nl > PAL_PNAME || at + 10u + nl > n || w + (w ? 3u : 0u) + nl > PAL_PJOIN)
            break;
        if (w) {
            out[w++] = ' ';
            out[w++] = '+';
            out[w++] = ' ';
        }
        for (i = 0; i < nl; i++)
            out[w++] = e[at + 10u + i] >= 32u && e[at + 10u + i] < 127u ? (char)e[at + 10u + i] : ' ';
    }
    out[w] = 0;
    return w;
}
/* palette.h: position pos is a scene of the patch playing: the slot playing holds its patch, or the editor's patch under
 * Live came under its name (PALETTE NAME); an edited patch counts */
static int pal_here(uint32_t pos)
{
    const pal_ix_t *x = &pal_ix[pos < PAL_N ? pos : 0u];
    return pos < PAL_N && (x->rsv & PAL_IX_SCENE) && x->state == PAL_OK
        && (cur_from_editor ? pal_name_eq(pal_live_name, x->name) : cur_preset == x->slot);
}

/* PALETTE_NOW: after the original 6 + 8 x 27 bytes, an optional position mask
 * so the FM-1 tab can name multitrack sounds even without a copy of the slot. */
static uint32_t pal_now_payload(uint8_t *p)
{
    uint32_t i, k, w = 6, multi = 0;
    uint16_t seq = pal_side == PAL_NONE ? 0u : pal_seq;
    p[0] = 1;
    p[1] = pal_cur;
    p[2] = pal_next;
    p[3] = (uint8_t)(m1_edited != 0);
    p[4] = (uint8_t)seq;
    p[5] = (uint8_t)(seq >> 8);
    for (i = 0; i < PAL_N; i++) {
        const pal_ix_t *x = &pal_ix[i];
        if (x->rsv & PAL_IX_MULTI)
            multi |= 1u << i;
        p[w++] = x->state;
        p[w++] = x->slot;
        p[w++] = x->pattern;
        p[w++] = (uint8_t)x->hash;
        p[w++] = (uint8_t)(x->hash >> 8);
        p[w++] = (uint8_t)x->len;
        p[w++] = (uint8_t)(x->len >> 8);
        for (k = 0; k < PAL_NAME; k++)
            p[w++] = (uint8_t)x->name[k];
    }
    if (multi)
        p[w++] = (uint8_t)multi;
    return w;
}
/* PALETTE_NOW, once the editor asked since its HELLO (an older editor never gets it unasked) */
static void pal_now_send(void)
{
    uint8_t p[7u + PAL_N * 27u];
    pal_now_due = 0;
    if (m1_pal_asked)
        m1_reply_long(R_PALETTE_NOW, p, pal_now_payload(p));
}
/* the palette's state changed: the overview, the bar and the editor */
static void pal_changed(void)
{
    pal_ui_changed();
    if (pal_defer)
        pal_now_due = 1;
    else
        pal_now_send();
}
/* the bank changed (SLOT, SLOT_ERASE, SAVE, factory placement): the MISSING states again */
static void pal_bank_changed(void)
{
    if (pal_check())
        pal_changed();
}

/* a waiting switch dropped: the old sound comes back up (it was never unloaded); a waiting scene armed no fade */
static int pal_unwait(void)
{
    if (pal_next == PAL_NONE)
        return 0;
    if (!pal_sc)
        pal_fade_cancel();
    pal_sc = 0;
    pal_next = PAL_NONE;
    return 1;
}
/* another patch change (program change, PRESET, an editor upload, FACTORY RESET): bank_buf is theirs now, and no entry
 * plays */
static void pal_cancel(void)
{
    int ch = pal_unwait();
    if (pal_cur != PAL_NONE) {
        pal_cur = PAL_NONE;
        ch = 1;
    }
    if (ch)
        pal_changed();
}

/* the patterns section's selected pattern and the song (format 48): the entry's pattern, no song. A binary without the
 * section plays pattern 1 (pattern 0-based 0) */
static void pal_pattern_into(uint8_t *p, uint32_t len, uint32_t pattern)
{
    uint32_t at;
    if (len < 8u || p[1] < 48u || !(p[7] & ENG_FLAG_PATTERNS) || !(at = eng_section_at(p, len, ENG_SEC_PATTERNS)) ||
        at + 2u > len || pattern >= ENG_PATTERNS)
        return;
    p[at] = (uint8_t)pattern;
    p[at + 1u] = 0;
}

/* position pos into bank_buf, ready to load: its presets, its pattern and its tempo (v2, Q11a: Main's TEMPO row, the
 * patch's own; under TEMPO GLOBAL the global one still plays, D-907). A scene's devices up to its marker. 0, else -1
 * (empty, or the slot no longer holds the entry's name) */
static __attribute__((noinline)) int pal_prepare(uint32_t pos)   /* (not inlined: its entry off pal_scene_request's chain) */
{
    uint8_t e[PAL_ENTRY_MAX];
    uint32_t n = pal_entry(pos, e), len = 0, mk, end = pal_devs_end(e, n, &mk);
    int32_t tempo = pal_entry_tempo(e, n);
    char name[M1_NAME + 1];
    bank_claim();                                /* (a preset load's glides in it end first: main.c, #1545) */
#ifndef M1_INSTRUMENTS
    if (!end || sl_read(e[0], bank_buf, &len, name) || !pal_name_eq(name, (const char *)e + 2))
        return -1;
#else
    if (!end || bank_unpack(e[0], name, &len, &pal_buf_seq, &pal_buf_project)
        || !pal_name_eq(name, (const char *)e + 2)) {
        /* The attempted decode could have overwritten the previous staging buffer. */
        if (pal_unwait()) pal_changed();
        return -1;
    }
    if (!pal_buf_project)
#endif
        (void)fs_slot_presets(bank_buf, &len, name, sl_buf);   /* (a factory slot: the user presets SAVE kept there, D-1693) */
    (void)pal_presets_into(bank_buf, &len, M1_PATCH_MAX, e + PAL_FIXED - 1u, (mk ? mk : end) - (PAL_FIXED - 1u));
    pal_pattern_into(bank_buf, len, e[1]);
    if (tempo)
        pal_tempo_into(bank_buf, &len, M1_PATCH_MAX, tempo);
    pal_buf_len = len;
    pal_buf_slot = e[0];
    put0(pal_buf_name, name);
    return 0;
}

/* the bar after a scene (#1481, D-1470): SCENE 3: DROP; SCENE 3: 2 LEFT OUT (devices whose preset did not load, left as
 * they were); SCENE 3: NOTHING FITS (nothing changed) */
static void pal_scene_msg(uint32_t pos, uint32_t got, uint32_t left)
{
    char m[9u + PAL_PJOIN + 1u], *p;
    uint32_t n, i;
    p = put(put_int(put(m, MSG_SCENE), (int32_t)pos + 1), ": ");
    if (!got)
        p = put(p, MSG_SCENE_NONE);
    else if (left) {
        p = put(put_int(p, (int32_t)left), MSG_SCENE_LEFT);
    } else
        for (n = pal_preset(pos, p), i = 0; i < n; i++, p++)
            if (*p >= 'a' && *p <= 'z')
                *p = (char)(*p - 32);
    *p = 0;
    ui_msg(m, NUDGE_MS);
}

/* a scene of the patch playing asked for (pal_request): its devices resolved now (pages_ui.c pal_scene_resolve) and
 * staged in bank_buf (pal_stage_area: their presets decoded, so the bar line decodes nothing, #1816), then it waits for
 * its bar line (a waiting scene's, else the first at least PAL_LEAD_SAMPLES away), or for the main loop's next pass when
 * the transport is stopped or the scene lands at once (pal_switch_poll: never loaded from inside a link command or a
 * key's frame). A switch waiting is called off. S_OK; S_LOAD when nothing of it fits (the bar says so, nothing changes, a
 * switch or scene waiting stays) */
static __attribute__((noinline)) uint32_t pal_scene_request(uint32_t pos, uint32_t *aux)
{
    uint8_t e[PAL_ENTRY_MAX], bin[PAL_DEVS], *area = pal_stage_area();
    uint16_t ent[PAL_DEVS];
    uint32_t n = pal_entry(pos, e), mk, got, i, ns;
    int32_t bar;
    if (!pal_devs_end(e, n, &mk) || !mk)
        return S_MISSING;
    got = pal_scene_resolve(e + PAL_FIXED, mk - PAL_FIXED, bin, ent, area, PAL_STAGE_CAP, &ns);
    if (!got) {
        pal_scene_msg(pos, 0, 0);
        return S_LOAD;
    }
    bar = pal_sc ? pal_sc_bar : pal_bar_ahead();
    (void)pal_unwait();
    if (!area) {                                 /* (a switch or a rebuilt drawer waited in bank_buf: it is the scene's now) */
        bank_claim();
        if ((area = pal_stage_area()))
            got = pal_scene_resolve(e + PAL_FIXED, mk - PAL_FIXED, bin, ent, area, PAL_STAGE_CAP, &ns);
    }
    if (pal_ix[pos].rsv & PAL_IX_NOW)
        bar = -1;
    for (i = 0; i < got; i++) {
        pal_sc_bin[i] = bin[i];
        pal_sc_ent[i] = ent[i];
    }
    pal_sc_n = (uint8_t)got;
    pal_sc_ns = (uint8_t)ns;
    pal_sc_all = (uint8_t)(e[PAL_FIXED - 1u] - 1u);
    pal_sc_bar = bar;
    pal_sc_sig = ps_seq + dn_epoch;
    pal_sc = 1;
    pal_next = (uint8_t)pos;
    if (aux)
        *aux = bar >= 0;
    pal_changed();
    lk_pal_out(pos, bar);                        /* (leading FM-1 LINK: the other FM-1's own entry on the same bar line) */
    return S_OK;
}

/* the time and the audio halves when a scene's values were all in the engine (pages_ui.c pal_scene_load's heard) */
static uint32_t pal_sc_heard[2];
static void pal_scene_heard(void)
{
    pal_sc_heard[0] = fm1_ticks();
    pal_sc_heard[1] = eng_halves;
}
/* the main loop (pal_switch_poll): a waiting scene loads once its bar line falls in the next audio half (on MIDI clock
 * also once the bar's tick has come; stopped or at once: now), in one pass: its staged devices' values reach the engine
 * first, all of them, and take effect from that half's first sample; the running binary and the names follow
 * (pal_scene_load). The editor hears PALETTE_NOW alone (no PARAM_NOW: it loads the scene itself). A preset stored or
 * deleted since the request calls it off */
static __attribute__((noinline)) void pal_scene_poll(void)
{
    uint32_t pos = pal_next, due = pal_sc_bar < 0 ? 0u : eng_samples_to(pal_sc_bar), t0, h0, got;
    if (due > PAL_SC_HALF)
        return;
    pal_sc = 0;
    pal_next = PAL_NONE;
    if (pal_sc_sig != ps_seq + dn_epoch) {
        pal_changed();
        return;
    }
    t0 = fm1_ticks();
    h0 = eng_halves;
    bank_claim();                                /* (bank_buf's glide area for the loads: a waiting drawer rebuild is
                                                  * dropped; the staged presets past it stay) */
    got = pal_scene_load(pal_sc_bin, pal_sc_ent, pal_sc_n, bank_buf + ENG_GLIDE_BYTES, pal_sc_ns, pal_scene_heard);
    pal_sc_dg[0]++;
    pal_sc_dg[1] = (uint32_t)pal_sc_bar;
    pal_sc_dg[2] = due;
    pal_sc_dg[3] = (pal_sc_heard[0] - t0) / FM1_TICKS_PER_US;
    pal_sc_dg[4] = ((pal_sc_heard[1] - h0) & 0xFFu) | got << 8 | (uint32_t)(pal_sc_all - got) << 16
                   | ((eng_halves - h0) & 0xFFu) << 24;
    pal_scene_msg(pos, got, pal_sc_all - got);
    if (got)
        pal_cur = (uint8_t)pos;
    pal_changed();
}

static uint32_t pal_request(uint32_t pos, uint32_t *aux)
{
    int32_t bar;
    uint32_t a = 0;
    if (aux)
        *aux = 0;
    if (pos == PAL_NONE || pos == pal_next) {    /* the same position again, or GO 0xFF: cancelled */
        if (pal_unwait()) {
            a = 2;
            pal_changed();
        }
        if (aux)
            *aux = a;
        return S_OK;
    }
    if (pos >= PAL_N)
        return S_RANGE;
    if (sb_on) {
        if (aux)
            *aux = 1;
        return S_CMD;
    }
    if (pal_ix[pos].state == PAL_EMPTY)
        return S_NONE;
    if (pal_here(pos))                           /* a scene of the patch playing: in place (#1481) */
        return pal_scene_request(pos, aux);
    if (pal_ix[pos].state != PAL_OK || pal_prepare((uint32_t)pos)) {
        pal_bank_changed();
        return S_MISSING;
    }
    pal_sc = 0;                                  /* (a scene waiting is replaced: the switch arms its own fade) */
    pal_next = (uint8_t)pos;
    bar = pal_bar_ahead();
    if (eng_run || pal_fade_st)
        pal_fade_arm(bar);                       /* (already armed: the earlier bar line stays) */
    if (aux)
        *aux = pal_fade_due() > (int32_t)PAL_FADE_NOW_N ? 1u : 0u;
    pal_changed();
    lk_pal_out(pos, bar);
    return S_OK;
}
/* midi_ble.c lk_poll: FM-1 LINK's leader switched to its entry e on bar line `bar` (bars from the song's top; LK_AT_ONCE
 * at once), and MIDI clock drives this FM-1: this FM-1's own entry e on that bar line (D-1861), or the next one when it
 * came too late; an empty entry does nothing. Nothing goes back to the leader (it does not lead) */
static void pal_link_in(uint32_t e, uint32_t bar)
{
    if (e == pal_next)                           /* (waiting already: as asked, not called off) */
        return;
    pal_link_bar = bar == LK_AT_ONCE ? -1 : (int32_t)(bar * eng_bar_ticks()) + 1;
    (void)pal_request(e, 0);
    pal_link_bar = 0;
}

/* the main loop, right after panel_status: the engine stopped at the bar (or at once): the prepared patch loads. The
 * audio has stopped; the load is the gap. Nothing is drawn here, and the main loop drains MIDI next, before its
 * redraw (notes sent at the switch sound at once) */
static __attribute__((noinline)) void pal_switch_poll(void)   /* (not inlined: off fm1_main's frame, #1745) */
{
    uint32_t pos = pal_next, len = pal_buf_len, i;
#ifndef M1_INSTRUMENTS
    char name[PAL_NAME + 1];
#endif
    int rc;
    if (pal_sc) {
        pal_scene_poll();
        return;
    }
    if (pos == PAL_NONE || (!pal_fade_stopped() && (eng_run || pal_fade_st)))
        return;
#ifdef M1_INSTRUMENTS
    /* A saved project owns its references and its parked events together.
     * Fetch them again only from the very record prepared before the fade. */
    sl_hdr_t h;
    if (sl_head(pal_buf_slot, &h, pal_buf_project) || h.seq != pal_buf_seq) {
#else
    if (pal_slot_name(pal_buf_slot, name, &i) || !pal_name_eq(name, pal_buf_name)) {   /* gone meanwhile */
#endif
        char m[27];
        (void)pal_unwait();
        (void)pal_check();
        put0(put_int(put(m, MSG_PAL), (int32_t)pos + 1), MSG_PAL_MISSING);
        ui_msg(m, NUDGE_MS);
        pal_changed();
        return;
    }
    pal_next = PAL_NONE;
    pal_last_rt = eng_run_ticks();               /* (the engine stopped at the bar: its tick, before the load) */
    pal_last_bar = eng_bar_ticks();
    pal_switches++;
    i = (uint32_t)pal_fade_stopped();            /* (else the engine was silent already: an overload's mute) */
#ifdef M1_INSTRUMENTS
    if (pal_buf_project)
        rc = mt_project_apply(len);
    else
#endif
        rc = m1_engine_load(bank_buf, len);
    if (i)
        pal_fade_resume();                       /* the new sound fades in over a half, the engine runs */
    else
        eng_resume();
#ifdef M1_INSTRUMENTS
    if (pal_buf_project) {
        if (rc) {
            ui_msg("SLOT DID NOT LOAD", NUDGE_MS);
            pal_changed();
            return;
        }
    } else
#endif
    if (rc || m1_set_current(bank_buf, len)) {
        fallback_boot();
        pal_changed();
        return;
    }
#ifdef M1_INSTRUMENTS
    mt_origin = pal_buf_seq;
#endif
    cur_preset = pal_buf_slot;
    cur_from_editor = 0;
    for (i = 0; i <= M1_NAME; i++)
        label_buf[i] = pal_buf_name[i];
    patch_label = label_buf;
    sel = 0;
    leds_avail();
    ui_full = 1;
    pal_cur = (uint8_t)pos;
    if (patches_up) {
        m1_slot_now(cur_preset, label_buf);      /* SLOT_NOW first, then PALETTE_NOW */
        m1_arms_now(mset_none());
    }
    pal_changed();
}

/* the redraw waits while the stop is near, or a scene's bar line (its load at once: the next pass): the main loop must
 * come round at once */
static int pal_draw_held(void)
{
    int32_t d = pal_fade_due();
    return (d >= 0 && d < (int32_t)PAL_DRAW_HOLD) || (pal_sc && (pal_sc_bar < 0 || eng_samples_to(pal_sc_bar) < PAL_DRAW_HOLD));
}

/* HOME + a black key held 1 s over a scene of the patch playing (pal_save): the scene updated, each device it names taking
 * the preset that device has now (pages_ui.c pal_scene_names); its name, its devices, when it lands and the slot stay
 * (D-1471) */
static __attribute__((noinline)) void pal_scene_save(uint32_t pos)
{
    uint8_t e[PAL_ENTRY_MAX], o[PAL_ENTRY_MAX], from[PAL_N];
    uint32_t n = pal_entry(pos, e), mk, i;
    char m[27];
    (void)pal_unwait();
    if (!pal_devs_end(e, n, &mk) || !mk || !(n = pal_scene_names(e, n, mk, o))) {
        ui_msg("ERROR", NUDGE_MS);
        return;
    }
    for (i = 0; i < PAL_N; i++)
        from[i] = (uint8_t)i;
    if (pal_write(from, pos, o, n)) {
        ui_msg("ERROR", NUDGE_MS);
        return;
    }
    (void)pal_check();
    pal_cur = (uint8_t)pos;
    put0(put_int(put(m, MSG_SCENE), (int32_t)pos + 1), MSG_SCENE_UPDATED);
    ui_msg(m, NUDGE_MS);
    pal_changed();
}

/* "PATCH 31": the name of an editor's patch stored with no name sent */
static void pal_unnamed(char *name, uint32_t slot)
{
    char num[4];
    char *p = put(name, MSG_PAL_UNNAMED);
    fmt_int(num, (int32_t)slot + 1);
    if (slot < 9u)
        *p++ = '0';
    put0(p, num);
}

static __attribute__((noinline)) void pal_save_sound(uint32_t pos)   /* (not inlined: off panel_status's frame, #1452) */
{
    uint8_t e[PAL_ENTRY_MAX], from[PAL_N];
    uint32_t i, slot = PAL_NONE, n;
    int32_t t;
    char m[27], num[4], *p;
#ifdef M1_INSTRUMENTS
    unsigned previous = cur_preset;
    char previous_name[M1_NAME + 1];
#endif
    if (sb_on) {
        ui_msg(MSG_SANDBOX_PATCH_STAYS, NUDGE_MS);
        return;
    }
    if (!flash_ok || !m1_cur_len) {
        ui_msg("NO FLASH", NUDGE_MS);
        return;
    }
    (void)pal_unwait();                          /* (a write at the bar line would lengthen the gap) */
    if (cur_from_editor) {                       /* a patch in no slot (from the editor): the first empty slot */
        for (i = 0; i < bank_slots && !slot_free(i); i++)
            ;
        if (i >= bank_slots) {
            ui_msg(MSG_PAL_BANK_FULL, NUDGE_MS);
            pal_changed();
            return;
        }
        slot = i;
#ifdef M1_INSTRUMENTS
        memcpy(previous_name, label_buf, sizeof previous_name);
#endif
        for (i = 0; i <= M1_NAME; i++)
            label_buf[i] = 0;
        if (pal_live_name[0])
            put0(label_buf, pal_live_name);
        else
            pal_unnamed(label_buf, slot);
        cur_preset = slot;
    }
    ui_msg("SAVING", 5000);
    if (cur_from_editor || m1_edited) {             /* C3: the slot only when edited */
        int rc = m1_store(m1_cur, m1_cur_len);
        if (rc) {
#ifdef M1_INSTRUMENTS
            if (slot != PAL_NONE && cur_from_editor) {
                cur_preset = previous;
                memcpy(label_buf, previous_name, sizeof previous_name);
            }
#endif
            ui_msg(rc == -3 ? MSG_PAL_BANK_FULL : "ERROR", NUDGE_MS);
            return;
        }
    }
    cur_from_editor = 0;
    for (i = 0; i < PAL_FIXED; i++)
        e[i] = 0;
    e[0] = (uint8_t)cur_preset;
    e[1] = (uint8_t)eng_pattern();
    for (i = 0; i < PAL_NAME && label_buf[i]; i++)
        e[2u + i] = (uint8_t)label_buf[i];
    pages_ensure();
    n = PAL_FIXED - 1u + pal_capture(e + PAL_FIXED - 1u, PAL_ENTRY_MAX - PAL_TEMPO - (PAL_FIXED - 1u));
    t = pal_tempo_of(m1_cur, m1_cur_len);        /* (the patch's own tempo, never the global one: Q11a) */
    for (i = 0; t && i < PAL_TEMPO; i++)
        e[n++] = (uint8_t)((uint32_t)t >> (8u * i));
    for (i = 0; i < PAL_N; i++)
        from[i] = (uint8_t)i;
    if (pal_write(from, pos, e, n)) {
        ui_msg("ERROR", NUDGE_MS);
        return;
    }
    (void)pal_check();
    pal_cur = (uint8_t)pos;
    fmt_int(num, (int32_t)pos + 1);
    if (slot != PAL_NONE) {
        p = put_int(put(m, MSG_PAL_SAVED_SLOT), (int32_t)slot + 1);
        put_ab0(p, MSG_PAL_SAVED_AND, num);
    } else {
        put_ab0(m, MSG_PAL_SAVED, num);
    }
    ui_msg(m, NUDGE_MS);
    pal_changed();
}
/* palette.h: a scene of the patch playing is updated, any other position takes the sound playing */
static void pal_save(uint32_t pos)
{
    if (pos >= PAL_N)
        return;
    if (!sb_on && flash_ok && pal_here(pos))
        pal_scene_save(pos);
    else
        pal_save_sound(pos);
}

/* boot, after patch_boot: the record and the index */
static void pal_boot(void)
{
    if (!flash_ok)
        return;
    pal_scan();
    (void)pal_check();
}

/* the PALETTE command's ENTRY_GET pos (its reply in a frame of its own, not on GO's chain to a load: #1452) */
static __attribute__((noinline)) void m1_palette_entry(uint32_t pos, uint32_t len)
{
    uint8_t p[1u + PAL_ENTRY_MAX];
    if (len < 2u || pos >= PAL_N) {
        m1_ack(C_PALETTE, pos, S_RANGE, 0);
        return;
    }
    p[0] = (uint8_t)pos;
    m1_reply_long(R_PALETTE_ENTRY, p, 1u + pal_entry(pos, p + 1));
}
/* the link's PALETTE command (proto.c C_PALETTE): op, then its payload (docs/ARCHITECTURE.md "The palette") */
static __attribute__((noinline)) void m1_palette(const uint8_t *d, uint32_t len)   /* (not inlined: off m1_handle's frame, #1452) */
{
    uint32_t op = len ? d[0] : 0xFFu, pos = len > 1u ? d[1] : 0u, st = S_OK, aux = 0, i;
    uint8_t from[PAL_N];
    pal_defer = 1;
    switch (op) {
    case 0:                                      /* GET */
        m1_pal_asked = 1;
        pal_now_due = 1;
        break;
    case 1:                                      /* ENTRY_GET pos */
        m1_palette_entry(pos, len);
        break;
    case 2: {                                    /* PUT pos, ENTRY (none: empty the position) */
        uint32_t n = len > 2u ? len - 2u : 0u, l;
        char name[PAL_NAME + 1];
        if (len < 2u || pos >= PAL_N || (n && !pal_entry_ok(d + 2, n)))
            st = S_RANGE;
        else if (n && (pal_slot_name(d[2], name, &l) || !pal_name_eq(name, (const char *)d + 4)))
            st = S_MISSING;                      /* (the slot does not hold that name now) */
        else if (!flash_ok)
            st = S_FLASH;
        else {
            for (i = 0; i < PAL_N; i++)
                from[i] = (uint8_t)i;
            st = pal_write(from, pos, d + 2, n) ? S_FLASH : S_OK;
            (void)pal_check();
            if (!n && pal_cur == pos)
                pal_cur = PAL_NONE;
            pal_changed();
        }
        m1_ack(C_PALETTE, pos, st, 0);
        break;
    }
    case 3: {                                    /* ORDER from[8]: new position i takes old from[i], 0xFF empty */
        uint8_t cur = PAL_NONE;
        if (len < 1u + PAL_N)
            st = S_RANGE;
        for (i = 0; st == S_OK && i < PAL_N; i++) {
            from[i] = d[1 + i];
            if (from[i] >= PAL_N && from[i] != PAL_NONE)
                st = S_RANGE;
            else if (pal_cur != PAL_NONE && from[i] == pal_cur && cur == PAL_NONE)
                cur = (uint8_t)i;
        }
        if (st == S_OK && !flash_ok)
            st = S_FLASH;
        if (st == S_OK) {
            st = pal_write(from, PAL_NONE, 0, 0) ? S_FLASH : S_OK;
            if (st == S_OK)
                pal_cur = cur;                   /* (the playing entry where it went) */
            (void)pal_check();
            pal_changed();
        }
        m1_ack(C_PALETTE, 0, st, 0);
        break;
    }
    case 4:                                      /* GO pos (0xFF cancels) */
        if (len < 2u) {
            m1_ack(C_PALETTE, 0, S_RANGE, 0);
            break;
        }
        st = pal_request(pos, &aux);
        m1_ack(C_PALETTE, pos, st, aux);
        pal_now_due = 1;
        break;
    case 5:                                      /* NAME name[20]: the editor's patch under Live */
        for (i = 0; i < PAL_NAME; i++)
            pal_live_name[i] = (char)(1u + i < len && d[1 + i] >= 32u && d[1 + i] < 127u && (!i || pal_live_name[i - 1u]) ? d[1 + i] : 0);
        pal_live_name[PAL_NAME] = 0;
        break;
    default:
        m1_ack(C_PALETTE, 0, S_RANGE, 0);
        break;
    }
    pal_defer = 0;
    if (pal_now_due)
        pal_now_send();
}
