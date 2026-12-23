// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { assembliesOf, childrenOf, parentOf } from './assembly';
import { Engine } from './engine';
import { CORE_KITS, cutKit } from './groove-kits';
import { DEFS } from './modules';
import { validatePatch, type Patch } from './patch';
import { FM1_PRESETS } from './presets';

const full = (name: string): Patch => validatePatch(FM1_PRESETS[CORE_KITS[name].from](), DEFS);
const core = (name: string): Patch => {
  const p = full(name);
  cutKit(p, assembliesOf(p).find((a) => !a.drawer && !parentOf(p, a.id))!, name);
  return validatePatch(p, DEFS);
};
/** the keys of the Drum map rows that play a sound (an accent row plays none) */
const keys = (p: Patch): number[] => p.modules.filter((m) => m.type === 'drummap').flatMap((m) =>
  [1, 2, 3, 4, 5, 6, 7, 8].filter((r) => m.params[`n${r}`] && !/^AC/.test(m.names?.[r - 1] ?? '')).map((r) => m.params[`n${r}`]));
/** half a second of one hit: its loudness in dB over 0..50 ms and 50..500 ms */
function hit(p: Patch, key: number): [number, number] {
  const e = new Engine(44_100), l = new Float32Array(128), r = new Float32Array(128), sum = [0, 0];
  e.load(p);
  for (let b = 0; b < 200; b++) e.render(l, r);   // (the metal and noise sources at speed)
  e.noteOn(key);
  for (let b = 0; b < 172; b++) {
    if (b === 20) e.noteOff(key);
    e.render(l, r);
    sum[b < 17 ? 0 : 1] += l.reduce((s, v, i) => s + v * v + r[i] * r[i], 0);
  }
  return [sum[0] / 17, sum[1] / 155].map((v) => 10 * Math.log10(v / 256 + 1e-9)) as [number, number];
}

describe('Core kits', () => {
  it.each(Object.keys(CORE_KITS))('%s keeps its sounds as the full kit plays them', (name) => {
    const a = full(name), b = core(name), kept = keys(b);
    expect(kept.length).toBeGreaterThanOrEqual(5);
    for (const key of kept) {
      expect(keys(a)).toContain(key);
      const want = hit(a, key), got = hit(b, key);
      expect(want[0]).toBeGreaterThan(-50);
      got.forEach((v, i) => { if (want[i] > -55) expect(Math.abs(v - want[i]), `${name} key ${key} part ${i}: ${want[i].toFixed(1)} dB, ${v.toFixed(1)}`).toBeLessThan(1); });
    }
  }, 60_000);
  it.each(Object.keys(CORE_KITS))('%s drops the other sounds, and every row and module left does something', (name) => {
    const a = full(name), b = core(name), kit = assembliesOf(b).find((x) => x.name === name)!;
    for (const gone of CORE_KITS[name].drop) expect(childrenOf(b, kit).map((c) => c.name)).not.toContain(gone);
    expect(b.modules.length).toBeLessThan(a.modules.length * 0.75);
    const ids = new Set(b.modules.map((m) => m.id)), read = new Set(b.cables.map((c) => c.from.module));
    for (const r of kit.params) expect(ids.has(r.module), r.label).toBe(true);
    for (const m of b.modules) if (DEFS[m.type].outputs.length && !kit.outputs.some((o) => o.module === m.id)) expect(read.has(m.id) || m.type === 'steps', `${m.type} ${m.id} feeds nothing`).toBe(true);
  });
});
