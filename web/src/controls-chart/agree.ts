// SPDX-License-Identifier: GPL-3.0-only
// The agreement run (D-1966), its model side: which transitions to drive through the firmware (plan) and whether the
// FM-1's state after each matches the chart's (compare). The firmware side is firmware/test/statechart_agree.c; the
// command that joins them is web/scripts/controls-chart/agree.ts.
// Each configuration is reached once, by the first path whose timing can be played (events GAP ms apart and one quiet
// pass 1 ms after each; a timer's event 1 ms after its end; no other timer due meanwhile); every transition from it is
// a node of the tree, its parent the node that reached the configuration.
import { exitName, keyOf, possible, show, step, withStates, type Cfg, type Compiled, type Exit } from './format.ts';

export const GAP = 20;

export interface Node { id: number; parent: number; event: number; dt: number; from: number; to: number; exit: Exit | null; effects: number[] }
export interface Plan { cfgs: Cfg[]; nodes: Node[]; untimed: number; enumerated: number }

/** every transition from every configuration reachable from `start` (and playable in time), as a tree of nodes; `test`
 *  (if given) picks the configurations whose transitions are tested, the others only lead on */
export function plan(k: Compiled, start: Cfg = k.init, test?: (c: Cfg) => boolean): Plan {
  const nodes: Node[] = [];
  return { ...enumerate(k, start, test, (n) => nodes.push(n)), nodes };
}

// Breadth first in both runners: changing the visit order can change the first playable path and its timer values.
function enumerate(k: Compiled, start: Cfg, test: ((c: Cfg) => boolean) | undefined, add: (n: Node) => void) {
  const cfgs: Cfg[] = [start];
  const ix = new Map([[keyOf(start), 0]]);
  const ctx: (Map<number, number> | undefined)[] = [new Map()];
  const via: number[] = [-1];
  let count = 0, untimed = 0, enumerated = 0;
  for (let i = 0; i < cfgs.length; i++) {
    const c = cfgs[i], timers = ctx[i]!;
    ctx[i] = undefined;
    const tested = !test || test(c);
    for (let e = 0; e < k.events.length; e++) {
      if (!possible(k, c, e)) continue;
      if (tested) enumerated++;
      const tIx = k.timerOfEvent.get(e);
      const dt = tIx !== undefined ? timers.get(tIx)! + 1 : GAP;
      const adv = dt + 1;
      let ok = true;
      for (const [x, r] of timers)
        if (x !== tIx && !k.timers[x].paused(c) && r - adv < 5) { ok = false; break; }
      if (!ok) { if (tested) untimed++; continue; }
      const s = step(k, c, e);
      let to = -1;
      if (!s.exit) {
        const key = keyOf(s.next);
        let j = ix.get(key);
        if (j === undefined) {
          j = cfgs.length;
          ix.set(key, j);
          cfgs.push(s.next);
          const rem = new Map<number, number>();
          for (const [x, t] of k.timers.entries()) {
            if (!t.states.has(s.next[t.region])) continue;
            const r = timers.get(x)!;
            rem.set(x, !t.states.has(c[t.region]) || x === tIx ? t.t.ms : t.paused(c) ? r : r - adv);
          }
          ctx.push(rem);
          via.push(count);
        }
        to = j;
      }
      if (tested || via[to] === count) add({ id: count++, parent: via[i], event: e, dt, from: i, to, exit: s.exit, effects: s.effects });
    }
  }
  return { cfgs, untimed, enumerated };
}

interface Visit { node: Node; depth: number; prefix: boolean }

/** Same BFS as plan(), packed for the full agreement run. Siblings are consecutive ids. Each edge needs only its
 *  destination, delay and an index into the chart's repeated (event, exit, effects) triples. Only the first edge to
 *  a configuration has children. A shard takes a contiguous range of the depth-first walk, replaying the path to its
 *  first node so even a chart with a single huge root can split evenly. */
export function replayPlan(k: Compiled, start: Cfg, test?: (c: Cfg) => boolean) {
  const block = 65536, edges: Int32Array[] = [];
  const triples: Pick<Node, 'event' | 'exit' | 'effects'>[] = [];
  const index = new Map<Exit | null, Map<string, number>>();
  const starts: number[] = [], via: number[] = [-1], parents: number[] = [-1];
  let count = 0;
  const plan = enumerate(k, start, test, ({ id, from, to, dt, event, exit, effects }) => {
    while (starts.length <= from) starts.push(id);
    if (to === via.length) { via.push(id); parents.push(from); }
    let variants = index.get(exit);
    if (!variants) index.set(exit, variants = new Map());
    const key = `${event}:${effects.join(',')}`;
    let triple = variants.get(key);
    if (triple === undefined) {
      triple = triples.length;
      variants.set(key, triple);
      triples.push({ event, exit, effects });
    }
    const offset = (id % block) * 3;
    if (!offset) edges.push(new Int32Array(block * 3));
    const a = edges[edges.length - 1];
    a[offset] = to;
    a[offset + 1] = dt;
    a[offset + 2] = triple;
    count++;
  });
  while (starts.length <= plan.cfgs.length) starts.push(count);
  const size = new Float64Array(plan.cfgs.length);
  for (let i = size.length - 1; i >= 0; i--) {
    size[i] += starts[i + 1] - starts[i];
    if (i) size[parents[i]] += size[i];
  }
  function* walk(lo: number, hi: number, from = 0, pos = 0, depth = 0): Generator<Visit> {
    for (let id = starts[from]; id < starts[from + 1] && pos < hi; id++) {
      const a = edges[Math.floor(id / block)], offset = (id % block) * 3, to = a[offset];
      const children = via[to] === id ? size[to] : 0;
      if (pos + children >= lo) {
        const { event, exit, effects } = triples[a[offset + 2]];
        yield { node: { id, parent: via[from], from, to, dt: a[offset + 1], event, exit, effects }, depth, prefix: pos < lo };
        if (children) yield* walk(lo, hi, to, pos + 1, depth + 1);
      }
      pos += children + 1;
    }
  }
  return { ...plan, count, walk };
}

/** the harness's fields, in the order statechart_agree.c observe prints them */
export const FIELDS = ['page', 'help', 'sr', 'take', 'step', 'clear', 'cursor', 'lock', 'verb', 'seqUsed', 'recUsed', 'homeTurned', 'envUsed',
  'octUsed', 'notes', 'notesHash', 'locks', 'mutes', 'octave', 'bank', 'arms', 'params', 'notesOut', 'preset', 'pattern', 'palette', 'ms',
  'run', 'playUsed', 'saveUsed', 'gloUsed', 'fill', 'lockBtn', 'glo', 'layPg', 'fxUsed', 'track', 'lfoUsed', 'learn', 'focus', 'trail',
  'sheld', 'sused', 'shand', 'sdel', 'srec', 'slen', 'srow', 'song', 'spg', 'ssel', 'se1', 'se2', 'once',
  'mpg', 'armed', 'wipe', 'sb', 'palSaved', 'palReq', 'erase', 'replace', 'destination', 'steps', 'target', 'entry', 'pen', 'k1Lock',
  'perf', 'arpUsed', 'perfShown', 'perfSounding', 'arpAvailable', 'trackCount', 'trackMutes', 'clearLocks', 'focusedNotes'] as const;
export type Obs = Record<(typeof FIELDS)[number], number>;

/** what a chart says the firmware shows: the fixture to start from, the data conditions there, the fields a
 *  configuration fixes, the categories of data an effect may or must change, and how each exit shows */
export interface AgreeSpec {
  fixture: string;
  start?: Record<string, string>;                         // the fixture's configuration (region -> state), else init
  env: Record<string, boolean>;
  settings: Record<string, boolean>;
  facts?: Record<string, number[]>;                       // the fixture's data the chart assumes (the harness's 'F' lines)
  expect: (k: Compiled, c: Cfg) => Partial<Obs>;
  also?: (k: Compiled, c: Cfg, got: Obs, before: Obs, event: string, effects: string[]) => string | null;
  cats: { name: string; changed: (a: Obs, b: Obs) => boolean; must: string[]; may: string[]; mayIf?: (k: Compiled, c: Cfg) => boolean }[];
  exits: Record<string, (a: Obs, b: Obs) => boolean>;
  loose?: (k: Compiled, c: Cfg) => string[];               // effects that may change nothing from c (the data's: a thing
                                                           // the fixture has not got)
  test?: (c: Cfg, k: Compiled) => boolean;                 // the configurations whose transitions this run tests
  skip?: (c: Cfg, k: Compiled, event: string) => boolean;  // .. and of those, transitions it does not test (data it cannot know)
}

export interface Mismatch { field: string; want: string; got: string; path: string[]; from: string; to: string; effects: string[]; first: boolean }
export interface Comparison { tested: number; mismatches: Mismatch[]; groups: [string, { n: number; first: Mismatch }][] }

/** the fixture's data, as the harness reads it from the FM-1 ('F name value' lines) */
export function parseFacts(out: string): Record<string, number> {
  const f: Record<string, number> = {};
  for (const line of out.split('\n')) if (line.startsWith('F ')) { const [, n, v] = line.split(' '); f[n] = Number(v); }
  return f;
}

export function observation(line: string): [number, Obs] {
  const values = line.split(' '), id = Number(values[1]);
  if (values[0] !== 'O' || !values[1] || !Number.isInteger(id) || values.length !== FIELDS.length + 2)
    throw new Error(`controls-chart: invalid observation: ${line}`);
  const got = {} as Obs;
  for (let i = 0; i < FIELDS.length; i++) {
    const value = Number(values[i + 2]);
    if (!Number.isInteger(value) || !values[i + 2]) throw new Error(`controls-chart: invalid ${FIELDS[i]} at node ${id}`);
    got[FIELDS[i]] = value;
  }
  return [id, got];
}

export function parseObs(out: string): Map<number, Obs> {
  const obs = new Map<number, Obs>();
  for (const line of out.split('\n')) {
    if (!line.startsWith('O ')) continue;
    const [id, got] = observation(line);
    if (obs.has(id)) throw new Error(`controls-chart: duplicate observation ${id}`);
    obs.set(id, got);
  }
  return obs;
}

/** Keep counts and the earliest example per kind, not every observation or every discrepancy. Node ids give the
 *  original BFS order even when shards finish out of order. A replayed prefix sets the path's bad flags only. */
export function comparison(k: Compiled, cfgs: Cfg[], spec: AgreeSpec, mismatches?: Mismatch[]) {
  const groups = new Map<string, { n: number; first: Mismatch; id: number; order: number }>();
  let tested = 0, fields = 0, firsts = 0;
  function check(n: Node, before: Obs, got: Obs, first: boolean, prefix: boolean, pathOf: (n: Node) => string[]): boolean {
    if (spec.test && !spec.test(cfgs[n.from], k)) return false;
    if (spec.skip?.(cfgs[n.from], k, k.events[n.event])) return true;
    if (!prefix) tested++;
    const fx = n.effects.map((f) => k.effects[f].id);
    let bad = false, order = 0;
    const miss = (field: string, want: string, gotS: string) => {
      bad = true;
      if (prefix) return;
      fields++;
      order++;
      if (first) firsts++;
      const key = first ? `${field}: want ${want}, got ${gotS} | ${k.events[n.event]}` : '';
      const group = groups.get(key);
      if (group) group.n++;
      if (!mismatches && (!first || (group && group.id <= n.id))) return;
      const m = { field, want, got: gotS, path: pathOf(n), from: show(k, cfgs[n.from]), to: n.exit ? `(leaves for ${exitName(n.exit)})` : show(k, cfgs[n.to]), effects: fx, first };
      mismatches?.push(m);
      if (first && (!group || n.id < group.id)) groups.set(key, { n: group?.n ?? 1, first: m, id: n.id, order });
    };
    if (n.exit) {
      const seen = spec.exits[exitName(n.exit)];
      if (!seen) miss('exit', exitName(n.exit), 'no way to see it (AgreeSpec.exits)');
      else if (!seen(before, got)) miss('exit', exitName(n.exit), `page ${got.page} sr ${got.sr} take ${got.take} preset ${got.preset} palette ${got.palette}`);
      return bad;
    }
    const loose = spec.loose?.(k, cfgs[n.from]);
    const want = spec.expect(k, cfgs[n.to]);
    for (const [f, v] of Object.entries(want)) if (got[f as keyof Obs] !== v) miss(f, String(v), String(got[f as keyof Obs]));
    const more = spec.also?.(k, cfgs[n.to], got, before, k.events[n.event], fx);
    if (more) miss('also', more, '');
    for (const cat of spec.cats) {
      const ch = cat.changed(before, got);
      const must = fx.some((f) => cat.must.includes(f) && !loose?.includes(f)), may = fx.some((f) => cat.must.includes(f) || cat.may.includes(f)) || !!cat.mayIf?.(k, cfgs[n.from]);
      if (ch && !may) miss(cat.name, 'unchanged', 'changed');
      if (!ch && must) miss(cat.name, `changed (${fx.join(',')})`, 'unchanged');
    }
    return bad;
  }
  function result() {
    const sorted: Comparison['groups'] = [...groups].sort((a, b) => b[1].n - a[1].n || a[1].id - b[1].id || a[1].order - b[1].order)
      .map(([key, { n, first }]) => [key, { n, first }]);
    return { tested, fields, firsts, groups: sorted };
  }
  return { check, result };
}

/** In-memory API for small plans. A difference counts as first when its path agreed until then. */
export function compare(k: Compiled, p: Plan, obs: Map<number, Obs>, spec: AgreeSpec): Comparison {
  const pathOf = (n: Node): string[] => { const r: string[] = []; for (let x: Node | undefined = n; x; x = x.parent >= 0 ? p.nodes[x.parent] : undefined) r.unshift(k.events[x.event]); return r; };
  const mismatches: Mismatch[] = [], bad = new Set<number>();
  const run = comparison(k, p.cfgs, spec, mismatches);
  for (const n of p.nodes) {
    const got = obs.get(n.id), before = obs.get(n.parent);
    if (!got || !before) throw new Error(`controls-chart: missing observation ${got ? n.parent : n.id}`);
    if (run.check(n, before, got, !bad.has(n.parent), false, pathOf)) bad.add(n.id);
  }
  const { tested, groups } = run.result();
  return { tested, mismatches, groups };
}

/** the configuration a spec starts from */
export const startOf = (k: Compiled, spec: AgreeSpec): Cfg => spec.start ? withStates(k, k.init, spec.start) : k.init;
