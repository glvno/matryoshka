// SPDX-License-Identifier: GPL-3.0-only
// The Wavetable's tables in the FM-1's memory (D-190, D-1475): the FM-1 builds them when a patch with a Wavetable loads,
// after everything else and the lines, into what the arena leaves; the editor's memory figure counts them, and a patch
// that leaves too little plays the sine on the FM-1 (still sent: it loads). host_test checks the engine agrees on every
// golden kit (the .par file's last two numbers).
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { DEFS } from './modules';
import { addModule, connect, emptyPatch, type Patch } from './patch';
import { ARENA, delayRoom, deviceBudget, lineBudget, setPatchCapacity } from './patchbin';
import { WT_TABLE_BYTES } from './wt-custom';

/** a Wavetable drone, through Delays of these lengths (ms) in a row */
function wavetablePatch(delays: number[] = []): Patch {
  const p = emptyPatch('Tables');
  const kb = addModule(p, DEFS.fm1, 0, 0);
  const w = addModule(p, DEFS.wavetable, 0, 0);
  const out = addModule(p, DEFS.output, 0, 0);
  connect(p, DEFS, { module: kb.id, port: 'pitch' }, { module: w.id, port: 'pitch' });
  let from = w.id;
  for (const ms of delays) {
    const d = addModule(p, DEFS.delay, 0, 0);
    d.params.length = ms;
    connect(p, DEFS, { module: from, port: 'out' }, { module: d.id, port: 'in' });
    from = d.id;
  }
  connect(p, DEFS, { module: from, port: 'out' }, { module: out.id, port: 'l' });
  return p;
}

describe('the Wavetable\'s tables in the FM-1\'s memory', () => {
  it('are the tables engine.c builds: WT_TOTAL int16 samples (wt_recipe.h)', () => {
    const total = Number(/#define WT_TOTAL (\d+)u/.exec(readFileSync(new URL('../../firmware/src/wt_recipe.h', import.meta.url), 'utf8'))?.[1]);
    expect(WT_TABLE_BYTES).toBe(2 * total);
    expect(WT_TABLE_BYTES).toBe(36080);
  });

  it('count in the memory figure of a patch with a Wavetable, and only there', () => {
    const p = wavetablePatch();
    const lb = lineBudget(p);
    expect(lb.wtTablesBytes).toBe(WT_TABLE_BYTES);
    expect(lb.wtSine).toBe(false);
    const q = wavetablePatch();
    q.modules.find((m) => m.type === 'wavetable')!.type = 'osc';
    const without = lineBudget(q);
    expect(without.wtTablesBytes).toBe(0);
    expect(without.wtSine).toBe(false);
    expect(lb.used - lb.wtTablesBytes).toBeGreaterThan(0);
  });

  it('go when the lines leave less than they need: the patch still fits, and plays the sine on the FM-1', ({ onTestFinished }) => {
    setPatchCapacity(true, true, false, true, true, undefined, false);   // (every line as saved: elastic.test.ts has the FM-1 that shortens them)
    onTestFinished(() => setPatchCapacity(true));
    // Delays of the longest length, then a last one grown a step at a time: the step where the tables go
    const step = DEFS.delay.params.find((x) => x.name === 'length')!.step ?? 10;
    const longest = DEFS.delay.params.find((x) => x.name === 'length')!.max;
    const lengths: number[] = [];
    let p = wavetablePatch();
    for (;;) {
      p = wavetablePatch([...lengths, 10]);
      if (lineBudget(p).wtSine || !lineBudget(p).fits) break;
      const q = wavetablePatch([...lengths, longest]);
      if (lineBudget(q).wtSine || !lineBudget(q).fits) break;
      lengths.push(longest);
    }
    const d = p.modules.filter((m) => m.type === 'delay').at(-1)!;
    let ms = d.params.length;
    expect(lineBudget(p).wtSine).toBe(false);
    while (d.params.length = ms + step, !lineBudget(p).wtSine) ms += step;
    d.params.length = ms;
    expect(lineBudget(p).wtTablesBytes).toBe(WT_TABLE_BYTES);
    expect(lineBudget(p).arenaLeft).toBeGreaterThanOrEqual(WT_TABLE_BYTES);
    d.params.length = ms + step;
    const b = deviceBudget(p);
    expect(b.lines.wtSine).toBe(true);
    expect(b.lines.wtTablesBytes).toBe(0);
    expect(b.lines.arenaLeft).toBeLessThan(WT_TABLE_BYTES);
    expect(b.fits).toBe(true);   // (the tables never refuse a patch: the FM-1 loads it and plays the sine)
    expect(b.over.filter((i) => i.key !== 'cpu')).toEqual([]);
    expect(b.lines.used).toBeLessThanOrEqual(b.lines.max);   // (the figure leaves the tables out once they are not built)
    expect(delayRoom(p, d.id)).toBeGreaterThan(ms);   // (the length row does not stop at the tables)
    expect(ARENA - b.lines.arenaLeft).toBeGreaterThan(0);
  });
});
