// SPDX-License-Identifier: GPL-3.0-only
import { allModules, assembliesOf, assemblyById, assemblyOf, descendants, exposePort, parentOf, reconcile, uniqueLabel } from './assembly';
import { drumRowNote } from './drum-rows';
import { instrumentRoute, replaceCard, type Route } from './groove-swap';
import { extractInstrument } from './instrument-extract';
import { keyReach, keyRouteError } from './key-routing';
import { DEFS, drumRowName } from './modules';
import {
  addModule, DRUM_ROWS, lockAllowed, safeValue, type InstrumentAddress, type InstrumentEdit, type ModuleInst,
  type ParkedMusic, type Patch,
} from './patch';
import type { PortableInstrument } from './portable-instrument';
import { fnv, structureOf } from './structure';
import { fixLocks, fixNotes, type Pattern } from './track';

type Assignment = { patch: Patch; parked: number } | { refusal: string };
interface Controls {
  modules: ModuleInst[];
  address(id: number, param: string): InstrumentAddress;
  resolve(address: InstrumentAddress, param: string): ModuleInst | undefined;
}

/** mt_runtime.h mt_order: explicit keys first, generated names next, then gaps in Steps order. */
function trackKeys(p: Patch): Map<number, number> {
  const tracks = p.modules.filter(m => m.type === 'steps'), keys = new Map<number, number>(), used = new Set<number>();
  let next = 1;
  for (const pass of ['saved', 'name', 'free']) for (const m of tracks) {
    if (keys.has(m.id)) continue;
    while (used.has(next)) next++;
    const key = pass === 'saved' ? (m.trackKey ?? -1) + 1 : pass === 'name' ? Number(/^TRACK ([1-9]|1[01])$/.exec(m.name ?? '')?.[1]) : next;
    if (key > 0 && key <= 11 && !used.has(key)) {
      used.add(key);
      keys.set(m.id, key);
    }
  }
  return keys;
}

/** Physical black key, one-based. Zero means the Steps module has no key. */
export function instrumentTrackKey(p: Patch, track: number): number {
  return trackKeys(p).get(track) ?? 0;
}

// Same aliases as mt_music.h. A custom name is a role too, never a hint to use its row number.
const aliases = new Map(Object.entries({
  BD: 'KICK', SD: 'SNARE', CP: 'CLAP', 'CP/MA': 'CLAP', CH: 'CL HAT', 'HI HAT 1': 'CL HAT', METAL: 'CL HAT',
  OH: 'OP HAT', 'HH 1 CL': 'OP HAT', 'LT/LC': 'LOW TOM', 'RS/CL': 'RIM', CB: 'COWBELL', 'MT/MC': 'MID TOM',
  'HT/HC': 'HI TOM', AC: 'ACCENT',
}));

/** Both sides must be unambiguous. Preserve the original key for an exact return even
 * if several rows play at that pitch, or two rows have the same role. */
function keyboard(p: Patch, route: Route | undefined) {
  const maps = p.modules.filter(m => m.type === 'drummap' && route?.members.has(m.id));
  const pitches = new Map<number, string>(), roles = new Map<string, number>();
  const layout: [number, string][] = [];
  for (const map of maps) for (let row = 0; row < DRUM_ROWS; row++) {
    if (!p.cables.some(c => c.from.module === map.id && (c.from.port === `g${row + 1}` || c.from.port === `v${row + 1}`))) continue;
    const note = drumRowNote(map, row), name = drumRowName(map.names, row).trim().toUpperCase();
    const role = aliases.get(name) ?? name;
    layout.push([note, role]);
    pitches.set(note, pitches.has(note) ? '' : role);
    roles.set(role, roles.has(role) ? -1 : note);
  }
  const exact = maps.length ? fnv(JSON.stringify([layout, p.modules.filter(m => route!.members.has(m.id)).map(m => m.type)])) : 'melody';
  return {
    exact,
    pitches,
    address(note: number): InstrumentAddress {
      const role = pitches.get(note);
      return { exact, role: role && roles.get(role) === note ? role : '' };
    },
    key(entry: ParkedMusic['notes'][number]): number | undefined {
      if (entry.exact === exact) return entry.hit.note;
      const key = roles.get(entry.role);
      if (entry.role && key !== undefined && key >= 0 && pitches.get(key) === entry.role) return key;
    },
  };
}

/** One map for locks and overrides. Match by module type, parameter and named role,
 * not card position. The fallback includes local wiring, so even repeated controls
 * can return to their original instrument after module ids have changed. */
function controls(p: Patch, route: Route): Controls {
  const byId = new Map(p.modules.map(m => [m.id, m]));
  const modules = [...route.members].map(id => byId.get(id)!);
  const index = new Map(modules.map((m, i) => [m.id, i]));
  const cables = p.cables.flatMap(({ from, to }) => index.has(from.module) && index.has(to.module)
    ? [`${index.get(from.module)}.${from.port}>${index.get(to.module)}.${to.port}`] : []);
  const labels = new Map<string, string>();
  for (const card of [route.card, ...descendants(p, route.card)]) for (const row of card.params) {
    const key = `${row.module}.${row.param}`;
    if (!labels.has(key)) labels.set(key, row.label.trim().toUpperCase());
  }
  const layout = fnv(JSON.stringify([modules.map(m => [m.type, m.name, m.names]), cables.sort(),
    [...labels].map(([key, name]) => [index.get(Number(key.split('.')[0])), key.slice(key.indexOf('.') + 1), name])]));
  const targets = new Map<string, ModuleInst | null>(), addresses = new Map<string, InstrumentAddress>();
  const kit = modules.some(m => m.type === 'drummap');
  for (const [i, m] of modules.entries()) for (const param of [...Object.keys(m.params), '$bypass']) {
    const key = `${m.id}.${param}`, name = labels.get(key) || m.name || '';
    // A Drum map's row number alone is never a musical role. Even identically
    // named OFF controls may time different drums on the next kit.
    const row = m.type === 'drummap' && /^(?:off|n)([1-8])$/.exec(param);
    const drum = row && drumRowName(m.names, Number(row[1]) - 1).toUpperCase();
    const role = JSON.stringify([kit, m.type, param, name, drum ? aliases.get(drum) ?? drum : '']);
    targets.set(role, targets.has(role) ? null : m);
    addresses.set(key, { role, exact: `${layout}:${i}` });
  }
  return {
    modules,
    address(id: number, param: string): InstrumentAddress {
      const address = addresses.get(`${id}.${param}`);
      if (!address) return { exact: '', role: '' };
      return targets.get(address.role) ? address : { exact: address.exact, role: '' };
    },
    resolve(address: InstrumentAddress, param: string): ModuleInst | undefined {
      const [graph, i] = address.exact.split(':');
      const m = graph === layout ? modules[Number(i)] : targets.get(address.role);
      if (m && (param === '$bypass' || DEFS[m.type]?.params.some(pd => pd.name === param))) return m;
    },
  };
}

function music(p: Patch, old: ModuleInst, from: Route | undefined, patch: Patch, steps: ModuleInst, to: Route): number | string {
  const before = keyboard(p, from), after = keyboard(patch, to);
  const pending = steps.parkedMusic;
  const parked: ParkedMusic = { notes: [], locks: [] };
  // The live pattern wins if a newly recorded note and a parked one would coincide.
  const notes = new Map<Pattern, Set<string>>();
  function place(entry: ParkedMusic['notes'][number]) {
    const k = entry.pattern, pattern = k ? steps.patterns?.[k - 1] : steps, pitch = after.key(entry);
    if (!pattern || pitch === undefined) return parked.notes.push(entry);
    let occupied = notes.get(pattern);
    if (!occupied) notes.set(pattern, occupied = new Set());
    const key = `${entry.hit.at}:${pitch}`;
    if (occupied.has(key)) return parked.notes.push(entry);
    occupied.add(key);
    (pattern.notes ??= []).push({ ...entry.hit, note: pitch });
  }
  if (before.exact !== after.exact || pending?.notes.length) {
    for (const [pattern, pat] of [steps, ...steps.patterns ?? []].entries()) {
      if (!pat?.notes) continue;
      const hits = pat.notes;
      delete pat.notes;
      for (const hit of hits) place({ pattern, hit, ...before.address(hit.note) });
    }
  }
  for (const entry of pending?.notes ?? []) place(entry);
  for (const pat of notes.keys()) {
    const fixed = fixNotes(pat.notes);
    if (fixed?.length !== pat.notes?.length) return 'The restored notes do not fit in this pattern.';
    pat.notes = fixed;
  }

  // removeModule has already removed every lock on the outgoing card. Rebind
  // only those locks, including motion points recorded by another track.
  let source: Controls | undefined, target: Controls | undefined;
  const changed = new Set<Pattern>();
  function bind(entry: ParkedMusic['locks'][number]) {
    const owner = entry.owner === undefined ? steps : patch.modules.find(m => m.type === 'steps' && m.id === entry.owner);
    const pat = entry.pattern ? owner?.patterns?.[entry.pattern - 1] : owner;
    const m = (target ??= controls(patch, to)).resolve(entry, entry.lock.param);
    const pd = m && DEFS[m.type].params.find(d => d.name === entry.lock.param);
    if (!pat || !m || !pd || !lockAllowed(pd, entry.lock.motion)) return parked.locks.push(entry);
    const l = entry.lock;
    if (pat.locks?.some(x => x.at === l.at && x.module === m.id && x.param === l.param &&
      (x.motion === undefined ? l.motion === undefined : l.motion !== undefined && (x.motion & 7) === (l.motion & 7)))) return parked.locks.push(entry);
    (pat.locks ??= []).push({ ...l, module: m.id });
    changed.add(pat);
  }
  if (from) for (const owner of p.modules) if (owner.type === 'steps') {
    for (const [pattern, pat] of [owner, ...owner.patterns ?? []].entries()) for (const l of pat?.locks ?? []) {
      if (!from.members.has(l.module)) continue;
      const { module, ...lock } = l;
      bind({ pattern, lock, ...(owner === old ? {} : { owner: owner.id }), ...(source ??= controls(p, from)).address(module, l.param) });
    }
  }
  for (const entry of pending?.locks ?? []) bind(entry);
  for (const pat of changed) {
    const fixed = fixLocks(pat.locks);
    if (fixed?.length !== pat.locks?.length) return 'The restored locks do not fit in this pattern.';
    pat.locks = fixed;
  }
  const count = parked.notes.length + parked.locks.length;
  if (count) steps.parkedMusic = parked;
  else delete steps.parkedMusic;
  return count;
}

/** extractInstrument retains module ids and gives loose voices and layers a
 * common root. Bring just that overlay into the project, not the audition lane. */
function groupLayers(p: Patch, source: Patch): Patch {
  const lane = source.modules.find(m => m.type === 'steps')!;
  const root = instrumentRoute(source, lane).route?.card;
  if (!root) return p;
  const existing = assemblyById(p, root.id);
  if (existing) {
    const ids = new Set(allModules(p, existing));
    if (allModules(source, root).every(id => ids.has(id))) return p;
  }
  const cards = assembliesOf(p);
  const card = { ...root, id: 1 + Math.max(0, ...cards.map(a => a.id)), label: uniqueLabel(cards.map(a => a.label), root.label) };
  const grouped = { ...p, assemblies: [...cards, card] };
  reconcile(grouped, card, DEFS);
  return grouped;
}

/** Assign to a Steps id, never a dense ordinal. The source and open patch are both read-only. */
export function assignInstrument(p: Patch, track: number, sound: PortableInstrument): Assignment {
  const old = p.modules.find(m => m.id === track && m.type === 'steps');
  if (!old) return { refusal: 'The track is no longer in this patch.' };
  const src = sound.source, lanes = src.modules.filter(m => m.type === 'steps');
  if (lanes.length !== 1) return { refusal: 'The instrument needs one performance input.' };
  const lane = lanes[0], incoming = instrumentRoute(src, lane), part = incoming.route;
  if (!part) return { refusal: incoming.info.refusal! };
  if (part.player !== lane || part.sends.length || src.modules.length !== part.members.size + 3 || incoming.info.drums !== (sound.kind === 'kit'))
    return { refusal: 'The instrument needs its own sound card, connected directly to Steps and Output.' };
  const reach = keyReach(p, track), chain = p.modules.filter(m => reach.has(m.id));
  let here = instrumentRoute(p, old);
  if (!here.route && (assemblyOf(p, track) || chain.some(m => m.type === 'alloc' || m.type === 'drummap'))) {
    const extracted = extractInstrument(p, track);
    if ('refusal' in extracted) return extracted;
    p = groupLayers(p, extracted.source);
    here = instrumentRoute(p, old);
    if (!here.route) return { refusal: here.info.refusal! };
  }
  const route = here.route;
  if (p.modules.some(m => m.seq?.links && Object.keys(m.seq.links).length))
    return { refusal: 'Open the patch with its stored patterns before changing instruments.' };
  const arps = chain.filter(m => m.type === 'arp'), harmonizers = chain.filter(m => m.type === 'harm');
  const [arp] = arps, [harm] = harmonizers;
  if (arps.length > 1 || harmonizers.length > 1 || arp && harm && !keyReach(p, harm.id).has(arp.id))
    return { refusal: 'The track has more than one note processor path.' };
  // Harm cannot directly play a Drum map. Keep it connected to Steps for a return to melodic keys.
  const feed = arp ?? (sound.kind === 'melodic' ? harm : undefined) ?? old;
  const result = replaceCard(p, old, src, lane, part, route, { feed, portable: true });
  if ('refusal' in result) return result;
  const { patch } = result, steps = patch.modules.find(m => m.id === track)!;
  const issue = keyRouteError(patch);
  if (issue) return { refusal: issue };
  const next = instrumentRoute(patch, steps);
  if (!next.route) return { refusal: next.info.refusal! };
  if (feed !== old && assemblyOf(patch, track)) {
    const targets = patch.cables.filter(c => c.from.module === feed.id && c.from.port === 'keys' && next.route!.members.has(c.to.module))
      .map(c => ({ ...c.to }));
    exposePort(next.route.card, 'out', track, 'keys');
    exposePort(next.route.card, 'in', targets[0].module, 'keys', targets.slice(1));
  }
  const parked = music(p, old, route, patch, steps, next.route);
  if (typeof parked === 'string') return { refusal: parked };
  steps.instrumentLink = { id: sound.id, revision: sound.revision, edits: [] };
  next.route.card.instrument = sound.id;
  return { patch, parked };
}

/** Create an empty track at a physical black key, with no music from the source. */
export function addInstrument(p: Patch, key: number, sound: PortableInstrument): Assignment {
  if (!Number.isInteger(key) || key < 1 || key > 11) return { refusal: 'Choose a black key from 1 to 11.' };
  if ([...trackKeys(p).values()].includes(key)) return { refusal: `Track ${key} already has a Steps module.` };
  const main = p.modules.find(m => m.type === 'fm1');
  if (!main) return { refusal: 'The patch needs Main.' };
  const draft = { ...p, modules: [...p.modules], cables: [...p.cables] };
  const y = Math.max(0, ...p.modules.map(m => m.y), ...p.assemblies?.map(a => a.y) ?? []) + 350;
  const steps = addModule(draft, DEFS.steps, 20, y);
  steps.trackKey = key - 1;
  steps.name = `TRACK ${key}`;
  draft.cables.push({ from: { module: main.id, port: 'keys' }, to: { module: steps.id, port: 'keys' } });
  return assignInstrument(draft, steps.id, sound);
}

function overrides(p: Patch, steps: ModuleInst, previous: PortableInstrument): InstrumentEdit[] | undefined {
  const lane = previous.source.modules.find(m => m.type === 'steps');
  const live = instrumentRoute(p, steps).route, base = lane && instrumentRoute(previous.source, lane).route;
  if (!base || !live) return;
  const current = controls(p, live), original = controls(previous.source, base), edits: InstrumentEdit[] = [];
  for (const m of current.modules) for (const param of [...Object.keys(m.params), '$bypass']) {
    const address = current.address(m.id, param), before = original.resolve(address, param);
    if (!before) return;
    const bypass = param === '$bypass', value = bypass ? Number(!!m.bypass) : m.params[param];
    if (value !== (bypass ? Number(!!before.bypass) : before.params[param])) edits.push({ ...address, param, value });
  }
  return edits;
}

/** Guided conversion links a matching design in place. It never moves a module,
 * replays a preset or touches the original keys, output or performance cables. */
export function linkInstrument(p: Patch, track: number, sound: PortableInstrument): Assignment {
  const part = extractInstrument(p, track);
  if ('refusal' in part) return part;
  const steps = part.source.modules.find(m => m.type === 'steps')!;
  const base = sound.source.modules.find(m => m.type === 'steps');
  const design = base && instrumentRoute(sound.source, base).route;
  const local = instrumentRoute(part.source, steps).route;
  if (!design || !local || part.kind !== sound.kind || structureOf(part.source, local.card) !== structureOf(sound.source, design.card))
    return { refusal: 'This track uses a different instrument design.' };
  const edits = overrides(part.source, steps, sound);
  if (!edits || design.members.size !== local.members.size) return { refusal: 'The controls or effects do not match this instrument unambiguously.' };
  const patch = structuredClone(groupLayers(p, part.source));
  const live = patch.modules.find(m => m.id === track)!;
  let root = assemblyOf(patch, local.members.values().next().value!);
  while (root) {
    const parent = parentOf(patch, root.id);
    if (!parent) break;
    root = parent;
  }
  if (!root) return { refusal: 'The sound needs an instrument card.' };
  live.instrumentLink = { id: sound.id, revision: sound.revision, edits };
  root.instrument = sound.id;
  return { patch, parked: (live.parkedMusic?.locks.length ?? 0) + (live.parkedMusic?.notes.length ?? 0) };
}

/** A manual decision can cross roles, but the row must be writable by this
 * kind of lock and able to hold the recorded value without clipping it. */
export function parkedLockTargets(p: Patch, track: number, index: number): { module: number; param: string; label: string }[] {
  const steps = p.modules.find(m => m.type === 'steps' && m.id === track);
  const lock = steps?.parkedMusic?.locks[index]?.lock;
  if (!steps || !lock) return [];
  const route = instrumentRoute(p, steps).route;
  if (!route) return [];
  return p.modules.flatMap(m => {
    if (!route.members.has(m.id) || m.type === 'alloc' || m.type === 'part') return [];
    const def = DEFS[m.type];
    return def.params.filter(pd => lockAllowed(pd, lock.motion) && !pd.fixed && lock.value >= pd.min && lock.value <= (pd.top ?? pd.max))
      .map(pd => ({ module: m.id, param: pd.name, label: `${m.name || def.label} #${m.id} · ${pd.name}` }));
  });
}

type Remap = { kind: 'note'; index: number; note: number } | { kind: 'lock'; index: number; module: number; param: string };

/** Put one explicitly chosen event back. Never overwrite a newer event at
 * the chosen position or discard another event to fit the pattern limit. */
export function remapParked(p: Patch, track: number, selection: Remap): Assignment {
  const steps = p.modules.find(m => m.type === 'steps' && m.id === track);
  const index = selection.index, music = steps?.parkedMusic;
  const note = selection.kind === 'note' ? music?.notes[index] : undefined;
  const lock = selection.kind === 'lock' ? music?.locks[index] : undefined;
  const k = note?.pattern ?? lock?.pattern;
  if (!steps || k === undefined || !Number.isInteger(index)) return { refusal: 'That event is no longer parked.' };
  if (selection.kind === 'note') {
    const route = instrumentRoute(p, steps).route;
    if (!route) return { refusal: 'Choose a playable instrument first.' };
    const keys = keyboard(p, route);
    if (!Number.isInteger(selection.note) || selection.note < 0 || selection.note > 127 ||
      keys.exact !== 'melody' && !keys.pitches.has(selection.note)) return { refusal: 'Choose a note this instrument plays.' };
  } else if (!parkedLockTargets(p, track, index).some(x => x.module === selection.module && x.param === selection.param))
    return { refusal: 'Choose a control that can play the recorded value.' };
  const patch = structuredClone(p), live = patch.modules.find(m => m.id === track)!;
  const owner = lock?.owner === undefined ? live : patch.modules.find(m => m.type === 'steps' && m.id === lock.owner);
  const pat = k ? owner?.patterns?.[k - 1] : owner;
  if (!pat) return { refusal: 'The original pattern is no longer on this track.' };
  const parked = live.parkedMusic!;
  if (selection.kind === 'note') {
    const notes = fixNotes([...(pat.notes ?? []), { ...note!.hit, note: selection.note }]);
    if (notes?.length !== (pat.notes?.length ?? 0) + 1) return { refusal: 'That note is already in this step or the pattern is full.' };
    pat.notes = notes;
    parked.notes.splice(index, 1);
  } else {
    const locks = fixLocks([...(pat.locks ?? []), { ...lock!.lock, module: selection.module, param: selection.param }]);
    if (locks?.length !== (pat.locks?.length ?? 0) + 1) return { refusal: 'This step already has that lock or the pattern is full.' };
    pat.locks = locks;
    parked.locks.splice(index, 1);
  }
  const count = parked.notes.length + parked.locks.length;
  if (!count) delete live.parkedMusic;
  return { patch, parked: count };
}

/** Refresh the sparse delta before saving, only against the revision the player actually edited. */
export function captureInstrumentEdits(p: Patch, track: number, previous: PortableInstrument): void {
  const steps = p.modules.find(m => m.id === track && m.type === 'steps'), link = steps?.instrumentLink;
  if (!steps || !link || previous.id !== link.id || previous.revision !== link.revision) return;
  const edits = overrides(p, steps, previous);
  if (edits) link.edits = edits;
}

/** Live refresh compares against the old design. On reopen, replay the saved delta instead. */
export function updateInstrument(p: Patch, track: number, previous: PortableInstrument | undefined, sound: PortableInstrument): Assignment {
  const old = p.modules.find(m => m.id === track && m.type === 'steps'), link = old?.instrumentLink;
  if (!old || !link || link.id !== sound.id || previous && (previous.id !== link.id || previous.revision !== link.revision))
    return { refusal: 'This track is linked to a different instrument or revision.' };
  const edits = previous ? overrides(p, old, previous) : link.edits;
  if (!edits) return { refusal: 'The previous design no longer matches this track.' };
  if (!edits.length) return assignInstrument(p, track, sound);
  // Apply edits before matching notes: a local Drum map edit changes the keyboard.
  const source = structuredClone(sound.source);
  const lane = source.modules.find(m => m.type === 'steps');
  const route = lane && instrumentRoute(source, lane).route;
  if (!route) return { refusal: 'The updated instrument needs one playable sound card.' };
  const current = controls(source, route);
  for (const edit of edits) {
    const m = current.resolve(edit, edit.param);
    if (!m) return { refusal: `The new design has no unambiguous match for the edited ${edit.param} control.` };
    if (edit.param === '$bypass') {
      if (edit.value) m.bypass = true;
      else delete m.bypass;
    } else {
      const pd = DEFS[m.type].params.find(d => d.name === edit.param)!;
      if (safeValue(pd, edit.value) !== edit.value) return { refusal: `The edited ${edit.param} value is outside the new range.` };
      m.params[edit.param] = edit.value;
    }
  }
  const result = assignInstrument(p, track, { ...sound, source });
  if ('patch' in result) captureInstrumentEdits(result.patch, track, sound);
  return result;
}
