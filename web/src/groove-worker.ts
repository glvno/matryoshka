// SPDX-License-Identifier: GPL-3.0-only
import './device-shown';
import { cpuSettings } from './cpu';
import { Fm1Engine } from './fm1-engine';
import { DEVICE_SR } from './modules';
import { DEVICE, encodePatch, setPatchCapacity } from './patchbin';
import { PATCH_HALF } from './patch-limits';
import { instruments, type Instrument, type PartChoice } from './groove-pair';
import { Planner, type Lineup } from './groove-plan';
import type { Patch } from './patch';

export type Job = { parts: PartChoice[]; units: number; wide: boolean; velLevel: number | null; add?: string } | { patches: Patch[]; wasm: string };
export type Reply = { catalog: readonly Instrument[] } | { lineup: Lineup } | { available: boolean } | { audio: Float32Array[]; rate: number } | { error: string };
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
    if ('parts' in data) {
      if (cpuSettings.velLevel !== data.velLevel || (DEVICE.bytes > PATCH_HALF) !== data.wide) {
        setPatchCapacity(data.wide);
        cpuSettings.velLevel = data.velLevel;
        planner = new Planner();
      }
      worker.postMessage(data.add === undefined ? { lineup: planner.arrange(data.parts, data.units) }
        : { available: planner.canAdd(data.parts, data.units, data.add) });
    } else await preview(data.patches, data.wasm);
  } catch (error) { worker.postMessage({ error: (error as Error).message }); }
};
worker.postMessage({ catalog: instruments() });
