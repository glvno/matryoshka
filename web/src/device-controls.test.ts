// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, describe, expect, it, onTestFinished, vi } from 'vitest';
import type { LayoutKey } from './controls';
import { stockControls } from './custom-controls';
import { DeviceLink } from './device';
import { CMD, frame, parse } from './protocol';
import { fakeAccess, fakeFm1 } from './test-fm1s';

const now = (bytes: Uint8Array) => frame(0x71, bytes);
const ack = (status: number, seq = 0) => frame(CMD.ack, [0x70, seq, status, 0]);
const stock = stockControls('modern');
const changed = stock.slice();
changed[23] = 1;

async function connect(base: LayoutKey | undefined, ...answers: Uint8Array[]) {
  const fm1 = fakeFm1('controls');
  vi.stubGlobal('window', globalThis);
  vi.stubGlobal('navigator', { requestMIDIAccess: async () => fakeAccess(fm1) });
  vi.stubGlobal('localStorage', { getItem: () => null, setItem: () => {}, removeItem: () => {} });
  const link = new DeviceLink();
  onTestFinished(() => link.close());
  await link.connect();
  if (base) link.info!.layout = base;
  const sent: number[][] = [];
  fm1.o.send = (data) => {
    const p = parse(data);
    if (p?.cmd !== 0x70) throw new Error('Unexpected command');
    sent.push(p.payload);
    const reply = answers.shift();
    if (reply) fm1.i.onmidimessage?.({ data: reply });
  };
  return { link, sent };
}

afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllGlobals();
});

describe('FM-1 custom controls over SysEx', () => {
  it('saves the submitted mapping and finishes its readback before another read', async () => {
    const { link, sent } = await connect('modern', now(stock), ack(0), now(changed), now(changed));
    const input = changed.slice();
    const write = link.writeControls(input);
    input.fill(0);
    const read = link.readControls();
    await write;
    expect(await read).toEqual(changed);
    expect(sent).toEqual([[], [...changed], [], []]);
  });

  it('restores stock on LEGACY through the same verified write', async () => {
    const legacy = stockControls('classic'), custom = legacy.slice();
    custom[23] = 32;
    const { link, sent } = await connect('classic', now(custom), ack(0), now(legacy));
    await link.writeControls(legacy);
    expect(sent).toEqual([[], [...legacy], []]);
  });

  it('never writes a wrong-base or malformed file', async () => {
    const { link, sent } = await connect('modern', now(stock), ack(0), now(stock));
    await expect(link.writeControls(stockControls('classic'))).rejects.toThrow();
    await expect(link.writeControls(stock.subarray(0, 23))).rejects.toThrow();
    expect(sent).toEqual([]);
  });

  it('does not assume a base for older firmware', async () => {
    const { link, sent } = await connect(undefined);
    await expect(link.writeControls(stock)).rejects.toThrow(/firmware/);
    expect(sent).toEqual([]);
  });

  it.each([
    { reason: 'wrong base', reply: now(stockControls('classic')) },
    { reason: 'short mapping', reply: now(stock.subarray(0, 23)) },
    { reason: 'unknown command', reply: ack(5) },
  ])('stops before SET when GET returns $reason', async ({ reply }) => {
    const { link, sent } = await connect('modern', reply);
    await expect(link.writeControls(changed)).rejects.toThrow();
    expect(sent).toEqual([[]]);
  });

  it('reports a flash refusal even if the mapping already matches', async () => {
    const { link, sent } = await connect('modern', now(stock), ack(4), now(stock));
    await expect(link.writeControls(stock)).rejects.toThrow(/flash/);
    expect(sent).toEqual([[], [...stock]]);
  });

  it('does not report success for a valid but different readback', async () => {
    const { link } = await connect('modern', now(stock), ack(0), now(stock));
    await expect(link.writeControls(changed)).rejects.toThrow(/do not match/);
  });

  it.each([
    { stage: 'GET', answers: [], expected: [[]] },
    { stage: 'ACK with the right index', answers: [now(stock), ack(0, 1)], expected: [[], [...changed]] },
    { stage: 'readback', answers: [now(stock), ack(0)], expected: [[], [...changed], []] },
  ])('fails without repeating SET when it gets no $stage', async ({ answers, expected }) => {
    const { link, sent } = await connect('modern', ...answers);
    vi.useFakeTimers();
    const failure = expect(link.writeControls(changed)).rejects.toThrow(/no answer/);
    await vi.runAllTimersAsync();
    await failure;
    expect(sent).toEqual(expected);
  });
});
