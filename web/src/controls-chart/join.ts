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
import { check, explore, valuations, type Problem, type Report } from './check.ts';
import { compile, exitName, settled, withStates, withoutObservers, type Cfg, type Chart, type Compiled, type StepOut } from './format.ts';
import type { Slice } from './modern/compose.ts';

/** one slice's chart for the join: the slice, and its chart alone (one group, the palette key composed in) */
export interface JoinPart { id: string; slice: Slice; chart: Chart; overlays?: Slice[] }   // (overlays: the modes with no page composed in)
export interface Item { p: Problem; reached: boolean }
export interface JoinResult {
  checks: { id: string; chart: Chart; reports: Report[]; problems: Problem[] }[];
  problems: Problem[];                 // the join's own: hand-overs a slice cannot take, HOME taps that go round
  items: Item[];                       // what reach counts, reached or not (join several groups' with `unreached`)
  starts: Record<string, number>;      // the configurations each slice was handed
  leaves: string[];                    // exits into slices the join has not got (S6 until it lands)
  rounds: number;                      // slice checks run, the first of each included
  taps: number;                        // HOME taps to home at most, across slices
}

/** MODERN's slices checked to the fixed point of their hand-overs, for each value of the settings */
export function join(parts: JoinPart[], limit?: number): JoinResult {
  const byId = new Map(parts.map((p) => [p.id, p]));
  const base = new Map(parts.map((p) => [p.id, compile(withoutObservers(p.chart), {}).chart]));
  const problems: Problem[] = [];
  const seenProblem = new Set<string>();
  const problem = (kind: string, msg: string) => { if (!seenProblem.has(kind + msg)) { seenProblem.add(kind + msg); problems.push({ kind, msg }); } };
  const reports = new Map<string, Report[]>();
  const leaves = new Set<string>();
  const starts: Record<string, number> = {};
  let rounds = 0, taps = 0;

  for (const vals of valuations(parts[0].chart)) {
    const kOf = new Map([...base].map(([id, ch]) => [id, compile(ch, vals)]));
    const handed = new Map(parts.map((p) => [p.id, new Map<string, Record<string, string>>()]));
    const seen = new Map(parts.map((p) => [p.id, new Set<string>()]));
    const homeTo = new Map(parts.map((p) => [p.id, new Set<string>()]));
    const last = new Map<string, Report>();
    const guards = new Map<string, (c: Cfg) => boolean>();
    const guard = (k: Compiled, id: string, what: 'quiet' | 'home') => {
      const key = `${id}|${what}|${k === kOf.get(id) ? 't' : 's'}`;
      let g = guards.get(key);
      if (!g) guards.set(key, g = k.guardOf(k.chart[what], what));
      return g;
    };
    const pending = new Set(parts.map((p) => p.id));
    const hand = (src: string, e: number, s: StepOut, k: Compiled) => {
      const x = s.exit!;
      if (typeof x === 'string') return;
      const name = exitName(x);
      const sig = `${name}|${s.next.join(',')}`;
      if (seen.get(src)!.has(sig)) return;
      seen.get(src)!.add(sig);
      // (into a mode with no page of its own: the slice whose page its entry names, which has the mode composed in)
      const mode = byId.has(x.slice) ? undefined : parts.flatMap((p) => p.overlays ?? []).find((o) => o.id === x.slice);
      const mEntry = mode?.entries[x.entry];
      const to = mode ? parts.find((p) => p.overlays?.some((o) => o.id === x.slice) && mEntry && 'page' in mEntry && p.slice.pages.some((q) => q.state === mEntry.page)) : byId.get(x.slice);
      if (!to) { leaves.add(`${src} -> ${name}`); return; }
      const entry = mode ? mEntry! : to.slice.entries[x.entry];
      if (!entry) { problem('join', `${src} leaves for ${name}, which ${x.slice} has no entry for`); return; }
      if (!('page' in entry)) { problem('join', `${src} leaves for the overlay ${name}, which its chart should have composed in`); return; }
      const kt = kOf.get(to.id)!;
      const own = new Set(to.slice.regions.map((r) => r.id));
      const srcIx = new Map(k.regions.map((r, i) => [r.id, i]));
      // (a region the entered chart left out because nothing there reads it is not a loss: it leaves that chart in any state)
      const tIds = new Set([...kt.regions, ...to.chart.regions].map((r) => r.id));
      // a region the leaving slice holds out of its first state that the entered chart has not got (its own regions aside)
      for (const [r, i] of srcIx) {
        const reg = k.regions[i];
        if (tIds.has(r) || reg.owner === src || s.next[i] === k.init[i] || reg.multi) continue;
        problem('join', `${src} leaves for ${name} with ${r}:${reg.states[s.next[i]]}, which ${x.slice}'s chart does not model`);
      }
      // each region of the entered chart: its state, or every state (the leaving chart left it out)
      let maps: Record<string, string>[] = [{}];
      for (const r of kt.regions) {
        let one: string | undefined;
        if (r.id in entry) one = entry[r.id];
        else if (own.has(r.id)) one = to.slice.leave[r.id] ?? r.initial;
        else if (srcIx.has(r.id)) one = k.regions[srcIx.get(r.id)!].states[s.next[srcIx.get(r.id)!]];
        else if (r.multi) one = r.initial;
        const alts = one !== undefined ? [one] : r.states;
        maps = maps.flatMap((m) => alts.map((v) => ({ ...m, [r.id]: v })));
      }
      const home = k.events[e] === 'release HOME' && [k.chart.homeExit ?? []].flat().includes(name);
      for (const m of maps) {
        const out = settled(kt, withStates(kt, kt.init, m));
        // (into data the chart does not model, 'new patch' when a stop meets a palette switch waiting: it leaves there, as
        // the leaving slice's own step would; into a slice, the entry should have set it)
        if (typeof out.exit === 'string') continue;
        if (out.exit) { problem('join', `${src}'s hand-over at ${name} leaves ${to.id} at once, for ${exitName(out.exit)}`); continue; }
        const c = out.next;
        if (home) {
          homeTo.get(src)!.add(to.id);
          if (!guard(kt, to.id, 'quiet')(c) && !guard(kt, to.id, 'home')(c) && guard(k, src, 'quiet')(s.next))
            problem('escape', `a HOME tap leaves ${src} for ${name} in a configuration of ${to.id} that is not at rest: [${kt.regions.map((r, i) => (c[i] === kt.init[i] ? '' : `${r.id}=${r.states[c[i]]}`)).filter(Boolean).join(' ')}]`);
        }
        const key = c.join(',');
        const h = handed.get(to.id)!;
        if (h.has(key)) continue;
        h.set(key, Object.fromEntries(kt.regions.map((r, i) => [r.id, r.states[c[i]]])));
        pending.add(to.id);
      }
    };
    // the fixed point by exploring alone (a slice handed new configurations is explored again); then each slice's
    // proofs once, from every configuration it was handed (the same space: no new hand-over)
    const withStarts = (id: string): Chart => { const ch = base.get(id)!; return { ...ch, initial: [...(ch.initial ?? []), ...handed.get(id)!.values()] }; };
    while (pending.size) {
      const id = pending.values().next().value!;
      pending.delete(id);
      rounds++;
      explore(withStarts(id), vals, limit, (_from, e, s, k) => hand(id, e, s, k));
    }
    for (const id of byId.keys()) last.set(id, check(withStarts(id), vals, limit).report);
    for (const [id, r] of last) { (reports.get(id) ?? reports.set(id, []).get(id)!).push(r); starts[id] = Math.max(starts[id] ?? 0, handed.get(id)!.size); }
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
  return { checks, problems, items: checks.flatMap((c) => itemsOf(c.chart, c.reports)), starts, leaves: [...leaves].sort(), rounds, taps };
}

/** what reach counts in a chart, and whether its reports reached it (check.ts checkAll's) */
function itemsOf(chart: Chart, reports: Report[]): Item[] {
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
