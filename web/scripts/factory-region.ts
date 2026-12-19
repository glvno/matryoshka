// SPDX-License-Identifier: GPL-3.0-only
// The factory content's images (#915, D-1020), in the layout firmware/src/factory.c reads: the factory patches, the
// factory engines' presets, the factory drum patterns, the released factory sets and the released copies; layout 5 adds
// the built-in factory effects (#1546) where the older layouts kept the empty migrations' section (firmware 1.10 to 1.28
// read migrations from its own tier, D-865). export-defs.ts
// writes two: the firmware tier (firmware/src/factory_tier.h FC_TIER, compiled in: the patches of FIRMWARE_TIER in
// web/src/factory-tiers.ts) and the factory region's image (web/public/firmware/matryoshka-factory.bin,
// which the editor's Flash tab and tools/fm1_install.py install into the FM-1's 18 sectors at 0xEA000: the other factory
// patches, every factory engine preset, the drum patterns, and any firmware-tier patch fixed since, which replaces the
// built-in copy when its revision is newer). Layout 4 is for firmware whose kit cards hold their DRUMS track (#1202 K2,
// D-1062) and that has no demo sets (#1202 G8): header bytes 60..61 are spare (0). A firmware that reads only layout 2
// (1.25) or 1 (1.24.x) keeps its image in web/public/firmware/factory/ (D-1020); layouts 2 and 3 end the body with the
// demo sets (header bytes 60..61: their length), which layout 4's firmware ignores. Layout 5 (1.34, D-1682) is layout 4
// whose preset entries keep the high bits of their values' count in byte 14 (spare, 0, before): a factory preset holds up
// to PRESET_VALUES; 1.30 .. 1.33 read layout 4 alone and keep v1.33.0's v28 image. A layout 5 image may end with the
// boot logo (1.35: tools/gen_splash.py's web/scripts/splash-logo.bin, after the 16 zero bytes; header bytes 60..61 its
// length, 0 none), which firmware before 1.35 never reads (firmware/src/factory.c fc_logo, splash.c). Layout 6 (1.36,
// D-1703) is layout 5 whose patches are coded with factory-coder.ts (firmware/src/mc_unpack.h) instead of LZ and whose
// patch records grow to 40 bytes: bytes 36..39 hold the CRC-32 of what a factory slot keeps of the patch (restCrc), which
// a load compares instead of decoding (firmware/src/fm1_save.h fs_factory); 1.34 and 1.35 read layout 5 alone, refuse a
// layout 6 region as newer and keep v1.35.0's v30 image.
// From 1.36 the HELP sections (help-section.ts: the controls sheet's and the GUIDE's words, D-1466) come between those
// zero bytes and the logo; firmware before 1.36 never reads them. From 1.37 (flash plan C) the region also lists the
// released sets and copies of the firmware tier's patches, named after its copies (`others`), and the tier lists none:
// they are read only with a region (firmware/src/main.c factory_sync). Layout 7 (1.38, D-1705) is layout 6 whose presets
// are kept as each family's value tables and choices with their names shared (presetSection) and whose built-in effects
// are coded with factory-coder.ts instead of LZ; 1.36 and 1.37 read layouts up to 6, refuse a layout 7 region as newer and
// keep v1.37.0's v31 image. A layout 7 image may also carry the radio section (radio-section.ts: the Bluetooth radio's
// start-up program, 1.38, D-1374), 4-aligned, between those zero bytes and the HELP sections; outside the set's
// fingerprint, as the HELP sections and the logo are.
import { sectionCuts } from '../src/bin-parse';
import { crc32, fnv32 } from '../src/released-factory';
import { mcCheckInPlace, mcPack } from './factory-coder';

export const REGION_SIZE = 18 * 0x1000;
export const HEADER = 64;
export const MAGIC = 0x3143464d;            // "MFC1"
export const LAYOUT = 7;
export const EFFECT_CAP = 2048;             // the buffer the FM-1 decodes a built-in effect into in place (drawer.c DRW_REC_MAX)
export const PRESET_VALUES = 351;           // a factory preset's values at most (factory.c FC_VALUES, presetstore.c PS_MAXV)
export const TIER_SET = 0xffffff;           // the factory set of a bank written from the firmware tier alone (factory.c FC_TIER_SET)
export const UNPACK_CAP = 3840;             // the buffer the FM-1 unpacks a patch into in place (proto.c M1_PATCH_MAX)
export const PATCH_REC = 40;                // a patch record's bytes (layouts 1..5: 36, patchRec)
export const KIND_REGION = 0, KIND_TIER = 1; // header byte 57: what the image is for (factory.c FC_KIND_*)
export const STRUCT_PRESETS = 32;           // presets of one structure at most (factory.c FC_STRUCT_PRESETS, pages_ui.c pr_list)
export const PATTERN_NOTES = 32;            // a pattern's note words at most (factory.c FC_NOTES)
export const PATCHES = 64;                  // patches at most (the bank's masks)
const NAME = 20, PNAME = 16;

/** `revision`: the content version of the copy (default the image's): a region record named as a firmware-tier patch
 *  replaces the built-in copy when its revision is higher */
export interface RegionPatch { name: string; binary: Uint8Array; slot: number; revision?: number }
/** a factory patch as a release wrote it (web/scripts/released-factory.json, legacy-factory.ts): its name, length, FNV-1a
 *  and CRC-32 (8 hex digits each) */
export interface ReleasedCopy { name: string; len: number; fnv: string; crc: string }
/** an image's released copy: one of its patches (`patch`, the image's index) as a release wrote it, unlike today's */
export interface ImageCopy { patch: number; len: number; fnv: number; crc: number }
export interface RegionPreset { structure: string; name: string; values: number[] }   // values in Q16
export interface RegionPattern { identity: number; structure: string; name: string; notes: number[]; len: number; rate: number; swing: number; dir: number; gate: number }
export interface RegionInput {
  kind: number;
  set: number;
  version: number;
  patches: RegionPatch[];
  presets: RegionPreset[];
  patterns: RegionPattern[];
  released: { set: number; has: bigint }[];
  copies: ImageCopy[];
  /** factory patches the image does not hold whose released sets and copies it lists all the same (1.37, flash plan C:
   *  the firmware tier's), by name: in the sets' bits and the copies' patch indexes they come after the image's own
   *  patches, and their names follow the copies (see layout) */
  others?: RegionPatch[];
  /** the least format the header names (default: none), so firmware older than it refuses the image (factory.c FC_NEWER)
   *  and the editor offers that firmware its frozen set instead (D-1020) */
  minFormat?: number;
  /** the boot logo's section (tools/gen_splash.py), the image's last bytes (header bytes 60..61: its length) */
  logo?: Uint8Array;
  /** HELP sections (help-section.ts helpSection, each with its trailer), before the logo, the newest last */
  help?: Uint8Array[];
  /** the radio section (radio-section.ts radioSection, with its trailer), 4-aligned before the HELP sections (D-1374) */
  radio?: Uint8Array;
  /** the built-in factory effects (layout 5, #1546): their EFD1 records (src/effect-def.ts), each packed, in the section
   *  of the migrations before (header bytes 30..31 count them, 52..55 its offset) */
  effects?: Uint8Array[];
}

/** CRC-16/CCITT-FALSE, from `c` (proto.c m1_crc16 starts at 0xFFFF) */
export function crc16(data: ArrayLike<number>, c = 0xffff): number {
  for (let i = 0; i < data.length; i++) {
    c ^= data[i] << 8;
    for (let k = 0; k < 8; k++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xffff : (c << 1) & 0xffff;
  }
  return c;
}

/** a patch's fingerprint as released-factory.json keeps it: its length, FNV-1a and CRC-32 */
export function copyFingerprint(b: Uint8Array): { len: number; fnv: string; crc: string } {
  return { len: b.length, fnv: fnv32(b).toString(16).padStart(8, '0'), crc: crc32(b).toString(16).padStart(8, '0') };
}

/** a patch record's bytes in an image of `layout` (factory.c fc_recsz) */
export const patchRec = (layout: number): number => layout >= 6 ? PATCH_REC : 36;

/** the CRC-32 of the bytes of factory patch `b` a factory slot holds as the patch does (firmware/src/fm1_save.h
 *  fs_rest_crc, which hashes what fs_same_rest compares): the header, its Steps sections' and pattern origins' flags
 *  cleared (byte 6 bit 4; byte 7 bits 2, 3, 5, 7), the bytes before the notes, from the device pages to the pattern
 *  origins, from the rack to the end; then those three lengths, u16 each */
export function restCrc(b: Uint8Array): number {
  const c = sectionCuts(b);
  if (!c || c[0] < 8 || c[0] > c[1] || c[1] > c[2] || c[2] > c[3] || c[3] > b.length) throw new Error('restCrc: a binary the editor does not read');
  const n = b.length, lens = [c[0], c[2] - c[1], n - c[3]];
  if (lens.some((x) => x > 0xffff)) throw new Error('restCrc: a section over 16 bits');
  return crc32([...b.subarray(0, 6), b[6] & ~16 & 255, b[7] & ~0xac & 255, ...b.subarray(8, c[0]), ...b.subarray(c[1], c[2]), ...b.subarray(c[3], n),
    ...lens.flatMap((x) => [x & 255, x >> 8])]);
}

/** an image's released copies (firmware/src/bank_upgrade.h, D-887): for each of its patches, every copy of that name a
 *  release wrote whose bytes differ from today's, in patch order. An FM-1 gives a slot that still holds one, under that
 *  name, today's patch */
export function imageCopies(patches: readonly RegionPatch[], released: readonly ReleasedCopy[]): ImageCopy[] {
  const out: ImageCopy[] = [];
  patches.forEach((p, patch) => {
    const now = copyFingerprint(p.binary), name = ascii(p.name, NAME);
    for (const c of released) {
      if (c.name !== name || (c.len === now.len && c.fnv === now.fnv && c.crc === now.crc)) continue;
      const e = { patch, len: c.len, fnv: parseInt(c.fnv, 16), crc: parseInt(c.crc, 16) };
      if (!out.some((x) => x.patch === e.patch && x.len === e.len && x.fnv === e.fnv && x.crc === e.crc)) out.push(e);
    }
  });
  return out;
}

/** the content's version, which the editor compares with the FM-1's (an update is offered when the FM-1's is lower): a
 *  released factory set's place among the released sets in release order, from 1, else one past the last released one */
export function contentVersion(set: number, sets: readonly { set: string; tags: readonly string[] }[]): number {
  const key = (tag: string): number => tag.replace(/^v/, '').split(/[.-]/).slice(0, 3).reduce((a, x) => a * 1000 + (parseInt(x, 10) || 0), 0);
  const order = [...sets].sort((a, b) => key(a.tags[0]) - key(b.tags[0]));
  const at = order.findIndex((s) => parseInt(s.set, 16) === set);
  return at >= 0 ? at + 1 : order.length + 1;
}

/** the update loader's test for an update record (firmware/loader/ldr_record.h ldr_is_record): the 80 bytes at a sector's
 *  offset 0xF00 */
export function looksLikeRecord(r: ArrayLike<number>): boolean {
  let c = 0;
  for (let i = 2; i < 80; i++) {
    c ^= r[i] << 8;
    for (let k = 0; k < 8; k++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xffff : (c << 1) & 0xffff;
  }
  const crc = r[0] | r[1] << 8;
  return (r[6] | r[7] << 8) === 0x5441 && crc !== 0 && crc === c;
}

class Writer {
  bytes: number[] = [];
  get at(): number { return this.bytes.length; }
  u8(v: number): void { this.bytes.push(v & 0xff); }
  u16(v: number): void { this.u8(v); this.u8(v >> 8); }
  u32(v: number): void { this.u16(v & 0xffff); this.u16(v >>> 16); }
  raw(b: ArrayLike<number>): void { for (let i = 0; i < b.length; i++) this.u8(b[i]); }
  text(s: string, n: number): void { for (let i = 0; i < n; i++) this.u8(i < s.length ? s.charCodeAt(i) : 0); }
  set16(at: number, v: number): void { this.bytes[at] = v & 0xff; this.bytes[at + 1] = v >> 8 & 0xff; }
  set32(at: number, v: number): void { this.set16(at, v & 0xffff); this.set16(at + 2, v >>> 16); }
}

const ascii = (s: string, n: number): string => s.toUpperCase().replace(/[^ -~]/g, '').replace(/"/g, '').slice(0, n);

/** bits written low first, from each byte's bit 0 (factory.c fc_bits reads them) */
class BitWriter {
  bytes: number[] = [];
  private n = 0;
  put(v: number, k: number): void {
    for (let i = 0; i < k; i++, this.n++) {
      if (!(this.n & 7)) this.bytes.push(0);
      if (v >>> i & 1) this.bytes[this.n >> 3] |= 1 << (this.n & 7);
    }
  }
  /** m >= 1 as factory.c fc_gamma reads it: z zero bits, a one, then m's low z bits (z = floor(log2 m)) */
  gamma(m: number): void {
    const z = 31 - Math.clz32(m);
    this.put(0, z);
    this.put(1, 1);
    this.put(m - (1 << z), z);
  }
}

/** the bits that pick one of m values (factory.c fc_width) */
export const choiceWidth = (m: number): number => m <= 1 ? 0 : 32 - Math.clz32(m - 1);

/** the names' bytes: each name once, NUL ended, a name that ends another one pointing into it; and each name's offset in
 *  them */
function namePool(names: string[]): { bytes: number[]; at: Map<string, number> } {
  let pool = '';
  const at = new Map<string, number>();
  for (const s of [...new Set(names)].sort((a, b) => b.length - a.length || (a < b ? -1 : a > b ? 1 : 0))) {
    const i = pool.indexOf(`${s}\0`);
    if (i >= 0) at.set(s, i);
    else { at.set(s, pool.length); pool += `${s}\0`; }
  }
  return { bytes: [...pool].map((c) => c.charCodeAt(0)), at };
}

/** the presets section (layout 7, D-1705; firmware/src/factory.c fc_preset_*): the presets in runs of one structure and one
 *  count of values, its family; per family the values each row takes (its table: dictionary indexes, `bits` each) and per
 *  preset which of them each row holds (its choices); the names, each kept once. Offsets from the section's start:
 *    u16 families, u16 spare (0);
 *    16 bytes a family, in the presets' order: u32 structure, u8 presets, u8 spare, u16 values per preset, u16 offset of
 *      its table, u16 offset of its choices, u16 a preset's choice bits, u16 CRC-16 of its table and choices;
 *    u16 a preset: the offset of its name (NUL ended);
 *    per family its table, then its choices; then the names.
 *  A table is bits, low first: per row, how many values it takes (m, 1..32, fc_gamma's code), then those m dictionary
 *  indexes. A preset's choices are the family's choice bits from its index in the family times their count: per row of
 *  more than one value, in row order, the value's place in the row's list (choiceWidth(m) bits). */
function presetSection(presets: RegionPreset[]): { bytes: number[]; dict: number[]; bits: number } {
  const dict = [...new Set(presets.flatMap((p) => p.values))];
  const index = new Map(dict.map((v, i) => [v, i]));
  const bits = Math.max(1, Math.ceil(Math.log2(Math.max(2, dict.length))));
  if (bits > 16) throw new Error('the factory preset values outgrow a 16-bit dictionary index');
  const perStructure = new Map<string, number>();
  for (const p of presets) perStructure.set(p.structure, (perStructure.get(p.structure) ?? 0) + 1);
  for (const [s, n] of perStructure) if (n > STRUCT_PRESETS) throw new Error(`structure ${s} has ${n} factory presets, over ${STRUCT_PRESETS}`);
  const fams: { structure: number; n: number; first: number; count: number }[] = [];
  presets.forEach((p, i) => {
    if (p.values.length > PRESET_VALUES) throw new Error(`${p.name}: ${p.values.length} values, a factory preset holds ${PRESET_VALUES}`);
    const structure = parseInt(p.structure, 16) >>> 0, f = fams[fams.length - 1];
    if (f && f.structure === structure && f.n === p.values.length) f.count++;
    else fams.push({ structure, n: p.values.length, first: i, count: 1 });
  });
  if (!presets.length) return { bytes: [], dict, bits };   // (the firmware tier's: never read, fc_npresets)
  const names = presets.map((p) => ascii(p.name, PNAME));
  const pool = namePool(names);
  const w = new Writer();
  w.u16(fams.length);
  w.u16(0);
  const famAt = w.at;
  w.raw(new Array(16 * fams.length).fill(0));
  const nameAt = w.at;
  w.raw(new Array(2 * presets.length).fill(0));
  fams.forEach((f, j) => {
    const idx = presets.slice(f.first, f.first + f.count).map((p) => p.values.map((v) => index.get(v)!));
    const t = new BitWriter(), c = new BitWriter();
    const lists = Array.from({ length: f.n }, (_, r) => [...new Set(idx.map((x) => x[r]))]);
    for (const list of lists) {
      t.gamma(list.length);
      for (const v of list) t.put(v, bits);
    }
    const width = lists.reduce((a, list) => a + choiceWidth(list.length), 0);
    for (const x of idx) lists.forEach((list, r) => c.put(list.indexOf(x[r]), choiceWidth(list.length)));
    const table = w.at;
    w.raw(t.bytes);
    const choices = w.at;
    w.raw(c.bytes);
    if (w.at > 0xffff) throw new Error('the factory presets outgrow their 16-bit offsets');
    const e = famAt + 16 * j;
    w.set32(e, f.structure);
    w.bytes[e + 4] = f.count;
    w.set16(e + 6, f.n);
    w.set16(e + 8, table);
    w.set16(e + 10, choices);
    w.set16(e + 12, width);
    w.set16(e + 14, crc16(w.bytes.slice(table)));
  });
  const base = w.at;
  w.raw(pool.bytes);
  if (w.at > 0xffff) throw new Error('the factory presets outgrow their 16-bit offsets');
  names.forEach((s, i) => w.set16(nameAt + 2 * i, base + pool.at.get(s)!));
  return { bytes: w.bytes, dict, bits };
}

/** the presets of an image of layout 7 (presetSection), for the tools and tests: each one's structure (8 hex digits), name
 *  and values (Q16, from the dictionary) */
export function readPresets(img: Uint8Array): RegionPreset[] {
  const h = new DataView(img.buffer, img.byteOffset, img.length);
  const at = h.getUint32(36, true), dict = h.getUint32(40, true), bits = img[56], count = h.getUint16(22, true);
  const out: RegionPreset[] = [];
  if (!count) return out;
  const reader = (off: number): { get(k: number): number; gamma(): number } => {
    let n = off * 8;
    const get = (k: number): number => {
      let v = 0;
      for (let i = 0; i < k; i++, n++) v |= (img[n >> 3] >> (n & 7) & 1) << i;
      return v >>> 0;
    };
    return { get, gamma: () => { let z = 0; while (!get(1)) z++; return (1 << z) + get(z); } };
  };
  for (let j = 0, k = 0; j < h.getUint16(at, true); j++) {
    const e = at + 4 + 16 * j, f = img[e + 4], n = h.getUint16(e + 6, true), width = h.getUint16(e + 12, true);
    const t = reader(at + h.getUint16(e + 8, true));
    const lists = Array.from({ length: n }, () => Array.from({ length: t.gamma() }, () => t.get(bits)));
    for (let p = 0; p < f; p++, k++) {
      const c = reader(at + h.getUint16(e + 10, true));
      c.get(p * width);
      const name = at + h.getUint16(at + 4 + 16 * h.getUint16(at, true) + 2 * k, true);
      out.push({
        structure: h.getUint32(e, true).toString(16).padStart(8, '0'),
        name: String.fromCharCode(...img.subarray(name, img.indexOf(0, name))),
        values: lists.map((list) => h.getInt32(dict + 4 * list[c.get(choiceWidth(list.length))], true)),
      });
    }
  }
  if (out.length !== count) throw new Error(`readPresets: ${out.length} presets, the header says ${count}`);
  return out;
}

/** the patterns section: 24 bytes a pattern, then the note words, each run kept once, then the names, each kept once (a
 *  name may end another, namePool). Every entry points at its notes and name by offset (factory.c fc_pattern), so patterns
 *  that share them read the same as with copies of their own */
function patternSection(patterns: RegionPattern[]): number[] {
  const w = new Writer();
  w.raw(new Array(24 * patterns.length).fill(0));
  const runs = new Map<string, number>();
  const names = patterns.map((p) => ascii(p.name, PNAME));
  const pool = namePool(names);
  patterns.forEach((p, i) => {
    if (p.notes.length > PATTERN_NOTES) throw new Error(`pattern ${p.name}: ${p.notes.length} notes, over ${PATTERN_NOTES}`);
    const e = 24 * i;
    const nb: number[] = [];
    for (const n of p.notes) nb.push(n & 0xff, n >>> 8 & 0xff, n >>> 16 & 0xff, n >>> 24 & 0xff);
    const key = nb.join(',');
    let notes = runs.get(key);
    if (notes === undefined) { notes = w.at; runs.set(key, notes); w.raw(nb); }
    w.set32(e, p.identity >>> 0);
    w.set32(e + 4, parseInt(p.structure, 16));
    w.set16(e + 8, notes);
    w.bytes[e + 10] = p.notes.length;
    w.bytes[e + 11] = p.len;
    w.bytes[e + 12] = p.rate;
    w.bytes[e + 13] = p.swing;
    w.bytes[e + 14] = p.dir;
    w.set32(e + 16, p.gate | 0);
    w.set16(e + 22, crc16(nb));
  });
  const base = w.at;
  w.raw(pool.bytes);
  if (w.at > 0xffff) throw new Error('the factory patterns outgrow their 16-bit offsets');
  names.forEach((name, i) => w.set16(24 * i + 20, base + pool.at.get(name)!));
  return w.bytes;
}

/** the image (header and body, its length a multiple of nothing in particular: the bytes to write from the region's start).
 *  `pad` bytes go before the patch data; build() raises it until no sector looks like an update record */
function layout(input: RegionInput, pad: number): Uint8Array {
  if (input.patches.length > PATCHES) throw new Error(`${input.patches.length} factory patches, over ${PATCHES}`);
  const w = new Writer();
  w.raw(new Array(HEADER).fill(0xff));
  const patchDir = w.at;
  w.raw(new Array(PATCH_REC * input.patches.length).fill(0));
  w.raw(new Array(pad).fill(0));
  let format = input.minFormat ?? 0;
  input.patches.forEach((p, i) => {
    const z = mcPack(p.binary);
    mcCheckInPlace(z, p.binary, UNPACK_CAP);
    // (the region's format is its newest patch's, or minFormat when higher, and firmware older than it refuses the whole
    // region, factory.c FC_NEWER: each binary keeps its lowest format, D-281, so the patches alone keep the set at 66)
    format = Math.max(format, p.binary[1]);
    const e = patchDir + PATCH_REC * i, at = w.at;
    w.raw(z);
    for (let k = 0; k < NAME; k++) w.bytes[e + k] = k < ascii(p.name, NAME).length ? ascii(p.name, NAME).charCodeAt(k) : 0;
    w.set32(e + 20, at);
    w.set16(e + 24, z.length);
    w.set16(e + 26, p.binary.length);
    w.set16(e + 28, crc16(z));
    w.set16(e + 30, p.slot);
    w.set16(e + 32, p.revision ?? input.version);
  });
  const ps = presetSection(input.presets);
  const preset = w.at;
  w.raw(ps.bytes);
  const dict = w.at;
  for (const v of ps.dict) w.u32(v >>> 0);
  const pattern = w.at;
  w.raw(patternSection(input.patterns));
  const released = w.at;
  for (const r of input.released) { w.u32(r.set); w.u32(Number(r.has & 0xffffffffn)); w.u32(Number(r.has >> 32n)); }
  // the released copies right after the released sets (header bytes 58..59 count them; a firmware before them reads
  // neither): 12 bytes each
  const others = input.others ?? [];
  if (input.patches.length + others.length > PATCHES) throw new Error(`${input.patches.length} patches and ${others.length} others, over ${PATCHES}`);
  for (const c of input.copies) {
    if (c.patch >= input.patches.length + others.length || c.len > UNPACK_CAP) throw new Error(`released copy of patch ${c.patch}: out of range`);
    w.u32(c.fnv >>> 0); w.u32(c.crc >>> 0); w.u16(c.len); w.u8(c.patch); w.u8(0);
  }
  // the others' names (1.37, factory.c fc_others) right after the copies: u16 their count, then 20 bytes each. A firmware
  // before them reads neither: it takes no set bit and no copy past its image's own patches. Every image before them has
  // the built-in effects right after the copies, so a gap there is this section
  if (others.length) {
    w.u16(others.length);
    for (const p of others) w.text(ascii(p.name, NAME), NAME);
  }
  // the built-in effects (layout 5, #1546; firmware/src/factory.c fc_effect), where layouts 1..4 kept the (empty)
  // migrations: 12 bytes each, u32 structure (the record's bytes 4..7), u32 offset of its coded bytes (from the image's
  // start), u16 coded length, u16 length; then the coded bytes (layout 7: factory-coder.ts, decoded in place in the
  // drawer's record buffer, EFFECT_CAP; LZ before)
  const fx = w.at;
  const effects = input.effects ?? [];
  w.raw(new Array(12 * effects.length).fill(0));
  effects.forEach((r, i) => {
    const z = mcPack(r), at = w.at;
    mcCheckInPlace(z, r, EFFECT_CAP);
    w.raw(z);
    w.set32(fx + 12 * i, new DataView(r.buffer, r.byteOffset, r.length).getUint32(4, true));
    w.set32(fx + 12 * i + 4, at);
    w.set16(fx + 12 * i + 8, z.length);
    w.set16(fx + 12 * i + 10, r.length);
  });
  w.raw(new Array(PNAME).fill(0));          // (so a name read whole, 16 bytes, never runs past the image)
  if (input.radio) {                        // (4-aligned: the firmware reads its words in place, factory.c fc_radio)
    w.raw(new Array((4 - (w.at & 3)) & 3).fill(0));
    w.raw(input.radio);
  }
  for (const s of input.help ?? []) w.raw(s);
  const logo = input.logo ?? new Uint8Array(0);
  if (logo.length > 0xffff) throw new Error(`the boot logo takes ${logo.length} bytes, its length 16 bits`);
  w.raw(logo);
  if (w.at > REGION_SIZE) throw new Error(`the factory content takes ${w.at} bytes, the region ${REGION_SIZE}`);
  // (each record's bytes 36..39, layout 6: once the content fits, so content over the region is refused as that)
  input.patches.forEach((p, i) => w.set32(patchDir + PATCH_REC * i + 36, restCrc(p.binary)));
  const out = Uint8Array.from(w.bytes);
  const len = out.length - HEADER;
  const h = new DataView(out.buffer);
  h.setUint32(0, MAGIC, true);
  out[4] = LAYOUT;
  out[5] = format;
  h.setUint16(6, input.version, true);
  h.setUint32(8, input.set & 0xffffff, true);
  h.setUint32(12, len, true);
  h.setUint32(16, crc32(out.subarray(HEADER)), true);
  [input.patches.length, input.presets.length, input.patterns.length, input.released.length, ps.dict.length, effects.length]
    .forEach((n, i) => h.setUint16(20 + 2 * i, n, true));
  [patchDir, preset, dict, pattern, released, fx].forEach((o, i) => h.setUint32(32 + 4 * i, o, true));
  out[56] = ps.bits;
  out[57] = input.kind;
  h.setUint16(58, input.copies.length, true);
  h.setUint16(60, logo.length, true);
  h.setUint16(62, crc16(out.subarray(4, 62)), true);
  return out;
}

/** the image: header and body, at most the region's 73,728 bytes, no sector looking like an update record */
export function buildRegion(input: RegionInput): Uint8Array {
  for (let pad = 0; pad < 256; pad++) {
    const img = layout(input, pad);
    let clear = true;
    for (let s = 0xf00; s + 80 <= img.length; s += 0x1000) if (looksLikeRecord(img.subarray(s, s + 80))) clear = false;
    if (clear) return img;
  }
  throw new Error('no padding keeps the factory region clear of update records');
}

/** the header's fields, for the tools and tests (undefined: not an image) */
export function readHeader(img: Uint8Array): { layout: number; format: number; version: number; set: number; len: number; crc: number; patches: number; presets: number; patterns: number; kind: number; copies: number } | undefined {
  if (img.length < HEADER) return undefined;
  const h = new DataView(img.buffer, img.byteOffset, HEADER);
  if (h.getUint32(0, true) !== MAGIC || h.getUint16(62, true) !== crc16(img.subarray(4, 62))) return undefined;
  return {
    layout: img[4], format: img[5], version: h.getUint16(6, true), set: h.getUint32(8, true), len: h.getUint32(12, true), crc: h.getUint32(16, true),
    patches: h.getUint16(20, true), presets: h.getUint16(22, true), patterns: h.getUint16(24, true), kind: img[57], copies: h.getUint16(58, true),
  };
}

/** the released copies (the image's patch, length, FNV-1a, CRC-32), for the tools and tests */
export function readCopies(img: Uint8Array): ImageCopy[] {
  const h = new DataView(img.buffer, img.byteOffset, img.length);
  const at = h.getUint32(48, true) + 12 * h.getUint16(26, true);
  return Array.from({ length: h.getUint16(58, true) }, (_, k) => {
    const e = at + 12 * k;
    return { patch: img[e + 10], len: h.getUint16(e + 8, true), fnv: h.getUint32(e, true), crc: h.getUint32(e + 4, true) };
  });
}

/** the others' names (the patches past the image's own that its released sets and copies name; none before 1.37) */
export function readOthers(img: Uint8Array): string[] {
  const h = new DataView(img.buffer, img.byteOffset, img.length);
  const at = h.getUint32(48, true) + 12 * (h.getUint16(26, true) + h.getUint16(58, true));
  if (h.getUint32(52, true) <= at) return [];
  return Array.from({ length: h.getUint16(at, true) }, (_, k) => String.fromCharCode(...img.subarray(at + 2 + NAME * k, at + 2 + NAME * (k + 1))).replace(/\0+$/, ''));
}

/** the patch records' names, slots, revisions and (layout 6 on) rest CRCs (restCrc; 0 before), for the tools and tests */
export function readPatches(img: Uint8Array): { name: string; slot: number; revision: number; rest: number }[] {
  const h = new DataView(img.buffer, img.byteOffset, img.length);
  const at = h.getUint32(32, true), rec = patchRec(img[4]);
  return Array.from({ length: h.getUint16(20, true) }, (_, i) => {
    const e = at + rec * i;
    return { name: String.fromCharCode(...img.subarray(e, e + NAME)).replace(/\0+$/, ''), slot: h.getUint16(e + 30, true), revision: h.getUint16(e + 32, true),
      rest: rec > 36 ? h.getUint32(e + 36, true) : 0 };
  });
}
