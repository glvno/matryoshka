// SPDX-License-Identifier: GPL-3.0-only
import { assemblyById, drawerOfEffect, rackOf } from './assembly';
import { removeEffect } from './fx-drawer';
import { DEFS } from './modules';
import { addModule, connect, disconnect, type Patch } from './patch';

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
