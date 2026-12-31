// SPDX-License-Identifier: GPL-3.0-only
// Elastic effect memory: what the FM-1 shortens or leaves without memory when a patch does not fit as saved.
import { describe, expect, it } from 'vitest';
import { makeAssembly } from './assembly';
import { parseBinary } from './bin-parse';
import { DEFS, DELAY_LENGTH_MAX } from './modules';
import { connect, validatePatch, type ModuleInst, type Patch } from './patch';
import { adjustText, delayBytes, delayRoom, deviceBudget, encodePatch, lengthReserved, lineAdjustments, lineBudget, lineChanges, LINES, reserveLength, toQ16, withPatchCapacity, type LineUse } from './patchbin';
import { make } from './presets';

/** effects side by side between an oscillator and the output */
function fxPatch(fx: [type: string, params?: Record<string, number>, bypass?: boolean][]): { p: Patch; mods: ModuleInst[] } {
  const ids: number[] = [];
  const p = make('elastic', (add, wire) => {
    const main = add('fm1', 0, 0), osc = add('osc', 0, 0), out = add('output', 0, 0);
    wire(main, 'pitch', osc, 'pitch');
    for (const [type, params] of fx) {
      const m = add(type, 0, 0, params ?? {});
      if (DEFS[type].inputs.some((q) => q.name === 'in')) wire(osc, 'out', m, 'in');
      if (type !== 'steps') wire(m, DEFS[type].outputs[0].name, out, 'l');
      ids.push(m);
    }
  });
  const mods = ids.map((id) => p.modules.find((x) => x.id === id)!);
  fx.forEach(([, , bypass], i) => { if (bypass) mods[i].bypass = true; });
  return { p, mods };
}
const use = (p: Patch, m: ModuleInst): LineUse => lineBudget(p).modules.find((u) => u.id === m.id)!;
const without = <T>(read: () => T): T => withPatchCapacity(true, read, true, false, true, true, undefined, false);
const long = { length: 1900, time: 250 };

describe('elastic effect memory', () => {
  it('leaves a patch that fits as saved alone', () => {
    const { p } = fxPatch([['delay', { length: 1500, time: 250 }], ['delay', { length: 1500, time: 250 }, true], ['reverb', {}, true]]);
    expect(lineBudget(p)).toMatchObject({ fits: true, reclaimed: 0 });
    expect(lineChanges(lineBudget(p))).toEqual([]);
  });

  it('shortens the Delays that are off first, and alike, and changes neither the patch nor its binary', () => {
    const { p, mods: [on, offA, offB] } = fxPatch([['delay', long], ['delay', long, true], ['delay', long, true]]);
    const before = structuredClone(p), bin = without(() => encodePatch(p, true));
    const b = lineBudget(p);
    expect(b).toMatchObject({ fits: true, reclaimed: 1 });
    expect(use(p, on)).toMatchObject({ savedMs: 1900, effectiveMs: 1900 });
    expect(use(p, offA).effectiveMs).toBe(use(p, offB).effectiveMs);
    expect(use(p, offA).effectiveMs).toBeLessThan(1900);
    expect(lineChanges(b).map((u) => u.id)).toEqual([offA.id, offB.id]);
    expect(encodePatch(p)).toEqual(bin);
    expect(p).toEqual(before);
    p.modules = p.modules.filter((m) => m !== offB);
    p.cables = p.cables.filter((c) => c.from.module !== offB.id && c.to.module !== offB.id);
    expect(use(p, offA).effectiveMs).toBe(1900);
  });

  it('never goes under what a Delay plays: its time, twice with ping-pong, less at a lower rate', () => {
    for (const [extra, ms] of [[{}, 1010], [{ pingpong: 1 }, 2010], [{ rate: 1 }, 510], [{ rate: 2, pingpong: 1 }, 510]] as const) {
      // beside a reserved Delay that grows until nothing more fits
      const { p, mods: [m, fill] } = fxPatch([['delay', { length: 3000, time: 1001, ...extra }], ['delay', { length: 10, time: 1 }]]);
      let shortest = Infinity, l = 10;
      for (; l <= DELAY_LENGTH_MAX && (fill.params.length = reserveLength(l), lineBudget(p).fits); l += 10) shortest = use(p, m).effectiveMs!;
      expect(l, JSON.stringify(extra)).toBeLessThan(DELAY_LENGTH_MAX);
      expect(shortest, JSON.stringify(extra)).toBeGreaterThanOrEqual(ms);
      expect(shortest, JSON.stringify(extra)).toBeLessThanOrEqual(ms + 10);
      expect(m.params.length).toBe(3000);
    }
  });

  it('protects both Delays on a single MIDI-learned card row', () => {
    const { p, mods: [a, b] } = fxPatch([['delay', { ...long, length: 2500 }], ['delay', { ...long, length: 2500 }]]);
    const card = makeAssembly(p, [a.id, b.id], 'echo');
    card.params = [{ module: a.id, param: 'time', label: 'Time', also: [{ module: b.id, param: 'time' }] }];
    expect(lineBudget(p).fits).toBe(true);
    p.midiLearn = [{ src: 20, module: a.id, param: 'time' }];
    expect(lineBudget(p).fits).toBe(false);
  });

  it('keeps all of a Delay that is reserved, synced, on Tape, or whose time or rate something moves', () => {
    const cases: [string, (m: ModuleInst, p: Patch) => void, boolean][] = [
      ['reserved', (m) => { m.params.length = reserveLength(1900); }, true],
      ['synced', (m) => { m.params.sync = 1; }, true],
      ['tape', (m) => { m.params.tape = 1; }, true],
      ['morph', (m) => { m.paramsB = { ...m.params, fb: 0.1 }; }, true],
      ['pin on time', (m, p) => { m.map!.p1 = ['time']; connect(p, DEFS, { module: p.modules.find((x) => x.type === 'osc')!.id, port: 'out' }, { module: m.id, port: 'p1' }); }, true],
      ['pin on feedback', (m, p) => { m.map!.p1 = ['fb']; connect(p, DEFS, { module: p.modules.find((x) => x.type === 'osc')!.id, port: 'out' }, { module: m.id, port: 'p1' }); }, false],
      ['midi on time', (m, p) => { p.midiLearn = [{ src: 20, module: m.id, param: 'time' }]; }, true],
      ['midi on mix', (m, p) => { p.midiLearn = [{ src: 20, module: m.id, param: 'mix' }]; }, false],
      ['free', () => {}, false],
    ];
    for (const [name, change, whole] of cases) {
      const { p, mods: [m] } = fxPatch([['delay', long], ['delay', { length: 3000, time: 100 }]]);
      change(m, p);
      expect(lineBudget(p).fits, name).toBe(true);
      // (the second Delay gives all it can before a third needs the first one's)
      const tight = fxPatch([['delay', long], ['delay', { length: reserveLength(3000), time: 100 }]]);
      change(tight.mods[0], tight.p);
      const b = lineBudget(tight.p);
      expect(b.fits, name).toBe(!whole);
      if (!whole) expect(use(tight.p, tight.mods[0]).effectiveMs, name).toBeLessThan(1900);
    }
  });

  it('keeps all of a Delay with a P-lock on its time', () => {
    const { p, mods: [m] } = fxPatch([['delay', long], ['delay', { length: reserveLength(3000), time: 100 }], ['steps']]);
    const steps = p.modules.find((x) => x.type === 'steps')!;
    expect(lineBudget(p).fits).toBe(true);
    steps.locks = [{ at: 0, module: m.id, param: 'mix', value: 0.5 }];
    expect(lineBudget(p).fits).toBe(true);
    steps.locks = [{ at: 0, module: m.id, param: 'time', value: 1500 }];
    expect(lineBudget(p).fits).toBe(false);
  });

  it('tells the FM-1 of a lock on a Delay\'s time in a pattern the binary leaves to the store', () => {
    const { p, mods: [m] } = fxPatch([['delay', long], ['steps']]);
    const steps = p.modules.find((x) => x.type === 'steps')!;
    const locked = (param: string) => {
      steps.patterns = [{ notes: [{ at: 0, len: 1, note: 60, vel: 100, chance: 100 }], locks: [{ at: 0, module: m.id, param, value: param === 'time' ? 1500 : 0.5 }] }] as ModuleInst['patterns'];
      return parseBinary(encodePatch(p, true, 0, 0, 'every'))!;
    };
    const index = (id: number) => p.modules.findIndex((x) => x.id === id);
    const time = locked('time');
    expect(time.patterns?.tracks ?? []).toEqual([]);
    expect(time.locks).toEqual([{ module: index(steps.id), rows: [[[index(m.id), 0]]], pats: [] }]);
    expect(locked('mix').locks).toEqual([]);
    // inside the patch it is written as ever: the row with its lock
    expect(parseBinary(encodePatch(p, true))!.locks).toMatchObject([{ rows: [[[index(m.id), 2]]], pats: [{ p: 1 }] }]);
  });

  it('then leaves effects that are off without memory, the last first, and none that plays', () => {
    const { p, mods } = fxPatch([['grain'], ['grain'], ['grain', {}, true], ['reverb', {}, true], ['grain', {}, true]]);
    const b = lineBudget(p);
    expect(b).toMatchObject({ fits: true, reclaimed: 2 });
    expect(mods.map((m) => use(p, m).parked)).toEqual([false, false, false, false, true]);
    expect(use(p, mods[4])).toMatchObject({ bytes: 0, savedBytes: LINES.grain });
    for (const m of p.modules) delete m.bypass;
    expect(lineBudget(p).fits).toBe(false);
    expect(lineChanges(lineBudget(p))).toEqual([]);
  });

  it('never parks a Delay whose length the user reserved', () => {
    const at = (length: number) => fxPatch([['delay', { length: reserveLength(2500), time: 1900 }], ['delay', { length, time: 1900 }, true]]).p;
    expect(lineBudget(at(3000))).toMatchObject({ fits: true, reclaimed: 2 });
    expect(lineBudget(at(reserveLength(3000))).fits).toBe(false);
  });

  it('counts every line as saved for an FM-1 without it, and refuses to encode for it', () => {
    const { p } = fxPatch([['delay', long], ['delay', long, true], ['delay', long, true]]);
    without(() => {
      expect(deviceBudget(p).over.map((i) => i.key)).toEqual(['memory']);
      expect(lineChanges(lineBudget(p))).toEqual([]);
      expect(() => encodePatch(p)).toThrow(/over the FM-1 budget/);
    });
    // a caller that names an older FM-1 (no voice pool) without a word about elastic memory
    expect(withPatchCapacity(true, () => lineBudget(p).fits, true, true, true, false)).toBe(false);
    expect(lineBudget(p).fits).toBe(true);
  });

  it('holds a reservation through JSON, the check of a loaded patch and the binary, at the same whole length', () => {
    for (const ms of [10, 700, 1900, DELAY_LENGTH_MAX]) {
      expect(lengthReserved(ms)).toBe(false);
      const { p, mods: [m] } = fxPatch([['delay', { length: reserveLength(ms) }]]);
      const back = validatePatch(JSON.parse(JSON.stringify(p)), DEFS).modules.find((x) => x.id === m.id)!;
      expect(back.params.length).toBe(m.params.length);
      expect(lengthReserved(back.params.length)).toBe(true);
      const raw = toQ16(back.params.length);
      expect(raw - ms * 65536).toBe(ms === DELAY_LENGTH_MAX ? -1 : 1);
      expect((raw + 32768) >> 16).toBe(ms);   // (engine.c dly_samples)
      expect(use(p, m)).toMatchObject({ mode: 'manual', savedMs: ms, bytes: delayBytes(ms) });
    }
  });

  it('makes room for a Wavetable\'s tables from Delays that hold more than they play', () => {
    const { p, mods: [, , m] } = fxPatch([['delay', long], ['delay', long], ['wavetable']]);
    const saved = without(() => lineBudget(p));
    expect(saved).toMatchObject({ fits: true, wtSine: true });
    expect(m.type).toBe('wavetable');
    expect(lineBudget(p)).toMatchObject({ fits: true, wtSine: false, reclaimed: 0 });
    for (const d of p.modules) if (d.type === 'delay') d.params.length = reserveLength(1900);
    expect(lineBudget(p)).toMatchObject({ fits: true, wtSine: true });   // (the sine, as before: never a refusal)
    expect(lineChanges(lineBudget(p))).toEqual([]);
  });

  it('measures the length row with every other line as saved', () => {
    const { p, mods: [m, other] } = fxPatch([['delay', { length: 200, time: 100 }], ['delay', long]]);
    m.params.length = delayRoom(p, m.id);
    expect(lineChanges(lineBudget(p))).toEqual([]);
    expect(use(p, other).effectiveMs).toBe(1900);
  });

  it('names the control that frees each effect\'s memory', () => {
    const { p, mods } = fxPatch([['delay', long], ['reverb'], ['chorus'], ['grain'], ['stutil', { dl: 10, dr: 2 }], ['stutil', { dl: 9, dr: 10 }], ['limit'], ['comb'], ['string'], ['reverb', {}, true]]);
    const by = (i: number) => use(p, mods[i]).adjust;
    expect(by(0)).toMatchObject({ action: 'lower', param: 'length', frees: delayBytes(1900) - delayBytes(10) });
    for (const i of [1, 2, 3, 6, 7]) expect(by(i), mods[i].type).toMatchObject({ action: 'bypass', param: null });
    expect(by(4)).toMatchObject({ action: 'lower', param: 'dl' });
    expect(by(4).also).toBeUndefined();
    expect(by(5)).toMatchObject({ action: 'lower', param: 'dr', also: 'dl' });   // (one alone frees nothing)
    expect(by(8).action).toBe('remove');
    expect(by(9).action).toBe('remove');   // (it is off already)
    expect(adjustText(p, by(0))).toBe('Delay: lower LENGTH');
    expect(adjustText(p, by(5))).toMatch(/: lower DELAY R and DELAY L$/);
    const all = lineAdjustments(lineBudget(p));
    expect(all).toHaveLength(mods.length);
    expect(all.map((a) => a.frees)).toEqual(all.map((a) => a.frees).sort((a, b) => b - a));
    without(() => expect(use(p, mods[1]).adjust.action).toBe('remove'));
  });
});
