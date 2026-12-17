// SPDX-License-Identifier: GPL-3.0-only
// Agreement with the firmware (spike): every transition the model enumerates for the slice (askToSave on, as the firmware
// has it; the fixture's conditions: the patch edited, the keys' drum map in two banks) is driven through the host panel
// harness (firmware/test/statechart_agree.c, panel_test.c's fixtures) from the state the model says it starts in, and the
// FM-1's state and what the effects touched are compared with the model's.
// Each configuration is reached once, by the first path found whose timing can be played (events 20 ms apart, a timer's
// event at its end + 1 ms, no other timer due meanwhile); its transitions are tested from there.
//   node web/scripts/statechart/agree.ts [--max-held N] [--json OUT]
import { spawn, spawnSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { compile, keyOf, possible, show, step, type Cfg, type Compiled } from './format.ts';
import { MODERN_SLICE } from './modern-slice.ts';

const ROOT = new URL('../../../', import.meta.url).pathname;
const argv = process.argv;
const maxHeld = argv.includes('--max-held') ? Number(argv[argv.indexOf('--max-held') + 1]) : 2;
const SHARDS = 12;
const GAP = 20;

interface Ctx { t: number; rem: Map<number, number> }
interface Node { id: number; parent: number; event: number; dt: number; from: number; to: number; exit: string | null; effects: number[] }

function plan(k: Compiled) {
  const cfgs: Cfg[] = [k.init];
  const ix = new Map([[keyOf(k.init), 0]]);
  const ctx: Ctx[] = [{ t: 0, rem: new Map() }];
  const via: number[] = [-1];                    // the node that reached each configuration
  const nodes: Node[] = [];
  let untimed = 0, enumerated = 0;
  for (let i = 0; i < cfgs.length; i++) {
    const c = cfgs[i], cx = ctx[i];
    for (let e = 0; e < k.events.length; e++) {
      if (!possible(k, c, e)) continue;
      enumerated++;
      const tIx = k.timerOfEvent.get(e);
      const dt = tIx !== undefined ? cx.rem.get(tIx)! + 1 : GAP;
      let ok = true;
      const rem = new Map<number, number>();
      const adv = dt + 1;                         // (the harness runs one more pass 1 ms after each event)
      for (const [x, r] of cx.rem) {
        const paused = k.timers[x].paused(c);
        if (x !== tIx && !paused && r - adv < 5) ok = false;
        rem.set(x, paused ? r : r - adv);
      }
      if (!ok) { untimed++; continue; }
      const s = step(k, c, e);
      let to = -1;
      if (!s.exit) {
        for (const [x, t] of k.timers.entries()) {
          const was = t.states.has(c[t.region]), now = t.states.has(s.next[t.region]);
          if (now && (!was || x === tIx)) rem.set(x, t.t.ms);
          if (!now) rem.delete(x);
        }
        const key = keyOf(s.next);
        let j = ix.get(key);
        if (j === undefined) {
          j = cfgs.length;
          ix.set(key, j);
          cfgs.push(s.next);
          ctx.push({ t: cx.t + adv, rem });
          via.push(nodes.length);
        }
        to = j;
      }
      nodes.push({ id: nodes.length, parent: via[i], event: e, dt, from: i, to, exit: s.exit, effects: s.effects });
    }
  }
  return { cfgs, nodes, via, untimed, enumerated };
}

// the firmware's fields (statechart_agree.c observe)
const F = ['page', 'help', 'sr', 'take', 'step', 'clear', 'ring', 'lock', 'verb', 'seqUsed', 'recUsed', 'homeTurned', 'envUsed',
  'octUsed', 'notes', 'notesHash', 'locks', 'mutes', 'octave', 'bank', 'arms', 'params', 'notesOut', 'preset', 'pattern', 'palette', 'ms'] as const;
type Obs = Record<(typeof F)[number], number>;

/** what a category of the FM-1's data changed, and the effects that may (or must) change it */
const CATS: { name: string; changed: (a: Obs, b: Obs) => boolean; must: string[]; may: string[] }[] = [
  { name: 'pattern', changed: (a, b) => a.notes !== b.notes || a.notesHash !== b.notesHash, must: ['step_toggle', 'clear_pattern', 'ring_clear', 'velocity'], may: ['micro', 'undo', 'redo'] },
  { name: 'locks', changed: (a, b) => a.locks !== b.locks, must: ['clear_locks'], may: ['undo', 'redo'] },
  { name: 'mutes', changed: (a, b) => a.mutes !== b.mutes, must: ['mute'], may: ['solo'] },   // (a solo of the one track mutes nothing)
  { name: 'octave', changed: (a, b) => a.octave !== b.octave, must: [], may: ['octave'] },
  { name: 'drum bank', changed: (a, b) => a.bank !== b.bank, must: [], may: ['drum_bank'] },
  { name: 'arms', changed: (a, b) => a.arms !== b.arms, must: ['arm'], may: ['ring_clear', 'page_steps', 'page_tracks', 'home'] },
  { name: 'parameters', changed: (a, b) => a.params !== b.params, must: [], may: ['track_knob', 'track_default', 'param', 'row_offset', 'velocity', 'micro'] },
  { name: 'notes out', changed: (_a, b) => b.notesOut > 0, must: [], may: ['note', 'row_pick'] },
];
const EXIT_SEEN: Record<string, (a: Obs, b: Obs) => boolean> = {
  'step record': (_a, b) => b.sr > 0,
  'live take': (_a, b) => b.take === 1,
  SONG: (_a, b) => b.page === 3,
  'new patch': (a, b) => a.preset !== b.preset,
  pattern: (a, b) => a.pattern !== b.pattern,
  'device preset': () => true,
  palette: (_a, b) => b.palette === 1,
};

function expected(k: Compiled, c: Cfg): Partial<Obs> {
  const st = (r: string) => k.regions[k.regions.findIndex((x) => x.id === r)].states[c[k.regions.findIndex((x) => x.id === r)]];
  const o: Partial<Obs> = {
    page: { STEPS: 1, TRACKS: 2, DEVICE: 0 }[st('page')]!,
    help: { closed: 0, sheet: 1, ask: 2 }[st('help')]!,
    sr: 0, take: 0,
    step: { none: 0, held1: 1, 'held1.used': 2, held2: 3, 'held2.used': 4, hand1: 5, hand2: 6 }[st('step')]!,
    clear: st('clear') === 'asking' ? 1 : 0,
    ring: { idle: 0, arming: 1, asking: 2 }[st('ring')]!,
    lock: { none: 0, SEQ: 1, ENV: 2, REC: 3, SEL: 4 }[st('lock')]!,
    verb: Number(st('verb').slice(1)),
    envUsed: st('ENV').endsWith('used') ? 1 : 0,
  };
  if (st('SEQ').startsWith('down')) o.seqUsed = st('SEQ') === 'down.used' ? 1 : 0;
  if (st('REC').startsWith('down')) o.recUsed = st('REC') === 'down.used' ? 1 : 0;
  if (st('HOME').startsWith('down')) o.homeTurned = st('HOME') === 'down.used' ? 1 : 0;
  return o;
}
function octUsedOk(k: Compiled, c: Cfg, got: number): boolean {
  const r = (id: string) => k.regions.findIndex((x) => x.id === id);
  const m = k.regions[r('OCT-')].states[c[r('OCT-')]], p = k.regions[r('OCT+')].states[c[r('OCT+')]];
  return (!m.startsWith('down') || (got & 1) === (m === 'down.used' ? 1 : 0)) && (!p.startsWith('down') || ((got >> 1) & 1) === (p === 'down.used' ? 1 : 0));
}

export interface Mismatch { field: string; want: string; got: string; path: string[]; from: string; to: string; effects: string[]; first: boolean }

export async function agree(): Promise<{ enumerated: number; tested: number; untimed: number; configs: number; mismatches: Mismatch[]; groups: Record<string, { n: number; first: Mismatch }>; seconds: number }> {
  const t0 = performance.now();
  const chart = { ...MODERN_SLICE, maxHeld };
  const k = compile(chart, { askToSave: true });
  k.env.edited = true;
  k.env.octBanks = true;
  const { cfgs, nodes, untimed, enumerated } = plan(k);
  const dir = `${ROOT}build/statechart`;
  mkdirSync(dir, { recursive: true });
  writeFileSync(`${dir}/tree.txt`, nodes.map((n) => `${n.id} ${n.parent} ${k.events[n.event].replace(' ', '_')} ${n.dt}`).join('\n') + '\n');
  const bin = `${ROOT}build/statechart_agree`;
  const cc = spawnSync('gcc', ['-O1', '-w', '-Wno-macro-redefined', '-o', bin, `${ROOT}firmware/test/statechart_agree.c`], { cwd: ROOT, encoding: 'utf8' });
  if (cc.status !== 0) throw new Error(cc.stderr);
  const outs = await Promise.all(Array.from({ length: SHARDS }, (_, s) => {
    const { promise, resolve, reject } = Promise.withResolvers<string>();
    const p = spawn(bin, [`${dir}/tree.txt`, String(s), String(SHARDS)], { cwd: ROOT });
    const chunks: Buffer[] = [];
    p.stdout.on('data', (d: Buffer) => chunks.push(d));
    p.on('error', reject);
    p.on('close', () => resolve(Buffer.concat(chunks).toString()));
    return promise;
  }));
  const obs = new Map<number, Obs>();
  for (const o of outs) for (const line of o.split('\n')) {
    if (!line.startsWith('O ')) continue;
    const v = line.split(' ').slice(1).map(Number);
    obs.set(v[0], Object.fromEntries(F.map((f, i) => [f, v[i + 1]])) as Obs);
  }
  const pathOf = (n: Node): string[] => { const p: string[] = []; for (let x: Node | undefined = n; x; x = x.parent >= 0 ? nodes[x.parent] : undefined) p.unshift(k.events[x.event]); return p; };
  const mismatches: Mismatch[] = [];
  const bad = new Set<number>();              // nodes that differ: what follows them differs because of them
  let tested = 0;
  for (const n of nodes) {
    const got = obs.get(n.id), before = obs.get(n.parent);
    if (!got || !before) continue;
    tested++;
    const fx = n.effects.map((f) => k.effects[f].id);
    const first = !bad.has(n.parent);
    // (a verb's keys turned to their next page act on thing 8 x page + n, which this fixture may not have: one drum track,
    // 12 rows; what they act on is the data's, so there the effect may change nothing)
    const pagedFrom = cfgs[n.from][k.regions.findIndex((r) => r.id === 'verb')] !== 0;
    const mustOf = (cat: (typeof CATS)[number]) => pagedFrom ? cat.must.filter((f) => !['mute', 'arm', 'ring_clear'].includes(f)) : cat.must;
    const miss = (field: string, want: string, gotS: string) => {
      bad.add(n.id);
      mismatches.push({ field, want, got: gotS, path: pathOf(n), from: show(k, cfgs[n.from]), to: n.exit ? `(leaves for ${n.exit})` : show(k, cfgs[n.to]), effects: fx, first });
    };
    if (n.exit) {
      if (!EXIT_SEEN[n.exit](before, got)) miss('exit', n.exit, `page ${got.page} sr ${got.sr} take ${got.take} preset ${got.preset} palette ${got.palette}`);
      continue;
    }
    const want = expected(k, cfgs[n.to]);
    for (const [f, v] of Object.entries(want)) if (got[f as keyof Obs] !== v) miss(f, String(v), String(got[f as keyof Obs]));
    if (!octUsedOk(k, cfgs[n.to], got.octUsed)) miss('octUsed', show(k, cfgs[n.to]).match(/OCT[-+]=\S+/g)?.join(' ') ?? '', String(got.octUsed));
    for (const cat of CATS) {
      const ch = cat.changed(before, got);
      const must = fx.some((f) => mustOf(cat).includes(f)), may = fx.some((f) => cat.must.includes(f) || cat.may.includes(f));
      if (ch && !may) miss(cat.name, 'unchanged', 'changed');
      if (!ch && must) miss(cat.name, `changed (${fx.join(',')})`, 'unchanged');
    }
  }
  const groups: Record<string, { n: number; first: Mismatch }> = {};
  for (const m of mismatches) {
    if (!m.first) continue;
    const key = `${m.field}: want ${m.want}, got ${m.got} | ${m.path[m.path.length - 1]}`;
    (groups[key] ??= { n: 0, first: m }).n++;
  }
  return { enumerated, tested, untimed, configs: cfgs.length, mismatches, groups, seconds: (performance.now() - t0) / 1000 };
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const r = await agree();
  const firsts = r.mismatches.filter((m) => m.first).length;
  console.log(`maxHeld ${maxHeld}: ${r.configs} configurations; ${r.enumerated} transitions enumerated, ${r.untimed} not playable in time, ${r.tested} driven through the firmware; ${r.mismatches.length} mismatching fields, ${firsts} where the path agreed until then, in ${Object.keys(r.groups).length} kinds (${r.seconds.toFixed(1)} s)`);
  const sorted = Object.entries(r.groups).sort((a, b) => b[1].n - a[1].n);
  for (const [key, g] of sorted) console.log(`  ${String(g.n).padStart(6)}  ${key}\n          e.g. ${g.first.path.join(', ')}  [${g.first.from}] -> [${g.first.to}] ${g.first.effects.join(',')}`);
  const j = argv.indexOf('--json');
  if (j > 0) writeFileSync(argv[j + 1], JSON.stringify({ maxHeld, configs: r.configs, enumerated: r.enumerated, untimed: r.untimed, tested: r.tested, seconds: r.seconds,
    groups: sorted.map(([key, g]) => ({ key, n: g.n, example: g.first })) }, null, 1));
}
