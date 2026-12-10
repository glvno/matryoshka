// SPDX-License-Identifier: GPL-3.0-only
// #1710: the Quantizer's scales. The built-in common set, a patch's custom scales (cents and a period, format 76 after the
// wavetables), Scala .scl import, and the Quantizer playing them in the editor's engine. The C engine's side is
// tools/golden.sh (quant-scales, quant-custom, quant-same-*, quant-poly).
import { describe, expect, it } from 'vitest';
import { Engine } from './engine';
import { DEFS } from './modules';
import { addModule, connect, newPatch, validatePatch, type Patch } from './patch';
import { encodePatch, FLAG_WAVETABLES, FORMAT_1_33, FORMAT_1_36, FORMAT_1_39, formatOf, lineBudget } from './patchbin';
import { parseBinary } from './bin-parse';
import { readFromFm1 } from './patch-reader';
import { linksAt } from './bin-links';
import {
  BUILTIN_SCALES, builtinScale, fixScales, parsePitch, parseScala, quantizeSemis, readScales, readTables, SCALE_BUILTIN, SCALE_CUSTOM_MAX,
  SCALE_POOL, SCALE_UNIT, scaleArenaBytes, scaleBytes, scaleNotesUsed, scaleRoom, SCALES_1_36, scaleSemis,
} from './scales';
import { WT_BUILTIN } from './wt-custom';

/** an LFO-free source: a Constant into a Quantizer into the Output's left side, so the output is the quantized pitch */
function rig(scale: number, root = 0, value = 0): { p: Patch; c: number; q: number } {
  const p = newPatch(DEFS);
  const out = p.modules.find((m) => m.type === 'output')!;
  out.params.level = 1;
  const c = addModule(p, DEFS.const, 0, 0);
  c.params.value = value;
  const q = addModule(p, DEFS.quant, 200, 0);
  Object.assign(q.params, { scale, root });
  connect(p, DEFS, { module: c.id, port: 'out' }, { module: q.id, port: 'in' });
  connect(p, DEFS, { module: q.id, port: 'out' }, { module: out.id, port: 'l' });
  return { p, c: c.id, q: q.id };
}
/** what the Quantizer outputs, in semitones, for `semis` semitones in */
function play(p: Patch, c: number, semis: number): number {
  p.modules.find((m) => m.id === c)!.params.value = semis / 12;
  const e = new Engine(44118);
  e.load(p);
  const l = new Float32Array(128), r = new Float32Array(128);
  for (let b = 0; b < 3; b++) e.render(l, r);
  return Math.round(l[127] * 12 * 1000) / 1000;
}

describe('the Quantizer\'s scales (#1710)', () => {
  it('lists the eleven scales of format 75 first, then the rest of the common set, then custom 1..4, then the adapt scales (format 78); p1 / p2 move it over the first eleven', () => {
    const scale = DEFS.quant.params.find((q) => q.name === 'scale')!;
    expect(scale.choices).toEqual(['chromatic', 'major', 'minor', 'pent maj', 'pent min', 'dorian', 'mixolydian', 'blues', 'whole', 'fifths', 'octaves',
      'phrygian', 'lydian', 'locrian', 'harm minor', 'mel minor', 'just major', 'custom 1', 'custom 2', 'custom 3', 'custom 4', 'adapt', 'adapt root']);
    expect([scale.min, scale.max, scale.top]).toEqual([0, SCALES_1_36 - 1, SCALE_BUILTIN + SCALE_CUSTOM_MAX + 1]);
    expect(scale.grew).toEqual({ since: 78, from: SCALE_BUILTIN + SCALE_CUSTOM_MAX - 1 });
  });

  it('the built-in scales: whole semitones of the modes and minors, just intonation major from its ratios', () => {
    const semis = (name: string): number[] => BUILTIN_SCALES.find((s) => s.name === name)!.deg.map((d) => d / SCALE_UNIT);
    expect(semis('phrygian')).toEqual([0, 1, 3, 5, 7, 8, 10]);
    expect(semis('lydian')).toEqual([0, 2, 4, 6, 7, 9, 11]);
    expect(semis('locrian')).toEqual([0, 1, 3, 5, 6, 8, 10]);
    expect(semis('harm minor')).toEqual([0, 2, 3, 5, 7, 8, 11]);
    expect(semis('mel minor')).toEqual([0, 2, 3, 5, 7, 9, 11]);
    expect(builtinScale(SCALE_BUILTIN - 1).notes).toEqual([0, 203.91, 386.3, 498.05, 701.95, 884.35, 1088.26]);
  });

  it('snaps to the nearest note, ties down, any period, a scale without its root note too', () => {
    const maj = scaleSemis(1, undefined);
    expect([0.4, 0.5, 0.6, 1, 2.9, 11.4, 11.6, -0.6, -1].map((s) => quantizeSemis(s, maj.deg, maj.period))).toEqual([0, 0, 0, 0, 2, 11, 12, -1, -1]);
    const bp = { deg: [0, 3, 7], period: 19 };
    expect([1.4, 1.6, 17, 18, 20, -1].map((s) => quantizeSemis(s, bp.deg, bp.period))).toEqual([0, 3, 19, 19, 19, 0]);
    const noRoot = { deg: [1.5, 7], period: 12 };
    expect([0, -1, -2, 4, 10, 11].map((s) => quantizeSemis(s, noRoot.deg, noRoot.period))).toEqual([1.5, 1.5, -5, 1.5, 7, 13.5]);
  });

  it('the Quantizer plays a custom scale in cents; one not set plays chromatic', () => {
    const { p, c } = rig(SCALE_BUILTIN, 0);
    p.scales = [{ period: 1200, notes: [0, 350, 700] }];
    expect([1, 2, 5, 9.6, -2, -3].map((s) => play(p, c, s))).toEqual([0, 3.5, 3.5, 12, 0, -5]);
    const unset = rig(SCALE_BUILTIN + 2, 0);
    unset.p.scales = [{ period: 1200, notes: [0, 350, 700] }];
    expect(play(unset.p, unset.c, 4.4)).toBe(4);
  });

  it('validatePatch keeps four scales sharing 128 notes inside their period, rounded to 0.01 cent, sorted, no empty tail', () => {
    expect(fixScales(undefined)).toBeUndefined();
    expect(fixScales([{ period: 1200, notes: [] }])).toBeUndefined();
    expect(fixScales([{ period: 1200, notes: [700.004, 0, 0, 1200, -5, 'x', 386.3137] }])).toEqual([{ period: 1200, notes: [0, 386.31, 700] }]);
    expect(fixScales([{ period: 0, notes: [0] }, { period: 99999, notes: [0] }])).toEqual([{ period: 1200, notes: [0] }, { period: 9600, notes: [0] }]);
    expect(fixScales([{ period: 1200, notes: [] }, { name: ' BP ', period: 1901.955, notes: [0] }, { period: 1200, notes: [] }])).toEqual([{ period: 1200, notes: [] }, { name: 'BP', period: 1901.96, notes: [0] }]);
    expect(fixScales(Array.from({ length: 6 }, () => ({ period: 1200, notes: Array.from({ length: 40 }, (_, i) => i * 30) })))!.map((s) => s.notes.length)).toEqual([40, 40, 40, 8]);
    const one = fixScales([{ period: 1200, notes: Array.from({ length: 200 }, (_, i) => i * 6) }])!;
    expect(one[0].notes).toHaveLength(SCALE_POOL);
    expect(one[0].notes.at(-1)).toBe(127 * 6);
    const four = fixScales([{ period: 1200, notes: [0, 100] }, { period: 1200, notes: [] }, { period: 1200, notes: [0, 1, 2] }])!;
    expect([scaleNotesUsed(four), scaleNotesUsed(four, 2), scaleRoom(four, 2), scaleRoom(four, 1), scaleRoom(undefined, 0)]).toEqual([5, 2, 126, 123, 128]);
    const { p } = rig(0);
    p.scales = [{ period: 1200, notes: [0, 100] }];
    expect(validatePatch(JSON.parse(JSON.stringify(p)), DEFS).scales).toEqual([{ period: 1200, notes: [0, 100] }]);
  });

  it('the bytes: u8 count, per scale u8 n, a u24 period and n u24 notes in hundredths of a cent; read back the same', () => {
    const scales = fixScales([{ period: 1901.96, notes: [0, 133.24] }, { period: 1200, notes: [] }, { period: 1200, notes: [0] }])!;
    const b = scaleBytes(scales);
    expect(b).toEqual([3, 2, 0xf4, 0xe6, 0x02, 0, 0, 0, 0x0c, 0x34, 0, 0, 1, 0xc0, 0xd4, 0x01, 0, 0, 0]);
    expect(readScales(b, 0)).toEqual({ scales, end: b.length });
    expect(readScales([1, 2, 0xb0, 0x04, 0, 5, 0, 0, 4, 0, 0], 0)).toBeNull();   // (notes not rising)
    expect(readScales([1, 1, 0xb0, 0x04, 0, 0xb0, 0x04, 0], 0)).toBeNull();      // (a note on the period)
    expect(readScales([1, SCALE_POOL + 1], 0)).toBeNull();
    const big = scaleBytes([{ period: 1200, notes: Array.from({ length: SCALE_POOL }, (_, i) => i * 9) }]);
    expect(readScales(big, 0)!.scales[0].notes).toHaveLength(SCALE_POOL);
    const over = scaleBytes([{ period: 1200, notes: Array.from({ length: 100 }, (_, i) => i * 9) }, { period: 1200, notes: Array.from({ length: 29 }, (_, i) => i * 9) }]);
    expect(readScales(over, 0)).toBeNull();   // (129 notes across two scales: past the pool)
    expect(scaleArenaBytes(scales)).toBe(4 * (4 + 4 + 3));
    expect(scaleArenaBytes(undefined)).toBe(0);
  });

  it('format 76 only for a patch with custom scales or a Quantizer on a scale past format 75; the section after the wavetables', () => {
    const plain = rig(4).p;
    expect(encodePatch(plain)[1]).toBeLessThan(FORMAT_1_39);
    expect(formatOf(rig(SCALES_1_36).p)).toBe(FORMAT_1_39);
    expect(encodePatch(rig(SCALES_1_36).p)[6] & FLAG_WAVETABLES).toBe(0);   // (a new built-in scale needs no section)
    const custom = rig(SCALE_BUILTIN);
    custom.p.scales = [{ name: 'BP', period: 1901.96, notes: [0, 133.24, 301.85] }];
    const bin = encodePatch(custom.p);
    expect([bin[1], bin[6] & FLAG_WAVETABLES]).toEqual([FORMAT_1_39, FLAG_WAVETABLES]);
    const back = parseBinary(bin)!;
    expect(back.scales).toEqual([{ period: 1901.96, notes: [0, 133.24, 301.85] }]);
    expect(back.wavetables).toBeUndefined();
    const read = readFromFm1(bin, { name: 'x' })!;
    expect(read.patch.scales).toEqual([{ period: 1901.96, notes: [0, 133.24, 301.85] }]);
    expect(linksAt(bin)).toBe(0);
    // with wavetables too: tables first, then the scales
    custom.p.wavetables = [{ frames: [3, 4] }];
    const both = encodePatch(custom.p);
    const w = parseBinary(both)!;
    expect([w.wavetables, w.scales]).toEqual([[{ frames: [3, 4] }], [{ period: 1901.96, notes: [0, 133.24, 301.85] }]]);
    // a patch with wavetables only keeps format 73's section
    const wt = rig(0).p;
    wt.wavetables = [{ frames: [3, 4] }];
    const old = encodePatch(wt);
    expect(old[1]).toBe(FORMAT_1_33);
    expect(parseBinary(old)!.wavetables).toEqual([{ frames: [3, 4] }]);
    expect(readTables([1, 2, 3, 4], 0, FORMAT_1_36)).toEqual({ tables: [{ frames: [3, 4] }], scales: [], end: 4 });
    expect(readTables([0, 1, 1, 0xc0, 0xd4, 0x01, 0, 0, 0], 0, FORMAT_1_39)).toEqual({ tables: [], scales: [{ period: 1200, notes: [0] }], end: 9 });
    expect(readTables([0, 0], 0, FORMAT_1_36)).toBeNull();   // (no wavetables: before format 76 the section always has some)
    expect(lineBudget(custom.p).scalesBytes).toBe(4 * (4 + 2 + 3));
    expect(WT_BUILTIN).toBe(5);
  });
});

describe('Scala .scl import (#1710)', () => {
  const MEANTONE = ['! meanquar.scl', '!', '1/4-comma meantone scale. Pietro Aaron\'s temperament (1523)', ' 12', '!', ' 76.04900', ' 193.15686', ' 310.26471',
    ' 5/4', ' 503.42157', ' 579.47057', ' 696.57843', ' 25/16', ' 889.73529', ' 1006.84314', ' 1082.89214', ' 2/1'].join('\n');

  it('reads the description, the count and each pitch as cents or a ratio; 1/1 is note 0, the last pitch the period', () => {
    const r = parseScala(MEANTONE, 'meanquar.scl');
    expect(r.ok).toBe(true);
    if (!r.ok) return;
    expect(r.scale.name).toBe('1/4-comma meantone scale. Pietro Aaron\'s temperament (1523)');
    expect(r.scale.period).toBe(1200);
    expect(r.scale.notes).toEqual([0, 76.05, 193.16, 310.26, 386.31, 503.42, 579.47, 696.58, 772.63, 889.74, 1006.84, 1082.89]);
    expect(r.folded).toBe(0);
  });

  it('a tritave, Windows line ends, text after a pitch, an empty description (the file name), a whole number as a ratio', () => {
    const r = parseScala('\r\n 3\r\n 3/2 fifth\r\n 2 octave\r\n3\r\n', 'tri.SCL');
    expect(r).toEqual({ ok: true, folded: 0, scale: { name: 'tri', period: 1901.96, notes: [0, 701.96, 1200] } });
  });

  it('folds a pitch outside the period into it and drops one that lands on another note', () => {
    const r = parseScala('odd\n4\n1400.0\n-100.0\n0.0\n1200.0\n');
    expect(r).toEqual({ ok: true, folded: 3, scale: { name: 'odd', period: 1200, notes: [0, 200, 1100] } });
  });

  it('refuses a scale with more notes than the pool has free for it, saying how many fit', () => {
    const etFile = (n: number): string => [`${n}-TET`, String(n), ...Array.from({ length: n }, (_, i) => (((i + 1) * 1200) / n).toFixed(3))].join('\n');
    const all = parseScala(etFile(SCALE_POOL));
    expect(all.ok && all.scale.notes.length).toBe(SCALE_POOL);
    expect(parseScala(etFile(SCALE_POOL + 1))).toEqual({ ok: false, error: 'This scale has 129 notes per period. A patch\'s custom scales hold 128 notes together, so it cannot be imported.' });
    expect(parseScala(etFile(43), '', 28)).toEqual({ ok: false, error: 'This scale has 43 notes per period. The patch\'s custom scales hold 128 notes together, and the others use 100, so this one has room for 28. Clear or shorten another custom scale first.' });
    expect(parseScala(etFile(43), '', 0)).toMatchObject({ ok: false, error: expect.stringContaining('and the others use 128, so none are left.') });
    expect(parseScala(etFile(43), '', 43).ok).toBe(true);
  });

  it('says what is wrong with a broken file', () => {
    const err = (t: string): string => { const r = parseScala(t); return r.ok ? '' : r.error; };
    expect(err('')).toMatch(/description/);
    expect(err('name\n')).toMatch(/number of notes is missing/);
    expect(err('name\nseven\n')).toBe('Line 2 should be the number of notes, but it says “seven”.');
    expect(err('name\n0\n')).toMatch(/no notes/);
    expect(err('name\n3\n100.0\n200.0\n')).toBe('The file says it has 3 notes but lists 2.');
    expect(err('name\n2\n1/0\n2/1\n')).toBe('Line 3: “1/0” is not a pitch. Write cents with a point (701.955) or a ratio (3/2).');
    expect(err('name\n1\n-5.0\n')).toMatch(/must be above 0/);
    expect(err('name\n1\n512/1\n')).toMatch(/past the 9600 cents/);
  });

  it('a pitch as people write it: a ratio, cents with a point, a bare number by the rule asked for', () => {
    expect(parsePitch('3/2')).toBeCloseTo(701.955, 3);
    expect(parsePitch(' 2 ')).toBeCloseTo(1200, 9);
    expect(parsePitch('702', 'cents')).toBe(702);
    expect(parsePitch('100.')).toBe(100);
    expect(parsePitch('.5')).toBe(0.5);
    expect(parsePitch('abc')).toBeNull();
    expect(parsePitch('0/3')).toBeNull();
  });
});
