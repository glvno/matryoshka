// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { compare, comparison, FIELDS, observation, plan, replayPlan, startOf, type AgreeSpec, type Node } from './agree.ts';
import { compile, type Chart } from './format.ts';
import { KEYS3, RUNS, specOf } from './modern/modern.ts';
import { compose } from './modern/compose.ts';
import { steps } from './modern/slices/steps.ts';
import { song } from './modern/slices/song.ts';
import { tracks } from './modern/slices/tracks.ts';
import type { Alphabet } from './modern/common.ts';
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
    expect([...replay.commands(lo, lo + 1)]).toEqual(chain.map(({ id, event, dt }, depth) => ({ id, depth, event, dt })));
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

it('keeps early and late inputs when a block widens and the next block begins', () => {
  // Nine switches give 512 configurations. The high-numbered knob needs more than a byte with the first-visit bit.
  const knobs = Array.from({ length: 130 }, (_, i) => `K${i}`);
  const regions = knobs.slice(-9).map((name) => ({
    id: name, states: ['off', 'on'], initial: 'off', on: [{ on: `turn ${name}`, to: 'on' }],
  }));
  const k = compile({ ...chart, knobs, regions, quiet: { all: [] }, home: `${regions[0].id}:off` }, {});
  expect(k.errors).toEqual([]);
  const p = replayPlan(k, k.init);
  expect(p.count).toBe(512 * knobs.length);
  const seen = new Uint8Array(p.count);
  for (const { node: n } of p.walk(0, p.count)) {
    if (n.event === 0 || n.event === knobs.length - 1 || Math.abs(n.id - 65536) <= 1) {
      expect(n.event).toBe(n.id % knobs.length);
      const expected = p.cfgs.cfg(n.from);
      if (n.event >= knobs.length - 9) expected[n.event - (knobs.length - 9)] = 1;
      expect(p.cfgs.cfg(n.to)).toEqual(expected);
    }
    seen[n.id]++;
  }
  expect(seen.every((n) => n === 1)).toBe(true);
});

for (const fixture of ['steps-drum', 'song']) {
  it(`settles simultaneous holds once in ${fixture}, including release without a tap`, () => {
    const alphabet: Alphabet = { buttons: ['SEQ'], keys: KEYS3, knobs: [] };
    const ch = compose({ id: 'hold-regression', doc: 'Ordinary holds', alphabet,
      slices: [steps(alphabet), tracks(alphabet), song(alphabet)], maxHeld: 1, homeExit: 'S3:home', partial: true });
    const spec = specOf(fixture, fixture === 'song' ? 'S4' : 'mini');
    const k = compile(ch, spec.settings);
    expect(k.errors).toEqual([]);
    Object.assign(k.env, spec.env);
    const start = startOf(k, spec), p = plan(k, start), replay = replayPlan(k, start);
    expect([replay.count, replay.untimed, replay.enumerated]).toEqual([p.nodes.length, p.untimed, p.enumerated]);
    const replayNodes = [...replay.walk(0, replay.count)].map(({ node }) => node).sort((a, b) => a.id - b.id);
    expect(replayNodes).toEqual(p.nodes);
    const state = (c: Uint8Array, region: string) => {
      const i = k.regions.findIndex((r) => r.id === region);
      return k.regions[i].states[c[i]];
    };
    for (const [press, release] of [['press SEQ', 'release SEQ'], ['down W1', 'up W1'], ['down W2', 'up W2']]) {
      const down = p.nodes.find((n) => n.parent === -1 && k.events[n.event] === press)!;
      expect(down).toBeDefined();
      const waits = p.nodes.filter((n) => n.parent === down.id && k.events[n.event].startsWith('after '));
      expect(waits).toHaveLength(1);
      const wait = waits[0], held = p.cfgs[wait.to];
      expect(wait.dt).toBe(601);
      if (press === 'press SEQ') {
        expect(state(held, 'SEQ')).toBe('down.used');
        expect(state(held, 'layer')).toBe('none');
        expect(wait.effects.map((f) => k.effects[f].id)).toContain('layer_shown');
      } else {
        const key = press.slice(5);
        expect(state(held, 'hkeys')).toBe('used');
        expect(state(held, fixture === 'song' ? 'sheld' : 'step')).toBe(fixture === 'song' ? `${key}.used` : `held.${key}.used`);
      }
      const up = p.nodes.find((n) => n.parent === wait.id && k.events[n.event] === release)!;
      expect(up).toBeDefined();
      expect(up.effects.map((f) => k.effects[f].id)).not.toEqual(expect.arrayContaining([fixture === 'song' ? 'song_switch' : 'step_toggle']));
    }
  });
}
