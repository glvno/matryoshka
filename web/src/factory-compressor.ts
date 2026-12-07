// SPDX-License-Identifier: GPL-3.0-only
// The factory Compressor (D-1241, D-1249; named Duck until 1.37): the last effect of every melodic factory instrument's FX
// drawer, off as made. It is the Library's Compressor (its 1.27 drawer form, fx-drawer.ts catalogEffectDef) at SIDE = MIDI,
// so once switched on it ducks the whole sound to CC 119 on MIDI channel 16, the SC OUT of a factory drum machine on another
// FM-1 (D-1273, D-1368).
import type { AssemblyDef } from './assembly';
import type { PresetEffect } from './device-presets';
import { catalogEffectDef, EFFECT_CATALOG } from './fx-drawer';
import { DEFS } from './modules';
import { defStructureAndOrder } from './structure';

/** its card's name in the drawer: the Library's, as the FM-1 names it from its built-in record (D-1249) */
export const FACTORY_COMPRESSOR_NAME = 'Compressor';

/** Cassia 1's card name for it: Cassia 1 is the largest factory patch with a drawer, and with "Compressor" a Chorus added
 *  to its drawer took it past an FM-1 slot (owner 2026-12-06, D-1249) */
export const CASSIA_COMPRESSOR_NAME = 'Comp';

/** its card's name in factory instrument `name`'s drawer */
export const factoryCompressorName = (name: string): string => (name === 'Cassia 1' ? CASSIA_COMPRESSOR_NAME : FACTORY_COMPRESSOR_NAME);

/** its settings as made: the depth the crate's sidechain patch measured (−17.5 dB on a held pad). Channel 16, CC 119 and a
 *  0.1 s hold are the Compressor's own defaults for those rows (D-1273) */
export const FACTORY_COMPRESSOR_PARAMS: Readonly<Record<string, number>> = { thresh: -20, ratio: 8, attack: 0.003, release: 0.25, sidesrc: 1 };

/** the Compressor of the Library with the factory Compressor's settings */
export function factoryCompressorDef(): AssemblyDef {
  const def = catalogEffectDef(EFFECT_CATALOG.find((e) => 'type' in e.source && e.source.type === 'dyn')!);
  for (const m of def.modules) if (m.type === 'dyn') Object.assign(m.params, FACTORY_COMPRESSOR_PARAMS);
  return def;
}

let cached: { effect: PresetEffect; values: number[] } | undefined;
/** the factory Compressor as an effect of an FX drawer preset (FXD1, fx-preset-format.ts): its structure and definition,
 *  and its card rows as made in canonical row order (the factory FX presets hold it off at these) */
export function factoryCompressorPresetEffect(): { effect: PresetEffect; values: number[] } {
  if (!cached) {
    const def = factoryCompressorDef();
    const { structure, order } = defStructureAndOrder(def);
    const values = order.map((i) => {
      const r = def.params[i];
      const m = def.modules.find((x) => x.id === r.module)!;
      return m.params[r.param] ?? DEFS[m.type].params.find((pd) => pd.name === r.param)!.default;
    });
    cached = { effect: { name: FACTORY_COMPRESSOR_NAME, structure, def }, values };
  }
  return { effect: { ...cached.effect, def: structuredClone(cached.effect.def) }, values: [...cached.values] };
}
