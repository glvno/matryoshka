// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// No parameter value outside its declared range is ever heard or sent: a patch whose Output level was 13483 (another
// patch's filter cutoff in Hz, a PARAM_NOW applied by index to the wrong module) nearly blew a user's ears out. Loading
// clamps (validatePatch), the encoder clamps (the last line of defence before the FM-1), every edit clamps
// (Editor.setParam), an FM-1 value outside its row's range is dropped (main.ts fm1Event), the engine clamps.
import { describe, expect, it, vi } from 'vitest';
import { parseBinary } from './bin-parse';
import { Editor, type EditorEvents } from './editor';
import { Engine } from './engine';
import { DEFS } from './modules';
import { clampLine, clampPatch, loadClamps, newPatch, safeValue, topOf, validatePatch, type ParamDef, type Patch } from './patch';
import { encodePatch } from './patchbin';
import HERA from './test-fixtures/HERA_6-blast.json';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!(document as unknown as { fonts?: unknown }).fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
});

const hera = (): unknown => structuredClone(HERA);
const output = (p: Patch) => p.modules.find((m) => m.type === 'output')!;
const level = DEFS.output.params.find((q) => q.name === 'level')!;
/** the bounds safeValue holds a parameter to */
const bounds = (pd: ParamDef): [number, number] => pd.limits ?? [pd.min, topOf(pd)];

/** every parameter the binary carries, as a value, outside its range (allowing the Q16 rounding) */
function outOfRange(bin: Uint8Array): string[] {
  const b = parseBinary(bin);
  expect(b).not.toBeNull();
  const bad: string[] = [];
  for (const m of b!.modules) {
    const ps = DEFS[m.type]?.params ?? [];
    for (const side of [m.params, m.b ?? []]) side.forEach((raw, j) => {
      const pd = ps[j], v = raw / 65536;
      if (pd && (v < bounds(pd)[0] - 1 / 65536 || v > bounds(pd)[1] + 1 / 65536)) bad.push(`${m.type}.${pd.name}=${v}`);
    });
  }
  return bad;
}

describe('parameter clamp', () => {
  it('safeValue: within range as it is, past it to the end, non-finite to the default, the Output level past it to its default', () => {
    const cutoff = DEFS.filter.params.find((q) => q.name === 'cutoff')!;
    expect(safeValue(cutoff, cutoff.default)).toBe(cutoff.default);
    expect(safeValue(cutoff, topOf(cutoff) * 10)).toBe(topOf(cutoff));
    expect(safeValue(cutoff, -1e9)).toBe(cutoff.min);
    expect(safeValue(cutoff, NaN)).toBe(cutoff.default);
    expect(safeValue(cutoff, Infinity)).toBe(cutoff.default);
    expect(safeValue(level, 13483)).toBe(0.15);
    expect(safeValue(level, 0.5)).toBe(0.5);
    expect(safeValue(level, -3)).toBe(0);
  });

  it('HERA_6-blast loads with the Output level 0.15, says so, and its binary carries no value outside its range', () => {
    const p = validatePatch(hera(), DEFS);
    expect(output(p).params.level).toBe(0.15);
    for (const m of p.modules) for (const pd of DEFS[m.type].params) {
      const v = m.params[pd.name];
      expect(v >= bounds(pd)[0] && v <= bounds(pd)[1], `${m.type}.${pd.name}=${v}`).toBe(true);
    }
    const lines = loadClamps(p);
    expect(lines[0]).toBe('Output level was out of range (13483); set to 0.15');
    expect(clampLine(lines)).toMatch(/^Output level was out of range \(13483\); set to 0\.15/);
    expect(loadClamps(p)).toEqual([]);   // (said once)
    expect(outOfRange(encodePatch(p, true))).toEqual([]);
  });

  it('the encoder clamps a patch that never went through validatePatch', () => {
    const p = validatePatch(hera(), DEFS);
    output(p).params.level = 13483;
    const vca = p.modules.find((m) => m.type === 'vca');
    if (vca) vca.params.gain = 228;
    const bin = encodePatch(p, true);
    expect(outOfRange(bin)).toEqual([]);
    const ob = parseBinary(bin)!.modules.find((m) => m.type === 'output')!;
    expect(ob.params[0] / 65536).toBeCloseTo(0.15, 4);
  });

  it('clampPatch leaves an in-range patch alone', () => {
    const p = newPatch(DEFS);
    const before = JSON.stringify(p);
    expect(clampPatch(p, DEFS)).toEqual([]);
    expect(JSON.stringify(p)).toBe(before);
  });

  it('an FM-1 value of 13483 for the Output level (Editor.setParam, as main.ts fm1Event applies it) is clamped to 0.15', () => {
    document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
    const sent: [number, string, number][] = [];
    const ev: EditorEvents = {
      onStructure() {}, onParam: (id, name, v) => void sent.push([id, name, v]), onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {},
      onLayout() {}, onError() {}, onSaveAssembly() {},
    };
    const ed = new Editor(document.getElementById('canvas')!, validatePatch(hera(), DEFS), ev);
    const out = output(ed.patch);
    ed.setParam(out.id, 'level', 0.5);
    ed.setParam(out.id, 'level', 13483);
    expect(out.params.level).toBe(0.15);
    expect(sent.at(-1)).toEqual([out.id, 'level', 0.15]);
    ed.setParam(out.id, 'level', NaN);
    expect(out.params.level).toBe(0.15);
  });

  it('the engine clamps a value it is set to', () => {
    const p = validatePatch(hera(), DEFS);
    const out = output(p);
    const e = new Engine(48000);
    e.load(p);
    e.setParam(out.id, 'level', 13483);
    const node = (e as unknown as { nodes: Map<number, { params: Record<string, number> }> }).nodes.get(out.id)!;   // (no public read of a node's value)
    expect(node.params.level).toBe(0.15);
  });
});
