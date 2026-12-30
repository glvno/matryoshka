// SPDX-License-Identifier: GPL-3.0-only
// The factory region's link frames (#915, D-490), the shipped region image (web/public/firmware/matryoshka-factory.bin) and
// the firmware tier (firmware/src/factory_tier.h FC_TIER): together every factory patch once, the tier exactly
// web/src/factory-tiers.ts FIRMWARE_TIER, every factory preset and drum pattern in the region.
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdtempSync, readdirSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { FACT, FACT_SIZE, factCommitFrame, factReadFrame, factWriteFrame, parse, parseFactoryInfo, frame } from './protocol';
import { pickSet, type FactorySet } from './factory-content';
import { buildRegion, contentVersion, copyFingerprint, EFFECT_CAP, KIND_REGION, KIND_TIER, LAYOUT, looksLikeRecord, readCopies, readHeader, readOthers, readPatches, readPresets, REGION_SIZE, restCrc, STRUCT_PRESETS, type ReleasedCopy } from '../scripts/factory-region';
import { crc32 } from './released-factory';
import { presetsHPatches } from '../scripts/factory-lz';
import { mcCheckInPlace, mcUnpack } from '../scripts/factory-coder';
import { FORMAT_CABLE16, PACKED, toQ16 } from './patchbin';
import { FIRMWARE_TIER, FIRMWARE_TIER_OVERRIDES } from './factory-tiers';
import { FM1_PRESETS } from './presets';
import { factoryPresets, factoryRackPresets } from './factory-presets';
import patterns from './preset-patterns.json';

const image = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-factory.bin', import.meta.url)));
const tierH = readFileSync(new URL('../../firmware/src/factory_tier.h', import.meta.url), 'utf8');
const tierBody = tierH.slice(tierH.indexOf('FC_TIER['));
const tier = Uint8Array.from(tierBody.slice(tierBody.indexOf('{') + 1, tierBody.indexOf('}')).split(',').map(Number));
const up = (s: string): string => s.toUpperCase();
const V31_SHA256 = '564cd7a7eff75a86c39c2e4bb96750b62d99b5cbaebd9ca2ccbc4f9afac44bac';   // (v1.37.0's matryoshka-factory.bin)

describe('factory region link frames (#915)', () => {
  it('FACT_WRITE carries the sector, the offset and the page', () => {
    const p = parse(factWriteFrame(7, 0x300, [1, 2, 3]))!;
    expect(p.cmd).toBe(FACT.write);
    expect(p.payload).toEqual([7, 0x00, 0x03, 1, 2, 3]);
  });
  it('FACT_READ carries a 32-bit offset and a count', () => {
    expect(parse(factReadFrame(0x12345, 100))!.payload).toEqual([0x45, 0x23, 0x01, 0x00, 100]);
  });
  it('FACT_COMMIT carries the image header', () => {
    expect(parse(factCommitFrame(image))!.payload).toEqual(Array.from(image.subarray(0, 64)));
  });
  it('FACT_INFO is read as the firmware writes it', () => {
    const b = [1, 1, 1, 59, 2, 0, 0x13, 0x02, 0xed, 0, 0x10, 0x27, 0, 0, 10, 0, 2, 0, 0x20, 1, 0, 60, 11, 0, 10, 20];
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, b))!)).toEqual({
      state: 1, reads: 1, layout: 1, format: 59, version: 2, set: 0xed0213, len: 10000, patches: 10, writing: false, tierOnly: true,
      size: FACT_SIZE, plays: 60, tierVersion: 11, tierPatches: 10, merged: 20,
    });
  });
  it('FACT_INFO from 1.36 on: the HELP section the firmware reads and whether the region has it (D-1466)', () => {
    const b = [1, 6, 6, 74, 30, 0, 0x42, 0xed, 0xc8, 0, 0x10, 0x27, 0, 0, 12, 0, 0, 0, 0x20, 1, 0, 74, 30, 0, 9, 21, 0x78, 0x56, 0x34, 0x12, 1];
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, b))!)).toMatchObject({ version: 30, set: 0xc8ed42, merged: 21, helpSig: 0x12345678, helpOk: true });
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, b.slice(0, 26)))!)!.helpSig).toBeUndefined();
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, b))!)!.radioReads).toBeUndefined();
  });
  it('FACT_INFO from 1.38 on: the radio section\'s format the firmware reads and whether the region has it (D-1374)', () => {
    const b = [1, 7, 7, 74, 32, 0, 0xc6, 0x26, 0xb1, 0, 0x10, 0x27, 0, 0, 12, 0, 0, 0, 0x20, 1, 0, 74, 32, 0, 3, 21, 0x78, 0x56, 0x34, 0x12, 3, 3];
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, b))!)).toMatchObject({ helpOk: true, radioReads: 3, radioOk: true });
    b[30] = 1;
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, b))!)).toMatchObject({ helpOk: true, radioReads: 3, radioOk: false });
  });
  it('FACT_INFO from a firmware without the tier fields is not read', () => {
    expect(parseFactoryInfo(parse(frame(FACT.infoReply, new Array(21).fill(0)))!)).toBeNull();
  });
});

describe('the factory region image and the firmware tier', () => {
  it('the region image fits the region, its header and CRC-32 check, no sector looks like an update record', () => {
    const h = readHeader(image)!;
    expect(h.layout).toBe(LAYOUT);
    expect(LAYOUT).toBe(7);   // (layout 6 whose presets are families' value tables and whose built-in effects are coded with factory-coder.ts, D-1705; 6: patches coded with factory-coder.ts, D-1703; 5: presets keep their count's high bits in entry byte 14, up to 351 values, D-1682; 4: no demo sets, #1202 G8; 3: kit cards that hold DRUMS, #1202 K2)
    expect(h.kind).toBe(KIND_REGION);
    expect(image.length).toBeLessThanOrEqual(REGION_SIZE);
    expect(h.len + 64).toBe(image.length);
    expect(crc32(image.subarray(64))).toBe(h.crc);
    for (let s = 0xf00; s + 80 <= image.length; s += 0x1000) expect(looksLikeRecord(image.subarray(s, s + 80))).toBe(false);
  });
  it('the firmware tier is an image of the same layout, of the same factory set and version', () => {
    const t = readHeader(tier)!, r = readHeader(image)!;
    expect(t.kind).toBe(KIND_TIER);
    expect(crc32(tier.subarray(64))).toBe(t.crc);
    expect([t.layout, t.set, t.version]).toEqual([r.layout, r.set, r.version]);
  });
  it('offers each released firmware the newest image its layout and patch format can read (D-1020, D-1246, D-1682, D-1703, D-1705, #1202 K2, G8)', () => {
    const sets = (JSON.parse(readFileSync(new URL('../public/firmware/factory-sets.json', import.meta.url), 'utf8')) as { sets: FactorySet[] }).sets;
    const offered = (reads: number, plays = 73): FactorySet | null => pickSet(sets, { state: 1, reads, plays, layout: 0, format: 0, version: 0, set: 0, len: 0, patches: 0,
      writing: false, tierOnly: false, size: 0, tierVersion: 0, tierPatches: 0, merged: 0 });
    expect(readHeader(image)!.format).toBe(FORMAT_CABLE16);
    expect(offered(7, FORMAT_CABLE16)?.file).toBe('matryoshka-factory.bin');
    expect(offered(7, PACKED)?.version).toBe(36);
    // Keep the released factory graphs and controls sheets byte for byte.
    for (const [file, sha] of [
      ['matryoshka-factory-v36-7af091.bin', 'cd7faec6f60c6d96451fdccba87e103f62243762d1cd91c9c67787c15e913ca5'],
      ['matryoshka-factory-v36-legacy-7af091.bin', '078df4ba57c9942fa78e203be03ebb59c925dbdbd064c065d4ae7b7051a25ebc'],
      ['matryoshka-factory-v36-modern146-7af091.bin', 'f80cef03f7aab519d18e40731cf12c76f7c888f54972c5409764893b0a39e720'],
      ['matryoshka-factory-v35-5fb9dc.bin', 'd0630cc2bf62188f9d87ac2d3166c398a74a311f66628b8d080f657ab353a6df'],
      ['matryoshka-factory-v35-legacy-5fb9dc.bin', '69fd61da0af8ee61c730567e27e96d8d10c0dde79330344d632b4a39c6b62617'],
    ]) {
      const released = readFileSync(new URL(`../public/firmware/factory/${file}`, import.meta.url));
      expect(createHash('sha256').update(released).digest('hex'), file).toBe(sha);
    }
    expect(offered(7, 72)).toBeNull();
    // today's presets and built-in effects are coded for layout 7 (D-1705): 1.36.x and 1.37.x (layout 6) keep v31 4a1ac0,
    // v1.37.0's image byte for byte (D-1020)
    expect(offered(6)?.file).toBe('factory/matryoshka-factory-v31-4a1ac0.bin');
    const v31 = readFileSync(new URL('../public/firmware/factory/matryoshka-factory-v31-4a1ac0.bin', import.meta.url));
    expect(createHash('sha256').update(v31).digest('hex')).toBe(V31_SHA256);
    // today's patches are coded for layout 6 (D-1703): 1.34.x and 1.35.0 (layout 5) keep v30 c8ed42, v1.35.0's image byte
    // for byte (D-1020)
    expect(offered(5)?.file).toBe('factory/matryoshka-factory-v30-c8ed42.bin');
    const v30 = readFileSync(new URL('../public/firmware/factory/matryoshka-factory-v30-c8ed42.bin', import.meta.url));
    expect(createHash('sha256').update(v30).digest('hex')).toBe('3132193f255c925995ebb25644eb2d398ff7011a27b151993b0c4791814291aa');
    // today's Cassia 1 presets hold the factory Compressor, 187 values (D-1682; the Drive's dc row, #1513): layout 5, so 1.33.x (layout 4) keeps v28 21729e, v1.33.0's
    // image byte for byte (D-1020)
    expect(offered(4)?.file).toBe('factory/matryoshka-factory-v28-21729e.bin');
    const v28 = readFileSync(new URL('../public/firmware/factory/matryoshka-factory-v28-21729e.bin', import.meta.url));
    expect(createHash('sha256').update(v28).digest('hex')).toBe('c31151b2ed30aad96a1bed8c146ed310a9d53f37e8e3118d6aafc12b02abe61d');
    // today's patches with SC OUT or the factory Compressor are format 73 (1.33, D-1246): 1.30.0 .. 1.32.x (plays 71, 72) keep v27 b749a2,
    // v1.32.0's image byte for byte (D-1020, amended 2026-11-20: the last factory content that firmware can play)
    for (const plays of [71, 72]) expect(offered(4, plays)?.file).toBe('factory/matryoshka-factory-v27-b749a2.bin');
    const v27 = readFileSync(new URL('../public/firmware/factory/matryoshka-factory-v27-b749a2.bin', import.meta.url));
    expect(createHash('sha256').update(v27).digest('hex')).toBe('e679ad1ea96c86c8e77c623c22b9b2a9bfe22759b611f6abcede257330cff6fa');
    expect(offered(4, 71)?.set).toBe('b749a2');
    // v27 names format 71: its device order (the Tidy layout, D-1458) opens the Harmonizer-first patches on
    // their instrument only on firmware 1.30, so 1.26.3 (plays 66) .. 1.29.x (plays 70) keep v24 df0852, v1.29.0's image
    // byte for byte (D-1020, amended 2026-11-27)
    for (const plays of [66, 67, 68, 69, 70]) expect(offered(4, plays)?.file).toBe('factory/matryoshka-factory-v24-df0852.bin');
    const v24 = readFileSync(new URL('../public/firmware/factory/matryoshka-factory-v24-df0852.bin', import.meta.url));
    expect(createHash('sha256').update(v24).digest('hex')).toBe('714c8ef3b62192378e519280fe1ced358cc2485cb0093b06d279bc8e90e7762c');
    expect(offered(4, 70)?.set).toBe('df0852');
    // v24's patches are format 66 (the factory patches' FX drawers, the rack section): firmware that plays at most 65 keeps
    // the last factory content it can play, frozen (D-1020, amended 2026-11-20)
    expect(offered(4, 65)?.file).toBe('factory/matryoshka-factory-v21-f81fee.bin');
    expect(offered(4, 65)?.set).toBe('f81fee');
    expect(offered(3)).toBeNull();   // (a 1.26 build before G8: no released layout 3 image)
    expect(offered(2)?.file).toBe('factory/matryoshka-factory-v20-665d4c.bin');
    expect(offered(2)?.set).toBe('665d4c');
    expect(offered(1)?.file).toBe('factory/matryoshka-factory-v19-1072eb.bin');
  });
  it('the tier holds FIRMWARE_TIER, the region every other factory patch: each factory patch once, in its own slot', () => {
    const bank = Object.keys(FM1_PRESETS).map(up);
    const inTier = readPatches(tier), inRegion = readPatches(image);
    expect(inTier.map((p) => p.name).sort()).toEqual(FIRMWARE_TIER.map(up).sort());
    expect([...inTier, ...inRegion].map((p) => p.name).sort()).toEqual([...bank, ...FIRMWARE_TIER_OVERRIDES.map(up)].sort());
    for (const p of [...inTier, ...inRegion]) expect(bank[p.slot]).toBe(p.name);
    // (layout 6, D-1703: each record carries the CRC-32 of what a factory slot keeps of its patch, which a load compares;
    // fm1_save_test checks the firmware's fs_rest_crc of each decoded patch against it)
    const bytes = Object.fromEntries(presetsHPatches(readFileSync(new URL('../../firmware/src/presets.h', import.meta.url), 'utf8')).map((p) => [p.name, p.bytes]));
    for (const p of [...inTier, ...inRegion]) expect(p.rest, p.name).toBe(restCrc(bytes[p.name]));
  });
  it('each firmware-tier override outranks the built-in copy of the newest released firmware (its revision is higher)', () => {
    // (today's set is left out: it is the overrides' own content, recorded once a content-only release shipped it; a firmware
    // released with it compiles the overrides into the tier and empties the list, D-1020)
    const sets = (JSON.parse(readFileSync(new URL('../scripts/released-factory.json', import.meta.url), 'utf8')) as { sets: { set: string; tags: string[] }[] }).sets;
    const today = readHeader(image)!.set;
    const released = Math.max(...sets.filter((s) => parseInt(s.set, 16) !== today).map((s) => contentVersion(parseInt(s.set, 16), sets)));
    const inRegion = readPatches(image);
    for (const name of FIRMWARE_TIER_OVERRIDES) expect(inRegion.find((p) => p.name === up(name))?.revision).toBeGreaterThan(released);
  });
  it('the region lists the released copies of its own patches and of the tier\'s others (by name, 1.37), every one unlike today\'s bytes of that patch; the tier lists none', () => {
    const rel = (JSON.parse(readFileSync(new URL('../scripts/released-factory.json', import.meta.url), 'utf8')) as { sets: { copies?: ReleasedCopy[] }[] }).sets.flatMap((s) => s.copies ?? []);
    const bank = Object.fromEntries(presetsHPatches(readFileSync(new URL('../../firmware/src/presets.h', import.meta.url), 'utf8')).map((p) => [p.name, p.bytes]));
    const own = readPatches(image).map((p) => p.name), others = readOthers(image), tierNames = readPatches(tier).map((p) => p.name);
    expect([readHeader(tier)!.copies, new DataView(tier.buffer, tier.byteOffset).getUint16(26, true), readOthers(tier).length]).toEqual([0, 0, 0]);
    expect(others).toEqual(tierNames.filter((n) => !own.includes(n)));
    const names = [...own, ...others], copies = readCopies(image);
    expect(readHeader(image)!.copies).toBe(copies.length);
    for (const c of copies) {
      const now = copyFingerprint(bank[names[c.patch]]);
      expect(rel.some((r) => r.name === names[c.patch] && r.len === c.len && parseInt(r.fnv, 16) === c.fnv && parseInt(r.crc, 16) === c.crc)).toBe(true);
      expect([c.len, c.fnv, c.crc]).not.toEqual([now.len, parseInt(now.fnv, 16), parseInt(now.crc, 16)]);
    }
    for (const name of names) {
      const now = copyFingerprint(bank[name]);
      const want = new Set(rel.filter((r) => r.name === name && !(r.len === now.len && r.fnv === now.fnv && r.crc === now.crc)).map((r) => `${r.len}/${r.fnv}/${r.crc}`));
      expect(copies.filter((c) => names[c.patch] === name).length, name).toBe(want.size);
    }
  });
  it('every kept image for older firmware has its effects (migrations) section right after its copies, or from 1.37 (v31) right after its others, so a gap there is only ever the others (factory.c fc_others)', () => {
    const kept = new URL('../public/firmware/factory/', import.meta.url);
    for (const f of readdirSync(kept).filter((x) => x.endsWith('.bin'))) {
      const img = new Uint8Array(readFileSync(new URL(f, kept))), h = new DataView(img.buffer, img.byteOffset), others = readOthers(img);
      const copiesEnd = h.getUint32(48, true) + 12 * (h.getUint16(26, true) + h.getUint16(58, true));
      expect(h.getUint32(52, true), f).toBe(others.length ? copiesEnd + 2 + 20 * others.length : copiesEnd);
      expect(others.length > 0, f).toBe(readHeader(img)!.version >= 31);
    }
  });
  it('every factory preset and drum pattern is in the region, none in the tier; neither carries preset migrations (D-865, from 1.29); the region\'s bytes 30..31 count its built-in effects (layout 5, D-1687), each coded with factory-coder.ts and decoded in place in the drawer\'s record buffer (layout 7, D-1705)', () => {
    const t = readHeader(tier)!, r = readHeader(image)!;
    expect(r.presets).toBe(factoryPresets().length + factoryRackPresets().length);
    expect(r.patterns).toBe(patterns.length);
    expect([t.presets, t.patterns]).toEqual([0, 0]);
    expect(new DataView(tier.buffer).getUint16(30, true)).toBe(0);
    const h = new DataView(image.buffer, image.byteOffset), n = h.getUint16(30, true), at = h.getUint32(52, true);
    expect(n).toBeGreaterThan(0);
    for (let k = 0; k < n; k++) {   // (12 bytes each: structure, offset, coded length, length; an EFD1 record of it)
      const e = at + 12 * k, off = h.getUint32(e + 4, true), z = image.subarray(off, off + h.getUint16(e + 8, true)), rec = mcUnpack(z, h.getUint16(e + 10, true));
      const rv = new DataView(rec.buffer, rec.byteOffset);
      expect([rec.length, rv.getUint32(0, true), rv.getUint32(4, true)]).toEqual([h.getUint16(e + 10, true), 0x31444645, h.getUint32(e, true)]);
      mcCheckInPlace(z, rec, EFFECT_CAP);
    }
    const c = readFileSync(new URL('../../firmware/src/drawer.c', import.meta.url), 'utf8') + readFileSync(new URL('../../firmware/src/patstore.c', import.meta.url), 'utf8');
    expect(/#define DRW_REC_MAX PT_MAX\b/.test(c) ? Number(/#define PT_MAX (\d+)u/.exec(c)?.[1]) : 0).toBe(EFFECT_CAP);
  });
  it('the region\'s presets (layout 7, D-1705: families\' value tables, names kept once) read back as the factory presets, each one\'s structure, name and values', () => {
    const want = [...factoryPresets(), ...factoryRackPresets()].map((p) => ({ structure: p.structure, name: up(p.name).replace(/[^ -~]/g, '').replace(/"/g, '').slice(0, 16), values: p.values.map(toQ16) }));
    expect(readPresets(image)).toEqual(want);
  });
  it('a family\'s row takes up to 32 values, a structure may have families of two lengths, a name may end another: written and read back', () => {
    const presets = [
      ...Array.from({ length: STRUCT_PRESETS }, (_, i) => ({ structure: '0000abcd', name: i % 2 ? `SUB BASS ${i}` : `BASS ${i + 1}`, values: [i, 7, i % 3, (-i * 65536) | 0, 0x7fffffff] })),
      { structure: '0000abce', name: 'LONGER', values: [1, 2] }, { structure: '0000abce', name: 'ER', values: [1, 2, 3] },
      { structure: '12345678', name: 'X', values: Array.from({ length: 351 }, (_, i) => i * 1000 - 5000) }];
    const img = buildRegion({ kind: KIND_REGION, set: 1, version: 1, patches: [], presets, patterns: [], released: [], copies: [] });
    expect(readPresets(img)).toEqual(presets);
    // the firmware's reader (factory.c fc_preset_*, layout 7) on the same image, under the address and undefined-behaviour
    // sanitizers: each preset's structure, name and values, and fc_preset_find's walk of each structure
    const source = `
#include <stdio.h>
#include <string.h>
#include "../src/engine.h"
#define LDR_REC_LO 0x93000u
#define LDR_REC_HI 0xFC000u
#define LDR_DATA_LO 0x97000u
#define LDR_DATA_HI 0xE0000u
static uint8_t whole[0x1000];
static int ldr_fread(uint32_t off, void *p, uint32_t n) { memcpy(p, whole + (off & 0xFFFu), n); return 0; }
static int ldr_erase(uint32_t off) { memset(whole + (off & 0xFFFu), 0xFF, 0x1000u); return 0; }
#define HOST_FR_STANDALONE
#include "factory_host.h"
#include "../src/factory.c"
static const uint8_t IMG[${img.length}] = {${Array.from(img).join(',')}};
int main(void)
{
    static int32_t v[FC_VALUES];
    static const uint32_t S[] = {0x0000abcdu, 0x0000abceu, 0x12345678u, 0x00000000u, 0x0badf00du};
    char name[FC_PNAME + 1u];
    uint32_t k, i;
    int n, f;
    host_fr_blank();
    memcpy(host_fr_flash, IMG, sizeof IMG);
    fc_scan();
    if (fc_state != FC_OK) { printf("state %d\\n", fc_state); return 1; }
    for (k = 0; k < fc_npresets(); k++) {
        if ((n = fc_preset_name(k, name)) < 0 || !fc_preset_values(k, v, FC_VALUES)) { printf("unreadable %u\\n", (unsigned)k); return 1; }
        printf("%08x|%s|", (unsigned)fc_preset_structure(k), name);
        for (i = 0; i < (uint32_t)n; i++) printf("%s%d", i ? "," : "", (int)v[i]);
        printf("\\n");
    }
    for (k = 0; k < sizeof S / sizeof *S; k++) {
        printf("find %08x:", (unsigned)S[k]);
        for (f = fc_preset_find(S[k], 0); f >= 0; f = fc_preset_find(S[k], (uint32_t)f + 1u)) printf(" %d", f);
        printf("\\n");
    }
    printf("short %d\\n", fc_preset_values(${presets.length - 1}, v, 350u) == 0);
    return 0;
}
`;
    const dir = mkdtempSync(join(tmpdir(), 'fm1-fc7-'));
    let lines: string[];
    try {
      const binary = join(dir, 'fc7-test');
      execFileSync(process.env.CC ?? 'cc', ['-std=c99', '-Wall', '-Wextra', '-Wno-unused-function', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-I', new URL('../../firmware/test', import.meta.url).pathname, '-x', 'c', '-', '-o', binary], { input: source, stdio: ['pipe', 'pipe', 'pipe'] });
      lines = execFileSync(binary, { encoding: 'utf8', maxBuffer: 16 << 20 }).trim().split('\n');
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
    const at = (s: string): number[] => presets.flatMap((p, i) => (p.structure === s ? [i] : []));
    expect(lines).toEqual([
      ...presets.map((p) => `${p.structure}|${p.name}|${p.values.join(',')}`),
      ...['0000abcd', '0000abce', '12345678', '00000000', '0badf00d'].map((s) => `find ${s}:${at(s).map((i) => ` ${i}`).join('')}`),
      'short 1']);
  });
  it('refuses content over the region, and a patch the FM-1 could not decode in place', () => {
    let x = 0x2545f491;
    const noise = (): number => { x ^= x << 13; x ^= x >>> 17; x ^= x << 5; return x & 0xff; };
    const region = (patches: { name: string; binary: Uint8Array; slot: number }[]): Uint8Array =>
      buildRegion({ kind: KIND_REGION, set: 1, version: 1, patches, presets: [], patterns: [], released: [], copies: [] });
    // (6 bits of noise a byte: each patch codes to about 2,900 bytes, 40 of them over the region)
    const big = Array.from({ length: 40 }, (_, i) => ({ name: `P${i}`, binary: Uint8Array.from({ length: 3800 }, () => noise() & 0x3f), slot: i }));
    expect(() => region(big)).toThrow(/the region 73728/);
    // (8 bits of noise: the coded bytes outgrow the FM-1's buffer)
    expect(() => region([{ name: 'NOISE', binary: Uint8Array.from({ length: 3800 }, noise), slot: 0 }])).toThrow(/over 3840/);
    // (a binary the editor does not read: no CRC of what a factory slot keeps of it, firmware/src/fm1_save.h fs_rest_crc)
    expect(() => region([{ name: 'JUNK', binary: Uint8Array.of(0xa1, 0, 0, 0), slot: 0 }])).toThrow(/restCrc/);
  });
  it('one structure has at most the factory presets the firmware lists (factory.c FC_STRUCT_PRESETS, pages_ui.c pr_list)', () => {
    const c = readFileSync(new URL('../../firmware/src/factory.c', import.meta.url), 'utf8');
    expect(Number(/#define FC_STRUCT_PRESETS (\d+)u/.exec(c)?.[1])).toBe(STRUCT_PRESETS);
    const per = new Map<string, number>();
    for (const p of [...factoryPresets(), ...factoryRackPresets()]) per.set(p.structure, (per.get(p.structure) ?? 0) + 1);
    expect(Math.max(...per.values())).toBeLessThanOrEqual(STRUCT_PRESETS);
    const over = Array.from({ length: STRUCT_PRESETS + 1 }, (_, i) => ({ structure: '0000abcd', name: `P${i}`, values: [i] }));
    expect(() => buildRegion({ kind: KIND_REGION, set: 1, version: 1, patches: [], presets: over, patterns: [], released: [], copies: [] })).toThrow();
  });
});
