// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// Note Out's channel follows its send (D-1368): switching to CC while the channel is still 5 sets 16, where a Compressor at
// SIDE = MIDI listens, and back to note sets 5 again, in one undo step; a channel set to anything else stays. The FM-1's
// knobs do the same (firmware/test/panel_test.c, "SEND:").
import { describe, expect, it, vi } from 'vitest';
import { Editor, type EditorEvents } from './editor';
import { DEFS, noteOutChannel } from './modules';
import { addModule, newPatch } from './patch';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!document.fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
});

describe('noteOutChannel (D-1368)', () => {
  it('moves only a channel still at the other kind\'s own, and only when send changes', () => {
    expect(noteOutChannel(0, 1, 5)).toBe(16);
    expect(noteOutChannel(1, 0, 16)).toBe(5);
    expect(noteOutChannel(0, 1, 7)).toBeNull();
    expect(noteOutChannel(1, 0, 7)).toBeNull();
    expect(noteOutChannel(0, 1, 16)).toBeNull();
    expect(noteOutChannel(1, 1, 5)).toBeNull();
    expect(noteOutChannel(0, 0, 16)).toBeNull();
  });
});

describe('the editor\'s Note Out card (D-1368)', () => {
  function card(): { editor: Editor; n: number; sent: [string, number][]; params: () => Record<string, number> } {
    document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
    const p = newPatch(DEFS, 'SC OUT');
    const n = addModule(p, DEFS.nout, 20, 300).id;
    const sent: [string, number][] = [];
    const events: EditorEvents = {
      onStructure() {}, onParam(id, name, v) { if (id === n) sent.push([name, v]); }, onAtt() {}, onBypass() {}, onRange() {},
      onTrack() {}, onTransport() {}, onLayout() {}, onError() {}, onSaveAssembly() {},
    };
    const editor = new Editor(document.getElementById('canvas')!, p, events);
    return { editor, n, sent, params: () => editor.patch.modules.find((m) => m.id === n)!.params };
  }

  it('send to CC at channel 5 sets 16 and tells the engine, one undo step; back to note sets 5; channel 7 stays', () => {
    const { editor, n, sent, params } = card();
    editor.setParam(n, 'send', 1);
    editor.endGesture();
    expect([params().send, params().channel]).toEqual([1, 16]);
    expect(sent).toEqual([['send', 1], ['channel', 16]]);
    editor.undo();
    expect([params().send ?? 0, params().channel ?? 5]).toEqual([0, 5]);
    editor.setParam(n, 'send', 1);
    editor.endGesture();
    editor.setParam(n, 'send', 0);
    editor.endGesture();
    expect([params().send, params().channel]).toEqual([0, 5]);
    editor.setParam(n, 'channel', 7);
    editor.endGesture();
    editor.setParam(n, 'send', 1);
    expect([params().send, params().channel]).toEqual([1, 7]);
  });

  it('the card\'s send as row, stepped with the arrow keys, does the same and the channel row shows 16', () => {
    const { editor, n, sent, params } = card();
    const row = (name: string): HTMLElement => document.querySelector<HTMLElement>(`.module[data-id="${n}"] .param[data-param="${name}"]`)!;
    row('send').querySelector('.sel-track')!.dispatchEvent(new KeyboardEvent('keydown', { key: 'ArrowRight', bubbles: true }));
    expect([params().send, params().channel]).toEqual([1, 16]);
    expect(sent).toEqual([['send', 1], ['channel', 16]]);
    expect(row('channel').textContent).toContain('16');
    editor.endGesture();
    editor.undo();
    expect([params().send ?? 0, params().channel ?? 5]).toEqual([0, 5]);
  });
});
