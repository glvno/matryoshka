// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// The editor's live recording path (#519 Q2, #2131): slider, playhead, note overdub, monitoring and undo.
import { afterEach, expect, it, vi } from 'vitest';
import { Editor, type EditorEvents } from './editor';
import { AudioHost } from './audio';
import { Engine } from './engine';
import { DEFS } from './modules';
import { addModule } from './patch';
import { LIVE_LOCK_MS } from './live-locks';
import { motionValue } from './motion';
import { fixLocks, type StepLock } from './track';
import { motionRow, removeModule } from './patch';
import { findRow } from './pages';
import { FM1_PRESETS } from './presets';
import { encodePayload } from './pattern-store';
import { PATTERN_OP } from './protocol';
import { deviceView } from './poly';
import './factory-presets';

vi.hoisted(() => {
  globalThis.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  HTMLElement.prototype.checkVisibility ??= () => true;
  HTMLElement.prototype.scrollTo ??= () => {};
});
afterEach(() => vi.useRealTimers());

vi.mock('./worklet.ts?worker&url', () => ({ default: 'worklet.js' }));

function recording(host?: AudioHost) {
  vi.useFakeTimers();
  document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div>';
  let uploads = 0;
  const params: string[] = [];
  const monitor: (number | null)[] = [];
  let playing: StepLock[] | undefined;
  const ev: EditorEvents = {
    onStructure(p) { uploads++; host?.setPatch(p); },
    onLiveLocks(id, _pat, _module, _param, v, playback) {
      host?.liveLocks(playback ?? editor.patch, id, _pat, _module, _param, v);
      monitor.push(v);
      playing = (playback ?? editor.patch).modules.find((m) => m.id === id)?.locks;
    },
    onParam(id, name) { params.push(`${id}/${name}`); },
    onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {}, onLayout() {}, onError() {}, onSaveAssembly() {},
  };
  const editor = new Editor(document.getElementById('canvas')!, structuredClone(FM1_PRESETS['Meridian 8']()), ev);
  if (host) host.onReload = () => editor.replayLiveLocks((id, pat, module, param, value, playback) =>
    host.liveLocks(playback ?? editor.patch, id, pat, module, param, value));
  const track = () => editor.patch.modules.find((m) => m.type === 'steps')!;
  const id = track().id;
  const slider = (module: number, param: string) => document.querySelector<HTMLInputElement>(`[data-mod="${module}"][data-param="${param}"] input[type=range]`);
  const row = editor.lockRows(id).find((r) => motionRow(r.pd) && (!host || (r.pd.min === 0 && r.pd.max === 1 && !r.pd.log)) && slider(r.module, r.param));
  expect(row).toBeDefined();
  const target = () => editor.patch.modules.find((m) => m.id === row!.module)!;
  const base = target().params[row!.param];
  const turn = (to: string): void => {
    const input = slider(row!.module, row!.param)!;
    input.value = to;
    input.dispatchEvent(new Event('input', { bubbles: true }));
  };
  const at = (pos: number, phase = 0, pat = 0) => editor.showSteps([{ id, pos, phase, mute: false }], { pattern: pat, song: 0, tracks: [{ id, pat, queued: -1, entry: -1 }] });
  const lockAt = (k: number) => track().locks?.find((l) => l.at === k && l.module === row!.module && l.param === row!.param);

  editor.armTrack(id);
  editor.playing = true;
  editor.setRec(true);
  const input = slider(row!.module, row!.param)!;
  const far = String(Number(input.value) === Number(input.max) ? input.min : input.max);
  return { editor, id, row: row!, track, target, base, at, turn, input, far, lockAt, monitor, params, uploads: () => uploads, playing: () => playing };
}

it('hears a slider immediately without reloading or changing the base; a stale note report cannot pull it back', () => {
  const { editor, id, row, target, base, at, turn, input, far, lockAt, monitor, params, uploads } = recording();
  at(2, 5);
  turn(far);
  expect(target().params[row!.param]).toBe(base);
  expect(params).toEqual([]);
  const v = lockAt(2)?.value;
  expect(v).toBeDefined();
  expect(v).not.toBe(base);
  expect(lockAt(2)?.motion).toBe(5);
  expect(monitor).toEqual([v]);
  editor.recorded([{ id, loop: 0, note: { at: 2, len: 1, note: 90, vel: 100 } }]);
  editor.showParameterValues([{ id: row.module, params: { [row.param]: base } }]);
  expect(Number(input.value)).toBeCloseTo(Number(far));
  expect(uploads()).toBe(0);

  at(3);
  expect(lockAt(3)).toBeUndefined();
  vi.advanceTimersByTime(LIVE_LOCK_MS - 1);
  expect(monitor.at(-1)).toBe(v);
  vi.advanceTimersByTime(1);
  expect(monitor.at(-1)).toBeNull();
  at(5);
  editor.showParameterValues([{ id: row.module, params: { [row.param]: base } }]);
  expect(Number(input.value)).toBeCloseTo(Number(far));
  expect(lockAt(5)).toBeUndefined();
  at(0);
  expect(input.value).not.toBe(far);

  editor.setRec(false);
  turn(far);
  expect(target().params[row!.param]).not.toBe(base);
  expect(lockAt(5)).toBeUndefined();
});

it('undoing an interrupted sweep removes its notes and all its knots, and redo restores both', () => {
  const { editor, id, track, at, turn, input, far, monitor } = recording();
  const original = structuredClone(track());
  at(0, 6);
  turn(far);
  editor.recorded([{ id, loop: 0, note: { at: 0, len: 1, note: 90, vel: 100 } }]);
  at(0, 7);
  turn(far === input.max ? input.min : input.max);
  const recorded = structuredClone(track());
  expect(recorded.notes?.some((n) => n.note === 90)).toBe(true);
  expect(recorded.locks?.map((l) => l.motion)).toEqual([6, 7]);
  editor.undo();
  expect(monitor.at(-1)).toBeNull();
  expect(track()).toEqual(original);
  editor.redo();
  expect(track()).toEqual(recorded);
});

it('ends at a playing pattern change and on stop, without drawing across patterns', () => {
  const { editor, track, at, turn, far, monitor } = recording();
  at(2, 4);
  turn(far);
  at(2, 5, 1);
  expect(monitor.at(-1)).toBeNull();
  turn(far);
  expect(track().locks?.[0].motion).toBe(4);
  expect(track().patterns?.[0]?.locks?.some((l) => l.motion === 5)).toBe(true);
  editor.playing = false;
  expect(monitor.at(-1)).toBeNull();
});

it('a named selector holds with one unjoined point, even after REC stops', () => {
  const { editor, id, track, at } = recording();
  const row = editor.lockRows(id).find((r) => r.param === 'pos')!;
  const loc = findRow(editor.devices, row.module, row.param)!;
  editor.focusFrom({ device: editor.devices[loc.device].key, page: loc.page });
  at(0, 3);
  editor.nudgeKnob(loc.row, row.value === row.pd.min ? 1 : -1);
  at(1, 6);
  editor.setRec(false);
  at(2, 1);
  expect(track().locks?.map((l) => [l.at, l.motion, l.value])).toEqual([[0, 3, row.value === 1 ? 2 : 1]]);
  expect(motionValue(track().locks!, 16, 2)).toBe(row.value === 1 ? 2 : 1);
});

it('latches multiple controls independently while paused, restores their displaced holds after REC, and undoes one pass', () => {
  const { editor, id, track, at, turn, far, row, playing, uploads } = recording();
  const selector = editor.lockRows(id).find((r) => r.param === 'pos')!;
  const loc = findRow(editor.devices, selector.module, selector.param)!;
  editor.focusFrom({ device: editor.devices[loc.device].key, page: loc.page });
  const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
  const choice = { at: 0, module: selector.module, param: selector.param, value: selector.value, motion: 0 };
  const manual = { at: 3, module: row.module, param: row.param, value: row.value };
  const oldChoice = selector.value === 1 ? 2 : 1;
  track().locks = fixLocks([old, choice, manual, { ...old, at: 2 }, { ...choice, at: 4 }]);
  const before = structuredClone(track());
  const heard = (locks: StepLock[] | undefined, param: string, step: number, phase = 0) =>
    motionValue(locks!.filter((l) => l.param === param), 16, step, phase);

  at(1, 1);
  turn(far);
  const held = heard(track().locks, row.param, 1, 1);
  expect(held).not.toBe(row.value);
  at(1, 2);
  editor.nudgeKnob(loc.row, selector.value === selector.pd.min ? 1 : -1);
  vi.advanceTimersByTime(1000);
  expect(heard(playing(), row.param, 3)).toBe(row.value);
  expect(heard(playing(), row.param, 4)).toBe(held);
  expect(heard(playing(), selector.param, 4)).toBe(oldChoice);
  editor.recorded([{ id, loop: 0, note: { at: 2, len: 1, note: 90, vel: 100 } }]);
  at(5, 4);
  editor.setRec(false);
  for (const locks of [track().locks, playing()]) {
    expect(heard(locks, row.param, 5, 4)).toBe(held);
    expect(heard(locks, row.param, 5, 5)).toBe(row.value);
    expect(heard(locks, selector.param, 5, 4)).toBe(oldChoice);
    expect(heard(locks, selector.param, 5, 5)).toBe(selector.value);
    expect(locks).toContainEqual(manual);
  }
  expect(uploads()).toBe(0);
  const after = structuredClone(track());
  editor.undo();
  expect(track()).toEqual(before);
  editor.redo();
  expect(track()).toEqual(after);
});

it('resumes without joining across a pause, then drops the old tail on wrap but not the initial value', () => {
  const { editor, id, track, at, turn, far, row, input } = recording();
  const initial = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
  track().locks = [initial, { ...initial, at: 6 }];
  at(1, 1);
  turn(far);
  vi.advanceTimersByTime(LIVE_LOCK_MS);
  at(4, 3);
  const range = Number(input.max) - Number(input.min);
  turn(String(Number(far) + (far === input.max ? -1 : 1) * range / 100));
  at(0);
  const locks = track().locks!;
  expect(locks.map((l) => [l.at, l.motion])).toEqual([[0, 0], [1, 1], [4, 3]]);
  expect(motionValue(locks, 16, 0)).toBe(initial.value);
  expect(motionValue(locks, 16, 4, 2)).toBe(locks[1].value);
  expect(motionValue(locks, 16, 8)).toBe(locks[2].value);
  editor.showSteps([{ id, pos: 7, phase: 6, mute: false }]);
  expect(track().locks).toEqual(locks);
});

it('does not overdub across a backwards step', () => {
  const { track, at, turn, far, row } = recording();
  track().params.dir = 1;
  const old = { at: 2, module: row.module, param: row.param, value: row.value, motion: 0 };
  track().locks = [old];
  at(4, 2);
  turn(far);
  at(3, 0);
  expect(track().locks).toContainEqual(old);
  expect(track().locks).toContainEqual({ ...old, at: 4, motion: 3 });
});

it('does not revive displaced motion when a pattern is cleared during a hold', () => {
  const { editor, track, at, turn, row, far } = recording();
  track().locks = [{ at: 0, module: row.module, param: row.param, value: row.value, motion: 0 }];
  at(1);
  turn(far);
  vi.advanceTimersByTime(LIVE_LOCK_MS);
  editor.clearAllPatterns();
  at(4);
  expect(track().locks).toBeUndefined();
});

it('keeps the phases, links and overlapping manual lock received from the device', () => {
  const { editor, id, track, row } = recording();
  const manual = { at: 1, module: row.module, param: row.param, value: row.value };
  const locks = [manual, { ...manual, motion: 11, value: row.pd.min }, { ...manual, motion: 6, value: row.pd.max }];
  editor.locksFromDevice(id, locks, 1);
  expect(track().patterns?.[0]?.locks).toEqual(locks);
  expect(track().locks).toBeUndefined();
});

for (const populated of [false, true]) {
  it(`ends an overdub before loading a ${populated ? 'populated' : 'lock-free'} pattern`, () => {
    const { editor, track, row, at, turn, far } = recording();
    const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
    track().locks = [old, { ...old, at: 6 }];
    const replacement = structuredClone(editor.patch);
    const next = replacement.modules.find((m) => m.id === track().id)!;
    next.locks = populated ? [{ ...old, at: 4, value: 0.5 }] : undefined;
    const payload = encodePayload(replacement, 0);
    at(1);
    turn(far);
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    editor.loadStoredPattern(0, payload, null);
    const loaded = structuredClone(track());
    expect(track().locks ?? []).toEqual(next.locks ?? []);
    at(5);
    editor.setRec(false);
    expect(track()).toEqual(loaded);
  });
}

it('ends a dropped pattern overdub before falling back to the base pattern', () => {
  const { editor, id, track, row, at, turn, far } = recording();
  const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
  track().patterns = [{ notes: [], locks: [old, { ...old, at: 6 }] }];
  at(1, 0, 1);
  turn(far);
  vi.advanceTimersByTime(LIVE_LOCK_MS);
  const index = deviceView(editor.patch, true).patch.modules.findIndex((m) => m.id === id);
  editor.patternOpFromDevice(PATTERN_OP.drop, 1, index);
  const dropped = structuredClone(track());
  at(5, 0, 1);
  editor.setRec(false);
  expect(track()).toEqual(dropped);
  expect(track().patterns).toBeUndefined();
  expect(track().locks).toBeUndefined();
});

it('keeps an overdub running when another pattern is loaded or dropped', () => {
  const { editor, id, track, row, at, turn, far } = recording();
  const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
  track().locks = [old, { ...old, at: 4 }];
  const payload = encodePayload(editor.patch, 0);
  at(1);
  turn(far);
  vi.advanceTimersByTime(LIVE_LOCK_MS);
  editor.loadStoredPattern(1, payload, null);
  const index = deviceView(editor.patch, true).patch.modules.findIndex((m) => m.id === id);
  editor.patternOpFromDevice(PATTERN_OP.drop, 1, index);
  at(5);
  editor.setRec(false);
  expect(track().locks).not.toContainEqual({ ...old, at: 4 });
});

for (const anotherLane of [false, true]) {
  it(`deleting a recording target preserves ${anotherLane ? 'the other active lane' : 'an empty lock list'}`, () => {
    const { editor, id, track, row, at, turn, far } = recording();
    const other = editor.lockRows(id).find((r) => r.module !== row.module && r.param === 'pos')!;
    expect(other).toBeDefined();
    const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
    const choice = { at: 0, module: other.module, param: other.param, value: other.value, motion: 0 };
    track().locks = fixLocks([old, { ...old, at: 4 }, ...(anotherLane ? [choice, { ...choice, at: 4 }] : [])]);
    at(1);
    turn(far);
    if (anotherLane) {
      const loc = findRow(editor.devices, other.module, other.param)!;
      editor.focusFrom({ device: editor.devices[loc.device].key, page: loc.page });
      editor.nudgeKnob(loc.row, other.value === other.pd.min ? 1 : -1);
    }
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    editor.selectOnly([row.module]);
    expect(editor.removeSelected()).toBe(true);
    expect(editor.armedTrack).toBe(id);
    expect(editor.patch.modules.some((m) => m.id === row.module)).toBe(false);
    at(5);
    editor.setRec(false);
    expect(track().locks?.some((l) => l.module === row.module) ?? false).toBe(false);
    if (anotherLane) {
      expect(track().locks?.length).toBeGreaterThan(0);
      expect(track().locks).not.toContainEqual({ ...choice, at: 4 });
      expect(motionValue(track().locks!, 16, 5)).not.toBe(other.value);
    } else expect(track().locks).toBeUndefined();
  });
}

it('keeps a sweep through unrelated structural edits and cancels it when its track goes', () => {
  const { editor, id, track, row, at, turn, far, monitor } = recording();
  const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
  track().locks = [old, { ...old, at: 4 }];
  at(1);
  turn(far);
  vi.advanceTimersByTime(LIVE_LOCK_MS);
  expect(editor.transact(() => { editor.patch.name = 'Renamed during recording'; })).toBe(false);
  expect(editor.transact(() => { track().x += 10; })).toBe(true);
  at(5);
  expect(track().locks).not.toContainEqual({ ...old, at: 4 });
  expect(editor.transact(() => removeModule(editor.patch, id))).toBe(true);
  expect(monitor.at(-1)).toBeNull();
  expect(() => at(6)).not.toThrow();
});

for (const pause of [0, LIVE_LOCK_MS]) {
  it(`keeps the engine at the recorded value after a reload with a ${pause} ms pause`, () => {
    const engine = new Engine(48000);
    const host = new AudioHost();
    vi.spyOn(host, 'send').mockImplementation((m) => {
      if (m.t === 'patch') engine.load(structuredClone(m.patch));
      if (m.t === 'locks') engine.liveLocks(structuredClone(m));
    });
    const { editor, id, track, row, at, turn } = recording(host);
    const old = { at: 0, module: row.module, param: row.param, value: 0.2, motion: 0 };
    const manual = { at: 3, module: row.module, param: row.param, value: 0.4 };
    track().locks = fixLocks([old, { ...old, at: 4 }, manual]);
    host.setPatch(editor.patch);
    engine.tempoGlobal = 120;
    engine.transport(true);
    const render = (samples: number) => engine.render(new Float32Array(samples), new Float32Array(samples));
    const heard = () => engine.parameterValues().find((m) => m.id === row.module)!.params[row.param];
    render(6000);
    expect(heard()).toBeCloseTo(0.2, 2);
    at(1);
    turn('0.8');
    render(128);
    expect(heard()).toBeCloseTo(0.8, 2);
    vi.advanceTimersByTime(pause);
    const saved = structuredClone(track().locks);
    expect(editor.transact(() => addModule(editor.patch, DEFS.const, 0, 0))).toBe(true);
    expect(track().locks).toEqual(saved);
    render(1000);
    expect(heard()).toBeCloseTo(0.8, 2);
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    render(12000);
    expect(heard()).toBeCloseTo(0.4, 2);
    render(6000);
    expect(heard()).toBeCloseTo(0.8, 2);
    expect(track().locks).toContainEqual(manual);
    expect(track().locks).toContainEqual({ ...old, at: 4 });
    editor.showSteps([{ id, pos: 5, phase: 0, mute: false }]);
    editor.setRec(false);
  });
}

for (const continued of [false, true]) for (const gesture of [false, true]) {
  it(`orders recording, ${gesture ? 'gesture' : 'structural edit'}, and continued recording (${continued})`, () => {
    const { editor, track, row, at, turn, far } = recording();
    const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
    track().locks = [old, { ...old, at: 6 }];
    const original = structuredClone(track());
    at(1);
    turn(far);
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    const recorded = structuredClone(track());
    if (gesture) {
      editor.touch();
      track().x += 20;
      editor.endGesture();
    } else editor.transact(() => { track().x += 20; });
    const edited = structuredClone(track());
    if (continued) at(4);
    editor.setRec(false);
    const final = structuredClone(track());
    if (continued) { editor.undo(); expect(track()).toEqual(edited); }
    editor.undo(); expect(track()).toEqual(recorded);
    editor.undo(); expect(track()).toEqual(original);
    editor.redo(); expect(track()).toEqual(recorded);
    editor.redo(); expect(track()).toEqual(edited);
    if (continued) { editor.redo(); expect(track()).toEqual(final); }
  });
}

for (const device of [false, true]) {
  it(`preserves the source tail on immediate ${device ? 'device' : 'browser'} selection`, () => {
    const { editor, track, row, at, turn, far } = recording();
    const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
    track().locks = [old, { ...old, at: 6 }];
    at(1);
    turn(far);
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    const saved = structuredClone(track().locks);
    if (device) editor.patternFromDevice(1, 0);
    else editor.selectPattern(1);
    at(2, 0, 1);
    editor.setRec(false);
    expect(track().locks).toEqual(saved);
    expect(track().locks).toContainEqual({ ...old, at: 6 });
  });
}

it('keeps recording on same-pattern selection and through a queued switch until wrap', () => {
  const { editor, track, row, at, turn, far } = recording();
  const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
  track().locks = [old, { ...old, at: 3 }, { ...old, at: 6 }];
  track().patterns = [{ notes: [] }];
  at(1);
  turn(far);
  editor.selectPattern(0);
  at(4);
  expect(track().locks).not.toContainEqual({ ...old, at: 3 });
  editor.selectPattern(1);
  at(5);
  expect(track().locks).toContainEqual({ ...old, at: 6 });
  at(0, 0, 1);
  expect(track().locks).not.toContainEqual({ ...old, at: 6 });
});

for (const device of [false, true]) for (const wrap of [false, true]) {
  it(`keeps overdubbing through ${device ? 'device' : 'browser'} song departure until ${wrap ? 'wrap' : 'stop'}`, () => {
    const { editor, id, track, row, at, turn, far, playing } = recording();
    const old = { at: 0, module: row.module, param: row.param, value: row.value, motion: 0 };
    track().locks = [old, { ...old, at: 3 }, { ...old, at: 6 }];
    editor.selectPattern(1);
    editor.setSong(0, [{ pat: 0, times: 1, shift: 0 }]);
    editor.selectSong(1);
    at(1);
    turn(far);
    const held = track().locks!.find((l) => l.at === 1)!.value;
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    if (device) editor.patternFromDevice(1, 0);
    else editor.selectSong(0);
    editor.showSteps([{ id, pos: 4, phase: 0, mute: false }], {
      pattern: 1, song: 0, tracks: [{ id, pat: 0, queued: 1, entry: -1 }],
    });
    expect(track().locks).not.toContainEqual({ ...old, at: 3 });
    expect(motionValue(playing()!, 16, 4)).toBe(held);
    if (wrap) at(0, 0, 1);
    else editor.playing = false;
    editor.setRec(false);
    expect(motionValue(track().locks!, 16, 4)).toBe(held);
    if (wrap) {
      expect(track().locks).not.toContainEqual({ ...old, at: 6 });
      expect(motionValue(track().locks!, 16, 6)).toBe(held);
    } else {
      expect(track().locks).toContainEqual({ ...old, at: 6 });
      expect(motionValue(track().locks!, 16, 4, 1)).toBe(old.value);
    }
  });
}

for (const entry of ['slider', 'parameter', 'shape', 'device'] as const) {
  it(`suppresses and replaces newly exposed motion through ${entry} length changes`, () => {
    const host = new AudioHost();
    let audible: StepLock[] | undefined;
    vi.spyOn(host, 'send').mockImplementation((m) => {
      if (m.t === 'locks') audible = m.locks;
    });
    const { editor, id, track, row, at, turn } = recording(host);
    track().params.len = 16;
    const old = { at: 20, module: row.module, param: row.param, value: 0.2, motion: 0 };
    track().locks = [{ ...old, at: 0 }, old, { ...old, at: 28 }];
    at(1);
    turn('0.8');
    vi.advanceTimersByTime(LIVE_LOCK_MS);
    if (entry === 'slider') {
      const slider = document.querySelector<HTMLInputElement>(`[data-mod="${id}"][data-param="len"] input[type=range]`)!;
      slider.value = '32';
      slider.dispatchEvent(new Event('input', { bubbles: true }));
    } else if (entry === 'parameter') editor.setParam(id, 'len', 32);
    else if (entry === 'shape') editor.setPatternShape(id, 0, { len: 32 });
    else {
      const index = deviceView(editor.patch, true).patch.modules.findIndex((m) => m.id === id);
      editor.patternOpFromDevice(PATTERN_OP.track, 0, index, 32 | ((track().params.rate + 1) << 8));
    }
    expect(audible).toBeDefined();
    expect(audible).not.toContainEqual(old);
    expect(track().locks).toContainEqual(old);
    at(21);
    editor.setRec(false);
    expect(track().locks).not.toContainEqual(old);
    expect(motionValue(track().locks!, 32, 21)).toBeCloseTo(0.8);
    expect(track().locks).toContainEqual({ ...old, at: 28 });
  });
}
