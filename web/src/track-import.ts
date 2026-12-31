// SPDX-License-Identifier: GPL-3.0-only
// Bring the one track of a saved patch into another patch. Every module but Main comes along with its wiring, so the
// sound, its effects, patterns and locks stay whole. What both patches share (Main, its clock, song, morph, buttons and
// the custom tables) fits both or refuses the import: neither side may change what the other plays.
import {
  allModules, assembliesOf, assemblyOf, drawerOf, effectsOf, fixAssemblies, outputDrawer, parentOf, targetsOf, uniqueLabel,
} from './assembly';
import { collisions, renumber } from './drawer-align';
import { compactFactory } from './factory-instrument';
import { chainIns, rewire, sendMode } from './fx-drawer';
import { keyReach } from './key-routing';
import { lockPlan } from './locks';
import { MIDI_LEARN_MAX } from './midi-learn';
import { buttonLabel, DEFS, PANEL_BUTTONS } from './modules';
import {
  addModule, COMMENTS_MAX, ensureMain, FIXED_BUTTONS, hasMorph, loadClamps, moduleText, NOTES_MAX, processingOrder, sameEnd, SIDE_KEYS,
  trackName, usesInstanceSeed, validatePatch, type Endpoint, type ModuleInst, type Patch,
} from './patch';
import { payloadIs, withFactoryPatterns } from './pattern-store';
import { deviceView } from './poly';
import { SCALE_ADAPT, SCALE_BUILTIN, SCALE_CUSTOM_MAX, SCALE_POOL, scaleNotesUsed } from './scales';
import { COND_NEI, COND_NOT, patternName, patternOf, STEPS_RATE_HT, withoutLinks, type StepLock } from './track';
import { WT_BUILTIN, WT_CUSTOM_MAX } from './wt-custom';

export type ImportResult = { patch: Patch; warnings: string[] } | { refusal: string };

/** what stops an import: its message is the refusal the user reads */
class Refusal extends Error {}
const refuse = (why: string): never => { throw new Refusal(why); };

const only = (p: Patch, type: string): ModuleInst[] => p.modules.filter(m => m.type === type);
const mainOf = (p: Patch): ModuleInst => only(p, 'fm1')[0];
const locksOf = (p: Patch): StepLock[] => p.modules.flatMap(m => [m, ...m.patterns ?? []].flatMap(x => x?.locks ?? []));

/** `p` (changed in place) with every pattern inside and no link into an FM-1's store. A link left on a pattern that now
 *  holds another track would make the FM-1's SAVE write over the stored one, which other patches can use. */
function unlink(p: Patch, which: string, warnings: string[]): Patch {
  const links = Object.entries(mainOf(p).seq?.links ?? {}), steps = only(withFactoryPatterns(p), 'steps');
  if (!links.length) return p;
  const names = links.map(([k]) => patternName(Number(k), mainOf(p).seq?.names));
  const gone = names.filter((_, i) => {
    const k = Number(links[i][0]);
    const held = steps.some(m => k ? m.patterns?.[k - 1] : m.notes?.length || m.locks?.length);
    return steps.length && !held && !payloadIs(p, k, links[i][1].hash);
  });
  if (gone.length) refuse(`${gone.join(', ')} of the ${which} patch is only in an FM-1's pattern store, not in the patch. Open the patch from that FM-1 and save it, then import again.`);
  warnings.push(`The ${which} patch's links to patterns stored on the FM-1 (${names.join(', ')}) become copies inside this patch. The stored patterns stay as they are.`);
  return withoutLinks(p);
}

/** Main's note outputs: whatever they feed is played by the keys, not by a track */
const NOTE_PORTS = ['pitch', 'gate', 'vel'];

/** Give a patch from before Steps an empty track between the keys and everything they play. An allocator with one voice
 *  plays Main's pitch, gate and velocity cables as Main did: the last note, legato, with the bend. */
function addTrack(p: Patch): ModuleInst {
  const main = mainOf(p).id;
  const keys = p.cables.filter(c => c.from.module === main && c.from.port === 'keys');
  const mono = p.cables.filter(c => c.from.module === main && NOTE_PORTS.includes(c.from.port));
  if (!keys.length && !mono.length) refuse('Nothing in the saved patch plays notes, so there is no track to import.');
  const y = Math.max(...p.modules.map(m => m.y)) + 300;
  const track = addModule(p, DEFS.steps, 20, y), out = { module: track.id, port: 'keys' };
  const name = trackName(p.name);
  if (name) track.name = name;
  if (mono.length) {
    const alloc = addModule(p, DEFS.alloc, 340, y);
    alloc.params.voices = 1;
    for (const c of mono) c.from.module = alloc.id;
    p.cables.push({ from: { ...out }, to: { module: alloc.id, port: 'keys' } });
  }
  for (const c of keys) c.from = { ...out };
  p.cables.push({ from: { module: main, port: 'keys' }, to: { ...out } });
  return track;
}

/** what the keys play past every track */
const directKeys = (p: Patch): boolean => {
  const main = mainOf(p).id, steps = only(p, 'steps').map(m => m.id);
  return p.cables.some(({ from, to }) => from.module === main && (NOTE_PORTS.includes(from.port) ||
    from.port === 'keys' && !steps.some(id => keyReach(p, to.module).has(id))));
};

const cableSet = (p: Patch): string => p.cables.map(c => `${c.from.module}:${c.from.port}>${c.to.module}:${c.to.port}${c.side ?? ''}`).sort().join();

/** The saved patch's Output FX play one instrument, so they can go on in that instrument's drawer. Null when the same
 *  cables are not what that drawer would make. */
function intoInstrument(p: Patch): Patch | null {
  const q = structuredClone(p), d = outputDrawer(q)!, fx = effectsOf(q, d), first = new Set(allModules(q, fx[0]));
  const feeds = ([0, 1] as const).map(ch => q.cables.filter(c => !first.has(c.from.module) &&
    chainIns(fx[0], ch).some(e => sameEnd(e, c.to)) && (c.side ?? 'lr'[ch]) === 'lr'[ch]).map(c => c.from));
  const owners = new Set(feeds.flat().map(e => {
    let a = assemblyOf(q, e.module);
    for (let up = a; up; up = parentOf(q, up.id)) a = up;
    return a;
  }));
  const [inst] = owners;
  if (owners.size !== 1 || !inst || inst.chain) return null;
  let drawer = drawerOf(q, inst.id);
  if (drawer) {
    if (sendMode(drawer)) return null;
    drawer.children = [...drawer.children ?? [], ...fx.map(e => e.id)];
    q.assemblies = assembliesOf(q).filter(a => a !== d);
  } else {
    const jack = (ends: Endpoint[]) => inst.outputs.find(r => {
      const all = targetsOf(r);
      return all.length === ends.length && ends.every(e => all.some(t => sameEnd(t, e)));
    });
    const l = jack(feeds[0]), r = jack(feeds[1].length ? feeds[1] : feeds[0]);
    if (!l || !r) return null;
    drawer = d;
    Object.assign(d, { name: 'FX', label: `${inst.label} FX`, drawer: { taps: [l, r].map(({ module, port }) => ({ module, port })) } });
    inst.children = [...inst.children ?? [], d.id];
  }
  rewire(q, drawer);
  return cableSet(q) === cableSet(p) ? q : null;
}

/** Custom wavetables or scales join the open patch's four; the rows that choose one follow it to its new place. */
function mergeTables(p: Patch, src: Patch, key: 'wavetables' | 'scales', type: string, param: string, base: number, max: number, what: string): void {
  const had = p[key]?.length ?? 0, saved = src[key] ?? [];
  const tables: unknown[] = [...p[key] ?? []];
  const same = (a: unknown, b: unknown) => JSON.stringify(a) === JSON.stringify(b);
  const to = saved.map((t, i) => {
    let at = same(tables[i], t) ? i : tables.findIndex(x => same(x, t));
    if (at < 0) at = tables.push(t) - 1;
    return at;
  });
  if (tables.length > max) refuse(`Both patches use their own ${what}, more than the ${max} one patch holds.`);
  /** every setting that names a table, as a get / set pair */
  const rows = (q: Patch) => {
    const ids = new Set(only(q, type).map(m => m.id));
    return [
      ...only(q, type).flatMap(m => [m.params, m.paramsB ?? {}]).filter(x => param in x).map(x => [x, param] as const),
      ...locksOf(q).filter(l => l.param === param && ids.has(l.module)).map(l => [l as unknown as Record<string, number>, 'value'] as const),
    ].map(([o, k]) => ({ slot: Math.round(o[k]) - base, set: (i: number) => { o[k] = base + i; } })).filter(r => r.slot >= 0 && r.slot < max);
  };
  const missing = `A module chooses one of the ${what} that its patch does not have. Choose another one there first.`;
  if (rows(p).some(r => r.slot >= had && r.slot < tables.length) || rows(src).some(r => r.slot >= saved.length && r.slot < tables.length)) refuse(missing);
  if (to.some((at, i) => at !== i)) {
    // A control counts through the tables in order, so what it moves cannot take new places.
    const moved = only(src, type).some(m => src.midiLearn?.some(b => b.module === m.id && b.param === param) ||
      m.params[param] >= base && Object.entries({ ...m.map, ...m.inputMap }).some(([port, names]) =>
        names.includes(param) && src.cables.some(c => c.to.module === m.id && c.to.port === port)));
    if (moved) refuse(`A control moves through the saved patch's ${what}, and the open patch has others in their places.`);
    for (const r of rows(src)) if (r.slot < saved.length) r.set(to[r.slot]);
  }
  if (tables.length > had) Object.assign(p, { [key]: tables });
}

/** Songs and selected patterns belong to the whole patch: the open patch's lead. */
function mergeSong(p: Patch, src: Patch, track: ModuleInst, made: boolean, warnings: string[]): void {
  const main = mainOf(p), saved = mainOf(src).seq, theirs = saved?.songs ?? [], ours = main.seq?.songs ?? [];
  if (saved?.names !== main.seq?.names) {
    // (names are the whole patch's: they come over where the open patch has no pattern to rename)
    if (saved?.names && !ours.length && !only(p, 'steps').some(m => m.patterns?.length)) main.seq = { ...main.seq, names: saved.names };
    else if (saved?.names || track.patterns?.length) warnings.push(saved?.names
      ? 'The saved patch names its patterns as the TB-303 does (I-A1). Here they go by the open patch\'s names (P01), in the same order.'
      : 'The open patch names its patterns as the TB-303 does (I-A1). The saved patch\'s patterns (P01) take those names, in the same order.');
  }
  const name = (k: number) => patternName(k, main.seq?.names);
  if (only(p, 'steps').length && [track, ...track.patterns ?? []].some(x => x?.notes?.some(n => n.cond !== undefined && (n.cond & ~COND_NOT) === COND_NEI)))
    refuse('A note in the saved patch uses the NEI condition, which follows the track before it. In the open patch that is another track.');
  if (ours.some(s => s.length)) {
    if (theirs.some(s => s.length) && JSON.stringify(ours) !== JSON.stringify(theirs))
      refuse('Both patches have songs, and one patch can only keep one set. Clear the songs in one of them first.');
    // An entry lasts as long as its longest track (modules.ts stepsLead). Half ticks, as the engines count.
    const clocked = (q: Patch, m: ModuleInst) => !m.bypass && !q.cables.some(c => c.to.module === m.id && c.to.port === 'clk');
    const span = (m: ModuleInst, k: number) => {
      const { len, rate } = patternOf(m, k);
      return (Math.round(m.params.dir ?? 0) === 2 && len > 1 ? 2 * (len - 1) : len) * STEPS_RATE_HT[rate];
    };
    const tracks = only(p, 'steps').filter(m => clocked(p, m));
    const long = () => ours.flat().find(e => span(track, e.pat) > Math.max(0, ...tracks.map(m => span(m, e.pat))));
    if (tracks.length && clocked(src, track)) {
      while (made && track.params.len > 1 && long()) track.params.len--;
      const entry = long();
      if (entry) refuse(`The saved track is longer than the open patch's pattern ${name(entry.pat)}, so its song would slow down. Shorten the saved track's pattern first.`);
    }
    if (!made) warnings.push('The new track follows the open patch\'s songs, with its own pattern of each number.');
  } else if (theirs.some(s => s.length)) {
    main.seq = { ...main.seq, songs: theirs };
    warnings.push('The saved patch\'s songs come over. No song is started.');
  }
  const here = main.seq?.pattern ?? 0, there = saved?.pattern ?? 0;
  if (here !== there && [here, there].some(k => patternOf(track, k).own && k)) warnings.push(
    `The open patch stays on pattern ${name(here)}. The saved patch was on ${name(there)}: choose it to hear that one.`);
}

/** A button's job comes over where the open patch gives that button none. */
function mergeButtons(p: Patch, src: Patch, warnings: string[]): void {
  const main = mainOf(p), panel = main.panel ?? {}, from = mainOf(src).panel ?? {};
  const cabled = (q: Patch, b: string) => q.cables.some(c => c.from.module === mainOf(q).id && c.from.port === b);
  const job = (q: Patch, b: string) => !!mainOf(q).panel?.targets?.[b] || !!mainOf(q).panel?.pages?.[b]?.length;
  const lost: string[] = [], labels: string[] = [];
  for (const b of PANEL_BUTTONS) {
    const gate = cabled(src, b);
    const label = from.labels?.[b], used = cabled(p, b) || job(p, b);
    if (FIXED_BUTTONS.has(b) || !gate && !job(src, b)) {
      if (!label || label === panel.labels?.[b]) continue;
      if (used || panel.labels?.[b]) labels.push(`${buttonLabel(b)} "${label}"`);
      else main.panel = Object.assign(panel, { labels: { ...panel.labels, [b]: label } });
      continue;
    }
    if (used) {
      if (gate) refuse(`The ${buttonLabel(b)} button plays a part in both patches. Free it in one of them first.`);
      lost.push(buttonLabel(b));
      continue;
    }
    for (const k of ['toggle', 'on'] as const) panel[k] = [...(panel[k] ?? []).filter(x => x !== b), ...from[k]?.includes(b) ? [b] : []];
    for (const k of ['kinds', 'targets', 'pages', 'labels'] as const) {
      const all = { ...panel[k] } as Record<string, unknown>, own = from[k]?.[b];
      if (own === undefined) delete all[b];
      else all[b] = own;
      Object.assign(panel, { [k]: all });
    }
    main.panel = panel;
  }
  if (labels.length) warnings.push(`These button labels of the saved patch do not come over: ${labels.join(', ')}.`);
  if (lost.length) warnings.push(`${lost.join(' and ')} on the FM-1 ${lost.length > 1 ? 'keep their jobs' : 'keeps its job'} in the open patch. What the saved patch had there does not come over: use the new cards' own switches and pages.`);
}

/** the cables that close a loop: each one is a block late, so moving one would change the sound */
const loopCables = (p: Patch): string[] => [...processingOrder(deviceView(p).patch).feedback]
  .map(c => `${c.from.module}:${c.from.port}>${c.to.module}:${c.to.port}`);

function merge(destination: Patch, source: Patch): { patch: Patch; warnings: string[] } {
  const warnings: string[] = [];
  let patch = structuredClone(destination);
  let src: Patch;
  try {
    src = validatePatch(structuredClone(source), DEFS);
  } catch (e) {
    return refuse(`The saved patch cannot be read: ${(e as Error).message}.`);
  }
  const repairs = [...loadClamps(src), ...fixAssemblies(src, DEFS)];
  if (repairs.length) warnings.push(`The saved patch needed repairs: ${repairs.join('; ')}.`);
  ensureMain(src, DEFS);
  ensureMain(patch, DEFS);
  patch = unlink(patch, 'open', warnings);
  src = unlink(src, 'saved', warnings);
  const outs = only(src, 'output');
  if (!src.cables.some(c => outs.some(o => o.id === c.to.module))) refuse('Nothing in the saved patch is connected to its Output, so it makes no sound.');
  const steps = only(src, 'steps');
  if (steps.length > 1) refuse(`The saved patch has ${steps.length} tracks. Only a patch with one track can be imported.`);
  const made = !steps.length, track = steps[0] ?? addTrack(src);
  if (made) warnings.push('The saved patch had no Steps track. The new track is empty and plays its instrument. '
    + 'Its keys now pass through the track, which adds about 3 ms.');
  if (directKeys(src)) refuse('The keys play part of the saved patch without its track, so it is not one track. Connect that part to the Steps track first.');
  // Follow all cables, not just keys: Steps can play a voice with pitch and trigger directly.
  const audible = new Set(outs.map(o => o.id));
  for (const id of audible) for (const c of src.cables) if (c.to.module === id) audible.add(c.from.module);
  if (!audible.has(track.id)) refuse('The Steps track does not play anything connected to Output. Connect it to the instrument first.');

  const main = mainOf(patch), from = mainOf(src);
  if (main.params.limit || from.params.limit)
    refuse('A voice limit counts the voices of every track, so one track would cut the other. Set Main\'s limit to 0 in both patches first.');
  const fx = outputDrawer(patch);
  if (fx && effectsOf(patch, fx).length) refuse('The open patch has Output FX, which play for every track. Move them into an instrument\'s FX drawer first.');
  const controlled = [...src.midiLearn ?? [], ...locksOf(src)];
  if (controlled.some(b => b.module === from.id && b.param !== 'morph')) refuse('The saved patch controls a setting of Main, such as the tempo, that every track shares.');

  const morphs = (p: Patch) => hasMorph(p) || p.cables.some(c => c.to.module === mainOf(p).id) ||
    [...p.midiLearn ?? [], ...locksOf(p)].some(b => b.module === mainOf(p).id && b.param === 'morph');
  if (morphs(src)) {
    if (morphs(patch)) refuse('Both patches use the morph, and one patch has only one morph position.');
    main.params.morph = from.params.morph ?? 0;
    if (src.morphName) patch.morphName = src.morphName;
  }
  const learned = [...patch.midiLearn ?? [], ...src.midiLearn ?? []];
  if (new Set(learned.map(b => b.src)).size < learned.length) refuse('Both patches learned the same MIDI control. Forget it in one of them first.');
  if (learned.length > MIDI_LEARN_MAX) refuse(`Together the patches learned more than ${MIDI_LEARN_MAX} MIDI controls, the most one patch holds.`);

  if ((main.params.tempo ?? 120) !== (from.params.tempo ?? 120))
    warnings.push(`The new track plays at the open patch's tempo, ${main.params.tempo ?? 120} bpm. It was saved at ${from.params.tempo ?? 120} bpm.`);
  mergeSong(patch, src, track, made, warnings);
  if (deviceView(patch).groups.length && assembliesOf(src).some(a => a.poly?.flaws?.some(f => f.drift)))
    warnings.push('The drift of the saved patch\'s voices wanders as far as before, but not along the same path.');
  if (src.notes) {
    const notes = [patch.notes, `${src.name}: ${src.notes}`].filter(Boolean).join('\n\n');
    if (notes.length <= NOTES_MAX) patch.notes = notes;
    else warnings.push(`The saved patch's notes do not come over: with the open patch's they are longer than ${NOTES_MAX} characters.`);
  }
  if ((src.octave ?? 0) !== (patch.octave ?? 0))
    warnings.push(`The computer keyboard starts at the open patch's octave, ${patch.octave ?? 0}. The saved patch started at ${src.octave ?? 0}.`);
  mergeTables(patch, src, 'wavetables', 'wavetable', 'bank', WT_BUILTIN, WT_CUSTOM_MAX, 'custom wavetables');
  mergeTables(patch, src, 'scales', 'quant', 'scale', SCALE_BUILTIN, SCALE_CUSTOM_MAX, 'custom scales');
  if (scaleNotesUsed(patch.scales) > SCALE_POOL) refuse(`Together the custom scales have more than ${SCALE_POOL} notes, the most one patch holds.`);
  if ([patch, src].some(p => only(p, 'quant').some(m => Math.max(m.params.scale, m.paramsB?.scale ?? 0) >= SCALE_ADAPT)))
    warnings.push('An adapt scale follows the notes of every track, so it now hears both patches.');

  const own = outputDrawer(src);
  if (own) {
    const moved = effectsOf(src, own).length ? intoInstrument(src) : null;
    if (moved) {
      src = moved;
      warnings.push('The saved patch\'s Output FX move into its instrument\'s FX drawer. They sound the same.');
    } else {
      if (effectsOf(src, own).length) warnings.push('The saved patch\'s Output FX become cards on the canvas. They sound the same.');
      src.assemblies = assembliesOf(src).filter(a => a !== own);
    }
  }
  // Fixed Scales run on their cables (device-compile.ts), then each seeded module keeps the place it started from.
  src = compactFactory(src);
  deviceView(src).patch.modules.forEach((m, i) => { if (usesInstanceSeed(m.type)) m.seedIndex ??= i; });

  const ids = collisions(patch.modules, src.modules), asms = collisions(assembliesOf(patch), assembliesOf(src));
  ids.set(from.id, main.id);
  /** the patch with the track in it; `output`: the open patch's Output plays the track too, else it brings its own */
  const join = (output?: ModuleInst): { patch: Patch; warnings: string[] } | null => {
    const next = structuredClone(patch), add = structuredClone(src), map = new Map(ids), said: string[] = [];
    if (output) map.set(outs[0].id, output.id);
    renumber(add, map, asms);
    const loops = [...loopCables(next), ...loopCables(add)].sort().join();
    mergeButtons(next, add, said);
    const dy = 700 + Math.max(0, ...next.modules.map(m => m.y), ...assembliesOf(next).map(a => a.y), ...(next.comments ?? []).map(c => c.y + c.h))
      - Math.min(...add.modules.map(m => m.y), ...assembliesOf(add).map(a => a.y));
    for (const x of [...add.modules, ...assembliesOf(add), ...add.comments ?? []]) x.y += dy;
    const labels = assembliesOf(next).map(a => a.label);
    for (const a of assembliesOf(add)) if (!parentOf(add, a.id)) labels.push(a.label = uniqueLabel(labels, a.label));
    const came = add.modules.filter(m => m.type !== 'fm1' && !(output && m.type === 'output'));
    for (const m of came) if (m.trackKey !== undefined && next.modules.some(x => x.trackKey === m.trackKey)) {
      delete m.trackKey;
      said.push('Another track holds the black key the saved track was on, so the FM-1 gives the new track a free one.');
    }
    if (!output) for (const m of came) if (m.type === 'output' && !m.name) {
      const name = moduleText(`${src.name} out`);
      if (name) m.name = name;
    }
    next.modules.push(...came);
    next.cables.push(...add.cables);
    // (a drawer in front of the Output needs it to be the only one; an empty one holds nothing)
    const cards = [...assembliesOf(next).filter(a => output || a.id !== fx?.id), ...assembliesOf(add)];
    if (cards.length) next.assemblies = cards;
    else delete next.assemblies;
    if (add.midiLearn) next.midiLearn = [...next.midiLearn ?? [], ...add.midiLearn];
    for (const k of SIDE_KEYS) if (add[k]) {
      if (next[k]) said.push(`The sidebar's ${k === 'slackFrom' ? 'cable slack' : 'zoom'} slider keeps following the open patch, not the saved one.`);
      else next[k] = add[k];
    }
    if (add.comments) {
      const fresh = collisions(next.comments ?? [], add.comments);
      const all = [...next.comments ?? [], ...add.comments.map(c => ({ ...c, id: fresh.get(c.id) ?? c.id }))];
      next.comments = all.slice(0, COMMENTS_MAX);
      if (all.length > COMMENTS_MAX) said.push(`${all.length - COMMENTS_MAX} of the saved patch's comments do not come over: a patch holds ${COMMENTS_MAX}.`);
    }
    return loopCables(next).sort().join() === loops ? { patch: next, warnings: said } : null;
  };
  // One Output can serve both only when it plays both at one level and neither has a control on it.
  const outputs = [...outs, ...only(patch, 'output')], [out, mine] = outputs;
  const plain = outputs.length === 2 && outs.length === 1 && out.params.level === mine.params.level && !out.paramsB && !mine.paramsB
    && ![[src, out], [patch, mine]].some(([p, o]) => [...(p as Patch).midiLearn ?? [], ...locksOf(p as Patch)].some(b => b.module === (o as ModuleInst).id))
    && src.cables.some(c => c.to.module === out.id && c.to.port === 'r') === patch.cables.some(c => c.to.module === mine.id && c.to.port === 'r');
  let result = plain ? join(mine) : null;
  if (!result) {
    result = join() ?? refuse('The saved patch has a feedback loop that would run differently beside the open patch.');
    warnings.push('The new track has an Output card of its own, which keeps its saved level. If the two together distort, turn both Outputs down. '
      + 'Output FX work only with a single Output, so use the instruments\' FX drawers.');
  }
  warnings.push(...result.warnings);
  if (directKeys(patch)) warnings.push('While no track is armed, the keys play the open patch\'s instrument and the new track together. Arm one to play it alone.');
  const [locks, had, theirs] = [result.patch, patch, src].map(p => lockPlan(p, deviceView(p, true).patch)
    .reduce((n, t) => n + t.rows.length + t.pats.reduce((k, x) => k + x.locks.length, 0), 0));
  if (locks < had + theirs) refuse('Together the patches have more P-locks than one patch plays. Clear some in one of them first.');
  return { patch: result.patch, warnings };
}

export function importTrack(destination: Patch, source: Patch): ImportResult {
  try {
    return merge(destination, source);
  } catch (e) {
    if (e instanceof Refusal) return { refusal: e.message };
    throw e;
  }
}
