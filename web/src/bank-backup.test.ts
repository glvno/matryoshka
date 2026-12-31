// SPDX-License-Identifier: GPL-3.0-only
// The FM-1 bank backup (#1202 P2, G8): its lists in this browser and in a backup file (bank-backup.ts, migrate.ts), the
// restore into an FM-1's slots (a 1.26-only slot's patterns into the store first, its links renamed), and SLOT_GET's frames.
import { describe, expect, it } from 'vitest';
import { BANK_BACKUP_KEY, KEPT_PATTERNS_KEY, keepBackup, keptJson, readKeptJson, readSlotsJson, restoreBankBackup, restoreKept, savedSlots, slotsJson, type RestoreLink, type SlotBackup } from './bank-backup';
import { linksOf } from './bin-links';
import { DEFS } from './modules';
import { addModule, connect, newPatch } from './patch';
import { addPolyGroups } from './test-poly';
import { widePatch } from './test-wide-patch';
import { planImport } from './migrate';
import { encodePatch } from './patchbin';
import { encodePayload, fnv, FNV0, payloadHash } from './pattern-store';
import { buildFactoryBank } from './factory-bank';
import { CMD, frame, parse, parseInfo, parsePatEntry, parseSlotData, readSlotBinary, slotGetFrame, SLOT_INLINE, type StoredPatternEntry } from './protocol';

/** a Storage in memory */
function memory(): Storage {
  const m = new Map<string, string>();
  return { get length() { return m.size; }, key: (i) => [...m.keys()][i] ?? null, getItem: (k) => m.get(k) ?? null, setItem: (k, v) => void m.set(k, v), removeItem: (k) => void m.delete(k), clear: () => m.clear() };
}

// A linked kit that still fits in a single slot on older firmware.
const kit = buildFactoryBank().find(c => c.name === '808 Kit')!.patch;
const stored = encodePatch(kit, true, 0, 0, 'assume');
const links = linksOf(stored);
const payloads = links.map(([q]) => encodePayload(kit, q));
const onlyNew: SlotBackup = { slot: 4, name: '808 KIT', binary: stored, patterns: links.map(([, id], k) => ({ id, name: `808 KIT P${k + 2}`, payload: payloads[k] })), saved: 2 };
const inline: SlotBackup = { slot: 0, name: 'LEAD', binary: encodePatch(newPatch(DEFS)), saved: 1 };

describe('the bank backup in this browser and in a file', () => {
  it('keeps the slots and kept copies as JSON, merged without twins', () => {
    expect(readSlotsJson(slotsJson([inline, onlyNew]))).toEqual([inline, onlyNew]);
    expect(readKeptJson(keptJson([{ name: 'K', payload: Uint8Array.from([1, 2]) }]))).toEqual([{ name: 'K', payload: Uint8Array.from([1, 2]) }]);
    expect(readSlotsJson('nonsense')).toEqual([]);
    const s = memory();
    keepBackup([inline], [{ name: 'K', payload: Uint8Array.from([1, 2]) }], s);
    keepBackup([inline, onlyNew], [{ name: 'K', payload: Uint8Array.from([1, 2]) }], s);
    expect(savedSlots(s)).toEqual([inline, onlyNew]);
    expect(readKeptJson(s.getItem(KEPT_PATTERNS_KEY))).toHaveLength(1);
  });

  it('keeps new music under reused link ids in backups and browser imports', () => {
    const here = memory();
    const changed = { ...onlyNew, saved: 3, patterns: onlyNew.patterns!.map((p) => ({ ...p, payload: payloads[1] })) };
    keepBackup([onlyNew], [], here);
    const plan = planImport({ [BANK_BACKUP_KEY]: slotsJson([changed]) }, (k) => here.getItem(k), () => true);
    expect(readSlotsJson(plan.writes[BANK_BACKUP_KEY])).toEqual([onlyNew, changed]);
    keepBackup([changed], [], here);
    keepBackup([{ ...onlyNew, saved: 4 }], [], here);
    expect(savedSlots(here)).toEqual([{ ...onlyNew, saved: 4 }, changed]);
  });

  it('Load patch from .json of a backup file brings both lists in, an identical entry once', () => {
    const here = memory();
    here.setItem(BANK_BACKUP_KEY, slotsJson([inline]));
    here.setItem(KEPT_PATTERNS_KEY, keptJson([{ name: 'K', payload: Uint8Array.from([1, 2]) }]));
    const plan = planImport({ [BANK_BACKUP_KEY]: slotsJson([{ ...inline, saved: 9 }, onlyNew]), [KEPT_PATTERNS_KEY]: keptJson([{ name: 'K', payload: Uint8Array.from([1, 2]) }, { name: 'J', payload: Uint8Array.from([3]) }]) }, (k) => here.getItem(k), () => true);
    expect(readSlotsJson(plan.writes[BANK_BACKUP_KEY]).map((x) => x.slot)).toEqual([0, 4]);
    expect(readKeptJson(plan.writes[KEPT_PATTERNS_KEY]).map((k) => k.name)).toEqual(['K', 'J']);
    expect(plan.brought).toEqual(['1 FM-1 bank backup slot', '1 kept pattern copy']);
  });
});

describe('Restore FM-1 bank backup', () => {
  function fm1(bankSlots: number, patternsStored = true) {
    const entries: StoredPatternEntry[] = [{ id: 30, len: payloads[0].length, hash: fnv(FNV0, payloads[0]), layout: 0, tracks: 1, readOnly: false, kept: false, name: 'SAME' }];
    const written = new Map<number, Uint8Array>(), puts: string[] = [];
    let next = 100;
    const link: RestoreLink = {
      connected: true, bankSlots, hasPatternStore: true, patternsStored,
      info: parseInfo({ cmd: CMD.info, payload: [1, 254, 255, 3, 1, 0, 0, 31, 81] }),
      readBank: async () => Array.from({ length: bankSlots }, (_, slot) => ({ slot, used: false, length: 0, name: '' })),
      listPatterns: async () => entries.map((e) => ({ ...e })),
      putPattern: async (_id, name) => (puts.push(name), next++),
      uploadSlotBin: async (slot, _name, bin) => void written.set(slot, bin),
    } as RestoreLink;
    return { link, written, puts };
  }

  it('leaves instrument projects and the saved backup untouched, including linked and kept patterns', async () => {
    const s = memory();
    const kept = [{ name: 'K', payload: payloads[0] }];
    keepBackup([inline, onlyNew], kept, s);
    const { link, written, puts } = fm1(48);
    link.info!.features35 = 1;
    const asked: string[] = [];
    expect(await restoreBankBackup(link, (q) => (asked.push(q), true), s)).toContain('instrument projects');
    await expect(restoreKept(link, s)).rejects.toThrow(/instrument projects/);
    expect(asked).toEqual([]);
    expect(written.size).toBe(0);
    expect(puts).toEqual([]);
    expect(readKeptJson(s.getItem(KEPT_PATTERNS_KEY))).toEqual(kept);
  });

  it('writes the newest backup of each slot, asking first; a 1.26-only slot’s patterns go into the store and its links name them', async () => {
    const s = memory();
    s.setItem(BANK_BACKUP_KEY, slotsJson([inline, onlyNew, { ...inline, slot: 50, name: 'FAR' }]));
    const { link, written, puts } = fm1(48);
    const asked: string[] = [];
    const said = await restoreBankBackup(link, (q) => (asked.push(q), true), s);
    expect(asked[0]).toContain('01 LEAD, 05 808 KIT');
    expect(asked[0]).toContain('51 FAR: past this FM-1');
    expect([...written.keys()]).toEqual([0, 4]);
    expect(Array.from(written.get(0)!)).toEqual(Array.from(inline.binary));
    // (pattern 2's payload is on the FM-1 as entry 30: reused; the others are new entries 100..)
    expect(puts).toHaveLength(links.length - 1);
    expect(linksOf(written.get(4)!).map(([, id]) => id)).toEqual([30, ...links.slice(1).map((_, k) => 100 + k)]);
    expect(said).toContain('Restored 2 slots (01, 05)');
    expect(await restoreBankBackup(link, () => false, s)).toBe('Nothing restored.');
  });

  it('rewrites a linked pattern freed when the previous slot was overwritten', async () => {
    const s = memory();
    s.setItem(BANK_BACKUP_KEY, slotsJson([inline, onlyNew]));
    const { link, written } = fm1(48);
    const list = link.listPatterns;
    link.listPatterns = async () => written.has(0) ? [] : list();
    await restoreBankBackup(link, () => true, s);
    expect(linksOf(written.get(4)!)[0][1]).toBe(100);
  });

  it('checks the group limit before restoring even the first linked pattern', async () => {
    const s = memory(), patch = structuredClone(kit);
    addPolyGroups(patch, [1, 1, 6, 1, 1]);
    const binary = encodePatch(patch, true, 82, 0, 'assume');
    s.setItem(BANK_BACKUP_KEY, slotsJson([{ ...onlyNew, binary }]));
    const { link, written, puts } = fm1(48);
    Object.assign(link.info!, { patchFormats: { min: 31, max: 83 }, maxPatchBytes: 7680, maxCables: 512, features27: 63 });
    expect(await restoreBankBackup(link, () => true, s)).toContain('Update the FM-1');
    expect(puts).toEqual([]);
    expect(written.size).toBe(0);
    link.info!.features27 |= 64;
    await restoreBankBackup(link, () => true, s);
    expect(linksOf(written.get(onlyNew.slot)!)[0][1]).toBe(30);
  });
  it('checks note pools before restoring linked patterns even without mixer metadata', async () => {
    const s = memory(), patch = structuredClone(kit);
    for (let i = 0; i < 3; i++) addModule(patch, DEFS.arp, 0, i * 100);
    const binary = encodePatch(patch, true, 0, 0, 'assume');
    s.setItem(BANK_BACKUP_KEY, slotsJson([{ ...onlyNew, binary }]));
    const { link, written, puts } = fm1(48);
    Object.assign(link.info!, { patchFormats: { min: 31, max: 83 }, maxPatchBytes: 7680, maxCables: 512, features27: 32 });
    expect(await restoreBankBackup(link, () => true, s)).toContain('Update the FM-1');
    expect(puts).toEqual([]);
    expect(written.size).toBe(0);
    link.info!.features27 = 16;
    await restoreBankBackup(link, () => true, s);
    expect(linksOf(written.get(onlyNew.slot)!)[0][1]).toBe(30);
  });
  it('checks track levels before restoring linked patterns to firmware that only knows wide cables', async () => {
    const s = memory(), patch = structuredClone(kit);
    patch.modules.find(m => m.type === 'steps')!.trackLevel = 0;
    const binary = encodePatch(patch, true, 0, 0, 'assume');
    s.setItem(BANK_BACKUP_KEY, slotsJson([{ ...onlyNew, binary }]));
    const { link, written, puts } = fm1(48);
    Object.assign(link.info!, { patchFormats: { min: 31, max: 83 }, maxPatchBytes: 7680, maxCables: 512, features27: 31 });
    expect(await restoreBankBackup(link, () => true, s)).toContain('Update the FM-1');
    expect(puts).toEqual([]);
    expect(written.size).toBe(0);
    link.info!.features27 |= 32;
    await restoreBankBackup(link, () => true, s);
    expect(written.has(onlyNew.slot)).toBe(true);
  });
  it('requires the larger copy pool even when fewer than 255 modules fit in an older slot format', async () => {
    const s = memory(), patch = newPatch(DEFS);
    let source = { module: patch.modules[0].id, port: 'gate' };
    for (let i = 0; i < 191; i++) {
      const mixer = addModule(patch, DEFS.mixer, 0, 0);
      mixer.stereo = true;
      connect(patch, DEFS, source, { module: mixer.id, port: 'in1' });
      source = { module: mixer.id, port: 'out' };
    }
    connect(patch, DEFS, source, { module: patch.modules[1].id, port: 'l' });
    const binary = encodePatch(patch, true, 82);
    s.setItem(BANK_BACKUP_KEY, slotsJson([{ ...inline, binary }]));
    const { link, written } = fm1(48);
    const info = [1, 254, 255, 3, 1, 0, 0, 31, 84, ...Array(16).fill(0), 16, 0, 127, 0, 0, 30, 0, 2];
    link.info = parseInfo({ cmd: CMD.info, payload: info });
    expect(await restoreBankBackup(link, () => true, s)).toContain('384 module copies');
    expect(written.size).toBe(0);
    link.info = parseInfo({ cmd: CMD.info, payload: [...info, 64, 1] });
    await restoreBankBackup(link, () => true, s);
    expect(written.get(0)).toEqual(binary);
  });

  it('checks a format 84 slot before restoring any pattern, then rewrites links past the high cables', async () => {
    const s = memory(), patch = widePatch();
    patch.modules[2].patterns = [{ notes: [{ at: 0, len: 1, note: 60, vel: 100 }] }];
    patch.modules[0].seq = { links: { 1: { id: 555, hash: payloadHash(patch, 1) } } };
    const binary = encodePatch(patch, true), patterns = [{ id: 555, name: 'BIG P2', payload: encodePayload(patch, 1) }];
    const save = (bytes: Uint8Array) => s.setItem(BANK_BACKUP_KEY, slotsJson([{ ...inline, binary: bytes, patterns }]));
    save(binary);
    const { link, written, puts } = fm1(48);
    const info = (v: number, ...limit: number[]) => parseInfo({ cmd: CMD.info, payload: [1, 254, 255, 3, 1, 0, 0, 31, v,
      ...Array(16).fill(0), 16, 0, 127, 0, 0, 30, 0, 2, ...limit] });
    for (const peer of [info(83, 64, 1), info(84), info(84, 64), info(84, 0, 1)]) {
      link.info = peer;
      expect(await restoreBankBackup(link, () => true, s)).toContain('Update the FM-1');
    }
    link.info = info(84, 1, 1);
    save(binary.subarray(0, -1));
    expect(await restoreBankBackup(link, () => true, s)).toContain('damaged');
    expect(puts).toEqual([]);
    expect(written.size).toBe(0);
    save(binary);
    await restoreBankBackup(link, () => true, s);
    expect(puts).toEqual(['BIG P2']);
    expect(linksOf(written.get(0)!)).toEqual([[1, 100]]);
  });

  it('does not put linked patterns or slot bytes onto a pre-83 FM-1 for either kind of larger patch', async () => {
    const s = memory();
    const many = stored.slice();
    many[1] = 83;
    const big = new Uint8Array(3841);
    big.set(stored);
    const packed = stored.slice();
    packed[1] = 82;
    s.setItem(BANK_BACKUP_KEY, slotsJson([{ ...onlyNew, binary: big }, { ...onlyNew, slot: 1, binary: many }, { ...onlyNew, slot: 2, binary: packed }]));
    const { link, written, puts } = fm1(48);
    const result = await restoreBankBackup(link, () => true, s);
    expect(result).toContain('Update the FM-1 firmware');
    expect(written.size).toBe(0);
    expect(puts).toEqual([]);
  });

  it('checks occupied space before writing a backup and releases room first when two patches swap sizes', async () => {
    const s = memory();
    const wide = { ...inline, slot: 1, name: 'BIG', binary: new Uint8Array(3841) };
    const { link, written } = fm1(3);
    link.info = parseInfo({ cmd: CMD.info, payload: [1, 254, 255, 3, 1, 0, 0, 31, 83, ...Array(20).fill(0), 0, 30, 0, 2] });
    link.readBank = async () => [
      { slot: 0, name: 'LARGE', used: true, length: 4000 },
      { slot: 1, name: 'SMALL', used: true, length: 20 },
      { slot: 2, name: '', used: false, length: 0 },
    ];
    s.setItem(BANK_BACKUP_KEY, slotsJson([wide]));
    expect(await restoreBankBackup(link, () => true, s)).toContain('Not enough room');
    expect(written.size).toBe(0);
    s.setItem(BANK_BACKUP_KEY, slotsJson([wide, inline]));
    await restoreBankBackup(link, () => true, s);
    expect([...written.keys()]).toEqual([0, 1]);
    expect(written.get(1)).toEqual(wide.binary);
  });

  it('a 1.26-only slot does not go onto older firmware', async () => {
    const s = memory();
    s.setItem(BANK_BACKUP_KEY, slotsJson([onlyNew]));
    const { link, written } = fm1(60, false);
    expect(await restoreBankBackup(link, () => true, s)).toContain('only onto an FM-1 with firmware 1.26');
    expect(written.size).toBe(0);
  });
});

describe('SLOT_GET (#1202 G8)', () => {
  it('asks by slot, offset and mode, and reads SLOT_DATA back in pieces or with its refusals', async () => {
    expect(parse(slotGetFrame(3, 256, SLOT_INLINE))).toEqual({ cmd: CMD.slotGet, payload: [3, 0, 1, 1] });
    const data = (slot: number, total: number, offset: number, bytes: number[] = []) => parse(frame(CMD.slotData, [slot, total & 0xff, total >> 8, offset & 0xff, offset >> 8, ...bytes]))!;
    expect(parseSlotData(data(2, 0xfffe, 0))!.total).toBe('too big');
    expect(parseSlotData(data(2, 0xfffc, 0))!.total).toBe('running');
    const bin = Array.from({ length: 300 }, (_, i) => i & 0xff);
    const asks: number[][] = [];
    const ask = async (f: Uint8Array) => {
      const q = parse(f)!.payload;
      asks.push(q);
      const off = q[1] | q[2] << 8;
      return data(q[0], bin.length, off, bin.slice(off, off + 256));
    };
    expect(Array.from(await readSlotBinary(ask, 7, SLOT_INLINE) as Uint8Array)).toEqual(bin);
    expect(asks).toEqual([[7, 0, 0, 1], [7, 0, 1, 1]]);
    expect(await readSlotBinary(async () => data(7, 0xfffd, 0), 7, SLOT_INLINE)).toBe('edited');
    expect(await readSlotBinary(async () => data(7, 0xffff, 0), 7)).toBe('empty');
  });

  it('PAT’s flags: bit 1 a kept copy, bit 0 read-only (firmware before 1.26)', () => {
    const pat = (flags: number) => parsePatEntry(parse(frame(CMD.pat, [0, 0, 1, 0, 5, 0, 9, 0, 1, 2, 3, 4, 0, 0, 0, 0, 1, flags, ...Array.from('MY KEEP', (c) => c.charCodeAt(0)), ...new Array(9).fill(0)]))!)!.entry!;
    expect(pat(2)).toMatchObject({ id: 5, len: 9, kept: true, readOnly: false, name: 'MY KEEP' });
    expect(pat(1)).toMatchObject({ kept: false, readOnly: true });
  });
});
