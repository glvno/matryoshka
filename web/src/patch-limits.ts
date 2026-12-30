// SPDX-License-Identifier: GPL-3.0-only
// Shared by the binary writer and the MIDI link. Only patches can span two sectors.
export const PATCH_HALF = 3840;
export const MAX_PATCH_BYTES = 2 * PATCH_HALF;
export const LEGACY_CABLES = 255;
export const MAX_CABLES = 512;
/** First format with 16-bit cable indices. Patches with up to 255 cables keep their previous format. */
export const FORMAT_CABLE16 = 83;
/** Packed, grouped patches with 255 or more modules. Live edit indices remain one byte. */
export const FORMAT_NMOD9 = 84;
export const NMOD9_MAX = 320;
export const NMOD9_ARM_WORDS = Math.ceil(NMOD9_MAX / 32);
/** Polyphonic and stereo copies share a separate engine limit, even for older wire formats. */
export const COPIES_1_45 = 254;
export const COPIES_1_47 = 383;
export const MAX_COPIES = 431;
