// SPDX-License-Identifier: GPL-3.0-only
// The host flash and panel tests consume the same records as the instrument sender.
import { mkdirSync, writeFileSync } from 'node:fs';
import { makeAssembly, parentOf, promote } from '../src/assembly';
import { capturePreset } from '../src/device-presets';
import { wire } from '../src/groove-kits';
import { extractInstrument } from '../src/instrument-extract';
import { instrumentRecord } from '../src/instrument-record';
import { DEFS } from '../src/modules';
import { addModule, newPatch } from '../src/patch';
import { FM1_PRESETS } from '../src/presets';

const dir = new URL('../../build/', import.meta.url);
mkdirSync(dir, { recursive: true });
for (const [file, label, title] of [['glass', 'Silver Box', 'Glass Bass'], ['drums', '808 Kit', 'Copper Kit'], ['poly', 'Hera 6', 'Glass Chord']]) {
  const patch = FM1_PRESETS[label]();
  const result = extractInstrument(patch, patch.modules.find(m => m.type === 'steps')!.id);
  if ('refusal' in result) throw new Error(`${label}: ${result.refusal}`);
  const { source, kind } = result;
  const card = source.assemblies!.find(a => !parentOf(source, a.id) && !a.drawer)!;
  const id = card.instrument = `u:${file}`;
  const a = capturePreset(source, card, 'Original');
  const presets = [a, { ...a, name: 'Variation', values: a.values.map((v, k) => k ? v : v ? 0 : 1) }];
  const bytes = instrumentRecord({ format: 'matryoshka-instrument', version: 1, id, name: title, revision: 1, kind, source, presets });
  writeFileSync(new URL(`${file}.ins`, dir), bytes);
  console.log(`${title}: ${bytes.length} bytes, ${presets.length} presets`);
}

// A selector promoted through a child card: default 1, morph B 3, preset only 4.
// The other row's 7 is a tuning, not a sample dependency.
const patch = newPatch(DEFS), [main, out] = patch.modules;
const [lane, voice, player, amp] = ['steps', 'alloc', 'sampler', 'vca'].map((t, k) => addModule(patch, DEFS[t], 300 * k, 300));
wire(patch, main.id, 'keys', lane.id, 'keys');
wire(patch, lane.id, 'keys', voice.id, 'keys');
wire(patch, voice.id, 'pitch', player.id, 'pitch');
wire(patch, voice.id, 'gate', player.id, 'gate');
wire(patch, voice.id, 'gate', amp.id, 'cv');
wire(patch, player.id, 'out', amp.id, 'in');
wire(patch, amp.id, 'out', out.id, 'l');
const child = makeAssembly(patch, [player.id], 'Player');
promote(child, player.id, 'tune');
promote(child, player.id, 'sample');
const result = extractInstrument(patch, lane.id);
if ('refusal' in result) throw new Error(result.refusal);
const { source, kind } = result;
const card = source.assemblies!.find(a => !parentOf(source, a.id))!;
const id = card.instrument = 'u:samples';
const sampler = source.modules.find(m => m.type === 'sampler')!;
sampler.params.tune = 7;
sampler.params.sample = 0;
const off = capturePreset(source, card, 'Off');
sampler.params.sample = 4;
const four = capturePreset(source, card, 'Four');
sampler.params.sample = 1;
sampler.paramsB = { ...sampler.params, sample: 3 };
writeFileSync(new URL('samples.ins', dir), instrumentRecord({
  format: 'matryoshka-instrument', version: 1, id, name: 'Samples', revision: 1, kind, source, presets: [off, four],
}));
