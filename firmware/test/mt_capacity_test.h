/* SPDX-License-Identifier: GPL-3.0-only */
/* MODERN, with the installed factory images. Included after mt_panel_test.h. */
static int mt_capacity_empty(void)
{
    if (ct_load_factory("SILVER BOX") || eng_steps_count() != 1)
        return 0;
    ct_pick_track(0);
    ct_down(BTN_ENV);
    tap(BTN_LFO);
    ct_up(BTN_ENV);
    tap(BTN_SEL);
    return !help_on && !eng_steps_count() && mt_focus_key() < 0;
}

static uint32_t mt_capacity_note(int key)
{
    return NW(key, 1, 48 + key, 93, 0);
}

static void mt_capacity_keys(void)
{
    /* The last key is also the last Steps module, but the others are deliberately out of order. */
    static const int order[] = { 9, 0, 7, 2, 5, 4, 1, 8, 3, 6, 10 };
    int empty = mt_capacity_empty();
    check("Deleting the only track leaves all eleven black keys available", empty);
    if (!empty)
        return;
    int base = eng_nmodules();
    for (int i = 0; i < 11; i++) {
        int key = order[i];
        ct_pick_track(key);
        if (eng_steps_count() != i + 1 || eng_nmodules() != base + i + 1 || mt_focus_key() != key
            || seq_module() != eng_steps_module(i) || mt_tone_device() >= 0 || sr_notes(seq_module()) || key_sounding) {
            check("ENV + black adds exactly one empty, silent Steps track at the chosen key", 0);
            return;
        }
        uint32_t note = mt_capacity_note(key);
        eng_steps_set_notes(seq_module(), &note, 1);
        if (i == 1) {
            host_steps_sync();
            if (eng_load(pv_bin, pv_len)) {
                check("Sparse tracks reload", 0);
                return;
            }
            pv_gen++;
            panel_patch_follow();
            check("Black 10 and black 1 survive reload without filling the gap",
                  mt_ordinal(9) == 0 && mt_ordinal(0) == 1 && mt_ordinal(1) < 0 && mt_ordinal(10) < 0);
        }
    }
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Black 11 takes Monolith D at full track count", eng_steps_count() == 11 && mt_panel_home(10, "MONOLITH D"));
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("Replacing the last instrument with Oracle V keeps eleven tracks", eng_steps_count() == 11 && mt_panel_home(10, "ORACLE V"));
    if (eng_load(pv_bin, pv_len)) {
        check("Eleven-track save image reloads", 0);
        return;
    }
    pv_gen++;
    panel_patch_follow();
    int ok = 1;
    for (int key = 0; key < 11; key++) {
        ct_pick_track(key);
        ok &= eng_steps_count() == 11 && mt_focus_key() == key && seq_mod_armed(seq_module())
           && eng_steps_note(seq_module(), key, 48 + key) == mt_capacity_note(key)
           && (key == 10 ? mt_panel_home(key, "ORACLE V") : mt_tone_device() < 0);
    }
    check("After reload each black key recalls its own phrase and only black 11 has an instrument", ok);
}

static void mt_capacity_named(void)
{
    if (!mt_capacity_empty()) {
        check("Load empty patch for named tracks", 0);
        return;
    }
    /* Give two ordinary Steps records editor names, without a key hint. */
    ct_pick_track(0);
    ct_pick_track(1);
    if (eng_steps_count() != 2) {
        check("Add two named tracks", 0);
        return;
    }
    for (unsigned t = 0; t < 2; t++) {
        unsigned at = eng_rec_at(pv_bin, pv_len, eng_steps_module(t));
        memcpy(pv_bin + at + eng_rec_size(pv_bin, at) - STEPS_NDATA, t ? "LONGLEAD" : "BASS\0\0\0", TRACK_NAME_MAX);
    }
    if (eng_load(pv_bin, pv_len)) {
        check("Load editor-named tracks", 0);
        return;
    }
    pv_gen++;
    panel_patch_follow();
    mt_mix_set(1, 37);
    mt_delete(0);
    if (eng_steps_count() != 1 || mt_ordinal(1) != 0) {
        check("Deleting BASS keeps LONGLEAD on black 2", 0);
        return;
    }
    if (!host_steps_sync() || eng_load(pv_bin, pv_len)) {
        check("Reload saved named track", 0);
        return;
    }
    pv_gen++;
    panel_patch_follow();
    char name[TRACK_NAME_MAX + 1];
    m1_track_name(eng_steps_module(0), name);
    check("Saved black 2 keeps its full name and level, leaving black 1 empty",
          mt_ordinal(0) < 0 && mt_ordinal(1) == 0 && !strcmp(name, "LONGLEAD") && mix_level(0) == 37);
    /* A rename in the editor must not move an explicitly placed track. */
    mt_mix_set(0, 100);
    unsigned at = eng_rec_at(pv_bin, pv_len, eng_steps_module(0));
    memcpy(pv_bin + at + eng_rec_size(pv_bin, at) - STEPS_NDATA, "TRACK 1", TRACK_NAME_MAX);
    int loaded = !eng_load(pv_bin, pv_len);
    pv_gen++;
    panel_patch_follow();
    check("Saved black 2 takes precedence over the name TRACK 1 at unity",
          loaded && mt_ordinal(0) < 0 && mt_ordinal(1) == 0 && mix_level(0) == 100);
}

static void mt_capacity_instruments(void)
{
    static uint8_t before[sizeof pv_bin];
    int maps[MT_SOURCES];
    for (unsigned slot = 0; slot < MT_SOURCES; slot++) {
        if (!mt_name(slot)) continue;
        if (ct_load_factory(mt_name(slot))) {
            check("Original factory patch loads for the keyboard comparison", 0);
            return;
        }
        maps[slot] = seq_map() >= 0;
    }
    if (!mt_capacity_empty()) {
        check("Single-track instrument browser starts from an empty patch", 0);
        return;
    }
    ct_pick_track(0);
    const uint32_t note = NW(2, 1, 36, 97, 0);
    eng_steps_set_notes(seq_module(), &note, 1);
    int turns = 1;
    for (unsigned slot = 0; slot < MT_SOURCES; slot++) {
        const char *name = mt_name(slot);
        if (!name)
            continue;
        char what[96];
        snprintf(what, sizeof what, "ENV + PRESET installs %s alone and keeps the track's phrase", name);
        uint32_t len = pv_len;
        memcpy(before, pv_bin, len);
        ct_down(BTN_ENV);
        enc(6, turns);
        int preview = msg_until && !strcmp(msg_text, name) && pv_len == len && !memcmp(before, pv_bin, len);
        ct_up(BTN_ENV);
        const char *label = mt_label(0);
        int installed = label && !strcmp(label, name);
        check(what, preview && installed && eng_steps_count() == 1 && mt_focus_key() == 0
              && mt_tone_device() >= 0 && (seq_map() >= 0) == maps[slot]
              && eng_steps_note(seq_module(), 2, 36) == note && sr_notes(seq_module()) == 1);
        /* A refusal leaves the dial at the previous sound. Still exercise the rest of the catalogue. */
        turns = installed ? 1 : turns + 1;
    }
    uint32_t len = pv_len;
    memcpy(before, pv_bin, len);
    int tone = mt_tone_device();
    uint32_t params = ct_params();
    tap(BTN_PLAY);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("A swap during playback is refused without changing the instrument, music or save image",
          eng_transport_running() && msg_until && !strcmp(msg_text, "STOP BEFORE SWAPPING")
          && pv_len == len && !memcmp(before, pv_bin, len) && mt_focus_key() == 0
          && tone >= 0 && mt_tone_device() == tone && ct_params() == params
          && eng_steps_note(seq_module(), 2, 36) == note);
    tap(BTN_PLAY);
}

/* The factory mixer's eight tracks share audio paths. A ninth track doesn't
 * own any of them, even when we later replace or delete its instrument. */
static void mt_capacity_shared(void)
{
    if (ct_load_factory("SCROUNGE") || eng_steps_count() != 8) {
        check("Shared mixer fixture loads", 0);
        return;
    }
    int modules = eng_nmodules(), cables = eng_ncables();
    uint32_t note = mt_capacity_note(3);
    eng_steps_set_notes(eng_steps_module(0), &note, 1);
    eng_song_put(0, 0, 1, 0);
    ct_pick_track(8);
    int added = eng_steps_count() == 9 && mt_focus_key() == 8 && mt_tone_device() < 0
             && eng_nmodules() == modules + 1 && eng_ncables() == cables + 1;
    check("An empty track can sit beside a shared mixer", added);
    if (!added) return;
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    check("The independent track can take an instrument", mt_tone_device() >= 0 && eng_steps_count() == 9);
    mt_delete(8);
    check("Removing just the independent track preserves the shared mixer, notes and song",
          eng_steps_count() == 8 && eng_nmodules() == modules && eng_ncables() == cables
          && eng_steps_note(eng_steps_module(0), 3, 51) == note && eng_song_get(0, 0) == 1);
    mt_delete(0);
    check("Removing one of the shared tracks is refused without changing its music",
          !strcmp(msg_text, "CAN'T SEPARATE TRACK") && eng_steps_count() == 8 && eng_ncables() == cables
          && eng_steps_note(eng_steps_module(0), 3, 51) == note && eng_song_get(0, 0) == 1);
}

static void mt_capacity_turn_to(const char *name)
{
    ct_down(BTN_ENV);
    for (int i = 0; i < MT_SOURCES; i++) {
        enc(6, 1);
        if (!strcmp(msg_text, name)) break;
    }
    ct_up(BTN_ENV);
}

/* Try a second large kit, not the smallest instrument we hope to fit next.
 * The first kit's measured cost excludes the already present Steps module. */
static void mt_capacity_overflow(const char *name, int cost)
{
    ct_pick_track(4);
    if (eng_steps_count() != 5 || mt_focus_key() != 4 || mt_tone_device() >= 0) {
        check("Black 5 adds a silent track beside the four instruments", 0);
        return;
    }
    int over = eng_nmodules() + cost - (int)ENG_MAX_MODULES;
    char expected[40];
    snprintf(expected, sizeof expected, "NEED %d MORE MODULES", over);
    uint32_t generation = eng_generation(), len = pv_len;
    uint8_t before[sizeof pv_bin];
    memcpy(before, pv_bin, len);
    mt_capacity_turn_to(name);
    check("An oversized fifth instrument shows how many modules to free on the panel",
          over > 1 && msg_until && !strcmp(msg_text, expected) && on_screen("NEED") && on_screen("MODULES"));
    check("The refusal leaves the loaded graph, selected silent track and save image intact",
          eng_generation() == generation && mt_focus_key() == 4 && mt_tone_device() < 0
          && pv_len == len && !memcmp(before, pv_bin, len));
    tap(BTN_PLAY);
    int32_t l[128], r[128];
    int audio = 0;
    for (int b = 0; b < 32 && !audio; b++) {
        eng_render(l, r, 128);
        for (int i = 0; i < 128; i++) audio |= l[i] | r[i];
    }
    check("PLAY still sounds the original phrases", eng_transport_running() && audio);
    tap(BTN_PLAY);
}

/* Use the same turns as the panel, not a prebuilt multitrack graph. */
static void mt_capacity_four(void)
{
    static const char *const names[] = { "MONOLITH D", "HERA 6", "VERONA DRUM 1" };
    static const char *const orders[] = { "0012", "0021", "0102", "0120", "0201", "0210",
                                         "1002", "1020", "1200", "2001", "2010", "2100" };
    for (unsigned k = 0; k < sizeof orders / sizeof *orders; k++) {
        const char *order = orders[k];
        int ok = !ct_load_factory(names[order[0] - '0']), cost = 0;
        for (int t = 0; ok && t < 4; t++) {
            const char *name = names[order[t] - '0'];
            ct_pick_track(t);
            if (t) {
                int before = eng_nmodules();
                mt_capacity_turn_to(name);
                cost = eng_nmodules() - before;
            }
            uint32_t note = mt_capacity_note(t);
            /* The initial patch displays its own card name (VERONA DRUM1),
             * not the browser's slot label (VERONA DRUM 1). */
            ok = mt_focus_key() == t && mt_tone_device() >= 0 && (!t || (mt_label(t) && !strcmp(mt_label(t), name)));
            if (ok) eng_steps_set_notes(seq_module(), &note, 1);
        }
        ok = ok && host_steps_sync() && !eng_load(pv_bin, pv_len) && eng_steps_count() == 4 && !eng_wt_short();
        for (int t = 0; ok && t < 4; t++)
            ok = eng_steps_note(eng_steps_module(t), t, 48 + t) == mt_capacity_note(t);
        char what[104];
        snprintf(what, sizeof what, "Two Monoliths, Hera and Verona via ENV, order %s, reload with four phrases", order);
        check(what, ok);
        if (ok && !k) mt_capacity_overflow(names[order[3] - '0'], cost);
    }
}

static void mt_capacity_five(const char *last)
{
    const char *const names[] = { "MONOLITH D", "MONOLITH D", "HERA 6", "VERONA DRUM 1", last };
    int ok = !ct_load_factory(names[0]);
    for (int t = 0; ok && t < 5; t++) {
        ct_pick_track(t);
        if (t) mt_capacity_turn_to(names[t]);
        ok = mt_focus_key() == t && mt_tone_device() >= 0 && (!t || (mt_label(t) && !strcmp(mt_label(t), names[t])));
        uint32_t note = mt_capacity_note(t);
        if (ok) eng_steps_set_notes(seq_module(), &note, 1);
    }
    ok = ok && host_steps_sync() && !eng_load(pv_bin, pv_len) && eng_steps_count() == 5 && !eng_wt_short();
    for (int t = 0; ok && t < 5; t++)
        ok = eng_steps_note(eng_steps_module(t), t, 48 + t) == mt_capacity_note(t);
    char what[96];
    snprintf(what, sizeof what, "Two Monoliths, Hera, Verona and %s via ENV reload with five phrases", last);
    check(what, ok);
    if (!ok) return;
    int six = 0;
    for (int g = 0; g < POLY_MAX_GROUPS; g++)
        six |= eng_poly_get(g, ENG_POLY_PARTS) == 6;
    check("Hera still has six voices", six);
    for (int t = 0; t < 5; t++) mix_set(t, t == 4 ? 100 : 0);
    eng_transport(1);
    int32_t l[128], r[128];
    int heard = 0;
    for (int b = 0; b < 300; b++) {
        eng_render(l, r, 128);
        if (b > 32)
            for (int i = 0; i < 128; i++) heard |= l[i] || r[i];
    }
    eng_transport(0);
    for (int t = 0; t < 5; t++) mix_set(t, 100);
    check("The fifth track plays by itself after reload", heard);
    if (!strcmp(last, "SILVER BOX")) {
        ct_pick_track(5);
        mt_capacity_turn_to("IO 4");
        uint32_t note = mt_capacity_note(5);
        ok = mt_tone_device() >= 0 && mt_label(5) && !strcmp(mt_label(5), "IO 4");
        if (ok) eng_steps_set_notes(seq_module(), &note, 1);
        ok = ok && host_steps_sync() && !eng_load(pv_bin, pv_len) && eng_steps_count() == 6;
        for (int t = 0; ok && t < 6; t++)
            ok = eng_steps_note(eng_steps_module(t), t, 48 + t) == mt_capacity_note(t);
        check("IO 4 after Silver Box preserves all six phrases across reload", ok);
        if (!ok) return;
        /* Fill the remaining bytes with real page edits. An accepted turn must
         * reach the stored record, not just the sounding engine. */
        unsigned accepted = 0, refused = 0;
        pages_ensure();
        for (unsigned d = 0; d < pg_ndev; d++)
            for (unsigned g = 0; g < pg_dev[d].npg; g++) {
                pages_focus(d, g);
                loop();
                const ppage_t *pg = &pg_page[pg_dev[d].pg0 + g];
                for (unsigned k = 0; k < pg->nrows; k++) {
                    unsigned m = pg->mod[k], j = pg->par[k], mod, par;
                    int32_t v;
                    if (m >= eng_nmodules() || j >= 32 || eng_tempo_row(m, j)) continue;
                    int32_t old = eng_get_param(m, j);
                    msg_text[0] = 0;
                    if (!pages_map_move(m, j, 22821, 0, &mod, &par, &v)) {
                        if (!strcmp(msg_text, "PATCH FULL: NO CHANGE")) {
                            refused++;
                            ok &= eng_get_param(m, j) == old;
                        }
                        continue;
                    }
                    accepted++;
                    unsigned at = eng_rec_at(pv_bin, pv_len, mod);
                    ok &= at && par < eng_rec_npar(pv_bin, at) && eng_rec_get(pv_bin, at, par) == v;
                }
            }
        check("Six-track edits persist or clearly refuse without changing the sound",
              ok && accepted && refused && !eng_load(pv_bin, pv_len));
        return;
    }
    if (!strcmp(last, "VERNON 100")) {
        int modules = eng_nmodules();
        ct_pick_track(8);
        int added = eng_steps_count() == 6 && mt_focus_key() == 8 && mt_tone_device() < 0
                 && eng_nmodules() == modules + 1;
        check("A sparse silent track fits beside the wide five-instrument patch", added);
        if (!added) return;
        mt_delete(8);
        ok = eng_nmodules() == modules && host_steps_sync() && !eng_load(pv_bin, pv_len)
          && eng_steps_count() == 5;
        for (int t = 0; ok && t < 5; t++)
            ok = eng_steps_note(eng_steps_module(t), t, 48 + t) == mt_capacity_note(t);
        check("Deleting the silent track keeps all five phrases on reload", ok);
    }
    if (eng_nmodules() > ENG_NMOD8_MAX) {
        ct_pick_track(4);
        mt_capacity_turn_to("SILVER BOX");
        ok = mt_label(4) && !strcmp(mt_label(4), "SILVER BOX") && pv_bin[1] < ENG_NMOD9
          && host_steps_sync() && !eng_load(pv_bin, pv_len) && eng_steps_count() == 5;
        for (int t = 0; ok && t < 5; t++)
            ok = eng_steps_note(eng_steps_module(t), t, 48 + t) == mt_capacity_note(t);
        check("Swapping back to a smaller instrument preserves all phrases in the older format", ok);
    }
}

static void mt_capacity_swap(void)
{
    if (ct_load_factory("MONOLITH D")) {
        check("Load Monolith for the track edit test", 0);
        return;
    }
    ct_pick_track(0);
    int arp = eng_find(T_ARP), harm = eng_find(T_HARM);
    unsigned effects = eng_fx_count();
    eng_set_param(arp, ARP_P_MODE, ENG_ONE);
    m1_patch_param(arp, ARP_P_MODE, ENG_ONE);
    eng_set_bypass(harm, 0);
    m1_patch_bypass(harm, 0);
    eng_fx_set(0, 1);
    const uint8_t *targets;
    unsigned n = eng_fx_targets(0, &targets);
    for (unsigned i = 0; i < n; i++) m1_patch_bypass(targets[i], 0);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    int changed = mt_label(0) && !strcmp(mt_label(0), "ORACLE V");
    check("Replacing Monolith with Oracle preserves the active insert and both player edits on reload",
          changed && !eng_load(pv_bin, pv_len) && effects == eng_fx_count() && eng_fx_on(0)
          && eng_get_param(eng_find(T_ARP), ARP_P_MODE) == ENG_ONE && !eng_bypass(eng_find(T_HARM)));
}

static void mt_capacity_seeds(void)
{
    if (ct_load_factory("SILVER BOX")) {
        check("Load Silver Box before the seeded track", 0);
        return;
    }
    ct_pick_track(1);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    int positions[32], same = eng_steps_count() == 2 && mt_tone_device() >= 0;
    int16_t tolerance[4];
    for (unsigned pass = 0; same && pass < 3; pass++) {
        if (pass == 1) {
            ct_pick_track(0);
            mt_delete(0);
        }
        if (pass == 2 && (!host_steps_sync() || eng_load(pv_bin, pv_len))) {
            same = 0;
            break;
        }
        int mod = eng_steps_module(pass ? 0 : 1);
        if (mod < 0 || eng_steps_count() != (pass ? 1 : 2)) {
            same = 0;
            break;
        }
        const inst_t *it = &inst_pool[E.node[mod].inst0];
        for (int k = 0; k < 32; k++) {
            int pos = steps_pos_at(it, 16, 3, k, 0);
            if (!pass) positions[k] = pos;
            else same &= positions[k] == pos;
        }
        int osc = eng_nmodules() - 1;
        while (osc >= 0 && eng_type(osc) != T_OSC) osc--;
        if (osc < 0) { same = 0; break; }
        const int16_t *tol = inst_pool[E.node[osc].inst0].s.osc.tol;
        if (!pass) memcpy(tolerance, tol, sizeof tolerance);
        else same &= !memcmp(tolerance, tol, sizeof tolerance);
    }
    check("Deleting an earlier instrument keeps random step order and oscillator tolerances through reload", same);
}

static void mt_capacity_rack(void)
{
    if (ct_load_factory("SILVER BOX")) {
        check("Load Silver Box for compact FX", 0);
        return;
    }
    ct_pick_track(1);
    ct_down(BTN_ENV);
    enc(6, 1);
    ct_up(BTN_ENV);
    uint32_t switches = host_drw_switches;
    later(PAL_REFUSE_GAP_MS + 1);
    pal_next = 1;
    tap(BTN_ACC);
    check("Opening dry FX leaves the queued palette switch in place",
          pal_next == 1 && !strcmp(msg_text, MSG_PAL_NO_EDIT) && host_drw_switches == switches && !eng_fx_count());
    pal_next = PAL_NONE;

    m1_live(0);
    tap(BTN_ACC);
    check("Live refuses to add the complete factory rack on FX",
          !strcmp(msg_text, "FINISH OTHER EDIT") && !eng_fx_count() && mt_panel_home(1, "MONOLITH D"));
    enc(6, 1);
    check("Live still loads a dry preset in place", !strncmp(msg_text, MSG_PRESET, sizeof MSG_PRESET - 1u) && !eng_fx_count());
    uint32_t params = ct_params();
    enc(6, 1);
    check("Live refuses a wet preset that would rebuild the compact rack",
          !strcmp(msg_text, "FINISH OTHER EDIT") && host_drw_switches == switches && !eng_fx_count() && ct_params() == params);
    later(LIVE_HOLD_MS + 100);
    enc(6, 1);
    check("The same turn adds the wet insert after Live ends", eng_fx_count() == 1 && eng_fx_on(0));
    m1_live(0);
    tap(BTN_ACC);
    check("Live can visit an existing insert", eng_fx_count() == 1 && pg_cur_dev == pages_dev_of(eng_fx_device(0)));
    later(LIVE_HOLD_MS + 100);
}

static void mt_capacity_suite(void)
{
    cfg.layout = 1;
    mt_capacity_keys();
    mt_capacity_named();
    mt_capacity_instruments();
    mt_capacity_shared();
    mt_capacity_four();
    mt_capacity_five("SILVER BOX");
    mt_capacity_five("MONOLITH D");
    mt_capacity_five("SHUSH 101");
    mt_capacity_five("SALLEN 20");
    mt_capacity_five("WANDERER");
    mt_capacity_five("VERNON 100");
    mt_capacity_five("IO 4");
    mt_capacity_seeds();
    mt_capacity_swap();
    mt_capacity_rack();
    ct_reset();
    cfg.layout = 0;
}
