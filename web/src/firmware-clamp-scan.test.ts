// SPDX-License-Identifier: GPL-3.0-only
// The FM-1 clamps every parameter to its range as a patch loads (and on eng_set_param / eng_knob_param): Q16 value v of
// parameter j of def d kept within [def_pmin(d, j), par_reach(d, j)] (DEF_TOP, the Delay's time DELAY_TIME_TOP), the Output level
// past its top to its default. Owner ruling 2026-12-05: those bounds change no factory, community or example value. This
// scans every patch (as loaded and as written before validatePatch clamped it), both morph sides, and every factory device
// preset applied to each instrument, against the firmware's bounds plus PAR_LIMITS below.
import { describe, expect, it, vi } from 'vitest';
import type { AssemblyInst } from './assembly';
import { communityEntries, loadCommunity } from './community';
import { relocatedPatches } from './community-factory';
import { applyPreset, presetsOfStructure } from './device-presets';
import './factory-presets';   // (registers the factory presets presetsOfStructure lists)
import { drawerPresetInfo } from './fx-preset-format';
import { DEFS } from './modules';
import { EDITOR_ONLY, type ParamDef, type Patch } from './patch';
import type * as PatchModule from './patch';
import { toQ16 } from './patchbin';
import { EXAMPLE_PRESETS, FM1_PRESETS } from './presets';
import { rowOrder, structureOf } from './structure';

/** what validatePatch was handed, before it clamped anything: the RAW values */
const raws = vi.hoisted(() => [] as { where: string; raw: unknown }[]);
const current = vi.hoisted(() => ({ where: '' }));
vi.mock('./patch', async (orig) => {
  const actual = await orig<typeof PatchModule>();
  return { ...actual, validatePatch: (raw: unknown, defs: Parameters<typeof actual.validatePatch>[1]) => {
    raws.push({ where: current.where, raw: structuredClone(raw) });
    return actual.validatePatch(raw, defs);
  } };
});

/** MUST match firmware/src/engine.c PAR_LIMITS: parameters whose firmware bounds are wider than [min, top] (modules.ts
 *  `limits`: control values patches set past ±4, a community kit's LFO at 100 Hz) */
const PAR_LIMITS: { type: string; param: string; lo: number; hi: number }[] = [
  { type: 'const', param: 'value', lo: -16, hi: 16 },
  { type: 'scale', param: 'gain', lo: -16, hi: 16 },
  { type: 'scale', param: 'offset', lo: -16, hi: 16 },
  { type: 'math', param: 'ka', lo: -16, hi: 16 },
  { type: 'math', param: 'kb', lo: -16, hi: 16 },
  { type: 'math', param: 'off', lo: -16, hi: 16 },
  ...Array.from({ length: 8 }, (_, k) => ({ type: 'select', param: `v${k + 1}`, lo: -16, hi: 16 })),
  { type: 'lfo', param: 'rate', lo: 0.02, hi: 100 },
];
const DELAY_REACH_MAX = 15200;   // firmware/src/defs.h: engine.c DELAY_TIME_TOP = DELAY_REACH_MAX * ENG_ONE

/** firmware bounds, Q16: [def_pmin, par_reach], widened by PAR_LIMITS */
function fwBounds(type: string, pd: ParamDef, limits = true): [number, number] {
  const l = limits ? PAR_LIMITS.find((x) => x.type === type && x.param === pd.name) : undefined;
  if (l) return [toQ16(l.lo), toQ16(l.hi)];
  if (type === 'delay' && pd.name === 'time') return [toQ16(pd.min), DELAY_REACH_MAX * 65536];
  return [toQ16(pd.min), toQ16(pd.top ?? pd.max)];
}

/** every value the firmware would change (a non-number goes to its default and is reported too) */
function offenders(where: string, modules: unknown, limits = true): string[] {
  const out: string[] = [];
  if (!Array.isArray(modules)) return out;
  for (const m of modules as { type?: string; params?: unknown; paramsB?: unknown }[]) {
    const d = m && typeof m.type === 'string' ? DEFS[m.type] : undefined;
    if (!d || EDITOR_ONLY.has(m.type!)) continue;
    const a = (m.params ?? {}) as Record<string, unknown>, b = m.paramsB as Record<string, unknown> | undefined;
    for (const [side, vals] of [['A', a], ['B', b]] as const) {
      if (!vals || typeof vals !== 'object') continue;
      for (const pd of d.params) {
        const v = vals[pd.name] ?? (side === 'B' ? a[pd.name] : undefined) ?? pd.default;
        const [lo, hi] = fwBounds(m.type!, pd, limits);
        const q = typeof v === 'number' && Number.isFinite(v) ? toQ16(v) : NaN;
        if (!(q >= lo && q <= hi)) out.push(`${m.type}.${pd.name} [${pd.min}, ${pd.max}${pd.top !== undefined ? `, top ${pd.top}` : ''}] ${side}=${String(v)} @ ${where}`);
      }
    }
  }
  return out;
}

/** each factory preset of each instrument, applied (once per structure), and its raw values against its rows */
function presetOffenders(where: string, p: Patch, seen: Set<string>, limits = true): string[] {
  const out: string[] = [];
  for (const a of p.assemblies ?? []) {
    const s = structureOf(p, a);
    if (seen.has(s)) continue;
    seen.add(s);
    for (const pr of presetsOfStructure(s).filter((x) => x.factory)) {
      if (!drawerPresetInfo(pr)) {
        const rows = rowOrder(p, a);
        pr.values.forEach((v, i) => {
          const r = rows[i], m = r && p.modules.find((x) => x.id === r.module), pd = m && DEFS[m.type]?.params.find((q) => q.name === r.param);
          if (!m || !pd || EDITOR_ONLY.has(m.type)) return;
          const [lo, hi] = fwBounds(m.type, pd, limits), q = toQ16(v);
          if (!(q >= lo && q <= hi)) out.push(`${m.type}.${pd.name} [${pd.min}, ${pd.max}${pd.top !== undefined ? `, top ${pd.top}` : ''}] raw preset=${v} @ ${where} › ${pr.name}`);
        });
      }
      const c = structuredClone(p), ca = c.assemblies!.find((x: AssemblyInst) => x.id === a.id)!;
      if (applyPreset(c, ca, pr, true)) out.push(...offenders(`${where} › preset ${pr.name}`, c.modules, limits));
    }
  }
  return out;
}

async function scan(limits: boolean): Promise<{ loaded: string[]; raw: string[]; presets: string[]; count: number }> {
  const loaded: string[] = [], presets: string[] = [], seen = new Set<string>();
  let count = 0;
  raws.length = 0;
  const visit = (where: string, p: Patch): void => {
    count++;
    loaded.push(...offenders(where, p.modules, limits));
    presets.push(...presetOffenders(where, p, seen, limits));
  };
  for (const [name, make] of Object.entries(FM1_PRESETS)) { current.where = `factory ${name}`; visit(current.where, make()); }
  for (const [name, make] of Object.entries(EXAMPLE_PRESETS)) { current.where = `example ${name}`; visit(current.where, make()); }
  for (const [name, make] of Object.entries(relocatedPatches)) { current.where = `community-factory ${name}`; visit(current.where, make()); }
  current.where = 'community';
  const community = await loadCommunity();
  expect(community.length).toBe(communityEntries().length);
  for (const c of community) {
    expect(c.patch, `community ${c.entry.title} decodes`).toBeDefined();
    visit(`community ${c.entry.title}`, c.patch!);
  }
  const raw = raws.flatMap(({ where, raw: r }) => r && typeof r === 'object' && 'modules' in r
    ? offenders(`${'name' in r ? String(r.name) : where} (raw, read while opening ${where})`, r.modules, limits) : []);
  return { loaded, raw, presets, count };
}

describe('firmware parameter clamp changes no shipped value', () => {
  it('factory, examples, community (as loaded and raw, both morph sides) and every factory preset applied: 0 values changed', async () => {
    const r = await scan(true);
    expect(r.count).toBeGreaterThan(50);
    expect(r.loaded).toEqual([]);
    expect(r.raw).toEqual([]);
    expect(r.presets).toEqual([]);
  }, 600_000);

  it('PAR_LIMITS mirrors modules.ts limits', () => {
    for (const [type, d] of Object.entries(DEFS)) for (const pd of d.params) {
      const l = PAR_LIMITS.find((x) => x.type === type && x.param === pd.name);
      expect(l ? [l.lo, l.hi] : undefined, `${type}.${pd.name}`).toEqual(pd.limits);
    }
  });
});
