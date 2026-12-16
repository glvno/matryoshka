// SPDX-License-Identifier: GPL-3.0-only
// The FM-1 tab's copy following a connected FM-1 that reports its panel (copy-edits.ts, #552), on the real firmware UI as
// WebAssembly in MODERN. MODERN's ring (G1, D-1916: REC + a black key held 2 s on TRACKS) and its clear all (D-1923: K4
// CLEAR ALL armed, GLO held 2 s) end on the copy's own clock, after the presses it replayed. In the emulator check, the copy's 2 s ran out while the FM-1 had counted 0.7 s, and its clear went
// to the FM-1 as TRACK. While the copy follows such an FM-1, none of its edits gets out, whenever it makes them; alone, they
// all do.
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
/** black key 1 (F#3): on TRACKS, track 1 */
const BLACK1 = 1;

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

/** a MODERN copy on the 808 Kit's STEPS (G1: SEQ jumps to TRACKS, SELECT on to STEPS) with three hits: what it emitted,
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
  ui.encoder(ENCODERS.select, 1);
  at(100);
  for (const k of HITS) { ui.keys(1 << k); at(50); ui.keys(0); at(50); }
  expect(passed.filter((k) => k === 'track').length, 'the hits put on the copy').toBeGreaterThanOrEqual(HITS.length);
  following = follows;
  emitted.length = passed.length = 0;
  return { ui, at, tap, emitted, passed, dropped: () => dropped };
}

/** on TRACKS (SEQ tapped), REC + black key 1 held (all: ALGO to the track's second four, K4 CLEAR ALL armed, GLO held),
 *  the copy's clock run on by `ms` after the last press; what it emitted at the presses */
function ring(c: Copy, ms: number, all = false): string[] {
  c.tap(BUTTONS.seq);
  if (all) {
    c.ui.encoder(ENCODERS.algo, 1);
    c.ui.encoder(ENCODERS.k4, 1);
    c.at(100);
    c.ui.button(BUTTONS.glo, true);
  } else {
    c.ui.button(BUTTONS.rec, true);
    c.at(150);
    c.ui.keys(1 << BLACK1);
  }
  const atPress = [...c.emitted];
  c.at(ms);
  if (all) c.ui.button(BUTTONS.glo, false);
  else {
    c.ui.keys(0);
    c.ui.button(BUTTONS.rec, false);
  }
  c.at(100);
  return atPress;
}

describe('the copy of a followed FM-1 sends none of its edits (#552)', () => {
  it('REC + black key 1 held 2 s on TRACKS: the copy clears on its own clock, after the presses; alone the clear gets out', async () => {
    const alone = await copy(false);
    expect(ring(alone, 2100), 'nothing at the presses themselves').toEqual([]);
    expect(alone.passed).toContain('track');
    const followed = await copy(true);
    expect(ring(followed, 2100)).toEqual([]);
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
    ring(alone, 2100, true);
    expect(alone.passed).toContain('patternOp');
    const followed = await copy(true);
    ring(followed, 2100, true);
    expect(followed.emitted).toContain('patternOp');
    expect(followed.passed).toEqual([]);
  });

  it('let go before 2 s: the copy clears nothing either way', async () => {
    const c = await copy(false);
    ring(c, 700);
    expect(c.emitted).toEqual([]);
  });

  it('undo, redo, SAVE + a white key on TRACKS and STEPS, EDIT\'s KEEP and a held step\'s move and velocity: nothing gets out while it follows', async () => {
    const c = await copy(true);
    ring(c, 2100);
    const hold = (b: number, then: () => void): void => { c.ui.button(b, true); c.at(150); then(); c.ui.button(b, false); c.at(150); };
    const key = (k: number): void => { c.ui.keys(1 << k); c.at(50); c.ui.keys(0); c.at(50); };
    hold(BUTTONS.home, () => c.tap(BUTTONS.octDown));   // undo
    hold(BUTTONS.home, () => c.tap(BUTTONS.octUp));     // redo
    hold(BUTTONS.home, () => c.tap(BUTTONS.octDown));
    hold(BUTTONS.save, () => key(HITS[1]));             // on TRACKS: the pattern copied to pattern 5
    c.ui.encoder(ENCODERS.select, 1);                   // STEPS
    c.at(100);
    hold(BUTTONS.edit, () => { c.ui.encoder(ENCODERS.algo, 1); c.ui.encoder(ENCODERS.k2, 1); });   // KEEP: a pattern kept
    c.ui.keys(1 << HITS[1]);                            // a held step: K1 moves it, K2 its velocity
    c.at(300);
    c.ui.encoder(ENCODERS.k1, 1);
    c.ui.encoder(ENCODERS.k2, 2);
    c.at(100);
    c.ui.keys(0);
    c.at(100);
    hold(BUTTONS.save, () => key(HITS[2]));             // the step touched last copied to step 9
    expect(c.emitted.length, 'the copy edited').toBeGreaterThan(0);
    expect(c.passed).toEqual([]);
  });
});
