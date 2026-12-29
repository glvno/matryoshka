// SPDX-License-Identifier: GPL-3.0-only
// Which controls layout an install puts on the FM-1 (D-194, D-1962). Each layout has its own firmware image with its own
// factory region; the Install panel's controls boxes pick the image, and the factory region follows
// the firmware (factory-content.ts pickSet). tools/fm1_install.py --controls takes the same default.
import { firmwareKind } from './felucca-store';

/** the bundled images (web/public/firmware, written by scripts/sync-firmware.mjs): each layout's files' stem, the key its
 *  sidecar names (tools/build.py LAYOUTS) */
export const IMAGE_STEM = { legacy: 'matryoshka-legacy', modern: 'matryoshka', modern146: 'matryoshka-modern146' } as const;
export type ImageLayout = keyof typeof IMAGE_STEM;

export const IMAGE_NAME: Record<ImageLayout, string> = {
  legacy: 'LEGACY', modern: 'MODERN', modern146: 'MODERN with 1.46.1 shortcuts',
};

export function factoryFile(layout: ImageLayout): string {
  return `${IMAGE_STEM[layout].replace('matryoshka', 'matryoshka-factory')}.bin`;
}

export const LEGACY_LABEL = ' Use legacy controls layout';
export const LEGACY_NOTE =
  'LEGACY is the controls of Matryoshka 1.44. The box is ticked when this FM-1 runs Matryoshka or waits in update mode, ' +
  'and unticked when it runs the official firmware, Felucca, Sloop or Official Open.';
export const MODERN_NOTE =
  'Leave both boxes unticked for the current MODERN shortcuts. Tick this box to keep the 1.46.1 shortcuts for tracks, ' +
  'patches, the palette, mute and solo on the latest firmware. To change controls later, install again. ' +
  'It takes about 2 minutes and keeps your patches, palette and settings.';

/** D-194: the box ticked (the LEGACY image) when the FM-1 runs any Matryoshka or sits in an update loader; unticked when
 *  it runs stock firmware, Felucca, Sloop, Official Open or anything else */
export function legacyByDefault(identity: string, loader: boolean): boolean {
  return loader || firmwareKind(identity) === 'matryoshka';
}
