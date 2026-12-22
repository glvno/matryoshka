// SPDX-License-Identifier: GPL-3.0-only
// S3 DEVICE (pages_ui.c, panel.c): the patch's device pages. Its rows do most of its work (SELECT the device, ALGO its
// page, K1..K4 its rows, PRESET its presets; SEL, FX or SAVE + black key n device n: dev_key; HOME the device's first
// page, then the home page: home_tap). What the rows do not say is the slice's:
// - the FX drawer (fx_button): an unused short tap opens the effect's first page, a step on the trail. FX there
//   goes back. SELECT, ALGO or HOME moves the focus off it.
// - learn mode (D-939: the machine's `learn` region, entered from the menu's LEARN row, S7): K1..K4 turned pick their row
//   (learn_knob takes the turn), HOME ends it (learn_end) instead of going home.
import { and, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function device(a: Alphabet): Slice {
  const ON: Guard = 'page:DEVICE';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const home = fires('edges.home', 'release HOME');
  const kr = a.knobs.filter((k) => /^K[1-4]$/.test(k));

  const fxTap = and(ON, '@fxTarget', 'FX:down', '#reaches:edges.patch_buttons@release FX');
  const moves: Transition[] = [
    ...['SELECT', 'ALGO'].filter((n) => a.knobs.includes(n)).map((n) => ({ on: `turn ${n}`, if: fires('knobs.device_focus', `turn ${n}`) })),
    ...(has('HOME') ? [{ on: 'release HOME', if: home }] : []),
  ];
  const FXR: Region = {
    id: 'fx', owner: 'S3', states: ['off', 'there'], initial: 'off',
    on: has('FX') ? [
      { on: 'release FX', from: ['off'], if: fxTap, to: 'there', do: ['fx_open'] },
      { on: 'release FX', from: ['there'], if: fxTap, to: 'off', do: ['fx_back'] },
      ...moves.map((t) => ({ ...t, from: ['there'], to: 'off' })),
    ] : [],
  };

  /** the focus moved since the slice was entered (a move the agreement run cannot follow: learn mode's knob then picks
   *  another page's row, which may take MIDI or not) */
  const AWAY: Region = {
    id: 'away', owner: 'S3', states: ['no', 'yes'], initial: 'no',
    on: [...moves, ...(has('FX') ? [{ on: 'release FX', if: fxTap }] : [])].map((t) => ({ ...t, from: ['no'], to: 'yes' })),
  };

  return {
    id: 'S3',
    doc: 'DEVICE: the device pages, the FX drawer, learn mode\'s knobs',
    pages: [{ state: 'DEVICE', cls: 'device' }],
    regions: [FXR, AWAY],
    defs: {
      'sem.fxPager': ON,
      // (a take records the device in focus: K1..K4 record motion, LFO + a knob erases motion and manual locks)
      'cond.live_rec': and(ON, '#cond.take', '@liveRec'),
      // (the keys' drum map in banks: OCT pages it here too, hc_oct_banks)
      'cond.oct_banks': and(ON, '@octBanks'),
      // (EDIT + OCT undo and redo: a patch with a Steps track, BI_UNDO)
      'cond.undo': and(ON, '@steps'), 'sem.noSteps': and(ON, '!@steps'),
      // learn mode waiting for a knob: K1..K4's turn picks the row (learn_knob, before the knobs' table; a card first)
      ...Object.fromEntries(kr.map((k) => [`slice.takes@turn ${k}`, and(ON, 'learn:knob', 'help:closed|quick', '!#sem.arpHeld')])),
      // (the row the knob picks takes MIDI: the entry page's (@learnRow), or another's once the focus moved)
      'sem.learnRow': or(and('away:no', '@learnRow'), and('away:yes', '@learnRowAway')),
      // the held layers on a device page (controls.h HL_START for DEVICE)
      ...Object.fromEntries(['ENV', 'SEL', 'SAVE', 'FX', 'GLO'].map((b) => [`hasLayer:${b}`, ON])),
      'hasLayer:PLAY': and(ON, '@steps'), 'hasLayer:EDIT': and(ON, '@steps'),
    },
    effects: [
      { id: 'fx_open', kind: 'job', doc: 'FX: the FX drawer, the effect for here on its first page' },
      { id: 'fx_back', kind: 'job', doc: 'FX again in the drawer: back' },
    ],
    exits: {
      // (SEQ: STEPS, with a Steps track; else NO STEPS and the page stays)
      'edges.seq_set': [{ if: '@steps', exit: { slice: 'S1', entry: 'page' } }],
      'edges.record': { slice: 'S6', entry: 'take' },
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { home: { page: 'DEVICE', fx: 'off', away: 'no' }, page: { page: 'DEVICE', fx: 'off', away: 'no' },
      learn: { page: 'DEVICE', fx: 'off', away: 'no', learn: 'knob' } },
    leave: { fx: 'off', away: 'no' },
    quiet: and(),
    conds: ['steps', 'fxTarget', 'learnRow', 'learnRowAway', 'octBanks', 'liveRec'],
    home: and(ON, 'fx:off', 'learn:off'),
    // (learn mode: the menu's LEARN row, S7)
    starts: [{ page: 'DEVICE', learn: 'knob' }],
    learn: true,
  };
}
