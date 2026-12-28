// SPDX-License-Identifier: GPL-3.0-only
// The same real drawer with inline patterns, then with patterns 2 and 3 in the FM-1's store.
import { writeFileSync } from 'node:fs';
import { solvePair } from '../src/groove-pair';
import { DEFS } from '../src/modules';
import { addModule } from '../src/patch';
import { encodePatch } from '../src/patchbin';

const choice = { name: 'Silver Box', keepFx: true, minVoices: 1, arp: true };
const patch = solvePair(choice, choice).patch!;
addModule(patch, DEFS.steps, 0, 0);
const main = patch.modules.find(m => m.type === 'fm1')!;
main.seq = { pattern: 2, song: 1, songs: [[{ pat: 0, shift: 2 }, { pat: 1, shift: -3, times: 4 }, { pat: 2, shift: 5 }]],
  links: { 1: { id: 1, hash: 0 }, 2: { id: 2, hash: 0 } } };
patch.modules.filter(m => m.type === 'steps').forEach((m, t) => {
  const len = [11, 7, 5][t];
  m.params.len = len;
  m.params.rate = 4;
  const melody = (n: number, p: number) => Array.from({ length: n }, (_, at) => ({
    at, len: 1, vel: 100, note: 40 + t * 12 + p * 3 + at, ratchet: t === 2 ? 3 : undefined,
  }));
  m.notes = melody(len, 0);
  m.patterns = [{ notes: melody(len, 1), len, rate: 4 }, { notes: melody(len - 2, 2), len: len - 2, rate: 4 }];
});
for (const store of ['none', 'every'] as const)
  writeFileSync(`../build/drawer-carry/${store}.bin`, encodePatch(patch, true, 0, 1, store));
