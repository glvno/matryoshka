// SPDX-License-Identifier: GPL-3.0-only
// S1 STEPS (seq_ui.c): the pattern's steps on the keys. A white key held is its step held (a tap switches it; a knob or
// OCT used on it: no switch), SEL + a white key takes the step in hand (D-1930; HOME lets it go), SEQ + REC twice clears
// the pattern (with a step in hand its locks: seq_clear_as), a drum row's black key held makes OCT set the row's offset.
import { and, FALSE, not, or, TRUE } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function steps(a: Alphabet): Slice {
  const ON: Guard = 'page:STEPS', noHelp: Guard = 'help:closed', knobOpen: Guard = 'help:closed|quick';
  const DRUM: Guard = and(ON, '@drum');   // (a drum grid: its keys are the steps and rows; the roll's play, D-809)
  const whites = a.keys.filter((k) => k.keyClass === 'white').map((k) => k.id);
  const blacks = a.keys.filter((k) => k.keyClass === 'black').map((k) => k.id);
  const held = whites.flatMap((w) => [`held.${w}`, `held.${w}.used`]), hands = whites.map((w) => `hand.${w}`);
  const hand: Guard = `step:${hands.join('|')}`;
  const taken = (e: string): Guard => `#taken@${e}`;
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const octs = a.buttons.filter((b) => b === 'OCT-' || b === 'OCT+');

  // a white key with LFO held ties the row's note to its step (no step held); with FX held (no fill) switches its accent
  // at once (the step held, used); else holds its step (seq_key)
  const has = (b: string) => a.buttons.includes(b);
  const LFO: Guard = has('LFO') ? 'LFO:down' : FALSE;
  const FX: Guard = has('FX') ? and(or('FX:down', 'lock:FX'), has('ARP') ? 'fill:off' : TRUE) : FALSE;
  /** the step held: a white key's (tap pending, or used: a knob, OCT), or the step in hand */
  const stepOn = (w: string): Transition[] => {
    const key = and(DRUM, noHelp, not(taken(`down ${w}`)));
    const tie = and(key, LFO), accent = and(key, not(LFO), FX), plain = and(key, not(LFO), not(FX));
    const others = whites.filter((x) => x !== w);
    return [
      { on: `down ${w}`, from: ['none', ...others.map((o) => `held.${o}.used`)], if: plain, to: `held.${w}` },
      { on: `down ${w}`, from: others.map((o) => `held.${o}`), if: plain, to: `held.${w}`, do: ['step_toggle'] },   // the other's tap first
      { on: `down ${w}`, from: hands, if: plain, to: `held.${w}`, do: ['hand_drop'] },                           // a key takes over
      { on: `down ${w}`, from: ['none', ...others.map((o) => `held.${o}.used`)], if: tie, do: ['step_tie'] },
      ...others.map((o): Transition => ({ on: `down ${w}`, from: [`held.${o}`], if: tie, to: `held.${o}.used`, do: ['step_toggle', 'step_tie'] })),
      { on: `down ${w}`, from: hands, if: tie, to: 'none', do: ['hand_drop', 'step_tie'] },
      { on: `down ${w}`, from: ['none', ...others.map((o) => `held.${o}.used`)], if: accent, to: `held.${w}.used`, do: ['step_accent'] },
      { on: `down ${w}`, from: others.map((o) => `held.${o}`), if: accent, to: `held.${w}.used`, do: ['step_toggle', 'step_accent'] },
      { on: `down ${w}`, from: hands, if: accent, to: `held.${w}.used`, do: ['hand_drop', 'step_accent'] },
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
      // a key with the roll's step in hand: its pitch added to the step or deleted (panel_key, after the table; D-2008)
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: hands, if: and(ON, '!@drum', not(taken(`down ${k.id}`))), do: ['hand_note'] })),
      // any knob turned with a step held: used (panel_encoders: seq_held_tap = 0)
      // (but GLO's ONCE stopping a take on the roll lets it go, below)
      ...a.knobs.flatMap((n): Transition[] => whites.map((w) => ({ on: `turn ${n}`, from: [`held.${w}`], if: and(ON, knobOpen, `!#sem.takeFlips@turn ${n}`), to: `held.${w}.used` }))),
      // OCT on it: its micro timing; ARP on it: its ratchet (seq_timing marks it)
      ...octs.flatMap((o): Transition[] => whites.map((w) => ({ on: `release ${o}`, from: [`held.${w}`], if: fires('edges.micro', `release ${o}`), to: `held.${w}.used` }))),
      ...(a.buttons.includes('ARP') ? whites.map((w): Transition => ({ on: 'press ARP', from: [`held.${w}`], if: fires('edges.ratchet_btn', 'press ARP'), to: `held.${w}.used` })) : []),
      ...(a.buttons.includes('HOME') ? [{ on: 'release HOME', from: hands, if: fires('edges.hand_drop', 'release HOME'), to: 'none' }] : []),
      // a take begun or ended on the roll (S6): its keyboard comes or goes, the step held or in hand let go (seq_poll)
      ...['release REC', 'release PLAY', 'press OCT-', 'turn K4'].filter((e) => [...a.buttons, ...a.knobs].includes(e.split(' ')[1]))
        .map((e): Transition => ({ on: e, from: [...held, ...hands], if: and(ON, '!@drum', `#sem.takeFlips@${e}`), to: 'none' })),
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
      { on: 'press REC', from: ['idle'], if: and(ON, clear), to: 'asking', do: ['ask_clear'] },
      { on: 'press REC', from: ['asking'], if: and(ON, clear, not(hand)), to: 'idle', do: ['clear_pattern'] },
      { on: 'press REC', from: ['asking'], if: and(ON, clear, hand), to: 'idle', do: ['clear_locks'] },
      // (one rule split by button; the pass row comes before the rows that eat a press, so every button reaches it, F10)
      ...a.buttons.filter((b) => b !== 'REC').map((b): Transition => ({ on: `press ${b}`, from: ['asking'], if: `#reaches:edges.clear_cancel@press ${b}`, to: 'idle', do: ['clear_cancel'], group: 'clear.cancel' })),
      ...(a.buttons.includes('SEQ') ? [{ on: 'release SEQ', from: ['asking'], if: '#reaches:edges.clear_cancel@release SEQ', to: 'idle', do: ['clear_cancel'] }] : []),
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: ['asking'], to: 'idle', do: ['clear_cancel'] })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: ['asking'], if: knobOpen, to: 'idle', do: ['clear_cancel'] })),
      { on: 'after clear3s', from: ['asking'], to: 'idle' },                                        // asked in vain
    ] : [],
  };

  /** a drum row's black key held (seq_row_key): OCT then sets the row's offset (BF_EDGES_ROW_OFFSET) */
  const ROWKEY: Region = {
    id: 'rowkey', owner: 'S1', states: ['none', ...blacks], initial: 'none',
    on: blacks.flatMap((k): Transition[] => [
      { on: `down ${k}`, if: and(DRUM, noHelp, not(taken(`down ${k}`))), to: k, do: ['row_pick'] },
      { on: `up ${k}`, from: [k], to: 'none' },
    ]),
  };

  /** the lock view (seq_lpg): with a step held, ALGO turns the lock stops' pages, SELECT their devices (BF_KNOBS_LOCK_PAGE,
   *  LOCK_DEV); the roll's step in hand opens on its first (hand_take); K1..K4 then set the step's locks (BF_KNOBS_LOCK).
   *  No step held, it closes (seq_lock_follow); a new hold starts on the grid */
  const LPG: Region = {
    id: 'lpg', owner: 'S1', states: ['off', 'on'], initial: 'off',
    on: [
      ...(['SELECT', 'ALGO'] as const).filter((n) => a.knobs.includes(n)).map((n): Transition => ({ on: `turn ${n}`, from: ['off'],
        if: fires(n === 'ALGO' ? 'knobs.lock_page' : 'knobs.lock_dev', `turn ${n}`), to: 'on' })),
      ...whites.map((w): Transition => ({ on: `down ${w}`, from: ['off'], if: and(fires('keys.hand', `down ${w}`), 'verb:p0', '!@drum', 'step:none|' + hands.join('|')), to: 'on' })),
      ...whites.map((w): Transition => ({ on: `down ${w}`, from: ['on'], if: and(fires('keys.hand', `down ${w}`), 'verb:p0', '@drum', 'step:none|' + hands.join('|')), to: 'off' })),
      ...whites.map((w): Transition => ({ on: `down ${w}`, from: ['on'], if: and(DRUM, noHelp, not(taken(`down ${w}`)), 'step:none'), to: 'off' })),
      { on: 'always', from: ['on'], if: 'step:none', to: 'off' },
    ],
  };

  const stepHeld: Guard = '!step:none';
  const drum = DRUM;
  return {
    id: 'S1',
    doc: 'STEPS: the steps on the keys, the step held and in hand, the clear, a drum row\'s key, the lock view',
    pages: [{ state: 'STEPS', cls: 'seq' }],
    regions: [STEP, CLEAR, ROWKEY, LPG],
    defs: {
      'cond.hand': hand, 'cond.held_step': stepHeld, 'cond.held_step_nsr': stepHeld, 'cond.no_step_nsr': and(ON, 'step:none'),
      'cond.npk_nsr_held': and(drum, stepHeld), 'cond.npk_nsr': drum, 'cond.play_keys': and(ON, '!@drum'),
      'cond.step_on': and(ON, stepHeld), 'cond.module': ON, 'cond.drum': drum, 'cond.roll': and(ON, '!@drum'),
      'cond.held_drum': and(drum, stepHeld), 'cond.held_roll': and(ON, '!@drum', stepHeld),
      'cond.lock_page_m': and(ON, stepHeld, 'lpg:on'), 'cond.undo': ON,
      'sem.rowKey': `!rowkey:none`, 'sem.recMoment': ON,
      // (a take stopped here goes back to step record, S6)
      'sem.takeBack': ON,
      // (ARP's press cancels the clear's question, the pass row before ARP's: the press starts no fill, F10)
      'sem.arpAnswers': 'clear:asking',
      // the held layers on STEPS (controls.h HL_START for DRUM STEPS / PIANO ROLL; EDIT's and GLO's bars are the knob
      // row's here; PLAY's keys the patterns, the owner 2026-12-18)
      ...Object.fromEntries(['SEQ', 'HOME', 'ENV', 'SEL', 'FX', 'PLAY'].map((b) => [`hasLayer:${b}`, ON])),
      'hasLayer:REC': DRUM, 'hasLayer:SAVE': DRUM,
      ...Object.fromEntries(a.keys.map((k) => [`slice.keys@down ${k.id}`, or(and(DRUM, noHelp), and(ON, '!@drum', hand))])),
    },
    effects: [
      { id: 'step_toggle', kind: 'job', doc: 'a step switched on or off' }, { id: 'hand_drop', kind: 'side' },
      { id: 'hand_note', kind: 'job', doc: "the roll's step in hand: a key's pitch added to it or deleted" },
      { id: 'step_tie', kind: 'job', doc: "LFO held: the row's note tied to the step" },
      { id: 'step_accent', kind: 'job', doc: "FX held: the step's accent switched" },
      { id: 'row_pick', kind: 'job', doc: "a drum row's key: the row picked (and heard)" },
      { id: 'ask_clear', kind: 'side', doc: 'CLEAR P01? REC AGAIN (3 s), beside the track' },
      { id: 'clear_pattern', kind: 'side', destructive: { confirm: 'clear:asking' }, doc: "the shown track's pattern cleared" },
      { id: 'clear_locks', kind: 'side', destructive: { confirm: 'clear:asking' }, doc: "the step in hand's locks cleared" },
      { id: 'clear_cancel', kind: 'side', doc: 'the question goes, no message' },
    ],
    exits: {
      // (SEQ on STEPS: SONG; ENV: TRACKS, STEPS a step on the trail, D-1981)
      'edges.seq_set': { slice: 'S4', entry: 'page' },
      'edges.tracks_jump': { slice: 'S2', entry: 'fromSteps' },
      'edges.home': { slice: 'S3', entry: 'home' },
      // (REC tapped with the transport running: a take, sr_rec_tap)
      'edges.step_record': [{ if: 'transport:stopped', exit: { slice: 'S5', entry: 'record' } }, { if: 'transport:running', exit: { slice: 'S6', entry: 'take' } }],
      // (REC + a white key: step record from that step, stopped or running: sr_on 2 or 1)
      'keys.step_record_at': [{ if: 'transport:stopped', exit: { slice: 'S5', entry: 'at' } }, { if: 'transport:running', exit: { slice: 'S5', entry: 'atRun' } }],
      // (PLAY + a black key: that pattern, the owner 2026-12-18)
      'keys.loop_key': 'pattern n',
      // (PRESET: the next track, armed, a step held or in hand let go; one track: PATTERNS: HOLD PLAY, nothing changes, D-1997, D-2004)
      'knobs.level': [{ if: '@tracks', exit: 'track' }],
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'STEPS' } },
    leave: { step: 'none', clear: 'idle', lpg: 'off', rowkey: 'none' },
    // (the hand is the one step held with no key down)
    quiet: and('clear:idle', `step:none|${hands.join('|')}`),
    conds: ['drum', 'tracks'],
  };
}
