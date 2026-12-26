// SPDX-License-Identifier: GPL-3.0-only
// Build a groovebox's Send to one or two FM-1s (#2137), on fake ones.
import { afterEach, beforeEach, expect, it, vi } from 'vitest';
import { DeviceLink } from './device';
import { GrooveFm1s, labelOf, LINK_BY_HAND, linkFm1s, play, refusal } from './groove-fm1s';
import { solveGroup } from './groove-pair';
import { newPart } from './groove-plan';
import { CMD, FEATURE5_FORMAT_67, frame } from './protocol';
import { DEVICE, setPatchCapacity } from './patchbin';
import { DEFS } from './modules';
import { addModule, newPatch } from './patch';
import { commands, fakeAccess, fakeFm1, type FakeFm1 } from './test-fm1s';

const serial = (n: number) => `0123456789ABCDEF0123456789AB000${n}`;
const unit = (id: string, n: number, more: Parameters<typeof fakeFm1>[1] = {}) => fakeFm1(id, { name: id.toUpperCase(), serial: serial(n), takes: true, ...more });
const uploads = (f: FakeFm1) => commands(f.o).filter((c) => c === CMD.commit).length;
let usb: FakeFm1[];

beforeEach(() => {
  const store = new Map<string, string>();
  vi.stubGlobal('localStorage', { getItem: (k: string) => store.get(k) ?? null, setItem: (k: string, v: string) => void store.set(k, v), removeItem: (k: string) => void store.delete(k) });
  vi.stubGlobal('window', globalThis);
  vi.stubGlobal('navigator', { requestMIDIAccess: async () => fakeAccess(...usb) });
});
afterEach(() => {
  setPatchCapacity(true);
  vi.unstubAllGlobals();
});

/** the editor linked to `usb[0]`, and the builder's FM-1s */
async function linked(...fm1s: FakeFm1[]) {
  usb = fm1s;
  const editor = new DeviceLink();
  editor.choose = async () => 0;
  await editor.connect();
  const all = new GrooveFm1s(editor);
  await all.find();
  return { editor, all };
}

it('A is the editor’s FM-1 and B the other one, each gets its own patch', async () => {
  const home = unit('home', 1), stage = unit('stage', 2);
  const { editor, all } = await linked(home, stage);
  expect(all.targets.map((t) => t && labelOf(t))).toEqual(['FM-1 HOME', 'FM-1 STAGE']);
  expect(all.targets[0]).toBe(editor);
  const patches = ['Light Kit', 'Silver Box'].map((n) => solveGroup([newPart(n)]).patch!);
  await Promise.all(all.targets.map((t, i) => play(t!, patches[i])));
  expect([uploads(home), uploads(stage)]).toEqual([1, 1]);
  const bytes = (f: FakeFm1) => f.o.sent.filter((d) => d.length > 40).flat();
  expect(bytes(home)).not.toEqual(bytes(stage));
  all.close();
  expect(editor.connected).toBe(true);
  expect(stage.i.onmidimessage).toBeNull();
});

it('uses B’s larger capacity without changing the older FM-1 linked to the editor', async () => {
  const home = unit('home', 1), stage = unit('stage', 2);
  const { editor, all } = await linked(home, stage);
  const patch = newPatch(DEFS);
  const track = addModule(patch, DEFS.steps, 0, 0);
  track.patterns = Array.from({ length: 60 }, (_, i) => ({
    notes: Array.from({ length: 16 }, (_, at) => ({ at, len: 1, note: 40 + ((at + i) % 40), vel: 100, chance: 50 })),
  }));
  stage.i.onmidimessage!({ data: frame(CMD.info, [1, 254, 255, 3, 1, 0, 0, 31, 83,
    ...Array(16).fill(0), FEATURE5_FORMAT_67, 0, 0, 0, 0, 30, 0, 2]) });
  expect(DEVICE.bytes).toBe(3840);
  const other = all.targets[1]!;
  expect(other.encodeFor(patch).length).toBeGreaterThan(3840);
  await play(other, patch);
  expect(uploads(stage)).toBe(1);
  all.close();
  expect(() => editor.encodeFor(patch)).toThrow(/budget/);
  expect(DEVICE.bytes).toBe(3840);
});

it('never takes the test rig, an ignoring FM-1 or one of several others for B by itself', async () => {
  expect((await linked(unit('home', 1), unit('rig', 2, { rig: true }))).all.targets[1]).toBeUndefined();
  const ignoring = unit('quiet', 3, { ignore: true });
  const { all } = await linked(unit('home', 1), ignoring);
  expect(all.found).toHaveLength(1);
  expect(uploads(ignoring)).toBe(0);
  const three = (await linked(unit('home', 1), unit('stage', 2), unit('desk', 3))).all;
  expect(three.found).toHaveLength(3);
  expect(three.targets[1]).toBeUndefined();
});

it('swaps A and B, and keeps the choice when it looks again', async () => {
  const { editor, all } = await linked(unit('home', 1), unit('stage', 2));
  all.choose(0, all.targets[1]!);
  expect(all.targets.map((t) => labelOf(t!))).toEqual(['FM-1 STAGE', 'FM-1 HOME']);
  await all.find();
  expect(all.targets.map((t) => labelOf(t!))).toEqual(['FM-1 STAGE', 'FM-1 HOME']);
  expect(all.targets[1]).toBe(editor);
});

it('gives A the FM-1 left over when B is chosen', async () => {
  const home = unit('home', 1), stage = unit('stage', 2);
  const { editor, all } = await linked(home);
  all.choose(1, editor);
  expect(all.targets[0]).toBeUndefined();
  usb = [home, stage];
  await all.find();
  expect(all.targets.map((t) => labelOf(t!))).toEqual(['FM-1 STAGE', 'FM-1 HOME']);
});

it('says which FM-1 needs an update instead of sending', async () => {
  const { all } = await linked(unit('home', 1), unit('stage', 2, { takes: false }));
  expect(refusal(all.targets[0]!)).toBeNull();
  expect(refusal(all.targets[1]!)).toMatch(/^FM-1 STAGE: .*update/);
});

it('links A to B’s own address, and changes neither when one firmware cannot be told', async () => {
  const home = unit('home', 1, { address: [1, 2, 3] }), stage = unit('stage', 2, { address: [7, 8, 9] });
  const [a, b] = (await linked(home, stage)).all.targets as DeviceLink[];
  expect(await linkFm1s(a, b, () => true, 2, 1)).toBe('');
  expect(await a.fm1Link()).toMatchObject({ bluetooth: true, leads: true, peer: [7, 8, 9] });
  expect(await b.fm1Link()).toMatchObject({ bluetooth: true, leads: false, peer: null });

  const [c, d] = (await linked(unit('new', 1, { address: [1, 2, 3] }), unit('old', 2))).all.targets as DeviceLink[];
  expect(await linkFm1s(c, d, () => true, 2, 1)).toBe(LINK_BY_HAND);
  expect(await c.fm1Link()).toMatchObject({ bluetooth: false, leads: false });
});

it('waits for the address of an FM-1 whose Bluetooth has not started, and never leads to no address', async () => {
  const home = unit('home', 1, { address: [1, 2, 3] }), stage = unit('stage', 2, { address: [7, 8, 9], radioAfter: 4 });
  const [a, b] = (await linked(home, stage)).all.targets as DeviceLink[];
  expect(await linkFm1s(a, b, () => true, 20, 1)).toBe('');
  expect((await a.fm1Link())!.peer).toEqual([7, 8, 9]);

  const [c, d] = (await linked(unit('one', 1, { address: [1, 2, 3] }), unit('two', 2, { address: [7, 8, 9], radioAfter: 99 }))).all.targets as DeviceLink[];
  expect(await linkFm1s(c, d, () => true, 3, 1)).toMatch(/^Bluetooth has not started on FM-1 TWO/);
  expect(await c.fm1Link()).toMatchObject({ leads: false, peer: null });
});

it('asks an FM-1 again what it plays when its USB went and came back', async () => {
  const { editor } = await linked(unit('home', 1), unit('stage', 2));
  editor.info = null;
  const kit = solveGroup([{ ...newPart('Monolith D'), keepFx: true }]).patch!;
  await play(editor, kit);
  expect(uploads(usb[0])).toBe(1);
});
