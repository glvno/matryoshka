// SPDX-License-Identifier: GPL-3.0-only
// The saved palettes' Update palette plans, worked out off the page (palette-plans.ts, D-1514): a job is one palette's
// sounds and a snapshot of what the plan reads from localStorage, which a worker has none of.
import { planJob, snapshotStorage, type PlanAnswer, type PlanJob } from './palette-plans';

const scope = globalThis as unknown as { localStorage?: Storage; onmessage: ((e: MessageEvent<PlanJob>) => void) | null; postMessage(m: PlanAnswer): void };
scope.onmessage = (e) => {
  try {
    Object.defineProperty(globalThis, 'localStorage', { value: snapshotStorage(e.data.storage), configurable: true });
    scope.postMessage(planJob(e.data));
  } catch (x) {
    scope.postMessage({ older: 0, changes: 0, error: String((x as Error)?.message ?? x) });
  }
};
