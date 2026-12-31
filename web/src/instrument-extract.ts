// SPDX-License-Identifier: GPL-3.0-only
// A portable sound has the patch editor's normal graph, but a fresh Main, silent Steps and Output.
// Keep the sound's ids: aliases, merged rows, poly groups, drawer taps and seeded voices all refer to them.
import {
  allModules, assembliesOf, assemblyById, descendants, effectsOf, findRef, heightOf, makeAssembly, MAX_DEPTH, outputDrawer,
  parentOf, promote, reconcile, rowTargets, targetsOf, type AssemblyInst,
} from './assembly';
import { VOICING_TYPES } from './assembly-capabilities';
import { chainIns, drawerOutput } from './fx-drawer';
import { SENDS_HEAD } from './groove-sends';
import { keyReach } from './key-routing';
import { DEFS } from './modules';
import { addModule, cableScaled, emptyPatch, sameEnd, type Cable, type Endpoint, type ModuleInst, type Patch } from './patch';
import { captureSeeds } from './poly';
import { SCALE_ADAPT, SCALE_BUILTIN } from './scales';
import { stereoModule } from './stereo';
import { structureOf } from './structure';
import { WT_BUILTIN } from './wt-custom';

export type Extraction = { source: Patch; kind: 'kit' | 'melodic' } | { refusal: string };
const voiced = (m: ModuleInst) => VOICING_TYPES.has(m.type);
const roots = (p: Patch) => assembliesOf(p).filter(a => !parentOf(p, a.id));
const label = (m: ModuleInst) => `${m.name || DEFS[m.type].label} #${m.id}`;
const audio = (m: ModuleInst, port: string) => DEFS[m.type].outputs.some(o => o.name === port && o.kind === 'audio');

/** The factory split drum grid (Scrounge) has an extra sequencer per sound. Each one doubles a
 * gate already on the main map and switches its velocity in for that hit. Only unwrap that exact
 * pair: a different gate or velocity source is real external modulation, not an alternate grid. */
function gridInputs(p: Patch, map: ModuleInst, inside: Set<number>): Map<Cable, Endpoint | null> {
  const inputs = new Map<Cable, Endpoint | null>();
  const feed = (id: number, port: string) => p.cables.filter(c => c.to.module === id && c.to.port === port);
  for (const gate of p.cables) {
    if (gate.from.module !== map.id || !/^g[1-8]$/.test(gate.from.port) || !inside.has(gate.to.module)) continue;
    const row = gate.from.port.slice(1);
    for (const extra of feed(gate.to.module, gate.to.port)) {
      if (inside.has(extra.from.module) || extra.from.port !== 'g1' || cableScaled(extra)) continue;
      const other = p.modules.find(m => m.id === extra.from.module && m.type === 'drummap');
      if (!other || other.params.n1 !== map.params[`n${row}`]) continue;
      for (const vel of feed(gate.to.module, 'p1')) {
        const selector = p.modules.find(m => m.id === vel.from.module && m.type === 'select');
        if (!selector || inside.has(selector.id) || selector.bypass || selector.params.count !== 2 || selector.params.fade) continue;
        const one = (id: number, port: string) => {
          const xs = feed(id, port);
          return xs.length === 1 && !cableScaled(xs[0]) ? xs[0].from : undefined;
        };
        const a = one(selector.id, 'in1'), b = one(selector.id, 'in2'), pos = one(selector.id, 'pos');
        if (a?.module !== map.id || a.port !== `v${row}` || b?.module !== other.id || b.port !== 'v1' || !pos) continue;
        const hold = p.modules.find(m => m.id === pos.module && m.type === 'sh');
        if (!hold || hold.bypass || hold.params.mode || selector.params.pos !== 1) continue;
        const sampled = one(hold.id, 'in');
        if (!sampled || !sameEnd(sampled, extra.from)) continue;
        const clocks = feed(hold.id, 'clock');
        if (clocks.length !== 2 || ![gate, extra].every(g => clocks.some(c => sameEnd(c.from, g.from) && !cableScaled(c)))) continue;
        inputs.set(extra, null);
        inputs.set(vel, a);
        for (const c of p.cables) if (sameEnd(c.from, a) && c.to.module === selector.id ||
          sameEnd(c.from, gate.from) && c.to.module === hold.id) inputs.set(c, null);
      }
    }
  }
  return inputs;
}

/** A track follows its keys through the players, not its name or position. An assembly can also
 * stand on its own, without a track, Main, or Output. */
export function extractInstrument(p: Patch, track: number, mode?: 'canvas'): Extraction {
  const steps = p.modules.find(m => m.id === track && m.type === 'steps');
  if (!steps) return { refusal: 'Choose a Steps track in this patch.' };
  const reach = keyReach(p, track);
  return extract(p, p.modules.filter(m => reach.has(m.id) && voiced(m)), steps, mode);
}

export function extractAssembly(p: Patch, card: number): Extraction {
  const a = assemblyById(p, card);
  if (!a || a.drawer || a.chain) return { refusal: 'Choose a sound assembly, not an effect or FX drawer.' };
  const ids = new Set(allModules(p, a));
  const players = p.modules.filter(m => ids.has(m.id) && voiced(m));
  const keys = new Set(a.inputs.flatMap(targetsOf).filter(e => e.port === 'keys').map(e => e.module));
  let steps: ModuleInst | undefined;
  for (const m of p.modules) if (m.type === 'steps') {
    const reach = keyReach(p, m.id);
    if (!ids.has(m.id) && !players.some(v => reach.has(v.id))) continue;
    if (steps) return { refusal: `${a.label} depends on more than one Steps track.` };
    steps = m;
    for (const id of reach) keys.add(id);
  }
  if (players.some(v => !keys.has(v.id))) return { refusal: `Expose the keys input of ${a.label} so it can play notes.` };
  return extract(p, players, steps, a);
}

function extract(p: Patch, players: ModuleInst[], steps?: ModuleInst, mode?: AssemblyInst | 'canvas'): Extraction {
  const selected = mode === 'canvas' ? undefined : mode;
  if (!players.length) return { refusal: 'Connect keys to a Voice allocator or Drum map that plays the sound.' };
  const kind = players[0].type === 'drummap' ? 'kit' : 'melodic';
  if (players.some(v => v.type !== players[0].type)) return { refusal: 'Separate Drum maps and melodic voices onto different tracks.' };
  const modules = new Map(p.modules.map(m => [m.id, m]));
  const at = (e: Endpoint) => modules.get(e.module)!;
  const external = (c: Cable) => ({ refusal: `The sound shares a cable with the patch: ${label(at(c.from))}.${c.from.port} → ${label(at(c.to))}.${c.to.port}.` });
  const owner = new Map<number, AssemblyInst>();
  for (const a of roots(p)) for (const id of allModules(p, a)) owner.set(id, a);
  if (selected) for (const id of allModules(p, selected)) owner.set(id, selected);
  const cards = new Set<AssemblyInst>(), inside = new Set<number>(), loose = new Set<number>();
  const include = (id: number) => {
    const card = owner.get(id);
    if (!card) { loose.add(id); inside.add(id); }
    else if (!cards.has(card)) {
      cards.add(card);
      for (const member of allModules(p, card)) inside.add(member);
    }
  };
  for (const v of players) include(v.id);
  // Loose voices on the authoring canvas have no card boundary yet. Follow their entire circuit,
  // stopping at patch devices and other instruments. Never absorb a second track or a shared bus.
  const bus = (a?: AssemblyInst) => !!a?.drawer || !!a?.chain && a.params[0]?.head === SENDS_HEAD;
  if (!selected) {
    const canvas = mode === 'canvas' || loose.size > 0;
    const otherVoices = new Set(p.modules.filter(voiced).map(m => owner.get(m.id)));
    const links = new Map<number, number[]>();
    const link = (id: number, next: number) => {
      const list = links.get(id);
      if (list) list.push(next); else links.set(id, [next]);
    };
    for (const { from, to } of p.cables) {
      if (from.port === 'keys') continue;
      link(from.module, to.module);
      link(to.module, from.module);
    }
    for (const id of inside) for (const other of links.get(id) ?? []) {
      if (inside.has(other)) continue;
      const m = modules.get(other)!, card = owner.get(other);
      if (['fm1', 'output', 'steps', 'arp', 'harm', 'nout', 'scope'].includes(m.type) || voiced(m) || bus(card)) continue;
      if (card && otherVoices.has(card)) continue;
      // A complete assembly owns its wiring. The external Matrix patch bay can be part of it,
      // but don't assume that an arbitrary LFO patched into its side is part of its design.
      if (!canvas && m.type !== 'matrix' && !(cards.size > 1 && m.type === 'mixer')) continue;
      include(other);
    }
  }
  const nested = new Set([...cards].flatMap(a => [a, ...descendants(p, a)]));
  for (const a of nested) for (const row of a.params) if (rowTargets(row).some(t => !inside.has(t.module)))
    return { refusal: `${a.label} also changes a control outside the sound: ${row.label}.` };
  for (const id of inside) {
    const m = modules.get(id)!;
    if (voiced(m) && !players.includes(m)) return { refusal: `${label(m)} takes its keys from outside this track.` };
    if (m === steps) continue;
    if (['steps', 'arp', 'harm', 'nout', 'fm1', 'output'].includes(m.type)) return { refusal: `Move ${label(m)} outside the sound card.` };
    if (m.paramsB) return { refusal: `${label(m)} depends on the patch's Morph settings.` };
    if (m.type === 'wavetable' && m.params.bank >= WT_BUILTIN) return { refusal: `${label(m)} uses a custom wavetable from this patch.` };
    if (m.type === 'quant' && m.params.scale >= SCALE_BUILTIN && m.params.scale < SCALE_ADAPT)
      return { refusal: `${label(m)} uses a custom scale from this patch.` };
  }
  const mainFX = outputDrawer(p), first = mainFX && effectsOf(p, mainFX)[0];
  const inputs = first && [chainIns(first, 0), chainIns(first, 1)];
  const channels: Cable[][] = [[], []];
  const internal: Cable[] = [], controls: Cable[] = [];
  const grid = kind === 'kit' && players.length === 1 && p.modules.some(m => m.type === 'drummap' && !inside.has(m.id))
    ? gridInputs(p, players[0], inside) : undefined;
  for (const c of p.cables) {
    const { from, to } = c;
    if (from.port === 'keys') continue; // rebuilt below, without Arp/Harmony
    const src = inside.has(from.module), dst = inside.has(to.module);
    if (!src && !dst) continue;
    if (grid?.has(c)) {
      const direct = grid.get(c);
      if (direct) internal.push({ ...c, from: direct });
      continue;
    }
    if (at(from) === steps) {
      if (dst) return external(c);
      continue;
    }
    if (at(to) === steps) {
      if (src && (to.port === 'p1' || to.port === 'p2')) internal.push(c);
      else if (src) return external(c);
      continue;
    }
    if (src && dst) { internal.push(c); continue; }
    if (dst) {
      if (at(from).type !== 'fm1' || ['pitch', 'gate', 'vel'].includes(from.port)) return external(c);
      controls.push(c);
      continue;
    }
    const target = at(to);
    if (target.type === 'scope' || target.type === 'nout' || target.type === 'arp' && to.port === 'clk') continue;
    const dest = owner.get(to.module);
    if (dest?.chain && bus(dest) && dest.chain.helpers?.includes(to.module)) continue;
    const ch = target.type === 'output' ? ['l', 'r'].indexOf(to.port) :
      inputs?.findIndex((ends, i) => (!c.side || c.side === 'lr'[i]) && ends.some(e => sameEnd(e, to))) ?? -1;
    // A drawer's wet/dry stage may end on an Attenuverter (a control port carrying audio).
    if (ch < 0 || cableScaled(c) || !audio(at(from), from.port) && ![...cards].some(a =>
      drawerOutput(p, a.id, ch === 0 ? 0 : 1).some(e => sameEnd(e, from)))) return external(c);
    channels[ch].push(c);
  }
  if (!channels[0].length && !channels[1].length && selected) {
    const ports = selected.outputs.filter(e => audio(at(e), e.port));
    for (const ch of [0, 1] as const) {
      const drawer = drawerOutput(p, selected.id, ch);
      const ends = drawer.length ? drawer : ports[ch] ? targetsOf(ports[ch]) : [];
      for (const from of ends) channels[ch].push({ from, to: { module: 0, port: 'lr'[ch] } });
    }
  }
  if (!channels[0].length) return { refusal: 'Connect the sound to Output L (mono) or expose its audio output on the assembly.' };
  // A card with a spare oscillator and a disconnected keys input is not a playable sound.
  const heard = new Set(channels.flat().map(c => c.from.module));
  const upstream = new Map<number, number[]>();
  for (const { from, to } of internal) {
    const list = upstream.get(to.module);
    if (list) list.push(from.module); else upstream.set(to.module, [from.module]);
  }
  for (const id of heard) for (const from of upstream.get(id) ?? []) heard.add(from);
  const silent = players.find(v => !heard.has(v.id));
  if (silent) return { refusal: `${label(silent)} does not reach the audio output.` };

  const source = emptyPatch(cards.size === 1 ? [...cards][0].label : p.name);
  source.modules = structuredClone(p.modules.filter(m => inside.has(m.id) && m !== steps));
  source.assemblies = structuredClone(assembliesOf(p).filter(a => nested.has(a)));
  const lane = addModule(source, DEFS.steps, steps?.x ?? 290, steps?.y ?? 20);
  if (steps) {
    lane.id = steps.id;
    // Kit rate/shuffle switches are wired to the embedded Steps matrix, not stored music.
    if (inside.has(steps.id)) for (const k of ['map', 'att', 'range', 'inputMap'] as const)
      if (steps[k]) Object.assign(lane, { [k]: structuredClone(steps[k]) });
  }
  const main = addModule(source, DEFS.fm1, 20, 20), output = addModule(source, DEFS.output, 1800, 20);
  source.cables = structuredClone(internal);
  for (const c of controls) source.cables.push({ ...structuredClone(c), from: { module: main.id, port: c.from.port } });
  const keys = (module: number) => ({ module, port: 'keys' });
  source.cables.push({ from: keys(main.id), to: keys(lane.id) });
  for (const v of players) source.cables.push({ from: keys(lane.id), to: keys(v.id) });
  for (const ch of [0, 1]) for (const c of channels[ch].length ? channels[ch] : channels[0]) {
    const side = c.side ?? (stereoModule(p, c.from.module) && !channels[1].length ? ch ? 'r' : 'l' : undefined);
    source.cables.push({ from: { ...c.from }, to: { module: output.id, port: 'lr'[ch] }, ...(side ? { side } : {}) });
  }
  if (loose.size || cards.size > 1) {
    const layers = roots(source);
    const deep = layers.find(a => heightOf(source, a) >= MAX_DEPTH);
    if (deep) return { refusal: `${deep.label} already reaches the limit of ${MAX_DEPTH} nested assemblies.` };
    const card = makeAssembly(source, [...loose], source.name, layers.map(a => a.id));
    for (const layer of layers) for (const r of layer.params) {
      promote(card, r.module, r.param, source);
      const row = card.params.find(x => x.module === r.module && x.param === r.param)!;
      if (r.also) row.also = structuredClone(r.also);
      if (r.names) row.names = [...r.names];
      if (r.top !== undefined) row.top = r.top;
      if (r.copies) row.copies = { ...r.copies };
      if (r.group) row.group = true;
      if (r.pin) row.pin = true;
    }
    for (const id of loose) for (const pd of DEFS[modules.get(id)!.type].params)
      if (!pd.onScreen && !pd.fixed) promote(card, id, pd.name);
    reconcile(source, card, DEFS);
  }
  const root = roots(source)[0];
  if (!root || root.drawer || root.chain) return { refusal: 'Choose a voice or kit rather than a shared effect.' };
  if (source.cables.some(c => c.to.module === output.id && !findRef(root, 'out', c.from.module, c.from.port) &&
    !drawerOutput(source, root.id, c.to.port === 'l' ? 0 : 1).some(e => sameEnd(e, c.from))))
    return { refusal: `Expose the audio outputs on ${root.label}, or put the FX drawer on the whole sound.` };
  captureSeeds(p)(source);
  return { source, kind };
}

/** Suggestions only. Use the same wiring, nesting and control fingerprint as assembly presets.
 * No names, ids, current values, FX choices or music establish identity or authorize a relink. */
export function sharedInstrumentTracks(source: Patch, patches: readonly Patch[]): { patch: Patch; track: number }[] {
  const root = roots(source)[0];
  if (!root) return [];
  const design = structureOf(source, root);
  const matches: { patch: Patch; track: number }[] = [];
  for (const patch of patches) for (const m of patch.modules) if (m.type === 'steps') {
    const part = extractInstrument(patch, m.id);
    if ('source' in part && structureOf(part.source, roots(part.source)[0]) === design) matches.push({ patch, track: m.id });
  }
  return matches;
}
