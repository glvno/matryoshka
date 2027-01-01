// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// Library > Patches (#218): the two columns against a stand-in FM-1
import { beforeEach, expect, it, vi } from 'vitest';
import { packSample } from './adpcm';
import { saveLocalSamples } from './sample-edit';
import { buildSamplesSection } from './sample-library';
import { FACTORY, loadLibrary, removeAssembly, renameAssembly, storeAssembly } from './assemblies';
import { bankPatches, buildPatchesSection } from './bank';
import type { DeviceLink } from './device';
import type { Patch } from './patch';
import { encodePatch } from './patchbin';
import { FM1_PRESETS, PRESETS } from './presets';
import { SLOTS_MAX as SLOTS, slotLabel, type SlotInfo } from './protocol';
import { addedTitles, loadCommunity } from './community';
import { savePatch } from './saved';
import { relocatedPatches } from './community-factory';

// jsdom's streams cannot inflate a share code: the community entries decode to a factory patch here (community.test.ts
// decodes the real ones)
vi.mock('./share', async (real) => ({ ...(await real<typeof import('./share')>()), decodeShare: async () => PRESETS.Init() }));

const names = Object.keys(FM1_PRESETS).slice(0, 2);
const empty = (n = SLOTS): SlotInfo[] => Array.from({ length: n }, (_, slot) => ({ slot, used: false, length: 0, name: '' }));

/** an FM-1 that keeps its slots in memory (`bankSlots`: 60 when its pattern store is on) */
function fakeDevice(connected: boolean, bankSlots = SLOTS): DeviceLink & { slots: SlotInfo[] } {
  const slots = empty(bankSlots);
  return {
    slots,
    bankSlots,
    bufferAllocation: connected ? 1 : 0,
    get connected() { return connected; },
    readBank: async () => slots.map((s) => ({ ...s })),
    readSlot: async (i: number) => ({ ...slots[i] }),
    uploadSlot: async (i: number, name: string, p: Patch) => {
      const bin = encodePatch(p, false, 0, 1);
      slots[i] = { slot: i, used: true, name: name.slice(0, 20), length: bin.length };
      return { bin, inline: [] };
    },
    eraseSlot: async (i: number) => void (slots[i] = { slot: i, used: false, length: 0, name: '' }),
  } as unknown as DeviceLink & { slots: SlotInfo[] };
}
const flush = (): Promise<void> => new Promise((r) => setTimeout(r, 0));
const cols = (root: HTMLElement): HTMLElement[] => [...root.querySelectorAll<HTMLElement>('.lib-col')];
const rows = (col: HTMLElement): string[] => [...col.querySelectorAll('.bank-row')].map((r) => r.querySelector('.grow')!.textContent!);
const button = (row: Element, text: string): HTMLButtonElement => [...row.querySelectorAll('button')].find((b) => b.textContent === text)!;

beforeEach(() => {
  localStorage.clear();
  localStorage.setItem('matryoshka.bank', JSON.stringify(names.map((name) => ({ name }))));
  document.body.replaceChildren();
});

it('without an FM-1 the FM-1 column is the offline copy: → adds to it, ← copies into Your patches, Delete is the host’s', () => {
  savePatch({ ...FM1_PRESETS[names[0]](), name: 'Mine' });
  const removed: string[] = [];
  const root = document.createElement('div');
  buildPatchesSection(root, fakeDevice(false), { remove: (n) => removed.push(n) });
  const [browser, fm1] = cols(root);
  expect(rows(fm1)).toEqual(names);
  const mine = browser.querySelector('.bank-row')!;
  button(mine, '→').click();
  expect(rows(fm1)).toEqual([...names, 'Mine']);
  button(mine, 'Delete').click();
  expect(removed).toEqual(['Mine']);
  button(fm1.querySelectorAll('.bank-row')[0], '←').click();
  expect(rows(browser)).toContain(names[0]);
  expect(button(fm1, 'Send bank to FM-1').disabled).toBe(true);
});

it('keeps archived name-only patches in a populated offline bank through library refresh and reordering', () => {
  const mine = { ...relocatedPatches['Monolith D'](), notes: 'customized saved default' };
  mine.modules.find(module => module.type === 'output')!.params.level = 0.123;
  const stored = JSON.stringify([{ name: 'Hera 4' }, { name: 'Hera 3' }, { name: 'Oracle V XL' }, { name: mine.name, patch: mine }]);
  localStorage.setItem('matryoshka.bank', stored);
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, fakeDevice(false), { remove: () => {} });
  const fm1 = cols(root)[1];
  expect(rows(fm1)).toEqual(['Hera 4', 'Hera 6', 'Oracle V XL', 'Monolith D']);
  pane.refresh();
  expect(rows(fm1)).toEqual(['Hera 4', 'Hera 6', 'Oracle V XL', 'Monolith D']);
  expect(localStorage.getItem('matryoshka.bank')).toBe(stored);
  button(fm1.querySelectorAll('.bank-row')[0], '▼').click();
  pane.refresh();
  expect(bankPatches()).toEqual([
    { name: 'Hera 6', patch: FM1_PRESETS['Hera 6']() },
    { name: 'Hera 4', patch: relocatedPatches['Hera 4']() },
    { name: 'Oracle V XL', patch: relocatedPatches['Oracle V XL']() },
    { name: mine.name, patch: mine },
  ]);
  expect(JSON.parse(localStorage.getItem('matryoshka.bank')!)).toEqual([
    { name: 'Hera 6' }, { name: 'Hera 4' }, { name: 'Oracle V XL' }, { name: mine.name, patch: mine },
  ]);
});

it('a patch over the FM-1 budget is marked SANDBOX and cannot go to the FM-1; the old over-budget list folds into Your patches', () => {
  const huge = FM1_PRESETS[names[0]]();
  huge.modules = [...huge.modules, ...Array.from({ length: 400 }, (_, i) => ({ ...huge.modules.find((m) => m.type === 'output')!, id: 1000 + i }))];
  localStorage.setItem('matryoshka.bank-over', JSON.stringify([{ name: 'Huge', patch: huge }]));
  const root = document.createElement('div');
  buildPatchesSection(root, fakeDevice(false), { remove: () => {} });
  const row = [...cols(root)[0].querySelectorAll('.bank-row')].find((r) => r.querySelector('.grow')!.textContent === 'Huge')!;
  expect(row.querySelector('.fit-chip.sandbox')).not.toBeNull();
  expect(button(row, '→').disabled).toBe(true);
  expect(localStorage.getItem('matryoshka.bank-over')).toBeNull();
});

it('with an FM-1 the column shows its slots: named when they hold the bank, else Unsaved bank with Save as bank…', async () => {
  const dev = fakeDevice(true);
  for (const [i, n] of names.entries()) await dev.uploadSlot(i, n.toUpperCase(), FM1_PRESETS[n]());
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove: () => {} });
  pane.enter();
  await flush();
  const fm1 = cols(root)[1];
  const inBank = fm1.querySelector('.lib-state')!.textContent;
  expect(rows(fm1)).toEqual(names.map((n) => n.toUpperCase()));
  expect(fm1.querySelector<HTMLButtonElement>('.lib-saveas')!.hidden).toBe(true);
  // a factory patch added on the FM-1 goes to its first empty slot, and the bank no longer matches
  const sel = cols(root)[0].querySelector<HTMLSelectElement>('.lib-factory')!;
  sel.value = Object.keys(FM1_PRESETS)[2];
  sel.dispatchEvent(new Event('change'));
  await flush();
  expect(dev.slots[2].used).toBe(true);
  expect(fm1.querySelector('.lib-state')!.textContent).not.toBe(inBank);
  // Save as bank… makes the offline copy what the FM-1 holds (after a confirm)
  vi.stubGlobal('confirm', () => true);
  fm1.querySelector<HTMLButtonElement>('.lib-saveas')!.click();
  await flush();   // (Save as bank… runs async since #1327: a slot without a copy is read from the FM-1)
  expect(JSON.parse(localStorage.getItem('matryoshka.bank')!)).toEqual(Object.keys(FM1_PRESETS).slice(0, 3).map((name) => ({ name })));
  expect(fm1.querySelector('.lib-state')!.textContent).toBe(inBank);
  vi.unstubAllGlobals();
});

it('Send bank to an FM-1 with fewer slots (its pattern store on, #901) warns and sends the entries that fit', async () => {
  const three = Object.keys(FM1_PRESETS).slice(0, 3);
  localStorage.setItem('matryoshka.bank', JSON.stringify(three.map((name) => ({ name }))));
  const dev = fakeDevice(true, 2);
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove: () => {} });
  pane.enter();
  await flush();
  const asked: string[] = [];
  vi.stubGlobal('confirm', (q: string) => (asked.push(q), true));
  button(cols(root)[1], 'Send bank to FM-1').click();
  for (let i = 0; i < 8; i++) await flush();
  expect(asked[0]).toContain('This FM-1 has 2 slots');
  expect(asked[0]).toContain(three[2]);
  expect(dev.slots.map((s) => s.name)).toEqual(three.slice(0, 2).map((n) => n.toUpperCase().slice(0, 20)));
  expect(dev.slots).toHaveLength(2);
  vi.unstubAllGlobals();
});

it('keeps protected records through Send bank and Erase all patches, including their extra sectors', async () => {
  const dev = fakeDevice(true, 4);
  dev.slots[0] = { slot: 0, name: 'BASS', used: true, length: 3900, protected: 'instrument' };
  dev.slots[2] = { slot: 2, name: 'NIGHT', used: true, length: 64, protected: 'linked project' };
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove() {} });
  pane.enter();
  await flush();
  const fm1 = cols(root)[1];
  expect(fm1.textContent).toContain('Protected instrument · 2 slots');
  expect(fm1.textContent).toContain('Protected linked project');
  expect(fm1.querySelector('.bank-row button')).toBeNull();
  expect(fm1.querySelector<HTMLButtonElement>('.lib-saveas')!.disabled).toBe(true);
  const confirm = vi.fn((_q: string) => true);
  vi.stubGlobal('confirm', confirm);
  try {
    button(fm1, 'Send bank to FM-1').click();
    await flush();
    expect(confirm.mock.calls[0][0]).toContain('Send the first 1?');
    expect(dev.slots.map(s => s.name)).toEqual(['BASS', names[0].toUpperCase(), 'NIGHT', '']);
    button(fm1, 'Erase all patches').click();
    await flush();
    expect(dev.slots.map(s => s.name)).toEqual(['BASS', '', 'NIGHT', '']);
    expect(fm1.textContent).not.toContain('bank is empty');
  } finally {
    vi.unstubAllGlobals();
  }
});

it('checks every sample destination again before sending even the first piece', async () => {
  const dev = fakeDevice(true, 5);
  Object.assign(dev, { info: { slots: 5 }, hasSamples: true, listSamples: async () => [], sendSample: vi.fn() });
  dev.slots[4] = { slot: 4, used: true, protected: 'instrument', name: 'BASS', length: 3900 };
  const pieces = packSample({ num: 1, name: 'KEY', root: 60, pcm: new Int16Array(9000), start: 0, loopStart: 0, loopEnd: 8000, release: 8000, loop: false, releaseOn: false });
  saveLocalSamples([{ num: 1, name: 'KEY', pieces }]);
  const canvas = vi.spyOn(HTMLCanvasElement.prototype, 'getContext').mockReturnValue(null);
  vi.stubGlobal('ResizeObserver', class { observe() {} });
  try {
    const root = document.createElement('div');
    buildSamplesSection(root, dev, { setSample() {} }).enter();
    await flush();
    button(root, 'Edit').click();
    const slots = root.querySelector<HTMLInputElement>('input[placeholder^="slots"]')!;
    expect(slots.value).toBe('3 4');
    dev.slots[3] = { slot: 3, used: true, protected: 'linked project', name: 'NIGHT', length: 90 };
    button(root, 'Send to FM-1').click();
    await flush();
    expect(root.querySelector('.lib-status')!.textContent).toContain('protected linked project');
    expect(dev.sendSample).not.toHaveBeenCalled();
    slots.value = '1 2';
    dev.slots[2] = { slot: 2, used: true, length: 10, name: 'PATCH' };
    button(root, 'Send to FM-1').click();
    await flush();
    expect(root.querySelector('.lib-status')!.textContent).toContain('Not enough room');
    expect(dev.sendSample).not.toHaveBeenCalled();
  } finally {
    canvas.mockRestore();
    vi.unstubAllGlobals();
  }
});

it('recognizes an existing example slot and copies it without treating it as a factory default', async () => {
  const name = 'Basic Poly', dev = fakeDevice(true);
  await dev.uploadSlot(0, name.toUpperCase(), PRESETS[name]());
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove: () => {} });
  pane.enter();
  await flush();
  const [browser, fm1] = cols(root);
  expect([...browser.querySelectorAll<HTMLOptionElement>('.lib-factory option')].some(option => option.value === name)).toBe(false);
  const copy = button(fm1.querySelector('.bank-row')!, '←');
  expect(copy.disabled).toBe(false);
  copy.click();
  expect(rows(browser)).toContain(name);
  vi.stubGlobal('confirm', () => true);
  fm1.querySelector<HTMLButtonElement>('.lib-saveas')!.click();
  await flush();
  expect(JSON.parse(localStorage.getItem('matryoshka.bank')!)[0]).toEqual({ name, patch: PRESETS[name]() });
  vi.unstubAllGlobals();
});

it('refreshing capability-dependent rows preserves an in-flight slot upload and its result', async () => {
  const dev = fakeDevice(true), write = dev.uploadSlot.bind(dev);
  savePatch({ ...PRESETS.Init(), name: 'In flight' });
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove: () => {} });
  dev.uploadSlot = async (...args) => {
    await Promise.resolve();
    pane.refresh();
    return write(...args);
  };
  pane.enter();
  await flush();
  button(cols(root)[0].querySelector('.bank-row')!, '→').click();
  await flush();
  await flush();
  expect(rows(cols(root)[1])).toEqual(['IN FLIGHT']);
});

it('your assemblies: a delete and a replace act at once, each with an undo; a rename never takes a used name', () => {
  const [a, b] = FACTORY;
  expect(storeAssembly({ ...a, name: 'One' }).result).toBe('saved');
  storeAssembly({ ...b, name: 'Two' });
  const { result, undo } = storeAssembly({ ...b, name: 'One' });
  expect(result).toBe('replaced');
  undo();
  expect(loadLibrary().find((d) => d.name === 'One')!.modules.length).toBe(a.modules.length);
  const back = removeAssembly('One')!;
  expect(loadLibrary().map((d) => d.name)).toEqual(['Two']);
  expect(back()).toBe(true);
  expect(loadLibrary().map((d) => d.name)).toEqual(['One', 'Two']);
  expect(renameAssembly('One', 'Two')).toBe(false);
  expect(renameAssembly('One', 'Three')).toBe(true);
  expect(loadLibrary().map((d) => d.name)).toEqual(['Three', 'Two']);
});

it('→ onto a name the offline copy holds replaces that entry at once, with Undo; a new name goes to the next slot', () => {
  // The offline bank checks without signal sharing. Use a patch that fits that budget.
  savePatch({ ...FM1_PRESETS[names[0]](), name: names[0], notes: 'mine' });
  const root = document.createElement('div');
  buildPatchesSection(root, fakeDevice(false), { remove: () => {} });
  const [browser, fm1] = cols(root);
  const factoryTag = (): boolean => !!fm1.querySelectorAll('.bank-row')[0].querySelector('.muted');
  expect(factoryTag()).toBe(true);
  button(browser.querySelector('.bank-row')!, '→').click();
  expect(rows(fm1)).toEqual(names);
  expect(factoryTag()).toBe(false);
  expect(JSON.parse(localStorage.getItem('matryoshka.bank')!)[0].patch.notes).toBe('mine');
  const toast = document.querySelector('.toast')!;
  button(toast, 'Undo').click();
  expect(factoryTag()).toBe(true);
  expect(JSON.parse(localStorage.getItem('matryoshka.bank')!)[0]).toEqual({ name: names[0] });
  // a new name goes to the next slot, and says so
  savePatch({ ...FM1_PRESETS[names[0]](), name: 'Other' });
  const other = [...browser.querySelectorAll('.bank-row')].find((r) => r.querySelector('.grow')!.textContent === 'Other')!;
  button(other, '→').click();
  expect(rows(fm1)).toEqual([...names, 'Other']);
});

it('with an FM-1, → onto a used slot of that name asks first, then writes that slot', async () => {
  const dev = fakeDevice(true);
  await dev.uploadSlot(0, 'MINE', FM1_PRESETS[names[0]]());
  const mine = { ...FM1_PRESETS[names[1]](), name: 'Mine' };
  savePatch(mine);
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove: () => {} });
  pane.enter();
  await flush();
  const confirm = vi.fn(() => true);
  vi.stubGlobal('confirm', confirm);
  button(cols(root)[0].querySelector('.bank-row')!, '→').click();
  await flush();
  await flush();
  expect(confirm).toHaveBeenCalledTimes(1);
  expect(dev.slots[0].length).toBe(encodePatch(mine, false, 0, 1).length);
  expect(dev.slots.filter((s) => s.used)).toHaveLength(1);
  vi.unstubAllGlobals();
});

it('slots show as 01..64: the first is 01, the last 64, and erasing the row shown as 01 erases slot 0', async () => {
  expect([slotLabel(0), slotLabel(SLOTS - 1)]).toEqual(['01', '64']);
  const dev = fakeDevice(true);
  await dev.uploadSlot(0, 'FIRST', FM1_PRESETS[names[0]]());
  await dev.uploadSlot(SLOTS - 1, 'LAST', FM1_PRESETS[names[1]]());
  const root = document.createElement('div');
  const pane = buildPatchesSection(root, dev, { remove: () => {} });
  pane.enter();
  await flush();
  const fm1 = cols(root)[1];
  const shown = [...fm1.querySelectorAll('.bank-row')].map((r) => [r.querySelector('.slot')!.textContent, r.querySelector('.grow')!.textContent]);
  expect(shown).toEqual([['01', 'FIRST'], ['64', 'LAST']]);
  const asked: string[] = [];
  vi.stubGlobal('confirm', (q: string) => (asked.push(q), true));
  button(fm1.querySelector('.bank-row')!, '×').click();
  await flush();
  await flush();
  expect(asked[0]).toContain('slot 01');
  expect(dev.slots[0].used).toBe(false);
  expect(dev.slots[SLOTS - 1].used).toBe(true);
  vi.unstubAllGlobals();
});

it('lists the community patches added to Your patches with their authors; Remove un-adds one, with Undo', async () => {
  const [c] = await loadCommunity();
  localStorage.setItem('matryoshka.community-added', JSON.stringify([c.entry.title]));
  const root = document.createElement('div');
  buildPatchesSection(root, fakeDevice(false), { remove: () => {} });
  const browser = cols(root)[0];
  const row = [...browser.querySelectorAll('.bank-row')].find((r) => r.querySelector('.grow')!.textContent === `${c.entry.title} · ${c.entry.author}`)!;
  expect(row).toBeDefined();
  button(row, 'Remove').click();
  expect(addedTitles()).toEqual([]);
  expect(rows(browser)).not.toContain(`${c.entry.title} · ${c.entry.author}`);
  // saved under its name, it is the user's own: listed once, as a saved patch
  localStorage.setItem('matryoshka.community-added', JSON.stringify([c.entry.title]));
  savePatch({ ...c.patch!, name: c.entry.title });
  expect(rows(cols(root)[0]).filter((r) => r.startsWith(c.entry.title))).toEqual([c.entry.title]);
});
