// SPDX-License-Identifier: GPL-3.0-only
import { RUNS } from '../../src/controls-chart/modern/modern.ts';

// Split STEPS by fixture first. The longest two-held runs are STEP RECORD + LIVE TAKE, then
// the other joined STEPS charts. At three held even STEPS alone needs several runners.
function partsFor(chart: string, full: boolean): number {
  const [pages, group] = chart.split('/');
  if (!pages.startsWith('S1') || !['keys', 'layers', 'history'].includes(group)) return 1;
  if (pages === 'S1+S5+S6') return 8;
  if (full) return group === 'history' ? 3 : 6;
  if (pages !== 'S1') return 4;
  return group === 'history' ? 2 : 1;
}

export function agreementJobs(charts: string[], full: boolean) {
  const jobs = charts.flatMap((chart) => {
    const parts = partsFor(chart, full);
    const fixtures = chart.startsWith('S1') ? RUNS[chart] : [RUNS[chart].join(' ')];
    return fixtures.flatMap((names, i) => Array.from({ length: parts }, (_, p) => ({
      chart, fixtures: names, part: `${p + 1}/${parts}`, check: i === 0 && p === 0,
    })));
  });
  if (jobs.length > 256) throw new Error(`agreement: ${jobs.length} jobs exceed the Actions matrix limit`);
  // Queue the long walks first, not after a wave of short jobs.
  return jobs.sort((a, b) => partsFor(b.chart, full) - partsFor(a.chart, full));
}
