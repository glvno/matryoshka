// SPDX-License-Identifier: GPL-3.0-only
// The checker (D-1964): explores every configuration a chart can reach (the held set included, up to the chart's maxHeld
// controls at once), for each value of its settings; its data conditions are free at every step (each value tried), and
// proves or refutes over that space:
//  (a) determinism: in no configuration, for no value of the conditions, does an event enable two transitions of one
//      region, or two jobs;
//  (b) no dead ends: from every configuration, letting go of everything (in every order) with the timers running out
//      reaches rest or leaves the slice; no eventless loop; every timer resolves; from every rest HOME taps lead home;
//      from every configuration the help sheet and home stay reachable;
//  (c) every state of every region, every rule, effect and exit is reached;
//  (d) a destructive effect fires only in its confirm state; a setting that bypasses a card bypasses only that card.
// A rule leaving for another slice ({ slice, entry }) or for something no slice models counts as reaching rest, help and
// home: the slice it enters answers for those. The command: web/scripts/controls-chart/check.ts.
import { compile, exitName, heldCount, possible, show, step, withStates, withoutObservers, type Cfg, type Chart, type Compiled, type StepOut } from './format.ts';

export interface Problem { kind: string; msg: string }

/** the reachable space: configurations and edges (an edge: a configuration, an event, a value of the conditions).
 *  Sized for tens of millions of configurations: each configuration is packed into a few 32-bit words (each region's
 *  state in the bits it needs; MODERN's charts take two words), kept in one typed array and found by an open-addressing
 *  hash table over those words, so neither V8's Map (under 16.7 million entries) nor an object per configuration bounds
 *  it. A configuration's edges are contiguous (they are added while it is explored, in order): `start[i] .. start[i + 1]`.
 *  An edge that changes nothing, fires nothing and leaves nothing on an event no proof reads it for (anything but a
 *  release, a key let go, a timer, HOME) is counted and not stored: every proof below reads only edges that move the
 *  configuration, fire an effect or leave, besides the let-go, timer and HOME edges, which are all kept. */
export class Space {
  explored = 0;                            // configurations explored so far (explore resumes from here)
  readonly seenConflict = new Set<string>();
  readonly W: number;                      // words per configuration
  private readonly wd: Uint8Array;         // region -> word, shift, mask
  private readonly sh: Uint8Array;
  private readonly mask: Uint32Array;
  pool = new Uint32Array(1 << 20);
  size = 0;                                // configurations
  private table = new Int32Array(1 << 21); // configuration index + 1, 0: empty
  private readonly key: Uint32Array;
  start = new Int32Array(1 << 18);
  n = 0;                                   // edges stored
  total = 0;                               // edges, stored or not
  to = new Int32Array(1 << 20);            // -1: left the slice
  ev = new Uint16Array(1 << 20);
  oc = new Uint16Array(1 << 20);           // the edge's outcome: its effects and exit (outcomes[oc]; 0: none)
  private readonly outcomes: { effects: Uint16Array; exit: number }[] = [{ effects: new Uint16Array(0), exit: -1 }];
  private readonly ocIx = new Map<string, number>([['|', 0]]);
  exits: string[] = [];
  problems: Problem[] = [];
  firedRules: Uint8Array;
  k: Compiled;
  constructor(k: Compiled) {
    this.k = k;
    for (const msg of k.errors) this.problems.push({ kind: 'chart', msg });
    this.firedRules = new Uint8Array(k.chart.regions.reduce((a, r) => a + r.on.length, 0));
    const R = k.regions.length;
    this.wd = new Uint8Array(R); this.sh = new Uint8Array(R); this.mask = new Uint32Array(R);
    let w = 0, bit = 0;
    k.regions.forEach((r, i) => {
      const b = Math.max(1, Math.ceil(Math.log2(r.states.length)));
      if (bit + b > 32) { w++; bit = 0; }
      this.wd[i] = w; this.sh[i] = bit; this.mask[i] = b === 32 ? 0xffffffff : (1 << b) - 1;
      bit += b;
    });
    this.W = w + 1;
    this.key = new Uint32Array(this.W);
  }
  /** configuration i, unpacked into `out` (a new array when omitted) */
  cfg(i: number, out: Cfg = new Uint8Array(this.k.regions.length)): Cfg {
    const b = i * this.W;
    for (let r = 0; r < out.length; r++) out[r] = (this.pool[b + this.wd[r]] >>> this.sh[r]) & this.mask[r];
    return out;
  }
  private slot(): number {
    const W = this.W, key = this.key, pool = this.pool, t = this.table, m = t.length - 1;
    let h = 0x811c9dc5;
    for (let j = 0; j < W; j++) h = Math.imul(h ^ key[j], 0x01000193) ^ (h >>> 15);
    h = Math.imul(h ^ (h >>> 13), 0x5bd1e995) ^ (h >>> 16);
    for (let s = h & m; ; s = (s + 1) & m) {
      const v = t[s];
      if (v === 0) return s;
      const b = (v - 1) * W;
      let same = true;
      for (let j = 0; j < W; j++) if (pool[b + j] !== key[j]) { same = false; break; }
      if (same) return s;
    }
  }
  /** configuration c's index, added when new */
  find(c: Cfg): number {
    const key = this.key;
    key.fill(0);
    for (let r = 0; r < c.length; r++) key[this.wd[r]] |= c[r] << this.sh[r];
    const s = this.slot();
    if (this.table[s]) return this.table[s] - 1;
    const i = this.size++;
    if (this.size * this.W > this.pool.length) { const b = new Uint32Array(this.pool.length * 2); b.set(this.pool); this.pool = b; }
    this.pool.set(key, i * this.W);
    if (this.size * 2 > this.table.length) this.rehash(); else this.table[s] = i + 1;
    return i;
  }
  private rehash(): void {
    this.table = new Int32Array(this.table.length * 2);
    for (let i = 0; i < this.size; i++) {
      this.key.set(this.pool.subarray(i * this.W, (i + 1) * this.W));
      this.table[this.slot()] = i + 1;
    }
  }
  /** configuration i's edges begin (configurations are explored in order) */
  begin(i: number): void {
    if (i + 2 > this.start.length) { const b = new Int32Array(this.start.length * 2); b.set(this.start); this.start = b; }
    this.start[i] = this.n;
  }
  /** close the edge index: configurations not explored (the size bound) have none */
  end(explored: number): void {
    if (this.size + 1 > this.start.length) { const b = new Int32Array(this.size + 1); b.set(this.start); this.start = b; }
    for (let i = explored; i <= this.size; i++) this.start[i] = this.n;
  }
  outcome(s: StepOut): number {
    if (!s.exit && !s.effects.length) return 0;
    let exit = -1;
    if (s.exit) { const nm = exitName(s.exit); exit = this.exits.indexOf(nm); if (exit < 0) exit = this.exits.push(nm) - 1; }
    const sig = `${s.effects.join(',')}|${exit < 0 ? '' : exit}`;
    let o = this.ocIx.get(sig);
    if (o === undefined) {
      o = this.outcomes.push({ effects: Uint16Array.from(s.effects), exit }) - 1;
      if (o > 0xffff) throw new Error('controls-chart: more than 65535 distinct outcomes');
      this.ocIx.set(sig, o);
    }
    return o;
  }
  add(e: number, o: number, to: number): void {
    if (this.n === this.to.length) {
      const grow = <T extends Int32Array | Uint16Array>(a: T): T => { const b = new (a.constructor as new (n: number) => T)(a.length * 2); b.set(a); return b; };
      this.to = grow(this.to); this.ev = grow(this.ev); this.oc = grow(this.oc);
    }
    const i = this.n++;
    this.to[i] = to; this.ev[i] = e; this.oc[i] = o;
  }
  effects(x: number): Uint16Array { return this.outcomes[this.oc[x]].effects; }
  exitOf(x: number): number { return this.outcomes[this.oc[x]].exit; }
}

/** a set of configurations of one compiled chart, packed as Space packs them (no Map or Set bound): the join's record of
 *  what it has handed over and seen leave */
export class CfgSet {
  private readonly W: number;
  private readonly wd: Uint8Array;
  private readonly sh: Uint8Array;
  private pool: Uint32Array;
  private table = new Int32Array(1 << 8);
  private readonly key: Uint32Array;
  size = 0;
  constructor(k: Compiled) {
    const R = k.regions.length;
    this.wd = new Uint8Array(R); this.sh = new Uint8Array(R);
    let w = 0, bit = 0;
    k.regions.forEach((r, i) => {
      const b = Math.max(1, Math.ceil(Math.log2(r.states.length)));
      if (bit + b > 32) { w++; bit = 0; }
      this.wd[i] = w; this.sh[i] = bit;
      bit += b;
    });
    this.W = w + 1;
    this.key = new Uint32Array(this.W);
    this.pool = new Uint32Array(this.W << 7);
  }
  private slot(): number {
    const W = this.W, key = this.key, pool = this.pool, t = this.table, m = t.length - 1;
    let h = 0x811c9dc5;
    for (let j = 0; j < W; j++) h = Math.imul(h ^ key[j], 0x01000193) ^ (h >>> 15);
    h = Math.imul(h ^ (h >>> 13), 0x5bd1e995) ^ (h >>> 16);
    for (let s = h & m; ; s = (s + 1) & m) {
      const v = t[s];
      if (v === 0) return s;
      const b = (v - 1) * W;
      let same = true;
      for (let j = 0; j < W; j++) if (pool[b + j] !== key[j]) { same = false; break; }
      if (same) return s;
    }
  }
  /** adds c; false when it was already there */
  add(c: Cfg): boolean {
    const key = this.key;
    key.fill(0);
    for (let r = 0; r < c.length; r++) key[this.wd[r]] |= c[r] << this.sh[r];
    const s = this.slot();
    if (this.table[s]) return false;
    const i = this.size++;
    if (this.size * this.W > this.pool.length) { const b = new Uint32Array(this.pool.length * 2); b.set(this.pool); this.pool = b; }
    this.pool.set(key, i * this.W);
    if (this.size * 2 > this.table.length) {
      this.table = new Int32Array(this.table.length * 2);
      for (let j = 0; j < this.size; j++) { key.set(this.pool.subarray(j * this.W, (j + 1) * this.W)); this.table[this.slot()] = j + 1; }
    } else this.table[s] = i + 1;
    return true;
  }
}

/** Walk the binary decision tree of the conditions actually read, including reads in
 *  eventless rules. An unread condition cannot change this path. Backtrack to the
 *  last false choice, then run again with it true: the next path can read different
 *  conditions, in a different order. Repeated reads in one step share one choice. */
function choices(k: Compiled) {
  const path: number[] = [];
  const names = [...new Set(k.condsOf.flat())];
  const values = new Int8Array(names.length).fill(-1);
  const saved = names.map((name) => Object.getOwnPropertyDescriptor(k.env, name));
  names.forEach((name, i) => Object.defineProperty(k.env, name, {
    configurable: true, enumerable: true,
    get() {
      if (values[i] < 0) { path.push(i); values[i] = 0; }
      return values[i] === 1;
    },
  }));
  return {
    next() {
      while (path.length) {
        const i = path[path.length - 1];
        if (!values[i]) { values[i] = 1; return true; }
        values[i] = -1;
        path.pop();
      }
      return false;
    },
    restore() {
      names.forEach((name, i) => {
        if (saved[i]) Object.defineProperty(k.env, name, saved[i]!);
        else delete k.env[name];
      });
    },
  };
}
/** onExit: called for every step that leaves the slice (s.exit set; s.next the machine after the event); `from` is a
 *  buffer reused for the next configuration: copy it to keep it.
 *  into: a space explored before (the same chart compiled with the same settings), carried on from where it stopped,
 *  with `starts` (configurations of its chart) added: each configuration is explored once over all the calls */
export function explore(chart: Chart, vals: Record<string, boolean>, limit = 50_000_000, onExit?: (from: Cfg, event: number, s: StepOut, k: Compiled) => void, into?: Space, starts: Cfg[] = []): Space {
  const k = into?.k ?? compile(chart, vals);
  const sp = into ?? new Space(k);
  sp.find(k.init);
  for (const s of chart.initial ?? []) sp.find(withStates(k, k.init, s));
  for (const c of starts) sp.find(c);
  const inputs = choices(k);
  const seenConflict = sp.seenConflict;
  const condText = (e: number) => k.condsOf[e].length ? ` (${k.condsOf[e].map((c) => (k.env[c] ? '' : '!') + '@' + c).join(' ')})` : '';
  const kept = new Uint8Array(k.events.map((e) => (/^(release|up|after) /.test(e) || e === 'press HOME' ? 1 : 0)));
  const c = new Uint8Array(k.regions.length);
  let i = sp.explored;
  for (; i < sp.size && sp.size < limit; i++) {
    sp.cfg(i, c);
    sp.begin(i);
    const held = heldCount(k, c);
    for (let e = 0; e < k.events.length; e++) {
      if (!possible(k, c, e, held)) continue;
      const first = sp.n;
      let idle = false;
      do {
        const s = step(k, c, e);
        for (const l of s.conflicts) {
          const sig = `${e}|${l.map((t) => t.index).join(',')}`;
          if (seenConflict.has(sig)) continue;
          seenConflict.add(sig);
          const same = l.every((t) => t.region === l[0].region);
          sp.problems.push({ kind: 'determinism',
            msg: `${same ? `region ${k.regions[l[0].region].id}` : 'two jobs'}: "${k.events[e]}" has ${l.length} meanings in ` +
              `[${show(k, c)}]${condText(e)}: ${l.map((t) => `${k.regions[t.region].id}#${k.regions[t.region].on.indexOf(t.src)} ${t.src.from ? t.src.from.join('|') + ' -> ' : ''}${t.src.to ?? '(stays)'}${t.effects.length ? ' do ' + t.effects.map((f) => k.effects[f].id).join(',') : ''}`).join('  vs  ')}` });
        }
        if (s.livelock) sp.problems.push({ kind: 'livelock', msg: `eventless transitions never settle after "${k.events[e]}" in [${show(k, c)}]` });
        for (const t of s.fired) sp.firedRules[t.index] = 1;
        if (s.exit && onExit) onExit(c, e, s, k);
        const to = s.exit ? -1 : !s.fired.length ? i : sp.find(s.next);
        const o = sp.outcome(s);
        // Distinct outcomes for one event are usually one or two. The edges are
        // already contiguous; only an omitted idle edge needs remembering.
        if (to === i && !o && !kept[e]) {
          if (!idle) sp.total++;
          idle = true;
          continue;
        }
        let x = first;
        while (x < sp.n && (sp.to[x] !== to || sp.oc[x] !== o)) x++;
        if (x === sp.n) { sp.total++; sp.add(e, o, to); }
      } while (inputs.next());
    }
  }
  inputs.restore();
  sp.end(i);
  if (i < sp.size && !sp.problems.some((p) => p.kind === 'size'))
    sp.problems.push({ kind: 'size', msg: `reached ${limit} configurations: stopped` });
  sp.explored = i;
  return sp;
}

export interface Report {
  vals: Record<string, boolean>;
  maxHeld: number;
  configs: number;
  transitions: number;          // edges: (configuration, event, condition value) with an outcome
  moving: number;               // .. that change the configuration, fire an effect or leave the slice
  heldHistogram: number[];      // configurations by how many controls are held
  maxEscapeTaps: number;
  bypassed: string[];
  problems: Problem[];
  reachedStates: Set<string>;
  reachedEffects: Set<string>;
  reachedExits: Set<string>;
  firedRules: Uint8Array;
  seconds: number;
}

/** into: a space explore has already taken as far as it goes (the join's), proved as it is */
export function check(chart: Chart, vals: Record<string, boolean>, limit?: number, onExit?: Parameters<typeof explore>[3], into?: Space): { space: Space; report: Report } {
  const t0 = performance.now();
  const sp = explore(chart, vals, limit, onExit, into);
  const { k, start, to } = sp;
  const problems = sp.problems;
  const quiet = k.guardOf(chart.quiet, 'quiet'), home = k.guardOf(chart.home, 'home');
  const n = sp.size;
  const evName = k.events;
  const releaseLike = new Uint8Array(evName.map((e) => (/^(release|up|after) /.test(e) ? 1 : 0)));
  const c = new Uint8Array(k.regions.length), d = new Uint8Array(k.regions.length);
  /** configuration i's first edge on event e, or -1 */
  const edgeOn = (i: number, e: number) => { for (let x = start[i]; x < start[i + 1]; x++) if (sp.ev[x] === e) return x; return -1; };

  // (b) every timer resolves: where it runs (not paused) its event leaves its states
  for (const t of k.timers) {
    const e = k.eventIx.get(`after ${t.t.id}`)!;
    for (let i = 0; i < n; i++) {
      sp.cfg(i, c);
      if (!t.states.has(c[t.region]) || t.paused(c)) continue;
      let eds = 0, stuck = -1;
      for (let x = start[i]; x < start[i + 1]; x++) {
        if (sp.ev[x] !== e) continue;
        eds++;
        if (stuck < 0 && to[x] >= 0 && t.states.has(sp.cfg(to[x], d)[t.region])) stuck = x;
      }
      if (eds && stuck < 0) continue;
      problems.push({ kind: 'timer', msg: `timer ${t.t.id} (${t.t.ms} ms, region ${k.regions[t.region].id}) never resolves in ` +
        `[${show(k, c)}]: ${eds ? `"after ${t.t.id}" keeps it in ${k.regions[t.region].states[sp.cfg(to[stuck], d)[t.region]]}` : `nothing happens at "after ${t.t.id}"`}` });
      break;
    }
  }

  // (b) let go of everything: every order of releases and timeouts ends at rest or leaves the slice
  const good = new Uint8Array(n);
  for (let i = 0; i < n; i++) if (quiet(sp.cfg(i, c))) good[i] = 1;
  for (let changed = true; changed;) {
    changed = false;
    for (let i = n - 1; i >= 0; i--) {
      if (good[i]) continue;
      let any = false, ok = true;
      for (let x = start[i]; x < start[i + 1]; x++) {
        if (!releaseLike[sp.ev[x]]) continue;
        any = true;
        if (to[x] >= 0 && !good[to[x]]) { ok = false; break; }
      }
      if (any && ok) { good[i] = 1; changed = true; }
    }
  }
  let dead = 0;
  for (let i = 0; i < n; i++) {
    if (good[i] || dead++ >= 3) continue;
    let j = i;
    const path: string[] = [];
    for (let s = 0; s < 12; s++) {
      let nx = -1;
      for (let x = start[j]; x < start[j + 1]; x++) if (releaseLike[sp.ev[x]] && to[x] >= 0 && !good[to[x]]) { nx = x; break; }
      if (nx < 0) break;
      path.push(evName[sp.ev[nx]]);
      if (to[nx] === j) { path.push('(and again)'); break; }
      j = to[nx];
    }
    problems.push({ kind: 'dead end', msg: `letting go of everything from [${show(k, sp.cfg(i))}] does not return to rest: ` +
      `${path.length ? path.join(', ') + ' leaves' : 'no release or timeout can happen in'} [${show(k, sp.cfg(j))}]` });
  }
  if (dead > 3) problems.push({ kind: 'dead end', msg: `.. and ${dead - 3} more configurations` });

  // (b) escape: from every rest, HOME taps reach home; a tap never destroys anything or leaves the slice
  const pH = k.eventIx.get('press HOME')!, rH = k.eventIx.get('release HOME')!;
  // (home in another slice, or the way to the slice whose HOME leads there: S5's HOME into STEPS)
  const homeExits = new Set((chart.homeExit === undefined ? [] : [chart.homeExit].flat()).map((x) => sp.exits.indexOf(x)));
  const destructive = new Set(k.effects.map((f, i) => (f.destructive ? i : -1)).filter((i) => i >= 0));
  const destroys = (x: number) => [...sp.effects(x)].some((f) => destructive.has(f));
  const harmless = (x: number) => x >= 0 && to[x] >= 0 && !destroys(x);
  let maxTaps = 0, escapes = 0;
  for (let i = 0; i < n; i++) {
    if (!quiet(sp.cfg(i, c))) continue;
    let j = i, taps = 0, bad = '', left = false;
    while (!home(sp.cfg(j, d)) && taps < 6) {
      const a = edgeOn(j, pH);
      if (!harmless(a)) { bad = 'HOME press'; break; }
      const b = edgeOn(to[a], rH);
      taps++;
      if (b >= 0 && to[b] < 0 && homeExits.has(sp.exitOf(b)) && !destroys(b)) { left = true; break; }
      if (!harmless(b)) { bad = 'HOME release'; break; }
      j = to[b];
    }
    if (!left && !home(sp.cfg(j, d)) && escapes++ < 3)
      problems.push({ kind: 'escape', msg: `HOME taps from [${show(k, c)}] ${bad ? `stop at the ${bad} in [${show(k, d)}]` : `do not reach home (6 taps: [${show(k, d)}])`}` });
    maxTaps = Math.max(maxTaps, taps);
  }

  // (b) the help sheet and home reachable from everywhere (backward reachability)
  const predN = new Int32Array(n + 1);
  for (let x = 0; x < sp.n; x++) if (to[x] >= 0) predN[to[x] + 1]++;
  for (let i = 0; i < n; i++) predN[i + 1] += predN[i];
  const pred = new Int32Array(predN[n]);
  const fill = predN.slice();
  for (let i = 0; i < n; i++) for (let x = start[i]; x < start[i + 1]; x++) if (to[x] >= 0) pred[fill[to[x]]++] = i;
  const back = (seed: Uint8Array): Uint8Array => {
    const q = new Int32Array(n);
    let qn = 0;
    for (let i = 0; i < n; i++) if (seed[i]) q[qn++] = i;
    while (qn) { const j = q[--qn]; for (let p = predN[j]; p < predN[j + 1]; p++) if (!seed[pred[p]]) { seed[pred[p]] = 1; q[qn++] = pred[p]; } }
    return seed;
  };
  // (a gesture that leaves the slice hands the way out to the slice it enters: it counts as reaching both)
  const helpFx = k.effectIx.get('help_open') ?? -1;
  const leaves = new Uint8Array(n), helps = new Uint8Array(n);
  for (let i = 0; i < n; i++) for (let x = start[i]; x < start[i + 1]; x++) {
    if (to[x] < 0) leaves[i] = 1;
    if (sp.effects(x).includes(helpFx)) helps[i] = 1;
  }
  const canHelp = back(helps.map((h, i) => h | leaves[i]));
  for (let i = 0; i < n; i++) if (home(sp.cfg(i, c))) leaves[i] = 1;
  const canHome = back(leaves);
  let noHelpN = 0, noHomeN = 0;
  for (let i = 0; i < n; i++) {
    if (!canHelp[i] && noHelpN++ < 2) problems.push({ kind: 'escape', msg: `the help sheet cannot be reached from [${show(k, sp.cfg(i))}]` });
    if (!canHome[i] && noHomeN++ < 2) problems.push({ kind: 'escape', msg: `home cannot be reached from [${show(k, sp.cfg(i))}]` });
  }

  // (d) destructive effects only in their confirm state; a setting turned off bypasses only its own card
  const confirm = new Map<number, (c: Cfg) => boolean>();
  k.effects.forEach((f, i) => { if (f.destructive) confirm.set(i, k.guardOf(f.destructive.confirm, `${f.id}: confirm`)); });
  const bypassable = new Set(Object.entries(chart.settings).filter(([s, d]) => d.bypasses && vals[s] === false).map(([, d]) => d.bypasses!));
  const bypassed = new Set<string>();
  const flagged = new Set<number>();
  if (confirm.size) for (let i = 0; i < n; i++) for (let x = start[i]; x < start[i + 1]; x++) for (const f of sp.effects(x)) {
    const ok = confirm.get(f);
    if (!ok || ok(sp.cfg(i, c))) continue;
    const card = k.effects[f].destructive!.card;
    if (card && bypassable.has(card)) { bypassed.add(`${k.effects[f].id} skips ${card}`); continue; }
    if (flagged.has(f)) continue;
    flagged.add(f);
    const g = k.effects[f].destructive!.confirm;
    problems.push({ kind: 'destructive', msg: `${k.effects[f].id} fires on "${evName[sp.ev[x]]}" in [${show(k, c)}], ` +
      `outside its confirm state (${typeof g === 'string' ? g : JSON.stringify(g)}), with ${Object.keys(chart.settings).map((s) => `${s} ${vals[s] ? 'on' : 'off'}`).join(', ')}` });
  }

  // (c) what is reached
  const reachedStates = new Set<string>();
  const seenState = k.regions.map((r) => new Uint8Array(r.states.length));
  const heldHistogram: number[] = [];
  const phys = k.physical.filter((p) => p.up).map((p) => p.region);
  for (let i = 0; i < n; i++) {
    sp.cfg(i, c);
    for (let r = 0; r < c.length; r++) seenState[r][c[r]] = 1;
    let h = 0;
    for (const r of phys) if (k.regions[r].states[c[r]].startsWith('down')) h++;
    heldHistogram[h] = (heldHistogram[h] ?? 0) + 1;
  }
  k.regions.forEach((r, i) => r.states.forEach((s, j) => { if (seenState[i][j]) reachedStates.add(`${r.id}:${s}`); }));
  const reachedEffects = new Set<string>();
  let moving = 0;
  for (let i = 0; i < n; i++) for (let x = start[i]; x < start[i + 1]; x++) {
    const f = sp.effects(x);
    for (const e of f) reachedEffects.add(k.effects[e].id);
    if (to[x] < 0 || f.length || to[x] !== i) moving++;
  }
  return { space: sp, report: { vals, maxHeld: chart.maxHeld, configs: n, transitions: sp.total, moving,
    heldHistogram: Array.from(heldHistogram, (x) => x ?? 0), maxEscapeTaps: maxTaps, bypassed: [...bypassed], problems,
    reachedStates, reachedEffects, reachedExits: new Set(sp.exits), firedRules: sp.firedRules, seconds: (performance.now() - t0) / 1000 } };
}

/** every value of the chart's settings (its conditions are free at each step instead) */
export function valuations(chart: Chart): Record<string, boolean>[] {
  const names = Object.keys(chart.settings);
  return Array.from({ length: 1 << names.length }, (_, m) => Object.fromEntries(names.map((nm, i) => [nm, (m >> i & 1) === 0])));
}

/** the whole check over every setting: problems (once each), and what nothing reached (`items`: everything reach
 *  counts, reached or not) */
export function checkAll(chartIn: Chart, limit?: number, onExit?: Parameters<typeof explore>[3]): { reports: Report[]; problems: Problem[]; unreached: Problem[]; items: { p: Problem; reached: boolean }[] } {
  const chart = compile(withoutObservers(chartIn), {}).chart;   // (its event classes written out: the rules the checker counts)
  const reports = valuations(chart).map((v) => check(chart, v, limit, onExit).report);
  const problems: Problem[] = [];
  const seen = new Set<string>();
  for (const r of reports) for (const p of r.problems) {
    const sig = `${p.kind}|${p.msg.replace(/\[.*?\]/g, '')}`;
    if (!seen.has(sig)) { seen.add(sig); problems.push(p); }
  }
  const items: { p: Problem; reached: boolean }[] = [];
  const st = new Set<string>(), fx = new Set<string>();
  const ru = new Uint8Array(reports[0].firedRules.length);
  for (const r of reports) { r.reachedStates.forEach((x) => st.add(x)); r.reachedEffects.forEach((x) => fx.add(x)); r.firedRules.forEach((v, i) => { ru[i] |= v; }); }
  for (const r of chart.regions) for (const s of r.states) items.push({ p: { kind: 'unreachable state', msg: `state ${r.id}:${s} is never reached` }, reached: st.has(`${r.id}:${s}`) });
  for (const f of chart.effects) items.push({ p: { kind: 'unreachable effect', msg: `effect ${f.id} never fires` }, reached: fx.has(f.id) });
  // (a group's rules are one rule split by where it leads: a binding row's, one per page; the group is dead or not)
  const groupFired = new Set<string>();
  let idx = 0;
  for (const r of chart.regions) for (const t of r.on) { if (t.group && ru[idx]) groupFired.add(t.group); idx++; }
  idx = 0;
  for (const r of chart.regions) r.on.forEach((t, ti) => {
    items.push({ p: { kind: 'dead rule', msg: `rule ${r.id}#${ti} ("${t.on}"${t.from ? ' from ' + t.from.join('|') : ''}${t.to ? ' -> ' + t.to : ''}${t.do?.length ? ' do ' + t.do.join(',') : ''}${t.exit ? ', leaves for ' + exitName(t.exit) : ''}) never fires` },
      reached: !!ru[idx] || !!(t.group && groupFired.has(t.group)) });
    idx++;
  });
  return { reports, problems, unreached: items.filter((x) => !x.reached).map((x) => x.p), items };
}

/** a chart checked in button groups (modern.ts GROUPS), each chart the same slices with the core buttons and one group:
 *  each group's problems, and what no group reaches (a rule, state or effect counts as unreached only when every group
 *  chart that has it leaves it unreached; rules matched by what they do, their index aside) */
export function checkGroups(charts: Chart[], limit?: number): { checks: { chart: Chart; reports: Report[]; problems: Problem[] }[]; unreached: Problem[] } {
  const key = (p: Problem) => `${p.kind}|${p.msg.replace(/#\d+ /, ' ')}`;
  const reached = new Set<string>();
  const missed = new Map<string, Problem>();
  const checks = charts.map((chart) => {
    const { reports, problems, items } = checkAll(chart, limit);
    for (const { p, reached: r } of items) if (r) reached.add(key(p)); else if (!missed.has(key(p))) missed.set(key(p), p);
    return { chart, reports, problems };
  });
  return { checks, unreached: [...missed].filter(([k]) => !reached.has(k)).map(([, p]) => p) };
}

export function chartSize(chart: Chart): { regions: number; states: number; rules: number; timers: number; effects: number } {
  return { regions: chart.regions.length, states: chart.regions.reduce((a, r) => a + r.states.length, 0),
    rules: chart.regions.reduce((a, r) => a + r.on.length, 0), timers: chart.regions.reduce((a, r) => a + (r.timers?.length ?? 0), 0),
    effects: chart.effects.length };
}

