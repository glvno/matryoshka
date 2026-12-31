// SPDX-License-Identifier: GPL-3.0-only
// MODERN's bindings: the chart's file (D-1964, D-1965; the rebuild's step 2). The binding rows, in the order the firmware
// walks them, are the source of MODERN's 6-byte rows (controls-layout.ts bindRow, written into firmware/src/controls.h
// by export-defs, byte for byte as before: rows.test.ts) and of the chart's rules (bindings.ts translates each row's
// precedence, eats, stops and marks into guards). LEGACY (CLASSIC in the code) stays in controls-layout.ts, frozen and
// never modelled (D-1961).
import type { Binding, Layout, Page } from '../controls-layout.ts';
import { PALETTE_BUTTON, SONG_BUTTON, TRACK_BUTTON } from '../controls.ts';
import { MODERN146 } from '../modern146.ts';

const MUSIC: Page[] = ['device', 'seq', 'env', 'song'];

/** the modern layout: G1, "thing, verb" (michael glaviano, 2026-12-16, D-1914..D-1921, D-1930..D-1936). SELECT picks down
 *  the list on screen, ALGO turns sideways to its next page (D-1932); SEQ jumps to STEPS (on STEPS to SONG), ENV on either to
 *  TRACKS and back (D-1981); HOME back, from STEPS to the track's instrument (D-2060), else to the first device page.
 *  A verb button held + black key n acts on thing n of the page on screen, + white key n on place n (dev_key, copy_key,
 *  hand ..); OCT under it shows the next things (page_keys), back to the
 *  first when it is let go. A button's own job happens on its release after a tap ('unless'); anything else pressed or turned
 *  meanwhile, or a hold until its layer's moment, and its release does nothing (panel.c tap_use, D-2041); combinations act
 *  at once. Every knob action has a route with at most one held control (checkOneHeld). */
export const MODERN: Layout = {
  key: 'modern',
  edges: [
    { on: 'pass', if: 'fx_fill', fire: 'fx_hold' },
    { on: 'pass', fire: 'poll' },
    { on: 'pass', fire: 'clear_cancel' },        // (before the rows that eat a press: any other button cancels the clear, D-534)
    { on: 'press HOME', held: 'LFO', if: '!sb', fire: 'none', uses: 'held trig eat' },
    { on: 'press HOME', if: 'locked', fire: 'unlock', uses: 'trig eat' },
    { on: 'press HOME', if: 'layer_held', fire: 'lock', uses: 'trig eat', rows: ['lock'] },
    { on: 'press OCT-', held: 'EDIT', if: 'undo', fire: 'undo_only', uses: 'held trig eat', rows: ['undo'] },
    { on: 'press OCT+', held: 'EDIT', if: 'undo', fire: 'redo', uses: 'held trig eat', rows: ['redo'] },
    { on: 'press OCT', held: 'EDIT', pages: ['device', 'menu'], if: '!sb', fire: 'none', uses: 'held trig eat' },
    { on: 'press OCT', held: 'HOME', if: '!sb', fire: 'none', uses: 'held trig eat' },
    { on: 'press OCT', if: 'verb_held', fire: 'page_keys', uses: 'trig eat' },
    { on: 'press PLAY', held: 'GLO', fire: 'tap_tempo', uses: 'held trig eat', rows: ['tap-tempo'] },
    { on: 'press ARP', pages: MUSIC, if: '!sb', fire: 'perf_start', rows: ['arp-panel'] },
    { on: 'release ARP', pages: MUSIC, if: '!sb', fire: 'perf_tap', uses: 'unless', rows: ['arp-toggle'] },
    // PLAY must be fresh before a simultaneous FX press spends it. A fill owns FX through release.
    { on: 'press PLAY', fire: 'fresh' },
    { on: 'press FX', held: 'PLAY', pages: MUSIC, if: '!sb', fire: 'fx_fill', uses: 'held eat', rows: ['fill'] },
    { on: 'press FX LFO', fire: 'fresh' },
    { on: `press ${TRACK_BUTTON}`, fire: 'fresh' },
    { on: 'press LFO', held: TRACK_BUTTON, pages: MUSIC, if: '!sb', fire: 'track_delete', uses: 'held trig eat', rows: ['track-delete'] },
    { on: 'press REC', held: TRACK_BUTTON, pages: MUSIC, if: '!sb', fire: 'music_clear', uses: 'held trig eat', rows: ['music-clear'] },
    // FX first accents a note. Only a tap after a step or pitch was picked can change its ratchet.
    { on: 'release FX', pages: ['seq'], if: 'step_on', fire: 'ratchet_btn', uses: 'unless eat', rows: ['held-ratchet'] },
    { on: 'release FX', pages: ['seq'], if: 'roll_key', fire: 'step_where', uses: 'unless eat' },
    // Notes first: tie now. LFO first: its release writes a rest only after an unused short press.
    { on: 'press LFO', pages: ['seq'], if: 'sr_chord', fire: 'sr_lfo', uses: 'trig eat', rows: ['sr-rest'] },
    { on: 'release LFO', pages: ['seq'], if: 'sr', fire: 'sr_lfo', uses: 'unless', rows: ['sr-rest'] },
    { on: 'release OCT', pages: ['menu'], fire: 'none', uses: 'eat' },
    { on: 'release OCT', if: 'oct_banks', fire: 'drum_bank', uses: 'eat', rows: ['drum-bank'] },
    // (an OCT tapped with a step held or selected is the octave: micro timing is OCT- held + K1 alone, the owner 2026-12-20, D-2044)
    { on: 'release OCT', pages: ['seq'], if: '!play_keys', fire: 'row_offset', rows: ['held-row-offset'] },
    { on: 'release OCT', fire: 'octave', rows: ['octave'] },
    { on: 'release SEQ', fire: 'seq_set', uses: 'unless', rows: ['env'] },
    { on: 'release SEQ', fire: 'fresh' },
    { on: 'press SEL', fire: 'fresh' },
    { on: 'release ENV', pages: ['seq', 'env', 'song'], fire: 'tracks_jump', uses: 'unless', rows: ['tracks-page', 'tracks-back'] },
    // (SEQ + REC twice: STEPS and TRACKS the pattern of the track in view, SONG the song, D-1948; TRACKS too, the owner
    // 2026-12-20)
    { on: 'press REC', held: 'SEQ', pages: ['seq', 'env', 'song'], fire: 'clear', uses: 'held trig eat', rows: ['seq-clear'] },
    { on: 'release REC', pages: ['seq'], fire: 'step_record', uses: 'unless', rows: ['step-record', 'sr-end'] },
    { on: 'release REC', pages: ['song'], fire: 'song_take', uses: 'unless else', rows: ['song-take'] },   // (SONG: a take of the patterns played, D-1995)
    { on: 'release REC', fire: 'record', uses: 'unless else', rows: ['rec'] },
    { on: 'release REC', fire: 'fresh' },
    { on: 'press SAVE', fire: 'fresh' },
    { on: 'release SAVE', fire: 'save', uses: 'unless', rows: ['save', 'menu-save'] },
    { on: `press ${PALETTE_BUTTON}`, fire: 'fresh' },
    { on: 'pass', fire: 'patch_buttons', inside: ['glo', 'fx-open', 'menu-back', 'menu-memory'] },
    { on: 'pass', fire: 'glo_hold', inside: ['menu-run', 'clear-all'] },
    { on: 'press HOME', fire: 'fresh' },
    { on: 'release HOME', pages: ['seq', 'song'], if: 'hand', fire: 'hand_drop', uses: 'unless' },
    { on: 'release HOME', pages: ['seq'], if: 'sr', fire: 'sr_stop', uses: 'unless else' },
    { on: 'release HOME', if: 'learning', fire: 'learn_end', uses: 'unless else', rows: ['learn-end'] },
    { on: 'release HOME', fire: 'home', uses: 'unless else', rows: ['home', 'menu-back'] },
    { on: 'release PLAY', fire: 'play', uses: 'unless', rows: ['play'], inside: ['sr-live'] },
  ],
  knobs: [
    { on: 'turn SELECT ALGO PRESET K1-K4', held: 'ARP', pages: MUSIC, if: '!sb', fire: 'perf_knobs', uses: 'held eat',
      rows: ['arp-instrument', 'arp-knobs'] },
    // Even an invalid LFO hold takes the turn: it must not reach the normal row or record new motion.
    { on: 'turn K1-K4', held: 'LFO', pages: ['device'], if: '!sb', fire: 'erase_locks', uses: 'held stop', rows: ['erase-locks'] },
    // Never change track length, rate, swing or gate on a reversed or cancelled HOME + LFO chord.
    { on: 'turn K1-K4', held: 'LFO', pages: ['seq'], if: 'no_step_nsr', fire: 'erase_locks', uses: 'held stop', inside: ['home-erase'] },
    { on: 'turn PRESET', held: TRACK_BUTTON, pages: MUSIC, if: '!sb', fire: 'track_instrument', uses: 'held stop', rows: ['track-instrument'] },
    { on: 'turn PRESET', held: PALETTE_BUTTON, fire: 'patch', uses: 'held stop', rows: ['patch'] },
    { on: 'turn ALGO', held: 'GLO', fire: 'lay_page', uses: 'held eat' },
    { on: 'turn K1-K4', held: 'GLO', if: '!sb', fire: 'layer_knobs', uses: 'held stop',
      rows: ['play-page'] },
    { on: 'turn ALGO', held: 'EDIT', pages: ['seq'], fire: 'lay_page', uses: 'held eat', rows: ['edit-page'] },
    { on: 'turn K1-K4', held: 'EDIT', pages: ['seq'], fire: 'edit_knobs', uses: 'held stop',
      rows: ['shift', 'shift-row', 'swing-note', 'pattern-double', 'pattern-load', 'pattern-new'] },
    { on: 'pass', pages: ['menu'], fire: 'menu_knobs', inside: ['menu-areas', 'menu-pages', 'menu-scroll'] },
    // Plain PRESET: the instrument’s tone on STEPS and TRACKS, the song on SONG.
    { on: 'turn PRESET', pages: ['seq', 'song'], fire: 'level', uses: 'stop', rows: ['track-preset', 'song-preset'] },
    { on: 'turn PRESET', pages: ['env'], fire: 'track_preset', uses: 'stop', rows: ['track-preset'] },   // (panel.c: level's case)
    { on: 'turn PRESET', pages: ['device'], fire: 'device_preset', uses: 'stop', rows: ['device-presets'] },
    { on: 'pass', pages: ['device'], if: 'sb', fire: 'sandbox_knobs', uses: 'stop', inside: ['sb-adjust'] },
    { on: 'pass', pages: ['song'], fire: 'song_knobs', uses: 'stop',
      inside: ['song-entry', 'song-pages', 'song-pen', 'held-move', 'song-shift', 'song-repeat'] },
    { on: 'turn SELECT ALGO K1-K4', held: 'HOME', pages: ['seq'], if: 'home_view', fire: 'home_knobs', uses: 'held eat',
      rows: ['home-devices', 'home-pages', 'home-rows'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'sr', fire: 'sr_select', uses: 'eat', rows: ['sr-cursor'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'held_step_nsr', fire: 'lock_dev', uses: 'eat', rows: ['lock-devices'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'held_step_nsr', fire: 'lock_page', uses: 'eat', rows: ['lock-pages'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'lock_page_m', fire: 'lock', uses: 'eat', rows: ['lock-rows'] },
    { on: 'turn K2 K3', pages: ['seq'], if: 'sr_roll', fire: 'sr_step', uses: 'eat', rows: ['sr-velocity', 'sr-length'] },
    { on: 'turn K1', held: 'OCT-', pages: ['seq'], if: 'step_on', fire: 'held_knobs', uses: 'held eat', rows: ['sr-micro'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'step_on', fire: 'held_knobs', uses: 'eat', rows: ['held-move', 'held-velocity', 'held-length', 'held-cond'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'module', fire: 'row', uses: 'eat', rows: ['row-select', 'roll-pitch'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'module', fire: 'cursor', uses: 'eat', rows: ['steps-page'] },   // (the cursor a step a click, D-1998)
    { on: 'turn K1-K4', pages: ['seq'], if: 'roll_key', fire: 'step_where', uses: 'eat' },   // (as FX above, D-2036)
    { on: 'turn K1', held: 'OCT-', pages: ['seq'], if: 'no_step_nsr', fire: 'step_where', uses: 'held eat' },
    { on: 'turn K1-K4', pages: ['seq'], if: 'no_step_nsr', fire: 'track_knobs', uses: 'eat', rows: ['track-knobs'] },
    { on: 'turn SELECT', pages: ['env'], fire: 'track_pick', uses: 'eat', rows: ['track'] },
    { on: 'turn ALGO', pages: ['env'], fire: 'track_walk', uses: 'eat', rows: ['track-page'] },
    { on: 'turn K1-K4', pages: ['env'], fire: 'page_rows', uses: 'eat', rows: ['track-defaults', 'clear-all'] },
    { on: 'pass', pages: ['menu', 'seq', 'song', 'env', 'other'], if: '!menu_page', fire: 'none', uses: 'stop' },
    { on: 'pass', pages: ['device'], fire: 'device_focus', inside: ['devices', 'device-pages'] },
    { on: 'pass', fire: 'page_rows', inside: ['adjust', 'rec-lock', 'fine', 'delay-max', 'menu-set'] },
  ],
  keys: [
    { on: 'up any', fire: 'key_up' },
    { on: 'down any', held: 'ARP', pages: MUSIC, if: '!sb', fire: 'perf_key', uses: 'held stop', rows: ['arp-switch'] },
    { on: 'down any', held: 'FX', if: 'fx_fill', fire: 'none', uses: 'held stop' },
    { on: 'down any', held: 'LFO', if: 'take', fire: 'erase_key', uses: 'held stop', rows: ['erase-key'] },
    { on: 'down any', held: 'LFO', pages: ['seq'], if: 'sr_roll', fire: 'sr_note', uses: 'held stop', rows: ['sr-note'] },
    { on: 'down any', held: 'LFO', if: '!sb', fire: 'none', uses: 'held stop' },
    { on: 'down black', held: PALETTE_BUTTON, if: '!help', fire: 'palette', uses: 'held stop', rows: ['palette', 'palette-save'] },
    { on: 'down black', held: TRACK_BUTTON, pages: MUSIC, if: 'live_keys', fire: 'track_key', uses: 'held stop', rows: ['track-key'] },
    { on: 'down black', held: 'REC', pages: ['env', 'seq'], if: 'live_keys', fire: 'arm', uses: 'held stop', rows: ['arm'] },
    // REC never interrupts a live take. A card or SEQ + REC also owns the gesture: no cursor move or note.
    { on: 'down white', held: 'REC', pages: ['seq'], if: 'take', fire: 'none', uses: 'held stop' },
    { on: 'down white', held: 'REC', pages: ['seq'], if: 'rec_white', fire: 'step_record_at', uses: 'held stop', rows: ['step-record-there'] },
    { on: 'down any', held: 'REC', if: '!sb', fire: 'none', uses: 'held stop' },
    ...(MODERN146 ? [{ on: 'down black', held: 'SEQ', pages: ['song'], if: 'live_keys', fire: 'mute', uses: 'held stop', rows: ['song-mute'] }] satisfies Binding[] : []),
    { on: 'down black', held: SONG_BUTTON, pages: ['song'], if: 'live_keys', fire: 'loop_key', uses: 'held stop', rows: ['song-sel'] },
    { on: 'down white', held: SONG_BUTTON, pages: ['song'], if: 'live_keys', fire: 'cue_key', uses: 'held stop', rows: ['song-cue'] },
    { on: 'down black', held: 'SEQ', pages: ['seq', 'env'], if: 'help', fire: 'none', uses: 'held stop' },
    { on: 'down black', held: 'SEQ', pages: ['seq', 'env'], if: '!sr', fire: 'loop_key', uses: 'held stop', rows: ['pattern-pick'] },
    { on: 'down any', held: 'SEQ', if: '!sb', fire: 'none', uses: 'held stop' },
    { on: 'down black', held: 'PLAY', pages: MODERN146 ? ['device', 'menu', 'seq', 'env'] : undefined, if: 'live_keys', fire: 'mute', uses: 'held stop', rows: ['mute'] },
    ...(MODERN146 ? [
      { on: 'down black', held: 'SEL', pages: ['env'], if: 'live_keys', fire: 'solo', uses: 'held stop', rows: ['solo'] },
    ] satisfies Binding[] : [
      { on: 'down white', held: 'PLAY', if: 'live_keys', fire: 'solo', uses: 'held stop', rows: ['solo'] },
    ] satisfies Binding[]),
    { on: 'down any', held: 'PLAY', if: '!sb', fire: 'none', uses: 'held stop' },
    { on: 'down any', held: 'SEL', pages: ['seq', 'song'], if: 'help', fire: 'none', uses: 'held stop' },
    ...(MODERN146 ? [{ on: 'down black', held: 'SEL', pages: ['seq'], if: 'drum', fire: 'solo', uses: 'held stop', rows: ['solo', 'solo-record'] }] satisfies Binding[] : []),
    // A reserved black key must not reach the grid, step recorder or live keyboard.
    { on: 'down black', held: 'SEL', pages: ['seq', 'env', 'song'], fire: 'none', uses: 'held stop' },
    { on: 'down white', held: 'SEL', pages: ['seq', 'song'], if: '!sr', fire: 'hand', uses: 'held stop', rows: ['hand'] },
    { on: 'down white', held: 'SEL', pages: ['seq'], if: 'sr', fire: 'sr_jump', uses: 'held stop', rows: ['sr-jump'] },
    { on: 'down black', held: 'SEL', pages: ['device'], if: 'live_keys', fire: 'dev_key', uses: 'held stop', rows: ['arm-device'] },
    { on: 'down black', held: 'FX', pages: ['device'], if: 'live_keys', fire: 'dev_key', uses: 'held stop', rows: ['fx-switch'] },
    { on: 'down any', held: 'FX', pages: ['device'], if: '!sb', fire: 'none', uses: 'held stop' },
    { on: 'down black', held: 'SAVE', pages: ['device'], if: 'live_keys', fire: 'dev_key', uses: 'held stop', rows: ['store'] },
    // (SAVE + black key n: the pattern on screen copied to pattern n on STEPS, TRACKS and SONG; + white key n: SONG the
    // selected entry, STEPS the selected drum hit, whole roll step or single held pitch, to place n)
    { on: 'down black', held: 'SAVE', pages: ['seq', 'env', 'song'], if: '!help', fire: 'pattern_copy', uses: 'held stop', rows: ['pattern-copy'] },
    { on: 'down white', held: 'SAVE', pages: ['song'], if: '!help', fire: 'copy_key', uses: 'held stop', rows: ['song-dup'] },
    { on: 'down white', held: 'SAVE', pages: ['seq'], if: '!help', fire: 'copy_key', uses: 'held stop', rows: ['held-copy'] },
    // (SAVE held + any other key: SAVE used, so its release saves nothing; the bar says where SAVE + that key works, D-1917,
    // D-2004, #2048)
    { on: 'down any', held: 'SAVE', if: '!sb', fire: 'save_where', uses: 'held stop' },
    { on: 'down white', pages: ['song'], if: 'keys_free', fire: 'song_key', uses: 'stop', rows: ['song-cursor-key'] },
    { on: 'down black', pages: ['song'], if: 'keys_free', fire: 'song_key', uses: 'stop', rows: ['song-pattern-key'] },
    { on: 'down any', pages: ['song'], fire: 'none', uses: 'stop' },   // (no notes on SONG: a key with a button held does nothing)
    { on: 'down any', if: 'paged', fire: 'none', uses: 'stop' },
  ],
};
