// SPDX-License-Identifier: GPL-3.0-only
import { chipOf } from './sandbox';
import { describe, expect, it } from 'vitest';
import { bufferAllocation } from './signal-buffers';
import { DEFS } from './modules';
import { addModule, connect } from './patch';
import { recoveredLines, tightDelays } from './test-buffer-budget';
import { reserveLength } from './elastic';
import { BUF_BYTES, deviceBudget, encodePatch, lineBudget, withPatchCapacity } from './patchbin';
import { CMD, parseInfo } from './protocol';

describe('signal-buffer allocation rule', () => {
  it('admits longer lines only with both compact ports and buffer sharing, without changing the binary', () => {
    const p = recoveredLines(900);
    const read = () => lineBudget(p, 1);
    const fixed = read(), binary = encodePatch(p, true);
    expect(fixed.fits).toBe(false);
    expect(() => encodePatch(p, false, 0, 1)).toThrow('over the FM-1 budget');
    withPatchCapacity(true, () => {
      const b = deviceBudget(p, 1);
      expect(b.fits).toBe(true);
      expect(b.lines.max).toBe(fixed.max);
      expect(b.playbackLines).toEqual(b.lines);
      expect(lineBudget(p).fits).toBe(false);
      expect(encodePatch(p, false, 0, 1)).toEqual(binary);
      expect(withPatchCapacity(true, read)).toEqual(fixed);
      expect(withPatchCapacity(false, read, true, true).copiesBytes).toBe(fixed.copiesBytes);
      expect(read()).toEqual(b.lines);
    }, true, true);
    expect(read()).toEqual(fixed);
  });
  it('borrows unused delay space to keep both cores, but honors a manual reservation', () => {
    const normal = deviceBudget(tightDelays(500), 1);
    const tight = deviceBudget(tightDelays(850), 1);
    const p = tightDelays(950);
    const auto = deviceBudget(p, 1);
    for (const m of p.modules) if (m.type === 'delay') m.params.length = reserveLength(950);
    const reserved = deviceBudget(p, 1);
    expect(normal.playbackLines.buffersBytes).toBeGreaterThan(tight.lines.arenaLeft + tight.lines.buffersBytes);
    expect(tight.playbackLines.buffersBytes).toBeLessThan(normal.playbackLines.buffersBytes);
    expect(tight.playbackLines.buffersBytes).toBeGreaterThan(tight.lines.buffersBytes);
    expect(tight.playbackLines.fits).toBe(true);
    expect(auto.playbackLines.reclaimed).toBe(1);
    expect(auto.playbackLines.buffersBytes).toBeGreaterThan(auto.lines.buffersBytes);
    expect(reserved.lines.reclaimed).toBe(0);
    expect(reserved.playbackLines.modules.find(m => m.type === 'reverb')?.parked).toBe(true);
    for (const m of reserved.playbackLines.modules.filter(m => m.type === 'delay'))
      expect(m).toMatchObject({ parked: false, effectiveMs: 950 });
    for (const m of p.modules) if (m.type === 'reverb') m.bypass = false;
    const split = deviceBudget(p, 1);
    expect(split.lines.fits).toBe(true);
    expect(split.playbackLines).toBe(split.lines);
  });
  it('keeps the original wave tables when the last two-core plan would leave only the sine', () => {
    const p = tightDelays(850);
    const wave = addModule(p, DEFS.wavetable, 0, 0);
    const output = p.modules.find(m => m.type === 'output')!;
    connect(p, DEFS, { module: wave.id, port: 'out' }, { module: output.id, port: 'l' });
    const budget = deviceBudget(p, 1);
    expect(budget.playbackLines.wtTablesBytes).toBeGreaterThan(0);
    expect(budget.playbackLines.reclaimed).toBe(1);
    for (const m of p.modules) if (m.type === 'delay') m.params.length = reserveLength(850);
    const reserved = deviceBudget(p, 1);
    expect(reserved.playbackLines.wtTablesBytes).toBeGreaterThan(0);
    expect(reserved.playbackLines).toBe(reserved.lines);
  });
  it('defaults missing and unknown INFO rules to conservative admission', () => {
    for (const rule of [undefined, 0, 2, 255]) {
      const payload = [1, 128, 255, 3, 255, 0, 0, 31, 53, 1, 13, 0, 0, ...(rule === undefined ? [] : [rule])];
      expect(bufferAllocation(parseInfo({ cmd: CMD.info, payload })?.bufferAllocation)).toBe(0);
    }
    expect(bufferAllocation(parseInfo({ cmd: CMD.info, payload: [1, 128, 255, 3, 255, 0, 0, 31, 53, 0, 0, 0, 0, 1] })?.bufferAllocation)).toBe(1);
  });
  it('charges actual physical buffers only under rule 1 while preserving logical caps, CPU, and encoded bytes', () => {
    const p = recoveredLines(), old = deviceBudget(p), shared = deviceBudget(p, 1);
    expect(old.over.map((x) => x.key)).toEqual(['memory']);
    expect(shared.fits).toBe(true);
    expect(chipOf(p, 1).fits).toBe(true);
    expect(chipOf(p).fits).toBe(false);
    expect(chipOf(p, 1).fits).toBe(true); // cache is keyed by capability too
    expect(shared.buffers).toBe(old.buffers);
    expect(shared.cpu).toEqual(old.cpu);
    expect(shared.items.filter((x) => x.key !== 'memory')).toEqual(old.items.filter((x) => x.key !== 'memory'));
    expect(old.lines.used - shared.lines.used).toBe((86 - 3) * BUF_BYTES);
    expect(lineBudget(p, 1)).toEqual(shared.lines);
    expect(() => encodePatch(p)).toThrow('over the FM-1 budget');
    expect(encodePatch(p, false, 0, 1)).toEqual(encodePatch(p, true));
  });
});
