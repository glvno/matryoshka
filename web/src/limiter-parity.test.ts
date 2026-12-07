// SPDX-License-Identifier: GPL-3.0-only
// The ear guard (D-1128) in both engines on the same blocks: engine.c's ear_guard (through the FM-1 engine's wasm,
// fm1e_guard) and engine.ts's, at every LIMITER value, on a full-scale square, a loud chord, a slow swell and a float
// state turned NaN. Each block's samples agree within a few Q16 steps, and both mute on the same block.
import { beforeAll, describe, expect, it } from 'vitest';
import { fm1EngineWasm } from './test-engine-wasm';
import { Engine } from './engine';
import { factoryPresets } from './factory-presets';
import { CHORD, renderPlay } from './headroom';
import { FM1_PRESETS } from './presets';

const N = 128;
interface GuardX { memory: WebAssembly.Memory; fm1e_l(): number; fm1e_r(): number; fm1e_limiter(v: number): void; fm1e_guard(n: number, nonfinite: number): number }
interface GuardTs { earGuard(l: Float32Array, r: Float32Array, off: number, n: number): void; eg: { nonfinite: boolean }; limiterMuted: boolean; setLimiter(v: number): void }

let wasm: WebAssembly.Module;
// (the run's one build of the engine, or the wait for it, test-engine-wasm.ts: 120 s as the other files that run it give,
// for a CI runner under coverage; the 10 s default timed out on release candidate 1.37.0, #1714)
beforeAll(async () => {
  wasm = new WebAssembly.Module(await fm1EngineWasm());
}, 120_000);

/** a signal: its blocks as Q16 integers (what the FM-1 engine's clamp hands the guard), and the block a float state turns NaN */
interface Signal { name: string; l: Int32Array; r: Int32Array; nanAt?: number }
const q16 = (x: number): number => Math.round(Math.max(-1, Math.min(1, x)) * 65536);
function signal(name: string, blocks: number, f: (i: number) => [number, number], nanAt?: number): Signal {
  const l = new Int32Array(blocks * N), r = new Int32Array(blocks * N);
  for (let i = 0; i < l.length; i++) {
    const [a, b] = f(i);
    l[i] = q16(a);
    r[i] = q16(b);
  }
  return { name, l, r, nanAt };
}

function signals(): Signal[] {
  factoryPresets();
  const [cl, cr] = renderPlay({ label: 'chord', patch: FM1_PRESETS['Hera 6'](), notes: CHORD.slice(0, 6), run: false }, 2);
  const chordBlocks = Math.floor(cl.length / N);
  return [
    signal('a full-scale square', 150, (i) => { const s = Math.floor(i / 50) % 2 ? -1 : 1; return [s, s]; }),
    signal('a loud chord (Hera 6, 6 keys, x 3)', chordBlocks, (i) => [3 * cl[i], 3 * cr[i]]),
    signal('a slow swell (a sine to full scale over 2 s)', 900, (i) => { const s = Math.min(1, i / 88236) * Math.sin(i * 0.0313); return [s, 0.8 * s]; }),
    signal('a float state turned NaN', 60, (i) => { const s = 0.3 * Math.sin(i * 0.05); return [s, s]; }, 20),
  ];
}

describe('the ear guard: engine.c and engine.ts agree (D-1128)', () => {
  it('every LIMITER value, every signal: the same samples and the same mute', () => {
    for (const sig of signals())
      for (let k = 0; k <= 4; k++) {
        const x = new WebAssembly.Instance(wasm, {}).exports as unknown as GuardX;
        const e = new Engine(44118) as unknown as GuardTs;
        x.fm1e_limiter(0);
        x.fm1e_limiter(k);
        e.setLimiter(k);
        const l = new Float32Array(N), r = new Float32Array(N);
        let worst = 0, mutedC = -1, mutedTs = -1;
        for (let b = 0; b * N < sig.l.length; b++) {
          const cl = new Int32Array(x.memory.buffer, x.fm1e_l(), N), cr = new Int32Array(x.memory.buffer, x.fm1e_r(), N);
          cl.set(sig.l.subarray(b * N, b * N + N));
          cr.set(sig.r.subarray(b * N, b * N + N));
          for (let i = 0; i < N; i++) {
            l[i] = sig.l[b * N + i] / 65536;
            r[i] = sig.r[b * N + i] / 65536;
          }
          const nan = b === sig.nanAt;
          const mc = x.fm1e_guard(N, nan ? 1 : 0);
          if (nan && k) e.eg.nonfinite = true;   // (the browser engine's check: a non-finite sample at its output stage)
          e.earGuard(l, r, 0, N);
          const ol = new Int32Array(x.memory.buffer, x.fm1e_l(), N), or = new Int32Array(x.memory.buffer, x.fm1e_r(), N);
          for (let i = 0; i < N; i++) worst = Math.max(worst, Math.abs(ol[i] / 65536 - l[i]), Math.abs(or[i] / 65536 - r[i]));
          if (mc && mutedC < 0) mutedC = b;
          if (e.limiterMuted && mutedTs < 0) mutedTs = b;
        }
        const what = `${sig.name}, LIMITER ${k ? `-${3 * k} dB` : 'OFF'}`;
        expect(mutedTs, `${what}: the block it mutes on`).toBe(mutedC);
        expect(worst, `${what}: the largest difference`).toBeLessThan(0.004);
        if (k && sig.name.startsWith('a full-scale')) expect(mutedC, what).toBe(85);
        if (k && sig.nanAt !== undefined) expect(mutedC, what).toBe(sig.nanAt);
        if (!k) expect(mutedC, what).toBe(-1);
      }
  });
});
