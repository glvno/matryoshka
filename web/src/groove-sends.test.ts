// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { allModules, bypassAssembly, exposePort, makeAssembly, type AssemblyInst } from './assembly';
import { Engine } from './engine';
import { addSharedEffects, REVERB_SEND } from './groove-sends';
import { DEFS } from './modules';
import { addModule, connect, newPatch, validatePatch, type Patch } from './patch';

const SR = 44_100, BLOCK = 128;
interface Rig { patch: Patch; parts: AssemblyInst[]; delay?: AssemblyInst; reverb?: AssemblyInst }

/** Two gated tones an octave apart, the second in stereo with the same sound on both sides, as a groovebox's parts. */
function rig(effects = true): Rig {
  const patch = newPatch(DEFS, 'Sends'), [main, out] = patch.modules;
  out.params.level = .5;
  const wire = (a: number, from: string, b: number, to: string) => expect(connect(patch, DEFS, { module: a, port: from }, { module: b, port: to })).toBeTruthy();
  const parts = [0, 1].map(i => {
    const osc = addModule(patch, DEFS.osc, 0, 0), env = addModule(patch, DEFS.adsr, 0, 0);
    const vcas = Array.from({ length: i + 1 }, () => addModule(patch, DEFS.vca, 0, 0));
    Object.assign(osc.params, { coarse: 12 * i, level: .4 });
    Object.assign(env.params, { a: .002, d: .01, s: 1, r: .004 });
    wire(main.id, 'pitch', osc.id, 'pitch');
    wire(main.id, 'gate', env.id, 'gate');
    vcas.forEach((vca, k) => {
      wire(osc.id, 'out', vca.id, 'in');
      wire(env.id, 'env', vca.id, 'cv');
      for (const side of i ? ['lr'[k]] : ['l', 'r']) wire(vca.id, 'out', out.id, side);
    });
    const card = makeAssembly(patch, [osc.id, env.id, ...vcas.map(v => v.id)], `Tone ${i + 1}`);
    for (const vca of vcas) exposePort(card, 'out', vca.id, 'out');
    return card;
  });
  const [delay, reverb] = effects ? addSharedEffects(patch, parts.map(card => ({ card, label: card.label })), main, out) : [];
  validatePatch(patch, DEFS);
  return { patch, parts, delay, reverb };
}
const send = (r: Rig, card: AssemblyInst, part: number, level: number) =>
  r.patch.modules.find(m => m.id === card.params[part].module)!.params[card.params[part].param] = level;
/** the left channel: the tones for `hold` blocks, then `rest` blocks after the note is let go; `at` runs before a block */
function play(r: Rig, hold: number, rest: number, at?: (block: number, e: Engine) => void): Float32Array {
  const e = new Engine(SR), out = new Float32Array((hold + rest) * BLOCK), right = new Float32Array(BLOCK);
  e.load(r.patch);
  e.noteOn(57);
  for (let b = 0; b < hold + rest; b++) {
    if (b === hold) e.noteOff(57);
    at?.(b, e);
    e.render(out.subarray(b * BLOCK, (b + 1) * BLOCK), right);
  }
  return out;
}
const peak = (x: Float32Array) => x.reduce((m, v) => Math.max(m, Math.abs(v)), 0);
const farthest = (a: Float32Array, b: Float32Array) => a.reduce((m, v, i) => Math.max(m, Math.abs(v - b[i])), 0);
const switchOff = (r: Rig, card: AssemblyInst, e: Engine) => bypassAssembly(r.patch, card, true).forEach(id => e.setBypass(id, true));

describe('shared delay and reverb', () => {
  it('gives each instrument one send row per effect, the first page of its card', () => {
    const r = rig();
    for (const card of [r.delay!, r.reverb!]) {
      expect(card.params.slice(0, 2).map(p => p.label)).toEqual(['Tone 1', 'Tone 2']);
      expect(card.params[2].col).toBe(true);
    }
    expect(play(r, 60, 40)).not.toEqual(play(rig(false), 60, 40));
  });

  it('plays only the dry sound with every send at 0', () => {
    const r = rig();
    for (const card of [r.delay!, r.reverb!]) for (const i of [0, 1]) send(r, card, i, 0);
    expect(farthest(play(r, 60, 60), play(rig(false), 60, 60))).toBeLessThan(1e-6);
  });

  it('sends each instrument by its own amount, a stereo one no louder than a mono one', () => {
    const tail = (levels: number[]) => {
      const r = rig();
      levels.forEach((level, i) => { send(r, r.delay!, i, level); send(r, r.reverb!, i, 0); });
      return peak(play(r, 40, 120).subarray(60 * BLOCK));
    };
    const [first, second] = [tail([.5, 0]), tail([0, .5])];
    expect(tail([0, 0])).toBeLessThan(1e-6);
    expect(first).toBeGreaterThan(.02);
    expect(second / first).toBeGreaterThan(.8);
    expect(second / first).toBeLessThan(1.25);
    expect(tail([1, 0]) / first).toBeCloseTo(2, 1);
  });

  it.each(['delay', 'reverb'] as const)('switching the %s off lets its tail ring and never adds dry sound', name => {
    const r = rig(), other = name === 'delay' ? 'reverb' : 'delay';
    for (const i of [0, 1]) { send(r, r[name]!, i, .5); send(r, r[other]!, i, 0); }
    const out = play(r, 1400, 200, (b, e) => { if (b === 200) switchOff(r, r[name]!, e); });
    const dry = play(rig(false), 1400, 200);
    const wet = (from: number, to: number) => farthest(out.subarray(from * BLOCK, to * BLOCK), dry.subarray(from * BLOCK, to * BLOCK));
    expect(wet(150, 200)).toBeGreaterThan(.02);
    expect(wet(210, 260)).toBeGreaterThan(.01);   // (still ringing, though the send is now shut)
    expect(wet(1300, 1600)).toBeLessThan(1e-3);   // (the note still sounds until 1400: a leaking send would show)
  });

  it('starts with a little reverb and no echoes', () => {
    const r = rig();
    const level = (card: AssemblyInst, i: number) => r.patch.modules.find(m => m.id === card.params[i].module)!.params[card.params[i].param];
    expect([0, 1].map(i => level(r.reverb!, i))).toEqual([REVERB_SEND, REVERB_SEND]);
    expect([0, 1].map(i => level(r.delay!, i))).toEqual([0, 0]);
    expect(allModules(r.patch, r.delay!).length + allModules(r.patch, r.reverb!).length).toBe(5);
  });
});
