// SPDX-License-Identifier: GPL-3.0-only
// S3 DEVICE (pages_ui.c, panel.c): the patch's device pages. Its rows do most of its work (SELECT the device, ALGO its
// page, K1..K4 its rows, PRESET its presets; SEL, PLAY or SAVE + black key n device n: dev_key; HOME the device's first
// page, then the home page: home_tap). What the rows do not say is the slice's:
// - a Page button (#117: LFO here, when the patch makes it one with a list): a tap opens its list of pages, a step on the
//   trail, or steps it; held PAGE_HOLD_MS, its first page shows until it is let go (the peek: page_hold_poll); HOME
//   during the peek ends it as letting go would (the owner 2026-12-20); HOME with the list on goes one step back along
//   the trail, which on this page only ever holds device pages without a list; SELECT turned closes the list as it moves
//   the device (leave_list, the owner 2026-12-20);
// - the FX drawer (fx_button: a patch with an FX rack): FX opens the effect's first page, a step on the trail; FX again
//   there goes back. A move of the focus (SELECT, ALGO, HOME) leaves it there; a Page button's list over it, and HOME
//   back, finds it again. (A patch with both a Page button and an FX drawer: the drawer opened over a list goes back to
//   that list; the chart does not follow a second drawer step over a list opened on the drawer.)
// - learn mode (D-939: the machine's `learn` region, entered from the menu's LEARN row, S7): K1..K4 turned pick their row
//   (learn_knob takes the turn), HOME ends it (learn_end) instead of going home.
import { and, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import { HL_ORDER, type Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function device(a: Alphabet): Slice {
  const ON: Guard = 'page:DEVICE', noHelp: Guard = 'help:closed', helpUp: Guard = '!help:closed';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const reaches = (e: string): Guard => `#reaches:edges.patch_buttons@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const home = fires('edges.home', 'release HOME');
  const kr = a.knobs.filter((k) => /^K[1-4]$/.test(k));

  /** LFO as a Page button: its press times its hold (page_button), held PAGE_HOLD_MS its first page shows (the peek,
   *  page_hold_poll: every pass the buttons' table runs, so not under a card), let go after a tap it opens or steps the
   *  list, let go after the peek the page before shows again; let go under a card it only ends (panel_release_quiet).
   *  HOME during the peek (home_tap) ends it as letting LFO go would: the page before it shows again, and LFO's release
   *  then does nothing (the owner 2026-12-20).
   *  Another button pressed before the peek (any press panel_edges sees, a card up or not; a locked layer's tap is none)
   *  makes it a combination (held.used, page_used): let go then, it does nothing (D-1917) */
  const lfo = has('LFO');
  const PB: Region = {
    id: 'pb', owner: 'S3', states: ['idle', 'held', 'held.used', 'ripe', 'peek'], initial: 'idle',
    timers: [{ id: 'pb400', ms: 400, states: ['held', 'held.used'] }],
    on: lfo ? [
      { on: 'press LFO', from: ['idle'], if: and(ON, '@lfoPage', reaches('press LFO')), to: 'held' },
      ...a.buttons.filter((b) => b !== 'LFO').map((b): Transition => ({ on: `press ${b}`, from: ['held'],
        if: HL_ORDER.includes(b) && b !== 'HOME' ? `!lock:${b}` : undefined, to: 'held.used', group: 'pb.combo' })),
      { on: 'after pb400', from: ['held', 'held.used'], if: noHelp, to: 'peek', do: ['list_peek'] },
      { on: 'after pb400', from: ['held', 'held.used'], if: helpUp, to: 'ripe' },
      { on: 'always', from: ['ripe'], if: noHelp, to: 'peek', do: ['list_peek'] },
      { on: 'release LFO', from: ['held', 'held.used'], if: reaches('release LFO'), to: 'idle' },
      { on: 'release LFO', from: ['peek'], if: reaches('release LFO'), to: 'idle', do: ['list_peek_end'] },
      { on: 'release LFO', from: ['held', 'held.used', 'ripe'], if: helpUp, to: 'idle' },
      { on: 'release LFO', from: ['peek'], if: helpUp, to: 'idle', do: ['list_peek_end'] },
      ...(has('HOME') ? [{ on: 'release HOME', from: ['peek'], if: home, to: 'idle', do: ['list_peek_end'] }] : []),
    ] : [],
  };

  /** the FX drawer: off, there (its page, FX's step the trail's top), there.list (.. opened over a Page button's list,
   *  which FX back shows again), under (there, with a Page button's list opened over it: HOME back finds it) */
  const fxPress = and(ON, '@fxTakes', reaches('press FX'));
  const FXR: Region = {
    id: 'fx', owner: 'S3', states: ['off', 'there', 'there.list', 'under'], initial: 'off',
    on: has('FX') ? [
      { on: 'press FX', from: ['off', 'under'], if: and(fxPress, 'list:off'), to: 'there', do: ['fx_open'] },
      { on: 'press FX', from: ['off', 'under'], if: and(fxPress, 'list:on'), to: 'there.list', do: ['fx_open'] },
      { on: 'press FX', from: ['there', 'there.list'], if: fxPress, to: 'off', do: ['fx_back'] },
      ...(lfo ? [{ on: 'release LFO', from: ['there', 'there.list'], if: and('pb:held', reaches('release LFO')), to: 'under' }] : []),
      ...(has('HOME') ? [
        { on: 'release HOME', from: ['there', 'there.list'], if: and(home, '!pb:peek'), to: 'off' },
        { on: 'release HOME', from: ['under'], if: and(home, '!pb:peek'), to: 'there' },
      ] : []),
      ...(['SELECT', 'ALGO'] as const).filter((n) => a.knobs.includes(n))
        .map((n): Transition => ({ on: `turn ${n}`, from: ['there', 'there.list'], if: fires('knobs.device_focus', `turn ${n}`), to: 'off' })),
      // (SELECT closing a list opened over the drawer: the focus moves off it, and HOME no longer goes back to it)
      ...(lfo && a.knobs.includes('SELECT') ? [{ on: 'turn SELECT', from: ['under'], if: fires('knobs.leave_list', 'turn SELECT'), to: 'off' }] : []),
    ] : [],
  };

  /** the focus moved since the slice was entered (a move the agreement run cannot follow: learn mode's knob then picks
   *  another page's row, which may take MIDI or not) */
  const moves: Transition[] = [
    ...(['SELECT', 'ALGO'] as const).filter((n) => a.knobs.includes(n)).flatMap((n): Transition[] => [
      { on: `turn ${n}`, from: ['no'], if: fires('knobs.device_focus', `turn ${n}`), to: 'yes' },
      { on: `turn ${n}`, from: ['no'], if: fires('knobs.list_page', `turn ${n}`), to: 'yes' },
    ]),
    ...(has('HOME') ? [{ on: 'release HOME', from: ['no'], if: home, to: 'yes' }] : []),
    ...(lfo ? [{ on: 'release LFO', from: ['no'], if: and('pb:held', reaches('release LFO')), to: 'yes' },
      { on: 'after pb400', from: ['no'], if: and('pb:held|held.used', noHelp), to: 'yes' }, { on: 'always', from: ['no'], if: and('pb:ripe', noHelp), to: 'yes' }] : []),
    ...(has('FX') ? [{ on: 'press FX', from: ['no'], if: fxPress, to: 'yes' }] : []),
  ];
  const AWAY: Region = { id: 'away', owner: 'S3', states: ['no', 'yes'], initial: 'no', on: moves };

  /** a Page button's list on (pg_list_btn, not a peek) */
  const LIST: Region = {
    id: 'list', owner: 'S3', states: ['off', 'on'], initial: 'off',
    on: [
      ...(lfo ? [
        { on: 'release LFO', from: ['off'], if: and('pb:held', reaches('release LFO')), to: 'on', do: ['list_open'] },
        { on: 'release LFO', from: ['on'], if: and('pb:held', reaches('release LFO')), do: ['list_step'] },
      ] : []),
      // HOME with the list on: one step back, a device page with no list (during a peek it ends the peek alone)
      ...(has('HOME') ? [{ on: 'release HOME', from: ['on'], if: and(home, '!pb:peek'), to: 'off' }] : []),
      // SELECT with the list on: it closes (and SELECT moves the device)
      ...(a.knobs.includes('SELECT') ? [{ on: 'turn SELECT', from: ['on'], if: fires('knobs.leave_list', 'turn SELECT'), to: 'off' }] : []),
      ...(has('FX') ? [
        { on: 'press FX', from: ['on'], if: and(fxPress, 'fx:off|under'), to: 'off' },
        { on: 'press FX', from: ['off'], if: and(fxPress, 'fx:there.list'), to: 'on' },
      ] : []),
    ],
  };

  return {
    id: 'S3',
    doc: 'DEVICE: the device pages, a Page button\'s list and its peek, the FX drawer, learn mode\'s knobs',
    pages: [{ state: 'DEVICE', cls: 'device' }],
    regions: [PB, FXR, LIST, AWAY],
    defs: {
      'cond.list': and(ON, 'list:on', '!pb:peek'),
      // (a take records the device in focus: K1..K4 lock the step playing, HOME + a knob erases, hc_live_rec)
      'cond.live_rec': and(ON, '#cond.take', '@liveRec'),
      // (the keys' drum map in banks: OCT pages it here too, hc_oct_banks)
      'cond.oct_banks': and(ON, '@octBanks'),
      // (HOME + OCT undo and redo: a patch with a Steps track, BI_UNDO)
      'cond.undo': and(ON, '@steps'), 'sem.noSteps': and(ON, '!@steps'),
      // learn mode waiting for a knob: K1..K4's turn picks the row (learn_knob, before the knobs' table; a card first)
      ...Object.fromEntries(kr.map((k) => [`slice.takes@turn ${k}`, and(ON, 'learn:knob', 'help:closed|quick')])),
      // (the row the knob picks takes MIDI: the entry page's (@learnRow), or another's once the focus moved)
      'sem.learnRow': or(and('away:no', '@learnRow'), and('away:yes', '@learnRowAway')),
      // the held layers on a device page (controls.h HL_START for DEVICE)
      ...Object.fromEntries(['ENV', 'SEL', 'SAVE', 'PLAY', 'GLO'].map((b) => [`hasLayer:${b}`, ON])),
      // (SEQ: a black key mutes track n; HOME: OCT undo and redo; with a Steps track)
      'hasLayer:SEQ': and(ON, '@steps'), 'hasLayer:HOME': and(ON, '@steps'),
    },
    effects: [
      { id: 'list_open', kind: 'job', doc: "a Page button tapped: its list of pages, a step on the trail" },
      { id: 'list_step', kind: 'job', doc: "a Page button tapped again: its list's next page" },
      { id: 'list_peek', kind: 'side', doc: "a Page button held: its list's first page while it is down" },
      { id: 'list_peek_end', kind: 'side' },
      { id: 'fx_open', kind: 'job', doc: 'FX: the FX drawer, the effect for here on its first page' },
      { id: 'fx_back', kind: 'job', doc: 'FX again in the drawer: back' },
    ],
    exits: {
      // (SEQ: STEPS, with a Steps track; else NO STEPS and the page stays)
      'edges.seq_set': [{ if: '@steps', exit: { slice: 'S1', entry: 'page' } }],
      'edges.record': { slice: 'S6', entry: 'take' },
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { home: { page: 'DEVICE', list: 'off', pb: 'idle', fx: 'off', away: 'no' }, page: { page: 'DEVICE', list: 'off', pb: 'idle', fx: 'off', away: 'no' },
      // (the menu's LEARN row: back, learn mode on, map_step)
      learn: { page: 'DEVICE', list: 'off', pb: 'idle', fx: 'off', away: 'no', learn: 'knob' } },
    leave: { list: 'off', pb: 'idle', fx: 'off', away: 'no' },
    quiet: 'pb:idle',
    conds: ['steps', 'lfoPage', 'fxTakes', 'learnRow', 'learnRowAway', 'octBanks', 'liveRec'],
    home: and(ON, 'list:off', 'learn:off'),
    // (learn mode: the menu's LEARN row, S7)
    starts: [{ page: 'DEVICE', learn: 'knob' }],
    learn: true,
  };
}
