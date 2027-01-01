// SPDX-License-Identifier: GPL-3.0-only
// The Install panel's look at the bank before firmware 1.26 (#1202, G9), and before older firmware goes onto a 1.26 FM-1
// (P2): install-bank.ts's decisions.
import { describe, expect, it } from 'vitest';
import { binLength } from './bank';
import { DEFS } from './modules';
import { addModule, connect, emptyPatch, type Patch } from './patch';
import { BackupHeld, bankBackup, bankPlan, BACKUP_TEXT, checkWideBank, movesText, needsBankCheck, OLDER_FIRMWARE_TEXT, packageBeforeStore, packageHasSmallBank, sendsBank, storesEveryPattern, tooManyText } from './install-bank';
import { encodePatch } from './patchbin';
import { encodePayload, fnv, FNV0 } from './pattern-store';
import { CMD, parseInfo, SLOT_INLINE, type SlotInfo, type SlotRefusal, type StoredPatternEntry } from './protocol';

/** a bank of `n` slots with these used ones */
const bank = (n: number, used: number[]): SlotInfo[] =>
  Array.from({ length: n }, (_, slot) => ({ slot, used: used.includes(slot), length: used.includes(slot) ? 900 : 0, name: used.includes(slot) ? `PATCH ${slot + 1}` : '' }));
const range = (from: number, to: number): number[] => Array.from({ length: to - from }, (_, i) => from + i);

describe('the bank before firmware 1.26', () => {
  it('only a 1.26 or later package (or a dev or CI build) has the small bank', () => {
    expect(packageHasSmallBank('FM-1_7012600')).toBe(true);
    expect(packageHasSmallBank('FM-1_7012701')).toBe(true);
    expect(packageHasSmallBank('FM-1_7020000')).toBe(true);
    expect(packageHasSmallBank('FM-1_7000000')).toBe(true);
    expect(packageHasSmallBank('FM-1_7012500')).toBe(false);
    expect(packageHasSmallBank('FM-1_717')).toBe(false);
    expect(packageHasSmallBank('FM-1_015')).toBe(false);
  });

  it('looks only at an FM-1 with more than 48 slots whose firmware does not store every pattern', () => {
    const base = [1, 128, 255, 3, 1, 0, 0, 31, 59, 1, 25, 0, 0, 0, 2];
    const info = (rest: number[]) => parseInfo({ cmd: CMD.info, payload: [...base, ...rest] })!;
    expect(needsBankCheck(info([60, 0, 0, 0, 0]))).toBe(true);           // 1.25: 60 slots
    expect(needsBankCheck(parseInfo({ cmd: CMD.info, payload: base.slice(0, 12) })!)).toBe(true);   // before the store: 64
    expect(needsBankCheck(info([48, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2]))).toBe(false);       // 1.26
    expect(needsBankCheck(info([60, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2]))).toBe(false);       // 1.26 that kept 60 slots: it says so itself
  });

  it('installs over empty slots 49..60, says which move when 48 or fewer are used, and asks above 48', () => {
    expect(bankPlan(bank(60, range(0, 48)))).toEqual({ kind: 'install' });
    expect(bankPlan(bank(60, []))).toEqual({ kind: 'install' });
    const moves = bankPlan(bank(60, [0, 1, 51, 56]));
    expect(moves.kind).toBe('moves');
    expect(moves.kind === 'moves' && moves.moving.map((s) => s.slot)).toEqual([51, 56]);
    const full = bankPlan(bank(60, [...range(0, 46), 48, 59]));
    expect(full.kind).toBe('moves');   // (exactly 48: they all fit)
    const over = bankPlan(bank(60, [...range(0, 48), 50, 59]));
    expect(over.kind === 'choose' && [over.used.length, over.over]).toEqual([50, 2]);
    expect(bankPlan(bank(64, range(0, 64)))).toMatchObject({ kind: 'choose', over: 16 });
  });

  it('names the slots in what it says', () => {
    const moving = bank(60, [51, 56]).filter((s) => s.used);
    expect(movesText(moving)).toContain('52 PATCH 52, 57 PATCH 57');
    const used = bank(60, [...range(0, 48), 50, 59]).filter((s) => s.used);
    const text = tooManyText(used);
    expect(text).toContain('50 patches');
    expect(text).toContain('51 PATCH 51, 60 PATCH 60');
    expect(text).toContain('Free 2 slots');
  });
});

it('protects both kinds of larger patch even when two dev builds have the same product id', async () => {
  const info = parseInfo({ cmd: CMD.info, payload: [1, 254, 255, 3, 1, 0, 0, 31, 83, ...Array(20).fill(0), 0, 30, 0, 2] })!;
  const slots = bank(7, [0, 1, 2, 3, 4, 6]);
  slots[6].format = 82;
  Object.assign(slots[0], { format: 81, length: 3840 });
  Object.assign(slots[1], { format: 64, length: 3841 });
  Object.assign(slots[2], { format: 83 });
  slots[3].sample = true;
  // Slot 5 is a patch but its format is missing, so it is unsafe to downgrade.
  for (const target of [undefined, 3840]) {
    await expect(checkWideBank(info, target, async () => slots)).rejects.toThrow(/02 PATCH 2, 03 PATCH 3, 05 PATCH 5, 07 PATCH 7/);
  }
  await expect(checkWideBank(info, 7680, async () => slots)).resolves.toBeUndefined();
  await expect(checkWideBank(info, undefined, async () => [slots[0], slots[3], slots[5]])).resolves.toBeUndefined();
});

it('protects occupied slots when format 82 firmware cannot report the stored format', async () => {
  const info = parseInfo({ cmd: CMD.info, payload: [1, 254, 255, 3, 1, 0, 0, 31, 82, ...Array(20).fill(0)] })!;
  await expect(checkWideBank(info, undefined, async () => bank(48, [47]))).rejects.toThrow(/48 PATCH 48/);
  await expect(checkWideBank(info, undefined, async () => bank(48, []))).resolves.toBeUndefined();
});

describe('older firmware over a 1.26 FM-1 (#1202 P2)', () => {
  it('warns for a Matryoshka package before 1.26 over an FM-1 that stores every pattern', () => {
    expect(packageBeforeStore('FM-1_7012500')).toBe(true);
    expect(packageBeforeStore('FM-1_717')).toBe(true);
    expect(packageBeforeStore('FM-1_7012600')).toBe(false);
    expect(packageBeforeStore('FM-1_7000000')).toBe(false);   // (a dev or CI build is the current source)
    expect(packageBeforeStore('FM-1_015')).toBe(false);
    const base = [1, 128, 255, 3, 1, 0, 0, 31, 59, 1, 25, 0, 0, 0, 2, 48, 0, 0, 0, 0, 0, 0, 0, 0, 0];
    expect(storesEveryPattern(parseInfo({ cmd: CMD.info, payload: [...base, 2] })!)).toBe(true);
    expect(storesEveryPattern(parseInfo({ cmd: CMD.info, payload: [...base, 0] })!)).toBe(false);
    expect(storesEveryPattern(parseInfo({ cmd: CMD.info, payload: base.slice(0, 16) })!)).toBe(false);
    expect(OLDER_FIRMWARE_TEXT).toContain('patterns 2 to 64');
    expect(BACKUP_TEXT).toContain('kept copies');
    expect(sendsBank(parseInfo({ cmd: CMD.info, payload: [...base, 6] })!)).toBe(true);
    expect(sendsBank(parseInfo({ cmd: CMD.info, payload: [...base, 2] })!)).toBe(false);
  });

  const info = parseInfo({ cmd: CMD.info, payload: [1, 128, 255, 3, 1, 0, 0, 31, 59, ...Array(16).fill(0), 6] })!;

  it('refuses a patch-only backup even when no slot appears occupied', async () => {
    const read = {
      info: { ...info, features35: 3 },
      list: async () => [], slot: async () => new Uint8Array(), pattern: async () => null,
    };
    await expect(bankBackup([], [], read)).rejects.toThrow(/instrument projects/);
    read.info.features35 = 5; // transfers supported, firmware confirms no protected records
    const project: SlotInfo = { slot: 0, used: true, protected: 'linked project', length: 3841, name: 'NIGHT' };
    await expect(bankBackup([project], [], read)).rejects.toThrow(/protected linked project/);
    expect(() => bankPlan([project])).toThrow(/protected linked project/);
    await expect(checkWideBank({ ...read.info, maxPatchBytes: 7680 }, undefined, async () => [project])).rejects.toThrow(/protected linked project/);
    expect((await bankBackup([], [], read)).slots).toEqual([]);
    read.info.features35 = 2;
    expect((await bankBackup([], [], read)).slots).toEqual([]);
  });

  const groove = (name: string, note: number): Patch => {
    const p = emptyPatch(name);
    addModule(p, DEFS.fm1, 0, 0);
    const out = addModule(p, DEFS.output, 0, 0);
    const st = addModule(p, DEFS.steps, 0, 0);
    connect(p, DEFS, { module: st.id, port: 'pitch' }, { module: out.id, port: 'l' });
    st.patterns = [null, { notes: [{ at: 0, len: 1, note, vel: 100 }] }];
    return p;
  };
  const entry = (id: number, name: string, payload: Uint8Array, kept = false): StoredPatternEntry => ({ id, len: payload.length, hash: fnv(FNV0, payload), layout: 0, tracks: 1, readOnly: false, kept, name });

  it('reads every slot from the FM-1 (SLOT_GET), the kept copies, and this browser’s copy of a slot with the FM-1’s patterns inside', async () => {
    // slot 1: the browser's copy links pattern 3 to entry 5, which on the FM-1 holds another pattern now (SAVE wrote it);
    // slot 3 is too big for older firmware with every pattern inside; slot 4 cannot be read
    const copy = groove('Groove', 40);
    const onFm1 = encodePayload(groove('Other', 52), 2), keptPayload = encodePayload(groove('K', 60), 2);
    // (the slot as the FM-1 stores it: pattern 3 a link to entry 5, its notes left to the store)
    const own = fnv(FNV0, encodePayload(copy, 2));
    copy.modules.find((m) => m.type === 'fm1')!.seq = { links: { 2: { id: 5, hash: own } } };
    const stored = encodePatch(copy, true, 0, 0, new Map([[5, own]]));
    const big = groove('Big', 45);
    big.modules.find((m) => m.type === 'fm1')!.seq = { links: { 2: { id: 9, hash: fnv(FNV0, encodePayload(big, 2)) } } };
    const bigStored = encodePatch(big, true, 0, 0, new Map([[9, fnv(FNV0, encodePayload(big, 2))]]));
    const inline = encodePatch(groove('Groove', 52));
    const payloads = new Map([[5, onFm1], [9, encodePayload(big, 2)], [12, keptPayload]]);
    const slots: SlotInfo[] = [
      { slot: 0, used: true, length: stored.length, name: 'GROOVE' },
      { slot: 1, used: false, length: 0, name: '' },
      { slot: 2, used: true, length: bigStored.length, name: 'BIG' },
      { slot: 3, used: true, length: 700, name: 'LOST' },
    ];
    const reads: [number, number][] = [];
    const read = {
      info,
      slot: async (s: number, mode: number): Promise<Uint8Array | SlotRefusal> => (reads.push([s, mode]), s === 0 ? (mode === SLOT_INLINE ? inline : stored) : s === 2 ? (mode === SLOT_INLINE ? 'too big' : bigStored) : 'empty'),
      list: async () => [entry(5, 'GROOVE P03', onFm1), entry(9, 'BIG P03', payloads.get(9)!), entry(12, 'MY KEEP', keptPayload, true)],
      pattern: async (id: number) => payloads.get(id) ?? null,
    };
    const b = await bankBackup(slots, [{ name: 'Groove', patch: () => copy }], read, 7);
    expect(reads.map(([s]) => s)).not.toContain(1);
    expect(b.slots.map((s) => [s.slot, s.name, !!s.patterns])).toEqual([[0, 'GROOVE', false], [2, 'BIG', true]]);
    expect(Array.from(b.slots[0].binary)).toEqual(Array.from(inline));
    expect(b.slots[1].patterns).toEqual([{ id: 9, name: 'BIG P03', payload: payloads.get(9) }]);
    expect(b.onlyNew.map((s) => s.slot)).toEqual([2]);
    expect(b.unreadable.map((s) => s.slot)).toEqual([3]);
    expect(b.kept).toEqual([{ name: 'MY KEEP', payload: keptPayload }]);
    expect(b.patches.map((p) => p.name)).toEqual(['Groove']);
    expect(b.patches[0].modules.find((m) => m.type === 'fm1')!.seq?.links).toBeUndefined();
    expect(Array.from(encodePayload(b.patches[0], 2))).toEqual(Array.from(onFm1));
  });

  it('keeps the linked one-slot copy when the inline answer crosses the old limit', async () => {
    const p = groove('Groove', 45);
    const payload = encodePayload(p, 2), hash = fnv(FNV0, payload);
    p.modules.find((m) => m.type === 'fm1')!.seq = { links: { 2: { id: 5, hash } } };
    const stored = encodePatch(p, true, 0, 0, new Map([[5, hash]]));
    const slots = [{ slot: 0, name: 'GROOVE', length: stored.length, used: true }];
    const read = {
      info,
      slot: async (_s: number, mode: number) => mode === SLOT_INLINE ? new Uint8Array(3841) : stored,
      list: async () => [entry(5, 'P03', payload)],
      pattern: async () => payload,
    };
    const b = await bankBackup(slots, [], read);
    expect(b.onlyNew).toEqual(slots);
    expect(b.slots[0].binary).toEqual(stored);
    expect(b.slots[0].patterns).toEqual([{ id: 5, name: 'P03', payload }]);
  });

  it('stops with a reason to retry while the FM-1 cannot lend its running patch', async () => {
    for (const why of ['edited', 'running'] as const) {
      const read = { info, slot: async (): Promise<SlotRefusal> => why, list: async () => [], pattern: async () => null };
      const e = await bankBackup([{ slot: 0, used: true, length: 9, name: 'X' }], [], read).catch((x: unknown) => x);
      expect(e).toBeInstanceOf(BackupHeld);
      expect((e as BackupHeld).reason).toBe(why);
    }
  });
});
