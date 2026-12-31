// SPDX-License-Identifier: GPL-3.0-only
// "Store to an FM-1 slot…" (#635): the slots with their names or EMPTY, the first empty one offered
import { describe, expect, it } from 'vitest';
import { SLOTS_MAX as SLOTS, type SlotInfo } from './protocol';
import { firstFree, orderWrites, slotNote, slotText } from './store-slot';

const bank = (used: Record<number, string>): SlotInfo[] =>
  Array.from({ length: SLOTS }, (_, slot) => ({ slot, used: slot in used, length: slot in used ? 100 : 0, name: used[slot] ?? '' }));

describe('Store to an FM-1 slot (#635)', () => {
  it('offers the first empty slot, not the one the FM-1 plays', () => {
    expect(firstFree(bank({ 0: 'ORACLE V', 1: '808 KIT', 3: 'HERA 6' }), 0)).toBe(2);
    expect(firstFree(bank({}), 5)).toBe(0);
  });

  it('with every slot used: the slot the FM-1 plays, else the first', () => {
    const full = bank(Object.fromEntries(Array.from({ length: SLOTS }, (_, i) => [i, `P${i}`])));
    expect(firstFree(full, 7)).toBe(7);
    expect(firstFree(full)).toBe(0);
    expect(firstFree(full, 99)).toBe(0);
  });

  it('offers a replacement rather than an empty number without enough space', () => {
    const b = bank({ 0: 'SAMPLE', 1: 'LARGE', 2: 'SMALL' }).slice(0, 5);
    b[0].sample = true;
    b[1].length = 4096;
    expect(slotText(b[1])).toContain('2 slots');
    expect(firstFree(b, 2, 3840)).toBe(3);
    expect(firstFree(b, 2, 3841)).toBe(2);
    expect(firstFree(b.slice(0, 4), 0)).toBe(1);
    const writes = [{ slot: 2, length: 3841 }, { slot: 1, length: 3840 }];
    orderWrites(b.slice(0, 4), writes);
    expect(writes.map((w) => w.slot)).toEqual([1, 2]);
    expect(() => orderWrites(b.slice(0, 4), [{ slot: 1, length: 4096 }])).toThrow(/Not enough room/);
    expect(() => orderWrites(b, [{ slot: 0, length: 10 }])).toThrow(/sample/);
  });

  it('never offers a protected fallback or plans a write or erase over one', () => {
    const slots = bank({ 0: 'BASS', 1: 'NIGHT', 2: 'PAD' }).slice(0, 4);
    slots[0].protected = 'instrument';
    slots[0].length = 3841;
    slots[1].protected = 'linked project';
    expect(firstFree(slots, 0)).toBe(2);
    expect(slotText(slots[0])).toBe('01  INSTRUMENT: BASS (2 slots)');
    expect(slotText(slots[1])).toBe('02  LINKED PROJECT: NIGHT');
    expect(slotNote(slots[1], 'PAD')).toContain('protected linked project');
    for (const slot of [0, 1]) for (const length of [0, 100])
      expect(() => orderWrites(slots, [{ slot, length }])).toThrow(/protected/);
  });

  it('lists each slot by its number and name, or EMPTY', () => {
    const b = bank({ 0: 'ORACLE V', 2: '' });
    expect(slotText(b[0])).toBe('01  ORACLE V');
    expect(slotText(b[1])).toBe('02  EMPTY');
    expect(slotText(b[2])).toBe('03  (no name)');
  });

  it('says what storing does: fills an empty slot, replaces a used one', () => {
    const b = bank({ 0: 'ORACLE V' });
    expect(slotNote(b[1], 'Verona 1')).toBe('Slot 02 is empty.');
    expect(slotNote(b[0], 'Verona 1')).toBe('Slot 01 holds "ORACLE V": storing replaces it with "Verona 1".');
  });
});
