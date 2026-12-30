// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { assemblyById, assemblyOf } from './assembly';
import { browserLibrary } from './assembly-match';
import { instruments, solveGroup, stockPart } from './groove-pair';
import { swapInstrument, swapTracks } from './groove-swap';
import { keyFeed } from './key-routing';
import { DEFS } from './modules';
import { validatePatch, type Patch } from './patch';
import { readFromFm1 } from './patch-reader';
import { encodePatch } from './patchbin';
import { deviceView } from './poly';
import { noteWords } from './track';

const steps = (p: Patch) => p.modules.find(m => m.type === 'steps')!;
const maps = (p: Patch) => p.modules.filter(m => m.type === 'drummap');
const hit = (note: number, at = 0) => ({ note, at, vel: 100, len: 1 });
function swap(p: Patch, name: string, restore?: Patch) {
  const result = swapInstrument(p, steps(p).id, name, restore);
  if ('refusal' in result) throw new Error(`${name}: ${result.refusal}`);
  return result;
}
function reopened(p: Patch) {
  const json = validatePatch(JSON.parse(JSON.stringify(p)), DEFS);
  const read = readFromFm1(encodePatch(json, false, 0, 1), { name: p.name, library: browserLibrary() })!;
  expect(read.exact).toBe(true);
  return read.patch;
}
/** Only wired gates can play a sound. Some unused rows still have default pitches. */
function keys(p: Patch) {
  return maps(p).flatMap(m => Array.from({ length: 8 }, (_, i) => i + 1)
    .filter(i => p.cables.some(c => c.from.module === m.id && c.from.port === `g${i}`))
    .map(i => m.params[`n${i}`]));
}

describe('changing a drum kit', () => {
  it('keeps all patterns, song, secondary triggers, accent and Steps locks through external and embedded binary reopens', () => {
    const p = stockPart('909 Kit', false)!, track = steps(p), main = p.modules[0];
    track.notes = [hit(53), hit(54), hit(55), hit(56), hit(65), hit(69), hit(72)];
    track.patterns = [null, { len: 12, rate: 3, swing: 60, notes: [{ ...hit(59), chance: 45, micro: -5 },
      { ...hit(63), cond: 65, flam: true }, { ...hit(68), ratchet: 3 }, hit(72)] }];
    track.locks = [{ module: track.id, at: 3, param: 'gate', value: .5 }];
    main.seq = { pattern: 2, song: 1, songs: [[{ pat: 2, shift: -1 }, { pat: 0, shift: 0 }]] };
    const original = structuredClone(p);
    const { patch, parked } = swap(p, 'Light Kit');
    expect(parked).toBe(7);
    expect(steps(patch).id).toBe(track.id);
    expect(assemblyOf(patch, track.id)).toBeUndefined();
    expect(keys(patch)).toEqual([53, 55, 57, 59, 60]);
    expect(p).toEqual(original);
    const light = reopened(patch);
    const intermediate = swap(light, '808 Kit').patch;
    expect(keys(intermediate)).not.toContain(69); // crash, not high tom
    expect(maps(intermediate)[1].params.n2).toBe(65);
    expect(maps(intermediate)[1].params.n4).toBe(72);
    const back = reopened(swap(reopened(intermediate), '909 Kit').patch);
    expect(keys(back)).toEqual(keys(p));
    expect(assemblyOf(back, steps(back).id)).toBe(assemblyOf(back, maps(back)[0].id));
    for (const q of [light, back]) {
      const t = steps(q);
      expect(noteWords(t.notes)).toEqual(noteWords(track.notes));
      expect(t.patterns).toEqual(track.patterns);
      expect(t.locks).toMatchObject([{ module: t.id, at: 3, param: 'gate', value: .5 }]);
      expect(q.modules.find(m => m.type === 'fm1')?.seq?.songs).toEqual(main.seq.songs);
      for (const m of maps(q)) expect(keyFeed(q, m)).toBe(t);
    }
  });

  it('does not let a matching pitch substitute a different sound, even on an unused row', () => {
    const p = stockPart('808 Kit', false)!;
    steps(p).notes = [hit(53), hit(62), hit(65), hit(69), hit(71), hit(72)];
    const next = swap(p, '909 Kit');
    expect(next.parked).toBe(2);
    expect(keys(next.patch)).not.toContain(65);
    expect(keys(next.patch)).not.toContain(71);
    expect(maps(next.patch)[0].params.n8).toBe(69);
    const light = stockPart('Light Kit', false)!;
    maps(light)[0].params.n7 = 36; // unused duplicate of the wired kick
    steps(light).notes = [hit(36), hit(37), hit(45), hit(53), hit(56), hit(57)];
    for (const name of ['Drum Kit', '909 Kit']) {
      const q = swap(light, name).patch;
      expect(keys(q).filter(k => steps(light).notes!.some(n => n.note === k))).toEqual([36]);
    }
    const verona = stockPart('Verona Drum 1', false)!;
    steps(verona).notes = [hit(53), hit(55), hit(57), hit(60), hit(62), hit(65), hit(67)];
    expect(keys(swap(verona, 'Light Kit').patch).slice(0, 4)).toEqual([53, 60, 65, 67]);
    expect(keys(swap(verona, 'Light Kit').patch)).not.toContain(62);
  });

  it('preserves later edits without reactivating an ambiguous hit on a target-only row', () => {
    const p = stockPart('Light Kit', false)!;
    const b = swap(p, 'Drum Kit').patch, cowbell = maps(b)[0].params.n8;
    steps(b).patterns = [null, { notes: [{ ...hit(cowbell, 3), micro: -1 }] }];
    const a = swap(b, 'Light Kit').patch;
    expect(steps(a).patterns).toEqual(steps(b).patterns);
    expect(keys(a)).not.toContain(cowbell);
    expect(swapInstrument(a, steps(a).id, 'Drum Kit')).toHaveProperty('refusal');
    steps(a).notes = [hit(36), hit(39)];
    const again = swap(a, 'Drum Kit', b).patch;
    expect(keys(again)).toContain(cowbell);
    expect(steps(again).notes).toEqual(steps(a).notes);
    steps(a).patterns![1]!.notes![0].micro = 1;
    expect(swapInstrument(a, steps(a).id, 'Drum Kit', b)).toHaveProperty('refusal');
  });

  it('refuses lost layout identity, custom assignments, changing sounds, locks and an entirely silent result', () => {
    const p = stockPart('808 Core', false)!, q = reopened(swap(p, 'Light Kit').patch);
    const [t] = swapTracks(q), card = assemblyById(q, t.card)!, name = card.label;
    for (const label of [name.slice(0, -1), 'Renamed', 'Light Kit', 'LITE@VER']) {
      card.label = label;
      expect(swapInstrument(q, t.track, '808 Core')).toHaveProperty('refusal');
    }
    card.label = name;
    maps(q)[0].params.n1 = 55;
    expect(swapInstrument(q, t.track, '808 Core')).toHaveProperty('refusal');
    const kit = stockPart('808 Kit', false)!, s = steps(kit);
    const selector = kit.assemblies!.flatMap(a => a.params).find(r => r.label === 'clap/maraca')!;
    const m = kit.modules.find(m => m.id === selector.module)!;
    m.params.pos = 2;
    expect(swapInstrument(kit, s.id, '909 Kit')).toHaveProperty('refusal');
    m.params.pos = 1;
    s.patterns = [{ locks: [{ at: 1, module: m.id, param: 'pos', value: 2 }] }];
    expect(swapInstrument(kit, s.id, '909 Kit')).toHaveProperty('refusal');
    delete s.patterns;
    s.params.swing = 62;
    expect(swapInstrument(kit, s.id, '909 Kit')).toHaveProperty('refusal');
    s.params.swing = 50;
    s.notes = [hit(65), hit(71), hit(72)];
    expect(swapInstrument(kit, s.id, '909 Kit')).toHaveProperty('refusal');
  });

  it('keeps the track in order and does not change another player', () => {
    const p = solveGroup(['Light Kit', 'Mono Lead'].map(name => ({ name, minVoices: 1, keepFx: true }))).patch!;
    const tracks = (p: Patch) => p.modules.filter(m => m.type === 'steps');
    const next = swap(p, '808 Core').patch;
    expect(tracks(next).map(m => m.id)).toEqual(tracks(p).map(m => m.id));
    // The other player moves in the device graph. Its saved seed must
    // still resolve to the original position, not its new array index.
    const player = (patch: Patch) => {
      const track = tracks(patch)[1];
      return { ...track, seedIndex: track.seedIndex ?? deviceView(patch).patch.modules.indexOf(track) };
    };
    expect(player(next)).toEqual(player(p));
    expect(assemblyOf(next, steps(next).id)).toBe(assemblyOf(next, maps(next)[0].id));
    const back = swap(next, 'Light Kit', p).patch;
    expect(tracks(back)).toEqual(tracks(p));
  });

  it('covers every builder kit and refuses unconfirmed matches without folding rows together', () => {
    const names = instruments().filter(i => i.drums).map(i => i.name);
    for (const a of names) {
      const p = stockPart(a, false)!;
      expect(swapTracks(p)[0].refusal, a).toBeUndefined();
      steps(p).notes = keys(p).sort((a, b) => a - b).map(k => hit(k));
      for (const b of names) if (a !== b) {
        const pair = `${a} to ${b}`;
        if ([a, b].some(n => n === 'Perun 4' || n === 'Meridian 8')) {
          expect(swapInstrument(p, steps(p).id, b), pair).toHaveProperty('refusal');
          continue;
        }
        const q = swap(p, b).patch, pitches = keys(q);
        expect(new Set(pitches).size, pair).toBe(pitches.length);
        expect(pitches[0], pair).toBe(keys(p)[0]);
        const back = swap(q, a).patch;
        expect(keys(back), pair).toEqual(keys(p));
        expect(steps(back).notes, pair).toEqual(steps(p).notes);
      }
    }
  });
});
