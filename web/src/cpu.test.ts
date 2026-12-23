// SPDX-License-Identifier: GPL-3.0-only
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { cardCosts, cardCostText, CPU, CPU_MARGIN, cpuEstimate, runCost, SAMPLER_HALF_ROW, type CpuTable } from './cpu';
import { packSample, setStoredSample } from './adpcm';
import { allModules, assembliesOf, assemblyById, bypassAssembly, deviceModules, drawers, ownerOf, rackOf, type AssemblyInst } from './assembly';
import { cpuChecks, looseModel } from './cpu-checks';
import { DEFS } from './modules';
import { addModule, connect, emptyPatch, EDITOR_ONLY } from './patch';
import { FM1_PRESETS } from './presets';
import { relocatedPatches } from './community-factory';
import { withParts } from './test-poly';
import { historical, surveyPoints, voicesOf } from './cpu-survey';
import { steadyPeakUs } from './cpu-survey-1.45.json';
import { acid, twoOpFM } from './test-patches';

describe('CPU estimate', () => {
  it('charges moving oscillator pitch from the active wide LFO rate', () => {
    const p = emptyPatch();
    const lfo = addModule(p, DEFS.lfo, 0, 0), osc = addModule(p, DEFS.osc, 0, 0), out = addModule(p, DEFS.output, 0, 0);
    Object.assign(lfo.params, { wave: 1, rate: .02, wide: 55, range: 0 });
    connect(p, DEFS, { module: lfo.id, port: 'out' }, { module: osc.id, port: 'pitch' });
    connect(p, DEFS, { module: osc.id, port: 'out' }, { module: out.id, port: 'l' });
    const oscillatorCost = () => cpuEstimate(p).modules.find(m => m.id === osc.id)!.cycles;
    const slow = oscillatorCost();
    lfo.params.range = 3;
    expect(oscillatorCost()).toBeGreaterThan(slow);
    lfo.params.wide = .0008;
    expect(oscillatorCost()).toBe(slow);
  });
  it('counts Io 4 voice-level flaws before choosing the VCA gain fast path', () => {
    const p = relocatedPatches['Io 4']();
    const withFlaws = cpuEstimate(p);
    for (const a of p.assemblies ?? []) for (const f of a.poly?.flaws ?? []) f.level = 100;
    const withoutFlaws = cpuEstimate(p);
    const cost = (e: typeof withFlaws): number => e.modules.filter((m) => m.type === 'vca').reduce((sum, m) => sum + m.cycles, 0);
    expect(cost(withFlaws)).toBeGreaterThan(cost(withoutFlaws));
  });
  it('only discounts exact fixed gains, not nearby values or modulated gains', () => {
    const p = acid();
    const m = p.modules.find((m) => m.type === 'vca')!;
    const costs = { run: 500, cv: 0, dims: [{ param: 'gain', exact: [0, 1] }], grid: [100, 200, 500] };
    const cost = (gain: number, moved = false): number => {
      m.params.gain = gain;
      return runCost(m, costs, new Set(['in', 'cv']), new Set(['out']), new Set(moved ? ['gain'] : []));
    };
    expect(cost(0)).toBeLessThan(cost(.01));
    expect(cost(1)).toBeLessThan(cost(.99));
    expect(cost(1, true)).toBe(cost(.99));
    expect(cost(1 + 1e-7)).toBe(cost(1)); // both encode to the same Q16 gain
  });
  it('counts a played Sampler at its fastest, the cap two octaves above the root (D-1622)', () => {
    const p = emptyPatch();
    const m = addModule(p, DEFS.sampler, 0, 0);
    m.params.sample = 1;
    const t = CPU.types.sampler;
    const cost = (inputs: string[], moved: string[] = []): number => runCost(m, t, new Set(inputs), new Set(['out']), new Set(moved));
    m.params.tune = 0;
    const still = cost(['gate']);
    expect(cost(['gate', 'pitch'])).toBeGreaterThan(still);
    expect(cost(['gate', 'tune'], ['tune'])).toBe(cost(['gate', 'pitch']));
    m.params.tune = 24;
    expect(cost(['gate'])).toBe(cost(['gate', 'pitch']));   // (the survey's highest tune point plays at the cap)
    m.params.tune = -24;
    expect(cost(['gate', 'pitch'])).toBe(cost(['gate'], ['tune']));
  });
  it('counts a Sampler whose sample is half rate on the survey\'s half-rate row, cheaper at the cap (D-1623)', () => {
    const p = emptyPatch();
    const m = addModule(p, DEFS.sampler, 0, 0);
    m.params.sample = 3;
    const t = CPU.types.sampler;
    const cost = (): number => runCost(m, t, new Set(['gate', 'pitch']), new Set(['out']));
    const full = cost();
    try {
      expect(setStoredSample(3, packSample({ num: 3, name: 'H', pcm: new Int16Array(4000), root: 60, start: 0, loopStart: 0, loopEnd: 4000,
        release: 0, loop: true, releaseOn: false, half: true }))).toBe(true);
      expect(cost()).toBeLessThan(full * 0.8);
      m.params.sample = SAMPLER_HALF_ROW;
      setStoredSample(3, null);
      expect(cost()).toBe(full);   // (a sample number the editor holds no half-rate copy of: the usual rate)
    } finally {
      setStoredSample(3, null);
    }
  });
  it('has a cost for every module type (npm run cpu-costs after adding one)', () => {
    expect(Object.keys(CPU.types).sort()).toEqual(Object.keys(DEFS).filter((t) => !EDITOR_ONLY.has(t)).sort()); // the Scope never runs
  });

  const checks = cpuChecks(CPU.note);
  it('was counted on the patches it is checked on', () => {
    expect(CPU.checks.map((c) => c.name)).toEqual(checks.map((c) => c.name));
  });

  // the model against the emulator's count of the whole patch (its peak block, the note-on included): never more than 5 % low;
  // at most 15 % high, except where a module's cost depends on what it is fed or how fast a modulation moves (looseModel:
  // the table takes the worst case there)
  for (const { name, patch } of checks)
    it(`matches the counted engine: ${name}`, () => {
      const counted = CPU.checks.find((c) => c.name === name)!.cycles;
      const est = cpuEstimate(patch).cycles;
      expect(est).toBeGreaterThan(0.95 * counted);
      if (!looseModel(patch)) expect(est).toBeLessThan(1.15 * counted);
    });

  it('counts every part of a poly assembly', () => {
    const mono = cpuEstimate(acid());
    const poly = cpuEstimate(withParts(acid(), 4));
    expect(poly.cycles).toBeGreaterThan(3 * (mono.cycles - CPU.block) * 0.9);
    expect(poly.modules.find((m) => m.type === 'osc')!.copies).toBe(4);
  });

  it('counts a type\'s cold first copy once a block and takes it off every other copy (TypeCost.cold, D-1107)', () => {
    const p = withParts(acid(), 4);
    const copies = cpuEstimate(p).modules.filter((m) => m.type === 'osc').reduce((n, m) => n + m.copies, 0);
    const cold = 1000;
    const table = { ...CPU, types: { ...CPU.types, osc: { ...CPU.types.osc, cold } } };
    expect(copies).toBeGreaterThan(1);
    expect(cpuEstimate(p, table).cycles).toBeCloseTo(cpuEstimate(p).cycles - cold * (copies - 1), 6);
  });

  it('counts a bypassed module as a copy', () => {
    const p = acid();
    const f = p.modules.find((m) => m.type === 'filter')!;
    const on = cpuEstimate(p).cycles;
    f.bypass = true;
    expect(cpuEstimate(p).cycles).toBeLessThan(on - 20000);
  });

  it('turns the oscillator FM mode on with the pm input and index, or a parameter input moving the index', () => {
    const p = twoOpFM();
    const osc = p.modules.filter((m) => m.type === 'osc');
    const costs = cpuEstimate(p).modules.filter((m) => m.type === 'osc').map((m) => m.cycles);
    expect(Math.max(...costs)).toBeGreaterThan(1.8 * Math.min(...costs));
    expect(osc.length).toBe(2);
  });

  it('puts a factory patch well inside the FM-1, a reverb at about a fifth', () => {
    expect(cpuEstimate(acid()).use).toBeLessThan(0.3);
    const reverb = CPU.types.reverb.run / CPU.cyclesPerUs / CPU.blockUs;
    expect(reverb).toBeGreaterThan(0.1);
    expect(reverb).toBeLessThan(0.3);
  });
});
describe('CPU estimate against both 1.45 layouts, stopped and running', () => {
  const points = [...surveyPoints()];
  it('covers the historical bank, all factory sounds and the voice/effect pairs', () => {
    expect(points).toHaveLength(107);
    expect(points.filter((p) => p.bank === 'factory' && !p.fx).map((p) => p.name).sort()).toEqual(Object.keys(FM1_PRESETS).sort());
  });
  for (const { name, patch, fx, bank, us } of points) {
    it(`${bank} ${name}, ${voicesOf(patch)} voices${fx ? ', effects on' : ''}: covers the rig plus the safety margin`, () => {
      const minimum = us / CPU.blockUs + CPU_MARGIN;
      const estimate = cpuEstimate(patch).use;
      expect(estimate).toBeGreaterThanOrEqual(minimum);
      if (bank === '1.14') expect(estimate).toBeLessThanOrEqual(minimum + 0.06);
      if (bank === 'poly') expect(estimate).toBeLessThanOrEqual(minimum + 0.04);
      if (bank === 'factory' && !fx) expect(estimate).toBeLessThanOrEqual(1);
    });
  }
});

/** The separate two-core comparison predates the ear guard
 * (1.36.3, D-1128, CpuTable.earGuard), and the Quantizer's kernel before #1792 (its row counted on 1.38.0: every sample
 * searched the scale; Hera 6's quantizers) */
const SURVEYED: CpuTable = {
  ...CPU,
  earGuard: 0,
  types: {
    ...CPU.types,
    quant: { run: 2076, cv: 86, dims: [{ param: 'scale', values: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10] }, { input: 'in' }], grid: [2171, 35783, 2076, 23623, 2076, 23623, 2038, 18759, 2038, 18759, 2076, 23623, 2076, 23623, 2057, 21191, 2057, 21191, 1981, 11463, 1961, 9030] },
  },
};

// #802: the saving attributed to the second core cannot exceed what the rig saved, allowing idle cost and noise.
describe('CPU estimate with two cores (docs/measurements/cpu-survey-2026-11-14-rig-reverb-split-off.json)', () => {
  type Reading = { name: string; n8_samples: number[]; n8_shed: number };
  const read = (f: string) => new Map((JSON.parse(readFileSync(new URL(`../../docs/measurements/${f}`, import.meta.url), 'utf8')) as Reading[]).map((r) => [r.name, r]));
  const two = read('cpu-survey-2026-11-14-rig-reverb.json'), one = read('cpu-survey-2026-11-14-rig-reverb-split-off.json');
  const steady = (r: Reading) => [...r.n8_samples.slice(1)].sort((a, b) => a - b)[(r.n8_samples.length - 2) >> 1];
  for (const name of Object.keys(steadyPeakUs.bank114)) {
    const s = two.get(name), o = one.get(name);
    if (!s || !o || o.n8_shed) continue;
    it(`never promises more than the second core saved on the rig: ${name}`, () => {
      const e = cpuEstimate(historical(name), SURVEYED);
      expect(e.oneCoreUs - e.us).toBeLessThanOrEqual(steady(o) - steady(s) + 60);   // (60 us: the second core's idle cost and its noise)
    });
  }
});

// #942: each card's share of the block, a poly card's per voice, an assembly card the sum of everything inside it
describe('card costs', () => {
  const p = relocatedPatches['Io 4']();
  const est = cpuEstimate(p);
  const costs = cardCosts(p, est);
  const block = CPU.cyclesPerUs * CPU.blockUs;
  it('gives each module its share of the block, all its copies', () => {
    for (const m of est.modules) expect(costs.modules.get(m.id)!.share).toBeCloseTo(m.cycles / block, 9);
  });
  it('gives a module of a poly group what one voice costs', () => {
    const poly = est.modules.find((m) => m.copies > 1)!;
    const c = costs.modules.get(poly.id)!;
    expect(c.voices).toBe(poly.copies);
    expect(c.perVoice! * c.voices!).toBeCloseTo(c.share, 9);
    expect(cardCostText(c)).toMatch(/%\/v$/);
  });
  it('sums an assembly card over every module inside it, its voices too', () => {
    const top = assembliesOf(p).find((a) => a.poly)!;
    const ids = new Set(allModules(p, top));
    const inside = est.modules.filter((m) => ids.has(m.id));
    const c = costs.assemblies.get(top.id)!;
    expect(c.share).toBeCloseTo(inside.reduce((s, m) => s + m.cycles, 0) / block, 9);
    expect(c.perVoice).toBeCloseTo(inside.filter((m) => m.copies > 1).reduce((s, m) => s + m.cycles / m.copies, 0) / block, 9);
  });
  it('leaves out a card the FM-1 never runs (the Scope)', () => {
    const q = relocatedPatches['Io 4']();
    const scope = addModule(q, DEFS.scope, 0, 0);
    expect(cardCosts(q, cpuEstimate(q)).modules.has(scope.id)).toBe(false);
  });
  it('gives an instrument card its own modules and its FX drawer card its effects (#1214), adding up to the instrument', () => {
    const name = Object.keys(FM1_PRESETS).find((n) => drawers(FM1_PRESETS[n]()).some((d) => d.drawer!.taps))!;
    const q = FM1_PRESETS[name]();
    for (const e of rackOf(q).effects) bypassAssembly(q, assemblyById(q, e.asm)!, false);   // (effects on, so they cost)
    const d = drawers(q).find((x) => x.drawer!.taps)!, inst = ownerOf(q, d) as AssemblyInst;
    const e = cpuEstimate(q), c = cardCosts(q, e);
    const sum = (ids: number[]): number => e.modules.filter((m) => ids.includes(m.id)).reduce((s, m) => s + m.cycles, 0) / block;
    const fx = allModules(q, d), own = deviceModules(q, inst);
    expect(own.some((id) => fx.includes(id)), name).toBe(false);
    expect(sum(fx), name).toBeGreaterThan(0);
    expect(c.assemblies.get(inst.id)!.share).toBeCloseTo(sum(own), 9);
    expect(c.assemblies.get(d.id)!.share).toBeCloseTo(sum(fx), 9);
    expect(c.assemblies.get(inst.id)!.share + c.assemblies.get(d.id)!.share).toBeCloseTo(sum(allModules(q, inst)), 9);
  });
});
