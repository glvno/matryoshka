// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { VARIANTS } from './broken.ts';
import { checkAll, valuations } from './check.ts';
import { join, unreached } from './join.ts';
import { joinParts } from './modern/modern.ts';
import { SPIKE_SLICE } from './spike-slice.ts';
import { symbolicJoin } from './symbolic.ts';

it('reaches exactly the same states, rules and effects as enumeration under both save settings', () => {
  const c = { ...SPIKE_SLICE, maxHeld: 2 };
  const reference = checkAll(c);
  const results = valuations(c).map((_, v) => symbolicJoin(c, v));
  for (const [i, result] of results.entries()) {
    const check = result.checks[0];
    expect(check.problems).toEqual([]);
    expect(reference.reports[i]).toMatchObject(check.reports[0]);
  }
  expect(unreached(results.flatMap((r) => r.items))).toEqual(reference.unreached);
});

it.each(VARIANTS)('detects $id even if only one data value or setting exposes it', (v) => {
  const c = structuredClone(SPIKE_SLICE);
  c.maxHeld = 2;
  v.make(c);
  const runs = valuations(c).map((_, i) => symbolicJoin(c, i));
  const problems = [...runs.flatMap((r) => r.checks[0].problems), ...unreached(runs.flatMap((r) => r.items))];
  expect(problems.map((p) => p.kind)).toContain(v.expect);
});

it('preserves every reachable configuration across MODERN page exits, including the take and palette', () => {
  const parts = joinParts('');
  for (const p of parts) p.chart.maxHeld = 1;
  const expected = join(parts, undefined, 0), actual = symbolicJoin(parts, 0);
  expect(actual.problems).toEqual(expected.problems);
  expect(actual.items).toEqual(expected.items);
  expect(actual.taps).toEqual(expected.taps);
  expect(actual.starts).toEqual(expected.starts);
  for (const [i, check] of actual.checks.entries()) {
    expect(expected.checks[i].reports[0]).toMatchObject(check.reports[0]);
    expect(check.problems.map((p) => p.kind)).toEqual(expected.checks[i].problems.map((p) => p.kind));
  }
});
