// SPDX-License-Identifier: GPL-3.0-only
// The binary patch read back into its sections (patchbin.ts writes it; the layout is described at the top of that file):
// the inverse of encodePatch's byte work, nothing more. It names nothing and decides nothing: patch-reader.ts turns the
// sections into a patch. Every format the encoder writes (WRITE_FLOOR .. FORMAT_NMOD9) reads; an older or newer one, a wrong
// magic or a binary that ends early is refused (null).
import { DEFS, DRUM_ROWS, PANEL_BUTTONS } from './modules';
import { packBytes, unpackValue } from './pack';
import { FLAW_NONE, highModuleAllowed, MAX_MODULES, MAX_PARTS, PANEL_LABEL_KEYS, PANEL_LABEL_MAX, TRACK_NAME_MAX, validInstanceSeed, type ParamDef } from './patch';
import {
  BYPASS_BIT, COUNTED, DEV_TABLE, FLAG_CABLES3, FLAG_DEVICES, FLAG_EXTRAS, FLAG_INPUT_MAP, FLAG_INPUTS, FLAG_LINKS, FLAG_LOCKS, FLAG_MORPH,
  FLAG_MORPH_MODULES, FLAG_NAMES, FLAG_NOTES, FLAG_PATTERN_ORIGINS, FLAG_PATTERNS, FLAG_RACK, FLAG_RANGE, FLAG_BUTTONS, FORMAT_1_23,
  FORMAT_1_27, FORMAT_1_33, FLAG_WAVETABLES, FORMAT_RACK, LABEL_RULES, MEMBER_RUN, MEMBER_WIDE, MEMBER_U16, NAMED_MODULE, NAMES_BUILT, OLD_MASKS, POLY_ROW,
  PRES_ATT1, PRES_ATT2, PRES_P1, PRES_P2, PRES_SEED, PRES_KEY, REC_STEREO, REC_TEMPLATE, ROW_MORE, SIDE_GAIN, SIDE_OFFSET, SLIM, TEXT_REF, TEXT_TYPE, TYPE_ORDER,
  typeText, FORMAT_NMOD9, NMOD9_MAX, WRITE_FLOOR, maskBytes, paramsAt, PAT_8THS, FORMAT_MOTION,
  FORMAT_CABLE16, LEGACY_CABLES, MAX_CABLES, MAX_PATCH_BYTES, PACKED, PACKED_BIT, toQ16,
} from './patchbin';
import { MAX_POLY, MAX_POLY_VOICES } from './poly';
import { COUNT_ESC, lockMotion, type SongEntry } from './track';
import { type WaveTable } from './wt-custom';
import { readTables, type Scale } from './scales';

/** a poly group's record (patchbin.ts GROUP_REC) */
export interface BinGroup {
  parts: number; unisonParts: number; assign: number; legato: number; unison: boolean; unisonShare: boolean; priority: number;
  steal: boolean; flaws: { detune: number; drift: number; bright: number; env: number; level: number }[];
  /** the module index of the Arpeggiator, Steps module or Harmonizer whose notes it plays, -1: the keys */
  src: number;
  channel: number; low: number; high: number;
}
/** a module record: raw Q16.16 values as written */
export interface BinModule {
  seedIndex?: number;
  trackKey?: number;
  type: string;
  bypass: boolean;
  stereo: boolean;
  /** the parameters the record holds, Q16.16 */
  params: number[];
  /** the attenuverters (Q16.16) and the p1 / p2 masks; undefined: the type has no parameter inputs */
  att?: [number, number];
  p1?: number;
  p2?: number;
  /** the record's data bytes (a Steps module's name, a Drum map's keys source) */
  data: number[];
  /** its poly group, 0 none */
  group: number;
  /** its morph B values (Q16.16) by parameter index into `params`; undefined: no B side */
  b?: number[];
}
/** a cable; gain and offset (format 73, #1475): as the side section holds them (Q16.16 as a number), absent when it does not */
export interface BinCable { from: number; fromPort: number; to: number; toPort: number; side?: 'l' | 'r'; gain?: number; offset?: number }
export interface BinRow { module: number; par: number; label: string; also: [number, number][]; names: string[]; top: number }
export interface BinPage { name: string; part: number; parts: number; display: number; rows: BinRow[] }
export interface BinDevice {
  kind: 0 | 1 | 2;
  /** kinds 0 and 2: its module index */
  module: number;
  name: string;
  pages: BinPage[];
}
export interface BinExtra { track: number; structure: number; preset: string; rows: [number, number][]; members: number[] }
export interface BinPatternSet {
  pattern: number;
  song: number;
  /** rate: the rate byte as written (track.ts rtByte: the rate and the swing level) */
  /** swing8: the SWING NOTE 8THS mask (patchbin.ts PAT_8THS, swing8Mask), absent none */
  tracks: { module: number; patterns: ({ words: number[]; short: boolean; len: number; rate: number } | null)[]; swing8?: bigint }[];
  songs: SongEntry[][];
}
export interface BinLocks { module: number; rows: [number, number][][]; pats: { p: number; locks: { at: number; row: number; value: number; motion?: number }[] }[] }
export interface BinPatch {
  version: number;
  flags: number;
  groups: BinGroup[];
  modules: BinModule[];
  panel: { switches: number; on: number; labels: string[] };
  cables: BinCable[];
  /** the binary lists the cables grouped by the module they go into, or in 3 bytes */
  cableForm: 'grouped' | 'short' | 'wide';
  routes: { module: number; input: number; mask: number }[];
  notes: Map<number, number[]>;
  patterns?: BinPatternSet;
  locks: BinLocks[];
  links: [number, number][];
  devices: BinDevice[];
  extras: BinExtra[];
  /** button kinds (KIND_CODE) in PANEL_BUTTONS order, the Toggles' targets and the Page buttons' lists by button; undefined: every button a Gate */
  buttons?: { kinds: number[]; toggles: Map<string, number[]>; pages: Map<string, [number, number][]> };
  drumNames: Map<number, (string | undefined)[]>;
  origins: { module: number; pattern: number; id: number }[];
  /** format 66's FX rack; `bus`: formats 55..65's master FX bus, its stages (kind 0 drive, 1 chorus, 2 delay, 3 reverb,
   *  ascending) and each stage's targets (module indices) */
  rack?: { effects: { device: number; targets: number[] }[]; drawers: { owner: number; first: number; count: number }[] };
  bus?: { kind: number; targets: number[] }[];
  ranges: { module: number; pin: number; bi: boolean; par: number; lo: number; hi: number }[];
  maps: { src: number; module: number; par: number; lo: number; hi: number }[];
  /** format 73's wavetables section (#1473, wt-custom.ts): the patch's own tables; undefined: none */
  wavetables?: WaveTable[];
  /** format 76's custom scales after them (#1710, scales.ts); undefined: none */
  scales?: Scale[];
}

class Reader {
  at = 0;
  constructor(readonly b: ArrayLike<number>) {}
  u8(): number {
    if (this.at >= this.b.length) throw new RangeError('the binary ends early');
    return this.b[this.at++];
  }
  u16(): number { return this.u8() | (this.u8() << 8); }
  u32(): number { return (this.u16() | (this.u16() << 16)) >>> 0; }
  i32(): number { return this.u32() | 0; }
  mask(bytes: 2 | 4): number { return bytes === 4 ? this.u32() : this.u16(); }
  text(): string { const n = this.u8(); let s = ''; for (let i = 0; i < n; i++) s += String.fromCharCode(this.u8()); return s; }
  fixed(n: number): string { let s = ''; for (let i = 0; i < n; i++) { const c = this.u8(); if (c) s += String.fromCharCode(c); } return s; }
  count(wide: boolean): number { const n = this.u8(); return wide && n === COUNT_ESC ? n + this.u8() : n; }
  get left(): number { return this.b.length - this.at; }
}

/** a packed record's parameters (patchbin.ts PACKED, pack.ts) */
function packedParams(r: Reader, ps: ParamDef[]): number[] {
  const codes = Array.from({ length: Math.ceil(ps.length / 4) }, () => r.u8());
  return ps.map((pd, j) => {
    const code = codes[j >> 2] >> 2 * (j & 3) & 3, n = code ? packBytes(code, r.b[r.at]) : 0, x = unpackValue(r.b, r.at, code, toQ16(pd.default));
    if (x === null || r.at + n > r.b.length) throw new RangeError('not a packed value');
    r.at += n;
    return x;
  });
}

/** the binary's sections, or null when this editor does not read it (see the top of this file) */
export function parseBinary(bin: ArrayLike<number>): BinPatch | null {
  try {
    return parse(bin);
  } catch {
    return null;
  }
}

/** where the notes, the device pages, the pattern origins and the rack (flag bit 14's section) start, each whether the
 *  binary has the section or not (engine.c eng_section_at: ENG_SEC_NOTES, _DEVICES, _ORIGINS, _FX); null when this editor
 *  does not read the binary */
export function sectionCuts(bin: ArrayLike<number>): [number, number, number, number] | null {
  const cuts: [number, number, number, number] = [0, 0, 0, 0];
  try {
    return parse(bin, cuts) ? cuts : null;
  } catch {
    return null;
  }
}

function parse(bin: ArrayLike<number>, cuts?: number[]): BinPatch | null {
  const r = new Reader(bin);
  if (r.u8() !== 0xa1) return null;
  const v = r.u8();
  if (v < WRITE_FLOOR || v > FORMAT_NMOD9) return null;
  const wideModules = v >= FORMAT_NMOD9;
  const nmod = r.u8() + (wideModules ? 255 : 0), gb = r.u8(), ng = gb & ~PACKED_BIT, packed = gb !== ng, ncab = r.u16(), flags = r.u16();
  if (wideModules ? nmod > NMOD9_MAX || !packed || !(flags & FLAG_CABLES3) : nmod > MAX_MODULES) return null;
  const wideCables = v >= FORMAT_CABLE16;
  // Except for cable endpoints and device membership the original metadata index space remains
  // unchanged. An optional one-based reference reads 0 as -1.
  const moduleRef = (base = 0): number => {
    const index = r.u8() - base;
    if (wideModules && index >= MAX_MODULES) throw new RangeError('High metadata index');
    return index;
  };
  if (bin.length > MAX_PATCH_BYTES || ncab > (wideCables ? MAX_CABLES : LEGACY_CABLES)) return null;
  if ((packed && v < PACKED) || ng > MAX_POLY) return null;
  const groups: BinGroup[] = [];
  let voices = 0;
  for (let g = 0; g < ng; g++) {
    const parts = r.u8(), assign = r.u8(), legato = r.u8(), priority = r.u8();
    voices += parts & 15;
    if (!(parts & 15) || (parts & 15) > MAX_PARTS || voices > MAX_POLY_VOICES) return null;
    const flaws: BinGroup['flaws'] = [];
    const s8 = (x: number): number => (x << 24) >> 24;
    const flawed = (n: number): void => { for (let k = 0; k < n; k++) flaws.push({ detune: s8(r.u8()), drift: r.u8(), bright: s8(r.u8()), env: s8(r.u8()), level: r.u8() }); };
    if (!packed) flawed(MAX_PARTS);
    const src = moduleRef(1), channel = r.u8(), low = r.u8(), high = r.u8();
    if (packed) {   // (the parts whose flaws it holds; the others have none)
      const n = r.u8();
      if (n > MAX_PARTS) return null;
      flawed(n);
      while (flaws.length < MAX_PARTS) flaws.push({ ...FLAW_NONE });
    }
    groups.push({ parts: parts & 15, unisonParts: parts >> 4, assign, legato: legato & 0x3f, unison: !!(legato & 0x80), unisonShare: !!(legato & 0x40), priority: priority & 0x7f, steal: !(priority & 0x80), flaws, src, channel, low, high });
  }
  const halves = packed && ng ? Array.from({ length: Math.ceil(nmod / 2) }, () => r.u8()) : [];
  const groupOf: number[] = !ng ? new Array(nmod).fill(0) : packed ? Array.from({ length: nmod }, (_, i) => halves[i >> 1] >> 4 * (i & 1) & 15) : Array.from({ length: nmod }, () => r.u8());
  if (groupOf.some(g => g > ng)) return null;
  const panel = { switches: r.u16(), on: r.u16(), labels: [] as string[] };
  if (v >= SLIM) {
    const held = r.u8();
    panel.labels = PANEL_LABEL_KEYS.map((_, i) => (held & (1 << i) ? r.text() : ''));
  } else panel.labels = PANEL_LABEL_KEYS.map(() => r.fixed(PANEL_LABEL_MAX));
  const modules: BinModule[] = [];
  for (let i = 0; i < nmod; i++) {
    const tb = r.u8();
    const type = TYPE_ORDER[tb & 0x7f];
    if (!type) return null;
    const def = DEFS[type];
    let n = paramsAt(type, v).length, template = false, stereo = false;
    if (v >= COUNTED) {
      const c = r.u8();
      n = c & 0x3f;
      template = !!(c & REC_TEMPLATE);
      stereo = !!(c & REC_STEREO);
      if (n > def.params.length) return null;
    }
    const m: BinModule = { type, bypass: !!(tb & BYPASS_BIT), stereo, params: packed ? packedParams(r, def.params.slice(0, n)) : Array.from({ length: n }, () => r.i32()), data: [], group: groupOf[i] };
    if (def.paramInputs) {
      const mb = maskBytes(type);
      if (v < COUNTED) {
        m.att = [r.i32(), r.i32()];
        const masks = Array.from({ length: OLD_MASKS }, () => r.mask(mb));
        m.p1 = masks[0];
        m.p2 = masks[1];
      } else if (!template) {
        const pres = r.u8();
        m.att = [pres & PRES_ATT1 ? r.i32() : 65536, pres & PRES_ATT2 ? r.i32() : 65536];
        if (pres & PRES_P1) m.p1 = r.mask(mb);
        if (pres & PRES_P2) m.p2 = r.mask(mb);
        if (pres & ~(15 | (wideCables ? PRES_SEED | PRES_KEY : 0))) return null;
        if (pres & PRES_SEED) {
          m.seedIndex = r.u8();
          if (!validInstanceSeed(m)) return null;
        }
        if (pres & PRES_KEY) {
          if (type !== 'steps' || (m.trackKey = r.u8()) >= 11) return null;
        }
      }
      // (absent masks and attenuverters: the type's template, patch-reader.ts fills them in)
    }
    if (i >= MAX_MODULES && !highModuleAllowed(m)) return null;
    for (let k = 0; k < (def.data ?? 0); k++) m.data.push(r.u8());
    modules.push(m);
  }
  const cables: BinCable[] = [];
  const port4 = (from: number, to: number, ports: number): BinCable => ({ from, to, fromPort: ports >> 4, toPort: ports & 15 });
  let cableForm: BinPatch['cableForm'] = 'wide';
  if (flags & FLAG_CABLES3 && packed) {   // (PACKED: a count or a port past 14 in a byte of its own)
    cableForm = 'grouped';
    const counts: number[] = [];
    for (let k = 0; k < Math.ceil(nmod / 2); k++) { const b = r.u8(); counts.push(b & 15, b >> 4); }
    if (wideModules && (nmod & 1) && counts[nmod]) return null;
    counts.forEach((n, i) => { if (n === 15) counts[i] = wideCables ? r.u16() : r.u8(); });
    if (counts.reduce((sum, n) => sum + n, 0) !== ncab) return null;
    for (let to = 0; to < nmod; to++) for (let k = 0; k < counts[to]; k++) {
      const c = port4(r.u8(), to, r.u8());
      if (c.fromPort === 15) c.fromPort = r.u8();
      if (wideModules) {
        if (c.toPort === 15) {
          c.toPort = r.u8();
          if (c.toPort < 8 || c.toPort > 10) return null;
          c.from += 256;
        } else if (c.toPort >= 11) {
          c.toPort += (c.from >> 7) * 4 - 11;
          c.from = 256 + (c.from & 127);
        }
        if (c.from >= nmod || c.fromPort >= DEFS[modules[c.from].type].outputs.length || c.toPort >= DEFS[modules[to].type].inputs.length) return null;
      } else if (c.toPort === 15) c.toPort = r.u8();
      cables.push(c);
    }
  } else if (flags & FLAG_CABLES3 && v >= SLIM) {
    cableForm = 'grouped';
    const counts: number[] = [];
    for (let k = 0; k < Math.ceil(nmod / 2); k++) { const b = r.u8(); counts.push(b & 15, b >> 4); }
    for (let to = 0; to < nmod; to++) for (let k = 0; k < counts[to]; k++) { const from = r.u8(); cables.push(port4(from, to, r.u8())); }
  } else if (flags & FLAG_CABLES3) {
    cableForm = 'short';
    for (let k = 0; k < ncab; k++) { const from = r.u8(), to = r.u8(); cables.push(port4(from, to, r.u8())); }
  } else for (let k = 0; k < ncab; k++) cables.push({ from: r.u8(), fromPort: r.u8(), to: r.u8(), toPort: r.u8() });
  if (cables.length !== ncab || cables.some((c) => c.from >= nmod || c.to >= nmod)) return null;
  if (v >= FORMAT_1_27) {
    const count = wideCables ? r.u16() : r.u8();
    if (count > ncab) return null;
    let last = -1;
    for (let k = 0; k < count; k++) {
      const at = wideCables ? r.u16() : r.u8(), b = r.u8(), side = v >= FORMAT_1_33 ? b & 3 : b;
      if (at <= last || at >= ncab || !b || side > 2 || (b & ~(3 | SIDE_GAIN | SIDE_OFFSET))) return null;
      last = at;
      if (side) cables[at].side = side === 1 ? 'l' : 'r';
      if (v >= FORMAT_1_33 && b & SIDE_GAIN) cables[at].gain = r.i32() / 65536;
      if (v >= FORMAT_1_33 && b & SIDE_OFFSET) cables[at].offset = r.i32() / 65536;
    }
  }
  if (flags & FLAG_MORPH) {
    if (v < COUNTED) {
      const vals = modules.map((m) => m.params.map(() => r.i32()));
      const mask = flags & FLAG_MORPH_MODULES ? Array.from({ length: Math.ceil(nmod / 8) }, () => r.u8()) : null;
      modules.forEach((m, i) => { if (!mask || mask[i >> 3] & (1 << (i & 7))) m.b = vals[i]; });
    } else {
      const mask = Array.from({ length: Math.ceil(nmod / 8) }, () => r.u8());
      modules.forEach((m, i) => {
        if (!(mask[i >> 3] & (1 << (i & 7)))) return;
        const bits = Array.from({ length: Math.ceil(m.params.length / 8) }, () => r.u8());
        m.b = m.params.map((a, j) => (bits[j >> 3] & (1 << (j & 7)) ? NaN : a));
        m.b.forEach((x, j) => { if (Number.isNaN(x)) m.b![j] = r.i32(); });
      });
    }
  }
  let wavetables: WaveTable[] | undefined, scales: Scale[] | undefined;
  if (flags & FLAG_WAVETABLES && v >= FORMAT_1_33) {   // (format 73: the patch's wavetables, where the disabled-input masks were; format 76: its custom scales after them)
    const w = readTables(bin, r.at, v);
    if (!w) return null;
    if (w.tables.length) wavetables = w.tables;
    if (w.scales.length) scales = w.scales;
    r.at = w.end;
  } else if (flags & FLAG_INPUTS) r.at += nmod;
  const routes: BinPatch['routes'] = [];
  if (flags & FLAG_INPUT_MAP) for (let k = r.u8(); k > 0; k--) {
    const module = moduleRef(), input = r.u8();
    if (!modules[module]) return null;
    routes.push({ module, input, mask: r.mask(maskBytes(modules[module].type)) });
  }
  const wide = v >= FORMAT_1_27;
  if (cuts) cuts[0] = r.at;
  const notes = new Map<number, number[]>();
  if (flags & FLAG_NOTES) for (let k = r.u8(); k > 0; k--) {
    const module = moduleRef(), n = r.count(wide);
    notes.set(module, Array.from({ length: n }, () => r.u32()));
  }
  let patterns: BinPatternSet | undefined;
  if (flags & FLAG_PATTERNS) {
    patterns = { pattern: r.u8(), song: r.u8(), tracks: [], songs: [] };
    for (let k = r.u8(); k > 0; k--) {
      const module = moduleRef(), b = r.u8(), np = b & ~PAT_8THS;
      let m8 = 0n;   // (SWING NOTE's 8THS mask, format 80)
      for (let j = 0n; b & PAT_8THS && j < 64n; j += 8n) m8 |= BigInt(r.u8()) << j;
      const list: BinPatternSet['tracks'][number]['patterns'] = [];
      for (let p = 0; p < np; p++) {
        const n0 = r.u8();
        if (n0 === 0xff) { list.push(null); continue; }
        const n = wide && n0 === COUNT_ESC ? n0 + r.u8() : n0;
        const len = r.u8(), rate = r.u8(), short = !!(len & 0x80);
        list.push({ words: Array.from({ length: n }, () => (short ? r.u16() : r.u32())), short, len: len & 0x7f, rate });
      }
      patterns.tracks.push({ module, patterns: list, ...(m8 ? { swing8: m8 } : {}) });
    }
    for (let s = r.u8(); s > 0; s--) {
      const song: SongEntry[] = [];
      for (let e = r.u8(); e > 0; e--) {   // (the pattern byte: bits 6..7 the repeat count, format 79)
        const b = r.u8();
        song.push({ pat: b & 63, shift: (r.u8() << 24) >> 24, ...(b >> 6 ? { times: 1 << (b >> 6) } : {}) });
      }
      patterns.songs.push(song);
    }
  }
  const locks: BinLocks[] = [];
  if (flags & FLAG_LOCKS) for (let k = r.u8(); k > 0; k--) {
    const t: BinLocks = { module: moduleRef(), rows: [], pats: [] };
    for (let n = r.u8(); n > 0; n--) {
      const row: [number, number][] = [];
      for (let q = r.u8(); q > 0; q--) row.push([moduleRef(), r.u8()]);
      t.rows.push(row);
    }
    for (let n = r.u8(); n > 0; n--) {
      const p = r.u8(), list: BinLocks['pats'][number]['locks'] = [];
      for (let q = r.u8(); q > 0; q--) {
        const at = r.u8(), row = r.u8(), value = r.i32();
        if (at & 0x80) {
          if (v < FORMAT_MOTION) return null;
          list.push({ at: at & 63, row: row & 31, value, ...lockMotion(at, row) });
        } else list.push({ at, row, value });
      }
      t.pats.push({ p, locks: list });
    }
    locks.push(t);
  }
  const links: [number, number][] = [];
  if (flags & FLAG_LINKS) for (let k = r.u8(); k > 0; k--) links.push([r.u8(), r.u16()]);
  if (cuts) cuts[1] = r.at;
  const devices: BinDevice[] = [];
  // format 77 (D-1707): the text table (rule D), type names (rule T: an assembly's resolved once the extras give its first
  // member), the built-in position names (rule C), a later page's empty name (rule P)
  const table: string[] = [];
  const typeNamed: [BinDevice, number][] = [];
  const text = (type?: number): string => {
    const b = r.u8();
    if (b & TEXT_REF) {
      if ((b & 0x7f) >= table.length) throw new RangeError('a text past the table');
      return table[b & 0x7f];
    }
    if (b & TEXT_TYPE) return modules[type ?? -1] ? typeText(modules[type!].type, b & 0x3f) : '';
    r.at--;
    return r.text();
  };
  if (flags & FLAG_DEVICES) {
    const count = r.u8();
    if (count & DEV_TABLE) for (let n = r.u8(); n > 0; n--) table.push(r.text());
    for (let k = count & ~DEV_TABLE; k > 0; k--) {
      const kind = r.u8();
      if (kind === 0) { devices.push({ kind: 0, module: moduleRef(), name: '', pages: [] }); continue; }
      if (kind === NAMED_MODULE) { const module = moduleRef(); devices.push({ kind: 2, module, name: text(module), pages: [] }); continue; }
      if (kind !== 1) return null;
      const d: BinDevice = { kind: 1, module: -1, name: '', pages: [] };
      if (r.b[r.at] & TEXT_TYPE && !(r.b[r.at] & TEXT_REF)) typeNamed.push([d, r.u8() & 0x3f]);
      else d.name = text();
      for (let np = r.u8(); np > 0; np--) {
        const at = r.at, b = r.u8();
        r.at += (b & 0xc0 ? 0 : b) + 3;   // (past the name, part, parts and display: the row count)
        const first = r.u8() ? r.b[r.at] : undefined;   // (its first row's module: a type name's)
        r.at = at;
        const pg: BinPage = { name: text(first), part: r.u8(), parts: r.u8(), display: moduleRef(1), rows: [] };
        if (v >= LABEL_RULES && !pg.name && pg.part > 0 && d.pages.length) pg.name = d.pages[d.pages.length - 1].name || d.name;
        for (let nr = r.u8(); nr > 0; nr--) {
          const module = moduleRef(), pb = r.u8();
          const row: BinRow = { module, par: pb & ~ROW_MORE, label: text(), also: [], names: [], top: 0 };
          if (pb & ROW_MORE) {
            if (pb & POLY_ROW) row.top = r.u8();
            else {
              for (let q = r.u8(); q > 0; q--) row.also.push([moduleRef(), r.u8()]);
              const n = r.u8();
              if (n & NAMES_BUILT) {
                const t = TYPE_ORDER[r.u8()], j = r.u8(), choices = DEFS[t]?.params[j]?.choices;
                if (!choices || choices.length < (n & 0x7f)) return null;
                row.names = choices.slice(0, n & 0x7f).map((c) => String(c).toUpperCase());
              } else for (let q = n; q > 0; q--) row.names.push(text());
            }
          }
          pg.rows.push(row);
        }
        d.pages.push(pg);
      }
      devices.push(d);
    }
  }
  const extras: BinExtra[] = [];
  if (flags & FLAG_EXTRAS) for (let k = r.u8(); k > 0; k--) {
    const e: BinExtra = { track: r.u8(), structure: r.u32(), preset: r.text(), rows: [], members: [] };
    for (let n = r.u8(); n > 0; n--) {
      const module = r.u8(), par = r.u8();
      if (wideModules && module >= MAX_MODULES && !(module === 255 && par === 255)) return null;
      e.rows.push([module, par]);
    }
    const c = r.u8(), extended = v >= FORMAT_1_27 && c === MEMBER_WIDE;
    const n = extended ? r.u8() : v >= COUNTED ? c & 127 : c;
    const form = extended ? r.u8() : v >= COUNTED && c & MEMBER_RUN ? 1 : 0;
    if (form === 1) {
      const first = r.u8();
      if (wideModules && (first >= MAX_MODULES || first + n > nmod)) return null;
      e.members = Array.from({ length: n }, (_, i) => first + i);
    } else if (form === MEMBER_U16 && wideModules) {
      if (!n) return null;
      e.members = Array.from({ length: n }, () => r.u16());
      if (e.members.some(i => i >= nmod)) return null;
    } else {
      if (form !== 0) return null;
      e.members = Array.from({ length: n }, () => moduleRef());
    }
    extras.push(e);
  }
  for (const [d, form] of typeNamed) {   // (rule T on an assembly's name: its first member's type)
    const m = modules[extras[devices.indexOf(d)]?.members[0] ?? -1];
    d.name = m ? typeText(m.type, form) : '';
  }
  let buttons: BinPatch['buttons'];
  if (flags & FLAG_BUTTONS) {
    buttons = { kinds: PANEL_BUTTONS.map(() => r.u8()), toggles: new Map(), pages: new Map() };
    PANEL_BUTTONS.forEach((b, i) => {
      if (buttons!.kinds[i] === 3) {
        const list: [number, number][] = [];
        for (let n = r.u8(); n > 0; n--) list.push([r.u8(), r.u8()]);
        buttons!.pages.set(b, list);
      } else if (buttons!.kinds[i] === 2) {
        const list: number[] = [];
        for (let n = r.u8(); n > 0; n--) list.push(moduleRef());
        buttons!.toggles.set(b, list);
      }
    });
  }
  const drumNames = new Map<number, (string | undefined)[]>();
  if (flags & FLAG_NAMES) for (let k = r.u8(); k > 0; k--) {
    const module = moduleRef();
    if (v >= SLIM) {
      const named = r.u8();
      drumNames.set(module, Array.from({ length: DRUM_ROWS }, (_, row) => (named & (1 << row) ? r.text() : undefined)));
    } else drumNames.set(module, Array.from({ length: DRUM_ROWS }, () => r.fixed(TRACK_NAME_MAX)));
  }
  if (cuts) cuts[2] = r.at;
  const origins: BinPatch['origins'] = [];
  if (flags & FLAG_PATTERN_ORIGINS) for (let k = r.u16(); k > 0; k--) origins.push({ module: moduleRef(), pattern: r.u8(), id: r.u32() });
  if (cuts) cuts[3] = r.at;
  let rack: BinPatch['rack'];
  let bus: BinPatch['bus'];
  if (flags & FLAG_RACK) {
    if (v >= FORMAT_RACK) {
      rack = { effects: [], drawers: [] };
      for (let k = r.u8(); k > 0; k--) { const device = r.u8(); const targets: number[] = []; for (let n = r.u8(); n > 0; n--) targets.push(moduleRef()); rack.effects.push({ device, targets }); }
      for (let k = r.u8(); k > 0; k--) rack.drawers.push({ owner: r.u8(), first: r.u8(), count: r.u8() });
    } else {   // (formats 55..65: the master FX bus, eng_skip_fx: u8 count, per stage four bytes, kind first and the target count last, then the targets)
      bus = [];
      for (let k = r.u8(); k > 0; k--) {
        const kind = r.u8();
        r.at += 2;
        const targets: number[] = [];
        for (let n = r.u8(); n > 0; n--) targets.push(r.u8());
        bus.push({ kind, targets });
      }
    }
  }
  const ranges: BinPatch['ranges'] = [];
  if (flags & FLAG_RANGE) for (let k = r.u8(); k > 0; k--) {
    const module = moduleRef(), pin = r.u8();
    ranges.push({ module, pin: pin & 0x7f, bi: !!(pin & 0x80), par: r.u8(), lo: r.u8(), hi: r.u8() });
  }
  const maps: BinPatch['maps'] = [];
  if (v >= FORMAT_1_23 && r.left > 0) for (let k = r.u8(); k > 0; k--) maps.push({ src: r.u8(), module: moduleRef(), par: r.u8(), lo: r.u8(), hi: r.u8() });
  if (r.left !== 0) return null;
  return { version: v, flags, groups, modules, panel, cables, cableForm, routes, notes, patterns, locks, links, devices, extras, buttons, drumNames, origins, rack, bus, ranges, maps, ...(wavetables ? { wavetables } : {}), ...(scales ? { scales } : {}) };
}

/** the stored pattern ids a binary links (its links section), [] none or not a binary this editor reads */
export function linkedIds(bin: ArrayLike<number>): number[] {
  return [...new Set(parseBinary(bin)?.links.map(([, id]) => id) ?? [])];
}
