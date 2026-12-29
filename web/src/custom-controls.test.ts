// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { controlsSummary, describeControls, parseControls, stockControls, validateControls } from './custom-controls';
import modern from './test-fixtures/modern.controls.json?raw';
import legacy from './test-fixtures/legacy.controls.json?raw';

describe('controls files', () => {
  it('encodes the physical ids and shortcut bits of both firmware images', () => {
    expect([...parseControls(modern)]).toEqual([1, 1, 7, 1, 5, 3, 4, 2, 8, 0, 6, 9, 10, 11, 12, 13, 4, 6, 2, 3, 0, 5, 1, 25]);
    expect([...parseControls(legacy)]).toEqual([1, 0, 1, 0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 11, 13, 1, 0, 5, 3, 4, 2, 6, 38]);
  });

  it('exports each pair once, in panel order, without exposing the internal classic name', () => {
    const text = describeControls(parseControls(legacy));
    expect(JSON.parse(text)).toEqual({ version: 1, base: 'legacy', buttons: [['OCT-', 'OCT+'], ['SEQ', 'PLAY']],
      knobs: [['SELECT', 'ALGO'], ['K1', 'K4']], shortcuts: ['menu-select-algo', 'seq-select-algo', 'double-halve'] });
    for (const file of [legacy, modern]) {
      const data = parseControls(file);
      const canonical = describeControls(data);
      expect(parseControls(canonical)).toEqual(data);
      expect(describeControls(parseControls(canonical))).toBe(canonical);
    }
  });

  it('treats omitted and empty arrays as identity, not a zero-filled map', () => {
    expect(parseControls('{"version":1,"base":"legacy"}')).toEqual(stockControls('classic'));
    expect([...parseControls('{"version":1,"base":"modern","buttons":[],"knobs":[],"shortcuts":[]}')])
      .toEqual([1, 1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 0, 1, 2, 3, 4, 5, 6, 0]);
  });

  it('reports the physical controls for page overrides and chords after global swaps', () => {
    const m = controlsSummary(parseControls(modern));
    expect(m).toContain('K3 → ALGO · PRESET → SELECT');
    expect(m).toContain('Hold HOME:\nGLO → redo · OCT+ → undo');
    const l = controlsSummary(parseControls(legacy));
    expect(l).toContain('ALGO → ALGO · SELECT → SELECT');
    expect(l).toContain('Hold PLAY:\nOCT+ → double pattern · OCT- → halve pattern');
  });

  it.each([
    [{ version: '1' }, /version/], [{ base: 'classic' }, /legacy/], [{ keys: [] }, /keys/],
    [{ buttons: null }, /array/], [{ buttons: [['FX']] }, /pair/], [{ buttons: [['FX', 'FX']] }, /different/],
    [{ buttons: [['OCT', 'FX']] }, /OCT/], [{ buttons: [['FX', 'ALGO']] }, /ALGO/],
    [{ knobs: [['SELECT', 'K1'], ['K1', 'K2']] }, /K1/], [{ knobs: [[1, 2]] }, /control/],
    [{ shortcuts: ['menu'] }, /menu/], [{ shortcuts: ['undo-redo', 'undo-redo'] }, /Repeated/],
    [{ shortcuts: ['double-halve'] }, /LEGACY/], [{ base: 'legacy', shortcuts: ['undo-redo'] }, /MODERN/],
  ] as const)('rejects malformed or unsupported edits: %j', (change, reason) => {
    expect(() => parseControls(JSON.stringify({ version: 1, base: 'modern', ...change }))).toThrow(reason);
  });

  it('rejects malformed JSON, non-objects and incomplete files', () => {
    for (const invalid of ['{', '[]', 'null', '{}', '{"version":1}']) expect(() => parseControls(invalid)).toThrow(Error);
  });

  it('rejects a different firmware image, malformed replies, reserved flags and non-pair permutations', () => {
    const stock = stockControls('modern');
    expect(() => validateControls(stock, 'classic')).toThrow(/MODERN.*LEGACY/);
    for (const [offset, values] of [[0, [0]], [1, [2]], [2, [1, 2, 0]], [2, [14]], [16, [1]], [16, [7]], [23, [32]], [23, [64]], [23, [128]]] as const) {
      const corrupt = stock.slice();
      corrupt.set(values, offset);
      expect(() => validateControls(corrupt, 'modern')).toThrow();
      expect(() => describeControls(corrupt)).toThrow();
    }
    expect(() => describeControls(stock.subarray(0, 23))).toThrow(/24/);
    expect(() => validateControls(new Uint8Array(25), 'modern')).toThrow(/24/);
  });
});
