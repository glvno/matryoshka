// SPDX-License-Identifier: GPL-3.0-only
// Modules that rest while nobody can hear them (engine.c rest_build, unheard: the same rule). A VCA whose cv is 0 for a
// whole block puts out silence whatever its input is, so the oscillators, filters and mixers that only feed that input
// need not run: they keep the state they have until it opens. Their VCA's cv is worked out before them, in the order here.
import type { FeedModel } from './feeds';

/** The types that can rest: they make or shape a signal and hold no time a listener could miss. An oscillator's phases
 * turn on all the same (engine.c osc_coast; here it just runs): else, after a load, the copies of a stacked one would all
 * stand at their start and its first hits come out in phase, too loud. So nothing that feeds an oscillator rests. Not here:
 * the other sound sources with a phase, an envelope, an LFO, a glide or a random source, which run on unheard, and a type
 * with a line of samples, whose old sound would come back */
const REST_TYPES: ReadonlySet<string> = new Set(['osc', 'noise', 'filter', 'ladder', 'vowel', 'shape', 'crush',
  'eq', 'mixer', 'xfade', 'select', 'scale', 'math', 'logic', 'comp', 'range', 'ratio', 'pan', 'vca']);
/** What can hold a VCA shut: an envelope, while it is finished (both engines finish it on the same sample; its last steps
 * fade out a little apart), and what puts out whole gates */
const ENVELOPES: ReadonlySet<string> = new Set(['adsr', 'env', 'env8', 'rateenv']);
const GATES: ReadonlySet<string> = new Set(['fm1', 'part', 'steps', 'drummap', 'pulse']);

export interface RestOrder {
  /** the module indices in the order they run */
  order: number[];
  /** closer[m]: the VCA that module m rests with (-1: none), and closedBy[m] the module whose signal is that VCA's cv */
  closer: number[];
  closedBy: number[];
  /** root[v]: what shuts VCA v: the envelope or gate source behind its cv, -1 for a module that is no closer */
  root: number[];
}

/** Each module after its sources (patch.ts processingOrder), and one that rests after what opens its VCA; `rests` false: as
 * firmware before D-1143 ran them, nothing resting */
export function restOrder(x: FeedModel, rests = true): RestOrder {
  const n = x.type.length, into: number[][] = x.type.map(() => []), out: number[][] = x.type.map(() => []);
  x.cables.forEach((c, k) => { into[c.to].push(k); out[c.from].push(k); });
  const closer = new Array<number>(n).fill(-1), closedBy = new Array<number>(n).fill(-1), root = new Array<number>(n).fill(-1);
  const walk = (): number[] => {
    const seen = new Set<number>(), order: number[] = [];
    const visit = (m: number): void => {
      seen.add(m);
      // (a cable into a Part orders nothing: engine.c visit, patch.ts processingOrder)
      if (x.type[m] !== 'part') for (const k of into[m]) if (!seen.has(x.cables[k].from)) visit(x.cables[k].from);
      if (closedBy[m] >= 0 && !seen.has(closedBy[m])) visit(closedBy[m]);
      order.push(m);
    };
    for (let m = 0; m < n; m++) if (!seen.has(m)) visit(m);
    return order;
  };
  const places = (order: number[]): number[] => { const pos: number[] = []; order.forEach((m, k) => { pos[m] = k; }); return pos; };
  const first = walk(), pos = places(first);
  // the module that input `input` of v hears, when one plain cable brings it: one of v's own group, or one that runs once
  const only = (v: number, input: string): number => {
    const q = into[v].filter((k) => x.cables[k].input === input);
    if (q.length !== 1 || (x.group[v] < 0 && x.copies[v] > 1)) return -1;
    const c = x.cables[q[0]], f = c.from;
    return !c.scaled && !c.side && (x.group[f] < 0 ? x.copies[f] === 1 : x.group[f] === x.group[v]) ? f : -1;
  };
  // the envelope or gate source behind VCA v's cv: itself, or through VCAs and Scales (an envelope times a velocity)
  const rootOf = (v: number): number => {
    let f = only(v, 'cv');
    for (let d = 0; d < 8 && f >= 0; d++) {
      if (ENVELOPES.has(x.type[f]) || GATES.has(x.type[f])) return f;
      f = x.type[f] === 'vca' || x.type[f] === 'scale' ? only(f, 'in') : -1;
    }
    return -1;
  };
  const cvOf = (v: number): number => (x.type[v] === 'vca' && rootOf(v) >= 0 ? only(v, 'cv') : -1);
  for (let k = n - 1; k >= 0; k--) {   // (from the last module back: every reader is settled before its source)
    const m = first[k];
    if (!REST_TYPES.has(x.type[m]) || !out[m].length) continue;
    let by = -1;
    const all = out[m].every((q) => {
      const { to, input } = x.cables[q];
      const v = pos[to] <= k || x.group[to] !== x.group[m] || x.type[to] === 'osc' ? -1 : x.type[to] === 'vca' && input === 'in' && cvOf(to) >= 0 ? to : closer[to];
      if (v < 0 || (by >= 0 && v !== by)) return false;
      by = v;
      return true;
    });
    if (all) [closer[m], closedBy[m], root[by]] = [by, cvOf(by), rootOf(by)];
  }
  if (!rests) return { order: first, closer: closer.fill(-1), closedBy: closedBy.fill(-1), root };
  if (!closer.some((v) => v >= 0)) return { order: first, closer, closedBy, root };
  for (;;) {
    const order = walk(), at = places(order);
    // a cable that read the block before must still do so, and the other way round: else nothing rests in this patch; nor
    // does a module that makes its own VCA's cv. Ordered again without those
    const moved = x.cables.some((c) => (pos[c.from] < pos[c.to]) !== (at[c.from] < at[c.to]));
    const off = closer.flatMap((v, m) => (v >= 0 && (moved || at[closedBy[m]] >= at[m]) ? [m] : []));
    if (!off.length) return { order, closer, closedBy, root };
    for (const m of off) closer[m] = closedBy[m] = -1;
  }
}
