// SPDX-License-Identifier: GPL-3.0-only
// The owner's report (2026-12-05): on Hera 6, picking a drawer preset without the factory Compressor (then named Duck)
// and then one with it (Init) named the rebuilt one "Compressor" (its definition's name, D-1239), and Save then made a
// new patch, the rebuilt drawer's new ids reading as a structure change (D-1699). Both steps as the editor makes them,
// on the editor's factory Hera 6 and on Hera 6 as read back from the FM-1's slot; the renumbering keeps every reference
// (a MIDI mapping on a drawer effect) and leaves what really differs (a mapping on another row) different. Since 1.37
// the factory names it Compressor (D-1249); a preset saved before then still names it Duck, and keeps that name.
import { readFileSync } from 'node:fs';
import { beforeEach, describe, expect, it } from 'vitest';
import { type AssemblyInst } from './assembly';
import { browserLibrary } from './assembly-match';
import { saveCandidate } from './candidate-save';
import { applyPreset, capturePreset, presetsOf, type Preset } from './device-presets';
import { alignDrawers } from './drawer-align';
import './factory-presets';
import { removeEffect } from './fx-drawer';
import { drawerScope } from './fx-preset';
import { drawerPresetInfo } from './fx-preset-format';
import { bindRow, unbindSource } from './midi-learn';
import { DEFS } from './modules';
import { validatePatch, type Patch } from './patch';
import { readFromFm1 } from './patch-reader';
import { planSave } from './patch-save';
import { encodePatch } from './patchbin';
import { patchStructure } from './preset-fit';
import { FM1_PRESETS } from './presets';
import { presetsHPatches } from '../scripts/factory-lz';

const mem = new Map<string, string>();
beforeEach(() => {
  mem.clear();
  (globalThis as { localStorage?: unknown }).localStorage = { getItem: (k: string) => mem.get(k) ?? null, setItem: (k: string, v: string) => void mem.set(k, v), removeItem: (k: string) => void mem.delete(k) };
});

const hera = (p: Patch): AssemblyInst => p.assemblies!.find((a) => a.label === 'Hera 6')!;
const effects = (p: Patch): AssemblyInst[] => drawerScope(p, hera(p))!.effects;
const labels = (p: Patch): string[] => effects(p).map((e) => e.label);

/** a user preset of Hera 6 with its drawer holding only its first effect, Drive (no factory Compressor) */
function driveOnly(from: Patch): Preset {
  const p = structuredClone(from);
  for (const e of effects(p).slice(1)) removeEffect(p, e.id);
  return capturePreset(p, hera(p), 'Drive Only');
}

/** the owner's steps on `opened`: the preset without the factory Compressor picked, then factory Init (the factory
 *  Compressor last, off) */
function ownerSteps(opened: Patch): Patch {
  const p = structuredClone(opened), a = hera(p);
  expect(applyPreset(p, a, driveOnly(opened), true)).toBe(true);
  expect(labels(p)).toEqual(['Drive']);
  const init = presetsOf(p, a).find((x) => x.factory && x.name === 'Init' && drawerPresetInfo(x));
  expect(init).toBeDefined();
  expect(applyPreset(p, a, init!, true)).toBe(true);
  return p;
}

const opened = (): Patch => validatePatch(FM1_PRESETS['Hera 6'](), DEFS);
const fromFm1 = (): Patch => {
  const slot = presetsHPatches(readFileSync(new URL('../../firmware/src/presets.h', import.meta.url), 'utf8')).find((x) => x.name === 'HERA 6')!;
  return readFromFm1(slot.bytes, { name: 'HERA 6', library: browserLibrary() })!.patch;
};

describe('the factory Compressor picked back after a preset without it (owner 2026-12-05)', () => {
  for (const [what, open] of [['the editor\'s factory Hera 6', opened], ['Hera 6 read back from the FM-1\'s slot', fromFm1]] as const) {
    it(`${what}: the rebuilt factory Compressor is named Compressor, as the preset names it and the FM-1 does (D-1239, D-1249)`, () => {
      const base = open();
      expect(labels(base)).toEqual(['Drive', 'Delay', 'Reverb', 'Compressor']);
      const p = ownerSteps(base);
      expect(labels(p)).toEqual(['Drive', 'Delay', 'Reverb', 'Compressor']);
      // (new effects: the rebuild added Delay, Reverb and the Compressor from their definitions)
      expect(effects(p).slice(1).map((e) => e.id)).not.toEqual(effects(base).slice(1).map((e) => e.id));
    });

    it(`${what}: a preset saved before 1.37, naming it Duck, puts it back as Duck: the saved name is the user's (D-1239, D-1249)`, () => {
      const base = open(), old = structuredClone(base);
      effects(old)[3].label = 'Duck';
      const saved = capturePreset(old, hera(old), 'Saved In 1.36');
      expect(saved.fx?.at(-1)?.name).toBe('Duck');
      const p = structuredClone(base), a = hera(p);
      expect(applyPreset(p, a, driveOnly(base), true)).toBe(true);
      expect(applyPreset(p, a, saved, true)).toBe(true);
      expect(labels(p)).toEqual(['Drive', 'Delay', 'Reverb', 'Duck']);
    });

    it(`${what}: Save finds nothing to save, and a candidate's Save… nothing either (D-1699)`, () => {
      const base = open(), p = ownerSteps(base);
      expect(patchStructure(p)).not.toBe(patchStructure(base));
      const plan = planSave(p, base);
      expect(plan.patch).toBe('');
      expect(plan.devices).toEqual([]);
      // (Save… names the factory preset the sound plays and stores nothing)
      const r = saveCandidate(p, base, 'Hera 6 B', (x) => encodePatch(x, true));
      expect(r).toEqual({ kind: 'presets', line: 'Hera 6 is factory preset Init', made: [] });
    });
  }

  it('alignDrawers renumbers the rebuilt effects to the opened patch\'s, the FM-1\'s binary byte for byte as before', () => {
    const base = opened(), p = ownerSteps(base);
    const aligned = alignDrawers(p, base);
    expect(aligned).not.toBe(p);
    expect(patchStructure(aligned)).toBe(patchStructure(base));
    expect(effects(aligned).map((e) => e.id)).toEqual(effects(base).map((e) => e.id));
    // (a patch with nothing to renumber is given back as it is)
    expect(alignDrawers(base, base)).toBe(base);
  });

  it('a MIDI mapping on a drawer effect goes with the renumbering: mapped as opened, the same patch', () => {
    const base = opened();
    const reverb = (p: Patch): AssemblyInst => effects(p)[2];
    const row = (p: Patch): { module: number; param: string } => reverb(p).params[0];
    expect(bindRow(base, { src: 21, ...row(base) })).toBe(true);
    const p = ownerSteps(base);
    // (the user maps the rebuilt Reverb's row again)
    unbindSource(p, 21);
    expect(bindRow(p, { src: 21, ...row(p) })).toBe(true);
    expect(planSave(p, base).patch).toBe('');
  });

  it('a mapping on another row of that drawer effect is a difference: a new patch', () => {
    const base = opened();
    const reverb = (p: Patch): AssemblyInst => effects(p)[2];
    expect(bindRow(base, { src: 21, ...reverb(base).params[0] })).toBe(true);
    const p = ownerSteps(base);
    unbindSource(p, 21);
    expect(bindRow(p, { src: 21, ...reverb(p).params[1] })).toBe(true);
    expect(planSave(p, base).patch).not.toBe('');
  });
});
