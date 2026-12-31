// SPDX-License-Identifier: GPL-3.0-only
import './device-shown';
import { cpuSettings } from './cpu';
import { Fm1Engine } from './fm1-engine';
import { DEVICE_SR } from './modules';
import { encodePatch, setPatchCapacity } from './patchbin';
import { instruments, whyNot, type Instrument, type PartChoice } from './groove-pair';
import { Planner, type Lineup } from './groove-plan';
import type { Patch } from './patch';

/** `ask`: only whether the parts fit, or why they do not fit one FM-1, instead of the whole lineup */
export type Job = { wide: boolean; compact: boolean; pooled: boolean; voicePool: boolean; elastic: boolean } & (
  { parts: PartChoice[]; units: number; cpu: typeof cpuSettings; ask?: 'fits' | 'why' } | { patches: Patch[]; wasm: string }
);
export type Reply = { catalog: readonly Instrument[] } | { lineup: Lineup } | { fits: boolean } | { why: string[] } | { audio: Float32Array[]; rate: number } | { error: string };
const worker = globalThis as unknown as { onmessage(e: MessageEvent<Job>): void; postMessage(reply: Reply, transfer?: Transferable[]): void };
let engine: WebAssembly.Module | undefined;
let planner = new Planner();

// Two bars at 120 bpm. Each FM-1 starts at frame zero, with its own clock and effect state.
async function preview(patches: Patch[], wasm: string) {
  engine ??= await WebAssembly.compileStreaming(fetch(wasm));
  const frames = DEVICE_SR * 4;
  const audio = [new Float32Array(frames), new Float32Array(frames)];
  const l = new Float32Array(128), r = new Float32Array(128);
  const gain = 0.65 / patches.length;
  for (const patch of patches) {
    const player = new Fm1Engine(engine, DEVICE_SR);
    if (player.apply({ op: 'load', bin: encodePatch(patch, false, 0, 1) })) throw new Error(`The FM-1 engine could not load ${patch.name}.`);
    player.hear({ t: 'tempo', bpm: 120 });
    player.hear({ t: 'transport', on: true });
    for (let at = 0; at < frames; at += l.length) {
      const n = Math.min(l.length, frames - at);
      player.render(l, r, n);
      for (let i = 0; i < n; i++) {
        audio[0][at + i] += gain * l[i];
        audio[1][at + i] += gain * r[i];
      }
    }
  }
  worker.postMessage({ audio, rate: DEVICE_SR }, audio.map(c => c.buffer));
}
worker.onmessage = async ({ data }) => {
  try {
    setPatchCapacity(data.wide, true, data.compact, data.pooled, data.voicePool, undefined, data.elastic);
    if ('parts' in data) {
      if (cpuSettings.velLevel !== data.cpu.velLevel || cpuSettings.warnOnly !== data.cpu.warnOnly) {
        Object.assign(cpuSettings, data.cpu);
        planner = new Planner();
      }
      worker.postMessage(data.ask === 'fits' ? { fits: planner.fits(data.parts, data.units) }
        : data.ask === 'why' ? { why: whyNot(data.parts) } : { lineup: planner.arrange(data.parts, data.units) });
    } else await preview(data.patches, data.wasm);
  } catch (error) { worker.postMessage({ error: (error as Error).message }); }
};
worker.postMessage({ catalog: instruments() });
