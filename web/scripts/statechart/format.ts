// SPDX-License-Identifier: GPL-3.0-only
// The controls as a statechart (spike, 2026-12-17): the smallest format that carries MODERN's input layer.
// It is a subset of Harel's statecharts as SCXML and XState have them:
//  - one level of parallel (orthogonal) regions, each a flat list of states with an initial one;
//  - transitions on external events ('press SEQ', 'release SEQ', 'down W1', 'up W1', 'turn K2'), on a region's own
//    timers ('after clear3s': SCXML's <send delay>, XState's `after`) and eventless ones ('always');
//  - guards are boolean formulas over In(region:state) atoms, the layout's data conditions ('@edited': a free input to
//    the checker, bind_if's kind) and settings ('$askToSave'); nothing else, so a checker can enumerate them;
//  - actions are effect ids (the C effect code stays as it is), or `exit`: the gesture leaves the slice for another one.
// One event is one macro-step: every region takes at most one transition enabled in the configuration before the event
// (broadcast, as Harel's orthogonal components), then eventless transitions run until nothing changes.

/** a guard: 'REGION:state|state' (In), '@cond', '$setting', '!' before any atom negates it; all / any / not combine */
export type Guard = string | { all: Guard[] } | { any: Guard[] } | { not: Guard };

export interface Transition {
  on: string;                 // 'press X' | 'release X' | 'down K' | 'up K' | 'turn N' | 'after TIMER' | 'always'
  from?: string[];            // this region's states it leaves (omitted: every state)
  if?: Guard;
  to?: string;                // the state it enters (omitted: stays)
  do?: string[];              // effect ids, in order
  exit?: string;              // the gesture leaves the slice for the slice named here (step record, SONG, ...)
}
/** runs while the region is in one of states (restarting each time it enters them), held still while `paused` holds */
export interface Timer { id: string; ms: number; states: string[]; paused?: Guard }
export interface Region {
  id: string;
  states: string[];
  initial: string;
  on: Transition[];
  timers?: Timer[];
  control?: 'button' | 'key';   // the region is a physical control: 'up*' states up, 'down*' states held
}
export interface Effect {
  id: string;
  kind: 'job' | 'side';        // job: what a gesture means (at most one per event and state); side: a message, a mark
  destructive?: { confirm: Guard; card?: string };   // fires only where confirm holds; card: a setting may bypass it
  doc?: string;
}
export interface Chart {
  id: string;
  doc: string;
  regions: Region[];
  knobs: string[];            // knob events: 'turn N'
  effects: Effect[];
  conds: string[];            // data conditions ('@name'): free inputs, every valuation checked
  settings: Record<string, { doc: string; bypasses?: string }>;   // '$name'; bypasses: the card it may skip
  maxHeld: number;            // the hands: at most this many controls held at once (an assumption the checker states)
  quiet: Guard;               // rest: nothing held, nothing pending
  home: Guard;                // where HOME taps must lead from any rest
}

// ---- compiled form (the checker's and the encoder's)

export type Cfg = Uint8Array;
export interface CTrans { region: number; from: Uint8Array | null; event: number; guard: (c: Cfg) => boolean; to: number;
  effects: number[]; exit: string | null; src: Transition; index: number }
export interface Compiled {
  chart: Chart;
  regions: Region[];
  stateIx: Map<string, number>[];          // per region: state -> index
  events: string[];                         // every event name; 'always' last
  eventIx: Map<string, number>;
  byEvent: CTrans[][];                      // per event: transitions of every region, in region order
  effects: Effect[];
  effectIx: Map<string, number>;
  timers: { region: number; t: Timer; states: Set<number>; paused: (c: Cfg) => boolean }[];
  timerOfEvent: Map<number, number>;        // 'after T' event -> timers index
  physical: { event: number; region: number; up: boolean }[];   // a press / down needs its control up, release / up held
  init: Cfg;
  vals: Record<string, boolean>;            // the settings' values this compile is for (constant)
  env: Record<string, boolean>;             // the data conditions' values now (the checker sets them before each step)
  condsOf: string[][];                      // per event: the conditions its transitions read
  errors: string[];                         // malformed chart (unknown names)
}

export function compile(chart: Chart, vals: Record<string, boolean>): Compiled {
  const errors: string[] = [];
  const regions = chart.regions;
  const rIx = new Map(regions.map((r, i) => [r.id, i]));
  const stateIx = regions.map((r) => new Map(r.states.map((s, i) => [s, i])));
  const effectIx = new Map(chart.effects.map((e, i) => [e.id, i]));
  const events: string[] = [];
  const eventIx = new Map<string, number>();
  const ev = (e: string) => { if (!eventIx.has(e)) { eventIx.set(e, events.length); events.push(e); } return eventIx.get(e)!; };
  const physical: Compiled['physical'] = [];
  regions.forEach((r, i) => {
    if (r.control === 'button') {
      physical.push({ event: ev(`press ${r.id}`), region: i, up: true }, { event: ev(`release ${r.id}`), region: i, up: false });
    } else if (r.control === 'key') {
      physical.push({ event: ev(`down ${r.id}`), region: i, up: true }, { event: ev(`up ${r.id}`), region: i, up: false });
    }
  });
  for (const k of chart.knobs) ev(`turn ${k}`);
  const timers: Compiled['timers'] = [];
  const timerOfEvent = new Map<number, number>();
  const timerDefs: [number, Timer][] = [];
  regions.forEach((r, i) => (r.timers ?? []).forEach((t) => {
    timerOfEvent.set(ev(`after ${t.id}`), timerDefs.length);
    timerDefs.push([i, t]);
  }));
  const ALWAYS = ev('always');

  const env: Record<string, boolean> = {};
  let reads: Set<string> = new Set();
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
    if ('all' in g) { const fs = g.all.map((x) => guard(x, where)); return (c) => fs.every((f) => f(c)); }
    if ('any' in g) { const fs = g.any.map((x) => guard(x, where)); return (c) => fs.some((f) => f(c)); }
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
    (byEvent[e] ??= []).push({ region: ri, from, event: e, guard: guard(t.if, where), to, effects, exit: t.exit ?? null, src: t, index: index++ });
  }));
  for (let e = 0; e < events.length; e++) byEvent[e] ??= [];
  for (const [i, t] of timerDefs) {
    const states = new Set(t.states.map((s) => { const x = stateIx[i].get(s); if (x === undefined) errors.push(`${regions[i].id}: timer ${t.id}: no state ${s}`); return x ?? 0; }));
    timers.push({ region: i, t, states, paused: t.paused === undefined ? () => false : guard(t.paused, `${regions[i].id}: timer ${t.id}`) });
  }
  const init = new Uint8Array(regions.map((r, i) => stateIx[i].get(r.initial) ?? (errors.push(`${r.id}: no initial ${r.initial}`), 0)));
  const always = condsOf[ALWAYS] ?? new Set();
  const condsOfE = events.map((_, e) => [...new Set([...(condsOf[e] ?? []), ...always])].filter((c) => c !== 'never'));
  return { chart, regions, stateIx, events, eventIx, byEvent, effects: chart.effects, effectIx, timers, timerOfEvent, physical,
    init, vals, env, condsOf: condsOfE, errors };
}

/** the result of one event in configuration c */
export interface StepOut {
  next: Cfg;
  effects: number[];
  fired: CTrans[];
  exit: string | null;
  conflicts: CTrans[][];       // per region with more than one transition enabled (determinism), and job clashes
  livelock: boolean;
}

/** whether external event e can happen in c (a control pressed is up, let go is held; a timer runs) */
export function possible(k: Compiled, c: Cfg, e: number): boolean {
  const t = k.timerOfEvent.get(e);
  if (t !== undefined) { const x = k.timers[t]; return x.states.has(c[x.region]) && !x.paused(c); }
  for (const p of k.physical) {
    if (p.event !== e) continue;
    if (k.regions[p.region].states[c[p.region]].startsWith('up') !== p.up) return false;
    if (!p.up) return true;
    let n = 0;
    for (const q of k.physical) if (q.up && k.regions[q.region].states[c[q.region]].startsWith('down')) n++;
    return n < k.chart.maxHeld;
  }
  return k.events[e] !== 'always';
}

function micro(k: Compiled, c: Cfg, e: number, out: StepOut): void {
  const sel: CTrans[] = [];
  const perRegion = new Map<number, CTrans[]>();
  for (const t of k.byEvent[e]) {
    if (t.from && !t.from[c[t.region]]) continue;
    if (!t.guard(c)) continue;
    const l = perRegion.get(t.region);
    if (l) l.push(t); else { perRegion.set(t.region, [t]); sel.push(t); }
  }
  for (const l of perRegion.values()) if (l.length > 1) out.conflicts.push(l);
  const jobs = sel.filter((t) => t.effects.some((f) => k.effects[f].kind === 'job'));
  if (jobs.length > 1) out.conflicts.push(jobs);
  for (const t of sel) {
    if (t.to >= 0) out.next[t.region] = t.to;
    out.effects.push(...t.effects);
    out.fired.push(t);
    if (t.exit && !out.exit) out.exit = t.exit;
  }
}

export function step(k: Compiled, c: Cfg, e: number): StepOut {
  const out: StepOut = { next: c.slice(), effects: [], fired: [], exit: null, conflicts: [], livelock: false };
  if (e !== k.eventIx.get('always')) micro(k, c, e, out);
  const A = k.eventIx.get('always')!;
  if (e === A) return out;
  for (let i = 0; !out.exit; i++) {      // eventless transitions until stable; one that changes nothing, or a chain that
    const before = out.next.slice();      // never settles, is a livelock (it would run every pass)
    const n0 = out.fired.length;
    micro(k, before, A, out);
    if (out.fired.length === n0) break;
    let same = true;
    for (let j = 0; j < before.length; j++) if (before[j] !== out.next[j]) same = false;
    if (same || i > 16) { out.livelock = true; break; }
  }
  return out;
}

/** a configuration in words: each region not in its initial state */
export function show(k: Compiled, c: Cfg): string {
  const parts: string[] = [];
  k.regions.forEach((r, i) => { if (c[i] !== k.init[i]) parts.push(`${r.id}=${r.states[c[i]]}`); });
  return parts.length ? parts.join(' ') : 'rest';
}
export const keyOf = (c: Cfg): string => String.fromCharCode(...c);
