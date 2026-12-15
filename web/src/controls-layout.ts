// SPDX-License-Identifier: GPL-3.0-only
// How the FM-1 dispatches its controls (#552): a layout is the ordered lists of bindings the firmware walks for each pass
// of input, one list for the buttons, one for the knobs and one for the keys held with a button. `npm run export-defs`
// writes them into firmware/src/controls.h as rows of seven bytes, and panel.c walks them (bind_edges, bind_knobs,
// bind_keys); each binding's `fire` is a case in panel.c that does the work, each `if` a case of panel.c bind_if.
// CLASSIC is the layout of 1.43: its order is the order panel.c tested its controls in before the table, so the table
// changes nothing (tools/dispatch_diff.sh feeds the same input to a build of main and to this one and compares).
// A binding names the rows of controls.ts it dispatches (`rows`: export-defs checks that the row's gesture is the
// binding's: its held button and a part of its gesture), the rows its effect dispatches itself (`inside`, such as the
// SONG page's knobs), and CODE names the rows panel.c dispatches before or after the table (the notes, out_combo ...).
// Every row of controls.ts is one of these, so a gesture whose dispatch changes without its row fails export-defs.
import { BUTTON_ID, ENCODER_ID, LAYOUT_NAME, rowsOf, type Button, type ControlRow, type LayoutKey, type Part } from './controls';

/** the firmware's pages (panel.c page): a device page, the menu, the SEQ page, the environment, SONG, any other */
export const PAGES = ['device', 'menu', 'seq', 'env', 'song', 'other'] as const;
export type Page = (typeof PAGES)[number];

/** one binding:
 *  on: what sets it off. Buttons: 'press X' / 'release X' (X: a button, OCT for either OCT, several apart: any of them,
 *  '*' any button; a release only reaches the table when the button was not used, see `unless`), 'pass' every pass.
 *  Knobs: 'turn X' (SELECT, ALGO, K1..K4, PRESET; several, or K1-K4: any of them turned), 'pass'. Keys: 'down X' / 'up X'
 *  (X: black, white or any).
 *  held: a button that must be held. pages: where (any when left out). if: a condition (panel.c bind_if), '!' for not.
 *  fire: the effect (panel.c's case). uses: 'held' the held button is used (its release then does nothing of its own),
 *  'trig' the button pressed is used too, 'pen' SEL's release opens no SONG page, 'eat' nothing after it in the list sees
 *  the button (or the knob's turn), 'stop' nothing after it in the list runs, 'else' only when the binding before it
 *  did not fire, 'unless' only when the button let go was not used */
export interface Binding {
  on: string;
  held?: Button;
  pages?: Page[];
  if?: string;
  fire: string;
  uses?: string;
  rows?: string[];
  inside?: string[];
}
export interface Layout { key: LayoutKey; edges: Binding[]; knobs: Binding[]; keys: Binding[] }

/** the conditions a binding can name (panel.c bind_if's cases BI_<NAME>) */
export const BIND_CONDITIONS = [   // (at most 63: a row keeps one in 6 bits)
  'sb', 'fill', 'seq_rec', 'erase', 'browser', 'oct_banks', 'drum_banks', 'sr', 'sr_mapless', 'drum_nsr', 'play_keys',
  'npk_nsr', 'npk_nsr_held', 'keep', 'undo', 'learning', 'held_step', 'held_step_nsr', 'no_step_nsr', 'lock_page',
  'held_drum', 'held_roll', 'roll', 'module', 'sr_roll', 'menu_page', 'list', 'live_keys', 'rec_white', 'help',
  'layer_held', 'locked', 'sel_long', 'step_on', 'lock_page_m', 'take', 'erase_on', 'live_rec',
] as const;

const ELSEWHERE: Page[] = ['device', 'menu', 'env', 'song', 'other'];
const SEQ_ROWS = ['step', 'row-key', 'accent', 'tie', 'sr-keys', 'sr-chord', 'sr-accent', 'sr-note', 'sr-back', 'sr-back-sel'];

/** the rows panel.c dispatches outside the table, and where */
export const CODE: Record<string, string> = {
  'out-35mm': 'panel.c out_combo: HOME + OCT- + OCT+ held 2 s, before the table',
  'learn-row': 'panel.c learn_knob: learn mode takes K1..K4 before the table',
  'sb-devices': 'panel.c panel_encoders: in sandbox mode SELECT goes out as MIDI for the editor',
  'sb-pages': 'panel.c panel_encoders: in sandbox mode ALGO goes out as MIDI for the editor',
  'sb-buttons': 'panel.c panel_edges: in sandbox mode the buttons go out as MIDI, a nudge says where they work',
  'chord-quality': 'panel.c panel_key: a Harmonizer\'s chord keys, after the table',
  'chord-add': 'panel.c panel_key: a Harmonizer\'s chord keys, after the table',
  'chord-inversion': 'panel.c panel_key: a Harmonizer\'s inversion keys, after the table',
  'roll-keys': 'panel.c panel_key: the notes, after the table',
  'take': 'panel.c panel_key: the notes into a live take, after the table',
  'take-accent': 'panel.c panel_key: the notes, FX held the accent\'s velocity, after the table',
  'pen': 'panel.c panel_key: SEL held + a key on the piano roll, after the table',
  ...Object.fromEntries(SEQ_ROWS.map((r) => [r, 'panel.c panel_key: the SEQ page\'s keys (seq_ui.c seq_key), after the table'])),
};

/** the layout of 1.43 */
export const CLASSIC: Layout = {
  key: 'classic',
  edges: [
    { on: 'press FX', held: 'SEQ', if: '!sb', fire: 'fill', uses: 'held', rows: ['fill', 'fill-latch'] },
    { on: 'pass', if: 'fill', fire: 'fill_hold' },
    { on: 'press LFO', held: 'SEQ', if: 'seq_rec', fire: 'erase_notes', uses: 'held', rows: ['rec-erase-notes', 'take-erase'] },
    { on: 'pass', if: 'erase', fire: 'erase_hold' },
    { on: 'pass', fire: 'cancel_asks' },
    { on: 'press *', if: 'browser', fire: 'browser_buttons' },
    { on: 'press REC', held: 'SEQ', pages: ['seq'], fire: 'clear', uses: 'held trig eat', rows: ['clear'] },
    { on: 'press REC', held: 'SEQ', pages: ['song'], fire: 'song_delete', uses: 'held trig eat', rows: ['song-delete'] },
    { on: 'press OCT+', held: 'SEQ', pages: ['seq'], fire: 'pattern_double', uses: 'held trig', rows: ['pattern-double'] },
    { on: 'press OCT-', held: 'SEQ', pages: ['seq'], fire: 'pattern_halve', uses: 'held trig', rows: ['pattern-halve'] },
    { on: 'release OCT', pages: ['menu'], fire: 'none', uses: 'eat' },
    { on: 'release OCT', if: 'oct_banks', fire: 'drum_bank', uses: 'eat', rows: ['drum-bank'] },
    { on: 'release OCT', held: 'SEL', pages: ['seq'], if: 'drum_banks', fire: 'drum_bank', uses: 'pen eat', rows: ['drum-bank-seq'] },
    { on: 'press FX', held: 'SEL', pages: ['seq'], if: 'sr_mapless', fire: 'preview', rows: ['sr-preview-off', 'sr-preview-on'] },
    { on: 'press LFO', held: 'FX', pages: ['seq'], if: 'drum_nsr', fire: 'drone' },
    { on: 'press FX', held: 'LFO', pages: ['seq'], if: 'drum_nsr', fire: 'drone', uses: 'else', rows: ['row-drone'] },
    { on: 'press LFO', pages: ['song'], fire: 'song_cue', uses: 'eat', rows: ['song-cue'] },
    { on: 'press LFO', pages: ['seq'], if: 'sr', fire: 'sr_lfo', rows: ['sr-rest'] },
    { on: 'release OCT', pages: ['seq'], if: 'npk_nsr_held', fire: 'micro', uses: 'eat', rows: ['held-micro'] },
    { on: 'release OCT', pages: ['seq'], if: '!play_keys', fire: 'row_offset', rows: ['held-row-offset'] },
    { on: 'release OCT', pages: ['seq'], if: 'npk_nsr', fire: 'steps_page', uses: 'eat', rows: ['steps-page'] },
    { on: 'press FX LFO', pages: ['seq'], fire: 'none', uses: 'eat' },
    { on: 'release SEQ', pages: ['song'], fire: 'back', uses: 'unless', rows: ['seq-back'] },
    { on: 'release SEQ', pages: ['seq'], if: 'sr', fire: 'sr_stop', uses: 'unless else' },
    { on: 'release SEQ', fire: 'open_seq', uses: 'unless else', rows: ['seq', 'seq-back'] },
    { on: 'press SEL', fire: 'fresh' },
    { on: 'press SEL', held: 'SEQ', pages: ['seq'], fire: 'browse', uses: 'held trig pen', rows: ['pattern-browse'] },
    { on: 'release SEL', pages: ['seq'], fire: 'song_page', rows: ['song-page'] },
    { on: 'release SEL', fire: 'sel', uses: 'unless else', inside: ['arm-device', 'fx-switch', 'arm-several', 'env-arm', 'song-back'] },
    { on: 'press ENV', fire: 'fresh' },
    { on: 'release ENV', fire: 'env', uses: 'unless', rows: ['env'] },
    { on: 'release SEQ', fire: 'fresh' },
    { on: 'release REC', pages: ['seq'], fire: 'step_record', uses: 'unless', rows: ['step-record', 'sr-end'] },
    { on: 'release REC', fire: 'record', uses: 'unless else', rows: ['rec'] },
    { on: 'release REC', fire: 'fresh' },
    { on: 'release OCT', fire: 'octave', rows: ['octave'] },
    { on: 'press SAVE', held: 'ENV', fire: 'store', uses: 'held eat', rows: ['store'] },
    { on: 'press SAVE', held: 'SEQ', pages: ['seq'], fire: 'pattern_copy', uses: 'held eat', rows: ['pattern-copy'] },
    { on: 'press SAVE', held: 'FX', pages: ['seq'], if: 'keep', fire: 'pattern_keep', uses: 'eat', rows: ['pattern-new'] },
    { on: 'press SAVE', held: 'SEL', pages: ['seq'], fire: 'none', uses: 'pen eat' },
    { on: 'press SAVE', fire: 'save', rows: ['save', 'menu-save'] },
    { on: 'press GLO', held: 'SEQ', if: 'undo', fire: 'undo', uses: 'held eat', rows: ['undo'] },
    { on: 'press GLO', held: 'PLAY', fire: 'tap_tempo', uses: 'held eat', rows: ['tap-tempo'] },
    { on: 'pass', fire: 'patch_buttons', inside: ['glo', 'fx-open', 'menu-back'] },
    { on: 'pass', fire: 'page_hold' },
    { on: 'pass', fire: 'glo_hold', inside: ['menu-run'] },
    { on: 'press HOME', fire: 'fresh' },
    { on: 'press HOME', held: 'SEQ', pages: ['seq'], fire: 'clear_all', uses: 'held trig', rows: ['clear-all'] },
    { on: 'press SEL', held: 'HOME', pages: ['seq'], fire: 'learn', uses: 'held trig pen', rows: ['learn-mode'] },
    { on: 'press SEL', held: 'HOME', pages: ELSEWHERE, fire: 'learn', uses: 'held trig', rows: ['learn-mode'] },
    { on: 'release HOME', pages: ['seq'], if: 'sr', fire: 'sr_stop', uses: 'unless' },
    { on: 'release HOME', if: 'learning', fire: 'learn_end', uses: 'unless else', rows: ['learn-end'] },
    { on: 'release HOME', fire: 'home', uses: 'unless else', rows: ['home', 'list-home', 'menu-back'] },
    { on: 'press PLAY', held: 'SEQ', if: '!sb', fire: 'play_once', uses: 'held trig eat', rows: ['play-once'] },
    { on: 'press PLAY', fire: 'fresh' },
    { on: 'release PLAY', fire: 'play', uses: 'unless', rows: ['play'], inside: ['sr-live'] },
  ],
  knobs: [
    { on: 'pass', pages: ['menu'], fire: 'menu_knobs', inside: ['menu-areas', 'menu-pages', 'menu-scroll', 'menu-patches'] },
    { on: 'turn PRESET', held: 'PLAY', fire: 'tempo', uses: 'held stop', rows: ['tempo'] },
    { on: 'turn PRESET', if: 'browser', fire: 'browser_step', uses: 'stop' },
    { on: 'turn PRESET', held: 'HOME', fire: 'patch', uses: 'stop', rows: ['patch'] },
    { on: 'turn PRESET', pages: ['seq'], if: 'held_step_nsr', fire: 'ratchet', uses: 'stop', rows: ['held-ratchet'] },
    { on: 'turn PRESET', pages: ['seq', 'song'], fire: 'pattern', uses: 'stop', rows: ['pattern', 'song-preset'], inside: ['pattern-load'] },
    { on: 'turn PRESET', fire: 'device_preset', uses: 'stop', rows: ['device-presets', 'env-presets'] },
    { on: 'pass', pages: ['device'], if: 'sb', fire: 'sandbox_knobs', uses: 'stop', inside: ['sb-adjust'] },
    { on: 'pass', pages: ['song'], fire: 'song_knobs', uses: 'stop',
      inside: ['song-entry', 'song-pattern', 'song-add', 'song-dup', 'song-shift', 'song-repeat', 'song-play', 'song-sel'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'held_step_nsr', fire: 'lock_page', uses: 'eat', rows: ['lock-pages'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'lock_page', fire: 'lock', uses: 'eat', rows: ['lock-rows'] },
    { on: 'turn SELECT ALGO', held: 'SEQ', pages: ['seq'], if: 'no_step_nsr', fire: 'shift', uses: 'held eat', rows: ['shift'] },
    { on: 'turn ALGO', pages: ['seq'], fire: 'track', uses: 'eat', rows: ['track'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'held_drum', fire: 'chance', uses: 'eat', rows: ['held-chance-select'] },
    { on: 'turn K3', pages: ['seq'], if: 'held_roll', fire: 'chance', uses: 'eat' },
    { on: 'turn SELECT', pages: ['seq'], if: 'module', fire: 'row', uses: 'eat', rows: ['row-select', 'roll-view'], inside: ['roll-pitch'] },
    { on: 'turn K1 K2', pages: ['seq'], if: 'held_step', fire: 'step_value', uses: 'eat', rows: ['held-velocity'] },
    { on: 'turn K4', pages: ['seq'], if: 'held_step_nsr', fire: 'condition', uses: 'eat', rows: ['held-cond'] },
    { on: 'turn K4', pages: ['seq'], if: 'sr', fire: 'sr_cursor', uses: 'eat', rows: ['sr-cursor'] },
    { on: 'turn K2 K3', pages: ['seq'], if: 'sr_roll', fire: 'sr_step', rows: ['sr-velocity', 'sr-length'] },
    { on: 'turn K3', held: 'SEQ', pages: ['seq'], if: 'no_step_nsr', fire: 'swing_note', uses: 'held pen eat', rows: ['swing-note'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'no_step_nsr', fire: 'track_knobs', uses: 'eat', rows: ['track-knobs'] },
    { on: 'turn SELECT', pages: ['env'], fire: 'env_row', uses: 'eat', rows: ['env-rows'] },
    { on: 'turn ALGO', pages: ['env'], fire: 'env_preset', uses: 'eat', rows: ['env-presets-algo'] },
    { on: 'pass', pages: ['menu', 'seq', 'song', 'other'], if: '!menu_page', fire: 'none', uses: 'stop' },
    { on: 'turn SELECT', if: 'list', fire: 'leave_list' },
    { on: 'turn ALGO', if: 'list', fire: 'list_page', uses: 'eat', rows: ['list-pages'] },
    { on: 'pass', pages: ['device'], fire: 'device_focus', inside: ['devices', 'device-pages'] },
    { on: 'pass', fire: 'page_rows', inside: ['adjust', 'rec-lock', 'rec-erase', 'fine', 'env-first-page', 'menu-set'] },
  ],
  keys: [
    { on: 'down black', held: 'REC', if: 'live_keys', fire: 'arm', uses: 'held stop', rows: ['arm'] },
    { on: 'down black', held: 'SEQ', if: 'live_keys', fire: 'mute', uses: 'held stop', rows: ['mute'] },
    { on: 'down white', held: 'SEQ', if: 'live_keys', fire: 'solo', uses: 'held stop', rows: ['solo'] },
    { on: 'down white', held: 'REC', pages: ['seq'], if: 'rec_white', fire: 'step_record_at', uses: 'held stop', rows: ['step-record-there'] },
    { on: 'down any', held: 'HOME', if: '!help', fire: 'palette', uses: 'stop', rows: ['palette', 'palette-save'] },
    { on: 'up any', fire: 'palette_up' },
  ],
};

/** the modern layout (#552 stage 2: the clean slate the owner approved on 2026-12-14). Its order follows CLASSIC's where it
 *  keeps CLASSIC's bindings; what it adds: a layer held + HOME locks it open, SEQ + REC held 2 s fills a ring that clears
 *  (ENV + REC: everything), REC held + a key or a knob during a take erases as it plays, HOME + OCT undo and redo, SEQ
 *  again the SONG page, SEL held 1 s the layer of devices, ENV the track's defaults, PLAY's and REC's knobs the values
 *  their bars name, a held step's knobs at once with the grid in view (in step record the cursor's step is the held one;
 *  owner, 2026-12-14). A knob turn needs at most one held control (owner, 2026-12-14; checkOneHeld) */
export const MODERN: Layout = {
  key: 'modern',
  edges: [
    { on: 'press FX', held: 'SEQ', if: '!sb', fire: 'fill', uses: 'held', rows: ['fill', 'fill-latch'] },
    { on: 'pass', if: 'fill', fire: 'fill_hold' },
    { on: 'pass', fire: 'ring' },
    { on: 'press HOME', if: 'locked', fire: 'unlock', uses: 'trig eat' },
    { on: 'press HOME', if: 'layer_held', fire: 'lock', uses: 'trig eat', rows: ['lock'] },
    { on: 'press REC', held: 'ENV', pages: ['seq'], fire: 'ring_all', uses: 'held trig eat', rows: ['clear-all'] },
    { on: 'press REC', held: 'SEQ', pages: ['seq', 'song'], fire: 'ring_start', uses: 'held trig eat', rows: ['clear', 'song-delete'] },
    { on: 'press OCT+', held: 'SEQ', pages: ['seq'], fire: 'pattern_double', uses: 'held trig', rows: ['pattern-double'] },
    { on: 'press OCT-', held: 'SEQ', pages: ['seq'], fire: 'pattern_halve', uses: 'held trig', rows: ['pattern-halve'] },
    { on: 'press OCT-', held: 'HOME', if: 'undo', fire: 'undo_only', uses: 'held trig eat', rows: ['undo'] },
    { on: 'press OCT+', held: 'HOME', if: 'undo', fire: 'redo', uses: 'held trig eat', rows: ['redo'] },
    { on: 'release OCT', pages: ['menu'], fire: 'none', uses: 'eat' },
    { on: 'release OCT', if: 'oct_banks', fire: 'drum_bank', uses: 'eat', rows: ['drum-bank'] },
    { on: 'press FX', held: 'SEL', pages: ['seq'], if: 'sr_mapless', fire: 'preview', rows: ['sr-preview-off', 'sr-preview-on'] },
    { on: 'press LFO', pages: ['seq'], if: 'sr', fire: 'sr_lfo', rows: ['sr-rest'] },
    { on: 'release OCT', pages: ['seq'], if: 'npk_nsr_held', fire: 'micro', uses: 'eat', rows: ['held-micro'] },
    { on: 'release OCT', pages: ['seq'], if: '!play_keys', fire: 'row_offset', rows: ['held-row-offset'] },
    { on: 'release OCT', pages: ['seq'], if: 'npk_nsr', fire: 'steps_page', uses: 'eat', rows: ['steps-page'] },
    { on: 'press FX LFO', pages: ['seq'], fire: 'none', uses: 'eat' },
    { on: 'release SEQ', pages: ['song'], fire: 'back', uses: 'unless', rows: ['seq-back'] },
    { on: 'release SEQ', pages: ['seq'], if: 'sr', fire: 'sr_stop', uses: 'unless else' },
    { on: 'release SEQ', pages: ['seq'], fire: 'song_open', uses: 'unless else', rows: ['seq-song'] },
    { on: 'release SEQ', fire: 'open_seq', uses: 'unless else', rows: ['seq'] },
    { on: 'press SEL', fire: 'fresh' },
    { on: 'press SEL', held: 'HOME', pages: ['seq'], fire: 'learn', uses: 'held trig pen', rows: ['learn-mode'] },
    { on: 'press SEL', held: 'HOME', pages: ELSEWHERE, fire: 'learn', uses: 'held trig', rows: ['learn-mode'] },
    { on: 'pass', if: 'sel_long', fire: 'sel_layer', inside: ['arm-several'] },
    { on: 'release SEL', pages: ['song'], fire: 'song_cue', uses: 'unless', rows: ['song-cue'] },
    { on: 'release SEL', pages: ['device'], fire: 'sel', uses: 'unless', inside: ['arm-device', 'fx-switch'] },
    { on: 'press ENV', fire: 'fresh' },
    { on: 'release ENV', fire: 'defaults', uses: 'unless', rows: ['env'] },
    { on: 'release SEQ', fire: 'fresh' },
    { on: 'release REC', pages: ['seq'], fire: 'step_record', uses: 'unless', rows: ['step-record', 'sr-end'] },
    { on: 'release REC', fire: 'rec_wait', uses: 'unless else', rows: ['rec'] },
    { on: 'release REC', fire: 'fresh' },
    { on: 'release OCT', fire: 'octave', rows: ['octave'] },
    { on: 'press SAVE', held: 'ENV', fire: 'env_store', uses: 'held eat', rows: ['store', 'pattern-new'] },
    { on: 'press SAVE', held: 'SEQ', pages: ['seq'], if: 'sr', fire: 'held_copy', uses: 'held eat', rows: ['sr-copy'] },
    { on: 'press SAVE', held: 'SEQ', pages: ['seq'], fire: 'pattern_copy', uses: 'held eat', rows: ['pattern-copy'] },
    { on: 'press SAVE', held: 'SEQ', pages: ['song'], fire: 'song_dup', uses: 'held eat', rows: ['song-dup'] },
    { on: 'press SAVE', pages: ['seq'], if: 'held_step_nsr', fire: 'held_copy', uses: 'eat', rows: ['held-copy'] },
    { on: 'press SAVE', fire: 'save', rows: ['save', 'menu-save'] },
    { on: 'press GLO', held: 'PLAY', fire: 'tap_tempo', uses: 'held eat', rows: ['tap-tempo'] },
    { on: 'pass', fire: 'patch_buttons', inside: ['glo', 'fx-open', 'menu-back'] },
    { on: 'pass', fire: 'page_hold' },
    { on: 'pass', fire: 'glo_hold', inside: ['menu-run'] },
    { on: 'press HOME', fire: 'fresh' },
    { on: 'release HOME', pages: ['seq'], if: 'sr', fire: 'sr_stop', uses: 'unless' },
    { on: 'release HOME', if: 'learning', fire: 'learn_end', uses: 'unless else', rows: ['learn-end'] },
    { on: 'release HOME', fire: 'home', uses: 'unless else', rows: ['home', 'list-home', 'menu-back'] },
    { on: 'press PLAY', held: 'SEQ', if: '!sb', fire: 'play_once', uses: 'held trig eat', rows: ['play-once'] },
    { on: 'press PLAY', fire: 'fresh' },
    { on: 'release PLAY', fire: 'play', uses: 'unless', rows: ['play'], inside: ['sr-live'] },
  ],
  knobs: [
    { on: 'turn K1-K4', held: 'REC', if: 'live_rec', fire: 'erase_locks', uses: 'held stop', rows: ['erase-locks'] },
    { on: 'turn K1-K4', held: 'PLAY', if: '!sb', fire: 'layer_knobs', uses: 'held stop', rows: ['play-page'] },
    { on: 'turn K1-K4', held: 'REC', if: '!sb', fire: 'layer_knobs', uses: 'held stop', rows: ['rec-page'] },
    { on: 'turn PRESET', held: 'PLAY', fire: 'tempo', uses: 'held stop', rows: ['tempo'] },
    { on: 'turn PRESET', held: 'HOME', fire: 'patch', uses: 'stop', rows: ['patch'] },
    { on: 'pass', pages: ['menu'], fire: 'menu_knobs', inside: ['menu-areas', 'menu-pages', 'menu-scroll'] },
    { on: 'turn PRESET', held: 'ENV', pages: ['seq'], fire: 'pattern', uses: 'held stop', rows: ['pattern-load'] },
    { on: 'turn PRESET', pages: ['seq'], if: 'step_on', fire: 'ratchet', uses: 'stop', rows: ['held-ratchet'] },
    { on: 'turn PRESET', pages: ['seq', 'song'], fire: 'pattern', uses: 'stop', rows: ['pattern', 'song-preset'] },
    { on: 'turn PRESET', pages: ['env'], fire: 'none', uses: 'stop' },
    { on: 'turn PRESET', fire: 'device_preset', uses: 'stop', rows: ['device-presets'] },
    { on: 'pass', pages: ['device'], if: 'sb', fire: 'sandbox_knobs', uses: 'stop', inside: ['sb-adjust'] },
    { on: 'pass', pages: ['song'], fire: 'song_knobs', uses: 'stop',
      inside: ['song-entry', 'song-pattern', 'song-add', 'song-shift', 'song-repeat', 'song-play', 'song-sel'] },
    { on: 'turn ALGO', pages: ['seq'], if: 'step_on', fire: 'lock_page', uses: 'eat', rows: ['lock-pages'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'lock_page_m', fire: 'lock', uses: 'eat', rows: ['lock-rows'] },
    { on: 'turn K2 K3', pages: ['seq'], if: 'sr_roll', fire: 'sr_step', uses: 'eat', rows: ['sr-velocity', 'sr-length'] },
    { on: 'turn K1', held: 'HOME', pages: ['seq'], if: 'sr_roll', fire: 'held_knobs', uses: 'held eat', rows: ['sr-micro'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'step_on', fire: 'held_knobs', uses: 'eat', rows: ['held-move', 'held-velocity', 'held-length', 'held-cond'] },
    { on: 'turn SELECT ALGO', held: 'SEQ', pages: ['seq'], if: 'no_step_nsr', fire: 'shift', uses: 'held eat', rows: ['shift'] },
    { on: 'turn ALGO', pages: ['seq'], fire: 'track', uses: 'eat', rows: ['track'] },
    { on: 'turn SELECT', held: 'HOME', pages: ['seq'], if: 'sr_roll', fire: 'row', uses: 'eat', rows: ['roll-pitch'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'sr', fire: 'sr_select', uses: 'eat', rows: ['sr-cursor'] },
    { on: 'turn SELECT', pages: ['seq'], if: 'held_step', fire: 'none', uses: 'eat' },
    { on: 'turn SELECT', pages: ['seq'], if: 'module', fire: 'row', uses: 'eat', rows: ['row-select', 'roll-view'], inside: ['roll-pitch'] },
    { on: 'turn K1-K4', held: 'ENV', pages: ['seq'], if: 'no_step_nsr', fire: 'track_defaults', uses: 'held eat', rows: ['track-defaults'] },
    { on: 'turn K3', held: 'SEQ', pages: ['seq'], if: 'no_step_nsr', fire: 'swing_note', uses: 'held pen eat', rows: ['swing-note'] },
    { on: 'turn K1-K4', pages: ['seq'], if: 'no_step_nsr', fire: 'track_knobs', uses: 'eat', rows: ['track-knobs'] },
    { on: 'turn ALGO', pages: ['env'], fire: 'defaults_page', uses: 'eat', rows: ['def-pages'] },
    { on: 'turn K1-K4', pages: ['env'], fire: 'page_rows', uses: 'eat', rows: ['def-values'] },
    { on: 'pass', pages: ['menu', 'seq', 'song', 'env', 'other'], if: '!menu_page', fire: 'none', uses: 'stop' },
    { on: 'turn SELECT', if: 'list', fire: 'leave_list' },
    { on: 'turn ALGO', if: 'list', fire: 'list_page', uses: 'eat', rows: ['list-pages'] },
    { on: 'pass', pages: ['device'], fire: 'device_focus', inside: ['devices', 'device-pages'] },
    { on: 'pass', fire: 'page_rows', inside: ['adjust', 'rec-lock', 'fine', 'menu-set'] },
  ],
  keys: [
    { on: 'down any', held: 'REC', if: 'take', fire: 'erase_key', uses: 'held stop', rows: ['erase-key'] },
    { on: 'up any', if: 'erase_on', fire: 'erase_key_up' },
    { on: 'down black', held: 'REC', if: 'live_keys', fire: 'arm', uses: 'held stop', rows: ['arm'] },
    { on: 'down black', held: 'SEQ', if: 'live_keys', fire: 'mute', uses: 'held stop', rows: ['mute'] },
    { on: 'down white', held: 'SEQ', if: 'live_keys', fire: 'solo', uses: 'held stop', rows: ['solo'] },
    { on: 'down any', held: 'HOME', if: '!help', fire: 'palette', uses: 'stop', rows: ['palette', 'palette-save'] },
    { on: 'up any', fire: 'palette_up' },
  ],
};

export const LAYOUTS: Layout[] = [CLASSIC, MODERN];

// ---- the rows as the firmware reads them

const USES = ['held', 'trig', 'pen', 'eat', 'else', 'unless', 'stop'] as const;
const KNOB_CH: Record<string, number> = { SELECT: ENCODER_ID.SELECT, ALGO: ENCODER_ID.ALGO, K1: 2, K2: 3, K3: 4, K4: 5, PRESET: ENCODER_ID.PRESET };
const KEY_CLASS: Record<string, number> = { black: 1, white: 2, any: 4 };
export type Table = 'edges' | 'knobs' | 'keys';

/** a binding's trigger: kind (0 every pass, 1 press / turn / down, 2 release / up) and its mask (buttons by matrix id,
 *  knobs by panel_encoders' index, keys: 1 black, 2 white, 4 any) */
export function trigger(t: Table, on: string): { kind: number; mask: number } {
  if (on === 'pass') return { kind: 0, mask: 0 };
  const [verb, ...what] = on.split(' ');
  const kind = { edges: { press: 1, release: 2 }, knobs: { turn: 1 }, keys: { down: 1, up: 2 } }[t][verb as 'press'];
  if (!kind || !what.length) throw new Error(`controls-layout: ${t}: "${on}" is no trigger`);
  let mask = 0;
  for (const w of what) {
    if (t === 'edges') {
      if (w === '*') mask |= (1 << 14) - 1;
      else if (w === 'OCT') mask |= 3;
      else if (w in BUTTON_ID) mask |= 1 << BUTTON_ID[w as Button];
      else throw new Error(`controls-layout: "${on}": no button ${w}`);
    } else if (t === 'knobs') {
      if (w === 'K1-K4') mask |= 0b111100;
      else if (w in KNOB_CH) mask |= 1 << KNOB_CH[w];
      else throw new Error(`controls-layout: "${on}": no knob ${w}`);
    } else if (w in KEY_CLASS) mask |= KEY_CLASS[w];
    else throw new Error(`controls-layout: "${on}": no key ${w}`);
  }
  return { kind, mask };
}

/** a part of a row's gesture as a trigger mask of table t (0: not one of its kind) */
function partMask(t: Table, p: Part): number {
  if (t === 'edges') return 'button' in p ? (p.button === 'OCT' ? 3 : 1 << BUTTON_ID[p.button]) : 0;
  if (t === 'knobs') return 'encoder' in p ? 1 << ENCODER_ID[p.encoder] : 'knobs' in p ? [...p.knobs].reduce((m, d) => m | 1 << (Number(d) + 1), 0) : 0;
  return 'key' in p ? (p.key === 'black' ? 5 : p.key === 'white' ? 6 : 7) : 0;   // (a trigger of any key takes every key)
}

/** a layout's checks: every name and word known, each binding's rows have its gesture, every row of controls.ts is
 *  dispatched (by a binding, inside one's effect or by CODE); throws with what is wrong */
export function checkLayout(l: Layout): void {
  if (BIND_CONDITIONS.length > 63) throw new Error('controls-layout: more than 63 conditions (a row keeps one in 6 bits)');
  const rows = rowsOf(l.key), name = LAYOUT_NAME[l.key];
  const ids = new Set(rows.map((r) => r.id));
  const seen = new Set(Object.keys(CODE));
  for (const t of ['edges', 'knobs', 'keys'] as Table[]) {
    if (l[t].length > 255) throw new Error(`controls-layout: ${name} ${t}: more than 255 bindings`);
    l[t].forEach((b, i) => {
      const at = `${name} ${t} ${i} (${b.on} -> ${b.fire})`;
      const { kind, mask } = trigger(t, b.on);
      for (const u of (b.uses ?? '').split(' ').filter(Boolean))
        if (!(USES as readonly string[]).includes(u)) throw new Error(`controls-layout: ${at}: uses "${u}"`);
      if (b.if && !(BIND_CONDITIONS as readonly string[]).includes(b.if.replace(/^!/, ''))) throw new Error(`controls-layout: ${at}: no condition ${b.if}`);
      if (!/^[a-z_]+$/.test(b.fire)) throw new Error(`controls-layout: ${at}: fire "${b.fire}"`);
      if ((b.uses ?? '').includes('else') && i === 0) throw new Error(`controls-layout: ${at}: 'else' with nothing before it`);
      if ((b.uses ?? '').includes('unless') && (t !== 'edges' || kind !== 2 || mask & (mask - 1))) throw new Error(`controls-layout: ${at}: 'unless' is for the release of one button`);
      for (const id of [...(b.rows ?? []), ...(b.inside ?? [])]) {
        if (!ids.has(id)) throw new Error(`controls-layout: ${at}: no row ${id} in ${name}`);
        seen.add(id);
      }
      for (const id of b.rows ?? []) {
        const g = (rows.find((r) => r.id === id) as ControlRow).gesture;
        const hold = g.hold === 'step' || g.hold === 'row' || g.hold === 'layer' ? undefined : g.hold;
        if (hold !== b.held) throw new Error(`controls-layout: ${at}: row ${id} is held with ${g.hold ?? 'nothing'}, the binding with ${b.held ?? 'nothing'}`);
        if (kind && !g.do.some((p) => partMask(t, p) & mask)) throw new Error(`controls-layout: ${at}: row ${id}'s gesture is not "${b.on}"`);
      }
    });
  }
  const left = [...ids].filter((id) => !seen.has(id));
  if (left.length) throw new Error(`controls-layout: ${name} dispatches no row ${left.join(', ')} (bind it, name it inside an effect, or in CODE)`);
  if (l.key !== 'classic') checkOneHeld(l);
}

/** the conditions that need a step's key held (a held step counts as a held control; step record's cursor does not) */
const HELD_STEP_IFS = ['held_step', 'held_step_nsr', 'npk_nsr_held', 'held_drum', 'held_roll'];
/** a knob or an encoder turned needs at most one held control (owner, 2026-12-14): a held button, a held step or a
 *  drum row's key held. CLASSIC is exempt (1.43's gestures, frozen). Each row with a turn in its gesture: its `hold`, and
 *  the buttons its `do` holds together with the turn; each knob binding: its held button and a condition that needs a
 *  held step. Throws with the gestures over the limit */
export function checkOneHeld(l: Layout): void {
  const name = LAYOUT_NAME[l.key], bad: string[] = [];
  for (const r of rowsOf(l.key)) {
    const g = r.gesture;
    if (!g.do.some((p) => 'knobs' in p || 'encoder' in p)) continue;
    const held = (g.hold ? 1 : 0) + (g.join === 'together' ? g.do.filter((p) => 'button' in p).length : 0);
    if (held > 1) bad.push(`row ${r.id} (${held} held)`);
  }
  l.knobs.forEach((b, i) => {
    if (b.on === 'pass') return;
    const held = (b.held ? 1 : 0) + (b.if && HELD_STEP_IFS.includes(b.if) ? 1 : 0);
    if (held > 1) bad.push(`knobs ${i} (${b.on} -> ${b.fire}: ${held} held)`);
  });
  if (bad.length) throw new Error(`controls-layout: ${name}: a knob turn needs at most one held control (owner, 2026-12-14): ${bad.join(', ')}`);
}

/** a binding as the firmware's row: on, on_hi (the mask's bits 8..13, the kind in bits 6..7), held (15 none), pages,
 *  cond (BI_ index from 1), fire (index into fires), uses (bits in USES' order; bit 7: the condition must not hold) */
export function bindRow(t: Table, b: Binding, fires: string[]): number[] {
  const { kind, mask } = trigger(t, b.on);
  const cond = b.if ? BIND_CONDITIONS.indexOf(b.if.replace(/^!/, '') as (typeof BIND_CONDITIONS)[number]) + 1 : 0;
  const pages = (b.pages ?? []).reduce((m, p) => m | 1 << PAGES.indexOf(p), 0);
  const uses = (b.uses ?? '').split(' ').filter(Boolean).reduce((m, u) => m | 1 << USES.indexOf(u as (typeof USES)[number]), 0);
  return [mask & 255, (mask >> 8) | kind << 6, b.held === undefined ? 15 : BUTTON_ID[b.held], pages, cond, fires.indexOf(`${t}_${b.fire}`), uses | (b.if?.startsWith('!') ? 128 : 0)];
}
/** every effect of every layout, a table's own first (edges_*, knobs_*, keys_*), each once */
export function fireNames(): string[] {
  const out: string[] = [];
  for (const t of ['edges', 'knobs', 'keys'] as Table[])
    for (const l of LAYOUTS)
      for (const b of l[t])
        if (!out.includes(`${t}_${b.fire}`)) out.push(`${t}_${b.fire}`);
  return out;
}
