// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// Library rows (#1697): in every Library list with buttons on its rows, the buttons sit in `.bank-row-actions`, outside
// `.bank-row-info` (the only part of a row that scrolls sideways), so a very long name cannot push them out of reach.
import { beforeEach, expect, it, vi } from 'vitest';
import { FACTORY, buildAssembliesSection, storeAssembly } from './assemblies';
import { insertAssembly } from './assembly';
import { buildPatchesSection } from './bank';
import type { DeviceLink } from './device';
import { setFactoryPresets, storePreset } from './device-presets';
import { buildCommunitySection } from './library-community';
import { buildPalettesSection, type PalettesEvents } from './library-palettes';
import { buildPresetsSection } from './library-presets';
import { DEFS } from './modules';
import { newPatch, type Patch } from './patch';
import { buildPatternsSection } from './pattern-library';
import { FM1_PRESETS, PRESETS } from './presets';
import type { StoredPatternEntry } from './protocol';
import { buildSamplesSection } from './sample-library';
import { memoryBackend, PALETTE_SLOTS, SavedPaletteStore } from './saved-palettes';
import { savePatch } from './saved';

// (jsdom lacks these; selector.ts makes its ResizeObserver when it loads, so before the imports)
vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!(document as unknown as { fonts?: unknown }).fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
});
// (jsdom's streams cannot inflate a share code: the community entries decode to a factory patch here)
vi.mock('./share', async (real) => ({ ...(await real<typeof import('./share')>()), decodeShare: async () => PRESETS.Init() }));

const LONG = `A very long name ${'that goes on '.repeat(12)}and on`;
const flush = async (): Promise<void> => { for (let i = 0; i < 4; i++) await new Promise((r) => setTimeout(r, 0)); };

/** every `.bank-row` in `root` that has a button: its buttons all in its own `.bank-row-actions`, none in its
 *  `.bank-row-info`; returns how many rows it checked */
function pinned(root: HTMLElement): number {
  const rows = [...root.querySelectorAll<HTMLElement>('.bank-row')].filter((r) => r.querySelector('button'));
  for (const r of rows) {
    const info = r.querySelector(':scope > .bank-row-info');
    const actions = r.querySelector(':scope > .bank-row-actions');
    expect(info, r.textContent!).not.toBeNull();
    expect(actions, r.textContent!).not.toBeNull();
    expect(info!.querySelector('button:not(.lib-older)'), r.textContent!).toBeNull();
    for (const b of r.querySelectorAll('button:not(.lib-older)')) expect(b.closest('.bank-row-actions')).toBe(actions);
  }
  return rows.length;
}
const hasRow = (root: HTMLElement, text: string): boolean =>
  [...root.querySelectorAll('.bank-row-info')].some((i) => i.textContent!.includes(text));

beforeEach(() => {
  localStorage.clear();
  setFactoryPresets([]);
  document.body.replaceChildren();
});

it('Assemblies: Rename, Export and Delete stay outside the scrolling name', () => {
  storeAssembly({ ...FACTORY[0], name: LONG });
  const root = document.createElement('div');
  buildAssembliesSection(root, { status() {}, changed() {} });
  expect(hasRow(root, LONG)).toBe(true);
  expect(pinned(root)).toBe(1);
});

it('Patches: Your patches and the FM-1 column keep their buttons outside the scrolling name', () => {
  localStorage.setItem('matryoshka.bank', JSON.stringify([{ name: Object.keys(FM1_PRESETS)[0] }]));
  savePatch({ ...FM1_PRESETS[Object.keys(FM1_PRESETS)[0]](), name: LONG });
  const root = document.createElement('div');
  const device = { connected: false, bankSlots: 48 } as unknown as DeviceLink;
  buildPatchesSection(root, device, { remove() {} });
  expect(hasRow(root, LONG)).toBe(true);
  expect(pinned(root)).toBe(2);
});

it('Presets: the browser’s and the FM-1’s rows keep their buttons outside the scrolling name', async () => {
  const patch = newPatch(DEFS);
  const a = insertAssembly(patch, DEFS, FACTORY.find((d) => d.name === 'supersaw stack')!, 0, 0);
  const name = storePreset(patch, a, LONG);   // (a preset's name is cut to what the FM-1 keeps)
  const device = { connected: true, hasPresets: true, presetFits: () => true,
    listPresets: async () => [{ structure: 1, name: 'ON THE FM1' }] } as unknown as DeviceLink;
  const root = document.createElement('div');
  buildPresetsSection(root, device, { changed() {} }).enter();
  await flush();
  expect(hasRow(root, name)).toBe(true);
  expect(pinned(root)).toBe(2);
});

it('Palettes: Open, Send, Export and ✕ stay outside the scrolling name', async () => {
  const sound = (name: string) => { const p = newPatch(DEFS); p.name = name; return { name, patch: p, presets: [] }; };
  const store = new SavedPaletteStore(memoryBackend([{ id: 'a', name: LONG, made: 1, changed: 1,
    sounds: Array.from({ length: PALETTE_SLOTS }, (_, i) => (i < 3 ? sound(`${LONG} ${i}`) : null)) }]), (p) => p as Patch);
  await store.ready;
  const root = document.createElement('div');
  document.body.append(root);
  const ev: PalettesEvents = {
    store, linked: () => false, hear() {}, send() {}, saveFromFm1() {}, exportFile() {}, importFile() {}, deleted() {},
    dropSound() {}, renamed() {}, candidates: () => ({ patchName: '', rows: [] }), opened() {}, say() {},
    older: () => ({ note: null, stale: false, checking: false }), progress: () => null, update() {},
  };
  buildPalettesSection(root, ev).refresh();
  expect(hasRow(root, LONG)).toBe(true);
  expect(pinned(root)).toBe(1);
});

it('Patterns: Load, Rename, Delete and Download stay outside the scrolling name', async () => {
  const entry: StoredPatternEntry = { id: 1, name: LONG, len: 9, hash: 1, layout: 0, tracks: 1, readOnly: false, kept: false };
  const device = { connected: true, hasPatternStore: true, patternsStored: false, info: { store: { free: 9000, total: 12000 } },
    listPatterns: async () => [entry] } as unknown as DeviceLink;
  const root = document.createElement('div');
  const p = newPatch(DEFS);
  buildPatternsSection(root, device, { patch: () => p, pattern: () => 2, load: () => null, link() {} }).enter();
  await flush();
  expect(hasRow(root, LONG)).toBe(true);
  expect(pinned(root)).toBe(1);
});

it('Samples: Edit, From FM-1, Remove and Delete on FM-1 stay outside the scrolling name', () => {
  const root = document.createElement('div');
  const device = { connected: false, hasSamples: false } as unknown as DeviceLink;
  buildSamplesSection(root, device, { setSample() {} }).refresh();
  expect(pinned(root)).toBeGreaterThan(0);
});

it('Community: Add stays outside the scrolling title', async () => {
  const root = document.createElement('div');
  buildCommunitySection(root, { status() {} }).enter();
  await flush();
  expect(pinned(root)).toBeGreaterThan(0);
});
