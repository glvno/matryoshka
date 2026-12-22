// SPDX-License-Identifier: GPL-3.0-only
// A single parameter row, in either the patch or the engines' lock plan.
export interface MotionPoint { at: number; value: number; motion?: number }

/** The value playing at step + phase/8, or undefined for the normal value. Find both neighbours in one pass: a
 * connected segment may cross the loop point. Otherwise hold the last point in this pass until the next point or
 * the end of the loop. A manual P-lock covers its entire step without moving either end of a segment. */
export function motionValue(points: readonly MotionPoint[], len: number, step: number, phase = 0, segment?: { slope: number }): number | undefined {
  // The engine also takes the slope per eighth so intervening blocks don't have to search again.
  if (segment) segment.slope = 0;
  if (step < 0 || step >= len) return undefined;
  const cycle = len * 8, now = step * 8 + phase;
  let left: MotionPoint | undefined, right: MotionPoint | undefined, back = cycle, ahead = cycle;
  for (const p of points) {
    if (p.motion === undefined) {
      if (p.at === step) return p.value;
      continue;
    }
    if (p.at >= len) continue;
    const delta = now - (p.at * 8 + (p.motion & 7));
    const d = delta < 0 ? delta + cycle : delta;
    if (d < back) { left = p; back = d; }
    if (cycle - d < ahead) { right = p; ahead = cycle - d; }
  }
  if (!left) return undefined;
  if ((left.motion! & 8) && right && left !== right) {
    const slope = (right.value - left.value) / (back + ahead);
    if (segment) segment.slope = slope;
    return left.value + slope * back;
  }
  return back <= now ? left.value : undefined; // a point from the previous pass cannot start a hold
}
