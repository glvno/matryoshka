// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { Sets, type SetId } from './sets.ts';

describe('symbolic configuration sets', () => {
  it('matches explicit enumeration for every projection, including skipped and single-valued levels', () => {
    const sizes = [3, 2, 3, 2, 1], s = new Sets(sizes);
    const levels = sizes.map((_: number, i: number) => i);
    const a = s.or(s.is(0, 2), s.not(s.is(2, 1)));
    const b = s.minus(s.or(s.is(1, 1), s.is(0, 1)), s.and(s.is(3, 0), s.is(2, 0)));
    const rows: number[][] = [];
    for (let x = 0; x < 3; x++) for (let y = 0; y < 2; y++) for (let z = 0; z < 3; z++) for (let w = 0; w < 2; w++) {
      if ((x === 2 || z !== 1) && (y === 1 || x === 1) && !(w === 0 && z === 0)) rows.push([x, y, z, w, 0]);
    }
    const both = s.and(a, b);
    expect(rows).toContainEqual(s.pick(both));
    expect(s.support(a)).toEqual(new Set([0, 2]));
    for (let mask = 0; mask < 1 << sizes.length; mask++) {
      const remove = new Set(levels.filter((l: number) => mask & (1 << l)));
      const keep = levels.filter((l: number) => !remove.has(l));
      const unique = new Set<string>();
      let expected = 0;
      for (const row of rows) {
        unique.add(keep.map((l: number) => row[l]).join(','));
        let point = 1;
        for (const l of keep) point = s.and(point, s.is(l, row[l]));
        expected = s.or(expected, point);
      }
      const image = s.image(a, b, remove);
      expect(image).toBe(expected);
      expect(s.exists(both, remove)).toBe(expected);
      expect(s.count(image, new Set(keep))).toBe(unique.size);
      expect(s.image(a, s.not(a), remove)).toBe(0);
    }
  });

  it('renames next values back to current ones after projecting a transition', () => {
    const s = new Sets([3, 3, 2, 2]);
    const before = s.or(s.is(0, 2), s.is(2, 1));
    const relation = s.or(s.and(s.is(0, 1), s.is(1, 0)), s.and(s.is(2, 0), s.is(3, 1)));
    const after = s.image(before, relation, new Set([0, 2]));
    expect(s.support(after)).toEqual(new Set([1, 3]));
    const next = s.rename(after, new Map([[1, 0], [3, 2]]));
    expect(next).toBe(s.or(s.is(0, 0), s.is(2, 1)));
    expect(s.rename(next, new Map([[0, 1], [2, 3]]))).toBe(after);
    expect(s.support(s.or(next, s.not(next)))).toEqual(new Set());
  });

  it('preserves roots and their shared descendants through compaction, id reuse and index growth', () => {
    const s = new Sets(new Array<number>(12).fill(2));
    const point = (bits: number): SetId => {
      let id = 1;
      for (let l = 11; l >= 0; l--) id = s.and(id, s.is(l, (bits >> l) & 1));
      return id;
    };
    const remove = new Set([0]);
    const left = point(42), right = point(43);
    const pair = s.or(left, right);
    for (let pass = 0; pass < 2; pass++) {
      const different = point(128);
      expect(s.exists(different, remove)).toBe(s.or(different, point(129)));
      for (let i = 0; i < 1500; i++) point(i);
      s.collect([left, right, different]);
      s.collect([left, right]);
      expect(point(42)).toBe(left);
      expect(point(43)).toBe(right);
      expect(s.or(left, right)).toBe(pair); // also the common child of left and right
      expect(s.exists(point(128), remove)).toBe(s.or(point(128), point(129)));
      expect(s.and(left, point(128))).toBe(0);
      expect(s.count(pair, new Set([0, ...s.support(pair)]))).toBe(2);
    }
  });
});
