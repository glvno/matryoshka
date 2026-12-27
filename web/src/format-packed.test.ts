// SPDX-License-Identifier: GPL-3.0-only
// Format 82's packed form (#1450, patchbin.ts PACKED, pack.ts): the same patch in fewer bytes, exact.
import { describe, expect, it } from 'vitest';
import { linksOf } from './bin-links';
import { parseBinary, type BinPatch } from './bin-parse';
import { DEFS } from './modules';
import { packBytes, PACK_FRAC, packRoom, packValue, unpackValue } from './pack';
import { addModule, connect, emptyPatch, type Patch } from './patch';
import { DEVICE, PATCH_HALF, deviceBudget, encodePatch, LABEL_RULES, layout, PACKED, PACKED_BIT, toQ16, withPatchCapacity } from './patchbin';
import { FM1_PRESETS } from './presets';

/** what a binary says, without its form */
const said = (b: Uint8Array): Omit<BinPatch, 'cableForm'> => {
  const p = parseBinary(b)!;
  expect(p).not.toBeNull();
  const { cableForm: _, ...rest } = p;
  const by = (c: BinPatch['cables'][number]): number => c.to;
  return { ...rest, version: 0, flags: 0, cables: [...p.cables].sort((x, y) => by(x) - by(y)) } as Omit<BinPatch, 'cableForm'>;
};
const constant = (p: Patch, value: number): number => {
  const m = addModule(p, DEFS.const, 0, 0);
  m.params.value = value;
  return m.id;
};
/** `n` Constants into one VCA, into the Output */
function many(n: number): Patch {
  const p = emptyPatch(), out = addModule(p, DEFS.output, 0, 0), mix = addModule(p, DEFS.vca, 0, 0);
  connect(p, DEFS, { module: mix.id, port: 'out' }, { module: out.id, port: 'l' });
  for (let i = 0; i < n; i++) connect(p, DEFS, { module: constant(p, i / 7), port: 'out' }, { module: mix.id, port: 'in' });
  return p;
}

describe('packed values', () => {
  it('come back exactly, in the bytes the code says', () => {
    const vals = [0, 1, -1, 65535, 65536, -65536, 110 * 65536, 111 * 65536, -48 * 65536, -49 * 65536, 127 * 65536 + 65535, 128 * 65536, -128 * 65536, -128 * 65536 - 1, 0x7fffffff, -0x80000000, ...PACK_FRAC];
    for (let i = 0, x = 1; i < 20_000; i++) vals.push((x = Math.imul(x, 1103515245) + 12345 | 0) >> (i % 24));
    for (const x of vals) for (const d of [0, 32768]) {
      const { code, bytes } = packValue(x, d);
      expect(unpackValue([9, ...bytes, 7], 1, code, d)).toBe(x);
      if (code) expect(packBytes(code, bytes[0])).toBe(bytes.length);
    }
  });
  it('never take more than a parameter\'s room', () => {
    for (const def of Object.values(DEFS)) for (const pd of def.params) {
      const hi = Math.max(pd.max, pd.top ?? pd.max), whole = pd.choices || (pd.step ?? 0) >= 1;
      for (let k = 0; k <= 40; k++) {
        const v = pd.min + (hi - pd.min) * k / 40;
        expect(packValue(toQ16(whole ? Math.round(v) : v), toQ16(pd.default)).bytes.length, `${def.type} ${pd.name} ${v}`).toBeLessThanOrEqual(Math.max(packRoom(pd), whole ? 0 : packRoom({ ...pd, choices: undefined, step: undefined })));
      }
    }
  });
});

describe('a packed binary (format 82)', () => {
  it('says what the plain one says, for every factory patch, at the size the budget counts', () => {
    for (const [name, make] of Object.entries(FM1_PRESETS)) {
      const p = make(), plain = encodePatch(p, true, LABEL_RULES), packed = encodePatch(p, true, PACKED), l = layout(p, undefined, PACKED);
      expect(packed[1], name).toBe(PACKED);
      expect(packed[3] & PACKED_BIT, name).toBeTruthy();
      expect(packed.length, name).toBe(l.size);
      expect(said(packed), name).toEqual(said(plain));
      expect(linksOf(packed), name).toEqual(linksOf(plain));
      expect(packed.length, name).toBeLessThan(plain.length * 0.9);
      expect(l.need, name).toBeLessThanOrEqual(l.packedBytes);
    }
  });
  it('holds more than 14 cables into one module, and a port past 14', () => {
    for (const n of [14, 15, 16, 40]) {
      const p = many(n), b = encodePatch(p, true, PACKED);
      expect(said(b)).toEqual(said(encodePatch(p, true, LABEL_RULES)));
      expect(b.length).toBe(layout(p, undefined, PACKED).size);
    }
    const p = emptyPatch(), main = addModule(p, DEFS.fm1, 0, 0), out = addModule(p, DEFS.output, 0, 0), far = DEFS.fm1.outputs.length - 1;
    expect(far).toBeGreaterThan(14);
    connect(p, DEFS, { module: main.id, port: DEFS.fm1.outputs[far].name }, { module: out.id, port: 'l' });
    expect(parseBinary(encodePatch(p, true, PACKED))!.cables[0].fromPort).toBe(far);
  });
  it('is the format of a patch with more copies than older firmware holds, plain while it fits', () => {
    const of = (n: number): Patch => {
      const p = FM1_PRESETS['Hera 6']();
      const out = p.modules.find((m) => m.type === 'output')!;
      for (let i = deviceBudget(p).instances; i < n; i++) connect(p, DEFS, { module: constant(p, 0), port: 'out' }, { module: out.id, port: 'l' });
      expect(deviceBudget(p).instances).toBe(n);
      return p;
    };
    expect(encodePatch(of(254), true)[1]).toBeLessThan(PACKED);
    const patch = of(255), b = encodePatch(patch, true);
    const over = () => deviceBudget(patch).over.map(i => i.key);
    expect(withPatchCapacity(false, over, false)).toContain('instances');
    expect(withPatchCapacity(false, over)).not.toContain('instances');
    expect(b[1]).toBe(PACKED);
    expect(b[3] & PACKED_BIT).toBe(0);
  });
  it('is written only when no older form fits', () => {
    for (const [name, make] of Object.entries(FM1_PRESETS)) {
      const l = layout(make());
      expect(l.packed, name).toBe(Math.min(l.base.bytes, l.counted, l.slim, l.labels, l.tabled) > PATCH_HALF);
    }
    const p = FM1_PRESETS['909 Kit'](), out = p.modules.find((m) => m.type === 'output')!;
    while (!layout(p).packed) connect(p, DEFS, { module: constant(p, 0.5), port: 'out' }, { module: out.id, port: 'l' });
    const l = layout(p);
    expect(l.tabled).toBeGreaterThan(PATCH_HALF);
    expect(l.need).toBeLessThanOrEqual(DEVICE.bytes);
    expect(encodePatch(p, true)[1]).toBe(PACKED);
  });
});
