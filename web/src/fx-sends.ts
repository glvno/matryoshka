// SPDX-License-Identifier: GPL-3.0-only
// Per-voice FX sends (#1788, docs/ledger/vocabulary.md "Send mode", D-1518): an instrument made of several voice cards (a drum
// machine's channels, a drone machine's voices) gets one send row per voice. Each voice's signal also goes, at its send
// level, into a send bus: Mixer 4 modules inside the instrument, four voices each, their outputs summed on the
// instrument's `send` output. An FX drawer in send mode (fx-drawer.ts setSendMode) takes the bus as its input and adds
// its output to where the instrument's dry sound goes, as a mixing desk's aux send and return. Nothing here is new to the
// FM-1: the bus is ordinary modules and cables. The instrument's structure leaves the bus out (structure.ts
// withoutDrawers), so its presets keep loading and never set a send.
import { allModules, childrenOf, deviceModules, exposePort, findRef, reconcile, targetsOf, type AssemblyInst, type Target } from './assembly';
import { DEFS } from './modules';
import { addModule, connect, removeModule, sameEnd, type Endpoint, type Patch } from './patch';

/** voices a Mixer 4 of the bus takes (its in1..in4, rows l1..l4) */
export const SEND_MIXER_INPUTS = 4;
/** the heading of the card's send rows (one FM-1 page per four voices) */
export const SENDS_HEAD = 'sends';
/** the instrument's output that carries the bus */
export const SEND_OUTPUT = 'send';

/** one voice the bus can take: its card's label and the endpoint whose signal it sends */
export interface SendSource { label: string; from: Endpoint }

const moduleById = (p: Patch, id: number) => p.modules.find((m) => m.id === id);
const audioOut = (p: Patch, t: Target): boolean => DEFS[moduleById(p, t.module)?.type ?? '']?.outputs.find((q) => q.name === t.port)?.kind === 'audio';
const audioIn = (p: Patch, t: Target): boolean => DEFS[moduleById(p, t.module)?.type ?? '']?.inputs.find((q) => q.name === t.port)?.kind === 'audio';

/**
 * The voices of an instrument (a top-level assembly) that sends can take, in card order: each direct child card with an
 * audio output that leaves it, the endpoint being its first such output, with two steps toward the sum: a Pan's output
 * stands for the Pan's own input (sends are mono, before the pan), and an output whose only cable goes into a VCA or a
 * Selector of the instrument that nothing else feeds moves on to that module's output (a velocity VCA after the card,
 * the 808 Kit's clap / maracas switch). Two cards on one endpoint are one voice. A card whose output goes only into other
 * cards is a source they share (the 808 Kit's metal), not a voice. Fewer than two voices: none (a synth's oscillator
 * mixer is no card of voices, and sits before its filter and amplifier).
 */
export function sendSources(p: Patch, inst: AssemblyInst): SendSource[] {
  const region = new Set(deviceModules(p, inst));
  const kids = childrenOf(p, inst).filter((c) => !c.drawer && !c.chain);
  const inside = kids.map((c) => new Set(allModules(p, c)));
  const out: SendSource[] = [];
  kids.forEach((c, k) => {
    const mine = inside[k];
    const dests = (t: Target) => p.cables.filter((x) => sameEnd(x.from, t) && !mine.has(x.to.module) && audioIn(p, x.to));
    const port = c.outputs.flatMap(targetsOf).find((t) => audioOut(p, t) && dests(t).length);
    if (!port || dests(port).every((x) => inside.some((s, j) => j !== k && s.has(x.to.module)))) return;
    let from: Endpoint = { module: port.module, port: port.port };
    const pan = moduleById(p, from.module);
    if (pan?.type === 'pan') {
      const into = p.cables.filter((x) => x.to.module === pan.id && x.to.port === 'in');
      if (into.length !== 1) return;
      from = { ...into[0].from };
    }
    for (let step = 0; step < 4; step++) {
      const next = p.cables.filter((x) => sameEnd(x.from, from) && region.has(x.to.module) && !mine.has(x.to.module));
      const m = next.length === 1 ? moduleById(p, next[0].to.module) : undefined;
      if (!m || (m.type !== 'vca' && m.type !== 'select') || (m.type === 'vca' && next[0].to.port !== 'in')) break;
      const audioIns = DEFS[m.type].inputs.filter((q) => q.kind === 'audio').map((q) => q.name);
      const feeds = p.cables.filter((x) => x.to.module === m.id && audioIns.includes(x.to.port));
      if (m.type === 'vca' && feeds.length !== 1) break;
      if (m.type === 'select' && feeds.some((x) => !kids.some((_, j) => inside[j].has(x.from.module)))) break;
      from = { module: m.id, port: 'out' };
    }
    if (!out.some((s) => sameEnd(s.from, from))) out.push({ label: c.label, from });
  });
  return out.length >= 2 ? out : [];
}

/** a card's column and row in canvas units (the cards' own spacing, as fx-drawer.ts places helpers) */
const COLUMN = 300, ROW = 280;

/** the endpoints the bus comes out of (each Mixer 4's out) */
export const busEnds = (bus: readonly number[]): Target[] => bus.map((module) => ({ module, port: 'out' }));

/**
 * Give an instrument its send bus for `sources` (sendSources): a Mixer 4 for each four voices, all levels 0 so nothing
 * plays differently yet, each voice cabled into its input, a `sends` column of rows named after the voices, and the
 * `send` output on the card. Returns the Mixer 4s' ids.
 */
export function addSendBus(p: Patch, inst: AssemblyInst, sources: readonly SendSource[]): number[] {
  const own = deviceModules(p, inst).map((id) => moduleById(p, id)).filter((m) => !!m);
  const x = Math.max(...own.map((m) => m.x)) + COLUMN, y = Math.min(...own.map((m) => m.y));
  const bus: number[] = [];
  sources.forEach((s, i) => {
    const k = i % SEND_MIXER_INPUTS;
    if (k === 0) {
      const m = addModule(p, DEFS.mixer, x, y + ROW * bus.length);
      for (let n = 1; n <= SEND_MIXER_INPUTS; n++) m.params[`l${n}`] = 0;
      bus.push(m.id);
      inst.modules.push(m.id);
    }
    const mixer = bus[bus.length - 1];
    connect(p, DEFS, s.from, { module: mixer, port: `in${k + 1}` });
    inst.params.push({ module: mixer, param: `l${k + 1}`, label: s.label, ...(i === 0 ? { head: SENDS_HEAD, col: true as const } : {}) });
  });
  exposePort(inst, 'out', bus[0], 'out', busEnds(bus.slice(1)), p);
  const ref = findRef(inst, 'out', bus[0], 'out')!;
  ref.label = SEND_OUTPUT;
  return bus;
}

/** take an instrument's send bus away: its Mixer 4s with their cables and rows, and the `send` output */
export function removeSendBus(p: Patch, inst: AssemblyInst, bus: readonly number[]): void {
  inst.outputs = inst.outputs.filter((r) => !bus.includes(r.module));
  inst.params = inst.params.filter((r) => !bus.includes(r.module));
  for (const id of bus) removeModule(p, id);
  reconcile(p, inst, DEFS);
}

/** each send row's level by its voice's name (a card made again finds its sends by name: Update instrument) */
export function sendLevels(p: Patch, inst: AssemblyInst, bus: readonly number[]): Map<string, number> {
  return new Map(inst.params.filter((r) => bus.includes(r.module)).map((r) => [r.label, moduleById(p, r.module)?.params[r.param] ?? 0]));
}

/** set an instrument's send rows from `levels` (sendLevels), by voice name; a voice it has not got stays at 0 */
export function setSendLevels(p: Patch, inst: AssemblyInst, bus: readonly number[], levels: ReadonlyMap<string, number>): void {
  for (const r of inst.params) {
    const v = bus.includes(r.module) ? levels.get(r.label) : undefined;
    const m = v === undefined ? undefined : moduleById(p, r.module);
    if (m) m.params[r.param] = v!;
  }
}
