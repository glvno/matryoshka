// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// The sidebar's Save in the editor (D-1660): a factory patch as the editor opens it is the factory patch Save compares
// with, and Editor.savePresetsOver saves each engine over the preset named, one undo step.
import { beforeEach, describe, expect, it, vi } from 'vitest';
import { capturePreset, userPresets } from './device-presets';
import { Editor, type EditorEvents } from './editor';
import './factory-presets';
import { planSave, saveBase } from './patch-save';
import { FM1_PRESETS } from './presets';
import { presetEngines } from './snapshot-presets';
import { rowOrder } from './structure';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!(document as unknown as { fonts?: unknown }).fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
});

beforeEach(() => localStorage.clear());

function open(name: string): Editor {
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
  const ev: EditorEvents = {
    onStructure() {}, onParam() {}, onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {},
    onLayout() {}, onError() {}, onSaveAssembly() {},
  };
  return new Editor(document.getElementById('canvas')!, FM1_PRESETS[name](), ev);
}

describe('the sidebar Save in the editor (D-1660)', () => {
  it.each(Object.keys(FM1_PRESETS))('%s as opened: nothing to save', (name) => {
    const editor = open(name);
    const base = saveBase(editor.patch, '', [])!;
    expect(base.mine).toBe(false);
    expect(planSave(editor.patch, base.patch)).toMatchObject({ devices: [], playing: [], patch: '', tempo: null });
  });

  it('savePresetsOver saves the 909 Kit over its Init in one undo step, and Save then finds nothing', () => {
    const editor = open('909 Kit');
    const a = presetEngines(editor.patch)[0];
    const r = rowOrder(editor.patch, a)[0];
    const m = editor.patch.modules.find((x) => x.id === r.module)!;
    editor.setParam(r.module, r.param, m.params[r.param] + 0.01);
    const base = saveBase(editor.patch, '', [])!.patch;
    const plan = planSave(editor.patch, base);
    expect(plan.devices.map((d) => d.loaded)).toEqual(['Init']);
    const out = editor.savePresetsOver(plan.devices.map((d) => ({ id: d.id, name: d.loaded! })));
    expect(out!.saved.map((s) => [s.put.name, s.loaded, !!s.factory])).toEqual([['Init', 'Init', true]]);
    expect(userPresets().map((x) => x.values)).toEqual([capturePreset(editor.patch, presetEngines(editor.patch)[0], '').values]);
    expect(planSave(editor.patch, base)).toMatchObject({ devices: [], playing: [], patch: '' });
  });
});
