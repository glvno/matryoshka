// SPDX-License-Identifier: GPL-3.0-only
// The charts the commands know, by name: the spike's test chart, and (as they land) MODERN's slices.
import type { AgreeSpec } from '../../src/controls-chart/agree.ts';
import type { Chart } from '../../src/controls-chart/format.ts';
import { MINI, MINI_AGREE } from '../../src/controls-chart/modern/modern.ts';
import { SPIKE_AGREE, SPIKE_SLICE } from '../../src/controls-chart/spike-slice.ts';

const CHARTS: Record<string, { chart: Chart; spec: AgreeSpec }> = {
  spike: { chart: SPIKE_SLICE, spec: SPIKE_AGREE },
  mini: { chart: MINI, spec: MINI_AGREE },
};

export function chartNamed(name: string): { chart: Chart; spec: AgreeSpec } {
  const c = CHARTS[name];
  if (!c) throw new Error(`controls-chart: no chart ${name} (${Object.keys(CHARTS).join(', ')})`);
  return c;
}
export const chartNames = (): string[] => Object.keys(CHARTS);
