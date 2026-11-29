// SPDX-License-Identifier: GPL-3.0-only
// The global velocity to level (D-1460, Engine.velLevel; engine.c vl_*): off it changes nothing, on it scales a poly patch's
// parts where they leave their group and a mono-only patch's Output, never a patch without a Voicing.
import { describe, expect, it } from 'vitest';
import { makeAssembly } from './assembly';
import { CPU, cpuEstimate, cpuSettings, velLevelUse } from './cpu';
import { Engine } from './engine';
import './factory-presets';
import { PRESETS, make } from './presets';
import type { Patch } from './patch';
import { addAlloc } from './test-poly';

/** 300 blocks: a chord at velocity `vel` (0..1) held for 200, then let go; `amount`: velLevel set before the load, or
 * left as made (undefined) */
function render(p: Patch, vel: number, amount?: number): Float32Array {
  const e = new Engine(48000);
  if (amount !== undefined) e.velLevel = amount;
  e.load(p);
  const out = new Float32Array(300 * 128 * 2), l = new Float32Array(128), r = new Float32Array(128);
  for (let b = 0; b < 300; b++) {
    if (b === 2) for (const k of [60, 64, 67, 71]) e.noteOn(k, vel);
    if (b === 200) for (const k of [60, 64, 67, 71]) e.noteOff(k);
    e.render(l, r);
    out.set(l, b * 256);
    out.set(r, b * 256 + 128);
  }
  return out;
}
const rms = (a: Float32Array): number => Math.sqrt(a.reduce((s, x) => s + x * x, 0) / a.length);
const mode = (p: Patch): number => {
  const e = new Engine(48000);
  e.load(p);
  return (e as unknown as { velMode: number }).velMode;
};

describe('velocity to level (D-1460)', () => {
  it('at 0 every factory patch renders sample for sample as with the setting never set', () => {
    for (const [name, mk] of Object.entries(PRESETS)) expect(render(mk(), 0.3, 0), name).toEqual(render(mk(), 0.3));
  });

  it('a note at velocity 127 plays as it does with the setting off, at 100 %', () => {
    for (const name of ['Oracle V', 'Algo Four', 'Silver Box', 'Monolith D']) expect(render(PRESETS[name](), 1, 1), name).toEqual(render(PRESETS[name](), 1));
  });

  it('on, a poly patch (Oracle V, Algo Four) and a mono-only one (Silver Box) get quieter with the velocity', () => {
    expect([mode(PRESETS['Oracle V']()), mode(PRESETS['Algo Four']()), mode(PRESETS['Silver Box']())]).toEqual([1, 1, 2]);
    for (const name of ['Oracle V', 'Algo Four', 'Silver Box']) {
      const off = rms(render(PRESETS[name](), 0.3)), full = rms(render(PRESETS[name](), 0.3, 1)), half = rms(render(PRESETS[name](), 0.3, 0.5));
      expect(full / off, name).toBeGreaterThan(0.1);
      expect(full / off, name).toBeLessThan(0.5);
      expect(half, name).toBeGreaterThan(full);
      expect(half, name).toBeLessThan(off);
    }
  });

  it('a patch without a Voicing (the 808 Kit, Verona Drum 1) plays as it is', () => {
    for (const name of ['808 Kit', 'Verona Drum 1']) {
      expect(mode(PRESETS[name]()), name).toBe(0);
      expect(render(PRESETS[name](), 0.3, 1), name).toEqual(render(PRESETS[name](), 0.3));
    }
  });

  it('a poly patch with more than 16 outputs leaving its group plays as it is', () => {
    const many = (n: number): Patch => {
      const oscs: number[] = [];
      const p = make('many', (add, wire) => {
        add('fm1', 0, 0);
        const out = add('output', 0, 0, { level: 0.5 }), sum = add('mixer', 0, 0, { l1: 1, l2: 1, l3: 1, l4: 1 });
        const mixers = Array.from({ length: Math.ceil(n / 4) }, () => add('mixer', 0, 0, { l1: 0.25, l2: 0.25, l3: 0.25, l4: 0.25 }));
        for (let i = 0; i < n; i++) {
          oscs.push(add('osc', 0, 0, { wave: 2, level: 0.2, coarse: i }));
          wire(oscs[i], 'out', mixers[i >> 2], `in${(i & 3) + 1}`);
        }
        mixers.forEach((m, i) => wire(m, 'out', i < 4 ? sum : out, i < 4 ? `in${i + 1}` : 'r'));
        wire(sum, 'out', out, 'l');
      });
      const alloc = addAlloc(p, { parts: 2 });   // (the oscillators alone in the poly group: each its own output leaving it)
      for (const o of oscs) p.cables.push({ from: { module: alloc.id, port: 'pitch' }, to: { module: o, port: 'pitch' } });
      makeAssembly(p, [alloc.id, ...oscs], 'poly').poly = {};
      return p;
    };
    expect(mode(many(16))).toBe(1);
    expect(rms(render(many(16), 0.3, 1))).toBeLessThan(rms(render(many(16), 0.3)));
    expect(mode(many(17))).toBe(0);
    expect(render(many(17), 0.3, 1)).toEqual(render(many(17), 0.3));
  });

  it('the CPU estimate counts it while on, at least what the rig measured (docs/measurements/2026-11-28-rig-vel-level.md)', () => {
    const vl = CPU.velLevel!, use = (name: string, voices?: number): number => {
      const p = PRESETS[name]();
      if (voices) for (const m of p.modules) if (m.type === 'alloc') m.params.voices = voices;
      return velLevelUse(p) * CPU.blockUs;
    };
    // every factory patch: a cost exactly where the engine scales (poly or mono-only), none where it does not
    for (const [name, mk] of Object.entries(PRESETS)) expect(velLevelUse(mk()) > 0, name).toBe(mode(mk()) !== 0);
    expect(use('Algo Four', 8)).toBe(vl.fixedUs + 32 * vl.partUs);   // (4 modules leaving the group, 8 parts)
    expect(use('Algo Four', 8)).toBeGreaterThanOrEqual(0.049 * CPU.blockUs);   // the rig's worst: +4.9 points
    expect(use('Oracle V', 5)).toBe(vl.fixedUs + 5 * vl.partUs);
    expect(use('Oracle V', 5)).toBeGreaterThanOrEqual(0.012 * CPU.blockUs);    // +1.2 points stopped
    const p = PRESETS['Algo Four'](), off = cpuEstimate(p).use;
    cpuSettings.velLevel = true;
    try {
      expect(cpuEstimate(p).use).toBeCloseTo(off + velLevelUse(p), 9);
    } finally {
      cpuSettings.velLevel = false;
    }
  });
});
