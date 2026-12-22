// SPDX-License-Identifier: GPL-3.0-only
// The join check (D-1964, the rebuild's step 10): MODERN proved whole from its slices, without one chart of all of them.
// Each slice's chart (one button group, the palette key over its pages) is checked alone, and whatever it hands over at
// an exit into another slice (the machine's state after the event, the entry's states) becomes a configuration the
// slice it enters starts from. A slice that gains a start is checked again, until no slice gains one: a fixed point,
// so every configuration of MODERN that the slices' charts can reach is in one of them.
// - what a slice hands over: the machine's regions as the event left them, the target's own regions as its entry sets
//   them (else as they were when it was left: its `leave`), the palette key's region as it is; a region the leaving
//   chart left out (withoutObservers: nothing there reads it) may be in any state. A region the leaving slice has out of
//   its first state that the entered chart has not got, nor left out that way, is a hand-over the entered slice cannot
//   take: a problem;
// - the entered configuration's eventless rules run first, as the step that entered it in one chart would run them;
// - escape across slices: a HOME tap that leaves for another slice (a chart's `homeExit`) must hand over a rest of that
//   slice (whose own HOME taps the slice's check proves), and those hand-overs must not go round: the bound on HOME taps
//   is the longest chain of them;
// - reach: a state, effect or rule counts as reached when any slice's chart, in any group and setting, reaches it.
// The command: web/scripts/controls-chart/join.ts.
import { CfgSet, check, explore, Space, valuations, type Problem, type Report } from './check.ts';
import { compile, exitName, settled, show, withoutObservers, type Cfg, type Chart, type Compiled, type Exit } from './format.ts';
import type { Slice } from './modern/compose.ts';

/** one slice's chart for the join: the slice, and its chart alone (one group, the palette key composed in) */
export interface JoinPart { id: string; slice: Slice; chart: Chart; overlays?: Slice[] }   // (overlays: the modes with no page composed in)
export interface Item { p: Problem; reached: boolean }
export interface JoinResult {
  checks: { id: string; chart: Chart; reports: Report[]; problems: Problem[] }[];
  problems: Problem[];                 // the join's own: hand-overs a slice cannot take, HOME taps that go round
  items: Item[];                       // what reach counts, reached or not (join several groups' with `unreached`)
  starts: Record<string, number>;      // the configurations each slice was handed
  rounds: number;                      // slice checks run, the first of each included
  taps: number;                        // HOME taps to home at most, across slices
}

/** Compile a source/entry pair once. The resulting function reuses one target configuration, copying only
 *  shared regions. Observer regions omitted on the way out vary independently on the way in. */
function transfer(k: Compiled, kt: Compiled, to: JoinPart, entry: Record<string, string>, src: string,
  problem: (kind: string, msg: string) => void, accept: (c: Cfg, home: boolean) => void) {
  const own = new Set(to.slice.regions.map((r) => r.id));
  const srcIx = new Map(k.regions.map((r, i) => [r.id, i]));
  const target = new Set(to.chart.regions.map((r) => r.id));
  const lost = k.regions.flatMap((r, i) => target.has(r.id) || r.owner === src || r.multi ? [] : [i]);
  const c = kt.init.slice();
  const copy: { from: number; into: number; states: number[] }[] = [];
  const vary: number[] = [];
  for (const [id, s] of Object.entries(entry)) {
    if (!to.chart.regions.some((r) => r.id === id && r.states.includes(s)))
      problem('join', `${src} enters ${to.id} with unknown state ${id}:${s}`);
  }
  kt.regions.forEach((r, into) => {
    const state = entry[r.id] ?? (own.has(r.id) ? to.slice.leave[r.id] ?? r.initial : undefined);
    const from = srcIx.get(r.id);
    if (state !== undefined) {
      const v = kt.stateIx[into].get(state);
      if (v === undefined) throw new Error(`controls-chart: no state ${r.id}:${state} in ${to.id}`);
      c[into] = v;
    } else if (from !== undefined) {
      const states = k.regions[from].states.map((s) => kt.stateIx[into].get(s) ?? -1);
      copy.push({ from, into, states });
    } else if (!r.multi) vary.push(into);
  });
  return (next: Cfg, home: boolean) => {
    for (const i of lost) if (next[i] !== k.init[i]) {
      const r = k.regions[i];
      problem('join', `${src} leaves for ${to.id} with ${r.id}:${r.states[next[i]]}, which ${to.id} does not model`);
    }
    for (const { from, into, states } of copy) {
      const v = states[next[from]];
      if (v < 0) {
        const r = k.regions[from];
        problem('join', `${src} leaves for ${to.id} with unknown state ${r.id}:${r.states[next[from]]}`);
        return;
      }
      c[into] = v;
    }
    // Mixed-radix counter over just the omitted regions (normally none).
    for (;;) {
      accept(c, home);
      let j = 0;
      for (; j < vary.length; j++) {
        const i = vary[j];
        if (c[i] + 1 < kt.regions[i].states.length) { c[i]++; break; }
        c[i] = 0;
      }
      if (j === vary.length) break;
    }
  };
}

/** MODERN's slices to the fixed point of their hand-overs. Settings have no transitions between them:
 *  each valuation is a complete independent run; reach is the union of the runs. */
export function join(parts: JoinPart[], limit?: number, setting?: number): JoinResult {
  const byId = new Map(parts.map((p) => [p.id, p]));
  const base = new Map(parts.map((p) => [p.id, compile(withoutObservers(p.chart), {}).chart]));
  const problems: Problem[] = [];
  const seenProblem = new Set<string>();
  const problem = (kind: string, msg: string) => { if (!seenProblem.has(kind + msg)) { seenProblem.add(kind + msg); problems.push({ kind, msg }); } };
  const reports = new Map<string, Report[]>();
  const starts: Record<string, number> = {};
  let rounds = 0, taps = 0;

  const settings = valuations(parts[0].chart);
  const names = Object.keys(parts[0].chart.settings);
  for (const p of parts) {
    const own = Object.keys(p.chart.settings);
    if (own.length !== names.length || own.some((s, i) => s !== names[i]))
      throw new Error(`controls-chart: inconsistent settings in ${p.id}`);
  }
  if (setting !== undefined && !settings[setting]) throw new Error(`no setting ${setting}`);
  for (const vals of setting === undefined ? settings : [settings[setting]]) {
    const space = new Map([...base].map(([id, ch]) => [id, new Space(compile(ch, vals))]));
    const homeTo = new Map(parts.map((p) => [p.id, new Set<string>()]));
    const last = new Map<string, Report>();
    const pending = new Set(parts.map((p) => p.id));
    const entryEffects = new Map(parts.map((p) => [p.id, new Set<string>()]));
    const receivers = new Map([...space].map(([id, sp]) => {
      const k = sp.k;
      const quiet = k.guardOf(k.chart.quiet, 'quiet'), home = k.guardOf(k.chart.home, 'home');
      const conds = k.condsOf[k.eventIx.get('always')!];
      const effects = entryEffects.get(id)!;
      const confirm = k.effects.map((f) => f.destructive && k.guardOf(f.destructive.confirm, f.id));
      const bypass = new Set(Object.entries(k.chart.settings).flatMap(([s, d]) => d.bypasses && !vals[s] ? [d.bypasses] : []));
      // Many distinct source configurations project to one target. A HOME tap must still be checked even
      // when a different event already handed over that configuration.
      const seen = new CfgSet(k), viaHome = new CfgSet(k);
      const accept = (c: Cfg, checkHome: boolean) => {
        if (!(checkHome ? viaHome : seen).add(c)) return;
        // No condition value left over from another exploration is evidence about this entry.
        for (let mask = 0; mask < 2 ** conds.length; mask++) {
          for (let i = 0; i < conds.length; i++) k.env[conds[i]] = !!(mask & (1 << i));
          const out = settled(k, c);
          if (out.livelock) problem('livelock', `entering ${id} never settles in [${show(k, c)}]`);
          for (const clash of out.conflicts) problem('determinism',
            `entering ${id} in [${show(k, c)}] fires conflicting rules ${clash.map((t) => t.index).join(', ')}`);
          for (const t of out.fired) sp.firedRules[t.index] = 1;
          for (const i of out.effects) {
            const f = k.effects[i];
            effects.add(f.id);
            const ok = confirm[i];
            if (ok && (checkHome || (!ok(c) && !bypass.has(f.destructive!.card ?? ''))))
              problem('destructive', `${f.id} on entry to ${id} in [${show(k, c)}]`);
          }
          if (out.exit) {
            // A stop can complete a pending palette switch. A page exit, however, must be
            // handled by the entry itself, and a HOME tap must arrive at rest.
            if (typeof out.exit !== 'string' || checkHome) problem('join', `entering ${id} leaves at once for ${exitName(out.exit)}`);
            continue;
          }
          if (checkHome && !quiet(out.next) && !home(out.next))
            problem('escape', `a HOME tap enters ${id} away from rest in [${show(k, out.next)}]`);
          const n = sp.size;
          if (sp.find(out.next) === n) pending.add(id);
        }
      };
      return [id, { accept, seen, viaHome }];
    }));
    const senders = new Map([...space].map(([src, sp]) => {
      const k = sp.k;
      const quiet = k.guardOf(k.chart.quiet, 'quiet');
      const homeExits = new Set([k.chart.homeExit ?? []].flat());
      const release = k.eventIx.get('release HOME');
      const routes = new Map<Exit, (next: Cfg, e: number) => void>();
      for (const rules of k.byEvent) for (const { exit: x } of rules) {
        if (!x || typeof x === 'string' || routes.has(x)) continue;
        const name = exitName(x);
        // An overlay with no page of its own may enter a specific page (S6:steps).
        const mode = byId.has(x.slice) ? undefined : parts.flatMap((p) => p.overlays ?? []).find((o) => o.id === x.slice);
        const entry = (mode ?? byId.get(x.slice)?.slice)?.entries[x.entry];
        const to = mode ? parts.find((p) => p.overlays?.some((o) => o.id === x.slice) &&
          p.slice.pages.some((q) => q.state === entry?.page)) : byId.get(x.slice);
        if (!entry || !to || !entry.page) {
          problem('join', `${src} leaves for ${name}, which has no matching page entry`);
          continue;
        }
        const send = transfer(k, space.get(to.id)!.k, to, entry, src, problem, receivers.get(to.id)!.accept);
        const viaHome = homeExits.has(name);
        routes.set(x, (next, e) => {
          const home = viaHome && e === release;
          if (home) homeTo.get(src)!.add(to.id);
          send(next, home && quiet(next));
        });
      }
      return [src, routes];
    }));
    while (pending.size) {
      const id = pending.values().next().value!;
      pending.delete(id);
      rounds++;
      const routes = senders.get(id)!;
      explore(base.get(id)!, vals, limit, (_from, e, s) => routes.get(s.exit!)?.(s.next, e), space.get(id));
    }
    for (const [id, r] of receivers) starts[id] = Math.max(starts[id] ?? 0, r.seen.size + r.viaHome.size);
    receivers.clear();
    senders.clear();
    for (const id of byId.keys()) {
      const r = check(base.get(id)!, vals, limit, undefined, space.get(id)).report;
      space.delete(id);
      for (const f of entryEffects.get(id)!) r.reachedEffects.add(f);
      last.set(id, r);
      (reports.get(id) ?? reports.set(id, []).get(id)!).push(r);
    }
    // HOME taps across slices: each slice's own bound, plus the longest chain of HOME hand-overs after it
    const bound = new Map<string, number>(), onPath = new Set<string>();
    const walk = (id: string): number => {
      if (bound.has(id)) return bound.get(id)!;
      if (onPath.has(id)) { problem('escape', `HOME taps go round: ${[...onPath, id].join(' -> ')}`); return 0; }
      onPath.add(id);
      const b = (last.get(id)?.maxEscapeTaps ?? 0) + Math.max(0, ...[...homeTo.get(id)!].map(walk));
      onPath.delete(id);
      bound.set(id, b);
      return b;
    };
    for (const id of byId.keys()) taps = Math.max(taps, walk(id));
  }

  const checks = parts.map((p) => {
    const rs = reports.get(p.id) ?? [];
    const own: Problem[] = [];
    const sigs = new Set<string>();
    for (const r of rs) for (const q of r.problems) {
      const sig = `${q.kind}|${q.msg.replace(/\[.*?\]/g, '')}`;
      if (!sigs.has(sig)) { sigs.add(sig); own.push(q); }
    }
    return { id: p.id, chart: base.get(p.id)!, reports: rs, problems: own };
  });
  return { checks, problems, items: checks.flatMap((c) => itemsOf(c.chart, c.reports)), starts, rounds, taps };
}

/** what reach counts in a chart, and whether its reports reached it (check.ts checkAll's) */
export function itemsOf(chart: Chart, reports: Pick<Report, 'reachedStates' | 'reachedEffects' | 'firedRules'>[]): Item[] {
  const st = new Set<string>(), fx = new Set<string>();
  const ru = new Uint8Array(chart.regions.reduce((a, r) => a + r.on.length, 0));
  for (const r of reports) { r.reachedStates.forEach((x) => st.add(x)); r.reachedEffects.forEach((x) => fx.add(x)); r.firedRules.forEach((v, i) => { ru[i] |= v; }); }
  const items: Item[] = [];
  for (const r of chart.regions) for (const s of r.states) items.push({ p: { kind: 'unreachable state', msg: `state ${r.id}:${s} is never reached` }, reached: st.has(`${r.id}:${s}`) });
  for (const f of chart.effects) items.push({ p: { kind: 'unreachable effect', msg: `effect ${f.id} never fires` }, reached: fx.has(f.id) });
  const groupFired = new Set<string>();
  let idx = 0;
  for (const r of chart.regions) for (const t of r.on) { if (t.group && ru[idx]) groupFired.add(t.group); idx++; }
  idx = 0;
  for (const r of chart.regions) r.on.forEach((t, ti) => {
    items.push({ p: { kind: 'dead rule', msg: `rule ${r.id}#${ti} ("${t.on}"${t.from ? ' from ' + t.from.join('|') : ''}${t.to ? ' -> ' + t.to : ''}${t.do?.length ? ' do ' + t.do.join(',') : ''}${t.exit ? ', leaves for ' + exitName(t.exit) : ''}) never fires` },
      reached: !!ru[idx] || !!(t.group && groupFired.has(t.group)) });
    idx++;
  });
  return items;
}

/** what no chart reaches, over several joins' items (rules matched by what they do, their index aside) */
export function unreached(items: Item[]): Problem[] {
  const key = (p: Problem) => `${p.kind}|${p.msg.replace(/#\d+ /, ' ')}`;
  const reached = new Set<string>();
  const missed = new Map<string, Problem>();
  for (const { p, reached: r } of items) if (r) reached.add(key(p)); else if (!missed.has(key(p))) missed.set(key(p), p);
  return [...missed].filter(([k]) => !reached.has(k)).map(([, p]) => p);
}
