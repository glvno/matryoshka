// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { allModules, assemblyById, drawers, effectsOf, parentOf, rackOf } from './assembly';
import { applyPreset } from './device-presets';
import { Engine } from './engine';
import { buildSelectedFactoryBank, factoryFile } from './factory-bank';
import { compactFactory, factoryEffectMask, factoryInstrument } from './factory-instrument';
import { browserLibrary } from './assembly-match';
import { parseBinary } from './bin-parse';
import { readFromFm1 } from './patch-reader';
import { deviceView } from './poly';
import { factoryRackPresets } from './factory-presets';
import { drawerScope } from './fx-preset';
import { drawerPresetInfo } from './fx-preset-format';
import { encodePatch, FORMAT_CABLE16 } from './patchbin';
import type { Patch } from './patch';

const shipped = import.meta.glob<Patch>('../presets/[0-9]*.json', { eager: true, import: 'default' });
const bank = buildSelectedFactoryBank();
const parts = buildSelectedFactoryBank({ instruments: true });

function render(p: Patch): Float32Array {
  const engine = new Engine(48000);
  engine.load(p);
  engine.transport(true);
  for (const note of [53, 60, 64]) engine.noteOn(note, 100 / 127);
  const audio = new Float32Array(4096);
  for (let i = 0; i < audio.length; i += 256) engine.render(audio.subarray(i, i + 128), audio.subarray(i + 128, i + 256));
  return audio;
}

describe('factory instrument parts', () => {
  const projected = bank.flatMap(({ name, patch }) => {
    const compact = compactFactory(patch);
    return compact === patch ? [] : [[name, patch, compact] as const];
  });
  it.each(projected)('%s keeps every page and preset row and rebuilds the editable card from both factory encodings', (name, patch, compact) => {
    const library = browserLibrary();
    const controls = (p: Patch) => {
      const ids = deviceView(p, true).patch.modules.map(m => m.id);
      // Compare the same representation of repeated page names (format 77).
      const b = parseBinary(encodePatch(p, true, FORMAT_CABLE16))!;
      const target = ([i, par]: [number, number]) => [ids[i], par];
      return {
        pages: b.devices.map(d => d.pages.map(pg => ({ ...pg, display: ids[pg.display], rows: pg.rows.map(r => ({
          ...r, module: ids[r.module], also: r.also.map(target),
        })) }))),
        cards: b.extras.map(x => [x.structure, x.rows.map(target)]),
      };
    };
    expect(controls(compact)).toEqual(controls(patch));
    for (const p of [patch, compact]) {
      const bin = encodePatch(p, true);
      const read = readFromFm1(bin, { name, library })!;
      expect(read.exact).toBe(true);
      expect(read.recognised).toBe(read.devices);
      expect(read.patch.modules.filter(m => m.foldScale)).toHaveLength(p.modules.filter(m => m.foldScale).length);
      expect(encodePatch(read.patch, true)).toEqual(bin);
    }
  });

  it('keeps a folded Scale as a real module as soon as a lock, MIDI binding or cable needs it', () => {
    const p = compactFactory(structuredClone(bank.find(c => c.name === 'Hera 6')!.patch));
    const m = p.modules.find(x => x.foldScale)!;
    const runs = () => deviceView(p, true).patch.modules.some(x => x.id === m.id);
    expect(runs()).toBe(false);
    const track = p.modules.find(x => x.type === 'steps')!;
    track.locks = [{ at: 0, module: m.id, param: 'gain', value: 0.5 }];
    expect(runs()).toBe(true);
    delete track.locks;
    p.midiLearn = [{ src: 2, module: m.id, param: 'gain' }];
    expect(runs()).toBe(true);
    delete p.midiLearn;
    const input = p.cables.find(c => c.to.module === m.id)!;
    input.gain = 0.75;
    expect(runs()).toBe(true);
    delete input.gain;
    expect(runs()).toBe(false);
  });
  it.each(bank.map(({ name }, i) => [name, i] as const))('%s plays standalone and as a part', (name, i) => {
    const { patch } = bank[i];
    const slot = shipped[`../presets/${factoryFile(i, name)}`];
    expect(encodePatch(patch, true)).toEqual(encodePatch(slot, true));
    const imported = factoryInstrument(slot);
    const inserts = new Set(drawers(slot).flatMap(d => allModules(slot, d)));
    expect(imported.modules).toEqual(slot.modules.filter(m => !inserts.has(m.id)));
    expect(factoryEffectMask(slot)).toBe(0);
    const audio = render(slot);
    for (const part of [parts[i].patch, imported]) {
      expect(part.name).toBe(name);
      expect(part.modules.map(m => m.type)).toEqual(imported.modules.map(m => m.type));
      expect(rackOf(part).effects).toEqual([]);
      expect(drawers(part).map(d => d.drawer)).toEqual(drawers(slot).map(d => d.drawer));
      expect(render(part).every((sample, j) => sample === audio[j])).toBe(true);
    }
  });

  it('recalls a factory sound into the empty drawer and keeps its active inserts at their preset settings', () => {
    const p = factoryInstrument(bank.find(c => c.name === 'Monolith D')!.patch);
    const drawer = drawers(p)[0], card = parentOf(p, drawer.id)!;
    const scope = drawerScope(p, card)!;
    const preset = factoryRackPresets().find(x => x.name === 'Glide Lead' && drawerPresetInfo(x)?.baseStructure === scope.base)!;
    expect(applyPreset(p, card, preset, true)).toBe(true);
    expect(factoryEffectMask(p)).toBe(0b01101); // Drive, Delay, Reverb; not Chorus or Compressor
    const part = factoryInstrument(p);
    const kept = effectsOf(part, drawers(part)[0]);
    expect(kept.map(e => e.label)).toEqual(['Drive', 'Delay', 'Reverb']);
    expect(drawerScope(part, assemblyById(part, card.id)!)!.base).toBe(scope.base);
    for (const e of kept) for (const id of allModules(part, e))
      expect(part.modules.find(m => m.id === id)).toEqual(p.modules.find(m => m.id === id));
    expect(effectsOf(p, drawer)).toHaveLength(5);
  });
});
