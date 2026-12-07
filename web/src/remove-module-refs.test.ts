// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// Removing a module drops every reference to it (#1663): MIDI learn bindings, P-locks (pattern 1's and patterns 2..'s),
// Main's Toggle targets and Page-list entries. New modules take the next free id, so anything left behind landed on the
// next module added: on Hera 6, a CC mapped to the drawer's Reverb moved a row of the rebuilt Delay. Undo brings the
// references back; opening a patch drops the ones naming a module (or card) that is not there.
import { beforeEach, describe, expect, it, vi } from 'vitest';
import { deleteAssembly, makeAssembly, type AssemblyInst } from './assembly';
import { setKind, setPages, setTarget } from './buttons';
import { applyPreset, capturePreset, presetsOf } from './device-presets';
import { Editor, type EditorEvents } from './editor';
import './factory-presets';
import { removeEffect } from './fx-drawer';
import { drawerScope } from './fx-preset';
import { drawerPresetInfo } from './fx-preset-format';
import { bindRow } from './midi-learn';
import { DEFS } from './modules';
import { addModule, emptyPatch, removeModule, validatePatch, type Patch } from './patch';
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

beforeEach(() => localStorage.clear());

const copy = <T>(x: T): T => JSON.parse(JSON.stringify(x)) as T;
const main = (p: Patch) => p.modules.find((m) => m.type === 'fm1')!;

/** Main, an LFO, a Steps track and an Output; the LFO named by a binding, P-locks in patterns 1 and 2, a Toggle and a
 *  Page list (with the track's page too) */
function referenced(): { p: Patch; lfo: number; steps: number } {
  const p = emptyPatch('refs');
  addModule(p, DEFS.fm1, 0, 0);
  const steps = addModule(p, DEFS.steps, 0, 300).id;
  addModule(p, DEFS.output, 900, 0);
  const lfo = addModule(p, DEFS.lfo, 300, 0).id;
  expect(bindRow(p, { src: 21, module: lfo, param: 'rate' })).toBe(true);
  expect(bindRow(p, { src: 22, module: steps, param: 'len' })).toBe(true);
  const track = p.modules.find((m) => m.id === steps)!;
  track.locks = [{ at: 0, module: lfo, param: 'rate', value: 1 }, { at: 1, module: steps, param: 'len', value: 8 }];
  track.patterns = [{ locks: [{ at: 2, module: lfo, param: 'rate', value: 2 }] }];
  setKind(p, 'fx', 'bypass');
  setTarget(p, 'fx', { module: lfo });
  setKind(p, 'lfo', 'page');
  setPages(p, 'lfo', [{ device: `m${lfo}`, page: 0 }, { device: `m${steps}`, page: 0 }]);
  return { p, lfo, steps };
}

/** what the patch says about module `id` anywhere outside the module list and the cables */
function namesOf(p: Patch, id: number): unknown[] {
  const track = p.modules.filter((m) => m.type === 'steps');
  const panel = main(p).panel;
  return [
    ...(p.midiLearn ?? []).filter((b) => b.module === id),
    ...track.flatMap((m) => [...(m.locks ?? []), ...(m.patterns ?? []).flatMap((x) => x?.locks ?? [])]).filter((l) => l.module === id),
    ...Object.values(panel?.targets ?? {}).filter((t) => 'module' in t && t.module === id),
    ...Object.values(panel?.pages ?? {}).flat().filter((x) => x.device === `m${id}`),
  ];
}

describe('removing a module drops what names it (#1663)', () => {
  it('delete then add on the canvas: the new module (same id) inherits no mapping, P-lock, Toggle or page', () => {
    const { p, lfo, steps } = referenced();
    expect(namesOf(p, lfo)).toHaveLength(5);
    removeModule(p, lfo);
    expect(namesOf(p, lfo)).toEqual([]);
    // (what names the track stays)
    expect(p.midiLearn).toEqual([{ src: 22, module: steps, param: 'len' }]);
    expect(p.modules.find((m) => m.id === steps)!.locks).toEqual([{ at: 1, module: steps, param: 'len', value: 8 }]);
    expect(p.modules.find((m) => m.id === steps)!.patterns).toEqual([{}]);
    expect(main(p).panel!.kinds!.fx).toBe('bypass');   // (the Toggle keeps its kind, without a target, as on open)
    expect(main(p).panel!.targets).toBeUndefined();
    expect(main(p).panel!.pages).toEqual({ lfo: [{ device: `m${steps}`, page: 0 }] });
    const again = addModule(p, DEFS.lfo, 300, 0);
    expect(again.id).toBe(lfo);
    expect(namesOf(p, again.id)).toEqual([]);
  });

  it('deleting a card drops the Toggle and the pages naming it, so a card made later with its id has none', () => {
    const { p, lfo } = referenced();
    const osc = addModule(p, DEFS.osc, 600, 0).id;
    const card = makeAssembly(p, [osc], 'voice');
    setTarget(p, 'fx', { asm: card.id });
    setPages(p, 'lfo', [{ device: `a${card.id}`, page: 0 }, { device: `m${lfo}`, page: 0 }]);
    deleteAssembly(p, card.id);
    expect(main(p).panel!.targets).toBeUndefined();
    expect(main(p).panel!.pages).toEqual({ lfo: [{ device: `m${lfo}`, page: 0 }] });
    const next = makeAssembly(p, [addModule(p, DEFS.osc, 600, 0).id], 'voice');
    expect(next.id).toBe(card.id);
    expect(main(p).panel!.targets).toBeUndefined();
  });

  it('Delete in the editor is one undo step, and Undo brings every reference back', () => {
    document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
    const { p, lfo } = referenced();
    const ev: EditorEvents = {
      onStructure() {}, onParam() {}, onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {},
      onLayout() {}, onError() {}, onSaveAssembly() {},
    };
    const editor = new Editor(document.getElementById('canvas')!, copy(p), ev);
    const before = copy(editor.patch);
    (editor as unknown as { select(ids: number[]): void }).select([lfo]);
    expect(editor.removeSelected()).toBe(true);
    expect(editor.patch.modules.some((m) => m.id === lfo)).toBe(false);
    expect(namesOf(editor.patch, lfo)).toEqual([]);
    editor.undo();
    expect(editor.patch.midiLearn).toEqual(before.midiLearn);
    expect(editor.patch.modules).toEqual(before.modules);
    expect(main(editor.patch).panel).toEqual(main(before).panel);
    expect(namesOf(editor.patch, lfo)).toHaveLength(5);
  });

  it('opening a patch drops what names a module or card that is not there', () => {
    const { p, lfo, steps } = referenced();
    const raw = copy(p) as Patch;
    raw.modules = raw.modules.filter((m) => m.id !== lfo);
    raw.cables = [];
    setPages(raw, 'lfo', [{ device: `m${lfo}`, page: 0 }, { device: 'a9', page: 0 }, { device: `m${steps}`, page: 0 }]);
    const q = validatePatch(raw, DEFS);
    expect(namesOf(q, lfo)).toEqual([]);
    expect(main(q).panel!.pages).toEqual({ lfo: [{ device: `m${steps}`, page: 0 }] });
    expect(q.modules.find((m) => m.id === steps)!.locks).toEqual([{ at: 1, module: steps, param: 'len', value: 8 }]);
  });
});

describe('Hera 6: a CC mapped to the drawer Reverb, a Drive-only preset, then Init (#1663 repro)', () => {
  const hera = (p: Patch): AssemblyInst => p.assemblies!.find((a) => a.label === 'Hera 6')!;
  const effects = (p: Patch): AssemblyInst[] => drawerScope(p, hera(p))!.effects;

  it('the mapping goes with the Reverb and does not come back on the rebuilt Delay', () => {
    const p = validatePatch(FM1_PRESETS['Hera 6'](), DEFS), a = hera(p);
    expect(effects(p).map((e) => e.label)).toEqual(['Drive', 'Delay', 'Reverb', 'Compressor']);
    const row = effects(p)[2].params[0];
    expect(bindRow(p, { src: 21, module: row.module, param: row.param })).toBe(true);
    // (a preset of Hera 6 whose drawer holds only its Drive)
    const only = structuredClone(p);
    for (const e of effects(only).slice(1)) removeEffect(only, e.id);
    expect(only.midiLearn).toBeUndefined();
    const driveOnly = capturePreset(only, hera(only), 'Drive only');
    expect(applyPreset(p, a, driveOnly, true)).toBe(true);
    expect(effects(p).map((e) => e.label)).toEqual(['Drive']);
    expect(p.modules.some((m) => m.id === row.module)).toBe(false);
    expect(p.midiLearn).toBeUndefined();
    const init = presetsOf(p, a).find((x) => x.factory && x.name === 'Init' && drawerPresetInfo(x))!;
    expect(applyPreset(p, a, init, true)).toBe(true);
    expect(effects(p).map((e) => e.label)).toEqual(['Drive', 'Delay', 'Reverb', 'Compressor']);
    // (the rebuilt Delay took the Reverb's old module ids)
    expect(effects(p)[1].modules).toContain(row.module);
    expect(p.midiLearn).toBeUndefined();
  });
});
