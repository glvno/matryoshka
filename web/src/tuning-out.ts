// SPDX-License-Identifier: GPL-3.0-only
// Tuning out (#1795): FM-1 & MIDI > Tuning sends the chosen tuning, as the MIDI Tuning Standard's 2-byte real-time
// scale/octave message (tuning.ts mtsMessage), to every MIDI output ticked for tuning, so every connected FM-1 and any synth
// that takes MTS plays in that key at once. An output that appears later (an FM-1 plugged in after the click) gets the
// current tuning once, so nobody has to click again. Nothing goes out before a tuning was chosen in this browser: an FM-1
// keeps its own until then.
import type { ClockPort } from './clock-out';
import { mtsMessage } from './tuning';

export class TuningOut {
  private ports: ClockPort[] = [];
  private seen = new Set<string>();      // the connected ports of the last list (the ones that have the tuning)
  private msg: number[] | null = null;   // the current tuning's message; null until one was chosen

  /** whether a tuning was chosen (late joiners get it only then) */
  get chosen(): boolean { return this.msg !== null; }

  /** the current tuning, without sending it (the one remembered from an earlier visit: late joiners get it) */
  set(table: readonly number[]): void { this.msg = mtsMessage(table); }

  /** a new tuning: now, to every ticked port the browser has (a lost one is skipped) */
  send(table: readonly number[]): void {
    this.set(table);
    for (const p of this.ports) this.out(p);
  }

  /** the ports ticked for tuning, as they are now; none of them gets anything (the first list after MIDI access was
   *  given: those were there already) */
  setPorts(ports: readonly ClockPort[]): void {
    this.ports = [...ports];
    this.seen = new Set(this.live().map((p) => p.id));
  }

  /** the ports ticked for tuning after a change (one plugged in or out, a box ticked): each connected one that was not in
   *  the last list gets the current tuning once; one unplugged and plugged in again gets it again */
  portsChanged(ports: readonly ClockPort[]): void {
    const before = this.seen;
    this.setPorts(ports);
    for (const p of this.live()) if (!before.has(p.id)) this.out(p);
  }

  private live(): ClockPort[] { return this.ports.filter((p) => p.state !== 'disconnected'); }

  private out(p: ClockPort): void {
    if (!this.msg || p.state === 'disconnected') return;
    try {
      p.send(this.msg);
    } catch {
      /* a port that went away, or one that takes no SysEx: the others still get it */
    }
  }
}
