// SPDX-License-Identifier: GPL-3.0-only
// Which controls layout an install puts on the FM-1 (D-194, D-1962). Each layout has its own firmware image with its own
// factory region; the Install panel's box "Use legacy controls layout" picks the image, and the factory region follows
// the firmware (factory-content.ts pickSet). tools/fm1_install.py --controls takes the same default.
import { firmwareKind } from './felucca-store';

/** the bundled images (web/public/firmware, written by scripts/sync-firmware.mjs): each layout's files' stem, the key its
 *  sidecar names (tools/build.py LAYOUTS) */
export const IMAGE_STEM = { legacy: 'matryoshka-legacy', modern: 'matryoshka' } as const;
export type ImageLayout = keyof typeof IMAGE_STEM;

export const LEGACY_LABEL = ' Use legacy controls layout';
export const LEGACY_NOTE =
  'LEGACY is the controls of Matryoshka 1.44. The box is ticked when this FM-1 runs Matryoshka or waits in update mode, ' +
  'and unticked when it runs the official firmware, Felucca, Sloop or Official Open. To change the controls later, ' +
  'install again with the box changed: it takes about 2 minutes, and your patches, the palette and the settings stay.';

/** D-194: the box ticked (the LEGACY image) when the FM-1 runs any Matryoshka or sits in an update loader; unticked when
 *  it runs stock firmware, Felucca, Sloop, Official Open or anything else */
export function legacyByDefault(identity: string, loader: boolean): boolean {
  return loader || firmwareKind(identity) === 'matryoshka';
}
