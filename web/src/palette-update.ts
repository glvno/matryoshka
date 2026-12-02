// SPDX-License-Identifier: GPL-3.0-only
// Update palette (owner 2026-12-02, Q15, issue #1540): one action that brings a palette's entries onto today's versions.
// "N entries use older versions · Update palette". For a saved palette (this file): each sound's older instruments are
// updated (Q14, patch-update.ts updateInstrumentsIn: today's version, values carried) and the presets it carries
// translated for them (instrument.ts translatePreset); then a sound that is now a factory patch plus what presets hold
// is folded (Q19, convertible): it becomes that factory patch with presets, so Send to FM-1 points its entry at the
// factory slot instead of storing a patch. A sound that is neither is kept as a patch, said. One Undo puts every sound
// back. The FM-1's palette is updated by palette.ts (planUpdate, update), whose steps are Consolidate's (Fold anyway,
// Widen) with the same updates.
import { assemblyById } from './assembly';
import { applyPreset, type Preset } from './device-presets';
import { instrumentOf, isOlder, presetVersion, translatePreset, versionOf } from './instrument';
import type { Patch } from './patch';
import { convertible, nameConvertPresets, updateInstrumentsIn, type InstrumentUpdate } from './patch-update';
import { patchStructure, takeTempoAndPatterns } from './preset-fit';
import { soundOf, type PaletteSound } from './saved-palettes';
import { structureOf } from './structure';

/** a device of a patch on an older version of its instrument: its assembly, its label, the version's tag ("v1.13") */
export interface OlderDevice { asm: number; label: string; tag: string }

/** the devices of `p` made on an older version of their instrument (instrument.ts isOlder) */
export function olderDevices(p: Patch): OlderDevice[] {
  return (p.assemblies ?? []).flatMap((a) => {
    const id = instrumentOf(p, a), s = structureOf(p, a);
    return isOlder(id, s) ? [{ asm: a.id, label: a.label || a.name, tag: versionOf(id, s)?.tag ?? 'an older version' }] : [];
  });
}

/** what Update instrument did to one instrument, as the summary says it: "Algo Four v1.13 → v1.33 (not carried: Fold)" */
export function instrumentLine(u: InstrumentUpdate): string {
  const tag = (s: string): string => versionOf(u.instrument, s)?.tag ?? s;
  const lost = [
    ...(u.dropped.length ? [`not carried: ${u.dropped.join(', ')}`] : []),
    ...(u.defaulted.length ? [`new, at their defaults: ${u.defaulted.join(', ')}`] : []),
    ...(u.rescaled.length ? [`rescaled: ${u.rescaled.join(', ')}`] : []),
  ];
  return `${u.name} ${tag(u.from)} → ${tag(u.to)}${lost.length ? ` (${lost.join('; ')})` : ''}`;
}

/** what Update palette does to one entry: `sound` what it holds afterwards (absent: left as it is), `says` the summary's
 *  words for it, `older` it uses an older version (the count the palette shows) */
export interface SoundUpdate { sound?: PaletteSound; says: string; older: boolean }

/** `presets` (a sound's) translated for the instruments `updated` swapped in: a preset made on a version one of them
 *  left (presetVersion) is rewritten for the version it took, keeping its name; the rest as they are */
export function translatedPresets(presets: readonly Preset[], updated: readonly InstrumentUpdate[]): Preset[] {
  return presets.map((p) => {
    const u = updated.find((x) => x.from === presetVersion(p));
    const t = u && translatePreset(p, u.to, u.instrument);
    return t ? { ...t.preset, name: p.name } : p;
  });
}

/**
 * Update palette for one saved sound: its older instruments updated and its presets translated for them; then, when it
 * is a factory patch plus what presets hold (convertible) and not that factory patch already, the factory patch with
 * those presets (new ones named after the sound, nameConvertPresets), keeping the sound's tempo and patterns (they go
 * with the palette entry). Otherwise it is kept as a patch, and `says` why.
 */
export function updateSound(s: PaletteSound): SoundUpdate {
  const older = olderDevices(s.patch).length > 0;
  const up = older ? updateInstrumentsIn(s.patch) : null;
  const patch = up?.patch ?? s.patch, presets = up ? translatedPresets(s.presets, up.updated) : s.presets;
  const updated = up?.updated.map(instrumentLine) ?? [];
  const c = convertible(patch);
  if (c && patchStructure(c.base) !== patchStructure(patch)) {
    const named = nameConvertPresets(c, s.name), base = structuredClone(c.base);
    takeTempoAndPatterns(base, patch);
    c.presets.forEach((x, i) => {
      const a = assemblyById(base, x.asm);
      if (a) applyPreset(base, a, named[i]);
    });
    const names = named.map((p) => p.name);
    return {
      sound: soundOf(s.name, base, [...named, ...presets]), older,
      says: `folded: the factory ${c.factory} with preset${names.length > 1 ? 's' : ''} ${names.join(', ')}${updated.length ? `; updated ${updated.join(', ')}` : ''}`,
    };
  }
  if (up) return { sound: soundOf(s.name, patch, presets), older, says: `updated ${updated.join(', ')}` };
  if (older) return { older, says: `kept as it is: ${olderDevices(s.patch).map((d) => `${d.label} (${d.tag})`).join(', ')} could not be updated` };
  return { older, says: c ? `up to date: the factory ${c.factory} with presets` : 'up to date; kept as a patch because its modules or cables are its own, not a factory patch\'s' };
}

/** Update palette planned for a saved palette's sounds: each position's update (null: empty), how many use older versions
 *  and how many it would change */
export interface SavedUpdatePlan { updates: (SoundUpdate | null)[]; older: number; changes: number }

/** Update palette on a saved palette's sounds */
export function planSavedUpdate(sounds: readonly (PaletteSound | null)[]): SavedUpdatePlan {
  const updates = sounds.map((s) => (s ? updateSound(s) : null));
  return { updates, older: updates.filter((u) => u?.older).length, changes: updates.filter((u) => u?.sound).length };
}

/** "3 entries use older versions" (Q15's words), or for a palette with none that the update still folds, "2 entries can
 *  become presets"; null when Update palette would change nothing */
export function updateNote(older: number, changes: number): string | null {
  if (older) return `${older} entr${older === 1 ? 'y uses' : 'ies use'} older versions`;
  return changes ? `${changes} entr${changes === 1 ? 'y' : 'ies'} can become presets` : null;
}
