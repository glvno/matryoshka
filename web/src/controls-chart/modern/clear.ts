// SPDX-License-Identifier: GPL-3.0-only
import type { Transition } from '../format.ts';
import type { Alphabet } from './common.ts';

/** SEQ + REC (D-1948): physical inputs cancel even when the OCT pair or a layer lock takes the edge
 *  before the layout sees it. A palette key pressed earlier can also open SAVE CHANGES? on release. */
export function cancelClear(a: Alphabet, group: string, effect: string): Transition[] {
  const cancel = { from: ['asking'], to: 'idle', do: [effect] };
  return [
    ...a.buttons.filter((b) => b !== 'REC').map((b) => ({ on: `press ${b}`, ...cancel, group })),
    ...(a.buttons.includes('SEQ') ? [{ on: 'release SEQ', ...cancel }] : []),
    ...a.keys.map((k) => ({ on: `down ${k.id}`, ...cancel })),
    ...a.knobs.map((n) => ({ on: `turn ${n}`, ...cancel })),
    ...a.keys.filter((k) => k.keyClass === 'black').map((k) => ({ on: `up ${k.id}`, if: `#slice.asks@up ${k.id}`, ...cancel })),
  ];
}
