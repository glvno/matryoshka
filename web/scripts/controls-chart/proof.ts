// SPDX-License-Identifier: GPL-3.0-only
// MODERN's proof record (src/controls-chart/proof.json): the join check's result at 3 held on every group, and the hash
// of what it proved (every group's slice charts and the checker's code). `npm run chart-join` over every group writes it;
// export-defs refuses a chart whose hash is not the record's (a change to the controls not proved yet), and CI's join
// check refuses a stale record. The release gate refuses a record with problems (D-1780).
import { createHash } from 'node:crypto';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import type { Problem } from '../../src/controls-chart/check.ts';
import { GROUPS, joinParts } from '../../src/controls-chart/modern/modern.ts';

export const PROOF = new URL('../../src/controls-chart/proof.json', import.meta.url);
const CODE = ['check.ts', 'join.ts', 'format.ts'].map((f) => new URL(`../../src/controls-chart/${f}`, import.meta.url));

export interface Proof { hash: string; held: number; problems: string[] }

/** the hash of what the join check proves: every group's charts, and the checker's code */
export function proofHash(): string {
  const h = createHash('sha256');
  for (const g of Object.keys(GROUPS)) h.update(JSON.stringify(joinParts(g).map((p) => p.chart)));
  for (const f of CODE) h.update(readFileSync(f));
  return h.digest('hex').slice(0, 16);
}

export function writeProof(held: number, problems: Problem[]): void {
  const p: Proof = { hash: proofHash(), held, problems: problems.map((x) => `${x.kind}: ${x.msg}`) };
  writeFileSync(PROOF, JSON.stringify(p, null, 1) + '\n');
}

/** the record (written by writeProof alone), or null when there is none */
export function readProof(): Proof | null {
  if (!existsSync(PROOF)) return null;
  const p: Proof = JSON.parse(readFileSync(PROOF, 'utf8'));
  return p;
}

/** why the record does not cover the chart as it is ('' when it does) */
export function staleProof(): string {
  const p = readProof();
  if (!p) return 'no proof record';
  if (p.held < 3) return `the record is at ${p.held} held, the proof bar is 3`;
  return p.hash === proofHash() ? '' : "MODERN's chart or the checker changed since the record";
}
