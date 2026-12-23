// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { encodePatch } from './patchbin';
import { cpuSettings } from './cpu';
import type { Limit } from './groove-pair';
import { newPart, patchesFor, Planner } from './groove-plan';

it('finds room by moving a previous pick and rejects a fourth instrument with no compatible split', () => {
  const planner = new Planner();
  const parts = ['Monolith D', 'Mono Lead', 'Hera 6'].map(newPart);
  expect(planner.fits([...parts, newPart('Verona Drum 1')], 2)).toBe(true);
  parts.push(newPart('Verona Drum 1'));
  const lineup = planner.arrange(parts, 2);
  expect(lineup.plans[0].groups).toEqual([[0, 2], [1, 3]]);
  for (const result of patchesFor(lineup.plans[0], lineup)) {
    const p = result.patch!;
    expect(p.modules.filter(m => m.type === 'steps')).toHaveLength(2);
    expect(encodePatch(p, false, 0, 1).length).toBeLessThanOrEqual(3840);
  }
  parts.splice(1, 1, newPart('Monolith D'));
  expect(planner.fits(parts, 2)).toBe(false);
  expect(planner.fits([...parts.slice(0, 3), newPart('Light Kit')], 2)).toBe(true);
});

it('rechecks the same addition after a machine or requirement change and distinguishes duplicates', () => {
  const planner = new Planner();
  const parts = [newPart('Monolith D')];
  const twice = [parts[0], newPart('Monolith D')];
  expect(planner.fits(twice, 1)).toBe(true);
  parts[0].keepFx = true;
  expect(planner.fits(twice, 1)).toBe(false);
  expect(planner.fits(twice, 2)).toBe(true);
  parts.push(newPart('Monolith D'));
  expect(planner.arrange(parts, 2).plans[0].groups).toEqual([[0], [1]]);
  expect(planner.arrange(parts, 1).plans).toEqual([]);
  parts[0].keepFx = false;
  expect(planner.arrange(parts, 1).plans[0].groups).toEqual([[0, 1]]);
});

it('with CPU as a warning only, takes a lineup the estimate alone refuses, never one over another limit', () => {
  const parts = ['Light Kit', 'Silver Box', 'Algo Four'].map(newPart);
  const usual = new Planner().arrange(parts, 1).results[7];
  parts[2].minVoices = 8;
  const tooBig = ['Light Kit', 'Monolith D', 'Algo Four'].map(newPart);
  expect(new Planner().fits(parts, 1)).toBe(false);
  cpuSettings.warnOnly = true;
  try {
    const heavy = new Planner().arrange(parts, 1).results[7];
    expect(heavy.cpu).toBeGreaterThan(100);
    expect(heavy.voices).toEqual([null, 1, 8]);
    expect(encodePatch(heavy.patch!, false, 0, 1).length).toBeLessThanOrEqual(3840);
    parts[2].minVoices = 1;
    expect(new Planner().arrange(parts, 1).results[7].voices).toEqual(usual.voices);   // (still the lighter one unless asked)
    expect(new Planner().fits(tooBig, 1)).toBe(false);
  } finally { cpuSettings.warnOnly = false; }
});

it('prefers a sidechain sender on the other FM-1 and considers a three plus one split', () => {
  const planner = new Planner();
  const parts = ['Light Kit', 'Mono Lead', 'Mono Lead', 'Mono Lead'].map(newPart);
  parts[0].sidechainOut = true;
  for (const part of parts.slice(1)) part.sidechainIn = true;
  const lineup = planner.arrange(parts, 2);
  expect(lineup.plans[0]).toEqual({ groups: [[0], [1, 2, 3]], unmatched: [] });
});

it('writes the voice limit into the patch: Auto is five for three instruments with a poly one, else none', () => {
  const trio = ['808 Core', 'Shush 101', 'Algo Four'].map(newPart);
  const written = (limit: Limit, parts = trio) => {
    const r = new Planner(limit).arrange(parts, 1).results[(1 << parts.length) - 1];
    expect(r.patch!.modules.find(m => m.type === 'fm1')!.params.limit).toBe(r.limit);
    return r;
  };
  const free = written(0), auto = written('auto');
  expect([free.limit, auto.limit, written(8).limit]).toEqual([0, 5, 8]);
  expect(auto.voices[2]!).toBeGreaterThanOrEqual(free.voices[2]!);   // (the limit leaves room for more allotted voices)
  expect(written('auto', trio.slice(1)).limit).toBe(0);
  expect(written('auto', ['909 Core', 'Monolith D', 'Monolith D'].map(newPart)).limit).toBe(0);
  // Eight allotted voices cost no more than the five that may sound.
  trio[2].minVoices = 8;
  cpuSettings.warnOnly = true;
  try { expect(written('auto').cpu).toBeLessThan(written(0).cpu - 10); } finally { cpuSettings.warnOnly = false; }
});
