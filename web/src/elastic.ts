// SPDX-License-Identifier: GPL-3.0-only
// How FM-1 firmware with elastic memory fits the effect lines of a patch that does not fit as saved (engine.c does the
// same as the patch loads). The saved values never change: with more room the next load takes them whole again.
import { rackPlan } from './rack-plan';
import { DEFS, DELAY_LENGTH_DEFAULT, DELAY_LENGTH_MAX, DELAY_LENGTH_MIN, delayLine, delayRateK } from './modules';
import { lockPlan } from './locks';
import type { Patch } from './patch';
import { deviceSection, mapRecord, rowParam } from './patchbin';
import type { DeviceGroup } from './poly';

const Q = 65536;
/** the lengths the FM-1 chooses are whole steps of this, ms */
const STEP = 10;
/** the levels that shorten Delays: the bypassed ones first, a step a level, then the active ones. Every level past them
 * parks one module more */
const SHORTEN = (2 * DELAY_LENGTH_MAX) / STEP;
/** the types whose line a bypassed module can do without (a DX7's and a Speak's hold more than sound) */
export const PARKABLE: Readonly<Record<string, true>> = { delay: true, reverb: true, chorus: true, grain: true, comb: true, string: true, limit: true, stutil: true };

/** a Delay's saved length, whole ms, as every firmware reads it */
export const lengthMs = (v = DELAY_LENGTH_DEFAULT): number => Math.min(DELAY_LENGTH_MAX, Math.max(DELAY_LENGTH_MIN, Math.round(v)));
/** did the user reserve this length? A reservation is one Q16 unit off its whole ms, which older firmware rounds away */
export const lengthReserved = (v = DELAY_LENGTH_DEFAULT): boolean => Math.round(v * Q) % Q !== 0;
/** the `length` value that reserves `ms` (the longest: one unit less, as the row's range ends there) */
export const reserveLength = (ms: number): number => {
  const l = lengthMs(ms);
  return l + (l === DELAY_LENGTH_MAX ? -1 : 1) / Q;
};

/** the settings that decide how much of its line a Delay reads (the heads and the wow only with Tape, which reads all of it) */
export const READS = ['time', 'sync', 'note', 'pingpong', 'rate', 'tape'];
/** the Delays (ids) with a READS setting that moves while the patch plays: a cable to a pin that controls it, an input route, a
 * morph B side, a P-lock of any pattern, a MIDI mapping. `p`: the device form of `source` */
function movedDelays(source: Patch, p: Patch): Set<number> {
  const out = new Set<number>();
  const mark = (i: number, par: number): void => {
    const m = p.modules[i];
    if (m.type === 'delay' && READS.includes(DEFS.delay.params[par].name)) out.add(m.id);
  };
  for (const m of p.modules)
    if (m.type === 'delay' && (m.paramsB || Object.entries(m.inputMap ?? {}).some(([port, names]) => port !== 'p1' && port !== 'p2' && names.some((n) => READS.includes(n)))
      || p.cables.some(({ to }) => to.module === m.id && (to.port === 'p1' || to.port === 'p2') && m.map?.[to.port]?.some((n) => READS.includes(n))))) out.add(m.id);
  for (const t of lockPlan(source, p)) for (const row of t.rows) for (const [i, par] of row) mark(i, par);
  if (source.midiLearn?.length) {
    const devices = deviceSection(source, p), maps = mapRecord(source, p, devices);
    const mapped = new Set<string>();
    for (let at = 1; at < maps.length; at += 5) {
      const i = maps[at + 1], par = maps[at + 2];
      mark(i, par);
      mapped.add(`${p.modules[i].id}/${par}`);
    }
    const modules = new Map(p.modules.map(m => [m.id, m]));
    for (const device of devices) for (const page of device.pages) for (const row of page.rows) {
      if (!row.also || !mapped.has(`${row.module}/${rowParam(modules.get(row.module)!.type, row.param)}`)) continue;
      for (const t of row.also) if (modules.get(t.module)?.type === 'delay' && READS.includes(t.param)) out.add(t.module);
    }
  }
  return out;
}

/** a line-type module's share as the FM-1 fits it (patchbin.ts LineUse) */
export interface ElasticLine { id: number; copies: number; bytes: number; savedBytes: number; parked: boolean; effectiveMs?: number }

/**
 * Fits the lines into `room` bytes at the lowest level that does: false, and `lines` as they were, when none does. A level
 * holds the bypassed Delays to a common longest length, a later one the active Delays too, never under what a Delay's
 * settings read (all of its length when it is synced, on Tape, moved or reserved, or shares an FX effect with one that is). With `park`, the last levels leave
 * bypassed modules without a line, the last module first. An FX effect's modules go
 * together, and stay when one of them is a Delay whose length the user reserved.
 */
export function fitLines(source: Patch, p: Patch, groups: readonly DeviceGroup[], lines: ElasticLine[], room: number, park: boolean): boolean {
  const index = new Map(p.modules.map((m, i) => [m.id, i]));
  const moved = movedDelays(source, p);
  const effects = rackPlan(source, { patch: p, groups })?.effects ?? [];
  const floors = new Map<number, number>();
  for (const l of lines) {
    const m = p.modules[index.get(l.id)!];
    if (m.type !== 'delay') continue;
    const s = m.params, k = delayRateK(s.rate ?? 0);
    const whole = lengthReserved(s.length) || moved.has(m.id) || (s.sync ?? 0) >= 0.5 || (s.tape ?? 0) >= 0.5;
    floors.set(m.id, whole ? DELAY_LENGTH_MAX : STEP * Math.ceil((Math.ceil(s.time ?? 250) * ((s.pingpong ?? 0) >= 0.5 ? 2 : 1)) / (STEP * k)));
  }
  const plan = lines.map((l) => {
    const m = p.modules[index.get(l.id)!];
    const set = effects.find((e) => e.targets.includes(l.id))?.targets ?? [l.id];
    const off = set.every((id) => p.modules[index.get(id)!].bypass);
    return { l, off, saved: lengthMs(m.params.length), floor: m.type === 'delay' ? Math.max(...set.map((id) => floors.get(id) ?? 0)) : undefined,
      last: off && PARKABLE[m.type] && !set.some((id) => { const x = p.modules[index.get(id)!]; return x.type === 'delay' && lengthReserved(x.params.length); }) ? Math.max(...set.map((id) => index.get(id)!)) : -1 };
  });
  const at = (level: number): { ms?: number; parked: boolean; bytes: number }[] => plan.map(({ l, off, saved, floor, last }) => {
    if (last >= p.modules.length - (level - SHORTEN)) return { ms: floor === undefined ? undefined : 0, parked: true, bytes: 0 };
    if (floor === undefined) return { parked: false, bytes: l.savedBytes };
    const steps = Math.min(SHORTEN / 2, Math.max(0, off ? level : level - SHORTEN / 2));
    const ms = Math.min(saved, Math.max(floor, DELAY_LENGTH_MAX - STEP * steps));
    return { ms, parked: false, bytes: 2 * delayLine(ms) * l.copies };
  });
  const fits = (level: number): boolean => at(level).reduce((n, x) => n + x.bytes, 0) <= room;
  let lo = 0, hi = SHORTEN + (park ? p.modules.length : 0);
  if (!fits(hi)) return false;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (fits(mid)) hi = mid; else lo = mid + 1;
  }
  at(lo).forEach((x, i) => {
    Object.assign(lines[i], { bytes: x.bytes, parked: x.parked });
    if (x.ms !== undefined) lines[i].effectiveMs = x.ms;
  });
  return true;
}
