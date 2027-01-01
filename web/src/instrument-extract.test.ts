// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { allModules, assembliesOf, drawerOf, effectsOf, insertAssembly, parentOf, validateAssemblyDef } from './assembly';
import poly from './assemblies/basic-poly.json';
import lead from './assemblies/mono-lead.json';
import { renumber } from './drawer-align';
import { addDrawer, insertEffect } from './fx-drawer';
import { wire } from './groove-kits';
import { extractAssembly, extractInstrument, sharedInstrumentTracks, type Extraction } from './instrument-extract';
import { keyFeed } from './key-routing';
import { DEFS } from './modules';
import { addModule, emptyPatch, newPatch, validatePatch, type Patch } from './patch';
import { deviceView } from './poly';
import { factoryWithPatterns, FM1_PRESETS } from './presets';
import { structureOf } from './structure';

function sound(result: Extraction) {
  if ('refusal' in result) throw new Error(result.refusal);
  return result.source;
}
const root = (p: Patch) => assembliesOf(p).find(a => !parentOf(p, a.id))!;
const track = (p: Patch) => p.modules.find(m => m.type === 'steps')!;

function layers() {
  const p = newPatch(DEFS, 'Split');
  const [main, out] = p.modules, steps = addModule(p, DEFS.steps, 300, 20);
  wire(p, main.id, 'keys', steps.id, 'keys');
  const cards = [poly, lead].map((raw, i) => {
    const a = insertAssembly(p, DEFS, validateAssemblyDef(structuredClone(raw), DEFS), 600, i * 500);
    wire(p, steps.id, 'keys', a.inputs[0].module, 'keys');
    wire(p, a.outputs[0].module, a.outputs[0].port, out.id, i ? 'r' : 'l');
    return a;
  });
  return { p, steps, cards };
}

describe('extracting a portable instrument', () => {
  it.each(['808 Kit', '909 Kit', 'Verona Drum 1', 'Meridian 8', 'Scrounge'])('keeps %s playable on one empty grid', name => {
    const p = factoryWithPatterns(name), t = track(p), original = structuredClone(p);
    const result = extractInstrument(p, t.id), source = sound(result);
    expect(result).toMatchObject({ kind: 'kit' });
    expect(source.modules.filter(m => m.type === 'steps')).toHaveLength(1);
    const lane = track(source);
    expect(lane.notes?.length ?? 0).toBe(0);
    expect(lane.patterns).toBeUndefined();
    expect(lane.locks).toBeUndefined();
    expect(lane.factoryPatterns).toBeUndefined();
    expect(keyFeed(source, lane)?.type).toBe('fm1');
    const card = root(source), ids = allModules(p, card);
    const maps = source.modules.filter(m => m.type === 'drummap');
    expect(maps).toEqual(p.modules.filter(m => m.type === 'drummap' && ids.includes(m.id)));
    for (const map of maps) expect(keyFeed(source, map)).toBe(lane);
    if (ids.includes(t.id)) {
      expect(lane.map).toEqual(t.map);
      expect(lane.range).toEqual(t.range);
      expect(source.cables.filter(c => c.to.module === lane.id && c.to.port !== 'keys'))
        .toEqual(p.cables.filter(c => c.to.module === t.id && c.to.port !== 'keys'));
    }
    if (name === 'Scrounge') {
      for (let i = 2; i <= 7; i++) {
        const gate = source.cables.find(c => c.from.module === maps[0].id && c.from.port === `g${i}` && c.to.port === 'gate')!;
        expect(source.cables).toContainEqual({ from: { module: maps[0].id, port: `v${i}` }, to: { module: gate.to.module, port: 'p1' } });
      }
    }
    expect(source.modules.some(m => ['arp', 'harm', 'nout'].includes(m.type) || m.seq)).toBe(false);
    expect(structureOf(validatePatch(structuredClone(source), DEFS), card)).toBe(structureOf(source, card));
    expect(p).toEqual(original);
  });

  it('retains the poly voice and drawer while stripping the track, players, panel, mix and song settings', () => {
    const p = FM1_PRESETS['Oracle V'](), t = track(p), main = p.modules.find(m => m.type === 'fm1')!;
    main.params.tempo = 183;
    main.seq = { pattern: 1, song: 1, songs: [[{ pat: 0, shift: 1 }]] };
    Object.assign(t, { trackLevel: 22, trackKey: 7, notes: [{ at: 0, len: 1, note: 58, vel: 96 }],
      locks: [{ at: 0, module: t.id, param: 'gate', value: .8 }], patterns: [{ len: 8 }] });
    p.notes = 'song notes';
    const source = sound(extractInstrument(p, t.id)), lane = track(source);
    expect(lane.trackLevel).toBeUndefined();
    expect(lane.trackKey).toBeUndefined();
    expect(lane.notes).toBeUndefined();
    expect(lane.locks).toBeUndefined();
    expect(lane.patterns).toBeUndefined();
    expect(source.notes).toBeUndefined();
    expect(source.modules.some(m => m.type === 'arp' || m.type === 'harm' || m.seq)).toBe(false);
    expect(keyFeed(source, lane)?.params.tempo).not.toBe(183);
    const before = drawerOf(p, root(p).id)!, after = drawerOf(source, root(source).id)!;
    expect(effectsOf(source, after)).toEqual(effectsOf(p, before));
    expect(deviceView(source).groups.map(g => g.cfg)).toEqual(deviceView(p).groups.map(g => g.cfg));
    expect(deviceView(source).groups.every(g => g.src === lane.id)).toBe(true);
    expect(source.cables.some(c => c.from.port === 'mod')).toBe(true);
    expect(source.modules.find(m => m.type === 'alloc')).not.toBe(p.modules.find(m => m.type === 'alloc'));
  });

  it('wraps separate layers without losing their controls or stereo routing', () => {
    const { p, steps, cards } = layers();
    const source = sound(extractInstrument(p, steps.id));
    const top = root(source);
    expect(top.children).toEqual(cards.map(a => a.id));
    for (const card of cards) for (const r of card.params) expect(top.params).toContainEqual(expect.objectContaining(r));
    const output = source.modules.find(m => m.type === 'output')!;
    expect(source.cables.filter(c => c.to.module === output.id).map(c => [c.from.module, c.to.port]))
      .toEqual([[cards[0].outputs[0].module, 'l'], [cards[1].outputs[0].module, 'r']]);
    expect(deviceView(source).groups.map(g => g.src)).toEqual([steps.id, steps.id]);
  });

  it('groups a loose voice and brings along its modulation, not the shared Output drawer', () => {
    const p = newPatch(DEFS), [main, out] = p.modules;
    const [t, a, osc, amp, mod] = ['steps', 'alloc', 'osc', 'vca', 'lfo'].map((type, i) => addModule(p, DEFS[type], i * 300, 250));
    wire(p, main.id, 'keys', t.id, 'keys');
    wire(p, t.id, 'keys', a.id, 'keys');
    wire(p, a.id, 'pitch', osc.id, 'pitch');
    wire(p, a.id, 'gate', amp.id, 'cv');
    wire(p, mod.id, 'out', osc.id, 'p1');
    wire(p, osc.id, 'out', amp.id, 'in');
    wire(p, amp.id, 'out', out.id, 'l');
    insertEffect(p, addDrawer(p, 'output'), { type: 'shape' });
    const source = sound(extractInstrument(p, t.id));
    expect(new Set(root(source).modules)).toEqual(new Set([a.id, osc.id, amp.id, mod.id]));
    expect(source.modules.some(m => m.type === 'shape')).toBe(false);
    expect(root(source).params.some(r => r.module === osc.id && r.param === 'wave')).toBe(true);
  });

  it('makes an unwired library assembly playable but rejects an output disconnected from keys', () => {
    const p = emptyPatch(), card = insertAssembly(p, DEFS, validateAssemblyDef(structuredClone(poly), DEFS), 0, 0);
    const source = sound(extractAssembly(p, card.id));
    expect(keyFeed(source, track(source))?.type).toBe('fm1');
    expect(deviceView(source).groups[0].src).toBe(track(source).id);
    expect(source.cables.filter(c => c.from.module === card.outputs[0].module).map(c => c.to.port)).toEqual(['l', 'r']);
    p.cables = p.cables.filter(c => c.from.module !== card.inputs[0].module);
    expect(extractAssembly(p, card.id)).toMatchObject({ refusal: expect.stringMatching(/audio output/) });
  });

  it('names an outside modulation cable rather than silently taking it or altering the original', () => {
    const { p, steps, cards } = layers();
    const mod = addModule(p, DEFS.lfo, 0, 0);
    mod.name = 'Shared wobble';
    const input = cards[0].inputs[1];
    wire(p, mod.id, 'out', input.module, input.port);
    const before = structuredClone(p);
    expect(extractInstrument(p, steps.id)).toMatchObject({ refusal: expect.stringMatching(/Shared wobble.*out.*cv/) });
    const built = sound(extractInstrument(p, steps.id, 'canvas'));
    expect(allModules(built, root(built))).toContain(mod.id);
    expect(p).toEqual(before);
  });

  it('suggests matching wiring under new names, ids and values, never a namesake with a different cable', () => {
    const { p, steps } = layers();
    const source = sound(extractInstrument(p, steps.id));
    const renamed = structuredClone(p);
    renamed.name = 'Another song';
    for (const card of assembliesOf(renamed)) card.name = card.label = 'Clone';
    renamed.modules.find(m => m.type === 'osc')!.params.wave = 2;
    renumber(renamed, new Map(renamed.modules.map(m => [m.id, m.id + 100])), new Map());
    const other = structuredClone(p);
    const osc = other.modules.find(m => m.type === 'osc')!;
    wire(other, osc.id, 'out', other.modules.find(m => m.type === 'vca')!.id, 'in');
    expect(sharedInstrumentTracks(source, [other, renamed])).toEqual([{ patch: renamed, track: steps.id + 100 }]);
  });
});
