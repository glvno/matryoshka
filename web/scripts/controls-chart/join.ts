// SPDX-License-Identifier: GPL-3.0-only
// The join check (join.ts, D-1964) on all of MODERN: each button group's slices to the fixed point of their hand-overs,
// then reach over every group. Exit 1 on any problem.
//   (in web/) npm run chart-join -- [--held N] [--group G ..] [--limit CONFIGS] [--json OUT]
//   --group: only these groups ('' or core for the core alone; default all), and reach is left to --combine;
//   --json OUT: the groups' problems and what reach counts, for --combine;
//   --combine A.json B.json ..: what no group's join reaches, over the files (CI's group jobs), exit 1 on any problem
//   or when the proof record (src/controls-chart/proof.json) does not cover the chart as it is.
//   --stamp (over every group, or with --combine): write the proof record, which export-defs reads (proof.ts), instead
//   of checking it.
import { readFileSync, writeFileSync } from 'node:fs';
import { join, unreached, type Item } from '../../src/controls-chart/join.ts';
import type { Problem } from '../../src/controls-chart/check.ts';
import { GROUPS, joinParts } from '../../src/controls-chart/modern/modern.ts';
import { staleProof, writeProof } from './proof.ts';

const argv = process.argv;
const arg = (name: string, d: string) => (argv.includes(name) ? argv[argv.indexOf(name) + 1] : d);
const t0 = performance.now();
interface Out { held: number; groups: string[]; problems: Problem[]; items: Item[] }

let out: Out;
if (argv.includes('--combine')) {
  const files = argv.slice(argv.indexOf('--combine') + 1).filter((f) => !f.startsWith('--'));
  const all = files.map((f) => JSON.parse(readFileSync(f, 'utf8')) as Out);
  out = { held: Math.min(...all.map((o) => o.held)), groups: all.flatMap((o) => o.groups), problems: all.flatMap((o) => o.problems), items: all.flatMap((o) => o.items) };
} else {
  const held = Number(arg('--held', '3'));
  const limit = argv.includes('--limit') ? Number(arg('--limit', '0')) : undefined;
  const named = argv.flatMap((a, i) => (argv[i - 1] === '--group' ? [a === 'core' ? '' : a] : []));
  const groups = named.length ? named : Object.keys(GROUPS);
  out = { held, groups, problems: [], items: [] };
  for (const g of groups) {
    const t = performance.now();
    const r = join(joinParts(g).map((p) => ({ ...p, chart: { ...p.chart, maxHeld: held } })), limit);
    const name = g || 'core';
    for (const c of r.checks) {
      const big = c.reports.reduce((a, x) => Math.max(a, x.configs), 0);
      console.log(`  ${name} ${c.id}: ${r.starts[c.id] ?? 0} configurations handed over, largest setting ${big} configurations, home in <= ${Math.max(0, ...c.reports.map((x) => x.maxEscapeTaps))} HOME taps`);
      out.problems.push(...c.problems.map((p) => ({ ...p, msg: `${name} ${c.id}: ${p.msg}` })));
    }
    out.problems.push(...r.problems.map((p) => ({ ...p, msg: `${name}: ${p.msg}` })));
    for (const l of r.leaves) console.log(`  ${name} (not joined) ${l}`);
    console.log(`${name}: ${r.rounds} slice explorations to the fixed point, home in <= ${r.taps} HOME taps across slices, ${((performance.now() - t) / 1000).toFixed(1)} s`);
    out.items.push(...r.items);
  }
}
const j = argv.indexOf('--json');
if (j > 0) writeFileSync(argv[j + 1], JSON.stringify(out));
const whole = argv.includes('--combine') || !argv.includes('--group');
const fails = [...out.problems, ...(whole ? unreached(out.items) : [])];
const stamp = argv.includes('--stamp') && whole;
const stale = argv.includes('--combine') && !stamp ? staleProof() : '';
if (stamp) writeProof(out.held, fails);
if (stale) fails.push({ kind: 'proof record', msg: `${stale}: run npm run chart-join (every group, 3 held) and commit src/controls-chart/proof.json` });
for (const p of fails) console.log(`FAIL ${p.kind}: ${p.msg}`);
console.log(`${out.groups.map((g) => g || 'core').join(' ')}: ${fails.length} problems${whole ? '' : ' (reach: --combine)'}, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
process.exitCode = fails.length ? 1 : 0;
