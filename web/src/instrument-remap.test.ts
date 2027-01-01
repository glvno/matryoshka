// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
import { expect, it, vi } from 'vitest';
import { Editor, type EditorEvents } from './editor';
import { stockPart } from './groove-pair';
import { reviewParked } from './instrument-remap';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} disconnect(): void {} unobserve(): void {} };
  if (!document.fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
  HTMLDialogElement.prototype.showModal ??= function () { this.open = true; };
  HTMLDialogElement.prototype.close ??= function () { this.open = false; this.dispatchEvent(new Event('close')); };
});

function review() {
  const patch = stockPart('Basic Poly', false)!;
  const track = patch.modules.find(m => m.type === 'steps')!;
  track.notes = [{ at: 2, len: 1, note: 60, vel: 80 }];
  track.parkedMusic = {
    notes: [{ pattern: 0, role: 'SNARE', exact: 'kit', hit: { at: 2, len: 1, note: 38, vel: 97, micro: -2 } }],
    locks: [{ pattern: 0, role: '', exact: '', lock: { at: 3, param: 'cutoff', value: 800, motion: 9 } }],
  };
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="patch-preview"></svg></div></div></div>';
  const ev: EditorEvents = { onStructure: vi.fn(), onParam: vi.fn(), onAtt: vi.fn(), onBypass: vi.fn(), onRange: vi.fn(),
    onTransport: vi.fn(), onLayout: vi.fn(), onError: vi.fn(), onSaveAssembly: vi.fn() };
  const editor = new Editor(document.getElementById('canvas')!, patch, ev);
  const say = vi.fn();
  reviewParked(editor, track.id, vi.fn(), say);
  const dialog = document.querySelector('dialog')!;
  const [event, target] = dialog.querySelectorAll('select');
  const apply = dialog.querySelector<HTMLButtonElement>('button.primary')!;
  const choose = (value: string) => { target.value = value; target.dispatchEvent(new Event('change')); };
  const lane = () => editor.patch.modules.find(m => m.id === track.id)!;
  return { editor, dialog, event, target, apply, choose, lane, say };
}

it('refuses a colliding pitch, previews a free one and undoes only that remap', () => {
  const { editor, apply, choose, lane } = review();
  const before = structuredClone(lane());
  choose('60');
  expect(apply.disabled).toBe(true);
  choose('62');
  expect(lane()).toEqual(before);
  apply.click();
  expect(lane().notes).toContainEqual({ at: 2, len: 1, note: 62, vel: 97, micro: -2 });
  expect(lane().parkedMusic?.locks).toEqual(before.parkedMusic?.locks);
  editor.undo();
  expect(lane()).toEqual(before);
});

it('invalidates a note preview when selecting a lock, and never applies over a newer edit', () => {
  const { dialog, event, target, apply, choose, lane, say } = review();
  choose('62');
  event.selectedIndex = 1;
  event.dispatchEvent(new Event('change'));
  expect(apply.disabled).toBe(true);
  choose(target.options[1].value);
  expect(apply.disabled).toBe(false);
  lane().notes![0].vel = 110;
  apply.click();
  expect(dialog.open).toBe(false);
  expect(say).toHaveBeenCalledWith(expect.stringMatching(/patch changed/i));
  expect(lane().notes![0].vel).toBe(110);
  expect(lane().parkedMusic?.locks[0].lock.motion).toBe(9);
});
