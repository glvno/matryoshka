// SPDX-License-Identifier: GPL-3.0-only
// The global tuning (#1795): an offset for each of the 12 pitch classes, in octaves Q16 (65536 an octave, so 1 is about
// 0.018 cent), added where a note becomes pitch (engine.ts noteOn, modules.ts stepPitch and the Quantizer's built-in
// equal-tempered scales; engine.c note_pitch, steps_pitch, quant_find). It belongs to the device or this browser, never
// to a patch. "JI in key X" is 5-limit just intonation on root X. The MIDI Tuning Standard's scale/octave tuning, 2-byte
// real-time form, carries it to other FM-1s and synths (firmware/src/tuning.h receives and sends the same message).

/** 5-limit just intonation above the root, octaves Q16 minus equal temperament: 1/1 16/15 9/8 6/5 5/4 4/3 45/32 3/2 8/5
 *  5/3 9/5 15/8 (round(65536 x (log2 ratio - k / 12)); engine.c tuning.h JI_Q16, checked equal by tuning.test.ts) */
export const JI_Q16: readonly number[] = [0, 641, 214, 854, -747, -107, -534, 107, 747, -854, 961, -641];

/** the note names the Tuning row and GLO > SYSTEM 3/3 TUNING use for the keys */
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
