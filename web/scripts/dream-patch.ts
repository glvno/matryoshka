// SPDX-License-Identifier: GPL-3.0-only
// #2066. From web/: node scripts/dream-patch.ts [--write] (Node 24).
// --write regenerates the standalone editor JSON. Otherwise compare it byte for byte.
// --sends-only leaves out the inserts. --out FILE writes the FM-1 binary for m1emu cpu.
import assert from 'node:assert/strict';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { createServer } from 'vite';
import type { AssemblyInst } from '../src/assembly';
import type { Device } from '../src/pages';
import type { Patch } from '../src/patch';

// Pin the requested combination rather than letting the solver substitute cheaper
// effects. Only expose the candidate constructor inside this in-memory Vite run.
const server = await createServer({
  root: fileURLToPath(new URL('../', import.meta.url)), configFile: false,
  server: { middlewareMode: true, watch: null, hmr: false }, optimizeDeps: { noDiscovery: true },
  plugins: [{ name: 'dream-measurements', enforce: 'pre', transform(code, id) {
    if (id.endsWith('/src/groove-pair.ts')) return code + '\nexport { prepare, build };';
  } }],
});
const load = (name: string) => server.ssrLoadModule(`/src/${name}.ts`);
try {
  const [builder, bin, asm, { cpuSettings }, { DEFS }, { validatePatch, hasMorph }, { devicesOf }] = await Promise.all([
    'groove-pair', 'patchbin', 'assembly', 'cpu', 'modules', 'patch', 'pages',
  ].map(load));
  cpuSettings.warnOnly = true;
  const names = ['Monolith D', 'Monolith D', 'Hera 6', 'Verona Drum 1'];
  // The rig's arrangement uses eight Hera voices. Give the two remaining
  // module slots to its chord and arpeggio controls, initially bypassed.
  const group = builder.prepare(names.map(name => {
    const pad = name === 'Hera 6';
    return { name, minVoices: pad ? 8 : 1, keepFx: false, arp: pad, harmony: pad };
  }), false);
  if (typeof group === 'string') throw new Error(group);
  const sendsOnly = process.argv.includes('--sends-only');
  const candidate = builder.build(group, { mask: 0, inserts: sendsOnly ? 0 : group.original, shared: true, score: 0 });
  const source: Patch = candidate.set(group.minimum, 'full', false);
  const cards = (asm.assembliesOf(source) as AssemblyInst[]).filter(a => !asm.parentOf(source, a.id));
  const effects: string[] = [];
  for (const card of cards) {
    const drawer = asm.drawerOf(source, card.id);
    for (const fx of drawer ? asm.effectsOf(source, drawer) : card.chain ? [card] : []) {
      asm.bypassAssembly(source, fx, false);
      effects.push(fx.label);
    }
  }
  // Exercise both returns and all six voices, rather than just allocating them.
  for (const type of ['delay', 'reverb']) {
    const bus = cards.find(a => a.label === (type === 'delay' ? 'Delay bus' : 'Reverb bus'))!;
    const mixer = source.modules.find(m => m.id === bus.params[0].module)!;
    assert.equal(mixer.type, 'mixer');
    for (let i = 1; i <= 4; i++) {
      assert(source.cables.some(c => c.to.module === mixer.id && c.to.port === `in${i}`));
      if (type === 'delay') mixer.params[`l${i}`] = .08;
      assert(mixer.params[`l${i}`] > 0);
    }
  }
  const tracks = source.modules.filter(m => m.type === 'steps');
  assert.deepEqual(tracks.map(t => t.name), ['BASS', 'LEAD', 'PAD', 'DRUMS']);
  const pad = tracks[2].notes!;
  pad.push(...[71, 76].map(note => ({ ...pad[0], note })));
  assert.equal(new Set(pad.filter(n => !n.at).map(n => n.note)).size, 6);
  assert.deepEqual(source.modules.filter(m => m.type === 'alloc').map(m => m.params.voices), [1, 1, 8, 1]);
  const { keyFeed } = await load('key-routing');
  const arp = keyFeed(source, source.modules.find(m => m.type === 'alloc' && m.params.voices === 8));
  const harmony = keyFeed(source, arp);
  assert.deepEqual([arp.type, harmony.type, keyFeed(source, harmony).id], ['arp', 'harm', tracks[2].id]);
  assert(arp.bypass && harmony.bypass);
  assert.deepEqual(candidate.budget().over, []);
  assert.equal(source.modules.filter(m => m.type === 'drummap').length, 2);
  validatePatch(source, DEFS);
  const json = JSON.stringify(source) + '\n';
  const fixture = new URL('./dream-patch.json', import.meta.url);
  const patch: Patch = validatePatch(JSON.parse(json), DEFS);
  const w = bin.layout(patch), { p, v, devs } = w;
  // The binary can silently omit a device, page or individual control.
  assert.deepEqual(devs, devicesOf(patch, DEFS));
  for (const [i, name] of group.names.entries()) {
    const device = devs.find((d: Device) => d.name === name);
    assert.equal(device.track, tracks[i].id, `${name}: missing independent track`);
    assert(tracks[i].notes!.length > 0);
  }
  assert(!w.links.length && !hasMorph(p));
  const budget = bin.deviceBudget(patch, 1);
  assert.deepEqual(budget.over, []);
  assert.equal(v, bin.FORMAT_CABLE16);
  const measured = bin.encodePatch(patch, false, 0, 1);
  assert.equal(measured.length, w.size);
  const report = {
    tracks: tracks.map(t => ({ name: t.name, notes: t.notes!.length })), effects,
    devices: devs.map((d: Device) => ({
      name: d.name, pages: d.pages.length, rows: d.pages.reduce((n, page) => n + page.rows.length, 0),
    })),
    format: v, encoded: measured.length, withReserve: w.size + w.reserve,
    limits: budget.items, cpu: budget.cpu.use, memory: budget.lines,
    playbackMemory: budget.playbackLines === budget.lines ? 'same' : budget.playbackLines,
  };
  if (sendsOnly) assert.deepEqual(effects.sort(), ['Delay bus', 'Reverb bus']);
  else if (process.argv.includes('--write')) writeFileSync(fixture, json);
  else assert(readFileSync(fixture, 'utf8') === json, 'Fixture differs. Regenerate with --write.');
  const out = process.argv.indexOf('--out');
  if (out !== -1) writeFileSync(process.argv[out + 1], measured);
  console.log(JSON.stringify(report, null, 2));
} finally {
  await server.close();
}
