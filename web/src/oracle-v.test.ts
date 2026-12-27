// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { releasePreset } from './cpu-survey';
import { Engine } from './engine';
import { Fm1Engine } from './fm1-engine';
import { DEVICE_SR } from './modules';
import type { Patch } from './patch';
import { encodePatch } from './patchbin';
import { FM1_PRESETS } from './presets';
import { fm1EngineWasm } from './test-engine-wasm';

const oracle = FM1_PRESETS['Oracle V'];

it('keeps the released Oracle V chord and release exact until Vintage or filter rev moves', async () => {
  const wasm = new WebAssembly.Module(await fm1EngineWasm());
  const render = (patch: Patch) => {
    const engine = new Fm1Engine(wasm, DEVICE_SR);
    expect(engine.apply({ op: 'load', bin: encodePatch(patch, true, 0, 1) })).toBe(0);
    const notes = [48, 55, 60, 64, 71];
    const audio = new Float32Array(256 * 256);
    for (const note of notes) engine.hear({ t: 'on', note, vel: 100 });
    for (let i = 0; i < audio.length; i += 256) {
      if (i === audio.length / 2) for (const note of notes) engine.hear({ t: 'off', note });
      engine.render(audio.subarray(i, i + 128), audio.subarray(i + 128, i + 256));
    }
    return audio;
  };
  const released = render(releasePreset('Oracle V'));
  expect(released.some(x => Math.abs(x) > 0.01)).toBe(true);
  const differs = (audio: Float32Array) => audio.some((x, i) => x !== released[i]);
  expect(differs(render(oracle()))).toBe(false);
  for (const [label, value] of [['vintage', 1], ['filter rev', 0]] as const) {
    const p = oracle(), row = p.assemblies!.find(a => a.name === 'Oracle V')!.params.find(r => r.label === label)!;
    p.modules.find(m => m.id === row.module)!.params[row.param] = value;
    expect(differs(render(p)), label).toBe(true);
  }
});

it('rounds the four manual chord offsets to semitones only in unison', () => {
  const p = oracle(), card = p.assemblies!.find(a => a.name === 'Oracle V')!;
  const part = p.modules.find(m => m.type === 'alloc')!;
  const pitches = [0, 4, 7, 12, 16];
  for (let i = 1; i < pitches.length; i++) {
    const r = card.params.find(x => x.label === `chord ${i + 1}`)!;
    p.modules.find(m => m.id === r.module)!.params[r.param] = pitches[i] / 12 + 0.01;
  }
  const e = new Engine(DEVICE_SR);
  e.load(p);
  const glide = p.modules.find(m => m.type === 'glide')!;
  const play = () => {
    e.noteOn(60);
    e.render(new Float32Array(2048), new Float32Array(2048));
    return e.probeVoices(glide.id, 'out')!.map(v => Math.round(v[127] * 12));
  };
  expect(play()[0]).toBe(0);
  e.allNotesOff();
  e.setParam(part.id, 'unison', 1);
  expect(play()).toEqual(pitches);
});

it('applies the bend range and shapes velocity and aftertouch independently', () => {
  const p = oracle(), card = p.assemblies!.find(a => a.name === 'Oracle V')!;
  const row = (label: string) => card.params.find(r => r.label === label)!;
  const e = new Engine(DEVICE_SR);
  e.load(p);
  e.noteOn(60, 0.5);
  e.aftertouch(0.5);
  e.bend(1);
  const glide = p.modules.find(m => m.type === 'glide')!;
  const read = () => {
    e.render(new Float32Array(2048), new Float32Array(2048));
    return [
      Math.round(e.probeVoices(glide.id, 'out')![0][127] * 12),
      e.probeVoices(row('vel curve').module, 'out')![0][127],
      e.probe(row('at curve').module, 'out')![127],
    ];
  };
  const velocity = 64 / 127; // key velocity snaps to a MIDI step
  expect(read()).toEqual([2, expect.closeTo(velocity, 6), 0.5]);
  const set = (label: string, value: number) => e.setParam(row(label).module, row(label).param, value);
  set('bend range', 0.5);
  set('at curve', 1);
  expect(read()).toEqual([6, expect.closeTo(velocity, 6), 0.25]);
  set('vel curve', 1);
  expect(read()).toEqual([6, expect.closeTo(velocity ** 2, 6), 0.25]);
});
