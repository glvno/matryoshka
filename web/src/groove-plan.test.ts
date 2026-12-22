// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, expect, it } from 'vitest';
import { encodePatch, setPatchCapacity } from './patchbin';
import { newPart, patchesFor, Planner } from './groove-plan';

afterEach(() => setPatchCapacity(true));

it('fits two Monoliths, Hera and Verona across two FM-1s with larger banks', () => {
  const parts = ['Monolith D', 'Monolith D', 'Hera 6', 'Verona Drum 1'].map(newPart);
  const planner = new Planner();
  expect(planner.canAdd(parts.slice(0, 3), 2, parts[3].name)).toBe(true);
  const lineup = planner.arrange(parts, 2);
  const patches = patchesFor(lineup.plans[0], lineup);
  expect(patches.map(p => p.voices)).toEqual(expect.arrayContaining([[1, 5], [1, null]]));
  expect(patches.every(p => p.room)).toBe(true);
  expect(patches.some(p => encodePatch(p.patch!, false, 0, 1).length > 3840)).toBe(true);
});

it('finds room on older firmware by moving a previous pick and rejects a fourth instrument with no compatible split', () => {
  setPatchCapacity(false);
  const planner = new Planner();
  const parts = ['Monolith D', 'Mono Lead', 'Hera 6'].map(newPart);
  expect(planner.canAdd(parts, 2, 'Verona Drum 1')).toBe(true);
  parts.push(newPart('Verona Drum 1'));
  const lineup = planner.arrange(parts, 2);
  expect(lineup.plans[0].groups).toEqual([[0, 2], [1, 3]]);
  for (const result of patchesFor(lineup.plans[0], lineup)) {
    const p = result.patch!;
    expect(p.modules.filter(m => m.type === 'steps')).toHaveLength(2);
    expect(encodePatch(p, false, 0, 1).length).toBeLessThanOrEqual(3840);
  }
  parts.splice(1, 1, newPart('Monolith D'));
  expect(planner.canAdd(parts.slice(0, 3), 2, 'Verona Drum 1')).toBe(false);
  expect(planner.canAdd(parts.slice(0, 3), 2, 'Light Kit')).toBe(true);
});

it('rechecks the same addition after a machine or requirement change and distinguishes duplicates', () => {
  setPatchCapacity(false);
  const planner = new Planner();
  const parts = [newPart('Monolith D')];
  expect(planner.canAdd(parts, 1, 'Monolith D')).toBe(true);
  parts[0].keepFx = true;
  expect(planner.canAdd(parts, 1, 'Monolith D')).toBe(false);
  expect(planner.canAdd(parts, 2, 'Monolith D')).toBe(true);
  parts.push(newPart('Monolith D'));
  expect(planner.arrange(parts, 2).plans[0].groups).toEqual([[0], [1]]);
  expect(planner.arrange(parts, 1).plans).toEqual([]);
  parts[0].keepFx = false;
  expect(planner.arrange(parts, 1).plans[0].groups).toEqual([[0, 1]]);
});

it('prefers a sidechain sender on the other FM-1 and considers a three plus one split', () => {
  const planner = new Planner();
  const parts = ['Light Kit', 'Mono Lead', 'Mono Lead', 'Mono Lead'].map(newPart);
  parts[0].sidechainOut = true;
  for (const part of parts.slice(1)) part.sidechainIn = true;
  const lineup = planner.arrange(parts, 2);
  expect(lineup.plans[0]).toEqual({ groups: [[0], [1, 2, 3]], unmatched: [] });
  expect(planner.canAdd(parts, 2, 'Mono Lead')).toBe(false);
});
