// SPDX-License-Identifier: GPL-3.0-only
// The CPU model's calibration on the test rig (scripts/cpu-costs.ts RIG; src/cpu.ts CpuTable.rig), worked out from the rig's
// surveys of the factory patches (tools/rig_cpu_survey.py): prints the constants to freeze in cpu-costs.ts and a table of
// each factory patch: the rig, the estimate before (the table's scale of 2026-10-20, no factors) and after.
//   - a target: by default the 1.45 release’s largest steady peak across both layouts, stopped and running (src/cpu-survey.ts);
//   - the scale and the fixed time per block: least squares of the targets on the estimate before (est = a x before + b);
//   - each factory engine's factor: the most any of its patch's targets needs, so the estimate reads at least what the rig
//     measured at every voice count it played;
//   - an engine the rig measured at several voice counts instead gets a factor for its modules inside a poly group
//     (CpuTable.rig.voices): least squares of the rig's rise from one voice count to the next on the estimate's, over every
//     patch of that engine measured at several counts; the same factor for its other modules; and its own time a block
//     (CpuTable.rig.blockUs), the least that makes the estimate read at least the rig at every count (none where the
//     estimate already does: then the least factor on its other modules that still does);
//   - the master FX bus's factor (CpuTable.rig.fx): least squares of the rig's rise, from a poly factory patch as shipped
//     to the same patch with every stage of its bus on, on the estimate's rise (POLY); those patches then count as
//     targets of their engines too, so the estimate with every stage on still reads at least the rig.
// Run from web/: npx vite-node scripts/cpu-rig-fit.ts [--table PATH]   (--table: another table, such as
// scripts/cpu-costs-emu.ts's, whose own scale stays: the 1.14 bank has no patch without an engine of its own)
// Current factory bank: append --current ../build/survey-run.json ../build/survey.json (rig_cpu_survey.py,
// one or more complete captures of presets.h). A single voice count cannot identify both the voice slope
// and the per-block term: keep the measured block term and FX factor, refit the common engine/voice factor.
import { readFileSync } from 'node:fs';
import { assembliesOf, parentOf } from '../src/assembly';
import { CPU as SHIPPED, CPU_MARGIN, CPU_VOICE_TOP, cpuEstimate, type CpuTable } from '../src/cpu';
import { currentPoints, enableEffects, historical, releasePreset, surveyedTable, setVoices, surveyPoints, voicesOf } from '../src/cpu-survey';
import type { Patch } from '../src/patch';
import { structureOf } from '../src/structure';

const at = process.argv.indexOf('--table');
const current = process.argv.indexOf('--current');
const files = current < 0 ? [] : process.argv.slice(current + 1, at > current ? at : undefined);
if (current >= 0 && !files.length) throw new Error('--current requires at least one rig_cpu_survey.py JSON file');
const CPU: CpuTable = at > 0 ? JSON.parse(readFileSync(process.argv[at + 1], 'utf8')) : files.length ? SHIPPED : surveyedTable('1.45');
const BASE = { cyclesPerUs: 233.4, fixedUs: 23, idleUs: 24 };
const base: CpuTable = { ...CPU, cyclesPerUs: BASE.cyclesPerUs, fixedUs: BASE.fixedUs, cores: { ...CPU.cores!, idleUs: BASE.idleUs }, rig: undefined };
const ENGINE_NAME: Record<string, string> = { 'Hera 3': 'Hera 4', 'Hera 6': 'Hera 4' };
const engineOf = (p: Patch) => assembliesOf(p).find((x) => !parentOf(p, x.id) && x.name.toLowerCase() === (ENGINE_NAME[p.name] ?? p.name).toLowerCase());
const pts = files.length ? currentPoints(files).map((pt) => ({
  ...pt, bank: 'current', fx: false, was: cpuEstimate(pt.patch, CPU).us,
})) : Array.from(surveyPoints(), ({ name, bank, patch, fx, us }) => ({
  name, bank, patch, fx, us, v: voicesOf(patch), was: cpuEstimate(patch, base).us,
  variant: `${name} ${bank}${fx ? ' fx' : ''}`,
}));
type Point = typeof pts[number];
const bank = pts.filter((pt) => pt.bank === '1.14');
const plain = bank.filter((p) => !engineOf(p.patch));
const N = plain.length, sx = plain.reduce((s, p) => s + p.was, 0), sy = plain.reduce((s, p) => s + p.us, 0);
const sxx = plain.reduce((s, p) => s + p.was * p.was, 0), sxy = plain.reduce((s, p) => s + p.was * p.us, 0);
const frozen = new Set(plain.map((p) => p.name)).size < 3;
const a = frozen ? BASE.cyclesPerUs / CPU.cyclesPerUs : (N * sxy - sx * sy) / (N * sxx - sx * sx), b = frozen ? CPU.fixedUs - a * BASE.fixedUs : (sy - a * sx) / N;
const scaled: CpuTable = frozen ? { ...CPU, rig: undefined }
  : { ...base, cyclesPerUs: Math.round((10 * BASE.cyclesPerUs) / a) / 10, fixedUs: Math.round(b + a * BASE.fixedUs), cores: { ...base.cores!, idleUs: Math.round(a * BASE.idleUs) } };

// the FX drawers' factor: least squares of the rig's rise from each POLY patch as shipped to every effect on, on the
// estimate's rise (at the shipped engine factors: the rise is the effects' own cost), over 0.30..1.00
const pairs = pts.filter((p) => p.bank === 'poly' && !p.fx).map((off) => {
  const on = pts.find((p) => p.bank === 'poly' && p.fx && p.name === off.name && p.v === off.v);
  if (!on) throw new Error(`Missing effects reading for ${off.name} at ${off.v} voices`);
  return { off, on };
});
const withFx = (t: CpuTable, fx: number): CpuTable => ({ ...t, rig: { ...(t.rig ?? { engines: {}, survey: '' }), fx } });
let fx = CPU.rig?.fx ?? 1, fxErr = Infinity;
for (let i = 30; pairs.length && i <= 100; i++) {
  const t = withFx({ ...scaled, rig: CPU.rig }, i / 100);
  const err = pairs.reduce((s, { off, on }) => s + (cpuEstimate(on.patch, t).us - cpuEstimate(off.patch, t).us - (on.us - off.us)) ** 2, 0);
  if (err < fxErr) [fx, fxErr] = [i / 100, err];
}

// each engine's factor: the most any of its patch's targets needs (bisection on the estimate, which grows with it). An
// engine measured at two or more voice counts gets its voice factor from the rig's rises from one count to the next (the
// least that read at least the rig at every count made the estimate climb faster than the rig: Expander S at seven voices
// with every stage on read 91.3 % against the rig's 81.6 %), the same factor on its other modules, and its own time a
// block, the least with which it reads at least the rig at every count
const prior = files.length ? CPU.rig : undefined;
const engines: Record<string, number> = { ...prior?.engines }, voices: Record<string, number> = { ...prior?.voices }, blockUs: Record<string, number> = { ...prior?.blockUs };
const tableWith = (e: string, k: number, kv?: number, us = 0): CpuTable =>
  ({ ...scaled, rig: { engines: { [e]: k }, voices: kv === undefined ? undefined : { [e]: kv }, blockUs: { [e]: us }, fx, survey: '' } });
/** the least factor (to 0.01) with which `reads(k)` holds: the estimate grows with it */
const least = (reads: (k: number) => boolean): number => {
  let lo = 1, hi = 300;
  if (!reads(hi / 100)) throw new Error('No factor up to 3 covers the rig target');
  while (lo < hi) {
    const k = (lo + hi) >> 1;
    if (reads(k / 100)) hi = k;
    else lo = k + 1;
  }
  return hi / 100;
};
const byEngine = new Map<string, Point[]>();
for (const pt of pts) {
  const e = engineOf(pt.patch)?.name;
  if (files.length && !e) throw new Error(`No factory engine for ${pt.name}`);
  if (e) byEngine.set(e, [...(byEngine.get(e) ?? []), pt]);
}
const structures: Record<string, Record<string, number>> = {};
const slopes: Record<string, string> = {};
for (const [e, list] of byEngine) {
  const estimate = (pt: Point, t: CpuTable): number => cpuEstimate(pt.patch, t).us;
  // One factory voice count cannot determine both slope and intercept. Keep the block and FX terms.
  if (files.length) {
    engines[e] = least((k) => {
      const t = tableWith(e, k, undefined, blockUs[e]);
      return list.every((pt) => estimate(pt, t) >= pt.us);
    });
    if (voices[e] !== undefined) voices[e] = engines[e];
    continue;
  }
  if (new Set(list.map((pt) => pt.v)).size < 2) {
    const versions = new Map<string, number>();
    const graphs = list.map((pt) => ({ pt, id: structureOf(pt.patch, engineOf(pt.patch)!) }));
    for (const { pt, id } of graphs) {
      const k = least((k) => estimate(pt, tableWith(e, k)) >= pt.us);
      versions.set(id, Math.max(versions.get(id) ?? 0, k));
    }
    engines[e] = Math.max(...versions.values());
    // Keep one conservative factor unless it violates a historical fit bound or the factory headroom check.
    for (const { pt, id } of graphs) {
      const limit = pt.bank === '1.14' ? pt.us + 0.06 * CPU.blockUs : (CPU_VOICE_TOP - CPU_MARGIN) * CPU.blockUs;
      if (versions.get(id)! < engines[e] && estimate(pt, tableWith(e, engines[e])) > limit)
        (structures[e] ??= {})[id] = versions.get(id)!;
    }
    continue;
  }
  const steps: [Point, Point][] = [];
  for (const variant of new Set(list.map((pt) => pt.variant))) {
    const s = list.filter((pt) => pt.variant === variant).sort((x, y) => x.v - y.v);
    for (let i = 1; i < s.length; i++) steps.push([s[i - 1], s[i]]);
  }
  let kv = 1, err = Infinity;
  for (let i = 30; i <= 200; i++) {
    const t = tableWith(e, i / 100, i / 100);
    const r = steps.reduce((s, [x, y]) => s + (estimate(y, t) - estimate(x, t) - (y.us - x.us)) ** 2, 0);
    if (r < err) [kv, err] = [i / 100, r];
  }
  const short = Math.max(...list.map((pt) => pt.us - estimate(pt, tableWith(e, kv, kv))));
  if (short > 0) [engines[e], blockUs[e]] = [kv, Math.ceil(short)];
  else engines[e] = least((k) => list.every((pt) => estimate(pt, tableWith(e, k, kv)) >= pt.us));
  voices[e] = kv;
  slopes[e] = `${steps.length} rises, ${Math.sqrt(err / steps.length).toFixed(0)} us rms`;
}
const fitted: CpuTable = { ...scaled, rig: { engines, structures, voices, blockUs, fx, survey: '' } };

console.log(`structures: ${JSON.stringify(structures)}`);
if (files.length) console.log(`Current factory bank: ${byEngine.size} engines, ${files.join(', ')}. Before: input table. Scale, block times and FX retained.`);
else console.log(`scale: est = ${a.toFixed(3)} x before + ${b.toFixed(0)} us -> cyclesPerUs ${scaled.cyclesPerUs}, fixedUs ${scaled.fixedUs}, idleUs ${scaled.cores!.idleUs}`);
console.log(`engines: ${JSON.stringify(Object.fromEntries(Object.entries(engines).sort()))}`);
console.log(`voices: ${JSON.stringify(Object.fromEntries(Object.entries(voices).sort()))}` + (files.length ? '' : ` (${JSON.stringify(slopes)})`));
console.log(`blockUs: ${JSON.stringify(Object.fromEntries(Object.entries(blockUs).sort()))}`);
console.log(`fx: ${fx}` + (pairs.length ? ` (rise residual ${Math.sqrt(fxErr / pairs.length).toFixed(0)} us rms over ${pairs.length} pairs)` : ''));
console.log('\n| patch | voices | rig | before | after |\n|---|---:|---:|---:|---:|');
const pct = (us: number): string => `${((100 * us) / CPU.blockUs).toFixed(1)} %`;
for (const pt of pts.sort((x, y) => (x.variant < y.variant ? -1 : x.variant > y.variant ? 1 : x.v - y.v))) {
  const after = cpuEstimate(pt.patch, fitted).us;
  if (files.length && after < pt.us) throw new Error(`${pt.variant} v${pt.v}: fitted ${after} us under rig ${pt.us} us`);
  console.log(`| ${pt.variant} | ${pt.v} | ${pct(pt.us)} | ${pct(pt.was)} | ${pct(after)} |`);
}
for (const current of files.length ? [false] : [false, true]) {
  console.log(files.length ? '\nCurrent poly factory patches at 1..8 voices (after):' : current ? '\npoly factory patches with all effects at 1..8 voices (after):' : '\n1.14 poly patches at 1..8 voices (after):');
  const names = current ? pairs.map(({ off }) => off.name) : (files.length ? pts : bank).filter((pt) => pt.v > 1).map((pt) => pt.name);
  for (const n of new Set(names)) {
    const p = files.length ? pts.find((pt) => pt.name === n)!.patch : current ? releasePreset(n) : historical(n);
    if (current) enableEffects(p);
    console.log(`${n.padEnd(16)} ${Array.from({ length: 8 }, (_, i) => {
      const q = structuredClone(p);
      setVoices(q, i + 1);
      return `${i + 1}: ${((100 * cpuEstimate(q, fitted).us) / CPU.blockUs).toFixed(1)}`;
    }).join('  ')}`);
  }
}
