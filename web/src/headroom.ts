// SPDX-License-Identifier: GPL-3.0-only
// Headroom (#440): no factory patch clips, nor any factory preset of its engines. The ways a patch is played for that:
// its own values and each of its engines at each factory preset, with as many keys held as the engine has voices (at most
// 8: 60 64 67 71 72 76 79 83, the voices' count read after the preset), its Drum maps' keys all held (a kit, 8 Lire), and
// its transport running each pattern that has notes, a pattern with FILL conditions also with FILL held (#852). gen-presets
// and gen-xl set every factory patch's Output so the loudest of these peaks at HEADROOM at most (scripts/factory-build.ts
// headroom); headroom.test.ts keeps it so.
import { applyPreset, currentValues, presetsOf } from './device-presets';
import { Engine } from './engine';
import { instIsEngine } from './engines';
import { deviceModules, parentOf } from './assembly';
import { DEVICE_SR } from './modules';
import type { Patch } from './patch';
import { COND_FILL, COND_NOT } from './track';

/** the most a factory patch's Output peaks, played every way `plays` lists (under 1 by a margin: the FM-1's fixed point
 * engine and other keys can run a little hotter) */
export const HEADROOM = 0.88;
/** the keys held, the first min(voices, 8) of them */
export const CHORD = [60, 64, 67, 71, 72, 76, 79, 83];

export interface Play {
  /** what is played: "patch" or the engine and preset, then how ("8 keys", "kit", "run") */
  label: string;
  patch: Patch;
  notes: number[];
  run: boolean;
  /** the pattern selected (0 = pattern 1) while it runs */
  pattern?: number;
  /** FILL held while it runs */
  fill?: boolean;
  /** Longer safety audition for the scoped factory banks (#833). */
  phrase?: boolean;
  seconds?: number;
}

export const voicesIn = (p: Patch, ids: number[]): number => {
  const set = new Set(ids);
  return Math.max(1, ...p.modules.filter((m) => m.type === 'alloc' && set.has(m.id)).map((m) => Math.round(m.params.voices as number)));
};
/** the patterns that play something when the transport runs (0 = pattern 1; a Sequencer module runs in all of them) */
export function patterns(p: Patch): number[] {
  const out = new Set<number>();
  for (const m of p.modules) {
    if (m.type === 'seq') out.add(0);
    if (m.type !== 'steps') continue;
    if (m.notes?.length) out.add(0);
    (m.patterns ?? []).forEach((q, i) => q?.notes?.length && out.add(i + 1));
  }
  return [...out].sort((a, b) => a - b);
}
/** the patterns (as `patterns`) whose notes change with FILL held: a note with a FILL or NOT FILL condition */
export function fillPatterns(p: Patch): number[] {
  const out = new Set<number>();
  const fills = (notes: { cond?: number }[] | undefined): boolean => !!notes?.some((n) => ((n.cond ?? 0) & ~COND_NOT) === COND_FILL);
  for (const m of p.modules) {
    if (m.type !== 'steps') continue;
    if (fills(m.notes)) out.add(0);
    (m.patterns ?? []).forEach((q, i) => fills(q?.notes) && out.add(i + 1));
  }
  return [...out].sort((a, b) => a - b);
}

const MELODIC_AUDITION = new Set(['Algo Four', 'Io 4', 'Monolith D', 'Sallen 20', 'Silver Box', 'Vernon 100', 'Wanderer']);
const DRUM_AUDITION = new Set(['Scrounge', 'Meridian 8', 'Perun 4', 'Spokes 6', 'Verona Drum 1', '808 Kit', '909 Kit', '<7PH', 'drum kit']);

export function ways(p: Patch, what: string, voices: number): Play[] {
  const n = Math.min(8, voices);
  const out: Play[] = [{ label: `${what}, ${n} keys`, patch: p, notes: CHORD.slice(0, n), run: false }];
  for (const dm of p.modules.filter((m) => m.type === 'drummap')) {
    const keys = [...new Set(Array.from({ length: 8 }, (_, r) => Math.round(dm.params[`n${r + 1}`] as number)))];
    out.push({ label: `${what}, its Drum map's keys`, patch: p, notes: keys, run: false });
  }
  for (const k of patterns(p)) out.push({ label: `${what}, running pattern ${k + 1}`, patch: p, notes: [], run: true, pattern: k, ...(DRUM_AUDITION.has(p.name) ? { seconds: 16 } : {}) });
  for (const k of fillPatterns(p)) out.push({ label: `${what}, running pattern ${k + 1} with FILL held`, patch: p, notes: [], run: true, pattern: k, fill: true, ...(DRUM_AUDITION.has(p.name) ? { seconds: 16 } : {}) });
  if (MELODIC_AUDITION.has(p.name)) out.push({ label: `${what}, register and phrase`, patch: p, notes: [], run: false, phrase: true, seconds: 16 });
  return out;
}

/** every way a factory patch is played for its headroom: as it is, then each engine at each of its factory presets (but
 * one it is at already) */
export function plays(p: Patch): Play[] {
  const out = ways(p, 'patch', voicesIn(p, p.modules.map((m) => m.id)));
  const engines = (p.assemblies ?? []).filter((a) => !parentOf(p, a.id) && (instIsEngine(p, a) || a.name === '808 kit' || a.name === '909 kit'));
  engines.forEach((a0, ei) => {
    for (const preset of presetsOf(p, a0)) {
      const now = currentValues(p, a0);
      if (now.length === preset.values.length && now.every((v, i) => Math.abs(v - preset.values[i]) < 1e-6)) continue; // (the patch as it is)
      const q = structuredClone(p);
      const a = (q.assemblies ?? []).filter((x) => !parentOf(q, x.id) && (instIsEngine(q, x) || x.name === '808 kit' || x.name === '909 kit'))[ei];
      if (!applyPreset(q, a, preset)) continue;
      out.push(...ways(q, `${a.name ?? 'engine'} ${preset.name}`, voicesIn(q, deviceModules(q, a))));
    }
  });
  return out;
}

/** a play rendered for `secs` at `sr`: its left and right channels */
export function renderPlay(w: Play, secs: number, sr = DEVICE_SR): [Float32Array, Float32Array] {
  secs = Math.max(secs, w.seconds ?? 0);
  const e = new Engine(sr);
  e.load(w.patch);
  if (w.pattern) e.setPattern(w.pattern);
  if (w.fill) e.setFill(true);
  e.transport(w.run);
  for (const k of w.notes) e.noteOn(k, 1);
  const l = new Float32Array(Math.round(sr * secs));
  const r = new Float32Array(l.length);
  if (w.phrase) {
    const events: { at: number; note: number; on: boolean; vel: number }[] = [];
    const hit = (at: number, duration: number, note: number, vel = 100 / 127): void => {
      events.push({ at, note, on: true, vel }, { at: at + duration, note, on: false, vel });
    };
    hit(0, 2, 36); hit(3, 2, 60); hit(6, 1, 84, 0.5);
    [48, 55, 60, 63, 67, 70, 67, 63].forEach((note, i) => hit(8 + i * 0.35, 0.25, note, i % 2 ? 0.55 : 1));
    [48, 55, 60].forEach((note) => hit(12, 1, note));
    events.sort((a, b) => a.at - b.at || Number(a.on) - Number(b.on));
    let next = 0;
    for (let offset = 0; offset < l.length; offset += 128) {
      while (next < events.length && events[next].at * sr <= offset) {
        const ev = events[next++];
        if (ev.on) e.noteOn(ev.note, ev.vel); else e.noteOff(ev.note);
      }
      e.render(l.subarray(offset, offset + 128), r.subarray(offset, offset + 128));
    }
  } else e.render(l, r);
  return [l, r];
}

/** the FM-1's analog output with GLO > SOUND > OUTPUT > OUTPUT at MONO (#612): both sides carry (L + R) / 2 (at MONO L the left side
 * only, the right silent), which never peaks above the louder side, so the stereo headroom covers it (firmware audio.c,
 * `out_mono`) */
export const monoOf = (l: number, r: number): number => (l + r) / 2;

/** a play's peaks over `secs` (at the FM-1's rate) at the patch's Output level: both channels, and their mono sum (monoOf) */
export function peaksOfPlay(w: Play, secs: number, sr = DEVICE_SR): { stereo: number; mono: number } {
  const [l, r] = renderPlay(w, secs, sr);
  let stereo = 0, mono = 0;
  for (let i = 0; i < l.length; i++) {
    stereo = Math.max(stereo, Math.abs(l[i]), Math.abs(r[i]));
    mono = Math.max(mono, Math.abs(monoOf(l[i], r[i])));
  }
  return { stereo, mono };
}

/** a play's peak over `secs` (at the FM-1's rate), both channels, at the patch's Output level (the engine clamps at 1: lower the Output first
 * to see past it) */
export function peakOfPlay(w: Play, secs: number, sr = DEVICE_SR): number {
  const [l, r] = renderPlay(w, secs, sr);
  let peak = 0;
  for (let i = 0; i < l.length; i++) peak = Math.max(peak, Math.abs(l[i]), Math.abs(r[i]));
  return peak;
}

/** the ways of playing these patches that peak at `limit` or more over `secs`, as "name: how peaks x" */
export function overHeadroom(patches: [string, () => Patch][], secs: number, limit: number): string[] {
  const over: string[] = [];
  for (const [name, make] of patches)
    for (const w of plays(make())) {
      const peak = peakOfPlay(w, secs);
      if (peak >= limit) over.push(`${name}: ${w.label} peaks ${peak.toFixed(3)}`);
    }
  return over;
}
