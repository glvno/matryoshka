// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { capturePreset } from './device-presets';
import { compactFactory } from './factory-instrument';
import { wire } from './groove-kits';
import { parseInstrumentArchive } from './instrument-archive';
import { extractInstrument } from './instrument-extract';
import { instrumentRecord, readInstrumentRecord } from './instrument-record';
import { DEFS } from './modules';
import { addModule, newPatch } from './patch';
import { MAX_PATCH_BYTES } from './patch-limits';
import { encodePatch, withPatchCapacity } from './patchbin';
import { FM1_PRESETS } from './presets';
import { crc32, fnv32 } from './released-factory';

const text = new TextEncoder();
const id = 'u:keys', identity = fnv32(text.encode(id));
function sampler(instrument = id): Uint8Array {
  const p = newPatch(DEFS), [main, out] = p.modules;
  const [lane, voice, player, amp] = ['steps', 'alloc', 'sampler', 'vca'].map((t, k) => addModule(p, DEFS[t], 300 * k, 300));
  wire(p, main.id, 'keys', lane.id, 'keys');
  wire(p, lane.id, 'keys', voice.id, 'keys');
  wire(p, voice.id, 'pitch', player.id, 'pitch');
  wire(p, voice.id, 'gate', player.id, 'gate');
  wire(p, voice.id, 'gate', amp.id, 'cv');
  wire(p, player.id, 'out', amp.id, 'in');
  wire(p, amp.id, 'out', out.id, 'l');
  const result = extractInstrument(p, lane.id);
  if ('refusal' in result) throw new Error(result.refusal);
  const { source, kind } = result, card = source.assemblies![0];
  card.instrument = instrument;
  const sample = source.modules.find(m => m.type === 'sampler')!;
  sample.params.sample = 2;
  const preset = capturePreset(source, card, 'Two');
  sample.params.sample = 8;
  return instrumentRecord({ format: 'matryoshka-instrument', version: 1, id: instrument, revision: 7,
    name: 'Keys', kind, source, presets: [preset] });
}

type RecordEntry = { slot: number; name: string; bytes: Uint8Array; project?: boolean };
function archive(entries: RecordEntry[], extra = 0): Uint8Array {
  const bytes = new Uint8Array(entries.reduce((n, r) => n + 24 + r.bytes.length, 24 + extra));
  const view = new DataView(bytes.buffer);
  bytes.set(text.encode('MTA1'));
  let at = 20;
  for (const { slot, name, bytes: record, project } of entries) {
    bytes[(project ? 12 : 4) + (slot >> 3)] |= 1 << (slot & 7);
    view.setUint32(at, record.length, true);
    bytes.set(text.encode(name), at + 4);
    bytes.set(record, at + 24);
    at += 24 + record.length;
  }
  view.setUint32(bytes.length - 4, crc32(bytes.subarray(4, -4)), true);
  return bytes;
}

// A project envelope with one active track, a parked note and a parked lock.
// The copy command needs the host's baseline; inspection must not expand it.
function project(ref: number[], parked: number, delta = [132, 0, 0]): RecordEntry {
  const side = 12 + 11 * 16 + 20 + 22;
  const bytes = new Uint8Array(6 + side + delta.length), view = new DataView(bytes.buffer);
  bytes.set(text.encode('MTP1'));
  view.setUint16(4, side, true);
  bytes.set(text.encode('MTC1'), 6);
  ref.forEach((n, i) => view.setUint32(18 + 4 * i, n, true));
  for (const pairs of [0, 1]) {
    const at = 6 + 12 + 11 * 16 + pairs * 20;
    bytes.set([0, 1, pairs, parked ? 1 : 0], at);
    view.setUint32(at + 4, parked, true);
  }
  view.setUint32(10, crc32(bytes.subarray(14, 6 + side)), true);
  bytes.set(delta, 6 + side);
  return { slot: 1, name: 'Song', bytes, project: true };
}

const keys = { slot: 63, name: 'Keys', bytes: sampler() };
const graphStart = 13 + id.length + keys.name.length;
const graphLength = new DataView(keys.bytes.buffer).getUint16(8, true);
const active = [identity, 7, fnv32(keys.bytes.subarray(graphStart, graphStart + graphLength)), 1];
const setItem = vi.fn();
beforeEach(() => { vi.stubGlobal('localStorage', { getItem: () => null, setItem }); });
afterEach(() => { vi.unstubAllGlobals(); });

describe('protected instrument archives', () => {
  it('extracts exact record readbacks after a project, retaining presets and listing each needed sample once', () => {
    const other = { slot: 34, name: 'Keys', bytes: sampler('u:other') };
    const data = archive([project(active, fnv32(text.encode('u:other'))), other, keys]);
    const padded = new Uint8Array(data.length + 5);
    padded.set(data, 3);
    const input = padded.subarray(3, -2);
    expect(parseInstrumentArchive(input)).toEqual({
      projects: [{ slot: 1, name: 'Song' }], samples: [2, 8],
      instruments: [other, keys].map(({ slot, bytes }) => ({ slot, ...readInstrumentRecord(bytes) })),
    });
    expect(input).toEqual(data);
    expect(setItem).not.toHaveBeenCalled();
  });

  it('binds factory references to the reset slot and compiled graph, without an archived instrument', () => {
    const name = 'Silver Box', slot = Object.keys(FM1_PRESETS).indexOf(name);
    const hash = withPatchCapacity(true, () => fnv32(encodePatch(compactFactory(FM1_PRESETS[name]()), true, 0, 1)));
    expect(parseInstrumentArchive(archive([project([slot + 1, 0, hash, 0], 0)])).projects).toEqual([{ slot: 1, name: 'Song' }]);
    expect(() => parseInstrumentArchive(archive([project([slot + 1, 0, hash ^ 1, 0], 0)]))).toThrow(/revision/);
  });

  it('refuses missing active and parked dependencies, obsolete revisions and different source graphs', () => {
    for (const [ref, parked] of [
      [[identity + 1, 7, active[2], 1], identity], [[identity, 8, active[2], 1], identity],
      [[identity, 7, active[2] ^ 1, 1], identity], [active, identity + 1],
    ] as const) {
      expect(() => parseInstrumentArchive(archive([project([...ref], parked), keys]))).toThrow(/missing/);
    }
    expect(() => parseInstrumentArchive(archive([{ ...keys, slot: 0 }, keys]))).toThrow(/identity/);
  });

  it('checks both checksums, even when the outer checksum has been repaired', () => {
    const song = project(active, identity), data = archive([song, keys]);
    data[24] ^= 1;
    expect(() => parseInstrumentArchive(data)).toThrow(/checksum/);
    song.bytes[14] ^= 1;
    expect(() => parseInstrumentArchive(archive([song, keys]))).toThrow(/damaged/);
  });

  it('rejects truncated, mismatched, overlapping and trailing records', () => {
    const data = archive([keys]), overlap = archive([keys]);
    overlap[19] |= 128;
    new DataView(overlap.buffer).setUint32(overlap.length - 4, crc32(overlap.subarray(4, -4)), true);
    for (const bytes of [data.subarray(0, 23), data.subarray(0, -1), overlap, archive([keys], 1),
      archive([{ ...keys, name: 'Other' }]), archive([{ ...keys, project: true }]),
      archive([{ ...keys, bytes: keys.bytes.subarray(0, -1) }]), archive([{ ...keys, bytes: new Uint8Array(MAX_PATCH_BYTES + 1) }])]) {
      expect(() => parseInstrumentArchive(bytes)).toThrow();
    }
  });

  it('rejects malformed parked events and truncated or oversized delta commands', () => {
    for (const delta of [[], [7, 1], [132, 0], [132, 255, 255], [128, 0, 0], Array(60).fill([255, 0, 0]).flat()]) {
      expect(() => parseInstrumentArchive(archive([project(active, identity, delta), keys]))).toThrow(/damaged/);
    }
    for (const [offset, value] of [[0, 11], [1, 64], [2, 7], [2, 2], [3, 2]]) {
      const song = project(active, identity);
      song.bytes[6 + 12 + 11 * 16 + 20 + offset] = value;
      new DataView(song.bytes.buffer).setUint32(10, crc32(song.bytes.subarray(14, -3)), true);
      expect(() => parseInstrumentArchive(archive([song, keys]))).toThrow(/damaged/);
    }
  });
});
