// SPDX-License-Identifier: GPL-3.0-only
// One MODERN map per image. Only the offline proof and export processes opt into the earlier shortcuts.
export const MODERN146 = typeof process !== 'undefined' && process.env.MODERN146 === '1';
