import { recoveredLines } from '../src/test-buffer-budget';
// SPDX-License-Identifier: GPL-3.0-only
// Offline #824 accounting. Emits fixtures and model counts; no device connection or factory writes.
import { mkdirSync, writeFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { PRESETS, make } from '../src/presets';
import { ARENA, BUF_BYTES, deviceBudget, deviceBuffers, encodePatch, lineBudget, linePlace, poolUse, setPatchCapacity } from '../src/patchbin';
import { deviceView } from '../src/poly';
import { signalBuffers } from '../src/signal-buffers';
import { withParts } from '../src/test-poly';
import { reserveLength } from '../src/elastic';
import { addModule, connect, type Patch } from '../src/patch';
import { DEFS } from '../src/modules';
import { aotPatch } from './gen-aot';

const out = new URL('../../build/buffer-budget/', import.meta.url);
mkdirSync(out, { recursive: true });
const fixtures: [string, Patch][] = Object.entries(PRESETS).map(([name, build]) => [name, build()]);
function chain(feedback: boolean, late: boolean, parts: number): Patch {
  const p = make('buffer boundary', (add, wire) => {
    const main = add('fm1', 0, 0), osc = add('osc', 0, 0, { level: .2 });
    const env = add('adsr', 0, 0), amp = add('vca', 0, 0), out = add('output', 0, 0);
    const lfo = add('lfo', 0, 0, { depth: .02 });
    wire(main, 'pitch', osc, 'pitch'); wire(main, 'gate', env, 'gate');
    wire(osc, 'out', amp, 'in'); wire(env, 'env', amp, 'cv');
    let previous = amp;
    for (let i = 0; i < 8; i++) {
      const scale = add('scale', 0, 0, { gain: .9 });
      wire(previous, 'out', scale, 'in'); wire(lfo, 'out', scale, 'p1'); previous = scale;
    }
    if (feedback) wire(previous, 'out', osc, 'pm');
    if (late) wire(lfo, 'out', main, 'morph');
    wire(previous, 'out', out, 'l'); wire(previous, 'out', out, 'r');
  });
  return parts > 1 ? withParts(p, parts) : p;
}
for (const parts of [1, 2, 3, 4]) for (const feedback of [false, true]) for (const late of [false, true])
  fixtures.push([`boundary-${parts}-${+feedback}-${+late}`, chain(feedback, late, parts)]);
// The fingerprint still matches, but an extra cable forces compiled execution back to the interpreter.
{
  const { patch, asm } = aotPatch('Oracle V');
  const lfo = addModule(patch, DEFS.lfo, 0, 0);
  const target = patch.modules.find((m) => asm.modules.includes(m.id) && ['scale', 'vca'].includes(m.type))!;
  connect(patch, DEFS, { module: lfo.id, port: 'out' }, { module: target.id, port: 'in' });
  fixtures.push(['compiled-fallback', patch]);
}
// A compiled assembly on both cores: Oracle V's assembly alone at four voices (the factory patch's five voices and FX bus
// leave no room for the compiled scratch).
{
  const { patch } = aotPatch('Oracle V');
  for (const m of patch.modules) if (m.type === 'alloc') m.params.voices = 4;
  fixtures.push(['compiled-concurrent', patch]);
}
// Inputs read before or after the ordinary render order must retain their values.
for (const input of ['assign', 'unison', 'priority']) {
  const p = chain(false, false, 3), alloc = p.modules.find((m) => m.type === 'alloc')!;
  const lfo = p.modules.find((m) => m.type === 'lfo')!;
  connect(p, DEFS, { module: lfo.id, port: 'out' }, { module: alloc.id, port: input });
  fixtures.push([`part-${input}`, p]);
}
{
  const p = chain(false, false, 3), alloc = p.modules.find((m) => m.type === 'alloc')!;
  const main = p.modules.find((m) => m.type === 'fm1')!, lfo = p.modules.find((m) => m.type === 'lfo')!;
  const arp = addModule(p, DEFS.arp, 0, 0);
  p.cables = p.cables.filter((c) => !(c.to.module === alloc.id && c.to.port === 'keys'));
  for (const [from, port, to, input] of [[main.id, 'keys', arp.id, 'keys'], [arp.id, 'keys', alloc.id, 'keys'], [lfo.id, 'out', arp.id, 'rate']] as const)
    connect(p, DEFS, { module: from, port }, { module: to, port: input });
  fixtures.push(['arpeggiator-late', p]);
}
// A deliberately long, cheap signal chain leaves little simultaneous work but many logical values.
// Four effect lines exercise the actual placement limit, independently of the CPU estimate.
// Keep the lines tight enough to require the one-core allocation even with compact ports.
fixtures.push(['recovered-lines', recoveredLines(900)]);
// Elastic memory (elastic.ts): lines that do not fit as saved. Each echo is short, so every variant must play what the
// roomy reference plays with the lines whole. [type, parameters, bypassed]
const elastic: Record<string, [string, Record<string, number>, boolean?][]> = {
  'elastic-off-first': [['delay', { length: 1900, time: 250 }], ['delay', { length: 2400, time: 250 }, true]],
  'elastic-active': [['delay', { length: 1900, time: 250 }], ['delay', { length: 1700, time: 90, pingpong: 1 }], ['delay', { length: 1500, time: 301, rate: 1 }]],
  'elastic-reserved': [['delay', { length: reserveLength(1900), time: 250 }], ['delay', { length: 1900, time: 250 }], ['reverb', {}]],
  'elastic-synced': [['delay', { length: 1900, sync: 1 }], ['delay', { length: 2400, time: 250 }], ['chorus', {}, true]],
  'elastic-park': [['grain', {}], ['grain', {}], ['grain', {}], ['reverb', {}, true], ['grain', {}, true], ['chorus', {}, true]],
  'elastic-wavetable': [['delay', { length: 1900, time: 250 }], ['delay', { length: 1900, time: 250 }], ['wavetable', {}]],
};
for (const [name, fx] of Object.entries(elastic)) fixtures.push([name, make(name, (add, wire) => {
  const main = add('fm1', 0, 0), osc = add('osc', 0, 0, { level: .1 }), sum = add('output', 0, 0);
  wire(main, 'pitch', osc, 'pitch');
  for (const [type, params] of fx) {
    const m = add(type, 0, 0, params);
    if (type !== 'wavetable') wire(osc, 'out', m, 'in');
    wire(m, DEFS[type].outputs[0].name, sum, 'l');
  }
})]);
for (const [name, p] of fixtures) elastic[name]?.forEach(([, , off], i) => { if (off) p.modules[3 + i].bypass = true; });
setPatchCapacity(true, true, true);
const report = fixtures.map(([name, p], i) => {
  const { patch, groups } = deviceView(p, true);
  const count = signalBuffers(patch, groups), separate = signalBuffers(patch, groups, true);
  const pool = poolUse(patch, groups), memory = lineBudget(p, 0, false), budget = deviceBudget(p), shared = deviceBudget(p, 1), saved = lineBudget(p, 1, false);
  /** each module's line bytes as this count fits them, null when it cannot */
  const lineBytes = (lb: typeof memory): number[] | null => lb.fits ? patch.modules.map((m) => lb.modules.find((u) => u.id === m.id)?.bytes ?? 0) : null;
  /** the arena a budget's patch takes before its lines (the Wavetable's tables, D-190, go after them) */
  const beforeLines = (lb: typeof memory): number => lb.used - lb.lines - lb.wtTablesBytes;
  if (count.values !== pool.buffers || separate.physical !== pool.buffers) throw new Error(`${name}: logical count differs`);
  if (shared.lines.pool.physicalBuffers !== count.physical || saved.used - saved.wtTablesBytes !== memory.used - memory.wtTablesBytes - (count.values - count.physical) * BUF_BYTES || shared.cpu.use !== budget.cpu.use)
    throw new Error(`${name}: runtime editor budget differs from allocation proof`);
  const bin = encodePatch(p, true), file = `${String(i).padStart(2, '0')}.m1p`;
  writeFileSync(new URL(file, out), bin);
  return { name, file, bytes: bin.length, sha256: createHash('sha256').update(bin).digest('hex'), ...count,
    scheduledPhysical: deviceBuffers(p),   // (the default firmware's: the two-core schedule's while it fits, #802)
    compiledPhysical: signalBuffers(patch, groups, false, undefined, false).physical, // ENG_AOT omits rest_build
    recoverableBytes: (count.values - count.physical) * BUF_BYTES,
    lineArenaBytes: (() => {
      const sizes = memory.modules.flatMap((m) => Array(m.copies).fill(m.bytes / m.copies));
      const placement = linePlace(sizes, ARENA - beforeLines(memory));
      return placement ? sizes.reduce((n, bytes, i) => n + (placement[i] ? bytes : 0), 0) : null;
    })(),
    arenaBeforeLines: ARENA - beforeLines(memory),
    sharedArenaBeforeLines: ARENA - beforeLines(shared.lines),
    lineBytes: lineBytes(lineBudget(p)), sharedLineBytes: lineBytes(shared.lines), scheduledLineBytes: lineBytes(shared.playbackLines),
    sharedLinesFit: linePlace(memory.modules.flatMap((m) => Array(m.copies).fill(m.bytes / m.copies)),
      ARENA - beforeLines(memory) + (count.values - count.physical) * BUF_BYTES) !== null,
    memoryBytes: memory.used, cpuEstimate: budget.cpu.use, over: budget.over.map((x) => x.key) };
});
writeFileSync(new URL('expected.json', out), JSON.stringify(report, null, 2) + '\n');
console.log(`Wrote ${report.length} allocation fixtures to ${out.pathname}`);
