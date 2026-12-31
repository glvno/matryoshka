// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
import { afterEach, describe, expect, it, vi } from 'vitest';
import { Editor, type EditorEvents } from './editor';
import { stockPart } from './groove-pair';
import { extractInstrument } from './instrument-extract';
import { planInstrumentSave } from './instrument-library';
import { reassignLinked } from './instrument-project';
import { reviewInstrumentLinks } from './instrument-relink';
import type { Patch } from './patch';
import { savePatch, savedPatches } from './saved';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe() {} unobserve() {} disconnect() {} };
  if (!document.fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
  proto.scrollIntoView ??= () => {};
  HTMLDialogElement.prototype.showModal ??= function () { this.open = true; };
  HTMLDialogElement.prototype.close ??= function () { this.open = false; this.dispatchEvent(new Event('close')); };
});

afterEach(() => {
  vi.restoreAllMocks();
  localStorage.clear();
  document.body.replaceChildren();
});

const lane = (p: Patch) => p.modules.find(m => m.type === 'steps')!;
const osc = (p: Patch) => p.modules.find(m => m.type === 'osc')!;
function button(name: string) {
  const b = [...document.querySelectorAll('button')].find(x => x.textContent === name);
  if (!b) throw new Error(`Missing ${name}: ${document.querySelector('dialog')?.textContent}`);
  return b;
}
function rig() {
  const p = stockPart('Mono Lead', false)!;
  p.name = 'Glass';
  lane(p).trackKey = 2;
  const extracted = extractInstrument(p, lane(p).id);
  if ('refusal' in extracted) throw new Error(extracted.refusal);
  const plan = planInstrumentSave({ format: 'matryoshka-instrument', version: 1, id: 'u:glass', revision: 1,
    name: 'Glass Bass', ...extracted, presets: [] }, [], reassignLinked);
  plan.commit();
  osc(p).params.coarse = -7;
  savePatch(p);
  const saved = savedPatches()[0];
  osc(p).params.coarse = 5;
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="patch-preview"></svg></div></div></div>';
  const ev: EditorEvents = { onStructure: vi.fn(), onLayout: vi.fn(), onError: vi.fn(), onParam: vi.fn(), onAtt: vi.fn(),
    onRange: vi.fn(), onBypass: vi.fn(), onSaveAssembly: vi.fn(), onTransport: vi.fn() };
  const editor = new Editor(document.getElementById('canvas')!, p, ev);
  const stopped = vi.fn(), say = vi.fn();
  reviewInstrumentLinks(editor, plan.instrument, stopped, say);
  const boxes = [...document.querySelectorAll<HTMLInputElement>('dialog input[type=checkbox]')];
  return { editor, boxes, saved, stopped, say };
}

describe('link matching tracks', () => {
  it('keeps different settings on the same named open and saved copies, then undoes both together', () => {
    const { editor, boxes, saved } = rig();
    expect(boxes.map(b => b.checked)).toEqual([false, false]);
    expect(button('Review changes').disabled).toBe(true);
    expect(document.querySelector('dialog')!.textContent).toContain('Track 3');
    boxes.forEach(b => b.click());
    button('Review changes').click();
    expect(document.querySelector('dialog')!.textContent).toContain('1 saved patch');
    expect(lane(editor.patch).instrumentLink).toBeUndefined();
    expect(savedPatches()).toEqual([saved]);
    button('Apply links').click();
    const linked = savedPatches()[0];
    for (const [patch, n] of [[editor.patch, 5], [linked.patch, -7]] as const) {
      expect(osc(patch).params.coarse).toBe(n);
      expect(lane(patch).instrumentLink).toMatchObject({ id: 'u:glass', revision: 1,
        edits: expect.arrayContaining([expect.objectContaining({ param: 'coarse', value: n })]) });
    }
    expect(lane(linked.patch).notes).toEqual(lane(saved.patch).notes);
    document.querySelector<HTMLButtonElement>('.toast button')!.click();
    expect(lane(editor.patch).instrumentLink).toBeUndefined();
    expect(savedPatches()).toEqual([saved]);
  });

  it('only edits the checked copy and will not overwrite a subsequent save during Undo', () => {
    const { editor, boxes, say } = rig();
    boxes[1].click();
    button('Review changes').click();
    button('Apply links').click();
    expect(lane(editor.patch).instrumentLink).toBeUndefined();
    const later = savedPatches()[0].patch;
    expect(lane(later).instrumentLink?.id).toBe('u:glass');
    osc(later).params.coarse = 9;
    savePatch(later);
    document.querySelector<HTMLButtonElement>('.toast button')!.click();
    expect(osc(savedPatches()[0].patch).params.coarse).toBe(9);
    expect(say).toHaveBeenLastCalledWith(expect.stringMatching(/later edits/));
  });

  it('refuses the entire batch on late changes or a transport restart', () => {
    const { editor, boxes, saved, stopped } = rig();
    boxes.forEach(b => b.click());
    button('Review changes').click();
    stopped.mockImplementationOnce(() => { throw new Error('Stop playback first.'); });
    button('Apply links').click();
    expect(document.querySelector('dialog [role=alert]')!.textContent).toContain('Stop playback');
    expect(savedPatches()).toEqual([saved]);
    osc(saved.patch).params.coarse = 8;
    savePatch(saved.patch);
    button('Apply links').click();
    expect(document.querySelector('dialog [role=alert]')!.textContent).toContain('changed');
    expect(lane(editor.patch).instrumentLink).toBeUndefined();
    expect(osc(savedPatches()[0].patch).params.coarse).toBe(8);
  });

  it('leaves the open copy alone if the browser refuses the saved copies', () => {
    const { editor, boxes, saved } = rig();
    boxes.forEach(b => b.click());
    button('Review changes').click();
    vi.spyOn(Storage.prototype, 'setItem').mockImplementationOnce(() => { throw new Error('No space'); });
    button('Apply links').click();
    expect(document.querySelector('dialog [role=alert]')!.textContent).toContain('Free some space');
    expect(lane(editor.patch).instrumentLink).toBeUndefined();
    expect(savedPatches()).toEqual([saved]);
  });

  it('restores saved entries if the editor cannot commit an open gesture', () => {
    const { editor, boxes, saved } = rig();
    boxes.forEach(b => b.click());
    button('Review changes').click();
    const finish = editor.beginStep();
    button('Apply links').click();
    finish();
    expect(savedPatches()).toEqual([saved]);
    expect(lane(editor.patch).instrumentLink).toBeUndefined();
    expect(document.querySelector('dialog [role=alert]')!.textContent).toContain('Finish');
  });
});
