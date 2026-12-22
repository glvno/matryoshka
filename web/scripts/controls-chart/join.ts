// SPDX-License-Identifier: GPL-3.0-only
// MODERN's join check (D-1964). In web/:
//   npm run chart-join -- --held 3 --group core --setting 0 --json core-0.json
//   npm run chart-join -- --combine /path/to/results/*.json --stamp
//   npm run chart-join -- --verify
// Omit --setting to run every valuation, omit --group to run every group. A shard checks everything
// except reach, which needs their union. Only a complete set of current 3-held results can be stamped.
import { readFileSync, writeFileSync } from 'node:fs';
import { join, unreached, type Item } from '../../src/controls-chart/join.ts';
import { symbolicJoin } from '../../src/controls-chart/symbolic.ts';
import { valuations, type Problem } from '../../src/controls-chart/check.ts';
import { GROUPS, joinParts } from '../../src/controls-chart/modern/modern.ts';
import { groupHash, readProof, staleProof, writeProof } from './proof.ts';

interface Result {
  group: string;
  setting: number;
  held: number;
  fp: string;
  problems: Problem[];
  items: Item[];
}

function requireProof(): void {
  const p = readProof(), stale = staleProof(p);
  if (!p || stale) throw new Error(`${stale}: run npm run chart-join -- --stamp and commit src/controls-chart/proof.json`);
  if (p.problems.length) throw new Error(`MODERN's proof record lists problems:\n${p.problems.join('\n')}`);
}

function run(): void {
  const argv = process.argv.slice(2).filter((a) => a !== '--');
  if (argv.includes('--verify')) {
    requireProof();
    console.log('MODERN: current proof, every group and setting at 3 held, no problems');
    return;
  }
  const arg = (name: string, d: string) => argv.includes(name) ? argv[argv.indexOf(name) + 1] : d;
  const stamp = argv.includes('--stamp'), combine = argv.includes('--combine');
  const whole = combine || (!argv.includes('--group') && !argv.includes('--setting'));
  const t0 = performance.now();
  const groups = Object.keys(GROUPS);
  const settings = valuations(joinParts('')[0].chart).map((_, i) => i);
  const results: Result[] = [];
  const inputs: Problem[] = [];
  const invalid = (msg: string) => inputs.push({ kind: 'join input', msg });
  const fp: Record<string, string> = {};
  if (combine) {
    const files = argv.slice(argv.indexOf('--combine') + 1);
    for (let i = 0; i < files.length; i++) {
      const f = files[i];
      if (f === '--stamp') continue;
      if (f === '--json') { i++; continue; }
      if (f.startsWith('--')) throw new Error(`unexpected argument after --combine: ${f}`);
      const batch: Result[] = JSON.parse(readFileSync(f, 'utf8'));
      if (!Array.isArray(batch) || !batch.length) throw new Error(`${f}: missing group and setting results`);
      results.push(...batch);
    }
  } else {
    const held = Number(arg('--held', '3'));
    const limit = argv.includes('--limit') ? Number(arg('--limit', '0')) : undefined;
    if (!Number.isSafeInteger(held) || held < 1 || (limit !== undefined && (!Number.isSafeInteger(limit) || limit < 1)))
      throw new Error('--held and --limit require positive integers');
    const selected = argv.includes('--setting') ? [Number(arg('--setting', ''))] : settings;
    const named = argv.flatMap((a, i) => argv[i - 1] === '--group' ? [a === 'core' ? '' : a] : []);
    if (argv.includes('--group') && !named.length) throw new Error('missing --group name');
    for (const group of named.length ? named : groups) {
      if (!groups.includes(group)) throw new Error(`no group ${group}`);
      const parts = joinParts(group);
      const hash = groupHash(group, parts);
      for (const p of parts) p.chart.maxHeld = held;
      for (const setting of selected) {
        const t = performance.now(), name = `${group || 'core'} setting ${setting}`;
        const r = limit === undefined ? symbolicJoin(parts, setting) : join(parts, limit, setting);
        const problems = [...r.problems];
        for (const c of r.checks) {
          const report = c.reports[0];
          console.log(`  ${name} ${c.id}: ${r.starts[c.id]} hand-overs, ${report.configs} configurations, home in <= ${report.maxEscapeTaps} HOME taps`);
          problems.push(...c.problems.map((p) => ({ ...p, msg: `${c.id}: ${p.msg}` })));
        }
        console.log(`${name}: ${r.rounds} explorations to the fixed point, home in <= ${r.taps} HOME taps across slices, ${((performance.now() - t) / 1000).toFixed(1)} s`);
        results.push({ group, setting, held, fp: hash, problems, items: r.items });
      }
    }
  }
  const seen = new Set<string>();
  const failures: Problem[] = [];
  const key = (group: string, setting: number) => `${group || 'core'} setting ${setting}`;
  for (const r of results) {
    const name = key(r.group, r.setting);
    if (!groups.includes(r.group) || !settings.includes(r.setting)) { invalid(`unknown ${name}`); continue; }
    if (seen.has(name)) invalid(`duplicate ${name}`);
    seen.add(name);
    if ((fp[r.group] ??= groupHash(r.group)) !== r.fp) invalid(`${name} was joined on other charts or another checker (stale)`);
    if ((combine || stamp) && r.held !== 3) invalid(`${name} joined at ${r.held} held, the proof bar is 3`);
    if (!Array.isArray(r.items) || !r.items.length || !Array.isArray(r.problems)) throw new Error(`${name}: incomplete result`);
    if (r.problems.some((p) => p.kind === 'size')) invalid(`${name} stopped at the configuration limit`);
    failures.push(...r.problems.map((p) => ({ ...p, msg: `${name}: ${p.msg}` })));
  }
  if (whole || stamp) for (const g of groups) for (const v of settings) {
    if (!seen.has(key(g, v))) invalid(`no result for ${key(g, v)}`);
  }
  if (!inputs.length) {
    if (argv.includes('--json')) writeFileSync(arg('--json', ''), JSON.stringify(results));
    if (whole || stamp) failures.push(...unreached(results.flatMap((r) => r.items)));
    if (stamp) writeProof(3, fp, failures);
    else if (combine) requireProof();
  } else if (stamp) console.log('proof record not written');
  failures.push(...inputs);
  for (const p of failures) console.log(`FAIL ${p.kind}: ${p.msg}`);
  console.log(`${seen.size} group/setting results: ${failures.length} problems${whole ? '' : ' (reach: --combine)'}, ${((performance.now() - t0) / 1000).toFixed(1)} s`);
  process.exitCode = failures.length ? 1 : 0;
}

run();
