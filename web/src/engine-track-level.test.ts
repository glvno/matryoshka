// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { BLOCK, Engine } from './engine';
import { DEFS } from './modules';
import { addModule, emptyPatch, type ModuleInst } from './patch';

function rig() {
  const p = emptyPatch('Track levels');
  const add = (type: string) => addModule(p, DEFS[type], 0, 0);
  add('fm1');
  const a = add('steps'), b = add('steps'), out = add('output');
  out.params.level = 1;
  for (const t of [a, b]) t.notes = [{ at: 0, len: 4, note: 60, vel: 127 }];
  const wire = (from: ModuleInst, output: string, to: ModuleInst, input: string, gain?: number, offset?: number) => {
    p.cables.push({ from: { module: from.id, port: output }, to: { module: to.id, port: input }, gain, offset });
  };
  const engine = new Engine(48000);
  const play = () => { engine.load(p); engine.transport(true); };
  const block = (left: number, right: number) => {
    const l = new Float32Array(BLOCK), r = new Float32Array(BLOCK);
    engine.render(l, r);
    expect(l[BLOCK - 1]).toBeCloseTo(left, 6);
    expect(r[BLOCK - 1]).toBeCloseTo(right, 6);
    return { l, r };
  };
  return { a, b, out, add, wire, engine, play, block };
}

it('defaults to unity, loads zero and restores each output independently while notes are held', () => {
  const { a, b, out, wire, engine, play, block } = rig();
  wire(a, 'vel', out, 'l');
  wire(b, 'vel', out, 'r');
  b.trackLevel = 0;
  play();
  block(1, 0);
  engine.setTrackLevel(b.id, 37);
  block(1, 0.37);
  engine.setTrackLevel(a.id, 0);
  const { l } = block(0, 0.37);
  expect(l[BLOCK / 2 - 1]).toBeCloseTo(0.5, 6);
  engine.setTrackLevel(a.id, 100);
  block(1, 0.37);
  play();
  block(1, 0);
});

it('scales both halves of each send once before the shared stereo bus, leaving cable offsets alone', () => {
  const { a, b, out, add, wire, engine, play, block } = rig();
  const center = add('pan'), right = add('pan'), bus = add('mixer');
  right.params.pan = 1;
  bus.stereo = true;
  bus.params.l1 = bus.params.l2 = 1;
  wire(a, 'vel', center, 'in');
  wire(b, 'vel', right, 'in');
  wire(center, 'l', bus, 'in1', 0.5, 0.125);
  wire(right, 'l', bus, 'in2', 0.25);
  wire(bus, 'out', out, 'l');
  a.trackLevel = 50;
  play();
  const half = 0.125 + Math.SQRT1_2 * 0.25;
  block(half, half + 0.25);
  engine.setTrackLevel(a.id, 0);
  block(0.125, 0.375);
  engine.setTrackLevel(b.id, 0);
  engine.setTrackLevel(a.id, 100);
  const full = 0.125 + Math.SQRT1_2 * 0.5;
  block(full, full);
});

it('fades Attenuverters feeding a shared Mixer 4 but leaves a separate VCA control alone', () => {
  function render(level: number, connected = true) {
    const { a, b, out, add, wire, engine, play } = rig();
    const bus = add('mixer'), cv = add('scale'), vca = add('vca');
    a.trackLevel = level;
    for (const t of [a, b]) {
      const osc = add('osc'), scale = add('scale');
      osc.params.level = 0.25;
      wire(t, 'pitch', osc, 'pitch');
      wire(osc, 'out', scale, 'in');
      if (t === b || connected) wire(scale, 'out', bus, t === a ? 'in1' : 'in2');
      if (t === b) wire(osc, 'out', vca, 'in');
    }
    wire(a, 'vel', cv, 'in');
    wire(cv, 'out', vca, 'cv');
    wire(bus, 'out', out, 'l');
    wire(vca, 'out', out, 'r');
    play();
    const l = new Float32Array(BLOCK), r = new Float32Array(BLOCK);
    engine.render(l, r);
    return { l, r };
  }
  const full = render(100), muted = render(0), unplugged = render(100, false);
  expect(muted.l).toEqual(unplugged.l);
  expect(muted.l).not.toEqual(full.l);
  expect(muted.r).toEqual(full.r);
  expect(Math.max(...muted.l)).toBeGreaterThan(0);
  expect(Math.max(...muted.r)).toBeGreaterThan(0);
});

it('fades a dry tap and its return once without fading the return’s offset', () => {
  const { a, out, add, wire, engine, play, block } = rig();
  const dry = add('mixer'), wet = add('mixer');
  dry.params.l1 = wet.params.l1 = 1;
  wire(a, 'vel', dry, 'in1');
  wire(dry, 'out', out, 'l');
  wire(dry, 'out', wet, 'in1', 0.5, 0.125);
  wire(wet, 'out', out, 'r');
  a.trackLevel = 50;
  play();
  block(0.5, 0.375);
  engine.setTrackLevel(a.id, 0);
  block(0, 0.125);
});
