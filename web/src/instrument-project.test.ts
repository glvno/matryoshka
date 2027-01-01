// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, beforeEach, expect, it, vi } from 'vitest';
import { assignInstrument } from './instrument-assign';
import { exportProject, forkInstrumentFile, planInstrumentSave, portableInstruments } from './instrument-library';
import { factoryInstrument, reassignLinked, refreshLinked, snapshotLinked } from './instrument-project';
import { importLinkedProject } from './project-import';
import { savePatch, savedPatches, unsavedChanges } from './saved';
import type { Patch } from './patch';
import type { PortableInstrument } from './portable-instrument';

const store = new Map<string, string>();
beforeEach(() => {
  store.clear();
  vi.stubGlobal('localStorage', { getItem: (k: string) => store.get(k) ?? null, setItem: (k: string, v: string) => store.set(k, v) });
});
afterEach(() => { vi.unstubAllGlobals(); });
const lane = (p: Patch) => p.modules.find(m => m.type === 'steps')!;
const logic = (p: Patch) => p.modules.find(m => m.type === 'logic')!;
function song(i: PortableInstrument) {
  const p = structuredClone(i.source);
  const result = assignInstrument(p, lane(p).id, i);
  if ('refusal' in result) throw new Error(result.refusal);
  return result.patch;
}

it('keeps player edits across successive design changes without resaving the song', () => {
  const i = forkInstrumentFile(factoryInstrument('Silver Box'), 'Lead');
  planInstrumentSave(i, [], reassignLinked).commit();
  const p = song(i);
  logic(p).params.thresh = .25;
  expect(savePatch(p).ok).toBe(true);
  expect(unsavedChanges(p, savedPatches())).toBe(false);
  for (const value of [2, 3]) {
    logic(i.source).params.thresh = .1;
    logic(i.source).bypass = value === 2;
    planInstrumentSave(i, savedPatches().map(s => s.patch), reassignLinked).commit();
    const current = refreshLinked(savedPatches()[0].patch);
    expect(logic(current).params.thresh).toBe(.25);
    expect(!!logic(current).bypass).toBe(value === 2);
    expect(lane(current).instrumentLink!.revision).toBe(value);
  }
});

it('carries a user sound to an empty browser and keeps factory dependencies external', () => {
  const f = factoryInstrument('Silver Box');
  const user = forkInstrumentFile(f);
  planInstrumentSave(user, [], reassignLinked).commit();
  const file = exportProject(snapshotLinked(song(user)));
  store.clear();
  expect(lane(importLinkedProject(file, [])!).instrumentLink?.id).toBe(user.id);
  expect(portableInstruments().map(i => i.id)).toEqual([user.id]);
  const stock = exportProject(snapshotLinked(song(f)));
  expect(JSON.parse(stock).instruments).toEqual([]);
  expect(lane(importLinkedProject(stock, [])!).instrumentLink?.id).toBe(f.id);
});
