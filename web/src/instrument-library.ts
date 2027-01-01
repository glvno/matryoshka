// SPDX-License-Identifier: GPL-3.0-only
// The playable sources are separate from instrument.ts's history of card structures. A project
// refers to an identity, never a display name, library position or preset fingerprint.
import { parentOf } from './assembly';
import { fixPreset, PRESET_NAME_MAX, setBundledPresets, type Preset } from './device-presets';
import { extractInstrument } from './instrument-extract';
import { DEFS } from './modules';
import { validInstrumentId, validatePatch, type Patch } from './patch';
import { portablePatch } from './pattern-store';
import type { PortableInstrument } from './portable-instrument';
import { loadLocalSamples, parseSamples, serializeSamples, type LocalSample } from './sample-edit';
import { structureAndRows } from './structure';

const STORE = 'matryoshka.portable-instruments';
const SAVED = 'matryoshka.patches';
const key = (p: Preset) => p.name.toLowerCase();
const revision = (n: number) => Number.isSafeInteger(n) && n > 0;
const root = (p: Patch) => p.assemblies?.find(a => !parentOf(p, a.id) && !a.drawer);

export function newInstrumentId(): string {
  const bytes = crypto.getRandomValues(new Uint8Array(12));
  return 'u:' + Array.from(bytes, n => n.toString(16).padStart(2, '0')).join('');
}

export function forkInstrumentFile(original: PortableInstrument, name = original.name): PortableInstrument {
  const copy = structuredClone(original);
  copy.id = newInstrumentId();
  copy.revision = 1;
  copy.name = name.trim();
  const card = root(copy.source);
  if (card) card.instrument = copy.id;
  for (const preset of copy.presets) preset.instrument = copy.id;
  return copy;
}

/** Only call on private copies: validatePatch normalizes the graph in place. */
function checked(i: PortableInstrument): PortableInstrument {
  if (i?.format !== 'matryoshka-instrument' || i.version !== 1 || !validInstrumentId(i.id) || !i.id.startsWith('u:') ||
      !revision(i.revision) || typeof i.name !== 'string' || !i.name.trim() || !Array.isArray(i.presets))
    throw new Error('Not a supported user instrument file.');
  const source = validatePatch(i.source, DEFS);
  const lanes = source.modules.filter(m => m.type === 'steps');
  if (lanes.length !== 1 || source.modules.some(m => m.instrumentLink || m.parkedMusic || m.notes?.length || m.locks?.length ||
      m.patterns?.some(Boolean) || m.seq?.songs?.length || m.seq?.links))
    throw new Error('An instrument needs one empty Steps track, without music or links.');
  const check = extractInstrument(source, lanes[0].id);
  if ('refusal' in check) throw new Error(check.refusal);
  if (check.kind !== i.kind) throw new Error('The instrument does not match its kit or melodic setting.');
  const card = root(source);
  if (!card || source.modules.length !== check.source.modules.length || source.assemblies?.length !== check.source.assemblies?.length)
    throw new Error('The file must contain just the sound card, its drawer and the audition track.');
  card.instrument = i.id;
  const names = new Set<string>();
  const presets = i.presets.map(raw => {
    const p = fixPreset(raw);
    if (!p || typeof raw.name !== 'string' || !raw.values.every(Number.isFinite) ||
        (raw.fx !== undefined && !p.fx) || (raw.settings !== undefined && !p.settings) ||
        (raw.instrument !== undefined && raw.instrument !== i.id)) throw new Error(`Invalid preset in ${i.name}.`);
    if (names.has(key(p))) throw new Error(`Duplicate preset “${p.name}” in ${i.name}.`);
    names.add(key(p));
    p.instrument = i.id;
    return p;
  });
  return { format: i.format, version: i.version, id: i.id, revision: i.revision, name: i.name.trim(), kind: i.kind, source, presets };
}

export function parseInstrument(text: string): PortableInstrument {
  return checked(JSON.parse(text));
}

export function exportInstrument(i: PortableInstrument): string {
  return JSON.stringify(checked(structuredClone(i)));
}

function records(list: PortableInstrument[]): Map<string, PortableInstrument> {
  if (!Array.isArray(list)) throw new Error('Cannot read the instrument library.');
  const byId = new Map<string, PortableInstrument>();
  for (const item of list) {
    const i = checked(item);
    if (byId.has(i.id)) throw new Error(`Duplicate instrument ID: ${i.id}.`);
    byId.set(i.id, i);
  }
  return byId;
}

function readLibrary(raw: string | null) {
  return records(JSON.parse(raw ?? '[]'));
}

export function portableInstruments(): PortableInstrument[] {
  return [...readLibrary(localStorage.getItem(STORE)).values()];
}

let presetCache: { raw: string | null; data: Map<string, PortableInstrument> } | undefined;
setBundledPresets(id => {
  try {
    const raw = localStorage.getItem(STORE);
    if (presetCache?.raw !== raw) presetCache = { raw, data: readLibrary(raw) };
    return presetCache.data.get(id)?.presets ?? [];
  } catch { return []; }
});

function uses(p: Patch, id: string) {
  return p.modules.some(m => m.instrumentLink?.id === id);
}

export function deleteInstrument(id: string, projects: readonly Patch[]): void {
  const library = readLibrary(localStorage.getItem(STORE));
  const users = projects.filter(p => uses(p, id));
  if (users.length) throw new Error(`Still used by ${users.map(p => p.name).join(', ')}.`);
  if (!library.delete(id)) throw new Error('That user instrument is no longer in the library.');
  localStorage.setItem(STORE, JSON.stringify([...library.values()]));
}

type Choices = ReadonlyMap<string, 'incoming' | 'local' | 'both'>;
type Reassign = (project: Patch, next: PortableInstrument, previous: PortableInstrument) => Patch;
type Change = { before: Patch; after: Patch };

function merge(incoming: PortableInstrument, local: PortableInstrument, conflicts: string[], choices?: Choices) {
  const presets = new Map(local.presets.map(p => [key(p), p]));
  const taken = new Set([...presets.keys(), ...incoming.presets.map(key)]);
  for (const p of incoming.presets) {
    const old = presets.get(key(p));
    if (!old) { presets.set(key(p), p); continue; }
    if (JSON.stringify(old) === JSON.stringify(p)) continue;
    const choice = choices?.get(p.name);
    if (!choice) { conflicts.push(p.name); continue; }
    if (choice === 'incoming') presets.set(key(p), p);
    if (choice === 'both') {
      let n = 2, name: string;
      do {
        const suffix = ` ${n++}`;
        name = p.name.slice(0, PRESET_NAME_MAX - suffix.length).trimEnd() + suffix;
      } while (taken.has(name.toLowerCase()));
      taken.add(name.toLowerCase());
      presets.set(name.toLowerCase(), { ...p, name });
    }
  }
  const next = { ...incoming, revision: Math.max(local.revision + 1, incoming.revision), presets: [...presets.values()] };
  if (!revision(next.revision)) throw new Error('This instrument needs a new identity before another revision.');
  return next;
}

export function sampleNumbers(p: Patch, presets: readonly Preset[], nums: Set<number>): void {
  const samplers = new Set<number>();
  const add = (n?: number) => { if (n && Math.round(n) > 0) nums.add(Math.round(n)); };
  for (const m of p.modules) if (m.type === 'sampler') {
    samplers.add(m.id);
    add(m.params.sample ?? 1);
    add(m.paramsB?.sample);
  }
  if (!samplers.size) return;
  for (const m of p.modules) if (m.type === 'steps') {
    for (const pattern of [m, ...m.patterns ?? []]) for (const lock of pattern?.locks ?? [])
      if (lock.param === 'sample' && samplers.has(lock.module)) add(lock.value);
  }
  const card = presets.length && root(p);
  if (card) structureAndRows(p, card).rows.forEach((r, index) => {
    if (r.param === 'sample' && samplers.has(r.module)) for (const preset of presets) add(preset.values[index]);
  });
}

/** Samples occupy their own numbered slots. Never install or replace one as a side effect of opening a project. */
function samplesFor(instruments: readonly PortableInstrument[], patch?: Patch) {
  const nums = new Set<number>();
  if (patch) sampleNumbers(patch, [], nums);
  for (const i of instruments) sampleNumbers(i.source, i.presets, nums);
  if (!nums.size) return [];
  const have = loadLocalSamples();
  return [...nums].sort((a, b) => a - b).map(num => {
    const sample = have.find(s => s.num === num);
    if (!sample) throw new Error(`Install sample ${num} in this browser first.`);
    return sample;
  });
}

/** Test all replacements together, in order, on private project copies. The single store write
 * publishes the sources and their preset sets; saved songs stay references, not rewritten copies. */
function transaction(projects: readonly Patch[], reassign: Reassign) {
  const raw = localStorage.getItem(STORE), saved = localStorage.getItem(SAVED);
  const library = readLibrary(raw);
  const changed = new Map<Patch, Patch>();
  const errors: string[] = [];
  const installed: PortableInstrument[] = [];
  function install(next: PortableInstrument) {
    const previous = library.get(next.id);
    for (const before of projects) {
      const current = changed.get(before) ?? before;
      if (!uses(current, next.id)) continue;
      try {
        changed.set(before, reassign(changed.has(before) ? current : structuredClone(before), next, previous ?? next));
      } catch (e) { errors.push(`${before.name}: ${(e as Error).message}`); }
    }
    library.set(next.id, next);
    installed.push(next);
  }
  function finish(conflicts: readonly unknown[], patch?: Patch) {
    const affected: Change[] = Array.from(changed, ([before, after]) => ({ before, after }));
    let sampleStore: string | null = null;
    try {
      if (samplesFor(installed, patch).length) sampleStore = localStorage.getItem('matryoshka.samples');
    } catch (e) { errors.push((e as Error).message); }
    const blocked = errors.length > 0 || conflicts.length > 0;
    const text = !blocked && installed.length ? JSON.stringify([...library.values()]) : null;
    const snapshots = new Map(affected.map(({ before }) => [before, JSON.stringify(before)]));
    function commit() {
      if (blocked) throw new Error(errors.join('\n') || 'Resolve the conflicts first.');
      if (localStorage.getItem(STORE) !== raw || localStorage.getItem(SAVED) !== saved ||
          (sampleStore !== null && localStorage.getItem('matryoshka.samples') !== sampleStore) ||
          projects.some(p => snapshots.has(p) ? JSON.stringify(p) !== snapshots.get(p) : installed.some(i => uses(p, i.id))))
        throw new Error('The library or a project changed. Check the update again.');
      if (text !== null) localStorage.setItem(STORE, text);
    }
    return { affected, errors, commit };
  }
  return { library, install, finish, errors };
}

/** An existing ID is an explicit update, including when restoring an older file. To keep both
 * independent use forkInstrumentFile first. Names never select a replacement. */
export function planInstrumentSave(i: PortableInstrument, projects: readonly Patch[], reassign: Reassign, choices?: Choices) {
  const tx = transaction(projects, reassign);
  const incoming = checked(structuredClone(i)), local = tx.library.get(i.id);
  const conflicts: string[] = [];
  const instrument = local ? merge(incoming, local, conflicts, choices) : incoming;
  if (!conflicts.length) tx.install(instrument);
  return { instrument, conflicts, ...tx.finish(conflicts) };
}

type Bundle = { patch: Patch; instruments: PortableInstrument[] };
type Decision = { use: 'incoming' | 'local' | 'fork'; presets?: Choices };

function dependencies(patch: Patch, library: readonly PortableInstrument[], factory?: (id: string, revision: number) => boolean) {
  const needed = new Map<string, PortableInstrument>();
  for (const m of patch.modules) {
    const link = m.instrumentLink;
    if (!link) continue;
    if (m.type !== 'steps' || !validInstrumentId(link.id) || !revision(link.revision)) throw new Error('Invalid instrument link.');
    if (link.id.startsWith('f:')) {
      if (factory && !factory(link.id, link.revision)) throw new Error(`Missing factory instrument ${link.id}, revision ${link.revision}.`);
      continue;
    }
    const i = library.find(item => item.id === link.id);
    if (!i || i.revision !== link.revision) throw new Error(`Missing instrument ${link.id}, revision ${link.revision}.`);
    needed.set(i.id, i);
  }
  return [...needed.values()];
}

export function exportProject(patch: Patch, library: readonly PortableInstrument[] = portableInstruments()): string {
  const portable = portablePatch(patch, 'project');
  const instruments = dependencies(portable, library);
  const samples = samplesFor(instruments, portable);
  return JSON.stringify({ format: 'matryoshka-project', version: 1, patch: portable, instruments,
    samples: JSON.parse(serializeSamples(samples)) });
}

function matchesSample(local: LocalSample, incoming: LocalSample): boolean {
  return local.num === incoming.num && local.name === incoming.name && local.pieces.length === incoming.pieces.length &&
    local.pieces.every((piece, index) => {
      const other = incoming.pieces[index];
      // The FM-1 stamps a new write ID into each piece's header (D-1609).
      return piece.length === other.length && piece.every((byte, i) => (i >= 12 && i < 16) || byte === other[i]);
    });
}

export function parseProject(text: string, factory: (id: string, revision: number) => boolean = () => false): Bundle {
  const data = JSON.parse(text);
  if (data?.format !== 'matryoshka-project' || data.version !== 1) throw new Error('Not a supported project file.');
  const instruments = [...records(data.instruments).values()];
  if (!Array.isArray(data.patch?.modules)) throw new Error('Missing project patch.');
  const needed = dependencies(data.patch, instruments, factory);
  if (needed.length !== instruments.length) throw new Error('This file includes instruments the project does not use.');
  const patch = validatePatch(data.patch, DEFS);
  const samples = samplesFor(instruments, patch);
  const incoming = parseSamples(JSON.stringify(data.samples));
  if (!Array.isArray(data.samples) || data.samples.length !== samples.length || incoming.length !== samples.length ||
      !samples.every((sample, i) => matchesSample(sample, incoming[i])))
    throw new Error('Install the matching project samples first.');
  return { patch, instruments };
}

export function planProjectImport(bundle: Bundle, projects: readonly Patch[], reassign: Reassign, decisions?: ReadonlyMap<string, Decision>) {
  const tx = transaction(projects, reassign);
  const conflicts: { id: string; preset?: string }[] = [];
  let patch = structuredClone(bundle.patch);
  for (const incoming of dependencies(patch, bundle.instruments)) {
    const id = incoming.id, local = tx.library.get(id);
    if (!local) { tx.install(incoming); continue; }
    if (JSON.stringify(incoming) === JSON.stringify(local)) continue;
    const choice = decisions?.get(id);
    if (!choice) { conflicts.push({ id }); continue; }
    if (choice.use === 'fork') {
      const copy = forkInstrumentFile(incoming);
      for (const m of patch.modules) if (m.instrumentLink?.id === id) {
        m.instrumentLink.id = copy.id;
        m.instrumentLink.revision = copy.revision;
      }
      for (const a of patch.assemblies ?? []) if (a.instrument === id) a.instrument = copy.id;
      tx.install(copy);
      continue;
    }
    let next = local;
    if (choice.use === 'incoming') {
      const names: string[] = [];
      next = merge(incoming, local, names, choice.presets);
      if (names.length) { conflicts.push(...names.map(preset => ({ id, preset }))); continue; }
      tx.install(next);
    }
    try { patch = reassign(patch, next, incoming); }
    catch (e) { tx.errors.push(`${patch.name}: ${(e as Error).message}`); }
  }
  return { patch, conflicts, ...tx.finish(conflicts, patch) };
}
