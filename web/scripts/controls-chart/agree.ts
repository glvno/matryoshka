// SPDX-License-Identifier: GPL-3.0-only
// The agreement run (D-1966): a chart's transitions driven through the host panel core (firmware/test/statechart_agree.c)
// and the FM-1's state after each compared with the chart's. Builds the harness, plans the tree, runs it in SHARDS
// processes, prints each kind of difference once (with the first path that shows it). Exit 1 on any difference.
//   (in web/) npm run chart-agree -- [--chart NAME] [--fixture F] [--held N] [--json OUT] [--shards N]
//   (NAME: a slice of MODERN, e.g. S1, or `spike`; N held: 2 by default, 3 for full checks)
//   --part K/N replays part K of N on this machine, split between its SHARDS processes.
//   --harness PATH reuses a host binary built from this checkout (compile once for a CI matrix of fixtures).
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { writeFileSync } from 'node:fs';
import { availableParallelism } from 'node:os';
import { resolve } from 'node:path';
import { pipeline } from 'node:stream/promises';
import { comparison, observation, parseFacts, replayPlan, startOf, type Obs } from '../../src/controls-chart/agree.ts';
import { compile } from '../../src/controls-chart/format.ts';
import { chartNamed } from './charts.ts';
import { buildHarness } from './harness.ts';

const ROOT = new URL('../../../', import.meta.url).pathname;
const arg = (name: string, d: string) => (process.argv.includes(name) ? process.argv[process.argv.indexOf(name) + 1] : d);
const name = arg('--chart', 'spike');
const held = Number(arg('--held', '2'));
const shards = Number(arg('--shards', String(Math.max(1, availableParallelism() - 1))));
if (!Number.isSafeInteger(shards) || shards < 1) throw new Error('controls-chart: --shards needs a positive integer');
const part = arg('--part', '1/1');
const [index, parts] = part.split('/').map(Number);
if (!/^\d+\/\d+$/.test(part) || !Number.isSafeInteger(parts) || index < 1 || index > parts)
  throw new Error(`--part ${part}: K/N, a whole K from 1 to N`);
const t0 = performance.now();
const { chart, spec } = chartNamed(name, process.argv.includes('--fixture') ? arg('--fixture', '') : undefined);
const k = compile({ ...chart, maxHeld: held }, spec.settings);
if (k.errors.length) throw new Error(`controls-chart: ${name}: ${k.errors.slice(0, 5).join('; ')}`);
Object.assign(k.env, spec.env);
const p = replayPlan(k, startOf(k, spec), spec.test ? (c) => spec.test!(c, k) : undefined);
const run = comparison(k, p.cfgs, spec);
const bin = process.argv.includes('--harness') ? resolve(arg('--harness', '')) : buildHarness();

const events = k.events.map((e) => e.replace(' ', '_'));
function* input(lo: number, hi: number) {
  let chunk = '';
  for (const { id, depth, event, dt } of p.commands(lo, hi)) {
    chunk += `${depth} ${id} ${events[event]} ${dt}\n`;
    if (chunk.length >= 16384) { yield chunk; chunk = ''; }
  }
  if (chunk) yield chunk;
}

const start = Math.floor(p.count * (index - 1) / parts), end = Math.floor(p.count * index / parts);
if (start === end) throw new Error(`controls-chart: empty part ${part} of ${p.count} nodes`);
const workers = Math.min(shards, end - start);
const cancel = new AbortController();
async function drive(shard: number) {
  const lo = start + Math.floor((end - start) * shard / workers);
  const hi = start + Math.floor((end - start) * (shard + 1) / workers);
  const proc = spawn(bin, ['-', spec.fixture], { cwd: ROOT, stdio: ['pipe', 'pipe', 'inherit'], signal: cancel.signal });
  const closed = once(proc, 'close').then(([code, signal]) => {
    if (code !== 0) throw new Error(`controls-chart: shard ${shard} exited with ${signal ?? code}`);
  });
  // Independent cursors keep stdin backpressure and stdout validation bounded. Only the current path's observations
  // are live. Check each id, including the repeated prefix, before applying any test or skip filter.
  async function consume() {
    const expected = p.walk(lo, hi);
    const path: string[] = [], stack: Obs[] = [], bad = [false];
    // Reuse the callback for the whole shard. A retained example must own its path, not the mutable walk stack.
    const pathOf = () => path.slice();
    let pending = '', facts = '', count = 0;
    proc.stdout.setEncoding('utf8');
    for await (const chunk of proc.stdout) {
      const lines = (pending + chunk).split('\n');
      pending = lines.pop()!;
      for (const line of lines) {
        if (!stack.length && line.startsWith('F ')) { facts += line + '\n'; continue; }
        const [id, got] = observation(line);
        if (!stack.length) {
          if (id !== -1) throw new Error(`controls-chart: shard ${shard} missing fixture observation`);
          const values = parseFacts(facts);
          for (const [f, ok] of Object.entries(spec.facts ?? {}))
            if (!ok.includes(values[f])) throw new Error(`controls-chart: fixture ${spec.fixture}: ${f} is ${values[f]}, the chart assumes ${ok.join(' or ')}`);
          stack.push(got);
          continue;
        }
        const next = expected.next();
        if (next.done || next.value.node.id !== id)
          throw new Error(`controls-chart: shard ${shard} expected ${next.done ? 'end' : next.value.node.id}, got ${id}`);
        const { node, depth, prefix } = next.value;
        path.length = depth;
        path.push(k.events[node.event]);
        bad[depth + 1] = run.check(node, stack[depth], got, !bad[depth], prefix, pathOf);
        stack[depth + 1] = got;
        if (!prefix) count++;
      }
    }
    if (pending || !stack.length || !expected.next().done || count !== hi - lo)
      throw new Error(`controls-chart: shard ${shard} incomplete: ${count} of ${hi - lo} nodes`);
  }
  await Promise.all([closed, pipeline(input(lo, hi), proc.stdin), consume()]);
}
try {
  await Promise.all(Array.from({ length: workers }, (_, s) => drive(s)));
} finally {
  cancel.abort();
}
const r = run.result(), firsts = r.firsts;
const secs = (performance.now() - t0) / 1000;
console.log(`${name}, ${held} held, fixture ${spec.fixture}${parts > 1 ? ` part ${part}` : ''}: ${p.cfgs.length} configurations; ${p.enumerated} transitions enumerated, ` +
  `${p.untimed} not playable in time, ${r.tested} driven through the firmware; ${firsts} differences where the path agreed until then ` +
  `(${r.fields} fields in all), in ${r.groups.length} kinds (${secs.toFixed(1)} s)`);
for (const [key, g] of r.groups) console.log(`  ${String(g.n).padStart(6)}  ${key}\n          e.g. ${g.first.path.join(', ')}  [${g.first.from}] -> [${g.first.to}] ${g.first.effects.join(',')}`);
const j = process.argv.indexOf('--json');
if (j > 0) writeFileSync(process.argv[j + 1], JSON.stringify({ chart: name, held, fixture: spec.fixture, configs: p.cfgs.length, enumerated: p.enumerated,
  untimed: p.untimed, part, start, end, tested: r.tested, seconds: secs, groups: r.groups.map(([key, g]) => ({ key, n: g.n, example: g.first })) }, null, 1));
process.exitCode = firsts || r.tested === 0 ? 1 : 0;
