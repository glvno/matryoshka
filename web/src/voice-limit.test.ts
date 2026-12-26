// SPDX-License-Identifier: GPL-3.0-only
// Main's voice limit (D-1144, engine.ts voiceCap): the oldest fading note gives way, whichever instrument it is in.
import { describe, expect, it } from 'vitest';
import { makeAssembly } from './assembly';
import { cpuEstimate } from './cpu';
import { deviceView } from './poly';
import { feedModel } from './feeds';
import { Engine } from './engine';
import { DEFS } from './modules';
import { addModule, connect, emptyPatch, validatePatch, type ModuleInst, type Patch } from './patch';

type Part = { on: boolean; idle?: boolean; note: number };
/** `cards` poly instruments of 8 parts with a long release, `drum` a hit on Main's gate */
function patch(limit: number, cards = 1, drum = false): Patch {
  const p = emptyPatch();
  const add = (t: string, params: Record<string, number> = {}): ModuleInst => { const m = addModule(p, DEFS[t], 0, 0); Object.assign(m.params, params); return m; };
  const wire = (a: ModuleInst, f: string, b: ModuleInst, t: string): void => { expect(connect(p, DEFS, { module: a.id, port: f }, { module: b.id, port: t })).toBe(true); };
  const main = add('fm1', { limit }), out = add('output');
  for (let k = 0; k < cards; k++) {
    const al = add('alloc', { voices: 8 }), osc = add('osc', { wave: 1, level: 0.2 }), env = add('adsr', { a: 0.004, d: 0.2, s: 0.6, r: 3 }), vca = add('vca');
    wire(main, 'keys', al, 'keys');
    wire(al, 'pitch', osc, 'pitch');
    wire(al, 'gate', env, 'gate');
    wire(osc, 'out', vca, 'in');
    wire(env, 'env', vca, 'cv');
    wire(vca, 'out', out, 'l');
    makeAssembly(p, [al.id, osc.id, env.id, vca.id], `voices ${k}`).poly = {};
  }
  if (drum) {
    const nz = add('noise', { level: 0.5 }), env = add('env', { l1: 1, r1: 0.001, l2: 0, r2: 0.3, l3: 0, r3: 0.001, l4: 0, r4: 0.001, shot: 1 }), vca = add('vca');
    wire(main, 'gate', env, 'gate');
    wire(nz, 'out', vca, 'in');
    wire(env, 'env', vca, 'cv');
    wire(vca, 'out', out, 'r');
  }
  return validatePatch(p, DEFS);
}
class Rig {
  e = new Engine(44_100);
  constructor(p: Patch) { this.e.load(p); this.play(40); }
  play(blocks: number): number[] {
    const l = new Float32Array(128), r = new Float32Array(128), out: number[] = [];
    for (let k = 0; k < blocks; k++) { this.e.render(l, r); out.push(...l); }
    return out;
  }
  chord(notes: number[], on: boolean): void { for (const n of notes) if (on) this.e.noteOn(n); else this.e.noteOff(n); }
  /** each part: H held, f fading, . silent */
  parts(): string { return (this.e as unknown as { groups: { parts: Part[] }[] }).groups.map((g) => g.parts.map((x) => (x.on ? 'H' : x.idle ? '.' : 'f')).join('')).join(' '); }
}
const A = [57, 60, 64, 67], B = [55, 59, 62, 65];

describe('the voice limit', () => {
  it('off: a chord over the last one\'s release sounds all eight', () => {
    const r = new Rig(patch(0));
    r.chord(A, true); r.play(60); r.chord(A, false); r.play(4); r.chord(B, true); r.play(4);
    expect(r.parts()).toBe('ffffHHHH');
  });
  it('takes the oldest fading notes until the rest fit', () => {
    const r = new Rig(patch(6));
    r.chord(A, true); r.play(60);
    for (const n of A) { r.chord([n], false); r.play(2); }
    r.chord(B, true); r.play(2);
    expect(r.parts()).toBe('HHffHH..');   // (two new parts, then the two that let go first play the rest)
  });
  it('takes them from another instrument too, and counts a drum', () => {
    const r = new Rig(patch(6, 1, true));
    r.chord(A, true); r.play(200);         // (the drum has rung out)
    r.chord(A, false); r.play(4); r.chord(B, true); r.play(3);
    expect(r.parts()).toBe('HH.fHH..');    // (four held, the drum, one fading)
    const two = new Rig(patch(5, 2));
    two.chord([60], true); two.play(20); two.chord([60], false); two.play(3);
    two.chord([64], true); two.play(20); two.chord([64], false); two.play(3); two.chord([67], true); two.play(3);
    expect(two.parts()).toBe('ffH..... Hf......');   // (five: at the limit the second instrument's 67 took its own oldest, 60)
  });
  it('never takes a held note for another instrument\'s; at the limit an instrument takes its own oldest', () => {
    const r = new Rig(patch(3, 1, true));
    r.chord(A.slice(0, 3), true); r.play(4);
    expect(r.parts()).toBe('HHH.....');    // (with the drum, four sound: nothing fades, so nothing goes)
    r.chord([72], true); r.play(4);
    expect(r.parts()).toBe('HHH.....');    // (57's part plays 72 now)
    expect((r.e as unknown as { groups: { parts: Part[] }[] }).groups[0].parts.slice(0, 3).map((x) => x.note)).toEqual([72, 60, 64]);
  });
  it('lets a note go without a click', () => {
    const step = (limit: number): number => {
      const r = new Rig(patch(limit));
      r.chord(A, true); r.play(60); r.chord(A, false); r.play(2); r.chord(B, true);
      const s = r.play(3);
      return s.reduce((m, v, i) => (i ? Math.max(m, Math.abs(v - s[i - 1])) : 0), 0);
    };
    expect(step(4)).toBeLessThan(step(0) * 1.2);
  });
  it('the CPU estimate counts the voices the limit lets sound', () => {
    const use = (limit: number, cards = 2): number => cpuEstimate(patch(limit, cards)).use;
    expect(use(16)).toBeCloseTo(use(0), 6);
    expect(use(8)).toBeLessThan(use(0) - 0.02);
    expect(use(4)).toBeLessThan(use(8) - 0.01);
  });
  it('validates the allocated schedule with both binding and nonbinding limits', () => {
    for (const limit of [4, 32]) {
      const p = patch(limit, 2);
      const view = deviceView(p, true);
      const copies = feedModel(view.patch, view.groups).copies;
      let calls = 0;
      const rejected = cpuEstimate(p, undefined, 2, (s) => {
        calls++;
        expect(s.copies).toEqual(copies);
        return false;
      });
      expect(calls).toBeGreaterThan(0);
      expect(rejected.modules.filter((m) => m.type === 'osc').reduce((n, m) => n + m.copies, 0)).toBe(limit === 4 ? 5 : 16);
      const unlimited = structuredClone(p);
      unlimited.modules.find((m) => m.type === 'fm1')!.params.limit = 0;
      if (limit === 32) expect(rejected).toEqual(cpuEstimate(unlimited, undefined, 2, () => false));
    }
  });
  it.each([1, 2])('counts all eight voices in unison mode %i', (unison) => {
    const p = patch(4);
    p.modules.find((m) => m.type === 'alloc')!.params.unison = unison;
    const r = new Rig(p);
    r.chord([60], true); r.play(4);
    expect(r.parts().replaceAll('H', '').length).toBe(0);
    expect(cpuEstimate(p).modules.find((m) => m.type === 'osc')!.copies).toBe(8);
  });
  it('reserves all voices when a cable can enable unison', () => {
    const p = patch(4), alloc = p.modules.find((m) => m.type === 'alloc')!;
    const control = addModule(p, DEFS.const, 0, 0);
    expect(connect(p, DEFS, { module: control.id, port: 'out' }, { module: alloc.id, port: 'unison' })).toBe(true);
    expect(cpuEstimate(p).modules.find((m) => m.type === 'osc')!.copies).toBe(8);
  });
  it('counts both complete groups when they share an allocator', () => {
    const p = patch(8, 2), allocs = p.modules.filter((m) => m.type === 'alloc');
    for (const cable of p.cables) if (cable.from.module === allocs[1].id) cable.from.module = allocs[0].id;
    const r = new Rig(p);
    r.chord(A, true); r.play(4);
    expect(r.parts().split('H').length - 1).toBe(8);
    expect(cpuEstimate(p).modules.filter((m) => m.type === 'osc').map((m) => m.copies)).toEqual([8, 8]);
  });
  it('keeps every DX7 tail even when its group also has an envelope', () => {
    const p = patch(4, 2);
    for (const m of p.modules) if (m.type === 'alloc') m.params.voices = 4;
    const osc = p.modules.find((m) => m.type === 'osc')!;
    osc.type = 'dx7';
    const estimate = cpuEstimate(p);
    expect(estimate.modules.find((m) => m.id === osc.id)!.copies).toBe(4);
    expect(estimate.modules.find((m) => m.type === 'osc')!.copies).toBe(4);
  });

});
