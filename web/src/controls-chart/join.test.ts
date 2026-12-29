// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { join, unreached, type JoinPart } from './join.ts';
import { compile, step, withStates, type Region, type Transition } from './format.ts';
import { PALETTE_BUTTON } from '../controls.ts';
import { GROUPS, joinParts } from './modern/modern.ts';

// Turning K reaches B before a HOME tap reaches exactly the same configuration. B's entry rules
// (and only those rules) can see the arrival marker. The normal initial configuration has none.
function handover(on: Transition[]): JoinPart[] {
  return ['A', 'B'].map((id) => {
    const exit = { slice: 'B', entry: 'page' };
    const regions: Region[] = id === 'A' ? [{ id: 'send', owner: id, states: ['idle'], initial: 'idle', on: [
      { on: 'turn K', if: 'HOME:up', exit }, { on: 'release HOME', exit },
    ] }] : [{ id: 'arrival', owner: id, states: ['idle', 'enter', 'left', 'right'], initial: 'idle', on }];
    const quiet = id === 'A' ? 'HOME:up' : { all: ['HOME:up', '!arrival:enter'] };
    const home = id === 'A' ? 'HOME:down' : '!arrival:enter';
    return { id, slice: { id, doc: '', regions, pages: [{ state: id, cls: 'device' }], defs: {}, effects: [], exits: {},
      entries: { page: { page: id, arrival: 'enter' } }, leave: {}, quiet, home, conds: ['choice'] },
      chart: { id, doc: '', defs: {}, openDefs: [], knobs: ['K', 'EXIT'], effects: [], settings: { mode: { doc: 'left or right' } },
        conds: ['choice'], maxHeld: 3, homeExit: 'B:page', quiet, home, regions: [
          { id: 'HOME', control: 'button', states: ['up', 'down'], initial: 'up', on: [{ on: 'press HOME', to: 'down' }, { on: 'release HOME', to: 'up' }] },
          { id: 'page', states: [id], initial: id, on: [{ on: 'turn EXIT', exit: 'outside' }] }, ...regions,
        ] } };
  });
}

it('checks HOME even when a turn already handed over the same state', () => {
  const r = join(handover([]), undefined, 0);
  expect(r.problems).toContainEqual(expect.objectContaining({ kind: 'escape', msg: expect.stringContaining('HOME') }));
});

it('checks both data valuations on entry for conflicts and livelocks', () => {
  const r = join(handover([
    { on: 'always', from: ['enter'], if: '@choice', to: 'idle' },
    { on: 'always', from: ['enter'], if: '@choice', to: 'left' },
    { on: 'always', from: ['enter'], if: '!@choice', to: 'enter' },
  ]), undefined, 0);
  expect(r.problems.map((p) => p.kind)).toEqual(expect.arrayContaining(['livelock', 'determinism']));
});

it('unions reach across setting shards, including rules fired only on entry', () => {
  const parts = handover([
    { on: 'always', from: ['enter'], if: '$mode', to: 'left' },
    { on: 'always', from: ['enter'], if: '!$mode', to: 'right' },
  ]);
  const a = join(parts, undefined, 0), b = join(parts, undefined, 1);
  expect(unreached(a.items)).toContainEqual({ kind: 'unreachable state', msg: 'state arrival:right is never reached' });
  const missed = unreached([...a.items, ...b.items]);
  expect(missed.filter((p) => p.kind === 'dead rule' || /arrival:(left|right)/.test(p.msg))).toEqual([]);
});

it('returns from the menu to each source page, including step record to STEPS and sandbox to sandbox', () => {
  const parts = joinParts('tempo');
  const menu = parts.find((p) => p.id === 'S7')!;
  const target = compile(menu.chart, { askToSave: true });
  for (const [id, page, back, entry] of [
    ['S1', 'STEPS', 'S1', 'page'], ['S2', 'TRACKS', 'S2', 'page'], ['S3', 'DEVICE', 'S3', 'home'],
    ['S4', 'SONG', 'S4', 'back'], ['S5', 'STEPREC', 'S1', 'page'], ['S8', 'SANDBOX', 'S8', 'sandbox'],
  ]) {
    const k = compile(parts.find((p) => p.id === id)!.chart, { askToSave: true });
    const down = step(k, withStates(k, k.init, { page }), k.eventIx.get('press GLO')!);
    const { exit } = step(k, down.next, k.eventIx.get('release GLO')!);
    if (!exit || typeof exit === 'string' || exit.slice !== menu.id) throw new Error(`GLO did not open the menu from ${page}`);
    const start = withStates(target, target.init, menu.slice.entries[exit.entry]);
    const home = step(target, start, target.eventIx.get('press HOME')!);
    expect(step(target, home.next, target.eventIx.get('release HOME')!).exit, page).toEqual({ slice: back, entry });
    const learn = withStates(target, start, { mpg: 'LEARN' });
    expect(step(target, learn, target.eventIx.get('turn K3')!).exit, page).toEqual({ slice: back, entry: 'learn' });
  }
});

it('a second palette tap over a running page cancels the wait instead of starting a new one', () => {
  const k = compile(joinParts('tempo').find((p) => p.id === 'S1')!.chart, { askToSave: true });
  let c = withStates(k, k.init, { transport: 'running' });
  for (const effect of ['pal_wait', 'pal_cancel']) {
    for (const e of [`press ${PALETTE_BUTTON}`, 'down B1', `release ${PALETTE_BUTTON}`, 'up B1']) {
      const r = step(k, c, k.eventIx.get(e)!);
      expect(r.exit).toBeNull();
      if (e === 'up B1') expect(r.effects.map((i) => k.effects[i].id)).toContain(effect);
      c = r.next;
    }
  }
});

it('keeps every group and its distinct knobs on the joined pages, including ARP during learn and EDIT history', () => {
  for (const group of Object.keys(GROUPS)) for (const { chart, id } of joinParts(group)) {
    const k = compile(chart, { askToSave: true });
    expect(k.errors, chart.id).toEqual([]);
    if (id === 'S3' && GROUPS[group].includes('ARP')) {
      const held = step(k, withStates(k, k.init, { learn: 'knob' }), k.eventIx.get('press ARP')!);
      const turn = step(k, held.next, k.eventIx.get('turn K2')!);
      expect(turn.effects.map((f) => k.effects[f].id), chart.id).toEqual(['knobs.perf_knobs']);
    }
    if (group === 'history' && id === 'S5') {
      const held = step(k, k.init, k.eventIx.get('press EDIT')!);
      const undo = step(k, held.next, k.eventIx.get('press OCT-')!);
      expect(undo.exit).toEqual({ slice: 'S1', entry: 'page' });
    }
  }
});
