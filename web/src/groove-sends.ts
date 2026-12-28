// SPDX-License-Identifier: GPL-3.0-only
// The groovebox's shared Delay and Reverb (D-1531): each is one effect card on the canvas that starts with a Mixer 4, one
// input and one send row per instrument, and adds its output to the Output beside the dry sounds, as an aux send and return.
// Nothing here is new to the FM-1: ordinary modules and cables, and an effect of the FX rack (assembly.ts ChainPorts), so
// FX switches it, its tail rings out, and then it costs next to nothing.
import { allModules, exposePort, findRef, makeAssembly, type AssemblyInst } from './assembly';
import { DEFS, DELAY_DIVS, DELAY_SYNC_TOP, DELAY_TIME_MIN } from './modules';
import { addModule, connect, sameEnd, type Endpoint, type ModuleInst, type Patch } from './patch';

/** the heading of an effect's send rows: its first FM-1 page, K1..K4 one instrument each */
export const SENDS_HEAD = 'sends';
/** the reverb send every part starts with; the delay sends start at 0 */
export const REVERB_SEND = .12;
/** the Delay's time knob on a synced eighth note, which its 500 ms line holds down to 60 bpm */
const EIGHTH = Math.round(DELAY_TIME_MIN + DELAY_DIVS.findIndex(d => d.name === '1/8') * (DELAY_SYNC_TOP - DELAY_TIME_MIN) / (DELAY_DIVS.length - 1));

type Part = { card: AssemblyInst; label: string };
/** where a part's sound leaves for the Output, and the gain its send cable takes */
export type Tap = { from: Endpoint; gain: number };

/** A part's sounds into the Output, each once. A stereo part's two sides meet in one mono send, so each counts half. */
export function taps(p: Patch, card: AssemblyInst, output: ModuleInst): Tap[] {
  const members = new Set(allModules(p, card));
  const list: (Tap & { sides: Set<string> })[] = [];
  for (const c of p.cables) {
    if (c.to.module !== output.id || !members.has(c.from.module) || (c.to.port !== 'l' && c.to.port !== 'r')) continue;
    const had = list.find(t => sameEnd(t.from, c.from));
    // (a stereo module's one jack carries both sides: its two side cables)
    if (had) had.sides.add(c.to.port);
    else list.push({ from: { ...c.from }, gain: c.side ? .5 : 1, sides: new Set([c.to.port]) });
  }
  const oneSided = (port: string) => list.some(t => t.sides.size === 1 && t.sides.has(port));
  const pair = oneSided('l') && oneSided('r');
  return list.map(({ from, gain, sides }) => ({ from, gain: pair && sides.size === 1 ? .5 : gain }));
}

/** Add the shared Delay and Reverb to a groovebox whose parts already play into `output`. */
export function addSharedEffects(p: Patch, parts: readonly Part[], main: ModuleInst, output: ModuleInst): AssemblyInst[] {
  const sources = parts.map(({ card }) => taps(p, card, output));
  const y = 40 + parts.length * 1450;
  const link = (from: Endpoint, to: Endpoint) => {
    if (!connect(p, DEFS, from, to)) throw new Error(`${p.name}: cannot connect ${from.port} to ${to.port}.`);
    return p.cables[p.cables.length - 1];
  };
  return (['delay', 'reverb'] as const).map((type, k) => {
    const at = y + k * 700;
    const sends = addModule(p, DEFS.mixer, 1280, at), effect = addModule(p, DEFS[type], 1900, at);
    effect.params.mix = 1;
    const members = [sends.id, effect.id];
    let into: Endpoint = { module: effect.id, port: 'in' };
    if (type === 'delay') {
      // Switched off, a Delay passes its input on: the dry sound again. The Crossfade in front switches with it and falls
      // back to its empty `a`, so nothing but the echoes is left. (A Reverb that is an effect's only one does this itself.)
      const gate = addModule(p, DEFS.xfade, 1590, at);
      gate.params.mix = 1;
      link({ module: gate.id, port: 'out' }, into);
      into = { module: gate.id, port: 'b' };
      members.splice(1, 0, gate.id);
      Object.assign(effect.params, { length: 500, rate: 0, sync: 1, time: EIGHTH });
      link({ module: main.id, port: 'clock' }, { module: effect.id, port: 'clk' });
    }
    link({ module: sends.id, port: 'out' }, into);
    parts.forEach((_, i) => sources[i].forEach(({ from, gain }) => {
      const cable = link(from, { module: sends.id, port: `in${i + 1}` });
      if (gain !== 1) cable.gain = gain;
    }));
    for (let i = 0; i < 4; i++) sends.params[`l${i + 1}`] = type === 'reverb' && i < parts.length ? REVERB_SEND : 0;
    link({ module: effect.id, port: 'out' }, { module: output.id, port: 'l' });
    link({ module: effect.id, port: 'r' }, { module: output.id, port: 'r' });

    const card = makeAssembly(p, members, type === 'delay' ? 'Delay bus' : 'Reverb bus');
    parts.forEach((part, i) => {
      exposePort(card, 'in', sends.id, `in${i + 1}`);
      findRef(card, 'in', sends.id, `in${i + 1}`)!.label = part.label;
    });
    const jack = (list: typeof card.inputs, module: number, port: string) => list.findIndex(r => r.module === module && r.port === port);
    const input = jack(card.inputs, sends.id, 'in1');
    card.chain = {
      ins: [input, input], outs: [jack(card.outputs, effect.id, 'out'), jack(card.outputs, effect.id, 'r')], helpers: [sends.id],
    };
    const rows = type === 'delay' ? ['time', 'fb', 'sync', 'note', 'pingpong'] : ['size', 'damp', 'pre', 'mod', 'freeze'];
    card.params = [
      ...parts.map((part, i) => ({ module: sends.id, param: `l${i + 1}`, label: part.label, ...(i ? {} : { head: SENDS_HEAD }) })),
      ...rows.map((param, i) => ({ module: effect.id, param, label: param, ...(i ? {} : { head: type, col: true as const }) })),
    ];
    return card;
  });
}
