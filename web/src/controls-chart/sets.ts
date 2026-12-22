// SPDX-License-Identifier: GPL-3.0-only
// Configuration sets as reduced ordered multi-valued decision diagrams. A node tests one level (region or
// condition), with one child per possible value. Levels increase on every path; a skipped level is free.
// Equal children throughout a node remove the test. Interning the rest makes equality an id comparison.
export type SetId = number; // 0: empty, 1: full, otherwise local to one Sets

const AND = 1, OR = 2, MINUS = 3;

// A direct-mapped cache. Collisions evict, never alias: check all three key words on every hit.
function slot(op: number, a: SetId, b: SetId): number {
  const h = Math.imul(op, 0x85ebca6b) ^ Math.imul(a, 0x9e3779b1) ^ Math.imul(b, 0xc2b2ae35);
  return ((h ^ (h >>> 16)) & 0x7ffff) * 4;
}

function hash(level: number, data: Uint32Array, start: number, n: number): number {
  let h = 0x811c9dc5 ^ level;
  for (let i = start; i < start + n; i++) h = Math.imul(h ^ data[i], 0x01000193);
  return h ^ (h >>> 16);
}

export class Sets {
  private readonly sizes: number[];
  // Recursion only visits later levels, so a level's result buffer is free on entry. Only a new node
  // needs to copy it. Rename uses the source level's buffer even when the destination is earlier.
  private readonly scratch: Uint32Array[];
  private readonly memo = new Uint32Array(4 * (1 << 19));
  private readonly tags = new Map<number | string, number>();
  private projections = new WeakMap<ReadonlySet<number>, Uint32Array>();

  // Packed records [id, level, ...child ids]. Both terminals point at offset 0, past the last level.
  private pool = new Uint32Array(4096);
  private end = 2;
  private offset = new Uint32Array(1024); // id -> record, or next free id after a collection
  private free = 0;
  private used = 2;
  private table = new Uint32Array(2048); // open-addressed index of nonterminal ids; 0 means vacant

  constructor(sizes: number[]) {
    this.sizes = sizes;
    this.scratch = sizes.map((n: number) => new Uint32Array(n));
    this.pool[1] = sizes.length;
  }

  get size(): number { return this.used; }

  private node(level: number, children: Uint32Array): SetId {
    const n = children.length;
    let i = 1;
    while (i < n && children[i] === children[0]) i++;
    if (i === n) return children[0];
    const mask = this.table.length - 1;
    let s = hash(level, children, 0, n) & mask;
    while (this.table[s]) {
      const id = this.table[s], p = this.offset[id];
      if (this.pool[p + 1] === level) {
        i = 0;
        while (i < n && this.pool[p + 2 + i] === children[i]) i++;
        if (i === n) return id;
      }
      s = (s + 1) & mask;
    }
    const id = this.free || this.used;
    if (this.free) this.free = this.offset[id];
    if (id === this.offset.length) {
      const next = new Uint32Array(id * 2);
      next.set(this.offset); this.offset = next;
    }
    if (this.end + n + 2 > this.pool.length) {
      const next = new Uint32Array(Math.max(this.pool.length * 2, this.end + n + 2));
      next.set(this.pool); this.pool = next;
    }
    this.offset[id] = this.end;
    this.pool[this.end] = id;
    this.pool[this.end + 1] = level;
    this.pool.set(children, this.end + 2);
    this.end += 2 + n;
    this.table[s] = id;
    if (++this.used * 2 > this.table.length) {
      this.table = new Uint32Array(this.table.length * 2);
      this.reindex();
    }
    return id;
  }

  /** Keep every id the caller may still use (including those in its own caches), and all their descendants.
   *  Call only between operations. Other ids may immediately be reused. */
  collect(roots: Iterable<SetId>): void {
    const live = new Uint8Array(this.offset.length);
    const mark = (id: SetId): void => {
      if (id < 2 || live[id]) return;
      live[id] = 1;
      const p = this.offset[id], n = this.sizes[this.pool[p + 1]];
      for (let i = 0; i < n; i++) mark(this.pool[p + 2 + i]);
    };
    for (const root of roots) mark(root);
    this.clearMemo();
    this.table.fill(0);
    this.reindex(live);
  }

  // Rebuild into an empty table. When collecting, compact the records in place, never the ids.
  private reindex(live?: Uint8Array): void {
    const mask = this.table.length - 1;
    let dst = 2;
    for (let p = 2; p < this.end;) {
      const id = this.pool[p], level = this.pool[p + 1], n = this.sizes[level];
      if (live && !live[id]) {
        this.offset[id] = this.free;
        this.free = id;
        this.used--;
      } else {
        let s = hash(level, this.pool, p + 2, n) & mask;
        while (this.table[s]) s = (s + 1) & mask;
        this.table[s] = id;
        if (dst !== p) {
          this.pool.copyWithin(dst, p, p + n + 2);
          this.offset[id] = dst;
        }
        dst += n + 2;
      }
      p += n + 2;
    }
    this.end = dst;
  }

  is(level: number, value: number): SetId {
    const children = this.scratch[level];
    children.fill(0);
    children[value] = 1;
    return this.node(level, children);
  }

  and(a: SetId, b: SetId): SetId { return this.apply(AND, a, b); }
  or(a: SetId, b: SetId): SetId { return this.apply(OR, a, b); }
  minus(a: SetId, b: SetId): SetId { return this.apply(MINUS, a, b); }
  not(a: SetId): SetId { return this.minus(1, a); }

  private clearMemo(): void {
    this.memo.fill(0);
    this.tags.clear();
    this.projections = new WeakMap();
  }

  // Intern operations too: numbers for projection suffixes, strings for renames.
  private tag(key: number | string): number {
    const found = this.tags.get(key);
    if (found !== undefined) return found;
    const tag = MINUS + 1 + this.tags.size;
    this.tags.set(key, tag);
    return tag;
  }

  /** Like image, takes an immutable set of levels. */
  exists(a: SetId, levels: ReadonlySet<number>): SetId { return this.image(a, 1, levels); }

  /** Existentially project the intersection, without building the intermediate relation. Treat levels as
   *  immutable. At level l only the suffix of the projection starting there matters, so different events
   *  that forget the same remaining levels share memo entries. An empty suffix is ordinary intersection. */
  image(a: SetId, b: SetId, levels: ReadonlySet<number>): SetId {
    if (!a || !b) return 0;
    if (!levels.size) return this.and(a, b);
    let plan = this.projections.get(levels);
    if (!plan) {
      if (this.tags.size >= 65536) this.clearMemo();
      const n = this.sizes.length;
      plan = new Uint32Array(n + 1);
      plan[n] = AND;
      for (let l = n - 1; l >= 0; l--) {
        const suffix = plan[l + 1];
        plan[l] = levels.has(l) ? this.tag(suffix * n + l) : suffix;
      }
      this.projections.set(levels, plan);
    }
    return this.apply(AND, a, b, plan);
  }

  private apply(op: number, a: SetId, b: SetId, project?: Uint32Array): SetId {
    if (op === MINUS) {
      if (!a || a === b || b === 1) return 0;
      if (!b) return a;
    } else {
      if (a > b) { const t = a; a = b; b = t; }
      if (op === OR) {
        if (!a || a === b) return b;
        if (a === 1) return 1;
      } else {
        if (!a) return 0;
        if (a === b) a = 1;
        if (a === 1 && (!project || b === 1)) return b;
      }
    }
    const pa = this.offset[a], pb = this.offset[b];
    const la = this.pool[pa + 1], lb = this.pool[pb + 1], l = Math.min(la, lb);
    if (project) {
      op = project[l];
      if (op === AND) return this.and(a, b);
    }
    const m = this.memo, s = slot(op, a, b);
    if (m[s] === op && m[s + 1] === a && m[s + 2] === b) return m[s + 3];
    const children = this.scratch[l], remove = project && op !== project[l + 1];
    let result = 0;
    for (let i = 0; i < children.length; i++) {
      const x = la === l ? this.pool[pa + 2 + i] : a, y = lb === l ? this.pool[pb + 2 + i] : b;
      const child = this.apply(op, x, y, project);
      if (remove) {
        result = this.or(result, child);
        if (result === 1) break;
      } else children[i] = child;
    }
    if (!remove) result = this.node(l, children);
    m[s] = op; m[s + 1] = a; m[s + 2] = b; m[s + 3] = result;
    return result;
  }

  /** The map (identity where omitted) must preserve order and domain sizes on the levels a tests. */
  rename(a: SetId, map: ReadonlyMap<number, number>): SetId {
    if (a < 2 || !map.size) return a;
    let key = 'rename', last = -1;
    for (const [from, to] of map) { key += ',' + from + ':' + to; last = Math.max(last, from); }
    if (this.tags.size >= 65536) this.clearMemo();
    const op = this.tag(key), m = this.memo;
    const visit = (id: SetId): SetId => {
      const p = this.offset[id], l = this.pool[p + 1];
      if (l > last) return id;
      const s = slot(op, id, 0);
      if (m[s] === op && m[s + 1] === id) return m[s + 3];
      const children = this.scratch[l];
      for (let i = 0; i < children.length; i++) children[i] = visit(this.pool[p + 2 + i]);
      const result = this.node(map.get(l) ?? l, children);
      m[s] = op; m[s + 1] = id; m[s + 3] = result;
      return result;
    };
    return visit(a);
  }

  /** Exactly the levels that can change membership: redundant tests have already been removed. */
  support(a: SetId): Set<number> {
    const levels = new Set<number>(), seen = new Set<SetId>();
    const visit = (id: SetId): void => {
      if (id < 2 || seen.has(id)) return;
      seen.add(id);
      const p = this.offset[id], l = this.pool[p + 1];
      levels.add(l);
      for (let i = 0; i < this.sizes[l]; i++) visit(this.pool[p + 2 + i]);
    };
    visit(a);
    return levels;
  }

  /** Count assignments to levels, which must include every level a tests. A skipped level contributes
   *  its full domain on that path. Memoize from the node down, not the gap from a particular parent. */
  count(a: SetId, levels: ReadonlySet<number>): number {
    const totals = new Map<SetId, number>([[1, 1]]);
    const visit = (id: SetId, start: number): number => {
      if (!id) return 0;
      const p = this.offset[id], l = this.pool[p + 1];
      let total = totals.get(id);
      if (total === undefined) {
        total = 0;
        for (let i = 0; i < this.sizes[l]; i++) total += visit(this.pool[p + 2 + i], l + 1);
        totals.set(id, total);
      }
      for (let i = start; i < l; i++) if (levels.has(i)) total *= this.sizes[i];
      return total;
    };
    return visit(a, 0);
  }

  /** One satisfying assignment of a nonempty set; take value zero on free levels. */
  pick(a: SetId): number[] {
    if (!a) throw new Error('controls-chart: cannot pick from an empty set');
    const values = new Array<number>(this.sizes.length).fill(0);
    while (a !== 1) {
      const p = this.offset[a];
      let i = 0;
      while (!this.pool[p + 2 + i]) i++;
      values[this.pool[p + 1]] = i;
      a = this.pool[p + 2 + i];
    }
    return values;
  }
}
