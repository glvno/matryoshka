// SPDX-License-Identifier: GPL-3.0-only
/** The Core kits: a factory drum kit cut to the sounds most patterns use, for a groovebox (#2066). They are cut from the
 * factory kit each time, so every sound they keep is that kit's own, with its rows. */
import { allModules, assembliesOf, childrenOf, deleteAssembly, insertAssembly, makeAssembly, parentOf, reconcileAll, toDef, validateAssemblyDef, type AssemblyDef, type AssemblyInst } from './assembly';
import clap from './assemblies/clap.json';
import hats from './assemblies/hats.json';
import kick from './assemblies/kick.json';
import snare from './assemblies/snare.json';
import { DEFS, matrixPin } from './modules';
import { addModule, connect, newPatch, removeModule, validatePatch, type Cable, type Endpoint, type ModuleInst, type Patch } from './patch';
import { FM1_PRESETS } from './presets';

export function wire(p: Patch, from: number, output: string, to: number, input: string, side?: Cable['side']): Cable {
  if (!connect(p, DEFS, { module: from, port: output }, { module: to, port: input }, side))
    throw new Error(`${p.name}: cannot connect ${output} to ${input}.`);
  return p.cables[p.cables.length - 1];
}

export const definition = (raw: unknown): AssemblyDef => validateAssemblyDef(structuredClone(raw), DEFS);

/** 4 Track Test's four drum cards, five triggers and mix, without the other three instruments or their tracks. */
export function lightKit(): AssemblyDef {
  const p = newPatch(DEFS, 'Light Kit');
  const map = addModule(p, DEFS.drummap, 700, 0), mix = addModule(p, DEFS.mixer, 2000, 600);
  map.names = ['BD', 'SD', 'CP', 'CH', 'OH', '', '', ''];
  Object.assign(map.params, { n1: 36, n2: 38, n3: 39, n4: 42, n5: 46, n6: 45, n7: 37, n8: 56 });
  Object.assign(mix.params, { l1: .9, l2: .6, l3: .5, l4: .45 });
  const cards = [kick, snare, clap, hats].map((raw, i) => {
    const card = insertAssembly(p, DEFS, definition(raw), 1300, 450 * i);
    card.inputs.forEach((r, j) => wire(p, map.id, `g${i + j + 1}`, r.module, r.port));
    wire(p, card.outputs[0].module, card.outputs[0].port, mix.id, `in${i + 1}`);
    return card;
  });
  const kit = makeAssembly(p, [map.id, mix.id], p.name, cards.map(c => c.id));
  kit.inputs = [{ module: map.id, port: 'keys', label: 'keys' }];
  kit.outputs = [{ module: mix.id, port: 'out', label: 'out' }];
  kit.params = cards.map((c, i) => ({ module: mix.id, param: `l${i + 1}`, label: c.name }));
  return toDef(p, kit);
}

/** The same instrument and kit definitions for the builder and for reading its slots back. */
export function factorySource(name: string) {
  const patch = validatePatch(FM1_PRESETS[CORE_KITS[name]?.from ?? name](), DEFS);
  const card = assembliesOf(patch).find(a => !a.drawer && !parentOf(patch, a.id))!;
  if (CORE_KITS[name]) cutKit(patch, card, name);
  return { patch, card };
}

type CoreKit = {
  /** the factory patch */
  from: string;
  /** the cards that go */
  drop: string[];
  /** the kit's name for its Drum map rows where a dropped sound shared one */
  rows?: Record<string, string>;
  notes: string;
  /** what else goes: circuits only the dropped sounds or a dropped choice need */
  simplify?: (p: Patch, kit: AssemblyInst) => void;
};

const modulesOf = (p: Patch, kit: AssemblyInst): ModuleInst[] => {
  const ids = new Set(allModules(p, kit));
  return p.modules.filter((m) => ids.has(m.id));
};
/** everything that read `gone` reads `source` instead */
function reroute(p: Patch, gone: Endpoint, source: Endpoint): void {
  for (const c of p.cables) if (c.from.module === gone.module && c.from.port === gone.port) c.from = { ...source };
}
const feeding = (p: Patch, module: number, port: string) => p.cables.filter((c) => c.to.module === module && c.to.port === port);

/** the 909's second rows for its kick, snare and toms (KICK 2 ..): each Crossfade passes the first row's velocity */
function dropSecondRows(p: Patch, kit: AssemblyInst): void {
  const second = modulesOf(p, kit).find((m) => m.type === 'drummap' && m.names?.[0] === 'KICK 2')!;
  for (const x of modulesOf(p, kit).filter((m) => m.type === 'xfade' && feeding(p, m.id, 'pos').some((c) => c.from.module === second.id))) {
    const first = feeding(p, x.id, 'a')[0];
    if (first) reroute(p, { module: x.id, port: 'out' }, first.from);
    removeModule(p, x.id);
  }
  removeModule(p, second.id);
}

/** the hi-hat's TRIG switch at its made setting (the first row open): the pulse goes straight to the latch, and the latch
 * also picks the row's velocity */
function dropTrigSwitch(p: Patch, kit: AssemblyInst): void {
  const hat = childrenOf(p, kit).find((a) => a.name === 'hi hat 1')!, mine = modulesOf(p, hat);
  const gate = mine.find((m) => m.type === 'math')!, latch = mine.find((m) => m.type === 'sh' && feeding(p, m.id, 'in').some((c) => c.from.module === gate.id))!;
  const other = mine.find((m) => m.type === 'sh' && m !== latch)!, open = feeding(p, gate.id, 'a')[0].from;
  reroute(p, { module: gate.id, port: 'mul' }, open);
  reroute(p, { module: other.id, port: 'out' }, { module: latch.id, port: 'out' });
  for (const m of [other, gate, mine.find((m) => m.type === 'select')!]) removeModule(p, m.id);
}

export const CORE_KITS: Record<string, CoreKit> = {
  '808 Core': { from: '808 Kit', drop: ['tom', 'rim', 'claves', 'maracas', 'cymbal'], rows: { 'CP/MA': 'CP' },
    notes: "The 808 Kit's kick, snare, clap, hats and cowbell, without its toms, rim, claves, maracas and cymbal." },
  '909 Core': { from: '909 Kit', drop: ['low tom', 'mid tom', 'high tom', 'crash', 'ride'], simplify: dropSecondRows,
    notes: "The 909 Kit's kick, snare, clap, rim and hats with its accents, without its toms, crash and ride." },
  'Verona Core': { from: 'Verona Drum 1', drop: ['multi', 'hi hat 2'], simplify: dropTrigSwitch,
    notes: "Verona Drum 1's kick, both drums, snare, clap and one hi-hat, open and closed, without MULTI and its second hi-hat." },
};

/** modules of the kit that nothing reads any more, or that lost everything they passed on, go; a Drum map row that plays nothing is off */
function prune(p: Patch, kit: AssemblyInst, wired: Set<number>): void {
  for (let again = true; again;) {
    again = false;
    const read = new Set([...p.cables.map((c) => c.from.module), ...kit.outputs.map((o) => o.module)]);
    for (const m of modulesOf(p, kit)) {
      if (m.type === 'matrix')                     // (an input that reaches no output in use)
        p.cables = p.cables.filter((c) => c.to.module !== m.id || !/^in\d$/.test(c.to.port) || p.cables.some((o) => o.from.module === m.id && m.params[matrixPin(+c.to.port.slice(2), +o.from.port.slice(3))]));
      const passes = ['mixer', 'select', 'xfade', 'matrix', 'sh'].includes(m.type) && wired.has(m.id) && !p.cables.some((c) => c.to.module === m.id);
      if ((read.has(m.id) && !passes) || m.type === 'steps') continue;
      removeModule(p, m.id);
      again = true;
    }
  }
  for (const m of modulesOf(p, kit)) {
    if (m.type === 'select') {                     // (one sound left of a choice of two: straight through)
      const left = p.cables.filter((c) => c.to.module === m.id);
      if (left.length === 1 && left[0].to.port === `in${m.params.pos}`) {
        reroute(p, { module: m.id, port: 'out' }, left[0].from);
        removeModule(p, m.id);
      }
    }
    if (m.type === 'drummap') for (let row = 1; row <= 8; row++) {
      if (!m.params[`n${row}`] || p.cables.some((c) => c.from.module === m.id && (c.from.port === `g${row}` || c.from.port === `v${row}`))) continue;
      m.params[`n${row}`] = 0;
      if (m.names) m.names[row - 1] = '';
    }
  }
}

/** Cuts factory patch `p` to Core kit `name`: its kit card, in place. */
export function cutKit(p: Patch, kit: AssemblyInst, name: string): void {
  const { drop, rows, simplify } = CORE_KITS[name];
  const wired = new Set(p.cables.map((c) => c.to.module));
  for (const card of childrenOf(p, kit)) if (!card.drawer && drop.includes(card.name)) deleteAssembly(p, card.id);
  simplify?.(p, kit);
  prune(p, kit, wired);
  for (const m of modulesOf(p, kit)) if (m.names) m.names = m.names.map((n) => rows?.[n] ?? n);
  reconcileAll(p, DEFS);
  kit.name = kit.label = name;
}
