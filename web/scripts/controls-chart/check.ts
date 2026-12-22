// SPDX-License-Identifier: GPL-3.0-only
// The checker (D-1964) on a chart, for each value of its settings: prints the sizes and every problem; exit 1 on any.
// --broken: the checker's own test, the spike chart's broken copies, each of which must be rejected.
// --chart NAME/*: NAME with the core buttons and each button group in turn (modern.ts GROUPS); a rule, state or effect
// fails reach only when no group's chart reaches it.
// --independence: the static check (independence.ts) on a slice with all fourteen buttons (--chart S1, S2 .., or S1+S2):
// which button groups' proofs compose, and the rules that link the others. Exit 1 when a rule depends on buttons that no group holds together.
//   (in web/) npm run chart-check -- [--chart NAME] [--held N] [--limit CONFIGS] [--json OUT] [--broken | --independence]
import { writeFileSync } from 'node:fs';
import { runVariants } from '../../src/controls-chart/broken.ts';
import { chartSize, checkAll, checkGroups, valuations, type Report } from '../../src/controls-chart/check.ts';
import { symbolicJoin } from '../../src/controls-chart/symbolic.ts';
import { unreached as missing } from '../../src/controls-chart/join.ts';
import { independence, ruleName, whyName } from '../../src/controls-chart/independence.ts';
import { allButtons, CORE, GROUPS } from '../../src/controls-chart/modern/modern.ts';
import { chartNamed, chartNames } from './charts.ts';

const arg = (name: string, d: string) => (process.argv.includes(name) ? process.argv[process.argv.indexOf(name) + 1] : d);
const limit = process.argv.includes('--limit') ? Number(arg('--limit', '0')) : undefined;   // (configurations per check: check.ts explore, 50 million by default)
const t0 = performance.now();
if (process.argv.includes('--broken')) {
  const res = runVariants();
  for (const r of res) {
    console.log(`${r.caught ? 'REJECTED' : 'MISSED  '} ${r.id}: ${r.mistake}`);
    for (const m of r.messages) console.log(`    ${m.kind}: ${m.msg}`);
  }
  process.exitCode = res.every((r) => r.caught) ? 0 : 1;
} else if (process.argv.includes('--independence')) {
  const name = arg('--chart', 'S1+S2');
  const r = independence(allButtons(name), CORE, GROUPS);
  console.log(`${name}, all buttons; core ${CORE.join(' ')}; groups ${Object.entries(GROUPS).filter(([g]) => g).map(([g, bs]) => `${g} (${bs.join(' ')})`).join(', ')}`);
  console.log(`  owned: ${Object.entries(r.owned).map(([reg, b]) => `${reg} by ${b}`).join(', ') || 'none'}`);
  console.log(`  carrying: ${Object.entries(r.carries).map(([reg, m]) => `${reg} (${Object.entries(m).map(([b, by]) => `${b}: ${ruleName(by)}`).join('; ')})`).join(', ') || 'none'}`);
  for (const p of r.pairs) {
    if (p.coveredBy.length) { console.log(`  ${p.a} + ${p.b}: proved together (${p.coveredBy.join(', ')})`); continue; }
    console.log(`  ${p.a} + ${p.b}: ${p.links.length ? `interact, ${p.links.length} rules` : 'independent'}`);
    for (const l of p.links.slice(0, 4)) console.log(`      ${ruleName(l.rule)}: ${p.a} ${whyName(l.a)}, ${p.b} ${whyName(l.b)}`);
  }
  for (const g of r.groups) console.log(`  groups ${g.g} and ${g.h}: ${g.independent ? 'independent' : 'interact (' + g.pairs.map((p) => `${p.a} + ${p.b}`).join(', ') + ')'}`);
  for (const n of r.needs) console.log(`  needs ${n.buttons.join(' ')} proved together: ${n.rules.length} rules, e.g. ${n.rules.slice(0, 3).map(ruleName).join(', ')}`);
  console.log(`${r.needs.length} sets of buttons no group holds together; ${r.groups.filter((g) => !g.independent).length} of ${r.groups.length} group pairs share a rule, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
  const j = process.argv.indexOf('--json');
  if (j > 0) writeFileSync(process.argv[j + 1], JSON.stringify(r, null, 1));
  process.exitCode = r.needs.length ? 1 : 0;
} else if (process.argv.includes('--symbolic')) {
  const name = arg('--chart', 'spike');
  const charts = name.endsWith('/*') ? groupCharts(name.slice(0, -2)) : [chartNamed(name).chart];
  const results = charts.flatMap((chart) => {
    const c = { ...chart, maxHeld: Number(arg('--held', String(chart.maxHeld))) };
    return valuations(c).map((_, i) => {
      const r = symbolicJoin(c, i);
      console.log(`${c.id} setting ${i}: ${r.checks[0].reports[0].configs} configurations, home in <= ${r.taps} HOME taps`);
      return r;
    });
  });
  const problems = results.flatMap((r) => [...r.problems, ...r.checks[0].problems.map((p) => ({ ...p, msg: `${r.checks[0].id}: ${p.msg}` }))]);
  const unreached = missing(results.flatMap((r) => r.items));
  if (charts[0].partial) {
    for (const p of unreached) console.log(`  (not in this slice) ${p.kind}: ${p.msg}`);
  } else problems.push(...unreached);
  for (const p of problems) console.log(`FAIL ${p.kind}: ${p.msg}`);
  console.log(`${problems.length} problems, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
  process.exitCode = problems.length ? 1 : 0;
} else if (arg('--chart', '').endsWith('/*')) {
  const base = arg('--chart', '').slice(0, -2);
  const held = Number(arg('--held', '3'));
  const charts = groupCharts(base).map((chart) => ({ ...chart, maxHeld: held }));
  const { checks, unreached } = checkGroups(charts, limit);
  const fails = [...checks.flatMap((c) => c.problems.map((p) => ({ ...p, msg: `${c.chart.id}: ${p.msg}` }))), ...(charts[0].partial ? [] : unreached)];
  for (const c of checks) for (const r of c.reports) console.log(`  ${c.chart.id} ${reportLine(r)}`);
  for (const p of fails) console.log(`FAIL ${p.kind}: ${p.msg}`);
  if (charts[0].partial) for (const p of unreached) console.log(`  (not in this slice) ${p.kind}: ${p.msg}`);
  console.log(`${fails.length} problems, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
  process.exitCode = fails.length ? 1 : 0;
} else {
  const name = arg('--chart', 'spike');
  const { chart } = chartNamed(name);
  const c = { ...chart, maxHeld: Number(arg('--held', String(chart.maxHeld))) };
  const { reports, problems, unreached } = checkAll(c, limit);
  console.log(`${name}: ${JSON.stringify(chartSize(c))}`);
  for (const r of reports) console.log(`  ${reportLine(r)}`);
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

function groupCharts(base: string) {
  return [base, ...chartNames().filter((name) => name.startsWith(`${base}/`))].map((name) => chartNamed(name).chart);
}

function reportLine(r: Report): string {
  return `${JSON.stringify(r.vals)} ${r.maxHeld} held: ${r.configs} configurations, ${r.transitions} transitions ` +
    `(${r.moving} moving), held ${JSON.stringify(r.heldHistogram)}, home in <= ${r.maxEscapeTaps} HOME taps` +
    `${r.bypassed.length ? ', bypassed: ' + r.bypassed.join(', ') : ''} (${r.seconds.toFixed(1)} s)`;
}
