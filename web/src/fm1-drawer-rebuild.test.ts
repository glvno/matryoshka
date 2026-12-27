// SPDX-License-Identifier: GPL-3.0-only
// A drawer preset of another chain loaded by the FM-1 (its PRESET turn and the editor's Live pick, PRESET_LOAD, D-1698:
// run here as the FM-1's UI in WebAssembly, pages_ui.c m1_preset_load: dp_load, drawer.c's rebuild) and by the editor
// (applyPreset, rebuildDrawer) gives the same patch, module for module (D-1236), so the editor's DRAWER_NOW copy and its
// live edits after it address the modules they mean. Every factory instrument with a drawer, each variant of its first
// two factory drawer presets that keeps the first k of their effects, every one but the first, all in reverse, and all of
// them onto a drawer that lacks some; each is picked as the editor picks one under Live (preset-live.ts drawerPickPlan
// must send it as PRESET_LOAD, with its key and name). Every setting survives (D-1236, D-1237): each drawer effect's
// parameters outside its rows are moved first, an effect that stays keeps every one of them, one the rebuild adds takes
// the preset's SETTINGS (moved otherwise), on both sides.
import { existsSync, readFileSync, statSync } from 'node:fs';
import { resolve } from 'node:path';
import { beforeAll, describe, expect, it } from 'vitest';
import { assembliesOf, deviceModules, parentOf, tiedTo, type AssemblyInst } from './assembly';
import { parseBinary, sectionCuts, type BinPatch } from './bin-parse';
import { releasePreset } from './cpu-survey';
import { applyPreset, capturePreset, presetsOf, type Preset } from './device-presets';
import './factory-presets';
import { Fm1Ui } from './fm1-ui';
import { addDrawer, catalogEffectDef, drawerOf, EFFECT_CATALOG, effectsOf, insertEffect, removeEffect, setSendMode } from './fx-drawer';
import { drawerScope, effectSettings, rebuildDrawer, resolveEffects, type KnownEffect } from './fx-preset';
import { drawerPresetInfo, drawerPresetValues, splitDrawerValues } from './fx-preset-format';
import { DEFS } from './modules';
import { topOf, type Patch } from './patch';
import { binaryPage, COUNTED, DEV_TABLE, DEVICE, deviceRecord, deviceSection, encodePatch, LABEL_RULES, layout, toQ16 } from './patchbin';
import { deviceView } from './poly';
import { encodePresetV2, type EffectSettings } from './preset-v2';
import { drawerPickPlan } from './preset-live';
import { PRESETS } from './presets';
import { defStructure, drawerPresetStructure, rowOrder } from './structure';
import { buildFm1Wasm } from '../scripts/fm1-wasm.mjs';

const ROOT = resolve(__dirname, '../..');
const WASM = resolve(ROOT, 'web/public/fm1-ui.wasm');
const SRC = ['firmware/wasm/fm1_ui.c', 'firmware/test/host_ui.h', 'firmware/src/pages_ui.c', 'firmware/src/drawer.c', 'firmware/src/presetstore.c', 'firmware/src/engine.c', 'firmware/src/presets.h', 'firmware/src/factory.c'];

let bytes: Uint8Array<ArrayBuffer>;
beforeAll(() => {
  const stale = !existsSync(WASM) || SRC.some((f) => statSync(resolve(ROOT, f)).mtimeMs > statSync(WASM).mtimeMs);
  if (stale) buildFm1Wasm(WASM);
  bytes = new Uint8Array(readFileSync(WASM));
}, 120_000);

/** effect e's parameters its rows set (each row and what it also sets), as `module/param` */
const rowSet = (p: Patch, e: AssemblyInst): Set<string> => new Set(rowOrder(p, e).flatMap((r) => tiedTo(p, r.module, r.param)).map((t) => `${t.module}/${t.param}`));

/** every parameter outside its rows of each effect in instrument `asm`'s drawer moved to `at` of its range (Q16 exact; a
 *  parameter the patch sets only as it loads, a Delay's length, stays) */
function moveSettings(p: Patch, asm: number, at: number): void {
  for (const e of drawerScope(p, p.assemblies!.find((x) => x.id === asm)!)!.effects) {
    const rows = rowSet(p, e);
    for (const id of deviceModules(p, e)) {
      const m = p.modules.find((x) => x.id === id)!;
      for (const pd of DEFS[m.type].params)
        if (!rows.has(`${id}/${pd.name}`) && !pd.fixed && topOf(pd) > pd.min) m.params[pd.name] = Math.round((pd.min + (topOf(pd) - pd.min) * at) * 65536) / 65536;
    }
  }
}

/** the user preset `as` made of factory drawer preset `pr` of instrument `asm` in `p` with its effects at `which`, in that
 *  order (its first k: main.ts __m1test.drawerPresetOnFm1's variant), its DRAWER section's structures, and each effect's
 *  SETTINGS block from `from` (that instrument's drawer, its settings moved: the factory chain, effect for effect); null:
 *  `which` names an effect it has not got */
function variant(p: Patch, asm: number, pr: Preset, which: readonly number[], as: string, from: Patch): { preset: Preset; drawer: string[] } | null {
  const a = p.assemblies!.find((x) => x.id === asm)!;
  const scope = drawerScope(p, a), own = drawerScope(from, from.assemblies!.find((x) => x.id === asm)!)!;
  const effects = scope && drawerPresetInfo(pr) ? resolveEffects(p, a, pr, scope) : null;
  if (!scope || !effects || typeof effects === 'string' || which.some((i) => i >= effects.length)) return null;
  const split = splitDrawerValues(pr.values, pr.values.length - 4 - effects.reduce((n, e) => n + 1 + e.rows, 0), effects.map((e) => e.rows));
  if (!split) return null;
  const kept = which.map((i) => effects[i]), drawer = kept.map((e) => e.structure);
  const values = drawerPresetValues(scope.base, split.rows, which.map((i) => split.effects[i]));
  const settings = which.map((i) => (own.effectStructures[i] === effects[i].structure ? effectSettings(from, own.effects[i]) : null));
  return { preset: { structure: drawerPresetStructure(scope.base, drawer), name: as, values, fx: kept.map((e) => ({ name: e.name, structure: e.structure, def: e.def })), settings }, drawer };
}

/** where the editor's loaded patch `ed` lets a setting go (null: nowhere): each effect of instrument `asm`'s drawer that
 *  stayed (its id and structure `before`'s: an effect the rebuild added may take the id of one it removed) has every
 *  parameter outside its rows as before, each it added (preset effect k) has its SETTINGS block's (the bypass bits:
 *  differs, against the FM-1's) */
function lost(before: Patch, ed: Patch, asm: number, settings: readonly (EffectSettings | null)[]): string | null {
  const q = (v: number): number => Math.round(v * 65536);
  const scope = drawerScope(ed, ed.assemblies!.find((x) => x.id === asm)!)!;
  const had = drawerScope(before, before.assemblies!.find((x) => x.id === asm)!)!;
  for (const [k, e] of scope.effects.entries()) {
    const at = had.effects.findIndex((x) => x.id === e.id);
    const was = at >= 0 && had.effectStructures[at] === scope.effectStructures[k] ? had.effects[at] : undefined;
    const want = was ? effectSettings(before, was) : settings[k];
    if (!want) return `${e.label}: no SETTINGS block`;
    const rows = rowSet(ed, e), now = effectSettings(ed, e), ids = deviceModules(ed, e);
    for (const [i, m] of now.entries())
      for (const [j, v] of m.values.entries()) {
        const pd = DEFS[ed.modules.find((x) => x.id === ids[i])!.type].params[j];
        if (!rows.has(`${ids[i]}/${pd.name}`) && q(v) !== q(want[i].values[j])) return `${e.label}${was ? ' (kept)' : ' (added)'}: ${pd.name} ${v}, was ${want[i].values[j]}`;
      }
  }
  return null;
}

/** where the FM-1's rebuilt binary `a` reads otherwise than the editor's `b` (null: nowhere). Every module record holds
 *  the same parameters, its count included (#1738: the rebuild stops a record at its last parameter off its default, as
 *  patchbin.ts storedParams does), so two binaries of one format are the same size after accounting for added devices'
 *  uncompressed labels (see pick). Not compared: the format byte (the
 *  FM-1 keeps the format of the patch it rebuilt, the editor writes the lowest that holds it, D-1041) with the parameters
 *  one of the two formats appends to a record (at their defaults), and the cables' order (the FM-1 writes the rebuilt
 *  patch's cables ungrouped, drawer.c). One difference is allowed and counted in the size: when the rebuild `raised` the
 *  patch's format (an effect's definition needs a later one), a record the rebuild did not write keeps its count, where
 *  the editor's also holds the rows that format appends at their defaults (fm1Rows: Oracle V's Harmonizer's invkeys and
 *  retrig); the FM-1's copy is the smaller, and grows such a record when one of those rows is turned (pb_put) */
function differs(a: BinPatch, b: BinPatch, alen: number, blen: number, raised: boolean): string | null {
  const text = (x: unknown): string => JSON.stringify(x, (_k, v: unknown) => (v instanceof Map ? [...v] : v));
  if (a.modules.length !== b.modules.length) return `${a.modules.length} modules, the editor's ${b.modules.length}`;
  let short = 0;
  for (let i = 0; i < a.modules.length; i++) {
    const x = a.modules[i], y = b.modules[i], pdef = DEFS[x.type]?.params ?? [];
    const atDefaults = (m: typeof x, from: number): boolean => m.params.slice(from).every((v, j) => v === toQ16(pdef[from + j].default) && (!m.b || Number.isNaN(m.b[from + j]) || m.b[from + j] === v));
    const kept = a.version === b.version && raised && !x.b && !y.b && x.params.length < y.params.length && atDefaults(y, x.params.length);
    const n = a.version === b.version && !kept ? Math.max(x.params.length, y.params.length) : Math.min(x.params.length, y.params.length);
    const longer = x.params.length > y.params.length ? x : y;
    const cut = (m: typeof x): unknown => ({ ...m, params: m.params.slice(0, n), ...(m.b ? { b: m.b.slice(0, n) } : {}) });
    if (!atDefaults(longer, n) || text(cut(x)) !== text(cut(y))) return `module ${i}: ${text(x)}, the editor's ${text(y)}`;
    if (kept) short += 4 * (y.params.length - x.params.length);
  }
  if (a.version === b.version && alen + short !== blen) return `${alen} B${short ? ` (+${short} B the editor keeps)` : ''}, the editor's ${blen} B`;
  if (text(a.cables.map(text).sort()) !== text(b.cables.map(text).sort())) return 'the cables';
  for (const k of Object.keys(b) as (keyof BinPatch)[]) {
    if (['version', 'modules', 'cables', 'cableForm'].includes(k) || text(a[k]) === text(b[k])) continue;
    const x = a[k], y = b[k], at = Array.isArray(x) && Array.isArray(y) ? x.findIndex((e, i) => text(e) !== text(y[i])) : -1;
    return at >= 0 ? `${k} ${at}: ${text((x as unknown[])[at])}, the editor's ${text((y as unknown[])[at])}` : `${k}: ${text(x)}, the editor's ${text(y)}`;
  }
  return null;
}

/** user preset `preset` (its DRAWER section's structures `drawer`) picked under Live on instrument `asm` of `before`, by
 *  the editor (applyPreset) and by the FM-1 (PRESET_LOAD, the UI in WebAssembly): where the FM-1's patch is not the
 *  editor's (null: nowhere), the editor's patch and the FM-1's binary. `force`: the FM-1 holds `before` in that layout
 *  (encodePatch's; LABEL_RULES: format 77's label rules and text table, compared by the texts they stand for: labelled) */
async function pick(patchName: string, before: Patch, asm: number, preset: Preset, drawer: string[], force = 0): Promise<{ why: string | null; ed: Patch; bin?: Uint8Array }> {
  const ed = structuredClone(before);
  const a = ed.assemblies!.find((x) => x.id === asm)!;
  if (!applyPreset(ed, a, preset, true)) return { why: 'the editor did not load it', ed };
  const encode = (p: Patch, format = 0) => encodePatch(p, false, format, 1);
  const plan = drawerPickPlan(before, ed, asm, preset, encode);
  if (!plan) return { why: 'not planned as a drawer pick', ed };
  if (plan.key !== drawerPresetInfo(preset)!.baseStructure || plan.name !== preset.name) return { why: `picked as ${plan.key} "${plan.name}"`, ed };
  const ui = await Fm1Ui.create(bytes);
  const held = encode(before, force);
  expect(ui.load(held, patchName.toUpperCase())).toBe(0);
  const r = ui.presetLoad(binaryPage(before, `a${asm}`, 0)![0], plan.key, plan.name, encodePresetV2({ values: preset.values, drawer, settings: preset.settings }))!;
  // (the FM-1 names an effect it adds by its built-in record, one per structure: the factory Compressor's is the
  // Library Compressor's, and both are named Compressor, D-1249, so the editor's names are the FM-1's)
  const eb = encode(ed), read = parseBinary(r.bin), raised = !!read && read.version > held[1];
  const labels = held[1] >= LABEL_RULES;
  const want = labels ? labelled(parseBinary(eb)!) : parseBinary(eb)!, got = read && labels ? labelled(read) : read;
  // The FM-1 inserts the added devices' own counted texts. The editor applies the patch's label rules to them too.
  let extra = 0;
  if (labels && read?.version === eb[1]) {
    const had = drawerScope(before, before.assemblies!.find((x) => x.id === asm)!)!, now = drawerScope(ed, a)!;
    const added = now.effects.filter((e, i) => !had.effects.some((x, j) => x.id === e.id && had.effectStructures[j] === now.effectStructures[i]));
    const dev = deviceView(ed, true).patch;
    const pages = deviceSection(ed, dev).filter((d) => added.some((e) => e.id === d.asm));
    extra = deviceRecord(pages, dev, COUNTED).length - deviceRecord(pages, dev, eb[1], { source: ed }).length;
  }
  const why = r.put !== 0 || r.status !== 0 ? `stored ${r.put}, PRESET_LOAD status ${r.status}` : got ? differs(got, want, r.bin.length, eb.length + extra, raised) ?? lost(before, ed, asm, preset.settings!) : 'the FM-1\'s binary does not read';
  return { why, ed, bin: r.bin };
}

/** a binary's device pages as the FM-1 shows them: an empty page name its device's, an empty row label its parameter's
 *  name (D-1003; format 77's rules resolved by bin-parse), in capitals, so binaries of different layouts compare by what
 *  they show */
function labelled(b: BinPatch): BinPatch {
  const param = (m: number, par: number): string => (par & 0x80 ? '' : DEFS[b.modules[m]?.type ?? '']?.params[par]?.name ?? '');
  return {
    ...b, devices: b.devices.map((d) => ({ ...d, name: d.name.toUpperCase(), pages: d.pages.map((pg) => ({ ...pg, name: (pg.name || d.name).toUpperCase(),
      rows: pg.rows.map((r) => ({ ...r, label: (r.label || param(r.module, r.par)).toUpperCase() })) })) })),
  };
}

describe('a drawer preset of another chain loaded by the FM-1 (PRESET, PRESET_LOAD) and by the editor, every setting kept (D-1236, D-1237, D-1698)', () => {
  for (const [patchName, make] of Object.entries(PRESETS)) {
    const probe = make();
    const drawered = (probe.assemblies ?? []).filter((a) => drawerScope(probe, a)?.effects.length);
    for (const inst of drawered) {
      it(`${patchName}: ${inst.label}: each variant's pick goes as PRESET_LOAD and leaves the FM-1 the editor's patch, every setting kept`, async () => {
        const factory = presetsOf(probe, inst).filter((x) => x.factory && (drawerPresetInfo(x)?.count ?? 0) >= 2);
        const diffs: string[] = [];
        let picked = 0, added = 0;
        const from = make();
        moveSettings(from, inst.id, 0.61);
        for (const pr of factory.slice(0, 2)) {
          const n = drawerPresetInfo(pr)!.count, all = [...Array(n).keys()];
          // its first k effects, every one but the first (the factory Compressor last, D-1244), every one in the reverse order; all of them
          // onto the drawer without its first, its last, every other one (the rebuild adds those). Not every one but the
          // last: that is the drawer's 1.26.3 to 1.32 form (no factory Compressor last), which the FM-1 loads onto today's drawer
          // without a rebuild (D-1684)
          const cases = [...all.slice(1, n - 1).map((k) => all.slice(0, k)), all.slice(1), [...all].reverse()].map((which) => ({ which, gone: [] as number[] }))
            .concat([[0], [n - 1], all.filter((i) => i % 2)].map((gone) => ({ which: all, gone })));
          for (const { which, gone } of cases) {
            const before = make(), tag = `${pr.name} / ${which.join('')}${gone.length ? ` onto a drawer without ${gone.join('')}` : ''}`;
            moveSettings(before, inst.id, 0.37);
            const fx = drawerScope(before, before.assemblies!.find((x) => x.id === inst.id)!)!.effects;
            for (const i of gone) if (fx[i]) removeEffect(before, fx[i].id);
            const v = variant(before, inst.id, pr, which, `ZZ ${which.join('')}`, from);   // (12 characters at most: the binary's own)
            if (!v) continue;
            const { why, ed } = await pick(patchName, before, inst.id, v.preset, v.drawer);
            picked++;
            added += drawerScope(ed, ed.assemblies!.find((x) => x.id === inst.id)!)!.effects.filter((e) => !before.assemblies!.some((x) => x.id === e.id)).length;
            if (why) diffs.push(`${tag}: ${why}`);
          }
        }
        expect(diffs).toEqual([]);
        if (factory.length) expect(picked).toBeGreaterThan(0);
        if (factory.length) expect(added).toBeGreaterThan(0);
      }, 240_000);
    }
  }
});

describe('#1738: a user drawer preset of another factory instrument\'s chain, its effects as made, loaded by the FM-1 and by the editor: the same bytes', () => {
  // (each factory drawer preset's chain, made on every other instrument by the editor's rebuild with the effects'
  // settings as their definitions have them, so trailing parameters at their defaults; Cassia 1 + Monolith D's Drive,
  // Chorus, Delay, Reverb, Comp is #1735's: the Chorus's Math module with `off` at 0 was 4 B the editor leaves out)
  const chains = new Map<string, KnownEffect[]>();
  for (const make of Object.values(PRESETS)) {
    const p = make();
    for (const a of p.assemblies ?? []) {
      const scope = drawerScope(p, a);
      if (!scope?.effects.length) continue;
      for (const pr of presetsOf(p, a).filter((x) => x.factory && drawerPresetInfo(x))) {
        const fx = resolveEffects(p, a, pr, scope);
        if (typeof fx !== 'string') chains.set(fx.map((e) => e.structure).join(' '), fx);
      }
    }
  }
  for (const [patchName, make] of Object.entries(PRESETS)) {
    const probe = make();
    for (const inst of (probe.assemblies ?? []).filter((a) => drawerScope(probe, a)?.effects.length)) {
      it(`${patchName}: ${inst.label}: every factory chain`, async () => {
        const diffs: string[] = [];
        let chorus = false;
        for (const [key, fx] of chains) {
          const made = make(), a = made.assemblies!.find((x) => x.id === inst.id)!;
          const scope = drawerScope(made, a)!;
          if (key === scope.effectStructures.join(' ')) continue;
          rebuildDrawer(made, scope, fx);
          const preset = capturePreset(made, a, 'ZZ CHAIN');
          const { why } = await pick(patchName, make(), inst.id, preset, fx.map((e) => e.structure));
          if (why === 'not planned as a drawer pick') continue;   // (the editor sends it another way, D-1686: no rebuild to compare)
          chorus ||= fx.some((e) => e.name === 'Chorus');
          if (why) diffs.push(`${fx.map((e) => e.name).join(', ')}: ${why}`);
        }
        expect(diffs).toEqual([]);
        if (patchName === 'Cassia 1') expect(chorus).toBe(true);   // (#1735's case was compared)
      }, 240_000);
    }
  }
});

describe('#1735: the FM-1 rebuilds a drawer exactly when the editor counts the rebuilt patch within 7,680 B, its preset name kept (D-284, D-1807)', () => {
  // (Cassia 1 as the editor sends it (format 73, no text table), Monolith D's chain picked on the FM-1 as its PRESET turn
  // picks it; each MIDI map adds 5 B, so the rebuilt patch walks across the edge. The editor counts 12 B for the
  // instrument's preset name whatever its length; the FM-1 used to rebuild a copy that fitted only without the name and
  // leave the name out: a patch the editor calls over and does not send or store. The editor's count here is that of the
  // layout the FM-1 holds (layout's base form), which the FM-1's copy matches byte for byte (#1738))
  it('Cassia 1 + Drive, Chorus, Delay, Reverb, Compressor, 0 to 8 MIDI maps', async () => {
    const mono = PRESETS['Monolith D'](), ma = mono.assemblies!.find((a) => drawerScope(mono, a)?.effects.length)!;
    const fx = resolveEffects(mono, ma, presetsOf(mono, ma).find((x) => x.factory && drawerPresetInfo(x))!, drawerScope(mono, ma)!);
    if (typeof fx === 'string') throw new Error(fx);
    const make = PRESETS['Cassia 1'], probe = make(), id = probe.assemblies!.find((a) => drawerScope(probe, a)?.effects.length)!.id;
    const made = make();
    rebuildDrawer(made, drawerScope(made, made.assemblies!.find((x) => x.id === id)!)!, fx);
    const preset = capturePreset(made, made.assemblies!.find((x) => x.id === id)!, 'ZZ CHAIN');
    const words = encodePresetV2({ values: preset.values, drawer: fx.map((e) => e.structure), settings: preset.settings });
    const rows = layout(probe).devs.find((d) => d.asm === id)!.pages.flatMap((pg) => pg.rows);
    const diffs: string[] = [];
    // Fill exactly the extra sector: 6 header bytes, 2 empty patterns, 4 × 3 pattern bytes and 955 four-byte notes.
    const patterns = [null, null, ...[238, 239, 239, 239].map(length => ({
      notes: Array.from({ length }, (_, i) => ({ at: i >> 4, len: 1, note: 48 + (i & 15), vel: 90 })),
    }))];
    let fits = 0, over = 0;
    for (let k = 0; k <= 8; k++) {
      const before = make();
      before.modules.find((m) => m.type === 'steps')!.patterns = patterns;
      before.midiLearn = rows.slice(0, k).map((r, i) => ({ src: i + 1, module: r.module, param: r.param }));
      const ed = structuredClone(before);
      expect(applyPreset(ed, ed.assemblies!.find((x) => x.id === id)!, preset, true)).toBe(true);
      const held = encodePatch(before, false, COUNTED), { base } = layout(ed), takes = base.bytes <= DEVICE.bytes;
      expect(base.v).toBe(held[1]);
      const ui = await Fm1Ui.create(bytes);
      expect(ui.load(held, 'CASSIA 1')).toBe(0);
      const r = ui.presetLoad(binaryPage(before, `a${id}`, 0)![0], drawerPresetInfo(preset)!.baseStructure, preset.name, words)!;
      expect(r.put).toBe(0);
      const rebuilt = r.status === 0;
      if (takes) fits++;
      else over++;
      if (rebuilt !== takes) diffs.push(`${k} maps: the editor counts ${base.bytes} B, the FM-1 ${rebuilt ? `rebuilt it (${r.bin.length} B)` : 'did not rebuild it'}`);
      else if (rebuilt && !parseBinary(r.bin)?.extras.some((e) => e.preset === preset.name)) diffs.push(`${k} maps: the FM-1 left the preset name out`);
      else if (rebuilt && r.bin.length !== encodePatch(ed, false, COUNTED, 1).length) diffs.push(`${k} maps: the FM-1's copy is ${r.bin.length} B, the editor's ${encodePatch(ed, false, COUNTED, 1).length} B`);
    }
    expect(diffs).toEqual([]);
    expect(fits).toBeGreaterThan(0);
    expect(over).toBeGreaterThan(0);
  }, 240_000);
});
describe('#1788: a send-mode drawer (a wet effect as its kernel alone, its one-jack return beside the dry sound) rebuilt by the FM-1 and by the editor: the same bytes', () => {
  const known = (name: string, send: boolean): KnownEffect => {
    const def = catalogEffectDef(EFFECT_CATALOG.find((e) => e.name === name)!, { send });
    return { structure: defStructure(def), rows: def.params.length, name, def };
  };
  /** factory patch `make` with its instrument's drawer emptied, in send mode, holding `effects` (Library names) */
  const sending = (make: () => Patch, effects: string[]): { p: Patch; a: AssemblyInst } => {
    const p = make(), a = assembliesOf(p).find((x) => !parentOf(p, x.id) && !x.drawer && !x.chain)!;
    const d = drawerOf(p, a.id) ?? addDrawer(p, a.id);
    for (const e of effectsOf(p, d)) removeEffect(p, e.id);
    setSendMode(p, d, true);
    for (const name of effects) insertEffect(p, d, { def: catalogEffectDef(EFFECT_CATALOG.find((e) => e.name === name)!) });
    return { p, a };
  };
  // (from a one-jack return to a stereo Reverb: drawer.c drw_ends puts the return's l and r on their own sides; from a
  // stereo end to a one-jack return: drw_step feeds the Output's r too, as the dry sound feeds it)
  const cases: [string[], [string, boolean][]][] = [
    [['Gated reverb'], [['Reverb', false]]],
    [['Reverb'], [['Gated reverb', true]]],
    [['Gated reverb'], [['Delay', false], ['Echo', true]]],
    [['Echo', 'Gated reverb'], [['Gated reverb', true]]],
  ];
  // (Scrounge is stereo, the 808 Kit mono; Verona Drum 1 with a send effect does not fit the FM-1, so no pick goes to it)
  for (const patchName of ['Scrounge', '808 Kit']) {
    it(`${patchName} (${patchName === '808 Kit' ? 'mono' : 'stereo'})`, async () => {
      const make = PRESETS[patchName];
      const diffs: string[] = [];
      for (const [from, to] of cases) {
        const fx = to.map(([name, send]) => known(name, send));
        const made = sending(make, from);
        rebuildDrawer(made.p, drawerScope(made.p, made.a)!, fx);
        const preset = capturePreset(made.p, made.a, 'ZZ SEND');
        const before = sending(make, from);
        const { why } = await pick(patchName, before.p, before.a.id, preset, fx.map((e) => e.structure));
        if (why) diffs.push(`${from.join(', ')} -> ${to.map(([n]) => n).join(', ')}: ${why}`);
      }
      expect(diffs).toEqual([]);
    }, 240_000);
  }
});

describe('in format 77: the FM-1 rebuilds a drawer of a patch it holds with the label rules and keeps its text table (D-1707)', () => {
  for (const [patchName, current] of Object.entries(PRESETS)) {
    // Oracle V now needs format 82. Capture the shipped 1.46 chain on its own instrument, not today's preset key.
    const historical = patchName === 'Oracle V';
    const make = historical ? () => releasePreset(patchName) : current;
    const probe = make();
    const inst = (probe.assemblies ?? []).find((a) => drawerScope(probe, a)?.effects.length);
    const pr = inst && (historical ? capturePreset(probe, inst, 'Init') : presetsOf(probe, inst).find((x) => x.factory && (drawerPresetInfo(x)?.count ?? 0) >= 2));
    if (!inst || !pr) continue;
    it(`${patchName}: every effect of its factory drawer in reverse, onto the format 77 binary`, async () => {
      const from = make();
      moveSettings(from, inst.id, 0.61);
      const before = make(), all = [...Array(drawerPresetInfo(pr)!.count).keys()];
      moveSettings(before, inst.id, 0.37);
      const v = variant(before, inst.id, pr, [...all].reverse(), 'ZZ REV', from)!;
      const held = encodePatch(before, false, LABEL_RULES), tabled = held[sectionCuts(held)![1]] & DEV_TABLE;
      const { why, bin } = await pick(patchName, before, inst.id, v.preset, v.drawer, LABEL_RULES);
      expect(why).toBeNull();
      expect(bin![1]).toBe(LABEL_RULES);
      expect(bin![sectionCuts(bin!)![1]] & DEV_TABLE).toBe(tabled);   // (a text table kept; Silver Box and Algo Four have none)
      if (['Cassia 1', 'Meridian 8', 'Verona Drum 1'].includes(patchName)) expect(tabled).toBe(DEV_TABLE);
    }, 240_000);
  }
});
