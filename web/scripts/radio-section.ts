// SPDX-License-Identifier: GPL-3.0-only
// The factory region's radio section (1.38, D-1374): the Bluetooth radio's start-up program that D-1372 ships, captured
// from M-VAVE's stock firmware V15 (w0ts/optimist at 498a3ae, firmware/hal/ble_rf_tables_v15.h, kept unchanged in this
// repository: export-defs reads its four arrays, the firmware never compiles it in). The firmware reads the section in
// place through the flash's read window (firmware/src/factory.c fc_radio, hal/fm1_xip.h) and checks its CRC-32 before
// every radio start; without it Bluetooth stays off and asks for the factory content. The section sits 4-aligned in the
// region, before the HELP sections (help-section.ts), and ends with a 4-byte trailer: u16 the section's length (without
// the trailer), 'R', '1'. The firmware walks back to it from the logo through the HELP sections' trailers. All little
// endian:
//   16 bytes: u8 the program's format (RADIO_FORMAT, the runner's), u8 the section's version (RADIO_V), u16 the program's
//     bytes, u16 addresses, u16 AGC words, u16 trim field bytes, u16 spare (0), u32 the CRC-32 of everything after it;
//   u32 per address, u32 per AGC word (both 4-aligned), the trim fields (4 bytes each), the program.
import { readFileSync } from 'node:fs';
import { crc32 } from '../src/released-factory';

export const RADIO_FORMAT = 3;          // ble_rf_tables_v15.h BLE_RF_TABLES_FORMAT: the program's opcodes the runner reads
export const RADIO_V = 1;
export const RADIO_HEAD = 16;
const MARK = [0x52, 0x31];              // 'R', '1'
const TRAILER = 4;

export interface RadioTables { format: number; prog: Uint8Array; addr: Uint32Array; agc: Uint32Array; fields: Uint8Array }

/** the four arrays of a C header in ble_rf_tables_v15.h's form */
export function parseRadioTables(src: string): RadioTables {
  const arr = (name: string): number[] => {
    const m = new RegExp(`static const uint(?:8|32)_t ${name}\\[(\\d+)\\] = \\{([^}]*)\\};`).exec(src);
    if (!m) throw new Error(`radio tables: no ${name}`);
    const v = m[2].split(',').map((s) => s.trim()).filter(Boolean).map((s) => Number.parseInt(s.replace(/u$/i, ''), s.startsWith('0x') ? 16 : 10));
    if (v.length !== Number(m[1]) || v.some((x) => !Number.isFinite(x))) throw new Error(`radio tables: ${name} holds ${v.length} values, not ${m[1]}`);
    return v;
  };
  const f = /#define BLE_RF_TABLES_FORMAT (\d+)/.exec(src);
  if (!f) throw new Error('radio tables: no BLE_RF_TABLES_FORMAT');
  return { format: Number(f[1]), prog: Uint8Array.from(arr('ble_rf_prog')), addr: Uint32Array.from(arr('ble_rf_addr')), agc: Uint32Array.from(arr('ble_rf_agc')), fields: Uint8Array.from(arr('ble_rf_fields')) };
}

/** the tables the firmware ships (firmware/hal/ble_rf_tables_v15.h) */
export function radioTables(): RadioTables {
  return parseRadioTables(readFileSync(new URL('../../firmware/hal/ble_rf_tables_v15.h', import.meta.url), 'utf8'));
}

/** the section, its trailer last; it must start 4-aligned in the region (factory-region.ts pads before it) */
export function radioSection(t: RadioTables = radioTables()): Uint8Array {
  if (t.format !== RADIO_FORMAT) throw new Error(`radio tables: format ${t.format}, the firmware runs ${RADIO_FORMAT}`);
  if (t.fields.length % 4) throw new Error('radio tables: the trim fields are 4 bytes each');
  const body = RADIO_HEAD + 4 * (t.addr.length + t.agc.length) + t.fields.length + t.prog.length;
  if (body > 0xffff) throw new Error(`radio: the section takes ${body} bytes, its length 16 bits`);
  const out = new Uint8Array(body + TRAILER), v = new DataView(out.buffer);
  out[0] = t.format;
  out[1] = RADIO_V;
  [t.prog.length, t.addr.length, t.agc.length, t.fields.length, 0].forEach((n, i) => v.setUint16(2 + 2 * i, n, true));
  let at = RADIO_HEAD;
  for (const w of [...t.addr, ...t.agc]) { v.setUint32(at, w, true); at += 4; }
  out.set(t.fields, at);
  out.set(t.prog, at + t.fields.length);
  v.setUint32(12, crc32(out.subarray(RADIO_HEAD, body)), true);
  v.setUint16(body, body, true);
  out.set(MARK, body + 2);
  return out;
}

/** where an image's radio section starts (walking back from the logo through the HELP sections, as fc_radio does), -1
 *  none */
export function radioAt(img: Uint8Array): number {
  if (img.length < 64) return -1;
  const v = new DataView(img.buffer, img.byteOffset, img.byteLength);
  let end = 64 + v.getUint32(12, true) - v.getUint16(60, true);
  for (let k = 0; k < 8 && end - TRAILER >= 64 && end <= img.length; k++) {
    const n = v.getUint16(end - TRAILER, true), start = end - TRAILER - n;
    if (start < 64) return -1;
    if (img[end - 2] === MARK[0] && img[end - 1] === MARK[1]) return start;
    if (img[end - 2] !== 0x48 || img[end - 1] !== 0x31) return -1;   // (only HELP sections lie between it and the logo)
    end = start;
  }
  return -1;
}
