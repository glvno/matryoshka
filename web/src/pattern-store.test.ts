// SPDX-License-Identifier: GPL-3.0-only
// The pattern store (#901): the stored pattern payload (pattern-store.ts), format 59's links section (patchbin.ts
// linkPlan), the budget's view of links, and links left out of share links and files. The firmware writes the same
// payloads (firmware/test/pattern_cases.h from scripts/pattern-vectors.ts).
import { describe, expect, it } from 'vitest';
import { DEFS } from './modules';
import { addModule, connect, emptyPatch, validatePatch, type ModuleInst, type Patch } from './patch';
import { DEVICE, deviceBudget, encodePatch, FLAG_LINKS, FLAG_PATTERNS, FORMAT_1_27, FORMAT_LINKS, layout, linkPlan, linkRecord, lockRecord, patternOneSpills, patternRecord, SECTION_FORMATS, VERSION, type LinkStore } from './patchbin';
import { buildFactoryBank } from './factory-bank';
import { applyPayload, autoName, decodePayload, encodePayload, entryName, fnv, FNV0, fromHex, layoutOf, legacyFactoryStore, loadedLength, patternFile, payloadHash, payloadIs, portablePatch, readPatternFile, storedName, storePlan, withLinks } from './pattern-store';
import LEGACY_FACTORY_PATTERNS from './factory-store.json';
import { deviceView } from './poly';
import { inflate, encodeShare } from './share';
import { fixSeq, LINK_ID_MAX, patternOf, READ_ONLY_ID, withoutLinks, type StepNote } from './track';
import { patternCases, patternCasesHeader } from '../scripts/pattern-vectors';

const n = (at: number, len: number, note: number, vel = 100, chance?: number): StepNote => ({ at, len, note, vel, ...(chance ? { chance } : {}) });

/** Main, an output, two Steps tracks into it and a Constant (a lock target) */
function rig(): { p: Patch; a: ModuleInst; b: ModuleInst; k: ModuleInst } {
  const p = emptyPatch('PATSTORE');
  addModule(p, DEFS.fm1, 0, 0);
  const out = addModule(p, DEFS.output, 0, 0);
  const [a, b] = [0, 1].map((i) => {
    const m = addModule(p, DEFS.steps, 0, 0);
    connect(p, DEFS, { module: m.id, port: 'pitch' }, { module: out.id, port: i ? 'r' : 'l' });
    return m;
  });
  const k = addModule(p, DEFS.const, 0, 0);
  connect(p, DEFS, { module: k.id, port: 'out' }, { module: out.id, port: 'l' });
  a.notes = [n(0, 1, 36), n(4, 1, 38)];
  a.patterns = [{ notes: [n(0, 2, 36), n(2, 1, 42, 127)] }];
  return { p, a, b, k };
}
const main = (p: Patch): ModuleInst => p.modules.find((m) => m.type === 'fm1')!;
const link = (p: Patch, pat: number, id: number, hash = payloadHash(p, pat)): Patch => {
  main(p).seq = { ...main(p).seq, links: { ...main(p).seq?.links, [pat]: { id, hash } } };
  return p;
};
/** does `hay` hold `needle` as one run */
const holds = (hay: ArrayLike<number>, needle: number[]): boolean => {
  const h = Array.from(hay);
  for (let i = 0; i + needle.length <= h.length; i++) if (needle.every((x, j) => h[i + j] === x)) return true;
  return false;
};
const flags = (b: Uint8Array): number => b[6] | (b[7] << 8);

describe('the stored pattern payload', () => {
  it('hashes with FNV-1a, 32 bits', () => {
    expect(fnv(FNV0, [])).toBe(0x811c9dc5);
    expect(fnv(FNV0, [0x61])).toBe(0xe40c292c);   // "a"
    expect(fnv(FNV0, [...'foobar'].map((c) => c.charCodeAt(0)))).toBe(0xbf9cf968);
  });

  it('writes a pattern on short words, the tracks after the last that has it left out, with the length and rate it plays (#1892)', () => {
    const { p } = rig();
    expect(Array.from(encodePayload(p, 1))).toEqual([3, 0, 0, 0, 0, 1, 2, 0x90, 0x14, 0x10, 0x24, 0x02, 0xaa, 0]);   // (16 steps at 1/16, swing 50 %: the track's)
    expect(Array.from(encodePayload(p, 1, undefined, true))).toEqual([1, 0, 0, 0, 0, 1, 2, 0x80, 0xff, 0x10, 0x24, 0x02, 0xaa, 0]);
  });

  it('marks a track without the pattern 0xFF and writes long words, an own length and rate', () => {
    const { p, b } = rig();
    b.patterns = [{ notes: [n(1, 1, 60, 90, 50)], len: 12, rate: 5 }];
    p.modules.find((m) => m.type === 'steps')!.patterns = undefined;
    const w = (1 | (0 << 6) | (60 << 12) | (90 << 19) | (10 << 26)) >>> 0;
    expect(Array.from(encodePayload(p, 1))).toEqual([3, 0, 0, 0, 0, 2, 0xff, 1, 12, 0x15, w & 0xff, (w >>> 8) & 0xff, (w >>> 16) & 0xff, w >>> 24, 0]);
  });

  it('writes pattern 1 with the track\'s length and rate, every track having it', () => {
    const { p, b } = rig();
    b.params.len = 12;
    b.params.rate = 2;
    expect(Array.from(encodePayload(p, 0))).toEqual([3, 0, 0, 0, 0, 2, 2, 0x90, 0x14, 0x00, 0x24, 0x04, 0x26, 0, 0x8c, 0x12, 0]);
    expect(Array.from(encodePayload(p, 0, undefined, true))).toEqual([1, 0, 0, 0, 0, 2, 2, 0x80, 0xff, 0x00, 0x24, 0x04, 0x26, 0, 0x80, 0xff, 0]);
  });

  it('carries P-locks with the layout fingerprint, which is never 0', () => {
    const { p, a, k } = rig();
    a.patterns![0]!.locks = [{ at: 2, module: k.id, param: 'value', value: -0.5 }];
    const dev = deviceView(p, true).patch;
    const layout = layoutOf(dev);
    expect(layout).not.toBe(0);
    const ki = dev.modules.findIndex((m) => m.id === k.id), pi = DEFS.const.params.findIndex((q) => q.name === 'value');
    const bytes = Array.from(encodePayload(p, 1));
    expect(bytes.slice(1, 5)).toEqual([layout & 0xff, (layout >>> 8) & 0xff, (layout >>> 16) & 0xff, layout >>> 24]);
    expect(bytes.slice(-10)).toEqual([1, 0, 1, 2, ki, pi, 0x00, 0x80, 0xff, 0xff]);
    expect(decodePayload(bytes).locks).toEqual([{ track: 0, locks: [{ at: 2, module: ki, param: pi, value: -0.5 }] }]);
  });

  it.each([16, 8] as const)('stores motion, including phase zero and an overriding lock, at a swing note of %i', (swingNote) => {
    const { p, a, k } = rig();
    const row = { module: k.id, param: 'value' };
    const locks = [
      { ...row, at: 1, value: -0.5, motion: 0 },
      { ...row, at: 63, value: 0.25 },
      { ...row, at: 63, value: 0.5, motion: 10 },
      { ...row, at: 63, value: 1, motion: 15 },
    ];
    a.patterns = [{ len: 64, locks, swing: 66, ...(swingNote === 8 ? { swingNote } : {}) }];
    const bytes = encodePayload(p, 1);
    expect(bytes[0]).toBe(5);
    expect(Array.from(bytes.slice(6, 8))).toEqual([swingNote === 8 ? 1 : 0, 0]);
    const ki = deviceView(p, true).patch.modules.findIndex((m) => m.id === k.id);
    const pi = DEFS.const.params.findIndex((q) => q.name === 'value');
    expect(holds(bytes, [0xff, ki, pi | 0xe0, 0, 0, 1, 0])).toBe(true);
    expect(encodePayload(p, 1, undefined, true)).toEqual(bytes);
    const fresh = rig();
    expect(applyPayload(fresh.p, 1, readPatternFile(patternFile('Curve', bytes)).payload)).toBe('applied');
    expect(fresh.a.patterns![0]!.locks).toEqual(expect.arrayContaining(locks));
    expect(encodePayload(fresh.p, 1)).toEqual(bytes);
    expect(decodePayload(bytes).tracks[0]?.swingNote).toBe(swingNote);
    bytes[0] = 4;   // same mask, but packed points are not legal in v4
    expect(() => decodePayload(bytes)).toThrow();
  });

  it('stores a held waveform in version 5 and rejects a joined choice on write and read', () => {
    const { p, a } = rig();
    const osc = addModule(p, DEFS.osc, 0, 0);
    connect(p, DEFS, { module: osc.id, port: 'out' }, { module: p.modules.find((m) => m.type === 'output')!.id, port: 'l' });
    const manual = { at: 1, module: osc.id, param: 'wave', value: 2 };
    const held = { ...manual, at: 3, value: 3, motion: 6 };
    a.patterns = [{ locks: [manual, { ...manual, motion: 8 }, held] }];
    const bytes = encodePayload(p, 1);
    expect(bytes[0]).toBe(5);
    applyPayload(p, 1, bytes);
    expect(a.patterns[0]?.locks).toEqual([manual, held]);
    expect(encodePayload(p, 1)).toEqual(bytes); // no illegal join was written
    bytes[bytes.length - 7] |= 0x40; // corrupt the last point's outgoing join in the stored copy
    applyPayload(p, 1, bytes);
    expect(a.patterns[0]?.locks).toEqual([manual]);
  });

  it('reuses a stored curve only while its timing and connections match', () => {
    const { p, a, k } = rig();
    const point = { at: 2, module: k.id, param: 'value', value: 0.5, motion: 0 };
    a.patterns = [{ locks: [point] }];
    const { payload, hash } = storePlan(p, []).put[0];
    const entries = [{ id: 4, hash, len: payload.length, name: 'Motion', layout: decodePayload(payload).layout, tracks: 1, kept: false, readOnly: false }];
    expect(storePlan(p, entries).links[1]).toEqual({ id: 4, hash });
    for (const motion of [1, 8]) {
      point.motion = motion;
      expect(payloadIs(p, 1, hash)).toBe(false);
      expect(storePlan(p, entries).put[0].ps).toEqual([1]);
    }
  });

  it('loads back into the same pattern byte for byte (notes, length, rate, locks)', () => {
    for (const c of patternCases()) {
      const payload = encodePayload(c.patch, c.pattern);
      const fresh = structuredClone(c.patch);
      for (const m of fresh.modules) if (m.type === 'steps') { m.patterns = undefined; m.locks = undefined; if (!c.pattern) m.notes = undefined; }
      const locks = applyPayload(fresh, c.pattern, payload);
      expect(Array.from(encodePayload(fresh, c.pattern)), c.name).toEqual(Array.from(payload));
      expect(locks, c.name).toBe(decodePayload(payload).locks.length ? 'applied' : 'none');
    }
  });

  it('loads into another layout without its locks, drops the pattern from tracks it has nothing for', () => {
    const { p, a, b, k } = rig();
    a.patterns![0]!.locks = [{ at: 2, module: k.id, param: 'value', value: 1 }];
    const payload = encodePayload(p, 1);
    const other = rig();
    other.b.patterns = [{ notes: [n(3, 1, 50)] }];
    const extra = addModule(other.p, DEFS.const, 0, 0);   // (another layout)
    connect(other.p, DEFS, { module: extra.id, port: 'out' }, { module: other.p.modules.find((m) => m.type === 'output')!.id, port: 'r' });
    expect(applyPayload(other.p, 1, payload)).toBe('dropped');
    expect(other.a.patterns![0]).toEqual({ notes: [n(0, 2, 36), n(2, 1, 42, 127)] });
    expect(other.b.patterns).toBeUndefined();
    expect(b.patterns).toBeUndefined();
  });

  it('refuses what is not a payload', () => {
    expect(() => decodePayload([])).toThrow();
    expect(() => decodePayload([4, 0, 0, 0, 0, 1, 0xff, 0])).toThrow();
    expect(() => decodePayload([1, 0, 0, 0, 0, 1, 0xff, 0, 9])).toThrow();   // trailing bytes
    expect(() => decodePayload([1, 5, 0, 0, 0, 1, 0xff, 0])).toThrow();      // a layout without locks
  });

  it('keeps the legacy factory patterns (factory-store.json, frozen) for old links: ids above the user ids, whole payloads', () => {
    const ids = LEGACY_FACTORY_PATTERNS.map((e) => e.id);
    expect(ids).toEqual([...ids].sort((a, b) => a - b));
    expect(ids.length).toBe(34);   // (the 808 Kit's 23 and the 909 Kit's 11)
    for (const e of LEGACY_FACTORY_PATTERNS) {
      expect(e.id).toBeGreaterThanOrEqual(READ_ONLY_ID);
      expect(e.id).toBeLessThanOrEqual(LINK_ID_MAX);
      expect(storedName(e.name)).toBe(e.name);
      expect(decodePayload(fromHex(e.payload)).tracks.length).toBeGreaterThan(0);
      expect(legacyFactoryStore().get(e.id)).toBe(fnv(FNV0, fromHex(e.payload)));
    }
  });

  it('names a new stored pattern after its patch and number, and keeps names to 16 printable capitals', () => {
    expect(autoName('Scrounge', 2)).toBe('SCROUNGE P3');
    expect(autoName('A very long patch name', 40)).toBe('A VERY LONG P41');
    expect(autoName('A very long patch name', 40).length).toBeLessThanOrEqual(16);
    expect(autoName('A very long patch name', 40).endsWith(' P41')).toBe(true);
    expect(storedName('Dub → Pressure')).toBe('DUB  PRESSURE');
  });

  it('reads back the pattern files it writes, and refuses others', () => {
    const { p } = rig();
    const payload = encodePayload(p, 1);
    const back = readPatternFile(patternFile('My beat', payload));
    expect(back.name).toBe('MY BEAT');
    expect(Array.from(back.payload)).toEqual(Array.from(payload));
    expect(() => readPatternFile('{"format":"matryoshka-presets"}')).toThrow();
    expect(() => readPatternFile(JSON.stringify({ format: 'matryoshka-pattern', version: 1, name: 'x', payload: '0102' }))).toThrow();
  });

  it('writes the cross-language vectors header', () => {
    const h = patternCasesHeader();
    expect(h).toContain(`#define N_PATTERN_CASES ${patternCases().length}`);
    expect(h).toContain('PATTERN_CASES[N_PATTERN_CASES]');
  });
});

describe('format 59: stored pattern links', () => {
  it('is a section format, written only by a patch with a link', () => {
    expect(VERSION).toBeGreaterThan(FORMAT_LINKS);
    expect(FORMAT_LINKS).toBe(59);
    expect(SECTION_FORMATS[59]).toBe('stored pattern links');
    expect(FLAG_LINKS).toBe(0x8000);
    const { p } = rig();
    const plain = encodePatch(p);
    expect(plain[1]).toBeLessThan(FORMAT_LINKS);
    expect(flags(plain) & FLAG_LINKS).toBe(0);
    for (const store of ['assume', 'unknown', 'none', new Map([[5, 1]])] as LinkStore[]) expect(Array.from(encodePatch(p, false, 0, 0, store))).toEqual(Array.from(plain));
  });

  it('validates links: index 0..63 (0, pattern 1: #1292), id 1..0xEFFF, a u32 hash', () => {
    expect(fixSeq({ links: { 1: { id: 3, hash: 5 }, 0: { id: 1, hash: 1 }, 64: { id: 1, hash: 1 }, 2: { id: 0xf000, hash: 1 }, 3: { id: 2, hash: -1 }, 4: { id: 2, hash: 2 ** 32 }, x: { id: 1, hash: 1 } } }))
      .toEqual({ links: { 0: { id: 1, hash: 1 }, 1: { id: 3, hash: 5 } } });
    expect(fixSeq({ links: {} })).toBeUndefined();
    const { p } = rig();
    link(p, 1, 9);
    expect(main(validatePatch(JSON.parse(JSON.stringify(p)), DEFS)).seq?.links).toEqual(main(p).seq?.links);
  });

  it('a clean link to a stored pattern is only the reference: the pattern stays out of the patterns section', () => {
    const { p } = rig();
    link(p, 1, 0x1234);
    const bin = encodePatch(p);   // (the store assumed to hold it, as the budget does)
    expect(bin[1]).toBe(FORMAT_LINKS);
    expect(flags(bin) & FLAG_LINKS).toBe(FLAG_LINKS);
    expect(flags(bin) & FLAG_PATTERNS).toBe(0);
    expect(holds(bin, [1, 1, 0x34, 0x12])).toBe(true);
    expect(Array.from(encodePatch(p, false, 0, 0, new Map([[0x1234, payloadHash(p, 1)]])))).toEqual(Array.from(bin));
  });

  it('an edited link (or a store whose copy differs, or one not read yet) goes inline with the reference, right after the P-locks', () => {
    const { p, a, k } = rig();
    a.locks = [{ at: 0, module: k.id, param: 'value', value: 0.5 }];
    link(p, 1, 7, 12345);
    const dev = deviceView(p, true).patch;
    const tail = [...patternRecord(p, dev), ...lockRecord(p, dev), ...linkRecord([[1, 7]])];
    const dirty = encodePatch(p);
    expect(flags(dirty) & (FLAG_LINKS | FLAG_PATTERNS)).toBe(FLAG_LINKS | FLAG_PATTERNS);
    expect(holds(dirty, tail)).toBe(true);
    link(p, 1, 7);
    for (const store of ['unknown', new Map([[7, 999]])] as LinkStore[]) expect(holds(encodePatch(p, false, 0, 0, store), tail)).toBe(true);
  });

  it('a store without the id (or no store) takes no reference: the pattern goes inline, as without the link', () => {
    const { p } = rig();
    const plain = encodePatch(p);
    link(p, 1, 7);
    expect(Array.from(encodePatch(p, false, 0, 0, new Map()))).toEqual(Array.from(plain));
    expect(Array.from(encodePatch(p, false, 0, 0, 'none'))).toEqual(Array.from(plain));
  });

  it('lists links ascending, the refs only where the store holds the pattern as it is', () => {
    const { p, b } = rig();
    b.patterns = [null, { notes: [n(0, 1, 40)] }];
    link(p, 2, 4);
    link(p, 1, 3, 77);
    const dev = deviceView(p, true).patch;
    expect(linkPlan(p, dev, 'assume')).toEqual({ entries: [[1, 3], [2, 4]], refs: [2] });
    expect(linkPlan(p, dev, new Map([[4, payloadHash(p, 2)]]))).toEqual({ entries: [[2, 4]], refs: [2] });
    expect(linkPlan(p, dev, 'unknown')).toEqual({ entries: [[1, 3], [2, 4]], refs: [] });
    expect(linkPlan(p, dev, 'none')).toEqual({ entries: [], refs: [] });
  });

  it('the budget counts what would be sent: a clean link costs its reference, not its notes', () => {
    const { p, a } = rig();
    a.patterns = [{ notes: Array.from({ length: 16 }, (_, at) => n(at, 1, 40 + at, 100, 50)) }];
    const bytes = (q: Patch): number => deviceBudget(q).items.find((i) => i.key === 'bytes')!.used;
    const inline = bytes(p);
    const clean = bytes(link(structuredClone(p), 1, 5));
    const dirty = bytes(link(structuredClone(p), 1, 5, 1));
    expect(clean).toBe(layout(link(structuredClone(p), 1, 5)).need);
    expect(clean).toBeLessThan(inline);
    expect(dirty).toBeGreaterThan(clean);
    expect(deviceBudget(link(structuredClone(p), 1, 5)).items.find((i) => i.key === 'notes')!.used).toBe(deviceBudget(p).items.find((i) => i.key === 'notes')!.used);
  });

  it('what leaves the editor carries every pattern inside and no link; a factory link gets its entry\'s pattern (G2, #1202)', async () => {
    const { p, a } = rig();
    link(p, 1, 9);
    expect(main(withoutLinks(p)).seq).toBeUndefined();
    main(p).seq!.pattern = 1;
    expect(main(withoutLinks(p)).seq).toEqual({ pattern: 1 });
    expect(main(p).seq?.links).toBeDefined();   // (the patch itself keeps them)
    const s = await encodeShare(p);
    const shared = JSON.parse(await inflate(s.store)) as Patch;
    expect(main(shared).seq).toEqual({ pattern: 1 });
    expect(shared.modules.find((m) => m.id === a.id)!.patterns).toEqual(a.patterns);   // (the linked pattern's own notes)
    const plain = rig().p;
    expect(portablePatch(plain)).toBe(plain);
    // a factory link whose pattern the patch does not hold: the entry's payload comes in, the link goes
    const legacy = LEGACY_FACTORY_PATTERNS[0], kit = { id: legacy.id, hash: fnv(FNV0, fromHex(legacy.payload)) };
    const q = rig().p;
    q.modules.filter((m) => m.type === 'steps').forEach((m) => delete m.patterns);
    link(q, 2, kit.id, kit.hash);
    const out = portablePatch(q);
    expect(main(out).seq?.links).toBeUndefined();
    expect(fnv(FNV0, encodePayload(out, 2, undefined, true))).toBe(kit.hash);   // (written before 1.43)
    expect(main(q).seq?.links?.[2]).toEqual({ id: kit.id, hash: kit.hash });   // (the editor's own copy keeps it)
    expect(main(JSON.parse(await inflate((await encodeShare(q)).store)) as Patch).seq?.links).toBeUndefined();
  });

  it('for an FM-1 that stores every pattern (#1202), each pattern with content is a link and a reference, and only pattern 1 counts', () => {
    const { p, a, b } = rig();
    a.patterns = [{ notes: Array.from({ length: 16 }, (_, at) => n(at, 1, 40 + at, 100, 50)) }];
    b.patterns = [null, null, { notes: [n(0, 1, 40)] }];
    const dev = deviceView(p, true).patch;
    expect(linkPlan(p, dev, 'every')).toEqual({ entries: [[1, 1], [3, 1]], refs: [1, 3] });
    link(p, 3, 77);
    expect(linkPlan(p, dev, 'every').entries).toEqual([[1, 1], [3, 77]]);
    const bytes = (store: 'assume' | 'every'): number => deviceBudget(p, 0, store).items.find((i) => i.key === 'bytes')!.used;
    expect(bytes('every')).toBeLessThan(bytes('assume'));
    const bin = encodePatch(p, false, 0, 0, 'every');
    expect(flags(bin) & FLAG_PATTERNS).toBe(0);
    expect(flags(bin) & FLAG_LINKS).toBe(FLAG_LINKS);
    // (the stand-in ids are as long as real ones: the binary a send makes has the same length)
    expect(encodePatch(withLinks(p, { 1: { id: 300, hash: payloadHash(p, 1) }, 3: { id: 301, hash: payloadHash(p, 3) } })).length).toBe(bin.length);
  });

  it('an FM-1 that spills pattern 1 (#1292): a patch that fits is sent as to one that stores every pattern, byte for byte', () => {
    const { p } = rig();
    expect(patternOneSpills(p)).toBe(false);
    expect(Array.from(encodePatch(p, false, 0, 0, 'spill'))).toEqual(Array.from(encodePatch(p, false, 0, 0, 'every')));
    expect(storePlan(p, [], p.name, false)).toEqual(storePlan(p, [], p.name, patternOneSpills(p)));
    for (const c of buildFactoryBank()) {
      expect(patternOneSpills(c.patch), c.name).toBe(false);
      expect(Array.from(encodePatch(c.patch, true, 0, 0, 'spill')), c.name).toEqual(Array.from(encodePatch(c.patch, true, 0, 0, 'every')));
    }
  });

  it('an FM-1 that spills pattern 1 (#1292): a pattern 1 the patch cannot hold is a link too, in format 67, and the patch fits', () => {
    const { p, a, b } = rig();
    const out = p.modules.find((m) => m.type === 'output')!;
    const more = [0, 1].map(() => {
      const m = addModule(p, DEFS.steps, 0, 0);
      connect(p, DEFS, { module: m.id, port: 'pitch' }, { module: out.id, port: 'l' });
      return m;
    });
    [a, b, ...more].forEach((m, i) => { m.notes = Array.from({ length: 256 }, (_, j) => n(j >> 4, 1, 20 + 16 * i + (j & 15))); });   // (4 x 256 words)
    const bytes = (store: 'every' | 'spill'): number => deviceBudget(p, 0, store).items.find((i) => i.key === 'bytes')!.used;
    expect(bytes('every')).toBeGreaterThan(DEVICE.bytes);
    expect(bytes('spill')).toBeLessThanOrEqual(DEVICE.bytes);
    expect(patternOneSpills(p)).toBe(true);
    expect(storePlan(p, [], p.name, false).put.flatMap((e) => e.ps)).not.toContain(0);
    expect(storePlan(p, [], p.name, true).put.flatMap((e) => e.ps)).toContain(0);
    const bin = encodePatch(p, false, 0, 0, 'spill');
    expect(bin[1]).toBe(FORMAT_1_27);
    expect(flags(bin) & FLAG_LINKS).toBe(FLAG_LINKS);
    expect(bin.length).toBeLessThanOrEqual(DEVICE.bytes);
  });

  it('a send reuses an entry of the same payload (hash and length), else makes one named after the patch', () => {
    const { p, a, b } = rig();
    b.patterns = [null, { notes: [n(0, 1, 40)] }, null, { notes: [n(0, 1, 40)] }];
    a.patterns = [{ notes: [n(0, 2, 36)] }];
    const pay = (k: number): Uint8Array => encodePayload(p, k);
    expect(fnv(FNV0, pay(2))).toBe(fnv(FNV0, pay(4)));
    const entry = (id: number, payload: Uint8Array, len = payload.length) => ({ id, len, hash: fnv(FNV0, payload), layout: 0, tracks: 2, readOnly: false, kept: false, name: 'X' });
    const plan = storePlan(p, [entry(5, pay(1)), entry(3, pay(1)), entry(9, pay(2), 1)], 'A long patch name');
    expect(plan.links).toEqual({ 1: { id: 3, hash: fnv(FNV0, pay(1)) } });   // (the lowest id; 9 has another length)
    expect(plan.put.map((e) => [e.ps, e.name])).toEqual([[[2, 4], 'A LONG PATCH P03']]);
    link(p, 1, 5);
    expect(storePlan(p, [entry(3, pay(1)), entry(5, pay(1))]).links[1].id).toBe(5);   // (the one it links already)
    expect(storePlan(p, [{ ...entry(0xff00, pay(1)), readOnly: true }]).links[1]).toBeUndefined();   // (never an id above LINK_ID_MAX)
    expect(entryName('909 Kit', 2)).toBe('909 KIT P03');
    expect(entryName('909 Kit', 63)).toBe('909 KIT P64');
    expect(entryName('Twelve chars and more', 9).length).toBeLessThanOrEqual(16);
  });
});

describe('a stored pattern loads with its length and rate (#1892)', () => {
  /** a track of 64 steps at 1/8 (rate 2): pattern 1 with a note on step 49, pattern 2 (on the track's length and rate) one
   *  on step 53 */
  function long(): ReturnType<typeof rig> {
    const r = rig();
    r.a.params.len = 64;
    r.a.params.rate = 2;
    r.a.notes = [n(0, 1, 36), n(48, 1, 38)];
    r.a.patterns = [{ notes: [n(0, 1, 36), n(52, 2, 40)] }];
    return r;
  }

  it('pattern 2..64 gets the length and rate it was saved with as its own, none where that is the track\'s', () => {
    const into = rig();
    applyPayload(into.p, 1, encodePayload(long().p, 1), true);
    expect(into.a.patterns![0]).toMatchObject({ len: 64, rate: 2 });
    expect(patternOf(into.a, 1)).toMatchObject({ len: 64, rate: 2 });
    expect([into.a.params.len, into.a.params.rate]).toEqual([16, 4]);
    const same = rig();
    applyPayload(same.p, 1, encodePayload(rig().p, 1), true);
    expect(same.a.patterns![0]!.len).toBeUndefined();   // (16 steps at 1/16 on such a track: the track's)
    expect(same.a.patterns![0]!.rate).toBeUndefined();
  });

  it('pattern 1 sets the track\'s length and rate; the track\'s other patterns on the track\'s keep them as their own', () => {
    const into = rig();
    into.b.patterns = [{ notes: [n(1, 1, 50)] }];
    applyPayload(into.p, 0, encodePayload(long().p, 0), true);
    expect([into.a.params.len, into.a.params.rate]).toEqual([64, 2]);
    expect(into.a.notes).toEqual([n(0, 1, 36), n(48, 1, 38)]);
    expect(into.a.patterns![0]).toMatchObject({ len: 16, rate: 4 });   // (it played 16 steps at 1/16, and still does)
    expect([into.b.params.len, into.b.params.rate]).toEqual([16, 4]);   // (the other track's entry is as it is)
    expect(into.b.patterns![0]!.len).toBeUndefined();
  });

  it('a payload written before 1.43 (len 0) takes its length from its last page with notes, never shorter than the track', () => {
    const old = (k: number): Uint8Array => encodePayload(long().p, k, undefined, true);
    expect(decodePayload(old(1)).tracks[0]!.len).toBe(0);
    const two = rig();
    applyPayload(two.p, 1, old(1), true);
    expect(two.a.patterns![0]!.len).toBe(64);   // (a note on step 53: the fourth page of 16)
    expect(two.a.patterns![0]!.rate).toBeUndefined();   // (no rate written: the track's)
    const one = rig();
    applyPayload(one.p, 0, old(0), true);
    expect([one.a.params.len, one.a.params.rate]).toEqual([64, 4]);   // (a note on step 49)
    const inside = long();
    applyPayload(inside.p, 1, encodePayload(rig().p, 1, undefined, true), true);
    expect(inside.a.patterns![0]!.len).toBeUndefined();   // (its notes inside steps 1..16: the track's 64)
    expect([loadedLength(0, [n(20, 1, 40)], 16), loadedLength(0, [n(15, 1, 40)], 16), loadedLength(0, [], 12), loadedLength(24, [n(40, 1, 40)], 16)]).toEqual([32, 16, 12, 24]);
  });

  it('a patch\'s own links keep their length as before: len 0 is the track\'s, pattern 1 keeps the track\'s', () => {
    const two = rig();
    applyPayload(two.p, 1, encodePayload(long().p, 1, undefined, true));
    expect(two.a.patterns![0]!.len).toBeUndefined();
    const one = rig();
    applyPayload(one.p, 0, encodePayload(long().p, 0));
    expect(one.a.params.len).toBe(16);
    const back = long();
    applyPayload(back.p, 1, encodePayload(long().p, 1));
    expect(back.a.patterns![0]!.len).toBeUndefined();   // (64 on its 64-step track: the track's, as it was)
  });

  it('links and entries stored before 1.43 stay clean: the pattern is the old payload too', () => {
    const { p } = long();
    const old = encodePayload(p, 1, undefined, true), now = encodePayload(p, 1);
    expect(fnv(FNV0, old)).not.toBe(fnv(FNV0, now));
    expect(payloadIs(p, 1, fnv(FNV0, old)) && payloadIs(p, 1, fnv(FNV0, now))).toBe(true);
    expect(payloadIs(p, 1, fnv(FNV0, old) ^ 1)).toBe(false);
    const entry = { id: 7, len: old.length, hash: fnv(FNV0, old), layout: 0, tracks: 2, readOnly: false, kept: false, name: 'OLD' };
    expect(storePlan(p, [entry]).links[1]).toEqual({ id: 7, hash: entry.hash });   // (no second copy in the store)
    link(p, 1, 7, entry.hash);
    expect(linkPlan(p, deviceView(p, true).patch, new Map([[7, entry.hash]])).refs).toEqual([1]);
  });
});
