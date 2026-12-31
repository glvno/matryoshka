// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { packSample } from './adpcm';
import { solveGroup } from './groove-pair';
import { extractInstrument } from './instrument-extract';
import {
  deleteInstrument, exportInstrument, exportProject, forkInstrumentFile, newInstrumentId, parseInstrument, parseProject,
  planInstrumentSave, planProjectImport, portableInstruments,
} from './instrument-library';
import { DEFS } from './modules';
import { addModule, type Patch } from './patch';
import { saveLocalSamples } from './sample-edit';
import type { PortableInstrument } from './portable-instrument';

const mem = new Map<string, string>();
beforeEach(() => {
  mem.clear();
  vi.stubGlobal('localStorage', {
    getItem: (k: string) => mem.get(k) ?? null,
    setItem: (k: string, v: string) => mem.set(k, v),
  });
});
afterEach(() => { vi.unstubAllGlobals(); });

const blank = solveGroup([{ name: 'Mono Lead', minVoices: 1, keepFx: true }]).patch!;
const lane = (p: Patch) => p.modules.find(m => m.type === 'steps')!;
function bass(): PortableInstrument {
  const result = extractInstrument(blank, lane(blank).id);
  if ('refusal' in result) throw new Error(result.refusal);
  const id = newInstrumentId();
  return { format: 'matryoshka-instrument', version: 1, id, name: 'Glass', revision: 1, kind: result.kind, source: result.source,
    presets: ['Soft', 'Hard'].map((name, n) => ({ name, values: [n], structure: 'abcd1234', instrument: id })) };
}

function song(i: PortableInstrument, name: string): Patch {
  const p = structuredClone(i.source);
  p.name = name;
  lane(p).instrumentLink = { id: i.id, revision: i.revision, edits: [] };
  lane(p).notes = [{ at: 4, note: 49, len: 2, vel: 98 }];
  return p;
}

function revise(p: Patch, next: PortableInstrument) {
  for (const m of p.modules) if (m.instrumentLink?.id === next.id) m.instrumentLink.revision = next.revision;
  return p;
}

describe('portable instrument library', () => {
  it('keeps duplicate names separate, scopes all presets to their fork and never publishes a preview', () => {
    const a = bass(), b = forkInstrumentFile(a);
    const plan = planInstrumentSave(a, [], revise);
    expect(mem.size).toBe(0);
    plan.commit();
    b.presets[0].values[0] = 4;
    planInstrumentSave(b, [], revise).commit();
    const list = portableInstruments();
    expect(list.map(i => i.name)).toEqual(['Glass', 'Glass']);
    expect(list[0].id).not.toBe(list[1].id);
    expect(list.map(i => i.presets.map(p => [p.instrument, p.values[0]]))).toEqual([
      [[a.id, 0], [a.id, 1]], [[b.id, 4], [b.id, 1]],
    ]);
    const file = parseInstrument(exportInstrument(list[1]));
    expect(file).toEqual(list[1]);
    const updated = planInstrumentSave({ ...file, name: 'Brass' }, [], revise);
    updated.commit();
    expect(portableInstruments()[1]).toMatchObject({ id: b.id, name: 'Brass', revision: 2 });
    expect(forkInstrumentFile(updated.instrument).revision).toBe(1);
  });

  it('never imports another project or an invalid preset as a playable source', () => {
    const a = bass();
    expect(() => parseInstrument(JSON.stringify({ ...a, source: song(a, 'Song') }))).toThrow(/empty Steps/);
    expect(() => parseInstrument(JSON.stringify({ ...a, kind: 'kit' }))).toThrow(/kit/);
    a.presets[0].instrument = newInstrumentId();
    expect(() => parseInstrument(JSON.stringify(a))).toThrow(/preset/);
    expect(mem.size).toBe(0);
  });

  it('resolves each conflicting preset explicitly, reserving incoming names before making copies', () => {
    const a = bass();
    planInstrumentSave(a, [], revise).commit();
    a.presets[0].values = [8];
    a.presets[1].values = [9];
    a.presets.push({ ...a.presets[0], name: 'soft 2' });
    const choices = new Map<string, 'local' | 'both'>([['Hard', 'local']]);
    const pending = planInstrumentSave(a, [], revise, choices);
    expect(pending.conflicts).toEqual(['Soft']);
    expect(pending.commit).toThrow(/conflicts/);
    expect(portableInstruments()[0].revision).toBe(1);
    choices.set('Soft', 'both');
    planInstrumentSave(a, [], revise, choices).commit();
    expect(portableInstruments()[0].presets.map(p => [p.name, p.values[0]])).toEqual([
      ['Soft', 0], ['Hard', 1], ['Soft 3', 8], ['soft 2', 8],
    ]);
  });

  it('checks every linked song on a private copy, reports failures and blocks deletion by ID', () => {
    const a = bass(), b = forkInstrumentFile(a);
    planInstrumentSave(a, [], revise).commit();
    const projects = [song(a, 'First'), song(b, 'Other'), song(a, 'Second')];
    const original = structuredClone(projects);
    const plan = planInstrumentSave({ ...a, revision: 5 }, projects, (p, next) => {
      revise(p, next);
      if (p.name === 'First') throw new Error('Not enough voices');
      return p;
    });
    expect(plan.errors).toEqual(['First: Not enough voices']);
    expect(plan.affected.map(x => x.before.name)).toEqual(['Second']);
    expect(lane(plan.affected[0].after).instrumentLink?.revision).toBe(5);
    expect(plan.commit).toThrow(/voices/);
    expect(projects).toEqual(original);
    expect(() => deleteInstrument(a.id, projects)).toThrow(/First, Second/);
    expect(portableInstruments()[0].revision).toBe(1);
    deleteInstrument(a.id, [projects[1]]);
    expect(portableInstruments()).toEqual([]);
  });

  it('rejects stale previews and leaves the previous copy intact when storage refuses the commit', () => {
    const a = bass();
    planInstrumentSave(a, [], revise).commit();
    const p = song(a, 'Live');
    const stale = planInstrumentSave(a, [p], revise);
    lane(p).notes![0].vel = 12;
    expect(stale.commit).toThrow(/changed/);
    const fresh = planInstrumentSave(a, [p], revise);
    localStorage.setItem = () => { throw new Error('Storage full'); };
    expect(fresh.commit).toThrow(/Storage full/);
    expect(portableInstruments()[0].revision).toBe(1);
    expect(lane(p).instrumentLink?.revision).toBe(1);
  });
});

describe('project dependencies', () => {
  it('bundles a shared source once and requires the exact factory revision before opening', () => {
    const a = bass();
    const p = solveGroup(['Basic Poly', 'Mono Lead', 'Mono Lead'].map(name => ({ name, minVoices: 1, keepFx: false }))).patch!;
    const tracks = p.modules.filter(m => m.type === 'steps');
    for (const m of tracks) m.instrumentLink = { id: a.id, revision: 1, edits: [] };
    tracks[0].instrumentLink = { id: 'f:basic-poly', revision: 3, edits: [] };
    const text = exportProject(p, [a, forkInstrumentFile(a)]);
    expect(() => parseProject(text, (_, revision) => revision === 2)).toThrow(/basic-poly/);
    const bundle = parseProject(text, (id, revision) => id === 'f:basic-poly' && revision === 3);
    expect(bundle.instruments.map(i => i.id)).toEqual([a.id]);
    expect(() => parseProject(JSON.stringify({ ...JSON.parse(text), instruments: [] }), () => true)).toThrow(/Missing instrument/);
    const plan = planProjectImport(bundle, [], revise);
    expect(mem.size).toBe(0);
    plan.commit();
    expect(portableInstruments()[0].presets).toEqual(a.presets);
  });

  it('opens a project after the FM-1 stamps every piece of the same sample', () => {
    const p = structuredClone(blank);
    addModule(p, DEFS.sampler, 0, 0);
    const pieces = packSample({ num: 1, name: 'Test', pcm: new Int16Array(20000), root: 60,
      start: 0, loopStart: 10, loopEnd: 20, release: 0, loop: false, releaseOn: false });
    const samples = [{ num: 1, name: 'Test', pieces }];
    saveLocalSamples(samples);
    const text = exportProject(p, []);
    for (const piece of pieces) piece.set([1, 2, 3, 4], 12);
    saveLocalSamples(samples);
    const before = new Map(mem);
    expect(parseProject(text).patch.modules.some(m => m.type === 'sampler')).toBe(true);
    expect(mem).toEqual(before);
  });

  it('requires the exact numbered samples before opening, without writing to the sample store', () => {
    const p = structuredClone(blank);
    addModule(p, DEFS.sampler, 0, 0);
    expect(() => exportProject(p, [])).toThrow(/sample 1/);
    const sample = (value: number) => packSample({ num: 1, name: 'Test', pcm: new Int16Array(500).fill(value), root: 60,
      start: 0, loopStart: 10, loopEnd: 20, release: 0, loop: false, releaseOn: false });
    saveLocalSamples([{ num: 1, name: 'Test', pieces: sample(0) }]);
    const text = exportProject(p, []);
    saveLocalSamples([{ num: 1, name: 'Test', pieces: sample(500) }]);
    const before = new Map(mem);
    expect(() => parseProject(text)).toThrow(/matching project samples/);
    expect(mem).toEqual(before);
  });

  it('checks the combined effect of a bundle update before committing either source', () => {
    const a = bass(), b = forkInstrumentFile(a);
    for (const i of [a, b]) planInstrumentSave(i, [], revise).commit();
    const p = solveGroup(['Basic Poly', 'Mono Lead'].map(name => ({ name, minVoices: 1, keepFx: false }))).patch!;
    p.modules.filter(m => m.type === 'steps').forEach((m, n) => { m.instrumentLink = { id: [a, b][n].id, revision: 1, edits: [] }; });
    const bundle = parseProject(exportProject(p, [{ ...a, name: 'A' }, { ...b, name: 'B' }]));
    p.name = 'Live';
    const plan = planProjectImport(bundle, [p], (copy, next) => {
      revise(copy, next);
      if (copy.name === 'Live' && copy.modules.filter(m => m.instrumentLink?.revision === 2).length === 2)
        throw new Error('No room for both');
      return copy;
    }, new Map([[a.id, { use: 'incoming' }], [b.id, { use: 'incoming' }]]));
    expect(plan.commit).toThrow(/Live: No room for both/);
    expect(portableInstruments().map(i => i.revision)).toEqual([1, 1]);
    expect(lane(p).instrumentLink?.revision).toBe(1);
  });

  it('stages every dependency together and relinks a fork only in the incoming song', () => {
    const a = bass(), b = forkInstrumentFile(a);
    planInstrumentSave(a, [], revise).commit();
    const current = song(a, 'Local');
    const p = solveGroup(['Basic Poly', 'Mono Lead'].map(name => ({ name, minVoices: 1, keepFx: false }))).patch!;
    p.modules.filter(m => m.type === 'steps').forEach((m, n) => { m.instrumentLink = { id: [b, a][n].id, revision: 1, edits: [] }; });
    const bundle = parseProject(exportProject(p, [{ ...a, name: 'Incoming' }, b]));
    const pending = planProjectImport(bundle, [current], revise);
    expect(pending.conflicts).toEqual([{ id: a.id }]);
    expect(pending.commit).toThrow(/conflicts/);
    expect(portableInstruments().map(i => i.id)).toEqual([a.id]);
    const plan = planProjectImport(bundle, [current], revise, new Map([[a.id, { use: 'fork' }]]));
    plan.commit();
    const installed = portableInstruments().find(i => i.name === 'Incoming')!;
    expect(installed.id).not.toBe(a.id);
    expect(plan.patch.modules.filter(m => m.type === 'steps').map(m => m.instrumentLink?.id)).toEqual([b.id, installed.id]);
    expect(lane(current).instrumentLink?.id).toBe(a.id);
  });
});
