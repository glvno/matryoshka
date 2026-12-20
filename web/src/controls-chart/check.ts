// SPDX-License-Identifier: GPL-3.0-only
// The checker (D-1964): explores every configuration a chart can reach (the held set included, up to the chart's maxHeld
// controls at once), for each value of its settings; its data conditions are free at every step (each value tried), and
// proves or refutes over that space:
//  (a) determinism: in no configuration, for no value of the conditions, does an event enable two transitions of one
//      region, or two jobs;
//  (b) no dead ends: from every configuration, letting go of everything (in every order) with the timers running out
//      reaches rest or leaves the slice; no eventless loop; every timer resolves; from every rest HOME taps lead home;
//      from every configuration the help sheet and home stay reachable;
//  (c) every state of every region, every rule, effect and exit is reached;
//  (d) a destructive effect fires only in its confirm state; a setting that bypasses a card bypasses only that card.
// A rule leaving for another slice ({ slice, entry }) or for something no slice models counts as reaching rest, help and
// home: the slice it enters answers for those. The command: web/scripts/controls-chart/check.ts.
import { compile, exitName, keyOf, possible, show, step, withStates, withoutObservers, type Cfg, type Chart, type Compiled, type StepOut } from './format.ts';

export interface Problem { kind: string; msg: string }

/** the reachable space: configurations and edges (an edge: a configuration, an event, a value of the conditions) */
export class Space {
  cfgs: Cfg[] = [];
  ix = new Map<string, number>();
  n = 0;                                   // edges
  from = new Int32Array(1 << 20);
  to = new Int32Array(1 << 20);            // -1: left the slice
  ev = new Uint16Array(1 << 20);
  fx0 = new Int32Array(1 << 20);           // effects: fxPool[fx0[i] .. fx0[i + 1])
  fxPool = new Uint16Array(1 << 20);
  fxN = 0;
  exits: string[] = [];
  exitOf = new Map<number, number>();      // edge -> exits index
  out: number[][] = [];
  problems: Problem[] = [];
  firedRules: Uint8Array;
  k: Compiled;
  constructor(k: Compiled) { this.k = k; this.firedRules = new Uint8Array(k.chart.regions.reduce((a, r) => a + r.on.length, 0)); }
  add(from: number, e: number, s: StepOut, to: number): void {
    if (this.n + 1 >= this.from.length) {
      const grow = <T extends Int32Array | Uint16Array>(a: T): T => { const b = new (a.constructor as new (n: number) => T)(a.length * 2); b.set(a); return b; };
      this.from = grow(this.from); this.to = grow(this.to); this.ev = grow(this.ev); this.fx0 = grow(this.fx0);
    }
    if (this.fxN + s.effects.length >= this.fxPool.length) { const b = new Uint16Array(this.fxPool.length * 2); b.set(this.fxPool); this.fxPool = b; }
    const i = this.n++;
    this.from[i] = from; this.to[i] = to; this.ev[i] = e; this.fx0[i] = this.fxN;
    for (const f of s.effects) this.fxPool[this.fxN++] = f;
    this.fx0[i + 1] = this.fxN;
    if (s.exit) { const nm = exitName(s.exit); let x = this.exits.indexOf(nm); if (x < 0) x = this.exits.push(nm) - 1; this.exitOf.set(i, x); }
    for (const t of s.fired) this.firedRules[t.index] = 1;
    (this.out[from] ??= []).push(i);
  }
  effects(i: number): Uint16Array { return this.fxPool.subarray(this.fx0[i], this.fx0[i + 1]); }
}

/** each value of the conditions event e reads, set into k.env in turn */
function* condValues(k: Compiled, e: number): Generator<void> {
  const cs = k.condsOf[e];
  for (let m = 0; m < 1 << cs.length; m++) {
    cs.forEach((c, i) => { k.env[c] = (m >> i & 1) === 1; });
    yield;
  }
}

/** (the default bound: S3's keys group at 3 held, the largest chart, is 4.6 million configurations, about 5 GB and 2 minutes
 *  for each setting; V8's Map holds under 16.7 million) */
export function explore(chart: Chart, vals: Record<string, boolean>, limit = 6_000_000): Space {
  const k = compile(chart, vals);
  const sp = new Space(k);
  sp.problems.push(...k.errors.map((m) => ({ kind: 'chart', msg: m })));
  for (const c of [k.init, ...(chart.initial ?? []).map((s) => withStates(k, k.init, s))]) {
    if (sp.ix.has(keyOf(c))) continue;
    sp.ix.set(keyOf(c), sp.cfgs.length);
    sp.cfgs.push(c);
  }
  const seenConflict = new Set<string>();
  const condText = (e: number) => k.condsOf[e].length ? ` (${k.condsOf[e].map((c) => (k.env[c] ? '' : '!') + '@' + c).join(' ')})` : '';
  for (let i = 0; i < sp.cfgs.length && sp.cfgs.length < limit; i++) {
    const c = sp.cfgs[i];
    sp.out[i] ??= [];
    for (let e = 0; e < k.events.length; e++) {
      if (!possible(k, c, e)) continue;
      const outcomes = new Set<string>();
      for (const _ of condValues(k, e)) {
        const s = step(k, c, e);
        for (const l of s.conflicts) {
          const sig = `${e}|${l.map((t) => t.index).join(',')}`;
          if (seenConflict.has(sig)) continue;
          seenConflict.add(sig);
          const same = l.every((t) => t.region === l[0].region);
          sp.problems.push({ kind: 'determinism',
            msg: `${same ? `region ${k.regions[l[0].region].id}` : 'two jobs'}: "${k.events[e]}" has ${l.length} meanings in ` +
              `[${show(k, c)}]${condText(e)}: ${l.map((t) => `${k.regions[t.region].id}#${k.regions[t.region].on.indexOf(t.src)} ${t.src.from ? t.src.from.join('|') + ' -> ' : ''}${t.src.to ?? '(stays)'}${t.effects.length ? ' do ' + t.effects.map((f) => k.effects[f].id).join(',') : ''}`).join('  vs  ')}` });
        }
        if (s.livelock) sp.problems.push({ kind: 'livelock', msg: `eventless transitions never settle after "${k.events[e]}" in [${show(k, c)}]` });
        let to = -1;
        if (!s.exit) {
          const key = keyOf(s.next);
          let j = sp.ix.get(key);
          if (j === undefined) { j = sp.cfgs.length; sp.ix.set(key, j); sp.cfgs.push(s.next); }
          to = j;
        }
        const sig = `${to}|${s.exit ? exitName(s.exit) : ''}|${s.effects.join(',')}`;
        if (outcomes.has(sig)) { for (const t of s.fired) sp.firedRules[t.index] = 1; continue; }
        outcomes.add(sig);
        sp.add(i, e, s, to);
      }
    }
  }
  if (sp.cfgs.length >= limit) sp.problems.push({ kind: 'size', msg: `more than ${limit} configurations: stopped` });
  return sp;
}

export interface Report {
  vals: Record<string, boolean>;
  maxHeld: number;
  configs: number;
  transitions: number;          // edges: (configuration, event, condition value) with an outcome
  moving: number;               // .. that change the configuration, fire an effect or leave the slice
  heldHistogram: number[];      // configurations by how many controls are held
  maxEscapeTaps: number;
  bypassed: string[];
  problems: Problem[];
  reachedStates: Set<string>;
  reachedEffects: Set<string>;
  reachedExits: Set<string>;
  firedRules: Uint8Array;
  seconds: number;
}

export function check(chart: Chart, vals: Record<string, boolean>, limit?: number): { space: Space; report: Report } {
  const t0 = performance.now();
  const sp = explore(chart, vals, limit);
  const { k, cfgs, out } = sp;
  const problems = sp.problems;
  const quiet = k.guardOf(chart.quiet, 'quiet'), home = k.guardOf(chart.home, 'home');
  const n = cfgs.length;
  const evName = k.events;
  const releaseLike = new Uint8Array(evName.map((e) => (/^(release|up|after) /.test(e) ? 1 : 0)));
  const edgesOf = (i: number) => out[i] ?? [];

  // (b) every timer resolves: where it runs (not paused) its event leaves its states
  for (const t of k.timers) {
    const e = k.eventIx.get(`after ${t.t.id}`)!;
    for (let i = 0; i < n; i++) {
      const c = cfgs[i];
      if (!t.states.has(c[t.region]) || t.paused(c)) continue;
      const eds = edgesOf(i).filter((x) => sp.ev[x] === e);
      const stuck = eds.find((x) => sp.to[x] >= 0 && t.states.has(cfgs[sp.to[x]][t.region]));
      if (eds.length && !stuck) continue;
      problems.push({ kind: 'timer', msg: `timer ${t.t.id} (${t.t.ms} ms, region ${k.regions[t.region].id}) never resolves in ` +
        `[${show(k, c)}]: ${eds.length ? `"after ${t.t.id}" keeps it in ${k.regions[t.region].states[cfgs[sp.to[stuck!]][t.region]]}` : `nothing happens at "after ${t.t.id}"`}` });
      break;
    }
  }

  // (b) let go of everything: every order of releases and timeouts ends at rest or leaves the slice
  const good = new Uint8Array(n);
  for (let i = 0; i < n; i++) if (quiet(cfgs[i])) good[i] = 1;
  for (let changed = true; changed;) {
    changed = false;
    for (let i = n - 1; i >= 0; i--) {
      if (good[i]) continue;
      let any = false, ok = true;
      for (const x of edgesOf(i)) {
        if (!releaseLike[sp.ev[x]]) continue;
        any = true;
        if (sp.to[x] >= 0 && !good[sp.to[x]]) { ok = false; break; }
      }
      if (any && ok) { good[i] = 1; changed = true; }
    }
  }
  let dead = 0;
  for (let i = 0; i < n; i++) {
    if (good[i] || dead++ >= 3) continue;
    let j = i;
    const path: string[] = [];
    for (let s = 0; s < 12; s++) {
      const nx = edgesOf(j).find((x) => releaseLike[sp.ev[x]] && sp.to[x] >= 0 && !good[sp.to[x]]);
      if (nx === undefined) break;
      path.push(evName[sp.ev[nx]]);
      if (sp.to[nx] === j) { path.push('(and again)'); break; }
      j = sp.to[nx];
    }
    problems.push({ kind: 'dead end', msg: `letting go of everything from [${show(k, cfgs[i])}] does not return to rest: ` +
      `${path.length ? path.join(', ') + ' leaves' : 'no release or timeout can happen in'} [${show(k, cfgs[j])}]` });
  }
  if (dead > 3) problems.push({ kind: 'dead end', msg: `.. and ${dead - 3} more configurations` });

  // (b) escape: from every rest, HOME taps reach home; a tap never destroys anything or leaves the slice
  const pH = k.eventIx.get('press HOME')!, rH = k.eventIx.get('release HOME')!;
  // (home in another slice, or the way to the slice whose HOME leads there: S5's HOME into STEPS)
  const homeExits = new Set((chart.homeExit === undefined ? [] : [chart.homeExit].flat()).map((x) => sp.exits.indexOf(x)));
  const destructive = new Set(k.effects.map((f, i) => (f.destructive ? i : -1)).filter((i) => i >= 0));
  const harmless = (x: number | undefined) => x !== undefined && sp.to[x] >= 0 && ![...sp.effects(x)].some((f) => destructive.has(f));
  let maxTaps = 0, escapes = 0;
  for (let i = 0; i < n; i++) {
    if (!quiet(cfgs[i])) continue;
    let j = i, taps = 0, bad = '', left = false;
    while (!home(cfgs[j]) && taps < 6) {
      const a = edgesOf(j).find((x) => sp.ev[x] === pH);
      if (!harmless(a)) { bad = 'HOME press'; break; }
      const b = edgesOf(sp.to[a!]).find((x) => sp.ev[x] === rH);
      taps++;
      if (b !== undefined && sp.to[b] < 0 && homeExits.has(sp.exitOf.get(b)!) && ![...sp.effects(b)].some((f) => destructive.has(f))) { left = true; break; }
      if (!harmless(b)) { bad = 'HOME release'; break; }
      j = sp.to[b!];
    }
    if (!left && !home(cfgs[j]) && escapes++ < 3)
      problems.push({ kind: 'escape', msg: `HOME taps from [${show(k, cfgs[i])}] ${bad ? `stop at the ${bad} in [${show(k, cfgs[j])}]` : `do not reach home (6 taps: [${show(k, cfgs[j])}])`}` });
    maxTaps = Math.max(maxTaps, taps);
  }

  // (b) the help sheet and home reachable from everywhere (backward reachability)
  const predN = new Int32Array(n + 1);
  for (let x = 0; x < sp.n; x++) if (sp.to[x] >= 0) predN[sp.to[x] + 1]++;
  for (let i = 0; i < n; i++) predN[i + 1] += predN[i];
  const pred = new Int32Array(predN[n]);
  const fill = predN.slice();
  for (let x = 0; x < sp.n; x++) if (sp.to[x] >= 0) pred[fill[sp.to[x]]++] = sp.from[x];
  const back = (seed: (i: number) => boolean): Uint8Array => {
    const r = new Uint8Array(n);
    const q: number[] = [];
    for (let i = 0; i < n; i++) if (seed(i)) { r[i] = 1; q.push(i); }
    while (q.length) { const j = q.pop()!; for (let p = predN[j]; p < predN[j + 1]; p++) if (!r[pred[p]]) { r[pred[p]] = 1; q.push(pred[p]); } }
    return r;
  };
  // (a gesture that leaves the slice hands the way out to the slice it enters: it counts as reaching both)
  const helpFx = k.effectIx.get('help_open') ?? -1;
  const leaves = (i: number) => edgesOf(i).some((x) => sp.to[x] < 0);
  const canHelp = back((i) => leaves(i) || edgesOf(i).some((x) => sp.effects(x).includes(helpFx)));
  const canHome = back((i) => leaves(i) || home(cfgs[i]));
  let noHelpN = 0, noHomeN = 0;
  for (let i = 0; i < n; i++) {
    if (!canHelp[i] && noHelpN++ < 2) problems.push({ kind: 'escape', msg: `the help sheet cannot be reached from [${show(k, cfgs[i])}]` });
    if (!canHome[i] && noHomeN++ < 2) problems.push({ kind: 'escape', msg: `home cannot be reached from [${show(k, cfgs[i])}]` });
  }

  // (d) destructive effects only in their confirm state; a setting turned off bypasses only its own card
  const confirm = new Map<number, (c: Cfg) => boolean>();
  k.effects.forEach((f, i) => { if (f.destructive) confirm.set(i, k.guardOf(f.destructive.confirm, `${f.id}: confirm`)); });
  const bypassable = new Set(Object.entries(chart.settings).filter(([s, d]) => d.bypasses && vals[s] === false).map(([, d]) => d.bypasses!));
  const bypassed = new Set<string>();
  const flagged = new Set<number>();
  for (let x = 0; x < sp.n; x++) for (const f of sp.effects(x)) {
    const ok = confirm.get(f);
    if (!ok || ok(cfgs[sp.from[x]])) continue;
    const card = k.effects[f].destructive!.card;
    if (card && bypassable.has(card)) { bypassed.add(`${k.effects[f].id} skips ${card}`); continue; }
    if (flagged.has(f)) continue;
    flagged.add(f);
    const g = k.effects[f].destructive!.confirm;
    problems.push({ kind: 'destructive', msg: `${k.effects[f].id} fires on "${evName[sp.ev[x]]}" in [${show(k, cfgs[sp.from[x]])}], ` +
      `outside its confirm state (${typeof g === 'string' ? g : JSON.stringify(g)}), with ${Object.keys(chart.settings).map((s) => `${s} ${vals[s] ? 'on' : 'off'}`).join(', ')}` });
  }

  // (c) what is reached
  const reachedStates = new Set<string>();
  const seenState = k.regions.map((r) => new Uint8Array(r.states.length));
  for (const c of cfgs) for (let r = 0; r < c.length; r++) seenState[r][c[r]] = 1;
  k.regions.forEach((r, i) => r.states.forEach((s, j) => { if (seenState[i][j]) reachedStates.add(`${r.id}:${s}`); }));
  const reachedEffects = new Set<string>();
  let moving = 0;
  for (let x = 0; x < sp.n; x++) {
    const f = sp.effects(x);
    for (const e of f) reachedEffects.add(k.effects[e].id);
    if (sp.to[x] < 0 || f.length || sp.to[x] !== sp.from[x]) moving++;
  }
  const heldHistogram: number[] = [];
  const phys = k.physical.filter((p) => p.up).map((p) => p.region);
  for (const c of cfgs) {
    const h = phys.filter((i) => k.regions[i].states[c[i]].startsWith('down')).length;
    heldHistogram[h] = (heldHistogram[h] ?? 0) + 1;
  }
  return { space: sp, report: { vals, maxHeld: chart.maxHeld, configs: n, transitions: sp.n, moving,
    heldHistogram: Array.from(heldHistogram, (x) => x ?? 0), maxEscapeTaps: maxTaps, bypassed: [...bypassed], problems,
    reachedStates, reachedEffects, reachedExits: new Set(sp.exits), firedRules: sp.firedRules, seconds: (performance.now() - t0) / 1000 } };
}

/** every value of the chart's settings (its conditions are free at each step instead) */
export function valuations(chart: Chart): Record<string, boolean>[] {
  const names = Object.keys(chart.settings);
  return Array.from({ length: 1 << names.length }, (_, m) => Object.fromEntries(names.map((nm, i) => [nm, (m >> i & 1) === 0])));
}

/** the whole check over every setting: problems (once each), and what nothing reached (`items`: everything reach
 *  counts, reached or not) */
export function checkAll(chartIn: Chart, limit?: number): { reports: Report[]; problems: Problem[]; unreached: Problem[]; items: { p: Problem; reached: boolean }[] } {
  const chart = compile(withoutObservers(chartIn), {}).chart;   // (its event classes written out: the rules the checker counts)
  const reports = valuations(chart).map((v) => check(chart, v, limit).report);
  const problems: Problem[] = [];
  const seen = new Set<string>();
  for (const r of reports) for (const p of r.problems) {
    const sig = `${p.kind}|${p.msg.replace(/\[.*?\]/g, '')}`;
    if (!seen.has(sig)) { seen.add(sig); problems.push(p); }
  }
  const items: { p: Problem; reached: boolean }[] = [];
  const st = new Set<string>(), fx = new Set<string>();
  const ru = new Uint8Array(reports[0].firedRules.length);
  for (const r of reports) { r.reachedStates.forEach((x) => st.add(x)); r.reachedEffects.forEach((x) => fx.add(x)); r.firedRules.forEach((v, i) => { ru[i] |= v; }); }
  for (const r of chart.regions) for (const s of r.states) items.push({ p: { kind: 'unreachable state', msg: `state ${r.id}:${s} is never reached` }, reached: st.has(`${r.id}:${s}`) });
  for (const f of chart.effects) items.push({ p: { kind: 'unreachable effect', msg: `effect ${f.id} never fires` }, reached: fx.has(f.id) });
  // (a group's rules are one rule split by where it leads: a binding row's, one per page; the group is dead or not)
  const groupFired = new Set<string>();
  let idx = 0;
  for (const r of chart.regions) for (const t of r.on) { if (t.group && ru[idx]) groupFired.add(t.group); idx++; }
  idx = 0;
  for (const r of chart.regions) r.on.forEach((t, ti) => {
    items.push({ p: { kind: 'dead rule', msg: `rule ${r.id}#${ti} ("${t.on}"${t.from ? ' from ' + t.from.join('|') : ''}${t.to ? ' -> ' + t.to : ''}${t.do?.length ? ' do ' + t.do.join(',') : ''}${t.exit ? ', leaves for ' + exitName(t.exit) : ''}) never fires` },
      reached: !!ru[idx] || !!(t.group && groupFired.has(t.group)) });
    idx++;
  });
  return { reports, problems, unreached: items.filter((x) => !x.reached).map((x) => x.p), items };
}

/** a chart checked in button groups (modern.ts GROUPS), each chart the same slices with the core buttons and one group:
 *  each group's problems, and what no group reaches (a rule, state or effect counts as unreached only when every group
 *  chart that has it leaves it unreached; rules matched by what they do, their index aside) */
export function checkGroups(charts: Chart[], limit?: number): { checks: { chart: Chart; reports: Report[]; problems: Problem[] }[]; unreached: Problem[] } {
  const key = (p: Problem) => `${p.kind}|${p.msg.replace(/#\d+ /, ' ')}`;
  const reached = new Set<string>();
  const missed = new Map<string, Problem>();
  const checks = charts.map((chart) => {
    const { reports, problems, items } = checkAll(chart, limit);
    for (const { p, reached: r } of items) if (r) reached.add(key(p)); else if (!missed.has(key(p))) missed.set(key(p), p);
    return { chart, reports, problems };
  });
  return { checks, unreached: [...missed].filter(([k]) => !reached.has(k)).map(([, p]) => p) };
}

export function chartSize(chart: Chart): { regions: number; states: number; rules: number; timers: number; effects: number } {
  return { regions: chart.regions.length, states: chart.regions.reduce((a, r) => a + r.states.length, 0),
    rules: chart.regions.reduce((a, r) => a + r.on.length, 0), timers: chart.regions.reduce((a, r) => a + (r.timers?.length ?? 0), 0),
    effects: chart.effects.length };
}

