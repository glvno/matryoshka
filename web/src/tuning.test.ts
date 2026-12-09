// SPDX-License-Identifier: GPL-3.0-only
// The global tuning (#1795, tuning.ts): the table and the MIDI Tuning Standard message match the firmware's
// (firmware/src/tuning.h, firmware/test/tuning_test.c), and the editor's engine plays it where a note becomes pitch: a
// part's note (sounding notes move with a real-time change, not with a non-real-time one), a Steps note, and a Quantizer's
// equal-tempered built-in scales (just major and the custom scales keep their own). tools/golden.sh compares engine.c on
// the same (the tuning-* kits).
import { readFileSync } from 'node:fs';
import { afterEach, describe, expect, it } from 'vitest';
import { Engine } from './engine';
import { make } from './presets';
import { SCALE_ADAPT, SCALE_BUILTIN } from './scales';
import { AD_COMMA, AD_PURE, AD_SHAPES, adaptTable, adFind, adSlew, adStep, EQUAL, JI_Q16, jiTable, mtsMessage, tuneQ16 } from './tuning';

const ROOT = new URL('../../', import.meta.url);

/** the Main module's pitch (octaves) straight to the Output's left side, `blocks` blocks after `act` */
function pitchAfter(e: Engine, act: () => void, blocks = 2): number {
  const l = new Float32Array(128), r = new Float32Array(128);
  act();
  for (let b = 0; b < blocks; b++) e.render(l, r);
  return l[127];
}
const kbPitch = (): Engine => {
  const e = new Engine(48000);
  e.load(make('kb pitch', (add, wire) => {
    const kb = add('fm1', 0, 0), out = add('output', 0, 0, { level: 1 });
    wire(kb, 'pitch', out, 'l');
  }));
  return e;
};
const cents = (oct: number): number => oct * 1200;

afterEach(() => tuneQ16.fill(0));

describe('the global tuning (#1795)', () => {
  it('JI_Q16 is the firmware\'s table, 5-limit ratios over the root', () => {
    const h = readFileSync(new URL('firmware/src/tuning.h', ROOT), 'utf8');
    const c = /JI_Q16\[12\] = \{([^}]*)\}/.exec(h)?.[1].split(',').map(Number);
    expect(c).toEqual([...JI_Q16]);
    const ratios = [1, 16 / 15, 9 / 8, 6 / 5, 5 / 4, 4 / 3, 45 / 32, 3 / 2, 8 / 5, 5 / 3, 9 / 5, 15 / 8];
    ratios.forEach((r, k) => expect(JI_Q16[k]).toBe(Math.round(65536 * (Math.log2(r) - k / 12))));
  });

  it('jiTable puts each pitch class on its degree above the root', () => {
    expect(jiTable(0)).toEqual([...JI_Q16]);
    const d = jiTable(2);
    expect(d[2]).toBe(0);
    expect(d[6]).toBe(JI_Q16[4]);   // (F# a 5/4 above D)
    expect(d[1]).toBe(JI_Q16[11]);  // (C# a 15/8 above D)
  });

  it('mtsMessage is the 2-byte real-time scale/octave form the firmware sends and reads', () => {
    const m = mtsMessage(jiTable(2));
    expect(m.length).toBe(33);
    expect(m.slice(0, 8)).toEqual([0xf0, 0x7f, 0x7f, 0x08, 0x09, 0x03, 0x7f, 0x7f]);
    expect(m[32]).toBe(0xf7);
    expect(m.slice(12, 14)).toEqual([0x40, 0x00]);   // (D, the root: 8192)
    expect(m.slice(20, 22)).toEqual([0x37, 0x1f]);   // (F#: 8192 - 1120.5 rounded away from 0 = 7071, as tuning_test.c)
    expect(mtsMessage(EQUAL).slice(8, 32)).toEqual(Array.from({ length: 24 }, (_, i) => (i % 2 ? 0 : 0x40)));
    // the firmware reads a value back as (2 d +- 1) / 3 (tuning.h mts_frame): every JI offset comes back exactly
    for (let pc = 0; pc < 12; pc++) {
      const d = ((m[8 + 2 * pc] << 7) | m[9 + 2 * pc]) - 8192;
      expect(Math.trunc((2 * d + (d < 0 ? -1 : 1)) / 3)).toBe(jiTable(2)[pc]);
    }
  });

  it('a note plays its pitch class\'s offset; real time moves a sounding note, non-real time only the next', () => {
    const e = kbPitch();
    expect(cents(pitchAfter(e, () => e.noteOn(64, 1)))).toBeCloseTo(400, 3);
    e.setTuning(jiTable(0), true);
    expect(cents(pitchAfter(e, () => {}))).toBeCloseTo(400 - 13.69, 1);   // (E, a 5/4 over C, while it sounds)
    e.setTuning(jiTable(4), false);
    expect(cents(pitchAfter(e, () => {}))).toBeCloseTo(400 - 13.69, 1);   // (the sounding E keeps C's tuning)
    expect(cents(pitchAfter(e, () => e.noteOn(68, 1)))).toBeCloseTo(800 - 13.69, 1);   // (G#, a 5/4 over E, a new note)
    e.setTuning(EQUAL, true);
    expect(cents(pitchAfter(e, () => {}))).toBeCloseTo(800, 3);
    expect(e.tuning).toEqual([...EQUAL]);
  });

  it('a Quantizer: chromatic and major follow it, just major and a custom scale keep their own tuning', () => {
    const quantOut = (scale: number, scales?: { period: number; notes: number[] }[]): [number, number] => {
      const p = make('quant', (add, wire) => {
        add('fm1', 0, 0);
        const c = add('const', 0, 0, { value: 4 / 12 }), q = add('quant', 0, 0, { scale, root: 0 }), out = add('output', 0, 0, { level: 1 });
        wire(c, 'out', q, 'in');
        wire(q, 'out', out, 'l');
      });
      if (scales) p.scales = scales;
      tuneQ16.fill(0);   // (the table is the module's: the case before left one)
      const e = new Engine(48000);
      e.load(p);
      const before = pitchAfter(e, () => {});
      e.setTuning(jiTable(0), true);
      return [cents(before), cents(pitchAfter(e, () => {}))];
    };
    for (const k of [0, 1]) {
      const [before, after] = quantOut(k);
      expect(after - before).toBeCloseTo(-13.69, 1);
    }
    const jm = quantOut(SCALE_BUILTIN - 1);
    expect(jm[1]).toBeCloseTo(jm[0], 4);
    const custom = quantOut(SCALE_BUILTIN, [{ period: 1200, notes: [0, 400, 700] }]);
    expect(custom[1]).toBeCloseTo(custom[0], 4);
    expect(custom[0]).toBeCloseTo(400, 1);
  });
});

describe('adaptive just intonation (#1834)', () => {
  const c = (q: number): number => (q * 1200) / 65536;
  const chord = (root: number, shape: number): number => root * 8 + shape;
  it('the chord shapes and pure intervals are engine.c\'s, each interval its 5-limit ratio', () => {
    const src = readFileSync(new URL('firmware/src/engine.c', ROOT), 'utf8');
    expect(/AD_PURE\[12\] = \{([^}]*)\}/.exec(src)?.[1].split(',').map(Number)).toEqual([...AD_PURE]);
    expect(/AD_SHAPES\[8\] = \{([^}]*)\}/.exec(src)?.[1].split(',').map(Number)).toEqual([...AD_SHAPES]);
    [1, 16 / 15, 9 / 8, 6 / 5, 5 / 4, 4 / 3, 64 / 45, 3 / 2, 8 / 5, 5 / 3, 9 / 5, 15 / 8].forEach((r, k) => expect(AD_PURE[k]).toBe(Math.round(65536 * (Math.log2(r) - k / 12))));
    expect(AD_COMMA).toBe(Math.round(65536 * Math.log2(81 / 80)));
    expect(adStep(44118)).toBe(34);   // (a comma in about 100 ms on the FM-1)
  });

  it('finds the chord: a seventh over its triad, A C E G as A minor seventh, a passing note leaves the chord taken', () => {
    const mask = (...pcs: number[]): number => pcs.reduce((m, p) => m | (1 << p), 0);
    expect(adFind(mask(0, 4, 7), -1)).toBe(chord(0, 0));
    expect(adFind(mask(7, 11, 2, 5), -1)).toBe(chord(7, 2));
    expect(adFind(mask(9, 0, 4, 7), -1)).toBe(chord(9, 3));
    expect(adFind(mask(0, 4, 7, 2), chord(0, 0))).toBe(chord(0, 0));
    expect(adFind(mask(0, 4), -1)).toBe(-1);
  });

  it('zero-sum: the chord pure over its root, its offsets averaging to equal temperament', () => {
    const t = adaptTable(chord(0, 0), -1);
    expect(c(t[4] - t[0])).toBeCloseTo(386.31 - 400, 1);
    expect(c(t[7] - t[0])).toBeCloseTo(701.96 - 700, 1);
    expect(Math.abs(t[0] + t[4] + t[7])).toBeLessThanOrEqual(1);
    expect([...adaptTable(-1, -1)]).toEqual([...EQUAL]);
  });

  it('anchored on C: C never moves, ii takes D a comma low, V takes it back, notes outside the chord keep their just places', () => {
    const ii = adaptTable(chord(2, 1), 0), v = adaptTable(chord(7, 0), 0), vi = adaptTable(chord(9, 1), 0);
    for (const t of [ii, v, vi, adaptTable(chord(0, 0), 0), adaptTable(chord(5, 0), 0)]) expect(t[0]).toBe(0);
    expect(v[2] - ii[2]).toBe(AD_COMMA);
    expect([ii[5], ii[9]]).toEqual([JI_Q16[5], JI_Q16[9]]);
    expect(vi[9]).toBe(JI_Q16[9]);   // (A at 5/3: C is in A minor, so it stays)
    expect(ii[11]).toBe(JI_Q16[11]);   // (B, outside D minor)
    expect([...adaptTable(-1, 4)]).toEqual(jiTable(4));
  });

  it('glides at most a step a block', () => {
    const q = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], d: number[] = [];
    expect(adSlew(q, adaptTable(chord(2, 1), 0), 34, d)).toBe(true);
    expect(Math.max(...d.map(Math.abs))).toBe(34);
  });

  it('a Quantizer on an adapt scale overrides the global tuning on its own path', () => {
    const p = make('quant adapt', (add, wire) => {
      add('fm1', 0, 0);
      const k = add('const', 0, 0, { value: 4 / 12 }), q = add('quant', 0, 0, { scale: SCALE_ADAPT, root: 0 }), out = add('output', 0, 0, { level: 1 });
      wire(k, 'out', q, 'in');
      wire(q, 'out', out, 'l');
    });
    const e = new Engine(48000);
    e.load(p);
    e.setTuning(jiTable(0), true);
    expect(cents(pitchAfter(e, () => {}, 3))).toBeCloseTo(400, 3);   // (no chord yet: zero-sum is equal temperament, not E's -13.7)
  });
});
