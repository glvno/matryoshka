// SPDX-License-Identifier: GPL-3.0-only
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, renameSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import type { AgreeSpec } from '../../src/controls-chart/agree.ts';
import { compile, type Chart } from '../../src/controls-chart/format.ts';

const root = fileURLToPath(new URL('../../../', import.meta.url));

/** Host time advances panel timers but never renders an audio block. A fill's pass cannot
 * finish here, even when its nominal end coincides with a real panel deadline. The symbolic
 * checker compiles the original chart, including the audio-driven transition. */
export function compilePanel(chart: Chart, spec: AgreeSpec, maxHeld: number) {
  const k = compile({ ...chart, maxHeld }, spec.settings);
  Object.assign(k.env, spec.env);
  for (const timer of k.timers)
    if (timer.t.id === 'fillPass') timer.paused = () => true;
  return k;
}

/** Compile exactly what was fingerprinted, including the generated panel bank and nested C headers. */
export function buildHarness(): string {
  const dir = `${root}build/controls-chart`;
  const flags = ['-O3', '-w', '-Wno-macro-redefined'];
  // Discard unrelated panel tests and their static display buffers from the saved state.
  const strip = process.platform === 'darwin' ? ['-Wl,-dead_strip'] : ['-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections'];
  const source = execFileSync('gcc', [...flags, '-E', 'firmware/test/statechart_agree.c'], { cwd: root, maxBuffer: 32 << 20 });
  const hash = createHash('sha256').update(execFileSync('gcc', ['--version'])).update(JSON.stringify([process.arch, flags, strip])).update(source).digest('hex');
  const bin = `${dir}/statechart_agree-${hash}`;
  if (!existsSync(bin)) {
    mkdirSync(dir, { recursive: true });
    const tmp = `${bin}.${process.pid}`;
    execFileSync('gcc', [...flags, ...strip, '-x', 'cpp-output', '-', '-o', tmp], { cwd: root, input: source });
    renameSync(tmp, bin);
  }
  return bin;
}
