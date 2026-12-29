// SPDX-License-Identifier: GPL-3.0-only
// The static independence check: whether proofs of a chart's buttons in groups (modern.ts GROUPS: the core buttons with
// each group, never two groups at once) compose into a proof of the chart with every button (D-2019). No configuration
// is explored; it reads the rules alone.
//  - Symmetry: a rule's guard (its defs written in) that stays the same when an extra button (one outside the core) and
//    some core button swap names everywhere in it (their regions, and states named after them: lock:GLO, layer:wait.GLO)
//    treats the extra button as it treats that core button, which every group's proof has. Naming the button there
//    is no dependence on it (alone(b): every other button up; the lowest layer held). A guard that reads a button's whole
//    held set (down in any of its states, or locked in a latch region: held(b)) is compared as held(b): the buttons' state
//    sets differ (LFO has no used mark and no lock, ENV has both), but a guard reading only held(b) cannot tell them apart.
//  - Twins: a rule whose trigger is an extra button, and which becomes another rule of the chart when that button and a
//    core button swap names (its trigger, guard, region, states, what it sets, its effects), does on the extra button's
//    press what its twin does on the core button's, which every group's proof has. Its trigger is no dependence on it
//    (a Page button held: any other button pressed makes it a combination).
//  - Gates: a rule on a knob's turn or a key's press whose guard holds only while what it reads of an extra button is at
//    rest (up, not locked, no state named after it, the regions it owns at their start; a state the guard cannot tell
//    from one at rest counts as at rest) fires only where that button is at rest, and there as in every chart without
//    it. The button only stops it, so the rule's firing sees none of the button's state. A turn or a key's press is no
//    step of an escape (letting go of everything, HOME), so a stopped rule takes no way back away either (GLO held:
//    ALGO turns GLO's layer page, not a device's).
//  - An extra button owns its region and every region whose every writer depends on it (transport: PLAY's; perf: ARP's;
//    glo: GLO's), a timer's or an eventless rule of the region aside. The rest are shared.
//  - A rule depends on an extra button when the button is its trigger, its guard names the button and is not symmetric
//    in it, it reads a region the button owns, or it reads a shared region that carries the button.
//  - A shared region carries a button when a rule that depends on the button moves it in a way no rule free of the
//    button makes (to the same state from those states, or to the state named after a core button in its place): the
//    button can leave the region where a proof without it never sees it. Readers depend on it, and what they write
//    carries it on (to a fixed point).
//  - Two extra buttons interact when one rule depends on both. Proved together in one group, they are covered.
//  - Two groups are independent when no button of one interacts with a button of the other (their common buttons
//    aside): each rule then sees at most one group's state, so the groups' proofs cover the whole chart's rules.
// What it assumes: symmetric guards act alike (it compares the guards, not the effects a rule fires); the hands' bound
// (maxHeld) is no interaction.
import { expandClasses, type Chart, type Guard, type Transition } from './format.ts';

export interface RuleRef { region: string; index: number; on: string; group?: string }
/** why a rule depends on a button: its trigger, its guard, a region the button owns, or a shared region carrying it
 *  (and the rule that first made it carry the button) */
export type Why = { trigger: true } | { guard: true } | { owned: string } | { carries: string; by: RuleRef };
export interface Link { rule: RuleRef; a: Why; b: Why }
export interface PairReport { a: string; b: string; coveredBy: string[]; links: Link[] }
export interface GroupReport { g: string; h: string; shared: string[]; independent: boolean; pairs: PairReport[] }
export interface Independence {
  extra: string[];
  owned: Record<string, string>;              // region -> the extra button that owns it
  carries: Record<string, Record<string, RuleRef>>;   // shared region -> the extra buttons it carries -> the rule that first moved it so
  pairs: PairReport[];
  groups: GroupReport[];
  /** the buttons one rule depends on that no group holds together (the largest such sets): the groups the proofs
   *  would need for them to compose, and the rules that need each */
  needs: { buttons: string[]; rules: RuleRef[] }[];
}

export const ruleName = (r: RuleRef) => `${r.region}#${r.index} (${r.on}${r.group ? ', ' + r.group : ''})`;
export const whyName = (w: Why) => 'trigger' in w ? 'its trigger' : 'guard' in w ? 'its guard'
  : 'owned' in w ? `reads ${w.owned}` : `reads ${w.carries} (moved by ${ruleName(w.by)})`;

/** what a rule's place says of a region: its states there (the page it runs on, its own region's `from`) */
type Ctx = Map<string, Set<string>>;
/** an atom 'R:states' in a context: true or false there, or open */
function inCtx(a: string, ctx: Ctx): 'T' | 'F' | 'X' {
  const [r, ss] = a.split(':');
  const here = ctx.get(r);
  if (!here) return 'X';
  const states = new Set(ss.split('|'));
  return [...here].every((s) => states.has(s)) ? 'T' : [...here].some((s) => states.has(s)) ? 'X' : 'F';
}

/** the buttons' state sets as a guard reads them: each button's down states (sorted), the latch regions (a state named
 *  after a button there counts it as held: a locked layer) and the buttons one can lock */
interface Shapes {
  down: Map<string, string>; latches: string[]; lockable: Set<string>;
  ids: Map<string, string>; children: Map<string, string[]>;
}

// Shared guards form a DAG. Spelling each definition out at every use can
// turn one chart into gigabytes of strings. Intern exact sorted children,
// leaving atoms intact for the held-button and context checks.
function compound(sh: Shapes, op: string, xs: string[]): string {
  const key = op + JSON.stringify(xs);
  let id = sh.ids.get(key);
  if (id === undefined) {
    id = `\0${sh.ids.size}`;
    sh.ids.set(key, id);
    sh.children.set(id, xs);
  }
  return id;
}

function mentions(sh: Shapes, id: string, test: (atom: string) => boolean, seen = new Set<string>()): boolean {
  const xs = sh.children.get(id);
  if (!xs) return test(id);
  if (seen.has(id)) return false;
  seen.add(id);
  return xs.some((x) => mentions(sh, x, test, seen));
}

/** a guard written out (its defs in) in a context, its names then renamed by `sw`, settled (T, F), all / any children
 *  sorted and deduplicated; a button's held set read whole is written held(b) (↓b: down in any state, of a button one can
 *  lock, which an `any` with its latch state makes held(b)) */
function canon(g: Guard | undefined, chart: Chart, sh: Shapes, ctx: Ctx, sw: (s: string) => string, memo: Map<string, string>): string {
  if (g === undefined) return 'T';
  if (typeof g !== 'string') {
    if ('not' in g) { const x = canon(g.not, chart, sh, ctx, sw, memo); return x === 'T' ? 'F' : x === 'F' ? 'T' : compound(sh, '!', [x]); }
    const [stop, go] = 'all' in g ? ['F', 'T'] : ['T', 'F'];
    let xs = [...new Set(('all' in g ? g.all : g.any).map((x) => canon(x, chart, sh, ctx, sw, memo)))].filter((x) => x !== go);
    if ('any' in g) {
      const held = xs.filter((x) => x.startsWith('↓') && sh.latches.some((l) => xs.includes(`${l}:${x.slice(1)}`))).map((x) => x.slice(1));
      if (held.length) xs = [...xs.filter((x) => !held.some((b) => x === `↓${b}` || sh.latches.some((l) => x === `${l}:${b}`))), ...held.map((b) => `held(${b})`)];
    }
    xs.sort();
    return xs.includes(stop) ? stop : xs.length === 0 ? go : xs.length === 1 ? xs[0] : compound(sh, 'all' in g ? '&' : '|', xs);
  }
  const neg = /^!*/.exec(g)![0].length % 2 === 1;
  const a = g.replace(/^!+/, '');
  let x: string;
  if (a.startsWith('#')) {
    const n = a.slice(1);
    x = memo.get(n) ?? '';
    if (!x) { x = chart.defs[n] === undefined ? 'F' : canon(chart.defs[n], chart, sh, ctx, sw, memo); memo.set(n, x); }
  } else if (a.startsWith('$') || a.startsWith('@') || !a.includes(':')) x = a;
  else {
    const v = inCtx(a, ctx);
    const [r, ss] = a.split(':');
    x = v !== 'X' ? v : sh.down.get(r) === ss.split('|').sort().join('|') ? (sh.lockable.has(r) ? `↓${sw(r)}` : `held(${sw(r)})`)
      : `${sw(r)}:${ss.split('|').map((s) => s.split('.').map(sw).join('.')).sort().join('|')}`;
  }
  return !neg ? x : x === 'T' ? 'F' : x === 'F' ? 'T' : compound(sh, '!', [x]);
}

/** the context a guard gives itself: the atoms its top conjunction (through defs) requires, on regions that are no
 *  button and states that name none */
function ctxOf(g: Guard | undefined, chart: Chart, buttons: Set<string>, out: Ctx): void {
  if (g === undefined) return;
  if (typeof g !== 'string') { if ('all' in g) for (const x of g.all) ctxOf(x, chart, buttons, out); return; }
  if (g.startsWith('!')) return;
  if (g.startsWith('#')) { ctxOf(chart.defs[g.slice(1)], chart, buttons, out); return; }
  if (g.startsWith('$') || g.startsWith('@') || !g.includes(':')) return;
  const [r, ss] = g.split(':');
  const states = ss.split('|');
  if (buttons.has(r) || states.some((s) => s.split('.').some((p) => buttons.has(p)))) return;
  const was = out.get(r);
  out.set(r, new Set(was ? states.filter((s) => was.has(s)) : states));
}

/** the atoms a guard reads (through the chart's defs), by region: each atom's states */
function atomsOf(g: Guard | undefined, chart: Chart, memo: Map<string, Map<string, Set<string>>>, out: Map<string, Set<string>>): void {
  if (g === undefined) return;
  if (typeof g !== 'string') {
    for (const x of 'all' in g ? g.all : 'any' in g ? g.any : [g.not]) atomsOf(x, chart, memo, out);
    return;
  }
  const a = g.replace(/^!+/, '');
  if (a.startsWith('#')) {
    const n = a.slice(1);
    let m = memo.get(n);
    if (!m) { m = new Map(); memo.set(n, m); atomsOf(chart.defs[n], chart, memo, m); }
    for (const [r, ss] of m) for (const s of ss) (out.get(r) ?? out.set(r, new Set()).get(r)!).add(s);
  } else if (!a.startsWith('$') && !a.startsWith('@') && a.includes(':')) {
    const [r, ss] = a.split(':');
    (out.get(r) ?? out.set(r, new Set()).get(r)!).add(ss);
  }
}

/** the regions a guard reads, through the chart's defs */
function readsOf(g: Guard | undefined, chart: Chart, memo: Map<string, Set<string>>, out: Set<string>): void {
  if (g === undefined) return;
  if (typeof g !== 'string') {
    for (const x of 'all' in g ? g.all : 'any' in g ? g.any : [g.not]) readsOf(x, chart, memo, out);
    return;
  }
  const a = g.replace(/^!+/, '');
  if (a.startsWith('#')) {
    const n = a.slice(1);
    let s = memo.get(n);
    if (!s) {
      s = new Set();
      memo.set(n, s);                         // (a def that refers to itself: the compiler rejects it)
      readsOf(chart.defs[n], chart, memo, s);
    }
    for (const r of s) out.add(r);
  } else if (!a.startsWith('$') && !a.startsWith('@') && a.includes(':')) out.add(a.slice(0, a.indexOf(':')));
}

/** a guard with button b left alone (up, not locked, no state named after it, the regions it owns at rest: `rest`):
 *  false (F), true (T) or open (X) */
function idle(g: Guard | undefined, b: string, chart: Chart, ctx: Ctx, rest: Map<string, string>, memo: Map<string, 'T' | 'F' | 'X'>): 'T' | 'F' | 'X' {
  if (g === undefined) return 'T';
  if (typeof g !== 'string') {
    if ('not' in g) { const v = idle(g.not, b, chart, ctx, rest, memo); return v === 'X' ? 'X' : v === 'T' ? 'F' : 'T'; }
    const vs = ('all' in g ? g.all : g.any).map((x) => idle(x, b, chart, ctx, rest, memo));
    const [stop, go] = 'all' in g ? (['F', 'T'] as const) : (['T', 'F'] as const);
    return vs.includes(stop) ? stop : vs.every((v) => v === go) ? go : 'X';
  }
  const neg = /^!*/.exec(g)![0].length % 2 === 1;
  const a = g.replace(/^!+/, '');
  let v: 'T' | 'F' | 'X';
  if (a.startsWith('#')) {
    const n = a.slice(1);
    v = memo.get(n) ?? (chart.defs[n] === undefined ? 'F' : idle(chart.defs[n], b, chart, ctx, rest, memo));
    memo.set(n, v);
  } else if (a.startsWith('$') || a.startsWith('@') || !a.includes(':')) v = 'X';
  else {
    const [r, ss] = a.split(':');
    const states = ss.split('|');
    v = inCtx(a, ctx);
    if (v === 'X') v = r === b ? (states.includes('up') ? 'T' : 'F') : rest.has(r) ? (states.includes(rest.get(r)!) ? 'T' : 'F')
      : states.every((s) => s.split('.').includes(b)) ? 'F' : 'X';
  }
  return v === 'X' || !neg ? v : v === 'T' ? 'F' : 'T';
}

interface Move { region: string; from: Set<string> | null; to: string }
interface Rule { ref: RuleRef; t: Transition; guard: Guard | undefined; ctx: Ctx; ctxKey: string; trigger: string | null; reads: string[];
  named: string[]; moves: Move[]; internal: boolean; gated: Set<string> }

const ctxKeyOf = (ctx: Ctx) => [...ctx].map(([r, ss]) => `${r}:${[...ss].sort().join('|')}`).sort().join(',');
/** the events a gate may stop: no step of an escape (letting go of everything, HOME) is one */
const GATED = ['turn', 'down'];

export function independence(chartIn: Chart, core: string[], groups: Record<string, string[]>): Independence {
  const chart = expandClasses(chartIn);
  const latches = chart.regions.filter((r) => r.latch);
  const sh: Shapes = {
    ids: new Map(), children: new Map(),
    down: new Map(chart.regions.filter((r) => r.control === 'button').map((r) => [r.id, r.states.filter((s) => s.split('.')[0] === 'down').sort().join('|')])),
    latches: latches.map((r) => r.id), lockable: new Set(latches.flatMap((r) => r.states)),
  };
  const extra = chart.regions.filter((r) => r.control === 'button' && !core.includes(r.id)).map((r) => r.id);
  const coreHere = core.filter((b) => chart.regions.some((r) => r.id === b));
  const timerRegion = new Map<string, { region: string; paused?: Guard }>();
  for (const r of chart.regions) for (const t of r.timers ?? []) timerRegion.set(t.id, { region: r.id, paused: t.paused });
  const buttons = new Set(chart.regions.filter((r) => r.control === 'button').map((r) => r.id));
  const regionOf = new Map(chart.regions.map((r) => [r.id, r]));
  const readMemo = new Map<string, Set<string>>();
  const memos = new Map<string, Map<string, string>>();   // (context, renaming) -> def -> canon
  const memoOf = <T>(m: Map<string, Map<string, T>>, k: string) => m.get(k) ?? m.set(k, new Map()).get(k)!;
  const swap = (a: string, c: string) => (x: string) => x === a ? c : x === c ? a : x;
  const same = (x: string) => x;
  const token = new Map(extra.map((b) => [b, new RegExp(`(?<![A-Za-z0-9_+-])${b.replace(/[+-]/g, '\\$&')}(?![A-Za-z0-9_+-])`)]));
  const rules: Rule[] = chart.regions.flatMap((reg) => reg.on.map((t, index): Rule => {
    const [verb, c] = t.on.split(' ');
    const timer = verb === 'after' ? timerRegion.get(c) : undefined;
    const g: Guard | undefined = timer?.paused ? { all: [t.if ?? { all: [] }, timer.paused] } : t.if;
    const reads = new Set<string>();
    readsOf(g, chart, readMemo, reads);
    if (t.from && t.from.length < reg.states.length) reads.add(reg.id);
    if (timer) reads.add(timer.region);
    const ctx: Ctx = new Map();
    ctxOf(g, chart, buttons, ctx);
    if (t.from && !buttons.has(reg.id) && !t.from.some((s) => s.split('.').some((p) => buttons.has(p))))
      ctx.set(reg.id, new Set(ctx.has(reg.id) ? t.from.filter((s) => ctx.get(reg.id)!.has(s)) : t.from));
    const ctxKey = ctxKeyOf(ctx);
    const id = canon(g, chart, sh, ctx, same, memoOf(memos, ctxKey));
    const named = extra.filter((b) => mentions(sh, id, (atom) => token.get(b)!.test(atom)) &&
      !coreHere.some((k) => canon(g, chart, sh, ctx, swap(b, k), memoOf(memos, `${ctxKey} ${b} ${k}`)) === id));
    const moves: Move[] = [];
    if (t.to !== undefined && !reg.multi && !(t.from?.length === 1 && t.from[0] === t.to)) moves.push({ region: reg.id, from: t.from ? new Set(t.from) : null, to: t.to });
    for (const [rn, s] of Object.entries(t.set ?? {})) moves.push({ region: rn, from: null, to: s });
    return { ref: { region: reg.id, index, on: t.on, group: t.group }, t, guard: g, ctx, ctxKey, trigger: (verb === 'press' || verb === 'release') && extra.includes(c) ? c : null,
      reads: [...reads], named, moves, internal: verb === 'after' || verb === 'always', gated: new Set() };
  }));
  const rename = (s: string, sw: (x: string) => string) => s.split('.').map(sw).join('.');

  // twins: a rule triggered by an extra button b that is another rule of the chart with b and a core button swapped
  // depends on b no more than that rule does
  const at = new Map<string, Rule[]>();
  for (const r of rules) (at.get(`${r.ref.region} ${r.ref.on}`) ?? at.set(`${r.ref.region} ${r.ref.on}`, []).get(`${r.ref.region} ${r.ref.on}`)!).push(r);
  const shape = (t: Transition, sw: (x: string) => string) => JSON.stringify([t.from?.map((s) => rename(s, sw)), t.to === undefined ? null : rename(t.to, sw),
    Object.entries(t.set ?? {}).map(([x, s]) => [sw(x), rename(s, sw)]), t.do?.map((e) => rename(e, sw)), t.exit, t.group]);
  for (const r of rules) {
    const b = r.trigger;
    if (!b) continue;
    const verb = r.ref.on.split(' ')[0];
    const twin = coreHere.some((k) => {
      const sw = swap(b, k);
      const want = canon(r.guard, chart, sh, r.ctx, sw, memoOf(memos, `${r.ctxKey} ${b} ${k}`));
      return (at.get(`${sw(r.ref.region)} ${verb} ${k}`) ?? []).some((q) => q.ctxKey === r.ctxKey && shape(q.t, same) === shape(r.t, sw) &&
        canon(q.guard, chart, sh, q.ctx, same, memoOf(memos, q.ctxKey)) === want);
    });
    if (twin) { r.trigger = null; r.named = r.named.filter((x) => x !== b); }
  }

  // ownership: a region every writer of which depends on one extra button (a timer's or eventless rule reading the
  // region itself aside)
  const owned = new Map<string, string>(extra.map((b) => [b, b]));
  const writers = new Map<string, Rule[]>();
  for (const r of rules) for (const m of r.moves) (writers.get(m.region) ?? writers.set(m.region, []).get(m.region)!).push(r);
  for (let changed = true; changed;) {
    changed = false;
    for (const [reg, ws] of writers) {
      if (owned.has(reg)) continue;
      const by = (r: Rule, b: string) => r.trigger === b || r.named.includes(b) || r.reads.some((x) => x !== reg && x !== b && owned.get(x) === b);
      const o = extra.find((b) => ws.some((r) => by(r, b)) && ws.every((r) => by(r, b) || (r.internal && r.reads.includes(reg))));
      if (o) { owned.set(reg, o); changed = true; }
    }
  }

  // gates: a turn or a key's press whose guard holds only while what it reads of b is at rest (each state of b's region,
  // of a region b owns, or named after b that the guard tells from rest makes it false)
  const atomMemo = new Map<string, Map<string, Set<string>>>();
  /** the guard false in this context: settled false, or false in each state of a region it still reads (a few hundred
   *  contexts at most; more: not shown) */
  const never = (g: Guard | undefined, ctx: Ctx, reads: string[], left = { n: 256 }): boolean => {
    const c = canon(g, chart, sh, ctx, same, memoOf(memos, ctxKeyOf(ctx)));
    if (c === 'F') return true;
    const split = reads.find((x) => !ctx.has(x) && mentions(sh, c, (atom) => atom.includes(x)));
    if (c === 'T' || !split || --left.n < 0) return false;
    return regionOf.get(split)!.states.every((s) => never(g, new Map(ctx).set(split, new Set([s])), reads, left));
  };
  const gate = (r: Rule, b: string): boolean => {
    if (!GATED.includes(r.ref.on.split(' ')[0]) || r.moves.some((m) => m.region === b || owned.get(m.region) === b)) return false;
    const atoms = new Map<string, Set<string>>();
    atomsOf(r.guard, chart, atomMemo, atoms);
    const ctx: Ctx = new Map(r.ctx);
    if (r.t.from) {
      (atoms.get(r.ref.region) ?? atoms.set(r.ref.region, new Set()).get(r.ref.region)!).add(r.t.from.join('|'));
      ctx.set(r.ref.region, new Set(r.t.from.filter((s) => !r.ctx.has(r.ref.region) || r.ctx.get(r.ref.region)!.has(s))));
    }
    const active: [string, string][] = [];
    for (const [x, ss] of atoms) {
      const reg = regionOf.get(x);
      if (!reg) continue;
      const sig = (s: string) => [...ss].map((a) => a.split('|').includes(s) ? 1 : 0).join('');
      const ofB = x === b || owned.get(x) === b;
      const rest = new Set(ofB ? [sig(reg.initial)] : reg.states.filter((s) => !s.split('.').includes(b)).map(sig));
      for (const s of reg.states) if ((ofB ? s !== reg.initial : s.split('.').includes(b)) && !rest.has(sig(s)) && (!ctx.has(x) || ctx.get(x)!.has(s))) active.push([x, s]);
    }
    return active.every(([x, s]) => never(r.guard, new Map(ctx).set(x, new Set([s])), [...atoms.keys()]));
  };
  for (const r of rules) {
    const bs = new Set([...r.named, ...r.reads.map((x) => owned.get(x)).filter((o): o is string => o !== undefined)]);
    for (const b of bs) if (gate(r, b)) r.gated.add(b);
  }

  // carrying: a shared region moved by a rule depending on b in a way no rule free of b moves it (b's states renamed)
  const carries = new Map<string, Map<string, RuleRef>>();
  const deps = (r: Rule): Map<string, Why> => {
    const d = new Map<string, Why>();
    if (r.trigger) d.set(r.trigger, { trigger: true });
    for (const b of r.named) if (!d.has(b) && !r.gated.has(b)) d.set(b, { guard: true });
    for (const x of r.reads) {
      const o = owned.get(x);   // (another button's own region: its guard says, symmetric or not)
      if (o && (o !== x || x === r.ref.region) && !d.has(o) && !r.gated.has(o)) d.set(o, { owned: x });
      for (const [b, by] of carries.get(x) ?? []) if (!d.has(b)) d.set(b, { carries: x, by });
    }
    return d;
  };
  // a rule depending on b that may still fire with b left alone (b in its guard, a region b owns at rest, a region
  // carrying b; not b's press or release, not b's own region) makes its moves without b too
  const idleMemo = new Map<string, Map<string, 'T' | 'F' | 'X'>>();
  const rest = new Map(extra.map((b) => [b, new Map([...owned].filter(([r, o]) => o === b && r !== b).map(([r]) => [r, regionOf.get(r)!.initial]))]));
  const withoutB = (r: Rule, why: Why | undefined, b: string) => !why || (!('trigger' in why) && r.ref.region !== b &&
    idle(r.guard, b, chart, r.ctx, rest.get(b)!, memoOf(idleMemo, `${r.ctxKey} ${b}`)) !== 'F');
  for (let changed = true; changed;) {
    changed = false;
    const ds = rules.map(deps);
    rules.forEach((r, i) => {
      for (const m of r.moves) {
        if (owned.has(m.region)) continue;
        for (const b of ds[i].keys()) {
          if (carries.get(m.region)?.has(b)) continue;
          const mirrored = ['', ...coreHere].some((k) => {
            const sw = k ? swap(b, k) : same;
            const to = rename(m.to, sw);
            return rules.some((q, j) => q.moves.some((n) => n.region === m.region && n.to === to) && withoutB(q, ds[j].get(b), b));
          });
          if (!mirrored) { (carries.get(m.region) ?? carries.set(m.region, new Map()).get(m.region)!).set(b, r.ref); changed = true; }
        }
      }
    });
  }

  const pairs: PairReport[] = [];
  const pairIx = new Map<string, PairReport>();
  for (const [i, a] of extra.entries()) for (const b of extra.slice(i + 1)) {
    const p = { a, b, coveredBy: Object.keys(groups).filter((g) => groups[g].includes(a) && groups[g].includes(b)), links: [] };
    pairs.push(p);
    pairIx.set(`${a} ${b}`, p).set(`${b} ${a}`, p);
  }
  const needs = new Map<string, { buttons: string[]; rules: RuleRef[] }>();
  for (const r of rules) {
    const d = [...deps(r)];
    for (const [i, [x, wx]] of d.entries()) for (const [y, wy] of d.slice(i + 1)) {
      const p = pairIx.get(`${x} ${y}`)!;
      p.links.push(p.a === x ? { rule: r.ref, a: wx, b: wy } : { rule: r.ref, a: wy, b: wx });
    }
    const bs = d.map(([b]) => b).sort((x, y) => extra.indexOf(x) - extra.indexOf(y));
    if (bs.length > 1 && !Object.values(groups).some((g) => bs.every((b) => g.includes(b))))
      (needs.get(bs.join(' ')) ?? needs.set(bs.join(' '), { buttons: bs, rules: [] }).get(bs.join(' '))!).rules.push(r.ref);
  }

  const gIds = Object.keys(groups).filter((g) => groups[g].some((b) => extra.includes(b)));
  const groupsOut: GroupReport[] = [];
  for (const [i, g] of gIds.entries()) for (const h of gIds.slice(i + 1)) {
    const shared = groups[g].filter((b) => groups[h].includes(b));
    const only = (x: string[], b: string) => x.includes(b) && !shared.includes(b);
    const ps = pairs.filter((p) => !p.coveredBy.length && p.links.length &&
      ((only(groups[g], p.a) && only(groups[h], p.b)) || (only(groups[h], p.a) && only(groups[g], p.b))));
    groupsOut.push({ g, h, shared, independent: ps.length === 0, pairs: ps });
  }
  return {
    extra, owned: Object.fromEntries([...owned].filter(([r, b]) => r !== b)),
    carries: Object.fromEntries([...carries].map(([r, m]) => [r, Object.fromEntries(m)])), pairs, groups: groupsOut,
    needs: [...needs.values()].filter((n) => ![...needs.values()].some((m) => m !== n && n.buttons.every((b) => m.buttons.includes(b))))
      .map((n) => ({ buttons: n.buttons, rules: [...needs.values()].filter((m) => m.buttons.every((b) => n.buttons.includes(b))).flatMap((m) => m.rules) })),
  };
}
