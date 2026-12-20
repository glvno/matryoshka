// SPDX-License-Identifier: GPL-3.0-only
// MODERN's chart, composed: the machine (common.ts), the binding rows translated (bindings.ts), and the slices a chart
// has (slices/*.ts). The slice contract:
// - a slice owns pages (states of the machine's `page` region) and its own regions; a region's rules may read the
//   machine's regions and the rows' work (#fires, #marks, #taken, #reaches) but no other slice's regions;
// - it answers, by defs, the conditions its state decides (`cond.<BI name>`), the facts the machine asks of the page
//   (`hasLayer:<button>`, `slice.keys@<event>`: the page took a key, `sem.*`); defs of one name from several slices are
//   or'ed (each says when it holds on its own pages); a def no slice gives is false;
// - every fire that leaves one of its pages is an exit { slice, entry } (or a name, for data the chart does not
//   model: 'pattern', 'new patch'); into a slice the chart has, the exit is an entry: the page region and that slice's
//   regions set as its `entries[entry]` says, the leaving slice's as its `leave` says; into one it has not, the chart
//   ends there and the checker counts it as leaving (the slice it enters answers for what follows).
import { BIND_CONDITIONS, type Page } from '../../controls-layout.ts';
import { and, FALSE, isFalse, or, settle, translate, TRUE, type Way } from '../bindings.ts';
import type { Chart, Effect, Exit, Guard, Region } from '../format.ts';
import { MODERN } from '../modern-bindings.ts';
import { machine, type Alphabet } from './common.ts';

export interface Slice {
  id: string;
  doc: string;
  pages: { state: string; cls: Page; menu?: string }[];   // its pages: the page region's states, each of a binding page class
                                                 // (menu: S7's entry GLO tapped opens there, the way back it remembers;
                                                 // default 'menu', a device page). A slice with no pages is an overlay
                                                 // over every page (S8's palette key, join.ts)
  regions: Region[];
  defs: Record<string, Guard>;
  effects: Effect[];
  exits: Record<string, Exit | { if: Guard; exit: Exit }[]>;   // '<table>.<fire>' -> where it leaves one of its pages for
                                                 // (or, by what holds then, several)
  entries: Record<string, Record<string, string>>;   // how it is entered: region -> state (the page among them)
  leave: Record<string, string>;                 // its regions once its pages are left
  quiet: Guard;                                  // its part of rest
  conds: string[];                               // the data conditions ('@name') it reads
  home?: Guard;                                  // where HOME taps lead, if it has it (S3's home page)
  starts?: Record<string, string>[];             // more states it starts in, entered by a slice not written yet (region -> state)
  learn?: boolean;                               // learn mode can be on here (the machine's `learn` region)
  homeVia?: string[];                            // exits HOME taps leave it by for a slice whose HOME goes on home (S5: STEPS)
}

export interface Composition {
  id: string;
  doc: string;
  alphabet: Alphabet;
  slices: Slice[];
  maxHeld: number;
  homeExit: string;                              // HOME's way out (exitName) while no slice has the device pages
  partial?: boolean;                             // one slice of several: Chart.partial
  learn?: boolean;                               // the machine's learn region though no slice enters learn mode (join.ts:
                                                 // learn mode outlives the page, another slice may hand it over)
}

export const OPEN_DEFS = ['fires:', 'marks:', 'reaches:', 'sem.', 'cond.', 'hasLayer:', 'slice.'];

export function compose(c: Composition): Chart {
  const m = machine(c.alphabet, c.learn || c.slices.some((s) => s.learn));
  const bySlice = new Map(c.slices.map((s) => [s.id, s]));
  const pageOf = (s: Slice): Guard => `page:${s.pages.map((p) => p.state).join('|')}`;
  const page: Partial<Record<Page, Guard>> = {};
  for (const s of c.slices) for (const p of s.pages) page[p.cls] = page[p.cls] === undefined ? `page:${p.state}` : or(page[p.cls]!, `page:${p.state}`);
  // the conditions: the machine's, else a slice's def, else false
  const sliceDefs: Record<string, Guard> = {};
  for (const s of c.slices) for (const [n, g] of Object.entries(s.defs)) sliceDefs[n] = n in sliceDefs ? or(sliceDefs[n], g) : g;
  // (a def that holds on every page the chart has: true)
  const allPages = c.slices.flatMap((s) => s.pages.map((p) => p.state));
  for (const [n, g] of Object.entries(sliceDefs)) {
    const on = new Set<string>();
    for (const x of typeof g === 'string' ? [g] : 'any' in g ? g.any : []) if (typeof x === 'string' && x.startsWith('page:')) for (const p of x.slice(5).split('|')) on.add(p);
    if (allPages.every((p) => on.has(p))) sliceDefs[n] = TRUE;
  }
  const cond: Record<string, Guard> = {};
  for (const n of BIND_CONDITIONS) cond[n] = m.conds[n] ?? (`cond.${n}` in sliceDefs ? `#cond.${n}` : FALSE);
  // the exits: into a slice the chart has, its entry
  const exits: Record<string, Way[]> = {};
  // (into a mode with no page of its own, S6's take: an entry that names no page sets only its regions; one with none
  // leaves the mode's own rules to act, the page staying)
  const way = (from: Slice, x: Exit): Omit<Way, 'if'> => {
    if (typeof x === 'string' || !bySlice.has(x.slice)) return { exit: x };
    const to = bySlice.get(x.slice)!, entry = to.entries[x.entry];
    // (a mode's entry onto a page the chart has not got leaves: S6's `steps` from step record without STEPS)
    if (entry && 'page' in entry && !allPages.includes(entry.page)) return { exit: x };
    // (an overlay alone stands for its slice's region over other pages: an entry to the slice's pages leaves)
    if (!entry && !to.pages.length) return { exit: x };
    if (!entry) throw new Error(`controls-chart: ${from.id}: ${x.slice} has no entry ${x.entry}`);
    // (an entry with no page is an overlay over the page it is entered from: S8's palette key, S6's take. The page and its
    // slice stay; an empty one leaves the slice's own rules to act)
    if (!('page' in entry)) return Object.keys(entry).length ? { set: entry } : {};
    return { set: { ...from.leave, ...entry } };
  };
  // a region's own rule that leaves for a slice the chart has: its entry, once for each page it can leave from
  const resolve = (r: Region): Region => ({ ...r, on: r.on.flatMap((t) => {
    if (!t.exit || typeof t.exit === 'string' || !bySlice.has(t.exit.slice)) return [t];
    // (a slice with no page of its own, S6, leaves from whichever page shows: each such slice's leave)
    const own = bySlice.get(r.owner ?? '');
    return (own?.pages.length ? [own] : c.slices.filter((s) => s.pages.length)).map((s) => {
      const w = way(s, t.exit as Exit);
      const { exit: _x, ...rest } = t;
      return { ...rest, if: own?.pages.length ? t.if : and(t.if ?? TRUE, pageOf(s)), ...(w.exit ? { exit: w.exit } : {}), ...(w.set ? { set: { ...t.set, ...w.set } } : {}) };
    });
  }) });
  for (const s of c.slices) for (const [f, x] of Object.entries(s.exits))
    for (const w of Array.isArray(x) ? x : [{ if: TRUE, exit: x }]) (exits[f] ??= []).push({ if: and(pageOf(s), w.if), ...way(s, w.exit) });
  for (const [f, ws] of Object.entries(exits)) for (const s of c.slices) if (!(f in s.exits) && s.pages.length) ws.push({ if: pageOf(s) });   // (stays)
  // GLO tapped opens the menu (the machine's exit to S7's `menu`): S7's entry of the page it is tapped on, which
  // remembers the way back (a slice's `menu`), as an entry when the chart has S7
  const menuOpen = (r: Region): Region => ({ ...r, on: r.on.flatMap((t) => typeof t.exit !== 'object' || t.exit.slice !== 'S7' ? [t]
    : c.slices.flatMap((s) => s.pages.map((p) => {
      const w = way(s, { slice: 'S7', entry: p.menu ?? 'menu' });
      return { ...t, if: and(t.if ?? TRUE, `page:${p.state}`), exit: w.exit, set: w.set, group: t.group ?? `${r.id}.menu` };
    }))) });
  const tr = translate(MODERN, m.context(page, cond, exits));
  const defs: Record<string, Guard> = { ...tr.defs };
  for (const src of [m.defs, sliceDefs]) for (const [n, g] of Object.entries(src)) defs[n] = n in defs ? or(defs[n], g) : g;
  // a rule that needs a fact no one gives never fires: settled away here, so the checker's dead rules are real ones
  const prune = (r: Region): Region => ({ ...r, on: r.on.flatMap((t) => {
    if (t.if === undefined) return [t];
    const g = settle(t.if, (n) => defs[n]);
    return isFalse(g) ? [] : [{ ...t, if: g }];
  }) });
  const PAGE: Region = { id: 'page', owner: 'machine', states: c.slices.flatMap((s) => s.pages.map((p) => p.state)), initial: c.slices[0].pages[0].state, on: [] };
  const effects = new Map<string, Effect>();
  for (const f of [...tr.effects, ...m.effects, ...c.slices.flatMap((s) => s.effects)]) if (!effects.has(f.id)) effects.set(f.id, f);
  return {
    id: c.id,
    doc: c.doc,
    regions: [...m.regions.map(menuOpen), PAGE, ...c.slices.flatMap((s) => s.regions), tr.region].map(resolve).map(prune),
    knobs: c.alphabet.knobs,
    effects: [...effects.values()],
    defs,
    openDefs: OPEN_DEFS,
    conds: ['edited', ...new Set(c.slices.flatMap((s) => s.conds))],
    settings: { askToSave: { doc: 'GLO > ... ASK TO SAVE (Q12, not built yet): SAVE CHANGES? before a patch change', bypasses: 'save-changes' } },
    maxHeld: c.maxHeld,
    quiet: and(m.quiet, ...c.slices.map((s) => s.quiet)),
    home: or(...c.slices.map((s) => s.home ?? FALSE)),
    // (a HOME tap's way into a slice the chart has is an entry, no exit)
    // (an overlay alone has none of its slice's pages: an exit there stays an exit)
    homeExit: [c.homeExit, ...c.slices.flatMap((s) => s.homeVia ?? [])].filter((x) => !bySlice.get(x.split(':')[0])?.pages.length),
    partial: c.partial,
    // (the boot's quick start, D-247: over whatever page the FM-1 starts on; and the slices' other starts)
    initial: [{ help: 'quick' }, ...c.slices.flatMap((s) => s.starts ?? [])],
  };
}
