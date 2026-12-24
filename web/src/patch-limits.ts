// SPDX-License-Identifier: GPL-3.0-only
// Shared by the binary writer and the MIDI link. Only patches can span two sectors.
export const PATCH_HALF = 3840;
export const MAX_PATCH_BYTES = 2 * PATCH_HALF;
export const LEGACY_CABLES = 255;
export const MAX_CABLES = 512;
/** First format with 16-bit cable indices. Patches with up to 255 cables keep their previous format. */
export const FORMAT_CABLE16 = 83;
