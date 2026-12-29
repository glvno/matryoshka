// SPDX-License-Identifier: GPL-3.0-only
// MODERN's proof record (src/controls-chart/proof.json): the join check's result at 3 held on every group, and the hash
// of what it proved (every group's slice charts and the checker's code). `npm run chart-join` over every group writes it;
// export-defs refuses a chart whose hash is not the record's (a change to the controls not proved yet), and CI's join
// check refuses a stale record. The release gate refuses a record with problems (D-1780).
import { createHash } from 'node:crypto';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import type { Problem } from '../../src/controls-chart/check.ts';
import { GROUPS, joinParts } from '../../src/controls-chart/modern/modern.ts';

import { MODERN146 } from '../../src/modern146.ts';

export const PROOF = new URL(MODERN146 ? '../../src/controls-chart/proof146.json' : '../../src/controls-chart/proof.json', import.meta.url);
const CODE = ['../../src/controls-chart/check.ts', '../../src/controls-chart/join.ts', '../../src/controls-chart/format.ts',
  '../../src/controls-chart/sets.ts', '../../src/controls-chart/event-sets.ts', '../../src/controls-chart/symbolic.ts',
  './join.ts', './proof.ts'].map((f) => new URL(f, import.meta.url));

/** groups: each group's fingerprint (groupHash) when its join ran, so a later stamp can tell an unchanged group's result */
export interface Proof { hash: string; held: number; groups: Record<string, string>; problems: string[] }

/** Include the hand-overs as well as the charts, in a fixed order regardless of which job finished first. */
function proofHash(groups: Record<string, string>): string {
  return createHash('sha256').update(JSON.stringify(Object.keys(GROUPS).map((g) => [g, groups[g]]))).digest('hex').slice(0, 16);
}

/** the fingerprint of one group's join: everything it reads (each part's chart, and its slice's entries, leave, regions
 * and pages, the overlays composed in) and the checker's code. A group's result stands for the chart as it is only
 * while this is unchanged */
export function groupHash(g: string, parts = joinParts(g)): string {
  const h = createHash('sha256');
  h.update(JSON.stringify(parts));
  for (const f of CODE) h.update(readFileSync(f));
  return h.digest('hex').slice(0, 16);
}

export function writeProof(held: number, groups: Record<string, string>, problems: Problem[]): void {
  const p: Proof = { hash: proofHash(groups), held, groups: Object.fromEntries(Object.keys(GROUPS).map((g) => [g, groups[g]])),
    problems: problems.map((x) => `${x.kind}: ${x.msg}`).sort() };
  writeFileSync(PROOF, JSON.stringify(p, null, 1) + '\n');
}

/** the record (written by writeProof alone), or null when there is none */
export function readProof(): Proof | null {
  if (!existsSync(PROOF)) return null;
  const p: Proof = JSON.parse(readFileSync(PROOF, 'utf8'));
  return p;
}

/** why the record does not cover the chart as it is ('' when it does) */
export function staleProof(p = readProof()): string {
  if (!p) return 'no proof record';
  if (p.held !== 3) return `the record is at ${p.held} held, the proof bar is 3`;
  const groups = Object.keys(GROUPS);
  if (!p.groups || Object.keys(p.groups).length !== groups.length || !Array.isArray(p.problems)) return 'incomplete proof record';
  return p.hash === proofHash(p.groups) && groups.every((g) => p.groups[g] === groupHash(g))
    ? '' : "MODERN's chart or the checker changed since the record";
}
