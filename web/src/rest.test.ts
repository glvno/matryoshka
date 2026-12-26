// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { Engine } from './engine';
import { feedModel } from './feeds';
import { DEFS } from './modules';
import { addModule, connect, newPatch, type Patch } from './patch';
import { deviceView } from './poly';
import { restOrder } from './rest';

const add = (p: Patch, type: string, params: Record<string, number> = {}) => {
  const m = addModule(p, DEFS[type], 0, 0);
  Object.assign(m.params, params);
  return m;
};
const wire = (p: Patch, a: { id: number }, from: string, b: { id: number }, to: string) =>
  expect(connect(p, DEFS, { module: a.id, port: from }, { module: b.id, port: to })).toBeTruthy();
/** a saw through a filter into a VCA that `cv` opens, the Main module's gate on every envelope */
function voice(cv: string) {
  const p = newPatch(DEFS, 'Rest'), [main, out] = p.modules;
  const osc = add(p, 'osc', { wave: 1 }), flt = add(p, 'filter', { cutoff: 900 }), vca = add(p, 'vca');
  const env = add(p, cv, cv === 'adsr' ? { a: 0.001, d: 0.02, s: 0, r: 0.02 } : {});
  if (cv === 'adsr') wire(p, main, 'gate', env, 'gate');
  wire(p, osc, 'out', flt, 'in');
  wire(p, flt, 'lp12', vca, 'in');
  wire(p, env, cv === 'adsr' ? 'env' : 'out', vca, 'cv');
  wire(p, vca, 'out', out, 'l');
  return { p, main, out, osc, flt, vca, env };
}
/** the ids of the modules that rest, and the order's ids */
function resting(p: Patch): { rest: number[]; order: number[] } {
  const { patch, groups } = deviceView(p, true), r = restOrder(feedModel(patch, groups)), id = (m: number) => patch.modules[m].id;
  return { rest: r.closer.flatMap((c, m) => (c >= 0 ? [id(m)] : [])), order: r.order.map(id) };
}
/** the loudest sample of each block */
function play(e: Engine, blocks: number): number[] {
  const l = new Float32Array(128), r = new Float32Array(128);
  return Array.from({ length: blocks }, () => { e.render(l, r); return l.reduce((m, v) => Math.max(m, Math.abs(v)), 0); });
}

describe('modules nobody hears rest', () => {
  it('rests what only feeds a VCA an envelope shuts, and works the envelope out first', () => {
    const { p, osc, flt, env, vca } = voice('adsr'), { rest, order } = resting(p);
    expect(rest.sort()).toEqual([osc.id, flt.id].sort());
    expect(order.indexOf(env.id)).toBeLessThan(order.indexOf(osc.id));
    expect(order.indexOf(flt.id)).toBeLessThan(order.indexOf(vca.id));
  });
  it('rests nothing behind an LFO, nor a source something else hears too', () => {
    expect(resting(voice('lfo').p).rest).toEqual([]);
    const { p, osc, flt, out } = voice('adsr');
    wire(p, osc, 'out', out, 'r');
    expect(resting(p).rest).toEqual([flt.id]);
  });
  it('keeps every cable reading the block it read: a loop the new order would turn round rests nothing', () => {
    const { p, flt, env, vca } = voice('adsr');
    wire(p, vca, 'out', flt, 'in');           // (feedback around the filter: still before the VCA)
    expect(resting(p).rest).toContain(flt.id);
    const own = voice('adsr');
    own.p.cables = own.p.cables.filter((c) => c.to.module !== own.env.id);
    wire(own.p, own.osc, 'out', own.env, 'gate');   // (the oscillator gates its own envelope, so it must run)
    expect(resting(own.p).rest).toEqual([own.flt.id]);
    expect(env.type).toBe('adsr');
  });
  it('plays each note as loud as without resting, and wakes for a VCA that is bypassed', () => {
    const notes = (on: boolean): number[] => {
      const { p } = voice('adsr'), e = new Engine(44_100), out: number[] = [];
      e.resting = on;
      e.load(p);
      for (let k = 0; k < 4; k++) { e.noteOn(57); out.push(Math.max(...play(e, 12))); e.noteOff(57); play(e, 200); }
      return out;
    };
    const without = notes(false);
    notes(true).forEach((v, k) => { expect(without[k]).toBeGreaterThan(0.05); expect(v / without[k]).toBeCloseTo(1, 0); });
    const { p, vca } = voice('adsr'), e = new Engine(44_100);
    e.resting = true;
    e.load(p);
    expect(Math.max(...play(e, 100).slice(50))).toBe(0);
    vca.bypass = true;
    e.load(p);
    expect(Math.max(...play(e, 100).slice(50))).toBeGreaterThan(0.05);
  });
});
