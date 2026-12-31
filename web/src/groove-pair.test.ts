// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it, onTestFinished } from 'vitest';
import { armView } from './arm';
import { allModules, assembliesOf, bypassAssembly, drawerOf, effectsOf, outputDrawer, parentOf } from './assembly';
import { cpuSettings } from './cpu';
import { FACTORY_COMPRESSOR_PARAMS } from './factory-compressor';
import { canFitGroup, instruments, solveGroup, solvePair, type PairResult, type PartChoice } from './groove-pair';
import { browserLibrary } from './assembly-match';
import { readFromFm1 } from './patch-reader';
import { keyFeed } from './key-routing';
import { DEFS } from './modules';
import { devicesOf } from './pages';
import { validatePatch, type Patch } from './patch';
import { DEVICE, deviceBudget, encodePatch, layout, setPatchCapacity, withPatchCapacity } from './patchbin';

const fixedLines = <T>(read: () => T) => withPatchCapacity(true, read, true, false, true, true, undefined, false);

function legacy() {
  setPatchCapacity(false);
  onTestFinished(() => setPatchCapacity(true));
}

const choice = (name: string, minVoices = 1, keepFx = false): PartChoice => ({ name, minVoices, keepFx });
const topLevel = (p: Patch) => assembliesOf(p).filter(a => !a.drawer && !parentOf(p, a.id));
const cards = (p: Patch) => topLevel(p).filter(a => !a.chain);
const sharedEffects = (p: Patch) => topLevel(p).filter(a => a.chain).map(a => a.label);
const tracks = (p: Patch) => p.modules.filter(m => m.type === 'steps');

/** The saved editor patch must still fit, without a pattern store or sacrificing preset names. */
function reopen(result: PairResult, switches: string[] = [], count = 2): Patch {
  expect(result.reasons).toEqual([]);
  const p = validatePatch(JSON.parse(JSON.stringify(result.patch)), DEFS);
  const budget = deviceBudget(p, 1), w = layout(p), binary = encodePatch(p, false, 0, 1);
  expect(budget.playbackLines.wtSine).toBe(false);
  expect(budget.fits).toBe(true);
  const enabled = p.modules.filter(m => switches.includes(m.type));
  for (const m of enabled) {
    expect(m.bypass).toBe(true);
    delete m.bypass;
  }
  const active = enabled.length ? deviceBudget(p, 1) : budget;
  expect(active.fits).toBe(true);
  expect(active.playbackLines.wtSine).toBe(false);
  expect(result.cpu).toBeCloseTo(100 * Math.max(budget.cpu.use, active.cpu.use));
  for (const m of enabled) m.bypass = true;
  expect(binary.length + w.reserve).toBeLessThanOrEqual(DEVICE.bytes);
  expect(result.free).toBe(DEVICE.bytes - Math.max(binary.length + w.reserve, budget.items.find(i => i.key === 'bytes')!.used));
  expect(result.room).toBe(result.cpu <= 90 && result.free >= 256);
  expect(tracks(p)).toHaveLength(count);
  for (const t of tracks(p)) {
    expect(t.notes?.length).toBeGreaterThan(0);
    expect(t.params.len).toBe(16);
    expect(keyFeed(p, t)?.type).toBe('fm1');
  }
  return p;
}

describe('one to four tracks on one FM-1', () => {
  it.each(['Light Kit', '808 Core', '909 Core', 'Verona Core'])('rebuilds the %s card and its preset rows from a bank slot', name => {
    const p = solveGroup([choice(name)]).patch!;
    const bin = encodePatch(p, false, 0, 1);
    const read = readFromFm1(bin, { name: p.name, library: browserLibrary() });
    expect(read?.exact).toBe(true);
    expect(cards(read!.patch)[0].children?.length).toBeGreaterThan(0);
  });
  it('keeps the wavetable on two cores by borrowing spare delay memory when supported', () => {
    const p = reopen(solveGroup([choice('Vernon 100', 1, true)]), [], 1);
    // The longer delay leaves room for the tables on one core but not on two.
    p.modules.find(m => m.type === 'delay')!.params.length = 2200;
    const budget = deviceBudget(p, 1);
    expect(budget.fits).toBe(true);
    expect(budget.lines.wtSine).toBe(false);
    expect(budget.playbackLines.wtSine).toBe(false);
    expect(fixedLines(() => deviceBudget(p, 1).playbackLines.wtSine)).toBe(true);
  });
  it('plays a single kit through its own Steps and Arp, with no second instrument or shared effects', () => {
    const parts = [{ ...choice('909 Kit', 1, true), arp: true, sidechainOut: true }];
    expect(canFitGroup(parts)).toBe(true);
    const p = reopen(solveGroup(parts), ['arp', 'nout'], 1);
    expect(cards(p).map(a => a.label)).toEqual(['909 Kit']);
    expect(drawerOf(p, cards(p)[0].id)).toBeDefined();
    expect(outputDrawer(p)).toBeUndefined();
    const arp = p.modules.find(m => m.type === 'arp')!;
    expect(keyFeed(p, arp)?.id).toBe(tracks(p)[0].id);
    for (const map of p.modules.filter(m => m.type === 'drummap')) expect(keyFeed(p, map)?.id).toBe(arp.id);
  });

  it('routes the kick and the third track’s requested players and receiver independently', () => {
    const parts = [{ ...choice('Light Kit'), sidechainOut: true }, choice('Mono Lead'),
      { ...choice('Basic Poly', 3), sidechainIn: true, arp: true, harmony: true }];
    expect(canFitGroup(parts)).toBe(true);
    const result = solveGroup(parts);
    const p = reopen(result, ['arp', 'harm', 'nout', 'dyn'], 3);
    expect(result.voices[2]).toBeGreaterThanOrEqual(3);
    const [beat, bass, keys] = tracks(p);
    const [kit, lead, poly] = cards(p);
    const alloc = (card: typeof lead) => p.modules.find(m => m.type === 'alloc' && allModules(p, card).includes(m.id))!;
    expect(keyFeed(p, p.modules.find(m => m.type === 'drummap')!)?.id).toBe(beat.id);
    expect(keyFeed(p, alloc(lead))?.id).toBe(bass.id);
    const arp = keyFeed(p, alloc(poly))!, harm = keyFeed(p, arp)!;
    expect([arp.type, harm.type, keyFeed(p, harm)?.id]).toEqual(['arp', 'harm', keys.id]);
    expect(drawerOf(p, kit.id)).toBeUndefined();
    expect(drawerOf(p, lead.id)).toBeUndefined();
    expect(effectsOf(p, drawerOf(p, poly.id)!)[0].label).toBe('Compressor');
  });

  it('distinguishes non-adjacent duplicates and arms the last of four tracks by itself', () => {
    const mono = choice('Mono Lead');
    const parts = [mono, { ...choice('Basic Poly'), arp: true }, { ...mono, harmony: true },
      { ...mono, sidechainIn: true, arp: true }];
    expect(canFitGroup(parts)).toBe(true);
    const p = reopen(solveGroup(parts), ['arp', 'harm', 'dyn'], 4);
    expect(cards(p).map(a => a.label)).toEqual(['Mono Lead', 'Basic Poly', 'Mono Lead 2', 'Mono Lead 3']);
    expect(new Set(tracks(p).map(t => t.name)).size).toBe(4);
    expect(new Set(tracks(p).map(t => JSON.stringify(t.notes))).size).toBe(4);
    const armed = armView(p, [`m${tracks(p)[3].id}`]);
    expect(tracks(p).map(t => keyFeed(armed, t)?.type)).toEqual([undefined, undefined, undefined, 'fm1']);
    expect(cards(p).map(a => !!drawerOf(p, a.id))).toEqual([false, false, false, true]);
  });

  it('balances four polyphonic tracks without dropping a requested voice floor', () => {
    const poly = choice('Basic Poly', 2);
    const parts = [poly, choice('Algo Four', 3), poly, poly];
    expect(canFitGroup(parts)).toBe(true);
    const result = solveGroup(parts);
    const p = reopen(result, [], 4);
    expect(result.changes.join(' ')).toContain('of its 8 voices');
    for (const [i, card] of cards(p).entries()) {
      const members = allModules(p, card);
      const alloc = p.modules.find(m => members.includes(m.id) && m.type === 'alloc')!;
      expect(alloc.params.voices).toBe(result.voices[i]);
      expect(alloc.params.voices).toBeGreaterThanOrEqual(parts[i].minVoices);
    }
  });

  it('keeps the third original drawer and can fit all four with elastic memory', () => {
    const silver = choice('Silver Box');
    const parts = [silver, silver, { ...silver, keepFx: true }, silver];
    const result = solveGroup(parts);
    const p = reopen(result, [], 4);
    expect(drawerOf(p, cards(p)[2].id)).toBeDefined();
    expect(result.drawers).toEqual(['own', 'own', 'own', 'own']);
    expect(result.effects).toBe('Original effects');
    const all = parts.map(c => ({ ...c, keepFx: true }));
    expect(fixedLines(() => canFitGroup(all))).toBe(false);
    expect(canFitGroup(all)).toBe(true);
  });

  it('allows a requested voice count above the factory start, but not above a row or hardware limit', () => {
    expect(instruments().find(s => s.name === 'Hera 6')!.voices).toBe(8);
    expect(solveGroup([choice('Hera 6')]).voices[0]).toBeLessThanOrEqual(6);
    for (const part of [choice('Hera 6', 9), choice('Oracle V', 6), choice('Monolith D', 2)]) {
      expect(canFitGroup([part])).toBe(false);
      expect(solveGroup([part]).patch).toBeNull();
    }
  });

  it('fits eight Hera voices with harmony and arp, two Monoliths, full Verona, inserts and sends', () => {
    const { warnOnly } = cpuSettings;
    cpuSettings.warnOnly = true;
    onTestFinished(() => { cpuSettings.warnOnly = warnOnly; });
    const padPart = { ...choice('Hera 6', 8), arp: true, harmony: true };
    const parts = [choice('Monolith D'), choice('Monolith D'), padPart, choice('Verona Drum 1')];
    expect(canFitGroup(parts)).toBe(true);
    const result = solveGroup(parts);
    expect(result.voices).toEqual([1, 1, 8, null]);
    expect(result.drawers).toEqual(['inserts', 'inserts', 'inserts', null]);
    const p = reopen(result, ['arp', 'harm'], 4);
    const harmony = p.modules.find(m => m.type === 'harm')!;
    const arp = p.modules.find(m => m.type === 'arp')!;
    expect(keyFeed(p, harmony)?.id).toBe(tracks(p)[2].id);
    expect(keyFeed(p, arp)?.id).toBe(harmony.id);
    expect(keyFeed(p, p.modules.find(m => m.type === 'alloc' && m.params.voices === 8)!)?.id).toBe(arp.id);
    expect(sharedEffects(p)).toEqual(['Delay bus', 'Reverb bus']);
    for (const card of topLevel(p)) {
      const drawer = drawerOf(p, card.id);
      for (const fx of drawer ? effectsOf(p, drawer) : card.chain ? [card] : []) bypassAssembly(p, fx, false);
    }
    const delay = topLevel(p).find(a => a.label === 'Delay bus')!;
    const mixer = p.modules.find(m => m.id === delay.params[0].module)!;
    for (let i = 1; i <= 4; i++) mixer.params[`l${i}`] = .08;
    const pad = tracks(p)[2].notes!;
    pad.push(...[71, 76].map(note => ({ ...pad[0], note })));
    expect(p.modules.filter(m => m.type === 'alloc').map(m => m.params.voices)).toEqual([1, 1, 8, 1]);
    const budget = deviceBudget(p, 1);
    expect(budget.over).toEqual([]);
    expect(budget.playbackLines.arenaLeft).toBeGreaterThanOrEqual(0);
    expect(encodePatch(p, false, 0, 1)[1]).toBe(83);
    legacy();
    expect(canFitGroup(parts)).toBe(false);
    expect(solveGroup(parts).patch).toBeNull();
  });

  it('keeps six Hera voices and four independent sends to each bus on a wide FM-1', () => {
    const { warnOnly } = cpuSettings;
    cpuSettings.warnOnly = true;
    onTestFinished(() => { cpuSettings.warnOnly = warnOnly; });
    const mono = choice('Monolith D');
    const parts = [mono, mono, choice('Hera 6', 6), choice('Verona Drum 1')];
    expect(canFitGroup(parts)).toBe(true);
    const result = solveGroup(parts);
    const p = reopen(result, [], 4);
    expect(result.voices).toEqual([1, 1, 6, null]);
    expect(result.shared).toBe(true);
    expect(result.drawers).toEqual(['inserts', 'inserts', 'inserts', null]);
    expect(sharedEffects(p)).toEqual(['Delay bus', 'Reverb bus']);
    const bin = encodePatch(p, false, 0, 1);
    expect(bin.length).toBeGreaterThan(3840);
    expect(bin[1]).toBe(83);
    const read = readFromFm1(bin, { name: p.name, library: browserLibrary() });
    expect(read?.exact).toBe(true);
    expect(p.cables.length).toBeGreaterThan(255);
    for (const bus of topLevel(p).filter(a => a.chain)) {
      const sends = bus.chain!.helpers![0];
      for (const [i, card] of cards(p).entries()) {
        const ids = allModules(p, card);
        expect(p.cables.some(c => c.to.module === sends && c.to.port === `in${i + 1}` && ids.includes(c.from.module))).toBe(true);
      }
    }
  });

  it('rejects empty, oversized, incompatible and over-budget groups in both searches', () => {
    legacy();
    const lead = choice('Mono Lead'), harmony = { ...lead, harmony: true };
    for (const parts of [[], Array(5).fill(lead), [lead, lead, { ...lead, sidechainOut: true }],
      [lead, lead, lead, choice('Basic Poly', 9)], [harmony, harmony, harmony],
      [choice('Silver Box'), choice('Meridian 8')], Array(3).fill(choice('Verona Drum 1'))]) {
      expect(canFitGroup(parts)).toBe(false);
      const result = solveGroup(parts);
      expect(result.patch).toBeNull();
      expect(result.reasons).not.toEqual([]);
    }
  });
});

describe('two instruments on one FM-1', () => {
  it('gives duplicate instruments different music and lets either track hear the keys alone', () => {
    const mono = choice('Monolith D');
    const result = solvePair(mono, mono), p = reopen(result);
    expect(sharedEffects(p)).toEqual([]);
    expect(result.drawers).toEqual(['own', 'own']);
    expect(outputDrawer(p)).toBeUndefined();
    expect(cards(p).map(a => a.label)).toEqual(['Monolith D', 'Monolith D 2']);
    const [bass, lead] = tracks(p);
    expect(bass.notes![0].note).toBeLessThan(lead.notes![0].note);
    for (const [i, t] of [bass, lead].entries()) {
      const armed = armView(p, [`m${t.id}`]);
      expect(keyFeed(armed, t)?.type).toBe('fm1');
      expect(keyFeed(armed, i ? bass : lead)).toBeNull();
      const members = allModules(p, cards(p)[i]);
      const alloc = p.modules.find(m => m.type === 'alloc' && members.includes(m.id))!;
      expect(keyFeed(armed, alloc)?.id).toBe(t.id);
    }
    legacy();
    const pinned = solveGroup(Array(3).fill({ ...mono, keepFx: true }));
    expect(pinned.patch).toBeNull();
    expect(pinned.reasons.join(' ')).toContain('patch bytes');
  });

  it('protects either original drawer independently and keeps both when both are required', () => {
    for (const [left, right] of [[true, false], [false, true], [true, true]]) {
      const parts = [choice('Monolith D', 1, left), choice('Silver Box', 1, right), choice('Monolith D')];
      const { drawers, patch } = solveGroup(parts);
      const p = patch!;
      if (left) expect(drawers[0]).toBe('own');
      if (right) expect(drawers[1]).toBe('own');
      expect(fixedLines(() => solveGroup(parts).drawers[2])).not.toBe('own');
      expect(outputDrawer(p)).toBeUndefined();
    }
  });

  it('keeps the caller’s order and voice floor alongside the 4 Track Test drums', () => {
    const kit = choice('Light Kit');
    const result = solvePair(kit, choice('Hera 6', 4));
    const p = reopen(result);
    expect(result.voices[0]).toBeNull();
    expect(result.voices[1]).toBeGreaterThanOrEqual(4);
    const [beat, pad] = tracks(p);
    expect(pad.notes!.map(n => n.note)).toEqual([57, 60, 64, 67]);
    const map = p.modules.find(m => m.type === 'drummap')!;
    expect(keyFeed(p, map)?.id).toBe(beat.id);
    expect(new Set(beat.notes!.map(n => n.note))).toEqual(new Set([36, 38, 42]));
    expect(cards(p)[0].params.map(r => r.label)).toEqual(['kick', 'snare', 'clap', 'hats']);
    const pinned = solveGroup([choice('Hera 6', 6, true), kit, choice('Algo Four', 8)]);
    expect(pinned.patch).toBeNull();
    expect(pinned.voices).toEqual([6, null, 8]);
    expect(pinned.reasons.join(' ')).toContain('module copies');
  });

  it('keeps music and every name reserve on a lineup with little room left', () => {
    legacy();
    const result = solveGroup([choice('909 Core'), choice('Monolith D'), choice('Monolith D')]);
    const p = reopen(result, [], 3);
    expect(result.free).toBeLessThan(512);
    for (const card of cards(p)) card.preset = 'Long name 12';
    expect(encodePatch(p, false, 0, 1).length).toBeLessThanOrEqual(DEVICE.bytes);
  });

  it('reuses the 909 track and drives all three maps, without the original patterns', () => {
    const p = reopen(solvePair(choice('909 Kit', 1, true), choice('Mono Lead')));
    const [beat] = tracks(p);
    expect(beat.patterns).toBeUndefined();
    expect(beat.factoryPatterns).toBeUndefined();
    const maps = p.modules.filter(m => m.type === 'drummap');
    expect(maps).toHaveLength(3);
    for (const map of maps) expect(keyFeed(p, map)?.id).toBe(beat.id);
  });

  it('connects the kick sender and a second instrument’s performers, with each switch off but costed', () => {
    const beat = { ...choice('Light Kit'), sidechainOut: true };
    const pad = { ...choice('Basic Poly'), harmony: true, arp: true, sidechainIn: true };
    const result = solvePair(beat, pad);
    const p = reopen(result, ['harm', 'arp', 'nout', 'dyn']);
    const [drums, keys] = tracks(p);
    const map = p.modules.find(m => m.type === 'drummap')!, sc = p.modules.find(m => m.type === 'nout')!;
    expect(keyFeed(p, map)?.id).toBe(drums.id);
    expect(sc).toMatchObject({ name: 'SC OUT', params: { send: 1, channel: 16, cc: 119 } });
    for (const [port, input] of [['g1', 'gate'], ['v1', 'vel']])
      expect(p.cables).toContainEqual({ from: { module: map.id, port }, to: { module: sc.id, port: input } });
    const arp = keyFeed(p, p.modules.find(m => m.type === 'alloc')!)!, harm = keyFeed(p, arp)!;
    expect(arp.type).toBe('arp');
    expect(harm.type).toBe('harm');
    expect(keyFeed(p, harm)?.id).toBe(keys.id);
    expect(drawerOf(p, cards(p)[0].id)).toBeUndefined();
    const drawer = drawerOf(p, cards(p)[1].id)!;
    const [effect] = effectsOf(p, drawer);
    expect(effect.bypass).toBe(true);
    const compressor = p.modules.find(m => m.id === effect.modules[0])!;
    expect(compressor).toMatchObject({ type: 'dyn', params: { ...FACTORY_COMPRESSOR_PARAMS, sidech: 16, sidemsg: 119 } });
    expect(p.cables.some(c => c.to.module === compressor.id && c.from.module === drawer.drawer!.taps![0].module)).toBe(true);
    expect(p.cables.filter(c => c.from.module === compressor.id).map(c => c.to.port).sort()).toEqual(['l', 'r']);
    expect(bypassAssembly(p, effect, false)).toEqual([compressor.id]);
    expect(result.effects).toContain('Basic Poly: MIDI Compressor');
    // The newer patch format can be smaller even with more features. Compare the actual FM-1 slots.
    const budget = deviceBudget(p, 1);
    for (const key of ['arps', 'harms']) expect(budget.items.find(i => i.key === key)?.used).toBe(1);
  });

  it('preserves the factory Arp clock and feeds every Voicing from the requested player', () => {
    const p = reopen(solvePair({ ...choice('Io 4'), arp: true, harmony: true }, choice('Mono Lead')), ['arp', 'harm']);
    const arp = p.modules.find(m => m.type === 'arp')!, card = cards(p)[0];
    const members = allModules(p, card);
    const inputs = p.modules.filter(m => members.includes(m.id) && m.type === 'alloc');
    expect(inputs).toHaveLength(2);
    for (const input of inputs) expect(keyFeed(p, input)?.id).toBe(arp.id);
    expect(keyFeed(p, arp)?.type).toBe('harm');
    const clk = p.cables.find(c => c.to.module === arp.id && c.to.port === 'clk')!;
    expect(members).toContain(clk.from.module);
  });

  it('returns an embedded 808 track through Arp to both maps and preserves its kick level', () => {
    const p = reopen(solvePair({ ...choice('808 Kit'), arp: true, sidechainOut: true }, choice('Mono Lead')), ['arp', 'nout']);
    const [beat] = tracks(p), arp = p.modules.find(m => m.type === 'arp')!;
    expect(keyFeed(p, arp)?.id).toBe(beat.id);
    const maps = p.modules.filter(m => m.type === 'drummap');
    expect(maps).toHaveLength(2);
    for (const map of maps) expect(keyFeed(p, map)?.id).toBe(arp.id);
    const sc = p.modules.find(m => m.type === 'nout')!;
    const feeds = p.cables.filter(c => c.to.module === sc.id);
    expect(feeds.find(c => c.to.port === 'gate')!.from).toEqual({ module: maps.find(m => m.params.n1 === 53)!.id, port: 'g1' });
    const level = feeds.find(c => c.to.port === 'vel')!;
    expect(level.gain).toBe(2);
    expect(p.modules.find(m => m.id === level.from.module)?.type).toBe('sh');
    expect(devicesOf(p, DEFS).find(d => d.module === arp.id)?.track).toBe(beat.id);
  });

  it('keeps duplicate players and receiving drawers independently switchable', () => {
    const part = { ...choice('Mono Lead'), harmony: true, arp: true, sidechainIn: true };
    const p = reopen(solvePair(part, part), ['harm', 'arp', 'dyn']);
    const devices = devicesOf(p, DEFS);
    for (const [i, card] of cards(p).entries()) {
      const alloc = p.modules.find(m => m.type === 'alloc' && card.modules.includes(m.id))!;
      const arp = keyFeed(p, alloc)!, harm = keyFeed(p, arp)!;
      expect(devices.find(d => d.module === arp.id)?.kind).toBe('arp');
      expect(devices.find(d => d.module === harm.id)?.kind).toBe('harm');
      expect(keyFeed(p, harm)?.id).toBe(tracks(p)[i].id);
      const [effect] = effectsOf(p, drawerOf(p, card.id)!);
      const id = effect.modules[0];
      expect(p.cables.filter(c => c.from.module === id).map(c => c.to.port).sort()).toEqual(['l', 'r']);
      expect(p.cables.filter(c => c.to.module === id).map(c => c.from.module)).toEqual([card.outputs[0].module]);
      expect(bypassAssembly(p, effect, false)).toEqual([id]);
      expect(p.modules.filter(m => m.type === 'dyn' && !m.bypass)).toHaveLength(i + 1);
    }
  });

  it('costs only the requested receiver when other drawers keep their bypassed compressors', () => {
    const mono = choice('Monolith D');
    const result = solveGroup([{ ...mono, sidechainIn: true }, mono, mono]);
    const p = result.patch!;
    const compressors = p.modules.filter(m => m.type === 'dyn');
    expect(compressors.map(m => m.bypass)).toEqual([true, true, true]);
    const saved = deviceBudget(p, 1);
    const first = allModules(p, cards(p)[0]);
    delete compressors.find(m => first.includes(m.id))!.bypass;
    const active = deviceBudget(p, 1);
    expect(result.cpu).toBeCloseTo(100 * Math.max(saved.cpu.use, active.cpu.use));
  });

  it('preserves the MIDI Compressor when other FX must go and never doubles a protected receiver', () => {
    legacy();
    const pair = { ...choice('Monolith D'), sidechainIn: true };
    const result = solveGroup([pair, choice('Monolith D'), choice('Monolith D')]);
    const p = reopen(result, ['dyn'], 3);
    expect(effectsOf(p, drawerOf(p, cards(p)[0].id)!).map(e => e.label)).toEqual(['Compressor']);
    expect(drawerOf(p, cards(p)[1].id)).toBeUndefined();
    expect(result.changes.join(' ')).toContain('only the MIDI Compressor');
    const kept = reopen(solvePair({ ...pair, keepFx: true }, choice('Mono Lead')), ['dyn']);
    const effects = effectsOf(kept, drawerOf(kept, cards(kept)[0].id)!);
    expect(effects.length).toBeGreaterThan(1);
    expect(effects.at(-1)?.label).toBe('Compressor');
    expect(kept.modules.filter(m => m.type === 'dyn')).toHaveLength(1);
  });

  it('refuses a feature that does not match the sound rather than giving it to the other part', () => {
    const noHarmony = solvePair({ ...choice('Drum Kit'), harmony: true }, choice('Basic Poly'));
    expect(noHarmony.patch).toBeNull();
    expect(noHarmony.reasons.join(' ')).toMatch(/Drum Kit.*Harmony/);
    const noKick = solvePair(choice('Light Kit'), { ...choice('8 Lire'), sidechainOut: true });
    expect(noKick.patch).toBeNull();
    expect(noKick.reasons.join(' ')).toMatch(/8 Lire.*Sidechain Out/);
  });

  it('keeps the external modulation matrix connected on both sides', () => {
    const p = solvePair(choice('Silver Box'), choice('Briefcase 3')).patch!;
    const matrices = p.modules.filter(m => m.type === 'matrix');
    expect(matrices).toHaveLength(16);
    for (const m of matrices) {
      expect(p.cables.some(c => c.to.module === m.id)).toBe(true);
      expect(p.cables.some(c => c.from.module === m.id)).toBe(true);
    }
  });

  it('reports non-storage limits even when the music fits', () => {
    legacy();
    const result = solvePair(choice('Silver Box'), choice('Meridian 8'));
    expect(result.patch).toBeNull();
    expect(result.free).toBeGreaterThan(0);
    expect(result.reasons.join(' ')).toContain('cables');
  });

  it('refuses a minimum above the instrument’s range rather than lowering it', () => {
    const poly = instruments().find(s => s.name === 'Basic Poly')!;
    const result = solvePair(choice('Mono Lead'), choice(poly.name, poly.voices! + 1));
    expect(result.patch).toBeNull();
    expect(result.reasons.join(' ')).toContain(poly.name);
  });
});
