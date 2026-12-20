// SPDX-License-Identifier: GPL-3.0-only
// The agreement run (D-1966): a chart's transitions driven through the host panel core (firmware/test/statechart_agree.c)
// and the FM-1's state after each compared with the chart's. Builds the harness, plans the tree, runs it in SHARDS
// processes, prints each kind of difference once (with the first path that shows it). Exit 1 on any difference.
//   (in web/) npm run chart-agree -- [--chart NAME] [--fixture F] [--held N] [--json OUT] [--shards N]
//   (NAME: a slice of MODERN, e.g. S1, or `spike`; N held: 2 per push, 3 nightly)
import { spawn, spawnSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { availableParallelism } from 'node:os';
import { compare, parseFacts, parseObs, plan, startOf } from '../../src/controls-chart/agree.ts';
import { compile } from '../../src/controls-chart/format.ts';
import { chartNamed } from './charts.ts';

const ROOT = new URL('../../../', import.meta.url).pathname;
const arg = (name: string, d: string) => (process.argv.includes(name) ? process.argv[process.argv.indexOf(name) + 1] : d);
const name = arg('--chart', 'spike');
const held = Number(arg('--held', '2'));
const shards = Number(arg('--shards', String(Math.max(1, availableParallelism() - 1))));
const t0 = performance.now();
const { chart, spec } = chartNamed(name, process.argv.includes('--fixture') ? arg('--fixture', '') : undefined);
const k = compile({ ...chart, maxHeld: held }, spec.settings);
if (k.errors.length) throw new Error(`controls-chart: ${name}: ${k.errors.slice(0, 5).join('; ')}`);
Object.assign(k.env, spec.env);
const p = plan(k, startOf(k, spec), spec.test ? (c) => spec.test!(c, k) : undefined);
const dir = `${ROOT}build/controls-chart/${name.replace(/[/+]/g, '_')}-${spec.fixture}-${held}`;
mkdirSync(dir, { recursive: true });
writeFileSync(`${dir}/tree.txt`, p.nodes.map((n) => `${n.id} ${n.parent} ${k.events[n.event].replace(' ', '_')} ${n.dt}`).join('\n') + '\n');
const bin = `${ROOT}build/controls-chart/statechart_agree`;
const cc = spawnSync('gcc', ['-O1', '-w', '-Wno-macro-redefined', '-o', bin, `${ROOT}firmware/test/statechart_agree.c`], { cwd: ROOT, encoding: 'utf8' });
if (cc.status !== 0) throw new Error(cc.stderr);
const outs = await Promise.all(Array.from({ length: shards }, (_, s) => {
  const { promise, resolve, reject } = Promise.withResolvers<string>();
  const proc = spawn(bin, [`${dir}/tree.txt`, String(s), String(shards), spec.fixture], { cwd: ROOT });
  const chunks: Buffer[] = [];
  proc.stdout.on('data', (d: Buffer) => chunks.push(d));
  proc.stderr.on('data', (d: Buffer) => process.stderr.write(d));
  proc.on('error', reject);
  proc.on('close', () => resolve(Buffer.concat(chunks).toString()));
  return promise;
}));
const facts = parseFacts(outs[0]);
for (const [f, ok] of Object.entries(spec.facts ?? {}))
  if (!ok.includes(facts[f])) throw new Error(`controls-chart: fixture ${spec.fixture}: ${f} is ${facts[f]}, the chart assumes ${ok.join(' or ')}`);
// (each shard's lines parsed alone: all of them joined can pass the longest string V8 makes)
const obs = new Map(outs.flatMap((o) => [...parseObs(o)]));
const r = compare(k, p, obs, spec);
const firsts = r.mismatches.filter((m) => m.first).length;
const secs = (performance.now() - t0) / 1000;
console.log(`${name}, ${held} held, fixture ${spec.fixture}: ${p.cfgs.length} configurations; ${p.enumerated} transitions enumerated, ` +
  `${p.untimed} not playable in time, ${r.tested} driven through the firmware; ${firsts} differences where the path agreed until then ` +
  `(${r.mismatches.length} fields in all), in ${r.groups.length} kinds (${secs.toFixed(1)} s)`);
for (const [key, g] of r.groups) console.log(`  ${String(g.n).padStart(6)}  ${key}\n          e.g. ${g.first.path.join(', ')}  [${g.first.from}] -> [${g.first.to}] ${g.first.effects.join(',')}`);
const j = process.argv.indexOf('--json');
if (j > 0) writeFileSync(process.argv[j + 1], JSON.stringify({ chart: name, held, fixture: spec.fixture, configs: p.cfgs.length, enumerated: p.enumerated,
  untimed: p.untimed, tested: r.tested, seconds: secs, groups: r.groups.map(([key, g]) => ({ key, n: g.n, example: g.first })) }, null, 1));
process.exitCode = firsts || r.tested === 0 ? 1 : 0;
