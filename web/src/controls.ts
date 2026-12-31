// SPDX-License-Identifier: GPL-3.0-only
// The FM-1's controls, defined once (#553). Every row is one control in one or more states of the FM-1: its gesture, the
// words the controls sheet shows for it, where it shows and in what order, and what it does (its effect). Everything that
// tells a person about the FM-1's controls is made from this table:
//   - the controls sheet (OCT- + OCT+, help_ui.c): `npm run export-defs` writes firmware/src/controls.h, help_rows reads it;
//   - firmware/test/panel_test.c (controls_test.h) drives each row's gesture in its state and checks its effect, so a
//     handler that no longer does what its row says fails the test.
// A row's condition (`when`) names a C function `hc_<name>` in help_ui.c; export-defs checks that it is there.
// panel.c dispatches its buttons, knobs and keys held with a button from a controls layout (controls-layout.ts, #552):
// its bindings name the rows here they dispatch, and export-defs refuses a row whose gesture is not its binding's, or a
// row no binding dispatches.
import { MODERN146 } from './modern146.ts';

/** the states the controls sheet knows (help_ui.c HS_*, in that order): its first tab is named after the one the FM-1 is in */
export const HELP_STATES = ['device', 'env', 'drum', 'roll', 'live', 'song', 'menu', 'sandbox', 'step'] as const;
export type HelpState = (typeof HELP_STATES)[number];
/** a state's name on the sheet's tab */
export const HELP_STATE_NAME: Record<HelpState, string> = {
  device: 'DEVICE', env: 'ENVIRONMENT', drum: 'DRUM STEPS', roll: 'PIANO ROLL', live: 'LIVE TAKE', song: 'SONG', menu: 'SETTINGS',
  sandbox: 'SANDBOX', step: 'STEP RECORD',
};
/** the names in MODERN (D-1914): its environment page is TRACKS */
export const HELP_STATE_NAME_MODERN: Record<HelpState, string> = { ...HELP_STATE_NAME, env: 'TRACKS' };

/** the panel's buttons by matrix id (M-VAVE's order, panel.c; the same as fm1-ui.ts BUTTONS). OCT: either OCT button */
export const BUTTON_ID = { 'OCT-': 0, 'OCT+': 1, FX: 2, SEL: 3, ENV: 4, LFO: 5, EDIT: 6, GLO: 7, HOME: 8, SAVE: 9, ARP: 10, SEQ: 11, PLAY: 12, REC: 13, OCT: 1 } as const;
export type Button = keyof typeof BUTTON_ID;
/** the encoders by their index in panel.c panel_encoders (K1..K4 are 2..5) */
export const ENCODER_ID = { SELECT: 0, ALGO: 1, PRESET: 6 } as const;
export type Encoder = keyof typeof ENCODER_ID;

/** one control a gesture uses */
export type Part =
  | { button: Button }
  | { encoder: Encoder }
  | { knobs: '1' | '2' | '3' | '4' | '123' | '1234' }     // K1..K4: the ones named
  | { key: 'white' | 'black' | 'any' | 'keys' | 'chord' | 'top'; n?: number };   // a white key, a black key (n: black key
                                                        // n), any key, the keys played, keys pressed together, the three highest keys
/** what is done: `do` while `hold` is held. Several parts in `do` are alternatives (either one), or with `join: 'list'`
 * a list of buttons that all do the same, or with `join: 'together'` buttons all pressed together. `how`: tap (a short
 * press), twice (pressed again soon after its release), held (kept down while the keys play), hold 1 s, hold 2 s.
 * `where`: where on the screen it applies ("on END"). `first`: a button pressed and let go before (ENV then SEL: SEL on
 * the page ENV opens) */
export interface Gesture {
  first?: Button;
  hold?: Button | 'step' | 'row' | 'layer';             // 'step': a step's white key held; 'row': a drum row's black key held;
                                                        // 'layer': any button whose held layer shows (HELD_BUTTONS but HOME)
  do: Part[];
  join?: 'or' | 'list' | 'together';
  how?: 'tap' | 'twice' | 'held' | 'hold 1 s' | 'hold 2 s';
  where?: string;
}

/** what a row's gesture changes, as panel_test checks it (firmware/test/controls_test.h ctl_effect) */
export const EFFECTS = [
  'transport', 'play_once', 'record', 'save', 'back', 'menu', 'env', 'seq', 'octave', 'tempo', 'patch', 'store', 'arm', 'mute',
  'focus', 'device_page', 'list_back', 'list_page', 'preset', 'param', 'fine',
  'step', 'row', 'roll_view', 'roll_pitch', 'jump', 'track', 'pattern', 'accent', 'tie', 'step_record', 'step_record_at',
  'velocity', 'chance', 'pitch', 'lock_page', 'lock', 'song_page', 'clear', 'steps_page', 'keys_octave',
  'write', 'chord', 'rest', 'cursor', 'back_clear', 'live', 'end',
  'take', 'take_accent', 'drone', 'play_notes', 'preview',
  'entry', 'entry_pattern', 'add_entry', 'dup_entry', 'transpose', 'song_play', 'song', 'delete_entry', 'back_steps',
  'menu_area', 'menu_page', 'scroll', 'set', 'save_close', 'run_row',
  'editor', 'analog_out', 'chord_button', 'fx_open',
  'pattern_new', 'pattern_load', 'condition', 'fill', 'ratchet', 'micro', 'drum_bank', 'learn_row', 'learn_mode', 'learn_end',
  'pattern_copy', 'fill_latch', 'clear_all', 'pattern_browse', 'pattern_double', 'palette_go', 'palette_save', 'pattern_halve', 'fx_switch',
  'live_lock', 'live_erase', 'live_erase_notes',
  'tap_tempo', 'shift', 'row_offset', 'repeat', 'undo', 'song_cue', 'step_note', 'length', 'swing_note',
  'lock_layer', 'erase_key', 'redo', 'note_move', 'note_copy', 'step_values', 'knob_page', 'seq_set', 'hand', 'entry_switch',
  'song_take', 'arp_toggle', 'arp_panel', 'arp_instrument', 'arp_switch', 'arp_knobs',
  'track_key', 'track_instrument', 'track_delete', 'music_clear', 'tone', 'line_max',
] as const;
export type Effect = (typeof EFFECTS)[number];

/** the conditions a row can show under (help_ui.c hc_<name>); '!name': when it is false */
export const CONDITIONS = ['list', 'dev_presets', 'dev_store', 'dev_keys', 'long_track', 'tracks', 'menu_guide', 'menu_page', 'menu_run', 'roll', 'harm', 'roll_preview', 'roll_silent', 'fx_rack', 'pattern_store', 'oct_banks', 'drum_banks', 'learning', 'fx_effect', 'harm_inv', 'live_rec', 'song_runs', 'taking', 'menu_memory'] as const;
export type Condition = (typeof CONDITIONS)[number];

export interface ControlRow {
  id: string;
  gesture: Gesture;
  /** the sheet's description (after the gesture); '' none. `{list}`: the Page button whose list shows, as the top bar
   * names it (help_ui.c help_fill; in the editor's and the README's words LIST_WORDS) */
  does: string;
  /** the sheet's description on the tab of the states named, where it differs from `does` */
  doesIn?: Partial<Record<HelpState, string>>;
  /** its words off the sheet (the editor's help, the button editor, the README) where `does` leans on the sheet around
   * it ("^ but at step n/16"); else `does` */
  plain?: string;
  /** a grey line on the sheet before the row ("in the editor:") */
  heading?: string;
  /** the state tabs it shows on, each with its order there (lower first) */
  sheet?: Partial<Record<HelpState, number>>;
  /** the EVERYWHERE tab: the states whose EVERYWHERE tab lists it, each with its order there */
  everywhere?: Partial<Record<HelpState, number>>;
  /** false: the sheet leaves it out, because another row there does the same and is more universal (D-916). `sheet` and
   * `everywhere` still say where it works: panel_test drives it there, and the editor's help and the README list it */
  listed?: false;
  /** shown only when this condition holds */
  when?: Condition | `!${Condition}`;
  effect: Effect;
  /** its words in a hint line on an FM-1 page (HINTS): the control's name, then a short word ("WHITE step") */
  hint?: string;
  /** a row held with a button (heldBy): its words on that button's held layer in MODERN (the button held alone a moment,
   * held_ui.c), and for a row held with SEQ on CLASSIC's SEQ sidebar (help_ui.c seq_side, D-1912): the other control's
   * name ('_' a space in it), a space, then a short word ("BLACK mute"); set from SIDE below. '-': the bar names it in
   * another row's entry (MODERN's OCT-/+ halve/double) */
  side?: string;
  /** The same gesture with a different target on a particular page. */
  sideIn?: Partial<Record<HelpState, string>>;
  /** what it does, at length, for the editor's help (else `does`) */
  help?: string;
  /** what it does in plain words for the editor's controls strip (#554, D-957), about 3 to 9 words with no width limit,
   * where the sheet's own words are cut short for its small screen (else `plain`, then `does`); set from STRIP below */
  strip?: string;
  /** the strip's words on the tab of the states named, where they differ from `strip` */
  stripIn?: Partial<Record<HelpState, string>>;
  /** a row held with PLAY or REC whose knobs set the page that button's layer shows (the modern layout's TIME › TEMPO and
   * TIME › RECORD): the page names them, so the layer's bar does not */
  onPage?: true;
  /** a line of MODERN's sheet alone (D-1950): a held button's role, or a destructive combination in its words. Not a
   * control of rowsOf: nothing drives it, the held layers and the layout do not list it */
  sheetOnly?: true;
}

/** the patch buttons with a job in the loaded patch (help_ui.c help_patch_rows): made from the patch, not this table; this
 * is only where they go on the sheet */
export const PATCH_BUTTONS = { id: 'patch-buttons', sheet: { device: 100 } as Partial<Record<HelpState, number>> };

const ALL: readonly HelpState[] = HELP_STATES;
/** the same order in each state named */
const at = (order: number, states: readonly HelpState[]): Partial<Record<HelpState, number>> => Object.fromEntries(states.map((s) => [s, order]));
const but = (...out: HelpState[]): HelpState[] => ALL.filter((s) => !out.includes(s));
const SEQ_STATES: HelpState[] = ['drum', 'roll', 'live', 'song', 'step'];
/** SEQ held + LFO while REC records (#1900, D-1564), on a device page and in a live take */
const ERASE_NOTES_HELP = 'while REC records: SEQ held + LFO erases the notes of every recording track that start on the step it plays, and on each step the playhead reaches while LFO stays down (the bar says ERASE NOTES). A longer note from an earlier step keeps its length; notes played meanwhile go too. SEQ may be let go once LFO is down; neither SEQ’s release nor LFO’s does its own job';

const B = (button: Button): Part => ({ button });
const E = (encoder: Encoder): Part => ({ encoder });
const K = (knobs: '1' | '2' | '3' | '4' | '123' | '1234'): Part => ({ knobs });
const WHITE: Part = { key: 'white' };
const BLACK: Part = { key: 'black' };
const ANY_KEY: Part = { key: 'any' };
const TOP_KEYS: Part = { key: 'top' };

export const CONTROLS: ControlRow[] = [
  // ---- EVERYWHERE: each button's job everywhere, then the combinations, but what the state's tab lists or gives another
  // job (D-246)
  { id: 'play', gesture: { do: [B('PLAY')] }, does: 'start / stop', everywhere: at(10, ALL), effect: 'transport',
    help: 'the transport: Main’s run output and clock (on release; while the controls sheet shows too). On the SONG page, while its song plays, it starts from the cursor’s entry and sends Song Position and Continue' },
  { id: 'rec', gesture: { do: [B('REC')] }, does: 'record', everywhere: at(20, but('sandbox', 'drum', 'roll', 'step')), effect: 'record',
    help: 'the same on every page but the SEQ page, and it never changes the page. Stopped: the transport starts and recording begins. Running: recording begins. Again: recording stops, the transport goes on. PLAY stops both. What records is the armed Steps tracks, over the notes already there; with none armed the bar says REC: NO TRACK ARMED' },
  { id: 'save', gesture: { do: [B('SAVE')] }, does: 'save patch', everywhere: at(30, but('menu', 'sandbox')), effect: 'save',
    help: 'the patch into its slot, with the panel settings' },
  { id: 'home', gesture: { do: [B('HOME')] }, does: 'back', everywhere: at(5, but('sandbox')), effect: 'back',
    help: 'back one step, on release: on a device page to its device’s first page, then to the patch’s home page (its first device); out of the SEQ, SONG and environment pages, back where you were. Held alone a moment it shows the palette along the right edge as the keyboard’s eight black keys, each named by its preset or scene, until it is let go, and its release then goes nowhere' },
  { id: 'glo', gesture: { do: [B('GLO')] }, does: 'settings', everywhere: at(50, but('menu')), effect: 'menu',
    help: 'the settings menu, in five areas, moved through as devices are: SELECT the area, ALGO its pages, HOME back to the area’s first page; it opens on TIME › TEMPO. TIME: TEMPO (TEMPO: GLOBAL or PATCH, with the tempo playing, or EXT while MIDI clock sets it, TIME SIG: 2/4 .. 12/8, 4/4 as made, the bar that play once and REC count in, CLICK counts and the arpeggiator’s bar rates fill, and the bars and beats the SEQ grid marks (patterns keep their lengths), COUNT-IN: OFF as made, 1 BAR or 2 BARS before REC records, and CLICK: COUNT-IN as made, a click on each beat of a count-in, ALWAYS, also one on each beat of the time signature while the transport runs, beat 1 higher, on the clock it follows, or OFF, the count-ins silent; on the speaker and the jacks, never on USB audio; kept without SAVE), RECORD (QUANTIZE: 100 % as made, every note of a live take on its step, 50 %, or OFF, each note on the nearest step keeping how early or late you played it as micro timing, and ROW PREVIEW: ON as made, a black key that picks a drum row on the SEQ page sounds it, or OFF, the pick is silent unless REC records the track), SYNC IN (CLOCK IN, TRANSPORT IN: Start, Continue, Stop and Song Position followed, ON as made, and CLOCK IN DELAY: 0 to 200 ms, 0 as made, the FM-1 follows the clock and transport it receives that much later, for a host whose clock runs ahead of its own audio, such as Reel at about 70 ms) and SYNC OUT (CLOCK OUT, TRANSPORT OUT: PLAY’s sent, ON as made). MIDI: NOTES (MIDI CHANNEL, MIDI OUT: the panel’s controls, VEL TO LEVEL: OFF as made, or 5 % to 100 %, how far every patch with a Voicing gets quieter the softer you play, on top of what the patch already does with velocity, and MPE EXP), LEARN (the mappings, CLEAR, LEARN) and PADS (the pad map: PAD MAP, the drum row, CLEAR, CLEAR ALL). SOUND: OUTPUT (OUTPUT: STEREO, MONO, the sum of both sides on both, for headphones or a stereo input, or MONO L, the sum on the left only and the right silent, for one mono cable into a recorder, 3.5MM OUT: ON, or OFF, the speaker and the headphone jack silent while USB audio plays on, USB RETURN: the level of playback from a phone or computer in your headphones against the synth, MASTER turning both, and LIMITER: -6 DB as made, or -3, -9, -12 DB or OFF, the loudest the sound gets, and a patch stuck at full volume goes silent until another loads; SAVE keeps it), EQ (the master EQ on the speaker and the headphone jack, for every patch: LOW, a shelf at 120 Hz, MID, a bell at MID FREQ, and HIGH, a shelf at 8 kHz, each ±12 dB in half decibels, and MID FREQ, 100 Hz to 8 kHz; flat as made, kept without SAVE, USB audio left as it is; a band off 0 dB costs CPU on every patch, about 3.5 % for the first and 1.3 % for each one after it, so the heaviest patches with every effect on may drop a voice with all three bands in use), TUNING (TUNING: EQUAL as made, or JI C to JI B, every patch in just intonation on that key, or MTS for a tuning received over MIDI; TUNING OUT: OFF as made, or ON, the FM-1 sends its TUNING over USB when it changes) and MEMORY (the audio memory still free and what takes it, the largest first, each with what makes it take less). LINK: CONNECTIONS (BLUETOOTH: OFF as made, or ON, the FM-1 shows up as Matryoshka and four hex digits in a Mac’s or an iPad’s Bluetooth MIDI list, and notes, controls and clock go both ways as over USB, no pairing; ON reads WAITING, VISIBLE, CONNECTED, LEADING, or NO CONTENT without the factory content; FM-1 LINK: OFF as made, or ON on the one FM-1 that leads, with BLUETOOTH ON on both: it searches for the other FM-1 (the one it remembers, else the first it hears), connects to it and remembers it, again after each power-on, and notes and clock go both ways (the panel’s own controls stay on USB), so its CLOCK OUT drives the other’s CLOCK IN; ON reads SEARCHING, CONNECTING or LINKED, and while it searches no Mac can find it; FORGET: the FM-1 it remembers, by its four hex digits, or NONE; turned right, it forgets it and searches for any FM-1 again; kept without SAVE; and EDITOR: ALLOW, or IGNORE, so the editor and its Install panel leave this FM-1 alone) and BT SYNC (Bluetooth broadcast sync, timing only: no notes, CC or other MIDI go across, which USB, BT MIDI and FM-1 LINK carry; with BLUETOOTH ON: SYNC: OFF as made, LEAD on the one FM-1 whose clock the others play to, its adverts carry its tempo, beat and Start / Stop, or FOLLOW on any number of others, which play on the leader’s beat and ignore MIDI clock in meanwhile; LEAD reads LEADING, or PAUSED while a Mac is connected to it; FOLLOW reads LISTENING, WITH and the leader’s four hex digits, LOST and its digits while it plays on at the last tempo without hearing it, or 2 LEADERS; NEEDS BT while BLUETOOTH is OFF; LEAD or FOLLOW turns FM-1 LINK OFF and FM-1 LINK turns SYNC OFF; GROUP: A as made to H, a leader and its followers share one; START: AT ONCE as made, or TOGETHER on the leader, PLAY waits a quarter second so every follower starts on the same tick; kept without SAVE). SYSTEM: PANEL (LEDs, knob acceleration, quick start, ask to save: ON as made, OFF loads another patch over unsaved changes without SAVE CHANGES?), UPDATE (update mode, factory reset, controls: CLASSIC or MODERN), INFO (version, CPU, bank slots, battery, processor, device name, controls) and GUIDE (the ideas behind the FM-1)' },
  { id: 'env', gesture: { do: [B('ENV')] }, does: 'environment', everywhere: at(60, but('env', 'sandbox')), effect: 'env',
    help: 'the environment: every device from Main to the Output, each Steps track followed by what it plays (from the menu too)' },
  { id: 'seq', gesture: { do: [B('SEQ')] }, does: 'steps page', everywhere: at(70, but(...SEQ_STATES, 'sandbox')), effect: 'seq',
    help: 'the SEQ page: from a Steps track’s device page that track, else the track shown last' },
  { id: 'seq-back', gesture: { do: [B('SEQ')] }, does: 'back', everywhere: at(70, ['drum', 'roll', 'live', 'song']), listed: false, effect: 'back', hint: 'SEQ back',
    help: 'out of the SEQ or SONG page, back where you were' },
  { id: 'octave', gesture: { do: [B('OCT-'), B('OCT+')] }, does: 'octave', when: '!oct_banks', sheet: { step: 90 }, everywhere: at(80, but('drum', 'menu', 'step')), effect: 'octave', hint: 'OCT octave',
    help: 'the keys’ octave, up to three either way, on release: the light in the shift’s direction glows for one octave, brighter for two, fully for three. Pressing both opens the controls sheet and changes neither (the footer’s HELP: OCT- + OCT+). Loading a patch sets it back to 0' },
  { id: 'drum-bank', gesture: { do: [B('OCT-'), B('OCT+')] }, does: 'next/prev 8 rows', when: 'oct_banks', everywhere: at(80, ['device', 'env']), effect: 'drum_bank',
    help: 'while the keys reach a drum track with more than 11 rows (the rows of every Drum map it plays, as one list), the bank 8 rows on or back: black keys 1..11 play 11 rows from its first (rows 1-11, 9-19, 17-24), OCT+’s light shows the bank as it shows an octave (the second bank at a glow, the third brighter, dark on the first), and the bar names the rows and the first of them. Loading a patch goes back to the first bank' },
  { id: 'tempo', gesture: { hold: 'PLAY', do: [E('PRESET')] }, does: 'tempo', everywhere: at(90, ALL), effect: 'tempo',
    help: 'the tempo, 1 bpm a click (the global one while TEMPO is GLOBAL; in sandbox mode the browser’s); PLAY’s release then neither starts nor stops' },
  { id: 'tap-tempo', gesture: { hold: 'PLAY', do: [B('GLO')], how: 'tap' }, does: 'tap tempo', everywhere: at(91, ALL), effect: 'tap_tempo',
    help: 'tap GLO on the beat, PLAY held: from the second tap the tempo follows the average of the last 2 to 4 taps, within 20..300 bpm (the global one while TEMPO is GLOBAL; in sandbox mode the browser’s). A pause of over 2 s starts again (TAP: TAP AGAIN). Under MIDI clock the bar says TEMPO: MIDI CLOCK. GLO opens nothing, PLAY’s release neither starts nor stops' },
  { id: 'patch', gesture: { hold: 'HOME', do: [E('PRESET')] }, does: 'patches', everywhere: at(100, but('menu', 'sandbox')), effect: 'patch',
    help: 'the patches in the bank (an empty bank says BANK EMPTY; while the editor’s Live is on the patch stays, EDITOR LIVE: PATCH STAYS); HOME’s release then goes nowhere. With unsaved changes (the dot before the footer’s name) it asks first: SAVE CHANGES? (unless GLO › SYSTEM › PANEL › ASK TO SAVE is OFF)' },
  { id: 'palette', gesture: { hold: 'HOME', do: [BLACK], how: 'tap' }, does: 'palette 1-8', plain: 'switch to palette entry 1..8', everywhere: at(102, but('sandbox')), effect: 'palette_go',
    help: 'black key n: the palette’s entry n, its patch with every device’s preset and its pattern; stopped at once, while playing at the next bar line (the bar says NEXT: 3 and the name until then; the same key again cancels). A scene (a lilac square on its key) of the patch playing loads only its presets into it, with no gap, the pattern and song playing on: at the next bar line, or at once if the scene says so (the bar then says SCENE 3: and its name); a scene of another patch switches to it. An empty position says PALETTE 3 EMPTY: HOLD KEY, a missing patch PALETTE 3: MISSING. A switch to a patch while the patch playing has unsaved changes (the dot before the footer’s name) asks first: SAVE CHANGES? (a scene of the patch playing and a cancel never ask, nor anything with GLO › SYSTEM › PANEL › ASK TO SAVE OFF). While HOME is held the keys play nothing, and HOME held alone a moment shows the palette. In sandbox mode the editor’s patch stays (SANDBOX: PATCH STAYS)' },
  { id: 'palette-save', gesture: { hold: 'HOME', do: [BLACK], how: 'hold 1 s' }, does: 'save to palette', plain: 'save the sound to palette position 1..8', everywhere: at(103, but('sandbox')), effect: 'palette_save',
    help: 'black key n held 1 s: the sound playing into palette position n (its patch, every device’s preset, the pattern), over what was there; an edited patch is saved into its slot first, a patch from the editor into the first empty slot. The bar says SAVED TO PALETTE 3. Over a scene of the patch playing it updates the scene instead: each device it names keeps the preset it has now (SCENE 3 UPDATED); scenes are made in the editor. The key’s release then does nothing' },
  { id: 'store', gesture: { hold: 'ENV', do: [B('SAVE')] }, does: 'save device preset', doesIn: { env: "save row's preset" }, when: 'dev_store', sheet: { device: 90, env: 60 }, everywhere: at(110, but('device', 'env', 'sandbox')), effect: 'store',
    help: 'the device in focus’s values as its preset (an assembly)' },
  { id: 'arm', gesture: { hold: 'REC', do: [BLACK] }, does: 'arm / disarm track', when: 'tracks', everywhere: at(120, but('sandbox')), effect: 'arm',
    help: 'black key n: track n into the armed devices or out (any page)' },
  { id: 'mute', gesture: { hold: 'SEQ', do: [BLACK] }, does: 'mute track / row', when: 'tracks', everywhere: at(130, but('sandbox')), effect: 'mute',
    help: 'black key n: mutes track n, or unmutes it (any page); a solo ends, its mutes staying. While the SEQ page’s track is a drum grid (it plays a Drum map), the black key’s drum row instead, the row the key plays (the bar says BD MUTED, BD ON; #1510)' },
  { id: 'solo', gesture: { hold: 'SEQ', do: [WHITE] }, does: 'solo track / row', when: 'tracks', everywhere: at(131, but('sandbox')), effect: 'mute',
    help: 'white key n: track n soloed, every other track muted (any page; the bar says BASS SOLO). Again on the soloed track: the mutes from before the solo back (BASS SOLO OFF); another track’s white key moves the solo there. While the SEQ page’s track is a drum grid, drum row n of the keys’ bank instead (white key 1 the row black key 1 plays): every other row muted (BD SOLO), again the row mutes from before (#1510). Mutes are never saved' },
  { id: 'play-once', gesture: { hold: 'SEQ', do: [B('PLAY')] }, does: 'count in, play once', when: 'tracks', everywhere: at(135, but('sandbox')), effect: 'play_once',
    help: 'play once, for recording a whole take into a recorder: stopped, one bar is counted in with a click on each beat (on the speaker and the jacks, not on USB audio), then the pattern or the song plays once and the transport stops by itself. Running or counting in: it stops, as PLAY' },
  { id: 'fill', gesture: { hold: 'SEQ', do: [B('FX')] }, does: 'fill while FX held', plain: 'FILL while FX is held', when: 'tracks', everywhere: at(137, but('sandbox')), effect: 'fill',
    help: 'FILL (#674): while FX stays down, the notes with a FILL trig condition play and the NOT FILL ones rest; let FX go and the pattern is as before. SEQ may be let go once FX is down; FX is no accent then and does nothing of its own' },
  { id: 'fill-latch', gesture: { hold: 'SEQ', do: [B('FX')], how: 'twice' }, does: 'fill to pass end', plain: 'FILL to the end of the pass', when: 'tracks', everywhere: at(138, but('sandbox')), effect: 'fill_latch',
    help: 'a latched FILL (#1903): FX pressed again within 0.4 s of a held fill’s release, SEQ held. The bar says FILL TO END OF PASS, and each track plays its FILL notes until its pattern next starts again (a pattern change or a song’s next entry ends it there too, and a stop ends it), then plays as before by itself. Holding FX with SEQ again ends it: the fill plays while FX is held, as a held fill' },
  { id: 'undo', gesture: { hold: 'SEQ', do: [B('GLO')] }, does: 'undo / redo take', plain: 'undo or redo the last take, step record or clear', when: 'tracks', everywhere: at(139, but('sandbox')), effect: 'undo',
    help: 'one level of undo (#333): takes back the last live take, step record run or track clear, whichever came last: the notes and P-locks of every pattern it changed, as they were (UNDONE: SEQ+GLO REDOES). Again: redoes it (REDONE), and again undoes it. A take or a run still going ends first. Any page. NOTHING TO UNDO when there is none; TOO BIG TO UNDO when the change touched more than the undo keeps (about 240 notes and P-locks). It goes when another patch loads, and when the pattern it would bring back is changed some other way (a step edit, a pattern command, the editor); a pattern switch and SAVE keep it' },
  { id: 'out-35mm', gesture: { do: [B('HOME'), B('OCT-'), B('OCT+')], join: 'together', how: 'hold 2 s' }, does: '3.5mm', plain: '3.5MM OUT on / off', everywhere: at(140, ALL), effect: 'analog_out',
    help: 'GLO › SOUND › OUTPUT › 3.5MM OUT on or off. OFF silences the speaker and the headphone jack, so they stay quiet while a computer records the FM-1 over USB audio, which plays on at the volume knob’s level; a red speaker with an X shows left of the battery while it is off. The three held together for 2 s; the screen then says 3.5MM OUT OFF or 3.5MM OUT ON. SAVE keeps it, as the other settings' },

  // ---- DEVICE: a device page
  { id: 'list-home', gesture: { do: [B('HOME')] }, does: "leave {list}'s pages", when: 'list', sheet: { device: 10 }, effect: 'list_back',
    help: 'a Page button’s list showing: leaves it, back to the page shown before the button’s first press (a Page button’s press: the next page of its list; held: its first page while it is down)' },
  { id: 'devices', gesture: { do: [E('SELECT')] }, does: "this patch's devices", sheet: { device: 80 }, effect: 'focus',
    help: 'the device in focus: every top-level module or assembly with card rows, Main, each Steps track and the Output (a Page button’s list showing: it closes too)' },
  { id: 'list-pages', gesture: { do: [E('ALGO')] }, does: "{list}'s pages", when: 'list', sheet: { device: 20 }, effect: 'list_page' },
  { id: 'device-pages', gesture: { do: [E('ALGO')] }, does: "this device's pages", when: '!list', sheet: { device: 60 }, effect: 'device_page',
    help: 'the device’s pages of four rows (a Matrix: a page per output, OUT 1..OUT 4, each drawn as the whole grid with its column framed)' },
  { id: 'device-presets', gesture: { do: [E('PRESET')] }, does: "this device's presets", when: 'dev_presets', sheet: { device: 70 }, effect: 'preset',
    help: 'the focused device’s presets, loaded as it turns (a module on its own has none)' },
  { id: 'adjust', gesture: { do: [K('1234')] }, does: 'adjust values', when: '!learning', sheet: { device: 30 }, effect: 'param',
    help: 'the four rows of the page in focus (on a Matrix’s page: the framed column’s pins, in 1..in 4)' },
  { id: 'rec-lock', gesture: { do: [K('1234')] }, does: 'REC: record motion', plain: 'while REC records, record knob motion', when: 'live_rec', sheet: { device: 32 }, effect: 'live_lock',
    help: 'while REC records, turn a knob on the device the armed track plays. The value stays until you turn it again or the loop ends. New motion replaces older motion from the first turn until recording stops or the loop ends. Playback follows a sweep smoothly. Pause for a quarter of a second and the next turn jumps to its new value instead. Choices such as waveforms always change in steps. A P-lock set by hand overrides motion for one step. The row’s usual value stays unchanged. Each saved point uses one lock slot (64 per pattern, 256 per patch, 32 rows)' },
  { id: 'rec-erase', gesture: { hold: 'SEQ', do: [K('1234')] }, does: 'REC: erase locks', plain: 'while REC records, erase the row’s locks on the steps it passes', when: 'live_rec', sheet: { device: 33 }, effect: 'live_erase',
    help: 'while REC records, hold SEQ and turn a knob to erase its motion and P-locks on the steps the playhead passes. Erasing stops a quarter of a second after the last click. Releasing SEQ opens no page' },
  { id: 'rec-erase-notes', gesture: { hold: 'SEQ', do: [B('LFO')] }, does: 'REC: erase notes', plain: 'while REC records, erase the notes the playhead passes while LFO is held', when: 'live_rec', sheet: { device: 34 }, effect: 'live_erase_notes',
    help: ERASE_NOTES_HELP },
  { id: 'learn-row', gesture: { do: [K('1234')] }, does: 'pick row to learn', when: 'learning', sheet: { device: 31 }, effect: 'learn_row',
    help: 'MIDI learn mode: the knob’s row waits for a MIDI control and does not move; the first control to send three different values (two for a switch), or the first note played, moves it from then on and does nothing else in this patch. That ends learn mode, as do HOME, another patch or 30 s without a step' },
  { id: 'learn-mode', gesture: { hold: 'HOME', do: [B('SEL')] }, does: 'MIDI learn', when: '!learning', sheet: { device: 45 }, effect: 'learn_mode',
    help: 'MIDI learn mode, on a device page or the environment: turn the knob of the row to learn, then move a control on a MIDI controller. While the keys reach a drum kit, a black key picks its drum row instead and the next pad hit on the controller plays that row from then on, in every patch (GLO > MIDI > PADS); learn mode then waits for the next row’s pad. Neither HOME’s release nor SEL’s does its own job. GLO > MIDI > LEARN lists and clears the mappings, and its LEARN turned right starts learn mode too' },
  { id: 'learn-end', gesture: { do: [B('HOME')] }, does: 'end learn', when: 'learning', sheet: { device: 46 }, effect: 'learn_end',
    help: 'leaves MIDI learn mode (LEARN OFF, or PADS: 3 LEARNED after pads); the page stays. HOME + SEL again does the same' },
  { id: 'fine', gesture: { hold: 'HOME', do: [K('1234')] }, does: 'fine adjust', sheet: { device: 40 }, effect: 'fine',
    help: 'fine turns: the least step of the row' },
  { id: 'arm-device', gesture: { do: [B('SEL')] }, does: 'arm only this', when: 'dev_keys', sheet: { device: 50 }, effect: 'arm',
    help: 'arms the device on screen, so the keys play it, and disarms the others; on a device already armed it takes it out. A device with no keys input says NOTHING HERE TAKES KEYS, one whose keys input no cable reaches NO KEYS REACH THIS DEVICE. Nothing armed: Main’s cables decide what the keys play (KEYS WIRED). On the page of an effect SEL switches the effect instead: one in an FX drawer, or one on the canvas that takes no keys' },
  { id: 'fx-switch', gesture: { do: [B('SEL')] }, does: 'effect on / off', when: 'fx_effect', sheet: { device: 51 }, effect: 'fx_switch',
    help: 'on the page of an effect: that effect on or off, as its ⏻ in the editor; the bar says DRIVE ON or DRIVE OFF. The effect is one in an FX drawer, or one on the canvas that takes no keys: an effect card dragged out of a drawer, or a single effect module such as a Delay or a Filter. A Delay or a Reverb in a drawer, or dragged out of one, rings out as it goes off. A Toggle on the effect or its drawer follows, and SAVE keeps the switch. An effect the FM-1 runs by plain bypass (one of more than 8 modules) says SWITCH IT WITH A TOGGLE, and so does a card on the canvas made only of effect modules that came from no drawer: the patch does not list which of its modules its ⏻ switches (one you switched off yourself stays off), so the FM-1 leaves it to a Toggle' },
  { id: 'arm-several', gesture: { first: 'ENV', do: [B('SEL')] }, does: 'arm several', when: 'dev_keys', sheet: { device: 55 }, effect: 'arm',
    help: 'on the environment page (ENV), SEL adds the row’s device to the armed devices or drops it, so the keys play several at once (a layer or a split)' },
  // (the keys reach a Harmonizer, #598: its Side layout, the seven lowest keys its chord buttons)
  { id: 'chord-quality', gesture: { do: [BLACK] }, does: '1-3 maj min dim', plain: 'chord buttons maj, min, dim', when: 'harm', sheet: { device: 24, roll: 24, step: 24 }, effect: 'chord_button',
    help: 'with the keys on a Harmonizer: black keys 1..3 are its chord buttons maj, min and dim, at any octave (held with others, the one pressed last wins); every key from C up plays that chord on its root. With no button held (and none latched) a key plays the card’s chord, or itself. A chord held meanwhile keeps its notes; its RETRIG row ALL or DIFF changes it at once (#1329)' },
  { id: 'chord-add', gesture: { do: [WHITE] }, does: '1-4 sus2 sus4 7 9', plain: 'chord buttons sus2, sus4, 7, 9', when: 'harm', sheet: { device: 26, roll: 26, step: 26 }, effect: 'chord_button',
    help: 'with the keys on a Harmonizer: white keys 1..4 add to the chord: sus2 and sus4 (beside maj, min or dim an added 2nd or 4th), 7 (the minor seventh) and 9; pressed together the buttons combine. Its LOCK row on: the buttons pressed together stay latched until chord buttons are pressed again (the only latched one alone again lets go); a latched inversion stays' },
  { id: 'chord-inversion', gesture: { do: [TOP_KEYS] }, does: 'inversions 1 2 3', plain: 'inversion keys 1st, 2nd, 3rd', when: 'harm_inv', sheet: { device: 27, roll: 27, step: 27 }, effect: 'chord_button',
    help: 'with the keys on a Harmonizer whose INVKEYS row is on (#1311): the three highest keys, F, F♯ and G at the right edge, play the 1st, 2nd and 3rd inversion at any octave, in place of its VOICING row (held together, the one pressed last wins). Its LOCK row on: the inversion stays latched, apart from the chord buttons, until another inversion key replaces it; its key alone again lets it go (root position, or the VOICING row). MIDI out sends them as their keys over the split (F5, F♯5, G5 over C4). Its row off: they play notes' },

  // ---- ENVIRONMENT: one row per device
  { id: 'env-rows', gesture: { do: [E('SELECT')] }, does: 'device row', sheet: { env: 10 }, effect: 'focus' },
  { id: 'env-first-page', gesture: { do: [K('1234')] }, does: 'device pg.1 params', sheet: { env: 40 }, effect: 'param' },
  { id: 'env-presets', gesture: { do: [E('PRESET')] }, does: "row device's preset", when: 'dev_presets', sheet: { env: 30 }, effect: 'preset' },
  { id: 'env-presets-algo', gesture: { do: [E('ALGO')] }, does: "row device's preset", when: 'dev_presets', sheet: { env: 50 }, listed: false, effect: 'preset' },
  { id: 'env-arm', gesture: { do: [B('SEL')] }, does: 'add / drop row', when: 'dev_keys', sheet: { env: 20 }, effect: 'arm',
    help: 'the row’s device into the armed devices or out (several at once: a layer or a split)' },

  // ---- FX: a patch with an FX rack (an effect or an FX drawer) keeps FX for its effects on device pages and the
  // environment, its own FX button job shadowed (D-946: FX keeps its SEQ and SONG jobs)
  { id: 'fx-open', gesture: { do: [B('FX')] }, does: 'first effect', when: 'fx_rack', sheet: { device: 95, env: 65 }, effect: 'fx_open',
    help: 'the first page of the first effect in the FX drawer of the instrument on show (an effect’s page counts as its instrument’s), else of the armed instrument, else of the Output drawer; with none the bar says NO FX IN THE RACK. Effects are ordinary devices right after their instrument: SELECT walks them in their order, K1-K4 edit them, ALGO turns their pages. FX again goes back. A patch with no effect keeps its own FX button job; with none either, FX says NO FX IN THE RACK' },

  // ---- the SEQ page: a drum grid (DRUM STEPS) and a melodic track's piano roll (PIANO ROLL)
  { id: 'roll-keys', gesture: { do: [ANY_KEY] }, does: 'play notes', sheet: { roll: 30 }, effect: 'play_notes', hint: 'KEYS play',
    strip: 'play each key’s own note without changing the pattern',
    help: 'keys play their own pitch, except the seven Side chord buttons on a Harmonizer path; outside step record, notes are recorded only while REC and the transport run' },
  { id: 'step', gesture: { do: [WHITE] }, does: 'toggle rowstep n', plain: 'step on / off', sheet: { drum: 20 }, effect: 'step', hint: 'WHITE step',
    help: 'the selected drum row’s hit on that step' },
  { id: 'row-key', gesture: { do: [BLACK] }, does: 'pick a row', sheet: { drum: 10 }, effect: 'row', hint: 'BLACK row',
    help: 'black keys 1..11 pick drum rows 1..11 (from the bank’s first) and sound them while held (silently with GLO › TIME › RECORD › ROW PREVIEW OFF); a row past the 8 shown brings the grid to the 8 that hold it. While REC records, the hit goes into the nearest step and sounds (with GLO › TIME › RECORD › QUANTIZE below 100 %, keeping how early or late it came)' },
  { id: 'row-select', gesture: { do: [E('SELECT')] }, does: 'pick a row', sheet: { drum: 130 }, listed: false, effect: 'row', hint: 'SELECT row',
    help: 'the row, silently, through every row of the track: past the 8 shown the grid shows the next or previous 8' },
  { id: 'roll-view', gesture: { do: [E('SELECT')] }, does: 'next 8-pitch page', sheet: { roll: 70, live: 30 }, effect: 'roll_view', hint: 'SELECT view',
    help: 'the next or previous 8 pitches; the bar names the pitches shown' },
  { id: 'roll-pitch', gesture: { hold: 'SEL', do: [E('SELECT')] }, does: 'shift page up/down', plain: 'the view a pitch up / down', sheet: { roll: 80 }, effect: 'roll_pitch' },
  { id: 'pen', gesture: { hold: 'SEL', do: [ANY_KEY] }, does: 'jump to pitch', when: 'roll', sheet: { roll: 90 }, effect: 'jump', hint: 'SEL+KEY view',
    help: 'the view jumps to that key’s pitch, writing nothing (in step record SEL + a key adds or deletes that pitch on the cursor’s step instead)' },
  { id: 'steps-page', gesture: { do: [B('OCT-'), B('OCT+')] }, does: 'next/prev 16 steps', when: 'long_track', sheet: { drum: 90 }, effect: 'steps_page', hint: 'OCT 17+',
    help: 'a track of more than 16 steps: the next or previous 16' },
  { id: 'drum-bank-seq', gesture: { hold: 'SEL', do: [B('OCT-'), B('OCT+')] }, does: 'other 8 rows', plain: 'the next or previous 8 drum rows', when: 'drum_banks', sheet: { drum: 92, step: 92 }, effect: 'drum_bank',
    help: 'a drum track with more than 8 rows: the grid shows the next or previous 8, with their names, and the black keys play from the first of them (black keys 1..11, rows 9-19 for the second 8); the bar names them, ROWS 1-8, ROWS 9-16 or ROWS 17-24' },
  { id: 'track', gesture: { do: [E('ALGO')] }, does: 'track', sheet: { drum: 140, roll: 180, live: 40 }, effect: 'track', hint: 'ALGO track',
    help: 'the track shown, which the page arms' },
  { id: 'pattern', gesture: { do: [E('PRESET')] }, does: 'pattern', sheet: { drum: 60, roll: 190, live: 50 }, effect: 'pattern',
    help: 'the patch’s pattern, 1..64: running, every track takes it together where the longest track’s pass ends; stopped, at once. A track without that pattern plays its first; one that plays its first already takes it at once, so an edit makes that pattern and pattern 1 stays as it was' },
  { id: 'accent', gesture: { hold: 'FX', do: [WHITE] }, does: 'accent', sheet: { drum: 30 }, effect: 'accent', hint: 'FX acc' },
  { id: 'tie', gesture: { hold: 'LFO', do: [WHITE] }, does: 'tie', sheet: { drum: 100 }, effect: 'tie',
    help: 'the note held on through that step (again: untie). With no note of the row before that step, the tie wraps round the loop: the row’s last note goes on across the loop’s end to it, and on the note’s own step it becomes a drone that never starts again (again: one step)' },
  { id: 'row-drone', gesture: { hold: 'LFO', do: [B('FX')] }, does: 'row drone', sheet: { drum: 105 }, effect: 'drone',
    help: 'the selected row as one drone: its first note holds for as long as the pattern plays, and the row’s other notes go (again: one step; an empty row says NOTHING TO DRONE). Not in step record, where LFO is the rest / tie' },
  { id: 'step-record', gesture: { do: [B('REC')] }, does: 'toggle step record', sheet: { drum: 40, roll: 10 }, effect: 'step_record',
    help: 'stopped: step record from the first step shown; running, REC records as everywhere' },
  { id: 'step-record-there', gesture: { hold: 'REC', do: [WHITE] }, does: '^ but at step n/16', doesIn: { drum: '^ but at step N/16' }, plain: 'step record from that step', sheet: { drum: 50, roll: 20 }, effect: 'step_record_at',
    help: 'step record from that step (running too; during a live take it ends the take)' },
  { id: 'held-velocity', gesture: { hold: 'step', do: [K('2')] }, does: 'velocity', sheet: { drum: 110 }, effect: 'velocity', hint: 'K2 vel' },
  { id: 'held-chance-select', gesture: { hold: 'step', do: [E('SELECT')] }, does: 'chance', sheet: { drum: 120 }, effect: 'chance', hint: 'SELECT chance' },
  { id: 'held-cond', gesture: { hold: 'step', do: [K('4')] }, does: 'trig condition', sheet: { drum: 125 }, effect: 'condition', hint: 'K4 cond',
    help: 'the selected row’s note on the held step plays only when its trig condition holds: one click a step through OFF, FILL, NOT FILL, PRE, NOT PRE, NEI, NOT NEI, 1ST, NOT 1ST, 1:2 .. 8:8 (pass A of every B), NOT 1:2 .. NOT 8:8. A condition takes the chance’s place; the bar names it (COND 3:4) and the cell gets a blue corner' },
  { id: 'held-ratchet', gesture: { hold: 'step', do: [E('PRESET')] }, does: 'ratchet', sheet: { drum: 126 }, effect: 'ratchet', hint: 'PRESET ratchet',
    help: 'the selected row’s note on the held step plays 1 to 5 times inside its step, evenly spaced, each hit the gate of its slice; one click one more or one fewer. One past 5 is a flam: the note plays twice, its track’s FLAM apart (10 to 38 ms, a row of the track’s device page). The bar names it (RATCHET X3, FLAM, at one RATCHET OFF) and the cell is cut into as many slices (a flam: one cut a quarter in)' },
  { id: 'held-micro', gesture: { hold: 'step', do: [B('OCT-'), B('OCT+')] }, does: 'microtiming', plain: 'micro timing', sheet: { drum: 127 }, effect: 'micro', hint: 'OCT micro',
    help: 'micro timing: the selected row’s note on the held step plays 1/24 of a step earlier (OCT-) or later (OCT+) a press, up to 23/24 either way. An early note on a pass’s first step plays at the end of the pass before when the pattern plays again. The bar names it (MICRO +5/24, MICRO OFF) and the cell gets a lilac foot, left early, right late' },
  { id: 'held-row-offset', gesture: { hold: 'row', do: [B('OCT-'), B('OCT+')] }, does: 'row offset', plain: 'the drum row’s feel offset', sheet: { drum: 128 }, effect: 'row_offset',
    help: 'the held row’s feel offset (the Drum map’s OFF 1..8 row for it): every note of that row plays 1/24 of a step earlier (OCT-) or later (OCT+) a press, up to 23/24 either way, on top of each note’s own micro timing, the track’s FEEL and HUMAN. The row sounds as its key goes down, as a black key does. The bar names it (SNARE OFFSET +5/24, SNARE OFFSET 0); the Drum map’s device page shows the same row' },
  { id: 'lock-pages', gesture: { hold: 'step', do: [E('ALGO')] }, does: 'p-lock pages', sheet: { drum: 150 }, effect: 'lock_page', hint: 'ALGO lock',
    help: 'P-locks: pages through the device the track plays, one stop a click: first the step’s note on the grid (K2 velocity, SELECT chance), then each of the device’s pages, shown as the device page shows it, its bars at the held step’s values. Letting the step go returns to the grid at the steps and row it showed' },
  { id: 'lock-rows', gesture: { hold: 'step', do: [K('1234')] }, does: 'p-lock rows', sheet: { drum: 160 }, effect: 'lock', hint: 'K1-K4 lock',
    help: 'on a device page’s stop: that page’s rows locked on the held step, each bar showing the lock’s value; turned back to the row’s normal value, the lock goes. SELECT stays the chance, PRESET the ratchet and OCT the micro timing there' },
  { id: 'song-page', gesture: { do: [B('SEL')], how: 'tap' }, does: 'structure song', sheet: { drum: 70, roll: 60 }, effect: 'song_page', hint: 'SEL song',
    help: 'the SONG page (not after SEL held as the pen)' },
  // (the pattern store, #901: patterns kept apart from the patches, which link them)
  { id: 'pattern-new', gesture: { hold: 'FX', do: [B('SAVE')] }, does: 'keep pattern copy', when: 'pattern_store', sheet: { drum: 74, roll: 64 }, effect: 'pattern_new',
    help: 'a copy of the selected pattern into the pattern store as a new entry named after the patch and the pattern (SCROUNGE P3), kept: no patch links it, the FM-1 never deletes it and SAVE never writes over it; the pattern’s own link stays (SAVE puts the patterns into the store). The bar says KEPT AS and the name, PATTERN STORE FULL when there is no room' },
  { id: 'pattern-load', gesture: { hold: 'SEL', do: [E('PRESET')] }, does: 'load stored pattern', when: 'pattern_store', sheet: { drum: 76, roll: 66 }, effect: 'pattern_load',
    help: 'steps through the pattern store in its order, each click loading the next entry into the selected pattern, which links it (pattern 1 gets a copy). The bar names it (P3: SCROUNGE P3); its P-locks load only into a patch of the layout they were saved in, else the bar says LOCKS LEFT OUT: OTHER LAYOUT' },
  // (the pattern commands, #1177 and #1178: the editor's copy and clear all, D-544)
  { id: 'pattern-copy', gesture: { hold: 'SEQ', do: [B('SAVE')] }, does: 'copy pattern', sheet: { drum: 78, roll: 68 }, effect: 'pattern_copy',
    help: 'the selected pattern of every track (notes, P-locks, its own length and rate) to the first empty number after it, round from P02 when there is none after it; the copy is selected and linked to nothing. Running, a track playing the pattern takes the copy at once, its pass going on (it plays the same), so an edit reaches the copy and the original stays as it was. The bar says P03 COPIED TO P04, ALL 64 PATTERNS USED when no number is empty, P03 EMPTY: NOT COPIED when it has no notes, PATCH FULL: NOT COPIED when the patch has no room' },
  { id: 'clear', gesture: { hold: 'SEQ', do: [B('REC')] }, does: 'clear track', sheet: { drum: 80, roll: 200 }, effect: 'clear', hint: 'SEQ+REC clear',
    help: 'the bar asks first; REC again within 3 s, SEQ still held, clears the selected track' },
  { id: 'clear-all', gesture: { hold: 'SEQ', do: [B('HOME')] }, does: 'clear all patterns', sheet: { drum: 82, roll: 202 }, effect: 'clear_all',
    help: 'the bar asks first (CLEAR ALL? HOME AGAIN); HOME again within 3 s, SEQ still held, clears every pattern of every track (1 to 64, their links and P-locks) and every song: pattern 1 stays, empty and selected (PATTERNS + SONGS CLEARED). The pattern store keeps its patterns' },
  // (the stored patterns' browser, #1202 G8)
  { id: 'pattern-browse', gesture: { hold: 'SEQ', do: [B('SEL')] }, does: 'stored patterns', when: 'pattern_store', sheet: { drum: 84, roll: 204 }, effect: 'pattern_browse', hint: 'SEQ+SEL load a pattern',
    help: 'the pattern store’s entries as a list in place of the steps, named as the store names them (909 KIT P03; KEPT after a kept copy), from the one the selected pattern links, with the pattern they load into and the place in the list (LOAD INTO P03  3/12). PRESET moves through them; SEL loads the one shown into the selected pattern, which links it (pattern 1 gets a copy), and closes the list; HOME closes it without loading. Any other button, a key or another knob closes it without loading and does its own job. NO STORED PATTERNS when the store is empty' },
  // (the double, D-838: the editor's ×2)
  { id: 'pattern-double', gesture: { hold: 'SEQ', do: [B('OCT+')] }, does: 'double pattern', sheet: { drum: 79, roll: 69 }, effect: 'pattern_double',
    help: 'the selected pattern of every track twice as long (16 steps become 32), its steps copied into the new half: notes, ties, velocities, chance, conditions, ratchets, micro timing and P-locks, so it plays the same twice; again doubles it again, up to 64 steps. Pattern 1 doubles the track’s length (its other patterns keep theirs). While playing it goes on in the first half. The bar says DOUBLED: 32 STEPS (the longest track); nothing changes when a track would pass 64 steps (64 STEPS MAX: NOT DOUBLED), a pattern 256 notes or the patch 1536 (TOO MANY NOTES TO DOUBLE), a pattern 64 P-locks or the patch 256 (TOO MANY P-LOCKS TO DOUBLE), or the patch its bytes (PATCH FULL: NOT DOUBLED)' },
  // (the halve, D-841: the editor's ÷2)
  { id: 'pattern-halve', gesture: { hold: 'SEQ', do: [B('OCT-')] }, does: 'halve pattern', sheet: { drum: 79.5, roll: 69.5 }, effect: 'pattern_halve',
    help: 'the selected pattern of every track half as long, rounded down (16 steps become 8, 15 become 7), down to 1 step. Its notes and P-locks stay as they are: those past the new end wait unplayed, as when LAST STEP shortens the track, and play again if LAST STEP lengthens it (a double copies the first half over them instead). Pattern 1 halves the track’s length (its other patterns keep theirs). The bar says HALVED: 8 STEPS (the longest track); nothing changes when a track is at 1 step (1 STEP MIN: NOT HALVED), when a track that lacks the pattern would take a copy of its pattern 1 past the patch’s 1536 notes (TOO MANY NOTES TO HALVE) or 256 P-locks (TOO MANY P-LOCKS TO HALVE), or the patch its bytes (PATCH FULL: NOT HALVED)' },
  // (the shift, D-848: the editor's ◂ ▸ and the roll's arrows)
  { id: 'shift', gesture: { hold: 'SEQ', do: [E('ALGO'), E('SELECT')] }, does: 'shift', plain: 'shift the pattern (ALGO) or the selected row (SELECT) a step', sheet: { drum: 79.7, roll: 69.7 }, effect: 'shift',
    help: 'ALGO: the shown track’s pattern a step later (right) or earlier (left) a click, wrapping round its length: notes, ties, velocities, chance, conditions, ratchets, micro timing and its P-locks all move; a note now crossing the end ties across the loop point, notes past the length stay (SHIFT +1). SELECT: only the selected row’s notes (a drum sound, the roll’s pitch), the P-locks staying on their steps, being the whole step’s (BD SHIFT -1). A pattern the track has not got is made first from its pattern 1, which says TOO MANY NOTES TO SHIFT or TOO MANY P-LOCKS TO SHIFT past the patch’s limits, PATCH FULL: NOT SHIFTED past its bytes' },
  // (the pattern playing's rows, D-1462: LEN, RATE, SWING (its own on patterns 2..64) and the track's GATE without leaving the steps)
  { id: 'track-knobs', gesture: { do: [K('1234')] }, does: 'len rate swing gate', plain: "the pattern's LEN, RATE, SWING and the track's GATE", sheet: { drum: 108, roll: 175, live: 45 }, effect: 'param',
    help: 'with no step held (and not in step record, where K4 is the cursor and, on the piano roll, K2 and K3 the velocity and length of the cursor’s step): K1 the length, K2 the rate and K3 the swing of the pattern playing (SEQ held: its SWING NOTE), K4 the track’s gate. On patterns 2 to 64 they are the pattern’s own (swing in 15 steps from 50 to 80 %) and the bar says whose (LEN 24 (P03 OWN)); on pattern 1 they are the track’s, as its device page sets them (HOME held: fine), and the track’s other patterns keep what they played. The bar names the value (SWING 62%). A row a macro sets (the 909 Kit’s SHUFFLE and SCALE) turns that control instead on pattern 1' },
  // (SWING NOTE, #1930: the MPC's note value beside SWING, where K3 sets the swing; the sheet's K1-K4 row names it, the
  // drum tab being full; SEQ's sidebar lists it. SEQ held, as SEQ's combinations are the sequencer's (the owner, D-1499).
  // On the SEQ page only (on a device page SEQ + a knob erases locks while REC records), outside step record (D-1577))
  { id: 'swing-note', gesture: { hold: 'SEQ', do: [K('3')] }, does: 'swing note', plain: 'the SWING NOTE of the pattern playing: 16THS or 8THS', sheet: { drum: 108.5, roll: 175.5, live: 45.5 }, listed: false, effect: 'swing_note',
    help: 'with no step held (and not in step record): which notes the swing moves, for the pattern playing: right 8THS, left 16THS. 16THS (as made) swings the 16ths between the eighths, as a TR-909 does; 8THS swings every second eighth, and the 16ths between move with it. On patterns 2 to 64 it is the pattern’s own, with its own swing (the bar says SWING NOTE 8THS (P03 OWN)); on pattern 1 it is the track’s, and the track’s other patterns keep what they played. The info line shows it after the swing (SW 68% 8THS), the track’s device page beside SWING at 8THS. Not on pattern 1 of a track whose swing a macro sets (the 909 Kit’s SHUFFLE stays a 16th shuffle): the bar says SET BY' },

  // ---- STEP RECORD (#532, D-804)
  { id: 'sr-keys', gesture: { do: [{ key: 'keys' }] }, does: 'play, let go: write', sheet: { step: 20 }, effect: 'write', hint: 'KEYS note',
    help: 'a note or a chord: Side buttons on a Harmonizer path shape the next root without entering notes; letting go of the last note key writes it on the cursor’s step and moves on one (on a drum grid black keys 1..11 write their rows, and the grid shows the 8 that hold the row)' },
  { id: 'sr-preview-off', gesture: { hold: 'SEL', do: [B('FX')] }, does: 'preview off', when: 'roll_preview', sheet: { step: 35 }, effect: 'preview',
    strip: 'hear or silence notes as you enter them',
    help: 'piano roll only: toggle hearing notes during step record; starts on at power-on. SILENT means notes are still written but do not sound until playback' },
  { id: 'sr-preview-on', gesture: { hold: 'SEL', do: [B('FX')] }, does: 'preview on', when: 'roll_silent', sheet: { step: 35 }, effect: 'preview',
    strip: 'hear or silence notes as you enter them',
    help: 'piano roll only: toggle hearing notes during step record; starts on at power-on. SILENT means notes are still written but do not sound until playback' },
  { id: 'sr-chord', gesture: { do: [{ key: 'chord' }] }, does: 'one chord', sheet: { step: 30 }, effect: 'chord' },
  { id: 'sr-rest', gesture: { do: [B('LFO')] }, does: 'rest, keys held: tie', sheet: { step: 40 }, effect: 'rest', hint: 'LFO rest/tie',
    help: 'no key held: a rest, the cursor on one. Keys held: their notes go on through the next step; from the last step the tie goes on across the loop point to step 1, and a note tied round onto its own step becomes a drone that keeps sounding across passes (DRONE)' },
  { id: 'sr-accent', gesture: { do: [B('FX')], how: 'held' }, does: 'accent', sheet: { step: 50 }, effect: 'accent', hint: 'FX acc' },
  { id: 'sr-cursor', gesture: { do: [K('4')] }, does: 'cursor, held: tie', sheet: { step: 60 }, effect: 'cursor', hint: 'K4 move',
    help: 'no key held: the cursor, nothing written; past the last step it wraps to step 1. Keys held: each click right ties their notes onto the next step, as LFO does, so a long note is drawn by turning; each click left takes back the last tie, never before the step the notes started on, while all of them are still held' },
  // (step editing on the piano roll, #1925, D-1577: the cursor's step is the held step, its notes named on the info line
  // and lit on the keys; Circuit's add / delete, Push's knobs)
  { id: 'sr-note', gesture: { hold: 'SEL', do: [ANY_KEY] }, does: 'add/delete note', plain: 'add or delete that note on the step', when: 'roll', sheet: { step: 62 }, effect: 'step_note', hint: 'SEL+KEY add/del',
    help: 'piano roll: a key whose note is on the cursor’s step (lit) deletes that note, with its condition, ratchet and micro timing (E4 DELETED); any other key adds its pitch to the step, as long and as loud as the step’s longest note, or one step at 100 on an empty step (D#4 ADDED LEN 4). The cursor stays and the view jumps to the pitch. To change a note, add the new one first, then delete the old one, so it keeps the step’s length and velocity. While keys of a chord are held it only moves the view' },
  { id: 'sr-velocity', gesture: { do: [K('2')] }, does: 'step velocity', plain: 'velocity of the notes on the step', when: 'roll', sheet: { step: 64 }, effect: 'velocity', hint: 'K2 vel',
    help: 'piano roll: every note on the cursor’s step gets the velocity the info line shows (its longest note’s) plus one a click, five turned fast, 1 to 127 (VEL 96)' },
  { id: 'sr-length', gesture: { do: [K('3')] }, does: 'step length', plain: 'length of the notes on the step', when: 'roll', sheet: { step: 66 }, effect: 'length', hint: 'K3 len',
    help: 'piano roll: every note on the cursor’s step gets the length the info line shows (its longest note’s) plus one step a click, from 1 step to the pattern’s length; past the last step it ties across the loop point (LEN 2)' },
  { id: 'sr-back', gesture: { do: [{ key: 'black', n: 10 }] }, does: 'back, clear step', sheet: { step: 70 }, effect: 'back_clear', hint: 'BLACK 10 del',
    help: 'the cursor back one step and that step cleared; on a drum grid whose black key 10 plays a row (10 rows or more), black key 10 writes that row and SEL + black key 10 goes back' },
  { id: 'sr-back-sel', gesture: { hold: 'SEL', do: [{ key: 'black', n: 10 }] }, does: 'back, clear step', when: '!roll', sheet: { step: 72 }, effect: 'back_clear', hint: 'SEL+BLACK 10 del',
    help: 'a drum grid: the cursor back one step and that step cleared, also while black key 10 plays a row' },
  { id: 'sr-live', gesture: { do: [B('PLAY')] }, does: 'play, record live', sheet: { step: 100 }, effect: 'live',
    help: 'the transport starts and step record goes on as a live take. Any start does the same (MIDI Start or Continue, FM-1 LINK, play once on its downbeat), with the count-in when COUNT-IN is on, and a stop brings step record back on the first step shown' },
  { id: 'sr-end', gesture: { do: [B('REC')] }, does: 'end step record', sheet: { step: 10 }, effect: 'end', hint: 'REC done',
    help: 'step record ends, the page stays (SEQ too)' },

  // ---- LIVE TAKE: REC records the armed melodic track while the transport runs, on its SEQ page
  { id: 'take', gesture: { do: [{ key: 'keys' }] }, does: 'record notes', sheet: { live: 10 }, effect: 'take', hint: 'KEYS record',
    help: 'all 27 keys play the track and record their own pitch into the nearest step (with GLO › TIME › RECORD › QUANTIZE below 100 %, keeping how early or late each came as micro timing)' },
  { id: 'take-accent', gesture: { do: [B('FX')], how: 'held' }, does: 'accented notes', sheet: { roll: 100, live: 20 }, effect: 'take_accent', hint: 'FX acc' },
  { id: 'take-erase', gesture: { hold: 'SEQ', do: [B('LFO')] }, does: 'erase notes', plain: 'erase the notes the playhead passes while LFO is held', sheet: { live: 30 }, effect: 'live_erase_notes',
    help: ERASE_NOTES_HELP },

  // ---- SONG (#375, D-541)
  { id: 'song-entry', gesture: { do: [E('SELECT')] }, does: 'pick entry', sheet: { song: 20 }, effect: 'entry', hint: 'SELECT entry',
    help: 'the entry (a pattern and a shift per row)' },
  { id: 'song-pattern', gesture: { do: [K('1')] }, does: "entry's pattern", sheet: { song: 30 }, effect: 'entry_pattern', hint: 'K1 pat' },
  { id: 'song-add', gesture: { do: [K('1')], where: 'on END' }, does: 'add entry', sheet: { song: 40 }, effect: 'add_entry' },
  { id: 'song-dup', gesture: { hold: 'FX', do: [K('1')] }, does: 'duplicate entry', sheet: { song: 50 }, effect: 'dup_entry', hint: 'FX+K1 copy',
    help: 'a copy of the entry inserted before it' },
  { id: 'song-shift', gesture: { do: [K('2')] }, does: 'transpose entry', sheet: { song: 60 }, effect: 'transpose', hint: 'K2 shift',
    help: 'the entry’s shift, −12..+12 (never on a drum track)' },
  { id: 'song-repeat', gesture: { do: [K('3')] }, does: 'repeat entry', sheet: { song: 65 }, effect: 'repeat', hint: 'K3 times',
    help: 'how many passes the entry plays before the next: ×1, ×2, ×4 or ×8 (the row shows X2..X8)' },
  { id: 'song-play', gesture: { do: [K('4')] }, does: 'song on / off', sheet: { song: 70 }, effect: 'song_play',
    help: 'right: the song plays; left: the pattern again' },
  { id: 'song-cue', gesture: { do: [B('LFO')] }, does: 'play entry next', when: 'song_runs', sheet: { song: 75 }, effect: 'song_cue', hint: 'LFO next',
    help: 'the cursor’s entry plays next, on every track together where the longest track’s pass ends, whatever passes the entry playing has left (the bar says SONG 1 PLAYS, NEXT 05); LFO on that entry again takes it back. Stopped, PLAY starts from the cursor’s entry' },
  { id: 'song-sel', gesture: { do: [E('ALGO')] }, does: 'song 1-8', sheet: { song: 80 }, effect: 'song', hint: 'ALGO song' },
  { id: 'song-preset', gesture: { do: [E('PRESET')] }, does: 'selected pattern', sheet: { song: 90 }, effect: 'pattern', hint: 'PRESET pat' },
  { id: 'song-delete', gesture: { hold: 'SEQ', do: [B('REC')] }, does: 'delete entry', sheet: { song: 100 }, effect: 'delete_entry', hint: 'SEQ+REC del',
    help: 'asked first: REC again within 3 s deletes the entry' },
  { id: 'song-back', gesture: { do: [B('SEL')] }, does: 'back to steps', sheet: { song: 10 }, listed: false, effect: 'back_steps', hint: 'SEL back' },

  // ---- SETTINGS: the menu (GLO), in areas of pages, moved through as devices are (#1861)
  { id: 'menu-areas', gesture: { do: [E('SELECT')] }, does: 'areas', sheet: { menu: 15 }, effect: 'menu_area',
    help: 'the next or previous area (TIME, MIDI, SOUND, LINK, SYSTEM), on its first page' },
  { id: 'menu-pages', gesture: { do: [E('ALGO')] }, does: 'pages', sheet: { menu: 20 }, effect: 'menu_page',
    help: 'the area’s next or previous page, wrapping inside the area' },
  { id: 'menu-scroll', gesture: { do: [K('1234')] }, does: 'scroll', when: 'menu_guide', sheet: { menu: 30 }, effect: 'scroll',
    help: 'SYSTEM › GUIDE: its text. SOUND › MEMORY: picks a row of the list, the largest first' },
  { id: 'menu-memory', gesture: { do: [B('FX')] }, does: 'open effect', when: 'menu_memory', sheet: { menu: 35 }, effect: 'fx_open',
    help: 'on SOUND › MEMORY: the device page of the row picked, on the page with the knob that sizes its memory when it has one. HOME leaves it as any device page' },
  { id: 'menu-set', gesture: { do: [K('1234')] }, does: 'set', when: 'menu_page', sheet: { menu: 40 }, effect: 'set',
    help: 'the settings, which act at once' },
  { id: 'menu-patches', gesture: { do: [E('PRESET')] }, does: 'patches', sheet: { menu: 60 }, effect: 'patch', hint: 'PRESET patches',
    help: 'the patches in the bank; with unsaved changes (the dot before the footer’s name) it asks first: SAVE CHANGES? (unless GLO › SYSTEM › PANEL › ASK TO SAVE is OFF)' },
  { id: 'menu-save', gesture: { do: [B('SAVE')] }, does: 'save, close', sheet: { menu: 10 }, effect: 'save_close', hint: 'SAVE close',
    help: 'saves (the settings too) and closes the menu' },
  { id: 'menu-back', gesture: { do: [B('GLO'), B('HOME')] }, does: 'back', sheet: { menu: 70 }, listed: false, effect: 'back',
    help: 'GLO closes the menu, back where you were; HOME first goes to the area’s first page, as on a device page, and there closes the menu' },
  { id: 'menu-run', gesture: { do: [B('GLO')], how: 'hold 2 s' }, does: 'run armed row', when: 'menu_run', sheet: { menu: 50 }, effect: 'run_row',
    help: 'SYSTEM › UPDATE’s UPDATE MODE and FACTORY RESET and MIDI › PADS’s CLEAR ALL run only after their knob is turned right (armed for 5 s)' },

  // ---- SANDBOX: the editor's page; its own buttons go to the editor
  { id: 'sb-devices', gesture: { do: [E('SELECT')] }, does: 'devices', sheet: { sandbox: 10 }, effect: 'editor' },
  { id: 'sb-pages', gesture: { do: [E('ALGO')] }, does: 'device pages', sheet: { sandbox: 20 }, effect: 'editor' },
  { id: 'sb-adjust', gesture: { do: [K('1234')] }, does: 'adjust values', sheet: { sandbox: 30 }, effect: 'editor',
    help: 'the editor’s rows, from the positions it sent (nothing before its first page)' },
  { id: 'sb-buttons', gesture: { do: [B('SEQ'), B('ENV'), B('REC'), B('SAVE'), B('SEL')], join: 'list' }, does: '', heading: 'in the editor:', sheet: { sandbox: 40 }, effect: 'editor',
    help: 'their work is done in the editor; the FM-1 says so (SANDBOX: SEQ IN EDITOR)' },
];

/** the controls strip's words for each row (ControlRow `strip`; a record: `stripIn` by state, `_` for the others), from
 * michael glaviano's mockup of 2026-11-03, checked against each row's `help`. Kept apart from the rows so the sheet's
 * words above stay easy to read */
const STRIP: Record<string, string | ({ _: string } & Partial<Record<HelpState, string>>)> = {
  // everywhere
  home: 'go back one step', play: 'start or stop playback', rec: 'record what the keys play into the armed tracks',
  save: 'save the patch, with its settings', glo: 'open settings: time, MIDI, sound, link, system',
  env: 'see every device in the patch, Main to Output', seq: 'open the step sequencer', 'seq-back': 'leave the steps page, back where you were',
  octave: "shift the keys' octave", tempo: 'change the tempo, 1 bpm per click', patch: "step through the bank's patches",
  store: { _: "save this device's values as a preset", env: "save this row's device as a preset" },
  arm: 'arm or disarm track n for the keys', mute: 'mute or unmute track n', solo: 'play only track n (again: the mutes from before)',
  'play-once': 'count in a bar, play the pattern or song once, stop', fill: 'hold FX with SEQ to play the fill notes',
  'fill-latch': 'press FX twice with SEQ: fill until the pattern starts again',
  undo: 'take back the last take, step record or clear (again: redo)',
  'tap-tempo': 'tap the tempo: hold PLAY, tap GLO on the beat',
  'out-35mm': 'turn the speaker and headphone jack off or on (USB audio plays on)',
  palette: 'switch to palette entry n (at the next bar while playing)', 'palette-save': 'save the sound to palette position n',
  // a device page
  'list-home': "leave {list}'s pages, back where you were", 'list-pages': "flip through {list}'s pages",
  adjust: 'turn the four values on this page', fine: 'turn a value in its smallest steps',
  'rec-lock': 'while recording, record knob motion or stepped choices', 'rec-erase': "while recording, erase this row's motion and locks as it plays",
  'rec-erase-notes': 'while recording, hold to erase the notes the playhead passes',
  'arm-device': 'play only this device from the keys (again: stop)',
  'arm-several': 'open the environment to arm several devices at once (a layer)', 'device-pages': "flip through this device's pages",
  'device-presets': "load this device's presets as you turn", devices: 'move to the next or previous device in the patch',
  'chord-quality': 'hold to play maj, min or dim chords from one key', 'chord-add': 'hold to add sus2, sus4, a 7th or a 9th to the chord',
  // the environment
  'env-rows': 'move up and down the device list', 'env-arm': "play this row's device from the keys (several at once: layer)",
  'env-presets': "load presets for this row's device", 'env-presets-algo': "load presets for this row's device",
  'env-first-page': "edit the first page of this row's device",
  // the SEQ page
  'row-key': { _: 'pick one of the 8 pitches on screen', drum: 'pick a drum sound (it plays while held)' },
  step: { _: 'turn the selected pitch on or off at that step', drum: 'turn the selected sound on or off at that step' },
  'row-select': 'pick a drum sound, silently', accent: 'accent that step (play it louder)',
  'step-record': 'write notes one step at a time, from the first step shown', 'step-record-there': 'step record starting from that step',
  pattern: 'change pattern (1..64; running: when the longest track’s pass ends)', 'song-page': 'arrange patterns into a song',
  'pattern-new': 'keep a copy of this pattern in the pattern store',
  'pattern-load': 'load stored patterns into this pattern as you turn',
  clear: 'clear the whole track (press REC again to confirm)', 'steps-page': 'show the next or previous 16 steps',
  'pattern-copy': 'copy this pattern to the next empty number', 'clear-all': 'clear every pattern and song (press HOME again to confirm)',
  'pattern-browse': 'pick a stored pattern from a list and load it',
  'drum-bank': 'play the next or previous 8 drum sounds from the black keys', 'drum-bank-seq': 'show the next or previous 8 drum sounds',
  tie: 'tie the note on through that step (on its own step: a drone)', 'row-drone': 'make the selected row one long held note (a drone)', 'held-pitch': "change this step's pitch", 'held-velocity': "change this step's velocity",
  'held-chance': 'change the chance this step plays', 'held-chance-select': 'change the chance this step plays', 'held-cond': 'choose when this step plays: FILL, 1ST, every Nth pass',
  'held-ratchet': 'repeat this step 2 to 5 times inside the step, or flam it', 'held-micro': 'push this step a little earlier or later', 'held-row-offset': 'push every hit of this drum row a little earlier or later',
  track: 'pick which track to edit (the keys play it)', 'lock-pages': 'pick a device page to lock values on this step',
  'lock-rows': 'lock these values on this step only (P-lock)', 'roll-view': 'show the next or previous 8 pitches',
  'roll-pitch': 'scroll the view one pitch', pen: "jump the view to that key's pitch", 'keys-octave': "move the keys' octave instead of the grid",
  'track-knobs': "set the pattern's length, rate and swing and the track's gate", 'swing-note': 'choose which notes the swing moves: 16ths or 8ths', shift: 'shift the pattern (ALGO) or the selected row (SELECT) a step, wrapping',
  // step record
  'sr-end': 'stop step recording', 'sr-keys': 'play a note; letting go writes it and moves on', 'sr-chord': 'press keys together to write a chord',
  'sr-rest': 'write a rest (with keys held: tie the note on)', 'sr-accent': 'accent the notes you write',
  'sr-note': 'add or delete that note on the step (lit keys: on it)', 'sr-velocity': 'set the velocity of the notes on the step',
  'sr-length': 'set the length of the notes on the step',
  'sr-cursor': 'move the cursor without writing', 'sr-back': 'go back a step and clear it', 'sr-back-sel': 'go back a step and clear it', 'sr-live': 'start playback and keep recording live',
  // a live take
  take: 'play the keys to record notes into the track', 'take-accent': 'record accented notes', 'take-erase': 'erase the notes the playhead passes while LFO is held',
  // the SONG page
  'song-entry': 'pick a song entry', 'song-pattern': 'set which pattern the entry plays', 'song-add': 'add an entry at the end',
  'song-dup': 'insert a copy of the entry before it', 'song-shift': 'transpose the entry (−12..+12)', 'song-repeat': 'play the entry 1, 2, 4 or 8 times', 'song-play': 'play the song, or loop the pattern',
  'song-sel': 'pick one of 8 songs', 'song-preset': 'change the selected pattern', 'song-delete': 'delete the entry (press REC again to confirm)',
  'song-cue': 'play this entry next, from the end of the pass',
  'song-back': 'back to the steps page',
  // the settings menu
  'menu-save': 'save settings and close', 'menu-areas': 'next or previous settings area', 'menu-pages': "next or previous page of the area",
  'menu-scroll': 'scroll the GUIDE text or the MEMORY list', 'menu-memory': 'on SOUND › MEMORY: open the selected device',
  'menu-set': 'change the four settings on this page', 'menu-run': 'run an armed update, factory reset or pad clear',
  'menu-patches': "step through the bank's patches", 'menu-back': 'close the settings, back where you were',
  // sandbox mode
  'sb-devices': "move through the editor's devices", 'sb-pages': "flip through the editor's pages", 'sb-adjust': "turn the editor's values",
  'sb-buttons': 'these work in the editor while sandboxed',
};
for (const r of CONTROLS) {
  const w = STRIP[r.id];
  if (typeof w === 'string') r.strip = w;
  else if (w) {
    const { _, ...by } = w;
    r.strip = _;
    r.stripIn = by;
  }
}

/** the held layers (held_ui.c, D-1900, MODERN's alone: D-1912): each row held with one of HELD_BUTTONS, its words there. A
 * row whose other control is a white key, a black key or any key (KEY) labels the keys on the layer's key side, its word
 * the key side's legend; every other row is an entry of the layer's bottom bar. CLASSIC's rows held with SEQ list their
 * words on SEQ's sidebar (help_ui.c seq_side). export-defs refuses a held row with no words, a legend wider than the key
 * side, a bar of more than its lines and SEQ's words wider than its sidebar */
const SIDE: Record<string, string> = {
  mute: 'BLACK mute', solo: 'WHITE solo', 'play-once': 'PLAY play once', fill: 'FX fill', 'fill-latch': 'FX twice: latch fill',
  undo: 'GLO undo', 'pattern-copy': 'SAVE copy', clear: 'REC clear track', 'clear-all': 'HOME clear all',
  'pattern-browse': 'SEL load pattern', 'pattern-double': 'OCT+ double', 'pattern-halve': 'OCT- halve',
  shift: 'ALGO/SELECT shift', 'rec-erase': 'K1-K4 erase locks', 'rec-erase-notes': 'LFO erase notes',
  'take-erase': 'LFO erase notes', 'song-delete': 'REC delete entry', 'swing-note': 'K3 swing note',
  tempo: 'PRESET tempo', 'tap-tempo': 'GLO tap tempo',
  patch: 'PRESET patches', palette: 'BLACK palette', 'palette-save': 'BLACK 1 s: save', fine: 'K1-K4 fine', 'learn-mode': 'SEL MIDI learn',
  store: 'SAVE save preset',
  arm: 'BLACK arm', 'step-record-there': 'WHITE step rec',
  'roll-pitch': 'SELECT nudge', pen: 'KEY jump there', 'drum-bank-seq': 'OCT-/+ 8 rows', 'pattern-load': 'PRESET pattern',
  'sr-preview-off': 'FX preview off', 'sr-preview-on': 'FX preview on', 'sr-note': 'KEY add/delete', 'sr-back-sel': 'BLACK_10 back',
  accent: 'WHITE accent', 'pattern-new': 'SAVE keep copy', 'song-dup': 'K1 duplicate', 'take-accent': 'KEYS accent', 'sr-accent': 'KEYS accent',
  tie: 'WHITE tie', 'row-drone': 'FX row drone',
};
for (const r of CONTROLS) if (SIDE[r.id]) r.side = SIDE[r.id];

// ---- the layouts (#552): CONTROLS above is CLASSIC, the layout of 1.43. The modern layout (the clean slate, approved on #552
// 2026-12-14) is CLASSIC's rows with modernEdits's changes (false: not in it) and modernOnly's rows. A row the modern layout
// keeps unchanged is the same object in both, so its words on the sheet, the held layers and the hints are shared.

/** the layouts by their index (controls.h CTL_LAYOUT_*, tools/build.py FM1_LAYOUT: each has its own firmware image,
 *  D-1962; 0 CLASSIC, the layout every release before the two images had) */
export const LAYOUT_KEYS = ['classic', 'modern'] as const;
export type LayoutKey = (typeof LAYOUT_KEYS)[number];
/** each layout's name on the FM-1 and in the editor. MODERN: the owner's name for it, 2026-12-14 (after Street Fighter 6's pair) */
export const LAYOUT_NAME: Record<LayoutKey, string> = { classic: 'CLASSIC', modern: 'MODERN' };
/** each layout's name for owners, in the editor and the docs: CLASSIC is LEGACY to them (D-1961) */
export const LAYOUT_LABEL: Record<LayoutKey, string> = { classic: 'LEGACY', modern: 'MODERN' };
// MODERN is G1, "thing, verb" (michael glaviano, 2026-12-16; D-1914..D-1921, D-1930..D-1936): SELECT picks down the list
// on screen and ALGO turns sideways, to its next page (D-1932); HOME goes back, on STEPS to the track's instrument
// (D-2060); SEQ jumps to STEPS (on STEPS to SONG), ENV to TRACKS. A held button + black key n acts on thing n, + white key n on place n.
// OCT pages numbered keys; EDIT + OCT is history instead.

// Only these held combinations move. Taps, clock controls and the rest of MODERN stay put.
interface ModernButtons {
  earlier: boolean;
  TRACK_BUTTON: 'ENV' | 'GLO';
  PALETTE_BUTTON: 'ENV' | 'GLO';
  SONG_BUTTON: 'PLAY' | 'SEQ';
}
const modernButtons = (earlier: boolean): ModernButtons => ({
  earlier,
  TRACK_BUTTON: earlier ? 'GLO' : 'ENV',
  PALETTE_BUTTON: earlier ? 'ENV' : 'GLO',
  SONG_BUTTON: earlier ? 'PLAY' : 'SEQ',
} as const);

// Firmware bindings and the chart always use the build's buttons. The editor follows the connected FM-1.
export const { TRACK_BUTTON, PALETTE_BUTTON, SONG_BUTTON } = modernButtons(MODERN146);
export let modern146 = MODERN146;
export function setModern146(earlier: boolean): void {
  modern146 = earlier;
}
/** the states MODERN's rows work in */
const G1_SETS: HelpState[] = ['device', 'env', 'drum', 'roll', 'live', 'song', 'step'];
const g1 = (order: number, ...out: HelpState[]): Partial<Record<HelpState, number>> => at(order, G1_SETS.filter((s) => !out.includes(s)));
/** the modern layout's changes to CLASSIC's rows */
const modernEdits = ({ earlier, TRACK_BUTTON, PALETTE_BUTTON, SONG_BUTTON }: ModernButtons): Record<string, Partial<ControlRow> | false> => ({
  step: { does: "toggle row's step n" },   // (the sheet's words, MODERN's alone: LEGACY's are frozen, D-1961)
  play: { everywhere: at(10, HELP_STATES),
    help: `tap to start or stop Main’s run output and clock, even with the controls sheet open. On SONG, PLAY starts the song shown even if it says OFF. It starts at the entry in the dotted frame (${SONG_BUTTON} + a white key) or the first entry, sending Song Position and Continue. An empty song plays the pattern instead. With the song off, PLAY on STEPS plays the pattern` },
  rec: { everywhere: at(20, ['device', 'env', 'live', 'menu']),
    help: 'everywhere but STEPS and SONG. Tap REC to record the armed tracks. From a stop, playback and recording start together after COUNT-IN if it’s on. During playback, recording starts at once. Tap REC again to stop recording and keep playing. With no track armed the bar says ARM ON TRACKS: HOLD REC',
    strip: 'record the armed tracks; tap again to stop recording and keep playing' },
  save: { everywhere: g1(30), help: 'the patch into its slot, with the panel settings, when SAVE is let go after a tap (held, it is a verb: SAVE + a key)' },
  home: { everywhere: at(5, ['device', 'env', 'step', 'song', 'menu']), sheet: at(5, ['drum', 'roll', 'live']),
    doesIn: { drum: 'track instrument', roll: 'track instrument', live: 'track instrument' },
    help: 'tap to dismiss a card, release a selection or end step record first. On STEPS, tap to open the instrument this track plays, on its last parameter page. Tap SEQ to return to the same grid. Elsewhere go back one page, or to the first device page if there’s nothing to leave',
    strip: 'go back; with nothing to go back from, the first device page',
    stripIn: { drum: 'open this track’s instrument', roll: 'open this track’s instrument', live: 'open this track’s instrument' } },
  glo: { everywhere: at(50, [...G1_SETS, 'sandbox']), help: 'tap for settings, tap again to go back. ' + (earlier ? 'Hold and press a black key to choose or add a track.' : 'Hold for the palette.') + ' Turn K1..K4 while holding GLO to set tempo, time signature, click and TEMPO IS. ALGO turns to QUANTIZE, PREVIEW, COUNT-IN and ONCE' },
  env: { gesture: { do: [B('SEQ')] }, does: 'STEPS/SONG', plain: 'jump to STEPS; on STEPS, to SONG', everywhere: g1(60), effect: 'seq_set', hint: 'SEQ song',
    help: 'open STEPS, the grid of the track in view. If you left with HOME, you return to the same track. On STEPS, open SONG (the song’s grid: a row per pattern, a column per entry); again, STEPS. No Steps track: NO TRACK',
    strip: 'jump to the steps; again, to the song' },
  seq: false,
  'seq-back': false,
  octave: { everywhere: at(80, ['device', 'env', 'roll', 'live', 'sandbox']) },
  'drum-bank': { everywhere: at(80, ['device', 'env']),
    help: 'while the keys reach a drum track with more than 11 rows (the rows of every Drum map it plays, as one list), the bank 8 rows on or back: black keys 1..11 play 11 rows from its first (rows 1-11, 9-19, 17-24), OCT+’s light shows the bank as it shows an octave, and the bar names the rows and the first of them. On STEPS and SONG OCT is the octave alone: SELECT reaches the rows' },
  tempo: false,   /* (play-page: GLO held + K1) */
  'tap-tempo': { gesture: { hold: 'GLO', do: [B('PLAY')], how: 'tap' }, everywhere: at(91, [...G1_SETS, 'menu']), side: 'PLAY tap tempo',
    help: 'tap PLAY on the beat, GLO held: from the second tap the tempo follows the average of the last 2 to 4 taps, within 20..300 bpm. PLAY neither starts nor stops, GLO opens nothing' },
  patch: { gesture: { hold: PALETTE_BUTTON, do: [E('PRESET')] }, everywhere: at(100, [...G1_SETS, 'menu']), side: '-',
    help: `hold ${PALETTE_BUTTON} and turn PRESET to load patches from the bank. The patch number and name replace the palette. With unsaved changes (the dot before the name) it asks first: SAVE CHANGES?` },
  palette: { gesture: { hold: PALETTE_BUTTON, do: [BLACK], how: 'tap' }, everywhere: g1(102), side: '-',
    help: `hold ${PALETTE_BUTTON} to see the palette. Tap a black key to load that entry, now if stopped or at the next bar if playing. Tap it again before the change to cancel` },
  'palette-save': { gesture: { hold: PALETTE_BUTTON, do: [BLACK], how: 'hold 1 s' }, does: 'save to palette', everywhere: g1(103), side: '-' },
  store: { gesture: { hold: 'SAVE', do: [BLACK] }, does: 'save preset', plain: 'save device n’s values as its preset', when: undefined, doesIn: undefined,
    sheet: { device: 90 }, everywhere: undefined, side: 'BLACK store', help: 'on a device page: black key n is device n; its values become its preset (an assembly)' },
  arm: { does: 'arm / disarm', everywhere: undefined, sheet: { env: 40, drum: 40.5, roll: 40.5, live: 32, step: 63 },
    help: 'on TRACKS and STEPS, even while recording: toggle track n’s arm once. The track in view stays put. Holding longer never clears anything' },
  mute: { gesture: { hold: 'PLAY', do: [BLACK] }, everywhere: undefined, sheet: at(130, earlier ? but('song', 'sandbox') : but('sandbox')),
    stripIn: { drum: 'mute or unmute drum row n' },
    help: `mute or unmute track n, even while recording. Count the same slots as ${TRACK_BUTTON}, including gaps. Empty slots do nothing. On a drum grid the key mutes row n instead, including its drone. Changing a mute ends the solo at that level and keeps the resulting mix. Release PLAY without starting or stopping` },
  solo: earlier ? { gesture: { hold: 'SEL', do: [BLACK] }, everywhere: undefined, sheet: { env: 45, drum: 45 }, side: 'BLACK solo',
    stripIn: { drum: 'solo drum row n (again: restore row mutes)' },
    help: 'on TRACKS, hear track n alone. On a drum grid, hear row n alone. Repeat the same combination to restore the previous mutes' }
    : { gesture: { hold: 'PLAY', do: [WHITE] }, everywhere: undefined, sheet: at(131, but('sandbox')),
    stripIn: { drum: 'solo drum row n (again: restore row mutes)' },
    help: 'hear track n alone, even while recording. Count the same slots as ENV, including gaps. Empty slots do nothing. On a drum grid, solo row n instead, including its drone. Release PLAY to keep the solo. Another white key moves it. Repeat the same combination to restore the previous mutes. Track and row solos are independent' },
  'play-once': false,   /* (rec-page: GLO held, ALGO, K4 ONCE) */
  fill: { gesture: { hold: 'PLAY', do: [B('FX')], how: 'held' }, does: 'fill, tap: latch', plain: 'hold FX for a fill or tap it to fill to the end of the pass', everywhere: g1(137), side: '-',
    help: 'hold PLAY first. Hold FX to play notes marked FILL and skip those marked NOT FILL until you release FX. You can let PLAY go first. To keep the fill going hands-free, tap FX while holding PLAY. Each track returns to normal when its pattern starts again',
    strip: 'hold FX for a fill, tap FX to latch it' },
  'fill-latch': false,   /* (fill: tap FX with PLAY held) */
  undo: { gesture: { hold: 'EDIT', do: [B('OCT-')] }, does: 'undo', plain: 'undo the last edit', side: 'OCT- undo', everywhere: at(139, [...G1_SETS, 'menu']),
    help: 'take back one musical edit, including a toggle, without rewinding playback. One uninterrupted hold or recording pass counts as one edit. EDIT + OCT+ redoes it',
    strip: 'undo the last musical edit' },
  'out-35mm': false,
  'rec-erase': false,
  'rec-erase-notes': false,
  'take-erase': false,
  'learn-mode': false,
  fine: { gesture: { hold: 'OCT-', do: [K('1234')] }, side: undefined, help: 'OCT- held: K1..K4 in smaller steps; OCT-’s release then changes no octave' },
  'arm-device': { gesture: { hold: 'SEL', do: [BLACK] }, does: 'play only', plain: 'choose which instrument the keys play', when: undefined, side: 'BLACK Play only',
    strip: 'choose which instrument the keys play when there’s more than one',
    help: 'when the keyboard can play two or more instruments on the FM-1, choose which one it plays. Press its black key again to disarm it. ' + (earlier ? 'Hold GLO to choose a track or PLAY to mute one' : 'Hold ENV to choose a track or PLAY to mute or solo one') },
  'fx-switch': { gesture: { hold: 'FX', do: [BLACK] }, does: 'effect on / off', plain: 'switch an effect on or off', when: undefined, side: 'BLACK FX on/off',
    help: 'switch the named effect on or off without moving the page. OCT turns to the next eight effects. Hold ARP for the arpeggiator, harmony, sidechain and performance switches' },
  'arm-several': false,
  'list-home': false,
  'list-pages': false,
  devices: { does: 'devices', strip: 'move through this track’s devices, then shared devices',
    help: 'choose a device on this track, then shared devices such as Main and Output' },
  'device-presets': { does: 'sound presets', strip: 'change this track’s tone, or the device preset if there are no tracks',
    help: `turn for the current track’s instrument presets. On a silent track use ${TRACK_BUTTON} + PRESET to choose an instrument first. With no tracks, PRESET loads the device’s own presets` },
  'device-pages': { when: undefined },
  'env-rows': false,
  'env-first-page': false,
  'env-presets': false,
  'env-presets-algo': false,
  'env-arm': false,
  'fx-open': { sheet: { device: 95 }, when: undefined,
    help: 'tap FX to open the first effect of the instrument in view, otherwise of the armed instrument or Output. If both the instrument and Output have no effects, turn off Live and tap FX to open the instrument’s factory effects with their switches off. If none are available, the screen says NO FX IN THE RACK. Tap FX again to return' },
  'row-select': { help: 'the drum row the keys, a held step and the cursor edit, named at the header’s left (KICK, a dash per row); the grid follows, eight rows at a time, and the black keys’ bank with it' },
  'roll-keys': { does: 'play / edit step', plain: 'play notes, or tap to add or remove a pitch on a selected step',
    strip: 'play notes, or edit the selected step',
    help: 'play each key’s own pitch, except for the Side chord buttons on a Harmonizer path. Select a step with SEL + a white key instead to edit it. Release SEL. Lit keys show notes starting there. Tap a lit key to remove its note or an unlit key to add one. Hold one lit key to edit only that note without toggling it' },
  'track-knobs': { help: 'outside step record, with no step held or selected: K1 pattern length, K2 rate, K3 swing and K4 track gate. Pattern 1 uses the track’s values, or the controls mapped to them. Patterns 2 to 64 have their own length, rate and swing. On the piano roll, select a step with SEL + a white key. K1 now moves it, K2 sets velocity, K3 length and K4 chance or condition. All notes starting there change together. Hold one lit key to change just its note' },
  'roll-view': false,
  'drum-bank-seq': false,   /* (row-select: ALGO past the 8 rows shown) */
  'row-drone': false,   /* (held-length: a length round the loop) */
  'held-chance-select': false,
  'held-cond': { does: 'chance, cond', plain: 'the held note’s chance, then its trig conditions', sheet: { drum: 125 }, effect: 'chance', hint: 'K4 chance',
    help: 'K4 the held note’s chance: turned right it rises, up to 100 %; turned left it falls 5 % a click to 0 %, then steps through the trig conditions (FILL, PRE, 1:2 ..)' },
  'roll-pitch': { gesture: { do: [E('SELECT')] }, does: 'a pitch', sheet: { roll: 80 }, side: undefined, hint: 'SELECT pitch',
    help: 'the roll’s pitch, one at a time: the highlight moves, the roll scrolling only at its edge' },
  pen: false,
  track: { gesture: { do: [E('SELECT')] }, sheet: { env: 10 }, hint: 'SELECT track', help: 'on TRACKS: the track in view, down the list (the keys play it, STEPS shows it)' },
  'steps-page': { gesture: { do: [E('ALGO')] }, does: 'cursor', plain: 'the cursor a step a click', when: undefined, sheet: { drum: 90, roll: 85 },
    effect: 'cursor', hint: 'ALGO step',
    help: 'on STEPS: the cursor, a sky column on the selected row, a step a click (past the last step, the first); past step 16 the grid shows 17-32. It is always on screen, and REC starts step record there' },
  pattern: false,   /* (track-preset, pattern-pick) */
  tie: false,
  accent: { help: 'hold FX first, then press a white key to accent that step. Holding the step first and tapping FX changes its ratchet instead' },
  'take-accent': { help: 'hold FX first, then play the keys to accent the notes' },
  'sr-accent': { help: 'hold FX first, then play the keys to write accented notes. Tapping FX alone changes the cursor step’s ratchet' },
  'held-ratchet': { gesture: { hold: 'step', do: [B('FX')], how: 'tap' }, hint: 'FX ratchet',
    help: 'hold or select a step, then tap FX to add a hit inside it, from 1 to 5, then a flam. In step record tap FX at the cursor. On the piano roll this affects the chord. Hold one lit pitch to change just that note' },
  'held-micro': false,   /* (OCT tapped is the octave: sr-micro, OCT- held + K1, D-2044) */
  'lock-pages': { does: 'lock pages', plain: 'the lock device’s next page in the step’s bar', sheet: { drum: 150 },
    help: 'a step held or selected: its bar shows the next page of the device SELECT picked, its four rows at the step’s values; K1..K4 lock them. The grid stays' },
  'lock-rows': { sheet: { drum: 160 }, help: 'on a lock page in the bar: that row locked on the held step (P-lock); turned back to the row’s normal value, the lock goes' },
  'song-page': false,   /* (SEQ on STEPS: env's row; ENV is TRACKS', tracks-page, D-1981) */
  // EDIT held on STEPS: a knob row (D-1926), its bar the four knobs of the four showing, in knob order: SHIFT, ROW, SWING
  // NOTE, SIZE (ALGO 1/2); ALGO: LOAD, KEEP (ALGO 2/2). The sheet lists them in that order, the second four as ALGO's row
  // (edit-page); the bar's entries are held_ui.c's (hv_make), not these rows' words
  'pattern-new': { gesture: { hold: 'EDIT', do: [K('2')] }, does: 'KEEP a copy', side: '-', sheet: { drum: 74.6, roll: 64.6 }, listed: false,
    help: 'EDIT held on STEPS, ALGO turned to its second four (the bar says ALGO 2/2): K2 KEEP turned right keeps a copy of the pattern in the pattern store' },
  'pattern-load': { gesture: { hold: 'EDIT', do: [K('1')] }, does: 'LOAD stored', side: '-', hint: 'EDIT+ALGO+K1 load', sheet: { drum: 74.5, roll: 64.5 }, listed: false,
    help: 'EDIT held on STEPS, ALGO turned to its second four (the bar says ALGO 2/2): K1 LOAD steps the stored patterns into the pattern playing' },
  'pattern-copy': { gesture: { hold: 'SAVE', do: [BLACK] }, does: 'copy part', doesIn: { env: 'copy all parts', song: 'copy all parts' },
    plain: 'copy to pattern n', strip: 'copy this part to pattern n', stripIn: { env: 'copy all tracks to pattern n', song: 'copy all tracks from the highlighted pattern to pattern n' },
    sheet: { env: 50, drum: 128, roll: 68, song: 49, step: 80, live: 51 }, side: 'BLACK part', sideIn: { env: 'BLACK all tracks', song: 'BLACK all' },
    help: 'on STEPS copy just this track’s part. On TRACKS copy all parts. On SONG copy all parts of the highlighted pattern. OCT pages the destinations in eights. To replace an existing part, keep SAVE held and press the same key again within three seconds. Playback stays put' },
  clear: false,
  'clear-all': { gesture: { do: [K('4')] }, does: 'arm clear all', plain: 'clear every pattern and song', sheet: { env: 70 }, side: undefined,
    help: 'on TRACKS, ALGO to the track’s second four: K4 CLEAR ALL turned right arms it, GLO held 2 s then clears every pattern of every track and every song (PATTERNS + SONGS CLEARED)',
    strip: 'arm CLEAR ALL, then hold GLO 2 s' },
  'pattern-browse': false,
  'pattern-double': { gesture: { hold: 'EDIT', do: [K('4')] }, does: 'SIZE x2 /2', plain: 'double the pattern (right) or halve it (left)', side: '-', sheet: { drum: 74.3, roll: 64.3 },
    help: 'EDIT held on STEPS, its first four: K4 SIZE right doubles the pattern of the track in view (its steps twice), left halves it; the other tracks keep their lengths. The bar shows its length (size 16), or why nothing changed (PAD: 64 STEPS MAX, PAD: 1 STEP MIN)' },
  'pattern-halve': false,   /* (pattern-double: K4 left) */
  shift: { gesture: { hold: 'EDIT', do: [K('1')] }, does: 'SHIFT', plain: 'shift the pattern a step a click', side: '-', sheet: { drum: 74, roll: 64 },
    help: 'EDIT held on STEPS, its first four: K1 SHIFT moves the whole pattern a step a click. The display adds up your turns until you release EDIT. SHIFT -3 means three steps earlier', strip: 'shift the pattern a step' },
  'swing-note': { gesture: { hold: 'EDIT', do: [K('3')] }, does: 'SWING NOTE', side: '-', sheet: { drum: 74.2, roll: 64.2 }, listed: undefined,
    help: 'EDIT held on STEPS, its first four: K3 SWING NOTE of the pattern playing, right 8THS, left 16THS; the bar shows it (swing 16THS)' },
  'sr-preview-off': false,   /* (rec-page: GLO held, ALGO, K2 PREVIEW) */
  'sr-preview-on': false,
  'sr-keys': { help: 'play a note or chord and release to write it and advance. Tap FX to add a hit inside the cursor’s step. On the piano roll, hold one lit key and turn a knob or tap FX to edit that note instead. Releasing after an edit writes nothing and leaves the cursor in place' },
  'sr-velocity': { help: 'piano roll: K2 sets velocity for all notes starting at the cursor. Hold one lit key to change only that note, from its own velocity' },
  'sr-length': { help: 'piano roll: K3 sets length for all notes starting at the cursor. Hold one lit key to change only that note, from its own length' },
  'sr-rest': { help: 'tap LFO alone to clear the cursor step and advance. Holding it alone writes nothing. Play notes first, then press LFO to tie those notes through the next step, even across the loop' },
  'sr-cursor': { gesture: { do: [E('ALGO')] }, hint: 'ALGO cursor' },
  'sr-note': { gesture: { hold: 'LFO', do: [ANY_KEY] }, does: 'add, take off', side: 'KEY add/off', hint: 'LFO+KEY add/off',
    help: 'in step record on the piano roll: hold LFO first. A lit key removes its note from the cursor step. Any other key adds its pitch, as long and as loud as the longest note there. The cursor stays. Release LFO without writing a rest' },
  'sr-back': false,
  'sr-back-sel': false,
  'step-record': { help: 'step record on or off, on REC’s release after a tap; REC held alone shows its layer, and its release then does nothing (not in a take)' },
  'step-record-there': { sheet: { drum: 42, roll: 42, step: 60.5 }, does: 'step rec here', doesIn: undefined, stripIn: { step: 'move the cursor to that step' }, sideIn: { step: 'WHITE cursor' },
    help: 'start step record at the visible step. In step record, move the cursor there without writing. End a live take first' },
  'song-dup': { gesture: { hold: 'SAVE', do: [WHITE] }, does: 'copy entry', plain: 'copy the selected entry over entry n', side: 'WHITE copy', hint: undefined,
    help: 'on SONG: white key n is entry n of the 16 on screen; the selected entry is copied over it (one after the last: added), as SAVE + a white key copies a step on STEPS. No entry selected: SELECT AN ENTRY: HOLD SEL. Undo takes it back' },
  'song-cue': { gesture: { hold: SONG_BUTTON, do: [WHITE] }, does: 'plays next', plain: 'entry n plays next, the song on', when: undefined, side: 'WHITE cue', hint: `${SONG_BUTTON}+WHITE next`,
    strip: 'cue entry n for the next pass or start playback there',
    help: 'on SONG: white key n is entry n of the 16 on screen, and the song is on (SONG 1, not SONG 1 OFF). Playing, the entry plays next, where the longest track’s pass ends, its column in a dotted frame; the same key again takes the cue back. Stopped, its column gets the dotted frame and PLAY starts there (the start uses it up; the same key again: the first entry)' },
  'song-entry': { does: 'pick a row', plain: 'the selected row; a selected entry: the next entry',
    help: 'on SONG: the selected row, a pattern (the grid shows the eight it is among); with an entry selected, the next or previous entry selected (the header then reads ENTRY 05, a gold dash per entry)' },
  'song-pattern': false,   /* (a white key gives an entry the selected row's pattern; K1 at rest: song-pen) */
  'song-add': false,   /* (a white key past the last entry adds entries up to it) */
  'song-shift': { gesture: { hold: 'step', do: [K('2')] }, does: "entry's shift", plain: 'the held entry’s shift', hint: undefined,
    help: 'shift the entry under the cursor or the one held or selected by −12..+12 semitones. Drum tracks do not transpose' },
  'song-repeat': { gesture: { hold: 'step', do: [K('3')] }, does: "entry's times", plain: 'how many times the held entry plays', hint: undefined,
    help: 'set the entry under the cursor or the one held or selected to play 1, 2, 4 or 8 times. K4 shows its duration in bars' },
  'song-play': false,
  'song-sel': { gesture: { hold: SONG_BUTTON, do: [BLACK] }, does: 'song n', plain: 'choose song n or turn it off', sheet: { song: 76 }, side: 'BLACK song', hint: undefined,
    help: `on SONG choose song n (1..8). Stopped, tap PLAY to start it from the cue or first entry. Running, it starts when the longest pass ends. Hold ${SONG_BUTTON} and press the active song’s black key again to turn it off. While running, the current pattern loops. If stopped, tap PLAY on STEPS to hear the pattern. PLAY on SONG starts the song again` },
  'song-preset': { does: 'song', plain: 'the song shown, not turned on', sheet: { song: 23 }, effect: 'song', hint: undefined,
    help: `on SONG: the next or previous song, shown and edited without turning it on (SONG 2 OFF in the header until PLAY starts it or ${SONG_BUTTON} + its black key turns it on); during a take, nothing` },
  'song-delete': false,   /* (a white key on an entry of the selected row deletes it, song-cursor-key; SEQ + REC twice clears the song, seq-clear) */
  'song-back': false,   /* (SEQ on SONG: env's row, D-1981) */
  'menu-patches': false,
});
/** the modern layout's own rows */
const modernOnly = ({ earlier, TRACK_BUTTON }: ModernButtons): ControlRow[] => [
  { id: 'arp-toggle', gesture: { do: [B('ARP')], how: 'tap' }, does: 'arp on/off', everywhere: g1(131), effect: 'arp_toggle',
    help: 'switch the instrument’s arpeggiator on or off. It plays the notes of a chord one after another' },
  { id: 'arp-panel', gesture: { do: [B('ARP')], how: 'held' }, does: 'instrument panel', everywhere: g1(132), effect: 'arp_panel',
    help: 'hold ARP on a device page, STEPS, TRACKS or SONG to see the instrument’s switches and arpeggiator knobs. Release ARP to return without toggling the arpeggiator. The panel cannot lock open' },
  { id: 'arp-instrument', gesture: { hold: 'ARP', do: [E('SELECT')] }, does: 'instrument', everywhere: g1(133), effect: 'arp_instrument',
    help: 'turn SELECT while holding ARP to cycle through the instruments in the patch' },
  { id: 'arp-switch', gesture: { hold: 'ARP', do: [BLACK] }, does: 'switches 1-5', everywhere: g1(134), effect: 'arp_switch',
    help: 'black keys always keep their places. 1 switches the arpeggiator (ARP), 2 the harmonizer (HARM), 3 the sidechain output (SC OUT) and 4 ducking. Hold 5 for SWITCH or PULSER, only while both keys are down. A missing control stays dark' },
  { id: 'arp-knobs', gesture: { hold: 'ARP', do: [K('1234')] }, does: 'arp settings', everywhere: g1(135), effect: 'arp_knobs',
    help: 'set the arpeggiator’s mode (K1), rate (K2), number of octaves (K3) and gate, how long each note sounds (K4)' },
  { id: 'play-page', gesture: { hold: 'GLO', do: [K('1234')] }, does: 'clock; ALGO: rec', plain: 'the tempo, time signature, click, GLOBAL or PATCH; ALGO: QUANTIZE, PREVIEW, COUNT-IN, ONCE',
    everywhere: at(90, [...G1_SETS, 'menu']), effect: 'tempo', onPage: true,
    help: 'GLO held: its bar names K1 the tempo, K2 the time signature, K3 the click and K4 whether the tempo is the patch’s or the global one, with their values, then ALGO 1/2; turned, they set them and the page stays. ALGO turns the bar to its second four (ALGO 2/2): K1 QUANTIZE, K2 PREVIEW (whether a drum row’s pick sounds), K3 COUNT-IN, K4 ONCE (turned right: one bar counted in, the pattern or song once, then stop). PLAY tap tempo is on the line under the knobs. GLO’s release after a turn, or after a hold of 0.6 s, opens nothing',
    strip: 'set the tempo, click; ALGO: quantize, count-in (hold GLO, turn)' },
  { id: 'redo', gesture: { hold: 'EDIT', do: [B('OCT+')] }, does: 'redo', plain: 'redo what undo took back', when: 'tracks', everywhere: at(139.5, [...G1_SETS, 'menu']), effect: 'redo', side: 'OCT+ redo',
    help: 'restore what EDIT + OCT- took back without rewinding playback', strip: 'redo what undo took back' },
  { id: 'lock', gesture: { hold: 'layer', do: [B('HOME')] }, does: 'lock open', plain: 'keep the held button’s layer open', everywhere: at(150, G1_SETS), effect: 'lock_layer', side: '-',
    help: 'keep a button’s layer open until you tap HOME or that button again. LFO and the ARP panel never lock',
    strip: 'keep a held button’s key side open (HOME again closes)' },
  { id: 'erase-key', gesture: { hold: 'LFO', do: [ANY_KEY] }, does: 'erase it', plain: 'erase that key’s notes as the playhead passes',
    when: 'taking', sheet: { device: 34, env: 44, menu: 44, drum: 83, live: 31 }, effect: 'erase_key', side: 'KEY erase',
    help: 'during a live take hold LFO first, then hold a pitch or drum key. Only notes starting on that pitch or row are erased as they play, on the track in view. That track must be recording. Release either to stop. Sustained notes and locks stay',
    strip: 'erase that key’s notes as the playhead passes' },
  { id: 'erase-locks', gesture: { hold: 'LFO', do: [K('1234')] }, does: 'erase row', plain: 'erase motion and P-locks until you release LFO',
    when: 'live_rec', sheet: { device: 33 }, effect: 'live_erase', side: '-',
    help: 'during a take, on the device page the armed track plays, hold LFO alone and turn a knob once. Keep holding LFO as the playhead erases that row’s motion and manual P-locks. Watch the counter for a full loop. Release LFO to stop and see the result' },
  { id: 'home-erase', gesture: { hold: 'HOME', do: [B('LFO'), K('1234')], join: 'together' }, does: 'erase', plain: 'erase motion and P-locks without leaving STEPS',
    when: 'taking', sheet: { drum: 84, live: 32 }, effect: 'live_erase', side: '-',
    help: 'during a live take on STEPS with no step held or selected, hold HOME to find the instrument and page. Keep HOME down, hold LFO and turn a knob once. Hold both for a full loop to erase that row’s motion and manual P-locks throughout. Release either to stop and see the result. Releasing HOME returns to the grid' },
  { id: 'home-devices', gesture: { hold: 'HOME', do: [E('SELECT')] }, does: 'devices', plain: 'cycle through the instruments played by armed tracks',
    sheet: at(6, ['drum', 'roll', 'live']), effect: 'focus', side: '-',
    help: 'on STEPS with no step held or selected, hold HOME to see an instrument above the grid. Start on this track’s last instrument if armed, otherwise the first one an armed track plays. SELECT cycles through those instruments. With no track armed the knobs change nothing' },
  { id: 'home-pages', gesture: { hold: 'HOME', do: [E('ALGO')] }, does: 'pages', plain: 'cycle through this instrument’s pages',
    sheet: at(7, ['drum', 'roll', 'live']), effect: 'device_page', side: '-',
    help: 'while holding HOME on STEPS, turn ALGO to move between this instrument’s pages. Past the last page you return to the first' },
  { id: 'home-rows', gesture: { hold: 'HOME', do: [K('1234')] }, does: 'live values', plain: 'adjust the instrument without leaving STEPS',
    sheet: at(8, ['drum', 'roll', 'live']), effect: 'param', side: '-',
    help: 'while holding HOME on STEPS, turn K1 to K4 to adjust the four values shown. During a live take this records knob motion. Release HOME after a turn to stay on the grid' },
  { id: 'track-defaults', gesture: { do: [K('1234')] }, does: 'track values', plain: "the track's LEN, RATE, SWING and GATE",
    sheet: { env: 30 }, effect: 'param',
    help: 'on TRACKS: the track in view’s own values, which every pattern without its own plays (K1 length, K2 rate, K3 swing, K4 gate; its second four: K1 SWING NOTE, K4 CLEAR ALL)', strip: "set the track's default length, rate, swing and gate" },
  { id: 'delay-max', gesture: { hold: 'EDIT', do: [K('1234')] }, does: 'delay max', plain: 'set how much memory a delay takes', when: 'fx_effect',
    sheet: { device: 96 }, effect: 'line_max', side: '-',
    help: 'on a device page with playback stopped: hold EDIT and turn a Delay’s TIME or LENGTH knob to set the longest time it keeps memory for, or right to the end for AUTO. The bar shows the memory this frees. Release EDIT to set it. TIME itself never changes. The knob stops at the longest time the delay plays now. To go shorter, turn further and press SEL before releasing EDIT: the delay is then cut to the shorter time. Any other button cancels. On a Stereo utility the DL or DR knob gives back the memory its two delays no longer need. Other knobs turn as usual',
    strip: 'set a delay’s longest time to free memory' },
  { id: 'shift-row', gesture: { hold: 'EDIT', do: [K('2')] }, does: 'ROW', plain: 'shift the selected row a step a click',
    sheet: { drum: 74.1, roll: 64.1 }, effect: 'shift', side: '-',
    help: 'EDIT held on STEPS, its first four: K2 ROW moves the selected row’s notes (a drum sound, the roll’s pitch) a step a click, the P-locks staying on their steps. The display counts this row’s turns separately from K1',
    strip: 'shift the selected row a step' },
  { id: 'edit-page', gesture: { hold: 'EDIT', do: [E('ALGO')] }, does: 'LOAD, KEEP', plain: 'EDIT’s second four: K1 LOAD, K2 KEEP',
    when: 'pattern_store', sheet: { drum: 74.4, roll: 64.4 }, effect: 'knob_page', side: '-',
    help: 'EDIT held on STEPS: its bar shows the four knobs of the four showing, the first K1 SHIFT, K2 ROW, K3 SWING NOTE, K4 SIZE (ALGO 1/2); ALGO turned right shows the second, K1 LOAD and K2 KEEP (ALGO 2/2), left the first again. With the pattern store off EDIT has the first four alone',
    strip: 'turn EDIT’s knobs to LOAD and KEEP' },
  { id: 'held-move', gesture: { hold: 'step', do: [K('1')] }, does: 'move it', plain: 'move the held note a step a click',
    sheet: { drum: 105, song: 58 }, effect: 'note_move', hint: 'K1 move',
    help: 'move the note along its row until another note blocks it. On SONG move the entry under the cursor or the one held or selected, sliding its neighbours over',
    strip: 'move the held note along the steps' },
  { id: 'held-length', gesture: { hold: 'step', do: [K('3')] }, does: 'length', plain: 'the held note’s length',
    sheet: { drum: 115 }, effect: 'length', hint: 'K3 len',
    help: 'K3 the held note’s length, a step a click (past the pattern’s end it ties across the loop point)', strip: 'lengthen or shorten the held note' },
  { id: 'held-copy', gesture: { hold: 'SAVE', do: [WHITE] }, does: 'copy step', plain: 'copy the selected step to step n',
    sheet: { drum: 129, roll: 69 }, effect: 'note_copy', doesIn: { roll: 'copy step or note' }, side: 'WHITE hit', sideIn: { roll: 'WHITE step' },
    help: 'select a step with SEL + a white key. Hold SAVE and press the destination’s white key. The source stays selected. On drums this copies the hit. On the piano roll it copies all notes starting there and the step’s manual P-locks. Choose a step with no notes or manual P-locks. To copy just one note without locks, hold its lit key before pressing SAVE. Recorded knob motion stays in place',
    strip: 'copy the selected step to step n', stripIn: { roll: 'copy the selected step or one held note' } },
  { id: 'sr-micro', gesture: { hold: 'OCT-', do: [K('1')] }, does: 'micro', plain: 'nudge timing by 1/24 of a step per click',
    sheet: { step: 79.2, drum: 126, roll: 126 }, effect: 'micro',
    help: 'hold OCT- and turn K1 to play the note earlier or later by 1/24 of a step per click, up to 23 clicks either way. On the piano roll this shifts every note starting on the selected step or at the step record cursor. Keep one lit key down while using OCT- and K1 to shift just that note', strip: 'nudge timing earlier or later' },
  { id: 'hand', gesture: { hold: 'SEL', do: [WHITE] }, does: 'select step', plain: 'select step n: it stays selected, HOME lets go',
    sheet: { drum: 41, roll: 41, song: 41 }, effect: 'hand', side: 'WHITE step', sideIn: { roll: 'WHITE Select step', song: 'WHITE select' },
    help: 'select a visible step or song entry. HOME lets go. On the piano roll, release SEL. K1 moves all notes starting on the step, K2 sets velocity, K3 length, K4 chance or condition. Tap FX to add a hit. OCT- + K1 adjusts timing. Hold one lit key to edit just its note. Release it to return to all notes. Holding an unlit key or several keys blocks note edits. A whole step moves with its manual P-locks and stops before any step with notes or manual P-locks. One note moves along its pitch without locks. Recorded knob motion stays put. SELECT and ALGO reach device lock pages, where a P-lock sets a value for the whole step even with a pitch held',
    strip: 'select a step (HOME lets go)', stripIn: { roll: 'select all notes starting on a step' } },
  { id: 'sr-jump', gesture: { hold: 'SEL', do: [WHITE] }, does: 'cursor to n', plain: 'the cursor to step n of the 16 shown',
    sheet: { step: 61 }, effect: 'cursor', side: earlier ? 'WHITE cursor' : 'WHITE Go to step',
    help: 'in step record: SEL held + white key n moves the cursor to step n of the 16 shown, nothing written. While SEL is held the white keys show the steps: dim a step with notes, bright the cursor’s',
    strip: 'move the cursor to a step' },
  { id: 'lock-devices', gesture: { hold: 'step', do: [E('SELECT')] }, does: 'device', plain: 'the next device to lock, on its first page, in the step’s bar',
    sheet: { drum: 149 }, effect: 'lock_page',
    help: 'a step held or selected: SELECT picks the device whose rows its bar shows (STEP first: the step’s own four), ALGO that device’s pages, as on a device page' },
  { id: 'seq-clear', gesture: { hold: 'SEQ', do: [B('REC')] }, does: 'clear track', plain: 'clear the pattern on screen',
    sheet: { drum: 80, roll: 200, song: 100, env: 41 }, effect: 'clear', side: '-', hint: 'SEQ+REC twice clear',
    help: 'keep SEQ held and press REC twice within three seconds. On TRACKS or STEPS clear the part in view, including its locks. With a step selected, clear only its locks: all of them on STEP, or just the page shown on a device. On SONG clear the song. Another input cancels',
    strip: 'clear the pattern (REC twice)' },
  { id: 'track-page', gesture: { do: [E('ALGO')] }, does: 'next 4', plain: 'the track’s second four: SWING NOTE, CLEAR ALL',
    sheet: { env: 11 }, effect: 'knob_page', help: 'on TRACKS: ALGO right shows the track’s second four (K1 SWING NOTE, K4 CLEAR ALL), left its first' },
  // ---- the pages' swap (the owner's SONG grilling, 2026-12-17, D-1981): SEQ flips STEPS and SONG (env's row), ENV opens TRACKS
  { id: 'tracks-page', gesture: { do: [B('ENV')], how: 'tap' }, does: 'TRACKS', plain: 'the TRACKS page', sheet: { drum: 70, roll: 60, song: 12 }, effect: 'env',
    help: 'on STEPS or SONG: TRACKS, the patch’s tracks (SELECT the track, K1..K4 its LENGTH, RATE, SWING, GATE; ALGO: SWING NOTE, CLEAR ALL; REC + a black key arms it); ENV again goes back',
    strip: 'open TRACKS; again, back' },
  { id: 'tracks-back', gesture: { do: [B('ENV')], how: 'tap' }, does: 'back', plain: 'back to STEPS or SONG', sheet: { env: 9 }, effect: 'back',
    help: 'on TRACKS: back to the page it was opened from (STEPS or SONG)' },
  // ---- SONG's grid (the owner's SONG grilling, 2026-12-17: D-1980, D-1982, D-1983)
  { id: 'song-pages', gesture: { do: [E('ALGO')] }, does: 'cursor', plain: 'the cursor a place a click', sheet: { song: 21 }, effect: 'entry',
    help: 'on SONG: the cursor, a sky column, a place a click up to one after the last entry (then the first), as on STEPS; past place 16 the grid shows 17-32' },
  { id: 'track-preset', gesture: { do: [E('PRESET')] }, does: 'tone preset', sheet: { drum: 95, roll: 87, env: 10.5 }, effect: 'tone',
    help: 'on TRACKS or STEPS with no step held, turn to load another preset for this track’s instrument. The track and pattern stay the same',
    strip: 'change this instrument’s tone' },
  { id: 'track-key', gesture: { hold: TRACK_BUTTON, do: [BLACK] }, does: 'choose / add track', everywhere: g1(104, 'step', 'live'), effect: 'track_key', side: earlier ? '-' : 'BLACK track',
    help: `hold ${TRACK_BUTTON} and press a black key to select its track. An empty key creates a silent track. End recording first` },
  { id: 'track-instrument', gesture: { hold: TRACK_BUTTON, do: [E('PRESET')] }, does: 'instrument', everywhere: g1(105, 'step', 'live'), effect: 'track_instrument', side: '-',
    help: `stop playback and recording. Hold ${TRACK_BUTTON} and turn PRESET to choose an instrument for this track. Release ${TRACK_BUTTON} to apply it` },
  { id: 'track-delete', gesture: { hold: TRACK_BUTTON, do: [B('LFO')] }, does: 'delete track?', everywhere: g1(106, 'step', 'live'), effect: 'track_delete', side: '-',
    help: `stop playback and recording. Hold ${TRACK_BUTTON} and press LFO, then release both. SEL deletes this track’s sound and music. HOME cancels` },
  { id: 'music-clear', gesture: { hold: TRACK_BUTTON, do: [B('REC')], how: 'twice' }, does: 'clear music?', everywhere: g1(107, 'step', 'live'), effect: 'music_clear', side: '-',
    help: `stop playback and recording. Hold ${TRACK_BUTTON} and press REC twice within three seconds, then release both. SEL clears all patterns and songs but keeps the instruments and mix. HOME cancels` },
  { id: 'song-cursor-key', gesture: { do: [WHITE] }, does: "toggle row's entry n", plain: 'entry n plays the selected row’s pattern', sheet: { song: 18 }, effect: 'entry_switch',
    help: 'on SONG, on its release: white key n is entry n of the 16 on screen. An entry of another row now plays the selected row’s pattern, its shift and times kept; an entry of the selected row is deleted and the later ones close up; a key past the last entry adds entries up to it, all the selected row’s with the knob row’s SHIFT and TIMES. Held, the knob row is its entry’s, and turning a knob means its release switches nothing. Presses one after another are one undo' },
  { id: 'song-pattern-key', gesture: { do: [BLACK] }, does: 'pick a row', plain: 'row n’s pattern is the selected row', sheet: { song: 19 }, effect: 'entry',
    help: 'on SONG: black key n is row n, a pattern of the eight shown (SELECT past them: the next eight); it becomes the selected row, its key bright and its entries lit on the white keys. Nothing in the song changes and nothing sounds' },
  { id: 'song-pen', gesture: { do: [K('123')] }, does: 'edit / prepare', plain: 'edit the entry or prepare a new one', sheet: { song: 30 }, effect: 'entry',
    help: 'at an entry: K1 moves it, K2 shifts it, K3 sets repeats and K4 shows its duration. At the first empty column: K1 chooses the pattern, K2 the shift and K3 the repeats. K4 shows song length. Tap white to write' },
  ...(earlier ? [{ id: 'song-mute', gesture: { hold: 'SEQ', do: [BLACK] }, does: 'mute track', sheet: { song: 77 }, effect: 'mute', side: 'BLACK mute',
    help: 'on SONG, mute or unmute track n without changing the song' },
    { id: 'solo-record', gesture: { hold: 'SEL', do: [BLACK] }, does: 'solo row', sheet: { live: 45, step: 45 }, when: '!roll', effect: 'mute', side: 'BLACK solo',
      help: 'on a drum grid while recording, hear row n alone. Repeat the same combination to restore the previous mutes' }] satisfies ControlRow[] : []),
  // ---- the pattern on STEPS and TRACKS (the owner 2026-12-18, idea 4 with PLAY of build/design/triage/header-grammar/v3.html)
  { id: 'pattern-pick', gesture: { hold: 'SEQ', do: [BLACK] }, does: 'pattern n', plain: 'pattern n plays next', sheet: { env: 60, drum: 60, roll: 190, live: 50 },
    effect: 'pattern', side: 'BLACK pattern',
    help: 'outside step record on STEPS and TRACKS: choose pattern n for every track. OCT pages patterns in eights. Stopped, switch now. A missing part starts from the part in view. Playing outside a song, a track that can keep playing the same part switches now and keeps its place; edits go to the new pattern. Other tracks wait until the longest pass ends. When leaving a song, every track waits until then' },
  // ---- SONG's take (the owner 2026-12-18, D-1995): REC records the patterns played as entries
  { id: 'song-take', gesture: { do: [B('REC')] }, does: 'record a take', plain: 'record the patterns you play as entries', sheet: { song: 22 }, effect: 'song_take',
    help: 'on SONG: a take of the patterns played, after the last entry. Stopped: after COUNT-IN’s bars the transport starts with the selected row’s pattern, its first pass the take’s first entry. Running: the take begins where the pass playing ends (REC blinks until then); a song playing is left there, its pattern looping on. A black key plays its pattern next, at the end of the pass. Each pass that begins is an entry; repeats fold into TIMES (3 passes: 2X then 1X). The header says SONG 1 REC, a red tick under the entry being written. REC again ends it, the pattern looping on and the song off; PLAY ends it and stops, the song on and the take’s first entry in the dotted frame, so PLAY plays it back. One undo takes the whole take back; at 64 entries it ends (SONG FULL). White keys, PLAY + a key and PRESET do nothing meanwhile',
    strip: 'record the patterns you play as a song (REC again or PLAY ends it)' },
];
// ---- MODERN's controls sheet (D-1950, michael glaviano 2026-12-16): on each tab every control alone that works there,
// one line per held button's role, and combinations that delete or overwrite or have no ordinary held layer entry.
const MODERN_DIRECT: Record<string, true> = {
  'pattern-copy': true, 'song-dup': true, 'held-copy': true, store: true, 'palette-save': true, 'erase-key': true, 'erase-locks': true, 'home-erase': true,
  fill: true, 'held-ratchet': true, 'arp-instrument': true, 'arp-switch': true, 'arp-knobs': true, 'delay-max': true,
  'track-instrument': true, 'track-delete': true, 'music-clear': true, patch: true,
};
/** each held button's role: its words, per state where they differ (`_`: elsewhere) */
const modernRoles = (earlier: boolean): Record<string, { _: string } & Partial<Record<HelpState, string>>> => ({
  HOME: { _: 'device knobs' },
  GLO: { _: earlier ? 'tracks, clock' : 'palette, clock' },
  ENV: { _: earlier ? 'palette, patches' : 'choose/add track' },
  SEQ: { _: 'pattern', song: earlier ? 'mute a track' : 'song, cue entry' },
  REC: { _: 'arm tracks', drum: 'arm, rec here', roll: 'arm, rec here', step: 'arm, cursor' },
  LFO: { _: 'add, take off' },
  SEL: { _: 'select step', song: 'select entry', device: 'play only if 2+', step: 'cursor',
    ...(earlier ? { env: 'solo', drum: 'solo, select step' } : {}) },
  'OCT-': { _: 'fine', drum: 'fine, micro', roll: 'fine, micro', step: 'micro' },
  PLAY: earlier ? { _: 'mute track/row', song: 'song, cue entry' } : { _: 'mute/solo track', drum: 'mute/solo row' },
  FX: { _: 'accent', device: 'device on/off' },
  EDIT: { _: 'OCT- undo, + redo' },
  step: { _: 'edit, lock it' },
  row: { _: 'row offset' },
  layer: { _: 'lock: no ARP/LFO' },
});
const roleGesture = (h: string): Gesture =>
  h === 'step' ? { do: [WHITE], how: 'held' } : h === 'row' ? { do: [BLACK], how: 'held' } : h === 'layer' ? { hold: 'layer', do: [B('HOME')] } : { do: [B(h as Button)], how: 'held' };
/** MODERN's own sheet lines: a role per held button where it has combinations (EVERYWHERE where they are everywhere's), and
 * SEQ + REC twice as the two clears it does */
const modernSheetOnly = (): ControlRow[] => {
  const rows = rowsOf('modern'), roles = modernRoles(modern146);
  const out: ControlRow[] = Object.keys(roles).map((h, i) => {
    const mine = rows.filter((r) => r.gesture.hold === h && !MODERN_DIRECT[r.id] && r.listed !== false && r.id !== 'seq-clear');
    if (!mine.length) throw new Error(`controls: MODERN's role words name ${h}, held by no row`);
    const sheet: Partial<Record<HelpState, number>> = {}, everywhere: Partial<Record<HelpState, number>> = {};
    for (const r of mine) {
      for (const s of Object.keys(r.everywhere ?? {}) as HelpState[]) everywhere[s] = 500 + i;
      for (const s of Object.keys(r.sheet ?? {}) as HelpState[]) if (everywhere[s] === undefined) sheet[s] = 500 + i;
    }
    const w = roles[h], doesIn = Object.fromEntries(HELP_STATES.filter((s) => w[s]).map((s) => [s, w[s]!]));
    return { id: `role-${h}`, gesture: roleGesture(h), does: w._, doesIn, sheet, everywhere, when: h === 'LFO' ? 'roll' : undefined, effect: 'shift', sheetOnly: true,
      help: h === 'layer' ? mine[0].help : `held: ${w._}; the button held alone a moment lists its combinations on its layer` };
  });
  for (const r of rows) if (r.gesture.hold && !MODERN_DIRECT[r.id] && !roles[r.gesture.hold] && r.listed !== false)
    throw new Error(`controls: MODERN's sheet has no role words for ${r.gesture.hold} (${r.id})`);
  out.push(
    { id: 'clear-x2', gesture: { hold: 'SEQ', do: [B('REC')], how: 'twice' }, does: 'clear part', sheet: { drum: 80, roll: 200, env: 41 }, effect: 'clear', sheetOnly: true,
      help: 'on STEPS and TRACKS: hold SEQ, press REC again within three seconds to clear the part in view with its locks' },
    { id: 'clear-locks', gesture: { hold: 'SEQ', do: [B('REC')], how: 'twice', where: 'selected' }, does: 'step locks', sheet: { drum: 81, roll: 201 }, effect: 'clear', sheetOnly: true,
      help: 'with a step selected, hold SEQ. REC asks, REC again clears that step’s locks on the page shown. On STEP it clears all that step’s locks' },
    { id: 'roll-all', gesture: { do: [K('1234'), B('FX')] }, does: 'step: all notes', sheet: { roll: 31 }, effect: 'velocity', sheetOnly: true,
      help: 'on a selected step, the knobs and a tap on FX edit all notes starting there' },
    { id: 'roll-one', gesture: { do: [ANY_KEY], how: 'held' }, does: 'lit: one note', sheet: { roll: 32 }, effect: 'pitch', sheetOnly: true,
      help: 'hold one lit key on a selected step to edit just that note' },
    // (step record: the cursor's step's own knobs and FX, alone, where the held step's role line would say WHITE held)
    { id: 'sr-move', gesture: { do: [K('1')] }, does: 'move the step', sheet: { step: 75 }, effect: 'note_move', sheetOnly: true,
      help: 'in step record: K1 moves the drum hit or piano roll chord and the cursor a step a click. The chord takes its manual P-locks, not recorded motion. Hold one lit pitch to move just that note without locks' },
    { id: 'sr-chance', gesture: { do: [K('4')] }, does: 'chance, cond', sheet: { step: 78 }, effect: 'chance', sheetOnly: true,
      help: 'in step record: K4 sets the cursor step’s chance, right up to 100 %, left down to 0 % and then the trig conditions. On the piano roll hold one lit pitch to change only that note' },
    { id: 'sr-ratchet', gesture: { do: [B('FX')], how: 'tap' }, does: 'step ratchet', sheet: { roll: 33, step: 79 }, effect: 'ratchet', sheetOnly: true,
      help: 'tap FX to add a hit inside the selected step or the cursor’s step in step record, up to 5, then a flam. On the piano roll hold one lit pitch to change only that note' },
    { id: 'clear-song', gesture: { hold: 'SEQ', do: [B('REC')], how: 'twice' }, does: 'clear song', sheet: { song: 100 }, effect: 'clear', sheetOnly: true,
      help: 'on SONG: SEQ held, REC asks (CLEAR SONG 1? REC AGAIN), REC again clears the song on screen; undo brings it back. Let go of SEQ first: not cleared' },
  );
  return out;
};
const modernTables: { rows?: ControlRow[]; sheet?: ControlRow[] }[] = [{}, {}];
/** MODERN's sheet-only lines (controls-h.ts gives them their lines) */
export const modernSheetLines = (): ControlRow[] => (modernTables[+modern146].sheet ??= modernSheetOnly());
/** CLASSIC is CONTROLS; MODERN applies its edits, then adds its own rows. */
export function rowsOf(l: LayoutKey = 'classic'): ControlRow[] {
  if (l === 'classic') return CONTROLS;
  const table = modernTables[+modern146];
  if (!table.rows) {
    const buttons = modernButtons(modern146), edits = modernEdits(buttons);
    for (const id of Object.keys(edits)) if (!CONTROLS.some((r) => r.id === id)) throw new Error(`controls: MODERN_EDIT names no row ${id}`);
    table.rows = [...CONTROLS.flatMap((r) => {
      const e = edits[r.id];
      if (e === false) return [];
      if (!e) return [r];
      const out = { ...r, ...e } as ControlRow;
      for (const k of Object.keys(e) as (keyof ControlRow)[]) if (e[k] === undefined) delete out[k];
      return [out];
    }), ...modernOnly(buttons)];
  }
  return table.rows;
}
/** the buttons whose held layer lists their combinations (D-1900), in controls.h's order (HL_BTN). The patch button's key side is the
 * palette (pal_ui.c, D-942) */
export const HELD_BUTTONS = ['SEQ', 'PLAY', 'HOME', 'ENV', 'REC', 'SEL', 'FX', 'SAVE', 'GLO', 'EDIT', 'LFO'] as const;
/** the button a row's gesture holds while another control acts, for its held layer: `hold`, or FX held while the keys
 * play (`how: 'held'`); undefined: none of HELD_BUTTONS (a held step, a held row key) */
export function heldBy(r: ControlRow): (typeof HELD_BUTTONS)[number] | 'layer' | undefined {
  const g = r.gesture;
  if (g.hold === 'layer') return 'layer';
  const b = g.hold ?? ((g.how === 'held' || g.how === 'hold 1 s') && g.do.length === 1 && 'button' in g.do[0] ? g.do[0].button : undefined);
  return (HELD_BUTTONS as readonly string[]).includes(b ?? '') ? (b as (typeof HELD_BUTTONS)[number]) : undefined;
}
/** a row on button h's held layer: held with it, or with any layer (HOME's own layer is the palette's) */
export const onLayer = (r: ControlRow, h: (typeof HELD_BUTTONS)[number]): boolean => {
  const b = heldBy(r);
  return b === h || (b === 'layer' && h !== 'HOME' && h !== 'LFO');
};
/** a held row that labels the keys on its layer's key side: a white key, a black key or any key, not one key by number
 * (BLACK10, beyond the drawn keys, is a bar entry) */
export const keySide = (r: ControlRow): boolean =>
  r.gesture.do.length === 1 && 'key' in r.gesture.do[0] && ['white', 'black', 'any'].includes(r.gesture.do[0].key) && !r.gesture.do[0].n;

/** a hint line on an FM-1 page (FONT_S): its rows' hints in order, two spaces apart, after `lead`; an item's `text`
 * stands for the rows named (two rows in one: "BLACK/SELECT row"); `width`: the line's field in pixels. export-defs
 * writes each as HINT_<ID> into controls.h and refuses a line wider than its field */
export interface HintLine {
  id: string; lead?: string; items: (string | { row: string | string[]; text: string })[]; width: number;
  /** the modern layout's line where it differs (its lead and items); false: MODERN draws no such line */
  modern?: false | { lead?: string; items: (string | { row: string | string[]; text: string })[] };
}
export const HINTS: HintLine[] = [
  // the SEQ page's line under the grid (seq_ui.c seq_grid_draw); MODERN's STEPS has none, its controls sheet teaches
  // (D-1942: "cryptic and also maybe not necessary", the owner 2026-12-17)
  // (#582 p7: LFO's two jobs apart, the tie with a key held; K4's move left to the sheet for the room)
  { id: 'step_record', items: ['sr-keys', { row: 'sr-rest', text: 'LFO rest  KEY+LFO tie' }, 'sr-end'], width: 228, modern: false },
  { id: 'step_roll', items: ['sr-note', 'sr-velocity', 'sr-length'], width: 228, modern: false },
  { id: 'step_silent', items: [{ row: 'sr-keys', text: 'SILENT' }, { row: 'sr-rest', text: 'LFO rest  KEY+LFO tie' }, 'sr-end'], width: 228, modern: false },
  { id: 'live', items: ['take', 'roll-view', 'octave', 'take-accent'], width: 228, modern: false },
  { id: 'held_drum', lead: 'HELD:', items: ['held-velocity', 'held-chance-select', 'lock-pages'], width: 228, modern: false },
  { id: 'drum_rec_long', items: [{ row: 'row-key', text: 'BLACK rec' }, 'row-select', 'step', 'steps-page'], width: 228, modern: false },
  { id: 'drum_rec', items: [{ row: 'row-key', text: 'BLACK rec' }, 'row-select', 'step', 'accent'], width: 228, modern: false },
  { id: 'drum_long', items: [{ row: ['row-key', 'row-select'], text: 'BLACK/SELECT row' }, 'step', 'accent', 'steps-page'], width: 228, modern: false },
  { id: 'drum', items: ['row-key', 'step', 'accent', 'song-page'], width: 228, modern: false },
  { id: 'roll', items: ['roll-keys', 'roll-view', 'octave', 'song-page'], width: 228, modern: false },
  // (a patch without a note in any pattern while the store holds patterns, #1202 G8: how to fill it)
  { id: 'empty', lead: 'EMPTY ', items: ['pattern-browse'], width: 228, modern: false },
  // (the stored patterns' browser, seq_ui.c seq_br_draw)
  { id: 'browse', items: [{ row: 'pattern-browse', text: 'PRESET choose  SEL load  HOME cancel' }], width: 228,
    modern: { items: [{ row: 'pattern-pick', text: 'PRESET choose  SEL load  HOME cancel' }] } },   // (MODERN opens no browser)
  { id: 'no_track', items: ['seq-back'], width: 224, modern: false },   // (MODERN: the page says Patch has no SEQ, D-1971)
  // the SONG page's two lines (seq_ui.c song_draw; FX+K1's copy is on the controls sheet only, for K3's room). While the
  // song shown plays, LFO's cue takes the delete's place: deleting an entry of a playing song is what an owner who does
  // not know the cue does instead (the delete stays on the controls sheet)
  // (MODERN's SONG has none: its knob row names the knobs, the controls sheet teaches the rest, D-1980)
  { id: 'song_1', items: ['song-entry', 'song-pattern', 'song-shift', 'song-repeat'], width: 224, modern: false },
  { id: 'song_2', items: ['song-sel', 'song-preset', 'song-delete', 'song-back'], width: 228, modern: false },
  { id: 'song_2_runs', items: ['song-sel', 'song-preset', 'song-cue', 'song-back'], width: 228, modern: false },
  // a device page's line above the footer (pages_ui.c page_row): PRESET's three jobs there; a device without presets,
  // the two held ones
  // (MODERN has neither line, nor the settings page's: the controls sheet teaches, D-1970)
  { id: 'device', lead: 'PRESET:', items: [{ row: 'device-presets', text: 'preset' }, { row: 'patch', text: 'HOME+ patch' }, { row: 'tempo', text: 'PLAY+ tempo' }], width: 228,
    modern: false },
  { id: 'device_plain', lead: 'PRESET:', items: [{ row: 'patch', text: 'HOME+ patch' }, { row: 'tempo', text: 'PLAY+ tempo' }], width: 228,
    modern: false },
  // a settings page's line (the same place): PRESET still steps the patches there
  { id: 'menu', items: ['menu-patches', 'menu-save', { row: 'menu-back', text: 'GLO back' }], width: 228, modern: false },
];
/** the parts the SEQ page's track line adds where they fit (seq_ui.c), each alone: HINT_ROW_<ROW>; the modern layout's
 *  (HINT_ROW_<ROW>_N) stand in the same places, a row it has not got by its own row */
export const HINT_ROWS = ['sr-accent', 'sr-back', 'sr-back-sel', 'track', 'clear'];
export const HINT_ROWS_MODERN: Record<string, string> = { 'sr-accent': 'sr-cursor', 'sr-back': 'sr-cursor', 'sr-back-sel': 'sr-cursor', clear: 'env', track: 'row-select' };

/** a hint line's text in a layout */
export function hintText(h: HintLine, l: LayoutKey = 'classic'): string {
  const rows = new Map(rowsOf(l).map((r) => [r.id, r]));
  if (l !== 'classic' && h.modern === false) throw new Error(`controls: ${LAYOUT_NAME[l]} has no hint ${h.id}`);
  if (l !== 'classic' && h.modern) h = { ...h, lead: h.modern.lead, items: h.modern.items };
  const items = h.items.map((it) => {
    for (const id of typeof it === 'string' ? [it] : [it.row].flat()) if (!rows.has(id)) throw new Error(`controls: hint ${h.id} names no row ${id}`);
    if (typeof it !== 'string') return it.text;
    const t = rows.get(it)!.hint;
    if (!t) throw new Error(`controls: hint ${h.id}: the row ${it} has no hint`);
    return t;
  });
  return h.lead ? `${h.lead} ${items.join('  ')}` : items.join('  ');
}

/** a gesture in the sheet's row spec (help_ui.c: parts separated by '|': k: a button, n: a grey knob, c: K1..K4, w: a
 * white key, b: a black key, t: grey words, m: bright words) */
export function gestureSpec(g: Gesture): string {
  const part = (p: Part): string => {
    if ('button' in p) return `k:${p.button}`;
    if ('encoder' in p) return `n:${p.encoder}`;
    if ('knobs' in p) return `c:${p.knobs}`;
    switch (p.key) {
      case 'white': return 'w:';
      case 'black': return p.n ? `b:${p.n}` : 'b:';
      case 'any': return 'm:ANY KEY';
      case 'keys': return 'm:KEYS';
      case 'top': return 'm:TOP 3';
      default: return 't:keys together';
    }
  };
  const out: string[] = [];
  if (g.first) out.push(`k:${g.first}`, 't:then');
  if (g.how === 'hold 2 s' && g.join !== 'together') out.push('t:hold');   // (buttons together: joined by "+", then 2 s)
  if (g.hold === 'step') out.push('t:hold step +');
  else if (g.hold === 'row') out.push('t:hold row +');
  else if (g.hold === 'layer') out.push('t:hold a button +');
  else if (g.hold) out.push(`k:${g.hold}`, 't:+');
  out.push(g.do.map(part).join(g.join === 'list' ? '|' : g.join === 'together' ? '|t:+|' : '|t:/|'));
  if (g.how === 'tap') out.push('t:tap');
  if (g.how === 'twice') out.push('t:twice');
  if (g.how === 'held') out.push('t:held');
  if (g.how === 'hold 1 s') out.push('t:1 s');
  if (g.how === 'hold 2 s') out.push('t:2 s');
  if (g.where) out.push(`t:${g.where}`);
  return out.join('|');
}
/** `{list}` in a row's words: the Page button whose list shows (help_ui.c fills in the top bar's name for it) */
export const LIST_MARK = '{list}';
/** `{list}` where no button is known (the editor's help, the README) */
export const LIST_WORDS = 'the Page button';
/** a row's words on the sheet in a state's tab (`doesIn`), else `does` */
export const sheetDoes = (r: ControlRow, state?: HelpState): string => (state && r.doesIn?.[state]) ?? r.does;
/** a row's line on the sheet (in a state's tab, its `doesIn` words): its gesture, '~' and what it does */
export const rowSpec = (r: ControlRow, state?: HelpState): string => {
  const d = sheetDoes(r, state);
  return gestureSpec(r.gesture) + (d ? `~${d}` : '');
};
/** a row's words off the sheet (the editor, the README) with no button known: `plain`, else its sheet words in that
 * state, `{list}` as LIST_WORDS */
export const plainDoes = (r: ControlRow, state?: HelpState): string => (r.plain ?? sheetDoes(r, state)).replace(LIST_MARK, LIST_WORDS);
/** a row's words with no button known (in a state's tab: its `doesIn` words), `{list}` as LIST_WORDS */
export const doesText = (r: ControlRow, state?: HelpState): string => sheetDoes(r, state).replace(LIST_MARK, LIST_WORDS);
/** a row's words on the editor's controls strip (in a state's tab: its `stripIn` words): `strip`, else its words off the
 * sheet (plainDoes), `{list}` as LIST_WORDS */
export const stripDoes = (r: ControlRow, state?: HelpState): string =>
  ((state && r.stripIn?.[state]) ?? r.strip ?? plainDoes(r, state)).replace(LIST_MARK, LIST_WORDS);

/** the rows of one tab of one state in order (`patch-buttons` where the patch's buttons go): those the sheet lists, or
 * with `all` the rows `listed: false` keeps off it too */
export function sheetRows(state: HelpState, tab: 'state' | 'everywhere', all = false, l: LayoutKey = 'classic'): (ControlRow | typeof PATCH_BUTTONS)[] {
  const place = (r: { sheet?: Partial<Record<HelpState, number>>; everywhere?: Partial<Record<HelpState, number>> }): number | undefined =>
    tab === 'state' ? r.sheet?.[state] : r.everywhere?.[state];
  const modern = l === 'modern' && !all;   // (MODERN's sheet: D-1950; `all`, every row where it works, is the same in both)
  const rows: (ControlRow | typeof PATCH_BUTTONS)[] = [...rowsOf(l), ...(modern ? modernSheetLines() : [])];
  if (l === 'classic') rows.push(PATCH_BUTTONS);
  return rows.filter((r) => place(r) !== undefined && (all || !('listed' in r) || r.listed !== false)
    && (!modern || !('gesture' in r) || r.sheetOnly || (!r.gesture.hold && !r.gesture.first) || MODERN_DIRECT[r.id])).sort((a, b) => place(a)! - place(b)!);
}

// ---- the editor's and the README's words for the table

/** a state in a sentence: where the FM-1 is */
export const HELP_STATE_TITLE: Record<HelpState, string> = {
  device: 'on a device page', env: 'on the environment (ENV)', drum: 'on the SEQ page of a drum track', roll: 'on the SEQ page of a melodic track (the piano roll)',
  live: 'in a live take (REC on the SEQ page while running)', song: 'on the SONG page (SEL tapped on the SEQ page)', menu: 'in the settings menu (GLO)',
  sandbox: 'in sandbox mode (the editor’s patch over budget under Live)', step: 'in step record (REC on the SEQ page while stopped)',
};
/** the modern layout's titles where they differ: its sets (G1, D-1914) */
const STATE_TITLE_MODERN: Partial<Record<HelpState, string>> = {
  env: 'on TRACKS (ENV)', drum: 'on STEPS, a drum grid', roll: 'on STEPS, the piano roll',
  live: 'in a live take (REC while running)', song: 'on SONG', step: 'in step record (REC on STEPS while stopped)',
};
/** a state's title in a layout */
export const stateTitle = (s: HelpState, l: LayoutKey = 'classic'): string => (l === 'classic' ? undefined : STATE_TITLE_MODERN[s]) ?? HELP_STATE_TITLE[s];
/** a condition in words: where the row applies */
export const CONDITION_TEXT: Record<Condition, string> = {
  list: 'while a Page button’s list shows', dev_presets: 'a device with presets', dev_store: 'an assembly', dev_keys: 'a device that takes keys',
  long_track: 'a track of more than 16 steps', tracks: 'a patch with Steps tracks', menu_guide: 'SOUND › MEMORY and SYSTEM › GUIDE', menu_page: 'every page but SOUND › MEMORY, SYSTEM › INFO and GUIDE',
  menu_memory: 'SOUND › MEMORY',
  menu_run: 'SYSTEM › UPDATE and MIDI › PADS', roll: 'a melodic track', harm: 'the keys on a Harmonizer: the seven lowest keys',
  harm_inv: 'the keys on a Harmonizer with its INVKEYS row on: the three highest keys',
  roll_preview: 'a melodic track with note preview on', roll_silent: 'a melodic track with note preview off',
  fx_rack: 'a patch with an effect or an FX drawer', pattern_store: 'while the pattern store is on',
  oct_banks: 'the keys on a drum track of more than 11 rows', drum_banks: 'a drum track of more than 8 rows',
  learning: 'while MIDI learn mode waits for a knob or a drum key (HOME + SEL)', fx_effect: 'an effect, in an FX drawer or on the canvas',
  live_rec: 'while REC records and an armed track drives the device', song_runs: 'while the song shown plays',
  taking: 'during a take (REC on, playing)',
};

/** K1..K4 named in a text: K2, or a range K1-K4 / K1..K4 (its first and last knob) */
const KNOB_WORD = /\bK([1-4])(?:(?:-|\.\.)K([1-4]))?\b/g;
/** a text as the FM-1 and the editor draw it (D-1493): each knob it names as a coloured, numbered knob, a range as its first
 *  and last with a dash between; the rest as text. Markdown (the README) keeps the words */
export function knobParts(t: string): (string | number)[] {
  const out: (string | number)[] = [];
  let at = 0;
  for (const m of t.matchAll(KNOB_WORD)) {
    if (m.index > at) out.push(t.slice(at, m.index));
    out.push(Number(m[1]));
    if (m[2]) out.push('-', Number(m[2]));
    at = m.index + m[0].length;
  }
  if (at < t.length) out.push(t.slice(at));
  return out;
}
/** the FM-1's bytes for a text: a knob as byte 1..4 (font_bc.c knob_row draws it) */
export const knobCodes = (t: string): string => knobParts(t).map((p) => (typeof p === 'number' ? String.fromCharCode(p) : p)).join('');

/** a gesture in words: "HOME held + PRESET", "a held step + K2", "OCT- / OCT+" */
export function gestureText(g: Gesture): string {
  const part = (p: Part): string => {
    if ('button' in p) return p.button === 'OCT' ? 'OCT- / OCT+' : p.button;
    if ('encoder' in p) return p.encoder;
    if ('knobs' in p) return p.knobs.length > 1 ? `K1..K${p.knobs.length}` : `K${p.knobs}`;
    switch (p.key) {
      case 'white': return 'a white key';
      case 'black': return p.n ? `black key ${p.n}` : 'a black key';
      case 'any': return 'any key';
      case 'keys': return 'the keys';
      case 'top': return 'the three highest keys';
      default: return 'keys together';
    }
  };
  let t = g.do.map(part).join(g.join === 'list' ? ', ' : g.join === 'together' ? ' + ' : ' / ');
  if (g.how === 'tap') t += ' tapped';
  if (g.how === 'twice') t += ' twice';
  if (g.how === 'held') t += !g.hold && 'button' in g.do[0] && g.do[0].button === 'FX' ? ' held + the keys' : ' held';
  if (g.how === 'hold 1 s') t += ' held 1 s';
  if (g.how === 'hold 2 s') t += ' held 2 s';
  if (g.hold) t = `${g.hold === 'step' ? 'a held step' : g.hold === 'row' ? 'a held row key' : g.hold === 'layer' ? 'a button held' : `${g.hold} held`} + ${t}`;
  if (g.where) t += ` ${g.where}`;
  if (g.first) t = `${g.first} then ${t}`;
  return t;
}
/** where a row applies, in words ('' everywhere it is listed) */
const whenText = (r: ControlRow): string => (r.when && !r.when.startsWith('!') ? ` (${CONDITION_TEXT[r.when as Condition]})` : '');
/** a row's words for the editor: what it does, at length, and where it applies */
export const rowHelp = (r: ControlRow): string => (r.help ?? plainDoes(r)) + whenText(r);

/** what the FM-1 does that is no single control, for the editor's help: the sheet, the quick start, the keys */
export const FM1_NOTES: { keys: string; text: string }[] = [
  { keys: 'OCT- + OCT+', text: 'the controls sheet: what the controls do where the FM-1 is now (its tab) and everywhere (EVERYWHERE), made from the same table as this list. ALGO switches the tab, SELECT scrolls, HOME closes it; the note keys and PLAY still work, the other controls do nothing meanwhile' },
  { keys: 'quick start', text: 'the card after power-on: HOME closes it, OCT- + OCT+ opens the controls sheet instead, HOME + SAVE turns it off for good (GLO › SYSTEM › PANEL › QUICK START or FACTORY RESET turns it on again); any other knob or button closes it and then does its job' },
  { keys: 'save changes?', text: 'the card before a patch change made on the FM-1 (HOME + PRESET, PRESET in the settings menu, a palette key tapped) while the patch has unsaved changes, the dot before the footer’s name: SAVE saves and then changes patch, REC changes patch without saving, HOME cancels. The keys and PLAY still work, the other controls do nothing, and it waits for an answer. A program change, the editor and a scene of the patch playing never ask, and with GLO › SYSTEM › PANEL › ASK TO SAVE OFF nothing asks: the other patch loads and the changes are lost' },
  { keys: 'FX, LFO, EDIT, ARP', text: 'patch buttons: the patch normally decides what each does (a gate, a Toggle that bypasses a module or assembly, or a list of device pages). On a patch with an FX drawer, FX goes to the first effect of the instrument on show (else the armed one’s, else the Output drawer’s); the effects are ordinary device pages, and a Toggle on a drawer turns its effects on and off. The sheet lists the loaded patch’s jobs. On the SEQ and SONG pages FX and LFO keep the jobs below' },
  { keys: 'the keys', text: 'they play what is armed (SEL, REC held + a black key, the SEQ page arms the track it shows); nothing armed, Main’s cables decide (the bar says KEYS WIRED as the last one is disarmed, and the environment says WIRED on the devices they reach). While the keys reach a Drum map, black keys 1..11 play its rows on every page; a drum track with more than 11 rows (several Drum maps) plays them 11 at a time from a bank’s first row (rows 1-11, 9-19, 17-24), OCT picking the bank (SEL + OCT on the SEQ page, where the grid shows 8 rows at a time). Loading a patch sets the octave and the bank back' },
  { keys: 'SAVE held at power-on', text: 'safe mode: the fallback patch, nothing read from flash; a restart leaves it (the loading screen says HOLD SAVE: SAFE MODE)' },
];

/** an EVERYWHERE row listed in only a few states: which (" (on the SEQ and SONG pages)"), else '' */
export function onlyIn(r: ControlRow): string {
  const s = Object.keys(r.everywhere ?? {}) as HelpState[];
  return s.length && s.length <= 4 ? ` (${s.map((x) => HELP_STATE_NAME[x].toLowerCase()).join(', ')})` : '';
}
/** the rows of a state's tab in the sheet's order, without the patch buttons, with those the sheet leaves out */
export const stateRows = (s: HelpState, l: LayoutKey = 'classic'): ControlRow[] => sheetRows(s, 'state', true, l).filter((r): r is ControlRow => 'gesture' in r);
/** the rows any EVERYWHERE tab lists, each once, in their order */
export function everywhereRows(l: LayoutKey = 'classic'): ControlRow[] {
  const first = (r: ControlRow): number => Math.min(...Object.values(r.everywhere ?? {}));
  return rowsOf(l).filter((r) => r.everywhere).sort((a, b) => first(a) - first(b));
}

/** what a fixed button does (modules.ts FIXED_DOES: the dock and the button editor): its rows, and the states' tabs that
 * list them */
export function fixedDoes(b: Button, l: LayoutKey = 'classic'): string {
  const mine = (p: Part): boolean => 'button' in p && p.button === b;
  return rowsOf(l).filter((r) => r.gesture.join !== 'list' && (r.gesture.first === b || r.gesture.hold === b || r.gesture.do.some(mine))).map((r) => {
    const g = r.gesture;
    const how = g.first === b ? `then ${gestureText({ ...g, first: undefined })}: ` : g.first ? `after ${g.first}: ` : g.hold === b ? `held + ${gestureText({ ...g, hold: undefined })}: ` : g.join === 'together' ? `${gestureText(g)}: ` : g.how === 'hold 2 s' ? 'held 2 s: '
      : g.how === 'tap' ? 'tapped: ' : g.hold ? `with ${g.hold === 'step' ? 'a held step' : g.hold === 'row' ? 'a held row key' : `${g.hold} held`}: ` : '';
    const where = Object.keys(r.sheet ?? {}).map((s) => HELP_STATE_NAME[s as HelpState].toLowerCase());
    return `${how}${plainDoes(r)}${where.length ? ` (${where.join(', ')})` : ''}`;
  }).join('; ');
}

export const README_START = '<!-- controls: generated from web/src/controls.ts by `npm run export-defs`; edit the table, not this list -->';
export const README_END = '<!-- controls: end -->';
/** the README's list of the FM-1's controls, between README_START and README_END (export-defs writes it, a test checks it) */
export function readmeControls(): string {
  const line = (r: ControlRow, s?: HelpState): string => `**${gestureText(r.gesture)}** ${plainDoes(r, s) || 'go to the editor'}${whenText(r)}`;
  const L = [README_START];
  for (const l of LAYOUT_KEYS) {
    L.push('', `**${LAYOUT_LABEL[l]}** (${l === 'classic' ? 'the installer\'s box `Use legacy controls layout` ticked' : 'both boxes unticked'})`, '', `* **Everywhere:** ${everywhereRows(l).map((r) => line(r) + onlyIn(r)).join(' · ')}`);
    for (const s of HELP_STATES) {
      const t = stateTitle(s, l), rows = stateRows(s, l);
      if (rows.length) L.push(`* **${t[0].toUpperCase()}${t.slice(1)}:** ${rows.map((r) => line(r, s)).join(' · ')}`);
    }
  }
  L.push('', README_END);
  return L.join('\n');
}
