// SPDX-License-Identifier: GPL-3.0-only
// Paired with firmware/src/instrument_link.h. No patch CHUNK/COMMIT, no implicit replacements.
// 0F request: op, slot (FF if none), offset u16, total u16, CRC16 u16, then up to 384 upload bytes.
// REMOVE: slot, zero offset, expected length and CRC, then expected identity and revision (u32 LE).
// 6F reply: same header (GET supplies total and CRC), status, then LIST's 64-bit mask or GET's bytes.
import { CHUNK_BYTES, crc16, frame, type Parsed } from './protocol';
import { MAX_PATCH_BYTES } from './patch-limits';
import { crc32, fnv32 } from './released-factory';

export const FEATURE35_INSTRUMENTS = 1;
export const FEATURE35_BANK_CLEAR = 4;
export const INSTRUMENT = { request: 0x0f, reply: 0x6f, list: 0, get: 1, chunk: 2, install: 3, inventory: 4, record: 5, remove: 6 } as const;
const header = 9, noSlot = 255;
const messages = {
  unsupported: 'Connect an FM-1 that supports instrument transfers.',
  invalid: 'The instrument record is incomplete or invalid.',
  duplicate: 'This instrument is already on the FM-1. No copy was replaced.',
  full: 'There is not enough free space in the FM-1 bank for this instrument.',
  flash: 'The FM-1 could not verify the saved instrument. Read the library before trying again.',
  checksum: 'The instrument did not pass the transfer checksum.',
  interrupted: 'The instrument transfer stopped. Choose Read instruments before trying again.',
  changed: 'The instrument changed. Choose Read instruments before trying again.',
  'in-use': 'The FM-1 can’t remove this sound while the open patch or a saved project needs it. Check tracks and silent events first.',
  missing: 'The instrument is no longer in that slot.',
  'missing-sample': 'Send the samples this instrument needs first.',
};
const status = ['invalid', 'duplicate', 'full', 'flash', 'checksum', 'interrupted', 'missing', 'missing-sample', 'in-use'] as const;
export class InstrumentRefused extends Error {
  constructor(readonly code: keyof typeof messages) {
    super(messages[code]);
    this.name = 'InstrumentRefused';
  }
}

export type InstrumentRequest = (frame: Uint8Array, match: (p: Parsed | null) => boolean, timeout?: number, most?: number) => Promise<Parsed>;
const u16 = (p: number[], i: number): number => p[i] | (p[i + 1] << 8);

async function exchange(request: InstrumentRequest, op: number, slot = noSlot, offset = 0, total = 0, crc = 0, part?: Uint8Array): Promise<number[]> {
  const payload = [op, slot, offset & 255, offset >> 8, total & 255, total >> 8, crc & 255, crc >> 8];
  if (part) payload.push(...part);
  const match = (p: Parsed | null): boolean => p?.cmd === INSTRUMENT.reply && p.payload.length >= header &&
    p.payload[0] === op && p.payload[1] === slot && u16(p.payload, 2) === offset;
  const wire = frame(INSTRUMENT.request, payload);
  let reply: Parsed;
  try {
    // Only readback can resolve a lost write reply. Never repeat the write.
    const write = op === INSTRUMENT.install || op === INSTRUMENT.remove;
    reply = await request(wire, match, write ? 5000 : undefined, write ? 1 : undefined);
  } catch (error) {
    if (error instanceof InstrumentRefused) throw error;
    throw new InstrumentRefused('interrupted');
  }
  const p = reply.payload;
  if (!match(reply)) throw new InstrumentRefused('invalid');
  if (op === INSTRUMENT.remove && p[8] === 2) throw new InstrumentRefused('changed');
  if (p[8]) throw new InstrumentRefused(status[p[8] - 1] ?? 'invalid');
  const firstRead = (op === INSTRUMENT.get || op === INSTRUMENT.record) && !offset;
  if (!firstRead && (u16(p, 4) !== total || u16(p, 6) !== crc)) throw new InstrumentRefused('interrupted');
  return p;
}

export async function sendInstrument(request: InstrumentRequest, bytes: Uint8Array): Promise<void> {
  if (bytes.length < 13 || bytes.length > MAX_PATCH_BYTES || String.fromCharCode(...bytes.subarray(0, 4)) !== 'INS1')
    throw new InstrumentRefused('invalid');
  const total = bytes.length, crc = crc16(bytes);
  for (let off = 0; off < total; off += CHUNK_BYTES) {
    const p = await exchange(request, INSTRUMENT.chunk, noSlot, off, total, crc, bytes.subarray(off, off + CHUNK_BYTES));
    if (p.length !== header) throw new InstrumentRefused('invalid');
  }
  const p = await exchange(request, INSTRUMENT.install, noSlot, total, total, crc);
  if (p.length !== header) throw new InstrumentRefused('invalid');
}

async function readInstrument(request: InstrumentRequest, slot: number, label?: Uint8Array): Promise<Uint8Array> {
  let bytes: Uint8Array | undefined, off = 0, crc = 0;
  do {
    const p = await exchange(request, label ? INSTRUMENT.record : INSTRUMENT.get, slot, off, bytes?.length, crc);
    const prefix = !off && label ? label.length : 0;
    if (!bytes) {
      const total = u16(p, 4);
      if (total < 13 || total > MAX_PATCH_BYTES) throw new InstrumentRefused('invalid');
      bytes = new Uint8Array(total);
      crc = u16(p, 6);
    }
    if (p.length !== header + Math.min(256, prefix + bytes.length - off)) throw new InstrumentRefused('invalid');
    if (prefix) label!.set(p.slice(header, header + prefix));
    for (let i = header + prefix; i < p.length; i++) bytes[off++] = p[i];
  } while (off < bytes.length);
  if (crc16(bytes) !== crc) throw new InstrumentRefused('checksum');
  return bytes;
}

export interface StoredInstrument { slot: number; bytes: Uint8Array }

export async function removeInstrument(request: InstrumentRequest, { slot, bytes }: StoredInstrument): Promise<void> {
  const expected = new Uint8Array(8);
  new DataView(expected.buffer).setUint32(0, fnv32(bytes.subarray(13, 13 + bytes[10])) || 1, true);
  expected.set(bytes.subarray(4, 8), 4);
  const p = await exchange(request, INSTRUMENT.remove, slot, 0, bytes.length, crc16(bytes), expected);
  if (p.length !== header) throw new InstrumentRefused('invalid');
}

export async function readInstruments(request: InstrumentRequest): Promise<StoredInstrument[]> {
  const mask = await exchange(request, INSTRUMENT.list);
  if (mask.length !== header + 8) throw new InstrumentRefused('invalid');
  const records: StoredInstrument[] = [];
  for (let slot = 0; slot < 64; slot++) {
    if (mask[header + (slot >> 3)] & (1 << (slot & 7))) records.push({ slot, bytes: await readInstrument(request, slot) });
  }
  return records;
}

/** Protected part of a bank only, not a substitute for samples, ordinary slots or settings.
 * MTA1: two 64-bit masks, then (u32 length, 20-byte name, payload) in slot order,
 * then CRC32 of everything after the magic. Matches mt_backup_test.c on the host. */
export async function readInstrumentArchive(request: InstrumentRequest): Promise<Uint8Array<ArrayBuffer>> {
  const before = await exchange(request, INSTRUMENT.inventory);
  if (before.length !== header + 24) throw new InstrumentRefused('invalid');
  const labels = new Uint8Array(64 * 20);
  const parts: Uint8Array[] = [];
  let size = 24;
  for (let s = 0; s < 64; s++) {
    const at = header + (s >> 3), bit = 1 << (s & 7);
    const source = before[at] & bit, project = before[at + 8] & bit;
    if (!source && !project) continue;
    if (source && project) throw new InstrumentRefused('invalid');
    const label = labels.subarray(parts.length * 20, (parts.length + 1) * 20);
    const data = await readInstrument(request, s, label);
    if (String.fromCharCode(...data.subarray(0, 4)) !== (source ? 'INS1' : 'MTP1')) throw new InstrumentRefused('invalid');
    parts.push(data);
    size += 24 + data.length;
  }
  const after = await exchange(request, INSTRUMENT.inventory);
  if (before.length !== after.length || before.some((b, i) => b !== after[i])) throw new InstrumentRefused('interrupted');
  const expected = u16(before, header + 20) + 65536 * u16(before, header + 22);
  if (crc32(labels.subarray(0, parts.length * 20)) !== expected) throw new InstrumentRefused('checksum');
  const file = new Uint8Array(size), view = new DataView(file.buffer);
  file.set([77, 84, 65, 49]);
  file.set(before.slice(header, header + 16), 4);
  let at = 20;
  parts.forEach((data, i) => {
    view.setUint32(at, data.length, true);
    file.set(labels.subarray(20 * i, 20 * (i + 1)), at + 4);
    file.set(data, at + 24);
    at += 24 + data.length;
  });
  view.setUint32(at, crc32(file.subarray(4, at)), true);
  return file;
}
