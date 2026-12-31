// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { assemblyOf, drawerOf } from './assembly';
import { renumber } from './drawer-align';
import { addDrawer, insertEffect } from './fx-drawer';
import { solveGroup, stockPart } from './groove-pair';
import { instrumentRoute } from './groove-swap';
import {
  addInstrument, assignInstrument, captureInstrumentEdits, instrumentTrackKey, linkInstrument, parkedLockTargets,
  remapParked, updateInstrument,
} from './instrument-assign';
import { keyFeed } from './key-routing';
import { clearAllPatterns, patternsEmpty } from './pattern-ops';
import { DEFS } from './modules';
import { addModule, newPatch, validatePatch, type Patch } from './patch';
import type { PortableInstrument } from './portable-instrument';

const mod = (p: Patch, type: string) => p.modules.find(m => m.type === type)!;
const reopen = (p: Patch) => validatePatch(JSON.parse(JSON.stringify(p)), DEFS);
function sound(name: string, id = 'u:glass'): PortableInstrument {
  const source = stockPart(name, false)!;
  const steps = mod(source, 'steps');
  delete steps.notes;
  delete steps.patterns;
  return { format: 'matryoshka-instrument', version: 1, id, revision: 1, name, source, presets: [],
    kind: source.modules.some(m => m.type === 'drummap') ? 'kit' : 'melodic' };
}
function assigned(result: { patch: Patch; parked: number } | { refusal: string }) {
  if ('refusal' in result) throw new Error(result.refusal);
  return result;
}

describe('portable instrument assignment', () => {
  it('uses physical keys including gaps, preserves duplicate claims and never assigns by ordinal', () => {
    const p = newPatch(DEFS), a = addModule(p, DEFS.steps, 20, 100), b = addModule(p, DEFS.steps, 20, 200);
    a.name = 'TRACK 3';
    b.trackKey = 2;
    expect(instrumentTrackKey(p, a.id)).toBe(1);
    expect(instrumentTrackKey(p, b.id)).toBe(3);
    expect(instrumentTrackKey(p, 999)).toBe(0);
    const s = sound('Basic Poly');
    expect(addInstrument(p, 3, s)).toHaveProperty('refusal');
    const { patch } = assigned(addInstrument(p, 11, s));
    const track = patch.modules.find(m => m.instrumentLink)!;
    expect(track.trackKey).toBe(10);
    expect(instrumentTrackKey(reopen(patch), track.id)).toBe(11);
    expect(keyFeed(patch, mod(patch, 'alloc'))).toBe(track);
    expect(track.notes).toBeUndefined();
    expect(instrumentTrackKey(patch, b.id)).toBe(3);
  });

  it('retains the track, performance chain and song, replacing its drawer without sharing library state', () => {
    const p = solveGroup([{ name: 'Basic Poly', minVoices: 1, keepFx: true, harmony: true, arp: true }]).patch!;
    const steps = mod(p, 'steps'), main = mod(p, 'fm1');
    steps.trackKey = 2;
    steps.trackLevel = 43;
    main.seq = { pattern: 2, songs: [[{ pat: 2, shift: -1 }]] };
    const s = sound('Io 4'), initial = structuredClone(p), source = structuredClone(s);
    const { patch } = assigned(assignInstrument(p, steps.id, s));
    const live = mod(patch, 'steps'), route = instrumentRoute(patch, live).route!;
    expect(live).toMatchObject({ id: steps.id, notes: steps.notes, trackLevel: 43, trackKey: 2, instrumentLink: { id: s.id, revision: 1, edits: [] } });
    expect(route.card.instrument).toBe(s.id);
    expect(drawerOf(patch, route.card.id)).toBeDefined();
    expect(mod(patch, 'fm1').seq).toEqual(main.seq);
    expect(keyFeed(patch, mod(patch, 'arp'))).toBe(mod(patch, 'harm'));
    for (const alloc of patch.modules.filter(m => m.type === 'alloc')) expect(keyFeed(patch, alloc)).toBe(mod(patch, 'arp'));
    const clean = assigned(assignInstrument(patch, steps.id, sound('Mono Lead'))).patch;
    expect(drawerOf(clean, instrumentRoute(clean, mod(clean, 'steps')).route!.card.id)).toBeUndefined();
    expect(p).toEqual(initial);
    expect(s).toEqual(source);
  });

  it('keeps the shared Output chain in the signal path after replacement', () => {
    const p = stockPart('Basic Poly', false)!, track = mod(p, 'steps').id;
    insertEffect(p, addDrawer(p, 'output'), { type: 'chorus' });
    const fx = mod(p, 'chorus'), out = mod(p, 'output');
    const q = assigned(assignInstrument(p, track, sound('Mono Lead'))).patch;
    const route = instrumentRoute(q, mod(q, 'steps')).route!;
    expect(mod(q, 'chorus').params).toEqual(fx.params);
    expect(q.cables.some(c => c.to.module === fx.id && route.members.has(c.from.module))).toBe(true);
    expect(q.cables.some(c => c.to.module === out.id && route.members.has(c.from.module))).toBe(false);
    expect(q.cables.some(c => c.to.module === out.id && c.from.module === fx.id)).toBe(true);
  });

  it('maps drum roles across pitches, parks unmatched hits and entire incompatible patterns, and restores after save', () => {
    const p = stockPart('808 Kit', false)!, steps = mod(p, 'steps');
    steps.notes = [{ at: 0, note: 53, len: 1, vel: 96 }, { at: 0, note: 65, len: 1, vel: 84, micro: -3, flam: true }];
    steps.patterns = [null, { len: 12, notes: [{ at: 2, note: 65, len: 1, vel: 105, cond: 65 }] }];
    const light = assigned(assignInstrument(p, steps.id, sound('Light Kit')));
    expect(mod(light.patch, 'steps').notes).toEqual([{ ...steps.notes[0], note: 36 }]);
    expect(light.parked).toBe(2);
    const lead = assigned(assignInstrument(reopen(light.patch), steps.id, sound('Mono Lead')));
    expect(lead.parked).toBe(3);
    const live = mod(lead.patch, 'steps');
    expect(live.notes).toBeUndefined();
    live.notes = [{ at: 0, note: 53, len: 2, vel: 77 }];
    const back = assigned(assignInstrument(reopen(lead.patch), steps.id, sound('808 Kit')));
    const kit = mod(back.patch, 'steps');
    expect(kit.notes).toEqual(steps.notes);
    expect(kit.patterns).toEqual(steps.patterns);
    expect(back.parked).toBe(1);
    expect(assemblyOf(back.patch, kit.id)).toBe(assemblyOf(back.patch, mod(back.patch, 'drummap').id));
    const again = assigned(assignInstrument(reopen(back.patch), steps.id, sound('Basic Poly')));
    expect(mod(again.patch, 'steps').notes).toEqual(live.notes);
  });

  it('does not guess when a drum role or a key is ambiguous', () => {
    const p = stockPart('Drum Kit', false)!, steps = mod(p, 'steps');
    steps.notes = [{ at: 0, note: 36, len: 1, vel: 96 }];
    for (const mode of ['role', 'pitch']) {
      const kit = sound('Light Kit'), map = mod(kit.source, 'drummap');
      if (mode === 'role') map.names = ['KICK', 'BD'];
      else map.params.n2 = 36;
      const q = assigned(assignInstrument(p, steps.id, kit));
      expect(q.parked).toBe(1);
      expect(mod(q.patch, 'steps').notes).toBeUndefined();
      const back = assigned(assignInstrument(reopen(q.patch), steps.id, sound('Drum Kit')));
      expect(mod(back.patch, 'steps').notes).toEqual(steps.notes);
    }
  });

  it('parks incompatible automation, not Steps locks, and rebinds another track’s motion after renumbering', () => {
    const p = stockPart('Basic Poly', false)!, steps = mod(p, 'steps'), filter = mod(p, 'filter');
    const other = addModule(p, DEFS.steps, 20, 500);
    const point = { at: 1, module: filter.id, param: 'cutoff', value: 800, motion: 9 };
    other.patterns = [null, { locks: [point] }];
    steps.locks = [{ at: 0, module: steps.id, param: 'gate', value: .5 }, { ...point, at: 2 }];
    const lead = assigned(assignInstrument(p, steps.id, sound('Mono Lead')));
    expect(lead.parked).toBe(2);
    expect(mod(lead.patch, 'steps').locks).toEqual([steps.locks[0]]);
    renumber(lead.patch, new Map([[other.id, 900]]), new Map());
    const back = assigned(assignInstrument(reopen(lead.patch), steps.id, sound('Basic Poly')));
    const id = mod(back.patch, 'filter').id;
    expect(back.patch.modules.find(m => m.id === 900)?.patterns?.[1]?.locks).toEqual([{ ...point, module: id }]);
    expect(mod(back.patch, 'steps').locks).toEqual([steps.locks[0], { ...point, at: 2, module: id }]);
    expect(back.parked).toBe(0);
  });

  it('clears even silent music without unlinking the instrument or resurrecting notes on the next swap', () => {
    const p = stockPart('Basic Poly', false)!, steps = mod(p, 'steps');
    clearAllPatterns(p);
    steps.notes = [{ at: 4, len: 2, note: 60, vel: 72 }];
    steps.locks = [{ at: 6, module: mod(p, 'filter').id, param: 'res', value: .4 }];
    const kit = assigned(assignInstrument(p, steps.id, sound('Light Kit'))).patch;
    const lane = mod(kit, 'steps'), link = lane.instrumentLink;
    expect(link).toBeDefined();
    expect(patternsEmpty(kit)).toBe(false);
    clearAllPatterns(kit);
    expect(lane.instrumentLink).toEqual(link);
    const back = assigned(assignInstrument(kit, lane.id, sound('Basic Poly')));
    expect(back.parked).toBe(0);
    expect(patternsEmpty(back.patch)).toBe(true);
  });

  it('allows explicit note and lock remapping without overwriting edits made since parking', () => {
    const p = stockPart('Basic Poly', false)!, steps = mod(p, 'steps');
    steps.notes = [{ at: 4, len: 2, note: 60, vel: 72, micro: -3 }];
    steps.locks = [{ at: 6, module: mod(p, 'filter').id, param: 'res', value: .4 }];
    const kit = assigned(assignInstrument(p, steps.id, sound('Light Kit'))).patch;
    const lane = mod(kit, 'steps');
    lane.notes = [{ at: 4, len: 1, note: 36, vel: 96 }];
    expect(remapParked(kit, steps.id, { kind: 'note', index: 0, note: 36 })).toHaveProperty('refusal');
    const remapped = assigned(remapParked(kit, steps.id, { kind: 'note', index: 0, note: 38 }));
    expect(mod(remapped.patch, 'steps').notes).toEqual([...lane.notes, { ...steps.notes[0], note: 38 }]);
    const gain = parkedLockTargets(remapped.patch, steps.id, 0).find(t => t.param === 'l1')!;
    const result = assigned(remapParked(remapped.patch, steps.id, { kind: 'lock', index: 0, ...gain }));
    expect(result.parked).toBe(0);
    expect(mod(reopen(result.patch), 'steps').locks).toEqual([{ at: 6, module: gain.module, param: 'l1', value: .4 }]);
    expect(lane.parkedMusic?.notes[0].hit).toEqual(steps.notes[0]);
  });

  it('links without replacing the graph or resetting local values and rejects a different design', () => {
    const base = sound('Basic Poly'), p = stockPart('Basic Poly', true)!, track = mod(p, 'steps').id;
    mod(p, 'filter').params.cutoff = 300;
    const linked = assigned(linkInstrument(p, track, base)).patch;
    expect(linked.cables).toEqual(p.cables);
    expect(linked.modules.filter(m => m.type !== 'steps')).toEqual(p.modules.filter(m => m.type !== 'steps'));
    expect(mod(linked, 'steps').instrumentLink?.edits).toMatchObject([{ param: 'cutoff', value: 300 }]);
    expect(mod(p, 'steps').instrumentLink).toBeUndefined();
    expect(linkInstrument(p, track, sound('Mono Lead'))).toHaveProperty('refusal');
  });

  it('replays only edits on both a live refresh and a saved link, including local edits to one of two instances', () => {
    const s = sound('Basic Poly'), revision = structuredClone(s);
    revision.revision++;
    Object.assign(mod(revision.source, 'filter').params, { cutoff: 1500, res: .6 });
    const first = assigned(addInstrument(newPatch(DEFS), 1, s)).patch;
    const p = assigned(addInstrument(first, 3, s)).patch, steps = mod(p, 'steps');
    mod(p, 'filter').params.cutoff = 750;
    const live = assigned(updateInstrument(p, steps.id, s, revision)).patch;
    captureInstrumentEdits(p, steps.id, s);
    expect(steps.instrumentLink?.edits).toMatchObject([{ param: 'cutoff', value: 750 }]);
    const saved = assigned(updateInstrument(reopen(p), steps.id, undefined, revision)).patch;
    for (const patch of [live, saved]) {
      const filters = patch.modules.filter(m => m.type === 'filter');
      expect(filters[0].params).toMatchObject({ cutoff: 750, res: .6 });
      expect(filters[1].params).toEqual(mod(s.source, 'filter').params);
      expect(mod(patch, 'steps').instrumentLink?.revision).toBe(2);
    }
    expect(updateInstrument(p, steps.id, s, { ...revision, id: 'u:fork' })).toHaveProperty('refusal');
  });
});
