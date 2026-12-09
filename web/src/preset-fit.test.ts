// SPDX-License-Identifier: GPL-3.0-only
// A sound of today's factory engines taken as its factory patch when that patch added devices around the engines since
// (#1563, D-1248, preset-fit.ts aroundEngines through bringToSlot): Community's archived originals of today's engines
// against today's factory patches. And a palette scene loaded in place (#1481, applyScene, sceneFits).
import { beforeEach, describe, expect, it } from 'vitest';
import { FACTORY } from './assemblies';
import { drawers, effectsOf, insertAssembly, type AssemblyInst } from './assembly';
import { archivedOriginals } from './community-factory';
import { addUserPreset, applyPreset, currentValues, presetsOf, setFactoryPresets } from './device-presets';
import { setRows } from './fx-preset';
import { addModule, connect, newPatch, type Patch } from './patch';
import { DEFS } from './modules';
import { encodePatch, layout } from './patchbin';
import { applyEntry, applyScene, bringToSlot, paletteDevices, patchStructure, presetFit, sceneFits } from './preset-fit';
import { FM1_PRESETS } from './presets';
import { PRESET_VALUES_V2_MAX, type PaletteEntry } from './protocol';
import { rowOrder, structureOf } from './structure';

const mem = new Map<string, string>();
beforeEach(() => {
  mem.clear();
  (globalThis as { localStorage?: unknown }).localStorage = { getItem: (k: string) => mem.get(k) ?? null, setItem: (k: string, v: string) => void mem.set(k, v), removeItem: (k: string) => void mem.delete(k) };
  setFactoryPresets([]);
});

const encode = (p: Patch): Uint8Array => encodePatch(p);
/** Community's archived original `title` and today's factory patch of its name */
function pair(title: string): { sound: Patch; slot: Patch } {
  const o = archivedOriginals().find((x) => x.title === title)!;
  return { sound: o.patch(), slot: FM1_PRESETS[o.base]() };
}
const SAME = ['Monolith D v1.13', 'Sallen 20 v1.13', 'Wanderer v1.13', 'Io 4 v1.13', 'Vernon 100 v1.13', 'Cassia 1 v1.13', 'Canvas v1.13'];
const EARLIER = ['Oracle V v1.13', 'Expander S v1.13', 'Algo Four v1.13', 'Briefcase 3 v1.13'];

describe('a sound of today\'s engines on its factory patch with devices added around them (#1563)', () => {
  it.each(SAME)('%s: the factory patch, every effect it lacks off, an added Harmonizer off and an added track empty, reached by presets', (title) => {
    const { sound, slot } = pair(title);
    const r = bringToSlot(sound, slot, encode)!;
    expect(r?.around).toBeDefined();
    expect(patchStructure(r.patch)).toBe(patchStructure(slot));
    const added = new Set(r.patch.modules.filter((m) => !sound.modules.some((x) => x.id === m.id)).map((m) => m.id));
    for (const m of r.patch.modules.filter((x) => added.has(x.id))) {
      if (m.type === 'harm') expect(m.bypass).toBe(true);
      if (m.type === 'steps') expect([m.notes?.length ?? 0, m.patterns?.length ?? 0]).toEqual([0, 0]);
    }
    for (const d of drawers(r.patch)) for (const e of effectsOf(r.patch, d)) expect([e.name, !!e.bypass]).toEqual([e.name, true]);
    // (a 1.34 FM-1's 351 values: Cassia 1's drawer preset, with its factory Compressor since D-1682 and its Drive's dc row, holds 187)
    const fit = presetFit(r.patch, slot, title, encode, [], [], { maxValues: PRESET_VALUES_V2_MAX });
    expect('why' in fit ? fit.why : '').toBe('');
  });

  it.each(EARLIER)('%s, an earlier engine than the factory one, is not taken', (title) => {
    const { sound, slot } = pair(title);
    expect(bringToSlot(sound, slot, encode)).toBeNull();
  });

  it('says what it adds and what the factory patch still does otherwise', () => {
    const say = (title: string) => { const { sound, slot } = pair(title); const r = bringToSlot(sound, slot, encode)!; return { off: r.off, around: r.around, differs: r.differs }; };
    expect(say('Monolith D v1.13')).toEqual({ off: ['Drive', 'Chorus', 'Delay', 'Reverb'], around: ['Harmonizer off'], differs: undefined });
    expect(say('Io 4 v1.13')).toEqual({ off: ['Drive', 'Delay', 'Reverb'], around: ['Harmonizer off', 'track PATTERN empty'], differs: undefined });
    expect(say('Sallen 20 v1.13')).toEqual({ off: ['Drive', 'Chorus', 'Delay', 'Reverb'], around: [], differs: ['SWITCH on EDIT (was FX)'] });
    expect(say('Canvas v1.13')).toEqual({ off: ['Delay'], around: ['track PATTERN empty'], differs: ['Canvas › Env L/R curve 0.00 → 1.00', 'PULSER on EDIT (was FX)'] });
  });

  it('a slot whose Harmonizer is on: taken with it off, and presets cannot reach that, said', () => {
    const { sound, slot } = pair('Monolith D v1.13');
    slot.modules.find((m) => m.type === 'harm')!.bypass = false;
    const r = bringToSlot(sound, slot, encode)!;
    const fit = presetFit(r.patch, slot, 'Monolith D v1.13', encode);
    expect('why' in fit ? fit.why : '').toMatch(/Harmonizer/);
  });

  it('a slot with another module added besides them is not taken', () => {
    const { sound, slot } = pair('Monolith D v1.13');
    addModule(slot, DEFS.lfo, 0, 0);
    expect(bringToSlot(sound, slot, encode)).toBeNull();
  });
});

describe('a palette scene loaded in place (#1481)', () => {
  /** two Oracle V (heard on the output's l and r), both on user preset Warm1, Bright beside it; pattern 3 selected */
  function pair2(): { p: Patch; a: AssemblyInst; b: AssemblyInst } {
    const p = newPatch(DEFS);
    const out = p.modules.find((m) => m.type === 'output')!;
    const [a, b] = [0, 1].map((i) => {
      const x = insertAssembly(p, DEFS, FACTORY.find((d) => d.name === 'Oracle V')!, i * 400, 0);
      connect(p, DEFS, x.outputs[0], { module: out.id, port: DEFS.output.inputs[i].name });
      return x;
    });
    const s = structureOf(p, a), values = currentValues(p, a);
    addUserPreset(s, 'Warm1', values);
    addUserPreset(s, 'Bright', values.map((v, i) => (i === 0 ? v + 0.25 : v)));
    for (const x of [a, b]) applyPreset(p, x, presetsOf(p, x).find((q) => q.name === 'Warm1')!);
    p.modules.find((m) => m.type === 'fm1')!.seq = { pattern: 3 };
    return { p, a, b };
  }
  /** a scene naming assembly `asm` of `p` on preset `name` */
  const sceneOf = (p: Patch, asm: number, name: string): PaletteEntry => {
    const dev = layout(p).devs.findIndex((d) => d.asm === asm);
    return { slot: 0, pattern: 0, name: 'INIT', devices: [{ ...paletteDevices(p).find((d) => d.dev === dev)!, name }], scene: { name: 'DROP', atOnce: false } };
  };

  it('loads the device it names, values only; the device it does not name, the pattern and the song stay', () => {
    const { p, a, b } = pair2();
    const before = currentValues(p, a);
    const e = sceneOf(p, b.id, 'Bright');
    expect(applyScene(p, e)).toEqual([]);
    expect(b.preset).toBe('Bright');
    expect(a.preset).toBe('Warm1');
    expect(currentValues(p, a)).toEqual(before);
    expect(p.modules.find((m) => m.type === 'fm1')!.seq).toEqual({ pattern: 3 });
    // (applyEntry, a switch's, selects the entry's pattern instead)
    applyEntry(p, e);
    expect(p.modules.find((m) => m.type === 'fm1')!.seq?.pattern ?? 0).toBe(0);
  });
  it('loads a device on that preset\'s name again (its knob edits go); names what it cannot load; sceneFits counts the rest', () => {
    const { p, b } = pair2();
    const e = sceneOf(p, b.id, 'Warm1');
    const was = currentValues(p, b)[0];
    setRows(p, rowOrder(p, b).slice(0, 1), [was + 0.1]);
    expect(applyScene(p, e)).toEqual([]);
    expect(currentValues(p, b)[0]).toBeCloseTo(was);
    const lost: PaletteEntry = { ...e, devices: [...e.devices, { dev: 9, structure: 0x1234, pstructure: 0, name: 'ELSEWHERE' }, { ...e.devices[0], name: 'NO SUCH' }] };
    expect(sceneFits(p, lost)).toBe(1);
    expect(applyScene(p, lost)).toEqual(['ELSEWHERE', 'NO SUCH']);
  });
  it('keeps each Voicing\'s voices and unison, as the FM-1 does (it loads no patch for a scene, D-1800); its other rows load', () => {
    const { p, b } = pair2();
    const rows = rowOrder(p, b), values = currentValues(p, b);
    const at = (param: string) => rows.findIndex((r) => r.param === param && p.modules.find((m) => m.id === r.module)!.type === 'alloc');
    const [voices, unison, legato] = [at('voices'), at('unison'), at('legato')];
    const alloc = p.modules.find((m) => m.id === rows[voices].module)!;
    const was = { voices: values[voices], unison: values[unison], legato: values[legato] };
    expect(was.voices).toBeGreaterThan(1);
    addUserPreset(structureOf(p, b), 'Thin', values.map((v, i) => (i === voices ? Math.max(1, v - 1) : i === unison || i === legato ? 1 - Math.min(v, 1) : v)));
    expect(applyScene(p, sceneOf(p, b.id, 'Thin'))).toEqual([]);
    expect(b.preset).toBe('Thin');
    expect(alloc.params.voices).toBe(was.voices);
    expect(alloc.params.unison).toBe(was.unison);
    expect(alloc.params.legato).toBe(1 - Math.min(was.legato, 1));
    // (a PRESET turn, or a switch's patch load, sets them)
    applyPreset(p, b, presetsOf(p, b).find((q) => q.name === 'Thin')!);
    expect(alloc.params.voices).toBe(Math.max(1, was.voices - 1));
    expect(alloc.params.unison).toBe(1 - Math.min(was.unison, 1));
  });
});
