// SPDX-License-Identifier: GPL-3.0-only
// One to four independent Steps tracks on one FM-1. Only instrument definitions are cached: each solve owns its patch.
import {
  allModules, assembliesOf, bypassAssembly, drawerOf, effectsOf, exposePort, insertAssembly, outsideCables,
  toDef, type AssemblyDef, type AssemblyInst,
} from './assembly';
import basicPoly from './assemblies/basic-poly.json';
import drumKit from './assemblies/drum-kit.json';
import monoLead from './assemblies/mono-lead.json';
import perun from './assemblies/perun-4.json';
import spokes from './assemblies/spokes-6.json';
import { factoryCompressorDef, factoryCompressorName } from './factory-compressor';
import { addDrawer, drawerOutput, insertEffect, removeDrawer, removeEffect } from './fx-drawer';
import { CORE_KITS, definition, factorySource, lightKit, wire } from './groove-kits';
import { foldScales } from './groove-lean';
import { addSharedEffects } from './groove-sends';
import { DEFS, SIDE_CC, SIDE_CHANNEL } from './modules';
import { addModule, MAX_PARTS, newPatch, sameEnd, validatePatch, type Cable, type ModuleInst, type Patch } from './patch';
import { cableBytes, DEVICE, deviceBudget, layout, overText, sideRecord, VERSION, type Budget } from './patchbin';
import { deviceView } from './poly';
import { FM1_PRESETS } from './presets';
import type { StepNote } from './track';

type Voice = number | null;
type Performance = { arp: boolean; harmony: boolean; sidechainOut: boolean; sidechainIn: boolean };
export type Instrument = Performance & { name: string; voices: Voice; fx: boolean; drums: boolean; factory: boolean; notes: string };
/** minVoices: the fewest voices asked for; 0: the builder's own start (startVoices) */
export type PartChoice = Partial<Performance> & { name: string; minVoices: number; keepFx: boolean };
export type PairResult = {
  patch: Patch | null; voices: Voice[]; effects: string; free: number; cpu: number; room: boolean;
  /** what each part kept of its own effects (null: it has none), and whether they share a delay and a reverb */
  drawers: (Drawer | null)[]; shared: boolean;
  reasons: string[]; changes: string[];
};

const notes: Record<string, string> = {
  'Briefcase 3': 'Includes all 16 external Matrix modules.',
  Scrounge: 'One Steps track plays the instrument’s Drum map instead of separate tracks and maps for each row.',
  '808 Kit': 'Uses the built-in Steps track and both Drum maps.',
  '909 Kit': 'Uses the built-in Steps track and all three Drum maps.',
  'Verona Drum 1': 'Keeps both Drum maps. Kick 53, snare 60, hat 62.',
  '8 Lire': 'Notes select fixed-pitch voices rather than changing pitch.',
  'Elvira 2': 'Notes select voices. The internal sequencers keep running.',
  'Meridian 8': 'Both mono outputs feed left and right.',
  'Light Kit': 'The kick, snare, clap, hats, Drum map and mixer from 4 Track Test.',
  'Spokes 6': 'The Drum map plays the percussion rows, not the extra tone or chord inputs.',
};

type Part = { def: AssemblyDef; source?: { patch: Patch; card: AssemblyInst } };
/** An instrument's drawer: whole, without the Delay and Reverb the parts share, or gone. */
export type Drawer = 'own' | 'inserts' | 'dry';
type Spec = Instrument & { initial: Voice; own: Part; inserts?: Part; dry?: Part };
const specs = new Map<string, Spec>();
let catalogue: Instrument[] | undefined;

function factoryPart(name: string, keep: Drawer = 'own'): Part {
  const { patch, card } = factorySource(name);
  if (keep !== 'own') {
    const drawer = drawerOf(patch, card.id)!;
    for (const effect of effectsOf(patch, drawer)) {
      const shared = patch.modules.some(m => effect.modules.includes(m.id) && (m.type === 'delay' || m.type === 'reverb'));
      if (keep === 'dry' || shared) removeEffect(patch, effect.id);
    }
    if (!effectsOf(patch, drawer).length) removeDrawer(patch, drawer.id);
  }
  return { def: toDef(patch, card), source: { patch, card } };
}

export function instruments(): readonly Instrument[] {
  if (catalogue) return catalogue;
  const list: Instrument[] = [];
  function add(name: string, own: Part) {
    const { modules, params, assemblies } = own.def;
    const initial = Math.max(0, ...modules.filter(m => m.type === 'alloc').map(m => m.params.voices)) || null;
    // The factory setting is a starting point, not the VOICES row's ceiling.
    let voices = initial;
    if (initial && initial > 1) {
      const alloc = modules.find(m => m.type === 'alloc' && m.params.voices === initial)!;
      voices = MAX_PARTS;
      for (const rows of [params, ...(assemblies ?? []).map(a => a.params)])
        for (const row of rows)
          if (row.module === alloc.id && row.param === 'voices' && row.top !== undefined) voices = Math.min(voices, row.top);
    }
    const drums = modules.some(m => m.type === 'drummap') && name !== '8 Lire' && name !== 'Elvira 2';
    const fx = !!own.source && !!drawerOf(own.source.patch, own.source.card.id);
    // A Drum map can take arpeggiated keys, but its rows select sounds, not pitches for a chord.
    const instrument = { name, voices, drums, fx, factory: !!own.source, notes: notes[name] ?? CORE_KITS[name]?.notes ?? '',
      arp: true, harmony: voices !== null, sidechainOut: drums, sidechainIn: true };
    specs.set(name, { ...instrument, initial, own });
    list.push(instrument);
  }
  for (const name of Object.keys(FM1_PRESETS)) add(name, factoryPart(name));
  add('Basic Poly', { def: definition(basicPoly) });
  add('Mono Lead', { def: definition(monoLead) });
  for (const name of Object.keys(CORE_KITS)) add(name, factoryPart(name));
  add('Light Kit', { def: lightKit() });
  add('Drum Kit', { def: definition(drumKit) });
  add('Perun 4', { def: definition(perun) });
  add('Spokes 6', { def: definition(spokes) });
  return catalogue = list;
}

/** A single factory part, wired exactly as in a group. No fit search: keep every effect and the stock voices. */
export function stockPart(name: string, arp: boolean): Patch | undefined {
  const group = prepare([{ name, arp, keepFx: true, minVoices: 0 }], false);
  if (typeof group === 'string' || !(group.parts[0].harmony || group.parts[0].drums)) return;
  return build(group, { mask: group.original, inserts: 0, shared: false, score: 0 }).set(group.stock, 'single', false);
}

/** The row wiring of a stock kit, before its module ids and pitches change. */
export function kitDefinition(name: string, label: string): AssemblyDef | undefined {
  const spec = specs.get(name);
  if (!spec?.drums) return;
  const def = spec.own.def, short = initials(name);
  // A swap label is checked against the actual keyboard by kitRoute. Otherwise
  // accept only a stock label (including the builder's numbered compact ones).
  if (label.includes('@') || [label, label.replace(/ \d+$/, '')].some(s => s === name || s === def.name) ||
    label === short || label.startsWith(short) && /^[2-4]$/.test(label.slice(short.length))) return def;
}

/** Builder labels can be compact or numbered. The library name survives both. */
export function partName(card: AssemblyInst): string | undefined {
  instruments();
  const matches = catalogue!.filter(s => specs.get(s.name)!.own.def.name === card.name);
  if (matches.length === 1) return matches[0].name;
  const label = card.label.replace(/ \d+$/, '');
  return (matches.length ? matches : catalogue!).find(s => card.label === s.name || label === s.name)?.name;
}

/** The factory's Main controls and its clock out to Arp, not extra modulation a player has patched in. */
export function partControl(name: string | undefined, members: Set<number>, cable: Cable, panel: boolean): boolean {
  const source = name && specs.get(name)?.own.source;
  if (!source) return false;
  const ids = allModules(source.patch, source.card);
  const id = ids[[...members].indexOf(panel ? cable.to.module : cable.from.module)];
  const external = source.patch.modules.find(m => m.type === (panel ? 'fm1' : 'arp'));
  return source.patch.cables.some(c => c.from.port === cable.from.port && c.to.port === cable.to.port &&
    c.from.module === (panel ? external?.id : id) && c.to.module === (panel ? id : external?.id));
}

type Role = 'drums' | 'fills' | 'touch' | 'bass' | 'lead' | 'pad';
function roles(parts: Spec[]): Role[] {
  const bass = (s: Spec) => s.name === 'Silver Box' ? 5 : s.name === 'Monolith D' ? 4 : s.name === 'Shush 101' ? 3
    : s.name === 'Mono Lead' ? 0 : s.voices === 1 ? 2 : 1;
  const pitched = parts.filter(s => !s.drums && s.voices !== null);
  const low = pitched.length > 1 ? parts.indexOf(pitched.reduce((a, b) => bass(a) >= bass(b) ? a : b)) : -1;
  const firstDrums = parts.findIndex(s => s.drums);
  return parts.map((s, i) => {
    if (s.drums) return i === firstDrums ? 'drums' : 'fills';
    if (s.voices === null) return 'touch';
    if (i === low) return 'bass';
    return s.voices >= 3 ? 'pad' : low >= 0 || s.name === 'Mono Lead' ? 'lead' : 'bass';
  });
}

const n = (at: number, len: number, note: number, vel = 100): StepNote => ({ at, len, note, vel });
function groove(role: Role, s: Spec, voices: Voice, short: boolean): StepNote[] {
  if (role === 'bass') return short ? [n(0, 3, 33), n(8, 3, 40)]
    : [n(0, 2, 33, 108), n(3, 1, 33, 90), n(6, 1, 45), n(8, 2, 33, 108), n(11, 1, 40, 90), n(12, 2, 31), n(14, 1, 33, 90)];
  if (role === 'lead') return short ? [n(2, 4, 64), n(12, 3, 69)]
    : [n(0, 3, 76), n(3, 1, 74, 90), n(4, 2, 72), n(6, 2, 69, 90), n(8, 4, 72), n(12, 2, 76, 95), n(14, 2, 79)];
  if (role === 'pad') return [57, 60, 64, 67].slice(0, Math.min(short ? 2 : 4, voices!)).map(k => n(0, 15, k, 84));
  const { n1: kick, n2, n3, n4, n5, n6 } = s.own.def.modules.find(m => m.type === 'drummap')!.params;
  if (role === 'touch') return short ? [n(1, 6, kick), n(9, 6, n3)] : [n(0, 6, kick), n(6, 2, n3), n(8, 4, n4), n(12, 4, n2)];
  const sn = s.name.startsWith('Verona') ? n5 : n2;
  const hat = s.name.startsWith('Verona') ? n6 : s.name === 'Meridian 8' || s.name === 'Spokes 6' ? n3 : n4;
  if (role === 'fills') return short ? [n(4, 1, sn), n(14, 1, hat)]
    : [n(2, 1, hat, 83), n(5, 1, sn), n(7, 1, hat, 91), n(10, 1, hat, 79), n(11, 1, kick, 102), n(13, 1, sn), n(15, 1, hat, 94)];
  return short ? [n(0, 1, kick, 115), n(4, 1, sn, 105), n(8, 1, kick, 115), n(14, 1, hat, 90)] : [
    ...[0, 4, 8, 12].map(t => n(t, 1, kick, 115)), ...[4, 12].map(t => n(t, 1, sn, 105)),
    ...[0, 2, 4, 6, 8, 10, 12, 14].map(t => n(t, 1, hat, t % 4 ? 76 : 87)),
  ].sort((a, b) => a.at - b.at || a.note - b.note);
}

const patchNames: Record<string, string> = {
  'Monolith D': 'Mono D', 'Verona Drum 1': 'Verona', 'Oracle V': 'Oracle', 'Silver Box': 'Silver', 'Basic Poly': 'Basic',
  'Mono Lead': 'Lead', 'Expander S': 'Expander', 'Sallen 20': 'Sallen', 'Briefcase 3': 'Case 3', 'Meridian 8': 'Meridian',
  'Shush 101': 'Shush', 'Vernon 100': 'Vernon', 'Light Kit': 'Lite Kit', 'Algo Four': 'Algo',
};
const initials = (name: string) => name.includes(' ') ? name.split(' ').map(w => /^\d+$/.test(w) ? w : w[0]).join('') : name.slice(0, 3);
type Group = {
  parts: Spec[]; choices: PartChoice[]; names: string[]; labels: string[]; jobs: Role[];
  stock: Voice[]; minimum: Voice[]; original: number; required: number;
};
// One bit per part, not per instrument: identical cards can have different protected drawers. `inserts`: the parts that
// send to the shared Delay and Reverb in place of their own and keep their other effects.
type Fx = { mask: number; inserts: number; shared: boolean; score: number };
const keeps = (fx: Fx, i: number) => !!(fx.mask & (1 << i));
const drawerFor = (fx: Fx, i: number): Drawer => keeps(fx, i) ? 'own' : fx.inserts & (1 << i) ? 'inserts' : 'dry';
type Pattern = 'full' | 'sparse' | 'single';
type SetVariant = (voices: Voice[], pattern: Pattern, compact: boolean) => Patch;
type Candidate = { set: SetVariant; budget: () => Budget; tops: (voices: Voice[]) => void };
/** What the FM-1 cannot do. The CPU estimate is no part of it: it reads high, and the voices are the player's to risk. */
const barred = (b: Budget) => b.over.filter(i => i.key !== 'cpu');
// A smaller pattern or shorter label can still fix the byte count.
const cannotPlay = (b: Budget) => b.playbackLines.wtSine || b.over.some(i => i.key !== 'bytes' && i.key !== 'cpu');

/** Keep an existing factory receiver or add just that effect, never a compressor on the shared mix. */
function receiver(p: Patch, card: AssemblyInst, output: number, name: string): ModuleInst {
  const drawer = addDrawer(p, card.id);
  const effects = effectsOf(p, drawer);
  const last = effects[effects.length - 1];
  if (last) {
    const dyn = p.modules.find(m => last.modules.includes(m.id) && m.type === 'dyn' && m.params.sidesrc === 1
      && m.params.sidech === SIDE_CHANNEL && m.params.sidemsg === SIDE_CC);
    if (dyn) return dyn;
  } else {
    // An empty mono drawer uses Output's left-to-right normal. The other instrument can occupy R, so
    // restore both destinations before the effect takes over (including every voice in a kit's tap).
    for (const end of drawerOutput(p, card.id, 1)) {
      if (!p.cables.some(c => c.to.module === output && c.to.port === 'r' && sameEnd(c.from, end)))
        wire(p, end.module, end.port, output, 'r');
    }
  }
  const effect = insertEffect(p, drawer, { def: factoryCompressorDef() });
  effect.label = factoryCompressorName(name);
  bypassAssembly(p, effect, true);
  return p.modules.find(m => m.id === effect.modules[0])!;
}

/** Build the wiring once per effects choice. Adjust notes, labels and voices in place during the search. */
function build({ parts, choices, names, labels, jobs }: Group, fx: Fx): Candidate {
  const p = newPatch(DEFS, parts.map(s => patchNames[s.name] ?? s.name).join(' + '));
  const [main, out] = p.modules;
  main.params.tempo = 120;
  out.params.level = .5 / parts.length;
  out.x = 2200;
  out.y = 550;
  const requested: ModuleInst[] = [];
  const refs = parts.map((s, i) => {
    const choice = choices[i];
    const drawer = s.fx ? drawerFor(fx, i) : 'own';
    const { def, source } = s[drawer] ??= factoryPart(s.name, drawer);
    const y = 40 + i * 1450, start = p.modules.length;
    const card = insertAssembly(p, DEFS, def, 1280, y);
    const inside = p.modules.slice(start);
    const embedded = inside.find(m => m.type === 'steps');
    const track = embedded ?? addModule(p, DEFS.steps, 20, y);
    Object.assign(track.params, { len: 16, rate: 4, gate: .25 });
    delete track.patterns;
    wire(p, main.id, 'keys', track.id, 'keys');
    let player = track;
    for (const type of ['harm', 'arp']) {
      if (!(type === 'harm' ? choice.harmony : choice.arp)) continue;
      const processor = addModule(p, DEFS[type], type === 'harm' ? 450 : 830, y);
      processor.bypass = true;
      requested.push(processor);
      if (embedded) {
        // The 808 and 909 keep Steps inside the kit. Take its keys out to Arp and return to every map.
        const targets = p.cables.filter(c => c.from.module === track.id && c.from.port === 'keys');
        for (const c of targets) c.from.module = processor.id;
        exposePort(card, 'out', track.id, 'keys');
        exposePort(card, 'in', targets[0].to.module, 'keys', targets.slice(1).map(c => c.to));
      }
      wire(p, player.id, 'keys', processor.id, 'keys');
      player = processor;
    }
    const sc = choice.sidechainOut ? addModule(p, DEFS.nout, 1810, y) : undefined;
    const factoryOut = sc && source?.patch.modules.find(m => m.type === 'nout' && m.name === 'SC OUT');
    if (sc) {
      sc.name = 'SC OUT';
      sc.bypass = true;
      requested.push(sc);
      if (!factoryOut) {
        // The groove's kick is always the first map's first row, including General MIDI kits (note 36).
        const map = inside.find(m => m.type === 'drummap')!;
        for (const [port, input] of [['g1', 'gate'], ['v1', 'vel']]) {
          exposePort(card, 'out', map.id, port);
          wire(p, map.id, port, sc.id, input);
        }
      }
    }
    if (source) {
      // toDef orders the modules as allModules does. Keep the factory audio and panel routes, not its players.
      const src = source.patch;
      const fresh = new Map(allModules(src, source.card).map((id, j) => [id, inside[j].id]));
      // Io 4 and Shush 101 clock the Arpeggiator from their own oscillator.
      const arp = choice.arp && src.modules.find(m => m.type === 'arp');
      if (arp) fresh.set(arp.id, player.id);
      // Reuse both factory kick feeds: the 808 and 909 send the sampled level, including accents.
      if (sc && factoryOut) fresh.set(factoryOut.id, sc.id);
      if (s.name === 'Briefcase 3') for (const old of src.modules) if (old.type === 'matrix') {
        const m = addModule(p, DEFS.matrix, 2650 + old.x, y + old.y);
        Object.assign(m, structuredClone(old), { id: m.id, x: m.x, y: m.y });
        fresh.set(old.id, m.id);
      }
      const output = src.modules.find(m => m.type === 'output')!, panel = src.modules.find(m => m.type === 'fm1')!;
      const outgoing: Cable[] = [];
      for (const c of outsideCables(src, source.card)) {
        const from = fresh.get(c.from.module), to = fresh.get(c.to.module);
        if (from && to) {
          const cable = wire(p, from, c.from.port, to, c.to.port, c.side);
          if (c.gain !== undefined) cable.gain = c.gain;
        } else if (from && c.to.module === output.id) outgoing.push(c);
        else if (to && c.to.port === 'keys') {
          if (to !== track.id) wire(p, player.id, 'keys', to, 'keys');
        } else if (to && c.from.module === panel.id) wire(p, main.id, c.from.port, to, c.to.port);
      }
      const mono = !outgoing.some(c => c.to.port === 'r');
      for (const c of outgoing) {
        const from = fresh.get(c.from.module)!;
        wire(p, from, c.from.port, out.id, c.to.port, c.side);
        if (mono) wire(p, from, c.from.port, out.id, 'r');
      }
    } else {
      wire(p, player.id, 'keys', card.inputs.find(r => r.port === 'keys')!.module, 'keys');
      for (const side of ['l', 'r']) wire(p, card.outputs[0].module, card.outputs[0].port, out.id, side);
    }
    if (choice.sidechainIn) requested.push(receiver(p, card, out.id, s.name));
    const alloc = inside.find(m => m.type === 'alloc' && m.params.voices === s.initial);
    return { card, track, alloc };
  });
  if (fx.shared) {
    const short = parts.map(s => patchNames[s.name] ?? s.name);
    addSharedEffects(p, refs.map(({ card }, i) => {
      const count = short.slice(0, i + 1).filter(name => name === short[i]).length;
      return { card, label: short[i] + (count > 1 ? ` ${count}` : '') };
    }), main, out);
  }
  validatePatch(p, DEFS);
  if (p.modules.length > DEVICE.modules) foldScales(p);
  const setters = refs.map(({ card, track, alloc }, i) => {
    return (voices: Voice, pattern: Pattern, shorten: boolean, role: Role, repeat: number) => {
      card.label = shorten ? labels[i] : names[i];
      if (alloc && voices !== null) alloc.params.voices = voices;
      track.name = role.toUpperCase() + (repeat ? ` ${repeat + 1}` : '');
      track.notes = groove(role, parts[i], voices, pattern !== 'full');
      if (pattern === 'single') {
        const step = Math.floor(16 / parts.length);
        track.notes = [{ ...track.notes[0], at: i * step, len: Math.min(step, 6) }];
      } else if (repeat) {
        // Answer the first line between its hits. Keep Drum map pitches intact.
        for (const note of track.notes) {
          note.at = (note.at + 3 * repeat) % 16;
          note.len = Math.min(note.len, 16 - note.at);
          if (role === 'lead' || role === 'pad') note.note += repeat === 1 ? -12 : 12;
        }
        track.notes.sort((a, b) => a.at - b.at || a.note - b.note);
      }
    };
  });
  const set: SetVariant = (voices, pattern, compact) => {
    const counts: Partial<Record<Role, number>> = {};
    setters.forEach((set, i) => {
      const role = jobs[i] === 'pad' && voices[i] === 1 ? 'lead' : jobs[i];
      const repeat = counts[role] ?? 0;
      set(voices[i], pattern, compact, role, repeat);
      counts[role] = repeat + 1;
    });
    return p;
  };
  // Switching on a processor can change both CPU cost and the two-core buffer plan on reload.
  // Reject a wavetable substitution in either state. Leave every switch off on return.
  function budget() {
    const saved = deviceBudget(p, 1);
    if (!requested.length || cannotPlay(saved)) return saved;
    for (const m of requested) delete m.bypass;
    const active = deviceBudget(p, 1);
    for (const m of requested) m.bypass = true;
    return cannotPlay(active) || active.cpu.use > saved.cpu.use ? active : saved;
  }
  /** After the search: each VOICES row goes as high as the FM-1's memory lets it, whatever the CPU estimate says. */
  function tops(voices: Voice[]) {
    refs.forEach(({ alloc }, i) => {
      if (!alloc) return;
      const rows = assembliesOf(p).flatMap(a => a.params.filter(r => r.module === alloc.id && r.param === 'voices'));
      const most = Math.min(MAX_PARTS, ...rows.map(r => r.top ?? MAX_PARTS)), start = voices[i]!;
      let top = most;
      for (; top > start; top--) {
        alloc.params.voices = top;
        if (!cannotPlay(budget())) break;
      }
      alloc.params.voices = start;
      if (top < most) for (const r of rows) r.top = top;
    });
  }
  return { set, budget, tops };
}

/** The editor counts the smallest representation. The default writer may keep an older, larger one. */
function freeBytes(p: Patch): number {
  const w = layout(p);
  return DEVICE.bytes - Math.max(w.need, w.size + w.reserve);
}

function options({ original, required, parts }: Group): Fx[] {
  const fx: Fx[] = [];
  for (let mask = 0; mask <= original; mask++) {
    if ((mask & original) !== mask || (mask & required) !== required) continue;
    const lost = parts.filter((s, i) => s.fx && !(mask & (1 << i))).length;
    fx.push({ mask, inserts: 0, shared: false, score: !lost ? 5 : mask ? 5 - lost : 0 });
  }
  // One Delay and one Reverb for every part come before dropping anyone's drawer (4 at most), with the other effects or not.
  if (parts.length > 1) {
    const inserts = original & ~required;
    fx.push({ mask: required, inserts, shared: true, score: 4.5 });
    if (inserts) fx.push({ mask: required, inserts: 0, shared: true, score: 4.25 });
  }
  return fx.sort((a, b) => b.score - a.score);
}

/** Walk voice counts in place. Feasibility starts at the floor, ranking starts at the original voices.
 * CPU can depend on the two-core schedule, so a miss at one count never rules out another. */
type Visit = (voices: Voice[], balance: number) => boolean;
function visitVoices(group: Group, ascending: boolean, visit: Visit, skip?: (bestBalance: number) => boolean): boolean {
  const { stock, minimum } = group;
  const voices = stock.slice();
  function walk(i: number, least: number, total: number): boolean {
    if (i === stock.length) return visit(voices, 40 * least + 10 * total);
    const max = stock[i] ?? 1, min = minimum[i] ?? 1;
    for (let j = 0; j <= max - min; j++) {
      const count = ascending ? min + j : max - j;
      const fraction = count / max;
      const next = Math.min(least, fraction), sum = total + fraction;
      // No remaining part can keep more than its original share.
      if (skip && skip(40 * next + 10 * (sum + (stock.length - i - 1)))) break;
      voices[i] = stock[i] === null ? null : count;
      if (walk(i + 1, next, sum)) return true;
    }
    return false;
  }
  return walk(0, 1, 0);
}

/** For larger groups, rank a balanced path first: remove one voice from the part that can
 * spare the largest fraction, never below its floor. A path miss is not a proof of failure. */
function balancedVoices({ stock, minimum }: Group, visit: Visit, skip: (balance: number) => boolean) {
  const voices = stock.slice();
  for (;;) {
    let least = 1, total = 0, spare = -1, drop = -1;
    for (let i = 0; i < stock.length; i++) {
      const count = voices[i] ?? 1, max = stock[i] ?? 1;
      least = Math.min(least, count / max);
      total += count / max;
      if (count > (minimum[i] ?? 1) && (count - 1) / max > spare) {
        spare = (count - 1) / max;
        drop = i;
      }
    }
    const balance = 40 * least + 10 * total;
    if (skip(balance) || visit(voices, balance) || drop < 0) return;
    voices[drop] = voices[drop]! - 1;
  }
}

const patternScore = { full: 100, sparse: 0, single: -100 };
type Fit = {
  set: SetVariant; tops: Candidate['tops']; fx: Fx; pattern: Pattern; compact: boolean; voices: Voice[];
  free: number; cpu: number; room: boolean; score: number;
};

/** The voices a poly instrument starts with where the CPU estimate has no room for all of its own: five for the only one
 * (a four-note chord and one note fading), three each for more. The FM-1's VOICES row still goes higher (tops). */
const startVoices = (parts: Spec[]): number => parts.filter(s => (s.voices ?? 0) > 1).length > 1 ? 3 : 5;

/** `lean`: down to one voice where no number was asked for, for a group that does not fit the memory otherwise */
function prepare(choices: PartChoice[], lean: boolean): Group | string {
  if (choices.length < 1 || choices.length > 4) return 'Choose one to four instruments for one FM-1.';
  instruments();
  const parts: Spec[] = [], names: string[] = [], labels: string[] = [];
  let original = 0, required = 0;
  for (const [i, choice] of choices.entries()) {
    const s = specs.get(choice.name);
    if (!s) return `Unknown instrument: ${choice.name}.`;
    if (!Number.isInteger(choice.minVoices) || choice.minVoices < 0)
      return `${s.name}: choose a whole number of voices.`;
    if (choice.minVoices > (s.voices ?? 1))
      return s.voices ? `${s.name}: maximum voices ${s.voices}.` : `${s.name} has fixed voices.`;
    if (choice.harmony && !s.harmony)
      return `${s.name}: Harmony needs a pitched instrument, not a Drum map.`;
    if (choice.sidechainOut && !s.sidechainOut)
      return `${s.name}: Sidechain Out needs a drum instrument with a kick row.`;
    if (s.fx) {
      original |= 1 << i;
      if (choice.keepFx) required |= 1 << i;
    }
    const count = parts.filter(p => p === s).length + 1;
    names.push(s.name + (count > 1 ? ` ${count}` : ''));
    const base = initials(s.name);
    let label = base;
    for (let j = 2; labels.includes(label); j++) label = base + j;
    labels.push(label);
    parts.push(s);
  }
  const stock = parts.map((p, i) => p.initial === null ? null : Math.max(p.initial, choices[i].minVoices));
  const minimum = stock.map((v, i) => v === null ? null : choices[i].minVoices || (lean ? 1 : Math.min(v, startVoices(parts))));
  return { parts, choices, names, labels, jobs: roles(parts), stock, minimum, original, required };
}

/** With one note per track, group records are fixed size and lowering VOICES can only add a cap.
 * Check both label sets: shortening a name can lose a reference in the binary's text table. */
function minimumBytes(set: SetVariant, stock: Voice[], threshold: number): number {
  const short = layout(set(stock, 'single', true)).need;
  return short <= threshold ? short : Math.min(short, layout(set(stock, 'single', false)).need);
}

function fixedOver(budget: Budget): boolean {
  return budget.over.some(i => i.key === 'cables' || i.key === 'modules' || i.key === 'poly'
    || i.key === 'arps' || i.key === 'harms' || i.key === 'tracks');
}

/** FX can replace many cables to Output with a single pair. Never reject other routings by
 * the dry cable count alone. Everything before the taps stays, including the device pages:
 * adding more texts to the shared table cannot shrink the total cost of the original texts.
 * Allow every internal cable its shortest form, no side section and no output cables at all.
 * A requested receiver can be replaced by a factory compressor, so skip this bound then. */
function impossibleDry(group: Group, { set }: Candidate): boolean {
  if (group.required || group.choices.some(c => c.sidechainIn)) return false;
  const p = set(group.stock, 'single', true);
  const view = deviceView(p, true);
  const { patch, groups } = view;
  if (groups.length > DEVICE.poly || patch.modules.length > DEVICE.modules) return true;
  const out = p.modules[1].id;
  let internal = 0;
  for (const c of patch.cables) if (c.to.module !== out) internal++;
  if (internal > DEVICE.cables) return true;
  // Only the slim and newer encodings can carry an FX drawer. Give a different cable
  // grouping and all changes to side/gain records the benefit of the doubt.
  const slack = cableBytes(patch, VERSION) - 2 * internal + sideRecord(patch, groups, VERSION).length;
  for (const compact of [true, false]) {
    const w = layout(set(group.stock, 'single', compact), view);
    if (w.need <= DEVICE.bytes || Math.min(w.slim, w.labels, w.tabled) - slack <= DEVICE.bytes) return false;
  }
  return true;
}

/** Only existence matters here. Do not rank, materialize a voice grid, or build another patch after a hit. */
export function canFitGroup(choices: PartChoice[]): boolean {
  const group = prepare(choices, true);
  if (typeof group === 'string' || choices.filter(c => c.arp).length > DEVICE.arps
      || choices.filter(c => c.harmony).length > DEVICE.harms) return false;
  const treatments = options(group);
  const leanIndex = treatments.findIndex(fx => !fx.shared && fx.mask === group.required);
  [treatments[0], treatments[leanIndex]] = [treatments[leanIndex], treatments[0]];
  const adjustable = group.stock.some((v, i) => v !== group.minimum[i]);
  for (const fx of treatments) {
    const candidate = build(group, fx);
    const { set, budget } = candidate;
    const p = set(group.minimum, 'single', true);
    const { patch, groups } = deviceView(p, true);
    const over = patch.cables.length > DEVICE.cables || patch.modules.length > DEVICE.modules || groups.length > DEVICE.poly;
    const fits = (voices: Voice[], b: Budget) => !cannotPlay(b) && (!b.over.some(i => i.key === 'bytes')
      || freeBytes(set(voices, 'single', false)) >= 0);
    const floor = over ? undefined : budget();
    if (floor && fits(group.minimum, floor)) return true;
    if (fx === treatments[0] && treatments.length > 1 && impossibleDry(group, candidate)) return false;
    if (!floor || !adjustable || fixedOver(floor)) continue;
    if (floor.over.some(i => i.key === 'bytes') && minimumBytes(set, group.stock, DEVICE.bytes) > DEVICE.bytes) continue;
    let first = true;
    if (visitVoices(group, true, voices => {
      if (first) { first = false; return false; } // Already tried the floor.
      set(voices, 'single', true);
      return fits(voices, budget());
    })) return true;
  }
  return false;
}

/** The leanest build at the voice floors: what is still over the limits when nothing fits. */
function shortfall(group: Group, { set, budget }: Candidate) {
  const p = set(group.minimum, 'single', true);
  const b = budget(), { playbackLines, cpu } = b, reasons = barred(b).map(overText);
  if (playbackLines.wtSine) reasons.push('The FM-1 would replace a wavetable with a sine wave.');
  return { cpu: 100 * cpu.use, free: freeBytes(p), reasons };
}

/** Why a group that canFitGroup refuses does not fit, without searching for a fit again. */
export function whyNot(choices: PartChoice[]): string[] {
  const group = prepare(choices, true);
  if (typeof group === 'string') return [group];
  return shortfall(group, build(group, options(group).find(fx => !fx.shared && fx.mask === group.required)!)).reasons;
}

export function solvePair(a: PartChoice, b: PartChoice): PairResult {
  return solveGroup([a, b]);
}

export function solveGroup(choices: PartChoice[]): PairResult {
  const result = solve(choices, false);
  return result.patch || choices.every(c => c.minVoices) || !canFitGroup(choices) ? result : solve(choices, true);
}

function solve(choices: PartChoice[], lean: boolean): PairResult {
  const failure: PairResult = { patch: null, voices: [], effects: '', free: 0, cpu: 0, room: false, drawers: [], shared: false, reasons: [], changes: [] };
  const group = prepare(choices, lean);
  if (typeof group === 'string') return { ...failure, reasons: [group] };
  const { parts, stock, minimum, names, labels } = group;
  const treatments = options(group);
  let best: Fit | undefined, stockCpu = 0, stockFree = 0;
  const leanFx = treatments.find(fx => !fx.shared && fx.mask === group.required)!;
  let leanest: Candidate | undefined;
  const candidateFor = (fx: Fx) => fx === leanFx ? (leanest ??= build(group, fx)) : build(group, fx);
  const retry: Fx[] = [];
  const rank = (fx: Fx, balanced: boolean) => {
    // Room outranks a tight fit, then CPU headroom, a fuller pattern, balanced voices and the original effects.
    let roomBonus = 1000;
    const maxScore = 200 + patternScore.full + fx.score;
    const skip = (balance: number) => !!best && best.score > roomBonus + maxScore + balance;
    if (skip(40 + 10 * parts.length)) return;
    const candidate = candidateFor(fx);
    const { set } = candidate;
    let original = true;
    const consider: Visit = (voices, balance) => {
      const p = set(voices, 'full', false);
      const budget = candidate.budget();
      const cpu = 100 * budget.cpu.use;
      const stockVariant = original && fx === treatments[0];
      if (stockVariant) {
        stockCpu = cpu;
        stockFree = freeBytes(p);
      }
      if (original) {
        original = false;
        if (fixedOver(budget)) return true;
        if (budget.items.find(i => i.key === 'bytes')!.used > DEVICE.bytes - 256) {
          const bytes = minimumBytes(set, stock, DEVICE.bytes - 256);
          if (bytes > DEVICE.bytes) return true;
          if (bytes > DEVICE.bytes - 256) roomBonus = 0;
        }
        if (balanced && !best) retry.push(fx);
      }
      if (cannotPlay(budget)) return false;
      // Notes and labels change only storage here. Reuse this voice count's CPU and memory for all six layouts.
      // Above 90 %, prefer the requested starts, not extra voices. The estimate is a warning:
      // keep shared sends and inserts ahead of a cheaper dry patch at the same voice count.
      const base = fx.score + (cpu <= 90 ? 200 + balance : -balance);
      let playable = false;
      patterns: for (const pattern of ['full', 'sparse', 'single'] as const) {
        if (playable && pattern === 'single') break;
        const score = base + patternScore[pattern];
        if (best && best.score > score + (cpu <= 90 ? roomBonus : 0)) break;
        for (const compact of [false, true]) {
          const full = pattern === 'full' && !compact;
          if (full && barred(budget).length) continue;
          const free = full && stockVariant ? stockFree : freeBytes(set(voices, pattern, compact));
          if (free < 0) continue;
          playable = true;
          const room = cpu <= 90 && free >= 256;
          const rank = score + (room ? 1000 : 0) - (compact ? .1 : 0);
          if (!best || rank > best.score || (rank === best.score && (cpu < best.cpu || (cpu === best.cpu && free > best.free))))
            best = { set, tops: candidate.tops, fx, pattern, compact, voices: voices.slice(), free, cpu, room, score: rank };
          if (room || !roomBonus || cpu > 90) break patterns;
        }
      }
      return false;
    };
    if (balanced) balancedVoices(group, consider, skip);
    else visitVoices(group, false, consider, skip);
  };
  const large = stock.filter((v, i) => v !== minimum[i]).length > 2;
  const impossible = parts.length > 2 && treatments.length > 1 && impossibleDry(group, candidateFor(leanFx));
  if (!impossible) for (const fx of treatments) rank(fx, large);
  // Only a failed balanced search needs the other allocations. Stop on the first viable treatment.
  for (const fx of retry) {
    if (best) break;
    rank(fx, false);
  }
  const fx = best?.fx ?? leanFx;
  const effects = [
    fx.shared ? 'Shared delay and reverb' : fx.mask && fx.mask === group.original ? 'Original effects' : '',
    fx.shared || fx.mask !== group.original ? names.filter((_, i) => keeps(fx, i)).map(name => `${name} keeps its effects`).join(' · ') : '',
    ...choices.map((c, i) => c.sidechainIn ? `${names[i]}: MIDI Compressor` : ''),
  ].filter(Boolean).join(' · ') || 'No effects drawers';
  if (!best) return { ...failure, voices: minimum, effects, ...shortfall(group, candidateFor(leanFx)) };
  const { voices, pattern, compact, cpu } = best;
  best.set(voices, pattern, compact);
  best.tops(voices);
  const patch = best.set(voices, pattern, compact), free = freeBytes(patch), room = cpu <= 90 && free >= 256;
  const changes: string[] = [];
  parts.forEach((s, i) => {
    if (voices[i] !== s.initial && voices[i] !== s.voices) changes.push(`${names[i]}: starts with ${voices[i]} of its ${s.voices} voices. Turn VOICES up for more, if the FM-1 keeps up.`);
    if (s.fx && drawerFor(fx, i) === 'dry') changes.push(choices[i].sidechainIn
      ? `${names[i]}: only the MIDI Compressor remains in its drawer.` : `${names[i]}: removed its effects drawer.`);
    if (drawerFor(fx, i) === 'inserts') changes.push(`${names[i]}: uses the shared delay and reverb, keeps its other effects.`);
  });
  if (fx.shared) changes.push(`${parts.length === 2 ? 'Both' : 'All'} instruments share one delay and one reverb. Set how much each one sends on Delay bus and Reverb bus.`);
  if (compact) changes.push(`Shorter card labels: ${labels.join(' and ')}.`);
  if (pattern !== 'full') changes.push(pattern === 'single' ? 'One starter note per track.' : 'Fewer notes in the starter patterns.');
  if (free > stockFree) changes.push(`Saves ${free - stockFree} patch bytes.`);
  if (stockCpu - cpu >= .05) changes.push(`Estimated CPU drops from ${stockCpu.toFixed(1)}% to ${cpu.toFixed(1)}%.`);
  const drawers = parts.map((s, i) => s.fx ? drawerFor(fx, i) : null);
  return { patch, voices, effects, cpu, free, room, drawers, shared: fx.shared, reasons: [], changes };
}
