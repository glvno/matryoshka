// SPDX-License-Identifier: GPL-3.0-only
// Same-layout RAM recovery experiment only. No device transport or installer.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { readSample, SAMPLE_MAX } from '../src/adpcm';
import { parseInstrumentArchive } from '../src/instrument-archive';
import { MAX_PATCH_BYTES, PATCH_HALF } from '../src/patch-limits';
import { crc16 } from '../src/protocol';
import { crc32 } from '../src/released-factory';

const stores = (7 + 13) * 4096; // user presets and pattern store, IDs intact
const u32 = (a: Uint8Array, i: number) => new DataView(a.buffer, a.byteOffset, a.length).getUint32(i, true);
function check(archive: Uint8Array, other: Uint8Array) {
  const library = parseInstrumentArchive(archive);
  const slots = new Set([...library.instruments, ...library.projects].map(r => r.slot));
  assert([...slots].every(s => s < 48));
  const samples = new Map<number, Uint8Array[]>();
  assert.equal(u32(other, 0), other.length - 4);
  assert(other.length >= 4 + stores);
  let patches = 0;
  for (let at = 4 + stores; at < other.length;) {
    const slot = other[at], kind = other[at + 1], n = other[at + 2] | other[at + 3] << 8;
    assert((slot < 48 || slot === 64) && !slots.has(slot), 'Overlapping bank records');
    slots.add(slot);
    at += 24;
    assert(n > 0 && n <= MAX_PATCH_BYTES && at + n <= other.length);
    const record = other.subarray(at, at + n);
    at += n;
    if (slot === 64) {
      assert(!kind && n === 16 && record[0] === 1 && at + 64 === other.length);
      const ext = other.subarray(at);
      if (ext[0] !== 255) {
        const end = 2 + ext[1];
        assert(end <= 62 && crc16(ext.subarray(0, end)) === (ext[end] | ext[end + 1] << 8));
      }
      at += 64;
    } else if (kind === 1) {
      const num = record[0];
      assert(n >= 16 && n <= PATCH_HALF && num >= 1 && num <= SAMPLE_MAX && record[6] <= 88);
      const pieces = samples.get(num) ?? [];
      if (pieces.length) assert.equal(u32(record, 12), u32(pieces[0], 12), 'Mixed sample writes');
      pieces.push(record);
      samples.set(num, pieces);
    } else {
      assert(!kind && record[0] === 0xa1);
      patches++;
    }
  }
  for (const pieces of samples.values()) assert(readSample(pieces.sort((a, b) => a[1] - b[1])), 'Incomplete sample');
  for (const num of library.samples) assert(samples.has(num), `Missing sample ${num}`);
  return { patches, samples: samples.size, settings: slots.has(64) };
}

// The pipe carries the exact same archive the browser reads, then the other
// stores. Save and reopen as one file with a checksum over both parts.
const exe = '../build/mt_bank_test', args = process.argv.slice(2);
const archive = readFileSync('../build/fm1-instruments.mta1');
const other = execFileSync(exe, [...args, '--capture']);
const file = Buffer.alloc(12 + archive.length + other.length);
file.write('RAM1');
file.writeUInt32LE(archive.length, 4);
file.set(archive, 8);
file.set(other, 8 + archive.length);
file.writeUInt32LE(crc32(file.subarray(0, -4)), file.length - 4);
function open(data: Buffer) {
  assert(data.length >= 12 && data.toString('ascii', 0, 4) === 'RAM1');
  assert.equal(crc32(data.subarray(0, -4)), u32(data, data.length - 4));
  const at = 8 + u32(data, 4);
  assert(at < data.length - 4);
  return check(data.subarray(8, at), data.subarray(at, -4));
}
const path = '../build/instrument-bank.ram';
writeFileSync(path, file);
const saved = readFileSync(path);
assert.deepEqual(open(saved), { patches: 1, samples: 1, settings: true });
assert.throws(() => open(saved.subarray(0, -1)));
saved[8 + archive.length + 4] ^= 1;
assert.throws(() => open(saved));
saved[8 + archive.length + 4] ^= 1;
const first = 4 + stores;
const collision = Buffer.from(other);
collision[first] = 7; // MTP1 project
assert.throws(() => check(archive, collision), /Overlapping/);
const second = first + 24 + other.readUInt16LE(first + 2) + 24 + PATCH_HALF;
const mixed = Buffer.from(other);
mixed[second + 24 + 12] ^= 1;
assert.throws(() => check(archive, mixed), /Mixed sample writes/);
execFileSync(exe, args, { input: saved.subarray(8, -4), stdio: ['pipe', 'inherit', 'inherit'] });
