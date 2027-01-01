// SPDX-License-Identifier: GPL-3.0-only
import type { Preset } from './device-presets';
import type { Patch } from './patch';

/** The portable source has one silent performance lane for audition and compilation.
 * Neither its patch wiring to Main and Output nor its lane belongs to a destination song. */
export interface PortableInstrument {
  format: 'matryoshka-instrument';
  version: 1;
  id: string;
  revision: number;
  name: string;
  kind: 'kit' | 'melodic';
  source: Patch;
  presets: Preset[];
}
