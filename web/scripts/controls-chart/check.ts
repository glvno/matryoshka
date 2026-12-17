// SPDX-License-Identifier: GPL-3.0-only
// The checker (D-1964) on a chart, for each value of its settings: prints the sizes and every problem; exit 1 on any.
// --broken: the checker's own test, the spike chart's broken copies, each of which must be rejected.
//   (in web/) npm run chart-check -- [--chart NAME] [--held N] [--json OUT] [--broken]
import { writeFileSync } from 'node:fs';
import { runVariants } from '../../src/controls-chart/broken.ts';
import { chartSize, checkAll } from '../../src/controls-chart/check.ts';
import { chartNamed } from './charts.ts';

const arg = (name: string, d: string) => (process.argv.includes(name) ? process.argv[process.argv.indexOf(name) + 1] : d);
const t0 = performance.now();
if (process.argv.includes('--broken')) {
  const res = runVariants();
  for (const r of res) {
    console.log(`${r.caught ? 'REJECTED' : 'MISSED  '} ${r.id}: ${r.mistake}`);
    for (const m of r.messages) console.log(`    ${m.kind}: ${m.msg}`);
  }
  process.exitCode = res.every((r) => r.caught) ? 0 : 1;
} else {
  const name = arg('--chart', 'spike');
  const { chart } = chartNamed(name);
  const c = { ...chart, maxHeld: Number(arg('--held', String(chart.maxHeld))) };
  const { reports, problems, unreached } = checkAll(c);
  console.log(`${name}: ${JSON.stringify(chartSize(c))}`);
  for (const r of reports) console.log(`  ${JSON.stringify(r.vals)} ${r.maxHeld} held: ${r.configs} configurations, ${r.transitions} transitions ` +
    `(${r.moving} moving), held ${JSON.stringify(r.heldHistogram)}, home in <= ${r.maxEscapeTaps} HOME taps` +
    `${r.bypassed.length ? ', bypassed: ' + r.bypassed.join(', ') : ''} (${r.seconds.toFixed(1)} s)`);
  const fails = c.partial ? problems : [...problems, ...unreached];
  for (const p of fails) console.log(`FAIL ${p.kind}: ${p.msg}`);
  if (c.partial) for (const p of unreached) console.log(`  (not in this slice) ${p.kind}: ${p.msg}`);
  console.log(`${fails.length} problems, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
  const j = process.argv.indexOf('--json');
  if (j > 0) writeFileSync(process.argv[j + 1], JSON.stringify({ chart: chartSize(c), reports: reports.map((r) => ({ vals: r.vals, maxHeld: r.maxHeld,
    configs: r.configs, transitions: r.transitions, moving: r.moving, heldHistogram: r.heldHistogram, maxEscapeTaps: r.maxEscapeTaps,
    bypassed: r.bypassed, seconds: r.seconds })), problems, unreached }, null, 1));
  process.exitCode = fails.length ? 1 : 0;
}
