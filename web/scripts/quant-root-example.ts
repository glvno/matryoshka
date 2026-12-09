// SPDX-License-Identifier: GPL-3.0-only
// The "JI Fifths Drift" example in factory/examples.json (#1830): a six-voice pad whose keys play in 5-limit just
// intonation through a Quantizer after its Voicing, with a slow LFO gliding the Quantizer's root round the circle of
// fifths (its ROOT input, format 78). Run from web/ to write it (appended the first time, replaced after):
//   npx vite-node scripts/quant-root-example.ts --write
// then lay it out (scripts/factory-layout.ts, its header says how).
import { writeFileSync } from 'node:fs';
import { fixAssemblies, makeAssembly } from '../src/assembly';
import EXAMPLES from '../factory/examples.json';
import { DEFS } from '../src/modules';
import { addModule, connect, emptyPatch, validatePatch, type Patch } from '../src/patch';
import { SCALE_BUILTIN } from '../src/scales';

export const QUANT_ROOT_EXAMPLE = 'JI Fifths Drift';
/** 5-limit just intonation above the root, 12 notes (tuning.ts JI_Q16's ratios, the README's ji-12.scl), in cents */
export const JI_12_CENTS = [0, 111.73, 203.91, 315.64, 386.31, 498.04, 590.22, 701.96, 813.69, 884.36, 1017.6, 1088.27];

/**
 * Main's keys through Steps and the (bypassed) arpeggiator, as every editor example, into a poly assembly of six voices:
 * the Voicing's pitch, less its bend (1/6 octave per unit of the bend output: the Voicing's pitch carries 2 semitones of
 * it), into a Quantizer on the 12-note just scale (custom 1), then a Slew limiter (glide), the bend added back and the
 * vibrato summed at the Oscillator's pitch: so bend, vibrato and glide stay smooth instead of moving in scale steps. One
 * slow saw LFO outside the assembly (0.02 Hz, half depth: one turn of the order per cycle, the saw's reset a whole turn,
 * so it is seamless) feeds every voice's Quantizer ROOT input, on GLIDE in fifths order: the key moves C G D A E B ... and
 * each held note drifts by the few cents its just tuning differs between neighbouring keys. The mod wheel opens a VCA on
 * a 5.3 Hz sine for the vibrato.
 */
export function quantRootExample(): Patch {
  const p = emptyPatch(QUANT_ROOT_EXAMPLE);
  const add = (type: string, x: number, y: number, params: Record<string, number> = {}) => {
    const m = addModule(p, DEFS[type], x, y);
    Object.assign(m.params, params);
    return m;
  };
  const wire = (from: number, fromPort: string, to: number, toPort: string): void => {
    if (!connect(p, DEFS, { module: from, port: fromPort }, { module: to, port: toPort })) throw new Error(`${QUANT_ROOT_EXAMPLE}: ${fromPort} -> ${toPort} refused`);
  };
  const main = add('fm1', 20, 20, { morph: 0, tempo: 90 });
  const alloc = add('alloc', 20, 620, { voices: 6 });
  const unbend = add('math', 20, 60, { ka: 1, kb: 1 / 6 });
  const quant = add('quant', 20, 60, { scale: SCALE_BUILTIN, root: 0, move: 1, order: 1 });
  quant.name = 'JI';
  const porta = add('glide', 20, 60, { time: 0.04 });
  const rebend = add('math', 20, 60, { ka: 1, kb: 1 / 6 });
  const osc = add('osc', 20, 60, { wave: 2, level: 0.8 });
  const filter = add('filter', 20, 60, { cutoff: 1400, res: 0.15 });
  const env = add('adsr', 20, 60, { a: 0.35, d: 1.2, s: 0.75, r: 1.6 });
  const vca = add('vca', 20, 60, { gain: 0.62 });
  const sweep = add('lfo', 1040, 400, { wave: 2, rate: 0.5, range: 1, depth: 0.5 });
  sweep.name = 'KEY SWEEP';
  const vib = add('lfo', 1040, 500, { wave: 0, rate: 5.3, depth: 1 });
  const vibAmt = add('vca', 1040, 600, { gain: 0.01 });
  const out = add('output', 1040, 20, { level: 0.43 });
  const steps = add('steps', 20, 920);
  steps.name = 'PATTERN';
  const arp = add('arp', 1040, 920);
  arp.bypass = true;
  main.panel = { toggle: ['arp'], kinds: { arp: 'bypass' }, targets: { arp: { module: arp.id } } };
  wire(main.id, 'keys', steps.id, 'keys');
  wire(steps.id, 'keys', arp.id, 'keys');
  wire(arp.id, 'keys', alloc.id, 'keys');
  wire(alloc.id, 'pitch', unbend.id, 'a');
  wire(alloc.id, 'bend', unbend.id, 'b');
  wire(unbend.id, 'sub', quant.id, 'in');
  wire(sweep.id, 'out', quant.id, 'root');
  wire(quant.id, 'out', porta.id, 'in');
  wire(porta.id, 'out', rebend.id, 'a');
  wire(alloc.id, 'bend', rebend.id, 'b');
  wire(rebend.id, 'add', osc.id, 'pitch');
  wire(vib.id, 'out', vibAmt.id, 'in');
  wire(main.id, 'mod', vibAmt.id, 'cv');
  wire(vibAmt.id, 'out', osc.id, 'pitch');
  wire(osc.id, 'out', filter.id, 'in');
  wire(alloc.id, 'gate', env.id, 'gate');
  wire(filter.id, 'lp24', vca.id, 'in');
  wire(env.id, 'env', vca.id, 'cv');
  wire(vca.id, 'out', out.id, 'l');
  wire(vca.id, 'out', out.id, 'r');
  const a = makeAssembly(p, [alloc.id, unbend.id, quant.id, porta.id, rebend.id, osc.id, filter.id, env.id, vca.id], 'ji pad');
  a.inputs = [{ module: alloc.id, port: 'keys', label: 'keys' }, { module: quant.id, port: 'root', label: 'key sweep' }, { module: osc.id, port: 'pitch', label: 'vibrato' }];
  a.outputs = [{ module: vca.id, port: 'out', label: 'out' }];
  a.params = [
    { module: alloc.id, param: 'voices', label: 'voices' },
    { module: quant.id, param: 'root', label: 'key' },
    { module: quant.id, param: 'move', label: 'move' },
    { module: quant.id, param: 'order', label: 'order' },
    { module: porta.id, param: 'time', label: 'glide' },
    { module: osc.id, param: 'wave', label: 'wave' },
    { module: filter.id, param: 'cutoff', label: 'cutoff' },
    { module: filter.id, param: 'res', label: 'res' },
    ...(['a', 'd', 's', 'r'] as const).map((param) => ({ module: env.id, param, label: param })),
    { module: vca.id, param: 'gain', label: 'level' },
  ];
  a.poly = {};
  p.scales = [{ name: '5-limit just intonation, 12 notes', period: 1200, notes: JI_12_CENTS }];
  p.notes = 'A six-voice pad in just intonation. A Quantizer after the Voicing puts every key on its 5-limit just note, and a slow LFO glides the key round the circle of fifths, so held chords drift by a few cents as it goes. Bend, glide and vibrato (the mod wheel) come after the Quantizer, so they stay smooth. Set move to step to hear the key change in jumps instead.';
  fixAssemblies(p, DEFS);   // (the cards as the editor holds them once opened: factory-reconciled.test.ts)
  return validatePatch(p, DEFS);
}

/** factory/examples.json with the example in its place (appended the first time) */
export function examplesWithQuantRoot(): typeof EXAMPLES {
  const entry = { name: QUANT_ROOT_EXAMPLE, patch: quantRootExample() } as unknown as (typeof EXAMPLES)[number];
  const at = EXAMPLES.findIndex((e) => e.name === QUANT_ROOT_EXAMPLE);
  return at < 0 ? [...EXAMPLES, entry] : EXAMPLES.map((e, i) => (i === at ? entry : e));
}

if (process.argv.includes('--write')) {
  writeFileSync(new URL('../factory/examples.json', import.meta.url), `${JSON.stringify(examplesWithQuantRoot(), null, 1)}\n`);
  console.log(`wrote the ${QUANT_ROOT_EXAMPLE} example`);
}
