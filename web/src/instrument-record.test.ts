// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { parentOf } from './assembly';
import { applyPreset, capturePreset, currentValues } from './device-presets';
import { addDrawer, insertEffect } from './fx-drawer';
import { wire } from './groove-kits';
import { stockPart } from './groove-pair';
import { instrumentRoute } from './groove-swap';
import { assignInstrument } from './instrument-assign';
import { extractInstrument } from './instrument-extract';
import { planInstrumentSave, portableInstruments } from './instrument-library';
import { instrumentRecord, readInstrumentRecord, requiredSamples } from './instrument-record';
import { DEFS } from './modules';
import { addModule, newPatch, type Patch } from './patch';
import type { PortableInstrument } from './portable-instrument';
import { FM1_PRESETS } from './presets';
import { rowOrder } from './structure';

beforeEach(() => {
  const mem = new Map<string, string>();
  vi.stubGlobal('localStorage', {
    getItem: (key: string) => mem.get(key) ?? null,
    setItem: (key: string, value: string) => mem.set(key, value),
  });
});
afterEach(() => { vi.unstubAllGlobals(); });

const steps = (p: Patch) => p.modules.find(m => m.type === 'steps')!;
const root = (p: Patch) => p.assemblies!.find(a => !parentOf(p, a.id) && !a.drawer)!;
function sound(p: Patch): PortableInstrument {
  const result = extractInstrument(p, steps(p).id);
  if ('refusal' in result) throw new Error(result.refusal);
  const { source, kind } = result;
  const id = root(source).instrument = 'u:glass';
  return { format: 'matryoshka-instrument', version: 1, id, revision: 7, name: 'Glass', source, kind, presets: [] };
}

function saveAndAssign(i: PortableInstrument) {
  const read = readInstrumentRecord(instrumentRecord(i));
  expect(read.instrument).toMatchObject({ id: i.id, revision: 7, name: 'Glass', kind: i.kind });
  expect(root(read.instrument.source).instrument).toBe(i.id);
  planInstrumentSave(read.instrument, [], () => { throw new Error('No projects yet'); }).commit();
  const [saved] = portableInstruments();
  expect(saved.presets.map(x => x.name)).toEqual(['Original', 'Variation']);
  expect(saved.presets.every(x => x.instrument === i.id)).toBe(true);
  const dest = stockPart(i.kind === 'kit' ? 'Light Kit' : 'Mono Lead', false)!;
  const lane = steps(dest);
  lane.notes = [{ at: 0, note: i.kind === 'kit' ? 36 : 60, len: 1, vel: 98 }];
  const result = assignInstrument(dest, lane.id, saved);
  if ('refusal' in result) throw new Error(result.refusal);
  const p = result.patch, t = steps(p), card = instrumentRoute(p, t).route!.card;
  expect(t.notes?.[0]).toMatchObject({ at: 0, vel: 98 });
  expect(t.instrumentLink).toMatchObject({ id: i.id, revision: 7 });
  expect(applyPreset(p, card, saved.presets[1], true)).toBe(true);
  const changed = currentValues(p, card);
  expect(applyPreset(p, card, saved.presets[0], true)).toBe(true);
  expect(currentValues(p, card)).not.toEqual(changed);
  return { saved, p, card, exact: read.exact };
}

function custom(type = 'osc') {
  const p = newPatch(DEFS), [main, out] = p.modules;
  const [lane, voice, player, amp] = ['steps', 'alloc', type, 'vca'].map((t, k) => addModule(p, DEFS[t], 300 * k, 300));
  wire(p, main.id, 'keys', lane.id, 'keys');
  wire(p, lane.id, 'keys', voice.id, 'keys');
  wire(p, voice.id, 'pitch', player.id, 'pitch');
  if (type === 'sampler') wire(p, voice.id, 'gate', player.id, 'gate');
  wire(p, voice.id, 'gate', amp.id, 'cv');
  wire(p, player.id, 'out', amp.id, 'in');
  wire(p, amp.id, 'out', out.id, 'l');
  return sound(p);
}

describe('INS1 readback into a clean browser', () => {
  it.each(['Silver Box', 'Hera 6', '808 Kit'])('reconstructs %s with its drawer and both playable presets', name => {
    const i = sound(FM1_PRESETS[name]());
    const a = capturePreset(i.source, root(i.source), 'Original');
    i.presets = [a, { ...a, name: 'Variation', values: a.values.map((v, n) => n ? v : v ? 0 : 1) }];
    const { saved, exact } = saveAndAssign(i);
    expect(exact).toBe(true);
    expect(saved.presets[0].fx?.map(f => f.structure)).toEqual(a.fx!.map(f => f.structure));
    expect(instrumentRecord(saved)).toEqual(instrumentRecord(i));
  });

  it.each(['Hera 6', '808 Kit'])('recovers the presets of a custom %s card absent from the factory library', name => {
    const i = sound(FM1_PRESETS[name]()), card = root(i.source);
    card.params.pop();
    card.label = 'User instrument';
    const original = capturePreset(i.source, card, 'Original');
    const values = [...original.values];
    values[0] = values[0] ? 0 : 1;
    i.presets = [original, { ...original, name: 'Variation', values }];
    const { saved, exact } = saveAndAssign(i);
    expect(exact).toBe(false);
    expect(saved.presets[0].structure).not.toBe(original.structure);
  });

  it('refuses a truncated record and a preset with no matching source fingerprint', () => {
    const i = custom();
    i.presets = [capturePreset(i.source, root(i.source), 'Original')];
    const bytes = instrumentRecord(i);
    expect(() => readInstrumentRecord(bytes.subarray(0, -1))).toThrow(/invalid FM-1 instrument/);
    const preset = 13 + bytes[10] + bytes[12] + new DataView(bytes.buffer).getUint16(8, true);
    bytes[preset + 2] ^= 1;
    expect(() => readInstrumentRecord(bytes)).toThrow(/invalid FM-1 instrument/);
  });

  it.each([false, true])('binds a hand-built preset to the same knob after losing editor-only rows (drawer: %s)', fx => {
    const i = custom(), card = root(i.source);
    if (fx) insertEffect(i.source, addDrawer(i.source, card.id), { type: 'shape' });
    const original = capturePreset(i.source, card, 'Original');
    const osc = i.source.modules.find(m => m.type === 'osc')!;
    const index = rowOrder(i.source, card).findIndex(r => r.module === osc.id && r.param === 'coarse');
    const values = [...original.values];
    values[index] = 12;
    i.presets = [original, { ...original, name: 'Variation', values }];
    const { saved, p, card: dest } = saveAndAssign(i);
    expect(applyPreset(p, dest, saved.presets[1], true)).toBe(true);
    expect(p.modules.find(m => m.type === 'osc')?.params.coarse).toBe(12);
    expect(p.modules.find(m => m.type === 'alloc')?.params.voices).toBe(i.source.modules.find(m => m.type === 'alloc')?.params.voices);
    expect(readInstrumentRecord(instrumentRecord(saved)).instrument.presets[1].values).toEqual(saved.presets[1].values);
  });

  it('includes a sample selected only by a preset and ignores the none selector', () => {
    const i = custom('sampler');
    const m = i.source.modules.find(m => m.type === 'sampler')!;
    m.params.sample = 4;
    i.presets.push(capturePreset(i.source, root(i.source), 'Four'));
    m.params.sample = 0;
    i.presets.push(capturePreset(i.source, root(i.source), 'Off'));
    m.params.sample = 2;
    expect(requiredSamples(i)).toEqual([2, 4]);
    expect(requiredSamples(readInstrumentRecord(instrumentRecord(i)).instrument)).toEqual([2, 4]);
  });
});
