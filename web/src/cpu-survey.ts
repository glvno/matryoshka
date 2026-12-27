// SPDX-License-Identifier: GPL-3.0-only
// Inputs shared by the offline rig fit and its regression tests. Each reading is the largest steady time
// (median after the first sample) across 0/1/4/8 held notes. No phase shed a voice or overloaded.
import { readFileSync } from 'node:fs';
import { gunzipSync } from 'node:zlib';
import { assemblyById, bypassAssembly, rackOf } from './assembly';
import type { CpuTable } from './cpu';
import { factoryCompressorName } from './factory-compressor';
import { removeEffect } from './fx-drawer';
import { DEFS } from './modules';
import { validatePatch, type Patch } from './patch';
import { deviceView } from './poly';
import { factoryWithPatterns, FM1_PRESETS } from './presets';
import { steadyPeakUs } from './cpu-survey-1.45.json';

const survey = JSON.parse(readFileSync(new URL('./cpu-survey-factory-1.14.json', import.meta.url), 'utf8')) as { patches: Record<string, Patch> };
export const historical = (name: string) => validatePatch(structuredClone(survey.patches[name]), DEFS);
export const voicesOf = (p: Patch) => Math.max(1, ...deviceView(p, true).groups.map((g) => g.cfg.parts));
export function setVoices(p: Patch, voices: number): void {
  const top = voicesOf(p);
  for (const m of p.modules) if (m.type === 'alloc' && (m.params.voices ?? 1) === top) m.params.voices = voices;
}
export function enableEffects(p: Patch): void {
  for (const d of rackOf(p).drawers) for (const id of d.effects) bypassAssembly(p, assemblyById(p, id)!, false);
}

// Oracle V changed in place after 1.46.0. Both graphs are the named patches from that tag's cpuChecks(72):
// the shipped instrument with its drawer, and the standalone assembly wired for the emulator.
const oracle = JSON.parse(gunzipSync(readFileSync(new URL('./cpu-survey-oracle-v.json.gz', import.meta.url))).toString()) as {
  patches: Record<string, Patch>; checks: CpuTable['checks'];
};
export const releasePreset = (name: string): Patch => oracle.patches[name] ? structuredClone(oracle.patches[name]) : FM1_PRESETS[name]();

// Cached emulator counts have names but no graph IDs. Only replay the pair recorded in the released cpu-costs.json;
// new counts and the counter itself use the current graphs.
export function archivedChecks(counted: Record<string, number>): Record<string, Patch> {
  return oracle.checks.every(({ name, cycles }) => counted[name] === cycles) ? structuredClone(oracle.patches) : {};
}

/** Factory patches without a drawer share their reading between the two 1.45 factory runs. */
export function* surveyPoints() {
  for (const [name, readings] of Object.entries(steadyPeakUs.bank114))
    yield { bank: '1.14', name, patch: historical(name), fx: false, us: Math.max(...readings) };
  for (const [label, readings] of Object.entries(steadyPeakUs.voices114)) {
    const [, name, voices] = /^(.*) (\d+)$/.exec(label)!;
    const patch = historical(name);
    setVoices(patch, Number(voices));
    yield { bank: '1.14', name, patch, fx: false, us: Math.max(...readings) };
  }
  for (const [label, readings] of Object.entries(steadyPeakUs.poly)) {
    const [, name, voices, fx] = /^(.*) v(\d+)( fx)?$/.exec(label)!;
    const patch = releasePreset(name);
    setVoices(patch, Number(voices));
    if (fx) enableEffects(patch);
    yield { bank: 'poly', name, patch, fx: !!fx, us: Math.max(...readings) };
  }
  for (const [label, readings] of Object.entries({ ...steadyPeakUs.current, ...steadyPeakUs.factoryfx })) {
    const name = label.replace(/ fx$/, ''), fx = label !== name;
    const patch = releasePreset(name);
    if (fx) enableEffects(patch);
    yield { bank: 'factory', name, patch, fx, us: Math.max(...readings) };
  }
}

/** Release calibrations, independent of regenerated kernel grids and plan costs.
 * 1.45: 432efc759 cpu-costs.json with read order, no patch checks and both planCosts maps.
 * 1.32: e9135d1b3 cpu.test.ts SURVEYED (cpu-costs.json without patch checks, no ear guard,
 * read order and the pre-#1792 Quantizer), with both planCosts(SURVEYED) maps stored as CpuTable.schedule.
 * Gzipped so we can keep the original grids without another large generated source file or git at test time. */
export function surveyedTable(version: '1.32' | '1.45'): CpuTable {
  return JSON.parse(gunzipSync(readFileSync(new URL(`./cpu-survey-${version}.json.gz`, import.meta.url))).toString());
}

/** The November poly survey predates the factory Compressor (D-1241). */
export function surveyedPreset(name: string): Patch {
  const p = releasePreset(name);
  for (const e of rackOf(p).effects) if (assemblyById(p, e.asm)!.label === factoryCompressorName(name)) removeEffect(p, e.asm);
  return p;
}

type Reading = { name: string } & Record<string, number[] | number | string | boolean>;
const median = (v: number[]): number => [...v].sort((a, b) => a - b)[(v.length - 1) >> 1];
const PHASES = ['n0', 'n1', 'n4', 'n8'];
/** Complete factory captures from rig_cpu_survey.py. Count a shed phase at the voices it played. */
export function currentPoints(files: (string | URL)[]) {
  const pts: { name: string; variant: string; patch: Patch; v: number; us: number }[] = [];
  const elastic = files.map((file) => /(?:^|\/)cpu-survey-2026-12-24-elastic(?:-run)?\.json$/.test(String(file)));
  if (elastic.some(Boolean) && !elastic.every(Boolean)) throw new Error('Cannot merge different factory banks in one survey');
  const preset = elastic[0] ? releasePreset : (name: string) => FM1_PRESETS[name]();
  const names = new Map(Object.keys(FM1_PRESETS).map((name) => [name.toUpperCase(), name]));
  const bank = new Map<string, Patch>();
  for (const name of names.values()) bank.set(name, preset(name));
  for (const file of files) {
    // presets.h uses uppercase names; --run also reinstates patterns on some instruments.
    const missing = new Set(names.values());
    for (const r of JSON.parse(readFileSync(file, 'utf8')) as Reading[]) {
      const name = names.get(r.name.toUpperCase());
      if (!name || !missing.delete(name)) throw new Error(`${file}: unknown or duplicate patch ${r.name}`);
      const p = r.patterned ? factoryWithPatterns(name) : bank.get(name)!;
      const n = voicesOf(p);
      const variant = r.patterned ? `${name} patterned` : name;
      for (const ph of PHASES) {
        const samples = r[`${ph}_samples`];
        if (!Array.isArray(samples) || samples.length < 2 || !samples.every(Number.isFinite))
          throw new Error(`${file}: missing steady samples for ${name} ${ph}`);
        if (r[`${ph}_ovl`]) continue;
        const v = n - Number(r[`${ph}_shed`]);
        if (!Number.isInteger(v) || v < 1) throw new Error(`${file}: invalid remaining voices for ${name} ${ph}`);
        const us = median(samples.slice(1));
        const had = pts.find((pt) => pt.variant === variant && pt.v === v);
        if (had) had.us = Math.max(had.us, us);
        else {
          const patch = v === n ? p : structuredClone(p);
          if (v !== n) setVoices(patch, v);
          pts.push({ name, variant, v, us, patch });
        }
      }
    }
    if (missing.size) throw new Error(`${file}: missing ${[...missing].join(', ')}`);
  }
  for (const name of bank.keys()) if (!pts.some((pt) => pt.name === name)) throw new Error(`${name}: no unmuted measurement`);
  return pts;
}
