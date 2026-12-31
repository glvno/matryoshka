// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// Import patch as track: the dialog says what the import does, writes only what was approved, and one undo takes it back.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { DeviceLink } from './device';
import { Editor, type EditorEvents } from './editor';
import { stockPart } from './groove-pair';
import { DEFS } from './modules';
import { addModule, connect, newPatch, type Patch } from './patch';
import { encodePatch, withPatchCapacity } from './patchbin';
import { payloadHash } from './pattern-store';
import { importTrack } from './track-import';
import { planImport, reviewImport, slotSource, type TrackSource } from './track-import-ui';

vi.mock('./track-import', () => ({ importTrack: vi.fn() }));

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!(document as unknown as { fonts?: unknown }).fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
  const dialog = HTMLDialogElement.prototype;
  dialog.showModal ??= function (this: HTMLDialogElement) { this.open = true; };
  dialog.close ??= function (this: HTMLDialogElement) { this.open = false; this.dispatchEvent(new Event('close')); };
});

/** the merge itself is track-import.test.ts's: here a Steps track arrives, with whatever `more` adds */
function merges(warnings: string[] = [], more: (p: Patch) => void = () => {}): void {
  vi.mocked(importTrack).mockImplementation((destination: Patch) => {
    const patch = structuredClone(destination), track = addModule(patch, DEFS.steps, 0, 0);
    track.name = 'NIGHT';
    track.notes = [{ at: 0, note: 40, len: 1, vel: 100 }];
    more(patch);
    return { patch, warnings };
  });
}

function rig(live = false) {
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
  const onStructure = vi.fn();
  const quiet = () => {};
  const events: EditorEvents = { onStructure, onParam: quiet, onAtt: quiet, onBypass: quiet, onRange: quiet, onTrack: quiet,
    onSilence: quiet, onPutAway: quiet, onLoad: quiet, onTransport: quiet, onLayout: quiet, onError: quiet, onSaveAssembly: quiet };
  const editor = new Editor(document.getElementById('canvas')!, stockPart('Silver Box', false)!, events);
  onStructure.mockClear();
  const say = vi.fn(), source: TrackSource = { name: 'Night bass', from: 'Your patches', patch: stockPart('Silver Box', false)! };
  const open = () => reviewImport({ editor, device: new DeviceLink(), live: () => live, show: quiet, say }, source);
  return { editor, onStructure, say, source, open };
}
const text = () => document.querySelector('dialog')?.textContent ?? '';
const button = (name: string) => [...document.querySelectorAll<HTMLButtonElement>('dialog button')].find(b => b.textContent === name);
const tracks = (p: Patch) => p.modules.filter(m => m.type === 'steps').map(m => m.name);

describe('Import patch as track', () => {
  beforeEach(() => merges());
  afterEach(() => { document.body.innerHTML = ''; });

  it('changes nothing until approved, then takes one undo step', () => {
    merges(['The Output effects of Night bass stay behind.']);
    const { editor, onStructure, say, source, open } = rig();
    const before = JSON.stringify(editor.patch), original = JSON.stringify(source.patch);
    open();
    expect(text()).toContain('Track NIGHT: 1 pattern with notes, 0 P-locks');
    expect(text()).toContain('The Output effects of Night bass stay behind.');
    expect(text()).toContain('Nothing is sent to the FM-1.');
    expect(JSON.stringify(editor.patch)).toBe(before);
    expect(onStructure).not.toHaveBeenCalled();
    button('Import track')!.click();
    expect(tracks(editor.patch)).toContain('NIGHT');
    expect(onStructure).toHaveBeenCalledTimes(1);
    expect(say).toHaveBeenCalledWith('Imported Night bass as NIGHT. Ctrl/Cmd+Z undoes it.');
    expect(document.querySelector('dialog')).toBeNull();
    editor.undo();
    expect(tracks(editor.patch)).not.toContain('NIGHT');
    expect(JSON.stringify(source.patch)).toBe(original);
  });

  it('says before the import that Live sync will send it', () => {
    rig(true).open();
    expect(text()).toContain('Import track also sends the changed patch to the FM-1.');
  });

  it('offers no import for a refused patch', () => {
    vi.mocked(importTrack).mockReturnValue({ refusal: 'This patch has no Steps track.' });
    rig().open();
    expect(text()).toContain('This patch has no Steps track.');
    expect(button('Import track')).toBeUndefined();
  });

  it.each(['every', 'spill'] as const)('counts only patterns too large for the store against patch bytes (%s)', store => {
    const device = new class extends DeviceLink {
      override get connected() { return true; }
      override get budgetStore() { return store; }
      override withCapacity<T>(read: () => T) { return withPatchCapacity(false, read); }
    }();
    const p = newPatch(DEFS);
    addModule(p, DEFS.steps, 0, 0);
    const source = { name: 'Bass', from: 'Your patches', patch: newPatch(DEFS) };
    const notes = Array.from({ length: 256 }, (_, i) => ({ at: i >> 4, len: 1, note: 40 + (i & 15), vel: 91 }));
    const preview = (count: number) => {
      merges([], q => {
        for (const m of q.modules) if (m.type === 'steps') m.patterns = [{ notes }, { notes: notes.slice(0, count) }];
      });
      return planImport(p, source, device);
    };
    // P02 must stay inside. P03 fits the store at 250 full-width words per track, but not at 256.
    expect(preview(250).patch).toBeDefined();
    const refused = preview(256);
    expect(refused.patch).toBeUndefined();
    expect(refused.sections.flat(2).join()).toContain('patch bytes');
  });

  it('offers no import over a hard limit and names what to turn down', () => {
    merges([], p => {
      const module = p.modules.find(m => m.type === 'output')!.id;
      for (let i = 0; i < 20; i++) connect(p, DEFS, { module: addModule(p, DEFS.reverb, 0, 0).id, port: 'out' }, { module, port: 'l' });
    });
    rig().open();
    expect(text()).toMatch(/Memory \d+ of \d+ KB/);
    expect(text()).toMatch(/Reverb: [^(]+\(in the patch you are importing\)\. Frees up to \d+ KB/);
    expect(text()).toMatch(/Delay: lower LENGTH \(.*Silver Box.*?\)/);
    expect(button('Import track')).toBeUndefined();
  });

  it('lists a delay that gets shorter to make room, and keeps its saved length', () => {
    merges([], p => {
      const module = p.modules.find(m => m.type === 'output')!.id;
      for (let i = 0; i < 14; i++) connect(p, DEFS, { module: addModule(p, DEFS.reverb, 0, 0).id, port: 'out' }, { module, port: 'l' });
    });
    const { editor, open } = rig();
    const lengths = (p: Patch) => p.modules.filter(m => m.type === 'delay').map(m => m.params.length);
    const saved = lengths(editor.patch);
    open();
    expect(text()).toMatch(/Delay.*Silver Box: the longest delay time becomes \d+ ms \(now \d+ ms\)/);
    button('Import track')!.click();
    expect(tracks(editor.patch)).toContain('NIGHT');
    expect(lengths(editor.patch)).toEqual(saved);
  });

  it('asks again when the result changed behind the dialog', () => {
    const { editor, onStructure, open } = rig();
    open();
    merges(['Two P-locks were dropped.']);
    button('Import track')!.click();
    expect(onStructure).not.toHaveBeenCalled();
    expect(text()).toContain('Two P-locks were dropped.');
    expect(text()).toContain('Read this again before importing.');
    button('Import track')!.click();
    expect(tracks(editor.patch)).toContain('NIGHT');
  });

  it('names the instrument and voices of a real merge, and installs it', async () => {
    const real = await vi.importActual<{ importTrack: typeof importTrack }>('./track-import');
    vi.mocked(importTrack).mockImplementation(real.importTrack);
    const { editor, source, open } = rig();
    source.patch = stockPart('Basic Poly', false)!;
    open();
    expect(text()).toMatch(/Instrument Basic Poly: \d+ voices/);
    button('Import track')!.click();
    expect(tracks(editor.patch)).toHaveLength(2);
    editor.undo();
    expect(tracks(editor.patch)).toHaveLength(1);
  });

  it('refuses an FM-1 slot whose stored pattern does not come over', async () => {
    const p = stockPart('Silver Box', false)!;
    p.modules.find(m => m.type === 'steps')!.patterns = [{ notes: [{ at: 2, len: 1, note: 67, vel: 100 }] }];
    const hash = payloadHash(p, 1);
    p.modules.find(m => m.type === 'fm1')!.seq = { links: { 1: { id: 9, hash } } };
    const bin = encodePatch(p, true, 0, 0, new Map([[9, hash]]));
    await expect(slotSource({ readSlotBin: async () => bin, getPattern: async () => null }, 2, 'SILVER BOX'))
      .rejects.toThrow('1 stored pattern could not be read');
  });

  it('refuses an FM-1 slot that does not come back as a patch', async () => {
    const getPattern = async () => null;
    const good = await slotSource({ readSlotBin: async () => encodePatch(stockPart('Silver Box', false)!, true), getPattern }, 2, 'SILVER BOX');
    expect(good.patch.modules.some(m => m.type === 'steps')).toBe(true);
    expect(good.from).toMatch(/^FM-1 slot 03/);
    await expect(slotSource({ readSlotBin: async () => null, getPattern }, 2, 'EMPTY')).rejects.toThrow('did not send a patch');
  });
});
