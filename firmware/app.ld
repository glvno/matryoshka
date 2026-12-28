/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FELUCCA memory map.
 * Code + constants execute in place from XIP (app.bin offset 0 = 0x02000120).
 * 0x01C00000..0x01C07F00 holds .ram_text (code that must run while the flash is busy: the flash driver) and after it
 * .lowram (#273: SRAM Felucca kept for a RAM-run debug build we do not have, 0x01C06000..0x01C08000, plus what
 * .ram_text leaves of its 24 KiB; as sloop-fm1 did). crt0.S writes the SPL's state at 0x01C07F20: the region stops at
 * 0x01C07F00. main.c proves .lowram word by word and zeroes it at boot (lowram_prove), tools/build.py reports it.
 * RAM  : .bss/.data (24 KiB plus 384 B): what the audio and key-scan interrupts touch, small variables
 * POOL : big zero-initialised buffers (FX lines, canvases, the parts' engine memory, the main loop's work
 *        buffers), section .pool. The same SRAM: the RAM / POOL boundary only splits the budget (1.5: 96 / 336
 *        KiB -> 24 / 408 KiB: the four voices' state and buffers live in the pool; 1.27: 128 B more to the pool, which
 *        the effects' module table left .bss for, engine.c node_t fxrun; 1.33: 4 KiB of the main stack, as free pool,
 *        #1450 / #1452, D-373; 1.37: 512 B more of the main stack, to RAM, for FM-1 Live's state, #1716; 1 KiB more of
 *        it for FM-1 LINK's state, #595, D-1375; 1 KiB of the supervisor stack, as free pool, #1904, D-373's
 *        amendment); tools/build.py reads both lengths from here
 * STACKS with 256-byte guard bands; NOINIT survives resets and UBOOT entry. Main stack 10,496 B, supervisor stack 6,912 B
 *        (it held at most 3,244 B on the test FM-1 and in the emulator; 1 KiB to the pool in #1904);
 *        both painted at boot and their deepest use reported (#273: main.c stack_paint, DIAG page 124). Below the guard band
 *        under the main stack, 4 KiB for the second core (#271, hal/fm1_cpu1.h): its user stack (3,584 B; it guards its
 *        own lowest 256 B) and its supervisor stack (512 B, exceptions only). The main stack gave them up (D-379), 4 KiB
 *        more to the pool after the stack diet (D-373: it held at most 6,100 B on the test FM-1; tools/build.py keeps it
 *        1.5x the deepest call chain, D-1124), 512 B to RAM in 1.37 (D-373's amendment), 4 KiB more to the pool in
 *        1.38 for Bluetooth's state (D-1375), and 1 KiB more for FM-1 LINK's (#595, D-1375): 10,496 B.
 * .c1_text, right after .ram_text: the second core's waiting loop (hal/fm1_cpu1.h fm1_c1_main), in RAM so that an idle
 *        core 1 never fetches from the flash; the PC limit for RAM code covers both (_rt_start.._c1_end, fm1_guard.h).
 * 0x01C7FD50.. is reserved: boot_info, boot-state mailbox, vector table. */
MEMORY
{
    /* Physical 0x4120..0x92fff: all instructions, boot data and the packed RAM image.
     * 0x93000..0x960db: late constants only. SDK configuration follows, then the bank at 0x97000. */
    XIP    (rx)  : ORIGIN = 0x02000120, LENGTH = 0x8EEE0
    LATE   (r)   : ORIGIN = 0x0208F000, LENGTH = 0x30DC
    RAMTEXT (rwx): ORIGIN = 0x01C00000, LENGTH = 0x7F00
    RAM    (rwx) : ORIGIN = 0x01C08000, LENGTH = 0x6180
    POOL   (rw)  : ORIGIN = 0x01C0E180, LENGTH = 0x68880
    NOINIT (rwx) : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS
{
    /* build.py appends the four initialized RAM sections packed at _etext. Even a damaged stream length
     * cannot make the boot decoder read .late: main.c bounds its input at _app_limit. */
    _app_start = ORIGIN(XIP);
    _app_limit = ORIGIN(XIP) + LENGTH(XIP);
    /* .text.near: the code that calls to or from .fast_text (tools/size_fns.py near_fast), first, within a call's reach of
     * it (4 MiB) */
    .text : {
        KEEP(*(.text.crt0))
        /* Spread the recurring instruction lines over the shared four-way cache.
         * Order from the emulator's 64-byte line profiles of factory patches,
         * polyphonic effects and live retriggers. Placement only: never retain
         * an otherwise unused function. */
        *(.text.near.m_limit) *(.text.near.m_comp) *(.text.near.osc_ana) *(.text.near.sch_job)
        *(.text.near.m_ladder) *(.text.near.m_quant) *(.text.near.m_lfo) *(.text.near.m_reverb)
        *(.text.near.osc_runs) *(.text.near.exp2_scale) *(.text.shape_run) *(.text.near.unheard)
        *(.text.near.m_steps) *(.text.eng_pres_bytes) *(.text.near.m_adsr) *(.text.near.sum_weighted)
        *(.text.near.m_math) *(.text.out_block) *(.text.near.m_osc) *(.text.osc_mix)
        *(.text.near.m_pulse) *(.text.near.square_stack) *(.text.fm1_timer5_irq) *(.text.near.mono_update)
        *(.text.pages_at) *(.text.near.m_eq) *(.text.near.m_chorus) *(.text.near.dly_run)
        *(.text.group_cables) *(.text.near.osc_coast) *(.text.near.sig_add) *(.text.ch_run_sweep)
        *(.text.near.ana_edge) *(.text.near.filter_one) *(.text.near.m_logic) *(.text.near.overload_watch)
        *(.text.near.lfo_wave) *(.text.near.apply_cv_new) *(.text.near.steps_thru) *(.text.near.lfo_free)
        *(.text.near.dm_keys_in) *(.text.near.render_voice) *(.text.near.sch_poll) *(.text.near.m_mixer)
        *(.text.fm1__tick_rest) *(.text.near.steps_fire) *(.text.near.eng_keys_rows) *(.text.near.grp_src)
        *(.text.near.dm_src) *(.text.near.m_filter) *(.text.filter_fixed) *(.text.ana_init)
        *(.text.near.m_shape) *(.text.near.m_xfade) *(.text.near.steps_maps) *(.text.near.m_dyn)
        *(.text.near.ch_takes) *(.text.near.sch_item) *(.text.near.mpe_key_ch) *(.text.near.m_arp)
        *(.text.unit_of) *(.text.near.m_fx) *(.text.near.m_select) *(.text.near.ladder_end)
        *(.text.near.eng_keys_drummap) *(.text.near.m_part) *(.text.near.ctl_rate) *(.text.reverb_kernel)
        *(.text.eng_cables_to) *(.text.near.eng_arms) *(.text.near.m_modal) *(.text.near.m_dx7)
        *(.text.near.cold.steps_sw_at) *(.text.near.m_range) *(.text.near.m_clkdiv) *(.text.near.meq_analog)
        *(.text.near.m_random) *(.text.near.dm_keys) *(.text.near.lane_wait_test) *(.text.near.dp_pattern_tracks)
        *(.text.pages_page) *(.text.near.key_src) *(.text.near.__divdi3) *(.text.near.m_delay)
        *(.text.near.m_glide) *(.text.eng_packed) *(.text.near.m_comb) *(.text.near.steps_hit)
        *(.text.near.group_on_mpe) *(.text.near.dly_tape) *(.text.near.eng_click_mix) *(.text.near.processor_keys)
        *(.text.near.exp2_q16) *(.text.near.harm_emit_off) *(.text.near.m_rateenv) *(.text.near.eng_rack_end)
        *(.text.near.m_pan) *(.text.near.m_wavetable) *(.text.near.sparse_fill) *(.text.walk_step)
        *(.text.near.m_osc_ana) *(.text.near.m_sh) *(.text.hs_want) *(.text.near.env_listeners)
        *(.text.eng_records_end) *(.text.eng_rec_block) *(.text.near.key_chain) *(.text.eng_val_at)
        *(.text.near.mix_half) *(.text.near.m_shreg) *(.text.near.m_pd) *(.text.near.eng_shed)
        *(.text.near.m_sampler) *(.text.near.co_transport) *(.text.near.eng_load) *(.text.near.process_disabled)
        *(.text.host_poll) *(.text.near.m_crush) *(.text.near.co_notes) *(.text.eng_cables_checked)
        *(.text.near.euclid_out) *(.text.near.m_phaser) *(.text.eng_rec_ok) *(.text.near.m_grain)
        *(.text.morph_value) *(.text.near.apply_flaws) *(.text.near.m_matrix) *(.text.near.m_euclid)
        *(.text.near.m_ratio) *(.text.near.item_post_part) *(.text.near.cold.tun_take) *(.text.near.m_esp)
        *(.text.near.m_shift) *(.text.near.arp_emit_off) *(.text.near.m_bypass) *(.text.map_midi)
        *(.text.eng_maps_at) *(.text.near.m_drummap) *(.text.fm1_input_tick_end) *(.text.near.processor_keys_in)
        *(.text.near.ur_samples) *(.text.near.preset_load) *(.text.pages_ensure) *(.text.near.eng_note_off)
        *(.text.eng_cables_only) *(.text.eng_cables_end) *(.text.near.cold.steps_once_ticks) *(.text.seq_rec_sync)
        *(.text.near.wave) *(.text.near.m_seq) *(.text.near.m_stutil) *(.text.near.m_env8)
        *(.text.near.pal_fade_half) *(.text.near.m_speak) *(.text.near.m_vowel) *(.text.near.pal_switch_poll)
        *(.text.sm_poll) *(.text.ctl_ramp16) *(.text.eng_section_at) *(.text.eng_count_at)
        *(.text.near.rin_take) *(.text.steps_thru_off) *(.text.bind_edges) *(.text.near.sum_bus)
        *(.text.near.memcpy) *(.text.eng_rec_size) *(.text.near.group_off_mpe) *(.text.near.cold.steps_ff)
        *(.text.fm1__sr_latch) *(.text.div64_lu) *(.text.midi_drain_mode) *(.text.near.m_string)
        *(.text.live_poll) *(.text.eng_text_end) *(.text.eng_udivmod64) *(.text.near.uac_render_start)
        *(.text.near.m_lpg) *(.text.near.env_rate_set) *(.text.bind_next) *(.text.thru_put)
        *(.text.near.sch_take) *(.text.pad_midi) *(.text.fx_sel_effect) *(.text.near.steps_rec_at)
        *(.text.near.render_mods) *(.text.reverb_gains) *(.text.dyn_midi) *(.text.pal_edit_fire)
        *(.text.near.m_fm1) *(.text.near.sig_retrigger) *(.text.panel_draw) *(.text.bind_knobs)
        *(.text.zero_words) *(.text.near.square_ramp) *(.text.dly_beat) *(.text.dly_clock)
        *(.text.hl_poll) *(.text.side_take) *(.text.panel_patch_follow) *(.text.ch_prepare)
        *(.text.near.render_split) *(.text.reverb_diffuse) *(.text.ch_run) *(.text.clock_bpm)
        *(.text.fm1_main) *(.text.env_rate_q8) *(.text.panel_status) *(.text.near.group_hold)
        *(.text.near.steps_write) *(.text.near.m_nout) *(.text.near.uac_tap) *(.text.near.group_pick)
        *(.text.near.steps_key) *(.text.near.arp_fire) *(.text.near.harm_emit_on) *(.text.near.eng_note_on)
        *(.text.eng_devices_end) *(.text.dly_mono) *(.text.ana_saw_init) *(.text.nf_check)
        *(.text.osc_pm) *(.text.cap_limit) *(.text.pages_select) *(.text.eng_notes_end)
        *(.text.fm1_timer2_irq) *(.text.mono_part) *(.text.value_of) *(.text.pages_row)
        *(.text.eng_side_width) *(.text.eng_rec_npar) *(.text.fm1_adc_read) *(.text.near.eng_arm_mask_get)
        *(.text.eng_panel_at) *(.text.eng_records_at) *(.text.pat_end) *(.text.midi_out_event)
        *(.text.eng_ngrp) *(.text.eng_panel_bytes) *(.text.eng_cables_grouped) *(.text.ble_midi_out)
        *(.text.near.*) _near_end = .;
        *(.text*) *(.rodata*) . = ALIGN(4); _etext = .;
    } > XIP
    .late : { _late_start = .; *(SORT_BY_ALIGNMENT(.late.*)) . = ALIGN(4); _late_end = .; } > LATE
    .ram_text : { _rt_start = .; KEEP(*(.ram_text*)) . = ALIGN(4); _rt_end = .; } > RAMTEXT
    .c1_text : { . = ALIGN(4); _c1_start = .; KEEP(*(.c1_text*)) . = ALIGN(4); _c1_end = .; } > RAMTEXT
    .lowram (NOLOAD) : { . = ALIGN(4); _lr_start = .; *(.lowram*) . = ALIGN(4); _lr_end = .; } > RAMTEXT
    _lr_limit = ORIGIN(RAMTEXT) + LENGTH(RAMTEXT);
    /* .bss first, at RAM's start (its 64-byte aligned core-1 mailbox, fm1_cpu1.h, then needs no padding before it), then
     * .data; in each the most aligned variables first, so that fewer gaps are left between them (#1975) */
    .bss (NOLOAD) : { _bss_start = .; *(SORT_BY_ALIGNMENT(.bss*)) *(SORT_BY_ALIGNMENT(.sbss*)) *(COMMON) . = ALIGN(4);
                      _bss_end = .; } > RAM
    .data : { . = ALIGN(4); _data_start = .; *(SORT_BY_ALIGNMENT(.data*)) *(SORT_BY_ALIGNMENT(.sdata*)) . = ALIGN(4);
              _data_end = .; } > RAM
    .pool (NOLOAD) : { _pool_start = .; *(.pool*) . = ALIGN(4); _pool_end = .; } > POOL
    .noinit (NOLOAD) : { *(.noinit*) } > NOINIT
    /* hot engine code (tools/build.py FAST_TEXT) in the rest of NOINIT, copied from its load address at every boot
     * (main.c fm1_cstart), so what the boot ROM leaves there does not matter. Within a call's reach (+-4 MiB) of the
     * code in XIP; the RAM below 0x01C80000 - 4 MiB is not. The section itself is word aligned (ALIGN(4) after the
     * colon), so _ft_start is its first byte: .noinit can end on any byte (tools/build.py checks). */
    .fast_text : ALIGN(4) { _ft_start = .; KEEP(*(.fast_text*)) . = ALIGN(4); _ft_end = .; } > NOINIT
    _ram_bytes = SIZEOF(.ram_text) + SIZEOF(.c1_text) + SIZEOF(.data) + SIZEOF(.fast_text);
    _c1_ustack = 0x01C76A00; _c1_ustack_top = 0x01C77800; _c1_sstack_top = 0x01C77A00;
    _guard0 = 0x01C77A00; _ustack_lo = 0x01C77B00; _ustack_top = 0x01C7A400;
    _guard1 = 0x01C7A400; _sstack_lo = 0x01C7A500; _sstack_top = 0x01C7C000;
    /DISCARD/ : { *(.comment) *(.note*) }
}
