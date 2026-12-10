// SPDX-License-Identifier: GPL-3.0-only
// The Quantizer's scales (#1710). The built-in ones (BUILTIN_SCALES) and a patch's own, its custom scales (Patch.scales):
// up to four, each its notes in cents above the root and a period, the interval they repeat at (1200 cents an octave,
// 1901.96 a tritave, any ratio). Together they hold at most SCALE_POOL notes, shared: one scale may hold all of them.
// The Quantizer's scale choices after the built-in ones ("custom 1" .. "custom 4") read Patch.scales[0..3]. Format 76
// carries them after the custom wavetables (patchbin.ts tablesRecord, flag bit 2). Scala .scl files are read here
// (parseScala): the editor imports them, the FM-1 never sees a file.
import { readWavetables, type WaveTable } from './wt-custom';

/** a custom scale: `notes` in cents above the root, ascending, each 0 <= note < period (empty: the scale is not set),
 *  `period` in cents; `name` the editor's only (a Scala file's description: the binary does not carry it) */
export interface Scale {
  name?: string;
  period: number;
  notes: number[];
}

/** a built-in scale's degrees are in this many steps per semitone (engine.c SC_DEG: u16, so a whole octave fits) */
export const SCALE_UNIT = 4096;
const OCT = 12 * SCALE_UNIT;
const et = (...st: number[]): number[] => st.map((s) => s * SCALE_UNIT);
/** a just ratio as a degree, rounded to SCALE_UNIT (both engines play the same rounded value) */
const just = (...r: number[]): number[] => r.map((x) => Math.round(OCT * Math.log2(x)));

/** the built-in scales in their order (append only: a patch stores the index; engine.c SC_DEG / SC_AT the same), each
 *  degree in SCALE_UNIT steps above the root, the period an octave */
export const BUILTIN_SCALES: readonly { name: string; deg: readonly number[] }[] = [
  { name: 'chromatic', deg: et(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11) },
  { name: 'major', deg: et(0, 2, 4, 5, 7, 9, 11) },
  { name: 'minor', deg: et(0, 2, 3, 5, 7, 8, 10) },
  { name: 'pent maj', deg: et(0, 2, 4, 7, 9) },
  { name: 'pent min', deg: et(0, 3, 5, 7, 10) },
  { name: 'dorian', deg: et(0, 2, 3, 5, 7, 9, 10) },
  { name: 'mixolydian', deg: et(0, 2, 4, 5, 7, 9, 10) },
  { name: 'blues', deg: et(0, 3, 5, 6, 7, 10) },
  { name: 'whole', deg: et(0, 2, 4, 6, 8, 10) },
  { name: 'fifths', deg: et(0, 7) },
  { name: 'octaves', deg: et(0) },
  // (#1710, format 76: the rest of the common set)
  { name: 'phrygian', deg: et(0, 1, 3, 5, 7, 8, 10) },
  { name: 'lydian', deg: et(0, 2, 4, 6, 7, 9, 11) },
  { name: 'locrian', deg: et(0, 1, 3, 5, 6, 8, 10) },
  { name: 'harm minor', deg: et(0, 2, 3, 5, 7, 8, 11) },
  { name: 'mel minor', deg: et(0, 2, 3, 5, 7, 9, 11) },
  { name: 'just major', deg: just(1, 9 / 8, 5 / 4, 4 / 3, 3 / 2, 5 / 3, 15 / 8) },
];
/** the built-in scales of format 75 and before: an index past them needs format 76 */
export const SCALES_1_36 = 11;
/** the built-in scales */
export const SCALE_BUILTIN = BUILTIN_SCALES.length;
/** the custom scales a patch can have: the scale choices custom 1 .. custom 4 */
export const SCALE_CUSTOM_MAX = 4;
/** the notes the patch's custom scales hold together, one period each (engine.h ENG_SC_POOL): one scale may hold them all */
export const SCALE_POOL = 128;
/** a custom scale's period, cents: above 0, at most eight octaves */
export const SCALE_PERIOD_MAX = 9600;
/** cents are kept to this many steps per cent (the binary's unit: u24 hundredths) */
const CENT_STEPS = 100;
/** the custom choices of the scale row */
export const SCALE_CUSTOM_NAMES = Array.from({ length: SCALE_CUSTOM_MAX }, (_, i) => `custom ${i + 1}`);
/** the adapt scales (#1834, format 78), the scale row's last two choices, after custom 4 (a patch stores the index, so they
 *  are appended there): chromatic, each note tuned by the engine-wide chord analysis (tuning.ts adaptTable), `adapt`
 *  zero-sum, `adapt root` anchored on the Quantizer's root. They override the global tuning for what passes through */
export const SCALE_ADAPT = SCALE_BUILTIN + SCALE_CUSTOM_MAX;
export const SCALE_ADAPT_NAMES = ['adapt', 'adapt root'];
/** the scale row's last choice */
export const SCALE_TOP = SCALE_ADAPT + SCALE_ADAPT_NAMES.length - 1;
/** the notes the patch's custom scales use: all of them, or all but scale `except` (0-based) */
export const scaleNotesUsed = (scales: readonly Scale[] | undefined, except = -1): number =>
  (scales ?? []).reduce((n, t, k) => n + (k === except ? 0 : t.notes.length), 0);
/** the most notes custom scale t (0-based) can hold with the others kept: the pool less the notes they use */
export const scaleRoom = (scales: readonly Scale[] | undefined, t: number): number => SCALE_POOL - scaleNotesUsed(scales, t);

const cents = (c: number): number => Math.round(c * CENT_STEPS) / CENT_STEPS;
/** a built-in scale as cents (its degrees, its octave) */
export const builtinScale = (k: number): Scale => ({ name: BUILTIN_SCALES[k].name, period: 1200, notes: BUILTIN_SCALES[k].deg.map((d) => cents((d * 100) / SCALE_UNIT)) });

/** what scale choice `k` plays, in semitones: its degrees ascending in [0, period) and its period; a custom scale the patch
 *  has not set plays chromatic (both engines), as an adapt scale does. `et`: it is one of the equal-tempered built-in ones
 *  (or that chromatic stand-in), which follow the global tuning (#1795); just major (the last built-in), a custom scale and
 *  an adapt scale keep their own */
export function scaleSemis(k: number, tabs: readonly Scale[] | undefined): { deg: number[]; period: number; et: boolean } {
  const t = k >= SCALE_BUILTIN && k < SCALE_ADAPT ? tabs?.[k - SCALE_BUILTIN] : undefined;
  if (t?.notes.length) return { deg: t.notes.map((c) => c / 100), period: t.period / 100, et: false };
  const i = k < SCALE_BUILTIN ? k : 0;
  return { deg: BUILTIN_SCALES[i].deg.map((d) => d / SCALE_UNIT), period: 12, et: i !== SCALE_BUILTIN - 1 && k < SCALE_ADAPT };
}

/**
 * The nearest note of a scale to `s` semitones above the root: the scale repeats every `period` (deg ascending in
 * [0, period)), ties go down. engine.c quant_find the same in Q16 semitones.
 */
export function quantizeSemis(s: number, deg: readonly number[], period: number): number {
  const n = deg.length, oct = Math.floor(s / period), w = s - oct * period;
  let k = -1;
  while (k + 1 < n && deg[k + 1] <= w) k++;
  const lo = k >= 0 ? deg[k] : deg[n - 1] - period, hi = k + 1 < n ? deg[k + 1] : deg[0] + period;
  return oct * period + (w - lo <= hi - w ? lo : hi);
}

// ------------------------------------------------------------------ the root's move (format 78)

/** the orders the Quantizer's ROOT input moves the root along (its `order` row): chromatic C C# D .. B, fifths C G D A E
 *  B F# C# G# D# A# F; both come back round to C */
export const ROOT_ORDERS = ['chromatic', 'fifths'];
/** the root at place i (0..11) of an order, and the place of root i (7 is its own inverse modulo 12) */
export const orderRoot = (i: number, fifths: boolean): number => (fifths ? (i * 7) % 12 : i);

const Q16 = 65536;
/** what scale choice `k` plays as the FM-1 holds it (engine.c quant_scale): its degrees in Q16 semitones ascending in
 *  [0, per) and its period, a built-in scale's SCALE_UNIT steps times 16, a custom scale's hundredths of a cent as sc_load
 *  rounds them; `et` as scaleSemis */
export function scaleQ16(k: number, tabs: readonly Scale[] | undefined): { deg: number[]; per: number; et: boolean } {
  const t = k >= SCALE_BUILTIN && k < SCALE_ADAPT ? tabs?.[k - SCALE_BUILTIN] : undefined;
  const q = (c: number): number => Math.floor((Math.round(c * CENT_STEPS) * 4096 + 312) / 625);
  if (t?.notes.length) return { deg: t.notes.map(q), per: q(t.period), et: false };
  const i = k < SCALE_BUILTIN ? k : 0;
  return { deg: BUILTIN_SCALES[i].deg.map((d) => d * 16), per: 12 * Q16, et: i !== SCALE_BUILTIN - 1 && k < SCALE_ADAPT };
}
/** degree j of a scale on the lattice it repeats as: below 0 and from its count on, a period down or up per count */
export const degAt = (deg: readonly number[], per: number, j: number): number => {
  const o = Math.floor(j / deg.length);
  return deg[j - o * deg.length] + o * per;
};
/**
 * GLIDE's pairing (format 78, engine.c quant_pair): the shift sh that pairs degree j of one root's grid with degree j + sh
 * of another's, `delta` (Q16 semitones) higher, for the least total move over a period. It starts from the nearest guess,
 * -delta x count / per rounded, and takes single steps while one makes the total smaller, down first. So a shared note
 * pairs with itself, and only the notes the two scales do not share move (a fifth apart, the one that changes: F to F#).
 */
export function glideShift(deg: readonly number[], per: number, delta: number): number {
  const n = deg.length;
  const cost = (sh: number): number => {
    let c = 0;
    for (let j = 0; j < n; j++) c += Math.abs(delta + degAt(deg, per, j + sh) - deg[j]);
    return c;
  };
  const s0 = Math.floor((per - 2 * delta * n) / (2 * per));
  let sh = s0, best = cost(sh), c: number;
  while ((c = cost(sh - 1)) < best) { sh--; best = c; }
  if (sh === s0) while ((c = cost(sh + 1)) < best) { sh++; best = c; }
  return sh;
}

/**
 * A patch's custom scales as stored (validatePatch): at most SCALE_CUSTOM_MAX; each period in (0, SCALE_PERIOD_MAX] cents
 * (1200 when missing), its notes rounded to 0.01 cent, inside the period, sorted, each once; SCALE_POOL notes across
 * them (a scale past the pool keeps its lowest notes that fit); trailing unset scales dropped; undefined when none is set
 */
export function fixScales(raw: unknown): Scale[] | undefined {
  if (!Array.isArray(raw)) return undefined;
  let left = SCALE_POOL;
  const out: Scale[] = raw.slice(0, SCALE_CUSTOM_MAX).map((t) => {
    const x = (t ?? {}) as Partial<Scale>;
    const pr = cents(Number(x.period));
    const period = Number.isFinite(pr) && pr > 0 ? Math.min(SCALE_PERIOD_MAX, pr) : 1200;
    const ns = (Array.isArray(x.notes) ? x.notes : []).map((c) => cents(Number(c))).filter((c) => Number.isFinite(c) && c >= 0 && c < period);
    const notes = [...new Set(ns)].sort((a, b) => a - b).slice(0, left);
    left -= notes.length;
    const name = typeof x.name === 'string' ? x.name.trim().slice(0, 64) : '';
    return name && notes.length ? { name, period, notes } : { period, notes };
  });
  while (out.length && !out[out.length - 1].notes.length) out.pop();
  return out.length ? out : undefined;
}

const u24 = (v: number): number[] => [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff];
/** the scales part of format 76's tables section (patchbin.ts tablesRecord): u8 S (0..SCALE_CUSTOM_MAX), per scale u8 n
 *  (0 a scale not set; the n together at most SCALE_POOL), then with n a u24 LE period and n u24 LE notes, in hundredths
 *  of a cent */
export function scaleBytes(scales: readonly Scale[]): number[] {
  const out = [scales.length];
  for (const t of scales) {
    out.push(t.notes.length);
    if (t.notes.length) out.push(...u24(Math.round(t.period * CENT_STEPS)), ...t.notes.flatMap((c) => u24(Math.round(c * CENT_STEPS))));
  }
  return out;
}

/** the scales part read back (bin-parse.ts): the scales, null when malformed (engine.c eng_wtab_end refuses the same) */
export function readScales(b: ArrayLike<number>, at: number): { scales: Scale[]; end: number } | null {
  if (at >= b.length) return null;
  const s = b[at++];
  if (s > SCALE_CUSTOM_MAX) return null;
  const rd = (i: number): number => b[i] | (b[i + 1] << 8) | (b[i + 2] << 16);
  const scales: Scale[] = [];
  let left = SCALE_POOL;
  for (let k = 0; k < s; k++) {
    if (at >= b.length) return null;
    const n = b[at++];
    if (n > left || at + (n ? 3 * (n + 1) : 0) > b.length) return null;
    left -= n;
    if (!n) {
      scales.push({ period: 1200, notes: [] });
      continue;
    }
    const period = rd(at);
    const notes = Array.from({ length: n }, (_, i) => rd(at + 3 + 3 * i));
    if (!period || period > SCALE_PERIOD_MAX * CENT_STEPS || notes.some((c, i) => c >= period || (i > 0 && c <= notes[i - 1]))) return null;
    scales.push({ period: period / CENT_STEPS, notes: notes.map((c) => c / CENT_STEPS) });
    at += 3 * (n + 1);
  }
  return { scales, end: at };
}

/** the first format whose tables section carries the custom scales (patchbin.ts FORMAT_1_39, engine.h ENG_SCALES) */
const FORMAT_SCALES = 76;
/** the tables section of a binary of format v read back (flag bit 2 from format 73; bin-parse.ts, bin-links.ts): the
 *  wavetables, from format 76 the custom scales after them; null when malformed */
export function readTables(b: ArrayLike<number>, at: number, v: number): { tables: WaveTable[]; scales: Scale[]; end: number } | null {
  const w = readWavetables(b, at, v >= FORMAT_SCALES);
  if (!w || v < FORMAT_SCALES) return w && { tables: w.tables, scales: [], end: w.end };
  const s = readScales(b, w.end);
  return s && { tables: w.tables, scales: s.scales, end: s.end };
}

/** the arena memory the FM-1 takes for the scales (engine.c sc_load): four offsets, then per set scale its count, period
 *  and notes, a word each */
export const scaleArenaBytes = (scales: readonly Scale[] | undefined): number =>
  scales?.some((t) => t.notes.length) ? 4 * (SCALE_CUSTOM_MAX + scales.reduce((n, t) => n + (t.notes.length ? 2 + t.notes.length : 0), 0)) : 0;

// ------------------------------------------------------------------ pitches as people write them

/**
 * A pitch as cents: a ratio ("3/2", "2/1", or a whole number "2", which Scala reads as 2/1) or cents (a number with a
 * point, "701.955"). `bare` how a number without a point or a slash reads: Scala's rule is a ratio, the card's cents
 * fields take cents. null when it is neither, or a ratio is not above 0.
 */
export function parsePitch(text: string, bare: 'ratio' | 'cents' = 'ratio'): number | null {
  const t = text.trim();
  const ratio = /^(\d+)\s*\/\s*(\d+)$/.exec(t);
  if (ratio) {
    const a = Number(ratio[1]), b = Number(ratio[2]);
    return a > 0 && b > 0 ? 1200 * Math.log2(a / b) : null;
  }
  if (/^[+-]?\d+$/.test(t)) {
    if (bare === 'cents') return Number(t);
    const a = Number(t);
    return a > 0 ? 1200 * Math.log2(a) : null;
  }
  if (/^[+-]?(\d+\.\d*|\.\d+)$/.test(t)) return Number(t);
  return null;
}

/** a Scala file read: the scale, or what is wrong with the file in words a person can act on */
export type ScalaResult = { ok: true; scale: Scale; folded: number } | { ok: false; error: string };

/**
 * A Scala .scl file (https://www.huygens-fokker.org/scala/scl_format.html) as a custom scale. Lines starting with `!` are
 * comments; the first other line is the description (the scale's name; `fallback`, the file's name, when empty), the
 * next the number of pitches, then one pitch per line (cents with a point, or a ratio; anything after the first word is
 * ignored). The root, 1/1, is not listed: it is note 0. The last pitch is the period. So a file of N pitches is a scale
 * of N notes per period. A pitch outside the period is moved into it by whole periods, and one that lands on another
 * note is dropped (`folded` counts both). `room`: the notes the scale may have, the pool's free room for it (scaleRoom);
 * a scale of more is refused, saying how many fit.
 */
export function parseScala(text: string, fallback = '', room = SCALE_POOL): ScalaResult {
  const lines = text.replace(/^\uFEFF/, '').split(/\r\n|\r|\n/).map((l, i) => ({ l, i: i + 1 })).filter((x) => !x.l.startsWith('!'));
  while (lines.length && !lines[lines.length - 1].l.trim()) lines.pop();
  if (!lines.length) return { ok: false, error: 'This file has no description line: it is not a Scala .scl file.' };
  const name = lines[0].l.trim() || fallback.replace(/\.scl$/i, '');
  const countLine = lines[1];
  if (!countLine) return { ok: false, error: 'This file stops after its description: the line with the number of notes is missing.' };
  const countWord = countLine.l.trim().split(/\s+/)[0] ?? '';
  if (!/^\d+$/.test(countWord)) return { ok: false, error: `Line ${countLine.i} should be the number of notes, but it says “${countLine.l.trim()}”.` };
  const n = Number(countWord);
  if (n === 0) return { ok: false, error: 'This scale lists no notes, so there is nothing to quantize to.' };
  const rows = lines.slice(2).filter((x) => x.l.trim() !== '');
  if (rows.length < n) return { ok: false, error: `The file says it has ${n} notes but lists ${rows.length}.` };
  const pitches: number[] = [];
  for (const { l, i } of rows.slice(0, n)) {
    const word = l.trim().split(/\s+/)[0];
    const c = parsePitch(word);
    if (c === null || !Number.isFinite(c)) return { ok: false, error: `Line ${i}: “${word}” is not a pitch. Write cents with a point (701.955) or a ratio (3/2).` };
    pitches.push(c);
  }
  const period = cents(pitches[n - 1]);
  if (!(period > 0)) return { ok: false, error: `The last pitch, ${pitches[n - 1]} cents, is the period the scale repeats at, so it must be above 0.` };
  if (period > SCALE_PERIOD_MAX) return { ok: false, error: `The period, ${period} cents, is past the ${SCALE_PERIOD_MAX} cents (eight octaves) a custom scale can span.` };
  const raw = [0, ...pitches.slice(0, n - 1)];
  const inside = raw.map((c) => {
    const f = cents(c - Math.floor(c / period) * period);
    return f >= period ? 0 : f;
  });
  const notes = [...new Set(inside)].sort((a, b) => a - b);
  if (notes.length > room) {
    const has = `This scale has ${notes.length} notes per period.`;
    return {
      ok: false,
      error: room >= SCALE_POOL
        ? `${has} A patch's custom scales hold ${SCALE_POOL} notes together, so it cannot be imported.`
        : `${has} The patch's custom scales hold ${SCALE_POOL} notes together, and the others use ${SCALE_POOL - room}, so ${room ? `this one has room for ${room}` : 'none are left'}. Clear or shorten another custom scale first.`,
    };
  }
  const folded = raw.filter((c, i) => cents(c) !== inside[i]).length + (inside.length - notes.length);
  const scale: Scale = name ? { name: name.slice(0, 64), period, notes } : { period, notes };
  return { ok: true, scale, folded };
}
