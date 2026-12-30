// SPDX-License-Identifier: GPL-3.0-only
// Patches for tools/aot_test.sh (#808): build/aot/*.m1p, each rendered by firmware/test/aot_test.c with and without the
// compiled factory assemblies. Some run compiled (the assembly alone, twice, beside a drum kit, morphing), some must fall
// back to the interpreter (a cable from outside into a port the assembly does not expose).
// Run from web/:  npx vite-node scripts/aot-kits.ts
import { mkdirSync, writeFileSync } from 'node:fs';
import { FACTORY } from '../src/assemblies';
import { insertAssembly, type AssemblyInst } from '../src/assembly';
import { DEFS } from '../src/modules';
import { addModule, connect, type Patch } from '../src/patch';
import { encodePatch } from '../src/patchbin';
import { plugIn } from './factory-build';
import { aotPatch, AOT_ASSEMBLIES } from './gen-aot';

const OUT = new URL('../../build/aot/', import.meta.url);
mkdirSync(OUT, { recursive: true });
const kits: Record<string, Patch> = {};
const def = (name: string) => FACTORY.find((d) => d.name === name)!;
const heard = (p: Patch, a: AssemblyInst, port = 'l'): void => {
  const sink = p.modules.find((m) => m.type === 'output')!;
  for (const o of a.outputs) connect(p, DEFS, { module: o.module, port: o.port }, { module: sink.id, port });
};
const controls = (p: Patch, a: AssemblyInst): void => {
  for (const label of ['wheel', 'at', 'bend', 'sustain'])
    if (a.inputs.some((i) => i.label === label)) plugIn(p, p.modules[0].id, label === 'wheel' ? 'mod' : label, a, label);
};
const voices = (p: Patch, n: number): void => { for (const m of p.modules) if (m.type === 'alloc') m.params.voices = n; };

for (const name of AOT_ASSEMBLIES) {
  const slug = name.toLowerCase().replace(/[^a-z0-9]+/g, '-');
  kits[`${slug}-plain`] = aotPatch(name).patch;
  {   // its fixed Scales folded into cables as in the factory patch, with other values, one of them no longer scaling
    const { patch } = aotPatch(name, true);
    const scales = patch.modules.filter((m) => m.foldScale && m.params.gain !== 1);
    scales.forEach((m, i) => {
      m.params.gain = i ? (m.params.gain as number) * 0.75 : 1;
      m.params.offset = i ? (m.params.offset as number) + 0.25 : 0;
    });
    kits[`${slug}-folded`] = patch;
  }
  {   // Main's performance controls, including all the ports each exposed input fans out to
    const { patch, asm } = aotPatch(name);
    controls(patch, asm);
    kits[`${slug}-keyed`] = patch;
  }
  {   // two of it (a groovebox's two tracks of one instrument), two voices each
    const { patch } = aotPatch(name);
    const b = insertAssembly(patch, DEFS, def(name), 300, 2000);
    heard(patch, b, 'r');
    plugIn(patch, patch.modules[0].id, 'keys', b, 'keys');
    controls(patch, b);
    voices(patch, 2);
    kits[`${slug}-twice`] = patch;
  }
  {   // beside a drum kit (the groovebox case: two instruments)
    const { patch } = aotPatch(name);
    const d = insertAssembly(patch, DEFS, def('drum kit'), 300, 2000);
    heard(patch, d, 'r');
    plugIn(patch, patch.modules[0].id, 'keys', d, 'keys');
    voices(patch, 2); // leave room for the kit and the compiled state
    kits[`${slug}-drums`] = patch;
  }
  {   // morphing: every member has a B side, the Main module's morph halfway
    const { patch } = aotPatch(name);
    voices(patch, 4); // allow for morphing every module
    for (const m of patch.modules) if (m.type !== 'fm1' && m.type !== 'output') m.paramsB = Object.fromEntries(Object.entries(m.params).map(([k, v]) => [k, typeof v === 'number' ? v * 0.7 : v]));
    patch.modules[0].params.morph = 0.5;
    kits[`${slug}-morph`] = patch;
  }
  {   // falls back: an LFO from outside into the first member input the assembly does not expose
    const { patch, asm } = aotPatch(name);
    const lfo = addModule(patch, DEFS.lfo, 0, 3000);
    const target = patch.modules.find((m) => asm.modules.includes(m.id) && ['scale', 'vca'].includes(m.type))!;
    connect(patch, DEFS, { module: lfo.id, port: 'out' }, { module: target.id, port: 'in' });
    kits[`${slug}-outside`] = patch;
  }
}
for (const [name, p] of Object.entries(kits)) writeFileSync(new URL(`${name}.m1p`, OUT), encodePatch(p, true));
console.log(`aot kits: ${Object.keys(kits).join(', ')}`);
