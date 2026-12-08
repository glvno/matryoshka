// SPDX-License-Identifier: GPL-3.0-only
// Palette scenes (#1481): a palette entry that loads presets into the patch playing instead of loading a patch. It names a
// preset for some of a patch's devices (1 to SCENE_DEVS), leaves every other device as it plays, and lands at the next
// bar line or at once (protocol.ts PaletteEntry.scene, the marker device). This file is the editor's model of making
// one: the rows Save scene… offers (one per device of the patch with presets, in the FM-1's page order, each with the
// presets it can load and the one it starts on), the name it starts with, and the sound it saves (the patch with the
// presets picked loaded). The dialog is palette-scene-view.ts; palette.ts saves (add with `scene`) and recalls it.
import { assemblyById } from './assembly';
import { applyPreset, presetsOf, sameName, type Preset } from './device-presets';
import { drawerScope } from './fx-preset';
import type { Patch } from './patch';
import { layout } from './patchbin';
import { entryAssembly, samePreset, truePresetName } from './preset-fit';
import { devicePresetName, SCENE_DEVS, type PaletteEntry } from './protocol';
import type { SoundScene } from './saved-palettes';
import { structureAndRows } from './structure';

/** one device row of Save scene…: the device's assembly and card name, the presets it can load (the device's structure or
 *  its FX drawer's, D-1221: this browser's, then the FM-1's it lacks), and the one picked (null: Unchanged) */
export interface SceneRow { asm: number; label: string; options: Preset[]; pick: number | null }

/** "SCENE n", n the lowest whole number from 1 no scene of `names` takes (trimmed, case aside) */
export function nextSceneName(names: readonly string[]): string {
  const taken = new Set(names.map((n) => n.trim().toLowerCase()));
  let n = 1;
  while (taken.has(`scene ${n}`)) n++;
  return `SCENE ${n}`;
}

/**
 * The rows Save scene… shows for `patch`: each device (a top-level assembly, not an FX drawer or a chain) in the FM-1's
 * page order that has a preset it can load, with those presets: the ones this browser lists for it (factory, the user's)
 * whose structure is the device's or its FX drawer's (D-1221), then each of `onFm1` (the FM-1's own presets) of those
 * structures this browser has not got by that name. A device starts on the preset its values are exactly (its card's
 * preset name while true, D-1226), else Unchanged. `scene`: one being edited (the FM-1's entry, or a saved sound's): its
 * devices start on its presets instead, the others on Unchanged. At most SCENE_DEVS rows start set.
 */
export function sceneRows(patch: Patch, onFm1: readonly Preset[] = [], scene?: PaletteEntry | SoundScene): SceneRow[] {
  const named = new Map<number, string>();
  // (an entry's devices by index and structure, as the FM-1 finds them; a saved sound's by assembly, on its card's preset)
  if (scene && 'slot' in scene) {
    for (const d of scene.devices) {
      const a = entryAssembly(patch, d);
      if (a && !named.has(a.id)) named.set(a.id, d.name);
    }
  } else {
    for (const id of scene?.devices ?? []) {
      const n = assemblyById(patch, id)?.preset;
      if (n) named.set(id, n);
    }
  }
  let set = 0;
  return layout(patch).devs.flatMap((d) => {
    const a = d.asm === undefined ? undefined : assemblyById(patch, d.asm);
    if (!a || a.chain || a.drawer) return [];
    const mine = [structureAndRows(patch, a).structure, drawerScope(patch, a)?.structure];
    const options: Preset[] = presetsOf(patch, a).filter((p) => mine.includes(p.structure));
    for (const p of onFm1) if (mine.includes(p.structure) && !options.some((x) => x.structure === p.structure && sameName(x.name, p.name))) options.push({ ...p, name: devicePresetName(p.name) });
    if (!options.length) return [];
    const want = scene ? named.get(a.id) : a.preset && truePresetName(patch, a, onFm1) ? a.preset : undefined;
    const at = want === undefined ? -1 : options.findIndex((p) => samePreset(p.name, want));
    const pick = at >= 0 && set < SCENE_DEVS ? at : null;
    if (pick !== null) set++;
    return [{ asm: a.id, label: a.label || a.name, options, pick }];
  });
}

/** `patch` with each pick's preset loaded into its device, values only (the sound a scene saves: what its patch plays once
 *  it landed); a copy */
export function sceneSound(patch: Patch, picks: readonly { asm: number; preset: Preset }[]): Patch {
  const out = structuredClone(patch);
  for (const { asm, preset } of picks) {
    const a = assemblyById(out, asm);
    if (a) applyPreset(out, a, { ...preset, factory: undefined });
  }
  return out;
}
