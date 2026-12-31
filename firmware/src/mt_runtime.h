/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "mt_source.h"

/* Engine ordinals are dense, keyboard positions need not be. A drawer rebuild
 * keeps the order; a different patch starts in its own Steps order. */
static uint8_t mt_keys[ENG_MAX_TRACKS] ENG_POOL;
_Static_assert(MT_TOTAL <= INT8_MAX, "instrument dial fits");
static int8_t mt_slots[ENG_MAX_TRACKS] ENG_POOL;
static int8_t mt_pending = -2;
static uint32_t mt_gen;
#ifdef MT_USER_SOURCES
static void mt_companion_clear(void);
static void mt_factory_ref(void);
#endif
static void mt_order(void)
{
    if (mt_gen == pages_gen()) return;
    mt_gen = pages_gen();
#ifdef MT_USER_SOURCES
    mt_companion_clear();
#endif
    unsigned used = 0, n = eng_steps_count();
    memset(mt_slots, -2, sizeof mt_slots);
    memset(mt_keys, 255, sizeof mt_keys);
    /* Saved positions take priority over generated names, then unassigned
     * tracks fill gaps in Steps order (including any duplicate claims). */
    for (unsigned t = 0; t < n; t++) {
#ifdef UI_PREVIEW_LIB
        unsigned k = eng_track_key(pv_bin, pv_len, eng_steps_module(t));
#else
        unsigned k = eng_track_key(m1_cur, m1_cur_len, eng_steps_module(t));
#endif
        if (k < 11 && !(used & (1u << k))) {
            mt_keys[t] = k;
            used |= 1u << k;
        }
    }
    for (unsigned t = 0; t < n; t++) {
        if (mt_keys[t] != 255) continue;
        char name[TRACK_NAME_MAX + 1] = {0};
        m1_track_name(eng_steps_module(t), name);
        if (memcmp(name, "TRACK ", 6)) continue;
        unsigned k = name[6] - '1';
        if (name[7]) {
            if (name[6] != '1' || (unsigned)(name[7] - '0') > 1) continue;
            k = 9 + (name[7] - '0');
        } else if (k >= 9) continue;
        if (!(used & (1u << k))) {
            mt_keys[t] = k;
            used |= 1u << k;
        }
    }
    for (unsigned t = 0, k = 0; t < n; t++) {
        if (mt_keys[t] != 255) continue;
        while (used & (1u << k)) k++;
        mt_keys[t] = k++;
    }
#ifdef MT_USER_SOURCES
    if (n == 1 && mt_keys[0] < 11) mt_factory_ref();
#endif
}
static void mt_mix_set(unsigned ordinal, unsigned percent)
{
    unsigned mod = eng_steps_module(ordinal);
    if (mix_level(ordinal) == percent)
        return;
#if !defined(UI_PREVIEW_LIB) && !defined(MT_EDITOR_ONLY)
    if (drw_len) {
        ui_msg("WAIT FOR FX CHANGE", 1200);
        return;
    }
#endif
#ifdef UI_PREVIEW_LIB
    if (pv_bin[1] < ENG_COUNTED)
        eng_upgrade(pv_bin, &pv_len, sizeof pv_bin);
    int ok = eng_mix_store(pv_bin, &pv_len, sizeof pv_bin, mod, percent);
#else
    int ok = eng_mix_store(m1_cur, &m1_cur_len, M1_PATCH_MAX, mod, percent);
#endif
    if (!ok) {
        ui_msg(MSG_OLD_ROW, 1500);
        return;
    }
    m1_edited = 1;
    m1_param_now(mod, 0xfeu, (int32_t)percent);
}

static int mt_key_of(unsigned ordinal)
{
    mt_order();
    return ordinal < ENG_MAX_TRACKS ? mt_keys[ordinal] : -1;
}
static int mt_ordinal(int key)
{
    mt_order();
    for (int t = 0; t < eng_steps_count(); t++)
        if (mt_keys[t] == key) return t;
    return -1;
}
static const char *mt_label(int key)
{
    static char label[M1_NAME + 1];
    int t = mt_ordinal(key);
    if (t < 0) return 0;
    if (mt_slots[t] >= 0 && mt_slots[t] < (int)MT_SOURCES) return mt_name(mt_slots[t]);
    unsigned track = pages_track_device(eng_steps_module(t));
    for (unsigned d = 0; d < pg_ndev; d++) {
        if (pg_dev[d].track != track || !pg_dev[d].structure || fx_drawer_at(pg_dev[d].bin) != UINT32_MAX) continue;
        unsigned n = pg_dev[d].nlen;
        if (n > M1_NAME) n = M1_NAME;
        caps(label, pg_dev[d].name, n, M1_NAME);
        return label;
    }
    return "None";
}

#ifndef MT_EDITOR_ONLY
#include "mt_plan.h"
#include "mt_plan_build.h"
#include "mt_core.h"
#include "mt_cards.h"
#ifdef MT_USER_SOURCES
#include "mt_validate.h"
#endif
#ifdef UI_PREVIEW_LIB
#define m1_cur pv_bin
#define m1_cur_len pv_len
#define bank_buf host_drw_buf
#define m1_engine_load eng_load
#endif
#ifdef MT_USER_SOURCES
#include "mt_companion.h"
#endif
#include "mt_music.h"

/* A factory slot stores its assembly once, inside its playable single-track
 * wrapper. Extract it into scratch, not into the running patch. Export checks
 * that the optional drawer is off; intrinsic effects stay in the assembly. */
static int mt_instrument(mt_input_t *in)
{
    const uint8_t *p = in->p;
    if (p[7] & (ENG_FLAG_FX_BUS >> 8)) {
        unsigned at = eng_section_at(p, in->len, ENG_SEC_FX), miss, fresh, len;
        if (p[at]) {
            for (unsigned e = p[at++]; e; e--) at += 2u + p[at + 1u];
            if (p[at] != 1 || drw_build(p, in->len, bank_buf, &len, M1_PATCH_MAX,
                                        p[at + 1], 0, 0, &miss, &fresh)) return -1;
            memcpy(sl_buf, bank_buf, len);
            in->len = len;
            in->p = sl_buf;
        }
    }
    return 0;
}

/* Never build over the active patch. Materialize stored patterns only for the
 * duration of the rewrite: the old module numbers cease to identify tracks. */
static __attribute__((noinline)) int mt_build(unsigned target, int key, int slot, int remove, unsigned mt_original_len)
{
    mt_plan_t q = { .target = target, .remove = remove, .silent = !remove && slot < 0, .keys = mt_keys };
    mt_out_t out = { bank_buf, 0, M1_PATCH_MAX };
    if (slot >= 0) {
        int n = mt_source(slot, sl_buf, sizeof sl_buf);
        if (n <= 0) return slot >= (int)MT_SOURCES ? -MT_USER : -MT_FACTORY;
        q.add.p = sl_buf;
        q.add.len = n;
        if (sl_buf[1] < ENG_WIDE && eng_raise(sl_buf, &q.add.len, sizeof sl_buf, ENG_WIDE)) return -MT_BYTES;
        /* Only a factory wrapper's optional, dry rack is compacted.
         * A user drawer, including its bypassed stages, is part of the sound. */
        if (slot < (int)MT_SOURCES && mt_instrument(&q.add)) return -MT_FACTORY;
    }
    q.old.p = m1_cur;
    q.old.len = m1_cur_len;
    /* A pristine factory patch becomes its first part on adding track two.
     * Never discard an edited drawer, even if every switch happens to be off. */
    if (q.silent && target == 1 && eng_steps_count() == 1 && (m1_cur[7] & (ENG_FLAG_FX_BUS >> 8))) {
        unsigned hash = fc_fnv32(0x811C9DC5u, m1_up, mt_original_len);
        for (unsigned s = 0; s < MT_SOURCES; s++) if (hash == MT_PARTS[s].fnv) {
            int size = mt_source(s, sl_buf, sizeof sl_buf);
            if (size > 0 && (unsigned)size == mt_original_len && !memcmp(m1_up, sl_buf, size)
                && mt_instrument(&q.old)) return -MT_FACTORY;
            break;
        }
    }
    int rc = mt_plan_build(&q);
    if (!rc) rc = mt_core(&out, &q);
    if (!rc) {
#ifdef MT_USER_SOURCES
        mt_edit_key = key;
        mt_edit_ref = slot < 0 ? (mt_ref_t){0} : mt_fetched;
#endif
        rc = mt_music(&out, &q);
        for (unsigned k = 0; k < 2; k++)
            if (q.processor[k] && q.incoming[k]) q.old.mm[q.processor[k] - 1] = MT_NONE;
    }
    if (!rc) rc = mt_cards(&out, &q);
    if (!rc && q.silent && q.steps == MT_NONE) {
        unsigned at = eng_rec_at(out.p, out.len, q.out_steps);
        if (!at) return -1;
        char name[TRACK_NAME_MAX + 1] = {0};
        put_int(put(name, "TRACK "), key + 1);
        memcpy(out.p + at + eng_rec_size(out.p, at) - STEPS_NDATA, name, TRACK_NAME_MAX);
    }
    return rc ? rc : (int)out.len;
}

static __attribute__((noinline)) int mt_prepare(unsigned target, int key, int slot, int remove)
{
    unsigned old = m1_cur_len, edited = m1_edited;
    memcpy(m1_up, m1_cur, old);
    /* Widen before writing live notes: the old format may not hold the take. */
    int len = -MT_BYTES;
    if (m1_cur[1] >= ENG_WIDE || !eng_raise(m1_cur, &m1_cur_len, sizeof m1_cur, ENG_WIDE)) {
#ifdef UI_PREVIEW_LIB
        if (host_steps_sync()) len = mt_build(target, key, slot, remove, old);
        /* Only the host keeps edits in the engine alone. Keep its synchronized
         * image available for rollback until the replacement has loaded. */
        if (len > 0) return len;
#else
        if (pl_relink(0)) len = mt_build(target, key, slot, remove, old);
#endif
    }
    memcpy(m1_cur, m1_up, old);
    m1_cur_len = old;
    m1_edited = edited;
    return len;
}
#endif

static int mt_edit_ready(void)
{
    if (eng_transport_running()) { ui_msg("STOP BEFORE EDITING", 1200); return 0; }
#if defined(MT_EDITOR_ONLY)
    int busy = editor_live();
#elif defined(UI_PREVIEW_LIB)
    int busy = 0;
#else
    m1_slot_back();
    int busy = editor_live() || m1_up_got || fx_put_got || drw_len || pal_next != PAL_NONE;
#endif
    if (busy) ui_msg("FINISH OTHER EDIT", 1200);
    return !busy;
}

#ifndef MT_EDITOR_ONLY
static int line_notice(int m)
{
    if (m < 0) return 0;
    char text[40], *p = text;
    int track = memory_track(m);
    if (track) p = put(put_int(put(p, "T"), track), " ");
    if (eng_line_parked(m))
        put0(put(p, def_name(&DEFS[eng_type(m)])), " PARKED");
    else
        put0(put_int(put(p, "DELAY MAX "), dly_reach(m, eng_delay_max(m))), " MS");
    ui_msg(text, 2200);
    return 1;
}

/* Use the drawer transaction with an identity map. No device moves, and
 * its normal rollback retains private patterns, playback state and arms. */
static void line_apply(const uint8_t *mods, unsigned n, int ms, int enable)
{
    if (!mt_edit_ready()) return;
    if (enable) {
        /* Share only spare bytes across all copies. Never take an active
         * echo's space or drop the two-core plan to bring back an effect. */
        unsigned copies = 0;
        ms = DELAY_LENGTH_MAX;
        for (unsigned i = 0; i < n; i++) {
            unsigned m = mods[i];
            if (eng_type(m) != T_DELAY || !eng_line_parked(m)) {
                ui_msg(MSG_FX_MEMORY, 1500);
                return;
            }
            copies += eng_copies(m);
            int saved = line_saved(m);
            if (ms > saved) ms = saved;
        }
        unsigned bytes = eng_line_free() / copies;
        if (bytes < 2u * dly_samples(DELAY_LENGTH_MIN)) {
            ui_msg(MSG_FX_MEMORY, 1500);
            return;
        }
        /* Invert dly_samples, including the guard and even sample count. */
        int fit = (bytes / 4u - 30u) * 2000u / ENG_SR;
        if (ms > fit) ms = fit;
    }
#ifdef UI_PREVIEW_LIB
    if (!host_steps_sync()) return;
#endif
    unsigned cap, len = m1_cur_len;
    uint8_t *p = drw_buf(&cap);
    memcpy(p, m1_cur, len);
    for (unsigned i = 0; i < n; i++) {
        unsigned m = mods[i];
        if (eng_type(m) != T_DELAY) continue;   /* Stereo Utility refits the saved DL and DR. */
        int request = (eng_get_param(m, DELAY_P_LENGTH) + ENG_ONE / 2) >> 16;
        /* A fitted maximum can still be lent out the next time this is off. */
        int32_t v = enable ? ms * ENG_ONE : ms ? delay_reserve(ms) : (request > 700 ? request : 700) * ENG_ONE;
        if (eng_rec_grow(p, &len, cap, m, DELAY_P_LENGTH + 1)
            || eng_rec_put(p, &len, cap, eng_rec_at(p, len, m), DELAY_P_LENGTH, v)) {
            ui_msg(MSG_OLD_ROW, 1500);
            return;
        }
        if (enable) p[eng_rec_at(p, len, m)] &= 0x7Fu;
    }
    drw_claim();
    for (int m = 0; m < eng_nmodules(); m++) drw_mm[m] = m;
    for (unsigned d = 0; d < DRW_DEVS; d++) drw_dm[d] = d;
    drw_dev = 0;
    drw_key = enable ? mods[0] + 1u : 0;  /* no preset: report the delay just fitted */
    drw_switch(len);
}
#endif

static void mt_change(int key, int slot, int remove)
{
    if (!mt_edit_ready()) return;
#ifndef MT_EDITOR_ONLY
    if (!eng_can_raise(m1_cur)) {
        ui_msg("OLD PATCH: OPEN IN EDITOR", 1800);
        return;
    }
#ifndef UI_PREVIEW_LIB
    bank_claim();
    /* Never turn an unavailable linked phrase into an empty inline pattern. */
    uint32_t links;
    const uint8_t *e = pl_links(&links);
    for (; links; links--, e += 3) {
        pt_info_t in;
        if (!pl_has(e[0]) && (pl_read(e[1] | (unsigned)e[2] << 8, sl_buf, sizeof sl_buf, &in)
                              || pl_check(sl_buf, in.len))) {
            ui_msg("CHECK STORED PATTERNS", 1800);
            return;
        }
    }
#endif
    int n = eng_steps_count(), t = mt_ordinal(key);
    int removed = t;
    if (!m1_cur_len || (remove && t < 0)) return;
    if (t < 0) t = n;
#ifdef UI_PREVIEW_LIB
    unsigned old = pv_len;
#endif
#ifdef MT_USER_SOURCES
    mt_parked = 0;
#endif
    int len = mt_prepare(t, key, slot, remove);
#ifndef UI_PREVIEW_LIB
    if (len > 0 && !m1_valid(bank_buf, len)) len = -MT_SEPARATE;
#endif
    if (len <= 0) {
#ifdef MT_USER_SOURCES
        if (mt_parked) pages_build();
#endif
        static const char *const why[] = {
            [MT_SEPARATE] = "CAN'T SEPARATE TRACK", [MT_BYTES] = "PATCH FULL",
            [MT_FACTORY] = "CHECK FACTORY SOUNDS", [MT_DEVICES] = "DEVICE LIMIT",
            [MT_TRACKS] = "TRACK LIMIT", [MT_GROUPS] = "VOICE GROUP LIMIT", [MT_VOICES] = "VOICE LIMIT",
            [MT_CABLES] = "CABLE LIMIT", [MT_PAGES] = "PAGE LIMIT",
            [MT_BUTTONS] = "BUTTON TARGET LIMIT", [MT_FX] = "FX LIMIT",
            [MT_MAPS] = "MIDI MAP LIMIT", [MT_RANGES] = "RANGE LIMIT",
            [MT_USER] = "CHECK USER INSTRUMENT", [MT_PARK] = "CAN'T PARK MUSIC"
        };
        if (-len > (int)ENG_MAX_MODULES) {
            int n = -len - (int)ENG_MAX_MODULES;
            char text[24];
            put0(put_int(put(text, "NEED "), n), n == 1 ? " MORE MODULE" : " MORE MODULES");
            ui_msg(text, 1800);
        } else ui_msg(why[-len], 1800);
        return;
    }
    uint64_t priv = pl_priv;
    eng_mset_t arms = eng_arm_mask_get(), restored = mset_none();
    eng_pattern_view_t views[ENG_MAX_TRACKS];
    int swap = !remove && t < n;
    unsigned armed = 0, muted = 0, rows[ENG_MAX_TRACKS][4];
    for (int i = 0; i < n; i++) {
        unsigned mod = eng_steps_module(i);
        views[i] = eng_pattern_view(i);
        if (mset_has(arms, mod)) armed |= 1u << i;
        if (eng_steps_muted(mod)) muted |= 1u << i;
        eng_steps_row_mutes_get(mod, rows[i]);
    }
    int solo_row = seq_solo_capture();
    int load = m1_engine_load(bank_buf, len);
    int wt_short = !load && eng_wt_short();
    int failed = load || wt_short || eng_steps_count() != n + (t == n) - remove;
    if (failed) {
        int rollback = m1_engine_load(m1_cur, m1_cur_len);
#ifdef UI_PREVIEW_LIB
        memcpy(pv_bin, m1_up, old);
        pv_len = old;
#endif
#ifdef MT_USER_SOURCES
        if (mt_parked) pages_build();
#endif
        if (rollback) {
#ifndef UI_PREVIEW_LIB
            fallback_boot();
#endif
            return;
        }
        m1_pat_load();
        pl_priv = priv;
        eng_arm_mask(arms);
    } else {
#ifdef UI_PREVIEW_LIB
        memcpy(pv_bin, bank_buf, len);
        pv_len = len;
        pv_gen++;
        m1_pat_load();
#else
        m1_set_current(bank_buf, len);
#endif
        m1_edited = 1;
        mt_gen = pages_gen();
#ifdef MT_USER_SOURCES
        mt_companion_commit();
#endif
        if (remove) {
            for (int i = t; i < n - 1; i++) {
                mt_keys[i] = mt_keys[i + 1];
                mt_slots[i] = mt_slots[i + 1];
            }
            if (t == n - 1) t--;
        } else {
            mt_keys[t] = key;
            mt_slots[t] = slot;
        }
    }
    for (int i = 0; i < eng_steps_count(); i++) {
        unsigned from = i + (!failed && remove && i >= removed);
        if (from >= (unsigned)n) continue;
        unsigned mod = eng_steps_module(i);
        eng_pattern_restore_view(i, views[from]);
        /* Module numbers and the instrument's key chain can both change. */
        if (swap && !failed && (armed & (1u << from))) {
            eng_mset_t chain = eng_arms(mod);
            mset_or(&restored, &chain);
        }
        eng_steps_mute(mod, (muted >> from) & 1u);
        eng_steps_row_mutes(mod, rows[from]);
    }
    seq_solo_restore(solo_row, remove && !failed ? removed : -1);
    if (swap && !failed) seq_arm_set(restored);
#ifndef UI_PREVIEW_LIB
    eng_resume();
    leds_avail();
#endif
    if (failed) {
        /* eng_load: -4 covers more than delays (also strings, reverbs, DX7,
         * etc.); -7 covers both module storage and the module copy pool. */
        ui_msg(wt_short ? "WAVETABLE MEMORY FULL" : load == -6 ? "INPUT MIX LIMIT"
               : load == -7 ? "MODULE MEMORY FULL" : load == -4 || load == -8 ? "AUDIO MEMORY FULL"
               : "LOAD FAILED: TRACK KEPT", 1800);
        return;
    }
    panel_patch_follow();
    if (t >= 0) mt_focus(t, !swap);
    ui_full = 1;
    if (line_notice(eng_delay_trimmed())) return;
#ifdef MT_USER_SOURCES
    unsigned silent = 0;
    for (const uint8_t *e = mt_live->event; e < mt_live->event + mt_live->n; e += MT_EVENT(e[2])) {
        /* A note's condition and timing words have zero velocity. */
        if (e[0] == key && (e[2] || NW_VEL(rd32(e + 16)))) silent++;
    }
    if (silent) {
        char text[26];
        put0(put_int(text, silent), silent == 1 ? " EVENT KEPT SILENT" : " EVENTS KEPT SILENT");
        ui_msg(text, 2200);
        return;
    }
#endif
    ui_msg(remove ? "TRACK DELETED" : slot < 0 ? MSG_INSTRUMENT_M : mt_name(slot), 1500);
#endif
}
#ifdef MT_USER_SOURCES
#include "mt_project.h"
#endif
#ifdef UI_PREVIEW_LIB
#undef m1_cur
#undef m1_cur_len
#undef bank_buf
#undef m1_engine_load
#endif

static void mt_choose(int key)
{
    int t = mt_ordinal(key);
    if (t >= 0) mt_focus(t, 1);
    else if (eng_nmodules() == ENG_MAX_MODULES) ui_msg("NEED 1 MORE MODULE", 1800);
    else mt_change(key, -1, 0);
}
static void mt_cancel(void) { mt_pending = -2; }
static void mt_turn(int delta)
{
    int t = mt_current();
    if (t < 0) return;
    if (mt_pending == -2) {
        mt_pending = mt_slots[t];
        if (mt_pending == -2) {
            const char *label = mt_label(mt_key_of(t));
            mt_pending = -1;
            for (unsigned s = 0; s < MT_SOURCES; s++)
                if (mt_name(s) && str_eq(label, mt_name(s))) { mt_pending = s; break; }
            if (mt_pending >= 0 || str_eq(label, "None")) mt_slots[t] = mt_pending;
        }
    }
    int step = delta > 0 ? 1 : -1;
    for (; delta; delta -= step) {
        do {
            mt_pending += step;
            if (mt_pending < -1) mt_pending = MT_TOTAL - 1;
            if (mt_pending == (int)MT_TOTAL) mt_pending = -1;
        } while (mt_pending >= 0 && !mt_name(mt_pending));
    }
#ifdef MT_USER_SOURCES
    if (mt_pending >= (int)MT_SOURCES) {
        char name[M1_NAME + 1];
        if (mt_user_read(mt_pending, name, 0, 0, &mt_preview) < 0) {
            mt_cancel();
            ui_msg("CHECK USER INSTRUMENT", 1500);
        } else ui_msg(name, 1500);
        return;
    }
#endif
    ui_msg(mt_pending < 0 ? "None" : mt_name(mt_pending), 1500);
}
static void mt_commit(void)
{
    int slot = mt_pending, t = mt_current();
    mt_cancel();
    if (t >= 0 && slot >= -1 && slot != mt_slots[t]) mt_change(mt_key_of(t), slot, 0);
}
static void mt_delete(int key) { mt_change(key, -1, 1); }
