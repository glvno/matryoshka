// SPDX-License-Identifier: GPL-3.0-only
// A patch whose FX drawer a preset load rebuilt back to the chain it had (D-1236: an effect the rebuild adds comes in from
// its definition, with new module and assembly ids) is still the patch it was opened as, when it plays and responds the
// same. Save (patch-save.ts planSave), a candidate's Save… (candidate-save.ts) and Add to palette (palette.ts) compare
// patches by their ids (preset-fit.ts patchStructure), so they first take the sound with each drawer's effects renumbered
// to the patch they compare it with, effect for effect in chain order where the structures agree (alignDrawers), every
// reference to those modules and assemblies with them: the owner's factory Compressor (then named Duck), picked back after a preset without it, had Save
// make a new patch (D-1699).
import { assemblyById, descendants, effectsOf, type AssemblyInst, type PortRef } from './assembly';
import type { Endpoint, Patch } from './patch';
import { encodePatch } from './patchbin';
import { structureOf } from './structure';

/** ids old -> new; an id it does not hold stays */
type IdMap = ReadonlyMap<number, number>;

/** every id `pairs` moves to completed into a permutation of `ids` (the ids in use): an id in use that is a target of
 *  another takes a fresh one past every id of either patch, so no two things share an id */
function permutation(pairs: Map<number, number>, ids: readonly number[], top: number): Map<number, number> {
  const out = new Map(pairs), targets = new Set(pairs.values());
  let next = top;
  for (const id of ids) if (!pairs.has(id) && targets.has(id)) out.set(id, ++next);
  return out;
}

/** Fresh ids for what comes into a patch, only where one is in use. They start above both sets, so a later id cannot
 *  capture a reference */
export function collisions(current: readonly { id: number }[], incoming: readonly { id: number }[]): Map<number, number> {
  const taken = new Set(current.map(m => m.id));
  let next = Math.max(0, ...taken, ...incoming.map(m => m.id));
  const map = new Map<number, number>();
  for (const { id } of incoming) if (taken.has(id)) map.set(id, ++next);
  return map;
}

/** `p` (a copy, changed in place) with module ids through `mods` and assembly ids through `asms`: the modules and
 *  assemblies themselves and everything that refers to them (cables, the assemblies' members, children, ports, rows,
 *  headings, kept switches, chain helpers, drawer taps and send buses, MIDI learn, P-locks, the panel's Toggle targets and Page lists,
 *  the canvas's cable anchors) */
export function renumber(p: Patch, mods: IdMap, asms: IdMap): void {
  const m = (id: number): number => mods.get(id) ?? id, a = (id: number): number => asms.get(id) ?? id;
  const end = (e: Endpoint): void => { e.module = m(e.module); };
  const port = (r: PortRef): void => { end(r); r.also?.forEach(end); };
  const row = (r: { module: number; also?: { module: number }[] }): void => { r.module = m(r.module); r.also?.forEach((t) => { t.module = m(t.module); }); };
  const device = (key: string): string => {
    const id = Number(key.slice(1));
    return key[0] === 'm' ? `m${m(id)}` : key[0] === 'a' ? `a${a(id)}` : key;
  };
  for (const x of p.modules) {
    x.id = m(x.id);
    x.locks?.forEach(row);
    for (const l of x.parkedMusic?.locks ?? []) if (l.owner !== undefined) l.owner = m(l.owner);
    for (const pat of x.patterns ?? []) pat?.locks?.forEach(row);
    const panel = x.panel;
    if (panel?.targets) for (const t of Object.values(panel.targets)) {
      if ('module' in t) {
        t.module = m(t.module);
        if (t.also) t.also = t.also.map(m);
      } else t.asm = a(t.asm);
    }
    if (panel?.pages) for (const list of Object.values(panel.pages)) for (const pg of list) pg.device = device(pg.device);
  }
  for (const c of p.cables) { end(c.from); end(c.to); }
  for (const s of p.assemblies ?? []) {
    s.id = a(s.id);
    s.modules = s.modules.map(m);
    if (s.children) s.children = s.children.map(a);
    if (s.cards) s.cards = s.cards.map(a);
    s.inputs.forEach(port);
    s.outputs.forEach(port);
    s.params.forEach(row);
    s.heads?.forEach(row);
    if (s.kept) s.kept = s.kept.map(m);
    if (s.chain?.helpers) s.chain.helpers = s.chain.helpers.map(m);
    s.drawer?.taps?.forEach(end);
    if (s.drawer?.send) s.drawer.send = s.drawer.send.map(m);
  }
  p.midiLearn?.forEach(row);
  if (p.slackFrom) end(p.slackFrom);
  if (p.zoomFrom) end(p.zoomFrom);
}

/** `list` in the order of the ids of `order` (those `order` has not got after them, as they were) */
const ordered = <T extends { id: number }>(list: readonly T[], order: readonly { id: number }[]): T[] => {
  const at = new Map(order.map((x, i) => [x.id, i]));
  return list.map((x, i) => ({ x, k: at.get(x.id) ?? order.length + i })).sort((u, v) => u.k - v.k).map((u) => u.x);
};

/** an effect and the assemblies inside it, parents first, with its modules in that order (toDef's order) */
const tree = (p: Patch, e: AssemblyInst): { asms: AssemblyInst[]; mods: number[] } => {
  const asms = [e, ...descendants(p, e)];
  return { asms, mods: asms.flatMap((x) => x.modules) };
};

/**
 * `sound` as `base` numbers its FX drawers' effects: for each drawer both have (by id) holding effects of the same
 * structures in the same chain order, each effect of `sound`, its nested assemblies and its modules take the ids of
 * `base`'s at that place (modules matched in definition order, of the same types), every reference with them
 * (renumber), and the modules and assemblies are listed in `base`'s order. Renumbering must leave the binary the FM-1
 * plays byte for byte as it was (patchbin.ts encodePatch: every reference it carries went along); the copy, or `sound`
 * itself when there is nothing to renumber or that check fails. What it does not touch still differs: a mapping, a lock
 * or a cable on another module, another setting, another chain.
 */
export function alignDrawers(sound: Patch, base: Patch): Patch {
  const mods = new Map<number, number>(), asms = new Map<number, number>();
  for (const d of sound.assemblies ?? []) {
    const bd = d?.drawer ? assemblyById(base, d.id) : undefined;
    if (!bd?.drawer) continue;
    const mine = effectsOf(sound, d), theirs = effectsOf(base, bd);
    if (mine.length !== theirs.length || mine.some((e, i) => structureOf(sound, e) !== structureOf(base, theirs[i]))) continue;
    for (let i = 0; i < mine.length; i++) {
      const s = tree(sound, mine[i]), b = tree(base, theirs[i]);
      const type = (p: Patch, id: number): string | undefined => p.modules.find((x) => x.id === id)?.type;
      if (s.asms.length !== b.asms.length || s.mods.length !== b.mods.length || s.mods.some((id, k) => type(sound, id) !== type(base, b.mods[k]))) return sound;
      s.asms.forEach((x, k) => { if (x.id !== b.asms[k].id) asms.set(x.id, b.asms[k].id); });
      s.mods.forEach((id, k) => { if (id !== b.mods[k]) mods.set(id, b.mods[k]); });
    }
  }
  if (!mods.size && !asms.size) return sound;
  const out = structuredClone(sound);
  const modIds = out.modules.map((x) => x.id), asmIds = (out.assemblies ?? []).map((x) => x.id);
  const top = Math.max(0, ...modIds, ...asmIds, ...base.modules.map((x) => x.id), ...(base.assemblies ?? []).map((x) => x.id));
  renumber(out, permutation(mods, modIds, top), permutation(asms, asmIds, top));
  let same: boolean;
  try {
    const was = encodePatch(sound, true), now = encodePatch(out, true);
    same = was.length === now.length && was.every((v, i) => v === now[i]);
  } catch {
    same = false;
  }
  if (!same) return sound;
  out.modules = ordered(out.modules, base.modules);
  if (out.assemblies) out.assemblies = ordered(out.assemblies, base.assemblies ?? []);
  return out;
}
