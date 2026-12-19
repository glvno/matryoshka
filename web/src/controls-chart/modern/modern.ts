// SPDX-License-Identifier: GPL-3.0-only
// MODERN's charts by name, and what each says the firmware shows (agree.ts AgreeSpec).
// - S1, S2: a slice alone (its pages; every way off them an exit), with every button, two white keys and a black one,
//   SELECT, ALGO, K2 (K1..K4 act alike: K2 stands for them) and PRESET; S1+S2: both, joined at their exits.
// - mini: S1 + S2 with the spike's controls (the rebuild's step 2: the translated rows where the hand-written chart was).
// A slice's agreement runs start from its fixtures (statechart_agree.c FIXTURES): S1 on the drum grid and the roll,
// stopped and running, and under the quick start; S2 the same on TRACKS.
import type { AgreeSpec, Obs } from '../agree.ts';
import { BUTTON_ID, type Button } from '../../controls.ts';
import type { Cfg, Chart, Compiled } from '../format.ts';
import type { Alphabet } from './common.ts';
import { compose, type Slice } from './compose.ts';
import { steps } from './slices/steps.ts';
import { tracks } from './slices/tracks.ts';

export const KEYS3: Alphabet['keys'] = [{ id: 'W1', keyClass: 'white' }, { id: 'W2', keyClass: 'white' }, { id: 'B1', keyClass: 'black' }];
export const MINI_ALPHABET: Alphabet = { buttons: ['SEQ', 'REC', 'SEL', 'HOME', 'ENV', 'OCT-', 'OCT+'], keys: KEYS3, knobs: ['K2', 'PRESET'] };
export const FULL_ALPHABET: Alphabet = {
  buttons: ['OCT-', 'OCT+', 'FX', 'SEL', 'ENV', 'LFO', 'EDIT', 'GLO', 'HOME', 'SAVE', 'ARP', 'SEQ', 'PLAY', 'REC'],
  keys: KEYS3,
  knobs: ['SELECT', 'ALGO', 'K2', 'PRESET'],
};

const chart = (id: string, doc: string, a: Alphabet, slices: (a: Alphabet) => Slice[], partial = false): Chart =>
  compose({ id, doc, alphabet: a, slices: slices(a), maxHeld: 3, homeExit: 'S3:home', partial });

/** (partial: what the buttons it lacks reach, it cannot; the group charts answer for reach, `S1+S2/*`) */
export const MINI = chart('mini', "MODERN's S1 STEPS and S2 TRACKS with the spike's controls", MINI_ALPHABET, (a) => [steps(a), tracks(a)], true);

/** the buttons every chart has (the spike's), and the groups the others come in: a chart with all fourteen is too big to
 *  prove (S1 at 2 held: over 3 million configurations), so each group is proved with the core, every pair and triple
 *  of the core and the group held (D-1964, proof (b)). Buttons that one rule depends on together are in one group, as
 *  the independence check (independence.ts, independence.test.ts) requires; the others never meet in a rule:
 *  - layers: the lowest layer held is the one HOME locks; ALGO turns GLO's and EDIT's layer page;
 *  - keys: a drum grid's step key with SAVE (a copy), LFO (a tie), FX (an accent) held, and ARP's fill playing;
 *  - verbs: PLAY's locked layer tapped closed keeps the keys' page while SAVE, another verb, is held */
export const CORE = ['SEQ', 'REC', 'SEL', 'HOME', 'ENV', 'OCT-', 'OCT+'];
export const GROUPS: Record<string, string[]> = {
  '': [], play: ['PLAY', 'ARP'], tempo: ['GLO', 'PLAY'], layers: ['FX', 'EDIT', 'GLO', 'SAVE'], keys: ['FX', 'LFO', 'SAVE', 'ARP', 'PLAY'], verbs: ['SAVE', 'PLAY'],
};
const alphabetOf = (g: string): Alphabet => ({ ...FULL_ALPHABET, buttons: FULL_ALPHABET.buttons.filter((b) => CORE.includes(b) || GROUPS[g].includes(b)) });
const SLICES: Record<string, (a: Alphabet) => Slice> = { S1: steps, S2: tracks };

/** the charts by name: 'S1', 'S1/play' .. (a slice alone with a group), 'S1+S2', 'S1+S2/glo' .. (joined) */
export const CHARTS: Record<string, Chart> = { mini: MINI };
for (const g of Object.keys(GROUPS)) {
  const suffix = g ? `/${g}` : '';
  for (const [id, sl] of Object.entries(SLICES)) CHARTS[id + suffix] = chart(id + suffix, `MODERN ${id} alone, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g), (a) => [sl(a)], true);
  CHARTS['S1+S2' + suffix] = chart('S1+S2' + suffix, `MODERN S1 and S2 joined, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g), (a) => [steps(a), tracks(a)]);
}

/** a chart with all fourteen buttons, too big to explore: the independence check reads its rules (independence.ts) */
export const allButtons = (id: 'S1' | 'S2' | 'S1+S2'): Chart =>
  chart(`${id}/all`, `MODERN ${id}, every button`, FULL_ALPHABET, (a) => id === 'S1+S2' ? [steps(a), tracks(a)] : [SLICES[id](a)], id !== 'S1+S2');

const stateOf = (k: Compiled, c: Cfg, r: string): string => { const i = k.regions.findIndex((x) => x.id === r); return i < 0 ? '' : k.regions[i].states[c[i]]; };

/** a chart of MODERN's slices against the firmware from one fixture: its data (the patch edited, its keys' drum map in
 *  two banks, a drum grid or not), where it starts (the transport running, the quick start); ASK TO SAVE on, as the
 *  firmware has it. The fixture's patch buttons (FX LFO EDIT ARP) must be Gates or unassigned with no job: their other
 *  kinds (a Page list, a Toggle, FX's effects) are S3's */
export function modernAgree(fixture: string, env: Record<string, boolean>, start: Record<string, string> = {}): AgreeSpec {
  return {
    fixture,
    env: { edited: true, octBanks: true, ...env },
    start,
    settings: { askToSave: true },
    facts: { 'kind.FX': [0, 1], 'kind.LFO': [0, 1], 'kind.EDIT': [0, 1], 'kind.ARP': [0, 1], 'job.FX': [0], 'job.LFO': [0], 'job.EDIT': [0], 'job.ARP': [0], fxTakes: [0],
      tracks: [env.tracks ? 1 : 0] },
    expect(k, c) {
      const st = (r: string) => stateOf(k, c, r);
      const up = (b: string) => (st(b).endsWith('used') ? 1 : 0);
      const o: Partial<Obs> = {
        page: ({ DEVICE: 0, STEPS: 1, TRACKS: 2, SONG: 3, MENU: 4 } as Record<string, number>)[st('page')],
        help: ({ closed: 0, sheet: 1, ask: 2, quick: 3 } as Record<string, number>)[st('help')],
        sr: 0, take: 0,
        step: ({ none: 0, 'held.W1': 1, 'held.W1.used': 2, 'held.W2': 3, 'held.W2.used': 4, 'hand.W1': 5, 'hand.W2': 6 } as Record<string, number>)[st('step') || 'none'],
        clear: st('clear') === 'asking' ? 1 : 0,
        ring: st('ring').startsWith('arming') ? 1 : st('ring').startsWith('asking') ? 2 : 0,
        lockBtn: st('lock') === 'none' ? 15 : BUTTON_ID[st('lock') as Button],
        verb: Number(st('verb').slice(1)),
        envUsed: up('ENV'),
      };
      if (st('SEQ').startsWith('down')) o.seqUsed = up('SEQ');
      if (st('REC').startsWith('down')) o.recUsed = up('REC');
      if (st('HOME').startsWith('down')) o.homeTurned = up('HOME');
      if (st('transport')) o.run = st('transport') === 'running' ? 1 : 0;
      if (st('PLAY').startsWith('down')) o.playUsed = up('PLAY');
      if (st('SAVE')) o.saveUsed = up('SAVE');
      if (st('GLO')) o.gloUsed = up('GLO');
      // (a latched fill ends with the running pattern's pass: when, the chart does not say)
      if (st('fill') && !(st('fill') === 'latched' && st('transport') === 'running')) o.fill = ({ off: 0, tap: 1, hold: 1, latched: 2 } as Record<string, number>)[st('fill')];
      if (st('glo')) o.glo = ({ idle: 0, down: 1, ripe: 1, spent: 3 } as Record<string, number>)[st('glo')];
      if (st('layPg')) o.layPg = st('layPg') === 'p1' ? 1 : 0;
      return o;
    },
    also(k, c, got) {
      const m = stateOf(k, c, 'OCT-'), p = stateOf(k, c, 'OCT+');
      const ok = (!m.startsWith('down') || (got.octUsed & 1) === (m === 'down.used' ? 1 : 0))
        && (!p.startsWith('down') || ((got.octUsed >> 1) & 1) === (p === 'down.used' ? 1 : 0));
      return ok ? null : `octUsed ${got.octUsed} for OCT-=${m} OCT+=${p}`;
    },
    cats: [
      { name: 'pattern', changed: (a, b) => a.notes !== b.notes || a.notesHash !== b.notesHash, must: ['step_toggle', 'step_accent', 'clear_pattern', 'ring_clear', 'hand_note'],
        may: ['step_tie', 'knobs.held_knobs', 'knobs.edit_knobs', 'knobs.row', 'edges.micro', 'edges.ratchet_btn', 'edges.undo_only', 'edges.redo', 'knobs.lock', 'knobs.lock_dev', 'knobs.lock_page',
          'keys.copy_key'] },
      { name: 'locks', changed: (a, b) => a.locks !== b.locks, must: ['clear_locks'],
        may: ['knobs.lock', 'knobs.held_knobs', 'edges.undo_only', 'edges.redo', 'keys.copy_key'] },
      { name: 'mutes', changed: (a, b) => a.mutes !== b.mutes, must: ['keys.mute'], may: ['keys.solo'] },
      { name: 'octave', changed: (a, b) => a.octave !== b.octave, must: [], may: ['edges.octave'] },
      { name: 'drum bank', changed: (a, b) => a.bank !== b.bank, must: [], may: ['edges.drum_bank', 'knobs.row'] },
      { name: 'arms', changed: (a, b) => a.arms !== b.arms, must: ['keys.arm_ring'], may: ['ring_clear', 'edges.seq_set', 'edges.tracks_jump', 'edges.home', 'knobs.track_pick'] },
      { name: 'parameters', changed: (a, b) => a.params !== b.params, must: [],
        may: ['knobs.track_knobs', 'knobs.page_rows', 'knobs.held_knobs', 'knobs.layer_knobs', 'knobs.edit_knobs', 'knobs.lock', 'edges.row_offset', 'edges.micro'] },
      { name: 'notes out', changed: (_a, b) => b.notesOut > 0, must: [], may: ['note', 'row_pick', 'play_toggle', 'edges.play', 'hand_note'] },
    ],
    exits: {
      'S5:record': (_a, b) => b.sr > 0,
      'S5:at': (_a, b) => b.sr > 0,
      'S6:take': (a, b) => b.take === 1 || (b.run === 1 && a.run === 0),
      'S4:page': (_a, b) => b.page === 3,
      'S3:home': (_a, b) => b.page === 0,
      'S2:page': (_a, b) => b.page === 2,
      'S2:fromSteps': (_a, b) => b.page === 2,
      'S1:page': (_a, b) => b.page === 1,
      'S7:menu': (_a, b) => b.page === 4,
      'new patch': (a, b) => a.preset !== b.preset,
      pattern: (a, b) => a.pattern !== b.pattern,
      track: (a, b) => a.track !== b.track,
      // (PLAY + black key n on STEPS or TRACKS: pattern n of the keys' page, the one already picked too; the page stays)
      'pattern n': (a, b) => b.pattern === 8 * a.verb && b.page === a.page,
      'S8:palette': (_a, b) => b.palette === 1,
    },
    // (a verb's keys turned to their next page act on thing 8 x page + n, which this fixture may not have)
    loose: (k, c) => stateOf(k, c, 'verb') !== 'p0' ? ['keys.mute', 'keys.arm_ring', 'ring_clear'] : [],
  };
}
export const MINI_AGREE = modernAgree('steps-drum', { drum: true });

/** the fixtures (statechart_agree.c FIXTURES): their data, where they start */
export const FIXTURES: Record<string, { env: Record<string, boolean>; start?: Record<string, string> }> = {
  // (tracks: more than one Steps track, so PRESET on STEPS shows another, D-1997: the 808 Kit, the drum grid's and TRACKS'
  // patch, has one; <7PH, the roll's, two)
  'steps-drum': { env: { drum: true, tracks: false } },
  'steps-drum-run': { env: { drum: true, tracks: false }, start: { transport: 'running' } },
  'steps-drum-quick': { env: { drum: true, tracks: false }, start: { help: 'quick' } },
  'steps-roll': { env: { drum: false, tracks: true } },
  'steps-roll-run': { env: { drum: false, tracks: true }, start: { transport: 'running' } },
  // (TRACKS by ENV on STEPS, controls_test.h ct_enter: STEPS its step back, D-1981)
  tracks: { env: { drum: true, tracks: false }, start: { page: 'TRACKS', back: 'steps' } },
  'tracks-run': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', transport: 'running', back: 'steps' } },
  'tracks-quick': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', help: 'quick', back: 'steps' } },
};
/** each chart's agreement runs: the fixtures it is driven from (the first is the default) */
export const RUNS: Record<string, string[]> = { mini: ['steps-drum'] };
for (const g of Object.keys(GROUPS)) {
  const sx = g ? `/${g}` : '';
  const run = GROUPS[g].includes('PLAY');
  RUNS['S1' + sx] = ['steps-drum', 'steps-roll', ...(g === '' ? ['steps-drum-quick'] : []), ...(run ? ['steps-drum-run', 'steps-roll-run'] : [])];
  RUNS['S2' + sx] = ['tracks', ...(g === '' ? ['tracks-quick'] : []), ...(run ? ['tracks-run'] : [])];
  RUNS['S1+S2' + sx] = ['steps-drum', 'tracks'];
}
export const specOf = (fixture: string): AgreeSpec => modernAgree(fixture, FIXTURES[fixture].env, FIXTURES[fixture].start);
