// SPDX-License-Identifier: GPL-3.0-only
// The C interpreter (firmware/test/statechart_interp.c, built for the host) against the TypeScript model: random walks
// through the slice, every event's effects and the configuration after it compared.
//   node web/scripts/statechart/sc-diff.ts [WALKS] [STEPS]
import { spawnSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { encode } from './encode.ts';
import { compile, possible, step } from './format.ts';
import { MODERN_SLICE } from './modern-slice.ts';

const ROOT = new URL('../../../', import.meta.url).pathname;
const WALKS = Number(process.argv[2] ?? 200), STEPS = Number(process.argv[3] ?? 200);
const dir = `${ROOT}build/statechart`;
mkdirSync(dir, { recursive: true });
const enc = encode(MODERN_SLICE);
writeFileSync(`${dir}/sc_tables.h`, enc.header);
const bin = `${dir}/sc_host`;
const cc = spawnSync('cc', ['-O1', '-DSC_HOST', `-DSC_TABLES="${dir}/sc_tables.h"`, '-o', bin, `${ROOT}firmware/test/statechart_interp.c`], { encoding: 'utf8' });
if (cc.status !== 0) throw new Error(cc.stderr);

let seed = 12345;
const rnd = (n: number) => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) % n; };
const k = compile(MODERN_SLICE, { askToSave: true });
const evIx = (e: string) => enc.events.indexOf(e);
let mismatches = 0, events = 0;
for (const condBits of [0b1011, 0b0000, 0b0011]) {     // (edited, octBanks, never, $askToSave)
  k.env.edited = (condBits & 1) === 1;
  k.env.octBanks = (condBits & 2) === 2;
  const kk = compile(MODERN_SLICE, { askToSave: (condBits & 8) === 8 });
  Object.assign(kk.env, k.env);
  const input: string[] = [`c ${condBits}`];
  const want: string[] = [];
  for (let w = 0; w < WALKS; w++) {
    let c = kk.init;
    input.push('-1');
    for (let s = 0; s < STEPS; s++) {
      const evs = kk.events.map((_, e) => e).filter((e) => possible(kk, c, e));
      const e = evs[rnd(evs.length)];
      const o = step(kk, c, e);
      input.push(String(evIx(kk.events[e])));
      const fx = o.effects.map((f) => ` f${f}`).join('');
      const ex = o.exit ? ` x${enc.header.match(/exits: (.*) \*\//)![1].split(', ').findIndex((x) => x.endsWith(' ' + o.exit))}` : '';
      want.push(`e${evIx(kk.events[e])}${fx}${ex} : ${Array.from(o.exit ? c : o.next).join(' ')}`);
      if (o.exit) { c = kk.init; input.push('-1'); continue; }
      c = o.next;
    }
  }
  const run = spawnSync(bin, { input: input.join('\n') + '\n', encoding: 'utf8', maxBuffer: 1 << 28 });
  const got = run.stdout.trim().split('\n');
  for (let i = 0; i < want.length; i++) {
    events++;
    // (after an exit the C side keeps going from where it was: compare only the effects and exit there)
    const a = want[i], b = got[i] ?? '';
    const norm = (l: string) => { const h = l.split(' : ')[0].split(' '); return h.filter((t) => !t.startsWith('x')).join(' ') + '|' + h.filter((t) => t.startsWith('x')).join(' '); };
    const same = a.includes(' x') ? norm(a) === norm(b) : a === b;
    if (!same && mismatches++ < 5) console.log(`differs at ${i}:\n  model ${a}\n  C     ${b}`);
  }
}
console.log(`C interpreter vs model: ${events} events in random walks, ${mismatches} differ`);
process.exitCode = mismatches ? 1 : 0;
