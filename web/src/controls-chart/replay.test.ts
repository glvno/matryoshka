// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { compare, comparison, FIELDS, observation, plan, replayPlan, type AgreeSpec, type Node } from './agree.ts';
import { compile, type Chart } from './format.ts';
import { RUNS } from './modern/modern.ts';
import { agreementJobs } from '../../scripts/controls-chart/matrix.ts';

it.each([false, true])('covers every fixture exactly once across the job parts (full: %s)', (full) => {
  const jobs = agreementJobs(Object.keys(RUNS), full);
  for (const [chart, fixtures] of Object.entries(RUNS)) {
    const selected = jobs.filter((j) => j.chart === chart);
    expect(selected.filter((j) => j.check)).toHaveLength(1);
    for (const fixture of fixtures) {
      const parts = selected.filter((j) => j.fixtures.split(' ').includes(fixture)).map((j) => j.part);
      expect(parts.length).toBeGreaterThan(0);
      expect(parts.sort()).toEqual(parts.map((_, i) => `${i + 1}/${parts.length}`).sort());
    }
  }
});

// REC and SEL can go down in either order. SEL pauses REC until its own hold fires. The knob switches pages,
// leaving room for a second route to the same held set, but not always enough time for another turn.
const chart: Chart = {
  id: 'holds', doc: 'Hold REC or SEL', maxHeld: 2, knobs: ['K2', 'PRESET'], settings: {}, conds: [], defs: {}, openDefs: [],
  quiet: { all: ['REC:up', 'SEL:up'] }, home: 'page:grid', effects: [{ id: 'record', kind: 'job' }],
  regions: [
    { id: 'REC', control: 'button', states: ['up', 'down', 'down.used'], initial: 'up',
      timers: [{ id: 'record', ms: 80, states: ['down'], paused: 'SEL:down' }], on: [
        { on: 'press REC', to: 'down' }, { on: 'release REC', to: 'up' },
        { on: 'after record', to: 'down.used', do: ['record'] },
      ] },
    { id: 'SEL', control: 'button', states: ['up', 'down', 'down.used'], initial: 'up',
      timers: [{ id: 'select', ms: 46, states: ['down'] }], on: [
        { on: 'press SEL', to: 'down' }, { on: 'release SEL', to: 'up' }, { on: 'after select', to: 'down.used' },
      ] },
    { id: 'page', states: ['grid', 'track'], initial: 'grid', on: [
      { on: 'turn K2', from: ['grid'], to: 'track' }, { on: 'turn K2', from: ['track'], to: 'grid' },
      { on: 'turn PRESET', from: ['track'], exit: { slice: 'device', entry: 'load' } },
    ] },
  ],
};

it('keeps the first playable countdown through a pause, and rejects a turn too close to expiry', () => {
  const k = compile(chart, {}), p = replayPlan(k, k.init);
  const path: string[] = [], delays = new Map<string, number>();
  for (const { node, depth } of p.walk(0, p.count)) {
    path.length = depth;
    path.push(k.events[node.event]);
    delays.set(path.join(', '), node.dt);
  }
  // REC first: 80 - 21 ms left at the start of the pause, then one ms past expiry. SEL first would leave 80.
  expect(delays.get('press REC, press SEL, after select, after record')).toBe(60);
  expect(delays.has('press REC, press SEL, after record')).toBe(false);
  expect(delays.get('press SEL, turn K2, after select')).toBe(26);
  expect(delays.has('press SEL, turn K2, turn K2')).toBe(false);
  expect(p.untimed).toBeGreaterThan(0);
});

it('replays the materialized tree in disjoint shards, counting a repeated path only once', () => {
  const k = compile(chart, {});
  const spec: AgreeSpec = {
    fixture: 'holds', env: {}, settings: {}, test: (c) => c[1] !== 0,
    skip: (c, _, e) => c[2] === 0 && e === 'turn PRESET',
    expect: (_, c) => ({ page: c[2] }), exits: { 'device:load': () => false },
    cats: [{ name: 'take', changed: (a, b) => a.take !== b.take, must: ['record'], may: [] }],
  };
  const test = (c: Uint8Array) => spec.test!(c, k);
  const p = plan(k, k.init, test), replay = replayPlan(k, k.init, test);
  expect([replay.enumerated, replay.untimed, replay.count]).toEqual([p.enumerated, p.untimed, p.nodes.length]);
  expect(Array.from({ length: replay.cfgs.length }, (_, i) => replay.cfgs.cfg(i))).toEqual(p.cfgs);
  const ordered: Node[] = [];
  function visit(parent: number) {
    for (const n of p.nodes) if (n.parent === parent) { ordered.push(n); visit(n.id); }
  }
  visit(-1);
  const [, empty] = observation(`O -1${' 0'.repeat(FIELDS.length)}`);
  const observed = new Map([[-1, empty]]);
  for (const n of p.nodes) observed.set(n.id, empty);
  const expected = compare(k, p, observed, spec), run = comparison(k, replay.cfgs, spec);
  // Meet later examples first. A prefix must still propagate its disagreement to the rest of that shard.
  for (let lo = ordered.length - 1; lo >= 0; lo--) {
    const chain = [ordered[lo]];
    while (chain[0].parent >= 0) chain.unshift(p.nodes[chain[0].parent]);
    const path: string[] = [];
    let bad = false;
    for (const { node, depth, prefix } of replay.walk(lo, lo + 1)) {
      expect([node, depth, prefix]).toEqual([chain[path.length], path.length, node.id !== ordered[lo].id]);
      path.push(k.events[node.event]);
      bad = run.check(node, empty, empty, !bad, prefix, () => path.slice());
    }
    expect(path.length).toBe(chain.length);
  }
  expect(run.result()).toEqual({ tested: expected.tested, groups: expected.groups,
    fields: expected.mismatches.length, firsts: expected.mismatches.filter((m) => m.first).length });
});
