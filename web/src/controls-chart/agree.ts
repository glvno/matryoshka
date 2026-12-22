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
  const cfgs: Cfg[] = [start];
  const ix = new Map([[keyOf(start), 0]]);
  const ctx: { rem: Map<number, number> }[] = [{ rem: new Map() }];
  const via: number[] = [-1];
  const nodes: Node[] = [];
  let untimed = 0, enumerated = 0;
  for (let i = 0; i < cfgs.length; i++) {
    const c = cfgs[i], cx = ctx[i];
    const tested = !test || test(c);
    for (let e = 0; e < k.events.length; e++) {
      if (!possible(k, c, e)) continue;
      if (tested) enumerated++;
      const tIx = k.timerOfEvent.get(e);
      const dt = tIx !== undefined ? cx.rem.get(tIx)! + 1 : GAP;
      const adv = dt + 1;
      let ok = true;
      const rem = new Map<number, number>();
      for (const [x, r] of cx.rem) {
        const paused = k.timers[x].paused(c);
        if (x !== tIx && !paused && r - adv < 5) ok = false;
        rem.set(x, paused ? r : r - adv);
      }
      if (!ok) { if (tested) untimed++; continue; }
      const s = step(k, c, e);
      let to = -1;
      if (!s.exit) {
        for (const [x, t] of k.timers.entries()) {
          const was = t.states.has(c[t.region]), now = t.states.has(s.next[t.region]);
          if (now && (!was || x === tIx)) rem.set(x, t.t.ms);
          if (!now) rem.delete(x);
        }
        const key = keyOf(s.next);
        let j = ix.get(key);
        if (j === undefined) {
          j = cfgs.length;
          ix.set(key, j);
          cfgs.push(s.next);
          ctx.push({ rem });
          via.push(nodes.length);
        }
        to = j;
      }
      if (tested || via[to] === nodes.length) nodes.push({ id: nodes.length, parent: via[i], event: e, dt, from: i, to, exit: s.exit, effects: s.effects });
    }
  }
  return { cfgs, nodes, untimed, enumerated };
}

/** the harness's fields, in the order statechart_agree.c observe prints them */
export const FIELDS = ['page', 'help', 'sr', 'take', 'step', 'clear', 'cursor', 'lock', 'verb', 'seqUsed', 'recUsed', 'homeTurned', 'envUsed',
  'octUsed', 'notes', 'notesHash', 'locks', 'mutes', 'octave', 'bank', 'arms', 'params', 'notesOut', 'preset', 'pattern', 'palette', 'ms',
  'run', 'playUsed', 'saveUsed', 'gloUsed', 'fill', 'lockBtn', 'glo', 'layPg', 'fxUsed', 'track', 'lfoUsed', 'learn', 'focus', 'trail',
  'sheld', 'sused', 'shand', 'sdel', 'srec', 'slen', 'srow', 'song', 'spg', 'ssel', 'se1', 'se2', 'once',
  'mpg', 'armed', 'wipe', 'sb', 'palSaved', 'palReq', 'erase', 'replace', 'destination', 'steps', 'target', 'entry', 'pen', 'k1Lock',
  'perf', 'arpUsed', 'perfShown', 'perfSounding', 'arpAvailable', 'trackCount', 'trackMutes'] as const;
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

export function parseObs(out: string): Map<number, Obs> {
  const obs = new Map<number, Obs>();
  for (const line of out.split('\n')) {
    if (!line.startsWith('O ')) continue;
    const v = line.split(' ').slice(1).map(Number);
    obs.set(v[0], Object.fromEntries(FIELDS.map((f, i) => [f, v[i + 1]])) as Obs);
  }
  return obs;
}

/** each node's observation against the model; a difference counts as first when its path agreed until then */
export function compare(k: Compiled, p: Plan, obs: Map<number, Obs>, spec: AgreeSpec): Comparison {
  const { cfgs, nodes } = p;
  const pathOf = (n: Node): string[] => { const r: string[] = []; for (let x: Node | undefined = n; x; x = x.parent >= 0 ? nodes[x.parent] : undefined) r.unshift(k.events[x.event]); return r; };
  const mismatches: Mismatch[] = [];
  const bad = new Set<number>();
  let tested = 0;
  for (const n of nodes) {
    const got = obs.get(n.id), before = obs.get(n.parent);
    if (!got || !before) continue;
    if (spec.test && !spec.test(cfgs[n.from], k)) continue;
    if (spec.skip?.(cfgs[n.from], k, k.events[n.event])) { bad.add(n.id); continue; }   // (and what follows it)
    tested++;
    const fx = n.effects.map((f) => k.effects[f].id);
    const first = !bad.has(n.parent);
    const loose = new Set(spec.loose?.(k, cfgs[n.from]) ?? []);
    const miss = (field: string, want: string, gotS: string) => {
      bad.add(n.id);
      mismatches.push({ field, want, got: gotS, path: pathOf(n), from: show(k, cfgs[n.from]), to: n.exit ? `(leaves for ${exitName(n.exit)})` : show(k, cfgs[n.to]), effects: fx, first });
    };
    if (n.exit) {
      const seen = spec.exits[exitName(n.exit)];
      if (!seen) miss('exit', exitName(n.exit), 'no way to see it (AgreeSpec.exits)');
      else if (!seen(before, got)) miss('exit', exitName(n.exit), `page ${got.page} sr ${got.sr} take ${got.take} preset ${got.preset} palette ${got.palette}`);
      continue;
    }
    const want = spec.expect(k, cfgs[n.to]);
    for (const [f, v] of Object.entries(want)) if (got[f as keyof Obs] !== v) miss(f, String(v), String(got[f as keyof Obs]));
    const more = spec.also?.(k, cfgs[n.to], got, before, k.events[n.event], fx);
    if (more) miss('also', more, '');
    for (const cat of spec.cats) {
      const ch = cat.changed(before, got);
      const must = fx.some((f) => cat.must.includes(f) && !loose.has(f)), may = fx.some((f) => cat.must.includes(f) || cat.may.includes(f)) || !!cat.mayIf?.(k, cfgs[n.from]);
      if (ch && !may) miss(cat.name, 'unchanged', 'changed');
      if (!ch && must) miss(cat.name, `changed (${fx.join(',')})`, 'unchanged');
    }
  }
  const groups: Record<string, { n: number; first: Mismatch }> = {};
  for (const m of mismatches) {
    if (!m.first) continue;
    const key = `${m.field}: want ${m.want}, got ${m.got} | ${m.path[m.path.length - 1]}`;
    (groups[key] ??= { n: 0, first: m }).n++;
  }
  return { tested, mismatches, groups: Object.entries(groups).sort((a, b) => b[1].n - a[1].n) };
}

/** the configuration a spec starts from */
export const startOf = (k: Compiled, spec: AgreeSpec): Cfg => spec.start ? withStates(k, k.init, spec.start) : k.init;
