// SPDX-License-Identifier: GPL-3.0-only
// The factory patches as releases wrote them (web/scripts/released-factory.json, legacy-factory.ts): a slot that holds
// one, byte for byte and under its name, is untouched, so the FM-1 gives it today's patch of that name when its factory
// sounds change (firmware/src/bank_upgrade.h, D-887); any other slot of a factory patch's name was overwritten, and only
// Update palette brings it onto today's versions (D-1671). The checksums are the firmware's (factory.c fc_fnv32,
// fc_crc32); the list loads only when a slot is asked about.

/** CRC-32 (IEEE, as zlib's) */
export function crc32(data: ArrayLike<number>): number {
  let c = 0xffffffff;
  for (let i = 0; i < data.length; i++) {
    c ^= data[i];
    for (let k = 0; k < 8; k++) c = c & 1 ? (c >>> 1) ^ 0xedb88320 : c >>> 1;
  }
  return ~c >>> 0;
}

/** FNV-1a, 32 bits (factory.c fc_fnv32) */
export function fnv32(data: ArrayLike<number>): number {
  let h = 0x811c9dc5;
  for (let i = 0; i < data.length; i++) h = Math.imul(h ^ data[i], 0x01000193) >>> 0;
  return h;
}

/** every released copy, by name, its length, FNV-1a and CRC-32 joined (loaded once) */
let copies: Promise<Map<string, Set<string>>> | null = null;

/** slot binary `bin` under slot name `name` is a factory patch as a release wrote it, byte for byte (bank_upgrade.h's test) */
export async function releasedCopy(name: string, bin: Uint8Array): Promise<boolean> {
  copies ??= import('../scripts/released-factory.json').then((m) => {
    const by = new Map<string, Set<string>>();
    for (const c of m.default.sets.flatMap((s) => s.copies ?? [])) {
      const keys = by.get(c.name) ?? new Set<string>();
      keys.add(`${c.len}:${c.fnv}:${c.crc}`);
      by.set(c.name, keys);
    }
    return by;
  });
  const hex = (n: number): string => n.toString(16).padStart(8, '0');
  return !!(await copies).get(name)?.has(`${bin.length}:${hex(fnv32(bin))}:${hex(crc32(bin))}`);
}
