// SPDX-License-Identifier: GPL-3.0-only
// A swap replaces a card, not a sequencer. Follow keys (including Arp and Harmony), not names or canvas order.
import {
  allModules, assembliesOf, assemblyOf, deleteAssembly, descendants, findRef, parentOf, uniqueLabel, type AssemblyInst,
} from './assembly';
import { renumber } from './drawer-align';
import { drawerOutput } from './fx-drawer';
import { kitRoute, retuneKit, type KitRoute } from './groove-kit-swap';
import { partControl, partName, stockPart } from './groove-pair';
import { SENDS_HEAD, taps, type Tap } from './groove-sends';
import { keyReach } from './key-routing';
import { cableScaled, removeModule, sameEnd, SIDE_KEYS, trackLabel, type Cable, type ModuleInst, type Patch } from './patch';
import { captureSeeds } from './poly';
import { fixLocks, type Pattern } from './track';

type Track = { track: number; card: number; name: string; canonical?: string; drums?: boolean; refusal?: string };
type Send = { bus: AssemblyInst; module: number; port: string };
type Route = {
  card: AssemblyInst; members: Set<number>; matrices: Set<number>; player: ModuleInst;
  main: ModuleInst; out: ModuleInst; sends: Send[]; kit?: KitRoute;
};
const kit = 'Choose a drum kit for a drum track, or a bass or poly instrument for a melodic track.';
const custom = 'This instrument has custom routing that a swap cannot keep.';
const ambiguous = 'The track needs to play one instrument card.';

function root(p: Patch, id: number): AssemblyInst | undefined {
  let card = assemblyOf(p, id);
  while (card) {
    const parent = parentOf(p, card.id);
    if (!parent) break;
    card = parent;
  }
  return card;
}

/** Only the builder's send inputs, not arbitrary Mixer 4 cables. All taps must still be present at their original gain. */
function sendBus(p: Patch, c: Cable): AssemblyInst | undefined {
  const { module, port } = c.to, bus = assemblyOf(p, module);
  if (!bus?.chain?.helpers?.includes(module) || bus.params[0]?.head !== SENDS_HEAD || !findRef(bus, 'in', module, port)) return;
  if (/^in[1-4]$/.test(port) && bus.params.some(r => r.module === module && r.param === `l${port.slice(2)}`)) return bus;
}

function boundary(p: Patch, card: AssemblyInst, player: ModuleInst, members: Set<number>, canonical?: string, drums?: KitRoute): Route | string {
  const main = p.modules.find(m => m.type === 'fm1'), out = p.modules.find(m => m.type === 'output');
  if (!main || !out) return custom;
  // Briefcase's patch bay sits outside the card. Never take a matrix shared with another instrument.
  const matrices = new Set<number>();
  if (canonical === 'Briefcase 3') {
    for (const m of p.modules) if (m.type === 'matrix' && !assemblyOf(p, m.id) && p.cables.some(c =>
      c.from.module === m.id && members.has(c.to.module) || c.to.module === m.id && members.has(c.from.module))) matrices.add(m.id);
    if (matrices.size !== 16) return custom;
    for (const id of matrices) members.add(id);
  }
  const devices = new Set([card, ...descendants(p, card)].map(a => `a${a.id}`));
  for (const id of members) devices.add(`m${id}`);
  if (SIDE_KEYS.some(k => p[k] && members.has(p[k].module)) || p.midiLearn?.some(b => members.has(b.module)) ||
    Object.values(main.panel?.targets ?? {}).some(t => 'asm' in t ? devices.has(`a${t.asm}`) : members.has(t.module) || t.also?.some(id => members.has(id))) ||
    Object.values(main.panel?.pages ?? {}).some(list => list.some(pg => devices.has(pg.device)))) return custom;

  const sends: Send[] = [];
  let sources: Tap[] | undefined;
  const outputs = [drawerOutput(p, card.id, 0), drawerOutput(p, card.id, 1)];
  let left = false, right = false;
  for (const c of p.cables) {
    const { from, to } = c;
    if (members.has(from.module) === members.has(to.module)) continue;
    if (from.module === player.id && from.port === 'keys' && to.port === 'keys') continue;
    if (drums && to.module === player.id && (to.port === 'p1' || to.port === 'p2')) continue;
    if (from.module === main.id && from.port !== 'keys' && !cableScaled(c) && partControl(canonical, members, c, true)) continue;
    if (to.module === out.id && (to.port === 'l' || to.port === 'r') && !cableScaled(c)) {
      const channel = outputs[to.port === 'l' ? 0 : 1];
      if (channel.length ? !channel.some(e => sameEnd(e, from)) : !findRef(card, 'out', from.module, from.port)) return custom;
      if (to.port === 'l') left = true;
      else right = true;
      continue;
    }
    if (to.module === player.id && player.type === 'arp' && to.port === 'clk' && partControl(canonical, members, c, false)) continue;
    const bus = sendBus(p, c);
    if (!bus) return custom;
    if (sends.some(s => sameEnd(s, to))) continue;
    const cables = p.cables.filter(x => sameEnd(x.to, to));
    sources ??= taps(p, card, out);
    if (cables.length !== sources.length || !sources.every(t => cables.some(x => sameEnd(t.from, x.from) &&
      !x.side && !x.offset && (x.gain ?? 1) === t.gain))) return custom;
    sends.push({ bus, ...to });
  }
  if (!left || !right) return custom;
  return { card, members, matrices, player, main, out, sends, kit: drums };
}

function inspect(p: Patch, steps: ModuleInst): { info: Track; route?: Route } {
  const track = steps.id, reach = keyReach(p, track);
  const players = p.modules.filter(m => reach.has(m.id));
  const cards = new Set(players.filter(m => m.type === 'alloc' || m.type === 'drummap' || m === steps && assemblyOf(p, track))
    .map(m => root(p, m.id)));
  const card = cards.size === 1 ? [...cards][0] : undefined;
  const info: Track = { track, card: card?.id ?? -1, name: card?.label ?? trackLabel(p, track) };
  const refuse = (refusal: string) => ({ info: { ...info, refusal } });
  if (!card && players.some(m => m.type === 'drummap')) return refuse(kit);
  if (!card || card.chain || card.drawer) return refuse(ambiguous);
  info.canonical = partName(card);
  const members = new Set(allModules(p, card));
  let drums: KitRoute | undefined;
  if (p.modules.some(m => members.has(m.id) && (m.type === 'drummap' || m.type === 'steps'))) {
    info.drums = true;
    const result = kitRoute(p, card, steps, members, info.canonical);
    if (typeof result === 'string') return refuse(result);
    drums = result;
    // The track is never deleted, even when its grid belongs to the kit's card.
    members.delete(track);
  }
  if (p.modules.some(m => members.has(m.id) && (m.type === 'fm1' || m.type === 'output'))) return refuse(custom);
  const inputs = p.cables.filter(c => c.to.port === 'keys' && members.has(c.to.module) && !members.has(c.from.module));
  const player = players.find(m => m.id === inputs[0]?.from.module);
  if (!player || inputs.some(c => c.from.module !== player.id)) return refuse(ambiguous);
  const result = boundary(p, card, player, members, info.canonical, drums);
  return typeof result === 'string' ? refuse(result) : { info, route: result };
}

export function swapTracks(p: Patch): Track[] {
  return p.modules.filter(m => m.type === 'steps').map(m => inspect(p, m).info);
}

/** Keep snapshot ids wherever available. Move collisions above both sets so a later id cannot capture a reference. */
function collisions(current: { id: number }[], incoming: { id: number }[]): Map<number, number> {
  const taken = new Set(current.map(m => m.id));
  let next = Math.max(0, ...taken, ...incoming.map(m => m.id));
  const map = new Map<number, number>();
  for (const { id } of incoming) if (taken.has(id)) map.set(id, ++next);
  return map;
}

function restoreLocks(p: Patch, snapshot: Patch, members: Set<number>, ids: Map<number, number>): boolean {
  function merge(now: Pattern, old: Pattern): boolean {
    const back = old.locks?.filter(l => members.has(l.module));
    if (!back?.length) return true;
    const locks = [...(now.locks ?? []), ...back.map(l => ({ ...l, module: ids.get(l.module) ?? l.module }))];
    now.locks = fixLocks(locks);
    return now.locks?.length === locks.length;
  }
  for (const m of p.modules) if (m.type === 'steps') {
    const old = snapshot.modules.find(x => x.type === 'steps' && x.id === m.id);
    if (!old) continue;
    if (!merge(m, old)) return false;
    for (const [i, pat] of (m.patterns ?? []).entries()) {
      const prev = old.patterns?.[i];
      if (pat && prev && !merge(pat, prev)) return false;
    }
  }
  return true;
}

export function swapInstrument(p: Patch, track: number, name: string, restore?: Patch): { patch: Patch; parked?: number } | { refusal: string } {
  const steps = p.modules.find(m => m.type === 'steps' && m.id === track);
  if (!steps) return { refusal: 'This track is no longer in the patch.' };
  const { info, route } = inspect(p, steps);
  if (!route) return { refusal: info.refusal! };
  const src = restore ?? stockPart(name, route.player.type === 'arp');
  if (!src) return { refusal: kit };
  const sourceTrack = src.modules.find(m => m.type === 'steps' && (!restore || m.id === track));
  if (!sourceTrack) return { refusal: ambiguous };
  const { route: part, info: sourceInfo } = inspect(src, sourceTrack);
  if (!part) return { refusal: sourceInfo.refusal! };
  if (!!part.kit !== !!route.kit) return { refusal: kit };
  if (restore && name !== sourceInfo.name && name !== sourceInfo.canonical) return { refusal: 'This is a different instrument.' };
  const { members, card, player, main, out } = part;
  const clocksArp = src.cables.some(c => members.has(c.from.module) && c.to.module === player.id && c.to.port === 'clk');
  if (clocksArp && (route.player.type !== 'arp' || p.cables.some(c => c.to.module === route.player.id &&
    c.to.port === 'clk' && !route.members.has(c.from.module)))) return { refusal: 'This instrument needs its own Arp clock.' };
  const tree = new Set([card, ...descendants(src, card)]);
  // Keep internal wiring and the factory's panel, player and output connections. Sends belong to the live mix below.
  const fragment: Patch = { version: 2, name: src.name, modules: src.modules.filter(m => members.has(m.id)),
    assemblies: assembliesOf(src).filter(a => tree.has(a)),
    cables: src.cables.filter(c => members.has(c.to.module) || members.has(c.from.module) &&
      (c.to.module === out.id || c.to.module === player.id)) };
  const incoming = restore ? structuredClone(fragment) : fragment;
  const replacement = assembliesOf(incoming).find(a => a.id === card.id)!;
  let parked: number | undefined;
  if (route.kit && part.kit) {
    const result = retuneKit(steps, route.kit, part.kit, incoming, replacement, restore ? sourceTrack : undefined);
    if (typeof result === 'string') return { refusal: result };
    parked = result;
  }
  const patch = structuredClone(p);
  const at = patch.modules.findIndex(m => route.members.has(m.id));
  const oldTree = new Set([route.card, ...descendants(p, route.card)]);
  const pos = assembliesOf(p).findIndex(a => oldTree.has(a));
  if (route.kit) {
    const old = assembliesOf(patch).find(a => a.id === route.card.id)!;
    old.modules = old.modules.filter(id => id !== track);
    // Steps keeps its performance, id and track order. The 808/909's scale and shuffle
    // controls, including their pin assignments, travel with the kit instead.
    const live = patch.modules.find(m => m.id === track)!;
    live.x = sourceTrack.x + route.card.x - card.x;
    live.y = sourceTrack.y + route.card.y - card.y;
    live.map = structuredClone(sourceTrack.map);
    live.att = structuredClone(sourceTrack.att);
    if (sourceTrack.range) live.range = structuredClone(sourceTrack.range);
    else delete live.range;
  }
  deleteAssembly(patch, route.card.id);
  for (const id of route.matrices) removeModule(patch, id);
  const ids = collisions(patch.modules, incoming.modules), asms = collisions(assembliesOf(patch), assembliesOf(incoming));
  ids.set(player.id, route.player.id);
  ids.set(main.id, route.main.id);
  ids.set(out.id, route.out.id);
  const dx = route.card.x - card.x, dy = route.card.y - card.y;
  for (const item of [...incoming.modules, ...assembliesOf(incoming)]) { item.x += dx; item.y += dy; }
  renumber(incoming, ids, asms);
  replacement.label = uniqueLabel(assembliesOf(patch).map(a => a.label), replacement.label);
  patch.modules.splice(at, 0, ...incoming.modules);
  (patch.assemblies ??= []).splice(pos, 0, ...assembliesOf(incoming));
  patch.cables.push(...incoming.cables);
  if (restore && !restoreLocks(patch, restore, members, ids)) return { refusal: 'There is no room for the saved instrument’s locks.' };
  if (route.sends.length) {
    const sources = taps(patch, replacement, route.out);
    for (const { bus, module, port } of route.sends) {
      const live = assembliesOf(patch).find(a => a.id === bus.id)!;
      const row = live.params.find(r => r.module === module && r.param === `l${port.slice(2)}`)!;
      row.label = findRef(live, 'in', module, port)!.label = replacement.label;
      for (const { from, gain } of sources) patch.cables.push({ from: { ...from }, to: { module, port }, ...(gain === 1 ? {} : { gain }) });
    }
  }
  captureSeeds(p)(patch, incoming.modules);
  return parked === undefined ? { patch } : { patch, parked };
}
