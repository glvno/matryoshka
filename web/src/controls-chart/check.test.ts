// SPDX-License-Identifier: GPL-3.0-only
// The checker on the spike's chart: it passes as written, and every broken copy of it is rejected for the right reason.
import { describe, expect, it } from 'vitest';
import { runVariants } from './broken.ts';
import { checkAll } from './check.ts';
import { MINI } from './modern/modern.ts';
import { SPIKE_SLICE } from './spike-slice.ts';

describe('controls chart checker', () => {
  it('passes the spike chart (2 held)', () => {
    const { reports, problems, unreached } = checkAll({ ...SPIKE_SLICE, maxHeld: 2 });
    expect([...problems, ...unreached].map((p) => `${p.kind}: ${p.msg}`)).toEqual([]);
    expect(reports[0].configs).toBeGreaterThan(30000);
  });
  it("passes MODERN's chart translated from its rows (mini: S1 + S2, 2 held)", () => {
    const { problems, unreached } = checkAll({ ...MINI, maxHeld: 2 });
    expect([...problems, ...unreached].map((p) => `${p.kind}: ${p.msg}`)).toEqual([]);
  });
  it('rejects each broken copy for its own mistake', () => {
    for (const v of runVariants()) expect({ id: v.id, caught: v.caught }).toEqual({ id: v.id, caught: true });
  });
});
