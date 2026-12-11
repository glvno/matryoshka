// SPDX-License-Identifier: GPL-3.0-only
// The ear guard (GLO › SOUND › OUTPUT › LIMITER, 1.36.3; engine.c ear_guard): the browser engine's copy, DEVICE_SETTINGS' read [2]
import { describe, expect, it } from 'vitest';
import { Engine } from './engine';
import { CMD, deviceSettingsLimiterFrame, frame, parse, parseDeviceSettingsLimiter } from './protocol';
import { emptyPatch } from './patch';

interface Guarded { earGuard(l: Float32Array, r: Float32Array, off: number, n: number): void; eg: { nonfinite: boolean } }
const N = 128;
/** an engine with LIMITER at k (OFF as made: the worklet sets it) */
function guarded(k = 2): Engine {
  const e = new Engine(44100);
  e.setLimiter(k);
  return e;
}
/** `blocks` blocks of `f(i)` on both sides through the guard; the last block */
function run(e: Engine, blocks: number, f: (i: number) => number): Float32Array {
  const l = new Float32Array(N), r = new Float32Array(N);
  for (let b = 0; b < blocks; b++) {
    for (let i = 0; i < N; i++) l[i] = r[i] = f(b * N + i);
    (e as unknown as Guarded).earGuard(l, r, 0, N);
  }
  return l;
}
const rms = (x: Float32Array): number => Math.sqrt(x.reduce((s, v) => s + v * v, 0) / x.length);
const sine = (i: number): number => Math.sin((2 * Math.PI * i) / 64);   // (full scale, two periods a block: -3 dB RMS in each)

describe('the ear guard', () => {
  it('caps a full-scale sine at about -6 dB RMS at k = 2, and passes it untouched OFF', () => {
    expect(new Engine(44100).limiter).toBe(0);
    const e = guarded();
    expect(20 * Math.log10(rms(run(e, 200, sine)))).toBeCloseTo(-6, 1);
    expect(e.limiterMuted).toBe(false);
    const off = guarded(0);
    const out = run(off, 200, sine);
    for (let i = 0; i < N; i++) expect(out[i]).toBe(Math.fround(sine(199 * N + i)));
  });
  it('mutes a full-scale square after 86 blocks, until a load or OFF', () => {
    const e = guarded();
    const sq = (i: number): number => (i & 64 ? 1 : -1);
    run(e, 85, sq);
    expect(e.limiterMuted).toBe(false);
    run(e, 1, sq);
    expect(e.limiterMuted).toBe(true);
    expect(rms(run(e, 1, sq))).toBe(0);
    e.load(emptyPatch());
    expect(e.limiterMuted).toBe(false);
    run(e, 86, sq);
    expect(e.limiterMuted).toBe(true);
    e.setLimiter(0);
    expect(e.limiterMuted).toBe(false);
    expect(rms(run(e, 1, sq))).toBe(1);
  });
  it('mutes on a non-finite sample', () => {
    const e = guarded();
    (e as unknown as Guarded).eg.nonfinite = true;   // (what render sets for a NaN or infinite sample at the output)
    run(e, 1, sine);
    expect(e.limiterMuted).toBe(true);
    expect(rms(run(e, 1, sine))).toBe(0);
  });
});

describe("DEVICE_SETTINGS' read [2] (1.36.3)", () => {
  const name = [...Array.from('RIG', (c) => c.charCodeAt(0)), ...Array(13).fill(0)], serial = Array.from({ length: 16 }, (_, i) => i);
  const reply = (status: number, ...more: number[]) => parse(frame(CMD.deviceSettingsReply, [status, ...name, 40, ...serial, ...more]));
  it('answers the 35 bytes and LIMITER; older firmware refuses it', () => {
    expect(parse(deviceSettingsLimiterFrame())).toEqual({ cmd: CMD.deviceSettings, payload: [2] });
    for (const k of [0, 2, 4]) expect(parseDeviceSettingsLimiter(reply(0, 35, k))).toEqual({ name: 'RIG', returnLevel: 40, serial: '000102030405060708090A0B0C0D0E0F', velLevel: 35, limiter: k });
    expect(parseDeviceSettingsLimiter(reply(1))).toBeNull();
    expect(() => parseDeviceSettingsLimiter(reply(0, 35))).toThrow('incomplete');
    expect(() => parseDeviceSettingsLimiter(reply(0, 35, 5))).toThrow('invalid');
    expect(() => parseDeviceSettingsLimiter(reply(0, 101, 2))).toThrow('invalid');
  });
});
