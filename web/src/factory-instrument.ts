// SPDX-License-Identifier: GPL-3.0-only
import { assembliesOf, assemblyById, deviceModules, drawerOfEffect, parentOf, rackOf } from './assembly';
import { removeEffect } from './fx-drawer';
import { DEFS } from './modules';
import { addModule, connect, disconnect, usesInstanceSeed, type Patch } from './patch';
import { deviceView } from './poly';
import { shownModules } from './device-shown';
import { scaleFolds } from './scale-projection';

/** Mark only fixed wiring inside one instrument. The original graph supplies
 * its fingerprint, page and preset order. Save seed positions before folding. */
export function compactFactory(p: Patch): Patch {
  const card = assembliesOf(p).find(a => !a.drawer && !parentOf(p, a.id));
  if (!card || p.modules.some(m => m.foldScale) || p.modules.filter(m => m.type === 'steps').length !== 1) return p;
  const inside = new Set(deviceModules(p, card));
  const boundary = new Set<number>();
  for (const c of p.cables) {
    if (!inside.has(c.from.module)) boundary.add(c.to.module);
    if (!inside.has(c.to.module)) boundary.add(c.from.module);
  }
  const { patch, groups } = deviceView(p, true);
  const folds = scaleFolds(patch, groups, shownModules(p), m => inside.has(m.id) && !boundary.has(m.id));
  if (!folds.size) return p;
  const first = patch.modules.findIndex(m => folds.has(m.id));
  const seeds = new Map<number, number>();
  for (let i = first + 1; i < patch.modules.length; i++) {
    const m = patch.modules[i];
    if (usesInstanceSeed(m.type)) seeds.set(m.id, i);
  }
  return { ...p, modules: p.modules.map(m => {
    if (folds.has(m.id)) return { ...m, foldScale: true };
    const index = seeds.get(m.id);
    return index === undefined ? m : { ...m, seedIndex: m.seedIndex ?? index };
  }) };
}

// Only the optional inserts in the instrument's drawer are candidates. An effect in the
// instrument itself (including a chorus, delay or reverb) is part of its voice circuit.
function keepEffect(p: Patch, id: number): boolean {
  return !drawerOfEffect(p, id)?.drawer?.taps || !assemblyById(p, id)!.bypass;
}

/** Bits in the factory binary's rack order. The FM-1 can read the part from the same
 * slot as the standalone patch, without storing a second copy of the instrument. */
export function factoryEffectMask(patch: Patch): number {
  return rackOf(patch).effects.reduce((mask, e, i) => keepEffect(patch, e.asm) ? mask | (1 << i) : mask, 0);
}

/** An independent, playable factory part. Main, Steps and Output carry the routing;
 * keep the player cards and their button bindings even when the players are idle.
 * On a recalled sound keep its live inserts, in order, and leave the drawer editable. */
export function factoryInstrument(patch: Patch): Patch {
  const p = structuredClone(patch);
  // Algo Four and Canvas in bank.json predate the track. Give their Arp the same
  // Steps input as the other sources before the bank wires the Harmonizer.
  if (!p.modules.some(m => m.type === 'steps')) {
    const arp = p.modules.find(m => m.type === 'arp')!;
    const feed = p.cables.find(c => c.to.module === arp.id && c.to.port === 'keys')!;
    const track = addModule(p, DEFS.steps, 20, Math.max(...p.modules.map(m => m.y)) + 300);
    track.name = 'PATTERN';
    track.notes = [];
    disconnect(p, feed);
    const keys = { module: track.id, port: 'keys' };
    if (!connect(p, DEFS, feed.from, keys) || !connect(p, DEFS, keys, feed.to)) throw new Error(`${p.name}: cannot wire Steps`);
  }
  for (const e of rackOf(p).effects) if (!keepEffect(p, e.asm)) removeEffect(p, e.asm);
  return p;
}
