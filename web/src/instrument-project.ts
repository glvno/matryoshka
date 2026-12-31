// SPDX-License-Identifier: GPL-3.0-only
import { captureInstrumentEdits, updateInstrument } from './instrument-assign';
import { portableInstruments } from './instrument-library';
import type { Patch } from './patch';
import { deviceBudget, overText, withPatchCapacity } from './patchbin';
import type { PortableInstrument } from './portable-instrument';
import { extractInstrument } from './instrument-extract';
import { FM1_PRESETS } from './presets';
import { fnv } from './structure';

export function factoryInstrument(name: string): PortableInstrument {
  const cached = factoryCache.get(name);
  if (cached) return cached;
  if (!Object.hasOwn(FM1_PRESETS, name)) throw new Error(`Missing factory instrument: ${name}.`);
  const p = FM1_PRESETS[name](), lane = p.modules.find(m => m.type === 'steps');
  if (!lane) throw new Error('Choose a sound card from Review tracks.');
  const result = extractInstrument(p, lane.id);
  if ('refusal' in result) throw new Error(result.refusal);
  const { source, kind } = result;
  const revision = parseInt(fnv(JSON.stringify([source.modules, source.cables])), 16) || 1;
  const i: PortableInstrument = { format: 'matryoshka-instrument', version: 1, id: `f:${name}`, name, kind, revision, source, presets: [] };
  factoryCache.set(name, i);
  return i;
}
const factoryCache = new Map<string, PortableInstrument>();

function linkedSources(p: Patch, library?: readonly PortableInstrument[]): PortableInstrument[] {
  const ids = new Set(p.modules.flatMap(m => m.instrumentLink ? [m.instrumentLink.id] : []));
  const user = library ?? ([...ids].some(id => !id.startsWith('f:')) ? portableInstruments() : []);
  return [...ids].map(id => {
    if (id.startsWith('f:')) return factoryInstrument(id.slice(2));
    const i = user.find(v => v.id === id);
    if (!i) throw new Error(`Missing instrument ${id}. Import the project with its instruments.`);
    return i;
  });
}

export function fitInstrumentProject(p: Patch): number {
  const b = withPatchCapacity(true, () => deviceBudget(p, 1));
  const reasons = b.over.filter(x => x.key !== 'cpu').map(overText);
  if (b.playbackLines.wtSine) reasons.push('Not enough audio memory for the wave tables.');
  if (reasons.length) throw new Error(reasons.join(', '));
  return Math.ceil(100 * b.cpu.use);
}

export function reassignLinked(p: Patch, next: PortableInstrument, previous?: PortableInstrument): Patch {
  for (const m of p.modules) if (m.instrumentLink?.id === next.id) {
    const before = previous?.revision === m.instrumentLink.revision ? previous : undefined;
    const result = updateInstrument(p, m.id, before, next);
    if ('refusal' in result) throw new Error(result.refusal);
    p = result.patch;
  }
  fitInstrumentProject(p);
  return p;
}

/** The canvas needs a runnable graph. On reopening a linked design, the saved
 * edits, not the old graph's defaults, win over the new revision. */
export function refreshLinked(p: Patch, library?: readonly PortableInstrument[]): Patch {
  if (!p.modules.some(m => m.instrumentLink)) return p;
  for (const i of linkedSources(p, library)) {
    if (p.modules.some(m => m.instrumentLink?.id === i.id && m.instrumentLink.revision !== i.revision)) p = reassignLinked(p, i);
  }
  return p;
}

export function snapshotLinked(p: Patch): Patch {
  if (!p.modules.some(m => m.instrumentLink)) return p;
  const sources = linkedSources(p);
  const copy = structuredClone(p);
  for (const m of copy.modules) if (m.instrumentLink) {
    const i = sources.find(s => s.id === m.instrumentLink!.id);
    if (i) captureInstrumentEdits(copy, m.id, i);
  }
  return copy;
}
