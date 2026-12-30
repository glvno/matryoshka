// SPDX-License-Identifier: GPL-3.0-only
import { cableScaled, cableValue, type Cable, type ModuleInst, type Patch } from './patch';
import type { CompileGroup, Shown } from './device-compile';

type Graph = Pick<Patch, 'modules' | 'cables'>;

/** A feedback edge can move by a block when a module on the loop goes away. */
export function loops(p: Graph, from: number): boolean {
  const seen = new Set<number>(), next = [from];
  while (next.length) {
    const at = next.pop()!;
    for (const c of p.cables) if (c.from.module === at) {
      if (c.to.module === from) return true;
      if (!seen.has(c.to.module)) { seen.add(c.to.module); next.push(c.to.module); }
    }
  }
  return false;
}

/** A marked Scale is only a hint. Recheck the edited graph, including locks and
 * promoted rows, before omitting anything. Don't move a gain across a sum of
 * voices, a stereo split, another gain (two Q16 truncations), or a feedback edge.
 * A unity sum can fan out: the FM-1 sums whole numbers, in the original order. */
export function scaleFolds(p: Patch, groups: CompileGroup[], shown: Shown, eligible: (m: ModuleInst) => boolean): Set<number> {
  const gone = new Set<number>();
  const edge = (from: Cable['from'], to: Cable['to']) => `${from.module}:${from.port}>${to.module}:${to.port}`;
  const connected = new Set(p.cables.map(c => edge(c.from, c.to)));
  const group = (id: number) => groups.find(g => g.modules.has(id));
  for (const m of p.modules) {
    if (m.type !== 'scale' || !eligible(m) || m.bypass || m.stereo || m.paramsB || m.inputMap || m.range
      || p.midiLearn?.some(b => b.module === m.id) || shown.held.has(m.id) || shown.sets.has(m.id)) continue;
    const ins = p.cables.filter(c => c.to.module === m.id), outs = p.cables.filter(c => c.from.module === m.id);
    const g = group(m.id);
    if (!ins.length || !outs.length || (ins.length > 1 && (m.params.gain !== 1 || m.params.offset !== 0))) continue;
    if (ins.some(c => c.to.port !== 'in' || c.side || cableScaled(c) || gone.has(c.from.module) || (group(c.from.module) && group(c.from.module) !== g))
      || outs.some(c => c.side || cableScaled(c) || gone.has(c.to.module) || (g && group(c.to.module) !== g))) continue;
    if (p.modules.some(x => x.stereo && (ins.some(c => c.from.module === x.id) || outs.some(c => c.to.module === x.id)))) continue;
    if (loops(p, m.id) || outs.some(o => ins.some(i => connected.has(edge(i.from, o.to))))) continue;
    for (const o of outs) for (const i of ins) connected.add(edge(i.from, o.to));
    gone.add(m.id);
  }
  return gone;
}

/** Replace each outgoing cable in place, preserving all other inputs' order. */
export function projectScales<T extends Graph>(p: T, gone: Set<number>): T {
  if (!gone.size) return p;
  const replacement = new Map<number, Cable[]>();
  for (const m of p.modules) if (gone.has(m.id)) {
    const gain = cableValue(m.params.gain), offset = cableValue(m.params.offset);
    replacement.set(m.id, p.cables.filter(c => c.to.module === m.id).map(c => ({ ...c,
      ...(gain !== 1 ? { gain } : {}), ...(offset ? { offset } : {}) })));
  }
  return { ...p, modules: p.modules.filter(m => !gone.has(m.id)), cables: p.cables.flatMap(c => {
    if (gone.has(c.to.module)) return [];
    return replacement.get(c.from.module)?.map(input => ({ ...input, to: c.to })) ?? [c];
  }) };
}
