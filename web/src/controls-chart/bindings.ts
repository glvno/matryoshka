// SPDX-License-Identifier: GPL-3.0-only
// The binding rows as chart rules (D-1964): panel.c's walk of a table (bind_edges, bind_knobs, bind_keys; bind_next,
// bind_match) written out, for each event, as one guard per row: the row fires when its trigger is still there (not eaten
// by a row before it, the walk not stopped), its held button is held, the page is one of its pages, its button is fresh
// (`unless`), its condition holds, and (`else`) the row before it did not fire. Each row that can fire becomes a rule of a
// `multi` region (any number fire on one event) whose effect is the row's: '<table>.<fire>', panel.c's BF_<TABLE>_<FIRE>.
// The rest of the chart reads what the rows did through named guards (`defs`), one per event e:
//   #fires:<table>.<fire>@<e>   a row with that effect fired
//   #marks:<BUTTON>@<e>         a row (held / trig, or its effect: FireSem.marks) used the button: its release then does
//                               nothing of its own
//   #reaches:<table>.<fire>@<e> the walk reached that row with e's control still there (an every-pass row: ring, clear_cancel)
//   #taken@<e>                  a key row stopped the key (panel_key returns: no step, no note)
// What a row's effect does beyond that (a step taken in hand, a page left, a ring started) is a rule of the region it
// changes, guarded by #fires (common.ts, slices/*.ts).
import { BUTTON_ID, ENCODER_ID, type Button } from '../controls.ts';
import type { Binding, Layout, Page, Table } from '../controls-layout.ts';
import type { Exit, Guard, Region, Transition } from './format.ts';

export const TRUE: Guard = { all: [] };
export const FALSE: Guard = { any: [] };
export const isTrue = (g: Guard) => typeof g === 'object' && 'all' in g && g.all.length === 0;
export const isFalse = (g: Guard) => typeof g === 'object' && 'any' in g && g.any.length === 0;
export function and(...gs: Guard[]): Guard {
  const xs = gs.filter((g) => !isTrue(g));
  if (xs.some(isFalse)) return FALSE;
  return xs.length === 0 ? TRUE : xs.length === 1 ? xs[0] : { all: xs };
}
export function or(...gs: Guard[]): Guard {
  const xs = gs.filter((g) => !isFalse(g));
  if (xs.some(isTrue)) return TRUE;
  return xs.length === 0 ? FALSE : xs.length === 1 ? xs[0] : { any: xs };
}
export function not(g: Guard): Guard {
  if (isTrue(g)) return FALSE;
  if (isFalse(g)) return TRUE;
  if (typeof g === 'string') return g.startsWith('!') ? g.slice(1) : `!${g}`;
  return 'not' in g ? g.not : { not: g };
}

/** g with every named guard that is a constant read as one (an open def no one gives: false), folded */
export function settle(g: Guard, def: (name: string) => Guard | undefined): Guard {
  if (typeof g === 'string') {
    const neg = g.startsWith('!'), a = neg ? g.slice(1) : g;
    if (!a.startsWith('#')) return g;
    const d = def(a.slice(1));
    const v = d === undefined || isFalse(d) ? FALSE : isTrue(d) ? TRUE : undefined;
    return v === undefined ? g : neg ? not(v) : v;
  }
  if ('all' in g) return and(...g.all.map((x) => settle(x, def)));
  if ('any' in g) return or(...g.any.map((x) => settle(x, def)));
  return not(settle(g.not, def));
}

/** what an effect does that the row alone does not say */
export interface FireSem {
  kind?: 'job' | 'side';       // side: bookkeeping (fresh), an eater (none); default job
  machine?: boolean;           // an every-pass row whose work the chart's regions model (ring, clear_cancel, page_hold ..)
  acts?: Guard;                // the effect does something only when this holds (else it is called and does nothing)
  eats?: Guard;                // the effect takes its trigger itself when this holds (BF_EDGES_ROW_OFFSET: rel &= ~OCT)
  marks?: Record<string, Guard>;   // buttons it marks used (bind_mark inside the effect), when the guard holds
  knobs?: string[];            // an every-pass knob row: the knobs whose turn it acts on (else it does nothing)
  takes?: Guard;               // a key row without `stop` that still takes the key when this holds (returns 1)
}

/** where the translation happens: which pages the chart has, what each condition is there, the controls, and how an
 *  event reaches each table */
export interface Context {
  page: Partial<Record<Page, Guard>>;            // the guard that the FM-1 is on a page of this class (missing: never)
  cond: Record<string, Guard>;                   // every BIND_CONDITIONS name: its guard here
  buttons: string[];
  keys: { id: string; keyClass: 'white' | 'black' }[];
  knobs: string[];
  held: (b: string) => Guard;                    // panel_held has it (a lock counts)
  fresh: (b: string) => Guard;                   // `unless`: not used yet
  runs: (t: Table, e: string) => Guard;          // the table is walked for this event (no card ..)
  there: (t: Table, e: string) => Guard;         // .. with the event's control still in its trigger (a lock masks ..)
  fires: Record<string, FireSem>;                // by '<table>.<fire>'
  exits: Record<string, Way[]>;                  // where a fire goes, by page (`if`), on every page the chart has
}

/** where a fire goes from a page: nowhere (stays), out to a slice the chart has not (exit), or into one it has (set: the
 *  slice's entry) */
export interface Way { if: Guard; exit?: Exit; set?: Record<string, string> }

export interface Translation { region: Region; defs: Record<string, Guard>; effects: { id: string; kind: 'job' | 'side' }[] }

const KNOB_IX: Record<string, number> = { SELECT: ENCODER_ID.SELECT, ALGO: ENCODER_ID.ALGO, K1: 2, K2: 3, K3: 4, K4: 5, PRESET: ENCODER_ID.PRESET };

/** a row's trigger against one event: undefined when the row is no trigger row of that kind of event */
function triggered(t: Table, b: Binding, verb: string, control: string, keyClass?: string): boolean | 'pass' {
  if (b.on === 'pass') return 'pass';
  const [v, ...what] = b.on.split(' ');
  if (v !== verb) return false;
  for (const w of what) {
    if (t === 'edges') {
      if (w === '*' || (w === 'OCT' && (control === 'OCT-' || control === 'OCT+')) || w === control) return true;
    } else if (t === 'knobs') {
      if ((w === 'K1-K4' && /^K[1-4]$/.test(control)) || w === control) return true;
    } else if (w === 'any' || w === keyClass) return true;
  }
  return false;
}

export function translate(layout: Layout, ctx: Context): Translation {
  const defs: Record<string, Guard> = {};
  const rules: Transition[] = [];
  const effects = new Map<string, 'job' | 'side'>();
  const firesAt = new Map<string, Guard[]>();
  const marksAt = new Map<string, Guard[]>();
  const push = (m: Map<string, Guard[]>, k: string, g: Guard) => { if (!isFalse(g)) (m.get(k) ?? m.set(k, []).get(k)!).push(g); };
  const events: { t: Table; e: string; verb: string; control: string; keyClass?: string }[] = [
    ...ctx.buttons.flatMap((b) => ['press', 'release'].map((verb) => ({ t: 'edges' as Table, e: `${verb} ${b}`, verb, control: b }))),
    ...ctx.knobs.map((k) => ({ t: 'knobs' as Table, e: `turn ${k}`, verb: 'turn', control: k })),
    ...ctx.keys.flatMap((k) => ['down', 'up'].map((verb) => ({ t: 'keys' as Table, e: `${verb} ${k.id}`, verb, control: k.id, keyClass: k.keyClass }))),
  ];
  for (const { t, e, verb, control, keyClass } of events) {
    const rows = layout[t];
    const runs = ctx.runs(t, e);
    let there = and(runs, ctx.there(t, e));   // the event's control still in the walk's trigger bits
    let going: Guard = runs;                    // the walk not stopped
    let chain: Guard = FALSE;                   // bind_next's *chain: the row before fired (or was skipped by else)
    let taken: Guard = FALSE;
    rows.forEach((b, i) => {
      const key = `${t}.${b.fire}`;
      const sem = ctx.fires[key] ?? {};
      const uses = new Set((b.uses ?? '').split(' ').filter(Boolean));
      const trig = triggered(t, b, verb, control, keyClass);
      if (trig === false) { chain = uses.has('else') ? chain : FALSE; return; }   // (no match: *chain = 0, else rows keep it)
      if (trig === 'pass') defs[`reaches:${key}@${e}`] = or(defs[`reaches:${key}@${e}`] ?? FALSE, and(going, there));
      const cond = b.if === undefined ? TRUE : b.if.startsWith('!') ? not(ctx.cond[b.if.slice(1)] ?? missing(b.if)) : ctx.cond[b.if] ?? missing(b.if);
      const pages = !b.pages || (Object.keys(ctx.page) as Page[]).every((p) => b.pages!.includes(p)) ? TRUE   // (every page the chart has)
        : or(...b.pages.map((p) => ctx.page[p] ?? FALSE));
      const match = and(going, trig === 'pass' ? TRUE : there, b.held ? ctx.held(b.held) : TRUE, pages,
        uses.has('unless') ? ctx.fresh(control) : TRUE, cond);
      const skipped = uses.has('else') ? chain : FALSE;
      const fired = and(match, not(skipped));
      const name = `F:${t}.${i}@${e}`;
      if (!isFalse(fired)) defs[name] = fired;
      const F: Guard = isFalse(fired) ? FALSE : `#${name}`;
      chain = or(skipped, match === FALSE ? FALSE : F);
      if (isFalse(fired)) return;
      // what it does: a rule of the bindings' region, unless its work is the chart's regions' (an every-pass row)
      const acts = and(trig === 'pass' && t === 'knobs' ? (sem.knobs?.includes(control) ? and(F, there) : FALSE) : trig === 'pass' && sem.machine ? FALSE : F,
        sem.acts ?? TRUE);
      if (!isFalse(acts)) {
        effects.set(key, sem.kind ?? (b.fire === 'fresh' || b.fire === 'none' ? 'side' : 'job'));
        // (a rule per way it leaves: the slices' exits, each where it holds; else it stays)
        const ways = ctx.exits[key] ?? [];
        for (const w of ways) rules.push({ on: e, if: and(acts, w.if), do: [key], group: name, ...(w.exit ? { exit: w.exit } : {}), ...(w.set ? { set: w.set } : {}) });
        if (!ways.length) rules.push({ on: e, if: acts, do: [key] });
      }
      push(firesAt, `${key}@${e}`, acts);
      if (uses.has('held') && b.held) push(marksAt, `${b.held === 'OCT' ? control : b.held}@${e}`, F);
      if (uses.has('trig') && trig === true) push(marksAt, `${control}@${e}`, F);
      for (const [btn, g] of Object.entries(sem.marks ?? {})) push(marksAt, `${btn}@${e}`, and(acts, g));
      // what it leaves for the rows after it
      if (uses.has('eat') && trig === true) there = and(there, not(F));
      else if (sem.eats && trig === true) there = and(there, not(and(F, sem.eats)));
      if (uses.has('stop')) {
        // (a row that fires wherever the walk reaches it ends the walk: nothing after it runs)
        going = JSON.stringify(fired) === JSON.stringify(going) ? FALSE : and(going, not(F));
        if (t === 'keys') taken = or(taken, F);
      }
      if (sem.takes) taken = or(taken, and(F, sem.takes));
    });
    defs[`taken@${e}`] = taken;
  }
  for (const [k, gs] of firesAt) defs[`fires:${k}`] = or(...gs);
  for (const [k, gs] of marksAt) defs[`marks:${k}`] = or(...gs);
  return {
    region: { id: 'bindings', owner: 'bindings', states: ['-'], initial: '-', multi: true, on: rules },
    defs,
    effects: [...effects].map(([id, kind]) => ({ id, kind })),
  };
}
function missing(c: string): Guard { throw new Error(`controls-chart: no condition ${c} in the context`); }

/** the matrix id of a button the chart names (for the harness) */
export const buttonId = (b: string): number => BUTTON_ID[b as Button];
export const knobIx = (k: string): number => KNOB_IX[k];
