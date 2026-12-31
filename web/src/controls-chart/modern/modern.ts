// SPDX-License-Identifier: GPL-3.0-only
// MODERN's charts by name, and what each says the firmware shows (agree.ts AgreeSpec).
// - S1, S2: a slice alone (its pages; every way off them an exit), with every button, two white keys and a black one,
//   SELECT, ALGO, K2 (K1..K4 act alike: K2 stands for them) and PRESET; S1+S2: both, joined at their exits.
// - mini: S1 + S2 with the spike's controls (the rebuild's step 2: the translated rows where the hand-written chart was).
// A slice's agreement runs start from its fixtures (statechart_agree.c FIXTURES): S1 on the drum grid and the roll,
// stopped and running, and under the quick start; S2 the same on TRACKS.
import type { AgreeSpec, Obs } from '../agree.ts';
import { BUTTON_ID, TRACK_BUTTON, type Button } from '../../controls.ts';
import { settled, withStates, type Cfg, type Chart, type Compiled } from '../format.ts';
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
import { replaceTracks, tracks } from './slices/tracks.ts';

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
 *  - keys: a drum grid's step key with SAVE (a copy), LFO (erase), FX (accent or ratchet), PLAY + FX (fill) or ARP;
 *    the palette button owns the black keys, whose confirmation shares the track cards' input rules;
 *  - verbs: PLAY's locked layer tapped closed keeps the keys' page while SAVE, another verb, is held;
 *  - history: EDIT + OCT must take precedence over paging on PLAY, FX and SAVE */
export const CORE = ['SEQ', 'REC', 'SEL', 'HOME', 'ENV', 'OCT-', 'OCT+'];
export const GROUPS: Record<string, string[]> = {
  '': [], play: ['PLAY', 'FX', 'ARP'], tempo: ['GLO', 'PLAY', 'ARP'], layers: ['FX', 'LFO', 'EDIT', 'GLO', 'SAVE', 'ARP'],
  keys: ['FX', 'LFO', 'GLO', 'SAVE', 'ARP', 'PLAY'], verbs: ['SAVE', 'PLAY'],
  history: ['EDIT', 'PLAY', 'FX', 'SAVE'],
};
const alphabetOf = (g: string, slice = ''): Alphabet => ({ ...FULL_ALPHABET, buttons: FULL_ALPHABET.buttons.filter((b) => CORE.includes(b) || GROUPS[g].includes(b)),
  knobs: SLICE_KNOBS[slice]?.(g) ?? (g === 'tempo' ? TEMPO_KNOBS : FULL_ALPHABET.knobs) });
/** K4 is not K2 with GLO held on GLO's second four: there it is ONCE (play once, or a stop). The `tempo` charts (GLO with
 *  PLAY) have it; elsewhere K2 stands for K1..K4 */
const TEMPO_KNOBS = ['SELECT', 'ALGO', 'K2', 'K4', 'PRESET'];
const SLICES: Record<string, (a: Alphabet) => Slice> = { S1: steps, S2: tracks, S3: device, S4: song, S5: steprec, S7: menu, S8: cards };
/** A slice whose knobs differ includes each distinct action. SONG checks SHIFT and TIMES separately. */
const SLICE_KNOBS: Record<string, (g: string) => string[]> = {
  // (STEPS: K1 moves a step held or in hand, sets its micro timing with OCT- held (D-2021), is EDIT's SHIFT and LOAD and
  // the track's LEN; K4 is EDIT's SIZE, which lets go of the step held, and ONCE on GLO's second four: the charts with EDIT
  // or GLO have it. Elsewhere K4 acts as K2 does, as K3 does: the step's chance, the track's GATE, a lock)
  S1: (g) => ['SELECT', 'ALGO', 'K1', 'K2', ...(g === 'tempo' || GROUPS[g].includes('EDIT') ? ['K4'] : []), 'PRESET'],
  // The take-device fixture has a manual lock on K1 at every step. Exercise it under LFO as well as an unlocked row.
  'S3+S6': (g) => GROUPS[g].includes('LFO') ? ['SELECT', 'ALGO', 'K1', 'K2', 'PRESET'] : g === 'tempo' ? TEMPO_KNOBS : FULL_ALPHABET.knobs,
  S4: () => ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'],
  // (step record: K1 with OCT- held the micro timing on the roll, else move the step or held pitch; K2 stands for K3,
  // the cursor step's velocity and length on the roll)
  S5: (g) => ['SELECT', 'ALGO', 'K1', 'K2', ...(g === 'tempo' ? ['K4'] : []), 'PRESET'],
  // (the menu: each knob's row differs by page, K1 K2 K4 arm a row that takes a hold, K3 LEARN)
  S7: () => ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'],
};

/** the slices joined for a mode with no page of its own (S6's take) and its way in from step record */
const JOINS: Record<string, ((a: Alphabet) => Slice)[]> = { 'S1+S6': [steps, take], 'S2+S6': [tracks, take], 'S3+S6': [device, take], 'S1+S5+S6': [steps, steprec, take] };
/** the charts by name: 'S1', 'S1/play' .. (a slice alone with a group), 'S1+S2', 'S1+S2/glo' .. (joined) */
export const CHARTS: Record<string, Chart> = {
  mini: MINI,
  // Drive each performance key and knob; the fixture, not the chart, determines which processors exist.
  'S3/performance': chart('S3/performance', 'DEVICE: ARP may borrow the panel but never the page or keys',
    { buttons: ['HOME', 'ARP', 'PLAY', 'FX', 'OCT-', 'OCT+'], keys: [KEYS3[0], ...['B1', 'B2', 'B3', 'B4', 'B5'].map((id) => ({ id, keyClass: 'black' as const }))],
      knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'] }, (a) => [device(a)], true),
  'S2/replace': chart('S2/replace', 'TRACKS: SAVE + B1 over an occupied P01',
    { buttons: ['HOME', 'SAVE'], keys: KEYS3.filter((k) => k.id !== 'W2'), knobs: ['K2'] }, (a) => [replaceTracks(a)], true),
};
for (const g of Object.keys(GROUPS)) {
  const suffix = g ? `/${g}` : '';
  for (const [id, sl] of Object.entries(SLICES)) CHARTS[id + suffix] = chart(id + suffix, `MODERN ${id} alone, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g, id), (a) => [sl(a)], true);
  // (S5's K1 is proved by S5's own charts)
  for (const [id, sl] of Object.entries(JOINS)) CHARTS[id + suffix] = chart(id + suffix, `MODERN ${id.split('+').join(', ')} joined, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g, id), (a) => sl.map((f) => f(a)), true);
  // SONG also enters TRACKS. Keep that entry for this pair. Like the other partial charts, it lacks
  // the DEVICE page and live take, so only the full join can establish reach for the shared rules.
  CHARTS['S1+S2' + suffix] = chart('S1+S2' + suffix, `MODERN S1 and S2 joined, the core buttons${g ? ' and ' + GROUPS[g].join(' ') : ''}`, alphabetOf(g),
    (a) => { const t = tracks(a); return [steps(a), { ...t, starts: [...(t.starts ?? []), t.entries.fromSong] }]; }, true);
}

/** Each page carries the modes that outlive it: the palette key (already in S8), a take and learn mode.
 *  Use the slice's full knob alphabet, including the manual-lock row on a device in a take. */
export function joinParts(g: string): JoinPart[] {
  return Object.entries(SLICES).map(([id, sl]) => {
    const alphabet = alphabetOf(g, id === 'S3' ? 'S3+S6' : id);
    const slice = sl(alphabet);
    const overlays = id === 'S8' ? [take(alphabet)] : [palette(alphabet), take(alphabet)];
    const chart = compose({ id: `${id}/${g || 'core'}+overlays`, doc: `MODERN ${id} with the palette key, take and learn`,
      alphabet, slices: [slice, ...overlays], maxHeld: 3, homeExit: 'S3:home', partial: true, learn: true });
    return { id, slice, chart, overlays };
  });
}

/** a chart with all fourteen buttons, too big to explore: the independence check reads its rules (independence.ts) */
export const allButtons = (id: string): Chart =>
  chart(`${id}/all`, `MODERN ${id}, every button`, { ...FULL_ALPHABET, knobs: SLICE_KNOBS[id]?.('') ?? FULL_ALPHABET.knobs },
    (a) => id === 'S1+S2' ? [steps(a), tracks(a)] : [SLICES[id](a)], id !== 'S1+S2');

const stateOf = (k: Compiled, c: Cfg, r: string): string => { const i = k.regions.findIndex((x) => x.id === r); return i < 0 ? '' : k.regions[i].states[c[i]]; };
const PATTERN_CLEARS = ['clear_pattern', 'tclear_pattern', 'sr_clear_pattern'];

// A turn only previews an instrument. A refused or cancelled choice leaves the graph alone.
// The installed slot must be the one previewed, including None, not just any new patch.
function instrumentCommit(a: Obs, b: Obs, event: string) {
  return event === `release ${TRACK_BUTTON}` && a.pendingInstrument > 0 && a.pendingInstrument !== a.instrument
    && !a.run && !a.sr && !a.take && !a.srec && !a.help && !a.sb && !a.learn
    && b.graph !== a.graph && !b.pendingInstrument && b.instrument === a.pendingInstrument;
}

/** a chart of MODERN's slices against the firmware from one fixture: its data (the patch edited, its keys' drum map in
 *  two banks, a drum grid or not), where it starts (the transport running, the quick start); ASK TO SAVE on, as the
 *  firmware has it. A legacy patch assignment never changes the buttons' jobs. */
export function modernAgree(fixture: string, env: Record<string, boolean>, start: Record<string, string> = {}): AgreeSpec {
  return {
    fixture,
    env: { edited: true, octBanks: true, steps: true, fxTarget: false, memRow: true, learnRow: true, firstTrack: true, ...env },
    start,
    settings: { askToSave: true },
    facts: {
      ...(start.page === 'DEVICE' || start.page === 'HOST' ? { fxTarget: [env.fxTarget ? 1 : 0] } : {}),
      ...(start.page === 'MENU' ? { memRow: [env.memRow === false ? 0 : 1] } : {}),
      ...(start.page === 'STEPREC' || start.take ? { repeat: [env.repeat ? 1 : 0], firstTrack: [env.firstTrack === false ? 0 : 1] } : {}),
      tracks: [env.tracks ? 1 : 0], steps: [env.steps === false ? 0 : 1],
    },
    resolve(k, to, before, effects) {
      // seq_undo_press releases the selection only when history swaps. Its dependent regions
      // (lock page, pitch selection) must settle before interpreting the next input.
      return before.step && swapsHistory(before, effects) && stateOf(k, to, 'step') !== 'none'
        ? settled(k, withStates(k, to, { step: 'none' })).next : to;
    },
    expect(k, c) {
      const st = (r: string) => stateOf(k, c, r);
      const up = (b: string) => (st(b).endsWith('used') ? 1 : 0);
      const o: Partial<Obs> = {
        page: ({ DEVICE: 0, HOST: 0, SANDBOX: 0, STEPS: 1, STEPREC: 1, TRACKS: 2, SONG: 3, MENU: 4 } as Record<string, number>)[st('page')],
        help: ({ closed: 0, sheet: 1, ask: 2, quick: 3, delete: 4, music: 4 } as Record<string, number>)[st('help')],
        sr: st('page') === 'STEPREC' ? (st('srun') === 'running' ? 1 : 2) : 0, take: st('take') === 'on' ? 1 : 0,
        step: ({ none: 0, 'held.W1': 1, 'held.W1.used': 2, 'held.W2': 3, 'held.W2.used': 4, 'hand.W1': 5, 'hand.W2': 6, 'hand.off': 7 } as Record<string, number>)[st('step') || 'none'],
        clear: st('clear') === 'asking' || st('srclear') === 'asking' || st('tclear') === 'asking' ? 1 : 0,
        lockBtn: st('lock') === 'none' ? 15 : BUTTON_ID[st('lock') as Button],
        verb: Number(st('verb').slice(1)),
        envUsed: up('ENV'),
      };
      if (st('SEQ').startsWith('down')) o.seqUsed = up('SEQ');
      if (st('REC').startsWith('down')) o.recUsed = up('REC');
      if (st('HOME') === 'down' || st('HOME') === 'down.used') o.homeTurned = up('HOME');
      if (st('transport')) o.run = st('transport') === 'running' ? 1 : 0;
      if (st('PLAY') === 'down' || st('PLAY') === 'down.used') o.playUsed = up('PLAY');
      if (st('FX').startsWith('down')) o.fxUsed = up('FX');
      if (st('LFO').startsWith('down')) o.lfoUsed = up('LFO');
      o.perf = st('perf') === 'held' ? 1 : 0;
      if (o.perf) o.arpUsed = up('ARP');
      if (st('SAVE')) o.saveUsed = up('SAVE');
      if (st('replace')) {
        o.replace = st('replace') === 'asking' ? 1 : 0;
        o.pattern = 1;
        o.destination = 0;
      }
      if (st('GLO')) o.gloUsed = up('GLO');
      // (a latched fill's pass never ends in the harness, which renders no audio: `after fillPass` is not tested)
      if (st('fill')) o.fill = ({ off: 0, held: 1, latched: 2, 'latched.run': 2 } as Record<string, number>)[st('fill')];
      if (st('glo')) o.glo = ({ idle: 0, down: 1, ripe: 1, spent: 3 } as Record<string, number>)[st('glo')];
      if (st('layPg')) o.layPg = st('layPg') === 'p1' ? 1 : 0;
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
        const ps = st('pal').replace(/^w\./, '');
        o.palette = (/^(timing|saved)\.[^u]/.test(ps) && !ps.startsWith('saved.up') ? 1 : 0) + (ps.startsWith('saved') ? 2 : 0);
      }
      // S7: the menu's page, the row armed (its MR_* row, 255 none)
      if (st('mpg')) o.mpg = MENU_PAGES.indexOf(st('mpg'));
      if (st('tarm')) o.armed = st('tarm') === 'off' ? 255 : 54;
      if (st('armed')) o.armed = st('armed') === 'off' ? 255 : ARMS.find((r) => st('armed').startsWith(r.id))!.row;
      return o;
    },
    also(k, c, got, before, event, fx) {
      if (fx.includes('knobs.track_instrument')) {
        const eligible = !before.run && !before.sr && !before.take && !before.srec && !before.learn && before.track < before.trackCount;
        if (got.graph !== before.graph || !!got.pendingInstrument !== eligible) return 'instrument preview did not match the stopped track';
      } else if (got.pendingInstrument && got.pendingInstrument !== before.pendingInstrument)
        return `instrument preview changed without ${TRACK_BUTTON} + PRESET`;
      if (event === `release ${TRACK_BUTTON}`) {
        if (got.pendingInstrument) return `instrument still pending after ${TRACK_BUTTON} release`;
        if (got.graph !== before.graph) {
          if (!instrumentCommit(before, got, event)) return `${TRACK_BUTTON} installed an unexpected instrument`;
          if (got.trackCount !== before.trackCount || got.pattern !== before.pattern || got.trackPattern !== before.trackPattern
            || got.notes !== before.notes || got.notesHash !== got.swapNotesHash)
            return 'instrument change did not preserve the music by drum role';
        }
      }
      if (before.step && swapsHistory(before, fx) && got.history !== 3 - before.history)
        return 'history did not swap';
      if (fx.includes('clear_locks')) {
        if (got.track !== before.track || got.trackPattern !== before.trackPattern || got.step !== before.step)
          return 'lock clear changed its target';
        if (got.targetLocks || got.locks !== before.locks - before.targetLocks ||
          got.selectedLocks !== before.selectedLocks - before.targetLocks || got.otherHash !== before.otherHash)
          return 'lock clear missed its target or changed other locks';
      }
      if (fx.some((f) => PATTERN_CLEARS.includes(f))) {
        if (before.trackPattern < 0 || got.track !== before.track || got.trackPattern !== before.trackPattern || got.pattern !== before.pattern)
          return 'pattern clear changed its target';
        if (got.selectedNotes || got.selectedLocks) return 'pattern clear left notes or locks';
        if (got.otherHash !== before.otherHash || got.notes !== before.notes - before.selectedNotes || got.locks !== before.locks - before.selectedLocks)
          return 'pattern clear changed other data';
      }
      if (fx.includes('keys.mute')) {
        const row = before.page === 1 && env.drum;
        if (row) {
          if (got.trackMutes !== before.trackMutes) return 'a drum row mute changed a track mute';
          if (!before.verb && got.mutes === before.mutes) return 'the drum row did not toggle';
        } else {
          // Eight tracks per verb page. A key beyond the last track must leave every mute alone.
          const track = 8 * before.verb + Number(event.slice('down B'.length)) - 1;
          const bit = track < before.trackCount ? 1 << track : 0;
          if ((before.trackMutes ^ got.trackMutes) !== bit || (!bit && got.mutes !== before.mutes))
            return `wrong mute for track ${track + 1} of ${before.trackCount}`;
        }
      }
      if (got.perfSounding) return 'a performance key started a note';
      if (fx.includes('perf_show') && !got.perfShown) return 'holding ARP did not show the performance controls';
      if (fx.includes('keys.perf_key') || fx.includes('knobs.perf_knobs')) {
        if (!got.perfShown) return 'ARP combination did not show the performance controls';
        if ((event.startsWith('down W') || /^turn (SELECT|ALGO|PRESET)$/.test(event)) && got.params !== before.params)
          return 'a reserved key or encoder edited the patch';
      }
      if (fx.includes('edges.perf_tap') || (event === 'down B1' && fx.includes('keys.perf_key'))) {
        if (before.arpAvailable !== got.params - before.params) return 'ARP did not switch exactly the available arpeggiator';
      }
      // A blocked K1 must not merge notes or take the destination's locks even if the selection stays put.
      if (!env.drum && before.step >= 5 && before.step <= 6 && got.step === before.step && event === 'turn K1'
        && fx.includes('knobs.held_knobs') && stateOf(k, c, 'OCT-') === 'up'
        && (got.notesHash !== before.notesHash || got.notes !== before.notes || got.locks !== before.locks))
        return 'blocked move changed notes or locks';
      if (fx.includes('knobs.home_knobs') && !event.startsWith('turn K') && (got.params !== before.params || got.locks !== before.locks))
        return 'browsing an instrument from STEPS edited it';
      if (got.locks !== before.locks && (fx.includes('knobs.home_knobs') || fx.includes('knobs.page_rows'))
        && (!before.take || (before.page === 0 ? !env.liveRec : before.page !== 1)))
        return 'knob motion recorded outside a take on an armed instrument';
      // FX + black can disarm the recording track without changing the page.
      // LFO must leave that track's manual lock alone until it is armed again.
      if (fixture === 'take-device' && event === 'turn K1' && before.take && before.k1Lock
        && !!got.k1Lock === (!!before.fixtureArmed && fx.includes('knobs.erase_locks')))
        return got.k1Lock ? 'LFO left the manual lock in place' : 'a turn without a valid LFO erase removed a manual lock';
      if (fx.includes('edges.sr_lfo') && got.cursor !== (before.cursor + 1) % before.steps)
        return `rest or tie went from ${before.cursor} to ${got.cursor} in ${before.steps} steps`;
      if (before.page === 3 && fx.includes('keys.pattern_copy') && (got.srow !== before.srow || got.pattern !== before.pattern || got.run !== before.run))
        return 'copy moved the highlighted pattern or changed playback';
      if (fx.includes('knobs.song_knobs') && event.startsWith('turn K')) {
        const { entry, pen, target, slen, srec } = before;
        const write = !srec && entry >= 0 && event !== 'turn K4';
        const draft = !srec && entry < 0 && !before.sheld && target === slen;
        const turn = (word: number) => {
          const shift = word << 16 >> 24, times = word >> 6 & 3;
          if (event === 'turn K2' && shift < 12) return (word + 256) & 65535;
          if (event === 'turn K3' && times < 3) return word + 64;
          return word;
        };
        const next = write && event === 'turn K1' ? Math.min(target + 1, slen - 1) : target;
        if (got.slen !== slen || got.target !== next || got.entry !== (write ? turn(entry) : entry)
          || got.pen !== (draft ? turn(pen) : pen) || (!write && got.song !== before.song))
          return `${event} on ${srec ? 'a take' : entry < 0 ? 'an empty column' : `entry ${target + 1}`} changed the wrong song data`;
      }
      const sr = stateOf(k, c, 'srec');
      if (sr) {   // (S4: a take; the fixture's song as the data conditions say, until the first edit)
        if ((got.srec !== 0) !== (sr === 'rec')) return `take ${got.srec} for ${sr}`;
        const row = (p: number) => p !== 255 && p === got.srow;
        if (stateOf(k, c, 'edit') === 'no' && (!!env.w1 !== (got.se1 !== 255) || !!env.w2 !== (got.se2 !== 255) || !!env.w1Row !== row(got.se1)
          || !!env.w2Row !== row(got.se2) || !!env.more !== (got.slen > 4))) return `the song (${got.slen} entries, W1 ${got.se1}, W2 ${got.se2}, row ${got.srow}) is not the fixture's`;
      }
      const m = stateOf(k, c, 'OCT-'), p = stateOf(k, c, 'OCT+');
      const ok = (m !== 'down' && m !== 'down.used' || (got.octUsed & 1) === (m === 'down.used' ? 1 : 0))
        && (p !== 'down' && p !== 'down.used' || ((got.octUsed >> 1) & 1) === (p === 'down.used' ? 1 : 0));
      return ok ? null : `octUsed ${got.octUsed} for OCT-=${m} OCT+=${p}`;
    },
    cats: [
      { name: 'pattern', changed: (a, b) => a.notes !== b.notes || a.notesHash !== b.notesHash, must: ['step_toggle', 'step_accent', ...PATTERN_CLEARS, 'hand_note', 'clear_all', 'keys.sr_note'],
        may: ['row_pick', 'knobs.held_knobs', 'knobs.edit_knobs', 'knobs.row', 'edges.ratchet_btn', 'edges.undo_only', 'edges.redo', 'knobs.lock', 'knobs.lock_dev', 'knobs.lock_page',
          'keys.copy_key', 'knobs.device_preset', 'sr_write', 'edges.sr_lfo', 'knobs.sr_select', 'knobs.sr_step', 'sr_chord', 'keys.erase_key'],
        // (LFO + a key in a take: its notes go as the playhead passes them)
        mayIf: (k, c, a, b, event) => !['', 'none'].includes(stateOf(k, c, 'erase'))
          || (instrumentCommit(a, b, event) && a.notes === b.notes && b.notesHash === b.swapNotesHash) },
      // A rest or tie advances exactly once. Editing a pitch, arming or holding LFO alone must not move the cursor.
      { name: 'step-record cursor', changed: (a, b) => !!a.sr && !!b.sr && a.cursor !== b.cursor, must: ['edges.sr_lfo'],
        may: ['sr_write', 'keys.sr_jump', 'keys.step_record_at', 'knobs.sr_select', 'knobs.edit_knobs', 'knobs.held_knobs'] },
      // (clearing a pattern takes its P-locks too, D-2013: seq_clear_as)
      // (EDIT's SIZE doubles the pattern with its P-locks, LOAD loads another's)
      { name: 'locks', changed: (a, b) => a.locks !== b.locks, must: ['clear_locks'],
        may: [...PATTERN_CLEARS, 'knobs.lock', 'knobs.held_knobs', 'edges.undo_only', 'edges.redo', 'keys.copy_key', 'knobs.device_preset',
          'sr_write', 'edges.sr_lfo', 'knobs.sr_select', 'clear_all', 'knobs.edit_knobs', 'knobs.home_knobs', 'knobs.page_rows', 'knobs.erase_locks'] },
      { name: 'mutes', changed: (a, b) => a.mutes !== b.mutes, must: [], may: ['keys.mute', 'keys.solo', 'knobs.device_preset', 'edges.undo_only', 'edges.redo'] },
      { name: 'octave', changed: (a, b) => a.octave !== b.octave, must: [], may: ['edges.octave'] },
      { name: 'drum bank', changed: (a, b) => a.bank !== b.bank, must: [], may: ['edges.drum_bank', 'knobs.row'] },
      { name: 'arms', changed: (a, b) => a.arms !== b.arms, must: ['keys.arm'], may: ['edges.seq_set', 'edges.tracks_jump', 'edges.home', 'knobs.track_pick', 'keys.dev_key', 'keys.track_key'] },
      { name: 'track', changed: (a, b) => a.track !== b.track, must: [], may: ['edges.seq_set', 'edges.tracks_jump', 'edges.home', 'knobs.track_pick', 'keys.track_key'] },
      { name: 'parameters', changed: (a, b) => a.params !== b.params, must: [],
        may: ['knobs.track_knobs', 'knobs.page_rows', 'knobs.held_knobs', 'knobs.layer_knobs', 'knobs.edit_knobs', 'knobs.lock', 'edges.row_offset',
          // Processor availability belongs to the patch, not the chart. White keys, ALGO and PRESET never edit.
          'knobs.device_preset', 'knobs.level', 'knobs.track_preset', 'keys.dev_key', 'knobs.home_knobs', 'edges.perf_tap', 'keys.perf_key', 'knobs.perf_knobs'] },
      // (S8: a palette place saved)
      { name: 'palette saved', changed: (a, b) => a.palSaved !== b.palSaved, must: ['pal_save'], may: [] },
      // (the song shown: S4's edits)
      { name: 'song', changed: (a, b) => a.song !== b.song, must: ['song_switch'],
        may: ['song_clear', 'keys.copy_key', 'knobs.song_knobs', 'edges.song_take', 'edges.undo_only', 'edges.redo', 'clear_all'] },
      // (device focus: S3, or HOME's instrument header over S1)
      { name: 'focus', changed: (a, b) => a.focus !== b.focus, must: [],
        may: ['knobs.device_focus', 'edges.home', 'fx_open', 'fx_back', 'home_show', 'knobs.home_knobs', 'keys.track_key', 'knobs.track_pick'],
        mayIf: (_k, _c, a, b, event) => instrumentCommit(a, b, event) },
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
      // S3 groups all device pages. From STEPS, HOME changes focus, not the track or the take (D-2060).
      'S3:home': (a, b) => b.page === 0 && (a.page !== 1 ||
        (b.track === a.track && b.arms === a.arms && b.take === a.take && b.run === a.run)),
      'S2:page': (_a, b) => b.page === 2,
      'S2:fromSteps': (_a, b) => b.page === 2,
      'S2:fromSong': (_a, b) => b.page === 2,
      song: (a, b) => a.ssel !== b.ssel,
      'S1:page': (_a, b) => b.page === 1 && b.sr === 0,
      'S7:menu': (_a, b) => b.page === 4,
      'S7:fromSteps': (_a, b) => b.page === 4,
      'S7:fromTracks': (_a, b) => b.page === 4,
      'S7:fromSong': (_a, b) => b.page === 4,
      'S7:fromSandbox': (_a, b) => b.page === 4 && b.sb === 1,
      'S8:sandbox': (_a, b) => b.page === 0 && b.sb === 1,
      // The menu's LEARN row goes back to the page it was opened on and starts learn mode.
      'S1:learn': (a, b) => a.page === 4 && b.page === 1 && b.learn === 1,
      'S2:learn': (a, b) => a.page === 4 && b.page === 2 && b.learn === 1,
      'S3:learn': (a, b) => a.page === 4 && b.page === 0 && b.learn === 1,
      'S4:learn': (a, b) => a.page === 4 && b.page === 3 && b.learn === 1,
      'S8:learn': (a, b) => a.page === 4 && b.page === 0 && b.sb === 1 && b.learn === 1,
      // (another patch: PRESET's, or a palette place's, S8: palette.c pal_request)
      'new patch': (a, b) => a.preset !== b.preset || a.palReq !== b.palReq,
      'confirm delete': (a, b) => a.help === 4 && !b.help && !b.run && (env.sharedChain
        ? !!b.cannotSeparate && a.graph === b.graph && a.trackCount === b.trackCount && a.track === b.track
          && a.arms === b.arms && a.notes === b.notes && a.notesHash === b.notesHash && a.locks === b.locks && a.song === b.song
        : !b.cannotSeparate && b.trackCount === a.trackCount - 1),
      'confirm music': (a, b) => a.help === 4 && !b.help && !b.run && !b.notes && !b.locks,
      pattern: (a, b) => a.pattern !== b.pattern,
      track: (a, b) => a.track !== b.track,
      // SEQ + black selects a pattern. SAVE + black never selects its destination or interrupts playback.
      'pattern n': (a, b) => b.pattern === 8 * a.verb && b.page === a.page && b.run === a.run,
      'pattern copy': (a, b) => b.pattern === a.pattern && b.page === a.page && b.run === a.run && b.track === a.track,
      'pattern replaced': (a, b) => a.replace === 1 && b.replace === 0 && b.page === a.page && b.pattern === a.pattern && b.run === a.run && b.destination === 1,
      'S8:palette': (_a, b) => b.palette === 1,
      // (GLO's ONCE from a stop: counting in, eng_once_state 1)
      'play once': (_a, b) => b.once === 1 && b.run === 0,
    },
    // (a verb's keys turned to their next page act on thing 8 x page + n, which this fixture may not have)
    // A repeat clear need not change notes if there were none. `also` still checks the target and its locks.
    loose: (k, c, before) => [...(stateOf(k, c, 'verb') !== 'p0' ? ['keys.arm'] : []),
      ...(before.selectedNotes === 0 ? PATTERN_CLEARS : []),
      ...(before.targetLocks === 0 ? ['clear_locks'] : [])],
  };
}
export const MINI_AGREE = modernAgree('steps-drum', { drum: true });

// (S4: what the song's content says until the first edit, after which no transition is tested)
// <7PH's two Steps players share modules. Neither track can be removed independently.
const SHARED = { tracks: true, sharedChain: true };
const SONG_ENV = { drum: false, ...SHARED, w1: true, w2: true, w1Row: false, w2Row: false, more: true, past16: false };
const songTest: AgreeSpec['test'] = (c, k) => stateOf(k, c, 'edit') !== 'yes';
// ENG_UNDO_UNDO = 1, ENG_UNDO_REDO = 2. The fixtures have room for both sides of the swap.
function swapsHistory(before: Obs, effects: string[]) {
  return (before.history === 1 && effects.includes('edges.undo_only')) || (before.history === 2 && effects.includes('edges.redo'));
}
// W1 and W2 are steps 3 and 4. On the drum row only W1 has a hit. On <7PH's roll ct_seq adds a note on 3;
// 4 and 5 already have notes at different pitches. Neither whole-step move nor a copy between 3 and 4 fits.
// None of the three representative pitch keys is lit on either step. Both patterns are 16 steps long.
const STEPS_DATA = { move2: false, litPitch: false, movePitch: false, copyOpen: false, past16: false, doubles: true };
const DRUM_DATA = { ...STEPS_DATA, move1: true, drum: true, tracks: false, store: true };
const ROLL_DATA = { ...STEPS_DATA, move1: false, drum: false, ...SHARED, store: true };
const stepsTest: AgreeSpec['test'] = (c, k) => stateOf(k, c, 'plen') !== 'changed'
  && (stateOf(k, c, 'pnotes') !== 'changed' || !stateOf(k, c, 'step').startsWith('hand'));
/** the fixtures (statechart_agree.c FIXTURES): their data, where they start */
export const FIXTURES: Record<string, { env: Record<string, boolean>; start?: Record<string, string>; test?: AgreeSpec['test'] }> = {
  // (tracks: more than one Steps track: the 808 Kit, the drum grid's and TRACKS'
  // patch, has one; <7PH, the roll's, two)
  'steps-drum': { env: DRUM_DATA, test: stepsTest },
  'steps-drum-run': { env: DRUM_DATA, start: { transport: 'running' }, test: stepsTest },
  'steps-drum-quick': { env: DRUM_DATA, start: { help: 'quick' }, test: stepsTest },
  'steps-roll': { env: ROLL_DATA, test: stepsTest },
  'steps-roll-run': { env: ROLL_DATA, start: { transport: 'running' }, test: stepsTest },
  // (TRACKS by ENV on STEPS, controls_test.h ct_enter: STEPS its step back, D-1981)
  tracks: { env: { drum: true, tracks: false }, start: { page: 'TRACKS', back: 'steps' } },
  'tracks-multi': { env: { drum: true, ...SHARED, octBanks: false }, start: { page: 'TRACKS', back: 'steps' } },
  'tracks-replace': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', back: 'steps' } },
  'tracks-run': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', transport: 'running', back: 'steps' } },
  'tracks-quick': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', help: 'quick', back: 'steps' } },
  // (S6: a live take on the drum grid, on the roll (a note on every step), on a device page recording locks)
  'take-drum': { env: { drum: true, tracks: false, repeat: false }, start: { take: 'on', transport: 'running' } },
  'take-roll': { env: { drum: false, ...SHARED, repeat: false, firstTrack: false }, start: { take: 'on', transport: 'running' } },
  // (.. on TRACKS: the 808 Kit, its drums armed by the SEQ page, PLAY then REC there)
  'take-tracks': { env: { drum: true, tracks: false }, start: { page: 'TRACKS', take: 'on', transport: 'running', back: 'steps' } },
  // (once the focus moved, whether the page shown records is another page's data: not tested)
  'take-device': { env: { drum: true, tracks: false, liveRec: true }, start: { page: 'DEVICE', take: 'on', transport: 'running' },
    test: (c, k) => stateOf(k, c, 'away') === 'no' },
  // (S5: step record on <7PH's empty roll, on the 808 Kit's empty drum grid, there begun with the transport running)
  'steprec-roll': { env: { drum: false, ...SHARED, repeat: false, firstTrack: false, litPitch: false }, start: { page: 'STEPREC' } },
  'steprec-drum': { env: { drum: true, tracks: false, repeat: false }, start: { page: 'STEPREC' } },
  'steprec-quick': { env: { drum: true, tracks: false, repeat: false }, start: { page: 'STEPREC', help: 'quick' } },
  'steprec-live': { env: { drum: true, tracks: false, repeat: false }, start: { page: 'STEPREC', srun: 'running', transport: 'running' } },
  // (S4: <7PH's song 1: 12 entries of P02, P01 the selected row, entry 2 touched last; the same of P01; three of P01; none)
  song: { env: SONG_ENV, start: { page: 'SONG' }, test: songTest },
  'song-run': { env: SONG_ENV, start: { page: 'SONG', transport: 'running' }, test: songTest },
  'song-quick': { env: SONG_ENV, start: { page: 'SONG', help: 'quick' }, test: songTest },
  'song-row': { env: { ...SONG_ENV, w1Row: true, w2Row: true }, start: { page: 'SONG' }, test: songTest },
  'song-short': { env: { ...SONG_ENV, w2: false, w1Row: true, more: false }, start: { page: 'SONG' }, test: songTest },
  'song-empty': { env: { ...SONG_ENV, w1: false, w2: false, more: false }, start: { page: 'SONG' }, test: songTest },
  // (S3: ORACLE V; <7PH with two tracks; a patch with an FX drawer; learn mode)
  device: { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE' } },
  'device-quick': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE', help: 'quick' } },
  'device-run': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE', transport: 'running' } },
  'device-tracks': { env: { drum: false, ...SHARED, octBanks: false }, start: { page: 'DEVICE' } },
  'device-fx': { env: { drum: false, tracks: false, steps: false, octBanks: false, fxTarget: true }, start: { page: 'DEVICE' } },
  // (learn mode: once the focus moved, the row K2 picks is another page's, which the run does not know: not tested)
  // S7: Silver Box has a Delay on MEMORY. The two-track <7PH has no effect to open.
  menu: { env: { drum: false, tracks: false }, start: { page: 'MENU' } },
  'menu-quick': { env: { drum: false, tracks: true, memRow: false }, start: { page: 'MENU', help: 'quick' } },
  'menu-run': { env: { drum: false, tracks: true, memRow: false }, start: { page: 'MENU', transport: 'running' } },
  // (.. on SYSTEM > UPDATE: its rows that take a hold one turn away)
  'menu-update': { env: { drum: false, tracks: true, memRow: false }, start: { page: 'MENU', mpg: 'UPDATE' } },
  // (S8: ORACLE V's device page as the palette's host; <7PH in sandbox mode, the editor's LIVE kept coming)
  cards: { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'HOST' } },
  'cards-quick': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'HOST', help: 'quick' } },
  'cards-run': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'HOST', transport: 'running' } },
  sandbox: { env: { drum: false, tracks: true, octBanks: false }, start: { page: 'SANDBOX' } },
  'sandbox-quick': { env: { drum: false, tracks: true, octBanks: false }, start: { page: 'SANDBOX', help: 'quick' } },
  'device-learn': { env: { drum: false, tracks: false, octBanks: false }, start: { page: 'DEVICE', learn: 'knob' }, test: (c, k) => stateOf(k, c, 'away') === 'no' || stateOf(k, c, 'learn') !== 'knob' },
};
/** each chart's agreement runs: the fixtures it is driven from (the first is the default) */
export const RUNS: Record<string, string[]> = {
  mini: ['steps-drum'], 'S2/replace': ['tracks-replace'],
  'S3/performance': ['device', 'device-tracks', 'device-fx', 'device-learn'],
};
for (const g of Object.keys(GROUPS)) {
  const sx = g ? `/${g}` : '';
  const run = GROUPS[g].includes('PLAY');
  RUNS['S1' + sx] = ['steps-drum', 'steps-roll', ...(g === '' ? ['steps-drum-quick'] : []), ...(run ? ['steps-drum-run', 'steps-roll-run'] : [])];
  RUNS['S2' + sx] = ['tracks', 'tracks-multi', ...(g === '' ? ['tracks-quick'] : []), ...(run ? ['tracks-run'] : [])];
  RUNS['S1+S6' + sx] = ['take-drum', 'take-roll'];
  RUNS['S2+S6' + sx] = ['take-tracks'];
  RUNS['S3+S6' + sx] = ['take-device'];
  RUNS['S1+S5+S6' + sx] = ['steprec-drum', 'steprec-live'];
  RUNS['S5' + sx] = ['steprec-drum', 'steprec-roll', 'steprec-live', ...(g === '' ? ['steprec-quick'] : [])];
  RUNS['S4' + sx] = ['song', 'song-row', 'song-short', 'song-empty', ...(g === '' ? ['song-quick'] : []), ...(run ? ['song-run'] : [])];
  // The core lacks SAVE. Also exercise HOME + SAVE dismissing Quick Start in a group with both buttons.
  RUNS['S3' + sx] = ['device', 'device-tracks', 'device-fx', 'device-learn', ...(g === '' || g === 'verbs' ? ['device-quick'] : []), ...(run ? ['device-run'] : [])];
  RUNS['S7' + sx] = ['menu', 'menu-update', ...(g === '' ? ['menu-quick'] : []), ...(run ? ['menu-run'] : [])];
  RUNS['S8' + sx] = ['cards', 'sandbox', ...(g === '' ? ['cards-quick', 'sandbox-quick'] : []), ...(run ? ['cards-run'] : [])];
  RUNS['S1+S2' + sx] = ['steps-drum', 'tracks'];
}
/** a chart's own limit on the configurations its runs test (else the fixture's). S7 with a group whose run is too big to
 *  test every page (over 5 million transitions): one page of each kind (an area's first and a later page of settings,
 *  LEARN, PADS and UPDATE with their rows, MEMORY, INFO, GUIDE); its core and `play` runs test all seventeen */
const MENU_KINDS = new Set(['TEMPO', 'RECORD', 'LEARN', 'PADS', 'MEMORY', 'UPDATE', 'INFO', 'GUIDE']);
const CHART_TEST: Record<string, AgreeSpec['test']> = Object.fromEntries(['tempo', 'layers', 'keys', 'verbs', 'history'].map((g) => [`S7/${g}`,
  (c: Cfg, k: Compiled) => MENU_KINDS.has(stateOf(k, c, 'mpg'))]));
export const specOf = (fixture: string, chart = ''): AgreeSpec => {
  const spec = modernAgree(fixture, FIXTURES[fixture].env, FIXTURES[fixture].start);
  // An exit skips the usual field comparisons. Leaving TRACKS must not overwrite P01 either.
  if (fixture === 'tracks-replace') {
    for (const [name, seen] of Object.entries(spec.exits)) {
      if (name !== 'pattern replaced') spec.exits[name] = (a, b) => b.destination === 0 && seen(a, b);
    }
  }
  return { ...spec, test: FIXTURES[fixture].test ?? CHART_TEST[chart] };
};
