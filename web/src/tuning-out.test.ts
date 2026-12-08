// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import type { ClockPort } from './clock-out';
import { EQUAL, jiTable, mtsMessage } from './tuning';
import { TuningOut } from './tuning-out';

const port = (id: string, state = 'connected'): ClockPort & { sent: number[][] } => {
  const sent: number[][] = [];
  return { id, name: id, state, sent, send: (d) => void sent.push(d) };
};

describe('tuning out', () => {
  it('sends the tuning to the ticked connected ports only', () => {
    const a = port('a'), b = port('b', 'disconnected'), c = port('c');
    const t = new TuningOut();
    t.setPorts([a, b]);   // (c is not ticked)
    t.send(jiTable(2));
    expect(a.sent).toEqual([mtsMessage(jiTable(2))]);
    expect(b.sent).toEqual([]);
    expect(c.sent).toEqual([]);
  });

  it('sends nothing before a tuning was chosen, also to a port that appears', () => {
    const a = port('a'), b = port('b');
    const t = new TuningOut();
    t.setPorts([a]);
    t.portsChanged([a, b]);
    expect(t.chosen).toBe(false);
    expect(a.sent).toEqual([]);
    expect(b.sent).toEqual([]);
  });

  it('gives a port that appears later the current tuning once', () => {
    const a = port('a'), b = port('b');
    const t = new TuningOut();
    t.setPorts([a]);
    t.send(jiTable(9));
    t.portsChanged([a, b]);
    t.portsChanged([a, b]);
    expect(a.sent).toEqual([mtsMessage(jiTable(9))]);
    expect(b.sent).toEqual([mtsMessage(jiTable(9))]);
    // unplugged and plugged in again: it gets it again
    const gone = { ...b, state: 'disconnected' };
    t.portsChanged([a, gone]);
    t.portsChanged([a, b]);
    expect(b.sent.length).toBe(2);
  });

  it('gives a late joiner a remembered tuning, Equal too, without sending it to the ports already there', () => {
    const a = port('a'), b = port('b');
    const t = new TuningOut();
    t.set(EQUAL);
    t.setPorts([a]);
    t.portsChanged([a, b]);
    expect(a.sent).toEqual([]);
    expect(b.sent).toEqual([mtsMessage(EQUAL)]);
  });

  it('goes on to the other ports when one throws', () => {
    const a = port('a'), c = port('c');
    const bad: ClockPort = { id: 'b', state: 'connected', send: () => { throw new Error('gone'); } };
    const t = new TuningOut();
    t.setPorts([a, bad, c]);
    expect(() => t.send(jiTable(0))).not.toThrow();
    expect(a.sent.length).toBe(1);
    expect(c.sent.length).toBe(1);
  });
});
