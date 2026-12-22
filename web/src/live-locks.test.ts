// SPDX-License-Identifier: GPL-3.0-only
// Live recording (#519 Q2, #2131): latching, overdub boundaries, simplification and storage limits.
import { describe, expect, it } from 'vitest';
import { DEFS } from './modules';
import { addModule, emptyPatch, type ModuleInst, type Patch } from './patch';
import { lockRefusal, MotionTake, playedLocks } from './live-locks';
import { LOCK_TARGETS_MAX, PATCH_LOCKS_MAX } from './locks';
import { motionValue } from './motion';
import { fixLocks, LOCKS_MAX, setLock, type StepLock } from './track';

function rig(): { p: Patch; st: ModuleInst; k: ModuleInst } {
  const p = emptyPatch('live locks');
  addModule(p, DEFS.fm1, 0, 0);
  const st = addModule(p, DEFS.steps, 0, 0);
  const k = addModule(p, DEFS.const, 0, 0);
  k.params.value = 0.5;
  return { p, st, k };
}

describe('live recording (#519 Q2)', () => {
  it('discrete changes hold without joins or per-step locks, including a deliberate return to normal', () => {
    const { st, put, advance, knot } = motionRig(0);
    put(2, 1);
    advance(16);
    put(16, 2);
    put(16, 3);
    put(17, 0.5);
    advance(96);
    expect(st.locks).toEqual([knot(2, 1), knot(16, 3), knot(17, 0.5)]);
    expect(motionValue(st.locks!, 16, 1, 7)).toBe(1);
    expect(motionValue(st.locks!, 16, 12)).toBe(0.5);
  });

  it('a discrete overdub preserves manual steps, neighbouring rows and the previous held value after REC', () => {
    const { st, k, put, advance, knot } = motionRig(0);
    const manual = { at: 1, module: k.id, param: 'value', value: 0.1 };
    const other = { at: 1, module: st.id, param: 'gate', value: 0.2 };
    st.locks = fixLocks([manual, other, knot(0, 1), knot(14, 2), knot(48, 3)]);
    put(8, 4);
    advance(23);
    expect(st.locks).toEqual(fixLocks([manual, other, knot(0, 1), knot(8, 4), knot(24, 2), knot(48, 3)]));
    expect(setLock(st.locks, 1, k.id, 'value', null)).toEqual(fixLocks([other, knot(0, 1), knot(8, 4), knot(24, 2), knot(48, 3)]));
  });

  it('a missing pattern starts from pattern 1 without changing it', () => {
    const { p, st, k, knot, take } = motionRig();
    const manual = { at: 0, module: k.id, param: 'value', value: 0.2 };
    st.locks = [manual, knot(3, 0.8)];
    expect(playedLocks(st, 2)).toEqual(st.locks);
    const r = take.write(p, st, 2, 1, 0, 0.3);
    expect(r && 'locks' in r && r.locks).toEqual([manual, knot(3, 0.8), knot(8, 0.3), knot(9, 0.8)]);
    expect(st.locks).toEqual([manual, knot(3, 0.8)]);
  });

  it('reserves room to restore a held value, and never steals manual steps even when full', () => {
    const { st, k, put, advance, knot } = motionRig();
    st.params.len = 64;
    const manual = Array.from({ length: LOCKS_MAX - 2 }, (_, at) => ({ at, module: k.id, param: 'value', value: 0.1 }));
    st.locks = fixLocks([...manual, knot(0, 0.7)]);
    const before = structuredClone(st.locks);
    expect(put(9, 0.9)).toMatch(/pattern 1 holds 64/);
    expect(st.locks).toEqual(before);
    expect(put(0, 0.9)).toBeNull();
    advance(9);
    expect(st.locks).toEqual(fixLocks([...manual, knot(0, 0.9), knot(10, 0.7)]));
  });

  it('a full patch (256 locks) refuses, and so do 32 locked rows', () => {
    const { p, st, k } = rig();
    st.patterns = Array.from({ length: PATCH_LOCKS_MAX / LOCKS_MAX }, () => ({ locks: Array.from({ length: LOCKS_MAX }, (_, at): StepLock => ({ at, module: k.id, param: 'value', value: 0.1 })) }));
    expect(lockRefusal(p, st, 6, k.id, 'value')).toMatch(/patch holds 256/);
    const { p: q, st: t } = rig();
    const many = Array.from({ length: LOCK_TARGETS_MAX }, () => addModule(q, DEFS.const, 0, 0));
    t.locks = many.map((m): StepLock => ({ at: 0, module: m.id, param: 'value', value: 0.1 }));
    const k2 = addModule(q, DEFS.const, 0, 0);
    expect(lockRefusal(q, t, 0, k2.id, 'value')).toMatch(/32 rows/);
    expect(lockRefusal(q, t, 0, many[0].id, 'value')).toBeNull();
  });
});

function motionRig(range = 1) {
  const { p, st, k } = rig();
  const take = new MotionTake(k.id, 'value', range);
  const advance = (tick: number) => {
    const locks = take.advance(st, 0, tick);
    if (locks) st.locks = fixLocks(locks);
  };
  const put = (tick: number, value: number) => {
    const r = take.write(p, st, 0, tick >> 3, tick & 7, value);
    if (r && 'locks' in r) st.locks = fixLocks(r.locks);
    return r && 'refused' in r ? r.refused : null;
  };
  const knot = (tick: number, value: number, link = false): StepLock =>
    ({ at: tick >> 3, module: k.id, param: 'value', motion: (tick & 7) | (link ? 8 : 0), value });
  return { p, st, k, put, advance, take, knot };
}

describe('continuous live motion (#2131)', () => {
  it('fits a sweep of all 512 eighths in two points, through the normal value', () => {
    const { st, put, knot } = motionRig();
    st.params.len = 64;
    for (let tick = 0; tick < 512; tick++) put(tick, tick / 512);
    expect(st.locks).toEqual([knot(0, 0, true), knot(511, 511 / 512)]);
  });

  it('bounds the error at every point, even when a gentle bend accumulates over many turns', () => {
    const { st, put } = motionRig();
    const values = Array.from({ length: 120 }, (_, tick) => (tick / 128) ** 2);
    values.forEach((v, tick) => put(tick, v));
    const knots = st.locks!.map((l) => ({ tick: l.at * 8 + (l.motion! & 7), value: l.value }));
    expect(knots.at(-1)?.tick).toBe(119);
    let worst = 0;
    for (let i = 1; i < knots.length; i++) {
      const a = knots[i - 1], b = knots[i];
      for (let k = a.tick; k < b.tick; k++) {
        const heard = a.value + (b.value - a.value) * (k - a.tick) / (b.tick - a.tick);
        worst = Math.max(worst, Math.abs(heard - values[k]));
      }
    }
    expect(worst).toBeLessThanOrEqual(1 / 2048);
  });

  it('restores a provisional endpoint on a same-eighth reversal, even below the tolerance', () => {
    const { st, put, knot } = motionRig();
    put(0, 0.5);
    put(1, 0.5001);
    put(2, 0.5002);
    expect(st.locks).toEqual([knot(0, 0.5, true), knot(2, 0.5002)]);
    put(2, 0.5);
    expect(st.locks).toEqual([knot(0, 0.5, true), knot(1, 0.5001, true), knot(2, 0.5)]);
  });

  it('holds up to a jump over a step boundary, without an outgoing glide, and replaces the whole jump on the same eighth', () => {
    const { st, put, knot } = motionRig();
    put(3, 0.25);
    put(10, 0.75);
    expect(st.locks).toEqual([knot(3, 0.25), knot(10, 0.75)]);
    put(10, 0.3);
    put(11, 0.75);
    expect(st.locks).toEqual([knot(3, 0.25, true), knot(10, 0.3), knot(11, 0.75)]);
  });

  it('starts a fresh line after a pause, holding across the gap at no extra cost', () => {
    const { st, put, advance, take, knot } = motionRig();
    put(1, 0.2);
    put(6, 0.25);
    take.pause();
    advance(70);
    expect(st.locks).toEqual([knot(1, 0.2, true), knot(6, 0.25)]);
    put(70, 0.26);
    put(71, 0.27);
    expect(st.locks).toEqual([knot(1, 0.2, true), knot(6, 0.25), knot(70, 0.26, true), knot(71, 0.27)]);
  });

  it('cuts a ramp at both sides, restoring the original slope even under a manual lock', () => {
    const { st, k, put, advance, knot, take } = motionRig();
    const manual = { at: 2, module: k.id, param: 'value', value: 0.8 };
    st.locks = [knot(0, 0, true), manual, knot(32, 1)];
    put(8, 0.9);
    advance(18);
    expect(st.locks).toEqual(fixLocks([knot(0, 0, true), knot(7, 7 / 32), knot(8, 0.9), manual, knot(19, 19 / 32, true), knot(32, 1)]));
    const playing = st.locks!.filter((l) => !take.inTail(l));
    expect(motionValue(playing, 16, 2)).toBe(0.8);
    expect(motionValue(playing, 16, 3)).toBe(0.9);
    expect(motionValue(st.locks!, 16, 3)).toBe(0.75);
    expect(motionValue(setLock(st.locks, 2, k.id, 'value', null)!, 16, 2, 4)).toBe(20 / 32);
  });

  it.each([[0, 2], [2, 12], [8, 26], [10, 11], [27, 31]])(
    'keeps the shape on either side of an overdub at %i..%i through a wrap join', (start, end) => {
      const { st, put, advance, knot } = motionRig();
      st.params.len = 4;
      const original = [knot(5, 0.9, true), knot(24, 0.2, true), knot(32, 0.1, true)];
      st.locks = original;
      put(start, 0.4);
      advance(end);
      expect(st.locks).toContainEqual(original[2]);
      for (let tick = 0; tick < 32; tick++) {
        const heard = motionValue(st.locks!, 4, tick >> 3, tick & 7);
        const expected = tick >= start && tick <= end ? 0.4 : motionValue(original, 4, tick >> 3, tick & 7);
        expect(heard).toBeCloseTo(expected!, 10);
      }
    },
  );

  it('refuses a jump atomically at the limit but can still extend the original line', () => {
    const { st, k, put, knot } = motionRig();
    st.params.len = 64;
    st.locks = Array.from({ length: LOCKS_MAX - 2 }, (_, at) => ({ at, module: k.id, param: 'value', value: 0.5 }));
    put(0, 0.1);
    put(1, 0.11);
    const was = structuredClone(st.locks);
    expect(put(4, 0.8)).toMatch(/pattern 1 holds 64/);
    expect(st.locks).toEqual(was);
    expect(put(4, 0.14)).toBeNull();
    expect(st.locks).toContainEqual(knot(4, 0.14));
    expect(st.locks).not.toContainEqual(knot(1, 0.11));
  });
});

it('overdubs newly exposed motion after length grows, preserving the unplayed tail on stop', () => {
  const { st, put, advance, take, knot } = motionRig();
  st.params.len = 16;
  st.locks = [knot(0, 0.2), knot(160, 0.3), knot(224, 0.4)];
  put(8, 0.8);
  st.params.len = 32;
  take.resize(st, 0);
  expect(take.inTail(knot(160, 0.3))).toBe(true);
  advance(168);
  expect(st.locks).not.toContainEqual(knot(160, 0.3));
  expect(motionValue(st.locks!, 32, 21)).toBeCloseTo(0.8);
  expect(motionValue(st.locks!, 32, 22)).toBeCloseTo(0.3);
  expect(st.locks).toContainEqual(knot(224, 0.4));
});

it('does not spend another slot on the new hold when a recording grows into an empty lane', () => {
  const { st, put, advance, knot } = motionRig();
  st.params.len = 16;
  put(8, 0.8);
  st.params.len = 32;
  advance(168);
  expect(st.locks).toEqual([knot(8, 0.8)]);
});

it('retains hidden motion when length shrinks and the playhead finishes the shorter loop', () => {
  const { st, put, advance, knot } = motionRig();
  st.params.len = 32;
  st.locks = [knot(0, 0.2), knot(160, 0.3)];
  put(8, 0.8);
  st.params.len = 16;
  advance(127);
  expect(st.locks).toEqual([knot(0, 0.2), knot(8, 0.8), knot(160, 0.3)]);
});
