// SPDX-License-Identifier: GPL-3.0-only
// MODERN's charts by name, and what each says the firmware shows (agree.ts AgreeSpec). `mini`: S1 STEPS and S2 TRACKS
// with the spike's controls (SEQ REC SEL HOME ENV OCT- OCT+, two white keys, a black key, K2 and PRESET): the rebuild's
// step 2, the translated rows against the firmware where the spike's hand-written chart was.
import type { AgreeSpec, Obs } from '../agree.ts';
import type { Cfg, Chart, Compiled } from '../format.ts';
import type { Alphabet } from './common.ts';
import { compose } from './compose.ts';
import { steps } from './slices/steps.ts';
import { tracks } from './slices/tracks.ts';

export const MINI_ALPHABET: Alphabet = {
  buttons: ['SEQ', 'REC', 'SEL', 'HOME', 'ENV', 'OCT-', 'OCT+'],
  keys: [{ id: 'W1', keyClass: 'white' }, { id: 'W2', keyClass: 'white' }, { id: 'B1', keyClass: 'black' }],
  knobs: ['K2', 'PRESET'],
};

export const MINI: Chart = compose({
  id: 'mini',
  doc: "MODERN's S1 STEPS and S2 TRACKS with the spike's controls",
  alphabet: MINI_ALPHABET,
  slices: [steps(MINI_ALPHABET), tracks(MINI_ALPHABET)],
  maxHeld: 3,
  homeExit: 'S3:home',
});

const stateOf = (k: Compiled, c: Cfg, r: string): string => { const i = k.regions.findIndex((x) => x.id === r); return i < 0 ? '' : k.regions[i].states[c[i]]; };

/** a chart of MODERN's slices against the firmware: the fixture (a drum grid on STEPS: steps-drum), edited, its keys'
 *  drum map in two banks; ASK TO SAVE on, as the firmware has it */
export function modernAgree(fixture: string, env: Record<string, boolean>): AgreeSpec {
  return {
    fixture,
    env: { edited: true, octBanks: true, ...env },
    settings: { askToSave: true },
    expect(k, c) {
      const st = (r: string) => stateOf(k, c, r);
      const o: Partial<Obs> = {
        page: ({ DEVICE: 0, STEPS: 1, TRACKS: 2, SONG: 3 } as Record<string, number>)[st('page')],
        help: ({ closed: 0, sheet: 1, ask: 2 } as Record<string, number>)[st('help')],
        sr: 0, take: 0,
        step: ({ none: 0, 'held.W1': 1, 'held.W1.used': 2, 'held.W2': 3, 'held.W2.used': 4, 'hand.W1': 5, 'hand.W2': 6 } as Record<string, number>)[st('step')],
        clear: st('clear') === 'asking' ? 1 : 0,
        ring: st('ring').startsWith('arming') ? 1 : st('ring').startsWith('asking') ? 2 : 0,
        lock: ({ none: 0, SEQ: 1, ENV: 2, REC: 3, SEL: 4 } as Record<string, number>)[st('lock')],
        verb: Number(st('verb').slice(1)),
        envUsed: st('ENV').endsWith('used') ? 1 : 0,
      };
      if (st('SEQ').startsWith('down')) o.seqUsed = st('SEQ') === 'down.used' ? 1 : 0;
      if (st('REC').startsWith('down')) o.recUsed = st('REC') === 'down.used' ? 1 : 0;
      if (st('HOME').startsWith('down')) o.homeTurned = st('HOME') === 'down.used' ? 1 : 0;
      return o;
    },
    also(k, c, got) {
      const m = stateOf(k, c, 'OCT-'), p = stateOf(k, c, 'OCT+');
      const ok = (!m.startsWith('down') || (got.octUsed & 1) === (m === 'down.used' ? 1 : 0))
        && (!p.startsWith('down') || ((got.octUsed >> 1) & 1) === (p === 'down.used' ? 1 : 0));
      return ok ? null : `octUsed ${got.octUsed} for OCT-=${m} OCT+=${p}`;
    },
    cats: [
      { name: 'pattern', changed: (a, b) => a.notes !== b.notes || a.notesHash !== b.notesHash, must: ['step_toggle', 'clear_pattern', 'ring_clear'], may: ['knobs.held_knobs', 'edges.micro', 'edges.undo_only', 'edges.redo'] },
      { name: 'locks', changed: (a, b) => a.locks !== b.locks, must: ['clear_locks'], may: ['edges.undo_only', 'edges.redo'] },
      { name: 'mutes', changed: (a, b) => a.mutes !== b.mutes, must: ['keys.mute'], may: ['keys.solo'] },
      { name: 'octave', changed: (a, b) => a.octave !== b.octave, must: [], may: ['edges.octave'] },
      { name: 'drum bank', changed: (a, b) => a.bank !== b.bank, must: [], may: ['edges.drum_bank'] },
      { name: 'arms', changed: (a, b) => a.arms !== b.arms, must: ['keys.arm_ring'], may: ['ring_clear', 'edges.seq_set', 'edges.home'] },
      { name: 'parameters', changed: (a, b) => a.params !== b.params, must: [], may: ['knobs.track_knobs', 'knobs.page_rows', 'knobs.held_knobs', 'edges.row_offset', 'edges.micro'] },
      { name: 'notes out', changed: (_a, b) => b.notesOut > 0, must: [], may: ['note', 'row_pick'] },
    ],
    exits: {
      'S5:record': (_a, b) => b.sr > 0,
      'S5:at': (_a, b) => b.sr > 0,
      'S6:take': (_a, b) => b.take === 1,
      'S4:jump': (_a, b) => b.page === 3,
      'S3:home': (_a, b) => b.page === 0,
      'new patch': (a, b) => a.preset !== b.preset,
      pattern: (a, b) => a.pattern !== b.pattern,
      'S8:palette': (_a, b) => b.palette === 1,
    },
    // (a verb's keys turned to their next page act on thing 8 x page + n, which this fixture may not have)
    loose: (k, c) => stateOf(k, c, 'verb') !== 'p0' ? ['keys.mute', 'keys.arm_ring', 'ring_clear'] : [],
  };
}
export const MINI_AGREE = modernAgree('steps-drum', { drum: true });
