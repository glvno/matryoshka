// SPDX-License-Identifier: GPL-3.0-only
// The static independence check on small charts: core buttons C and D, extra buttons A (group a) and B (group b).
import { describe, expect, it } from 'vitest';
import type { Chart, Region, Transition } from './format.ts';
import { independence, ruleName } from './independence.ts';
import { allButtons, CORE, GROUPS } from './modern/modern.ts';

const button = (id: string): Region => ({ id, control: 'button', states: ['up', 'down'], initial: 'up',
  on: [{ on: `press ${id}`, to: 'down' }, { on: `release ${id}`, to: 'up' }] });
const chartWith = (x: Transition[]): Chart => ({
  id: 't', doc: '', knobs: [], effects: [], defs: {}, openDefs: [], conds: [], settings: {}, maxHeld: 3, quiet: 'x:x0', home: 'x:x0',
  regions: [...['A', 'B', 'C', 'D'].map(button), { id: 'x', states: ['x0', 'x1', 'x2'], initial: 'x0', on: x }],
});
const verdict = (x: Transition[]) => {
  const r = independence(chartWith(x), ['C', 'D'], { a: ['A'], b: ['B'] });
  return { independent: r.groups[0].independent, needs: r.needs.map((n) => n.buttons.join(' ')) };
};

describe('controls chart independence check', () => {
  it('links two groups through a rule whose guard holds one and whose trigger is the other', () => {
    expect(verdict([{ on: 'press A', if: 'B:down', to: 'x1' }])).toEqual({ independent: false, needs: ['A B'] });
  });
  it('takes a guard that names both alike with a core button (every other button up) as no link', () => {
    expect(verdict([{ on: 'press C', if: { all: ['A:up', 'B:up', 'D:up'] }, to: 'x1' }])).toEqual({ independent: true, needs: [] });
  });
  it('links them through a shared state only one of them reaches', () => {
    expect(verdict([{ on: 'press A', to: 'x1' }, { on: 'press B', from: ['x1'], to: 'x2' }])).toEqual({ independent: false, needs: ['A B'] });
  });
  // (D-1964, proof (b): the group proofs compose only while this holds; a new rule that depends on buttons of two
  // groups fails here: put those buttons in one group, modern.ts GROUPS, and prove it)
  it("finds every rule of MODERN's chart within one button group (S1, S2, S1 + S2 with all fourteen buttons)", () => {
    for (const id of ['S1', 'S2', 'S1+S2'] as const) {
      const needs = independence(allButtons(id), CORE, GROUPS).needs;
      expect(needs.map((n) => `${id}: ${n.buttons.join(' ')} in no group, e.g. ${n.rules.slice(0, 3).map(ruleName).join(', ')}`)).toEqual([]);
    }
  });
  it('takes a shared state a core button reaches too as no link', () => {
    expect(verdict([{ on: 'press A', to: 'x1' }, { on: 'press C', to: 'x1' }, { on: 'press B', from: ['x1'], to: 'x2' }]))
      .toEqual({ independent: true, needs: [] });
  });
});
