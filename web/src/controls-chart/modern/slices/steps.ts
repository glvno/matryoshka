// SPDX-License-Identifier: GPL-3.0-only
// S1 STEPS (seq_ui.c): the pattern's steps on the keys. A white key held is its step held (a tap switches it; a knob or
// OCT used on it: no switch), SEL + a white key takes the step in hand (D-1930; HOME lets it go), SEQ + REC twice clears
// the pattern (with a step in hand its locks: seq_clear_as), a drum row's black key held makes OCT set the row's offset.
// The knobs: K2 stands for K2 and K3 everywhere. K1 moves the selection one step per click. On the roll it takes all
// notes starting there and the manual locks, or just one held pitch. OCT- + K1 sets that same selection's micro
// timing instead (D-2021); with EDIT held it is SHIFT, and with ALGO turned under EDIT (a pattern store) LOAD, which lets
// go of the step held (seq_pl_said); with no step held it is the track's LEN. K4 differs with EDIT held: SIZE doubles the
// pattern and lets go of the step held (seq_resize_press), and on GLO's second four it is ONCE. S1's charts have K1 always
// and K4 where EDIT or GLO is (modern.ts SLICE_KNOBS).
// @move1 @move2: K1 can move W1's, W2's selection forward. Any note or manual lock blocks a whole step; only the same
// pitch blocks a single note (@movePitch) or drum hit. Recorded motion stays put and never blocks. @copyOpen: a whole
// step can be copied to the requested destination. @past16 (the pattern reaches the steps OCT under SEL turns the white
// keys to), @doubles (SIZE can double it), @store (the patch has a pattern store). The agreement run knows them for its
// fixture's pattern until it changes: after a change to its notes (`pnotes`) it tests no transition from a step in hand,
// after a change to its length (`plen`) none at all.
import { and, FALSE, not, or, TRUE } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function steps(a: Alphabet): Slice {
  const ON: Guard = 'page:STEPS', noHelp: Guard = 'help:closed', knobOpen: Guard = 'help:closed|quick';
  const DRUM: Guard = and(ON, '@drum');   // (a drum grid: its keys are the steps and rows; the roll's play, D-809)
  const whites = a.keys.filter((k) => k.keyClass === 'white').map((k) => k.id);
  const blacks = a.keys.filter((k) => k.keyClass === 'black').map((k) => k.id);
  // (hand.off: a step in hand under neither W1 nor W2 on the steps shown: K1 moved it past W2's, or SEL took one with the
  // keys turned to steps 17.. The chart does not follow which: SEL with a key there again changes nothing in it)
  // (held.W1.moved: W1 holds its step, which K1 moved onto W2's: letting go of either key lets go of it (seq_key's release
  // matches the step or the key; the firmware's "a move takes the step away from it"))
  const k1 = a.knobs.includes('K1');
  const next = (w: string) => whites[whites.indexOf(w) + 1];
  const movers = k1 ? whites.filter((w) => next(w)) : [];
  const usedOf = (w: string) => [`held.${w}.used`, ...(movers.includes(w) ? [`held.${w}.moved`] : [])];
  const held = whites.flatMap((w) => [`held.${w}`, ...usedOf(w)]), keyHands = whites.map((w) => `hand.${w}`);
  const hands = [...keyHands, 'hand.off'];
  const hand: Guard = `step:${hands.join('|')}`;
  const taken = (e: string): Guard => `#taken@${e}`;
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  // HOME must start alone. LFO opens the instrument immediately for erase; any other button cancels
  // the hold even if released before the turn (D-2061).
  const HOME: Region = {
    id: 'homeView', owner: 'S1', states: ['off', 'held'], initial: 'off',
    on: has('HOME') ? [
      { on: 'press HOME', if: and(ON, 'step:none', '#sem.homeAlone'), to: 'held' },
      { on: 'after tapHOME', from: ['held'], if: 'step:none', do: ['home_show'] },
      { on: 'release HOME', from: ['held'], to: 'off' },
      { on: 'always', from: ['held'], if: '!step:none', to: 'off' },
      ...(has('LFO') ? [{ on: 'press LFO', from: ['held'], if: 'step:none', do: ['home_show'] }] : []),
      ...a.buttons.filter((b) => b !== 'HOME' && b !== 'LFO').map((b): Transition => ({ on: `press ${b}`, from: ['held'], to: 'off' })),
    ] : [],
  };
  /** knob n lets go of the step held or in hand: EDIT's K4 SIZE doubling the pattern (its first four, or no pattern store),
   *  EDIT's K1 LOAD (ALGO turned under EDIT, a pattern store) */
  const drops = (n: string): Guard => n === 'K4' ? and(fires('knobs.edit_knobs', 'turn K4'), or('layPg:p0', '!@store'), '@doubles')
    : n === 'K1' ? and(fires('knobs.edit_knobs', 'turn K1'), 'layPg:p1', '@store') : FALSE;
  // S1's own charts include K1 and track the scope of edits. SEL and SAVE's white keys are not
  // pitches even when still down. Changing the selection drops all pitch targets (vp_release).
  const pitches: Region[] = k1 ? a.keys.map(({ id }) => ({
    id: `pitch${id}`, owner: 'S1', states: ['off', 'on'], initial: 'off',
    on: [
      { on: `down ${id}`, if: and(ON, noHelp, '!@drum', hand, not(taken(`down ${id}`))), to: 'on' },
      { on: `up ${id}`, from: ['on'], to: 'off' },
      // This key is already down as a pitch. Only a different key can select another step.
      ...whites.filter((w) => w !== id).map((w): Transition => ({ on: `down ${w}`, from: ['on'], if: and(fires('keys.hand', `down ${w}`),
        or(and('verb:p0', `!step:hand.${w}`), and('!verb:p0', '@past16', '!step:hand.off'))), to: 'off' })),
      { on: 'always', from: ['on'], if: not(hand), to: 'off' },
    ],
  })) : [];
  const whole = and(...pitches.map((p) => `${p.id}:off`));
  const one = and('@litPitch', or(...pitches.map((p) => and(...pitches.map((q) => `${q.id}:${q === p ? 'on' : 'off'}`)))));
  // An unlit key or several keys never fall back to all notes. This applies to OCT- + K1 too,
  // not to device lock pages: a lock always belongs to the step.
  const invalidPitch = and(ON, '!@drum', hand, not(or(whole, one)));
  const moveNote = (step: string): Guard => or(and(whole, step), and(one, '@movePitch'));
  /** K1 moves the step's note (no OCT- held: that is the micro timing, D-2021) */
  const k1Moves: Guard = and(fires('knobs.held_knobs', 'turn K1'), has('OCT-') ? '!OCT-:down|down.used' : TRUE);

  // A held fill already took the key. A latched fill does not prevent a fresh FX accent.
  const FX: Guard = has('FX') ? or('FX:down|down.used', 'lock:FX') : FALSE;
  /** the step held: a white key's (tap pending, or used: a knob, OCT), or the step in hand */
  const stepOn = (w: string): Transition[] => {
    const key = and(DRUM, noHelp, not(taken(`down ${w}`)));
    const accent = and(key, FX), plain = and(key, not(FX));
    const others = whites.filter((x) => x !== w);
    return [
      { on: `down ${w}`, from: ['none', ...others.flatMap(usedOf)], if: plain, to: `held.${w}` },
      { on: `down ${w}`, from: others.map((o) => `held.${o}`), if: plain, to: `held.${w}`, do: ['step_toggle'] },   // the other's tap first
      { on: `down ${w}`, from: hands, if: plain, to: `held.${w}`, do: ['hand_drop'] },                           // a key takes over
      // FX was already held for the first accent, or pressing it cancelled the first key's pending tap.
      { on: `down ${w}`, from: ['none', ...others.flatMap(usedOf)], if: accent, to: `held.${w}.used`, do: ['step_accent'] },
      { on: `down ${w}`, from: hands, if: accent, to: `held.${w}.used`, do: ['hand_drop', 'step_accent'] },
      // (OCT under SEL turned its white keys to steps 17..: past a 16-step pattern the key takes nothing, D-1919)
      { on: `down ${w}`, from: ['none', ...others.map((o) => `hand.${o}`), 'hand.off'], if: and(fires('keys.hand', `down ${w}`), 'verb:p0'), to: `hand.${w}` },
      { on: `down ${w}`, from: ['none', ...keyHands], if: and(fires('keys.hand', `down ${w}`), '!verb:p0', '@past16'), to: 'hand.off' },
      { on: `up ${w}`, from: [`held.${w}`], to: 'none', do: ['step_toggle'] },                                  // a tap switches it
      { on: `up ${w}`, from: usedOf(w), to: 'none' },
      ...whites.filter((o) => next(o) === w && movers.includes(o)).map((o): Transition => ({ on: `up ${w}`, from: [`held.${o}.moved`], to: 'none' })),
    ];
  };
  /** the events that let go of the step held, by the rules below: the pattern cleared (REC), a take begun or ended on the
   *  roll (OCT-'s press, K4: `sem.takeFlips`), EDIT's SIZE or LOAD (drops) */
  const flips = (e: string): Guard => (['press OCT-', 'turn K4'].includes(e) ? and(ON, '!@drum', `#sem.takeFlips@${e}`) : FALSE);
  const STEP: Region = {
    id: 'step', owner: 'S1', states: ['none', ...held, ...hands], initial: 'none',
    timers: whites.map((w) => ({ id: `stepTap${w}`, ms: 600, states: [`held.${w}`] })),
    on: [
      ...whites.flatMap(stepOn),
      // a key with the roll's step in hand: its pitch added to the step or deleted when it is let go after a tap; held
      // while anything else was used, neither (panel_key, after the table; OU_KEYS, D-1917, D-2008)
      ...a.keys.map((k): Transition => ({ on: `up ${k.id}`, from: hands, if: and(ON, noHelp, '!@drum', 'hkeys:free|free.b', not(taken(`up ${k.id}`))), do: ['hand_note'] })),
      // the tap rule (D-2041, panel.c tap_use): a knob turned, a button or a black key pressed while the step is held,
      // under a card too, or the key held 0.6 s, and its release switches nothing (seq_held_tap = 0). (Another white key
      // switches it at once instead: the rules above, the owner's 1.9.0 device check.) But what lets go of it, below
      ...whites.flatMap((w): Transition[] => [
        ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: [`held.${w}`],
          if: and(not(flips(`turn ${n}`)), not(drops(n)), n === 'K1' && movers.includes(w) ? not(and(ON, knobOpen, k1Moves, '@move1')) : TRUE), to: `held.${w}.used` })),
        ...a.buttons.map((b): Transition => ({ on: `press ${b}`, from: [`held.${w}`],
          if: and(not(flips(`press ${b}`)), b === 'REC' ? not(and('clear:asking', fires('edges.clear', 'press REC'))) : TRUE), to: `held.${w}.used` })),
        ...blacks.map((k): Transition => ({ on: `down ${k}`, from: [`held.${w}`], to: `held.${w}.used` })),
        { on: `after stepTap${w}`, from: [`held.${w}`], to: `held.${w}.used` },
      ]),
      // EDIT's SIZE or LOAD: no step held, the white key still down (its release then switches nothing)
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: [...held, ...hands], if: drops(n), to: 'none' })),
      // The selection follows each successful click, never skipping an occupied step.
      ...(k1 ? [
        { on: 'turn K1', from: ['hand.W1'], if: and(k1Moves, moveNote('@move1')), to: 'hand.W2' },
        { on: 'turn K1', from: ['hand.W2'], if: and(k1Moves, moveNote('@move2')), to: 'hand.off' },
        // K1 on a held step: W1's note onto W2's step, the step held with it; a second move takes it past W2's
        ...movers.flatMap((w): Transition[] => [
          { on: 'turn K1', from: [`held.${w}`, `held.${w}.used`], if: and(ON, knobOpen, k1Moves, '@move1'), to: `held.${w}.moved` },
          { on: 'turn K1', from: [`held.${w}.moved`], if: and(ON, knobOpen, k1Moves, '@move1'), to: `held.${w}.used` },
        ]),
      ] : []),
      ...(a.buttons.includes('HOME') ? [{ on: 'release HOME', from: hands, if: fires('edges.hand_drop', 'release HOME'), to: 'none' }] : []),
      // a take begun or ended on the roll (S6): its keyboard comes or goes, the step held or in hand let go (seq_poll)
      ...['release REC', 'release PLAY', 'press OCT-', 'turn K4'].filter((e) => [...a.buttons, ...a.knobs].includes(e.split(' ')[1]))
        .map((e): Transition => ({ on: e, from: [...held, ...hands], if: and(ON, '!@drum', `#sem.takeFlips@${e}`), to: 'none' })),
      // the pattern cleared: no step held (seq_clear_press: seq_held = -1); with the hand, its locks go and it stays
      ...(a.buttons.includes('REC') ? [{ on: 'press REC', from: held, if: and('clear:asking', fires('edges.clear', 'press REC')), to: 'none' }] : []),
    ],
  };

  /** the held keys' gesture (panel.c OU_KEYS): used once a button is pressed or a knob turned while a key is held, or a key
   *  goes down that a row of the layout takes; free again once every key is let go. A key let go on the step in hand edits
   *  it only while free (the cancel rule, D-1917, D-2008). The firmware marks it on every page; the chart follows it on
   *  the roll alone, the one place it is read (a step comes into hand there only by SEL, a press, with its key taken) */
  const anyKey: Guard = or(...a.keys.map((k) => `${k.id}:down`));
  const ROLL: Guard = and(ON, '!@drum');
  // (the tap rule, D-2041: a turn under a card too, and a hold of 0.6 s since the last key went down, panel.c tap_use; each
  // key that goes down free starts that time again, so free and free.b take turns)
  const FREE = ['free', 'free.b'];
  const HKEYS: Region = {
    id: 'hkeys', owner: 'S1', states: [...FREE, 'used'], initial: 'free',
    timers: [{ id: 'keysTap', ms: 600, states: ['free'], paused: not(anyKey) }, { id: 'keysTapB', ms: 600, states: ['free.b'], paused: not(anyKey) }],
    on: [
      ...a.buttons.map((b): Transition => ({ on: `press ${b}`, from: FREE, if: and(ROLL, anyKey), to: 'used' })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: FREE, if: and(ROLL, anyKey), to: 'used' })),
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: FREE, if: and(ROLL, taken(`down ${k.id}`)), to: 'used' })),
      ...a.keys.flatMap((k): Transition[] => [
        { on: `down ${k.id}`, from: ['free'], if: not(and(ROLL, taken(`down ${k.id}`))), to: 'free.b' },
        { on: `down ${k.id}`, from: ['free.b'], if: not(and(ROLL, taken(`down ${k.id}`))), to: 'free' },
      ]),
      // (on every page, as the firmware's timestamp: off the roll nothing reads it, so the timer resolves there too)
      { on: 'after keysTap', from: ['free'], to: 'used' },
      { on: 'after keysTapB', from: ['free.b'], to: 'used' },
      { on: 'always', from: ['used'], if: not(anyKey), to: 'free' },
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
   *  LOCK_DEV); K1..K4 then set the step's locks (BF_KNOBS_LOCK). A step taken in hand opens on its own four, on both grids
   *  (hand_take, D-2020; the same step again changes nothing). No step held, it closes (seq_lock_follow); a new hold starts
   *  on the grid */
  const LPG: Region = {
    id: 'lpg', owner: 'S1', states: ['off', 'on'], initial: 'off',
    on: [
      ...(['SELECT', 'ALGO'] as const).filter((n) => a.knobs.includes(n)).map((n): Transition => ({ on: `turn ${n}`, from: ['off'],
        if: fires(n === 'ALGO' ? 'knobs.lock_page' : 'knobs.lock_dev', `turn ${n}`), to: 'on' })),
      ...whites.map((w): Transition => ({ on: `down ${w}`, from: ['on'], if: and(fires('keys.hand', `down ${w}`), or(
        and('verb:p0', `step:${['none', ...hands.filter((h) => h !== `hand.${w}`)].join('|')}`),
        and('!verb:p0', '@past16', `step:${['none', ...keyHands].join('|')}`))), to: 'off' })),
      ...whites.map((w): Transition => ({ on: `down ${w}`, from: ['on'], if: and(DRUM, noHelp, not(taken(`down ${w}`)), 'step:none'), to: 'off' })),
      { on: 'always', from: ['on'], if: 'step:none', to: 'off' },
    ],
  };

  /** the pattern since the fixture: what the data conditions say of it is no longer known after a change to its notes
   *  near the keys or to the selected row (`pnotes`: the step in hand's K1 is not tested), or to its length (`plen`:
   *  nothing is tested). Only the agreement run reads them: the checker leaves them out (withoutObservers) */
  const events = [...a.buttons.flatMap((b) => [`press ${b}`, `release ${b}`]), ...a.keys.flatMap((k) => [`down ${k.id}`, `up ${k.id}`]),
    ...a.knobs.map((n) => `turn ${n}`)];
  const lengthRows = (e: string): Guard => or(...(e === 'turn K1' ? ['knobs.edit_knobs', 'knobs.track_knobs'] : e === 'turn K4' ? ['knobs.edit_knobs'] : []).map((f) => fires(f, e)));
  // A micro turn or blocked move leaves occupancy known: keep testing the next edit on this selection.
  const notesRows = (e: string): Guard => or(...['knobs.edit_knobs', 'edges.undo_only', 'edges.redo', 'keys.copy_key', 'knobs.row', 'edges.row_offset'].map((f) => fires(f, e)),
    e === 'turn K1' ? and(k1Moves, or('@drum', 'step:hand.off', and('step:hand.W1', moveNote('@move1')), and('step:hand.W2', moveNote('@move2')))) : FALSE);
  const NOTES = ['step_toggle', 'step_accent', 'hand_note', 'clear_pattern'];
  const PNOTES: Region = {
    id: 'pnotes', owner: 'S1', states: ['fixture', 'changed'], initial: 'fixture',
    on: events.map((e): Transition => ({ on: e, from: ['fixture'], if: or(notesRows(e), lengthRows(e)), to: 'changed' })),
  };
  const PLEN: Region = {
    id: 'plen', owner: 'S1', states: ['fixture', 'changed'], initial: 'fixture',
    on: events.map((e): Transition => ({ on: e, from: ['fixture'], if: lengthRows(e), to: 'changed' })),
  };
  const noted = (r: Region): Region => ({ ...r, on: r.on.map((t) => (t.do?.some((d) => NOTES.includes(d)) ? { ...t, set: { ...t.set, pnotes: 'changed' } } : t)) });

  const stepHeld: Guard = '!step:none';
  const drum = DRUM;
  return {
    id: 'S1',
    doc: 'STEPS: the steps on the keys, the step held and in hand, the clear, a drum row\'s key, the lock view',
    pages: [{ state: 'STEPS', cls: 'seq', menu: 'fromSteps' }],
    regions: [noted(STEP), noted(CLEAR), ROWKEY, LPG, HOME, HKEYS, ...pitches, PNOTES, PLEN],
    defs: {
      'cond.home_view': and(ON, 'step:none', 'homeView:held'),
      'cond.hand': hand, 'cond.held_step': stepHeld, 'cond.held_step_nsr': stepHeld, 'cond.no_step_nsr': and(ON, 'step:none'),
      'cond.npk_nsr_held': and(drum, stepHeld), 'cond.npk_nsr': drum, 'cond.play_keys': and(ON, '!@drum'),
      'cond.step_on': and(ON, stepHeld), 'cond.module': ON, 'cond.drum': drum, 'cond.roll': and(ON, '!@drum'),
      'cond.held_drum': and(drum, stepHeld), 'cond.held_roll': and(ON, '!@drum', stepHeld),
      'cond.lock_page_m': and(ON, stepHeld, 'lpg:on'), 'cond.undo': ON,
      // (a key down on the roll with no step in hand: a note. Outside HOME's view K1..K4 and FX only say SELECT A STEP, D-2036)
      'cond.roll_key': and(ON, '!@drum', 'step:none', or(...a.keys.map((k) => `${k.id}:down`))),
      'sem.rowKey': `!rowkey:none`,
      'sem.invalidPitch': invalidPitch,
      'sem.copyBlocked': and(ON, '!@drum', or(not(hand), invalidPitch, k1 ? and(whole, '!@copyOpen') : FALSE)),
      // (a take stopped here goes back to step record, S6)
      'sem.takeBack': ON,
      'sem.clearAsking': 'clear:asking',
      // the held layers on STEPS (controls.h HL_START for DRUM STEPS / PIANO ROLL)
      ...Object.fromEntries(['SEQ', 'ENV', 'SEL', 'FX', 'PLAY', 'REC', 'SAVE', 'EDIT'].map((b) => [`hasLayer:${b}`, ON])),
      ...Object.fromEntries(a.keys.map((k) => [`slice.keys@down ${k.id}`, and(noHelp, or(DRUM, and(ON, '!@drum', hand)))])),
    },
    effects: [
      { id: 'home_show', kind: 'side', doc: 'HOME held: the armed instrument in the header, the grid still visible' },
      { id: 'step_toggle', kind: 'job', doc: 'a step switched on or off' }, { id: 'hand_drop', kind: 'side' },
      { id: 'hand_note', kind: 'job', doc: "the roll's step in hand: a key's pitch added to it or deleted" },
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
      // (SEQ + black chooses the band's pattern. SAVE + black copies this part without selecting the copy.)
      'keys.loop_key': 'pattern n',
      'keys.pattern_copy': 'pattern copy',
      // (PRESET: the next track, armed, a step held or in hand let go; one track: PATTERNS: HOLD SEQ)
      'knobs.level': [{ if: '@tracks', exit: 'track' }],
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'STEPS' }, learn: { page: 'STEPS', learn: 'knob' } },
    leave: { step: 'none', clear: 'idle', lpg: 'off', rowkey: 'none', homeView: 'off' },
    // (the hand is the one step held with no key down)
    quiet: and('clear:idle', 'homeView:off', `step:none|${hands.join('|')}`),
    conds: ['drum', 'tracks', 'move1', 'move2', 'litPitch', 'movePitch', 'copyOpen', 'past16', 'doubles', 'store'],
  };
}
