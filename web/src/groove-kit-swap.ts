// SPDX-License-Identifier: GPL-3.0-only
import { deviceModules, type AssemblyInst } from './assembly';
import { kitDefinition } from './groove-pair';
import { keyFeed } from './key-routing';
import type { ModuleInst, Patch } from './patch';
import { withoutDrawers } from './structure';
import { noteWords, type Pattern } from './track';

// Only wired rows. A second trigger is a different lane, even on the same drum.
// The Verona hats are not assumed to sound like an 808/909 open hat.
const common = { kick: 53, snare: 55, clap: 57, closed: 59, open: 60, accent: 72 };
const gm = { kick: 36, snare: 38, clap: 39, closed: 42, open: 46 };
const verona = { kick: 53, drum1: 55, drum2: 57, snare: 60, hat1: 62, clap: 65, closed: 67 };
type Layout = { code: string; keys: Record<string, number> };
const kits: Record<string, Layout> = {
  '808 Kit': { code: '808', keys: { ...common, low: 62, rim: 64, cowbell: 65, mid: 67, high: 69, cymbal: 71 } },
  '808 Core': { code: 'C808', keys: { ...common, cowbell: 65 } },
  '909 Kit': { code: '909', keys: { ...common, low: 62, rim: 64, high: 65, mid: 67, crash: 69, ride: 71,
    kick2: 54, snare2: 56, low2: 63, mid2: 68, high2: 66 } },
  '909 Core': { code: 'C909', keys: { ...common, rim: 64 } },
  'Verona Drum 1': { code: 'VER', keys: { ...verona, multi: 59, hat2: 64, closed2: 69 } },
  'Verona Core': { code: 'CVER', keys: verona },
  'Light Kit': { code: 'LITE', keys: gm },
  'Drum Kit': { code: 'DRUM', keys: { ...gm, low: 45, rim: 37, cowbell: 56 } },
  'Spokes 6': { code: 'SPK', keys: { kick: 53, snare: 55, metal: 57, perc: 59 } },
  Scrounge: { code: 'SCR', keys: { kick: 53, voice2: 55, voice3: 57, voice4: 59, voice5: 60, modX: 62, modY: 64 } },
  'Meridian 8': { code: 'MER', keys: { dot: 53, dual: 55, sys: 57, plast: 59, cympath: 60, cyrinx: 62, larynx: 64, bacid: 65 } },
  'Perun 4': { code: 'PER', keys: { perun1: 53, perun2: 55, perun3: 57, perun4: 59 } },
};

// A drum track keeps its first kit's keyboard. Additional sounds have stable keys above
// the stock layouts. Never infer the old layout from overlapping pitches (808 cowbell
// and 909 high tom are both 65). The card name shows both, e.g. LITE@909, and the
// ordinary FM-1 device record saves it. Leave room for a duplicate's " 2" suffix.
const extra: Record<string, number> = {
  snare: 73, clap: 74, closed: 75, open: 76, accent: 77, low: 78, rim: 79, cowbell: 80, mid: 81, high: 82,
  cymbal: 83, crash: 84, ride: 85, kick2: 86, snare2: 87, low2: 88, mid2: 89, high2: 90,
  drum1: 91, drum2: 92, hat1: 93, multi: 94, hat2: 95, closed2: 96, metal: 97, perc: 98,
  voice2: 99, voice3: 100, voice4: 101, voice5: 102, modX: 103, modY: 104,
};
const layouts = Object.values(kits);
const custom = 'This kit needs its original Drum map wiring and sound switches.';
const layoutError = 'The kit name and Drum map do not identify the original keys.';

type Row = { module: number; param: string; lane: string };
export type KitRoute = { layout: Layout; origin: Layout; rows: Row[]; scale: boolean; shuffle: boolean };

/** Use the builder's module order within the card, not patch ids, labels or canvas order.
 * Verify the internal graph before reading a row or selector in that order. */
export function kitRoute(p: Patch, card: AssemblyInst, steps: ModuleInst, members: Set<number>, name?: string): KitRoute | string {
  if (!name || !kits[name]) return custom;
  const layout = kits[name], stock = kitDefinition(name, card.label);
  if (!stock) return layoutError;
  const label = card.label.replace(/ \d+$/, '');
  const origin = label.includes('@') ? layouts.find(l => label === `${layout.code}@${l.code}`) : layout;
  if (!origin || origin === layout && label.includes('@')) return layoutError;
  const def = withoutDrawers(stock), ids = deviceModules(p, card);
  if (ids.length !== def.modules.length) return custom;
  const live = new Map(p.modules.map(m => [m.id, m]));
  // Shipped assembly definitions can interleave child modules with their parent.
  const children = def.assemblies?.flatMap(a => a.modules) ?? [];
  const claimed = new Set(children);
  const order = def.modules.filter(m => !claimed.has(m.id)).map(m => m.id).concat(children);
  const local = new Map(ids.map((id, i) => [id, order[i]]));
  const actual = new Map(order.map((id, i) => [id, live.get(ids[i])!]));
  const wire = (a: number, x: string, b: number, y: string) => `${a}.${x}>${b}.${y}`;
  const expected = new Set(def.cables.map(c => wire(c.from.module, c.from.port, c.to.module, c.to.port)));
  for (const { from, to } of p.cables) {
    const a = local.get(from.module), b = local.get(to.module);
    if (a !== undefined && b !== undefined && !expected.delete(wire(a, from.port, b, to.port))) return custom;
    if (to.module === steps.id && to.port !== 'keys' && a === undefined) return custom;
  }
  if (expected.size) return custom;
  const scale = card.modules.includes(steps.id), shuffle = name === '909 Kit' || name === '909 Core';
  const lanes = new Map(Object.entries(layout.keys).map(([lane, key]) => [key, lane]));
  const rows: Row[] = [];
  for (const base of def.modules) {
    const m = actual.get(base.id)!;
    if (m.type !== base.type || m.type === 'steps' && m !== steps) return custom;
    if (m.type === 'select' && (scale || name === 'Verona Drum 1') &&
      (m.params.pos !== base.params.pos || m.bypass)) return custom;
    if (m.type !== 'drummap') continue;
    if (keyFeed(p, m) !== steps) return 'The Steps track must play the Drum maps directly, without an Arp.';
    if (m.params.repeat || m.bypass) return custom;
    for (let r = 1; r <= 8; r++) {
      if (m.params[`off${r}`]) return 'This kit has row timing offsets that a swap cannot keep.';
      if (!def.cables.some(c => c.from.module === base.id && c.from.port === `g${r}`)) continue;
      const param = `n${r}`, lane = lanes.get(base.params[param]);
      if (!lane) return custom;
      if (m.params[param] !== (origin.keys[lane] ?? extra[lane])) return layoutError;
      rows.push({ module: m.id, param, lane });
    }
  }
  if (rows.length !== lanes.size) return custom;
  // Deleting a module deletes locks on it, including locks from another track.
  for (const m of p.modules) {
    if (members.has(m.id) && m.paramsB) return 'A morph can change this kit’s sounds or keys.';
    if (m.type === 'steps' && [m, ...m.patterns ?? []].some(pattern =>
      pattern?.locks?.some(l => l.module !== steps.id && members.has(l.module)))) return 'This kit has parameter locks that a swap cannot keep.';
  }
  return { layout, origin, rows, scale, shuffle };
}

/** A hit written on a new row may return from the editor's saved kit only if the
 * same pattern really played those notes on that row. Never restore old notes. */
function savedLane(now: ModuleInst, saved: ModuleInst, key: number): boolean {
  const words = (p?: Pattern | null) => noteWords(p?.notes?.filter(n => n.note === key));
  function same(a?: Pattern | null, b?: Pattern | null) {
    const x = words(a), y = words(b);
    return x.length === y.length && x.every((word, i) => word === y[i]);
  }
  if (!same(now, saved)) return false;
  for (let i = 0; i < Math.max(now.patterns?.length ?? 0, saved.patterns?.length ?? 0); i++)
    if (!same(now.patterns?.[i], saved.patterns?.[i])) return false;
  return true;
}

/** Retune the target maps, never the notes. Even an unconnected key in pattern 64
 * must not accidentally start a drum. A key needs proof from the original
 * layout, a currently wired row or the saved kit that played it. */
export function retuneKit(steps: ModuleInst, from: KitRoute, to: KitRoute, incoming: Patch, card: AssemblyInst, saved?: ModuleInst): string | number {
  const { origin } = from;
  if (saved && to.origin !== origin) return layoutError;
  // The embedded SCALE / PRE-SCALE and SHUFFLE macros override Steps' base
  // rate and swing. A pattern's own overrides are independent of these.
  if (from.scale !== to.scale && steps.params.rate !== 4 ||
    from.shuffle !== to.shuffle && (steps.params.swing !== 50 || steps.swingNote === 8))
    return 'The new kit’s timing controls would change the track’s rate or swing.';
  const notes = new Set<number>();
  for (const p of [steps, ...steps.patterns ?? []]) for (const n of p?.notes ?? []) notes.add(n.note);
  const live = new Set(from.rows.map(({ lane }) => lane));
  let plays = false;
  for (const { module, param, lane } of to.rows) {
    const key = origin.keys[lane] ?? extra[lane];
    if (key === undefined) return 'These kits have no confirmed matching sounds.';
    if (!(lane in origin.keys) && !live.has(lane) && notes.has(key) && !(saved && savedLane(steps, saved, key)))
      return `Note ${key} is already in a pattern. It’s unclear which drum should play it.`;
    live.delete(lane);
    incoming.modules.find(m => m.id === module)!.params[param] = key;
    if (notes.has(key) && lane !== 'accent' && lane !== 'modX' && lane !== 'modY') plays = true;
  }
  if (notes.size && !plays) return 'No matching drum would play this beat.';
  if (origin !== to.layout) card.label = `${to.layout.code}@${origin.code}`;
  let parked = 0;
  for (const lane of live) if (notes.has(origin.keys[lane] ?? extra[lane])) parked++;
  return parked;
}
