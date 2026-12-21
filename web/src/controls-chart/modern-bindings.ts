// SPDX-License-Identifier: GPL-3.0-only
// MODERN's bindings: the chart's file (D-1964, D-1965; the rebuild's step 2). The binding rows, in the order the firmware
// walks them, are the source of MODERN's 6-byte rows (controls-layout.ts bindRow, written into firmware/src/controls.h
// by export-defs, byte for byte as before: rows.test.ts) and of the chart's rules (bindings.ts translates each row's
// precedence, eats, stops and marks into guards). LEGACY (CLASSIC in the code) stays in controls-layout.ts, frozen and
// never modelled (D-1961).
import type { Layout } from '../controls-layout.ts';

/** the modern layout: G1, "thing, verb" (michael glaviano, 2026-12-16, D-1914..D-1921, D-1930..D-1936). SELECT picks down
 *  the list on screen, ALGO turns sideways to its next page (D-1932); SEQ jumps to STEPS (on STEPS to SONG), ENV on either to
 *  TRACKS and back (D-1981); HOME back, else to the first device page. A verb button held + black key n acts on thing n of the page on
 *  screen, + white key n on place n (dev_key, copy_key, hand ..); OCT under it shows the next things (page_keys), back to the
 *  first when it is let go. A button's own job happens on its release after a tap ('unless'); held until its layer shows,
 *  its release does nothing (held_ui.c marks it used); combinations act at once. A knob turn needs at most one held control
 *  (owner, 2026-12-14; checkOneHeld) */
export const MODERN: Layout = {
  key: 'modern',
  edges: [
    { on: 'pass', if: 'fill', fire: 'arp_hold' },
    { on: 'pass', fire: 'ring' },
    { on: 'pass', fire: 'clear_cancel' },        // (before the rows that eat a press: any other button cancels the clear, D-534)
    { on: 'press HOME', if: 'locked', fire: 'unlock', uses: 'trig eat' },
    { on: 'press HOME', if: 'layer_held', fire: 'lock', uses: 'trig eat', rows: ['lock'] },
    { on: 'press OCT', if: 'verb_held', fire: 'page_keys', uses: 'trig eat' },
    { on: 'press OCT-', held: 'HOME', if: 'undo', fire: 'undo_only', uses: 'held trig eat', rows: ['undo'] },
    { on: 'press OCT+', held: 'HOME', if: 'undo', fire: 'redo', uses: 'held trig eat', rows: ['redo'] },
    { on: 'press PLAY', held: 'GLO', fire: 'tap_tempo', uses: 'held trig eat', rows: ['tap-tempo'] },
    { on: 'press ARP', pages: ['seq'], if: 'step_on', fire: 'ratchet_btn', uses: 'eat', rows: ['held-ratchet'] },
    // (a key held on the roll is a note, not a step: ARP does nothing, the bar says SELECT A STEP: HOLD SEL, the owner
    // 2026-12-20, D-2036)
    { on: 'press ARP', pages: ['seq'], if: 'roll_key', fire: 'step_where', uses: 'eat' },
    { on: 'press ARP', pages: ['seq', 'song'], if: '!sb', fire: 'arp_fill', uses: 'eat', rows: ['fill'] },
    // (ARP's press is the fill's above: sandbox mode never shows these pages, and takes ARP for MIDI: the chart proof found it dead, D-1964)
    // (LFO in step record a rest or a tie, as LEGACY's, the owner 2026-12-19, D-2003; the row below eats its press)
    { on: 'press LFO', pages: ['seq'], if: 'sr', fire: 'sr_lfo', rows: ['sr-rest'] },
    { on: 'press FX LFO EDIT', pages: ['seq', 'song'], fire: 'none', uses: 'eat' },
    { on: 'release OCT', pages: ['menu'], fire: 'none', uses: 'eat' },
    { on: 'release OCT', if: 'oct_banks', fire: 'drum_bank', uses: 'eat', rows: ['drum-bank'] },
    { on: 'release OCT', pages: ['seq'], if: 'npk_nsr_held', fire: 'micro', uses: 'eat', rows: ['held-micro'] },
    { on: 'release OCT', pages: ['seq'], if: '!play_keys', fire: 'row_offset', rows: ['held-row-offset'] },
    { on: 'release OCT', fire: 'octave', rows: ['octave'] },
    { on: 'release SEQ', fire: 'seq_set', uses: 'unless', rows: ['env'] },
    { on: 'release SEQ', fire: 'fresh' },
    { on: 'press SEL', fire: 'fresh' },
    { on: 'press ENV', fire: 'fresh' },
    { on: 'release ENV', pages: ['seq', 'env', 'song'], fire: 'tracks_jump', uses: 'unless', rows: ['tracks-page', 'tracks-back'] },
    { on: 'press REC', held: 'SEQ', pages: ['seq', 'song'], fire: 'clear', uses: 'held trig eat', rows: ['seq-clear'] },
    { on: 'release REC', pages: ['seq'], fire: 'step_record', uses: 'unless', rows: ['step-record', 'sr-end'] },
    { on: 'release REC', pages: ['song'], fire: 'song_take', uses: 'unless else', rows: ['song-take'] },   // (SONG: a take of the patterns played, D-1995)
    { on: 'release REC', fire: 'record', uses: 'unless else', rows: ['rec'] },
    { on: 'release REC', fire: 'fresh' },
    { on: 'press SAVE', fire: 'fresh' },
    { on: 'release SAVE', fire: 'save', uses: 'unless', rows: ['save', 'menu-save'] },
    { on: 'press GLO', fire: 'fresh' },
    { on: 'pass', fire: 'patch_buttons', inside: ['glo', 'fx-open', 'menu-back'] },
    { on: 'pass', fire: 'page_hold' },
    { on: 'pass', fire: 'glo_hold', inside: ['menu-run', 'clear-all'] },
    { on: 'press HOME', fire: 'fresh' },
    { on: 'release HOME', pages: ['seq', 'song'], if: 'hand', fire: 'hand_drop', uses: 'unless' },
    { on: 'release HOME', pages: ['seq'], if: 'sr', fire: 'sr_stop', uses: 'unless else' },
    { on: 'release HOME', if: 'learning', fire: 'learn_end', uses: 'unless else', rows: ['learn-end'] },
    { on: 'release HOME', fire: 'home', uses: 'unless else', rows: ['home', 'list-home', 'menu-back'] },
    { on: 'press PLAY', fire: 'fresh' },
    { on: 'release PLAY', fire: 'play', uses: 'unless', rows: ['play'], inside: ['sr-live'] },
  ],
  knobs: [
    // (PLAY held + any knob: the knob does its job and PLAY's release then does nothing of its own, D-1917, #2048)
    { on: 'turn SELECT ALGO K1-K4 PRESET', held: 'PLAY', fire: 'none', uses: 'held' },
    { on: 'turn K1-K4', held: 'HOME', if: 'live_rec', fire: 'erase_locks', uses: 'held stop', rows: ['erase-locks'] },
    { on: 'turn PRESET', held: 'ENV', fire: 'patch', uses: 'held stop', rows: ['patch'] },
    { on: 'turn ALGO', held: 'GLO', fire: 'lay_page', uses: 'held eat' },
    { on: 'turn K1-K4', held: 'GLO', if: '!sb', fire: 'layer_knobs', uses: 'held stop',
      rows: ['play-page'] },
    { on: 'turn ALGO', held: 'EDIT', pages: ['seq'], fire: 'lay_page', uses: 'held eat', rows: ['edit-page'] },
    { on: 'turn K1-K4', held: 'EDIT', pages: ['seq'], fire: 'edit_knobs', uses: 'held stop',
      rows: ['shift', 'shift-row', 'swing-note', 'pattern-double', 'pattern-load', 'pattern-new'] },
    { on: 'pass', pages: ['menu'], fire: 'menu_knobs', inside: ['menu-areas', 'menu-pages', 'menu-scroll'] },
    // (PRESET the level above the grid: STEPS the track, armed as it shows; SONG the song shown, D-1997. TRACKS loads
    // nothing: PATTERNS: HOLD PLAY, PLAY held PATTERNS: BLACK KEYS; PLAY + a black key picks the pattern or the song, the owner
    // 2026-12-18, D-2004)
    { on: 'turn PRESET', pages: ['seq', 'song'], fire: 'level', uses: 'stop', rows: ['track-preset', 'song-preset'] },
    { on: 'turn PRESET', pages: ['env'], fire: 'no_presets', uses: 'stop' },
    { on: 'turn PRESET', pages: ['device'], fire: 'device_preset', uses: 'stop', rows: ['device-presets'] },
    { on: 'pass', pages: ['device'], if: 'sb', fire: 'sandbox_knobs', uses: 'stop', inside: ['sb-adjust'] },
    { on: 'pass', pages: ['song'], fire: 'song_knobs', uses: 'stop',
      inside: ['song-entry', 'song-pages', 'song-pen', 'held-move', 'song-shift', 'song-repeat'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'sr', fire: 'sr_select', uses: 'eat', rows: ['sr-cursor'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'held_step_nsr', fire: 'lock_dev', uses: 'eat', rows: ['lock-devices'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'held_step_nsr', fire: 'lock_page', uses: 'eat', rows: ['lock-pages'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'lock_page_m', fire: 'lock', uses: 'eat', rows: ['lock-rows'] },
    { on: 'turn K2 K3', pages: ['seq'], if: 'sr_roll', fire: 'sr_step', uses: 'eat', rows: ['sr-velocity', 'sr-length'] },
    { on: 'turn K1', held: 'OCT-', pages: ['seq'], if: 'step_on', fire: 'held_knobs', uses: 'held eat', rows: ['sr-micro'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'step_on', fire: 'held_knobs', uses: 'eat', rows: ['held-move', 'held-velocity', 'held-length', 'held-cond'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'module', fire: 'row', uses: 'eat', rows: ['row-select', 'roll-pitch'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'module', fire: 'cursor', uses: 'eat', rows: ['steps-page'] },   // (the cursor a step a click, D-1998)
    { on: 'turn K1-K4', pages: ['seq'], if: 'roll_key', fire: 'step_where', uses: 'eat' },   // (as ARP above, D-2036)
    { on: 'turn K1-K4', pages: ['seq'], if: 'no_step_nsr', fire: 'track_knobs', uses: 'eat', rows: ['track-knobs'] },
    { on: 'turn SELECT', pages: ['env'], fire: 'track_pick', uses: 'eat', rows: ['track'] },
    { on: 'turn ALGO', pages: ['env'], fire: 'track_walk', uses: 'eat', rows: ['track-page'] },
    { on: 'turn K1-K4', pages: ['env'], fire: 'page_rows', uses: 'eat', rows: ['track-defaults', 'clear-all'] },
    { on: 'pass', pages: ['menu', 'seq', 'song', 'env', 'other'], if: '!menu_page', fire: 'none', uses: 'stop' },
    // (SELECT with a Page button's list open: the list closes as SELECT moves the device, as in LEGACY: the owner 2026-12-20)
    { on: 'turn SELECT', if: 'list', fire: 'leave_list' },
    { on: 'turn ALGO', if: 'list', fire: 'list_page', uses: 'eat', rows: ['list-pages'] },
    { on: 'pass', pages: ['device'], fire: 'device_focus', inside: ['devices', 'device-pages'] },
    { on: 'pass', fire: 'page_rows', inside: ['adjust', 'rec-lock', 'fine', 'menu-set'] },
  ],
  keys: [
    { on: 'down any', held: 'REC', if: 'take', fire: 'erase_key', uses: 'held stop', rows: ['erase-key'] },
    { on: 'down any', held: 'REC', pages: ['seq'], if: 'sr_roll', fire: 'sr_note', uses: 'held stop', rows: ['sr-note'] },
    { on: 'up any', fire: 'key_up' },
    { on: 'down black', held: 'ENV', if: '!help', fire: 'palette', uses: 'stop', rows: ['palette', 'palette-save'] },
    { on: 'down black', held: 'SEQ', if: 'live_keys', fire: 'mute', uses: 'held stop', rows: ['mute'] },
    { on: 'down black', held: 'REC', pages: ['env'], if: 'live_keys', fire: 'arm_ring', uses: 'held stop', rows: ['arm', 'clear'] },
    { on: 'down black', held: 'SEL', pages: ['env'], if: 'live_keys', fire: 'solo', uses: 'held stop', rows: ['solo'] },
    { on: 'down black', held: 'SEL', pages: ['seq'], if: 'drum', fire: 'solo', uses: 'held stop', rows: ['solo'] },
    { on: 'down black', held: 'SEL', pages: ['seq'], if: '!drum', fire: 'roll_jump', uses: 'held stop', rows: ['pen'] },
    { on: 'down white', held: 'SEL', pages: ['seq', 'song'], if: '!sr', fire: 'hand', uses: 'held stop', rows: ['hand'] },
    { on: 'down white', held: 'SEL', pages: ['seq'], if: 'sr', fire: 'sr_jump', uses: 'held stop', rows: ['sr-jump'] },
    { on: 'down black', held: 'SEL', pages: ['device'], if: '!sb', fire: 'dev_key', uses: 'held stop', rows: ['arm-device'] },
    { on: 'down black', held: 'PLAY', pages: ['device'], if: '!sb', fire: 'dev_key', uses: 'held stop', rows: ['fx-switch'] },
    { on: 'down black', held: 'SAVE', pages: ['device'], if: '!sb', fire: 'dev_key', uses: 'held stop', rows: ['store'] },
    { on: 'down white', held: 'REC', pages: ['seq'], fire: 'step_record_at', uses: 'held stop', rows: ['step-record-there'] },
    { on: 'down white', held: 'PLAY', pages: ['song'], fire: 'cue_key', uses: 'held stop', rows: ['song-cue'] },
    { on: 'down black', held: 'PLAY', pages: ['seq', 'env'], if: '!sr', fire: 'loop_key', uses: 'held stop', rows: ['pattern-pick'] },
    { on: 'down black', held: 'PLAY', pages: ['song'], fire: 'loop_key', uses: 'held stop', rows: ['song-sel'] },
    // (PLAY held + any other key: nothing, and PLAY's release then does nothing of its own, D-1917, #2048)
    { on: 'down any', held: 'PLAY', if: '!sb', fire: 'none', uses: 'held stop' },
    // (SAVE + black key n: the pattern on screen copied to pattern n on STEPS, TRACKS and SONG; + white key n: SONG the
    // selected entry, a drum grid the selected step, to place n, the owner 2026-12-20)
    { on: 'down black', held: 'SAVE', pages: ['seq', 'env', 'song'], fire: 'pattern_copy', uses: 'held stop', rows: ['pattern-copy'] },
    { on: 'down white', held: 'SAVE', pages: ['song'], fire: 'copy_key', uses: 'held stop', rows: ['song-dup'] },
    { on: 'down white', held: 'SAVE', pages: ['seq'], if: 'drum', fire: 'copy_key', uses: 'held stop', rows: ['held-copy'] },
    // (SAVE held + any other key: SAVE used, so its release saves nothing; the bar says where SAVE + that key works, D-1917,
    // D-2004, #2048)
    { on: 'down any', held: 'SAVE', if: '!sb', fire: 'save_where', uses: 'held stop' },
    { on: 'down white', pages: ['song'], if: 'keys_free', fire: 'song_key', uses: 'stop', rows: ['song-cursor-key'] },
    { on: 'down black', pages: ['song'], if: 'keys_free', fire: 'song_key', uses: 'stop', rows: ['song-pattern-key'] },
    { on: 'down any', held: 'REC', pages: ['song'], fire: 'none', uses: 'held stop' },   // (SONG: REC + a key does nothing, and REC's release then records nothing)
    { on: 'down any', pages: ['song'], fire: 'none', uses: 'stop' },   // (no notes on SONG: a key with a button held does nothing)
    { on: 'down any', if: 'paged', fire: 'none', uses: 'stop' },
  ],
};
