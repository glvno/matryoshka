// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// The Output card cannot be deleted (#1699): a patch always keeps one, or it makes no sound. Every path that takes a card
// out goes through removeModule, which refuses the patch's last Output; the editor offers no Delete for it and its Delete
// key leaves it in place and says why. One test per path.
import { beforeEach, describe, expect, it, vi } from 'vitest';
import { deleteAssembly, makeAssembly } from './assembly';
import { copyItems, pasteClip } from './clipboard';
import { relocatedPatches } from './community-factory';
import { setFactoryPresets } from './device-presets';
import { Editor, OUTPUT_STAYS, type EditorEvents } from './editor';
import { DEFS } from './modules';
import { addModule, connect, newPatch, removable, removeModule, type Patch } from './patch';
import { updateInstrument } from './patch-update';
import { FM1_PRESETS } from './presets';

// (jsdom lacks these; selector.ts makes its ResizeObserver when it loads, so before the imports)
vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!(document as unknown as { fonts?: unknown }).fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
});

beforeEach(() => {
  localStorage.clear();
  setFactoryPresets([]);
});

const outputs = (p: Patch): number[] => p.modules.filter((m) => m.type === 'output').map((m) => m.id);

/** a new patch (Main and the Output) with an oscillator cabled into the Output */
function small(): { p: Patch; out: number; osc: number } {
  const p = newPatch(DEFS, 'small');
  const osc = addModule(p, DEFS.osc, 300, 20).id;
  const out = outputs(p)[0];
  connect(p, DEFS, { module: osc, port: 'out' }, { module: out, port: 'l' });
  return { p, out, osc };
}

type Inner = { select(ids: number[]): void; contextMenu(m: Patch['modules'][number], def: (typeof DEFS)[string], at: { x: number; y: number }): void };

function editorOn(p: Patch): Editor {
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
  const ev: EditorEvents = {
    onStructure() {}, onParam() {}, onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {},
    onLayout() {}, onError() {}, onSaveAssembly() {},
  };
  return new Editor(document.getElementById('canvas')!, structuredClone(p), ev);
}
const toast = (): string | undefined => document.querySelector('.toast')?.textContent ?? undefined;
/** the open card menu's items without their keys (an item's text ends in its key, as "DeleteDel") */
const menuItems = (): string[] => [...document.querySelectorAll('.ctx [role=menuitem]')].map((b) => (b.textContent ?? '').replace(/(Del|⌘D|B|dbl-click)$/, ''));

describe('removeModule (every path that deletes a card)', () => {
  it("refuses the patch's last Output and changes nothing", () => {
    const { p, out } = small();
    const before = JSON.stringify(p);
    expect(removable(p, out)).toBe(false);
    expect(removeModule(p, out)).toBe(false);
    expect(JSON.stringify(p)).toBe(before);
  });
  it('takes a second Output, then refuses the one left', () => {
    const { p, out } = small();
    const extra = addModule(p, DEFS.output, 900, 300).id;
    expect(removeModule(p, extra)).toBe(true);
    expect(outputs(p)).toEqual([out]);
    expect(removeModule(p, out)).toBe(false);
    expect(outputs(p)).toEqual([out]);
  });
  it('takes any other module', () => {
    const { p, osc } = small();
    expect(removable(p, osc)).toBe(true);
    expect(removeModule(p, osc)).toBe(true);
    expect(p.modules.some((m) => m.id === osc)).toBe(false);
  });
});

describe('the canvas', () => {
  it("the Output card's menu has no Delete and no Duplicate; another card's has both", () => {
    const { p, out, osc } = small();
    const editor = editorOn(p);
    const inner = editor as unknown as Inner;
    const card = (id: number) => editor.patch.modules.find((m) => m.id === id)!;
    inner.contextMenu(card(out), DEFS.output, { x: 0, y: 0 });
    expect(menuItems()).not.toContain('Delete');
    expect(menuItems()).not.toContain('Duplicate');
    document.querySelector('.ctx')?.remove();
    inner.contextMenu(card(osc), DEFS.osc, { x: 0, y: 0 });
    expect(menuItems()).toEqual(expect.arrayContaining(['Delete', 'Duplicate']));
  });
  it('the Delete key (and Delete selection, Cut) on the Output alone leaves it, says why, and makes no undo step', () => {
    const { p, out } = small();
    const editor = editorOn(p);
    const before = JSON.stringify(editor.patch);
    (editor as unknown as Inner).select([out]);
    expect(editor.removeSelected()).toBe(true);
    expect(JSON.stringify(editor.patch)).toBe(before);
    expect(toast()).toContain(OUTPUT_STAYS);
    expect(editor.undo()).toBeFalsy();
  });
  it('the Delete key on a selection with the Output takes the rest and keeps the Output', () => {
    const { p, out, osc } = small();
    const editor = editorOn(p);
    (editor as unknown as Inner).select([out, osc]);
    expect(editor.removeSelected()).toBe(true);
    expect(outputs(editor.patch)).toEqual([out]);
    expect(editor.patch.modules.some((m) => m.id === osc)).toBe(false);
    expect(toast()).toContain(OUTPUT_STAYS);
  });
  it('Duplicate (Cmd+D) makes no second Output', () => {
    const { p, out, osc } = small();
    const editor = editorOn(p);
    (editor as unknown as Inner).select([out, osc]);
    expect(editor.duplicateSelected()).toBe(true);
    expect(outputs(editor.patch)).toEqual([out]);
    expect(editor.patch.modules.filter((m) => m.type === 'osc')).toHaveLength(2);
  });
});

describe('paste, assemblies, Update instrument', () => {
  it('a clip never carries the Output, so a paste adds none and a cut takes none', () => {
    const { p, out, osc } = small();
    const clip = copyItems(p, [out, osc], [])!;
    pasteClip(p, DEFS, clip, 600, 600);
    expect(outputs(p)).toEqual([out]);
  });
  it('deleting an assembly keeps an Output that sits in it', () => {
    const { p, out, osc } = small();
    const a = makeAssembly(p, [osc], 'voice');
    a.modules.push(out); // (no editor path puts it there: EXCLUDED_TYPES; an old file could)
    deleteAssembly(p, a.id);
    expect(outputs(p)).toEqual([out]);
    expect(p.modules.some((m) => m.id === osc)).toBe(false);
  });
  it('deleting every card of every factory patch leaves its one Output', () => {
    for (const [name, make] of Object.entries(FM1_PRESETS)) {
      const p = make();
      const before = outputs(p);
      for (const a of [...(p.assemblies ?? [])]) deleteAssembly(p, a.id);
      for (const m of [...p.modules]) removeModule(p, m.id);
      expect(outputs(p), name).toEqual(before.slice(-1));
    }
  });
  it('Update instrument (the convert path) keeps the Output', () => {
    const p = relocatedPatches['Algo Four']();
    const before = outputs(p);
    const a = p.assemblies!.find((x) => x.name === 'Algo Four' && !x.drawer)!;
    expect(updateInstrument(p, a.id)).not.toBeNull();
    expect(outputs(p)).toEqual(before);
  });
});
