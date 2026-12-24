// SPDX-License-Identifier: GPL-3.0-only
import { beforeEach, expect, it, onTestFinished } from 'vitest';
import { cpuSettings } from './cpu';
import { encodePatch, setPatchCapacity } from './patchbin';
import { newPart, patchesFor, Planner } from './groove-plan';

// These splits and tight fits are for older FM-1s.
beforeEach(() => {
  setPatchCapacity(false);
  return () => setPatchCapacity(true);
});

it('rechecks a four-track patch when the connected FM-1 changes capacity', () => {
  const planner = new Planner();
  const parts = ['Monolith D', 'Monolith D', 'Hera 6', 'Verona Drum 1'].map(newPart);
  parts[2].minVoices = 6;
  expect(planner.fits(parts, 1)).toBe(false);
  setPatchCapacity(true);
  const { warnOnly } = cpuSettings;
  cpuSettings.warnOnly = true;
  onTestFinished(() => { cpuSettings.warnOnly = warnOnly; });
  expect(planner.fits(parts, 1)).toBe(true);
  const lineup = planner.arrange(parts, 1);
  expect(lineup.plans[0].groups).toEqual([[0, 1, 2, 3]]);
  const [result] = patchesFor(lineup.plans[0], lineup);
  expect(result.voices).toEqual([1, 1, 6, null]);
  expect(result.shared).toBe(true);
  expect(encodePatch(result.patch!, false, 0, 1).length).toBeLessThanOrEqual(7680);
  setPatchCapacity(false);
  expect(planner.arrange(parts, 1).plans).toEqual([]);
});

it('finds room by moving a previous pick and rejects a fourth instrument with no compatible split', () => {
  const planner = new Planner();
  const parts = ['Monolith D', 'Mono Lead', 'Hera 6'].map(newPart);
  expect(planner.fits([...parts, newPart('Verona Drum 1')], 2)).toBe(true);
  parts.push(newPart('Verona Drum 1'));
  const lineup = planner.arrange(parts, 2);
  expect(lineup.plans[0].groups.map(g => g.length)).toEqual([2, 2]);
  for (const result of patchesFor(lineup.plans[0], lineup)) {
    const p = result.patch!;
    expect(p.modules.filter(m => m.type === 'steps')).toHaveLength(2);
    expect(encodePatch(p, false, 0, 1).length).toBeLessThanOrEqual(3840);
  }
  expect(planner.fits(['909 Kit', '909 Kit', '909 Kit', '909 Kit'].map(newPart), 2)).toBe(false);
});

it('rechecks the same addition after a machine or requirement change and distinguishes duplicates', () => {
  const planner = new Planner();
  const parts = [newPart('Monolith D')];
  const twice = [parts[0], newPart('Monolith D')];
  expect(planner.fits(twice, 1)).toBe(true);
  const four = [...twice, ...twice];
  expect(planner.fits(four, 1)).toBe(false);
  expect(planner.fits(four, 2)).toBe(true);
  expect(planner.arrange(four, 2).plans[0].groups.map(g => g.length)).toEqual([2, 2]);
  expect(planner.arrange(four, 1).plans).toEqual([]);
  parts[0].keepFx = true;
  parts.push(newPart('Monolith D'));
  expect(planner.arrange(parts, 1).results[3].drawers[0]).toBe('own');
});

it('takes a lineup whose CPU estimate is over 100 %, never one over another limit', () => {
  const parts = ['Light Kit', 'Silver Box', 'Algo Four'].map(newPart);
  parts[2].minVoices = 8;
  expect(new Planner().fits(parts, 1)).toBe(true);
  const heavy = new Planner().arrange(parts, 1).results[7];
  expect(heavy.cpu).toBeGreaterThan(100);
  expect(heavy.voices).toEqual([null, 1, 8]);
  expect(encodePatch(heavy.patch!, true, 0, 1).length).toBeLessThanOrEqual(3840);
  expect(new Planner().fits(['909 Kit', 'Monolith D', 'Algo Four'].map(newPart), 1)).toBe(false);
});

it('prefers a sidechain sender on the other FM-1 and considers a three plus one split', () => {
  const planner = new Planner();
  const parts = ['Light Kit', 'Mono Lead', 'Mono Lead', 'Mono Lead'].map(newPart);
  parts[0].sidechainOut = true;
  for (const part of parts.slice(1)) part.sidechainIn = true;
  const lineup = planner.arrange(parts, 2);
  expect(lineup.plans[0]).toEqual({ groups: [[0], [1, 2, 3]], unmatched: [] });
});

it('starts a poly synth with five voices, or the number asked for, and leaves its VOICES row free to go higher', () => {
  for (const kit of ['808 Core', '909 Core', 'Verona Core'])
    for (const [asked, voices] of [[0, 5], [3, 3], [8, 8]]) {
      const parts = [kit, 'Shush 101', 'Algo Four'].map(newPart);
      parts[2].minVoices = asked;
      const r = new Planner().arrange(parts, 1).results[7], p = r.patch!;
      expect(r.voices).toEqual([null, 1, voices]);
      const alloc = p.modules.filter(m => m.type === 'alloc').at(-1)!;
      const rows = p.assemblies!.flatMap(a => a.params).filter(row => row.module === alloc.id && row.param === 'voices');
      expect(alloc.params.voices).toBe(voices);
      expect(rows.map(row => row.top ?? 8)).toEqual([8]);
      expect(p.modules.find(m => m.type === 'fm1')!.params.limit ?? 0).toBe(0);   // (a limit would undo a higher VOICES)
      alloc.params.voices = 8;
      expect(encodePatch(p, true, 0, 1).length).toBeLessThanOrEqual(3840);
    }
});
