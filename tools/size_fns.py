#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# Modified for Matryoshka (glvno): the audio path for speed, the rest for size (#798).
"""Keep the audio path separate from main-loop size optimizations (tools/build.py).

build.py emits LLVM IR without running the optimizer. The layout chooses the baseline for both passes:
-O2 on LEGACY, -Oz on both MODERN layouts. Identify everything the audio interrupt can run (SPEED_ROOTS,
functions and tables reachable from them, plus LIBCALLS), so the main-loop linkage, branch layout and
inlining changes stay off that path. Function attributes here can request smaller code, not undo the
baseline size setting. JieLi clang 4 lacks '#pragma clang attribute', hence the IR round trip.
RAM code (.ram_text: the flash driver, run with the flash off; .c1_text: the second core's waiting loop) keeps
'optsize' even when the interrupt reaches it: build.py checks it calls nothing and reads no flash address, and inlining
at -O2 could break that.
  size_fns.py IN.ll OUT.ll"""
import re
import struct
import sys
from pathlib import Path

SPEED_ROOTS = ("fm1_alnk0_irq",)                 # hal/fm1_isr.S isr_alnk0 -> audio.c: the render, the mix, USB audio
# the compiler's helpers (64-bit division: div64.c; block copies: libc.c): the audio path calls them without naming them
# in the IR
LIBCALLS = ("__udivmoddi4", "__udivdi3", "__umoddi3", "__divdi3", "__moddi3", "memcpy", "memset")
# the hot code build.py moves to RAM (FAST_TEXT, passed on the command line) stays at -Os: no -Oz (minsize), linkage
# kept. The two other interrupts (the USB poll and panel scan, the second core's handshake) and what they reach off the
# audio path are at -Oz like the main loop (D-1136, #1904: 448 B; their time moved within 3 % either way, about 4 % of
# core 0), and keep their audio-path helpers at -O2 (TIMING_ROOTS).
# What FAST_TEXT's main-loop functions call (the editor link behind host_poll, panel_key, the stores, the menus), even
# directly, is main-loop code like the rest of the UI, at -Oz (#1904: 17 KB, then 1 KB more for the direct callees,
# D-1133: a callee at -Oz changes its caller's register use, here only in main-loop code); FAST_TEXT's audio and
# interrupt functions call only code the audio path or the interrupts reach. The patch load (eng_load and its reach) is
# at -Oz too (1.8 KB, D-1134: about 2 % more time to load a patch, which a palette switch's gap is). OS_KEEP's root keeps
# all its reach at -Os: the firmware update's session
TIMING_ROOTS = ("fm1_timer5_irq", "fm1_timer2_irq")
OS_KEEP = ("ota_session",)
# named by the assembly (crt0.S, hal/*.S; the Bluetooth interrupts' stubs in hal/fm1_ble.h): external, or the compiler
# would drop them
ASM_ENTRIES = ("fm1_cstart", "fm1_timer5_irq", "fm1_timer2_irq", "fm1_alnk0_irq", "fm1_fault_c", "fm1_c1_main",
               "ble_wl82_event_irq", "ble_wl82_rx_irq")
# static functions on the audio path or in FAST_TEXT's reach that the main loop calls too and that -Os inlined into every
# caller: -Oz callers would keep an out-of-line copy, and the audio path's or FAST_TEXT's callers, losing the inliner's
# last-call bonus, would call it. Found by comparing every function reachable from the three interrupts and from
# FAST_TEXT, instruction for instruction, with the build before -Oz (CI runs 47048709739, 47050097021, 47054924637:
# eng_render and eng_lane_run then called fm1_cpu1_wait, eng_records_end eng_rec_ok).
# KEEP_CALLERS: its callers stay at -Os ('alwaysinline' on fm1_cpu1_wait stops eng_render inlining eng_lane_wait, run
# 47057933269); ALWAYS_INLINE: its calls from the interrupts' reach and from FAST_TEXT's functions themselves are marked
# 'alwaysinline' (callers kept at -Os cost 1.3 KB, run 47056571251; inlined in all of FAST_TEXT's reach 1.9 KB, 47060474678)
KEEP_CALLERS = ("fm1_cpu1_wait",)
ALWAYS_INLINE = ("eng_rec_ok",)
IR_CALL = re.compile(r"\bcall [^\n@]*@(" + "|".join(ALWAYS_INLINE) + r")\(")


def inline_calls(body):
    """body with every call to an ALWAYS_INLINE function marked 'alwaysinline' (after its argument list)"""
    out, at = [], 0
    for m in IR_CALL.finditer(body):
        depth, i = 1, m.end()
        while depth:
            depth += {"(": 1, ")": -1}.get(body[i], 0)
            i += 1
        out += [body[at:i], " alwaysinline"]
        at = i
    return "".join(out) + body[at:]


# on the audio path but built for size anyway, and out of line ('noinline', or their -O2 callers would inline them and
# compile them for speed). First the code no factory patch's audio time can feel (D-1131, cpu-survey-138): the 15 module
# kernels no factory patch uses, with the helpers only they call, and eq_design (the EQ's coefficients, on a change
# only); then the code run per event, not per sample (key, step, transport and note events). Then the factory patches'
# light module kernels, least audio time per byte freed first, and Math (D-1132, os-cpu-138): measured on the test FM-1,
# the 21 factory patches run 4.1 % faster in all with them built for size. The oscillators, filters, Select, Scale, VCA,
# envelopes (ADSR), Shape and Reverb stay at -O2: built for size they cost the oscillator-heavy patches 2-6 % (the two
# filters and the analog oscillator's FM path since D-1139, below). Then
# (D-1138, #1904: 0.9 KB) the audio-path functions no factory patch runs while notes are held (per-event code: the
# voices' note on / off, the arpeggiator's and harmonizer's notes, the quantizer's lookups; the palette fade, the morph's
# space, the link's ticks). Then (D-1139: 2.5 KB) the Multimode filter, the Ladder filter and the analog oscillator's FM
# path, which run on every sample: on the test FM-1 the 21 factory patches ran 0.3 % faster in all with them built for
# size, no patch more than 1.8 % either way. A name the audio path no longer reaches fails the build.
COLD = ("m_comp", "m_dx7", "m_eq", "m_euclid", "m_grain", "m_limit", "m_lpg", "m_range", "m_rateenv", "m_sampler",
        "m_shift", "m_shreg", "m_speak", "m_string", "m_stutil", "dx7_edge", "euclid_out", "smp_seek", "smp_dec",
        "smp_value", "eq_design",
        "dm_keys", "dm_keys_in", "key_sets", "steps_fire", "steps_feel", "nto_edge", "co_notes", "co_transport",
        "processor_keys", "processor_keys_in", "harm_chord_snapshot", "steps_thru_off", "steps_rec_at", "thru_put",
        "steps_keys",
        # (D-1132)
        "m_random", "m_esp", "m_ratio", "m_phaser", "m_logic", "m_vowel", "m_dyn", "m_mixer", "m_part", "m_arp", "m_fm1",
        "m_const", "m_pd", "m_drummap", "m_delay", "m_matrix", "m_pan", "m_glide", "m_modal", "m_steps", "m_xfade",
        "m_comb", "m_noise", "m_sh", "m_chorus", "m_env", "m_lfo", "m_math",
        # (D-1138)
        "pal_fade_half", "steps_sw_at", "steps_lead", "quant_find", "unison_switch", "group_off_mpe", "eng_samples_to",
        "harm_emit_on", "morph_unit", "mono_part", "nto_off", "dx7_outlevel", "harm_root_off", "arp_note_on", "para_w",
        "quant_scale", "smp_xip_piece", "lnk_tick_here", "arp_note_off", "nto_sweep", "harm_emit_off", "cab_scale",
        "sc_below", "qg_deg",
        # (D-1139)
        "m_filter", "m_ladder", "m_osc_ana",
        # Part flaws, step locks and the Reverb's cached decay gains, not per-sample work.
        "apply_flaws", "locks_step", "reverb_gains",
        # Keep the weighted sums and master EQ sample loop at -Os, not -Oz: their inner arithmetic stays inline.
        "meq_run", "meq_hz", "morph_value", "value_of", "unit_of", "reverb_empty", "eng_shed",
        "overload_watch", "sum_weighted", "m_fx", "group_cables",
        "osc_copies", "steps_write", "steps_drone_lives")
# A subset of the size-built functions uses -Oz rather than -Os (D-1140). Keep the same call boundaries:
# the COLD entry points stay out of line, their private helpers may still inline.
MIN_SIZE = frozenset((
    "m_string", "str_run", "eq_design", "eq_expm1", "m_shift", "smp_value", "smp_dec", "m_eq", "m_stutil",
    "m_shreg", "smp_xip_piece", "steps_fire", "steps_feel", "quant_find", "pal_fade_half", "mono_part", "key_sets",
    "steps_keys", "co_transport", "harm_intervals", "steps_hit", "steps_turn", "steps_hold", "m_steps",
    "apply_flaws", "locks_step", "reverb_gains", "dm_keys_in", "steps_thru", "steps_ff",
    # Share the stack setup, step events and constant-signal checks, not the per-sample arithmetic.
    "m_fx", "group_cables", "osc_copies", "steps_write", "steps_drone_lives", "m_mixer", "m_math", "m_xfade",
    # Delay's lower rates and Tape, including their fixed-time loops. Leave the normal-rate path at -Os.
    "dly_modes", "dly_slow", "slow_fast", "dly_tape", "tape_fast", "tape_loop",
    # Only when the master EQ changes or a Harmonizer key changes; no sample loops.
    "meq_hz", "harm_root_on_snapshot", "harm_root_off", "harm_voicing", "harm_inversion", "harm_buttons", "harm_locks",
    # Keep the same call boundaries for the wider graph build.
    "m_osc_ana", "osc_ana", "dly_glide", "m_lfo", "lfo_free", "m_dx7",
))

# The MODERN images also need space for the track and memory controls. Preserve
# the existing call boundaries: -Oz on these kernels and helpers, not on the
# oscillator's FM loop, analog multiplies or the dual-core handshake.
MODERN_AUDIO_SIZE = frozenset((
    "ad_find", "ad_table", "adsr_rates", "ana_init", "apply_cv_new", "arp_block", "arp_note_on", "cap_count",
    "ch_prepare", "ch_run_sweep", "ch_samples", "ctl_rate", "diode_run", "dx7_block", "dx7_core", "dx7_edge",
    "dx7_env_advance", "dx7_kernel", "dx7_loop", "dx7_note_compute", "dx7_operator", "dx7_osc_freq", "dx7_run",
    "env_rate_q8", "filter_one", "filter_run", "group_on_mpe", "group_on_t", "group_sum", "ladder_end", "ladder_run",
    "m_adsr", "m_crush", "m_filter", "m_glide", "m_ladder", "m_pan", "m_pd", "m_pulse", "m_quant", "m_rateenv",
    "m_select", "m_sh", "m_shape", "m_vowel", "meq_run", "meq_svf", "os_down", "os_up0", "os_up1", "osc_coast",
    "osc_runs", "part_quiet", "rate_env_sample", "render_route", "render_voice", "reverb_diffuse", "reverb_kernel",
    "reverb_samples", "shape_chain", "shape_run", "shape_still", "sig_points", "square_stack", "steps_key",
    "sum_bus", "sum_weighted", "svf_stagef", "unheard", "voice_cap",
))

# Helpers that clang still folds into the main loop, patch loader and message handlers at
# -Oz (#1904). Separate calls shorten live ranges and share function exits. Never impose these boundaries on an
# interrupt or change the code built for speed. Check both layouts when changing the list.
MAIN_OUTLINE = frozenset((
    "ble_poll", "ble_ll_hw_rx", "patch_boot", "po_tick", "seq_poll", "wt_build",
    "seq_solo_key", "seq_mute_key", "seq_copy_to",
    "sb_parse", "clk_in_take",
    "bufs_place", "fx_load", "idle_index", "rest_build", "sparse_build",
    "seq_track_knob", "pages_cc", "rdr_poll", "lrec_motion", "ds_older_vals", "splash_image", "seq_head",
    "drum_bank_step", "home_tap", "seq_clear_press", "song_del_press", "hl_join", "song_caps",
    "drw_capture", "drw_restore", "ds_link_write", "init_state", "mix_init", "reader_build", "vl_build",
    "ble_vm_scan", "ble_midi_enc_add", "bm_kind", "ble_scan_add", "bs_plan", "bs_point", "bsy_follow",
    "fm1_ble_rf_burst", "fm1_ble_rf_lut2", "fm1_ble_rf_wwg", "fm1_ble_vco_scan",
    "fm1_rf_cal_reg", "fm1_rf_cal_scan", "fm1_rf_cal_win", "fm1_rfc_midbank",
    "ble_ad_parse", "ble_hw_conn_start", "ble_ll_hw_tx", "fm1_ble_rf_init", "lk_idle", "c1_sum", "smp_cmd_put",
    "arena_ports", "cab_index", "sch_copies", "eng_slim", "dx7_unpack", "fx_page_valid",
    "drw_remap", "drw_settings", "dp_more_set", "dp_user_listed", "fc_released", "sl_scan", "pal_capture",
    "panel_encoders", "bind_if", "dx7_turn", "pages_turn", "pl_load_entry", "m1_row_more", "sandbox_knob", "sr_knob",
    "eng_steps_time_set", "seq_lrec_poll", "seq_resize_press", "seq_value", "grid_row", "eff_now", "sb_head",
    "header_draw_now", "perf_key_label",
    "ann_later", "arena_nodes", "bs_time_of", "bu_run", "dp_pattern_payload", "drw_claim", "drw_rec_del",
    "ds_link_get", "fc_preset_tab", "ldr_rec_crc16", "lk_pal_frame", "ll_rx_ctrl", "m1_track_frame", "m1_unpack7",
    "out_read", "pal_now_payload", "pt_blank", "rest_type", "seq_grid_state", "seq_pattern_keep",
    "seq_row_step", "smp_begin", "song_poll", "undo_song_put", "vm_slot",
    "gl_exits", "menu_knobs", "eng_steps_ht", "eng_steps_input_notes", "eng_harm_name", "map_bar",
    # Share the patch loader's harmonic sums and sample writes across wavetable levels, not the audio lookup.
    "wt_terms", "wt_put",
))
# Both MODERN layouts compile the track builder and its controls; LEGACY compiles neither.
# cap_build and eng_set_range exist in all three, but outlining them grows LEGACY's patch loader and message handler.
MODERN_OUTLINE = frozenset((
    "mt_buttons", "mt_cables", "mt_card_devices", "mt_cards", "mt_core", "mt_extra", "mt_groups", "mt_music",
    "mt_owners", "mt_page", "mt_processor_owner", "mt_project", "mt_rack", "mt_turn",
    "dev_key", "perf_draw", "perf_knobs", "song_copy_to", "song_knobs_m", "sr_jump", "vp_move",
    "eng_track_key", "help_tabs_row", "mt_plan_build", "song_cue_key", "song_leds",
    "erase_key_down", "hand_take", "mt_partition", "vp_copy_to", "cap_build", "eng_set_range",
    "seq_pattern_load", "song_loop_key", "cpu_poll", "song_take_tap",
    "bank_add", "pt_claim", "mem_how", "seq_leds", "help_quick_draw", "lk_ts_frame", "bind_match",
    "sr_rec_white", "pb_more", "mc_unpack", "mt_devices",
))
# For these main-loop functions -Os emits less code than -Oz. Keep internal linkage and let the compiler
# inline as usual; unlike OS_KEEP this does not change how their callees are compiled.
MAIN_OS = frozenset(("cap_w", "fa_scan", "groups_reset", "map_row_name"))

# In these MODERN main-loop functions, guide LLVM's block layout instead of leaving the fall-through to its
# default heuristics. These are size hints, not a measured execution profile. Each pair is the relative weight
# of the true and false edges of an unannotated conditional branch. For each pair, compile the same _size.ll
# with that weight on the eligible functions and compare .text.NAME sizes; keep a function's smallest result
# if it saves at least four bytes. Recheck the combined object: an inlining change can move bytes between sections.
MODERN_LAYOUT_WEIGHTS = {
    (1, 1): (
        "bind_if", "bind_knobs", "cab_reads", "coverage_row", "dashes_onto", "dn_rebase", "dn_update", "dp_dc_swap",
        "dp_room", "drum_list", "drw_capture", "drw_partial", "drw_poll", "drw_restore", "drw_switch",
        "eng_delay_allows", "eng_group_at", "eng_lock_get", "eng_records_end", "eng_song_delete",
        "eng_steps_cond_set", "eng_steps_overdub_at", "eng_steps_time_set", "eng_type_at", "factory_bank", "gl_exits",
        "head_row", "hears_main", "help_row", "keys_maps", "line_fit", "line_plan", "lock_drop", "m1_fact_commit",
        "m1_pat_load", "m1_slot_info", "m1_track_npar", "mc_unpack", "more_set", "mt_order", "mt_processor_owner",
        "mts_frame", "pages_dev_of", "pages_follow", "pages_select", "pages_turn", "pal_scene_pass",
        "pal_scene_resolve", "pl_doubled", "pl_locks_kept", "pl_name", "pl_rotate", "pl_shared", "pl_unmark",
        "preset_pattern_identity", "ps_check", "pt_blank", "pt_emit", "pt_needed", "pt_write", "reader_build",
        "sched_off", "seq_grid_unframe", "sl_twin", "smp_cmd_put", "song_knobs_m", "sr_step_main", "toggles_sync",
        "undo_restore", "wt_build",
    ),
    (10, 11): (
        "dp_current", "dp_fits", "ds_older_vals", "line_lay", "mt_map_part", "pal_presets_into", "pal_scene_load",
        "panel_status", "pattern_choose", "pb_page_row", "perf_select", "pt_scan", "sch_order", "sched_build",
        "seq_head", "undo_capture", "vp_move",
    ),
    (11, 10): (
        "bind_match", "dev_text", "eng_cables_checked", "eng_lock_set", "eng_rack_end", "hl_rows", "idle_index",
        "m1_pat_del", "m1_steps_write", "mem_page", "mt_page", "pl_double", "pl_load_shape", "sch_best", "sch_plan",
        "seq_timing", "voices_kept", "vp_shift_note",
    ),
    (2, 3): (
        "cab_next", "cab_open", "cap_build", "dp_pattern_tracks", "lrec_motion", "mt_text", "po_tick",
        "seq_key",
    ),
    (3, 2): (
        "ds_check", "ds_fx_binding", "eng_can_wide", "eng_extras_end", "hl_entries", "mt_core", "mt_load_rack",
        "mt_partition", "panel_key", "seq_copy_to", "trk_put_at", "vl_build",
    ),
    (1, 2): (
        "arena_ports", "dp_entry", "drw_cab_put", "drw_input", "drw_page_fix", "drw_remap", "eng_b_at", "eng_fx_set",
        "eng_links_end", "eng_names_end", "eng_preset_param", "eng_undo_swap", "fs_slot_presets", "fx_sel_at",
        "hl_keys", "mt_cables", "mt_change", "pal_scene_names", "pal_title", "patch_boot", "pl_set_link",
        "pl_settings_now", "pl_step_transfer", "pt_read_at", "sch_cost", "seq_solo_key", "smp_count", "smp_whole",
        "sr_write",
    ),
    (2, 1): (
        "bu_is", "buf_take", "dp_pb_open", "drw_ends", "drw_extra_fix", "eng_cable_bytes", "eng_fx_on",
        "eng_fx_targets", "eng_side_word", "eng_upgrade", "fc_pattern", "foot_row", "fx_button", "glyph_row",
        "hears_trk", "m1_handle", "map_learnable", "mt_device", "mt_mix_track", "mt_project", "pages_row",
        "pal_check", "pat_put", "pb_name", "perf_draw", "pg_track_mod", "pl_apply_on", "pl_encode_on", "ps_head_ok",
        "ps_slots_for", "pt_find_many", "pt_iter", "rdr_row", "rest_from", "row_find", "row_set_by", "sb_part",
        "setting_bar", "sl_scan", "sl_store",
    ),
    (1, 3): (
        "ds_walk", "head_widths", "song_grid", "sr_pitch_edit", "wt_terms",
    ),
    (3, 1): (
        "bar_row", "eng_val_at", "mt_card_list", "mt_rack", "mt_recipe", "pal_prepare", "smp_scan", "wt_load",
    ),
    (1, 4): (
        "drw_mod_add", "drw_settings", "ds_fx_mask", "hl_legend", "menu_value", "pal_capture", "sb_parse",
        "seq_clear_all", "seq_lrec_turn", "song_take_add",
    ),
    (4, 1): (
        "cab_feed", "dp_save", "drw_preset", "eng_flags_ok", "eng_slim", "fx_page_valid", "help_sheet_modern",
        "help_tabs_row", "hv_krow_sig", "knob_row", "line_turn", "m1_diag", "pl_gc", "ps_store", "row_show",
        "seq_track_knob", "setting_step", "trk_copy", "value_parts",
    ),
    (1, 9): (
        "dp_rows", "drw_parse", "drw_shift", "fx_effect", "grid_row", "m1_patch_att", "text_at", "two_readers",
        "view_draw",
    ),
    (9, 1): (
        "bufs_place", "dp_take", "drw_rec_del", "eng_buttons", "m1_patch_links", "pal_scene_request", "param_turn",
        "text_bcn",
    ),
    (1, 100): (
        "m1_pat_list", "m1_sandbox", "menu_fire", "pages_track_home", "row_room", "set_bypass", "sr_start",
    ),
    (100, 1): (
        "bank_add", "eng_keep_identity", "eng_locks_pattern", "fs_factory", "pages_draw", "pages_ensure",
        "pages_lock_turn", "pages_now", "pal_preset", "seq_grid_paint",
    ),
}
IR_BRANCH = re.compile(r"^  br i1 %\d+, label %\d+, label %\d+$", re.M)

KEEP_SIZE_SECTIONS = (".ram_text", ".c1_text")
IR_DEF = re.compile(r"^(define [^\n]*?@\"?([\w.$]+)\"?\([^\n]*\)(?: unnamed_addr| local_unnamed_addr)?)( #\d+[^\n]*\{)$",
                    re.M)
IR_BODY = re.compile(r"^define [^\n]*?@\"?([\w.$]+)\"?\((.*?)^\}", re.M | re.S)
IR_GLOBAL = re.compile(r"^@\"?([\w.$]+)\"? = ([^\n]*)$", re.M)
IR_REF = re.compile(r"@\"?([\w.$]+)\"?")


def speed_set(ir, roots=SPEED_ROOTS + LIBCALLS):
    """the functions the audio interrupt (or the given roots) can run: SPEED_ROOTS and every function their bodies call
    or name, also through a table that names it (a pointer taken counts as called); from the unoptimised IR, before
    inlining (a superset)"""
    body = {m.group(1): m.group(2) for m in IR_BODY.finditer(ir)}
    table = {m.group(1): m.group(2) for m in IR_GLOBAL.finditer(ir)}
    seen, todo, fns = set(), [r for r in roots if r in body], set()
    missing = [r for r in SPEED_ROOTS + TIMING_ROOTS if r not in body]
    if missing:
        raise SystemExit(f"size_fns: no definition of {', '.join(missing)} in the IR")
    while todo:
        f = todo.pop()
        if f in seen:
            continue
        seen.add(f)
        if f in body:
            fns.add(f)
        todo += [g for g in IR_REF.findall(body.get(f) or table.get(f, "")) if g not in seen and (g in body or g in table)]
    return fns


def cold_closure(ir, speed, timing, external):
    """the audio-path helpers only COLD code calls (directly or through such helpers): built for size too. At -O2 the
    pipeline simplifies a function (unrolls its loops) before the inliner copies it into its callers, so a COLD caller
    would otherwise inline the helper's speed build (os-cpu-138: 3.5 KB with the COLD list of #1764). A helper a table
    names or another interrupt's code calls keeps -O2."""
    callers = {}
    for m in IR_BODY.finditer(ir):
        if m.group(1) in speed or m.group(1) in timing:
            for g in set(IR_REF.findall(m.group(2))):
                callers.setdefault(g, set()).add(m.group(1))
    tabled = {g for m in IR_GLOBAL.finditer(ir) for g in IR_REF.findall(m.group(2))}
    cold, closure = set(COLD), set()
    while True:
        more = {f for f in speed - cold - closure - tabled - external - set(SPEED_ROOTS)
                if callers.get(f) and callers[f] <= cold | closure}
        if not more:
            return closure
        closure |= more


# the variables the compiler merged into blocks (its GlobalMerge pass: .L_MergedGlobals, one base address for many) get
# 16-byte alignment only for being larger than 16 B, which leaves up to 12 B of RAM unused after each of the ~25 blocks;
# no member asks more than 4 (the machine has no wider access). build.py sets each block's section to its members' largest
# alignment (a piece of a split variable, its variable's), at least 4 (the compiler may have counted on a word-aligned
# base), ~100 B of .bss+.data less
IR_ALIGN = re.compile(r", align (\d+)$")
MERGED_MIN_ALIGN = 4


def elf_object(obj):
    """an ELF32 little-endian object's section names and its symbols as (name, section index), symbol table order"""
    b = Path(obj).read_bytes()
    shoff, = struct.unpack_from("<I", b, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", b, 0x2E)
    if b[:6] != b"\x7fELF\x01\x01" or shnum == 0:
        raise SystemExit(f"size_fns: {obj} is not a little-endian ELF32 object with its section count in the header")
    sh = [struct.unpack_from("<10I", b, shoff + i * shentsize) for i in range(shnum)]

    def name(strtab, at):
        start = sh[strtab][4] + at
        return b[start:b.index(b"\0", start)].decode()
    names = [name(shstrndx, s[0]) for s in sh]
    tab = next(i for i, s in enumerate(sh) if s[1] == 2)   # SHT_SYMTAB
    syms = [(name(sh[tab][6], st_name) if st_name else "", shndx)
            for st_name, _, _, _, _, shndx in struct.iter_unpack("<IIIBBH", b[sh[tab][4]:sh[tab][4] + sh[tab][5]])]
    return b, sh, names, syms


def merged_align(obj, ir):
    """llvm-objcopy's --set-section-alignment arguments for the GlobalMerge blocks' sections of the object `obj` (ELF32,
    little-endian, -fdata-sections) compiled from the IR `ir`: each to its members' largest alignment in the IR, at
    least MERGED_MIN_ALIGN; a block with a member the IR does not name an alignment for is left as it is"""
    _, sh, names, syms = elf_object(obj)
    merged = {i: n for i, n in enumerate(names) if ".L_MergedGlobals" in n}
    align = {m.group(1): IR_ALIGN.search(m.group(2)) for m in IR_GLOBAL.finditer(ir)}
    members = {i: [] for i in merged}
    for sym, shndx in syms:
        if shndx in members and sym:
            members[shndx].append(sym)

    def of(m):                                          # (a piece of a variable the optimizer split, cfg.3: at most its
        while m not in align and re.search(r"\.\d+$", m):   # variable's alignment)
            m = m[:m.rindex(".")]
        return align.get(m)
    out = []
    for i, n in merged.items():
        got = [of(m) for m in members[i] if not m.startswith(".L")]
        if not got or None in got:
            continue
        want = max(MERGED_MIN_ALIGN, *(int(a.group(1)) for a in got))
        if want < sh[i][8]:
            out.append(f"--set-section-alignment={n}={want}")
    return out


# A call reaches 4 MiB either way (the pi32v2's 23-bit call, in half-words), and the code that build.py runs from RAM
# (FAST_TEXT: .fast_text, in NOINIT at 0x01C7C000..) sits 3.5 MiB below the flash's code (0x02000120..): a call between
# the two reaches only the first ~510 KB of .text, about all of it. build.py renames the code sections that call a
# FAST_TEXT function, or that a FAST_TEXT function calls, .text.near.NAME, and app.ld puts them first in .text, so the
# rest of the code can grow without a call to or from the RAM code going out of reach. Each relocation but an absolute
# word (R_PI32V2 5: an address, any distance) counts as a call
ABS32 = 5


def near_fast(obj, fast):
    """llvm-objcopy's --rename-section arguments that put .text.NAME as .text.near.NAME for every code section of `obj`
    (ELF32, -ffunction-sections, before FAST_TEXT's renames) that calls one of `fast` (the FAST_TEXT functions) or that
    one of them calls"""
    b, sh, names, syms = elf_object(obj)
    ram = {f".text.{f}" for f in fast}
    near = set()
    for s in sh:
        if s[1] != 4 or not names[s[7]].startswith(".text."):   # SHT_RELA, on a code section
            continue
        src = names[s[7]]
        for _, info, _ in struct.iter_unpack("<IIi", b[s[4]:s[4] + s[5]]):
            if info & 0xFF == ABS32:
                continue
            dst = names[syms[info >> 8][1]] if syms[info >> 8][1] < len(names) else ""
            if src != dst and dst.startswith(".text.") and (src in ram) != (dst in ram):
                near.add(dst if src in ram else src)
    return [a for n in sorted(near) for a in ("--rename-section", f"{n}=.text.near.{n[len('.text.'):]}")]


def main(src, dst, *keep_out):
    ir = Path(src).read_text()
    speed = speed_set(ir)
    lost = [f for f in COLD if f not in speed]
    if lost:
        raise SystemExit(f"size_fns: COLD names {', '.join(lost)}, which the audio path does not reach")
    timing = speed_set(ir, TIMING_ROOTS + tuple(keep_out))
    keep_callers = {m.group(1) for m in IR_BODY.finditer(ir) if not set(KEEP_CALLERS).isdisjoint(IR_REF.findall(m.group(2)))}
    timing |= keep_callers
    external = set(ASM_ENTRIES) | set(keep_out) | set(LIBCALLS)
    sized, ram, small, local = [], [], [], []
    closure = cold_closure(ir, speed, timing, external)   # (with all FAST_TEXT reaches: the audio path as before #1904)
    unexpected = MIN_SIZE.difference(COLD, closure)
    if unexpected:
        raise SystemExit(f"size_fns: not in COLD or its private helpers: {', '.join(sorted(unexpected))}")
    body = {m.group(1): m.group(2) for m in IR_BODY.finditer(ir)}
    if [f for f in OS_KEEP if f not in body]:
        raise SystemExit(f"size_fns: OS_KEEP names a function the IR does not define: {', '.join(OS_KEEP)}")
    timing = speed_set(ir, OS_KEEP) | set(keep_out) | keep_callers
    interrupts = speed_set(ir, TIMING_ROOTS)
    hot = speed | interrupts | set(keep_out)
    audio_size = MODERN_AUDIO_SIZE if "mt_build" in body else frozenset()
    unexpected = audio_size - (speed - timing - interrupts - external)
    if unexpected:
        raise SystemExit(f"size_fns: not an eligible audio helper: {', '.join(sorted(unexpected))}")
    outline = MAIN_OUTLINE | MODERN_OUTLINE if "mt_build" in body else MAIN_OUTLINE
    main_os = MAIN_OS | {"mt_card_list"} if "mt_build" in body else MAIN_OS
    layout, metadata = {}, []
    if "mt_build" in body:
        # New metadata IDs must not collide with clang's (TBAA, loop hints, etc.).
        first = max((int(i) for i in re.findall(r"^!(\d+) = ", ir, re.M)), default=-1) + 1
        for i, ((yes, no), names) in enumerate(MODERN_LAYOUT_WEIGHTS.items(), first):
            metadata.append(f'!{i} = !{{!"branch_weights", i32 {yes}, i32 {no}}}\n')
            for name in names:
                layout[name] = rf"\g<0>, !prof !{i}"
    unexpected = (outline | main_os | layout.keys()) - (body.keys() - hot - timing - external)
    if unexpected:
        raise SystemExit(f"size_fns: not a main-loop helper: {', '.join(sorted(unexpected))}")

    def mark(m):
        name = m.group(2)
        ramcode = any(f'section "{s}' in m.group(3) for s in KEEP_SIZE_SECTIONS)
        if name in COLD or name in closure or name in audio_size:
            sized.append(name)
            mode = " optsize"
            if name in MIN_SIZE or name in audio_size:
                small.append(name)
                mode += " minsize"
            if name in COLD:
                mode += " noinline"
            return m.group(1) + mode + m.group(3)
        if name in speed and not ramcode:
            return m.group(0)
        (ram if name in speed else sized).append(name)
        if name in timing or ramcode:
            return m.group(1) + " optsize" + m.group(3)
        # the rest (the UI, the stores, the menus, the editor link): -Oz, and internal linkage, so the compiler keeps no
        # out-of-line copy of a function it inlined everywhere
        head = m.group(1)
        if name not in external and not re.match(r"define (?:internal|private|linkonce|weak|available_externally|"
                                                  r"extern_weak|common)", head):
            head = "define internal " + head[len("define "):]
            local.append(name)
        if name in main_os:
            return head + " optsize" + m.group(3)
        small.append(name)
        return head + " optsize minsize" + (" noinline" if name in outline else "") + m.group(3)

    def tune_body(m):
        name = m.group(1)
        if name in hot:
            return inline_calls(m.group(0))
        if name in layout:
            return IR_BRANCH.sub(layout[name], m.group(0))
        return m.group(0)

    out = IR_DEF.sub(mark, ir)
    out = IR_BODY.sub(tune_body, out)
    if len(IR_DEF.findall(ir)) != len(IR_BODY.findall(ir)):
        raise SystemExit("size_fns: a function definition this script does not recognise (IR_DEF)")
    with Path(dst).open("w") as stream:
        stream.write(out)
        if metadata:
            stream.write("\n")
            stream.writelines(metadata)
    print(f"size_fns: {len(speed.difference(ram, sized))} audio functions at the layout baseline, "
          f"{len(sized)} for size ({len(COLD)} out of line: COLD; {len(closure)} private helpers; "
          f"{len(audio_size.difference(COLD, closure))} further audio functions)"
          + (f", {len(ram)} RAM ones on the path kept for size ({', '.join(sorted(ram))})" if ram else "")
          + f"; {len(small)} of those at -Oz (minsize), {len(local)} made internal")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
