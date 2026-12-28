// SPDX-License-Identifier: GPL-3.0-only
// The agreement run (D-1966), its model side: which transitions to drive through the firmware (plan) and whether the
// FM-1's state after each matches the chart's (compare). The firmware side is firmware/test/statechart_agree.c; the
// command that joins them is web/scripts/controls-chart/agree.ts.
// Each configuration is reached once, by the first path whose timing can be played (events GAP ms apart and one quiet
// pass 1 ms after each; a timer's event 1 ms after its end; no other timer due meanwhile); every transition from it is
// a node of the tree, its parent the node that reached the configuration.
import { Space } from './check.ts';
import { exitName, heldCount, possible, show, step, withStates, type Cfg, type Compiled, type Exit, type StepOut } from './format.ts';

export const GAP = 20;

export interface Node { id: number; parent: number; event: number; coincident?: number[]; dt: number; from: number; to: number; exit: Exit | null; effects: number[] }
export interface Plan { cfgs: Cfg[]; nodes: Node[]; untimed: number; enumerated: number }

/** every transition from every configuration reachable from `start` (and playable in time), as a tree of nodes; `test`
 *  (if given) picks the configurations whose transitions are tested, the others only lead on */
export function plan(k: Compiled, start: Cfg = k.init, test?: (c: Cfg) => boolean): Plan {
  const cfgs = [start], nodes: Node[] = [], via = [-1];
  const { untimed, enumerated } = enumerate(k, start, test, (from, to, event, dt, s, fresh, coincident) => {
    if (fresh) { cfgs.push(s.next); via.push(nodes.length); }
    nodes.push({ id: nodes.length, parent: via[from], event, coincident, dt, from, to, exit: s.exit, effects: s.effects });
  });
  return { cfgs, nodes, untimed, enumerated };
}

const BLOCK = 65536;

// The BFS frontier needs only the remaining times, in configuration order and then timer order. The configuration
// itself says which timers have a value. Drop spent blocks even while the next layer is still growing.
class CountdownQueue {
  private blocks: (Float64Array | undefined)[] = [];
  private head = 0;
  private tail = 0;
  push(ms: number) {
    const pos = this.tail++ % BLOCK;
    if (!pos) this.blocks.push(new Float64Array(BLOCK));
    this.blocks[this.blocks.length - 1]![pos] = ms;
  }
  shift() {
    const b = Math.floor(this.head / BLOCK), pos = this.head++ % BLOCK;
    const ms = this.blocks[b]![pos];
    if (pos === BLOCK - 1) this.blocks[b] = undefined;
    return ms;
  }
}

interface PackedCfgs { length: number; cfg(i: number, out?: Cfg): Cfg }
type Add = (from: number, to: number, event: number, dt: number, s: StepOut, fresh: boolean, coincident?: number[]) => void;

function advance(k: Compiled, c: Cfg, event: number, coincident?: number[]) {
  const s = step(k, c, event);
  if (coincident) for (const e of coincident) {
    if (s.exit) break;
    if (!possible(k, s.next, e)) continue;
    const next = step(k, s.next, e);
    s.next = next.next;
    s.effects.push(...next.effects);
    s.fired.push(...next.fired);
    s.conflicts.push(...next.conflicts);
    s.livelock ||= next.livelock;
    s.exit = next.exit;
  }
  return s;
}

// Breadth first in both runners: changing the visit order can change the first playable path and its timer values.
function enumerate(k: Compiled, start: Cfg, test: ((c: Cfg) => boolean) | undefined, add: Add) {
  const space = new Space(k);
  space.find(start);
  const c = new Uint8Array(start.length), queue = new CountdownQueue();
  const remaining = new Float64Array(k.timers.length).fill(NaN);
  const running: number[] = [], due: number[] = [];
  const expiry = k.timers.map(({ t }) => k.eventIx.get(`after ${t.id}`)!);
  let untimed = 0, enumerated = 0;
  for (let i = 0; i < space.size; i++) {
    space.cfg(i, c);
    const tested = !test || test(c), held = heldCount(k, c);
    running.length = 0;
    // The fixture starts with an empty timer context. Only an edge into a configuration queues times.
    if (i) for (let x = 0; x < k.timers.length; x++) {
      const t = k.timers[x];
      if (!t.states.has(c[t.region])) continue;
      remaining[x] = queue.shift();
      if (!t.paused(c)) running.push(x);
    }
    for (let e = 0; e < k.events.length; e++) {
      if (!possible(k, c, e, held)) continue;
      const tIx = k.timerOfEvent.get(e);
      const dt = tIx !== undefined ? remaining[tIx] + 1 : GAP;
      // One real wait settles all timers with this deadline, in chart order.
      if (tIx !== undefined) {
        due.length = 0;
        for (const x of running) if (remaining[x] === remaining[tIx]) due.push(x);
        if (due.length && due[0] !== tIx) continue;
      }
      if (tested) enumerated++;
      const adv = dt + 1;
      let ok = true;
      for (const x of running)
        if (remaining[x] - adv < 5 && (tIx === undefined || remaining[x] !== remaining[tIx])) { ok = false; break; }
      if (!ok) { if (tested) untimed++; continue; }
      const coincident = tIx !== undefined && due.length > 1 ? due.slice(1).map((x) => expiry[x]) : undefined;
      const s = advance(k, c, e, coincident);
      const next = space.size, to = s.exit ? -1 : space.find(s.next), fresh = to === next;
      if (fresh) {
        for (let x = 0; x < k.timers.length; x++) {
          const t = k.timers[x];
          if (!t.states.has(s.next[t.region])) continue;
          queue.push(!t.states.has(c[t.region]) || (tIx !== undefined && due.includes(x)) ? t.t.ms : t.paused(c) ? remaining[x] : remaining[x] - adv);
        }
      }
      if (tested || fresh) add(i, to, e, dt, s, fresh, coincident);
    }
  }
  const cfgs: PackedCfgs = { length: space.size, cfg: space.cfg.bind(space) };
  return { cfgs, untimed, enumerated, space };
}

interface Visit { node: Node; depth: number; prefix: boolean }

/** Same BFS as plan(). Store inputs, not a destination and outcome for each of a billion edges. The low bit
 *  marks first visits: BFS assigns their destinations consecutively, starting at the parent's first child.
 *  Recompute outcomes only for the part actually compared. Sending input to the firmware needs no chart steps. */
export function replayPlan(k: Compiled, start: Cfg, test?: (c: Cfg) => boolean) {
  const codes: (Uint8Array | Uint16Array | Uint32Array)[] = [];
  const inputs: Pick<Node, 'event' | 'dt' | 'coincident'>[] = k.events.map((_, event) => ({ event, dt: GAP }));
  const waits = new Map<string, number>();
  const starts: { base: number; offset: Uint32Array; child: Uint32Array }[] = [];
  let count = 0, next = 0, child = 1;
  function begin(from: number) {
    while (next <= from) {
      const pos = next++ % BLOCK;
      if (!pos) starts.push({ base: count, offset: new Uint32Array(BLOCK), child: new Uint32Array(BLOCK) });
      const block = starts[starts.length - 1];
      block.offset[pos] = count - block.base;
      block.child[pos] = child;
    }
  }
  const startAt = (i: number) => {
    const block = starts[Math.floor(i / BLOCK)];
    return block.base + block.offset[i % BLOCK];
  };
  const childAt = (i: number) => starts[Math.floor(i / BLOCK)].child[i % BLOCK];
  const { cfgs, untimed, enumerated, space } = enumerate(k, start, test, (from, _to, event, dt, _s, fresh, coincident) => {
    begin(from);
    let input = event;
    if (dt !== GAP || coincident) {
      const key = `${event}:${dt}:${coincident ?? ''}`;
      input = waits.get(key) ?? inputs.length;
      if (input === inputs.length) {
        waits.set(key, input);
        inputs.push({ event, dt: dt | 0, coincident });
      }
    }
    const code = input * 2 + Number(fresh), pos = count++ % BLOCK;
    if (fresh) child++;
    if (!pos) codes.push(new Uint8Array(BLOCK));
    const b = codes.length - 1;
    if (code > 0xffff && !(codes[b] instanceof Uint32Array)) codes[b] = new Uint32Array(codes[b]);
    else if (code > 0xff && codes[b] instanceof Uint8Array) codes[b] = new Uint16Array(codes[b]);
    codes[b][pos] = code;
  });
  begin(cfgs.length);
  // The children of each configuration form a contiguous range, including when it has no outgoing edges.
  const size = count <= 0xffffffff ? new Uint32Array(cfgs.length) : new Float64Array(cfgs.length);
  for (let i = size.length - 1; i >= 0; i--) {
    let n = startAt(i + 1) - startAt(i);
    const end = childAt(i + 1);
    for (let j = childAt(i); j < end; j++) n += size[j];
    size[i] = n;
  }
  // A shard replays the path to its first node, but counts only its own contiguous depth-first interval.
  interface Edge { id: number; parent: number; from: number; child: number; input: number; depth: number; prefix: boolean }
  function* edges(lo: number, hi: number, from = 0, pos = 0, depth = 0, parent = -1): Generator<Edge> {
    const end = startAt(from + 1);
    let nextChild = childAt(from);
    for (let id = startAt(from); id < end && pos < hi; id++) {
      const code = codes[Math.floor(id / BLOCK)][id % BLOCK];
      const child = code & 1 ? nextChild++ : 0, children = child ? size[child] : 0;
      if (pos + children >= lo) {
        yield { id, parent, from, child, input: code >>> 1, depth, prefix: pos < lo };
        if (children) yield* edges(lo, hi, child, pos + 1, depth + 1, id);
      }
      pos += children + 1;
    }
  }
  function* commands(lo: number, hi: number) {
    for (const { id, depth, input } of edges(lo, hi)) {
      const { event, dt } = inputs[input];
      yield { id, depth, event, dt };
    }
  }
  function* walk(lo: number, hi: number): Generator<Visit> {
    const read = reader(k, cfgs);
    for (const { id, parent, from, child, input, depth, prefix } of edges(lo, hi)) {
      const { event, dt, coincident } = inputs[input];
      const { next, exit, effects } = advance(k, read(from), event, coincident);
      const to = exit ? -1 : child || space.find(next);
      if (to >= cfgs.length) throw new Error(`controls-chart: new destination during replay at ${id}`);
      yield { node: { id, parent, from, to, dt, event, coincident, exit, effects }, depth, prefix };
    }
  }
  return { cfgs, untimed, enumerated, count, commands, walk };
}

/** the harness's fields, in the order statechart_agree.c observe prints them */
export const FIELDS = ['page', 'help', 'sr', 'take', 'step', 'clear', 'cursor', 'lock', 'verb', 'seqUsed', 'recUsed', 'homeTurned', 'envUsed',
  'octUsed', 'notes', 'notesHash', 'locks', 'mutes', 'octave', 'bank', 'arms', 'params', 'notesOut', 'preset', 'pattern', 'palette', 'ms',
  'run', 'playUsed', 'saveUsed', 'gloUsed', 'fill', 'lockBtn', 'glo', 'layPg', 'fxUsed', 'track', 'lfoUsed', 'learn', 'focus', 'trail',
  'sheld', 'sused', 'shand', 'sdel', 'srec', 'slen', 'srow', 'song', 'spg', 'ssel', 'se1', 'se2', 'once',
  'mpg', 'armed', 'wipe', 'sb', 'palSaved', 'palReq', 'erase', 'replace', 'destination', 'steps', 'target', 'entry', 'pen', 'k1Lock',
  'perf', 'arpUsed', 'perfShown', 'perfSounding', 'arpAvailable', 'trackCount', 'trackMutes',
  'trackPattern', 'selectedNotes', 'selectedLocks', 'otherHash', 'history', 'targetLocks',
  'graph', 'pendingInstrument', 'instrument', 'swapNotesHash', 'cannotSeparate', 'fixtureArmed'] as const;
export type Obs = Record<(typeof FIELDS)[number], number>;

/** what a chart says the firmware shows: the fixture to start from, the data conditions there, the fields a
 *  configuration fixes, the categories of data an effect may or must change, and how each exit shows */
export interface AgreeSpec {
  fixture: string;
  start?: Record<string, string>;                         // the fixture's configuration (region -> state), else init
  env: Record<string, boolean>;
  settings: Record<string, boolean>;
  facts?: Record<string, number[]>;                       // the fixture's data the chart assumes (the harness's 'F' lines)
  resolve?: (k: Compiled, to: Cfg, before: Obs, effects: string[]) => Cfg; // data-dependent state after this input
  expect: (k: Compiled, c: Cfg) => Partial<Obs>;
  also?: (k: Compiled, c: Cfg, got: Obs, before: Obs, event: string, effects: string[]) => string | null;
  cats: { name: string; changed: (a: Obs, b: Obs) => boolean; must: string[]; may: string[];
    mayIf?: (k: Compiled, c: Cfg, a: Obs, b: Obs, event: string) => boolean }[];
  exits: Record<string, (a: Obs, b: Obs) => boolean>;
  loose?: (k: Compiled, c: Cfg, before: Obs) => string[];  // effects with nothing to change in the observed pre-state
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

// Unpack only the endpoints under comparison. Each reader owns a buffer so both survive through the spec's checks.
function reader(k: Compiled, cfgs: Cfg[] | PackedCfgs) {
  if (Array.isArray(cfgs)) return (i: number) => cfgs[i];
  const c = new Uint8Array(k.regions.length);
  let previous = -1;
  return (i: number) => {
    if (i !== previous) cfgs.cfg(previous = i, c);
    return c;
  };
}

/** Keep counts and the earliest example per kind, not every observation or every discrepancy. Node ids give the
 *  original BFS order even when shards finish out of order. A replayed prefix sets the path's bad flags only. */
export function comparison(k: Compiled, cfgs: Cfg[] | PackedCfgs, spec: AgreeSpec, mismatches?: Mismatch[]) {
  const readFrom = reader(k, cfgs), readTo = reader(k, cfgs);
  // A data-dependent transition can leave the planned path. Keep its state only for that parent,
  // including shard prefixes. Never mutate shared configurations or infer the result from the observed output.
  const resolved = new WeakMap<Obs, Cfg>();
  const groups = new Map<string, { n: number; first: Mismatch; id: number; order: number }>();
  let tested = 0, fields = 0, firsts = 0;
  function check(n: Node, before: Obs, got: Obs, first: boolean, prefix: boolean, pathOf: (n: Node) => string[]): boolean {
    const override = resolved.get(before);
    const from = override ?? readFrom(n.from);
    const replay = override && advance(k, from, n.event, n.coincident);
    const exit = replay ? replay.exit : n.exit;
    const fx = (replay ?? n).effects.map((f) => k.effects[f].id);
    const planned = n.exit ? undefined : readTo(n.to);
    const next = replay?.next ?? planned;
    const to = !exit && next && spec.resolve ? spec.resolve(k, next, before, fx) : next;
    if (!exit && to && to !== planned && (!planned || to.some((v, i) => v !== planned[i]))) resolved.set(got, to);
    if (spec.test && !spec.test(from, k)) return false;
    if (spec.skip?.(from, k, k.events[n.event])) return true;
    if (!prefix) tested++;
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
      const m = { field, want, got: gotS, path: pathOf(n), from: show(k, from), to: exit ? `(leaves for ${exitName(exit)})` : show(k, to!), effects: fx, first };
      mismatches?.push(m);
      if (first && (!group || n.id < group.id)) groups.set(key, { n: group?.n ?? 1, first: m, id: n.id, order });
    };
    if (exit) {
      const seen = spec.exits[exitName(exit)];
      if (!seen) miss('exit', exitName(exit), 'no way to see it (AgreeSpec.exits)');
      else if (!seen(before, got)) miss('exit', exitName(exit), `page ${got.page} sr ${got.sr} take ${got.take} preset ${got.preset} palette ${got.palette}`);
      return bad;
    }
    const loose = spec.loose?.(k, from, before);
    const want = spec.expect(k, to!);
    for (const [f, v] of Object.entries(want)) if (got[f as keyof Obs] !== v) miss(f, String(v), String(got[f as keyof Obs]));
    const more = spec.also?.(k, to!, got, before, k.events[n.event], fx);
    if (more) miss('also', more, '');
    for (const cat of spec.cats) {
      const ch = cat.changed(before, got);
      const must = fx.some((f) => cat.must.includes(f) && !loose?.includes(f));
      if (ch && !fx.some((f) => cat.must.includes(f) || cat.may.includes(f)) && !cat.mayIf?.(k, from, before, got, k.events[n.event]))
        miss(cat.name, 'unchanged', 'changed');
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
