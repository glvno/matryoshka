// SPDX-License-Identifier: GPL-3.0-only
/** Format 82's packed settings (#1450): how one value of a module record is written, by a 2-bit code. Exact, nothing is
 * rounded. The firmware has the same (engine.c eng_val_*), its table from here (defs.h PACK_FRAC).
 *   0  the parameter's default: no byte
 *   1  one byte b: 0..158 the whole number b - 48, 159..253 PACK_FRAC[b - 159]; 255: the value follows in 4 bytes (254 unused)
 *   2  two bytes: 0 up to 1, as Q16
 *   3  three bytes: -128 up to 128, as Q16 */
import { presetStepped, type ParamDef } from './patch';

export const PACK_WHOLE_LO = -48, PACK_WHOLE_N = 159, PACK_RAW = 255;
/** the fractions a patch uses most, Q16. Frozen: a stored patch names them by their place */
export const PACK_FRAC: readonly number[] = [
  66, 131, 197, 262, 328, 380, 524, 590, 655, 786, 944, 983, 1291, 1311, 1638, 1966, 1986, 2235, 2327, 2418, 2517,
  2621, 2753, 2949, 3277, 3932, 4529, 4588, 4730, 4760, 4915, 5243, 5439, 5461, 5898, 6095, 6554, 7864, 8192, 9175,
  9830, 10486, 10923, 11796, 13107, 13271, 13653, 15073, 15729, 16056, 16384, 18350, 19661, 21627, 21823, 21845,
  22938, 23593, 24362, 24576, 25559, 26214, 29491, 30802, 32768, 34734, 35133, 35389, 36045, 36700, 37356, 38011,
  38339, 39322, 39977, 40632, 42598, 43691, 43713, 43909, 44564, 45220, 45875, 47186, 49152, 51603, 51773, 52429,
  54613, 54614, 55706, 57672, 58982, 62259, 63570,
];
const place = new Map(PACK_FRAC.map((x, i) => [x, PACK_WHOLE_N + i]));
const WHOLE_HI = PACK_WHOLE_LO + PACK_WHOLE_N - 1;

/** the bytes of the value a code marks, from the first of them (`b`; only code 1 looks at it) */
export const packBytes = (code: number, b: number): number => (code === 1 ? (b === PACK_RAW ? 5 : 1) : code);
/** Q16 value `x` of a parameter with default `d` (Q16): its code and bytes */
export function packValue(x: number, d: number): { code: number; bytes: number[] } {
  if (x === d) return { code: 0, bytes: [] };
  const whole = x >> 16;
  if (!(x & 0xffff) && whole >= PACK_WHOLE_LO && whole <= WHOLE_HI) return { code: 1, bytes: [whole - PACK_WHOLE_LO] };
  const k = place.get(x);
  if (k !== undefined) return { code: 1, bytes: [k] };
  if (x >= 0 && x < 0x10000) return { code: 2, bytes: [x & 255, x >> 8] };
  const all = [x & 255, x >> 8 & 255, x >> 16 & 255, x >>> 24];
  return whole >= -128 && whole < 128 ? { code: 3, bytes: all.slice(0, 3) } : { code: 1, bytes: [PACK_RAW, ...all] };
}
/** the value of `code` whose bytes start at b[at] (`d`: the default), Q16; null for one no writer makes */
export function unpackValue(b: ArrayLike<number>, at: number, code: number, d: number): number | null {
  if (!code) return d;
  if (code === 2) return b[at] | b[at + 1] << 8;
  if (code === 3) return (b[at] | b[at + 1] << 8 | b[at + 2] << 16) << 8 >> 8;
  if (b[at] === PACK_RAW) return b[at + 1] | b[at + 2] << 8 | b[at + 3] << 16 | b[at + 4] << 24;
  return b[at] < PACK_WHOLE_N ? (b[at] + PACK_WHOLE_LO) * 65536 : PACK_FRAC[b[at] - PACK_WHOLE_N] ?? null;
}
/** the most bytes a value of `pd` within its range takes (engine.c eng_val_room): the room a row the FM-1 can turn needs */
export function packRoom(pd: ParamDef): number {
  const lo = pd.min, hi = Math.max(pd.max, pd.top ?? pd.max);
  if (presetStepped(pd) && lo >= PACK_WHOLE_LO && hi <= WHOLE_HI) return 1;
  return lo >= 0 && hi <= 1 ? 2 : lo >= -128 && hi < 128 ? 3 : 5;
}
