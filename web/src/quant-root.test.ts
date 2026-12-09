// SPDX-License-Identifier: GPL-3.0-only
// The Quantizer's ROOT input (#1830, format 78, modules.ts quant): the root moved along the chromatic or the fifths order,
// 1/12 a place, to the nearest root (STEP) or between two (GLIDE: each degree moves in a line to the one it pairs with).
// tools/golden.sh compares engine.c on the same (the quant-root kits).
import { describe, expect, it } from 'vitest';
import { Engine } from './engine';
import { make } from './presets';
import { glideShift, SCALE_BUILTIN, scaleQ16, type Scale } from './scales';
import { tuneQ16 } from './tuning';

const OCTAVES = 10;
const MAJOR = 1;
const JUST_MAJOR = SCALE_BUILTIN - 1;
/** 5-limit just intonation, 12 notes (tuning.ts JI_Q16's ratios) */
const JI_12: Scale = { period: 1200, notes: [0, 111.73, 203.91, 315.64, 386.31, 498.04, 590.22, 701.96, 813.69, 884.36, 1017.6, 1088.27] };

/** a Quantizer's output in cents above C4 for a steady input `semis` and ROOT input `root` (1/12 a place), two blocks in */
function quantCents(params: Record<string, number>, semis: number, root: number, scales?: Scale[]): number {
  const p = make('quant root', (add, wire) => {
    add('fm1', 0, 0);
    const i = add('const', 0, 0, { value: semis / 12 }), r = add('const', 0, 0, { value: root });
    const q = add('quant', 0, 0, params), out = add('output', 0, 0, { level: 1 });
    wire(i, 'out', q, 'in');
    wire(r, 'out', q, 'root');
    wire(q, 'out', out, 'l');
  });
  if (scales) p.scales = scales;
  tuneQ16.fill(0);
  const e = new Engine(48000);
  e.load(p);
  const l = new Float32Array(128), rr = new Float32Array(128);
  for (let b = 0; b < 2; b++) e.render(l, rr);
  return l[127] * 1200;
}

describe('the Quantizer\'s root input (#1830)', () => {
  it('STEP: 1/12 moves the root one place along the order, from the knob\'s root', () => {
    // (the octaves scale: the nearest root note to C4)
    expect(quantCents({ scale: OCTAVES, root: 0, move: 0, order: 1 }, 0, 1 / 12)).toBeCloseTo(-500, 3);   // C -> G (G3)
    expect(quantCents({ scale: OCTAVES, root: 0, move: 0, order: 0 }, 0, 1 / 12)).toBeCloseTo(100, 3);    // C -> C#
    expect(quantCents({ scale: OCTAVES, root: 2, move: 0, order: 1 }, 0, 1 / 12)).toBeCloseTo(-300, 3);   // D -> A (A3)
    expect(quantCents({ scale: OCTAVES, root: 0, move: 0, order: 1 }, 0, 0.45 / 12)).toBeCloseTo(0, 3);   // (rounds to C)
    // past the last root of the order it comes round again: F, then C
    expect(quantCents({ scale: OCTAVES, root: 0, move: 0, order: 1 }, 0, 11 / 12)).toBeCloseTo(500, 3);
    expect(quantCents({ scale: OCTAVES, root: 0, move: 0, order: 1 }, 0, 1)).toBeCloseTo(0, 3);
    expect(quantCents({ scale: OCTAVES, root: 0, move: 0, order: 1 }, 0, -1 / 12)).toBeCloseTo(500, 3);
  });

  it('GLIDE halfway from C to G on just major: shared notes move by their comma offsets, F slides to F#', () => {
    const half = { scale: JUST_MAJOR, root: 0, move: 1, order: 1 };
    // D: 9/8 over C (203.91) and 3/2 over G (1401.96, an octave down 201.96)
    expect(quantCents(half, 2, 0.5 / 12)).toBeCloseTo((203.91 + 201.96) / 2, 1);
    // F: 4/3 over C (498.04) pairs with F#, 15/8 over G (588.27)
    expect(quantCents(half, 5, 0.5 / 12)).toBeCloseTo((498.04 + 588.27) / 2, 1);
    // A: 5/3 over C (884.36) and 9/8 over G (903.91): a syntonic comma apart
    expect(quantCents(half, 9, 0.5 / 12)).toBeCloseTo((884.36 + 903.91) / 2, 1);
    // at a whole place it is that root's grid, as STEP
    expect(quantCents({ ...half, move: 1 }, 5, 1 / 12)).toBeCloseTo(quantCents({ ...half, move: 0 }, 5, 1 / 12), 6);
  });

  it('GLIDE on an equal-tempered scale: shared notes stay put, the note that changes moves in a line', () => {
    const half = { scale: MAJOR, root: 0, move: 1, order: 1 };
    expect(quantCents(half, 2, 0.5 / 12)).toBeCloseTo(200, 2);
    expect(quantCents(half, 5, 0.25 / 12)).toBeCloseTo(525, 2);
    // chromatic order, C to C#: the least total move (C stays as B#, F as E#; D, E, G, A and B move down a semitone)
    const chrom = { scale: MAJOR, root: 0, move: 1, order: 0 };
    expect(quantCents(chrom, 0, 0.5 / 12)).toBeCloseTo(0, 2);
    expect(quantCents(chrom, 2, 0.5 / 12)).toBeCloseTo(150, 2);
  });

  it('a 12-note just scale keeps every key on its own note all the way round the fifths, and the wrap is seamless', () => {
    const params = { scale: SCALE_BUILTIN, root: 0, move: 1, order: 1 };
    for (let key = 0; key < 12; key++) {
      let last = NaN;
      for (let x = 0; x <= 12; x += 0.25) {
        const c = quantCents(params, key, x / 12, [JI_12]);
        expect(Math.abs(c - key * 100), `key ${key} at ${x}`).toBeLessThan(25);
        if (!Number.isNaN(last)) expect(Math.abs(c - last), `key ${key} at ${x}`).toBeLessThan(6);
        last = c;
      }
      expect(last).toBeCloseTo(quantCents(params, key, 0, [JI_12]), 3);
    }
  });

  it('pairs only the notes two roots do not share', () => {
    const { deg, per } = scaleQ16(JUST_MAJOR, undefined);
    // just major on G against on C: degree j of C's grid pairs with degree j - 4 of G's (G A B C D E F#, an octave down)
    expect(glideShift(deg, per, 7 * 65536)).toBe(-4);
    const ji = scaleQ16(SCALE_BUILTIN, [JI_12]);
    expect(glideShift(ji.deg, ji.per, 7 * 65536)).toBe(-7);
  });
});
