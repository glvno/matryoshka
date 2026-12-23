// SPDX-License-Identifier: GPL-3.0-only
import { canFitGroup, solveGroup, type PairResult, type PartChoice } from './groove-pair';

export const maxParts = 4;
export const newPart = (name: string): PartChoice => ({ name, minVoices: 1, keepFx: false });
export type Plan = { groups: number[][]; unmatched: number[] };
export type Lineup = { plans: Plan[]; results: Record<number, PairResult>; reason?: string };

// A and B are interchangeable. Put part 1 on A, then try every subset of the rest on B.
// Balanced splits first so a simple feasibility check usually stops at a single or pair.
function assignments(count: number, units: number): number[][][] {
  const all = Array.from({ length: count }, (_, i) => i);
  const plans: number[][][] = [];
  if (units === 2) {
    for (let mask = 2; mask < 1 << count; mask += 2)
      plans.push([all.filter(i => !(mask & (1 << i))), all.filter(i => mask & (1 << i))]);
    plans.sort((a, b) => Math.abs(2 * a[0].length - count) - Math.abs(2 * b[0].length - count));
  }
  plans.push([all]);
  return plans;
}

const id = (group: number[]) => group.reduce((bits, i) => bits | (1 << i), 0);
export const patchesFor = (plan: Plan, lineup: Lineup) => plan.groups.map(group => lineup.results[id(group)]);

/** One worker per dialog. Keep boolean answers across edits, not hundreds of complete patches. */
export class Planner {
  private fits = new Map<string, boolean>();
  private solved = new Map<string, PairResult>();

  private possible(choices: PartChoice[]) {
    const key = JSON.stringify(choices);
    let fits = this.fits.get(key);
    if (fits === undefined) {
      fits = canFitGroup(choices);
      this.fits.set(key, fits);
    }
    return fits;
  }

  canAdd(parts: PartChoice[], units: number, name: string): boolean {
    if (parts.length >= maxParts) return false;
    const next = [...parts, newPart(name)];
    return assignments(next.length, units).some(groups => groups.every(group => this.possible(group.map(i => next[i]))));
  }

  arrange(parts: PartChoice[], units: number): Lineup {
    const lineup: Lineup = { plans: [], results: {} };
    const keep = new Map<string, PairResult>();
    const checked = new Map<number, PairResult | null>();
    const solve = (group: number[]) => {
      const mask = id(group);
      if (checked.has(mask)) return checked.get(mask);
      const choices = group.map(i => parts[i]);
      const key = JSON.stringify(choices);
      const result = keep.get(key) ?? this.solved.get(key) ??
        (this.fits.get(key) === false && units > 1 ? null : solveGroup(choices));
      if (result) {
        this.fits.set(key, !!result.patch);
        if (result.patch) keep.set(key, result);
        else if (units === 1) lineup.reason = result.reasons.join(' ');
      }
      checked.set(mask, result);
      return result;
    };
    function rank(plan: Plan) {
      const patches = patchesFor(plan, lineup);
      // A working sidechain first, then avoid tight fits, spread the load and preserve voices.
      return [plan.unmatched.length, patches.filter(p => !p.room).length, -patches.length,
        -patches.reduce((sum, p) => sum + p.voices.reduce<number>((n, v) => n + (v ?? 0), 0), 0),
        Math.max(...patches.map(p => p.cpu)), -Math.min(...patches.map(p => p.free))];
    }
    for (const groups of assignments(parts.length, units)) {
      if (groups.length === 1 && lineup.plans.length) break;
      if (!groups.every(group => solve(group)?.patch)) continue;
      const unmatched = groups.flatMap((group, i) => groups[1 - i]?.some(j => parts[j].sidechainOut)
        ? [] : group.filter(j => parts[j].sidechainIn));
      lineup.plans.push({ groups, unmatched });
      for (const group of groups) lineup.results[id(group)] = checked.get(id(group))!;
    }
    this.solved = keep;
    const ranks = new Map(lineup.plans.map(p => [p, rank(p)]));
    lineup.plans.sort((a, b) => {
      const x = ranks.get(a)!, y = ranks.get(b)!;
      for (let i = 0; i < x.length; i++) if (x[i] !== y[i]) return x[i] - y[i];
      return 0;
    });
    return lineup;
  }
}
