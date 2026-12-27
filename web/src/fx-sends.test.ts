// SPDX-License-Identifier: GPL-3.0-only
// Per-voice FX sends (#1788, fx-sends.ts) and the FX drawer's send mode (fx-drawer.ts setSendMode): which voices each
// multi-voice engine sends from, what send mode wires (D-1346 in send mode), that a send bus at 0 plays sample for sample
// as without it in both engines (the browser's and engine.c as wasm), that the instrument keeps its structure and its
// presets, that insert mode and removing the drawer give the patch back, and that a send-mode patch reads back from the
// FM-1 in send mode. The FM-1's side: the emulator scenario sendGated808.
import { beforeAll, describe, expect, it } from 'vitest';
import { assembliesOf, assemblyById, drawerOf, effectsOf, findRef, fixAssemblies, parentOf, targetsOf, type AssemblyInst } from './assembly';
import { browserLibrary } from './assembly-match';
import { applyPreset, currentValues } from './device-presets';
import { Engine } from './engine';
import { Fm1Engine } from './fm1-engine';
import { Fm1Bridge } from './fm1-engine-host';
import { addDrawer, catalogEffectDef, chainIns, chainOuts, EFFECT_CATALOG, insertEffect, removeDrawer, removeEffect, sendMode, setSendMode } from './fx-drawer';
import { SENDS_HEAD, sendSources } from './fx-sends';
import { DEFS } from './modules';
import { devicesOf } from './pages';
import { validatePatch, type Patch } from './patch';
import { readFromFm1 } from './patch-reader';
import { parseBinary } from './bin-parse';
import { cablesGrouped, deviceBudget, encodePatch, layout, withPatchCapacity } from './patchbin';
import { FM1_PRESETS } from './presets';
import { defStructure, rowOrder, structureOf } from './structure';
import { fm1EngineWasm } from './test-engine-wasm';

const SR = 48000;
const BLOCK = 128;
let wasm: WebAssembly.Module;
beforeAll(async () => {
  wasm = new WebAssembly.Module(await fm1EngineWasm());
}, 120_000);

/** a factory patch and its instrument (the top-level card that is no drawer or effect) */
function factory(name: string): { p: Patch; inst: AssemblyInst } {
  const p = FM1_PRESETS[name]();
  return { p, inst: assembliesOf(p).find((a) => !parentOf(p, a.id) && !a.drawer && !a.chain)! };
}
/** the instrument's drawer (made when it has none), emptied, in send mode, holding `effects` (Library names) */
function sending(p: Patch, inst: AssemblyInst, effects: string[] = []): AssemblyInst {
  const d = drawerOf(p, inst.id) ?? addDrawer(p, inst.id);
  for (const e of effectsOf(p, d)) removeEffect(p, e.id);
  setSendMode(p, d, true);
  for (const name of effects) insertEffect(p, d, { def: catalogEffectDef(EFFECT_CATALOG.find((e) => e.name === name)!) });
  return d;
}
/** an instrument's send row of a voice */
const sendRow = (p: Patch, inst: AssemblyInst, voice: string) => {
  const bus = drawerOf(p, inst.id)!.drawer!.send!;
  return inst.params.find((r) => bus.includes(r.module) && r.label === voice)!;
};
const setSend = (p: Patch, inst: AssemblyInst, voice: string, v: number): void => {
  const r = sendRow(p, inst, voice);
  p.modules.find((m) => m.id === r.module)!.params[r.param] = v;
};
const typeOf = (p: Patch, id: number): string => p.modules.find((m) => m.id === id)!.type;
/** the note of a Drum map row named `row` in the patch */
function rowNote(p: Patch, row: string): number {
  const map = p.modules.find((m) => m.type === 'drummap' && m.names?.some((n) => n.toLowerCase() === row))!;
  return map.params[`n${map.names!.findIndex((n) => n.toLowerCase() === row) + 1}`];
}
/** `secs` of the left channel from either engine, `note` struck at the top, the transport stopped */
function render(p: Patch, fm1: boolean, note: number, secs: number): Float32Array {
  let block: (l: Float32Array, r: Float32Array) => void;
  if (fm1) {
    const e = new Fm1Engine(wasm, SR);
    expect(e.apply(new Fm1Bridge().load(p))).toBe(0);
    e.hear({ t: 'on', note, vel: 100 });
    block = (l, r) => e.render(l, r);
  } else {
    const e = new Engine(SR);
    e.load(p);
    e.noteOn(note, 100 / 127);
    block = (l, r) => e.render(l, r);
  }
  const n = Math.ceil((SR * secs) / BLOCK) * BLOCK, out = new Float32Array(n), l = new Float32Array(BLOCK), r = new Float32Array(BLOCK);
  for (let at = 0; at < n; at += BLOCK) {
    block(l, r);
    out.set(l, at);
  }
  return out;
}
const same = (a: Float32Array, b: Float32Array): boolean => a.length === b.length && a.every((v, i) => Object.is(v, b[i]));
const energy = (x: Float32Array, from: number, to: number): number => x.slice(Math.round(from * SR), Math.round(to * SR)).reduce((s, v) => s + v * v, 0);

describe('the voices sends take (sendSources)', () => {
  it.each([
    ['Verona Drum 1', ['kick', 'drum 1', 'drum 2', 'multi', 'snare', 'hi hat 1', 'hi hat 2', 'clap']],
    ['909 Kit', ['kick', 'snare', 'low tom', 'mid tom', 'high tom', 'rim', 'clap', 'hihat', 'open hat', 'crash', 'ride']],
    ['808 Kit', ['bass drum', 'snare drum', 'hand clap', 'hihats', 'low tom', 'rim shot', 'cow bell', 'mid tom', 'hi tom', 'cymbal']],
    ['8 Lire', ['voice 1', 'voice 2', 'voice 3', 'voice 4', 'voice 5', 'voice 6', 'voice 7', 'voice 8']],
    ['Elvira 2', ['voice 1', 'voice 2', 'voice 3', 'voice 4']],
    ['Meridian 8', ['1 dot', '2 dual', '3 sys', '4 plast', '5 cympath', '6 cyrinx', '7 larynx', '8 bacid']],
    ['Scrounge', ['voice 1', 'voice 2', 'voice 3', 'voice 4', 'voice 5']],
  ])('%s: one per voice card, in card order', (name, voices) => {
    const { p, inst } = factory(name);
    expect(sendSources(p, inst).map((s) => s.label)).toEqual(voices);
  });

  it('takes a voice before its pan (Verona Drum 1, Scrounge), the 808 Kit\'s clap / maracas switch once, never the shared metal or the 909\'s accent', () => {
    for (const name of ['Verona Drum 1', 'Scrounge']) {
      const { p, inst } = factory(name);
      expect(sendSources(p, inst).every((s) => typeOf(p, s.from.module) !== 'pan'), name).toBe(true);
    }
    const kit = factory('808 Kit');
    const clap = sendSources(kit.p, kit.inst).find((s) => s.label === 'hand clap')!;
    expect(typeOf(kit.p, clap.from.module)).toBe('select');
  });

  it('finds none in a synth: its oscillator mixer is no card of voices', () => {
    for (const name of ['Monolith D', 'Oracle V', 'Shush 101']) {
      const { p, inst } = factory(name);
      expect(sendSources(p, inst), name).toEqual([]);
    }
  });
});

describe('send mode (setSendMode)', () => {
  it('gives the card a send row per voice under "sends", its send output, two more FM-1 pages; its structure and presets stay', () => {
    const { p, inst } = factory('Verona Drum 1');
    const structure = structureOf(p, inst), rows = rowOrder(p, inst), values = currentValues(p, inst);
    const pages = devicesOf(p, DEFS).find((d) => d.key === `a${inst.id}`)!.pages.length;
    const d = sending(p, inst);
    expect(sendMode(d)).toBe(true);
    const sends = inst.params.filter((r) => d.drawer!.send!.includes(r.module));
    expect(sends.map((r) => r.label)).toEqual(sendSources(p, inst).map((s) => s.label));
    expect(sends[0]).toMatchObject({ head: SENDS_HEAD, col: true });
    expect(d.drawer!.send!.map((id) => typeOf(p, id))).toEqual(['mixer', 'mixer']);
    expect(sends.every((r) => p.modules.find((m) => m.id === r.module)!.params[r.param] === 0)).toBe(true);
    expect(findRef(inst, 'out', d.drawer!.send![0], 'out')?.label).toBe('send');
    expect(devicesOf(p, DEFS).find((d2) => d2.key === `a${inst.id}`)!.pages.length).toBe(pages + 2);
    expect(structureOf(p, inst)).toBe(structure);
    expect(rowOrder(p, inst)).toEqual(rows);
    // a preset sets the instrument's own rows and never a send
    setSend(p, inst, 'snare', 0.7);
    expect(applyPreset(p, inst, { structure, name: 'x', values: values.map((v) => v) })).toBe(true);
    expect(p.modules.find((m) => m.id === sendRow(p, inst, 'snare').module)!.params[sendRow(p, inst, 'snare').param]).toBe(0.7);
  });

  it('wires a stereo instrument: the bus into the first effect, the return beside the dry sound into the Output\'s l and r; effects fully wet', () => {
    const { p, inst } = factory('Verona Drum 1');
    const d = sending(p, inst, ['Gated reverb']);
    const [gr] = effectsOf(p, d);
    const out = p.modules.find((m) => m.type === 'output')!;
    const bus = d.drawer!.send!;
    const into = [...chainIns(gr, 0), ...chainIns(gr, 1)];
    const feeds = p.cables.filter((c) => into.some((t) => t.module === c.to.module && t.port === c.to.port) && !effectsOf(p, d).some((e) => e.modules.includes(c.from.module)));
    expect(feeds.length).toBeGreaterThan(0);
    expect(feeds.every((c) => bus.includes(c.from.module))).toBe(true);
    const ret = (ch: 0 | 1) => [...new Set(p.cables.filter((c) => chainOuts(gr, ch).some((t) => t.module === c.from.module && t.port === c.from.port) && c.to.module === out.id).map((c) => c.to.port))];
    expect(ret(0)).toContain('l');
    expect(ret(1)).toContain('r');
    const taps = d.drawer!.taps!;
    for (const [ch, port] of [[0, 'l'], [1, 'r']] as const)
      expect(p.cables.some((c) => targetsOf(findRef(inst, 'out', taps[ch].module, taps[ch].port)!).some((t) => t.module === c.from.module && t.port === c.from.port) && c.to.module === out.id && c.to.port === port), `dry ${port}`).toBe(true);
    const mix = gr.params.find((r) => r.label === 'mix')!;
    expect(p.modules.find((m) => m.id === mix.module)!.params[mix.param]).toBe(1);
  });

  it('gives a mono instrument a mono return beside its dry sound on the Output\'s l (the 808 Kit: grouped cables stay, it fits)', () => {
    const { p, inst } = factory('808 Kit');
    const d = sending(p, inst, ['Gated reverb']);
    const out = p.modules.find((m) => m.type === 'output')!;
    expect(p.cables.some((c) => c.to.module === out.id && c.to.port === 'r')).toBe(false);
    const [gr] = effectsOf(p, d);
    for (const ch of [0, 1] as const)
      expect([...new Set(p.cables.filter((c) => c.to.module === out.id && chainOuts(gr, ch).some((t) => t.module === c.from.module && t.port === c.from.port)).map((c) => c.to.port))]).toEqual(['l']);
    const l = layout(p);
    expect(cablesGrouped(l.p, l.v)).toBe(true);
    expect(deviceBudget(p).fits).toBe(true);
  });

  it('back in insert mode the cables are as before; an empty drawer removed leaves the patch as it was', () => {
    const { p, inst } = factory('909 Kit');
    const before = structuredClone(p);
    const d = drawerOf(p, inst.id)!;
    setSendMode(p, d, true);
    setSendMode(p, d, false);
    const key = (q: Patch) => q.cables.map((c) => `${c.from.module}.${c.from.port}>${c.to.module}.${c.to.port}${c.side ?? ''}`).sort();
    expect(key(p)).toEqual(key(before));
    expect(p.modules.map((m) => m.id)).toEqual(before.modules.map((m) => m.id));
    expect(assemblyById(p, inst.id)!.params).toEqual(assemblyById(before, inst.id)!.params);
    const v = factory('Verona Drum 1');
    const plain = structuredClone(v.p);
    const vd = addDrawer(v.p, v.inst.id);
    setSendMode(v.p, vd, true);
    removeDrawer(v.p, vd.id);
    expect(v.p.cables).toEqual(plain.cables);
    expect(v.p.modules).toEqual(plain.modules);
    expect(v.p.assemblies).toEqual(plain.assemblies);
  });

  it('is saved with the patch; a send bus that is not the instrument\'s Mixer 4s is dropped on open', () => {
    const { p, inst } = factory('Verona Drum 1');
    const d = sending(p, inst, ['Reverb']);
    const back = validatePatch(JSON.parse(JSON.stringify(p)), DEFS);
    expect(assemblyById(back, d.id)!.drawer!.send).toEqual(d.drawer!.send);
    const bad = JSON.parse(JSON.stringify(p)) as Patch;
    assemblyById(bad, d.id)!.drawer!.send = [p.modules.find((m) => m.type === 'output')!.id];
    expect(fixAssemblies(bad, DEFS).join(' ')).toContain('back in insert mode');
    expect(assemblyById(bad, d.id)!.drawer!.send).toBeUndefined();
  });

  it('reads back from the FM-1 in send mode: the drawer\'s send bus found again, what plays the same', () => {
    const { p, inst } = factory('808 Kit');
    sending(p, inst, ['Gated reverb']);
    setSend(p, inst, 'snare drum', 0.8);
    const src = validatePatch(structuredClone(p), DEFS);
    const bin = encodePatch(src, true);
    const r = readFromFm1(bin, { name: src.name, library: browserLibrary() })!;
    const card = assembliesOf(r.patch).find((a) => !parentOf(r.patch, a.id) && a.name === inst.name)!;
    const d = drawerOf(r.patch, card.id)!;
    expect(sendMode(d)).toBe(true);
    expect(d.drawer!.send!.map((id) => typeOf(r.patch, id))).toEqual(['mixer', 'mixer', 'mixer']);
    const sound = (b: Uint8Array) => { const x = parseBinary(b)!; return JSON.stringify([x.modules, x.cables]); };
    expect(sound(encodePatch(r.patch, true))).toBe(sound(bin));
  });

  it('holds a wet Library effect as its kernel alone (no wet-wrap helpers, one jack in and out); back in insert mode it has its wet wrap again', () => {
    const { p, inst } = factory('Verona Drum 1');
    const d = sending(p, inst, ['Gated reverb', 'Echo']);
    const entry = (name: string) => EFFECT_CATALOG.find((e) => e.name === name)!;
    for (const [k, e] of effectsOf(p, d).entries()) {
      const name = k ? 'Echo' : 'Gated reverb';
      expect(e.modules, name).toEqual([]);
      expect(e.chain, name).toEqual({ ins: [0, 0], outs: [0, 0] });
      expect(structureOf(p, e), name).toBe(defStructure(catalogEffectDef(entry(name), { send: true })));
    }
    const echoMix = effectsOf(p, d)[1].params.find((r) => r.label === 'echo mix')!;
    expect(p.modules.find((m) => m.id === echoMix.module)!.params[echoMix.param]).toBe(1);
    setSendMode(p, d, false);
    for (const [k, e] of effectsOf(p, d).entries()) {
      const name = k ? 'Echo' : 'Gated reverb';
      expect(e.chain!.helpers!.map((id) => typeOf(p, id)), name).toEqual(['scale', 'scale', 'math', 'math']);
      expect(structureOf(p, e), name).toBe(defStructure(catalogEffectDef(entry(name))));
    }
  });

  it('saves the wet wrap\'s bytes and cables: the 909 Kit with an Echo send fits the FM-1 (the 1.39 form passed its 255 cables)', () => {
    const { p, inst } = factory('909 Kit');
    const d = sending(p, inst, ['Echo']);
    for (const id of d.drawer!.send!) for (const k of ['l1', 'l2', 'l3', 'l4']) p.modules.find((m) => m.id === id)!.params[k] = 0.5;
    const old = structuredClone(p), od = drawerOf(old, inst.id)!;
    removeEffect(old, effectsOf(old, od)[0].id);
    insertEffect(old, od, { def: catalogEffectDef(EFFECT_CATALOG.find((e) => e.name === 'Echo')!), asIs: true });
    withPatchCapacity(false, () => {
      expect(deviceBudget(p).fits).toBe(true);
      expect(deviceBudget(old).over.map((o) => o.key)).toEqual(['cables']);
    });
    const current = deviceBudget(p), wrapped = deviceBudget(old);
    expect(current.fits).toBe(true);
    expect(wrapped.fits).toBe(true);
    for (const key of ['cables', 'bytes']) {
      expect(current.items.find((i) => i.key === key)!.used, key).toBeLessThan(wrapped.items.find((i) => i.key === key)!.used);
    }
  });
});

describe('what send mode plays, in both engines', () => {
  it.each([false, true])('the 808 Kit (FM-1 engine: %s): sends at 0 play as the drawer did not; the snare\'s send adds its gated reverb, the kick\'s sound stays', (fm1) => {
    const { p: dry, inst: dryInst } = factory('808 Kit');
    const d0 = drawerOf(dry, dryInst.id)!;
    for (const e of effectsOf(dry, d0)) removeEffect(dry, e.id);
    const off = structuredClone(dry);
    const offInst = assemblyById(off, dryInst.id)!;
    sending(off, offInst, ['Gated reverb']);
    const snare = rowNote(dry, 'sd'), kick = rowNote(dry, 'bd');
    expect(same(render(off, fm1, snare, 0.5), render(dry, fm1, snare, 0.5))).toBe(true);
    const on = structuredClone(off);
    setSend(on, assemblyById(on, dryInst.id)!, 'snare drum', 1);
    expect(same(render(on, fm1, kick, 0.5), render(off, fm1, kick, 0.5))).toBe(true);
    const wet = render(on, fm1, snare, 0.6), plain = render(off, fm1, snare, 0.6);
    expect(energy(wet, 0.05, 0.25)).toBeGreaterThan(energy(plain, 0.05, 0.25) * 1.2);
  }, 120_000);

  it.each([false, true])('Verona Drum 1 (FM-1 engine: %s): the Gated reverb\'s kernel alone returns what its 1.39 wet wrap returned beside a stereo sound', (fm1) => {
    const { p, inst } = factory('Verona Drum 1');
    const d = sending(p, inst, ['Gated reverb']);
    setSend(p, inst, 'snare', 1);
    const old = structuredClone(p), od = drawerOf(old, inst.id)!;
    removeEffect(old, effectsOf(old, od)[0].id);
    insertEffect(old, od, { def: catalogEffectDef(EFFECT_CATALOG.find((e) => e.name === 'Gated reverb')!), asIs: true });
    expect(effectsOf(old, od)[0].chain!.helpers).toHaveLength(4);
    expect(effectsOf(p, d)[0].chain!.helpers).toBeUndefined();
    const snare = rowNote(p, 'snare');
    const a = render(p, fm1, snare, 0.6), b = render(old, fm1, snare, 0.6);
    expect(energy(a, 0.05, 0.25)).toBeGreaterThan(0);
    expect(a.reduce((m, v, i) => Math.max(m, Math.abs(v - b[i])), 0)).toBeLessThan(1e-3);
  }, 120_000);
});
