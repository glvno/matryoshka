// SPDX-License-Identifier: GPL-3.0-only
// The global tuning (#1795): an offset for each of the 12 pitch classes, in octaves Q16 (65536 an octave, so 1 is about
// 0.018 cent), added where a note becomes pitch (engine.ts noteOn, modules.ts stepPitch and the Quantizer's built-in
// equal-tempered scales; engine.c note_pitch, steps_pitch, quant_find). It belongs to the device or this browser, never
// to a patch. "JI in key X" is 5-limit just intonation on root X. The MIDI Tuning Standard's scale/octave tuning, 2-byte
// real-time form, carries it to other FM-1s and synths (firmware/src/tuning.h receives and sends the same message).

/** 5-limit just intonation above the root, octaves Q16 minus equal temperament: 1/1 16/15 9/8 6/5 5/4 4/3 45/32 3/2 8/5
 *  5/3 9/5 15/8 (round(65536 x (log2 ratio - k / 12)); engine.c tuning.h JI_Q16, checked equal by tuning.test.ts) */
export const JI_Q16: readonly number[] = [0, 641, 214, 854, -747, -107, -534, 107, 747, -854, 961, -641];

/** the note names the Tuning row and GLO > SOUND > TUNING > TUNING use for the keys */
export const TUNING_KEYS: readonly string[] = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

/** equal temperament: every offset 0 */
export const EQUAL: readonly number[] = new Array(12).fill(0);

/** just intonation on `root` (0 C .. 11 B): pitch class pc gets the offset of its degree above the root */
export const jiTable = (root: number): number[] => Array.from({ length: 12 }, (_, pc) => JI_Q16[(pc - root + 12) % 12]);

/** an offset in octaves Q16 as the 2-byte form's 14-bit value: 8192 + offset x 3 / 2 (100 cents is 8192, and 65536 x 100
 *  / 1200 / 8192 = 2 / 3), rounded half away from zero, clamped to 0..16383 */
const mtsValue = (q: number): number => Math.max(0, Math.min(16383, 8192 + Math.trunc((3 * q + Math.sign(q)) / 2)));

/** the MIDI Tuning Standard scale/octave tuning, 2-byte form, real time, to every device (ID 7F) and all 16 channels:
 *  F0 7F 7F 08 09 03 7F 7F, then each pitch class C..B as two 7-bit bytes, F7 (33 bytes) */
export function mtsMessage(q16: readonly number[]): number[] {
  const m = [0xf0, 0x7f, 0x7f, 0x08, 0x09, 0x03, 0x7f, 0x7f];
  for (let pc = 0; pc < 12; pc++) {
    const v = mtsValue(q16[pc] ?? 0);
    m.push(v >> 7, v & 0x7f);
  }
  m.push(0xf7);
  return m;
}

/** the tuning the engines here play now (engine.ts takes a new one at a block's start, Engine.setTuning): modules.ts reads
 *  it where a Steps note becomes pitch and in the Quantizer, as engine.c reads its tun_q */
export const tuneQ16 = new Int16Array(12);

// ------------------------------------------------------------------ adaptive just intonation (#1834)
// Both engines find the chord that sounds (every part held, and the notes of each Steps track that plays no Drum map:
// engine.ts adBlock, engine.c ad_block) and tune it pure over its root. The global TUNING ADAPT (zero-sum: the chord's
// deviations from equal temperament average to zero) and ADAPT C..B (anchored on that key: the tonic never moves), and
// the Quantizer's adapt scales, read the same chord. The functions here are the rule both engines follow, in integers.

/** the chord shapes looked for, as 12-bit masks over the root (bit d: d semitones up), in this order: maj, min, 7, m7,
 *  maj7, dim, sus4, sus2. A chord is root x 8 + shape (0..95), -1 none yet */
export const AD_SHAPES: readonly number[] = [0x091, 0x089, 0x491, 0x489, 0x891, 0x049, 0x0a1, 0x085];
export const AD_SHAPE_NAMES: readonly string[] = ['maj', 'min', '7', 'm7', 'maj7', 'dim', 'sus4', 'sus2'];
/** each interval above a chord's root as the pure 5-limit ratio it is tuned to, octaves Q16 minus equal temperament:
 *  JI_Q16 but the tritone 64/45 (a diminished chord's fifth: two pure minor thirds less a comma, as B D F in G7) */
export const AD_PURE: readonly number[] = [0, 641, 214, 854, -747, -107, 534, 107, 747, -854, 961, -641];
/** the syntonic comma 81/80, octaves Q16: the step between a degree's two lattice places (D 10/9 or 9/8 in C) */
export const AD_COMMA = 1175;
/** blocks a new chord must lead, unchanged, before it is taken (8 x 128 frames, about 23 ms: a hand's chord lands) */
export const AD_HOLD = 8;
/** the score bonus of the chord taken while it still sounds whole: a passing note does not move it */
export const AD_BONUS = 3;
/** the glide per 128-frame block, octaves Q16: a comma in 100 ms at sample rate sr (engine.c AD_STEP) */
export const adStep = (sr: number): number => Math.round((AD_COMMA * 1280) / sr);

const rot = (m: number, r: number): number => ((m << r) | (m >> (12 - r))) & 0xfff;
const pop = (m: number): number => {
  let n = 0;
  for (; m; m &= m - 1) n++;
  return n;
};

/** the best chord in the pitch-class mask m (bit pc), or -1: each shape on each root wholly in m scores 3 per note less 2
 *  per note of m outside it, `cur` (the chord taken) AD_BONUS more; the first best in root, then shape order wins */
export function adFind(m: number, cur: number): number {
  let best = -1, bs = -100;
  for (let c = 0; c < 96; c++) {
    const t = rot(AD_SHAPES[c & 7], c >> 3);
    if ((m & t) !== t) continue;
    const s = 3 * pop(t) - 2 * pop(m & ~t) + (c === cur ? AD_BONUS : 0);
    if (s > bs) (bs = s), (best = c);
  }
  return best;
}

/** the target table for chord `chord` (root x 8 + shape, -1 none yet), octaves Q16 per pitch class: `key` -1 zero-sum,
 *  0..11 anchored on that key. Every pitch class is tuned pure over the chord's root (AD_PURE).
 *  - zero-sum: less the chord's notes' mean (rounded half up), so they average to equal temperament;
 *  - anchored: the chord sits on the key's 5-limit lattice. With the key in the chord, the key stays at 0; otherwise its
 *    root takes its just place on the key (JI_Q16) or a comma below or above it, whichever puts the chord's notes
 *    nearest their just places (ties: the just place, then below). Notes outside the chord keep their just places.
 *  No chord yet: equal temperament (zero-sum) or just intonation on the key */
export function adaptTable(chord: number, key: number, out: number[] | Int16Array = new Array<number>(12)): number[] | Int16Array {
  const ji = (d: number): number => JI_Q16[(d + 12) % 12];
  if (chord < 0) {
    for (let pc = 0; pc < 12; pc++) out[pc] = key < 0 ? 0 : ji(pc - key);
    return out;
  }
  const r = chord >> 3, t = rot(AD_SHAPES[chord & 7], r), pure = (pc: number): number => AD_PURE[(pc - r + 12) % 12];
  let s = 0;
  if (key < 0) {
    let sum = 0, n = 0;
    for (let pc = 0; pc < 12; pc++) if ((t >> pc) & 1) (sum += pure(pc)), n++;
    s = -Math.floor((2 * sum + n) / (2 * n));
  } else if ((t >> key) & 1) s = -pure(key);
  else {
    let best = -1;
    for (const m of [0, -1, 1]) {
      const c = ji(r - key) + m * AD_COMMA;
      let cost = 0;
      for (let pc = 0; pc < 12; pc++) if ((t >> pc) & 1) cost += Math.abs(pure(pc) + c - ji(pc - key));
      if (best < 0 || cost < best) (best = cost), (s = c);
    }
  }
  for (let pc = 0; pc < 12; pc++) out[pc] = key >= 0 && !((t >> pc) & 1) ? ji(pc - key) : pure(pc) + s;
  return out;
}

/** q moved toward target t by at most `step` per pitch class; d (when given) gets each move. Returns whether any moved */
export function adSlew(q: number[] | Int16Array, t: ArrayLike<number>, step: number, d?: number[]): boolean {
  let any = false;
  for (let pc = 0; pc < 12; pc++) {
    const x = Math.max(-step, Math.min(step, t[pc] - q[pc]));
    q[pc] += x;
    if (d) d[pc] = x;
    if (x) any = true;
  }
  return any;
}

/** the chord the engine found last (Engine.adBlock writes it at each block's start, before the modules run) and its glide
 *  step: the Quantizer's adapt scales read them (modules.ts quant), as engine.c's read ad.cur. want: an adapt scale ran in
 *  the last block, so the analysis runs (engine.c AD_WANT) */
export const adapt = { chord: -1, step: adStep(48000), want: false };

/** the editor's and the FM-1's TUNING choices past JI B (ui.c cfg.tun_key): 14 ADAPT (zero-sum), 15..26 ADAPT C .. B;
 *  13 is MTS (a tuning received). The engine's adapt mode is the choice less 13: 1 zero-sum, 2 + k anchored on key k */
export const TUN_ADAPT = 14;
