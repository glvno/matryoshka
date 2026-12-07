// SPDX-License-Identifier: GPL-3.0-only
// The factory region's radio section (D-1374, web/scripts/radio-section.ts): the Bluetooth radio's start-up program of
// firmware/hal/ble_rf_tables_v15.h, read back as firmware/src/factory.c fc_radio reads it; today's image carries it
// 4-aligned before the HELP sections, so the firmware's help walk still finds its own HELP section first.
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { crc32 } from '../scripts/factory-region';
import { helpSigs } from '../scripts/help-section';
import { RADIO_FORMAT, RADIO_HEAD, radioAt, radioSection, radioTables } from '../scripts/radio-section';

const image = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-factory.bin', import.meta.url)));

describe('the radio section (D-1374)', () => {
  it('holds the tables of ble_rf_tables_v15.h: 5,795 program bytes, 43 addresses, 128 AGC words, 52 trim fields', () => {
    const t = radioTables();
    expect([t.format, t.prog.length, t.addr.length, t.agc.length, t.fields.length]).toEqual([RADIO_FORMAT, 5795, 43, 128, 208]);
    expect(t.prog[t.prog.length - 1]).toBe(0xff);       // (the program's end mark)
  });
  it('reads back as the firmware reads it: the head\'s counts, the CRC-32 of the rest, the words little endian, the trailer', () => {
    const t = radioTables(), s = radioSection(t), v = new DataView(s.buffer), n = s.length - 4;
    expect([s[0], s[1]]).toEqual([RADIO_FORMAT, 1]);
    expect([2, 4, 6, 8, 10].map((o) => v.getUint16(o, true))).toEqual([5795, 43, 128, 208, 0]);
    expect(n).toBe(RADIO_HEAD + 4 * (43 + 128) + 208 + 5795);
    expect(v.getUint32(12, true)).toBe(crc32(s.subarray(RADIO_HEAD, n)));
    expect(v.getUint32(RADIO_HEAD, true)).toBe(t.addr[0]);
    expect(v.getUint32(RADIO_HEAD + 4 * 43, true)).toBe(t.agc[0]);
    expect(Array.from(s.subarray(n - t.prog.length, n))).toEqual(Array.from(t.prog));
    expect([v.getUint16(n, true), s[n + 2], s[n + 3]]).toEqual([n, 0x52, 0x31]);
  });
  it('is in today\'s image 4-aligned, right before its HELP section, which the firmware still finds', () => {
    const at = radioAt(image), s = radioSection();
    expect(at).toBeGreaterThan(64);
    expect(at % 4).toBe(0);
    expect(Array.from(image.subarray(at, at + s.length))).toEqual(Array.from(s));
    expect(helpSigs(image)).toHaveLength(1);
  });
  it('refuses tables of another format', () => {
    expect(() => radioSection({ ...radioTables(), format: 2 })).toThrow(/format 2/);
  });
});
