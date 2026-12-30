// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { makeAssembly } from './assembly';
import { Engine } from './engine';
import { foldScales } from './groove-lean';
import { DEFS } from './modules';
import { addModule, connect, newPatch, validatePatch, type Patch } from './patch';
import { FM1_PRESETS } from './presets';

const add = (p: Patch, type: string, params: Record<string, number> = {}) => {
  const m = addModule(p, DEFS[type], 0, 0);
  Object.assign(m.params, params);
  return m;
};
const wire = (p: Patch, a: { id: number }, from: string, b: { id: number }, to: string) =>
  expect(connect(p, DEFS, { module: a.id, port: from }, { module: b.id, port: to })).toBeTruthy();
/** a held note's left channel, `notes` keys down */
function play(p: Patch, notes = [57]): number[] {
  const e = new Engine(44_100), l = new Float32Array(128), r = new Float32Array(128), out: number[] = [];
  e.load(p);
  e.transport(true);
  for (const n of notes) e.noteOn(n);
  for (let b = 0; b < 400; b++) { e.render(l, r); out.push(...l, ...r); }
  return out;
}
/** the largest difference between two plays: rounding only, as the browser's signals are 32-bit floats between modules (the
 * FM-1's are whole numbers, and there the two are equal) */
const apart = (a: number[], b: number[]): number => a.reduce((m, v, i) => Math.max(m, Math.abs(v - b[i])), 0);
/** an LFO through a Scale into an oscillator's pitch, beside the key's pitch */
function vibrato(gain: number, offset: number): { p: Patch; scale: number } {
  const p = newPatch(DEFS, 'Lean'), [main, out] = p.modules;
  const lfo = add(p, 'lfo', { rate: 5 }), scale = add(p, 'scale', { gain, offset }), osc = add(p, 'osc');
  wire(p, lfo, 'out', scale, 'in');
  wire(p, main, 'pitch', osc, 'pitch');
  wire(p, scale, 'out', osc, 'pitch');
  wire(p, osc, 'out', out, 'l');
  return { p, scale: scale.id };
}

describe('a groovebox leaner than its instruments', () => {
  it('plays a Scale with no knob as its cable, with the same sound', () => {
    for (const [gain, offset] of [[0.125, 0.25], [-0.5, 0], [1, 0]]) {
      const { p, scale } = vibrato(gain, offset), before = play(p);
      expect(before.some(v => Math.abs(v) > 0.01)).toBe(true);
      expect(foldScales(p)).toBe(1);
      expect(p.modules.some(m => m.id === scale)).toBe(false);
      expect(apart(play(p), before)).toBeLessThan(1e-5);
    }
  });
  it('leaves a Scale alone when a card shows its gain or something modulates it', () => {
    const shown = vibrato(0.125, 0).p, id = shown.modules.find(m => m.type === 'scale')!.id;
    makeAssembly(shown, [id], 'Depth').params = [{ module: id, param: 'gain', label: 'depth' }];
    expect(foldScales(shown)).toBe(0);
    const moved = vibrato(0.125, 0).p, lfo = add(moved, 'lfo');
    wire(moved, lfo, 'out', moved.modules.find(m => m.type === 'scale')!, 'p1');
    expect(foldScales(moved)).toBe(0);
  });
  it('leaves a Scale in a feedback loop, and one that feeds two inputs', () => {
    const { p, scale } = vibrato(0.125, 0), osc = p.modules.find(m => m.type === 'osc')!;
    const loop = structuredClone(p);
    loop.cables = loop.cables.filter(c => c.to.module !== scale);
    wire(loop, osc, 'out', { id: scale }, 'in');
    expect(foldScales(loop)).toBe(0);
    wire(p, { id: scale }, 'out', add(p, 'osc'), 'pitch');
    expect(foldScales(p)).toBe(0);
  });
  it('folds more than five Scales across the factory patches', () => {
    let folded = 0;
    for (const make of Object.values(FM1_PRESETS)) folded += foldScales(make());
    expect(folded).toBeGreaterThan(5);
  });
  it.each(Object.entries(FM1_PRESETS))('keeps %s valid and sounding the same after folding', (_name, make) => {
    const original = make(), folded = structuredClone(original);
    if (!foldScales(folded)) return;
    expect(() => validatePatch(structuredClone(folded), DEFS)).not.toThrow();
    const notes = [45, 57, 64];
    expect(apart(play(folded, notes), play(original, notes))).toBeLessThan(1e-4);
  });
});
