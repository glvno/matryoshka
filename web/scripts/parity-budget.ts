// SPDX-License-Identifier: GPL-3.0-only
import type { Patch } from '../src/patch';
import { deviceBudget, withPatchCapacity } from '../src/patchbin';

/** Measure the current FM-1, not the offline editor's fallback for unknown firmware. */
export function parityBudget(patch: Patch) {
  return withPatchCapacity(true, () => deviceBudget(patch, 1));
}
