// SPDX-License-Identifier: GPL-3.0-only
// "Store to an FM-1 slot…" (#635): a dialog lists the FM-1's slots (as many as it says it has: 48 from 1.26, 60 or 64
// before, protocol.ts slotCount), each with the name of the patch it holds or EMPTY (read with SLOT_INFO, as Library >
// Patches reads the bank), and offers the first empty slot. A used slot is still replaced only after the caller asks (D-580).
import { PATCH_HALF } from './patch-limits';
import { patchSlot, slotLabel, slotSpace, usedSlots, type SlotInfo } from './protocol';

/** A second sector has no slot number of its own. Zero length here means an erase. */
export const slotCost = (length: number): number => length > PATCH_HALF ? 2 : length ? 1 : 0;

/** The FM-1 writes a replacement before erasing the old copy. It has one spare sector in addition to the
 *  free slots, so even replacing a large patch with another large one needs one free slot. */
export function roomFor(s: SlotInfo, free: number, length: number): boolean {
  return patchSlot(s) && slotCost(length) <= free + Number(s.used);
}

/** Free space before consuming it, e.g. when two patches are swapping slots in a full bank. Reject a plan
 *  that cannot fit before any erase or write. `slots` is the complete SLOT_INFO list in slot order. */
export function orderWrites<T extends { slot: number; length: number }>(slots: readonly SlotInfo[], writes: T[]): void {
  const delta = (w: T): number => slotCost(w.length) - slotSpace(slots[w.slot]);
  let free = slots.length - usedSlots(slots);
  // Keep trailing patches until the uploads finish when their space isn't needed. In particular, a failed
  // send of an ordinary one-slot bank must not erase the tail before writing the first patch.
  const eraseLast = writes.reduce((room, w) => w.length ? room - delta(w) : room, free) >= 0
    && (free > 0 || writes.every((w) => w.length <= PATCH_HALF) || writes.some((w) => w.length && delta(w) < 0));
  const priority = (w: T): number => !w.length && eraseLast ? 3 : delta(w);
  writes.sort((a, b) => priority(a) - priority(b));
  for (const w of writes) {
    const s = slots[w.slot];
    if (!patchSlot(s)) throw new Error(slotNote(s, ''));
    if (!roomFor(s, free, w.length)) {
      const need = slotCost(w.length) - Number(s.used) - free;
      throw new Error(`Not enough room to write slot ${slotLabel(s.slot)}. Free ${need} more slot${need === 1 ? '' : 's'} on the FM-1 first.`);
    }
    free -= delta(w);
  }
}

/** the slot offered first: the first empty one, else `fallback` (the slot the FM-1 plays), else the first */
export function firstFree(slots: readonly SlotInfo[], fallback?: number, length = 1): number {
  const free = slots.length - usedSlots(slots);
  const empty = slots.find((s) => !s.used && roomFor(s, free, length));
  if (empty) return empty.slot;
  const current = slots.find((s) => s.slot === fallback && roomFor(s, free, length));
  return current?.slot ?? slots.find((s) => roomFor(s, free, length))?.slot ?? slots[0]?.slot ?? 0;
}

/** a slot as the list shows it: `03  VERONA 1`, `04  EMPTY` */
export function slotText(s: SlotInfo): string {
  const prefix = s.sample ? 'SAMPLE: ' : s.protected ? `${s.protected.toUpperCase()}: ` : '';
  return `${slotLabel(s.slot)}  ${prefix}${s.used ? s.name || '(no name)' : 'EMPTY'}${slotSpace(s) === 2 ? ' (2 slots)' : ''}`;
}

/** the line under the list: what storing into slot `s` does */
export const slotNote = (s: SlotInfo | undefined, name: string): string =>
  !s ? '' : s.protected ? `Slot ${slotLabel(s.slot)} holds a protected ${s.protected} "${s.name}". Choose another slot.`
    : s.sample ? `Slot ${slotLabel(s.slot)} holds part of the stored sample "${s.name}": delete the sample in Library › Samples to free it.`
      : s.used ? `Slot ${slotLabel(s.slot)} holds "${s.name}": storing replaces it with "${name}".` : `Slot ${slotLabel(s.slot)} is empty.`;

/** ask which slot to store `name` into; the slot's index, or null on Cancel. `dlg` is index.html's #store-slot */
export function chooseSlot(dlg: HTMLDialogElement, slots: readonly SlotInfo[], name: string, fallback: number | undefined, length: number): Promise<number | null> {
  const sel = dlg.querySelector<HTMLSelectElement>('#store-slot-list')!;
  const note = dlg.querySelector<HTMLElement>('#store-slot-note')!;
  const go = dlg.querySelector<HTMLButtonElement>('#store-slot-go')!;
  const free = slots.length - usedSlots(slots);
  dlg.querySelector<HTMLElement>('#store-slot-text')!.textContent =
    `Store "${name}" in the FM-1’s bank. ${free} of ${slots.length} slots free.${length > PATCH_HALF ? ' This patch takes two slots under one number.' : ''}`;
  sel.replaceChildren(...slots.map((s) => Object.assign(document.createElement('option'), { value: String(s.slot), textContent: slotText(s) })));
  sel.size = Math.min(12, Math.max(4, slots.length));
  sel.value = String(firstFree(slots, fallback, length));
  const show = (): void => {
    const s = slots.find((x) => x.slot === Number(sel.value));
    go.disabled = !s || !roomFor(s, free, length);
    note.textContent = !go.disabled || (s && !patchSlot(s)) ? slotNote(s, name)
      : length > PATCH_HALF && !free ? 'Free at least one slot first. The FM-1 keeps the old patch until the new one is saved.'
        : 'Not enough room. Choose a patch to replace or free a slot first.';
    go.textContent = s?.used && patchSlot(s) ? 'Replace' : 'Store';
  };
  sel.onchange = show;
  sel.ondblclick = () => { if (!go.disabled) dlg.close('store'); };
  show();
  dlg.returnValue = '';
  return new Promise((done) => {
    dlg.addEventListener('close', () => done(dlg.returnValue === 'store' && !go.disabled ? Number(sel.value) : null), { once: true });
    dlg.showModal();
    sel.focus();
    sel.options[sel.selectedIndex]?.scrollIntoView({ block: 'nearest' });
  });
}
