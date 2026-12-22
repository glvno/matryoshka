// SPDX-License-Identifier: GPL-3.0-only
// S5 STEP RECORD (seq_ui.c sr_*, D-804..D-808): STEPS with REC's step record on, on the drum grid or the roll. The keys
// play into a chord on the cursor's step; the last one let go writes it and moves the cursor on (sr_key). Its rows do the
// rest: tap LFO for a rest, press LFO after a chord to tie it. LFO first on the roll toggles individual pitches.
// ALGO moves the cursor or ties (sr_knob), SEL or REC + white places the cursor (sr_jump). REC + black only arms.
// On the roll K1..K4 and FX edit the whole step, or just one held lit pitch. A used hold never writes on release. REC
// tapped or HOME ends it (the page stays); PLAY from a stop is a live take (seq_take: sr_on 2 and the transport running).
// What the slice holds: each key's part (in the chord, or sounding as a note: pressed under a card, panel_key), and
// whether step record began stopped (sr_on 2) or running (sr_on 1: REC + a white key with the transport running, which
// a stop leaves so). A start of the transport by PLAY makes either a take.
// A drum grid's white key plays a row only where its map repeats its rows (@repeat), else it is silent and joins nothing
// (D-805). A tie that brings a held note round onto its own step (a drone, D-819) needs the pattern's length in LFO
// presses: the chart's chord stays held.
import { and, not, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function steprec(a: Alphabet): Slice {
  const ON: Guard = 'page:STEPREC', noHelp: Guard = 'help:closed';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const keys = a.keys.map((k) => k.id);
  const kr = (id: string) => `sr${id}`;
  /** the key has a pitch here: the roll every key, a drum grid its black keys' rows (and its white keys where the map
   *  repeats its rows) */
  const pitch = (k: { id: string; keyClass: string }): Guard => k.keyClass === 'black' ? ON : or('!@drum', '@repeat');
  const chord = or(...keys.map((k) => `${kr(k)}:chord`));
  const one = and('@litPitch', or(...keys.map((k) => and(...keys.map((q) => `${q === k ? '' : '!'}${kr(q)}:chord`)))));
  // SR_USED belongs to the entire hold, even if another key joins or the key used is released first.
  // Once a pitch edit takes the hold, tying from the entry snapshot would wipe that edit.
  const use = (on: string): Transition[] => {
    const edit = and('!@drum', or(...['knobs.held_knobs', 'knobs.sr_step', 'edges.ratchet_btn'].map((job) => fires(job, on))));
    return [
      { on, from: ['entry', 'used'], if: and(chord, edit), to: 'edit' },
      { on, from: ['entry'], if: and(chord, not(edit)), to: 'used' },
    ];
  };
  const HOLD: Region = {
    id: 'srhold', owner: 'S5', states: ['entry', 'used', 'edit'], initial: 'entry',
    on: [
      ...a.knobs.filter((n) => /^K[1-4]$/.test(n)).flatMap((n) => use(`turn ${n}`)),
      ...['ARP', 'FX', 'OCT-', 'OCT+'].filter(has).flatMap((b) => use(`press ${b}`)),
      // FX pressed after the pitch takes the hold immediately. Only its unused release edits the pitch.
      ...(has('FX') ? [{ on: 'release FX', from: ['used'], if: and('!@drum', fires('edges.ratchet_btn', 'release FX')), to: 'edit' }] : []),
      { on: 'always', from: ['used', 'edit'], if: not(chord), to: 'entry' },
    ],
  };
  const keyRegions: Region[] = a.keys.map((k): Region => {
    const others = keys.filter((x) => x !== k.id).map((x) => `${kr(x)}:chord`);
    const join = and(ON, noHelp, `!#taken@down ${k.id}`, pitch(k));
    return {
      id: kr(k.id), owner: 'S5', states: ['none', 'chord', 'sound'], initial: 'none',
      on: [
        { on: `down ${k.id}`, from: ['none'], if: join, to: 'chord', do: ['sr_chord'] },
        { on: `down ${k.id}`, from: ['none'], if: and(ON, '!help:closed', `!#taken@down ${k.id}`), to: 'sound' },
        { on: `up ${k.id}`, from: ['chord'], if: or('!srhold:entry', ...others), to: 'none' },
        { on: `up ${k.id}`, from: ['chord'], if: and('srhold:entry', ...others.map((o) => `!${o}`)), to: 'none', do: ['sr_write'] },
        { on: `up ${k.id}`, from: ['sound'], to: 'none' },
      ],
    };
  });

  /** Step record began stopped (sr_on 2) or running (sr_on 1). Moving the cursor never restarts it.
   *  Any start of the transport by PLAY makes it a take (play_toggle). */
  const SRUN: Region = {
    id: 'srun', owner: 'S5', states: ['stopped', 'running'], initial: 'stopped',
    on: [
      // (PLAY under a card from a stop: the transport starts, a take)
      ...(has('PLAY') ? [{ on: 'release PLAY', if: and(ON, 'transport:stopped', '!help:closed', 'PLAY:down', '!lock:PLAY'), exit: { slice: 'S6', entry: 'steps' } }] : []),
    ],
  };

  /** SEQ + REC twice clears the pattern, as on STEPS (seq_clear_press: CLEAR name? REC AGAIN, 3 s); another button the
   *  layout has not eaten, SEQ let go, a key, a knob cancels */
  // (on step record's page only: STEPS has its own question, S1's `clear`)
  const clear = and(ON, fires('edges.clear', 'press REC'));
  const CLEAR: Region = {
    id: 'srclear', owner: 'S5', states: ['idle', 'asking'], initial: 'idle',
    timers: [{ id: 'srclear3s', ms: 3000, states: ['asking'] }],
    on: has('REC') ? [
      { on: 'press REC', from: ['idle'], if: clear, to: 'asking', do: ['sr_ask_clear'] },
      { on: 'press REC', from: ['asking'], if: clear, to: 'idle', do: ['sr_clear_pattern'] },
      ...a.buttons.filter((b) => b !== 'REC').map((b): Transition => ({ on: `press ${b}`, from: ['asking'], if: `#reaches:edges.clear_cancel@press ${b}`, to: 'idle', do: ['sr_clear_cancel'], group: 'srclear.cancel' })),
      ...(has('SEQ') ? [{ on: 'release SEQ', from: ['asking'], if: '#reaches:edges.clear_cancel@release SEQ', to: 'idle', do: ['sr_clear_cancel'] }] : []),
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: ['asking'], to: 'idle', do: ['sr_clear_cancel'] })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: ['asking'], if: 'help:closed|quick', to: 'idle', do: ['sr_clear_cancel'] })),
      { on: 'after srclear3s', from: ['asking'], to: 'idle' },
    ] : [],
  };

  return {
    id: 'S5',
    doc: 'STEP RECORD: the chord on the cursor\'s step, written as its last key is let go; stopped or running',
    pages: [{ state: 'STEPREC', cls: 'seq', menu: 'fromSteps' }],
    regions: [SRUN, CLEAR, HOLD, ...keyRegions],
    defs: {
      'cond.sr': ON, 'cond.sr_roll': and(ON, '!@drum'), 'cond.sr_mapless': and(ON, '!@drum'), 'cond.step_on': ON, 'cond.module': ON,
      'cond.drum': and(ON, '@drum'), 'cond.roll': and(ON, '!@drum'), 'cond.undo': ON,
      'cond.sr_chord': and(ON, chord, '#sem.lfoTie'),
      'sem.srChord': and(ON, chord),
      'sem.invalidPitch': and(ON, '!@drum', chord, not(one)),
      'sem.srEditing': 'srhold:edit',
      'sem.clearAsking': 'srclear:asking',
      // (the keys play into the chord, not notes)
      ...Object.fromEntries(keys.map((k) => [`slice.keys@down ${k}`, and(ON, noHelp)])),
      // the held layers in step record (controls.h HL_START for STEP RECORD)
      ...Object.fromEntries(['SEQ', 'ENV', 'SEL', 'REC', 'SAVE', 'EDIT', 'LFO', 'PLAY'].map((b) => [`hasLayer:${b}`, ON])),
    },
    effects: [
      { id: 'sr_ask_clear', kind: 'side', doc: 'CLEAR P01? REC AGAIN (3 s), beside the track' },
      { id: 'sr_clear_pattern', kind: 'side', destructive: { confirm: 'srclear:asking' }, doc: "the shown track's pattern cleared" },
      { id: 'sr_clear_cancel', kind: 'side', doc: 'the question goes, no message' },
      { id: 'sr_chord', kind: 'side', doc: "a key joins the chord on the cursor's step (and sounds)" },
      { id: 'sr_write', kind: 'job', doc: "the chord's last key let go: the chord written, the cursor on one" },
    ],
    exits: {
      'edges.step_record': { slice: 'S1', entry: 'page' },
      'edges.sr_stop': { slice: 'S1', entry: 'page' },
      // (EDIT + OCT-: undo ends step record first, seq_undo_press; EDIT + OCT+ finds nothing to redo, the run's undo
      // begun with it: it stays)
      'edges.undo_only': { slice: 'S1', entry: 'page' },
      'edges.seq_set': { slice: 'S4', entry: 'page' },
      'edges.tracks_jump': { slice: 'S2', entry: 'fromSteps' },
      'edges.play': [{ if: 'transport:stopped', exit: { slice: 'S6', entry: 'steps' } }],
      'knobs.level': [{ if: '@tracks', exit: 'track' }],
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: {
      record: { page: 'STEPREC', srun: 'stopped', ...Object.fromEntries(keys.map((k) => [kr(k), 'none'])) },
      at: { page: 'STEPREC', srun: 'stopped', ...Object.fromEntries(keys.map((k) => [kr(k), 'none'])) },
      atRun: { page: 'STEPREC', srun: 'running', ...Object.fromEntries(keys.map((k) => [kr(k), 'none'])) },
    },
    leave: { srun: 'stopped', srclear: 'idle', srhold: 'entry', ...Object.fromEntries(keys.map((k) => [kr(k), 'none'])) },
    quiet: and('srclear:idle', 'srhold:entry', ...keys.map((k) => `${kr(k)}:none`)),
    conds: ['drum', 'repeat', 'tracks', 'litPitch'],
    starts: [{ page: 'STEPREC', srun: 'running', transport: 'running' }],
    // (HOME ends step record: STEPS, whose HOME goes on home)
    homeVia: ['S1:page'],
  };
}
