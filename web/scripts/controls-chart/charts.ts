// SPDX-License-Identifier: GPL-3.0-only
// The charts the commands know, by name: the spike's test chart, and MODERN's (modern.ts CHARTS: 'S1', 'S1/play',
// 'S1+S2' ..), each with the fixtures its agreement runs start from (modern.ts RUNS; --fixture picks one, else the first).
import type { AgreeSpec } from '../../src/controls-chart/agree.ts';
import type { Chart } from '../../src/controls-chart/format.ts';
import { CHARTS, RUNS, specOf } from '../../src/controls-chart/modern/modern.ts';
import { SPIKE_AGREE, SPIKE_SLICE } from '../../src/controls-chart/spike-slice.ts';

export function chartNamed(name: string, fixture?: string): { chart: Chart; spec: AgreeSpec; fixtures: string[] } {
  if (name === 'spike') return { chart: SPIKE_SLICE, spec: SPIKE_AGREE, fixtures: [SPIKE_AGREE.fixture] };
  const chart = CHARTS[name];
  if (!chart) throw new Error(`controls-chart: no chart ${name} (spike, ${Object.keys(CHARTS).join(', ')})`);
  const fixtures = RUNS[name];
  const f = fixture ?? fixtures[0];
  if (!fixtures.includes(f)) throw new Error(`controls-chart: ${name} runs from ${fixtures.join(', ')}, not ${f}`);
  return { chart, spec: specOf(f, name), fixtures };
}
export const chartNames = (): string[] => ['spike', ...Object.keys(CHARTS)];
