// SPDX-License-Identifier: GPL-3.0-only
// The editor's Live pick of an FX drawer preset of another chain (D-1698): the FM-1 loads the preset itself (PRESET_LOAD,
// run here as the FM-1's UI in WebAssembly: pages_ui.c m1_preset_load, drawer.c's rebuild) instead of taking the whole
// patch, so the patch it then plays must be the editor's own load of that preset, module for module: the editor's live
// edits after it address its modules by index. Every factory instrument with a drawer, each variant of its first two
// factory drawer presets that keeps the first k of their effects (as the emulator scenarios make one), is picked;
// preset-live.ts drawerPickPlan must send each one, and the FM-1's patch after it must read as the editor's binary does.
import { existsSync, readFileSync, statSync } from 'node:fs';
import { resolve } from 'node:path';
import { beforeAll, describe, expect, it } from 'vitest';
import { parseBinary, type BinPatch } from './bin-parse';
import { applyPreset, presetsOf, type Preset } from './device-presets';
import './factory-presets';
import { Fm1Ui } from './fm1-ui';
import { drawerScope, resolveEffects } from './fx-preset';
import { drawerPresetInfo, drawerPresetValues, splitDrawerValues } from './fx-preset-format';
import type { Patch } from './patch';
import { binaryPage, encodePatch } from './patchbin';
import { encodePresetV2 } from './preset-v2';
import { drawerPickPlan } from './preset-live';
import { PRESETS } from './presets';
import { drawerPresetStructure } from './structure';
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

/** the user preset `as` made of factory drawer preset `pr` of instrument `asm` in `p` with its effects at `which`, in that
 *  order (its first k: main.ts __m1test.drawerPresetOnFm1's variant), its DRAWER section's structures; null: `which`
 *  names an effect it has not got */
function variant(p: Patch, asm: number, pr: Preset, which: readonly number[], as: string): { preset: Preset; drawer: string[] } | null {
  const a = p.assemblies!.find((x) => x.id === asm)!;
  const scope = drawerScope(p, a);
  const effects = scope && drawerPresetInfo(pr) ? resolveEffects(p, a, pr, scope) : null;
  if (!scope || !effects || typeof effects === 'string' || which.some((i) => i >= effects.length)) return null;
  const split = splitDrawerValues(pr.values, pr.values.length - 4 - effects.reduce((n, e) => n + 1 + e.rows, 0), effects.map((e) => e.rows));
  if (!split) return null;
  const kept = which.map((i) => effects[i]), drawer = kept.map((e) => e.structure);
  const values = drawerPresetValues(scope.base, split.rows, which.map((i) => split.effects[i]));
  return { preset: { structure: drawerPresetStructure(scope.base, drawer), name: as, values, fx: kept.map((e) => ({ name: e.name, structure: e.structure, def: e.def })) }, drawer };
}

/** where the FM-1's rebuilt binary `a` reads otherwise than the editor's `b` (null: nowhere). Not compared: the format
 *  byte (the FM-1 keeps the format of the patch it rebuilt, the editor writes the lowest that holds it, D-1041), the
 *  parameters a later format appends to a record (at their defaults), the cables' order (the FM-1 writes the rebuilt
 *  patch's cables ungrouped, drawer.c) and the drawer's effects' device names (the FM-1 names each as its definition does:
 *  a Duck is the built-in Compressor) */
function differs(a: BinPatch, b: BinPatch): string | null {
  const text = (x: unknown): string => JSON.stringify(x, (_k, v: unknown) => (v instanceof Map ? [...v] : v));
  if (a.modules.length !== b.modules.length) return `${a.modules.length} modules, the editor's ${b.modules.length}`;
  for (let i = 0; i < a.modules.length; i++) {
    const n = Math.min(a.modules[i].params.length, b.modules[i].params.length);
    if (text({ ...a.modules[i], params: a.modules[i].params.slice(0, n) }) !== text({ ...b.modules[i], params: b.modules[i].params.slice(0, n) }))
      return `module ${i}: ${text(a.modules[i])}, the editor's ${text(b.modules[i])}`;
  }
  if (text(a.cables.map(text).sort()) !== text(b.cables.map(text).sort())) return 'the cables';
  const effects = new Set(b.rack?.effects.map((e) => e.device));
  const unnamed = (x: BinPatch): BinPatch => ({ ...x, devices: x.devices.map((d, i) => (effects.has(i) ? { ...d, name: '' } : d)) });
  [a, b] = [unnamed(a), unnamed(b)];
  for (const k of Object.keys(b) as (keyof BinPatch)[]) {
    if (['version', 'modules', 'cables', 'cableForm'].includes(k) || text(a[k]) === text(b[k])) continue;
    const x = a[k], y = b[k], at = Array.isArray(x) && Array.isArray(y) ? x.findIndex((e, i) => text(e) !== text(y[i])) : -1;
    return at >= 0 ? `${k} ${at}: ${text((x as unknown[])[at])}, the editor's ${text((y as unknown[])[at])}` : `${k}: ${text(x)}, the editor's ${text(y)}`;
  }
  return null;
}

describe('a drawer preset of another chain loaded by the FM-1 itself (D-1698)', () => {
  for (const [patchName, make] of Object.entries(PRESETS)) {
    const probe = make();
    const drawered = (probe.assemblies ?? []).filter((a) => drawerScope(probe, a)?.effects.length);
    for (const inst of drawered) {
      it(`${patchName}: ${inst.label}: each variant's pick goes as PRESET_LOAD and leaves the FM-1 the editor's patch`, async () => {
        const factory = presetsOf(probe, inst).filter((x) => x.factory && (drawerPresetInfo(x)?.count ?? 0) >= 2);
        const diffs: string[] = [];
        let picked = 0;
        for (const pr of factory.slice(0, 2)) {
          const n = drawerPresetInfo(pr)!.count, all = [...Array(n).keys()];
          // its first k effects, every one but the first (Duck last, D-1244), every one in the reverse order
          for (const which of [...all.slice(1).map((k) => all.slice(0, k)), all.slice(1), [...all].reverse()]) {
            const before = make(), tag = `${pr.name} / ${which.join('')}`;
            const v = variant(before, inst.id, pr, which, `ZZ ${which.join('')}`);   // (12 characters at most: the binary's own)
            if (!v) continue;
            const ed = structuredClone(before);
            const a = ed.assemblies!.find((x) => x.id === inst.id)!;
            if (!applyPreset(ed, a, v.preset, true)) { diffs.push(`${tag}: the editor did not load it`); continue; }
            const plan = drawerPickPlan(before, ed, inst.id, v.preset, (x) => encodePatch(x));
            if (!plan) { diffs.push(`${tag}: not planned as a drawer pick`); continue; }
            const ui = await Fm1Ui.create(bytes);
            expect(ui.load(encodePatch(before), patchName.toUpperCase())).toBe(0);
            const r = ui.presetLoad(binaryPage(before, `a${inst.id}`, 0)![0], plan.key, plan.name, encodePresetV2({ values: v.preset.values, drawer: v.drawer }))!;
            const want = parseBinary(encodePatch(ed))!, got = parseBinary(r.bin);
            picked++;
            const why = r.put !== 0 || r.status !== 0 ? `stored ${r.put}, PRESET_LOAD status ${r.status}` : got ? differs(got, want) : 'the FM-1\'s binary does not read';
            if (why) diffs.push(`${tag}: ${why}`);
          }
        }
        expect(diffs).toEqual([]);
        if (factory.length) expect(picked).toBeGreaterThan(0);
      }, 120_000);
    }
  }
});
