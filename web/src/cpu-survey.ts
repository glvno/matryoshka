// SPDX-License-Identifier: GPL-3.0-only
// Node only: shared by the rig regression tests and the offline fit.
import { readFileSync } from 'node:fs';
import { gunzipSync } from 'node:zlib';
import { assemblyById, rackOf } from './assembly';
import type { CpuTable } from './cpu';
import { factoryCompressorName } from './factory-compressor';
import { removeEffect } from './fx-drawer';
import type { Patch } from './patch';
import { FM1_PRESETS } from './presets';

/** The 1.32.0 survey's calibration, independent of regenerated kernel grids and plan costs.
 * Snapshot: e9135d1b3 cpu.test.ts SURVEYED (cpu-costs.json without patch checks, no ear guard,
 * read order and the pre-#1792 Quantizer), with both planCosts(SURVEYED) maps stored as CpuTable.schedule.
 * Gzipped so we can keep the original grids without another large generated source file or git at test time. */
export function surveyedTable(): CpuTable {
  return JSON.parse(gunzipSync(readFileSync(new URL('./cpu-survey-1.32.json.gz', import.meta.url))).toString());
}

/** The November poly survey predates the factory Compressor (D-1241). */
export function surveyedPreset(name: string): Patch {
  const p = FM1_PRESETS[name]();
  for (const e of rackOf(p).effects) if (assemblyById(p, e.asm)!.label === factoryCompressorName(name)) removeEffect(p, e.asm);
  return p;
}
