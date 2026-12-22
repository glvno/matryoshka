// SPDX-License-Identifier: GPL-3.0-only
// The verification path for format.ts. A predicate describes the original configuration and one choice of data
// conditions for the whole step. During the step, state[r][v] is the predicate that region r now has value v.
import type { Compiled, CTrans, Exit, Guard } from './format.ts';
import type { Sets } from './sets.ts';

export interface SymbolicEvent {
  possible: number;                  // intersect separately: the other predicates don't assume this
  fired: Map<CTrans, number>;
  exits: Map<Exit, number>;
  conflict: number;
  livelock: number;
  changes: Map<number, number>;       // level -> relation to its next value (level + 1); absent means identity
}

function compiler(s: Sets, k: Compiled, levels: ReadonlyMap<string, number>) {
  const indices = new Map(k.regions.map((r, i) => [r.id, i]));
  const level = k.regions.map((r) => levels.get(r.id)!);
  const original = k.regions.map((r, i) => r.states.map((_, v) => s.is(level[i], v)));
  const always = k.eventIx.get('always')!;

  // Binding rows share chains of named guards. Share their results across all the external events, then use a
  // fresh cache for each changed configuration in an eventless chain. Only changed regions have new predicates.
  function at(state: number[][]) {
    const atoms = new Map<string, number>();
    function atom(a: string): number {
      if (a.startsWith('!')) return s.not(test(a.slice(1)));
      if (a.startsWith('$')) return k.vals[a.slice(1)] ? 1 : 0;
      if (a.startsWith('@')) return s.is(levels.get(a)!, 1);
      if (a.startsWith('#')) {
        const g = k.chart.defs[a.slice(1)];
        return g === undefined ? 0 : test(g);  // absent open def
      }
      const [name, values] = a.split(':');
      const r = indices.get(name);
      if (r === undefined || values === undefined) return 0;
      // Use the interpreter's state mask for atoms (the separate `from` tests use a byte per state).
      let mask = 0, result = 0;
      for (const value of values.split('|')) {
        const v = k.stateIx[r].get(value);
        if (v !== undefined) mask |= 1 << v;
      }
      for (let v = 0; v < state[r].length; v++) if ((mask >> v) & 1) result = s.or(result, state[r][v]);
      return result;
    }
    function test(g: Guard | undefined): number {
      if (g === undefined) return 1;
      if (typeof g === 'string') {
        const cached = atoms.get(g);
        if (cached !== undefined) return cached;
        const result = atom(g);
        atoms.set(g, result);
        return result;
      }
      if ('not' in g) return s.not(test(g.not));
      if ('all' in g) {
        let result = 1;
        for (const x of g.all) { result = s.and(result, test(x)); if (!result) break; }
        return result;
      }
      let result = 0;
      for (const x of g.any) { result = s.or(result, test(x)); if (result === 1) break; }
      return result;
    }
    return test;
  }
  const guard = at(original);

  function possible(): number[] {
    const result = k.events.map(() => 1);
    const hands: { region: number; held: number }[] = [];
    for (const p of k.physical) {
      const r = p.region;
      let up = 0, down = 0;
      k.regions[r].states.forEach((name, v) => {
        if (name.startsWith('up')) up = s.or(up, original[r][v]);
        if (p.up && name.startsWith('down')) down = s.or(down, original[r][v]);
      });
      result[p.event] = p.up ? up : s.not(up);
      if (p.up) hands.push({ region: r, held: down });
    }
    for (const r of k.latches) hands.push({ region: r, held: s.not(original[r][k.init[r]]) });
    // atLeast[n] after each control: already n, or already n-1 and this control is held. Build from the leaves.
    const bound = k.chart.maxHeld;
    if (bound <= hands.length) {
      const atLeast = new Array<number>(bound + 1).fill(0);
      atLeast[0] = 1;
      hands.sort((a, b) => level[b.region] - level[a.region]);
      for (const { held } of hands) for (let n = bound; n > 0; n--)
        atLeast[n] = s.or(atLeast[n], s.and(held, atLeast[n - 1]));
      for (const p of k.physical) if (p.up) result[p.event] = s.minus(result[p.event], atLeast[bound]);
    }
    for (const [e, i] of k.timerOfEvent) {
      const { region, states, t } = k.timers[i];
      let running = 0;
      for (const v of states) running = s.or(running, original[region][v]);
      result[e] = t.paused === undefined ? running : s.minus(running, guard(t.paused));
    }
    return result;
  }

  // With no external event, run just the eventless chain (an entry). An explicit 'always' requests one microstep.
  function run(event?: number, possible = 1): SymbolicEvent {
    const out: SymbolicEvent = { possible, fired: new Map(), exits: new Map(), conflict: 0, livelock: 0, changes: new Map() };
    const state = original.slice();
    let test = guard, active = 1;
    for (let pass = event === undefined ? 0 : -1; active; pass++) {
      const rules = k.byEvent[pass < 0 ? event! : always];
      if (!rules.length && pass >= 0) break;
      let previous = -1, matched = 0, jobs = 0, left = 0, fired = 0;
      const writes = new Map<number, number[]>();
      const sets: { rule: CTrans; on: number }[] = [];
      // Keep writes separate until every guard has read the same pre-step configuration. Later writes win.
      function write(r: number, to: number, on: number) {
        let next = writes.get(r);
        if (!s.minus(on, (next ?? state[r])[to])) return;
        if (!next) writes.set(r, next = state[r].slice());
        for (let v = 0; v < next.length; v++) next[v] = v === to ? s.or(next[v], on) : s.minus(next[v], on);
      }
      for (const t of rules) {
        const r = t.region;
        let on = test(t.src.if);
        if (on && t.from) {
          let from = 0;
          for (let v = 0; v < t.from.length; v++) if (t.from[v]) from = s.or(from, state[r][v]);
          on = s.and(on, from);
        }
        on = s.and(on, active);
        if (!on) continue;
        if (!k.regions[r].multi) {
          if (previous !== r) { previous = r; matched = 0; }
          out.conflict = s.or(out.conflict, s.and(on, matched));
          on = s.minus(on, matched);
          if (!on) continue;
          matched = s.or(matched, on);
        }
        if (t.job) {
          out.conflict = s.or(out.conflict, s.and(on, jobs));
          jobs = s.or(jobs, on);
        }
        out.fired.set(t, s.or(out.fired.get(t) ?? 0, on));
        if (pass >= 0) fired = s.or(fired, on);
        if (t.exit) {
          const first = s.minus(on, left);
          if (first) out.exits.set(t.exit, s.or(out.exits.get(t.exit) ?? 0, first));
          left = s.or(left, on);
        }
        if (t.to >= 0) write(r, t.to, on);
        if (t.set.length) sets.push({ rule: t, on });
      }
      for (const { rule, on } of sets) for (const [r, v] of rule.set) write(r, v, on);
      let moved = 0;
      for (const [r, next] of writes) {
        if (pass >= 0) for (let v = 0; v < next.length; v++) moved = s.or(moved, s.minus(next[v], state[r][v]));
        state[r] = next;
      }
      if (event === always || !k.byEvent[always].length) break;
      if (pass < 0) active = s.not(left);
      else {
        // As in format.eventless, an exit ends the chain even if it fired on the last allowed step.
        const pending = s.minus(fired, left);
        const stuck = pass > 16 ? pending : s.minus(pending, moved);
        out.livelock = s.or(out.livelock, stuck);
        active = s.minus(pending, stuck);
      }
      if (active && writes.size) test = at(state);
    }
    for (let r = 0; r < state.length; r++) {
      const row = state[r];
      if (row === original[r] || row.every((p, v) => p === original[r][v])) continue;
      let relation = 0;
      for (let v = 0; v < row.length; v++) if (row[v]) relation = s.or(relation, s.and(row[v], s.is(level[r] + 1, v)));
      out.changes.set(level[r], relation);
    }
    return out;
  }
  return { guard, possible, run };
}

/** Use the evaluator before the next Sets.collect; retain the resulting predicates, not its private cache. */
export function guards(s: Sets, k: Compiled, levels: ReadonlyMap<string, number>): (g: Guard | undefined) => number {
  return compiler(s, k, levels).guard;
}

export function events(s: Sets, k: Compiled, levels: ReadonlyMap<string, number>): SymbolicEvent[] {
  const c = compiler(s, k, levels);
  return c.possible().map((possible, e) => c.run(e, possible));
}

export function settle(s: Sets, k: Compiled, levels: ReadonlyMap<string, number>): SymbolicEvent {
  return compiler(s, k, levels).run();
}
