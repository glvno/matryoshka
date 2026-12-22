// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { comparison, FIELDS, GAP, observation, startOf, type Obs } from './agree.ts';
import { compile, step } from './format.ts';
import { CHARTS, specOf } from './modern/modern.ts';

// Reach the actual chart edge, then vary only the firmware data observed across it.
function lastEdge(name: string, fixture: string, path: string[]) {
  const spec = specOf(fixture, name);
  const k = compile(CHARTS[name], spec.settings);
  Object.assign(k.env, spec.env);
  let from = startOf(k, spec);
  for (const e of path.slice(0, -1)) from = step(k, from, k.eventIx.get(e)!).next;
  const event = k.eventIx.get(path[path.length - 1])!;
  const { next, effects, exit } = step(k, from, event);
  const node = { id: 0, parent: -1, event, dt: GAP, from: 0, to: 1, effects, exit };
  const [, empty] = observation(`O 0${' 0'.repeat(FIELDS.length)}`);
  return (data: Partial<Obs>, change: Partial<Obs>) => {
    const before = { ...empty, ...spec.expect(k, from), ...data };
    const got = { ...before, ...spec.expect(k, next), ...change };
    const run = comparison(k, [from, next], spec);
    run.check(node, before, got, true, false, () => path);
    return run.result().groups.map(([, g]) => g.first.want);
  };
}

describe('history with a selected step', () => {
  for (const [key, selected] of [['W1', 5], ['W2', 6]] as const) {
    const path = ['press SEL', 'press ENV', 'release ENV', `down ${key}`, 'release SEL', 'press EDIT', `up ${key}`, 'turn K2'];
    it(`drops ${key} only when undo or redo restores the pattern`, () => {
      for (const [event, history, next] of [['press OCT-', 1, 2], ['press OCT+', 2, 1]] as const) {
        const check = lastEdge('S1+S2/history', 'tracks', [...path, event]);
        const octUsed = event === 'press OCT-' ? 1 : 2;
        expect(check({ history }, { octUsed, history: next, step: 0 })).toEqual([]);
        expect(check({ history }, { octUsed, history: next, step: selected })).toContain('0');
        expect(check({ history }, { octUsed, history, step: 0 })).toContain('history did not swap');
        expect(check({ history: 0 }, { octUsed, step: selected })).toEqual([]);
        expect(check({ history: next }, { octUsed, step: 0 })).toContain(String(selected));
      }
    });
  }
});

const confirm = ['press SEQ', 'press REC', 'release REC', 'press REC'];

describe('pattern clear agreement', () => {
  it('clears only the newly selected track, including its locks', () => {
    const check = lastEdge('S2/tempo', 'tracks-multi', ['turn SELECT', ...confirm]);
    const before = { track: 1, trackCount: 2, notes: 7, selectedNotes: 3, locks: 5, selectedLocks: 2, otherHash: 11 };
    const cleared = { notes: 4, selectedNotes: 0, locks: 3, selectedLocks: 0, notesHash: 42 };
    expect(check(before, cleared)).toEqual([]);
    expect(check(before, { ...cleared, track: 0 })).toContain('pattern clear changed its target');
    expect(check(before, { ...cleared, notes: 5, selectedNotes: 1 })).toContain('pattern clear left notes or locks');
    expect(check(before, { ...cleared, locks: 4, selectedLocks: 1 })).toContain('pattern clear left notes or locks');
    expect(check(before, { ...cleared, otherHash: 12 })).toContain('pattern clear changed other data');
    expect(check(before, { ...cleared, locks: 2 })).toContain('pattern clear changed other data');
  });

  it('accepts a second clear only if the pattern is still empty', () => {
    const check = lastEdge('mini', 'steps-drum', [...confirm, 'release REC', 'press REC', 'release REC', 'press REC']);
    expect(check({}, {})).toEqual([]);
    expect(check({ notes: 1, selectedNotes: 1 }, {})).toContain('pattern clear left notes or locks');
    expect(check({ locks: 1, selectedLocks: 1 }, { locks: 0, selectedLocks: 0 })).toEqual([]);
  });

  it('checks only the locks in scope after undo during a take, even if none remain there', () => {
    const check = lastEdge('S1+S6/history', 'take-roll', ['press EDIT', 'press OCT-', 'release OCT-', 'press SEL',
      'turn ALGO', 'release EDIT', 'down W1', 'up W1', 'press SEQ', 'release SEL', 'press REC', 'release REC', 'press REC']);
    const empty = { locks: 8, selectedLocks: 5, targetLocks: 0 };
    expect(check(empty, {})).toEqual([]);
    const wrong = 'lock clear missed its target or changed other locks';
    expect(check(empty, { locks: 7, selectedLocks: 4 })).toContain(wrong);
    const two = { ...empty, targetLocks: 2 };
    expect(check(two, { locks: 6, selectedLocks: 3, targetLocks: 0 })).toEqual([]);
    expect(check(two, { locks: 6, selectedLocks: 3, targetLocks: 1 })).toContain(wrong);
    expect(check(two, { locks: 5, selectedLocks: 2, targetLocks: 0 })).toContain(wrong);
  });

  it('requires step record to clear any locks even on a note-free pattern', () => {
    const check = lastEdge('S5', 'steprec-roll', confirm);
    expect(check({ locks: 1, selectedLocks: 1 }, {})).toContain('pattern clear left notes or locks');
  });

  it('still requires a step tap to change an empty pattern', () => {
    const check = lastEdge('mini', 'steps-drum', ['down W1', 'up W1']);
    expect(check({}, {})).toContainEqual(expect.stringContaining('changed ('));
  });
});
