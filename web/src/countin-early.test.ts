// SPDX-License-Identifier: GPL-3.0-only
// A note played just before a count-in's downbeat (#1918): the first step of the take takes it, as a live take's first
// step takes a note played just before it, if it came within half a step; earlier ones are not recorded.
import { describe, expect, it } from 'vitest';
import { Engine } from './engine';
import { DEFS, REC_QUANT_FULL, REC_QUANT_HALF, REC_QUANT_OFF } from './modules';
import { addModule, emptyPatch, type ModuleInst } from './patch';
import type { StepNote } from './track';

/** what Engine.takeRecorded hands out */
type Took = { id: number; loop: number; note: StepNote; timed?: boolean }[];

const SR = 48000; // 120 bpm: a 1/16 step every 6000 samples, half a step 3000; a key reaches the engine on a block of 128
const BLK = 128;

/** an 8-step track recording, its count-in asked for (REC's from a stop: bars; 0 play once's), and the block on which
 * the transport starts (the downbeat) */
function rig(quant: number, bars: number): { e: Engine; st: ModuleInst; down: number } {
  const p = emptyPatch('cin');
  const main = addModule(p, DEFS.fm1, 0, 0);
  main.params.tempo = 120;
  const st = addModule(p, DEFS.steps, 0, 0);
  st.params.len = 8;
  const probe = (): Engine => {
    const e = new Engine(SR);
    e.load(p);
    e.recQuantize = quant;
    e.setRec(st.id, true);
    if (bars) e.countStart(bars, 0);
    else e.playOnce();
    return e;
  };
  const e = probe(), l = new Float32Array(BLK), r = new Float32Array(BLK);
  let down = 0;
  for (; !e.transportRunning; down++) e.render(l, r);
  return { e: probe(), st, down: down - 1 };
}

/** a key arriving `before` blocks before the downbeat (0: on its block), let go `held` blocks later; REC off at `recOff`
 * blocks before the downbeat (0 never). What the take recorded */
function take(quant: number, bars: number, before: number, held: number, recOff = 0): Took {
  const { e, st, down } = rig(quant, bars), l = new Float32Array(BLK), r = new Float32Array(BLK);
  for (let b = 0; b < down + 2 * 6000 / BLK + 64; b++) {
    if (b === down - before) e.thru(st.id, 60, 100);
    if (b === down - before + held) e.thru(st.id, 60, 0);
    if (recOff && b === down - recOff) e.setRec(st.id, false);
    e.render(l, r);
  }
  return e.takeRecorded();
}

describe('a note just before a count-in ends (#1918)', () => {
  it('lands on step 1 when played 1, 10 or 25 ms before the downbeat, snapped at QUANTIZE 100 %', () => {
    for (const before of [0, 3, 9]) { // (48, 480 and 1200 samples before it: on its block, 3 and 9 blocks before)
      const got = take(REC_QUANT_FULL, 1, before, 4);
      expect(got.map((x) => [x.note.at, x.note.len, x.note.micro ?? 0, !!x.timed])).toEqual([[0, 1, 0, false]]);
    }
  });

  it('keeps its distance before step 1 as micro timing at QUANTIZE OFF, and half of it at 50 %', () => {
    expect(take(REC_QUANT_OFF, 1, 0, 4).map((x) => [x.note.at, x.note.micro ?? 0])).toEqual([[0, 0]]);
    expect(take(REC_QUANT_OFF, 1, 3, 4).map((x) => [x.note.at, x.note.micro])).toEqual([[0, -2]]); // (384 of 6000 samples)
    expect(take(REC_QUANT_OFF, 1, 9, 4).map((x) => [x.note.at, x.note.micro])).toEqual([[0, -5]]); // (1152)
    expect(take(REC_QUANT_HALF, 1, 9, 4).map((x) => [x.note.at, x.note.micro])).toEqual([[0, -2]]);
    expect(take(REC_QUANT_OFF, 1, 22, 4).map((x) => [x.note.at, x.note.micro])).toEqual([[0, -11]]); // (2816: under 3000)
  });

  it('is not recorded when played more than half a step before the downbeat, or on an earlier beat', () => {
    expect(take(REC_QUANT_OFF, 1, 24, 4)).toEqual([]); // (3072 samples: over half a step)
    expect(take(REC_QUANT_FULL, 1, 188, 4)).toEqual([]); // (about 500 ms: the bar's third beat)
  });

  it('lasts the steps it is held past the downbeat, and works with two bars counted in and with play once', () => {
    expect(take(REC_QUANT_FULL, 1, 3, 3 + 94).map((x) => [x.note.at, x.note.len])).toEqual([[0, 2]]); // (two steps on)
    expect(take(REC_QUANT_FULL, 2, 9, 4).map((x) => x.note.at)).toEqual([0]);
    expect(take(REC_QUANT_OFF, 0, 3, 4).map((x) => [x.note.at, x.note.micro])).toEqual([[0, -2]]);
  });

  it('is not recorded when REC goes off before the downbeat', () => {
    expect(take(REC_QUANT_FULL, 1, 3, 2, 1)).toEqual([]);
  });
});
