// SPDX-License-Identifier: GPL-3.0-only
// Live recording (#519 Q2, #2131): continuous rows trace the knob; choices and switches jump. Both latch until
// the loop ends. Neither edits manual locks or the row's normal value. See Editor.liveLock and seq_ui.c.
import type { ModuleInst, Patch } from './patch';
import { LOCK_TARGETS_MAX, PATCH_LOCKS_MAX } from './locks';
import { motionValue } from './motion';
import { LOCK_ROWS_MAX, LOCKS_MAX, PATTERNS_MAX, patternLocks, patternOf, type StepLock } from './track';

/** how long a knob counts as moving after its last change (seq_ui.c LREC_MS) */
export const LIVE_LOCK_MS = 250;

/** the locks of pattern p (0-based) as the track plays them: its own, or pattern 1's when it has not got that pattern */
export function playedLocks(t: ModuleInst, p: number): StepLock[] | undefined {
  return p > 0 && !t.patterns?.[p - 1] ? t.locks : patternLocks(t, p);
}

/** why a new lock on (module, param) in pattern p of track t would not play, as the FM-1 says it; null when it fits */
export function lockRefusal(patch: Patch, t: ModuleInst, p: number, module: number, param: string, added = 1): string | null {
  const own = playedLocks(t, p)?.length ?? 0;
  if (own + added > LOCKS_MAX) return `No room for more P-locks: pattern ${p + 1} holds ${LOCKS_MAX}, the most a pattern can.`;
  const made = p > 0 && !t.patterns?.[p - 1] ? own : 0;   // (a pattern made from pattern 1 copies its locks)
  if (made + added <= 0) return null;
  let total = made + added, targets = 0;
  const key = `${module}/${param}`;
  let mine = new Set<string>();
  for (const m of patch.modules) {
    if (m.type !== 'steps') continue;
    const rows = new Set<string>();
    for (let q = 0; q < PATTERNS_MAX; q++)
      for (const l of patternLocks(m, q) ?? []) {
        total++;
        rows.add(`${l.module}/${l.param}`);
      }
    targets += rows.size;
    if (m.id === t.id) mine = rows;
  }
  if (total > PATCH_LOCKS_MAX) return `No room for more P-locks: the patch holds ${PATCH_LOCKS_MAX}, the most the FM-1 plays.`;
  if (!mine.has(key) && (mine.size >= LOCK_ROWS_MAX || targets >= LOCK_TARGETS_MAX))
    return `No room for more P-locks: the patch locks ${LOCK_TARGETS_MAX} rows, the most the FM-1 plays.`;
  return null;
}

type LiveLock = { locks: StepLock[] } | { refused: string } | null;
type Point = { tick: number; value: number };
type Segment = { anchor: Point; last: Point; low: number; high: number };
const start = (a: Point, b = a): Segment => ({ anchor: a, last: b, low: -Infinity, high: Infinity });

const tickOf = (l: StepLock): number => l.at * 8 + (l.motion! & 7);

/** One row, from first touch to REC off or wrap. Keep the original points of just this lane for sampling a cut
 * through a ramp. The saved patch always includes the untouched tail; audio must not play it while latched. */
export class MotionTake {
  private original: StepLock[] = [];
  private before?: Segment;
  private current?: Segment;
  private period = 0;
  through = -1;
  hasTail = false;

  /** A zero range means a stepped row. */
  constructor(private module: number, private param: string, private range: number) {}

  private mine(l: StepLock): boolean {
    return l.motion !== undefined && l.module === this.module && l.param === this.param && l.at * 8 < this.period;
  }

  resize(t: ModuleInst, p: number): void {
    const period = patternOf(t, p).len * 8;
    if (period === this.period) return;
    const started = this.period > 0;
    this.period = period;
    if (!started) return;
    // Only the unplayed tail can resume. Including the new hold would waste a lock
    // on a second copy of it, even when the lane was empty before recording.
    this.original = (playedLocks(t, p) ?? []).filter((l) => this.mine(l) && tickOf(l) > this.through);
    this.hasTail = this.original.length > 0;
    this.pause();
  }

  private knot(tick: number, value: number, join = false): StepLock {
    return { at: tick >> 3, module: this.module, param: this.param, value, motion: (tick & 7) | (join ? 8 : 0) };
  }

  /** Sample without manual overrides: a manual lock should still be removable later. */
  private boundary(tick: number, join: boolean): StepLock | undefined {
    const segment = { slope: 0 };
    const value = motionValue(this.original, this.period / 8, tick >> 3, tick & 7, segment);
    return value === undefined ? undefined : this.knot(tick, value, join && segment.slope !== 0);
  }

  private begin(was: StepLock[], tick: number, locks: StepLock[]): void {
    this.original = was.filter((l) => this.mine(l));
    const first = this.original[0], last = this.original.at(-1);
    if (!last) return;
    // A joined last point can supply the start of the loop. Preserve it even if the sweep eats that last
    // point. Conversely a touch at zero must not redirect a ramp coming from the end of the loop.
    if (last.motion! & 8) {
      if (first === last) this.original[0] = this.knot(tickOf(last), last.value);
      else {
        if (tickOf(first) > 0) this.original.unshift(this.boundary(0, true)!);
        if (!tick) this.cut(this.original, this.period);
      }
    }
    const start = locks.length;
    for (const l of this.original) {
      if (tickOf(l) >= tick) break;
      locks.push(l);
    }
    if (locks.length > start) this.cut(locks, tick);
  }

  /** End the old ramp one eighth before the new point, without changing the slope leading up to the cut. */
  private cut(locks: StepLock[], tick: number): void {
    const prev = locks[locks.length - 1];
    if (!(prev.motion! & 8)) return;
    if (tickOf(prev) === tick - 1) locks[locks.length - 1] = this.knot(tick - 1, prev.value);
    else locks.push(this.boundary(tick - 1, false)!);
  }

  private appendTail(locks: StepLock[], tick: number): boolean {
    if (!this.original.length || tick >= this.period) return false;
    const start = locks.length;
    const next = this.original.findIndex((l) => tickOf(l) >= tick);
    if (next !== 0 && (next < 0 || tickOf(this.original[next]) !== tick)) {
      const resume = this.boundary(tick, true);
      if (resume) locks.push(resume);
    }
    if (next >= 0) for (let i = next; i < this.original.length; i++) locks.push(this.original[i]);
    return start !== locks.length;
  }

  /** Move the cut without inserting hold points. Passing a knot frees at least the slot needed to resume it,
   * so this cannot grow the lock list. In an empty lane or before the old motion starts nothing needs writing. */
  advance(t: ModuleInst, p: number, tick: number): StepLock[] | undefined {
    this.resize(t, p);
    tick = Math.min(tick, this.period - 1);
    if (tick <= this.through) return;
    const was = this.through;
    this.through = tick;
    if (!this.hasTail || tick < tickOf(this.original[0])) return;
    const locks = playedLocks(t, p)!.filter((l) => !this.mine(l) || tickOf(l) <= was);
    this.hasTail = this.appendTail(locks, tick + 1);
    return locks;
  }

  /** Feed the engine the hold through the end of the loop, not the moving restore point. The playhead reports
   * arrive after the engine has already played that eighth. */
  inTail(l: StepLock): boolean {
    return this.hasTail && this.mine(l) && tickOf(l) > this.through;
  }

  /** No interpolation into the first turn after a pause. The overdub itself stays latched. */
  pause(): void {
    this.before = this.current = undefined;
  }

  write(patch: Patch, t: ModuleInst, p: number, at: number, phase: number, value: number): LiveLock {
    this.resize(t, p);
    const tick = at * 8 + phase;
    const point = { tick, value };
    const same = this.current?.last.tick === tick;
    if (same && this.current!.last.value === value) return null;
    const prev = same ? this.before : this.current;
    const was = playedLocks(t, p) ?? [];
    const from = prev?.last.tick ?? tick;
    const span = tick - from;
    const first = this.through < 0;
    const locks = was.filter((l) => !this.mine(l) || (!first && tickOf(l) < from));
    if (first) this.begin(was, tick, locks);

    let next = start(point);
    if (prev) {
      const { anchor, last } = prev;
      const age = from - anchor.tick;
      const delta = value - last.value;
      if (Math.abs(delta) >= this.range / 8) {
        // An unjoined point already holds right up to a jump, however long the pause.
        locks.push(this.knot(from, last.value));
      } else {
        // Intersect the slopes from the anchor through each sample ± tolerance. Test the actual endpoint slope,
        // not just whether its own tolerance band overlaps. Preserve even a reversal smaller than the tolerance.
        const rise = last.value - anchor.value;
        const tolerance = this.range / 2048;
        const low = age ? Math.max(prev.low, (rise - tolerance) / age) : 0;
        const high = age ? Math.min(prev.high, (rise + tolerance) / age) : 0;
        const slope = (value - anchor.value) / (age + span);
        if (age && rise * delta >= 0 && slope >= low && slope <= high)
          next = { anchor, last: point, low, high };
        else {
          locks.push(this.knot(from, last.value, true));
          next = start(last, point);
        }
      }
    }
    locks.push(this.knot(tick, value));
    const tail = this.appendTail(locks, tick + 1);
    const why = lockRefusal(patch, t, p, this.module, this.param, locks.length - was.length);
    if (why) return { refused: why };
    this.through = tick;
    this.hasTail = tail;
    this.before = prev;
    this.current = next;
    return { locks };
  }
}
