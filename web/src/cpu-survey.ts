// SPDX-License-Identifier: GPL-3.0-only
// Inputs shared by the offline rig fit and its regression tests. Each reading is the largest steady time
// (median after the first sample) across 0/1/4/8 held notes. No phase shed a voice or overloaded.
import { readFileSync } from 'node:fs';
import { assemblyById, bypassAssembly, rackOf } from './assembly';
import { DEFS } from './modules';
import { validatePatch, type Patch } from './patch';
import { deviceView } from './poly';
import { FM1_PRESETS } from './presets';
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

/** Current factory patches without a drawer share their reading between the two factory runs. */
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
    const patch = FM1_PRESETS[name]();
    setVoices(patch, Number(voices));
    if (fx) enableEffects(patch);
    yield { bank: 'poly', name, patch, fx: !!fx, us: Math.max(...readings) };
  }
  for (const [label, readings] of Object.entries({ ...steadyPeakUs.current, ...steadyPeakUs.factoryfx })) {
    const name = label.replace(/ fx$/, ''), fx = label !== name;
    const patch = FM1_PRESETS[name]();
    if (fx) enableEffects(patch);
    yield { bank: 'factory', name, patch, fx, us: Math.max(...readings) };
  }
}
