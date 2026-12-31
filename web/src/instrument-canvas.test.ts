// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
import { describe, expect, it, vi } from 'vitest';
import { Editor, type EditorEvents } from './editor';
import { Engine } from './engine';
import { instrumentDraft, instrumentSource, openInstrumentCanvas } from './instrument-canvas';
import { DEFS } from './modules';
import { addModule, connect, newPatch, type ModuleInst, type Patch } from './patch';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} disconnect(): void {} unobserve(): void {} };
  if (!document.fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
  proto.scrollIntoView ??= () => {};
  HTMLDialogElement.prototype.show ??= function () { this.open = true; };
  HTMLDialogElement.prototype.close ??= function () { this.open = false; };
});

function voice(): Patch {
  const p = instrumentDraft();
  const input = p.modules.find((m) => m.type === 'steps')!, output = p.modules.find((m) => m.type === 'output')!;
  const alloc = addModule(p, DEFS.alloc, 310, 20), osc = addModule(p, DEFS.osc, 600, 20), vca = addModule(p, DEFS.vca, 890, 20);
  alloc.params.voices = 1;
  const cable = (m: ModuleInst, port: string, to: ModuleInst, inlet: string) =>
    connect(p, DEFS, { module: m.id, port }, { module: to.id, port: inlet });
  cable(input, 'keys', alloc, 'keys');
  cable(alloc, 'pitch', osc, 'pitch');
  cable(alloc, 'gate', vca, 'cv');
  cable(osc, 'out', vca, 'in');
  cable(vca, 'out', output, 'l');
  return p;
}

function play(p: Patch): number {
  const engine = new Engine(44100);
  engine.load(p);
  engine.noteOn(60, 0.8);
  const l = new Float32Array(128), r = new Float32Array(128);
  let peak = 0;
  for (let i = 0; i < 10; i++) {
    engine.render(l, r);
    for (const sample of l) peak = Math.max(peak, Math.abs(sample));
  }
  return peak;
}

describe('Create instrument', () => {
  it('plays loose modules from the temporary keyboard and saves a playable sound card, not a recording', () => {
    const p = voice();
    expect(play(structuredClone(p))).toBeGreaterThan(0.001);
    const source = instrumentSource(p);
    expect(source.assemblies?.some((a) => a.inputs.some((e) => e.port === 'keys') && a.outputs.some((e) => e.port === 'out'))).toBe(true);
    expect(source.modules.find((m) => m.type === 'steps')?.notes).toBeUndefined();
    expect(play(source)).toBeGreaterThan(0.001);
  });

  it('does not save a silent or partly disconnected draft or edit the original through a fork', () => {
    const original = instrumentSource(voice());
    const before = structuredClone(original);
    const draft = instrumentDraft(original);
    addModule(draft, DEFS.filter, 20, 500);
    expect(() => instrumentSource(draft)).toThrow(/connect.*remove/i);
    draft.cables = draft.cables.filter((c) => c.from.port !== 'keys');
    expect(() => instrumentSource(draft)).toThrow(/Performance/);
    expect(original).toEqual(before);
  });

  it('keeps the patch and its undo steps separate while a kit is built, undone and saved', () => {
    document.body.innerHTML = '<div class="workspace"><div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="patch-preview"></svg></div></div></div></div>';
    const ev: EditorEvents = {
      onStructure: vi.fn(), onLayout: vi.fn(), onError: vi.fn(), onParam: vi.fn(), onAtt: vi.fn(),
      onRange: vi.fn(), onTransport: vi.fn(), onBypass: vi.fn(), onSaveAssembly: vi.fn(),
    };
    const host = new Editor(document.getElementById('canvas')!, newPatch(DEFS, 'Unsaved'), ev);
    host.add('lfo');
    const before = structuredClone(host.patch);
    const saved: Patch[] = [];
    openInstrumentCanvas(host, (p) => saved.push(p));
    const dialog = document.querySelector<HTMLDialogElement>('.instrument-canvas')!;
    const [modules, assemblies] = dialog.querySelectorAll('select');
    const click = (text: string) => [...dialog.querySelectorAll('button')].find((b) => b.textContent === text)!.click();
    expect([...modules.options].some((o) => ['fm1', 'steps', 'output'].includes(o.value))).toBe(false);
    assemblies.value = [...assemblies.options].find((o) => o.text.endsWith('· drum kit'))!.value;
    assemblies.dispatchEvent(new Event('change'));
    click('Undo');
    click('Save instrument');
    expect(saved).toEqual([]);
    expect(dialog.open).toBe(true);
    click('Redo');
    click('Save instrument');
    expect(dialog.open).toBe(false);
    expect(saved[0].modules.some((m) => m.type === 'drummap')).toBe(true);
    const kit = structuredClone(saved[0]);
    openInstrumentCanvas(host, () => { throw new Error('Name already taken'); }, saved[0]);
    const name = dialog.querySelector('input')!;
    name.value = 'Another kit';
    click('Save instrument');
    expect(dialog.open).toBe(true);
    expect(dialog.querySelector('[role=status]')?.textContent).toBe('Name already taken');
    expect(saved[0]).toEqual(kit);
    const discard = vi.spyOn(window, 'confirm').mockReturnValue(true);
    click('Cancel');
    discard.mockRestore();
    expect(host.patch).toEqual(before);
    host.undo();
    expect(host.patch.modules.some((m) => m.type === 'lfo')).toBe(false);
  });
});
