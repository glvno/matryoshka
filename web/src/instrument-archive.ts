// SPDX-License-Identifier: GPL-3.0-only
import { compactFactory } from './factory-instrument';
import { readInstrumentRecord, requiredSamples } from './instrument-record';
import { LOCK_PAIRS_MAX } from './locks';
import { MAX_PATCH_BYTES } from './patch-limits';
import { encodePatch, withPatchCapacity } from './patchbin';
import type { PortableInstrument } from './portable-instrument';
import { FM1_PRESETS } from './presets';
import { crc32, fnv32 } from './released-factory';
import { PATTERNS_MAX } from './track';

interface InstrumentArchive {
  instruments: { slot: number; instrument: PortableInstrument; exact: boolean }[];
  projects: { slot: number; name: string }[];
  samples: number[];
}

type Sources = Map<number, { revision: number; hash: number }>;
const keys = 11, companionHeader = 12 + keys * 16;
const invalid = () => new Error('The instrument archive is incomplete or damaged.');
const missing = () => new Error('A project needs an instrument or revision missing from this archive.');
const magic = (data: Uint8Array, at = 0) => String.fromCharCode(...data.subarray(at, at + 4));

// Factory references use one-based reset slots, including holes for multi-track patches.
// Match export-defs.ts's MT_PARTS, not an editable copy from the browser library.
const factory = Object.values(FM1_PRESETS);
const factoryHashes = new Map<number, number>();
function factoryHash(id: number): number {
  const cached = factoryHashes.get(id);
  if (cached !== undefined) return cached;
  const patch = factory[id - 1]?.();
  if (!patch || patch.modules.filter(m => m.type === 'steps').length !== 1) throw missing();
  const hash = withPatchCapacity(true, () => fnv32(encodePatch(compactFactory(patch), true, 0, 1)));
  factoryHashes.set(id, hash);
  return hash;
}

// mt_project.h and mt_companion.h. Inspect the envelope and references only. Only
// the host can rebuild the exact default graph and verify the expanded project.
function checkProject(data: Uint8Array, sources: Sources): void {
  if (data.length < 6 + companionHeader || magic(data) !== 'MTP1' || magic(data, 6) !== 'MTC1') throw invalid();
  const view = new DataView(data.buffer, data.byteOffset, data.length);
  const end = 6 + view.getUint16(4, true);
  const word = (at: number) => view.getUint32(at, true);
  if (end < 6 + companionHeader || end >= data.length || word(10) !== crc32(data.subarray(14, end))) throw invalid();
  let hasSource = false;
  for (let at = 6 + 12; at < 6 + companionHeader; at += 16) {
    const id = word(at), revision = word(at + 4), hash = word(at + 8), user = word(at + 12);
    if (user > 1 || (!id && (user || revision || hash))) throw invalid();
    if (!id) continue;
    hasSource = true;
    if (user) {
      const source = sources.get(id);
      if (!source || source.revision !== revision || source.hash !== hash) throw missing();
    } else if (revision || factoryHash(id) !== hash) throw missing();
  }
  // Parked notes and locks carry only the old identity, not its revision.
  for (let at = 6 + companionHeader; at < end;) {
    if (at + 4 > end) throw invalid();
    const pairs = data[at + 2], user = data[at + 3], size = pairs ? 14 + 8 * pairs : 20;
    if (data[at] >= keys || data[at + 1] >= PATTERNS_MAX || pairs > LOCK_PAIRS_MAX || user > 1 || at + size > end) throw invalid();
    const id = word(at + 4);
    if (user && !sources.has(id)) throw missing();
    if (!user && id) factoryHash(id);
    at += size;
  }
  let expanded = 0;
  for (let at = end; at < data.length;) {
    const op = data[at++], count = op < 128 ? op + 1 : op - 128 + 4;
    expanded += count;
    if (expanded > MAX_PATCH_BYTES) throw invalid();
    if (op < 128) {
      at += count;
      if (at > data.length) throw invalid();
    } else {
      if (!hasSource || at + 2 > data.length || view.getUint16(at, true) + count > MAX_PATCH_BYTES) throw invalid();
      at += 2;
    }
  }
  if (expanded < 8) throw invalid();
}

/** Inspect the protected slots of an MTA1 snapshot. No project expansion, import or writes. */
export function parseInstrumentArchive(data: Uint8Array): InstrumentArchive {
  if (data.length < 24 || data.length > 24 + 64 * (24 + MAX_PATCH_BYTES) || magic(data) !== 'MTA1') throw invalid();
  const view = new DataView(data.buffer, data.byteOffset, data.length), end = data.length - 4;
  if (view.getUint32(end, true) !== crc32(data.subarray(4, end))) throw new Error('The instrument archive failed its checksum.');
  const instruments: InstrumentArchive['instruments'] = [], projects: InstrumentArchive['projects'] = [];
  const sources: Sources = new Map(), samples = new Set<number>(), pending: Uint8Array[] = [];
  let at = 20;
  for (let slot = 0; slot < 64; slot++) {
    const bit = 1 << (slot & 7), index = 4 + (slot >> 3);
    const source = data[index] & bit, project = data[index + 8] & bit;
    if (!source && !project) continue;
    if ((source && project) || at + 24 > end) throw invalid();
    const length = view.getUint32(at, true);
    if (!length || length > MAX_PATCH_BYTES || at + 24 + length > end) throw invalid();
    const name = String.fromCharCode(...data.subarray(at + 4, at + 24)).replace(/\0+$/, '');
    if (/[^ -~]/.test(name)) throw invalid();
    at += 24;
    const record = data.subarray(at, at + length);
    at += length;
    if (project) {
      projects.push({ slot, name });
      pending.push(record);
      continue;
    }
    const { instrument, exact } = readInstrumentRecord(record);
    if (name !== instrument.name) throw invalid();
    // Hash the original INS1 bytes, not the reconstructed editor graph.
    const idEnd = 13 + record[10], patch = idEnd + record[12];
    const identity = fnv32(record.subarray(13, idEnd)) || 1;
    if (sources.has(identity)) throw new Error('Two instruments in this archive have the same identity.');
    const patchLength = record[8] | (record[9] << 8);
    const hash = fnv32(record.subarray(patch, patch + patchLength));
    sources.set(identity, { revision: instrument.revision, hash });
    instruments.push({ slot, instrument, exact });
    for (const number of requiredSamples(instrument)) samples.add(number);
  }
  if (at !== end) throw invalid();
  // A project can precede its instruments in slot order.
  for (const record of pending) checkProject(record, sources);
  return { instruments, projects, samples: [...samples].sort((a, b) => a - b) };
}
