// SPDX-License-Identifier: GPL-3.0-only
// Where a patch binary's stored pattern links section lies (format 59 and later, patchbin.ts linkRecord: u8 count, then per
// link u8 pattern index, u16 LE store id), read the way the firmware reads it (firmware/src/engine.c eng_section_at,
// eng_links_at and the walkers they take: the panel, the counted module records, the cables, format 51's morph B set, the
// fixed links and routes, then the notes, the patterns and songs, the P-locks). The module count check also reads fixed
// records before COUNTED. The Flash tab's restore of a bank backup puts a 1.26 slot's linked patterns
// back with new ids and rewrites its links to them (#1202 G8).
import { parseBinary } from './bin-parse';
import { DEFS } from './modules';
import { packBytes } from './pack';
import { MAX_MODULES, MAX_PARTS, PANEL_LABEL_KEYS, PANEL_LABEL_MAX, SHARED_TYPES, usesInstanceSeed } from './patch';
import { COPIES_1_45, COPIES_1_47, MAX_COPIES } from './patch-limits';
import { LEGACY_POLY, MAX_POLY, MAX_POLY_VOICES } from './poly';
import { FORMAT_CABLE16, FORMAT_NMOD9, NMOD9_MAX, LEGACY_CABLES, MAX_CABLES, COUNTED, FLAG_LINKS, FORMAT_1_27, FORMAT_1_33, GROUP_REC, PACKED, PACKED_BIT, PANEL_BYTES, paramsAt, PRES_ATT1, PRES_ATT2, PRES_P1, PRES_P2, PRES_SEED, PRES_KEY, recordSize, REC_STEREO, REC_TEMPLATE, SIDE_GAIN, SIDE_OFFSET, SLIM, TYPE_ORDER } from './patchbin';
import { hasMultitrack, hasNotePools, hasVoicePool, moduleCapacity, UPDATE_FOR_MULTITRACK, UPDATE_FOR_NOTE_POOLS, UPDATE_FOR_VOICE_POOL, type Info } from './protocol';
import { COUNT_ESC } from './track';
import { readTables } from './scales';

const REC_COUNT = 0x3f, PRES_ALL = 15;
const identityBits = (type: string) => (usesInstanceSeed(type) ? PRES_SEED : 0) | (type === 'steps' ? PRES_KEY : 0);
/** header byte 6's bits and byte 7's (engine.h): morph B set, fixed links (format 73: the patch's wavetables, #1473), routes,
 *  notes; cables 3, morph modules, patterns, P-locks, links */
const F6_MORPH = 1, F6_FIXED = 4, F6_ROUTES = 8, F6_NOTES = 16;
const F7_MORPH_MODULES = 2, F7_PATTERNS = 4, F7_LOCKS = 8, F7_CABLES3 = 16, F7_LINKS = FLAG_LINKS >> 8;

const typeOf = (p: Uint8Array, at: number): string | undefined => TYPE_ORDER[p[at] & 0x7f];
const npar = (type: string, v: number): number => paramsAt(type, v).length;
const maskBytes = (type: string, v: number): number => (npar(type, v) > 16 ? 4 : 2);

/** the panel section's bytes from `at` (engine.c eng_panel_bytes), 0 when cut short */
function panelBytes(p: Uint8Array, at: number): number {
  if (p[1] < SLIM) return at + PANEL_BYTES <= p.length ? PANEL_BYTES : 0;
  let n = 5;
  if (at + n > p.length || p[at + 4] >> PANEL_LABEL_KEYS.length) return 0;
  for (let i = 0; i < PANEL_LABEL_KEYS.length; i++) {
    if (!(p[at + 4] >> i & 1)) continue;
    if (at + n >= p.length || !p[at + n] || p[at + n] > PANEL_LABEL_MAX) return 0;
    n += 1 + p[at + n];
  }
  return at + n <= p.length ? n : 0;
}
const packed = (p: Uint8Array): boolean => p[1] >= PACKED && !!(p[3] & PACKED_BIT);
/** the end of the counted record's parameters (engine.c eng_rec_block) */
function paramsEnd(p: Uint8Array, at: number): number {
  const n = p[at + 1] & REC_COUNT;
  if (!packed(p)) return at + 2 + 4 * n;
  let q = at + 2 + ((n + 3) >> 2);
  for (let j = 0; j < n; j++) { const code = p[at + 2 + (j >> 2)] >> 2 * (j & 3) & 3; if (code) q += packBytes(code, p[q]); }
  return q;
}
/** where the module records start (engine.h eng_records_at), 0 when cut short */
function recordsAt(p: Uint8Array, nmod: number): number {
  const g = p[3] & ~PACKED_BIT;
  let at = 8;
  if (packed(p)) {
    for (let k = 0; k < g; k++) at += 9 + 5 * p[at + 8];
    at += g ? (nmod + 1) >> 1 : 0;
  } else at += GROUP_REC * g + (g ? nmod : 0);
  const n = panelBytes(p, at);
  return n ? at + n : 0;
}
/** the counted record at `at` is whole enough to size (engine.c eng_rec_ok) */
function recOk(p: Uint8Array, at: number): boolean {
  const type = typeOf(p, at);
  if (!type || at + 1 >= p.length) return false;
  const c = p[at + 1], inputs = !!DEFS[type].paramInputs;
  // (bit 6, REC_STEREO: format 67 on an eligible type, #1141; engine.c eng_rec_ok)
  if ((c & REC_COUNT) > npar(type, p[1]) || (c & REC_STEREO && (p[1] < FORMAT_1_27 || !DEFS[type].stereo)) || (c & REC_TEMPLATE && !inputs)) return false;
  const b = paramsEnd(p, at);
  if (!inputs || c & REC_TEMPLATE) return b <= p.length;
  return b < p.length && !(p[b] & ~(PRES_ALL | (p[1] >= FORMAT_CABLE16 ? identityBits(type) : 0)));
}
/** the counted record's size, its type byte included (engine.c eng_rec_size) */
function recSize(p: Uint8Array, at: number): number {
  const type = typeOf(p, at)!, c = p[at + 1];
  const end = paramsEnd(p, at);
  let n = end - at + (DEFS[type].data ?? 0);
  if (DEFS[type].paramInputs && !(c & REC_TEMPLATE)) {
    const pres = p[end];
    n += 1 + (pres & PRES_ATT1 ? 4 : 0) + (pres & PRES_ATT2 ? 4 : 0) + ((pres & PRES_P1 ? 1 : 0) + (pres & PRES_P2 ? 1 : 0)) * maskBytes(type, p[1]);
    n += Number(!!(pres & PRES_SEED)) + Number(!!(pres & PRES_KEY));
  }
  return n;
}
/** each module record's offset, and the records' end; null when malformed */
function records(p: Uint8Array): { at: number[]; end: number } | null {
  const wide = p[1] >= FORMAT_NMOD9, nmod = p[2] + (wide ? 255 : 0);
  if (wide && (p[1] > FORMAT_NMOD9 || nmod > NMOD9_MAX || !packed(p) || !(p[7] & F7_CABLES3))) return null;
  let r = recordsAt(p, nmod);
  if (!r) return null;
  const at: number[] = [];
  for (let i = 0; i < nmod; i++) {
    at.push(r);
    if (p[1] < COUNTED) {
      const type = typeOf(p, r);
      if (!type || r >= p.length) return null;
      r += recordSize(type, p[1]);
    } else {
      if (!recOk(p, r)) return null;
      r += recSize(p, r);
    }
  }
  return r <= p.length ? { at, end: r } : null;
}
/** Count the modules the FM-1 actually loads, including bypassed ones. The two limits are independent. */
export function needsNotePools<T>(modules: readonly T[], typeOf: (m: T) => string): boolean {
  let arps = 0, harms = 0;
  for (const m of modules) {
    const type = typeOf(m);
    if ((type === 'arp' && ++arps > 2) || (type === 'harm' && ++harms > 2)) return true;
  }
  return false;
}

/** Check both the projected groups before writing patterns and the raw records of an existing slot. */
export function voiceError(info: Info | null, groups: number, parts: (i: number) => number): string | null {
  if (groups > MAX_POLY) return `The FM-1 plays at most ${MAX_POLY} poly groups.`;
  if (groups > LEGACY_POLY && !hasVoicePool(info)) return UPDATE_FOR_VOICE_POOL;
  let total = 0;
  for (let i = 0; i < groups; i++) {
    const n = parts(i);
    if (!n || n > MAX_PARTS) return `Each poly group needs between 1 and ${MAX_PARTS} voices.`;
    total += n;
  }
  return total > MAX_POLY_VOICES ? `The FM-1 plays at most ${MAX_POLY_VOICES} voices across all poly groups.` : null;
}

/** Stereo and polyphony can need the new engine's extra copies even in a format 82 or 83 slot. */
export function copyError(info: Info | null, copies: number): string | null {
  const limit = moduleCapacity(info) > MAX_MODULES ? MAX_COPIES :
    (info?.patchFormats?.max ?? 0) >= PACKED ? COPIES_1_47 : COPIES_1_45;
  return copies > limit ? `This patch needs ${copies} module copies. This FM-1 takes up to ${limit}. Update the FM-1 firmware to send it.` : null;
}

/** A slot can be accepted for storage but fail to play. Check before restoring even its first pattern.
 *  Unreadable format 83 records still cannot be assumed to have unity levels on older firmware. */
export function missingSlotFeature(p: Uint8Array, info: Info | null): string | null {
  const compact = packed(p), groups = compact ? p[3] & ~PACKED_BIT : p[3];
  const wide = p[1] >= FORMAT_NMOD9;
  if (wide || (p[1] >= PACKED && p[2] * (groups ? MAX_PARTS : 2) > COPIES_1_47)) {
    const limit = moduleCapacity(info);
    if (wide && p[2] + 255 > limit) return `This patch has ${p[2] + 255} modules. This FM-1 takes up to ${limit}. Update the FM-1 firmware to send it.`;
    // A raw backup can bypass the writer. Check the grouped cables, high references and complete
    // record before writing any patterns, not just the low byte of the count.
    const bin = parseBinary(p);
    if (!bin) return 'This patch is damaged or uses a newer format. It was not sent.';
    let copies = 0;
    for (const m of bin.modules)
      copies += m.stereo ? 2 : m.group && !SHARED_TYPES.has(m.type) ? bin.groups[m.group - 1].parts : 1;
    const error = copyError(info, copies);
    if (error) return error;
    if (p[1] >= FORMAT_CABLE16 && !hasMultitrack(info) && bin.modules.some(m => m.seedIndex !== undefined || m.trackKey !== undefined ||
        (m.type === 'steps' && m.data.some((b, i) => i < 7 && (b & 0x80))))) return UPDATE_FOR_MULTITRACK;
    if (!hasNotePools(info) && needsNotePools(bin.modules, m => m.type)) return UPDATE_FOR_NOTE_POOLS;
    return voiceError(info, bin.groups.length, i => bin.groups[i].parts);
  }
  if (groups) {
    let at = 8;
    const error = voiceError(info, groups, () => {
      const n = p[at] & 15;
      at += compact ? 9 + 5 * p[at + 8] : GROUP_REC;
      return at <= p.length ? n : 0;
    });
    if (error) return error;
  }
  const mixer = (p.length < 2 || p[1] >= FORMAT_CABLE16) && !hasMultitrack(info);
  const pools = (!info || !hasNotePools(info)) && p[2] > 2;
  if (!mixer && !pools) return null;
  const recs = records(p);
  if (mixer && (!recs || needsMultitrack(p, recs))) return UPDATE_FOR_MULTITRACK;
  return pools && recs && needsNotePools(recs.at, at => typeOf(p, at)!) ? UPDATE_FOR_NOTE_POOLS : null;
}

/** Even with every track at 100%, a slot can carry track keys or seeds. Only the first seven name bytes carry level bits. */
function needsMultitrack(p: Uint8Array, recs: { at: number[]; end: number }): boolean {
  for (let i = 0; i < recs.at.length; i++) {
    const at = recs.at[i], type = typeOf(p, at)!;
    if (DEFS[type].paramInputs && !(p[at + 1] & REC_TEMPLATE) && (p[paramsEnd(p, at)] & (PRES_SEED | PRES_KEY))) return true;
    if (type !== 'steps') continue;
    const name = (recs.at[i + 1] ?? recs.end) - DEFS.steps.data!;
    for (let j = 0; j < 7; j++) if (p[name + j] & 0x80) return true;
  }
  return false;
}
/** the end of the cables from `at` (engine.c eng_cables_to), format 67's side section included (#1141, patchbin.ts
 * sideRecord: places ascending and under the cable count, sides 1 or 2; format 73, #1475: side 0..2 with SIDE_GAIN and
 * SIDE_OFFSET, never an entry that says nothing, each value 4 bytes after it), 0 when malformed */
function cablesTo(p: Uint8Array, at: number, nmod: number): number {
  const ncab = p[4] | p[5] << 8;
  const width = p[1] >= FORMAT_CABLE16 ? 2 : 1;
  if (ncab > (width === 2 ? MAX_CABLES : LEGACY_CABLES)) return 0;
  if (packed(p) && p[7] & F7_CABLES3) {
    const counts = at;
    let n = 0;
    at += (nmod + 1) >> 1;
    if (at > p.length || (nmod & 1 && p[at - 1] >> 4)) return 0;
    for (let i = 0; i < nmod; i++) {
      const c = p[counts + (i >> 1)] >> 4 * (i & 1) & 15;
      if (c !== 15) n += c;
      else {
        n += p[at] | (width === 2 ? p[at + 1] << 8 : 0);
        at += width;
      }
    }
    if (n !== ncab) return 0;
    for (let k = 0; k < ncab; k++) at += 2 + (p[at + 1] >> 4 === 15 ? 1 : 0) + ((p[at + 1] & 15) === 15 ? 1 : 0);
  } else if (!(p[1] >= SLIM && p[7] & F7_CABLES3)) at += (p[7] & F7_CABLES3 && p[1] < SLIM ? 3 : 4) * ncab;
  else {
    const nb = (nmod + 1) >> 1;
    if (at + nb > p.length || (nmod & 1 && p[at + nb - 1] >> 4)) return 0;
    let n = 0;
    for (let i = 0; i < nmod; i++) n += p[at + (i >> 1)] >> (4 * (i & 1)) & 15;
    if (n !== ncab) return 0;
    at += nb + 2 * ncab;
  }
  if (p[1] >= FORMAT_1_27) {
    if (at + width > p.length) return 0;
    const n = p[at] | (width === 2 ? p[at + 1] << 8 : 0), scaled = p[1] >= FORMAT_1_33;
    at += width;
    for (let k = 0, last = -1; k < n; k++) {
      if (at + width >= p.length) return 0;
      const index = p[at] | (width === 2 ? p[at + 1] << 8 : 0);
      const b = p[at + width], side = scaled ? b & 3 : b;
      if (index >= ncab || index <= last || side > 2 || (scaled ? b & ~(3 | SIDE_GAIN | SIDE_OFFSET) || !b : side < 1)) return 0;
      last = index;
      at += width + 1 + (scaled && b & SIDE_GAIN ? 4 : 0) + (scaled && b & SIDE_OFFSET ? 4 : 0);
    }
  }
  return at <= p.length ? at : 0;
}
const bits = (p: Uint8Array, at: number, n: number): number => {
  let c = 0;
  for (let k = 0; k < n; k++) c += p[at + (k >> 3)] >> (k & 7) & 1;
  return c;
};
/** the end of format 51's morph B set from `at` (engine.c eng_bset_walk), 0 when malformed */
function bsetEnd(p: Uint8Array, recs: number[], at: number): number {
  const mk = at;
  at += (recs.length + 7) >> 3;
  if (at > p.length) return 0;
  for (let i = 0; i < recs.length; i++) {
    if (!(p[mk + (i >> 3)] >> (i & 7) & 1)) continue;
    const n = p[recs[i] + 1] & REC_COUNT;
    if (at + ((n + 7) >> 3) > p.length || (n & 7 && p[at + (n >> 3)] >> (n & 7))) return 0;
    at += ((n + 7) >> 3) + 4 * bits(p, at, n);
  }
  return at <= p.length ? at : 0;
}
/** the end of a section that starts at `at` from a walker that reads it, 0 when cut short */
type End = (p: Uint8Array, at: number) => number;
const routesEnd = (recs: number[]): End => (p, at) => {
  if (at >= p.length) return 0;
  const n = p[at++];
  for (let i = 0; i < n; i++) {
    if (at + 2 > p.length || p[at] >= recs.length) return 0;
    at += 2 + maskBytes(typeOf(p, recs[p[at]])!, p[1]);
  }
  return at <= p.length ? at : 0;
};
/** a word count at `at` (track.ts COUNT_ESC, format 67): its value and bytes */
const countAt = (p: Uint8Array, at: number): [number, number] => (p[at] === COUNT_ESC ? [COUNT_ESC + p[at + 1], 2] : [p[at], 1]);
const notesEnd: End = (p, at) => {
  if (at >= p.length) return 0;
  const n = p[at++];
  for (let i = 0; i < n; i++) {
    if (at + 3 > p.length) return 0;
    const [c, b] = countAt(p, at + 1);
    at += 1 + b + 4 * c;
  }
  return at <= p.length ? at : 0;
};
const patternsEnd: End = (p, at) => {
  if (at + 3 > p.length) return 0;
  const nt = p[at + 2];
  at += 3;
  for (let t = 0; t < nt; t++) {
    if (at + 2 > p.length) return 0;
    const np = p[at + 1];
    at += 2;
    for (let k = 0; k < np; k++) {
      if (at + 1 >= p.length) return 0;
      if (p[at] === 0xff) {
        at++;
        continue;
      }
      const [n, b] = countAt(p, at);
      at += b;
      if (at + 2 > p.length) return 0;
      at += 2 + n * (p[at] & 0x80 ? 2 : 4);
    }
  }
  if (at >= p.length) return 0;
  const ns = p[at++];
  for (let k = 0; k < ns; k++) {
    if (at >= p.length) return 0;
    at += 1 + 2 * p[at];
  }
  return at <= p.length ? at : 0;
};
const locksEnd: End = (p, at) => {
  if (at >= p.length) return 0;
  const nt = p[at++];
  for (let t = 0; t < nt; t++) {
    if (at + 2 > p.length) return 0;
    let n = p[at + 1];
    at += 2;
    for (let k = 0; k < n; k++) {
      if (at >= p.length) return 0;
      at += 1 + 2 * p[at];
    }
    if (at >= p.length) return 0;
    n = p[at++];
    for (let k = 0; k < n; k++) {
      if (at + 2 > p.length) return 0;
      at += 2 + 6 * p[at + 1];
    }
  }
  return at <= p.length ? at : 0;
};

/** where binary `p`'s links section starts (it holds one: header byte 7 bit 7), 0 when it has none or is malformed or not
 *  counted (engine.c eng_links_at) */
export function linksAt(p: Uint8Array): number {
  if (p.length < 8 || p[0] !== 0xa1 || p[1] < COUNTED || !(p[7] & F7_LINKS)) return 0;
  const recs = records(p);
  if (!recs) return 0;
  let at = cablesTo(p, recs.end, recs.at.length);
  if (at && p[6] & F6_MORPH) at = bsetEnd(p, recs.at, at);
  else if (at && p[7] & F7_MORPH_MODULES) at += (recs.at.length + 7) >> 3;
  if (!at || at > p.length) return 0;
  if (p[6] & F6_FIXED && p[1] >= FORMAT_1_33) {   // (format 73: the patch's wavetables there instead, #1473; format 76: its custom scales after them, #1710)
    const w = readTables(p, at, p[1]);
    if (!w) return 0;
    at = w.end;
  } else if (p[6] & F6_FIXED) at += recs.at.length;
  const walk: [boolean, End][] = [[!!(p[6] & F6_ROUTES), routesEnd(recs.at)], [!!(p[6] & F6_NOTES), notesEnd], [!!(p[7] & F7_PATTERNS), patternsEnd], [!!(p[7] & F7_LOCKS), locksEnd]];
  for (const [has, end] of walk) if (has && !(at = end(p, at))) return 0;
  return at < p.length && at + 1 + 3 * p[at] <= p.length ? at : 0;
}

/** binary `p`'s links: [pattern index (1..63), store id] in the order it holds them; [] when it has none */
export function linksOf(p: Uint8Array): [number, number][] {
  const at = linksAt(p);
  return at ? Array.from({ length: p[at] }, (_, k): [number, number] => [p[at + 1 + 3 * k], p[at + 2 + 3 * k] | p[at + 3 + 3 * k] << 8]) : [];
}

/** binary `p` with its links' store ids renamed (`ids`: old id → new id; an id not in it stays) */
export function withLinkIds(p: Uint8Array, ids: ReadonlyMap<number, number>): Uint8Array {
  const at = linksAt(p), out = p.slice();
  if (!at) return out;
  for (let k = 0; k < p[at]; k++) {
    const o = at + 2 + 3 * k, id = ids.get(p[o] | p[o + 1] << 8);
    if (id === undefined) continue;
    out[o] = id & 0xff;
    out[o + 1] = id >> 8;
  }
  return out;
}
