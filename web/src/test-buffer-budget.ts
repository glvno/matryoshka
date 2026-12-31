// SPDX-License-Identifier: GPL-3.0-only
import { reserveLength } from './elastic';
import { FM1_PRESETS, make } from './presets';

/** Longer delay lines leave room for the depth plan at 850 ms and only the voice split at 950 ms. */
export function tightDelays(length: number) {
  const p = FM1_PRESETS['Cassia 1']();
  for (const m of p.modules) if (m.type === 'delay') m.params.length = length;
  return p;
}

/** More logical values than physical buffers, and four effect lines that need the difference. Their lengths are reserved
 * unless `auto`: elastic memory (elastic.ts) then has nothing to shorten. */
export const recoveredLines = (length = 850, auto = false) => make('recovered lines', (add, wire) => {
  const main = add('fm1', 0, 0), osc = add('osc', 0, 0, { level: .1 }), out = add('output', 0, 0);
  wire(main, 'pitch', osc, 'pitch');
  let previous = osc;
  for (let i = 0; i < 80; i++) {
    const m = add('scale', 0, 0, { gain: 1 }); wire(previous, 'out', m, 'in'); previous = m;
  }
  for (let i = 0; i < 4; i++) {
    const m = add('delay', 0, 0, { length: auto ? length : reserveLength(length), time: 20, mix: .1 }); wire(previous, 'out', m, 'in'); previous = m;
  }
  wire(previous, 'out', out, 'l'); wire(previous, 'out', out, 'r');
});
