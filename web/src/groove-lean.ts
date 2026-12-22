// SPDX-License-Identifier: GPL-3.0-only
// A groovebox of whole instruments can pass the FM-1's module limit. Many of their modules are Scales with no knob: the
// same work as a cable's own gain and offset (Cable.gain). This folds those into their cables, with the same output.
import { assembliesOf } from './assembly';
import { cableScaled, cableValue, validatePatch, type Patch } from './patch';
import { DEFS } from './modules';
import { deviceView } from './poly';

/** Can module `from` be reached again through the cables out of it (a feedback loop: a block's delay sits on one of its
 * cables, and taking a module out could move it to another)? */
function loops(p: Patch, from: number): boolean {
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

/** The modules something besides a cable names: a card's row or jack, a button, a lock, a learned control. */
function named(p: Patch): Set<number> {
  const out = new Set<number>();
  const walk = (x: unknown): void => {
    if (Array.isArray(x)) x.forEach(walk);
    else if (x && typeof x === 'object') for (const [k, v] of Object.entries(x)) {
      if (k === 'module' && typeof v === 'number') out.add(v);
      else walk(v);
    }
  };
  walk({ ...p, cables: [] });
  return out;
}

/** Fold every Scale that only passes one signal on, scaled, into its cables; returns how many went. Left alone: one with
 * a row, a jack, a side input or a bypass; one that runs once and feeds voices (each voice would do its work again); one
 * in a feedback loop; and one whose sum or gain a single cable cannot hold to the last bit. */
export function foldScales(p: Patch): number {
  const busy = named(p), { groups } = deviceView(p, true);
  const group = (id: number): number => groups.findIndex(g => g.modules.has(id));
  let gone = 0;
  for (const m of [...p.modules]) {
    if (m.type !== 'scale' || m.bypass || m.paramsB || busy.has(m.id)) continue;
    const gain = m.params.gain ?? 1, offset = m.params.offset ?? 0;
    const ins = p.cables.filter(c => c.to.module === m.id), outs = p.cables.filter(c => c.from.module === m.id);
    if (outs.length !== 1 || !ins.length || cableValue(gain) !== gain || cableValue(offset) !== offset) continue;
    const [out] = outs;
    if (ins.some(c => c.to.port !== 'in' || c.side) || out.side || cableScaled(out) || group(out.to.module) !== group(m.id)) continue;
    if (gain !== 1 && (ins.length > 1 || cableScaled(ins[0]))) continue;
    if (loops(p, m.id)) continue;
    if (ins.some(c => p.cables.some(x => x !== c && x.from.module === c.from.module && x.from.port === c.from.port
      && x.to.module === out.to.module && x.to.port === out.to.port))) continue;   // (one cable between two jacks)
    const at = p.cables.indexOf(out);
    p.cables.splice(at, 1, ...ins.map((c, i) => {
      const g = (c.gain ?? 1) * gain, o = (c.offset ?? 0) + (i ? 0 : offset);
      return { from: c.from, to: out.to, ...(g !== 1 ? { gain: g } : {}), ...(o ? { offset: o } : {}) };
    }));
    p.cables = p.cables.filter(c => c.to.module !== m.id);
    p.modules = p.modules.filter(x => x !== m);
    for (const a of assembliesOf(p)) a.modules = a.modules.filter(id => id !== m.id);
    gone++;
  }
  if (gone) validatePatch(p, DEFS);
  return gone;
}
