// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { makeAssembly, promote } from './assembly';
import { linksOf, missingSlotFeature } from './bin-links';
import { parseBinary } from './bin-parse';
import { DEFS } from './modules';
import { addModule, connect, emptyPatch, removeModule, validatePatch, type Patch } from './patch';
import { readFromFm1 } from './patch-reader';
import { deviceBudget, encodePatch, FLAG_CABLES3, layout, lineBudget, PACKED_BIT, withPatchCapacity } from './patchbin';
import { toggleTargets } from './buttons';
import { renumber } from './drawer-align';
import { encodePayload, payloadHash } from './pattern-store';

// Output first: the highest index is both a destination and the source of the only audible path.
function chain(n: number): Patch {
  const p = emptyPatch(), out = addModule(p, DEFS.output, 0, 0);
  let prev = addModule(p, DEFS.osc, 0, 0);
  for (let i = 2; i <= n; i++) {
    const next = i === n ? out : addModule(p, DEFS.scale, 0, 0);
    connect(p, DEFS, { module: prev.id, port: 'out' }, { module: next.id, port: i === n ? 'l' : 'in' });
    prev = next;
  }
  return p;
}

describe('format 84 module indices', () => {
  it.each([254, 255, 256, 257, 287, 295, 320])('keeps the whole %i-module signal path', n => {
    const p = chain(n), bytes = encodePatch(p, true), read = parseBinary(bytes)!;
    expect(bytes.length).toBe(layout(p).size);
    expect(bytes[2]).toBe(n < 255 ? n : n - 255);
    expect(read.modules).toHaveLength(n);
    expect(read.cables).toEqual(Array.from({ length: n - 1 }, (_, i) => ({ from: i || n - 1, fromPort: 0, to: i ? i + 1 : 0, toPort: 0 })));
    expect(lineBudget(p).tablesBytes).toBe(4 * Math.ceil((n + 1) * (n < 255 ? 1 : 2) / 4));
    if (n < 255) expect(bytes[1]).toBeLessThan(84);
    else {
      expect(bytes[1]).toBe(84);
      expect(bytes[3] & PACKED_BIT).toBeTruthy();
      expect(read.cableForm).toBe('grouped');
    }
  });

  it('keeps all eleven input codes, high cable positions, morph masks and pattern links aligned', () => {
    const p = chain(257), last = p.modules[256], sel = addModule(p, DEFS.select, 0, 0);
    const main = addModule(p, DEFS.fm1, 0, 0), steps = addModule(p, DEFS.steps, 0, 0);
    p.modules.unshift(...p.modules.splice(-2));
    steps.patterns = [{ notes: [{ at: 0, len: 1, note: 60, vel: 100 }] }];
    connect(p, DEFS, { module: steps.id, port: 'pitch' }, { module: p.modules[3].id, port: 'pitch' });
    last.paramsB = { ...last.params, gain: 0.5 };
    for (const input of DEFS.select.inputs) connect(p, DEFS, { module: last.id, port: 'out' }, { module: sel.id, port: input.name });
    p.cables.at(-1)!.gain = 0.25;
    p.cables.at(-1)!.offset = -0.125;
    connect(p, DEFS, { module: main.id, port: 'foot' }, { module: sel.id, port: 'in1' });
    connect(p, DEFS, { module: sel.id, port: 'out' }, { module: p.modules[2].id, port: 'r' });
    main.seq = { links: { 1: { id: 1234, hash: payloadHash(p, 1) } } };
    const bytes = encodePatch(p, true), read = parseBinary(bytes)!;
    const into = read.cables.filter(c => c.to === 259);
    expect(into.filter(c => c.from === 258).map(c => c.toPort)).toEqual([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10]);
    expect(into[10]).toMatchObject({ gain: 0.25, offset: -0.125 });
    expect(into[11]).toMatchObject({ from: 0, fromPort: 18, toPort: 1 });
    expect(read.modules[258].b?.[0]).toBe(32768);
    expect(linksOf(bytes)).toEqual([[1, 1234]]);
    steps.patterns[0]!.locks = [{ at: 0, module: last.id, param: 'gain', value: 1.5 }];
    expect(() => encodePayload(p, 1)).toThrow(/metadata/);
    for (const store of ['assume', 'every', 'spill'] as const)
      expect(deviceBudget(p, 1, store).over).toContainEqual(expect.objectContaining({ key: 'browser', label: expect.stringMatching(/metadata/) }));
    expect(() => encodePatch(p, true, 0, 0, 'every')).toThrow(/metadata/);
  });

  it('stores sparse members as little-endian indices and runs crossing 254 by their first index', () => {
    const p = chain(260);
    const pair = makeAssembly(p, [p.modules[2].id, p.modules[259].id], 'Pair');
    const run = makeAssembly(p, p.modules.slice(253, 258).map(m => m.id), 'Run');
    for (const a of [pair, run]) {
      a.x = -1000;
      promote(a, a.modules[0], 'gain');
    }
    const bytes = encodePatch(p, true), read = parseBinary(bytes)!;
    expect(read.extras.map(e => e.members)).toContainEqual([2, 259]);
    expect(read.extras.map(e => e.members)).toContainEqual([253, 254, 255, 256, 257]);
    const start = bytes.findIndex((x, i) => x === 128 && bytes[i + 1] === 2 && bytes[i + 2] === 2);
    expect([...bytes.slice(start, start + 7)]).toEqual([128, 2, 2, 2, 0, 3, 1]);
    bytes[start + 5] = 4;
    expect(parseBinary(bytes)).toBeNull();
  });

  it('requires an explicit module limit and restores it after encoding for another peer', () => {
    const p = chain(320);
    withPatchCapacity(true, () => {
      expect(() => withPatchCapacity(true, () => encodePatch(p), true, true, true, true, 319)).toThrow(/320 of 319/);
      expect(() => withPatchCapacity(true, () => encodePatch(p))).toThrow(/320 of 254/);
      const bin = encodePatch(p);
      expect(parseBinary(bin)!.modules).toHaveLength(320);
      expect(bin[1]).toBe(84);
    }, true, true, true, true, 320);
    expect(() => encodePatch(p)).toThrow(/320 of 254/);
  });

  it('counts stereo copies against the negotiated ceiling even below 255 modules', () => {
    const p = emptyPatch(), out = addModule(p, DEFS.output, 0, 0);
    for (let i = 0; i < 215; i++) {
      const m = addModule(p, DEFS.vca, 0, 0);
      m.stereo = true;
      connect(p, DEFS, { module: m.id, port: 'out' }, { module: out.id, port: 'l' });
    }
    const copies = () => deviceBudget(p, 1).over.find(i => i.key === 'instances');
    expect(copies()).toMatchObject({ used: 431, max: 383 });
    withPatchCapacity(true, () => {
      expect(copies()).toBeUndefined();
      const m = addModule(p, DEFS.const, 0, 0);
      connect(p, DEFS, { module: m.id, port: 'out' }, { module: out.id, port: 'l' });
      expect(copies()).toMatchObject({ used: 432, max: 431 });
    }, true, true, true, true, 320);
  });

  it('keeps a firmware Toggle spanning several independent modules through read, save, remap and deletion', () => {
    const p = chain(256), main = addModule(p, DEFS.fm1, 0, 0);
    p.modules.unshift(p.modules.pop()!);
    main.panel = { kinds: { arp: 'bypass' }, targets: { arp: { module: 3, also: [17, 253] } } };
    const bin = encodePatch(p, true);
    const read = readFromFm1(bin, { name: 'Toggle' })!;
    const saved = validatePatch(JSON.parse(JSON.stringify(read.patch)), DEFS);
    expect(parseBinary(encodePatch(saved, true))!.buttons!.toggles.get('arp')).toEqual([3, 17, 253]);
    renumber(saved, new Map([[18, 800], [254, 801]]), new Map());
    expect(toggleTargets(saved, 'arp')).toEqual([4, 800, 801]);
    removeModule(saved, 4);
    removeModule(saved, 801);
    expect(toggleTargets(saved, 'arp')).toEqual([800]);
  });

  it.each(['steps', 'drummap', 'dx7', 'nout'])('refuses a high %s even without a device page', type => {
    const p = chain(254), m = addModule(p, DEFS[type], 0, 0);
    if (type === 'nout') connect(p, DEFS, { module: p.modules[1].id, port: 'out' }, { module: m.id, port: 'gate' });
    else connect(p, DEFS, { module: m.id, port: DEFS[type].outputs[0].name }, { module: p.modules[0].id, port: 'r' });
    expect(() => encodePatch(p, true)).toThrow(/metadata/);
  });

  it('requires a stored byte seed when moving an oscillator above the byte boundary', () => {
    const p = chain(255), osc = p.modules[1];
    p.modules.push(...p.modules.splice(1, 1));
    expect(() => encodePatch(p, true)).toThrow(/metadata/);
    osc.seedIndex = 1;
    const bin = encodePatch(p, true);
    expect(parseBinary(bin)!.modules[254]).toMatchObject({ type: 'osc', seedIndex: 1 });
    osc.seedIndex = 254;
    expect(() => encodePatch(p, true)).toThrow(/metadata/);
  });

  it('refuses high metadata and oversize graphs even for host tools', () => {
    const p = chain(257), last = p.modules[256];
    expect(() => encodePatch(p)).toThrow(/modules/);
    expect(missingSlotFeature(encodePatch(p, true), null)).toMatch(/254/);
    last.map = { p1: ['gain'], p2: [] };
    last.range = { p1: { gain: [0, 0.5] } };
    expect(() => encodePatch(p, true)).toThrow(/metadata/);
    expect(() => encodePatch(chain(321), true)).toThrow(/limits/);
  });

  it('rejects malformed headers, truncation and a high source beyond the module count', () => {
    const bytes = encodePatch(chain(257), true);
    for (const [at, value] of [[2, 66], [3, 0], [7, bytes[7] & ~(FLAG_CABLES3 >> 8)]]) {
      const bad = bytes.slice();
      bad[at] = value;
      expect(parseBinary(bad)).toBeNull();
    }
    expect(parseBinary(bytes.subarray(0, -1))).toBeNull();
    // First grouped cable: module 256 into Output L, followed by module 1 into Scale 2.
    const start = bytes.findIndex((x, i) => x === 0 && bytes[i + 1] === 11 && bytes[i + 2] === 1 && bytes[i + 3] === 0);
    expect(start).toBeGreaterThan(0);
    bytes[start] = 1;
    expect(parseBinary(bytes)).toBeNull();
  });
});
