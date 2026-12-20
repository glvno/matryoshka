// SPDX-License-Identifier: GPL-3.0-only
// The static independence check on small charts: core buttons C and D, extra buttons A (group a) and B (group b).
import { describe, expect, it } from 'vitest';
import type { Chart, Region, Transition } from './format.ts';
import { independence, ruleName } from './independence.ts';
import { allButtons, CHARTS, CORE, GROUPS } from './modern/modern.ts';

const button = (id: string): Region => ({ id, control: 'button', states: ['up', 'down'], initial: 'up',
  on: [{ on: `press ${id}`, to: 'down' }, { on: `release ${id}`, to: 'up' }] });
/** C a button with a used mark that a latch region can lock open (common.ts held: down, down.used, or lock:C) */
const lockedC: Region[] = [
  { id: 'C', control: 'button', states: ['up', 'down', 'down.used'], initial: 'up', on: [{ on: 'press C', to: 'down' }, { on: 'release C', to: 'up' }] },
  { id: 'lock', states: ['none', 'C'], initial: 'none', latch: true, on: [] },
];
const chartWith = (x: Transition[], c: Region[] = [button('C')]): Chart => ({
  id: 't', doc: '', knobs: ['K'], effects: [], defs: {}, openDefs: [], conds: [], settings: {}, maxHeld: 3, quiet: 'x:x0', home: 'x:x0',
  regions: [...['A', 'B', 'D'].map(button), ...c, { id: 'x', states: ['x0', 'x1', 'x2'], initial: 'x0', on: x }],
});
const verdict = (x: Transition[], c?: Region[]) => {
  const r = independence(chartWith(x, c), ['C', 'D'], { a: ['A'], b: ['B'] });
  return { independent: r.groups[0].independent, needs: r.needs.map((n) => n.buttons.join(' ')) };
};
const linked = { independent: false, needs: ['A B'] }, apart = { independent: true, needs: [] };

describe('controls chart independence check', () => {
  it('links two groups through a rule whose guard holds one and whose trigger is the other', () => {
    expect(verdict([{ on: 'press A', if: 'B:down', to: 'x1' }])).toEqual({ independent: false, needs: ['A B'] });
  });
  it('takes a guard that names both alike with a core button (every other button up) as no link', () => {
    expect(verdict([{ on: 'press C', if: { all: ['A:up', 'B:up', 'D:up'] }, to: 'x1' }])).toEqual({ independent: true, needs: [] });
  });
  it("compares buttons by their whole held set: down in any state, or locked (A has no used mark and no lock, C has both)", () => {
    const heldC = { any: ['C:down|down.used', 'lock:C'] };
    expect(verdict([{ on: 'press D', if: { all: ['!A:down', '!B:down', { not: heldC }] }, to: 'x1' }], lockedC)).toEqual(apart);
    // (C down but not used is no held set: A cannot stand for it)
    expect(verdict([{ on: 'press D', if: { all: ['!A:down', '!B:down', '!C:down'] }, to: 'x1' }], lockedC)).toEqual(linked);
  });
  it("takes a rule triggered by one button as no link when a core button's press does the same (a twin)", () => {
    const byB: Transition = { on: 'press B', from: ['x0'], if: 'A:down', to: 'x1' };
    expect(verdict([byB])).toEqual(linked);
    expect(verdict([byB, { on: 'press C', from: ['x0'], if: 'A:down', to: 'x1' }])).toEqual(apart);
    expect(verdict([byB, { on: 'press C', from: ['x0'], if: 'A:down', to: 'x2' }])).toEqual(linked);
  });
  it('takes a turn that only one button at rest lets fire (a gate) as no link, but not a press or a guard it opens', () => {
    expect(verdict([{ on: 'turn K', if: { all: ['A:down', '!B:down'] }, to: 'x1' }])).toEqual(apart);
    expect(verdict([{ on: 'press D', if: { all: ['A:down', '!B:down'] }, to: 'x1' }])).toEqual(linked);
    expect(verdict([{ on: 'turn K', if: { any: ['A:down', '!B:down'] }, to: 'x1' }])).toEqual(linked);
  });
  it('links them through a shared state only one of them reaches', () => {
    expect(verdict([{ on: 'press A', to: 'x1' }, { on: 'press B', from: ['x1'], to: 'x2' }])).toEqual({ independent: false, needs: ['A B'] });
  });
  // (D-1964, proof (b): the group proofs compose only while this holds; a new rule that depends on buttons of two
  // groups fails here: put those buttons in one group, modern.ts GROUPS, and prove it)
  it("finds every rule of MODERN's chart within one button group (every slice, and S1 + S2, with all fourteen buttons)", () => {
    for (const id of [...Object.keys(CHARTS).filter((c) => /^S\d+$/.test(c)), 'S1+S2']) {
      const needs = independence(allButtons(id), CORE, GROUPS).needs;
      expect(needs.map((n) => `${id}: ${n.buttons.join(' ')} in no group, e.g. ${n.rules.slice(0, 3).map(ruleName).join(', ')}`)).toEqual([]);
    }
  });
  it('takes a shared state a core button reaches too as no link', () => {
    expect(verdict([{ on: 'press A', to: 'x1' }, { on: 'press C', to: 'x1' }, { on: 'press B', from: ['x1'], to: 'x2' }]))
      .toEqual({ independent: true, needs: [] });
  });
});
