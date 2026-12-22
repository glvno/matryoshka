// SPDX-License-Identifier: GPL-3.0-only
import { beforeEach, expect, it } from 'vitest';
import { addToBank, bankMatches, bankPatches, bankPrefix, binLength, knownCopy, slotCopy, slotFor, slotMoves, uploadLoses } from './bank';
import { encodePatch } from './patchbin';
import { readLabel } from './patch-reader';
import { addModule, emptyPatch, type Patch } from './patch';
import { DEFS } from './modules';
import { FM1_PRESETS, PRESETS } from './presets';
import { SLOTS_MAX as SLOTS, type SlotInfo } from './protocol';
import { relocatedPatches } from './community-factory';

const bank = (names: (string | null)[], length = 100): SlotInfo[] =>
  Array.from({ length: SLOTS }, (_, slot) => ({ slot, used: names[slot] != null, length: names[slot] != null ? length : 0, name: names[slot] ?? '' }));

const mem = new Map<string, string>();
beforeEach(() => {
  mem.clear();
  (globalThis as { localStorage?: unknown }).localStorage = {
    getItem: (k: string) => mem.get(k) ?? null,
    setItem: (k: string, v: string) => void mem.set(k, v),
    removeItem: (k: string) => void mem.delete(k),
  };
});

it('an upload loses the used slots past the list and the ones whose patch the list does not hold', () => {
  expect(uploadLoses(bank([]), ['Acid'])).toEqual([]);
  expect(uploadLoses(bank(['ACID', 'PAD']), ['Pad', 'Acid'])).toEqual([]); // same patches, another order
  expect(uploadLoses(bank(['ACID', 'PAD', 'BASS']), ['Acid', 'Pad']).map((s) => s.name)).toEqual(['BASS']);
  expect(uploadLoses(bank(['ACID', 'MINE']), ['Acid', 'Pad']).map((s) => s.slot)).toEqual([1]);
  expect(uploadLoses(bank(['A VERY LONG PATCH NA']), ['A very long patch name indeed'])).toEqual([]); // the device keeps 20 characters
});

it('→ on the FM-1 replaces the slot of that name, else takes the first empty one', () => {
  expect(slotFor(bank(['ACID', null, 'PAD']), 'Pad')).toEqual({ slot: 2, replaces: expect.objectContaining({ name: 'PAD' }) });
  expect(slotFor(bank(['ACID', null, 'PAD']), 'Bass')).toEqual({ slot: 1, replaces: null });
  expect(slotFor(bank(Array.from({ length: SLOTS }, (_, i) => `P${i}`)), 'Bass')).toBeNull();
});

it('counts a long patch as two slots without consuming another slot number and leaves samples alone', () => {
  const have = bank(['ACID', 'SAMPLE', 'PAD', null, null]).slice(0, 5);
  have[0].length = 3841;
  have[1].sample = true;
  have[2].length = 3840;
  expect(slotFor(have, 'NEW', 3841)).toBeNull();
  expect(slotFor(have, 'NEW', 3840)?.slot).toBe(3);
  expect(slotFor(have, 'PAD', 3841)?.slot).toBe(2);
  expect(slotFor(have.slice(0, 4), 'NEW')).toBeNull();
  expect(slotFor(have.slice(0, 4), 'ACID', 3841)).toBeNull();
  expect(slotFor(have.slice(0, 4), 'ACID', 3840)?.slot).toBe(0);
  const copy = [{ name: 'Acid', length: 3841 }, { name: 'Pad', length: 3840 }];
  expect(bankMatches(have, copy)).toBe(true);
  expect(uploadLoses(have, ['Pad', 'Acid'])).toEqual([]);
  expect([...slotMoves(have, copy.reverse())]).toEqual([[0, 2], [2, 0]]);
  expect(bankPrefix([3841, 3840, 3841, 100], 4)).toBe(2);
  expect(bankPrefix([3841, 3840, 3841, 100], 5)).toBe(3);
});

it('the FM-1 holds the bank when its used slots are the list, in order, by name and binary length', () => {
  const copy = [{ name: 'Acid', length: 100 }, { name: 'Pad', length: 100 }];
  expect(bankMatches(bank(['ACID', 'PAD']), copy)).toBe(true);
  expect(bankMatches(bank(['PAD', 'ACID']), copy)).toBe(false); // another order
  expect(bankMatches(bank(['ACID', 'PAD'], 99), copy)).toBe(false); // edited on the FM-1 (SAVE)
  expect(bankMatches(bank(['ACID', null, 'PAD']), copy)).toBe(false);
  expect(bankMatches(bank(['ACID', 'PAD', 'BASS']), copy)).toBe(false);
  expect(bankMatches(bank([]), [])).toBe(true);
});

it('this browser’s copy of a slot’s patch is the candidate with its name and length (knownCopy, which never asks the FM-1)', () => {
  const p = { name: 'x' } as Patch;
  const len = (q: Patch): number => (q === p ? 100 : 50);
  const s = bank(['ACID'])[0];
  expect(knownCopy(s, [{ name: 'Acid', patch: () => ({ name: 'y' }) as Patch }, { name: 'acid', patch: () => p, factory: true }], len)).toEqual({ name: 'acid', patch: p, factory: true });
  expect(knownCopy(s, [{ name: 'Bass', patch: () => p }], len)).toBeNull();
  expect(knownCopy(bank([])[0], [{ name: '', patch: () => p }], len)).toBeNull(); // an empty slot
});

it('a slot this browser has no copy of is read from an FM-1 that sends slots back (← and Save as bank); a copy still wins', async () => {
  const p = FM1_PRESETS['Monolith D']();
  const bin = encodePatch(p);
  const asked: number[] = [];
  const fm1 = { readsSlots: true, readSlotBin: async (slot: number) => (asked.push(slot), slot === 3 ? bin : null), getPattern: async () => null };
  const s: SlotInfo = { slot: 3, used: true, length: bin.length, name: 'MONOLITH D' };
  const read = await slotCopy(s, [], fm1);
  expect(read).toMatchObject({ name: 'MONOLITH D', factory: false });
  expect(read!.patch.name).toBe('MONOLITH D');
  expect(readLabel(read!.read!)).toMatch(/^Read from the FM-1/);
  expect(asked).toEqual([3]);
  // (this browser's copy of the slot's name and binary length: the FM-1 is not asked, D-605)
  const copy = await slotCopy({ ...s, length: binLength(p) }, [{ name: 'Monolith D', patch: () => p, factory: true }], fm1);
  expect(copy).toEqual({ name: 'Monolith D', patch: p, factory: true });
  expect(asked).toEqual([3]);
  expect(await slotCopy(s, [], { ...fm1, readsSlots: false })).toBeNull();   // (firmware before 1.26: no SLOT_GET)
  expect(await slotCopy({ ...s, slot: 4 }, [], fm1)).toBeNull();   // (the FM-1 sends nothing back)
  expect(await slotCopy(s, [], { ...fm1, readSlotBin: async () => Uint8Array.from([1, 2, 3]) })).toBeNull();   // (not a patch binary)
});

it('the bank takes patches that fit, never one over the FM-1 budget', () => {
  const name = 'Monolith D', make = PRESETS.Init;
  mem.set('matryoshka.bank', JSON.stringify([{ name }]));
  expect(addToBank({ ...make(), name: 'Mine' })).toMatch(/kept in the bank/);
  expect(addToBank({ ...make(), name: 'Mine' })).toMatch(/updated in the bank/);
  expect(addToBank({ ...make(), name })).toMatch(/factory patch/); // the factory entry of that name stays
  const huge = make();
  huge.modules = [...huge.modules, ...Array.from({ length: 400 }, (_, i) => ({ ...huge.modules.find((m) => m.type === 'output')!, id: 1000 + i }))];
  expect(addToBank({ ...huge, name: 'Huge' })).toMatch(/too big/);
  expect(bankPatches().map((e) => e.name)).not.toContain('Huge');
});

it('rejects growth past the offline bank limit without losing the previous copy', () => {
  const small = emptyPatch('Mine');
  const large = emptyPatch('Mine');
  for (let i = 0; i < 10; i++)
    addModule(large, DEFS.steps, 0, 0).factoryPatterns = { version: 1, ids: Array(64).fill('12345678') };
  const entries = Array.from({ length: 47 }, (_, i) => ({ name: `SMALL ${i}`, patch: small }));
  mem.set('matryoshka.bank', JSON.stringify(entries));
  expect(addToBank(small)).toContain('kept in the bank');
  const before = mem.get('matryoshka.bank');
  expect(addToBank(large)).toContain('Free 1 slot');
  expect(mem.get('matryoshka.bank')).toBe(before);
  entries.pop();
  mem.set('matryoshka.bank', JSON.stringify(entries));
  expect(addToBank(large)).toContain('kept in the bank');
  expect(addToBank({ ...small, name: 'Extra' })).toContain('Free 1 slot');
  expect(addToBank(small)).toContain('updated in');
  expect(addToBank({ ...small, name: 'Extra' })).toContain('kept in');
});

it('retains old example-name bank entries and edited user graphs after examples leave the defaults', () => {
  const mine = { ...PRESETS.Init(), name: 'Mine', notes: 'saved by the user' };
  mem.set('matryoshka.bank', JSON.stringify([{ name: 'Init' }, { name: '<7PH' }, { name: 'Mine', patch: mine }]));
  expect(bankPatches()).toEqual([
    { name: 'Init', patch: PRESETS.Init() },
    { name: '<7PH', patch: PRESETS['<7PH']() },
    { name: 'Mine', patch: mine },
  ]);
});

it('retains archived name-only defaults beside selected defaults and saved graphs without rewriting the bank', () => {
  const mine = { ...relocatedPatches['Monolith D'](), notes: 'saved by the user' };
  mine.modules.find(module => module.type === 'output')!.params.level = 0.123;
  const stored = JSON.stringify([{ name: 'Hera 4' }, { name: 'Hera 3' }, { name: mine.name, patch: mine }, { name: 'Oracle V XL' }]);
  mem.set('matryoshka.bank', stored);
  // (a name-only Hera 3, the default of 1.14 and 1.15, follows its instrument to today's name)
  const expected = [
    { name: 'Hera 4', patch: relocatedPatches['Hera 4']() },
    { name: 'Hera 6', patch: FM1_PRESETS['Hera 6']() },
    { name: mine.name, patch: mine },
    { name: 'Oracle V XL', patch: relocatedPatches['Oracle V XL']() },
  ];
  expect(bankPatches()).toEqual(expected);
  expect(bankPatches(() => false)).toEqual(expected.filter(entry => entry.name !== 'Hera 6'));
  expect(expected[0].patch.name).toBe('Hera 4');
  expect(expected[0].patch.modules.filter(m => m.type === 'alloc').map(m => m.params.voices)).toContain(4);
  expect(mem.get('matryoshka.bank')).toBe(stored);
  bankPatches()[0].patch.name = 'Changed copy';
  expect(bankPatches()).toEqual(expected);
});

it('still drops unknown name-only entries and uses defaults for corrupt bank JSON', () => {
  mem.set('matryoshka.bank', JSON.stringify([{ name: 'Unknown historical patch' }, null, { name: 42 }, { name: 'Hera 4' }]));
  expect(bankPatches()).toEqual([{ name: 'Hera 4', patch: relocatedPatches['Hera 4']() }]);
  mem.set('matryoshka.bank', '{');
  expect(bankPatches().map(entry => entry.name)).toEqual(Object.keys(FM1_PRESETS));
});
