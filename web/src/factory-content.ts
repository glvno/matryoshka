// SPDX-License-Identifier: GPL-3.0-only
// The FM-1's factory content (#915, D-179 amended, D-490): the factory region the editor installs next to the firmware.
// The firmware carries its tier (web/src/factory-tiers.ts) and plays it alone until the region holds valid content; the
// region holds the other factory patches, every factory engine preset and the drum patterns. This module picks the set
// this site offers an FM-1 (web/public/firmware/factory-sets.json: today's set and older ones kept for older firmwares),
// says what to offer on connect, and installs an image over the editor link, as tools/m1_link.py factory-install does.
import { crc16, FACT, FACT_HEADER, factBeginFrame, factCommitFrame, factInfoFrame, factSumFrame, factWriteFrame, parse, parseFactoryInfo, STATUS_TEXT, type FactoryInfo, type Parsed } from './protocol';

/** one installable set (factory-sets.json, written by export-defs from each image's header; `help`: the signatures of its
 *  HELP sections, the controls sheet's and the GUIDE's words a firmware from 1.36 reads, D-1466; `radio`: the format of
 *  its radio section, the Bluetooth radio's start-up program a firmware from 1.38 reads, D-1374) */
export interface FactorySet { file: string; version: number; set: string; layout: number; format: number; bytes: number; help?: string[]; radio?: number }

/** a frame sent and the first answer `match` takes, sent again up to `tries` times when none comes within `timeout` ms */
export type Ask = (frame: Uint8Array, match: (p: Parsed | null) => boolean, timeout: number, tries: number) => Promise<Parsed>;

const SECTOR = 0x1000;
const PAGE = 256;
const RECORD = 0xf00, RECORD_LEN = 80;    // the page an update record would be in (firmware/loader/ldr_record.h): written whole
const ASK_MS = 700, FLASH_MS = 2500;

/** the sets this site offers (empty when the manifest is missing) */
export async function loadFactorySets(base = './firmware/'): Promise<FactorySet[]> {
  const r = await fetch(`${base}factory-sets.json`, { cache: 'no-cache' });
  if (!r.ok) return [];
  const j = (await r.json()) as { sets?: FactorySet[] };
  return Array.isArray(j.sets) ? j.sets : [];
}

/** The newest playable set with this firmware's HELP section (FACT_INFO's signature, 1.36 on). A newer set without it
 *  would disable the controls sheet and GUIDE. When no playable image has that help, still offer the newest sounds.
 *  For the same version prefer the newer patch format (a later build, as with the layout-1 images kept for 1.24.x). */
export function pickSet(sets: readonly FactorySet[], info: FactoryInfo): FactorySet | null {
  const sig = info.helpSig?.toString(16).padStart(8, '0');
  let best: FactorySet | null = null, hasHelp = false;
  for (const s of sets) {
    if (s.layout !== info.reads || s.format > info.plays) continue;
    // Track assignment checks the exact factory graph. Two builds can share
    // a controls sheet and patch reader but expect different instruments.
    if (info.tierVersion >= 36 && s.version !== info.tierVersion) continue;
    const matches = sig !== undefined && !!s.help?.includes(sig);
    if (hasHelp && !matches) continue;
    if (!best || matches !== hasHelp || s.version > best.version || (s.version === best.version && s.format > best.format)) {
      best = s;
      hasHelp = matches;
    }
  }
  return best;
}

export interface FactoryOffer { text: string; action: string; set: FactorySet }

/** the FM-1 (1.36 on) shows its help pages' note instead of their words, and `set` holds the help its firmware reads */
export function helpMissing(info: FactoryInfo, set: FactorySet | null): boolean {
  return info.helpSig !== undefined && !info.helpOk && !!set?.help?.includes(info.helpSig.toString(16).padStart(8, '0'));
}

/** the FM-1 (1.38 on) has no radio section of the format its firmware reads, so its Bluetooth stays off, and `set` has one
 *  (D-1374) */
export function radioMissing(info: FactoryInfo, set: FactorySet | null): boolean {
  return info.radioReads !== undefined && !info.radioOk && set?.radio === info.radioReads;
}

/** what an install after a firmware update finds out of date on the FM-1 (null: nothing, so it skips the factory sounds):
 *  'set' when it holds no valid, finished copy of `set`, else 'help' or 'radio' as factoryOffer would offer them */
export function staleFactoryPart(info: FactoryInfo, set: FactorySet): 'set' | 'help' | 'radio' | null {
  if (info.state !== 1 || info.writing || parseInt(set.set, 16) !== info.set) return 'set';
  return helpMissing(info, set) ? 'help' : radioMissing(info, set) ? 'radio' : null;
}

/** the FM-1 refuses its region's layout (FACT_INFO state 2) because the layout is older than the one its firmware reads:
 *  firmware 1.38 reads layout 7 alone (D-1705), so an FM-1 updated from 1.37 or older keeps its old set until this one */
const olderSet = (info: FactoryInfo): boolean => info.state === 2 && info.layout < info.reads;

/** what the editor offers on connect (null: nothing): an install when the FM-1 has no valid factory content (or one
 *  for a newer or an older firmware, or a cut-off install), an update when this site's set is newer or another build of
 *  the same, or when it holds the help text (D-1466) or the radio program (D-1374) the FM-1's firmware reads and the
 *  FM-1's content does not */
export function factoryOffer(info: FactoryInfo, set: FactorySet | null): FactoryOffer | null {
  if (!set) return null;
  const install = (text: string): FactoryOffer => ({ text, action: 'Install', set });
  if (info.writing) return install('An install of the factory sounds on this FM-1 was cut off: install them again.');
  if (info.state === 0) return install('This FM-1 has no factory sounds yet: only its built-in patches play. Install the factory instruments and presets.');
  if (info.state === 2) return install(`This FM-1's factory sounds are for ${olderSet(info) ? 'an older' : 'a newer'} firmware: install the set for the firmware it runs.`);
  if (info.state === 3) return install("This FM-1's factory sounds are damaged: install them again.");
  if (info.tierVersion >= 36 && info.version > set.version)
    return install('These factory sounds are for newer firmware. Install the matching set to assign instruments to tracks.');
  if (parseInt(set.set, 16) !== info.set && set.version >= info.version)
    return { text: set.version > info.version ? `Newer factory sounds (${info.version} → ${set.version})` : `A newer build of the factory sounds (version ${set.version})`, action: 'Update', set };
  if (helpMissing(info, set))
    return { text: "This FM-1's controls sheet and GUIDE need the help text of the factory sounds: install them again.", action: 'Update', set };
  if (radioMissing(info, set))
    return { text: "This FM-1's Bluetooth needs the radio program of the factory sounds: install them again.", action: 'Update', set };
  return null;
}

/** FM-1 & MIDI's Factory sounds line (D-1503): what the FM-1 holds against the set pickSet selects (D-199), and its button
 *  (null: none). Always there, so an update never depends on noticing the connect's banner: the button is the offer's
 *  (Install or Update) when there is one, else Install again, which writes the same set over the FM-1's */
export function factoryLine(info: FactoryInfo, set: FactorySet | null): { text: string; action: string | null } {
  const held = info.writing ? 'A cut-off install on this FM-1' : info.state === 1 ? `Version ${info.version} on this FM-1`
    : info.state === 0 ? 'None on this FM-1' : info.state === 2 ? `A set for ${olderSet(info) ? 'an older' : 'a newer'} firmware on this FM-1` : 'A damaged set on this FM-1';
  if (!set) return { text: `${held}. This copy of the editor has no factory sounds for its firmware.`, action: null };
  const offer = factoryOffer(info, set);
  if (offer) {
    const same = parseInt(set.set, 16) === info.set;
    return { text: same && helpMissing(info, set) ? `${held}, without the help text its firmware reads.`
      : same && radioMissing(info, set) ? `${held}, without the Bluetooth radio program its firmware reads.`
      : `${held}. Recommended for this firmware: version ${set.version}.`, action: offer.action };
  }
  if (parseInt(set.set, 16) === info.set) return { text: `${held}. No update needed.`, action: 'Install again' };
  return { text: `${held}. The editor recommends version ${set.version} for this firmware.`, action: null };
}

/** the image of a set */
export async function fetchFactoryImage(set: FactorySet, base = './firmware/'): Promise<Uint8Array> {
  const r = await fetch(`${base}${set.file}?v=${set.set}`, { cache: 'no-cache' });
  if (!r.ok) throw new Error(`the factory sounds (${set.file}) could not be loaded`);
  return new Uint8Array(await r.arrayBuffer());
}

/** FACT_INFO */
export async function factoryInfo(ask: Ask): Promise<FactoryInfo> {
  const info = parseFactoryInfo(await ask(factInfoFrame(), (p) => p?.cmd === FACT.infoReply, ASK_MS, 3));
  if (!info) throw new Error('unexpected answer to FACT_INFO');
  return info;
}

/** CRC-16 of sector s as the FM-1 holds it once the image is written, before the commit (the header's 64 bytes erased) */
export function sectorSum(img: Uint8Array, s: number): number {
  const b = new Uint8Array(SECTOR).fill(0xff);
  b.set(img.subarray(s * SECTOR, Math.min(img.length, (s + 1) * SECTOR)));
  if (s === 0) b.fill(0xff, 0, FACT_HEADER);
  return crc16(b);
}

/** the pages FACT_WRITE sends for sector s: [offset, bytes], each inside one 256-byte page */
export function sectorPages(img: Uint8Array, s: number): [number, Uint8Array][] {
  const pages: [number, Uint8Array][] = [];
  for (let off = s ? 0 : FACT_HEADER; off < SECTOR && s * SECTOR + off < img.length; off = (off | (PAGE - 1)) + 1) {
    const at = s * SECTOR + off;
    let page = img.slice(at, Math.min(img.length, at + PAGE - (off & (PAGE - 1))));
    if ((off & RECORD) === RECORD && page.length < RECORD_LEN) page = Uint8Array.from({ length: PAGE }, (_, i) => (i < page.length ? page[i] : 0xff));
    pages.push([off, page]);
  }
  return pages;
}

const statusOf = (p: Parsed): number => p.payload[2];
const refused = (what: string, st: number): Error => new Error(`FM-1: ${what}: ${STATUS_TEXT[st] ?? `error ${st}`}`);

/** the install (power-cut safe, factory.c): FACT_BEGIN, each sector whose FACT_SUM differs written page by page, then
 *  FACT_COMMIT with the header. `progress(done, total)` in pages */
export async function installFactory(ask: Ask, img: Uint8Array, progress: (done: number, total: number) => void = () => {}): Promise<void> {
  const sectors = Math.ceil(img.length / SECTOR);
  const total = Array.from({ length: sectors }, (_, s) => sectorPages(img, s).length).reduce((a, b) => a + b, 0);
  const acked = (cmd: number) => (p: Parsed | null): boolean => p?.cmd === 0x40 && p.payload[0] === cmd;
  let st = statusOf(await ask(factBeginFrame(), acked(FACT.begin), FLASH_MS, 3));
  if (st) throw refused('FACT_BEGIN', st);
  let done = 0;
  progress(0, total);
  for (let s = 0; s < sectors; s++) {
    const pages = sectorPages(img, s);
    const sum = await ask(factSumFrame(s), (p) => p?.cmd === FACT.sumReply && p.payload[0] === s, FLASH_MS, 3);
    if (sum.payload[1] && (sum.payload[2] | sum.payload[3] << 8) === sectorSum(img, s)) {
      progress((done += pages.length), total);      // (written already: an install run again after a cut)
      continue;
    }
    for (const [off, page] of pages) {
      st = statusOf(await ask(factWriteFrame(s, off, page), acked(FACT.write), FLASH_MS, 3));
      if (st) throw refused(`FACT_WRITE sector ${s} offset ${off}`, st);
      progress(++done, total);
    }
  }
  st = statusOf(await ask(factCommitFrame(img), acked(FACT.commit), FLASH_MS, 1));
  if (st) throw refused('FACT_COMMIT', st);
}

/** an Ask over a raw link (fm1ota.js's send / read: the Install panel's) */
export function linkAsk(link: { send(b: number[] | Uint8Array): boolean; read(ms: number): Promise<number[] | null> }): Ask {
  return async (frame, match, timeout, tries) => {
    for (let t = 0; t < tries; t++) {
      link.send(frame);
      const end = Date.now() + timeout;
      while (Date.now() < end) {
        const f = await link.read(end - Date.now());
        if (!f) break;
        const p = parse(f);
        if (match(p)) return p!;
      }
    }
    throw new Error('no answer from the FM-1');
  };
}
