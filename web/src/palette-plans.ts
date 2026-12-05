// SPDX-License-Identifier: GPL-3.0-only
// Update palette's markers on the saved palettes (owner 2026-12-05, D-1514): "N entries use older versions" on a row of
// Library › Palettes, on a palette's page and on the Library's dock square comes from a result stored in this browser,
// apart from the palettes (IndexedDB matryoshka-palette-plans: wipeable, never in a palette's record nor its file). A
// result holds while the palette's id and `changed`, the editor build and the user's instrument versions
// (matryoshka.instruments) are those it was worked out for; a stale one shows dimmed until it is worked out again. Working
// out (palette-update.ts planSavedUpdate: tens of ms a sound) runs in a Web Worker (palette-plan-worker.ts), started only
// when a palette needs it, one palette after another; a palette opened or Update palette'd goes first. Update palette's
// click works out a fresh whole plan there too, with this browser's presets as they are then.

import { version } from '../package.json';
import { planSavedUpdate, type SavedUpdatePlan } from './palette-update';
import type { PaletteSound, SavedPalette } from './saved-palettes';
import { fnv } from './structure';
import { BUILD } from './version';

/** the localStorage keys the plan reads (device-presets.ts, instrument.ts): the worker gets a snapshot of them */
export const PLAN_STORES = ['matryoshka.presets', 'matryoshka.instruments'] as const;
/** the key the instrument versions are kept under (instrument.ts) */
const INSTRUMENTS = 'matryoshka.instruments';

/** what a stored result was worked out for */
export interface PlanKey { changed: number; build: string; instruments: string }
/** a stored result: Update palette's counts for palette `id` (palette-update.ts SavedUpdatePlan's), and its key */
export interface StoredPlan extends PlanKey { id: string; older: number; changes: number }
/** a palette's marker: its stored counts (none: never worked out), `stale` when the palette, the build or the
 *  instrument versions changed since, `checking` while it is worked out first (opened, or Update palette waiting) */
export interface PlanMarker { older: number; changes: number; stale: boolean; checking: boolean }

/** one palette's work, as the worker gets it: its sounds and the snapshot of PLAN_STORES; `full`: the whole plan back */
export interface PlanJob { sounds: (PaletteSound | null)[]; storage: Record<string, string | null>; full: boolean }
/** the worker's answer: the counts, and with `full` the whole plan */
export interface PlanAnswer { older: number; changes: number; plan?: SavedUpdatePlan; error?: string }

/** the work itself, in the worker (localStorage there is the job's snapshot, installed by the worker first) */
export function planJob(job: PlanJob): PlanAnswer {
  const plan = planSavedUpdate(job.sounds);
  return { older: plan.older, changes: plan.changes, ...(job.full ? { plan } : {}) };
}

/** a read-only localStorage holding `storage` (the worker has none): what the plan reads, and nothing written */
export function snapshotStorage(storage: Record<string, string | null>): Storage {
  const keys = Object.keys(storage).filter((k) => storage[k] !== null);
  return {
    get length() { return keys.length; },
    key: (i: number) => keys[i] ?? null,
    getItem: (k: string) => storage[k] ?? null,
    setItem: () => undefined,
    removeItem: () => undefined,
    clear: () => undefined,
  };
}

/** this build, as a stored result names it: the version and the commit */
export const PLAN_BUILD = `${version}+${BUILD}`;

/** where the results are kept: IndexedDB, or memory (tests, and when IndexedDB is missing or blocked) */
export interface PlanBackend {
  load(): Promise<StoredPlan[]>;
  put(p: StoredPlan): Promise<void>;
  delete(id: string): Promise<void>;
}

/** the results in memory only */
export function memoryPlans(seed: StoredPlan[] = []): PlanBackend {
  const kept = new Map(seed.map((p) => [p.id, { ...p }]));
  return {
    load: async () => [...kept.values()].map((p) => ({ ...p })),
    put: async (p) => void kept.set(p.id, { ...p }),
    delete: async (id) => void kept.delete(id),
  };
}

/** the results in IndexedDB (database matryoshka-palette-plans, store plans, keyed by the palette's id); null when the
 *  browser has none. A database that does not open keeps them in memory */
export function idbPlans(factory: IDBFactory | undefined = globalThis.indexedDB): PlanBackend | null {
  if (!factory) return null;
  const memory = memoryPlans();
  const db = new Promise<IDBDatabase | null>((resolve) => {
    try {
      const req = factory.open('matryoshka-palette-plans', 1);
      req.onupgradeneeded = () => {
        if (!req.result.objectStoreNames.contains('plans')) req.result.createObjectStore('plans', { keyPath: 'id' });
      };
      req.onsuccess = () => resolve(req.result);
      req.onerror = () => resolve(null);
      req.onblocked = () => resolve(null);
    } catch {
      resolve(null);
    }
  });
  const write = (d: IDBDatabase, op: (s: IDBObjectStore) => void): Promise<void> => new Promise((resolve, reject) => {
    const tx = d.transaction('plans', 'readwrite');
    op(tx.objectStore('plans'));
    tx.oncomplete = () => resolve();
    tx.onerror = tx.onabort = () => reject(tx.error);
  });
  return {
    load: async () => {
      const d = await db;
      if (!d) return memory.load();
      return new Promise((resolve, reject) => {
        const req = d.transaction('plans', 'readonly').objectStore('plans').getAll();
        req.onsuccess = () => resolve(req.result as StoredPlan[]);
        req.onerror = () => reject(req.error);
      });
    },
    put: async (p) => {
      const d = await db;
      return d ? write(d, (o) => o.put(p)) : memory.put(p);
    },
    delete: async (id) => {
      const d = await db;
      return d ? write(d, (o) => o.delete(id)) : memory.delete(id);
    },
  };
}

/** runs a job (the worker; tests run planJob at once) */
export type PlanRunner = (job: PlanJob) => Promise<PlanAnswer>;

/** the worker, made at its first job: one job at a time, as PalettePlans sends them */
export function workerRunner(make: () => Worker): PlanRunner {
  let worker: Worker | null = null;
  return (job) => new Promise<PlanAnswer>((resolve, reject) => {
    worker ??= make();
    worker.onmessage = (e: MessageEvent<PlanAnswer>) => (e.data.error ? reject(new Error(e.data.error)) : resolve(e.data));
    worker.onerror = (e) => { e.preventDefault(); worker?.terminate(); worker = null; reject(new Error(e.message || 'the palette check stopped')); };
    worker.postMessage(job);
  });
}

interface Queued { id: string; full: ((plan: SavedUpdatePlan) => void) | null; fail: ((e: Error) => void) | null }

/** the saved palettes' stored results, kept up to date in the worker */
export class PalettePlans {
  /** the stored results, by palette id */
  private readonly stored = new Map<string, StoredPlan>();
  private readonly queue: Queued[] = [];
  /** the palette being worked out, and how many have been since the queue was last empty */
  private busy: string | null = null;
  private done = 0;
  /** palettes asked to go first (opened, or Update palette waiting): "checking…" on their button */
  private readonly first = new Set<string>();
  /** the results are loaded */
  readonly ready: Promise<void>;

  constructor(private readonly o: {
    backend: PlanBackend | null;
    run: PlanRunner;
    /** the palette as kept now (undefined: deleted) */
    palette: (id: string) => SavedPalette | undefined;
    /** a result landed, or the queue moved */
    onChange: () => void;
    storage?: () => Record<string, string | null>;
    build?: string;
  }) {
    this.ready = Promise.resolve()
      .then(() => o.backend?.load() ?? [])
      .catch(() => [] as StoredPlan[])
      .then((list) => { for (const p of list) if (typeof p?.id === 'string') this.stored.set(p.id, p); });
  }

  private snapshot(): Record<string, string | null> {
    if (this.o.storage) return this.o.storage();
    const out: Record<string, string | null> = {};
    for (const k of PLAN_STORES) {
      try { out[k] = localStorage.getItem(k); } catch { out[k] = null; }
    }
    return out;
  }

  /** what a result for `p` is worked out for now */
  private key(p: SavedPalette, storage = this.snapshot()): PlanKey {
    return { changed: p.changed, build: this.o.build ?? PLAN_BUILD, instruments: fnv(storage[INSTRUMENTS] ?? '') };
  }

  private fresh(p: SavedPalette, s: StoredPlan | undefined): boolean {
    const k = this.key(p);
    return !!s && s.changed === k.changed && s.build === k.build && s.instruments === k.instruments;
  }

  /** `p`'s marker: its stored counts and whether they are stale or being worked out first; null when never worked out
   *  and not being worked out first */
  marker(p: SavedPalette): PlanMarker | null {
    const s = this.stored.get(p.id), checking = this.first.has(p.id);
    if (!s) return checking ? { older: 0, changes: 0, stale: true, checking } : null;
    return { older: s.older, changes: s.changes, stale: !this.fresh(p, s), checking };
  }

  /** the queue's progress: the palette being worked out is number `n` of `of`; null when there is nothing to do */
  progress(): { n: number; of: number } | null {
    if (!this.busy && !this.queue.length) return null;
    return { n: this.done + 1, of: this.done + this.queue.length + (this.busy ? 1 : 0) };
  }

  /** the palettes kept now (after the store's load): each one without a fresh result queued, the results of palettes no
   *  longer kept dropped */
  sync(palettes: readonly SavedPalette[]): void {
    const ids = new Set(palettes.map((p) => p.id));
    for (const id of [...this.stored.keys()]) {
      if (ids.has(id)) continue;
      this.stored.delete(id);
      void this.o.backend?.delete(id).catch(() => undefined);
    }
    for (const p of palettes) {
      if (!this.fresh(p, this.stored.get(p.id)) && p.id !== this.busy && !this.queue.some((q) => q.id === p.id)) this.queue.push({ id: p.id, full: null, fail: null });
    }
    this.pump();
  }

  /** palette `id` goes first: opened (its result is worked out next when it is not fresh) */
  front(id: string): void {
    const p = this.o.palette(id);
    if (!p || this.fresh(p, this.stored.get(id))) return;
    const i = this.queue.findIndex((q) => q.id === id);
    const q = i >= 0 ? this.queue.splice(i, 1)[0] : { id, full: null, fail: null };
    if (id !== this.busy) this.queue.unshift(q);
    this.first.add(id);
    this.o.onChange();
    this.pump();
  }

  /** Update palette's whole plan for palette `id`, worked out now (first in the queue) with this browser's presets as
   *  they are; its result stored with it */
  full(id: string): Promise<SavedUpdatePlan> {
    return new Promise((resolve, reject) => {
      const i = this.queue.findIndex((q) => q.id === id && !q.full);
      if (i >= 0) this.queue.splice(i, 1);
      this.first.add(id);
      this.queue.unshift({ id, full: resolve, fail: reject });
      this.o.onChange();
      this.pump();
    });
  }

  private pump(): void {
    if (this.busy) return;
    const q = this.queue.shift();
    if (!q) {
      this.done = 0;
      return;
    }
    const p = this.o.palette(q.id);
    if (!p || (!q.full && this.fresh(p, this.stored.get(q.id)))) {
      this.first.delete(q.id);
      q.fail?.(new Error('the palette is no longer kept'));
      return this.pump();
    }
    this.busy = q.id;
    const storage = this.snapshot(), key = this.key(p, storage);
    const job: PlanJob = { sounds: p.sounds, storage, full: !!q.full };
    void this.o.run(job).then((a) => {
      const now = this.o.palette(q.id);
      // (changed while it was worked out: the result is stale already, and it is worked out again, first)
      if (now && now.changed === key.changed) {
        const s: StoredPlan = { id: q.id, ...key, older: a.older, changes: a.changes };
        this.stored.set(q.id, s);
        void this.o.backend?.put(s).catch(() => undefined);
        if (q.full && a.plan) q.full(a.plan);
      } else if (now) {
        if (q.full || !this.queue.some((x) => x.id === q.id)) this.queue.unshift(q);
      } else q.fail?.(new Error('the palette is no longer kept'));
    }, (e: Error) => q.fail?.(e)).finally(() => {
      this.busy = null;
      this.done++;
      if (!this.queue.some((x) => x.id === q.id)) this.first.delete(q.id);
      this.o.onChange();
      this.pump();
    });
  }
}
