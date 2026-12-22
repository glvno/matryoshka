// SPDX-License-Identifier: GPL-3.0-only
// Same obligations as check.ts and join.ts, over sets instead of an edge per configuration.
// A region has two adjacent levels: before and after the event. Unchanged regions share
// their before level. Conditions are quantified only after the whole event has settled.
import { valuations, type Problem } from './check.ts';
import { compile, exitName, show, withStates, withoutObservers, type Chart, type Compiled, type Exit } from './format.ts';
import { events, guards, settle, type SymbolicEvent } from './event-sets.ts';
import { itemsOf, type JoinPart } from './join.ts';
import { Sets } from './sets.ts';

function relation(s: Sets, data: Set<number>, event: SymbolicEvent) {
  const next = new Map<number, number>(), prev = new Map<number, number>();
  const before = new Set(data), after = new Set(data);
  let writes = 1;
  for (const [i, change] of event.changes) {
    next.set(i, i + 1); prev.set(i + 1, i);
    before.add(i); after.add(i + 1);
    writes = s.and(writes, change);
  }
  let leaves = 0;
  for (const g of event.exits.values()) leaves = s.or(leaves, g);
  const stays = s.minus(event.possible, leaves);
  return {
    ...event, leaves, stays, writes,
    // The guard may name conditions as well as the event's original state.
    post(from: number, guard = stays) {
      return s.rename(s.image(s.and(from, guard), writes, before), prev);
    },
    pre(target: number) {
      return s.image(s.rename(target, next), s.and(writes, stays), after);
    },
  };
}

interface Relation extends SymbolicEvent {
  leaves: number;
  stays: number;
  writes: number;
  post(from: number, guard?: number): number;
  pre(target: number): number;
}

function page(s: Sets, levels: Map<string, number>, data: Set<number>, k: Compiled) {
  const guard = guards(s, k, levels);
  const vars = k.regions.map((r) => levels.get(r.id)!);
  const state = (c: Uint8Array) => c.reduceRight((g, v, i) => s.and(g, s.is(vars[i], v)), 1);
  let reached = state(k.init);
  for (const start of k.chart.initial ?? []) reached = s.or(reached, state(withStates(k, k.init, start)));
  const problems: Problem[] = k.errors.map((msg) => ({ kind: 'chart', msg }));
  const reported = new Set<string>();
  const fail = (kind: string, msg: string, where: number) => {
    if (!where || reported.has(msg)) return;
    reported.add(msg);
    const witness = s.pick(where);
    problems.push({ kind, msg: `${msg} [${show(k, Uint8Array.from(vars, (i) => witness[i]))}]` });
  };
  const rules = k.byEvent.flat();
  const bypass = new Set(Object.entries(k.chart.settings).flatMap(([n, d]) => !k.vals[n] && d.bypasses ? [d.bypasses] : []));
  const destructive = k.effects.map((f) => f.destructive && !bypass.has(f.destructive.card ?? '') ? s.not(guard(f.destructive.confirm)) : 0);
  const entry = relation(s, data, settle(s, k, levels));
  const edges = events(s, k, levels).map((e) => relation(s, data, e));
  const quiet = guard(k.chart.quiet), home = guard(k.chart.home);
  const firedRules = new Uint8Array(rules.length), reachedEffects = new Set<string>();
  function inspect(e: Relation, from: number, name: string, viaHome = false) {
    const enabled = s.and(from, e.possible);
    fail('determinism', `conflict at ${name}`, s.and(enabled, e.conflict));
    fail('livelock', `eventless loop at ${name}`, s.and(enabled, e.livelock));
    for (const [r, g] of e.fired) {
      const hit = s.and(enabled, g);
      if (!hit) continue;
      firedRules[r.index] = 1;
      for (const f of r.effects) {
        const fx = k.effects[f];
        reachedEffects.add(fx.id);
        fail('destructive', `${fx.id} without confirmation at ${name}`, viaHome && fx.destructive ? hit : s.and(hit, destructive[f]));
      }
    }
  }
  return { k, vars, reached, explored: 0, sent: 0, received: 0, viaHome: 0, quiet, home, entry, edges, fail, inspect,
    problems, firedRules, reachedEffects, homeTo: new Set<string>(), taps: 0,
    roots: [home, quiet, ...destructive, ...[entry, ...edges].flatMap((e) => [e.writes, e.possible, e.stays, e.leaves,
      e.livelock, e.conflict, ...e.fired.values(), ...e.exits.values()])],
  };
}
interface Page {
  k: Compiled;
  vars: number[];
  reached: number;
  explored: number;
  sent: number;
  received: number;
  viaHome: number;
  quiet: number;
  home: number;
  entry: Relation;
  edges: Relation[];
  roots: number[];
  fail(kind: string, msg: string, where: number): void;
  inspect(e: Relation, from: number, name: string, viaHome?: boolean): void;
  problems: Problem[];
  firedRules: Uint8Array;
  reachedEffects: Set<string>;
  homeTo: Set<string>;
  taps: number;
}

/** Hand over the shared regions by name. An omitted observer can have any of its states;
 *  a destination's own regions use the entry, or its leave state. */
function handover(s: Sets, source: string, src: Page, dst: Page, part: JoinPart, entry: Record<string, string>, from: number, home: boolean) {
  const k = dst.k;
  const own = new Set(part.slice.regions.map((r) => r.id));
  const forget = new Set(src.vars);
  let init = 1;
  for (const [id, value] of Object.entries(entry)) {
    if (!part.chart.regions.some((r) => r.id === id && r.states.includes(value))) throw new Error(`unknown entry ${id}:${value}`);
  }
  k.regions.forEach((r, i) => {
    const level = dst.vars[i];
    const fixed = entry[r.id] ?? (own.has(r.id) ? part.slice.leave[r.id] ?? r.initial : undefined);
    const j = src.vars.indexOf(level);
    if (fixed !== undefined || (j < 0 && r.multi)) init = s.and(init, s.is(level, k.stateIx[i].get(fixed ?? r.initial)!));
    else if (j < 0) {
      let any = 0;
      for (let v = 0; v < r.states.length; v++) any = s.or(any, s.is(level, v));
      init = s.and(init, any);
    } else {
      forget.delete(level);
      const states = src.k.regions[j].states;
      if (states.some((v, n) => r.states[n] !== v)) {
        let mapped = 0;
        states.forEach((v, n) => {
          const at = s.and(from, s.is(level, n)), target = k.stateIx[i].get(v);
          if (target === undefined) src.fail('join', `${part.id} lacks ${r.id}:${v}`, at);
          else mapped = s.or(mapped, s.and(s.exists(at, new Set([level])), s.is(level, target)));
        });
        from = mapped;
      }
    }
  });
  src.k.regions.forEach((r, j) => {
    if (part.chart.regions.some((t) => t.id === r.id) || r.multi || r.owner === source) return;
    src.fail('join', `${part.id} loses ${r.id}`, s.minus(from, s.is(src.vars[j], src.k.init[j])));
  });
  const incoming = s.and(s.exists(from, forget), init);
  const key = home ? 'viaHome' : 'received';
  const fresh = s.minus(incoming, dst[key]);
  if (!fresh) return;
  dst[key] = s.or(dst[key], incoming);
  dst.inspect(dst.entry, fresh, 'entry', home);
  for (const [x, g] of dst.entry.exits) if (home || typeof x !== 'string') dst.fail('join', `entry leaves for ${exitName(x)}`, s.and(fresh, g));
  const result = dst.entry.post(fresh);
  if (home) dst.fail('escape', 'HOME enters away from rest', s.minus(result, s.or(dst.home, dst.quiet)));
  dst.reached = s.or(dst.reached, result);
}

/** Check universal release and timer progress, then HOME taps and backwards reachability.
 *  Exiting hands the obligation to another page, or loads a new patch. */
function prove(s: Sets, p: Page, data: Set<number>) {
  const { k, reached, edges, fail, quiet, home } = p;
  const releases: Relation[] = [];
  let enabled = 0, exits = 0, help = 0;
  const helpFx = k.effectIx.get('help_open') ?? -1;
  for (const [i, name] of k.events.entries()) {
    if (name === 'always') continue;
    const e = edges[i];
    p.inspect(e, reached, name);
    exits = s.or(exits, s.and(e.possible, e.leaves));
    for (const [r, g] of e.fired) if (r.effects.includes(helpFx)) help = s.or(help, s.and(e.possible, g));
    if (/^(release|up|after) /.test(name)) {
      releases.push(e);
      enabled = s.or(enabled, e.possible);
    }
    const t = k.timerOfEvent.get(i);
    if (t === undefined) continue;
    const timer = k.timers[t];
    let running = 0;
    for (const v of timer.states) running = s.or(running, s.is(p.vars[timer.region], v));
    fail('timer', `${name} does not resolve`, s.and(reached, e.pre(running)));
  }
  const stuck = s.minus(reached, s.exists(enabled, data));
  let bad = s.minus(reached, quiet);
  for (;;) {
    let persists = stuck;
    for (const e of releases) persists = s.or(persists, e.pre(bad));
    const next = s.and(bad, persists);
    if (bad === next) break;
    bad = next;
  }
  fail('dead end', 'letting go need not reach rest', bad);
  const away = (states: number) => s.minus(states, home);
  let rest = away(s.and(reached, quiet));
  const homeExits = new Set([k.chart.homeExit ?? []].flat());
  for (; rest && p.taps < 6; p.taps++) {
    for (const name of ['press HOME', 'release HOME']) {
      const e = edges[k.eventIx.get(name)!];
      if (!e) { fail('escape', `missing ${name}`, rest); break; }
      fail('escape', `${name} unavailable`, s.minus(rest, e.possible));
      for (const [x, g] of e.exits) if (name === 'press HOME' || !homeExits.has(exitName(x))) fail('escape', `unexpected ${name} exit`, s.and(rest, g));
      for (const [r, g] of e.fired) if (r.effects.some((f) => k.effects[f].destructive)) fail('escape', `destructive ${name}`, s.and(rest, g));
      rest = e.post(rest);
    }
    rest = away(rest);
  }
  fail('escape', 'six HOME taps do not reach home', rest);
  const leaves = s.exists(exits, data);
  function canReach(goal: number, name: string) {
    let good = s.and(reached, s.or(goal, leaves));
    while (good !== reached) {
      const old = good;
      for (const e of edges) {
        if (e === edges[k.eventIx.get('always')!]) continue;
        good = s.or(good, s.and(reached, e.pre(good)));
        if (good === reached) return;
      }
      if (old === good) break;
    }
    fail('escape', `cannot reach ${name}`, s.minus(reached, good));
  }
  canReach(s.exists(help, data), 'help');
  canReach(home, 'home');
}

export function symbolicJoin(input: JoinPart[] | Chart, setting: number) {
  const parts = Array.isArray(input) ? input : [];
  const charts = Array.isArray(input) ? input : [{ id: input.id, chart: input }];
  const vals = valuations(charts[0].chart)[setting];
  if (!vals) throw new Error(`no setting ${setting}`);
  const compiled = charts.map((p) => {
    if (Object.keys(p.chart.settings).join() !== Object.keys(vals).join()) throw new Error(`inconsistent settings in ${p.id}`);
    return compile(withoutObservers(p.chart), vals);
  });
  const sizes: number[] = [], levels = new Map<string, number>(), data = new Set<number>();
  for (const k of compiled) for (const r of k.regions) {
    if (!levels.has(r.id)) { levels.set(r.id, sizes.length); sizes.push(1, 1); }
    const i = levels.get(r.id)!;
    sizes[i] = sizes[i + 1] = Math.max(sizes[i], r.states.length);
  }
  for (const k of compiled) for (const name of k.chart.conds) if (!levels.has('@' + name)) {
    data.add(sizes.length); levels.set('@' + name, sizes.length); sizes.push(2);
  }
  const s = new Sets(sizes);
  const pages = new Map<string, Page>();
  const collect = () => {
    if (s.size > 400_000) s.collect([...pages.values()].flatMap((p) => [...p.roots, p.reached, p.explored, p.sent, p.received, p.viaHome]));
  };
  charts.forEach((part, i) => { pages.set(part.id, page(s, levels, data, compiled[i])); collect(); });
  const routes = new Map<Exit, { to: JoinPart; entry: Record<string, string> }>();
  if (parts.length) for (const k of compiled) for (const rules of k.byEvent) for (const { exit: x } of rules) {
    if (!x || typeof x === 'string' || routes.has(x)) continue;
    // A page can also contribute an overlay elsewhere (S8). Prefer its own entries.
    const direct = parts.find((p) => p.id === x.slice);
    const slice = direct?.slice ?? parts.flatMap((p) => p.overlays ?? []).find((o) => o.id === x.slice);
    const entry = slice?.entries[x.entry];
    const to = direct ?? parts.find((p) => p.overlays?.some((o) => o.id === x.slice) && p.slice.pages.some((q) => q.state === entry?.page));
    if (!to || !entry?.page) throw new Error(`no page entry ${exitName(x)}`);
    routes.set(x, { to, entry });
  }
  let rounds = 0;
  for (let changed = true; changed;) {
    changed = false;
    for (const [source, p] of pages) {
      if (p.reached === p.explored) continue;
      changed = true; rounds++;
      const { k } = p;
      const homeExits = new Set([k.chart.homeExit ?? []].flat());
      while (p.explored !== p.reached) {
        p.explored = p.reached;
        for (const [i, e] of p.edges.entries()) if (k.events[i] !== 'always' && e.changes.size)
          p.reached = s.or(p.reached, e.post(p.reached));
        collect();
      }
      if (!parts.length) continue;
      const fresh = s.minus(p.reached, p.sent);
      p.sent = p.reached;
      for (const [i, e] of p.edges.entries()) for (const [x, g] of e.exits) {
        if (typeof x === 'string' || k.events[i] === 'always') continue;
        const out = e.post(fresh, s.and(e.possible, g));
        if (!out) continue;
        const { to, entry } = routes.get(x)!;
        const viaHome = k.events[i] === 'release HOME' && homeExits.has(exitName(x));
        if (viaHome) p.homeTo.add(to.id);
        handover(s, source, p, pages.get(to.id)!, to, entry, viaHome ? s.minus(out, p.quiet) : out, false);
        if (viaHome) handover(s, source, p, pages.get(to.id)!, to, entry, s.and(out, p.quiet), true);
      }
      collect();
    }
  }
  const starts: Record<string, number> = {};
  const items = [], checks = [];
  for (const [id, p] of pages) {
    prove(s, p, data);
    const reachedStates = new Set<string>(), vars = new Set(p.vars);
    p.k.regions.forEach((r, i) => r.states.forEach((v, j) => { if (s.and(p.reached, s.is(p.vars[i], j))) reachedStates.add(`${r.id}:${v}`); }));
    items.push(...itemsOf(p.k.chart, [{ reachedStates, reachedEffects: p.reachedEffects, firedRules: p.firedRules }]));
    starts[id] = s.count(p.received, vars) + s.count(p.viaHome, vars);
    checks.push({ id, problems: p.problems, reports: [{ configs: s.count(p.reached, vars), maxEscapeTaps: p.taps }] });
    collect();
  }
  const problems: Problem[] = [];
  const path = new Set<string>();
  function bound(id: string): number {
    if (path.has(id)) { problems.push({ kind: 'escape', msg: `HOME taps go round: ${[...path, id].join(' -> ')}` }); return 0; }
    path.add(id);
    const p = pages.get(id)!;
    const taps = p.taps + Math.max(0, ...[...p.homeTo].map(bound));
    path.delete(id);
    return taps;
  }
  return { problems, checks, items, starts, rounds, taps: Math.max(...[...pages.keys()].map(bound)) };
}
