// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { allModules, assembliesOf, drawerOf, drawers, effectsOf, fixAssemblies, makeAssembly, outputDrawer, parentOf } from './assembly';
import { toggleTargets } from './buttons';
import { BLOCK, Engine } from './engine';
import { compactFactory } from './factory-instrument';
import { addDrawer, insertEffect } from './fx-drawer';
import { solveGroup } from './groove-pair';
import { swapInstrument, swapTracks } from './groove-swap';
import { DEFS } from './modules';
import { addModule, COMMENTS_MAX, connect, newPatch, usesInstanceSeed, validatePatch, type ModuleInst, type Patch } from './patch';
import { payloadHash } from './pattern-store';
import { PRESETS } from './presets';
import { SCALE_ADAPT, SCALE_BUILTIN } from './scales';
import { COND_NEI, COND_NOT, STEPS_MAX } from './track';
import { importTrack } from './track-import';

const SR = 44118;
const one = (p: Patch, type: string): ModuleInst => p.modules.find(m => m.type === type)!;
const last = (p: Patch, type: string): ModuleInst => p.modules.filter(m => m.type === type).pop()!;
const text = (p: Patch): string => JSON.stringify(p);

/** A stock patch with a phrase, quiet enough that two never reach full scale. */
function stock(name: string, level = .02): Patch {
  const p = PRESETS[name](), track = one(p, 'steps');
  one(p, 'output').params.level = level;
  track.notes = [{ at: 0, note: 48, len: 2, vel: 100 }, { at: 3, note: 55, len: 1, vel: 127 }];
  return p;
}
function merged(into: Patch, from: Patch): { patch: Patch; warnings: string[] } {
  const was = [text(into), text(from)], result = importTrack(into, from);
  expect([text(into), text(from)]).toEqual(was);
  if ('refusal' in result) throw new Error(result.refusal);
  // What the editor reads back is what was built: nothing dangles, nothing is repaired.
  const read = validatePatch(structuredClone(result.patch), DEFS);
  expect(fixAssemblies(read, DEFS)).toEqual([]);
  expect(read.cables).toEqual(result.patch.cables);
  expect(new Set(read.modules.map(m => m.id)).size).toBe(read.modules.length);
  return result;
}
const refusal = (into: Patch, from: Patch): string => {
  const result = importTrack(into, from);
  return 'refusal' in result ? result.refusal : '';
};
function render(p: Patch, notes: number[] = [], blocks = 200): Float32Array {
  const e = new Engine(SR), out = new Float32Array(blocks * BLOCK * 2), l = new Float32Array(BLOCK), r = new Float32Array(BLOCK);
  e.load(structuredClone(p), true);
  if (!notes.length) e.transport(true);
  for (let b = 0; b < blocks; b++) {
    if (b === 10) for (const n of notes) e.noteOn(n);
    if (b === 120) for (const n of notes) e.noteOff(n);
    e.render(l, r);
    out.set(l, 2 * b * BLOCK);
    out.set(r, (2 * b + 1) * BLOCK);
  }
  return out;
}
/** The import plays both patches as they were: its sound is their sum. The browser rounds the gain of a Scale folded
 *  into its cable to the FM-1's steps, so the saved patch is folded the same way here. */
function expectSum(p: Patch, a: Patch, b: Patch): void {
  const [x, y, z] = [p, a, compactFactory(b)].map(q => render(q));
  let worst = 0, heard = 0;
  for (let i = 0; i < x.length; i++) {
    worst = Math.max(worst, Math.abs(x[i] - y[i] - z[i]));
    heard = Math.max(heard, Math.abs(z[i]));
  }
  expect(heard).toBeGreaterThan(1e-4);
  expect(worst).toBeLessThan(1e-6);
}
/** Main's pitch, gate and velocity cabled straight into the sound, as before Steps and Voicing. The Output carries the
 *  played pitch itself, so the test can read which note sounds and when. */
function mono(): Patch {
  const p = newPatch(DEFS, 'Old Bass'), [main, out] = p.modules;
  const pitch = addModule(p, DEFS.vca, 300, 0), vel = addModule(p, DEFS.vca, 600, 0);
  out.params.level = .1;
  for (const [f, fp, t, tp] of [[main, 'pitch', pitch, 'in'], [main, 'gate', pitch, 'cv'], [pitch, 'out', vel, 'in'], [main, 'vel', vel, 'cv'], [vel, 'out', out, 'l']] as const)
    expect(connect(p, DEFS, { module: f.id, port: fp }, { module: t.id, port: tp })).toBe(true);
  return p;
}

describe('importing a saved patch as a track', () => {
  it.each([['Monolith D', 'Oracle V'], ['Silver Box', '808 Kit'], ['Hera 6', 'Meridian 8'], ['Io 4', 'Briefcase 3'], ['Drift Poly', 'JI Fifths Drift']])(
    'plays %s and %s exactly as they play alone', (a, b) => {
      const into = stock(a), from = stock(b, .03);
      one(into, 'fm1').params.tempo = one(from, 'fm1').params.tempo;
      const { patch } = merged(into, from);
      expect(patch.modules.slice(0, into.modules.length).map(m => m.id)).toEqual(into.modules.map(m => m.id));
      expectSum(patch, into, from);
    });

  it('keeps the drawer, its edits, every pattern and the locks on their own rows', () => {
    const into = stock('Monolith D'), from = stock('Hera 6', .03), track = one(from, 'steps');
    const drawer = drawers(from)[0], card = assembliesOf(from).find(a => !parentOf(from, a.id))!;
    const delay = from.modules.find(m => m.type === 'delay' || m.type === 'chorus')!;
    delay.params.mix = .37;
    one(from, 'alloc').params.voices = 3;
    track.patterns = [null, { notes: [{ at: 5, note: 60, len: 3, vel: 90 }], len: 12, locks: [{ at: 5, module: delay.id, param: 'mix', value: .9 }] }];
    track.locks = [{ at: 0, module: delay.id, param: 'mix', value: .1, motion: 8 }];
    const { patch } = merged(into, from);
    const added = patch.modules.slice(into.modules.length), steps = added.find(m => m.type === 'steps')!;
    const row = added.filter(m => m.type === delay.type)[from.modules.filter(m => m.type === delay.type).indexOf(delay)];
    expect(row.params).toEqual(delay.params);
    expect(added.find(m => m.type === 'alloc')!.params.voices).toBe(3);
    expect(steps.patterns).toEqual([null, { ...track.patterns[1], locks: [{ at: 5, module: row.id, param: 'mix', value: .9 }] }]);
    expect(steps.locks).toEqual([{ at: 0, module: row.id, param: 'mix', value: .1, motion: 8 }]);
    const here = assembliesOf(patch).find(a => !into.assemblies!.some(x => x.id === a.id) && a.label === card.label)!;
    expect(effectsOf(patch, drawerOf(patch, here.id)!).map(e => [e.label, !!e.bypass])).toEqual(effectsOf(from, drawer).map(e => [e.label, !!e.bypass]));
  });

  it('shares one Output at one level, and leaves a track with its own Output open to an instrument swap', () => {
    const into = stock('Mono Lead', .03), from = stock('Basic Poly', .03);
    const same = merged(into, from);
    expect(same.patch.modules.filter(m => m.type === 'output')).toHaveLength(1);
    expect(same.warnings.join()).not.toContain('Output card');
    expectSum(same.patch, into, from);
    one(from, 'output').params.level = .01;
    const { patch, warnings } = merged(into, from);
    expect(last(patch, 'output').params.level).toBe(.01);
    expect(warnings.join()).toContain('Output card of its own');
    const mix = solveGroup([{ name: 'Basic Poly', minVoices: 1, keepFx: true }, { name: 'Mono Lead', minVoices: 1, keepFx: true }]).patch!;
    const built = solveGroup([{ name: 'Basic Poly', minVoices: 1, keepFx: true }]).patch!;
    one(built, 'output').params.level = .2;
    const joined = merged(mix, built).patch, tracks = swapTracks(joined);
    expect(tracks.map(t => t.refusal)).toEqual([undefined, undefined, undefined]);
    const swapped = swapInstrument(joined, tracks[2].track, 'Mono Lead');
    if ('refusal' in swapped) throw new Error(swapped.refusal);
    const card = assembliesOf(swapped.patch).find(a => a.id === swapTracks(swapped.patch)[2].card)!;
    const members = new Set(allModules(swapped.patch, card));
    const outputs = joined.modules.filter(m => m.type === 'output').map(m => m.id);
    expect(outputs.filter(id => swapped.patch.cables.some(c => members.has(c.from.module) && c.to.module === id))).toEqual([last(joined, 'output').id]);
  });

  it('gives a patch from before Steps an empty track that its keys still play', () => {
    const from = mono(), into = stock('Basic Poly');
    const { patch, warnings } = merged(into, from), track = last(patch, 'steps');
    expect(track).toMatchObject({ name: 'OLD BASS' });
    expect(track.notes).toBeUndefined();
    expect(warnings.join()).toMatch(/no Steps track.*3 ms/);
    // A track hands its keys on in the next block. Apart from that the notes are Main's: last note, legato.
    const alone = merged(newPatch(DEFS), from).patch;
    const [old, now] = [render(from, [45, 52]), render(alone, [45, 52])];
    expect(old.some(x => Math.abs(x) > .01)).toBe(true);
    expect(now.slice(2 * BLOCK)).toEqual(old.slice(0, -2 * BLOCK));
    const drone = newPatch(DEFS), osc = addModule(drone, DEFS.osc, 0, 0);
    connect(drone, DEFS, { module: osc.id, port: 'out' }, { module: one(drone, 'output').id, port: 'l' });
    expect(refusal(into, drone)).toContain('plays notes');
    connect(from, DEFS, { module: one(from, 'fm1').id, port: 'keys' }, { module: addModule(from, DEFS.steps, 0, 0).id, port: 'keys' });
    expect(refusal(into, from)).toContain('without its track');
  });

  it('rejects a drone when Steps plays nothing on the path to Output', () => {
    const into = newPatch(DEFS), from = newPatch(DEFS);
    const osc = addModule(from, DEFS.osc, 0, 0), track = addModule(from, DEFS.steps, 0, 0);
    connect(from, DEFS, { module: osc.id, port: 'out' }, { module: one(from, 'output').id, port: 'l' });
    expect(refusal(into, from)).toContain('Steps');
    const alloc = addModule(from, DEFS.alloc, 0, 0);
    connect(from, DEFS, { module: track.id, port: 'keys' }, { module: alloc.id, port: 'keys' });
    expect(refusal(into, from)).toContain('Steps');
  });

  it('moves the saved Output FX into the instrument, and refuses the open patch\'s own', () => {
    for (const name of ['Basic Poly', 'Hera 6']) {
      const from = stock(name), into = stock('Mono Lead');
      const drawer = addDrawer(from, 'output');
      insertEffect(from, drawer, { type: 'chorus' });
      const { patch, warnings } = merged(into, from);
      expect(outputDrawer(patch)).toBeUndefined();
      const card = assembliesOf(patch).find(a => a.label === assembliesOf(from).find(x => !parentOf(from, x.id) && !x.drawer)!.label)!;
      expect(effectsOf(patch, drawerOf(patch, card.id)!).pop()!.label).toBe(effectsOf(from, drawer)[0].label);
      expect(warnings.join()).toContain('into its instrument');
      expectSum(patch, into, from);
      expect(refusal(from, into)).toContain('Output FX');
    }
  });

  it('gives custom tables free places and every row that chooses one its new number', () => {
    const scale = (name: string, note: number) => ({ name, period: 1200, notes: [0, note] });
    const tuned = (name: string, note: number): [Patch, ModuleInst] => {
      const p = stock('Basic Poly'), quant = addModule(p, DEFS.quant, 0, 0);
      p.scales = [scale(name, note)];
      quant.params.scale = SCALE_BUILTIN;
      return [p, quant];
    };
    const [into] = tuned('a', 300), [from, quant] = tuned('b', 500);
    one(from, 'steps').locks = [{ at: 1, module: quant.id, param: 'scale', value: SCALE_BUILTIN }];
    const { patch } = merged(into, from);
    expect(patch.scales?.map(s => s.name)).toEqual(['a', 'b']);
    expect(patch.modules.filter(m => m.type === 'quant').map(m => m.params.scale)).toEqual([SCALE_BUILTIN, SCALE_BUILTIN + 1]);
    expect(last(patch, 'steps').locks?.[0].value).toBe(SCALE_BUILTIN + 1);
    expect(merged(into, tuned('a', 300)[0]).patch.scales).toHaveLength(1);
    from.midiLearn = [{ src: 20, module: quant.id, param: 'scale' }];
    expect(refusal(into, from)).toContain('moves through');
    delete from.midiLearn;
    one(into, 'quant').params.scale = SCALE_BUILTIN + 1;   // (an empty place that plays the major scale)
    expect(refusal(into, from)).toContain('does not have');
    one(into, 'quant').params.scale = SCALE_ADAPT;
    expect(merged(into, from).warnings.join()).toContain('adapt');
  });

  it('brings a button\'s job to a free button and never takes one that is used', () => {
    const builder = solveGroup([{ name: 'Basic Poly', minVoices: 1, keepFx: true }]).patch!, from = stock('Basic Poly');
    const free = merged(builder, from);
    expect(toggleTargets(free.patch, 'arp')).toEqual([last(free.patch, 'arp').id]);
    const into = stock('Mono Lead'), taken = merged(into, from);
    expect(one(taken.patch, 'fm1').panel).toEqual(one(into, 'fm1').panel);
    expect(taken.warnings.join()).toContain('ARP on the FM-1 keeps its job');
    expect(refusal(stock('Sallen 20'), stock('Canvas'))).toContain('EDIT button');
  });

  it('refuses what both patches would have to share', () => {
    const cases: [string, (into: Patch, from: Patch) => void][] = [
      ['voice limit', p => { one(p, 'fm1').params.limit = 8; }],
      ['voice limit', (_, q) => { one(q, 'fm1').params.limit = 8; }],
      ['morph', (p, q) => { for (const x of [p, q]) one(x, 'osc').paramsB = { ...one(x, 'osc').params }; }],
      ['same MIDI control', (p, q) => { for (const x of [p, q]) x.midiLearn = [{ src: 20, module: one(x, 'osc').id, param: 'wave' }]; }],
      ['setting of Main', (_, q) => { q.midiLearn = [{ src: 20, module: one(q, 'fm1').id, param: 'tempo' }]; }],
      ['NEI', (_, q) => { one(q, 'steps').notes![0].cond = COND_NEI | COND_NOT; }],
      ['Both patches have songs', (p, q) => { one(p, 'fm1').seq = { songs: [[{ pat: 0, shift: 0 }]] }; one(q, 'fm1').seq = { songs: [[{ pat: 1, shift: 0 }]] }; }],
      ['would slow down', (p, q) => { one(p, 'fm1').seq = { songs: [[{ pat: 0, shift: 0 }]] }; one(q, 'steps').params.len = STEPS_MAX; }],
      ['makes no sound', (_, q) => { q.cables = q.cables.filter(c => c.to.module !== one(q, 'output').id); }],
      ['2 tracks', (_, q) => { addModule(q, DEFS.steps, 0, 0); }],
    ];
    for (const [why, change] of cases) {
      const into = stock('Basic Poly'), from = stock('Mono Lead');
      expect(refusal(into, from)).toBe('');
      change(into, from);
      expect(refusal(into, from), why).toContain(why);
    }
  });

  it('keeps the open patch\'s tempo and song, and says so', () => {
    const into = stock('Basic Poly'), from = stock('Mono Lead'), main = one(into, 'fm1');
    main.seq = { song: 1, songs: [[{ pat: 0, shift: 0, times: 2 }]] };
    one(from, 'fm1').params.tempo = 97;
    const { patch, warnings } = merged(into, from);
    expect(one(patch, 'fm1')).toMatchObject({ seq: main.seq, params: { tempo: 120 } });
    expect(warnings.join()).toMatch(/120 bpm.*97 bpm.*songs/);
    one(into, 'steps').params.len = 5;
    // An empty track made here is as short as the song needs, so no entry gets longer.
    expect(last(merged(into, mono()).patch, 'steps').params.len).toBe(5);
    delete main.seq;
    one(from, 'fm1').seq = { song: 1, songs: [[{ pat: 0, shift: 3 }]] };
    expect(one(merged(into, from).patch, 'fm1').seq).toEqual({ songs: [[{ pat: 0, shift: 3 }]] });
  });

  it('copies linked patterns and leaves no link behind, or refuses a pattern it does not have', () => {
    const phrase = { notes: [{ at: 2, note: 50, len: 1, vel: 80 }] }, into = stock('Mono Lead'), from = stock('Basic Poly');
    const link = (p: Patch, k: number) => { one(p, 'fm1').seq = { links: { [k]: { id: 7 + k, hash: payloadHash(p, k) } } }; };
    for (const p of [into, from]) {
      one(p, 'steps').patterns = [structuredClone(phrase)];
      link(p, 1);
    }
    const { patch, warnings } = merged(into, from);
    expect(patch.modules.filter(m => m.type === 'steps').map(m => m.patterns)).toEqual([[phrase], [phrase]]);
    expect(one(patch, 'fm1').seq?.links).toBeUndefined();
    expect(warnings.join()).toMatch(/open patch's links.*P02.*saved patch's links.*P02/);
    // Changed since it was stored: the patch's own copy is the one to keep.
    one(from, 'steps').patterns![0]!.notes![0].note = 62;
    expect(last(merged(into, from).patch, 'steps').patterns?.[0]?.notes?.[0].note).toBe(62);
    delete one(from, 'steps').patterns;
    expect(refusal(into, from)).toContain('P02 of the saved patch is only in');
    expect(refusal(from, stock('Basic Poly'))).toContain('P02 of the open patch is only in');
    link(from, 1);   // (stored empty: there is nothing to miss)
    expect(refusal(into, from)).toBe('');
    link(from, 0);
    one(from, 'steps').notes = [];
    expect(refusal(into, from)).toContain('P01 of the saved patch is only in');
  });

  it('carries notes, comments, 303 names and labels where there is room, else says what stays behind', () => {
    const into = stock('Mono Lead'), from = stock('Basic Poly');
    const box = (id: number) => ({ id, x: 0, y: 0, w: 100, h: 40, text: `c${id}` });
    into.notes = 'A lead.';
    from.notes = 'Play it low.';
    assembliesOf(from).find(a => a.poly)!.poly = { flaws: [{ detune: 0, drift: 40, bright: 0, env: 0, level: 100 }] };
    from.comments = [box(1), box(2)];
    from.octave = -1;
    one(from, 'fm1').seq = { names: '303' };
    one(from, 'fm1').panel!.labels = { fx: 'DUB' };
    one(from, 'steps').patterns = [{ notes: [] }];
    const free = merged(into, from);
    expect(free.patch.notes).toBe('A lead.\n\nBasic Poly: Play it low.');
    expect(free.warnings.join()).toContain('drift');
    expect(free.patch.comments?.map(c => c.text)).toEqual(['c1', 'c2']);
    expect(one(free.patch, 'fm1')).toMatchObject({ seq: { names: '303' }, panel: { labels: { fx: 'DUB' } } });
    expect(free.warnings.join()).toContain('octave');
    expect(free.warnings.join()).not.toMatch(/do not come over|TB-303/);
    into.notes = 'x'.repeat(495);
    into.comments = Array.from({ length: COMMENTS_MAX - 1 }, (_, i) => box(i + 1));
    one(into, 'steps').patterns = [{ notes: [] }];
    one(into, 'fm1').panel!.labels = { fx: 'WAH' };
    for (const p of [into, from]) one(p, 'steps').trackKey = 3;
    const full = merged(into, from), said = full.warnings.join('\n');
    expect(full.patch.notes).toBe(into.notes);
    expect(full.patch.comments).toHaveLength(COMMENTS_MAX);
    expect(new Set(full.patch.comments!.map(c => c.id)).size).toBe(COMMENTS_MAX);
    expect(one(full.patch, 'fm1').panel!.labels).toEqual({ fx: 'WAH' });
    expect(last(full.patch, 'steps').trackKey).toBeUndefined();
    for (const what of ['notes do not come over', '1 of the saved patch\'s comments', 'TB-303', 'FX "DUB"', 'black key']) expect(said).toContain(what);
  });

  it('imports the same patch twice, with ids, labels and random parts of their own', () => {
    const from = stock('Drift Poly');
    const twice = merged(merged(stock('Mono Lead'), from).patch, from).patch;
    // The seeds come from the places the modules had in the saved patch (none of its Voicings leaves the list).
    const seeds = from.modules.flatMap((m, i) => usesInstanceSeed(m.type) ? [i] : []);
    const came = twice.modules.slice(stock('Mono Lead').modules.length).filter(m => usesInstanceSeed(m.type));
    expect(seeds.length).toBeGreaterThan(1);
    expect(came.map(m => m.seedIndex)).toEqual([...seeds, ...seeds]);
    const tops = assembliesOf(twice).filter(x => !parentOf(twice, x.id)).map(x => x.label);
    expect(new Set(tops).size).toBe(tops.length);
  });

  it('keeps Output FX that serve several cards as cards', () => {
    const from = stock('Basic Poly'), out = one(from, 'output');
    const osc = addModule(from, DEFS.osc, 0, 900);
    connect(from, DEFS, { module: osc.id, port: 'out' }, { module: out.id, port: 'l' });
    connect(from, DEFS, { module: osc.id, port: 'out' }, { module: out.id, port: 'r' });
    makeAssembly(from, [osc.id], 'drone');
    insertEffect(from, addDrawer(from, 'output'), { type: 'reverb' });
    const into = stock('Mono Lead'), { patch, warnings } = merged(into, from);
    expect(warnings.join()).toContain('cards on the canvas');
    expect(outputDrawer(patch)).toBeUndefined();
    expectSum(patch, into, from);
  });
});
