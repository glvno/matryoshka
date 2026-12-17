// SPDX-License-Identifier: GPL-3.0-only
// S1 STEPS (seq_ui.c): the pattern's steps on the keys. A white key held is its step held (a tap switches it; a knob or
// OCT used on it: no switch), SEL + a white key takes the step in hand (D-1930; HOME lets it go), SEQ + REC twice clears
// the pattern (with a step in hand its locks: seq_clear_as), a drum row's black key held makes OCT set the row's offset.
import { and, not } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function steps(a: Alphabet): Slice {
  const ON: Guard = 'page:STEPS', noHelp: Guard = 'help:closed';
  const whites = a.keys.filter((k) => k.keyClass === 'white').map((k) => k.id);
  const blacks = a.keys.filter((k) => k.keyClass === 'black').map((k) => k.id);
  const held = whites.flatMap((w) => [`held.${w}`, `held.${w}.used`]), hands = whites.map((w) => `hand.${w}`);
  const hand: Guard = `step:${hands.join('|')}`;
  const taken = (e: string): Guard => `#taken@${e}`;
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const octs = a.buttons.filter((b) => b === 'OCT-' || b === 'OCT+');

  /** the step held: a white key's (tap pending, or used: a knob, OCT), or the step in hand */
  const stepOn = (w: string): Transition[] => {
    const plain = and(ON, noHelp, not(taken(`down ${w}`)));
    const others = whites.filter((x) => x !== w);
    return [
      { on: `down ${w}`, from: ['none', ...others.map((o) => `held.${o}.used`)], if: plain, to: `held.${w}` },
      { on: `down ${w}`, from: others.map((o) => `held.${o}`), if: plain, to: `held.${w}`, do: ['step_toggle'] },   // the other's tap first
      { on: `down ${w}`, from: hands, if: plain, to: `held.${w}`, do: ['hand_drop'] },                           // a key takes over
      // (OCT under SEL turned its white keys to steps 17..: past a 16-step pattern the key takes nothing, D-1919)
      { on: `down ${w}`, from: ['none', ...others.map((o) => `hand.${o}`)], if: and(fires('keys.hand', `down ${w}`), 'verb:p0'), to: `hand.${w}` },
      { on: `up ${w}`, from: [`held.${w}`], to: 'none', do: ['step_toggle'] },                                  // a tap switches it
      { on: `up ${w}`, from: [`held.${w}.used`], to: 'none' },
    ];
  };
  const STEP: Region = {
    id: 'step', owner: 'S1', states: ['none', ...held, ...hands], initial: 'none',
    on: [
      ...whites.flatMap(stepOn),
      // any knob turned with a step held: used (panel_encoders: seq_held_tap = 0)
      ...a.knobs.flatMap((n): Transition[] => whites.map((w) => ({ on: `turn ${n}`, from: [`held.${w}`], if: and(ON, noHelp), to: `held.${w}.used` }))),
      // OCT on it: its micro timing (seq_timing marks it)
      ...octs.flatMap((o): Transition[] => whites.map((w) => ({ on: `release ${o}`, from: [`held.${w}`], if: fires('edges.micro', `release ${o}`), to: `held.${w}.used` }))),
      ...(a.buttons.includes('HOME') ? [{ on: 'release HOME', from: hands, if: fires('edges.hand_drop', 'release HOME'), to: 'none' }] : []),
      // the pattern cleared: no step held (seq_clear_press: seq_held = -1); with the hand, its locks go and it stays
      ...(a.buttons.includes('REC') ? [{ on: 'press REC', from: held, if: and('clear:asking', fires('edges.clear', 'press REC')), to: 'none' }] : []),
    ],
  };

  /** SEQ + REC twice: the clear asks (CLEAR name? REC AGAIN), REC again within SEQ_CLEAR_MS clears; another button the
   *  layout has not eaten, SEQ let go, a key, a knob cancels (seq_clear_press / BF_EDGES_CLEAR_CANCEL, D-534, D-1948) */
  const clear = fires('edges.clear', 'press REC');
  const CLEAR: Region = {
    id: 'clear', owner: 'S1', states: ['idle', 'asking'], initial: 'idle',
    timers: [{ id: 'clear3s', ms: 3000, states: ['asking'] }],
    on: a.buttons.includes('REC') ? [
      { on: 'press REC', from: ['idle'], if: clear, to: 'asking', do: ['ask_clear'] },
      { on: 'press REC', from: ['asking'], if: and(clear, not(hand)), to: 'idle', do: ['clear_pattern'] },
      { on: 'press REC', from: ['asking'], if: and(clear, hand), to: 'idle', do: ['clear_locks'] },
      ...a.buttons.filter((b) => b !== 'REC').map((b): Transition => ({ on: `press ${b}`, from: ['asking'], if: `#reaches:edges.clear_cancel@press ${b}`, to: 'idle', do: ['clear_cancel'] })),
      ...(a.buttons.includes('SEQ') ? [{ on: 'release SEQ', from: ['asking'], if: '#reaches:edges.clear_cancel@release SEQ', to: 'idle', do: ['clear_cancel'] }] : []),
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: ['asking'], to: 'idle', do: ['clear_cancel'] })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: ['asking'], if: noHelp, to: 'idle', do: ['clear_cancel'] })),
      { on: 'after clear3s', from: ['asking'], to: 'idle' },                                        // asked in vain
    ] : [],
  };

  /** a drum row's black key held (seq_row_key): OCT then sets the row's offset (BF_EDGES_ROW_OFFSET) */
  const ROWKEY: Region = {
    id: 'rowkey', owner: 'S1', states: ['none', ...blacks], initial: 'none',
    on: blacks.flatMap((k): Transition[] => [
      { on: `down ${k}`, if: and(ON, noHelp, not(taken(`down ${k}`))), to: k, do: ['row_pick'] },
      { on: `up ${k}`, from: [k], to: 'none' },
    ]),
  };

  const stepHeld: Guard = '!step:none';
  const drum = and(ON, '@drum');
  return {
    id: 'S1',
    doc: 'STEPS: the steps on the keys, the step held and in hand, the clear, a drum row\'s key',
    pages: [{ state: 'STEPS', cls: 'seq' }],
    regions: [STEP, CLEAR, ROWKEY],
    defs: {
      'cond.hand': hand, 'cond.held_step': stepHeld, 'cond.held_step_nsr': stepHeld, 'cond.no_step_nsr': and(ON, 'step:none'),
      'cond.npk_nsr_held': and(drum, stepHeld), 'cond.npk_nsr': drum, 'cond.play_keys': and(ON, '!@drum'),
      'cond.step_on': and(ON, stepHeld), 'cond.module': ON, 'cond.drum': drum, 'cond.roll': and(ON, '!@drum'),
      'cond.held_drum': and(drum, stepHeld), 'cond.held_roll': and(ON, '!@drum', stepHeld),
      'sem.rowKey': `!rowkey:none`, 'sem.recMoment': ON,
      ...Object.fromEntries(['SEQ', 'HOME', 'ENV', 'REC', 'PLAY', 'SAVE', 'GLO'].map((b) => [`hasLayer:${b}`, ON])),
      ...Object.fromEntries(a.keys.map((k) => [`slice.keys@down ${k.id}`, and(ON, noHelp)])),
    },
    effects: [
      { id: 'step_toggle', kind: 'job', doc: 'a step switched on or off' }, { id: 'hand_drop', kind: 'side' },
      { id: 'row_pick', kind: 'job', doc: "a drum row's key: the row picked (and heard)" },
      { id: 'ask_clear', kind: 'side', doc: 'CLEAR P01? REC AGAIN (3 s), beside the track' },
      { id: 'clear_pattern', kind: 'side', destructive: { confirm: 'clear:asking' }, doc: "the shown track's pattern cleared" },
      { id: 'clear_locks', kind: 'side', destructive: { confirm: 'clear:asking' }, doc: "the step in hand's locks cleared" },
      { id: 'clear_cancel', kind: 'side', doc: 'the question goes, no message' },
    ],
    exits: {
      'edges.seq_set': { slice: 'S2', entry: 'page' },
      'edges.home': { slice: 'S3', entry: 'home' },
      'edges.step_record': { slice: 'S5', entry: 'record' },
      'keys.step_record_at': { slice: 'S5', entry: 'at' },
      'edges.song_jump': { slice: 'S4', entry: 'jump' },
      'knobs.pattern': 'pattern',
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'STEPS' } },
    leave: { step: 'none', clear: 'idle' },
    // (the hand is the one step held with no key down)
    quiet: and('clear:idle', `step:none|${hands.join('|')}`),
    conds: ['drum'],
  };
}
