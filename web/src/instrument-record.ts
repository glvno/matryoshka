// SPDX-License-Identifier: GPL-3.0-only
// INS1, paired with firmware/src/instrument_store.h. No pattern/song pointers:
// the receiving track supplies its own performance.
import type { PortableInstrument } from './portable-instrument';
import { browserLibrary } from './assembly-match';
import { parseBinary } from './bin-parse';
import type { Preset } from './device-presets';
import { drawerFooter, drawerPresetInfo } from './fx-preset-format';
import { defSettings, drawerScope, knownDrawerEffects, knownEffectDef, presetEffects } from './fx-preset';
import { instrumentRoute } from './groove-swap';
import { sampleNumbers } from './instrument-library';
import { drawerPresetStructure, structureAndRows } from './structure';
import { decodePresetV2, encodePresetV2 } from './preset-v2';
import { encodePatch, PATCH_HALF, rowParam, withPatchCapacity } from './patchbin';
import { readFromFm1 } from './patch-reader';
import { validInstrumentId } from './patch';

const header = 13, presetHeader = 20;
const text = new TextEncoder();
const decode = new TextDecoder('utf-8', { fatal: true });
function checkName(name: string, max: number): void {
  if (!name.trim() || name.length > max || /[^ -~]/.test(name)) throw new Error(`“${name}” needs a printable FM-1 name of 1–${max} characters.`);
}
function payload(p: Preset): Uint8Array {
  checkName(p.name, 16);
  const info = drawerPresetInfo(p);
  const drawer = info ? knownDrawerEffects(p) : undefined;
  if (drawer === null) throw new Error(`The effects in “${p.name}” are not available.`);
  const settings = drawer ? p.settings ?? p.fx?.map(f => defSettings(f.def)) : undefined;
  const words = encodePresetV2({ values: p.values, drawer, settings });
  const data = new Uint8Array(presetHeader + words.length * 4);
  const view = new DataView(data.buffer);
  const key = info?.baseStructure ?? p.structure;
  if (!/^[0-9a-f]{8}$/i.test(key)) throw new Error(`Invalid structure for “${p.name}”.`);
  view.setUint32(0, parseInt(key, 16), true);
  data.set(text.encode(p.name), 4);
  words.forEach((word, i) => view.setUint32(presetHeader + 4 * i, word, true));
  return data;
}

export function requiredSamples(i: PortableInstrument): number[] {
  const nums = new Set<number>();
  sampleNumbers(i.source, i.presets, nums);
  return [...nums];
}

export function instrumentRecord(i: PortableInstrument): Uint8Array {
  checkName(i.name, 20);
  if (!validInstrumentId(i.id) || !Number.isInteger(i.revision) || i.revision < 1 || i.revision > 0xffffffff)
    throw new Error('Invalid instrument identity or revision.');
  if (i.presets.length > 255 || new Set(i.presets.map(p => p.name.toUpperCase())).size !== i.presets.length)
    throw new Error('Choose up to 255 presets with different names.');
  const id = text.encode(i.id), name = text.encode(i.name);
  const patch = withPatchCapacity(true, () => encodePatch(i.source, false, 0, 1));
  const presets = i.presets.map(payload);
  const length = header + id.length + name.length + patch.length + presets.reduce((n, p) => n + 2 + p.length, 0);
  if (length > PATCH_HALF * 2) throw new Error(`${length} bytes exceed two slots by ${length - PATCH_HALF * 2}. Select fewer presets or simplify the instrument.`);
  const bytes = new Uint8Array(length), view = new DataView(bytes.buffer);
  bytes.set(text.encode('INS1'));
  view.setUint32(4, i.revision, true);
  view.setUint16(8, patch.length, true);
  bytes.set([id.length, presets.length, name.length], 10);
  let at = header;
  for (const part of [id, name, patch]) { bytes.set(part, at); at += part.length; }
  for (const p of presets) {
    view.setUint16(at, p.length, true);
    bytes.set(p, at + 2);
    at += p.length + 2;
  }
  return bytes;
}

export function readInstrumentRecord(bytes: Uint8Array): { instrument: PortableInstrument; exact: boolean } {
  const bad = () => new Error('Incomplete or invalid FM-1 instrument.');
  if (bytes.length < header || bytes.length > 2 * PATCH_HALF || decode.decode(bytes.subarray(0, 4)) !== 'INS1') throw bad();
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
  let at = header;
  const take = (n: number) => {
    if (at + n > bytes.length) throw bad();
    const part = bytes.subarray(at, at + n); at += n; return part;
  };
  const revision = view.getUint32(4, true), id = decode.decode(take(bytes[10])), name = decode.decode(take(bytes[12]));
  if (!revision || !validInstrumentId(id)) throw bad();
  checkName(name, 20);
  const bin = take(view.getUint16(8, true));
  const read = withPatchCapacity(true, () => readFromFm1(bin, { name, library: browserLibrary() }));
  if (!read) throw bad();
  const source = read.patch, lanes = source.modules.filter(m => m.type === 'steps');
  if (lanes.length !== 1 || lanes[0].notes?.length || lanes[0].patterns?.some(Boolean) || lanes[0].locks?.length ||
      source.modules.some(m => m.seq?.songs?.length)) throw bad();
  const { route, info } = instrumentRoute(source, lanes[0]);
  if (!route) throw new Error(info.refusal);
  const card = route.card;
  card.instrument = id;
  const kind = info.drums ? 'kit' : 'melodic';
  const { structure: current, rows } = structureAndRows(source, card);
  const scope = drawerScope(source, card);
  // A factory or locally known assembly round-trips with its nesting intact. For an unknown
  // card, the binary keeps the sound but not all nesting. That changes the fingerprint AND
  // canonical order. Use the device's row addresses, never positional guesses or row labels.
  let order: number[] | undefined, storedCount = 0, storedBase: string | undefined;
  const rebind = (base: string, values: number[]) => {
    if (base === current) return values;
    if (!order) {
      const b = parseBinary(bin);
      const extra = b?.extras.find(e => e.track !== 255 && e.structure === parseInt(base, 16));
      if (!b || !extra) throw bad();
      storedBase = base;
      storedCount = extra.rows.length;
      // plainPatch maps binary module index i to editor id i + 1. 0xff rows have
      // no device target (e.g. editor-only Voicing controls); they never set a row.
      order = rows.map(r => {
        const mi = r.module - 1, m = b.modules[mi];
        if (!m) throw bad();
        const param = rowParam(m.type, r.param);
        const index = extra.rows.findIndex(([i, q]) => i === mi && q === param);
        if (index < 0) throw bad();
        return index;
      });
    }
    if (base !== storedBase || values.length < storedCount) throw bad();
    return [...order.map(k => values[k]), ...values.slice(storedCount)];
  };
  let sourceEffects: Preset['fx'];
  const presets: Preset[] = [];
  for (let k = 0; k < bytes[11]; k++) {
    if (at + 2 > bytes.length) throw bad();
    const n = view.getUint16(at, true); at += 2;
    if (n < presetHeader + 4 || n % 4 || at + n > bytes.length) throw bad();
    const base = view.getUint32(at, true).toString(16).padStart(8, '0'); at += 4;
    const title = decode.decode(take(16)).replace(/\0+$/, '');
    checkName(title, 16);
    const words = Array.from({ length: (n - presetHeader) / 4 }, (_, j) => view.getInt32(at + j * 4, true));
    at += n - presetHeader;
    const p = decodePresetV2(words);
    if (!p || p.pattern || p.song || presets.some(x => x.name.toUpperCase() === title.toUpperCase())) throw bad();
    const values = rebind(base, p.values);
    if (!p.drawer) {
      if (values.length > rows.length || drawerPresetInfo(p)) throw bad();
      presets.push({ name: title, structure: current, values, instrument: id });
      continue;
    }
    const footer = drawerPresetInfo(p);
    if (!scope || footer?.baseStructure !== base || footer.count !== p.drawer.length) throw bad();
    if (base !== current) values.splice(-4, 4, ...drawerFooter(current, p.drawer.length));
    const structure = drawerPresetStructure(current, p.drawer);
    const fx = structure === scope.structure ? sourceEffects ??= presetEffects(source, scope) : p.drawer.map(effect => {
      const found = knownEffectDef(effect);
      if (!found) throw new Error(`The effects in “${title}” are not available.`);
      return { ...found, structure: effect };
    });
    if (values.length !== rows.length + 4 + fx.reduce((n, f) => n + 1 + f.def.params.length, 0)) throw bad();
    presets.push({ name: title, structure, values, fx, settings: p.settings, instrument: id });
  }
  if (at !== bytes.length) throw bad();
  return { instrument: { format: 'matryoshka-instrument', version: 1, id, revision, name, kind, source, presets }, exact: read.exact };
}
