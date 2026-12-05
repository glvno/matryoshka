// SPDX-License-Identifier: GPL-3.0-only
// The saved palettes' stored Update palette results (palette-plans.ts, D-1514): what keys them, what makes them stale,
// the queue's order, and the worker's job giving the page's plan.
import { readFileSync } from 'node:fs';
import { beforeEach, describe, expect, it } from 'vitest';
import { DEFS } from './modules';
import { validatePatch } from './patch';
import { memoryPlans, PalettePlans, planJob, snapshotStorage, type PlanJob, type PlanRunner, type StoredPlan } from './palette-plans';
import { planSavedUpdate } from './palette-update';
import { readPaletteFile, type SavedPalette } from './saved-palettes';

const mem = new Map<string, string>();
const storage = { getItem: (k: string) => mem.get(k) ?? null, setItem: (k: string, v: string) => void mem.set(k, v), removeItem: (k: string) => void mem.delete(k) };
beforeEach(() => {
  mem.clear();
  (globalThis as { localStorage?: unknown }).localStorage = storage;
});

/** a Library › Palettes file of test-fixtures as a saved palette */
const fixture = (stem: string, id = stem, changed = 1): SavedPalette => {
  const f = readPaletteFile(JSON.parse(readFileSync(new URL(`./test-fixtures/${stem}.palette.json`, import.meta.url), 'utf8')), (p) => validatePatch(p, DEFS));
  return { id, name: f.name || stem, sounds: f.sounds, made: 0, changed };
};
/** a palette of no sounds (its plan is nothing to do: fast) */
const empty = (id: string, changed = 1): SavedPalette => ({ id, name: id, sounds: Array(8).fill(null), made: 0, changed });

/** a runner that answers when told, with the jobs it got */
function heldRunner() {
  const jobs: { job: PlanJob; answer: () => void }[] = [];
  const run: PlanRunner = (job) => new Promise((resolve) => jobs.push({ job, answer: () => resolve(planJob(job)) }));
  return { run, jobs };
}
/** the queue's promise hops run out (no timer: a job's answer, its storing and the next job are microtasks) */
const settle = async () => { for (let i = 0; i < 20; i++) await Promise.resolve(); };

function plansOf(palettes: SavedPalette[], o: { seed?: StoredPlan[]; run?: PlanRunner; build?: string } = {}) {
  const byId = new Map(palettes.map((p) => [p.id, p]));
  let runs = 0;
  const run: PlanRunner = o.run ?? (async (job) => { runs++; return planJob(job); });
  const backend = memoryPlans(o.seed);
  const plans = new PalettePlans({ backend, run, palette: (id) => byId.get(id), onChange: () => undefined, build: o.build ?? 'b1' });
  return { plans, byId, backend, runs: () => runs };
}

describe('saved palettes\' stored Update palette results', () => {
  it('a stored result holds while the palette, the build and the instrument versions are the same; presets do not count', async () => {
    const p = empty('p1');
    const fresh: StoredPlan = { id: 'p1', changed: 1, build: 'b1', instruments: '811c9dc5', older: 2, changes: 3 };
    const { plans, runs } = plansOf([p], { seed: [fresh] });
    await plans.ready;
    plans.sync([p]);
    await settle();
    expect(runs()).toBe(0);
    expect(plans.marker(p)).toEqual({ older: 2, changes: 3, stale: false, checking: false });
    mem.set('matryoshka.presets', '[{"structure":"1","name":"x","values":[]}]');
    expect(plans.marker(p)?.stale).toBe(false);
    mem.set('matryoshka.instruments', '{"x":1}');
    expect(plans.marker(p)?.stale).toBe(true);
    mem.delete('matryoshka.instruments');
    expect(plans.marker({ ...p, changed: 2 })?.stale).toBe(true);
    const other = plansOf([p], { seed: [fresh], build: 'b2' });
    await other.plans.ready;
    expect(other.plans.marker(p)?.stale).toBe(true);
  });

  it('a stale result shows until it is worked out again; the new one is stored; none at all shows nothing', async () => {
    const p = fixture('palette-4-1.29.0', 'p1', 5);
    const stale: StoredPlan = { id: 'p1', changed: 4, build: 'b1', instruments: '811c9dc5', older: 7, changes: 7 };
    const { plans, backend, runs } = plansOf([p, empty('p2')], { seed: [stale] });
    await plans.ready;
    expect(plans.marker(empty('p2'))).toBeNull();
    expect(plans.marker(p)).toMatchObject({ older: 7, changes: 7, stale: true });
    plans.sync([p, empty('p2')]);
    while (plans.progress()) await settle();
    const want = planSavedUpdate(p.sounds);
    expect(runs()).toBe(2);
    expect(plans.marker(p)).toEqual({ older: want.older, changes: want.changes, stale: false, checking: false });
    expect((await backend.load()).find((s) => s.id === 'p1')).toMatchObject({ changed: 5, build: 'b1', older: want.older, changes: want.changes });
  });

  it('drops the results of palettes no longer kept', async () => {
    const seed: StoredPlan[] = ['a', 'b'].map((id) => ({ id, changed: 1, build: 'b1', instruments: '811c9dc5', older: 0, changes: 0 }));
    const { plans, backend } = plansOf([empty('a')], { seed });
    await plans.ready;
    plans.sync([empty('a')]);
    await settle();
    expect((await backend.load()).map((s) => s.id)).toEqual(['a']);
  });

  it('a palette changed while it is worked out is worked out again, and only the result for it as it is now is kept', async () => {
    const held = heldRunner();
    const { plans, byId } = plansOf([empty('a')], { run: held.run });
    await plans.ready;
    plans.sync([byId.get('a')!]);
    byId.set('a', empty('a', 2));
    plans.sync([byId.get('a')!]);   // (as every change of the store does: 'a' is being worked out, not queued twice)
    held.jobs[0].answer();
    await settle();
    expect(plans.marker(byId.get('a')!)).toBeNull();
    expect(held.jobs).toHaveLength(2);
    held.jobs[1].answer();
    await settle();
    expect(plans.marker(byId.get('a')!)).toMatchObject({ stale: false });
    expect(plans.progress()).toBeNull();
  });

  it('works one palette at a time; one opened goes next, "checking" until its result lands; progress counts them', async () => {
    const held = heldRunner();
    const list = ['a', 'b', 'c', 'd'].map((id) => empty(id));
    const { plans } = plansOf(list, { run: held.run });
    await plans.ready;
    plans.sync(list);
    expect(held.jobs.length).toBe(1);
    expect(plans.progress()).toEqual({ n: 1, of: 4 });
    plans.front('d');
    expect(plans.marker(list[3])).toMatchObject({ checking: true });
    held.jobs[0].answer();
    await settle();
    expect(held.jobs.length).toBe(2);
    expect(plans.progress()).toEqual({ n: 2, of: 4 });
    held.jobs[1].answer();
    await settle();
    expect(plans.marker(list[3])).toMatchObject({ stale: false, checking: false });
    held.jobs[2].answer();
    await settle();
    held.jobs[3].answer();
    await settle();
    expect(plans.progress()).toBeNull();
    // (a first, then d, opened; b and c after)
    expect(held.jobs.map((j) => list.findIndex((p) => p.sounds === j.job.sounds))).toEqual([0, 3, 1, 2]);
  });

  it('Update palette\'s whole plan goes first and is worked out fresh, even over a fresh result', async () => {
    const p = fixture('palette-harm-c-1.30.1', 'p1');
    const held = heldRunner();
    const { plans } = plansOf([empty('a'), p], { run: held.run });
    await plans.ready;
    plans.sync([empty('a')]);
    const plan = plans.full('p1');
    expect(plans.marker(p)).toMatchObject({ checking: true });
    held.jobs[0].answer();
    await settle();
    expect(held.jobs[1].job.full).toBe(true);
    held.jobs[1].answer();
    expect(await plan).toEqual(planSavedUpdate(p.sounds));
    await settle();
    expect(plans.marker(p)).toMatchObject({ stale: false, checking: false });
  });

  it('the worker\'s job, with only its localStorage snapshot, gives the page\'s plan for the fixture palettes', () => {
    mem.set('matryoshka.instruments', '{}');
    for (const stem of ['palette-4-1.26.6', 'palette-4-1.29.0', 'palette-fx-1.29.0', 'palette-harm-a-1.30.1', 'palette-harm-c-1.30.1']) {
      const p = fixture(stem);
      const page = planSavedUpdate(p.sounds);
      const snapshot = { 'matryoshka.presets': mem.get('matryoshka.presets') ?? null, 'matryoshka.instruments': mem.get('matryoshka.instruments') ?? null };
      (globalThis as { localStorage?: unknown }).localStorage = snapshotStorage(snapshot);
      const worker = planJob(structuredClone({ sounds: p.sounds, storage: snapshot, full: true }));
      (globalThis as { localStorage?: unknown }).localStorage = storage;
      expect(worker).toEqual({ older: page.older, changes: page.changes, plan: page });
    }
  });
});
