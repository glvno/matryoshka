// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { allModules, assemblyById, drawerOf, effectsOf } from './assembly';
import { browserLibrary } from './assembly-match';
import { renumber } from './drawer-align';
import { instruments, solveGroup } from './groove-pair';
import { addSharedEffects, taps } from './groove-sends';
import { swapInstrument, swapTracks } from './groove-swap';
import { keyFeed } from './key-routing';
import { DEFS } from './modules';
import { addModule, connect, usesInstanceSeed, validatePatch, type Patch } from './patch';
import { readFromFm1 } from './patch-reader';
import { encodePatch } from './patchbin';
import { deviceView } from './poly';

const choice = (name: string) => ({ name, minVoices: 1, keepFx: true });
const pair = () => solveGroup([{ ...choice('Basic Poly'), harmony: true, arp: true }, choice('Mono Lead')]).patch!;
function swap(p: Patch, track: number, name: string, restore?: Patch) {
  const result = swapInstrument(p, track, name, restore);
  if ('refusal' in result) throw new Error(`${name}: ${result.refusal}`);
  return result.patch;
}
const mod = (p: Patch, id: number) => p.modules.find(m => m.id === id)!;
const members = (p: Patch, card: number) => allModules(p, assemblyById(p, card)!).map(id => mod(p, id));
const sound = (p: Patch, id: number) => {
  const m = mod(p, id);
  return usesInstanceSeed(m.type) ? { ...m, seedIndex: m.seedIndex ?? deviceView(p).patch.modules.indexOf(m) } : m;
};
const sounds = (p: Patch, card: number) => allModules(p, assemblyById(p, card)!).map(id => sound(p, id));

describe('changing the instrument on a Steps track', () => {
  it('keeps both players, the mix and song, sends the new sound and reopens from the FM-1 binary', () => {
    const p = pair(), [a, b] = swapTracks(p);
    const [main, output] = p.modules;
    const buses = addSharedEffects(p, [a, b].map(t => ({ card: assemblyById(p, t.card)!, label: t.name })), main, output);
    const mixers = buses.map(bus => mod(p, bus.params[0].module));
    mixers[0].params.l1 = .43;
    mixers[1].params.l2 = .67;
    main.seq = { pattern: 1, song: 1, songs: [[{ pat: 1, shift: -2 }, { pat: 0, shift: 0 }]] };
    const steps = mod(p, a.track);
    steps.patterns = [{ notes: [{ at: 3, note: 67, len: 4, vel: 99 }], len: 12 }];
    steps.locks = [{ at: 1, module: a.track, param: 'gate', value: .5 }];
    const original = structuredClone(p);
    const next = swap(p, a.track, 'Io 4');
    expect(p).toEqual(original);
    const [after, other] = swapTracks(next);
    expect(after).toMatchObject({ track: a.track, name: 'Io 4', canonical: 'Io 4' });
    expect(other).toEqual(b);
    expect(sounds(next, b.card)).toEqual(sounds(p, b.card));
    for (const m of [main, output, steps, mod(p, b.track), ...mixers, ...p.modules.filter(m => m.type === 'harm' || m.type === 'arp')])
      expect(sound(next, m.id)).toEqual(sound(p, m.id));
    const arp = next.modules.find(m => m.type === 'arp')!;
    const allocs = members(next, after.card).filter(m => m.type === 'alloc');
    expect(allocs.map(m => keyFeed(next, m)?.id)).toEqual([arp.id, arp.id]);
    expect(next.cables.some(c => c.to.module === arp.id && c.to.port === 'clk')).toBe(true);
    for (const bus of buses) {
      expect(sounds(next, bus.id)).toEqual(sounds(p, bus.id));
      const mixer = bus.params[0].module;
      const feeds = (patch: Patch, port: string) => patch.cables.filter(c => c.to.module === mixer && c.to.port === port);
      expect(feeds(next, 'in2')).toEqual(feeds(p, 'in2'));
      expect(feeds(next, 'in1').map(c => ({ from: c.from, gain: c.gain ?? 1 }))).toEqual(taps(next, assemblyById(next, after.card)!, output));
      expect(assemblyById(next, bus.id)!.params[0].label).toBe('Io 4');
    }
    const opened = validatePatch(JSON.parse(JSON.stringify(next)), DEFS);
    const binary = encodePatch(opened, false, 0, 1);
    const read = readFromFm1(binary, { name: opened.name, library: browserLibrary() });
    expect(read?.exact).toBe(true);
    expect(swapTracks(read!.patch).map(t => t.refusal)).toEqual([undefined, undefined]);
    expect(read!.patch.modules.find(m => m.type === 'fm1')?.seq?.songs).toEqual(main.seq.songs);
    expect(read!.patch.modules.find(m => m.type === 'steps')?.patterns?.[0]?.notes).toEqual(steps.patterns[0]!.notes);
  });

  it('sets aside only instrument moves, restores them even across id collisions without undoing later edits', () => {
    const p = pair(), [a, b] = swapTracks(p);
    const old = members(p, a.card).find(m => m.type === 'alloc')!;
    old.params.voices = 2;
    renumber(p, new Map([[old.id, 500]]), new Map());
    const lock = { at: 2, module: old.id, param: 'voices', value: 1 };
    const keep = { at: 1, module: a.track, param: 'gate', value: .4 };
    mod(p, a.track).locks = [keep, lock];
    mod(p, b.track).patterns = [{ locks: [{ ...lock, motion: 2 }] }];
    const snapshot = structuredClone(p);
    const next = swap(p, a.track, 'Silver Box');
    expect(mod(next, a.track).locks).toEqual([keep]);
    expect(mod(next, b.track).patterns).toEqual([{}]);
    const changed = swapTracks(next)[0];
    const stock = solveGroup([choice('Silver Box')]).patch!;
    expect(effectsOf(next, drawerOf(next, changed.card)!).map(e => e.name)).toEqual(
      effectsOf(stock, drawerOf(stock, swapTracks(stock)[0].card)!).map(e => e.name));
    addModule(next, DEFS.scope, 0, 0);
    const extra = addModule(next, DEFS.osc, 0, 0);
    extra.id = old.id;
    mod(next, a.track).notes = [{ at: 12, note: 45, len: 2, vel: 77 }];
    mod(next, b.track).params.gate = .36;
    const back = swap(next, a.track, a.name, p);
    const restored = members(back, swapTracks(back)[0].card).find(m => m.type === 'alloc')!;
    expect(restored.params.voices).toBe(2);
    expect(restored.id).not.toBe(extra.id);
    expect(mod(back, a.track).locks).toEqual([keep, { ...lock, module: restored.id }]);
    expect(mod(back, b.track).patterns?.[0]?.locks).toEqual([{ ...lock, module: restored.id, motion: 2 }]);
    expect(mod(back, a.track).notes).toEqual(mod(next, a.track).notes);
    expect(mod(back, b.track).params.gate).toBe(.36);
    expect(sound(back, extra.id)).toEqual(sound(next, extra.id));
    expect(p).toEqual(snapshot);
  });

  it('keeps duplicate labels distinct and refuses a kit on a melodic track or a custom external route', () => {
    const p = solveGroup([choice('808 Kit'), choice('Mono Lead'), choice('Mono Lead')]).patch!;
    const [kit, lead, second] = swapTracks(p);
    expect(kit.drums).toBe(true);
    expect(second).toMatchObject({ name: 'Mono Lead 2', canonical: 'Mono Lead' });
    expect(swapInstrument(p, kit.track, 'Basic Poly')).toHaveProperty('refusal');
    expect(swapInstrument(p, lead.track, '909 Kit')).toHaveProperty('refusal');
    const source = addModule(p, DEFS.osc, 0, 0);
    const member = members(p, lead.card).find(m => m.type === 'osc')!;
    expect(connect(p, DEFS, { module: source.id, port: 'out' }, { module: member.id, port: 'pitch' })).toBe(true);
    expect(swapInstrument(p, lead.track, 'Basic Poly')).toHaveProperty('refusal');
    expect(swapTracks(p)[2].refusal).toBeUndefined();
    const mix = pair(), arp = mix.modules.find(m => m.type === 'arp')!;
    const before = swapTracks(mix)[0];
    expect(connect(mix, DEFS, { module: mix.modules[0].id, port: 'clock' }, { module: arp.id, port: 'clk' })).toBe(true);
    expect(swapInstrument(mix, before.track, 'Io 4')).toHaveProperty('refusal');
  });

  it('changes just one of two matching parts on a builder mix with shared effects', () => {
    const p = solveGroup(['Monolith D', 'Monolith D', 'Hera 6', 'Verona Drum 1'].map(name =>
      ({ name, minVoices: name === 'Hera 6' ? 8 : 1, keepFx: false }))).patch!;
    const [first, second, keys, kit] = swapTracks(p);
    const next = swap(p, second.track, 'Mono Lead');
    expect(swapTracks(next).map(t => t.canonical)).toEqual([first.canonical, 'Mono Lead', keys.canonical, kit.canonical]);
    for (const t of [first, keys, kit]) expect(sounds(next, t.card)).toEqual(sounds(p, t.card));
    expect(next.assemblies?.filter(a => a.params[0]?.head === 'sends').map(a => a.params[1].label)).toEqual(['Mono Lead', 'Mono Lead']);
  });

  it('can take each pitched instrument and swap it out again, including external matrix wiring', () => {
    const p = pair(), [{ track }] = swapTracks(p);
    for (const { name } of instruments().filter(i => i.harmony && !i.drums)) {
      const next = swap(p, track, name);
      const [info] = swapTracks(next);
      expect(info.canonical, name).toBe(name);
      const back = swap(next, track, 'Basic Poly');
      expect(back.modules.filter(m => m.type === 'matrix'), name).toEqual([]);
    }
  });
});
