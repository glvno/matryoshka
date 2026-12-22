// SPDX-License-Identifier: GPL-3.0-only
// MODERN's controls as a statechart (D-1964, D-1965): the format, and one step of it. A subset of Harel's statecharts as
// SCXML and XState have them:
//  - parallel regions, one level deep, each a flat list of states with an initial one. A region may be a physical control
//    (a button or a key: its 'up*' states up, its 'down*' states held), so the held set is part of the state; a `multi`
//    region has one state and any number of its rules may fire on one event (the binding table's rows: bindings.ts);
//  - events: 'press X', 'release X', 'down K', 'up K', 'turn N', 'after TIMER' (a region's timer, XState's `after`,
//    held still while its `paused` guard holds) and 'always' (eventless);
//  - guards: boolean formulas (all / any / not) over 'REGION:state|state' (SCXML's In), '@cond' (a data condition: a free
//    input to the checker, panel.c bind_if's kind), '$setting' and '#name' (a named guard of the chart's `defs`); '!' in
//    front of an atom negates it;
//  - actions: effect ids (the C effect code stays C), or an exit: the gesture leaves the slice, for another slice
//    ({ slice, entry }) or for something no slice models (a string);
//  - event classes: 'press *', 'press * except A B', 'release *', 'down *', 'down white', 'down black', 'up *', 'turn *':
//    one rule per control of the class, '{c}' in its strings replaced by the control's id.
// One event is one macro-step: every region takes at most one rule enabled in the configuration before the event (Harel's
// broadcast to orthogonal components), then eventless rules run until nothing changes.

/** a guard: 'REGION:state|state', '@cond', '$setting', '#def'; '!' before an atom negates it; all / any / not combine */
export type Guard = string | { all: Guard[] } | { any: Guard[] } | { not: Guard };
export type Exit = string | { slice: string; entry: string };

export interface Transition {
  on: string;
  from?: string[];            // this region's states it leaves (omitted: every state)
  if?: Guard;
  to?: string;                // the state it enters (omitted: stays)
  do?: string[];              // effect ids, in order
  exit?: Exit;
  set?: Record<string, string>;   // other regions' states it sets (after every rule of the event: an entry into another
                                  // slice's page, resolved from an exit by compose.ts)
  group?: string;                 // one rule split in several (a binding row's, by page): the checker's dead rule is the group
}
/** runs while its region is in one of `states` (from the moment it enters them), held still while `paused` holds */
export interface Timer { id: string; ms: number; states: string[]; paused?: Guard }
export interface Region {
  id: string;
  states: string[];
  initial: string;
  on: Transition[];
  timers?: Timer[];
  control?: 'button' | 'key';   // a physical control: its 'up*' states up, 'down*' states held
  keyClass?: 'white' | 'black';
  multi?: boolean;              // one state; any number of its rules fire on one event (binding rows)
  latch?: boolean;              // out of its initial state it holds a control for the hands' bound (a locked layer: its
                                // button counts as held, so the checker's 3 held is a lock and two more)
  owner?: string;               // where it is written: 'machine' (common.ts), a slice id, 'bindings'
}
export interface Effect {
  id: string;
  kind: 'job' | 'side';        // job: what a gesture means (at most one per event and state); side: a mark, a message
  destructive?: { confirm: Guard; card?: string };   // fires only where confirm holds; card: a setting may skip it
  doc?: string;
}
export interface Chart {
  id: string;
  doc: string;
  regions: Region[];
  knobs: string[];
  effects: Effect[];
  defs: Record<string, Guard>;
  openDefs: string[];         // '#prefix…' defs that may be missing (then false): the translator's per-event facts
  conds: string[];
  settings: Record<string, { doc: string; bypasses?: string }>;
  maxHeld: number;            // the hands: at most this many controls held at once (the checker states it)
  quiet: Guard;               // rest: nothing held, nothing pending
  home: Guard;                // where HOME taps lead
  homeExit?: string | string[];   // .. or the exits (exitName) HOME taps may leave by: to the slice that has home, when this
                              // chart has not, or to a slice whose HOME leads there (the join check follows the chain)
  partial?: boolean;          // a slice alone: what it does not reach (a row's other pages) is the joined
                              // chart's question, not a failure here
  initial?: Record<string, string>[];   // more states to start from (entries of other slices), as region -> state
}

/** the chart without the regions nothing reads: no guard, def, rest, home or timer names one of their states, and no
 *  rule of theirs fires an effect, leaves or sets another region (the agreement run's bookkeeping, such as S4's `edit`,
 *  or a page of knobs no rule of this chart reads). Such a region changes no other region's state, so the
 *  configurations of the rest, the events possible in each and their outcomes are the same without it: every property
 *  the checker proves holds for both */
export function withoutObservers(chart: Chart): Chart {
  const read = new Set<string>();
  const walk = (g: Guard | undefined): void => {
    if (g === undefined) return;
    if (typeof g === 'string') { const m = /^!?([^:@$#!]+):/.exec(g); if (m) read.add(m[1]); return; }
    if ('all' in g) g.all.forEach(walk); else if ('any' in g) g.any.forEach(walk); else walk(g.not);
  };
  for (const r of chart.regions) { r.on.forEach((t) => walk(t.if)); r.timers?.forEach((t) => walk(t.paused)); }
  Object.values(chart.defs).forEach(walk);
  walk(chart.quiet);
  walk(chart.home);
  const gone = new Set(chart.regions.filter((r) => !read.has(r.id) && !r.control && !r.multi && !r.latch
    && !r.on.some((t) => t.do?.length || t.exit || t.set)).map((r) => r.id));
  if (!gone.size) return chart;
  const keep = (s: Record<string, string>) => Object.fromEntries(Object.entries(s).filter(([r]) => !gone.has(r)));
  return {
    ...chart,
    regions: chart.regions.filter((r) => !gone.has(r.id)).map((r) => ({ ...r, on: r.on.map((t) => (t.set ? { ...t, set: keep(t.set) } : t)) })),
    initial: chart.initial?.map(keep),
  };
}

// ---- event classes

const CLASS = /^(press|release|down|up|turn) (\*|white|black)(?: except (.+))?$/;
/** a chart with its event classes written out, one rule per control of the class */
export function expandClasses(chart: Chart): Chart {
  const buttons = chart.regions.filter((r) => r.control === 'button').map((r) => r.id);
  const keys = chart.regions.filter((r) => r.control === 'key');
  const sub = (g: Guard | undefined, c: string): Guard | undefined => g === undefined ? undefined
    : typeof g === 'string' ? g.split('{c}').join(c)
    : 'all' in g ? { all: g.all.map((x) => sub(x, c)!) } : 'any' in g ? { any: g.any.map((x) => sub(x, c)!) } : { not: sub(g.not, c)! };
  const one = (t: Transition): Transition[] => {
    const m = CLASS.exec(t.on);
    if (!m) return [t];
    const [, verb, cls, except] = m;
    const skip = new Set((except ?? '').split(' ').filter(Boolean));
    const ids = verb === 'press' || verb === 'release' ? buttons : verb === 'turn' ? chart.knobs
      : keys.filter((k) => cls === '*' || k.keyClass === cls).map((k) => k.id);
    return ids.filter((c) => !skip.has(c)).map((c) => ({
      ...t, on: `${verb} ${c}`, if: sub(t.if, c), from: t.from?.map((s) => s.split('{c}').join(c)), to: t.to?.split('{c}').join(c),
    }));
  };
  return { ...chart, regions: chart.regions.map((r) => ({ ...r, on: r.on.flatMap(one) })) };
}

// ---- compiled form

export type Cfg = Uint8Array;
export interface CTrans { region: number; from: Uint8Array | null; event: number; guard: (c: Cfg) => boolean; to: number;
  effects: number[]; job: boolean; exit: Exit | null; set: [number, number][]; src: Transition; index: number }
export interface Compiled {
  chart: Chart;
  regions: Region[];
  stateIx: Map<string, number>[];
  events: string[];
  eventIx: Map<string, number>;
  byEvent: CTrans[][];
  effects: Effect[];
  effectIx: Map<string, number>;
  timers: { region: number; t: Timer; states: Set<number>; paused: (c: Cfg) => boolean }[];
  timerOfEvent: Map<number, number>;
  physical: { event: number; region: number; up: boolean }[];
  latches: number[];                        // regions that hold a control out of their initial state (Region.latch)
  init: Cfg;
  vals: Record<string, boolean>;            // the settings' values (constant per compile)
  env: Record<string, boolean>;             // the data conditions' values now (the checker sets them before a step)
  condsOf: string[][];                      // per event: the conditions its rules read
  guardOf: (g: Guard, where: string) => (c: Cfg) => boolean;
  guards: { generation: number; active: boolean };
  errors: string[];
}

export function compile(chartIn: Chart, vals: Record<string, boolean>): Compiled {
  const chart = expandClasses(chartIn);
  const errors: string[] = [];
  const regions = chart.regions;
  const rIx = new Map(regions.map((r, i) => [r.id, i]));
  if (rIx.size !== regions.length) errors.push('two regions have one id');
  const stateIx = regions.map((r) => new Map(r.states.map((s, i) => [s, i])));
  const effectIx = new Map(chart.effects.map((e, i) => [e.id, i]));
  const events: string[] = [];
  const eventIx = new Map<string, number>();
  const ev = (e: string) => { if (!eventIx.has(e)) { eventIx.set(e, events.length); events.push(e); } return eventIx.get(e)!; };
  const physical: Compiled['physical'] = [];
  regions.forEach((r, i) => {
    if (r.control === 'button') physical.push({ event: ev(`press ${r.id}`), region: i, up: true }, { event: ev(`release ${r.id}`), region: i, up: false });
    else if (r.control === 'key') physical.push({ event: ev(`down ${r.id}`), region: i, up: true }, { event: ev(`up ${r.id}`), region: i, up: false });
  });
  for (const k of chart.knobs) ev(`turn ${k}`);
  const timerOfEvent = new Map<number, number>();
  const timerDefs: [number, Timer][] = [];
  regions.forEach((r, i) => (r.timers ?? []).forEach((t) => { timerOfEvent.set(ev(`after ${t.id}`), timerDefs.length); timerDefs.push([i, t]); }));
  const ALWAYS = ev('always');

  const env: Record<string, boolean> = {};
  let reads: Set<string> = new Set();
  const defFns = new Map<string, (c: Cfg) => boolean>();
  const defReads = new Map<string, Set<string>>();
  const defBusy = new Set<string>();
  // The binding rows share long chains of named guards: each row tests whether
  // earlier rows took its event. Within one microstep all read the same state and
  // condition values. A new eventless step or data choice must evaluate them anew.
  const guards = { generation: 0, active: false };
  const atom = (a: string, where: string): ((c: Cfg) => boolean) => {
    if (a.startsWith('!')) { const f = atom(a.slice(1), where); return (c) => !f(c); }
    if (a.startsWith('$')) {
      const n = a.slice(1);
      if (!(n in chart.settings)) errors.push(`${where}: unknown setting ${a}`);
      const v = !!vals[n];
      return () => v;
    }
    if (a.startsWith('@')) {
      const n = a.slice(1);
      if (!chart.conds.includes(n)) errors.push(`${where}: unknown condition ${a}`);
      reads.add(n);
      return () => env[n] === true;
    }
    if (a.startsWith('#')) {
      const n = a.slice(1);
      const g = chart.defs[n];
      if (g === undefined) {
        if (!chart.openDefs.some((p) => n.startsWith(p))) errors.push(`${where}: no def #${n}`);
        return () => false;
      }
      let f = defFns.get(n);
      if (!f) {
        if (defBusy.has(n)) { errors.push(`${where}: #${n} refers to itself`); return () => false; }
        defBusy.add(n);
        const outer = reads;
        reads = new Set();
        const evaluate = guard(g, `#${n}`);
        let generation = -1, result = false;
        f = (c) => {
          if (!guards.active) return evaluate(c);
          if (generation !== guards.generation) {
            result = evaluate(c);
            generation = guards.generation;
          }
          return result;
        };
        defReads.set(n, reads);
        reads = outer;
        defBusy.delete(n);
        defFns.set(n, f);
      }
      for (const r of defReads.get(n) ?? []) reads.add(r);
      return f;
    }
    const [rn, ss] = a.split(':');
    const ri = rIx.get(rn);
    if (ri === undefined || ss === undefined) { errors.push(`${where}: no region in "${a}"`); return () => false; }
    let mask = 0;
    for (const s of ss.split('|')) {
      const x = stateIx[ri].get(s);
      if (x === undefined) errors.push(`${where}: ${rn} has no state ${s}`);
      else mask |= 1 << x;
    }
    return (c) => ((mask >> c[ri]) & 1) === 1;
  };
  const guard = (g: Guard | undefined, where: string): ((c: Cfg) => boolean) => {
    if (g === undefined) return () => true;
    if (typeof g === 'string') return atom(g, where);
    if ('all' in g) { const fs = g.all.map((x) => guard(x, where)); return (c) => { for (const f of fs) if (!f(c)) return false; return true; }; }
    if ('any' in g) { const fs = g.any.map((x) => guard(x, where)); return (c) => { for (const f of fs) if (f(c)) return true; return false; }; }
    const f = guard(g.not, where);
    return (c) => !f(c);
  };

  const byEvent: CTrans[][] = [];
  const condsOf: Set<string>[] = [];
  let index = 0;
  regions.forEach((r, ri) => r.on.forEach((t, ti) => {
    const where = `${r.id} #${ti} (${t.on})`;
    if (!eventIx.has(t.on) && !t.on.startsWith('after ') && t.on !== 'always') errors.push(`${where}: unknown event`);
    const e = t.on === 'always' ? ALWAYS : ev(t.on);
    reads = (condsOf[e] ??= new Set());
    if (t.on.startsWith('after ') && !timerOfEvent.has(e)) errors.push(`${where}: no timer ${t.on.slice(6)}`);
    let from: Uint8Array | null = null;
    if (t.from) {
      from = new Uint8Array(r.states.length);
      for (const s of t.from) { const x = stateIx[ri].get(s); if (x === undefined) errors.push(`${where}: no state ${s}`); else from[x] = 1; }
    }
    const to = t.to === undefined ? -1 : stateIx[ri].get(t.to) ?? (errors.push(`${where}: no state ${t.to}`), -1);
    const effects = (t.do ?? []).map((d) => effectIx.get(d) ?? (errors.push(`${where}: no effect ${d}`), 0));
    const set = Object.entries(t.set ?? {}).map(([rn, s]): [number, number] => {
      const x = rIx.get(rn), y = x === undefined ? undefined : stateIx[x].get(s);
      if (x === undefined || y === undefined) { errors.push(`${where}: set: no state ${rn}:${s}`); return [0, 0]; }
      return [x, y];
    });
    const job = effects.some((f) => chart.effects[f]?.kind === 'job');
    (byEvent[e] ??= []).push({ region: ri, from, event: e, guard: guard(t.if, where), to, effects, job, exit: t.exit ?? null, set, src: t, index: index++ });
  }));
  for (let e = 0; e < events.length; e++) byEvent[e] ??= [];
  const timers: Compiled['timers'] = timerDefs.map(([i, t]) => {
    const states = new Set(t.states.map((s) => stateIx[i].get(s) ?? (errors.push(`${regions[i].id}: timer ${t.id}: no state ${s}`), 0)));
    return { region: i, t, states, paused: t.paused === undefined ? () => false : guard(t.paused, `${regions[i].id}: timer ${t.id}`) };
  });
  const init = new Uint8Array(regions.map((r, i) => stateIx[i].get(r.initial) ?? (errors.push(`${r.id}: no initial ${r.initial}`), 0)));
  const always = condsOf[ALWAYS] ?? new Set();
  const condsOfE = events.map((_, e) => [...new Set([...(condsOf[e] ?? []), ...always])]);
  return { chart, regions, stateIx, events, eventIx, byEvent, effects: chart.effects, effectIx, timers, timerOfEvent, physical, latches: regions.flatMap((r, i) => (r.latch ? [i] : [])),
    init, vals, env, condsOf: condsOfE, guardOf: (g, where) => guard(g, where), guards, errors };
}

/** the configuration of `init` with some regions set (an entry: region -> state) */
export function withStates(k: Compiled, base: Cfg, set: Record<string, string>): Cfg {
  const c = base.slice();
  for (const [r, s] of Object.entries(set)) {
    const i = k.regions.findIndex((x) => x.id === r);
    const x = i < 0 ? undefined : k.stateIx[i].get(s);
    if (x === undefined) throw new Error(`controls-chart: no state ${r}:${s}`);
    c[i] = x;
  }
  return c;
}

export interface StepOut {
  next: Cfg;
  effects: number[];
  fired: CTrans[];
  exit: Exit | null;
  conflicts: CTrans[][];       // per region with more than one rule enabled (determinism), and job clashes
  livelock: boolean;
}

export function heldCount(k: Compiled, c: Cfg): number {
  let n = 0;
  for (const q of k.physical) if (q.up && k.regions[q.region].states[c[q.region]].startsWith('down')) n++;
  for (const r of k.latches) if (c[r] !== k.init[r]) n++;
  return n;
}

/** whether external event e can happen in c (a control pressed is up and fewer than maxHeld are held; one let go is
 *  held; a timer runs and is not paused) */
export function possible(k: Compiled, c: Cfg, e: number, held?: number): boolean {
  // compile emits physical events first, in the order of k.physical.
  const p = k.physical[e];
  if (p) return k.regions[p.region].states[c[p.region]].startsWith('up') === p.up &&
    (!p.up || (held ?? heldCount(k, c)) < k.chart.maxHeld);
  const t = k.timerOfEvent.get(e);
  if (t !== undefined) { const x = k.timers[t]; return x.states.has(c[x.region]) && !x.paused(c); }
  return k.events[e] !== 'always';
}

function micro(k: Compiled, c: Cfg, e: number, out: StepOut): Cfg | undefined {
  // Rules are compiled in region order. Keep the first match per ordinary region, all
  // matches for multi, and allocate the conflicting lists only on an actual conflict.
  const start = out.fired.length;
  let previous: CTrans | undefined, clash: CTrans[] | undefined;
  let job: CTrans | undefined, jobs: CTrans[] | undefined;
  k.guards.generation++;
  k.guards.active = true;
  for (const t of k.byEvent[e]) {
    if (t.from && !t.from[c[t.region]]) continue;
    if (!t.guard(c)) continue;
    if (previous?.region === t.region && !k.regions[t.region].multi) {
      if (!clash) out.conflicts.push(clash = [previous]);
      clash.push(t);
      continue;
    }
    previous = t;
    clash = undefined;
    if (t.job) {
      if (!job) job = t;
      else (jobs ??= [job]).push(t);
    }
    out.fired.push(t);
  }
  k.guards.active = false;
  if (jobs) out.conflicts.push(jobs);
  // Only a firing eventless step needs its old state saved for the livelock check.
  const before = c === out.next && start !== out.fired.length ? c.slice() : undefined;
  for (let i = start; i < out.fired.length; i++) {
    const t = out.fired[i];
    if (t.to >= 0) out.next[t.region] = t.to;
    for (const f of t.effects) out.effects.push(f);
    if (t.exit && !out.exit) out.exit = t.exit;
  }
  for (let i = start; i < out.fired.length; i++) for (const [r, s] of out.fired[i].set) out.next[r] = s;
  return before;
}

export function step(k: Compiled, c: Cfg, e: number): StepOut {
  const out: StepOut = { next: c.slice(), effects: [], fired: [], exit: null, conflicts: [], livelock: false };
  const A = k.eventIx.get('always')!;
  if (e === A) return out;
  micro(k, c, e, out);
  return eventless(k, out);
}

/** configuration c with its eventless rules run until stable: an entry handed over at another slice's exit, as the
 *  step that entered it in a chart with both slices would run them (join.ts) */
export function settled(k: Compiled, c: Cfg): StepOut {
  return eventless(k, { next: c.slice(), effects: [], fired: [], exit: null, conflicts: [], livelock: false });
}

function eventless(k: Compiled, out: StepOut): StepOut {
  const A = k.eventIx.get('always')!;
  if (!k.byEvent[A].length) return out;
  for (let i = 0; !out.exit; i++) {
    const before = micro(k, out.next, A, out);
    if (!before || out.exit) break;
    if (i > 16 || before.every((v, j) => v === out.next[j])) { out.livelock = true; break; }
  }
  return out;
}

export const exitName = (x: Exit): string => typeof x === 'string' ? x : `${x.slice}:${x.entry}`;
/** a configuration in words: each region not in its initial state */
export function show(k: Compiled, c: Cfg): string {
  const parts: string[] = [];
  k.regions.forEach((r, i) => { if (c[i] !== k.init[i]) parts.push(`${r.id}=${r.states[c[i]]}`); });
  return parts.length ? parts.join(' ') : 'rest';
}
export const keyOf = (c: Cfg): string => String.fromCharCode(...c);
