// SPDX-License-Identifier: GPL-3.0-only
// Format 77's label rules in the device pages section (D-1707, patchbin.ts deviceRecord): P a later page's empty name, T
// a module type's name in one byte, C a parameter's choices as position names in three, D the text table. The editor
// reads every binary back to the same patch (bin-parse.ts, patch-reader.ts), the effect definitions stay literal, and the
// factory patches save what build/design/next-focus/label-bytes.md measured.
import { describe, expect, it } from 'vitest';
import RAW from './community.json';
import { parseBinary, sectionCuts } from './bin-parse';
import { effectDefinition } from './effect-def';
import { catalogEffectDef, EFFECT_CATALOG } from './fx-drawer';
import { DEFS } from './modules';
import { emptyPatch, type Patch } from './patch';
import { readFromFm1 } from './patch-reader';
import {
  baseFormat, builtinNames, COUNTED, DEV_TABLE, encodePatch, FLAG_DEVICES, FORMAT_CABLE16, LABEL_RULES, layout, LEGACY_CABLES,
  NAMES_BUILT, PACKED, SLIM, TEXT_REF, TEXT_TYPE, TYPE_ORDER,
} from './patchbin';
import { deviceView } from './poly';
import { FM1_PRESETS } from './presets';
import { decodeShare } from './share';

/** what each rule set saves on the factory patches (bytes off `need`): P + C + T (the LABEL_RULES form) and with the text
 *  table (the TABLE form); label-bytes.md's "Combined" columns. 8 Lire and Elvira 2 are 1 B short of the study: their
 *  format 54 has no side section, which every binary from format 67 carries (its count byte) */
const SAVES: Record<string, [number, number]> = {
  'Monolith D': [109, 220], 'Silver Box': [40, 40], 'Hera 6': [45, 72], 'Sallen 20': [40, 86],
  'Expander S': [109, 118], 'Algo Four': [92, 92], Canvas: [118, 379], Wanderer: [134, 254], 'Briefcase 3': [41, 86],
  'Io 4': [86, 125], 'Vernon 100': [39, 180], '8 Lire': [40, 209], 'Elvira 2': [116, 405], Scrounge: [70, 266],
  'Meridian 8': [156, 550], '808 Kit': [6, 124], '909 Kit': [6, 93], 'Cassia 1': [307, 319], 'Verona Drum 1': [92, 336],
  'Shush 101': [58, 66],
};

const factory = (): [string, Patch][] => Object.keys(FM1_PRESETS).map((n) => [n, FM1_PRESETS[n]()]);
const community = async (): Promise<[string, Patch][]> =>
  Promise.all((RAW as { title: string; code: string }[]).map(async (e): Promise<[string, Patch]> => [e.title, await decodeShare(e.code, DEFS)]));

/** the device pages section of a binary (its bytes from the count on) */
const devicesOf = (bin: Uint8Array): Uint8Array => bin.subarray(sectionCuts(bin)![1]);

describe('format 77 label rules', () => {
  it('keeps the measured savings on older factory patches and uses the table on Oracle V', () => {
    const got: Record<string, [number, number]> = {};
    for (const [name, p] of factory()) {
      const l = layout(p);
      const was = Math.min(l.base.bytes, l.counted, l.slim);
      if (name === 'Oracle V') {
        // Its new structure needs format 82. There is no longer a pre-77 binary to measure it against.
        expect(l.v).toBe(PACKED);
        expect(l.tabled).toBeLessThan(l.labels);
        expect(devicesOf(encodePatch(p, true, LABEL_RULES))[0] & DEV_TABLE).toBeTruthy();
        continue;
      }
      got[name] = [was - l.labels, was - l.tabled];
      expect(l.v, name).toBeLessThan(LABEL_RULES);
    }
    expect(got).toEqual(SAVES);
  });

  it('reads format 77 as SLIM, and newer formats with the text table as without it', async () => {
    let comparedLegacy = false, comparedWide = false;
    for (const [name, p] of [...factory(), ...await community()]) {
      let own: Uint8Array;
      try {
        own = encodePatch(p, true, SLIM);   // (the same cable order: SLIM groups the cables)
      } catch { continue; }   // (a patch the device form cannot hold at all: no binary in any format)
      const rules = encodePatch(p, true, LABEL_RULES);
      // Neither forced layout can lower the format required by the device form (e.g. copies or cables).
      const { patch, groups } = deviceView(p, true);
      const wide = patch.cables.length > LEGACY_CABLES;
      const floor = wide ? FORMAT_CABLE16 : baseFormat(p, patch, groups);
      expect(own[1], name).toBe(Math.max(SLIM, floor));
      expect(rules[1], name).toBe(Math.max(LABEL_RULES, floor));
      if (!(rules[6] & FLAG_DEVICES)) continue;
      expect(rules.length, name).toBeLessThanOrEqual(own.length + 1);
      const a = readFromFm1(own, { name }), b = readFromFm1(rules, { name });
      if (!a) continue;   // (a binary this reader does not take in its SLIM form either: nothing to compare)
      expect(b, name).not.toBeNull();
      expect(JSON.stringify(b!.patch), name).toBe(JSON.stringify(a!.patch));
      if (own[1] < LABEL_RULES) comparedLegacy = true;
      if (wide && (devicesOf(rules)[0] & DEV_TABLE)) {
        expect(devicesOf(own)[0] & DEV_TABLE, name).toBe(0);
        comparedWide = true;
      }
    }
    expect(comparedLegacy).toBe(true);
    expect(comparedWide).toBe(true);
  }, 600_000);

  it('uses each rule on a patch that needs it', () => {
    const bin = encodePatch(FM1_PRESETS['Cassia 1'](), true, LABEL_RULES);
    const dev = devicesOf(bin);
    expect(dev[0] & DEV_TABLE).toBe(DEV_TABLE);
    const b = parseBinary(bin)!;
    // T: the Delay and the Reverb are their types' names, one byte each
    expect(b.devices.map((d) => d.name)).toEqual(expect.arrayContaining(['Delay', 'Reverb']));
    expect(Array.from(dev).filter((x) => (x & 0xc0) === TEXT_TYPE).length).toBeGreaterThan(0);
    // C: LINE 1's WAVE row names the Phase Distortion module's own choices
    expect(Array.from(dev).some((x, i) => x === (NAMES_BUILT | 8) && TYPE_ORDER[dev[i + 1]] !== undefined)).toBe(true);
    // D: a reference
    expect(Array.from(dev).some((x) => x & TEXT_REF)).toBe(true);
  });

  it('finds built-in choices, the row\'s own first, never a list the firmware writes by code', () => {
    const t = TYPE_ORDER.indexOf('lfo'), j = DEFS.lfo.params.findIndex((q) => q.choices);
    const names = DEFS.lfo.params[j].choices!.slice(0, 2).map((c) => String(c).toUpperCase());
    expect(builtinNames(names, [t, j])).toEqual([t, j]);
    expect(builtinNames(['C-1', 'C#-1'])).toBeUndefined();   // (NOTE_NAMES: CODED_CHOICES)
    expect(builtinNames([])).toBeUndefined();
  });

  it('keeps older formats byte for byte and an empty patch without devices', () => {
    for (const [name, p] of factory()) {
      const l = layout(p);
      expect(encodePatch(p, true)[1], name).toBe(l.v);
      expect(devicesOf(encodePatch(p, true, COUNTED))[0] & DEV_TABLE, name).toBe(0);
    }
    expect(encodePatch(emptyPatch('x'), true, LABEL_RULES)[1]).toBe(LABEL_RULES);
  });

  it('writes every effect definition literal: no text table for the FM-1 to splice', () => {
    for (const e of EFFECT_CATALOG) {
      const def = catalogEffectDef(e);
      const bytes = effectDefinition(def, e.name).bytes;
      const bin = bytes.subarray(28 + 3 * bytes[11] + bytes[10] + 2);   // (the body: after the ports, the targets and its length)
      expect(bin[0], e.name).toBe(0xa1);
      expect(bin[1], e.name).toBeLessThan(LABEL_RULES);
      if (bin[6] & FLAG_DEVICES) expect(devicesOf(bin)[0] & DEV_TABLE, e.name).toBe(0);
    }
  });
});
