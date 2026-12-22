// SPDX-License-Identifier: GPL-3.0-only
// The FM-1 tab's MODERN copy runs the real panel as WebAssembly (#552). While following another FM-1,
// neither edits made on a press nor those made later on the copy's own clock may reach the editor.
import { readFileSync } from 'node:fs';
import { beforeAll, describe, expect, it } from 'vitest';
import { buildFm1Wasm } from '../scripts/fm1-wasm.mjs';
import { COPY_EDITS, gateCopyEdits } from './copy-edits';
import { BUTTONS, ENCODERS, Fm1Ui, type Fm1Events } from './fm1-ui';
import { encodePatch } from './patchbin';
import { FM1_PRESETS } from './presets';

let bytes: Uint8Array<ArrayBuffer>;
beforeAll(() => {
  bytes = new Uint8Array(readFileSync(buildFm1Wasm()));
}, 120_000);

/** steps 1, 5 and 9 of the drum grid: white keys F3, C4, G4 (key n = F3 + n semitones) */
const HITS = [0, 7, 14];

interface Copy {
  ui: Fm1Ui;
  /** the copy's clock run on by ms */
  at(ms: number): void;
  tap(b: number): void;
  /** the copy's edits, and those that got past the gate */
  emitted: string[];
  passed: string[];
  /** how many times the copy was to be put back to the editor's patch */
  dropped(): number;
}

/** a MODERN copy on the 808 Kit's STEPS (G1: SEQ jumps to STEPS) with three hits: what it emitted,
 *  and what got past the gate */
async function copy(follows: boolean): Promise<Copy> {
  const emitted: string[] = [];
  const passed: string[] = [];
  const record = (to: string[]): Fm1Events => Object.fromEntries(COPY_EDITS.map((k) => [k, () => { to.push(k); }]));
  const gated = gateCopyEdits(record(passed), () => following, () => { dropped++; });
  const outer: Fm1Events = Object.fromEntries(COPY_EDITS.map((k) => [k, (...a: never[]) => { emitted.push(k); (gated[k] as (...x: never[]) => void)(...a); }]));
  let following = false;   // (the hits go in first, as the patch had them)
  let dropped = 0;
  const ui = await Fm1Ui.create(bytes, outer);
  ui.setLayout('modern');
  expect(ui.load(encodePatch(FM1_PRESETS['808 Kit']()), '808 KIT')).toBe(0);
  let t = 1000;
  const at = (ms: number): void => { t += ms; ui.tick(t); };
  at(0);
  const tap = (b: number): void => { ui.button(b, true); at(100); ui.button(b, false); at(100); };
  tap(BUTTONS.seq);
  for (const k of HITS) { ui.keys(1 << k); at(50); ui.keys(0); at(50); }
  expect(passed.filter((k) => k === 'track').length, 'the hits put on the copy').toBeGreaterThanOrEqual(HITS.length);
  following = follows;
  emitted.length = passed.length = 0;
  return { ui, at, tap, emitted, passed, dropped: () => dropped };
}

function clearTrack(c: Copy, confirm = true): void {
  c.tap(BUTTONS.env);
  c.ui.button(BUTTONS.seq, true);
  c.at(150);
  c.tap(BUTTONS.rec);
  expect(c.emitted, 'the first press only asks').toEqual([]);
  if (confirm) c.tap(BUTTONS.rec);
  c.ui.button(BUTTONS.seq, false);
  c.at(100);
}

function clearAll(c: Copy, ms: number): void {
  c.tap(BUTTONS.env);
  c.ui.encoder(ENCODERS.algo, 1);
  c.ui.encoder(ENCODERS.k4, 1);
  c.at(100);
  c.ui.button(BUTTONS.glo, true);
  expect(c.emitted).toEqual([]);
  c.at(ms);
  c.ui.button(BUTTONS.glo, false);
  c.at(100);
}

describe('the copy of a followed FM-1 sends none of its edits (#552)', () => {
  it('SEQ + REC twice on TRACKS: the confirmed clear gets out only when playing alone', async () => {
    const alone = await copy(false);
    clearTrack(alone);
    expect(alone.passed).toContain('track');
    const followed = await copy(true);
    clearTrack(followed);
    expect(followed.emitted, 'the copy cleared').toContain('track');
    expect(followed.passed, 'and none of it got out').toEqual([]);
    expect(followed.dropped(), 'the copy put back to the editor\'s patch').toBe(followed.emitted.length);
  });

  it('a dropped edit reloads the copy, and a reload makes no edit: no reload loop', async () => {
    const c = await copy(true);
    expect(c.ui.load(encodePatch(FM1_PRESETS['808 Kit']()), '808 KIT', { fresh: false })).toBe(0);
    c.at(500);
    expect(c.emitted).toEqual([]);
  });

  it('CLEAR ALL armed, GLO held 2 s: clear all on the copy\'s clock gets out alone, not while it follows', async () => {
    const alone = await copy(false);
    clearAll(alone, 2100);
    expect(alone.passed).toContain('patternOp');
    const followed = await copy(true);
    clearAll(followed, 2100);
    expect(followed.emitted).toContain('patternOp');
    expect(followed.passed).toEqual([]);
  });

  it('releasing SEQ before confirmation or GLO before 2 s clears nothing', async () => {
    const track = await copy(false);
    clearTrack(track, false);
    expect(track.emitted).toEqual([]);
    const all = await copy(false);
    clearAll(all, 700);
    expect(all.emitted).toEqual([]);
  });

  it('undo, redo, pattern copy, step move, velocity and copy stay local while following', async () => {
    const c = await copy(true);
    clearTrack(c);
    c.emitted.length = 0;
    const hold = (b: number, then: () => void): void => { c.ui.button(b, true); c.at(150); then(); c.ui.button(b, false); c.at(150); };
    const key = (k: number): void => { c.ui.keys(1 << k); c.at(50); c.ui.keys(0); c.at(50); };
    hold(BUTTONS.edit, () => c.tap(BUTTONS.octDown));
    hold(BUTTONS.edit, () => c.tap(BUTTONS.octUp));
    hold(BUTTONS.edit, () => c.tap(BUTTONS.octDown));
    expect(c.emitted).toContain('track');
    hold(BUTTONS.save, () => key(10));                  // black key 5, pattern 5
    expect(c.emitted).toContain('patternOp');
    c.tap(BUTTONS.seq);
    hold(BUTTONS.scl, () => key(HITS[1]));              // SEL + white 5
    c.emitted.length = 0;
    c.ui.encoder(ENCODERS.k1, 1);
    c.ui.encoder(ENCODERS.k2, 2);
    c.at(100);
    expect(c.emitted).toContain('track');
    c.emitted.length = 0;
    hold(BUTTONS.save, () => key(HITS[2]));
    expect(c.emitted).toContain('track');
    expect(c.passed).toEqual([]);
  });
});
