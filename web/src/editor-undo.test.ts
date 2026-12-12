// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// One level of undo on the FM-1 (#333): SEQ held + GLO on the firmware UI (WebAssembly) takes back a clear and redoes it,
// and the editor, told as for any edit there, ends with the same notes as the FM-1 each time. A pattern the undo takes
// away again reaches the editor as PATTERN_OP 9.
import { readFileSync } from 'node:fs';
import { expect, it, vi } from 'vitest';
import { buildFm1Wasm } from '../scripts/fm1-wasm.mjs';
import { Editor, type EditorEvents } from './editor';
import { BUTTONS, Fm1Ui } from './fm1-ui';
import { FM1_PRESETS } from './presets';
import { encodePatch } from './patchbin';
import { deviceView } from './poly';
import { PATTERN_OP } from './protocol';
import './factory-presets';

vi.hoisted(() => {
  globalThis.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  HTMLElement.prototype.checkVisibility ??= () => true;
  HTMLElement.prototype.scrollTo ??= () => {};
});

it('SEQ held + GLO undoes a clear on the FM-1 and redoes it; the editor follows each', async () => {
  const bytes = new Uint8Array(readFileSync(buildFm1Wasm()));
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
  const ev: EditorEvents = { onStructure() {}, onParam() {}, onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {}, onLayout() {}, onError() {}, onSaveAssembly() {} };
  const patch = FM1_PRESETS['Meridian 8']();
  const editor = new Editor(document.getElementById('canvas')!, structuredClone(patch), ev);
  const idOf = (m: number): number => deviceView(editor.patch, true).patch.modules[m].id;
  const ui = await Fm1Ui.create(bytes, {
    track: (m, notes, pat) => { editor.trackFromDevice(idOf(m), notes, pat); editor.endGesture(); },
    patternOp: (op, from, to, hash) => { editor.patternOpFromDevice(op, from, to, hash); editor.endGesture(); },
  });
  expect(ui.load(encodePatch(patch), 'MERIDIAN 8')).toBe(0);
  let t = 1000;
  const tap = (id: number): void => { ui.tick(t += 50); ui.button(id, true); ui.tick(t += 50); ui.button(id, false); ui.tick(t += 50); };
  const held = (id: number, f: () => void): void => { ui.button(id, true); f(); ui.button(id, false); ui.tick(t += 50); };
  const track = () => editor.patch.modules.find((m) => m.type === 'steps')!;
  const notes = structuredClone(track().notes);
  expect(notes?.length).toBeGreaterThan(0);
  tap(BUTTONS.seq);
  held(BUTTONS.seq, () => { tap(BUTTONS.rec); tap(BUTTONS.rec); });
  expect(track().notes).toBeUndefined();
  held(BUTTONS.seq, () => tap(BUTTONS.glo));
  expect(track().notes).toEqual(notes);
  expect(ui.page).toBe(8);                      // (GLO opened no menu, SEQ's release left the SEQ page)
  held(BUTTONS.seq, () => tap(BUTTONS.glo));
  expect(track().notes).toBeUndefined();
  held(BUTTONS.seq, () => tap(BUTTONS.glo));
  expect(track().notes).toEqual(notes);
  expect(PATTERN_OP.drop).toBe(9);
}, 150_000);

it('PATTERN_OP 9 from the FM-1: the track has that pattern no more, one undo step', () => {
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
  const ev: EditorEvents = { onStructure() {}, onParam() {}, onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {}, onLayout() {}, onError() {}, onSaveAssembly() {} };
  const patch = FM1_PRESETS['Meridian 8']();
  const editor = new Editor(document.getElementById('canvas')!, structuredClone(patch), ev);
  const m = deviceView(editor.patch, true).patch.modules.findIndex((x) => x.type === 'steps');
  const id = deviceView(editor.patch, true).patch.modules[m].id;
  const track = () => editor.patch.modules.find((x) => x.id === id)!;
  editor.trackFromDevice(id, [{ at: 0, len: 1, note: 60, vel: 100 }], 2);
  editor.endGesture();
  expect(track().patterns?.[1]?.notes?.length).toBe(1);
  editor.patternOpFromDevice(PATTERN_OP.drop, 2, m, 0);
  editor.endGesture();
  expect(track().patterns?.[1] ?? null).toBeNull();
  editor.undo();
  expect(track().patterns?.[1]?.notes?.length).toBe(1);
});
