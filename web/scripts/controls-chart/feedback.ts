// SPDX-License-Identifier: GPL-3.0-only
// The feedback audit: which of MODERN's actions change something with nothing to see. It plans the agreement runs'
// transitions (agree.ts plan, every chart and fixture in modern.ts RUNS), sorts them into gestures (the page and mode
// the FM-1 is in, the controls held, the event), and drives a few of each gesture through the host panel core
// (firmware/test/statechart_agree.c with AGREE_LOOK): the FM-1's state before and after, and whether its LCD or LEDs
// differ within 2 s from the same time without the event. Writes every look to OUT/looks.jsonl and the gestures, ranked,
// that are flagged to OUT/gestures.json; prints them. Exit 1 with --strict when a gesture changes notes, P-locks,
// parameters, timing or settings with nothing visible within 0.5 s.
//   (in web/) npm run chart-feedback -- [--charts S1,S4/play ..] [--held N] [--samples N] [--out DIR] [--strict]
//   npm run chart-feedback -- --snap OUT/looks.jsonl KEY..   (the before and after pictures of gestures, OUT/snaps)
import { spawn, spawnSync } from 'node:child_process';
import { once } from 'node:events';
import { closeSync, createReadStream, mkdirSync, openSync, readFileSync, rmSync, writeFileSync, writeSync } from 'node:fs';
import { createInterface } from 'node:readline';
import { deflateSync } from 'node:zlib';
import { availableParallelism } from 'node:os';
import { resolve } from 'node:path';
import { parseObs, plan, startOf, type Obs } from '../../src/controls-chart/agree.ts';
import { compile, type Cfg, type Compiled } from '../../src/controls-chart/format.ts';
import { FULL_ALPHABET, RUNS } from '../../src/controls-chart/modern/modern.ts';
import { chartNamed } from './charts.ts';

const ROOT = new URL('../../../', import.meta.url).pathname;
const argv = process.argv;
const arg = (name: string, d: string) => (argv.includes(name) ? argv[argv.indexOf(name) + 1] : d);
const held = Number(arg('--held', '2'));
const samples = Number(arg('--samples', '2'));
const CHUNK = Number(arg('--chunk', '1500'));   // (looks per process)
const out = resolve(arg('--out', `${ROOT}build/controls-chart/feedback`));
mkdirSync(out, { recursive: true });

/** the window: a response within it counts as seen; later is late (the harness looks for 2 s) */
const SEEN_MS = 500;

// what the FM-1's state is made of, by kind: what plays (the music), where the player is (mode and navigation), the rest
// (the harness's used marks, its clock and the notes sent are not state the player changed)
const MUSIC: Record<string, (keyof Obs)[]> = {
  notes: ['notes', 'notesHash'], 'P-locks': ['locks'], parameters: ['params'], mutes: ['mutes'], song: ['song', 'slen'],
  pattern: ['pattern'], transport: ['run', 'once'], fill: ['fill'],
};
const MODE: Record<string, (keyof Obs)[]> = {
  page: ['page', 'mpg', 'focus', 'list', 'peek'], card: ['help'], 'step record': ['sr'], take: ['take', 'srec'], 'step held': ['step', 'sheld', 'shand'],
  question: ['clear', 'ring', 'sdel', 'armed'], 'layer lock': ['lock', 'lockBtn'], 'keys page': ['verb', 'layPg'], track: ['track'],
  octave: ['octave'], 'drum bank': ['bank'], 'song view': ['srow', 'spg', 'ssel'], learn: ['learn'], 'REC erase': ['erase'], sandbox: ['sb'],
};
const REST: Record<string, (keyof Obs)[]> = { arms: ['arms'], patch: ['preset', 'palReq'], 'palette saved': ['palSaved'], wipe: ['wipe'] };
const rankOf = (kind: string) => (kind in MUSIC || kind === 'settings' ? 0 : kind in MODE ? 1 : 2);
/** the kinds of state the event changed. Not counted: the editor told of a parameter whose value stayed (a knob at its
 *  end); a verb's keys or a layer's bar back on their first page as a button is let go or another pressed, a REC erase ending with its key (their layer or mode
 *  goes with them) */
function changed(a: Obs, b: Obs, settings: boolean, params: boolean, event: string): string[] {
  const r: string[] = [];
  for (const g of [MUSIC, MODE, REST]) for (const [kind, fs] of Object.entries(g)) if (fs.some((f) => a[f] !== b[f])) r.push(kind);
  if (settings) r.push('settings');
  return r.filter((k) => !(k === 'parameters' && !params) && !(k === 'keys page' && (event.startsWith('release ') || (event.startsWith('press ') && !event.startsWith('press OCT')))) && !(k === 'REC erase' && event.startsWith('up ')));
}
// a gesture: where (the page and the modes that change what a control does), what is held, the event
const BUTTONS = new Set(FULL_ALPHABET.buttons), KEYS = new Set(['W1', 'W2', 'B1']);
const CTX: Record<string, (s: string) => string | null> = {
  page: (s) => s, help: (s) => (s === 'closed' ? null : `card ${s}`), take: (s) => (s === 'on' ? 'take' : null),
  srun: (s) => (s === 'running' ? 'step record running' : null), transport: (s) => (s === 'running' ? 'transport running' : null),
  step: (s) => (s === 'none' ? null : s.startsWith('hand') ? 'step selected' : 'step held'),
  sheld: (s) => (s === 'none' ? null : 'entry held'), shand: (s) => (s === 'none' ? null : 'entry selected'),
  clear: (s) => (s === 'asking' ? 'clear asking' : null), srclear: (s) => (s === 'asking' ? 'clear asking' : null), sdel: (s) => (s === 'asking' ? 'delete asking' : null),
  ring: (s) => (s === 'idle' ? null : `ring ${s.split('.')[0]}`), lock: (s) => (s === 'none' ? null : `${s} layer locked`),
  // (a verb's keys turned to their second, third or fourth page alike)
  layer: (s) => (s.startsWith('ripe') ? `${s.slice(5)} layer shown` : null), verb: (s) => (s === 'p0' ? null : 'keys page turned'),
  layPg: (s) => (s === 'p0' ? null : 'layer page 2'), fill: (s) => (s === 'off' ? null : `fill ${s.split('.')[0]}`),
  erase: (s) => (s === 'none' ? null : 'erasing'), learn: (s) => (s === 'off' ? null : `learn ${s}`), list: (s) => (s === 'on' ? 'list open' : null),
  pb: (s) => (s === 'peek' ? 'list peek' : null), fx: (s) => (s === 'off' ? null : `fx ${s}`), mpg: (s) => s, armed: (s) => (s === 'off' ? null : 'row armed'),
  tarm: (s) => (s === 'off' ? null : 'row armed'), pal: (s) => (s === 'idle' ? null : `palette ${s.split('.')[0]}`), glo: (s) => (s === 'ripe' ? 'GLO ripe' : null),
};
function where(k: Compiled, c: Cfg): { ctx: string; held: string } {
  const ctx: string[] = [], hd: string[] = [];
  k.regions.forEach((r, i) => {
    const s = r.states[c[i]];
    if ((BUTTONS.has(r.id) || KEYS.has(r.id)) && s.startsWith('down')) hd.push(r.id);   // (joined by spaces: OCT+ has a +)
    else if (CTX[r.id]) { const v = CTX[r.id](s); if (v) ctx.push(v); }
  });
  return { ctx: ctx.join(', '), held: hd.join(' ') };
}
// the effects that are bookkeeping: an event that fires only these is not bound to anything
const BOOK = new Set(['edges.fresh', 'keys.key_up', 'layer_shown']);

interface Look {
  key: string; ctx: string; held: string; event: string; fixture: string; chart: string; effects: string[];
  path: [string, number][]; changed?: string[]; first?: number; ledOnly?: boolean; px?: number;
  box?: [number, number, number, number]; notesOut?: number; verdict?: string;
}

/** the harness, built once */
function build(): string {
  const bin = `${out}/statechart_agree`;
  const cc = spawnSync('gcc', ['-O1', '-w', '-Wno-macro-redefined', '-o', bin, `${ROOT}firmware/test/statechart_agree.c`], { cwd: ROOT, encoding: 'utf8' });
  if (cc.status !== 0) throw new Error(cc.stderr);
  return bin;
}
/** the processes running at once, over every run */
const LIMIT = availableParallelism();
let active = 0;
const waiting: (() => void)[] = [];
/** TREE through the harness, with looks (and pictures into snap); its output to a file, so the harness never waits on
 *  this process while it plans the next run */
async function drive(bin: string, tree: string, fixture: string, snap?: string): Promise<{ obs: Map<number, Obs>; v: Map<number, number[]> }> {
  while (active >= LIMIT) await new Promise<void>((r) => waiting.push(r));
  active++;
  const file = `${tree}.out`, fd = openSync(file, 'w');
  try {
    const proc = spawn(bin, [tree, '0', '1', fixture], { cwd: ROOT, stdio: ['ignore', fd, 'inherit'],
      env: { ...process.env, AGREE_LOOK: '1', ...(snap ? { AGREE_SNAP: snap } : {}) } });
    const [code, signal] = await once(proc, 'close');
    if (code !== 0) throw new Error(`feedback: ${tree}: harness exited with ${signal ?? code}`);
  } finally {
    closeSync(fd);
    active--;
    waiting.shift()?.();
  }
  const o = readFileSync(file, 'utf8');
  rmSync(file);
  const v = new Map<number, number[]>();
  for (const line of o.split('\n')) if (line.startsWith('V ')) { const x = line.split(' ').slice(1).map(Number); v.set(x[0], x.slice(1)); }
  return { obs: parseObs(o), v };
}

/** a held button's layer opens 0.6 s after its press (D-1917): a first difference then is the layer's, shown in one copy
 *  and not the other (the event used the button up, or held it longer) */
const LAYER_MS = [550, 650];
/** jobs whose response the harness cannot show: SAVE writes flash through stand-ins that draw nothing */
const STAND_IN = new Set(['edges.save']);
function verdict(l: Look): string {
  if (l.effects.some((e) => STAND_IN.has(e))) return 'stand-in';
  const seen = l.first! >= 0 && l.first! <= SEEN_MS, late = l.first! > SEEN_MS, bound = l.effects.some((e) => !BOOK.has(e));
  if (l.changed!.length) return seen ? 'shown' : late ? 'late' : 'silent change';
  if (seen) return 'shown';
  if (late && (l.first! < LAYER_MS[0] || l.first! > LAYER_MS[1])) return 'late';
  if (l.notesOut) return 'heard';
  if (bound) return 'silent no-op';
  // (a button tapped alone that has no job of its own here: pressed and let go with nothing between, nothing else held)
  return l.event.startsWith('release ') && l.held === l.event.slice(8) && !l.ctx.includes('layer locked') && l.path.at(-2)?.[0] === `press ${l.event.slice(8)}` ? 'silent tap' : 'unbound';
}

/** a P6 PPM of the LCD as a PNG, each pixel `scale` times */
function png(ppm: Buffer, scale = 2): Buffer {
  const head = ppm.subarray(0, 15).toString('latin1');   // "P6\n240 240\n255\n"
  if (!head.startsWith('P6\n240 240\n255\n')) throw new Error('feedback: not the harness PPM');
  const px = ppm.subarray(15), w = 240 * scale, raw = Buffer.alloc((w * 3 + 1) * 240 * scale);
  for (let y = 0; y < 240 * scale; y++)
    for (let x = 0; x < w; x++) px.copy(raw, y * (w * 3 + 1) + 1 + x * 3, (((y / scale) | 0) * 240 + ((x / scale) | 0)) * 3, (((y / scale) | 0) * 240 + ((x / scale) | 0)) * 3 + 3);
  const crcT = Array.from({ length: 256 }, (_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; return c >>> 0; });
  const chunk = (t: string, d: Buffer) => {
    const td = Buffer.concat([Buffer.from(t, 'latin1'), d]);
    let c = 0xFFFFFFFF;
    for (const b of td) c = crcT[(c ^ b) & 255] ^ (c >>> 8);
    const len = Buffer.alloc(4), crc = Buffer.alloc(4);
    len.writeUInt32BE(d.length);
    crc.writeUInt32BE((c ^ 0xFFFFFFFF) >>> 0);
    return Buffer.concat([len, td, crc]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0);
  ihdr.writeUInt32BE(240 * scale, 4);
  ihdr.set([8, 2, 0, 0, 0], 8);
  return Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]), chunk('IHDR', ihdr), chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

/** each gesture's first look that is not shown, replayed alone: the LCD and LEDs without the event and with it, at its
 *  moment and 0.5 s on (OUT/snaps/N-{c,e}{0,500}.png and .led: the lit, dim, mid and breathing LEDs as masks; N by key
 *  in OUT/snaps/index.json) */
async function snapMode(): Promise<void> {
  const at = argv.indexOf('--snap');
  const keys = argv.slice(at + 2).filter((x) => !x.startsWith('--') && x !== arg('--out', ''));
  // (each key's first look that is not shown, else its first; the file streamed: it can pass the longest string V8 makes)
  const pick = new Map<string, Look>();
  for await (const line of createInterface({ input: createReadStream(argv[at + 1]), crlfDelay: Infinity })) {
    if (!line) continue;
    const l: Look = JSON.parse(line);
    if (keys.includes(l.key) && (!pick.has(l.key) || (pick.get(l.key)!.verdict === 'shown' && l.verdict !== 'shown'))) pick.set(l.key, l);
  }
  const bin = build();
  const dir = `${out}/snaps`;
  mkdirSync(dir, { recursive: true });
  const done = new Map<string, number>();
  for (const [ix, key] of keys.entries()) {
    const l = pick.get(key);
    if (!l?.path.length) { console.error(`feedback: no look at ${key} to replay`); continue; }
    const tree = `${dir}/tree.txt`, last = l.path.length - 1;
    writeFileSync(tree, l.path.map(([e, dt], i) => `${i} ${i - 1} ${e.replace(' ', '_')} ${dt} ${i === last ? 1 : 0}`).join('\n') + '\n');
    const tmp = `${dir}/tmp`;
    mkdirSync(tmp, { recursive: true });
    const { v } = await drive(bin, tree, l.fixture, tmp);
    if (!v.has(last)) throw new Error(`feedback: incomplete replay for ${key}`);
    for (const s of ['c0', 'e0', 'c500', 'e500']) {
      writeFileSync(`${dir}/${ix}-${s}.png`, png(readFileSync(`${tmp}/${last}-${s}.ppm`)));
      writeFileSync(`${dir}/${ix}-${s}.led`, readFileSync(`${tmp}/${last}-${s}.led`));
    }
    console.log(`${ix}\t${key}`);
    done.set(key, ix);
  }
  writeFileSync(`${dir}/index.json`, JSON.stringify(Object.fromEntries(done)));
}

/** one run's tree driven, its looks given what the harness saw */
async function take(bin: string, what: string, fixture: string, tree: string, ids: Map<number, number>, looks: Look[], t0: number): Promise<void> {
  const { obs, v } = await drive(bin, tree, fixture);
  const parentOf = new Map<number, number>();
  for (const line of readFileSync(tree, 'utf8').split('\n')) { const [id, par] = line.split(' ').map(Number); if (line) parentOf.set(id, par); }
  rmSync(tree);
  for (const [id, li] of ids) {
    const l = looks[li], a = obs.get(parentOf.get(id)!), b = obs.get(id), x = v.get(id);
    if (!a || !b || !x) throw new Error(`feedback: ${what}: incomplete harness output for ${id} (${l.key})`);
    l.first = x[0];
    l.ledOnly = x[1] === 1;
    l.px = x[2];
    l.box = [x[3], x[4], x[5], x[6]];
    l.changed = changed(a, b, x[7] === 1, x[9] === 1, l.event);
    l.notesOut = x[8];
    l.verdict = verdict(l);
  }
  console.error(`driven ${what} (${((performance.now() - t0) / 1000).toFixed(0)} s)`);
}

async function audit(): Promise<void> {
  const t0 = performance.now();
  const chartList = arg('--charts', '') ? arg('--charts', '').split(',') : Object.keys(RUNS).filter((n) => n !== 'mini');
  const looks: Look[] = [];
  const totals = new Map<string, number>();           // gesture -> transitions of the agreement runs that are it
  const sampled = new Map<string, number>();
  const bin = build();
  const driven: Promise<void>[] = [];
  for (const chart of chartList) for (const fixture of RUNS[chart]) {
    const { chart: ch, spec } = chartNamed(chart, fixture);
    const k = compile({ ...ch, maxHeld: held }, spec.settings);
    if (k.errors.length) throw new Error(`feedback: ${chart}: ${k.errors[0]}`);
    Object.assign(k.env, spec.env);
    const p = plan(k, startOf(k, spec), spec.test ? (c) => spec.test!(c, k) : undefined);
    // (the patch and its data: on STEPS and in step record the grid, the 808 Kit's drums or <7PH's roll, whichever
    // fixture reached it; elsewhere the fixture, its transport and card aside)
    const grid = spec.env.drum ? 'drum grid' : 'piano roll', base = fixture.replace(/-(run|quick)$/, '');
    const look = new Map<number, number>();
    const page = k.regions.findIndex((r) => r.id === 'page');
    for (const n of p.nodes) {
      const ev = k.events[n.event];
      if (ev.startsWith('after ')) continue;
      const from = p.cfgs[n.from];
      if (spec.test && !spec.test(from, k)) continue;
      if (spec.skip?.(from, k, ev)) continue;
      const w = where(k, from);
      const pg = k.regions[page].states[from[page]];
      const key = `${pg === 'STEPS' || pg === 'STEPREC' ? grid : base} | ${w.ctx} | ${w.held || '-'} | ${ev}`.replace(/\bW[12]\b/g, 'W');
      totals.set(key, (totals.get(key) ?? 0) + 1);
      if ((sampled.get(key) ?? 0) >= samples) continue;
      sampled.set(key, (sampled.get(key) ?? 0) + 1);
      const path: [string, number][] = [];
      for (let x: typeof n | undefined = n; x; x = x.parent >= 0 ? p.nodes[x.parent] : undefined) path.unshift([k.events[x.event], x.dt]);
      look.set(n.id, looks.length);
      looks.push({ key, ctx: w.ctx, held: w.held, event: ev, fixture, chart, effects: n.effects.map((f) => k.effects[f].id), path });
    }
    if (!look.size) continue;
    // (the looks in the order a walk of the tree meets them, in chunks of CHUNK, each a tree of its own with the
    // looks' ancestors: one process each, so a run's work spreads evenly however its roots split)
    const kids = new Map<number, number[]>(), seen = new Set<number>();
    for (const id of look.keys()) for (let x = id; x >= 0 && !seen.has(x); x = p.nodes[x].parent) {
      seen.add(x);
      kids.set(p.nodes[x].parent, [...(kids.get(p.nodes[x].parent) ?? []), x]);
    }
    const order: number[] = [];
    const walk = (x: number) => { if (look.has(x)) order.push(x); for (const c of (kids.get(x) ?? []).sort((a, b) => a - b)) walk(c); };
    for (const r of (kids.get(-1) ?? []).sort((a, b) => a - b)) walk(r);
    for (let c = 0; c * CHUNK < order.length; c++) {
      const part = order.slice(c * CHUNK, (c + 1) * CHUNK), need = new Set<number>(), mine = new Map(part.map((id) => [id, look.get(id)!]));
      for (const id of part) for (let x = id; x >= 0 && !need.has(x); x = p.nodes[x].parent) need.add(x);
      const tree = `${out}/tree-${chart.replace(/[/+]/g, '_')}-${fixture}-${c}.txt`;
      writeFileSync(tree, [...need].sort((a, b) => a - b).map((id) => { const n = p.nodes[id]; return `${n.id} ${n.parent} ${k.events[n.event].replace(' ', '_')} ${n.dt} ${mine.has(id) ? 1 : 0}`; }).join('\n') + '\n');
      driven.push(take(bin, `${chart} ${fixture} ${c}`, fixture, tree, mine, looks, t0));
    }
    console.error(`${chart} ${fixture}: ${p.nodes.length} transitions, ${look.size} new looks (${((performance.now() - t0) / 1000).toFixed(0)} s)`);
    await new Promise(setImmediate);                  // (the finished shards' turn: start the next waiting ones)
  }
  await Promise.all(driven);
  // (the paths of looks that showed something are not kept: the pictures are of the others)
  // (one look a line: all of them in one string can pass the longest string V8 makes)
  const fd = openSync(`${out}/looks.jsonl`, 'w');
  for (const l of looks) writeSync(fd, JSON.stringify(l.verdict === 'shown' || l.verdict === 'unbound' ? { ...l, path: [] } : l) + '\n');
  closeSync(fd);
  // the gestures: their looks' verdicts, the kinds of state their silent changes touched, how often the runs meet them
  const by = new Map<string, Look[]>();
  for (const l of looks) by.set(l.key, [...(by.get(l.key) ?? []), l]);
  const gestures = [...by].map(([key, ls]) => {
    const verdicts = [...new Set(ls.map((l) => l.verdict!))];
    const kinds = [...new Set(ls.filter((l) => l.verdict === 'silent change' || l.verdict === 'late').flatMap((l) => l.changed ?? []))];
    const flag = ['silent change', 'late', 'silent no-op', 'silent tap'].find((f) => verdicts.includes(f)) ?? verdicts[0];
    return { key, fixture: ls[0].fixture, ctx: ls[0].ctx, held: ls[0].held, event: ls[0].event, total: totals.get(key) ?? 0, verdicts, flag, kinds,
      rank: flag === 'silent change' ? Math.min(...kinds.map(rankOf)) : flag === 'late' ? 3 : flag === 'silent no-op' ? 4 : flag === 'silent tap' ? 5 : 9,
      effects: [...new Set(ls.flatMap((l) => l.effects))] };
  }).sort((a, b) => a.rank - b.rank || b.total - a.total);
  const flagged = gestures.filter((g) => g.rank < 9);
  writeFileSync(`${out}/gestures.json`, JSON.stringify(flagged));   // (the flagged ones; looks.jsonl has them all)
  const count = (f: string) => looks.filter((l) => l.verdict === f).length;
  console.log(`feedback: ${looks.length} looks at ${gestures.length} gestures (${[...totals.values()].reduce((a, b) => a + b, 0)} transitions of the runs), ` +
    `${['shown', 'heard', 'silent change', 'late', 'silent no-op', 'silent tap', 'unbound', 'stand-in'].map((f) => `${count(f)} ${f}`).join(', ')} ` +
    `(${((performance.now() - t0) / 1000).toFixed(0)} s)`);
  for (const g of flagged.slice(0, Number(arg('--print', '60')))) console.log(`  ${g.flag.padEnd(13)} ${String(g.total).padStart(8)}  ${g.key}  ${g.kinds.join(',')}`);
  const content = gestures.filter((g) => g.flag === 'silent change' && g.rank === 0).length;
  process.exitCode = argv.includes('--strict') && content ? 1 : 0;
}

await (argv.includes('--snap') ? snapMode() : audit());
