// SPDX-License-Identifier: GPL-3.0-only
// An assembly's structure (#192, docs/ledger/vocabulary.md "Structure"): what makes two assemblies the same, so that a preset made on one
// loads on every other: their module types, the cables among them, the nesting and which (module, parameter) pairs are
// card rows (with the further parameters a row sets, #357). Not values, positions, labels, names or row order. Module ids differ between copies, so the fingerprint
// never reads them: every module gets a label from its type, its card rows and its depth, refined a few rounds by the
// labels of the modules its cables join (port names included); the fingerprint hashes the sorted labels, the cables
// written in labels and the nested assemblies' member labels. Card rows are put in a canonical order the same way (by
// their module's label and parameter, ties in the definition's module order), which is the order a preset keeps its values in.
import { rowTargets, toDef, type AssemblyDef, type AssemblyInst } from './assembly';
import type { Patch } from './patch';

/** FNV-1a, 32 bits, as 8 hex digits */
export function fnv(s: string): string {
  let h = 0x811c9dc5;
  for (let i = 0; i < s.length; i++) {
    h ^= s.charCodeAt(i);
    h = Math.imul(h, 0x01000193) >>> 0;
  }
  return h.toString(16).padStart(8, '0');
}

/** rounds of label refinement: enough for any assembly's cable paths to tell its modules apart in practice */
const ROUNDS = 4;

/** each module's final label, by local id */
function labels(def: AssemblyDef): Map<number, string> {
  const depth = new Map<number, number>();
  const nested = def.assemblies ?? [];
  const parent = new Map<number, number>();
  for (const n of nested) for (const c of n.children ?? []) parent.set(c, n.id);
  const levels = (id: number): number => { let k = 1; for (let x = parent.get(id); x !== undefined; x = parent.get(x)) k++; return k; };
  for (const n of nested) for (const m of n.modules) depth.set(m, levels(n.id));
  const rows = new Map<number, string[]>();
  for (const r of def.params) for (const t of rowTargets(r)) rows.set(t.module, [...(rows.get(t.module) ?? []), t.param]);
  let lab = new Map(def.modules.map((m) => [m.id, `${m.type}|${depth.get(m.id) ?? 0}|${[...(rows.get(m.id) ?? [])].sort().join(',')}`]));
  // each module's cables, found once (not by scanning every cable for every module in every round)
  const outOf = new Map<number, AssemblyDef['cables']>();
  const inOf = new Map<number, AssemblyDef['cables']>();
  for (const c of def.cables) {
    let o = outOf.get(c.from.module);
    if (!o) outOf.set(c.from.module, (o = []));
    o.push(c);
    let i = inOf.get(c.to.module);
    if (!i) inOf.set(c.to.module, (i = []));
    i.push(c);
  }
  for (let k = 0; k < ROUNDS; k++) {
    const next = new Map<number, string>();
    for (const m of def.modules) {
      const outs = (outOf.get(m.id) ?? []).map((c) => `>${c.from.port}:${c.to.port}:${lab.get(c.to.module)}`);
      const ins = (inOf.get(m.id) ?? []).map((c) => `<${c.to.port}:${c.from.port}:${lab.get(c.from.module)}`);
      next.set(m.id, fnv([lab.get(m.id), ...outs.sort(), ...ins.sort()].join(';')));
    }
    lab = next;
  }
  return lab;
}

/** the fingerprint from the labels */
function structureFrom(def: AssemblyDef, lab: Map<number, string>): string {
  const mods = def.modules.map((m) => `${m.type}:${lab.get(m.id)}`).sort();
  const cables = def.cables.map((c) => `${lab.get(c.from.module)}.${c.from.port}>${lab.get(c.to.module)}.${c.to.port}`).sort();
  const nests = (def.assemblies ?? []).map((n) => n.modules.map((id) => lab.get(id)).sort().join(',')).sort();
  // a row that sets several parameters (#357) is all of them joined by +, so the same parameters as separate rows differ
  const rows = def.params.map((r) => rowTargets(r).map((t) => `${lab.get(t.module)}.${t.param}`).join('+')).sort();
  return fnv([mods.join(' '), cables.join(' '), nests.join(' / '), rows.join(' ')].join('#'));
}

/** the canonical row order from the labels */
function rowOrderFrom(def: AssemblyDef, lab: Map<number, string>): number[] {
  const pos = new Map(def.modules.map((m, i) => [m.id, i]));
  return def.params.map((_, i) => i).sort((i, j) => {
    const a = def.params[i], b = def.params[j];
    const la = `${lab.get(a.module)}.${a.param}`, lb = `${lab.get(b.module)}.${b.param}`;
    return la < lb ? -1 : la > lb ? 1 : (pos.get(a.module)! - pos.get(b.module)!);
  });
}

/** a definition without its FX drawers and all they hold (fx-drawer.ts), and without a send-mode drawer's send bus
 *  (fx-sends.ts: its Mixer 4s, their cables and rows): an instrument's structure is its own part's, so an instrument keeps
 *  its structure (and its presets keep loading, never setting a send) whatever its drawer holds and whichever mode it is in */
export function withoutDrawers(def: AssemblyDef): AssemblyDef {
  const nested = def.assemblies ?? [];
  if (!nested.some((n) => n.drawer)) return def;
  const byId = new Map(nested.map((n) => [n.id, n]));
  const gone = new Set<number>();
  const walk = (id: number): void => {
    if (gone.has(id)) return;
    gone.add(id);
    for (const c of byId.get(id)?.children ?? []) walk(c);
  };
  for (const n of nested) if (n.drawer) walk(n.id);
  const goneMods = new Set([...nested.filter((n) => gone.has(n.id)).flatMap((n) => n.modules), ...nested.flatMap((n) => n.drawer?.send ?? [])]);
  return {
    ...def,
    modules: def.modules.filter((m) => !goneMods.has(m.id)),
    cables: def.cables.filter((c) => !goneMods.has(c.from.module) && !goneMods.has(c.to.module)),
    params: def.params.filter((r) => !goneMods.has(r.module)),
    children: def.children?.filter((id) => !gone.has(id)),
    assemblies: nested.filter((n) => !gone.has(n.id)).map((n) => (n.children ? { ...n, children: n.children.filter((id) => !gone.has(id)) } : n)),
  };
}

/** the indices into def.params of the rows withoutDrawers keeps (all but a send bus's) */
const keptRows = (def: AssemblyDef): number[] => {
  const bus = new Set((def.assemblies ?? []).flatMap((n) => n.drawer?.send ?? []));
  return def.params.flatMap((r, i) => (bus.has(r.module) ? [] : [i]));
};

/** a definition's structure fingerprint (FX drawers left out) */
export function defStructure(def: AssemblyDef): string {
  const base = withoutDrawers(def);
  return structureFrom(base, labels(base));
}

/** an assembly's structure fingerprint, in a patch (its FX drawer left out) */
export const structureOf = (p: Patch, a: AssemblyInst): string => defStructure(toDef(p, a, true));

/** a definition's card rows in their canonical order (the order a preset keeps its values in), as indices into def.params;
 *  a send bus's rows are none of them */
export function defRowOrder(def: AssemblyDef): number[] {
  return defStructureAndOrder(def).order;
}

/** defStructure and defRowOrder together, the labels worked out once */
export function defStructureAndOrder(def: AssemblyDef): { structure: string; order: number[] } {
  const base = withoutDrawers(def);
  const lab = labels(base);
  const kept = keptRows(def);
  return { structure: structureFrom(base, lab), order: rowOrderFrom(base, lab).map((i) => kept[i]) };
}

/** an assembly's card rows in canonical order: (module id in the patch, parameter) */
export function rowOrder(p: Patch, a: AssemblyInst): { module: number; param: string }[] {
  return rowsOf(a, defRowOrder(toDef(p, a, true)));
}

const rowsOf = (a: AssemblyInst, order: number[]): { module: number; param: string }[] => order.map((i) => ({ module: a.params[i].module, param: a.params[i].param }));

/** structureOf and rowOrder together (one copy of the definition, the labels worked out once) */
export function structureAndRows(p: Patch, a: AssemblyInst): { structure: string; rows: { module: number; param: string }[] } {
  const { structure, order } = defStructureAndOrder(toDef(p, a, true));
  return { structure, rows: rowsOf(a, order) };
}

/**
 * The structure of an instrument with its FX drawer, as an instrument preset (FXD1) keys on it: FNV-1a, 32 bits, over the
 * bytes 'F' 'X' 'D' '1', the instrument's own structure (u32, little-endian), the number of effects (u8) and each effect's
 * structure in chain order (u32, little-endian), as 8 hex digits. The FM-1 works it out the same way from its devices.
 */
export function drawerPresetStructure(base: string, effects: string[]): string {
  const u32 = (hex: string): number[] => { const v = parseInt(hex, 16) >>> 0; return [v & 255, (v >>> 8) & 255, (v >>> 16) & 255, v >>> 24]; };
  const bytes = [...'FXD1'].map((c) => c.charCodeAt(0)).concat(u32(base), [effects.length & 255], ...effects.map(u32));
  return fnv(String.fromCharCode(...bytes));
}
