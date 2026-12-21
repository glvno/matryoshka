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
import type { JoinPart } from '../join.ts';
import { cards, palette } from './slices/cards.ts';
import { device } from './slices/device.ts';
import { ARMS, menu, MENU_PAGES } from './slices/menu.ts';
import { song } from './slices/song.ts';
import { steprec } from './slices/steprec.ts';
import { take } from './slices/take.ts';
import { steps } from './slices/steps.ts';
import { tracks } from './slices/tracks.ts';

export const KEYS3: Alphabet['keys'] = [{ id: 'W1', keyClass: 'white' }, { id: 'W2', keyClass: 'white' }, { id: 'B1', keyClass: 'black' }];
export const MINI_ALPHABET: Alphabet = { buttons: ['SEQ', 'REC', 'SEL', 'HOME', 'ENV', 'OCT-', 'OCT+'], keys: KEYS3, knobs: ['K2', 'PRESET'] };
export const FULL_ALPHABET: Alphabet = {
  buttons: ['OCT-', 'OCT+', 'FX', 'SEL', 'ENV', 'LFO', 'EDIT', 'GLO', 'HOME', 'SAVE', 'ARP', 'SEQ', 'PLAY', 'REC'],
  keys: KEYS3,
  knobs: ['SELECT', 'ALGO', 'K2', 'PRESET'],
};

const chart = (id: string, doc: string, a: Alphabet, slices: (a: Alphabet) => Slice[], partial = false, learn = false): Chart =>
  compose({ id, doc, alphabet: a, slices: slices(a), maxHeld: 3, homeExit: 'S3:home', partial, learn });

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
const alphabetOf = (g: string, slice = ''): Alphabet => ({ ...FULL_ALPHABET, buttons: FULL_ALPHABET.buttons.filter((b) => CORE.includes(b) || GROUPS[g].includes(b)),
  knobs: SLICE_KNOBS[slice]?.(g) ?? (g === 'tempo' ? TEMPO_KNOBS : FULL_ALPHABET.knobs) });
/** K4 is not K2 with GLO held on GLO's second four: there it is ONCE (play once, or a stop). The `tempo` charts (GLO with
 *  PLAY) have it; elsewhere K2 stands for K1..K4 */
const TEMPO_KNOBS = ['SELECT', 'ALGO', 'K2', 'K4', 'PRESET'];
const SLICES: Record<string, (a: Alphabet) => Slice> = { S1: steps, S2: tracks, S3: device, S4: song, S5: steprec, S7: menu, S8: cards };
/** a slice whose knobs K1..K4 differ, by button group: its charts have them all but one that acts as another (SONG: K1
 *  moves the entry, K2 SHIFT stands for K3 TIMES, K4 does nothing but GLO's ONCE on GLO's second four) */
const SLICE_KNOBS: Record<string, (g: string) => string[]> = {
  // (STEPS: K1 moves a step held or in hand, sets its micro timing with OCT- held (D-2021), is EDIT's SHIFT and LOAD and
  // the track's LEN; K4 is EDIT's SIZE, which lets go of the step held, and ONCE on GLO's second four: the charts with EDIT
  // or GLO have it. Elsewhere K4 acts as K2 does, as K3 does: the step's chance, the track's GATE, a lock)
  S1: (g) => ['SELECT', 'ALGO', 'K1', 'K2', ...(g === 'tempo' || g === 'layers' ? ['K4'] : []), 'PRESET'],
  S4: () => ['SELECT', 'ALGO', 'K1', 'K2', 'K4', 'PRESET'],
  // (step record: K1 with OCT- held the micro timing on the roll (D-2010), else nothing, as K4 does; K2 stands for K3,
  // the cursor step's velocity and length on the roll)
  S5: (g) => ['SELECT', 'ALGO', 'K1', 'K2', ...(g === 'tempo' ? ['K4'] : []), 'PRESET'],
  // (the menu: each knob's row differs by page, K1 K2 K4 arm a row that takes a hold, K3 LEARN)
  S7: () => ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'],
};

/** the slices joined for a mode with no page of its own (S6's take) and its way in from step record */
const JOINS: Record<string, ((a: Alphabet) => Slice)[]> = { 'S1+S6': [steps, take], 'S2+S6': [tracks, take], 'S3+S6': [device, take], 'S1+S5+S6': [steps, steprec, take] };
/** the charts by name: 'S1', 'S1/play' .. (a slice alone with a group), 'S1+S2', 'S1+S2/glo' .. (joined) */
export const CHARTS: Record<string, Chart> = { mini: MINI };
for (const g of Object.keys(GROUPS)) {
  const suffix = g ? `/${g}` : '';
  for (const [id, sl] of Object.entries(SLICES)) CHARTS[id + suffix] = chart(id + suffix, `MODERN ${id} alone, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g, id), (a) => [sl(a)], true);
  // (a join's knobs are the plain ones, K2 standing for K1..K4: S5's K1 is proved by S5's own charts)
  for (const [id, sl] of Object.entries(JOINS)) CHARTS[id + suffix] = chart(id + suffix, `MODERN ${id.split('+').join(', ')} joined, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g), (a) => sl.map((f) => f(a)), true);
  // (partial: SONG, S4, enters TRACKS too, with back:song; the join check, join.ts, answers for all of MODERN)
  CHARTS['S1+S2' + suffix] = chart('S1+S2' + suffix, `MODERN S1 and S2 joined, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g),
    (a) => [steps(a), tracks(a)], true);
}

/** the join check's charts for button group g (join.ts): each slice alone, with the palette key's region over its pages
 *  (S8's own chart has it, on HOST and in sandbox mode), S6's take and the machine's learn mode, which outlives the page */
export const joinParts = (g: string): JoinPart[] => Object.entries(SLICES).map(([id, sl]) => {
  const a = alphabetOf(g, id), slice = sl(a);
  // (S6's take, a mode with no page of its own, crosses every page: each slice's chart has it)
  const overlays = (x: Alphabet) => (id === 'S8' ? [take(x)] : [palette(x), take(x)]);
  return { id, slice, chart: chart(`${id}${g ? '/' + g : ''}+palette`, `MODERN ${id} alone with the palette key, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`,
    a, () => [slice, ...overlays(a)], true, true), overlays: overlays(a) };
});

/** a chart with all fourteen buttons, too big to explore: the independence check reads its rules (independence.ts) */
export const allButtons = (id: string): Chart =>
  chart(`${id}/all`, `MODERN ${id}, every button`, { ...FULL_ALPHABET, knobs: SLICE_KNOBS[id]?.('') ?? FULL_ALPHABET.knobs },
    (a) => id === 'S1+S2' ? [steps(a), tracks(a)] : [SLICES[id](a)], id !== 'S1+S2');

const stateOf = (k: Compiled, c: Cfg, r: string): string => { const i = k.regions.findIndex((x) => x.id === r); return i < 0 ? '' : k.regions[i].states[c[i]]; };

/** a chart of MODERN's slices against the firmware from one fixture: its data (the patch edited, its keys' drum map in
 *  two banks, a drum grid or not), where it starts (the transport running, the quick start); ASK TO SAVE on, as the
 *  firmware has it. The fixture's patch buttons (FX LFO EDIT ARP) must be Gates or unassigned with no job: their other
 *  kinds (a Page list, a Toggle, FX's effects) are S3's */
export function modernAgree(fixture: string, env: Record<string, boolean>, start: Record<string, string> = {}): AgreeSpec {
  // (a Gate, or unassigned; on a device page a Toggle too: its press switches modules the chart does not watch)
  const dev = start.page === 'DEVICE' || start.page === 'HOST', gate = dev ? [0, 1, 2] : [0, 1], job = dev ? [0, 1] : [0];
  return {
    fixture,
    env: { edited: true, octBanks: true, steps: true, lfoPage: false, fxTakes: false, learnRow: true, rows9: true, ...env },
    start,
    settings: { askToSave: true },
    // (the patch buttons: Gates or unassigned with no job, but LFO a Page button with a list where @lfoPage, FX taking the
    // drawer where @fxTakes)
    facts: { 'kind.FX': env.fxTakes ? [0, 1, 2, 3] : gate, 'kind.LFO': env.lfoPage ? [3] : gate, 'kind.EDIT': gate, 'kind.ARP': gate,
      'job.FX': env.fxTakes ? [0, 1] : job, 'job.LFO': env.lfoPage ? [0, 1] : job, 'job.EDIT': job, 'job.ARP': job, fxTakes: [env.fxTakes ? 1 : 0],
      lfoList: [env.lfoPage ? 1 : 0], ...(start.page === 'STEPREC' ? { repeat: [env.repeat ? 1 : 0] } : {}), tracks: [env.tracks ? 1 : 0], steps: [env.steps === false ? 0 : 1] },
    expect(k, c) {
      const st = (r: string) => stateOf(k, c, r);
      const up = (b: string) => (st(b).endsWith('used') ? 1 : 0);
      const o: Partial<Obs> = {
        page: ({ DEVICE: 0, HOST: 0, SANDBOX: 0, STEPS: 1, STEPREC: 1, TRACKS: 2, SONG: 3, MENU: 4 } as Record<string, number>)[st('page')],
        help: ({ closed: 0, sheet: 1, ask: 2, quick: 3 } as Record<string, number>)[st('help')],
        sr: st('page') === 'STEPREC' ? (st('srun') === 'running' ? 1 : 2) : 0, take: st('take') === 'on' ? 1 : 0,
        step: ({ none: 0, 'held.W1': 1, 'held.W1.used': 2, 'held.W1.moved': 2, 'held.W2': 3, 'held.W2.used': 4, 'hand.W1': 5, 'hand.W2': 6, 'hand.off': 7 } as Record<string, number>)[st('step') || 'none'],
        clear: st('clear') === 'asking' || st('srclear') === 'asking' ? 1 : 0,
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
      // (a latched fill's pass never ends in the harness, which renders no audio: `after fillPass` is not tested)
      if (st('fill')) o.fill = ({ off: 0, tap: 1, hold: 1, latched: 2, 'latched.run': 2 } as Record<string, number>)[st('fill')];
      if (st('glo')) o.glo = ({ idle: 0, down: 1, ripe: 1, spent: 3 } as Record<string, number>)[st('glo')];
      if (st('layPg')) o.layPg = st('layPg') === 'p1' ? 1 : 0;
      // S3: a Page button's list (its peek shows the list too: LFO, panel button 3), learn mode
      if (st('list')) { o.list = st('list') === 'on' || st('pb') === 'peek' ? 4 : 0; o.peek = st('pb') === 'peek' ? 1 : 0; }
      if (st('erase')) o.erase = ({ W1: 1, W2: 2, B1: 3 } as Record<string, number>)[st('erase')] ?? 0;
      if (st('learn')) o.learn = ({ off: 0, knob: 1, midi: 2 } as Record<string, number>)[st('learn')];
      // S4: the entry held, in hand, touched last; the clear's question
      if (st('sheld')) {
        // (an entry K1 moved: the next place's, W2's after W1's)
        const hk = (x: string) => (x === 'W1.moved' ? 2 : x === 'W2.moved' ? 3 : x.startsWith('W1') ? 1 : x.startsWith('W2') ? 2 : x === 'beyond' ? 3 : x === 'pre' ? 4 : 0);
        o.sheld = hk(st('sheld'));
        if (o.sheld) o.sused = /\.(used|moved)$/.test(st('sheld')) ? 1 : 0;
        o.shand = hk(st('shand'));
        o.sdel = st('sdel') === 'asking' ? 1 : 0;
      }
      // S8: sandbox mode; the palette key (its 1 s timed: 1; saved, the key still down: 2)
      if (st('pal')) {
        o.sb = st('page') === 'SANDBOX' ? 1 : 0;
        const ps = st('pal');
        o.palette = (/^(timing|saved)\.[^u]/.test(ps) && !ps.startsWith('saved.up') ? 1 : 0) + (ps.startsWith('saved') ? 2 : 0);
      }
      // S7: the menu's page, the row armed (its MR_* row, 255 none)
      if (st('mpg')) o.mpg = MENU_PAGES.indexOf(st('mpg'));
      if (st('tarm')) o.armed = st('tarm') === 'off' ? 255 : 54;
      if (st('armed')) o.armed = st('armed') === 'off' ? 255 : ARMS.find((r) => st('armed').startsWith(r.id))!.row;
      return o;
    },
    also(k, c, got) {
      const sr = stateOf(k, c, 'srec');
      if (sr) {   // (S4: a take; the fixture's song as the data conditions say, until the first edit)
        if ((got.srec !== 0) !== (sr === 'rec')) return `take ${got.srec} for ${sr}`;
        const row = (p: number) => p !== 255 && p === got.srow;
        if (stateOf(k, c, 'edit') === 'no' && (!!env.w1 !== (got.se1 !== 255) || !!env.w2 !== (got.se2 !== 255) || !!env.w1Row !== row(got.se1)
          || !!env.w2Row !== row(got.se2) || !!env.more !== (got.slen > 4))) return `the song (${got.slen} entries, W1 ${got.se1}, W2 ${got.se2}, row ${got.srow}) is not the fixture's`;
      }
      const m = stateOf(k, c, 'OCT-'), p = stateOf(k, c, 'OCT+');
      const ok = (!m.startsWith('down') || (got.octUsed & 1) === (m === 'down.used' ? 1 : 0))
        && (!p.startsWith('down') || ((got.octUsed >> 1) & 1) === (p === 'down.used' ? 1 : 0));
      return ok ? null : `octUsed ${got.octUsed} for OCT-=${m} OCT+=${p}`;
    },
    cats: [
      // (notesHash takes the selected row's timing: a drum row's key picks another row, row_pick)
      { name: 'pattern', changed: (a, b) => a.notes !== b.notes || a.notesHash !== b.notesHash, must: ['step_toggle', 'step_accent', 'clear_pattern', 'sr_clear_pattern', 'ring_clear', 'hand_note', 'clear_all'],
        may: ['step_tie', 'row_pick', 'knobs.held_knobs', 'knobs.edit_knobs', 'knobs.row', 'edges.micro', 'edges.ratchet_btn', 'edges.undo_only', 'edges.redo', 'knobs.lock', 'knobs.lock_dev', 'knobs.lock_page',
          'keys.copy_key', 'knobs.device_preset', 'sr_write', 'edges.sr_lfo', 'knobs.sr_select', 'knobs.sr_step', 'keys.sr_note', 'sr_chord', 'keys.erase_key'],
        // (REC + a key in a take: its notes go as the playhead passes them, whatever happens meanwhile)
        mayIf: (k, c) => !['', 'none'].includes(stateOf(k, c, 'erase')) },
      // (the clear and TRACKS' hold ring take the pattern's P-locks too, D-2013: seq_clear_as)
      // (EDIT's SIZE doubles the pattern with its P-locks, LOAD loads another's)
      { name: 'locks', changed: (a, b) => a.locks !== b.locks, must: ['clear_locks'],
        may: ['clear_pattern', 'sr_clear_pattern', 'ring_clear', 'knobs.lock', 'knobs.held_knobs', 'edges.undo_only', 'edges.redo', 'keys.copy_key', 'knobs.device_preset',
          'sr_write', 'edges.sr_lfo', 'knobs.sr_select', 'clear_all', 'knobs.edit_knobs'] },
      { name: 'mutes', changed: (a, b) => a.mutes !== b.mutes, must: ['keys.mute'], may: ['keys.solo', 'knobs.device_preset'] },
      { name: 'octave', changed: (a, b) => a.octave !== b.octave, must: [], may: ['edges.octave'] },
      { name: 'drum bank', changed: (a, b) => a.bank !== b.bank, must: [], may: ['edges.drum_bank', 'knobs.row'] },
      { name: 'arms', changed: (a, b) => a.arms !== b.arms, must: ['keys.arm_ring'], may: ['ring_clear', 'edges.seq_set', 'edges.tracks_jump', 'edges.home', 'knobs.track_pick', 'keys.dev_key'] },
      { name: 'parameters', changed: (a, b) => a.params !== b.params, must: [],
        may: ['knobs.track_knobs', 'knobs.page_rows', 'knobs.held_knobs', 'knobs.layer_knobs', 'knobs.edit_knobs', 'knobs.lock', 'edges.row_offset', 'edges.micro',
          'knobs.device_preset', 'keys.dev_key'] },
      // (S8: a palette place saved)
      { name: 'palette saved', changed: (a, b) => a.palSaved !== b.palSaved, must: ['pal_save'], may: [] },
      // (the song shown: S4's edits)
      { name: 'song', changed: (a, b) => a.song !== b.song, must: ['song_switch'],
        may: ['song_clear', 'keys.copy_key', 'knobs.song_knobs', 'edges.song_take', 'clear_all'] },
      // (the device page in focus: S3's moves)
      { name: 'focus', changed: (a, b) => a.focus !== b.focus, must: [],
        may: ['knobs.device_focus', 'edges.home', 'list_open', 'list_step', 'list_peek', 'list_peek_end', 'knobs.list_page', 'fx_open', 'fx_back'] },
      // (S7: UPDATE MODE, FACTORY RESET, the pad map cleared)
      { name: 'wipe', changed: (a, b) => a.wipe !== b.wipe, must: ['menu_update', 'menu_reset', 'menu_pads'], may: ['knobs.page_rows'] },
      { name: 'notes out', changed: (_a, b) => b.notesOut > 0, must: [], may: ['note', 'row_pick', 'play_toggle', 'edges.play', 'hand_note', 'sr_chord', 'keys.sr_note'] },
    ],
    exits: {
      'S5:record': (_a, b) => b.sr > 0,
      'S5:at': (_a, b) => b.sr > 0,
      'S5:atRun': (_a, b) => b.sr === 1,
      'S6:take': (a, b) => b.take === 1 || (b.run === 1 && a.run === 0),
      'S6:steps': (_a, b) => b.take === 1 && b.page === 1 && b.sr === 0,
      'S4:page': (_a, b) => b.page === 3,
      'S4:back': (_a, b) => b.page === 3,
      'S3:home': (_a, b) => b.page === 0,
      'S2:page': (_a, b) => b.page === 2,
      'S2:fromSteps': (_a, b) => b.page === 2,
      'S2:fromSong': (_a, b) => b.page === 2,
      song: (a, b) => a.ssel !== b.ssel,
      'S1:page': (_a, b) => b.page === 1 && b.sr === 0,
      'S7:menu': (_a, b) => b.page === 4,
      'S7:fromSteps': (_a, b) => b.page === 4,
      'S7:fromTracks': (_a, b) => b.page === 4,
      'S7:fromSong': (_a, b) => b.page === 4,
      'S7:fromSandbox': (_a, b) => b.page === 4,
      'S8:sandbox': (_a, b) => b.sb === 1,
      // (the menu: one step back, to the page it was opened on; LEARN: back, learn mode on)
      back: (a, b) => a.page === 4 && b.page !== 4,
      ...Object.fromEntries(['S1', 'S2', 'S3', 'S4', 'S8'].map((s) => [`${s}:learn`, (a: Obs, b: Obs) => a.page === 4 && b.page !== 4 && b.learn === 1])),
      // (another patch: PRESET's, or a palette place's, S8: palette.c pal_request)
      'new patch': (a, b) => a.preset !== b.preset || a.palReq !== b.palReq,
      pattern: (a, b) => a.pattern !== b.pattern,
      track: (a, b) => a.track !== b.track,
      // (PLAY + black key n on STEPS or TRACKS: pattern n of the keys' page, the one already picked too; the page stays)
      'pattern n': (a, b) => b.pattern === 8 * a.verb && b.page === a.page,
      'S8:palette': (_a, b) => b.palette === 1,
      // (GLO's ONCE from a stop: counting in, eng_once_state 1)
      'play once': (_a, b) => b.once === 1 && b.run === 0,
    },
    // (a verb's keys turned to their next page act on thing 8 x page + n, which this fixture may not have)
    // (no Steps track: a mute has no track to mute)
    // (step record's fixtures start on an empty pattern: a clear may find nothing to clear)
    loose: (k, c) => [...(stateOf(k, c, 'verb') !== 'p0' ? ['keys.mute', 'keys.arm_ring', 'ring_clear'] : env.steps === false ? ['keys.mute'] : []),
      ...(start.page === 'STEPREC' ? ['sr_clear_pattern', 'clear_pattern', 'clear_locks'] : [])],
  };
}
export const MINI_AGREE = modernAgree('steps-drum', { drum: true });

// (S4: what the song's content says until the first edit, after which no transition is tested)
const SONG_ENV = { drum: false, tracks: true, w1: true, w2: true, w1Row: false, w2Row: false, more: true, copy1: true, copy2: true, past16: false };
const songTest: AgreeSpec['test'] = (c, k) => stateOf(k, c, 'edit') !== 'yes';
// (HOME + OCT- with a step in hand: whether there is something to undo, which lets the step go, is data the run does not
// know once a take or an edit may have left something)
const undoInHand: AgreeSpec['skip'] = (c, k, e) => e === 'press OCT-' && (stateOf(k, c, 'step') ?? '').startsWith('hand');
// (S1: the fixture's pattern: W1's step has the note K1 moves, W2's step not that note; W2's step has none on the drum
// grid, one on the roll that the step after it has not got (move2); 16 steps, so
// SIZE doubles it and OCT under SEL turns the white keys to steps it has not got. Until its notes change no step in hand
// is tested, nor a step K1 moved (whether W2's step had the note decides which key lets go of it), until its length
// changes nothing)
const STEPS_DATA = { move1: true, move2: true, past16: false, doubles: true };
const stepsTest: AgreeSpec['test'] = (c, k) => stateOf(k, c, 'plen') !== 'changed'
  && (stateOf(k, c, 'pnotes') !== 'changed' || !/^hand|\.moved$/.test(stateOf(k, c, 'step')));
/** the fixtures (statechart_agree.c FIXTURES): their data, where they start */
export const FIXTURES: Record<string, { env: Record<string, boolean>; start?: Record<string, string>; test?: AgreeSpec['test']; skip?: AgreeSpec['skip'] }> = {
  // (tracks: more than one Steps track, so PRESET on STEPS shows another, D-1997: the 808 Kit, the drum grid's and TRACKS'
  // patch, has one; <7PH, the roll's, two)
  'steps-drum': { env: { ...STEPS_DATA, move2: false, drum: true, tracks: false, store: true }, test: stepsTest },
  'steps-drum-run': { env: { ...STEPS_DATA, move2: false, drum: true, tracks: false, store: true }, start: { transport: 'running' }, test: stepsTest },
  'steps-drum-quick': { env: { ...STEPS_DATA, move2: false, drum: true, tracks: false, store: true }, start: { help: 'quick' }, test: stepsTest },
  'steps-roll': { env: { ...STEPS_DATA, drum: false, tracks: true, store: true }, test: stepsTest },
  'steps-roll-run': { env: { ...STEPS_DATA, drum: false, tracks: true, store: true }, start: { transport: 'running' }, test: stepsTest },
  // (TRACKS by ENV on STEPS, controls_test.h ct_enter: STEPS its step back, D-1981)
  tracks: { env: { drum: true, tracks: false }, start: { page: 'TRACKS', back: 'steps' } },
  'tracks-run': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', transport: 'running', back: 'steps' } },
  'tracks-quick': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', help: 'quick', back: 'steps' } },
  // (S6: a live take on the drum grid, on the roll (a note on every step), on a device page recording locks)
  'take-drum': { env: { drum: true, tracks: false, repeat: false, rows9: true }, start: { take: 'on', transport: 'running' }, skip: undoInHand },
  'take-roll': { env: { drum: false, tracks: true, repeat: false }, start: { take: 'on', transport: 'running' }, skip: undoInHand },
  // (.. on TRACKS: the 808 Kit, its drums armed by the SEQ page, PLAY then REC there)
  'take-tracks': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', take: 'on', transport: 'running', back: 'steps' } },
  // (once the focus moved, whether the page shown records is another page's data: not tested)
  'take-device': { env: { drum: true, tracks: false, lfoPage: false, liveRec: true, rows9: true }, start: { page: 'DEVICE', take: 'on', transport: 'running' },
    test: (c, k) => stateOf(k, c, 'away') === 'no' },
  // (S5: step record on <7PH's empty roll, on the 808 Kit's empty drum grid, there begun with the transport running)
  'steprec-roll': { env: { drum: false, tracks: true, repeat: false }, start: { page: 'STEPREC' } },
  // (steprec-drum and steprec-live: in S1 + S5 + S6, a take begun from step record may leave something to undo)
  'steprec-drum': { env: { drum: true, tracks: false, repeat: false }, start: { page: 'STEPREC' }, skip: undoInHand },
  'steprec-quick': { env: { drum: true, tracks: false, repeat: false }, start: { page: 'STEPREC', help: 'quick' } },
  'steprec-live': { env: { drum: true, tracks: false, repeat: false }, start: { page: 'STEPREC', srun: 'running', transport: 'running' }, skip: undoInHand },
  // (S4: <7PH's song 1: 12 entries of P02, P01 the selected row, entry 2 touched last; the same of P01; three of P01; none)
  song: { env: SONG_ENV, start: { page: 'SONG' }, test: songTest },
  'song-run': { env: SONG_ENV, start: { page: 'SONG', transport: 'running' }, test: songTest },
  'song-quick': { env: SONG_ENV, start: { page: 'SONG', help: 'quick' }, test: songTest },
  'song-row': { env: { ...SONG_ENV, w1Row: true, w2Row: true }, start: { page: 'SONG' }, test: songTest },
  'song-short': { env: { ...SONG_ENV, w2: false, w1Row: true, more: false }, start: { page: 'SONG' }, test: songTest },
  'song-empty': { env: { ...SONG_ENV, w1: false, w2: false, more: false, copy1: false, copy2: false }, start: { page: 'SONG' }, test: songTest },
  // (S3: ORACLE V; the 808 Kit with LFO a Page button, its list on; a patch with an FX drawer; learn mode)
  device: { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE' } },
  'device-quick': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE', help: 'quick' } },
  'device-run': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE', transport: 'running' } },
  'device-list': { env: { drum: true, tracks: false, lfoPage: true }, start: { page: 'DEVICE', list: 'on' } },
  'device-fx': { env: { drum: false, tracks: false, steps: false, octBanks: false, fxTakes: true }, start: { page: 'DEVICE' } },
  // (learn mode: once the focus moved, the row K2 picks is another page's, which the run does not know: not tested)
  // (S7: <7PH, the menu opened from its first device page with GLO: TIME > TEMPO, as GLO opens it)
  menu: { env: { drum: false, tracks: true }, start: { page: 'MENU' } },
  'menu-quick': { env: { drum: false, tracks: true }, start: { page: 'MENU', help: 'quick' } },
  'menu-run': { env: { drum: false, tracks: true }, start: { page: 'MENU', transport: 'running' } },
  // (.. on SYSTEM > UPDATE: its rows that take a hold one turn away)
  'menu-update': { env: { drum: false, tracks: true }, start: { page: 'MENU', mpg: 'UPDATE' } },
  // (S8: ORACLE V's device page as the palette's host; <7PH in sandbox mode, the editor's LIVE kept coming)
  cards: { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'HOST' } },
  'cards-quick': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'HOST', help: 'quick' } },
  'cards-run': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'HOST', transport: 'running' } },
  sandbox: { env: { drum: false, tracks: true, octBanks: false }, start: { page: 'SANDBOX' } },
  'sandbox-quick': { env: { drum: false, tracks: true, octBanks: false }, start: { page: 'SANDBOX', help: 'quick' } },
  'device-learn': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE', learn: 'knob' }, test: (c, k) => stateOf(k, c, 'away') === 'no' || stateOf(k, c, 'learn') !== 'knob' },
};
/** each chart's agreement runs: the fixtures it is driven from (the first is the default) */
export const RUNS: Record<string, string[]> = { mini: ['steps-drum'] };
for (const g of Object.keys(GROUPS)) {
  const sx = g ? `/${g}` : '';
  const run = GROUPS[g].includes('PLAY');
  RUNS['S1' + sx] = ['steps-drum', 'steps-roll', ...(g === '' ? ['steps-drum-quick'] : []), ...(run ? ['steps-drum-run', 'steps-roll-run'] : [])];
  RUNS['S2' + sx] = ['tracks', ...(g === '' ? ['tracks-quick'] : []), ...(run ? ['tracks-run'] : [])];
  RUNS['S1+S6' + sx] = ['take-drum', 'take-roll'];
  RUNS['S2+S6' + sx] = ['take-tracks'];
  RUNS['S3+S6' + sx] = ['take-device'];
  RUNS['S1+S5+S6' + sx] = ['steprec-drum', 'steprec-live'];
  RUNS['S5' + sx] = ['steprec-drum', 'steprec-roll', 'steprec-live', ...(g === '' ? ['steprec-quick'] : [])];
  RUNS['S4' + sx] = ['song', 'song-row', 'song-short', 'song-empty', ...(g === '' ? ['song-quick'] : []), ...(run ? ['song-run'] : [])];
  RUNS['S3' + sx] = ['device', 'device-list', 'device-fx', 'device-learn', ...(g === '' ? ['device-quick'] : []), ...(run ? ['device-run'] : [])];
  RUNS['S7' + sx] = ['menu', 'menu-update', ...(g === '' ? ['menu-quick'] : []), ...(run ? ['menu-run'] : [])];
  RUNS['S8' + sx] = ['cards', 'sandbox', ...(g === '' ? ['cards-quick', 'sandbox-quick'] : []), ...(run ? ['cards-run'] : [])];
  RUNS['S1+S2' + sx] = ['steps-drum', 'tracks'];
}
/** a chart's own limit on the configurations its runs test (else the fixture's). S7 with a group whose run is too big to
 *  test every page (over 5 million transitions): one page of each kind (an area's first and a later page of settings,
 *  LEARN, PADS and UPDATE with their rows, INFO, GUIDE); its core and `play` runs test all sixteen */
const MENU_KINDS = new Set(['TEMPO', 'RECORD', 'LEARN', 'PADS', 'UPDATE', 'INFO', 'GUIDE']);
const CHART_TEST: Record<string, AgreeSpec['test']> = Object.fromEntries(['tempo', 'layers', 'keys', 'verbs'].map((g) => [`S7/${g}`,
  (c: Cfg, k: Compiled) => MENU_KINDS.has(stateOf(k, c, 'mpg'))]));
// (a latched fill's pass end: the harness renders no audio, so no pass ends there; the chart's `after fillPass` is not tested)
const passEnd: AgreeSpec['skip'] = (_c, _k, e) => e === 'after fillPass';
export const specOf = (fixture: string, chart = ''): AgreeSpec => {
  const own = FIXTURES[fixture].skip;
  return { ...modernAgree(fixture, FIXTURES[fixture].env, FIXTURES[fixture].start), test: FIXTURES[fixture].test ?? CHART_TEST[chart],
    skip: (c, k, e) => passEnd!(c, k, e) || !!own?.(c, k, e) };
};
