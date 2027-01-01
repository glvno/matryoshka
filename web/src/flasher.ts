// SPDX-License-Identifier: GPL-3.0-only
// Install panel (Get started > Install firmware). The USB-MIDI update protocol and package handling come from Felucca
// (src/flasher/fm1ota.js, fm1pkg.js; Copyright (C) 2026 Leo Kuroshita, GPL-3.0-only).
// @ts-ignore untyped JS modules
import { Updater, STOCK_PRODUCT, isOpenProduct } from './flasher/fm1ota.js';
// @ts-ignore untyped JS modules
import { OPEN_RELEASES, logicalImage, productOf, sha256hex, validateOpenPackage, validateStockPackage, validateUpdatePackage } from './flasher/fm1pkg.js';
import { FELUCCA_WARNING, firmwareKind, runsFelucca } from './felucca-store';
import { runningVersion, updateOffer } from './fm1-version';
import { MAX_PATCH_BYTES } from './patch-limits';
import { type MvaveTarget, TARGET_NAME, WHICH_TARGET, rememberTarget, targetGuard } from './mvave-target';
import { BANK_SLOTS, CMD, editorSkips, FEATURE_FACTORY, helloFrame, parse, parseInfo, parsePatEntry, parseSlot, patsFrame, readSlotBinary, readStoredPattern, slotCount, slotEraseFrame, slotInfoFrame, slotLabel, type Info, type Parsed, type SlotInfo, type StoredPatternEntry } from './protocol';
import { factoryInfo, fetchFactoryImage, installFactory, linkAsk, loadFactorySets, pickSet, staleFactoryPart, type Ask } from './factory-content';
import { fetchFont, fontId, fontOffer, installFont } from './font-content';
import { fm1Label, installPlan, OTHER_CHANGED, readFm1Id, type Fm1Choice, type FoundFm1, type InstallPlan } from './fm1-choice';
import { BACKUP_TEXT, BackupHeld, bankBackup, bankPlan, checkWideBank, movesText, needsBankCheck, NO_BACKUP_TEXT, OLDER_FIRMWARE_TEXT, onlyNewText, packageBeforeStore, packageHasSmallBank, sendsBank, slotList, storesEveryPattern, tooManyText, type BankBackup } from './install-bank';
import { BANK_BACKUP_KEY, bankBackupProblem, keepBackup, KEPT_PATTERNS_KEY, keptJson, slotsJson } from './bank-backup';
import { bankCandidates, knownCopy } from './bank';
import { backupFile } from './migrate';
import { savePatch } from './saved';
import { IMAGE_NAME, IMAGE_STEM, LEGACY_LABEL, LEGACY_NOTE, MODERN_NOTE, factoryFile, legacyByDefault, type ImageLayout } from './install-layout';

/** the Install panel's factory sounds box (#915): ticked by default; unticked, this warning shows */
export const FACTORY_LABEL = ' Install factory instruments and presets (recommended)';
export const FACTORY_WARNING =
  'Without them the FM-1 plays only the patches built into the firmware, has no factory presets, and says FACTORY SOUNDS MISSING when it starts. ' +
  'The editor offers them again whenever the FM-1 connects; patches you edited and saved are never touched.';

/** the Install panel's one bar for a Matryoshka install, by its steps: the firmware write fills it to `write` (~600 KB
 *  served over the update loader, about 2,000 requests: the `write` step's count), the FM-1's restart and return hold it
 *  there until `back`, the screen font (six or ten sectors, in pages of 256 bytes over the editor link, each awaiting
 *  its flash write) fills it to `font`, and with the factory sounds ticked their image (~50 KB, about 200 page writes)
 *  fills the rest. `font` without the factory sounds: the font's commit ends the install. */
export const INSTALL_SHARE = {
  factory: { write: 72, back: 76, font: 87 },
  firmware: { write: 84, back: 88, font: 100 },
} as const;

export interface InstallMeter {
  /** the firmware write: `n` requests served so far */
  write(n: number): void;
  /** the write is done, the FM-1 restarts */
  restart(): void;
  /** the FM-1 runs the new firmware */
  back(): void;
  /** the screen font: `done` of `total` pages */
  font(done: number, total: number): void;
  /** the factory content: `done` of `total` pages */
  factory(done: number, total: number): void;
  /** the whole install finished (each step's commit acknowledged, or nothing to install) */
  done(): void;
}

/** progress for one install, shown by `show(percent, step)`, never backwards. `steps`: 1 the firmware alone (it fills
 *  the bar), 2 a Matryoshka install (then its screen font), 3 with the factory sounds too (the box ticked when Install
 *  was pressed); with 2 or 3, 100 % only at `done()` */
export function installMeter(show: (value: number, step: string) => void, steps: 1 | 2 | 3): InstallMeter {
  let at = 0;
  const to = (v: number, step: string): void => show((at = Math.max(at, v)), step);
  const share = steps === 3 ? INSTALL_SHARE.factory : INSTALL_SHARE.firmware;
  const top = steps === 1 ? 100 : share.write;
  const first = steps === 1 ? 'Installing the firmware' : `Step 1 of ${steps}: installing the firmware`;
  const font = `Step 2 of ${steps}: installing the screen font`;
  const factory = 'Step 3 of 3: installing the factory instruments and presets';
  /** `done` of `total` pages between `from` and `end`, short of 100 % until the step's commit */
  const part = (from: number, end: number, done: number, total: number): number => Math.min(99, from + ((end - from) * done) / (total || 1));
  return {
    write: (n) => to((Math.min(99, n / 20) * top) / 100, first),
    restart: () => to(top, `${first}: the FM-1 restarts`),
    back: () => (steps === 1 ? to(100, 'Done') : to(share.back, font)),
    font: (done, total) => {
      if (steps > 1) to(part(share.back, share.font, done, total), font);
    },
    factory: (done, total) => {
      if (steps === 3) to(part(share.font, 100, done, total), factory);
    },
    done: () => to(100, 'Done'),
  };
}

/** why Official Open does not come with the app (fm1_open's THIRD_PARTY.md allows passing the engine on inside FM-1
 *  firmware; Matryoshka ships only open-source files) */
export const OPEN_WHY =
  "Official Open includes M-VAVE's own sound engine, which is not open source. M-VAVE's licence would allow passing it " +
  'on, but Matryoshka ships only open-source files, so you download it from M-VAVE yourself.';

/** where the README tells how to get an FM-1 back whose start-up software was cut off mid-write (#183) */
export const REPAIR_URL = 'https://github.com/glvno/matryoshka#if-going-back-to-v15-was-cut-off';

/** the start-up software, said plainly first: the first 16 KB of the FM-1's memory (flash 0x0000–0x3FFF) */
const STARTUP = 'the small piece of software at the start of its memory that starts the FM-1 when you switch it on (its boot code)';

/** the last resort when neither M-VAVE package is taken: the firmware part written in the chip's repair mode */
const ROM_BOOT =
  "As a last resort: put the FM-1 in the chip's own repair mode (from Matryoshka, the SysEx F0 22 24 35 7D F7) and write " +
  "V15's firmware part (0x4000–0x92FFF) with MvaveFM1Unbricker; that leaves the start-up part as it is. Details: " +
  'https://github.com/glvno/matryoshka/issues/183';

/** M-VAVE's own web page, which installs the V15 from Official Open (that rewrites the start-up part: M-VAVE's call) */
export const MVAVE_WORKBENCH = 'https://open.m-vave.com/fm1-workbench';

/** #183: the running firmware refused an M-VAVE package because its start-up part differs from the package's
 *  (fm1ota.js bootMismatch). Firmware before Matryoshka 1.7 cannot tell which one it has (#264), so this does not guess. */
export const BOOT_CODE_HELP =
  `Nothing was changed: the FM-1 refused this package (its screen says "update failed -5"), because ${STARTUP} is not ` +
  'the one inside it. It still runs its firmware. Which one it has could not be read: install the current Matryoshka, ' +
  'then try again, and this page will say which one it is.';

/** #264, read before sending: the FM-1 has Official Open's start-up part, the package is the V15. Restore Official Open;
 *  from Official Open, M-VAVE's own Workbench goes back to V15. */
export const BOOT_CODE_IS_OPEN =
  `Nothing was sent: ${STARTUP} is Official Open's, and the official V15 carries a different one, so the FM-1 would ` +
  'refuse it ("update failed -5"). Two safe ways on: keep Matryoshka, or put Official Open back with Restore Official ' +
  `Open below (M-VAVE's file: ${OPEN_RELEASES}). If you then want V15, use M-VAVE's own Workbench ` +
  `(${MVAVE_WORKBENCH}) while the FM-1 runs Official Open. ${ROM_BOOT}`;

/** the reverse: the FM-1 has V15's start-up part, the package is Official Open */
export const BOOT_CODE_IS_V15 =
  `Nothing was sent: ${STARTUP} is V15's, and Official Open carries a different one, so the FM-1 would refuse it ` +
  '("update failed -5"). Use Return to official V15 instead. To get Official Open on it, install Open with ' +
  "M-VAVE's own Workbench while the FM-1 runs V15.";

/** neither known start-up part: nothing of M-VAVE's may be written over it; we want to see it */
export const BOOT_CODE_IS_OTHER =
  `Nothing was sent: ${STARTUP} is neither V15's nor Official Open's, so the FM-1 would refuse both M-VAVE packages ` +
  '("update failed -5"). Keep Matryoshka. Please report it at https://github.com/glvno/matryoshka/issues with the ' +
  'code below; "tools/fm1_install.py --info --save-head boot.bin" saves the start-up part to a file to attach.';

/** the Install panel's refusal for an FM-1 set to ignore the editor (#702): nothing is sent, and how to undo it */
export const IGNORED_INSTALL = 'This FM-1 is set to ignore the editor, so nothing was installed: on it, GLO \u203a SYSTEM \u203a EDITOR to ALLOW, then press the button again.';

/** a running FM-1 the Install panel passes over (#702): Matryoshka that answers HELLO with GLO > LINK > CONNECTIONS > EDITOR at
 *  IGNORE. `link` is fm1ota.js's (send, read); other firmware is never asked, and no answer counts as ALLOW */
export async function ignoresEditor(link: { send(b: number[] | Uint8Array): boolean; read(ms: number): Promise<number[] | null> }, id: { text: string }): Promise<boolean> {
  if (firmwareKind(id.text) !== 'matryoshka' || !link.send(helloFrame())) return false;
  const end = Date.now() + 800;
  while (Date.now() < end) {
    const f = await link.read(end - Date.now());
    if (!f) break;
    const p = parse(f);
    if (p?.cmd === CMD.info) return editorSkips(parseInfo(p));
  }
  return false;
}

/** Check the connection, on an FM-1 set to ignore the editor (#702) */
export const IGNORED_CHECK = 'This FM-1 is set to ignore the editor: the install buttons leave it alone. On it, GLO \u203a SYSTEM \u203a EDITOR to ALLOW to install.';

/** an FM-1 fm1ota.js found: its link (open), identity and ports */
interface OtaDevice {
  link: { send(b: number[] | Uint8Array): boolean; read(ms: number): Promise<number[] | null>; close(): void };
  id: { text: string; model: string };
  input: { id: string };
  output: { id: string };
}

/** Every FM-1 on USB MIDI as the Install panel tells them apart (D-965): each answers the update handshake; a running
 *  Matryoshka also HELLO (set to ignore the editor or not, #702), then its name, serial and the test rig's mark
 *  (readFm1Id). Reads only; every link is closed again. */
export async function surveyFm1s(up: { findAll(): Promise<OtaDevice[]> }): Promise<FoundFm1[]> {
  const devs = await up.findAll();
  const found: FoundFm1[] = [];
  for (const [index, d] of devs.entries()) {
    try {
      const loader = /^ota-/i.test(d.id.model);
      const ask = linkAsk(d.link);
      const hello = loader || firmwareKind(d.id.text) !== 'matryoshka' ? null : await ask(helloFrame(), (p) => p?.cmd === CMD.info, 800, 2).catch(() => null);
      const info = hello && parseInfo(hello);
      const id = info ? await readFm1Id((frame, match) => ask(frame, match, 800, 2), info.features) : { name: null, serial: null, rig: false };
      found.push({
        inputId: d.input.id, outputId: d.output.id, loader, ignored: editorSkips(info), serial: id.serial, text: d.id.text,
        label: `${fm1Label({ ...id, index, count: devs.length })} (${d.id.text})`,
      });
    } finally {
      d.link.close();
    }
  }
  return found;
}

const ERRORS: Record<string, string> = {
  notfound: 'FM-1 not found. Check the USB data cable and close other apps that use the MIDI port.',
  ignored: IGNORED_INSTALL,
  model: 'This package is for a different device.',
  stopped: 'The device stopped answering. Nothing was written if this happened in the check step.',
  noloader: 'The update loader did not appear. Replug USB and press Install again; the device stays in update mode.',
  lost: 'The device was disconnected. Replug USB and press Install again to finish.',
  noreturn: 'The device did not come back: power-cycle it.',
  mismatch: 'Written, but the device reports a different identity.',
  badreq: 'The device asked for data outside the package.',
  phase: 'The device asked to finish a step other than the one running. Nothing more was sent.',
  felucca: 'Nothing was sent. Read the note above Install, tick its box and press Install again.',
  bootcode: BOOT_CODE_HELP,
  'bootcode-is-open': BOOT_CODE_IS_OPEN,
  'bootcode-is-v15': BOOT_CODE_IS_V15,
  'bootcode-is-other': BOOT_CODE_IS_OTHER,
};

/** an interrupted write can only be finished with a package the waiting loader may write (fm1ota.js loaderFits) */
function otherLoader(loader: string): string {
  if (loader === 'ota-' + STOCK_PRODUCT) return `The FM-1 waits in M-VAVE's update loader (${loader}) from an unfinished return to stock. Finish it with the one you started, Return to official V15 or Restore Official Open; nothing else may be written by that loader.`;
  if (/^ota-FM-1_[789]\d\d$/.test(loader)) return `The FM-1 waits in a Felucca-type update loader (${loader}) from an unfinished install. Finish it with Install Matryoshka or the package you were installing; the official V15 cannot be written by it.`;
  return `The FM-1 waits in an update loader this page does not know (${loader}). Nothing was written. Finish that update with the tool that started it.`;
}

function el<K extends keyof HTMLElementTagNameMap>(tag: K, props: Partial<HTMLElementTagNameMap[K]> & { class?: string } = {}, ...kids: (Node | string)[]): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  const { class: cls, ...rest } = props as Record<string, unknown>;
  if (cls) e.className = String(cls);
  Object.assign(e, rest);
  e.append(...kids);
  return e;
}

/** a screen font's id as the tools print it */
const fontHex = (id: number): string => id.toString(16).padStart(8, '0');

/** M-VAVE's stock V15 in web/public/firmware (Apache-2.0, NOTICE-FM-1_015.txt next to it) */
const STOCK_FILE = 'FM-1_015.fwsc';

async function readFile(f: File): Promise<Uint8Array> {
  return new Uint8Array(await f.arrayBuffer());
}

/** every slot of the bank as SLOT_INFO tells it, over the Install panel's link */
async function readSlots(ask: Ask, n: number): Promise<SlotInfo[]> {
  const out: SlotInfo[] = [];
  for (let s = 0; s < n; s++) {
    const got = parseSlot(await ask(slotInfoFrame(s), (p) => p?.cmd === CMD.slotReply && p.payload[0] === s, 800, 3));
    if (!got) throw new Error('unexpected answer to SLOT_INFO');
    out.push(got);
  }
  return out;
}

/** the pattern store's list (PATS: one PAT per entry) over the Install panel's link, asked again when it comes short */
async function readPatList(link: { send(b: Uint8Array): boolean; read(ms: number): Promise<number[] | null> }): Promise<StoredPatternEntry[]> {
  for (let t = 0; t < 3; t++) {
    link.send(patsFrame());
    const got: StoredPatternEntry[] = [];
    for (let f = await link.read(800); f; f = await link.read(800)) {
      const p = parse(f), e = p && parsePatEntry(p);
      if (!e) continue;
      if (e.entry) got[e.k] = e.entry;
      if (got.filter(Boolean).length >= e.count) return got.filter(Boolean);
    }
  }
  throw new Error('the FM-1 did not send its pattern store’s list');
}

/** a firmware package that comes with this copy of the app (web/public/firmware, made by `npm run firmware`): one per
 *  controls layout (D-1962, install-layout.ts) */
interface Bundle {
  version: string;
  product: string;
  /** its controls layout (tools/build.py's sidecar; absent from a package from before the two images) */
  layout?: ImageLayout;
  factory?: string;
  /** its package's file in ./firmware/ (loadBundles) */
  file: string;
  size: number;
  sha256: string;
  /** Maximum patch size in this exact build. Absent on older packages. */
  patchBytes?: number;
  /** the dev server's branch build (dev/branch-firmware.ts): where it comes from */
  dev?: string;
  /** set while it cannot be installed yet (the dev server's smoke test running or failed): why */
  wait?: string;
  /** the id of the screen font the package needs (#602; its sidecar's, sync-firmware.mjs), served beside it as
   *  matryoshka-font.bin; absent for a firmware with its type built in */
  font?: number;
}

type PackageInfo = Pick<Bundle, 'sha256' | 'product' | 'size' | 'font' | 'layout' | 'factory'>;

/** A sidecar identifies the package by digest, not by file name or version. The build writes hex, the site a number. */
export async function checkPackageFiles(raw: Uint8Array, side: PackageInfo | undefined, fontImage: Uint8Array | null) {
  const identity = productOf(raw);
  if (identity === STOCK_PRODUCT) throw new Error('this is the official V15: use Return to stock');
  if (isOpenProduct(identity)) throw new Error('Use Restore Official Open for an Official Open package.');
  const { product, expanded } = validateUpdatePackage(raw);
  if (side && (side.product !== product || side.size !== raw.length || side.sha256 !== await sha256hex(raw)))
    throw new Error('The firmware package does not match its .json file or checksum. Nothing was installed.');
  if (side?.layout !== undefined && (!Object.hasOwn(IMAGE_STEM, side.layout) ||
      (side.factory !== undefined && side.factory !== factoryFile(side.layout))))
    throw new Error('The controls layout and factory sounds in the .json file do not match. Nothing was installed.');
  const font = side?.font;
  if (expanded && font === undefined)
    throw new Error('This larger package needs its matching .json and screen font. Select all three files together.');
  if (font !== undefined && (!Number.isInteger(font) || !fontImage || fontImage[5] !== (expanded ? 6 : 10) || fontId(fontImage) !== font))
    throw new Error('Nothing was installed. Select the matching .fwsc, .json and screen font (.bin) from the same build.');
  // A bare older .fwsc can use the site's font only if the layout fits AND the rebooted firmware names it.
  return { product, expanded, fontImage: fontImage?.[5] === (expanded ? 6 : 10) ? fontImage : null };
}

async function loadBundle(lay: ImageLayout): Promise<Bundle | null> {
  try {
    const r = await fetch(`./firmware/${IMAGE_STEM[lay]}.json`, { cache: 'no-cache' });
    if (!r.ok) return null;
    const b = (await r.json()) as Bundle; // a dev server answers a missing file with the page itself: that is not JSON
    if (!b || typeof b.version !== 'string' || typeof b.product !== 'string') return null;
    // Only the original, unsuffixed release package predates layout metadata. Never substitute another image.
    if (b.layout !== lay && !(lay === 'modern' && b.layout === undefined && (b.wait || /^v?1\.([0-9]|[1-3]\d|4[0-4])\./.test(b.version)))) return null;
    return { ...b, file: `${IMAGE_STEM[lay]}.fwsc` };
  } catch {
    return null;
  }
}

/** a `beforeunload` guard for the length of an install (#147): closing, reloading or leaving the page then asks first.
 *  Disarmed otherwise, so the page can still use the back-forward cache. */
export function guardUnload(target: EventTarget): { arm(): void; disarm(): void } {
  const stop = (event: Event): void => {
    event.preventDefault();
    // older browsers want returnValue set too; a plain Event (as in tests) has it read-only
    if (typeof BeforeUnloadEvent !== 'undefined' && event instanceof BeforeUnloadEvent) event.returnValue = '';
  };
  return {
    arm: () => target.addEventListener('beforeunload', stop),
    disarm: () => target.removeEventListener('beforeunload', stop),
  };
}

/** why Escape leaves the Install panel open while an install runs (D-1525) */
export const INSTALL_HOLDS_ESCAPE = 'Installing: Escape keeps this panel open until the install ends. Close hides it, and the install goes on.';

/** the bundled images, each layout's (null: not bundled). A matryoshka.json that names no layout is a release from before
 *  the two images (1.44 and older), whose controls are LEGACY's alone */
async function loadBundles(): Promise<Record<ImageLayout, Bundle | null>> {
  const [modern, legacy, modern146] = await Promise.all([loadBundle('modern'), loadBundle('legacy'), loadBundle('modern146')]);
  return modern && !modern.layout && !modern.dev ? { modern: null, legacy: legacy ?? modern, modern146 } : { modern, legacy, modern146 };
}

/** the Install panel's page in `root`; `escapeHeld` is why Escape must leave it open now (shown on the page too), or null;
 *  `switchControls` sets the legacy box for a reinstall with the other layout's image (FM-1 & MIDI › Controls, D-194) */
export function buildFlashTab(root: HTMLElement, choice: () => Fm1Choice | null = () => null): { escapeHeld(): string | null; switchControls(legacy: boolean): void } {
  const logEl = el('pre', { class: 'log', textContent: 'Ready.\n' });
  const bar = el('progress', { max: 100, value: 0 });
  /** the step the bar is at */
  const stage = el('p', { class: 'muted', textContent: '' });
  const show = (value: number, step: string): void => {
    bar.value = value;
    stage.textContent = step;
  };
  /** this run's progress: install() makes one with room for a Matryoshka's screen font and, ticked, its factory sounds */
  let meter = installMeter(show, 1);
  // shown while an install runs: browsers give only a generic text for beforeunload
  const keepOpen = el('p', { class: 'muted', hidden: true, textContent: 'Installing: keep this tab open. If it is closed, open Install firmware again and press the same button to finish.' });
  // shown when Escape is pressed while an install runs: it closes nothing then (D-1525)
  const escHeld = el('p', { class: 'muted', hidden: true, textContent: INSTALL_HOLDS_ESCAPE });
  escHeld.setAttribute('role', 'status');
  const unload = guardUnload(window);
  const log = (s: string): void => {
    logEl.textContent += s + '\n';
    logEl.scrollTop = logEl.scrollHeight;
  };
  let busy = false;
  /** one of the install runs is going (not Check the connection) */
  let installing = false;
  let bundles: Record<ImageLayout, Bundle | null> = { modern: null, legacy: null, modern146: null };

  const ack = el('input', { type: 'checkbox', id: 'ack' });
  // the factory sounds after a Matryoshka install (#915): ticked by default, a warning when unticked
  const factoryBox = el('input', { type: 'checkbox', id: 'install-factory', checked: true });
  const factoryWarn = el('p', { class: 'card warn', hidden: true, textContent: FACTORY_WARNING });
  factoryBox.onchange = () => (factoryWarn.hidden = factoryBox.checked);
  // the controls layout's image (D-194, D-1962): by the FM-1's identity until the box is changed
  const legacyBox = el('input', { type: 'checkbox', id: 'install-legacy' });
  const shortcutsBox = el('input', { type: 'checkbox', id: 'install-modern146' });
  let layoutChosen = false;
  const selectedLayout = (): ImageLayout => legacyBox.checked ? 'legacy' : shortcutsBox.checked ? 'modern146' : 'modern';
  const bundle = (): Bundle | null => bundles[selectedLayout()] ?? (layoutChosen ? null : bundles.legacy ?? bundles.modern);
  const chooseLayout = (layout: ImageLayout): void => {
    layoutChosen = true;
    legacyBox.checked = layout === 'legacy';
    shortcutsBox.checked = layout === 'modern146';
    switchNote.hidden = true;
    showBundle();
  };
  legacyBox.onchange = () => chooseLayout(legacyBox.checked ? 'legacy' : 'modern');
  shortcutsBox.onchange = () => chooseLayout(shortcutsBox.checked ? 'modern146' : 'modern');
  /** shown after FM-1 & MIDI › Controls asked for the other layout */
  const switchNote = el('p', { class: 'card warn', hidden: true });
  /** the box as D-194 has it for the FM-1 found, unless it was changed by hand */
  const legacyFor = (fm1: { text: string; loader: boolean } | null): void => {
    if (!fm1 || layoutChosen) return;
    legacyBox.checked = legacyByDefault(fm1.text, fm1.loader);
    showBundle();
    log(`Use legacy controls layout: ${legacyBox.checked ? 'ticked' : 'unticked'} (this FM-1 ${fm1.loader ? 'waits in update mode' : `runs ${fm1.text}`})`);
  };
  // installing over Felucca (#73): shown once the FM-1 reports a Felucca identity, needed for any non-stock install then
  const feluccaAck = el('input', { type: 'checkbox', id: 'ack-felucca' });
  const feluccaNote = el('div', { class: 'card warn', hidden: true }, el('h2', { textContent: 'Felucca projects, samples and presets' }), el('p', { textContent: FELUCCA_WARNING }), el('label', {}, feluccaAck, ' I have saved what I need: install anyway'));
  // an FM-1 on anything but the official V15 or Matryoshka (#161): a recommendation, nothing is blocked
  const foreignNote = el('div', { class: 'card warn', hidden: true });
  const noteForeign = (identity: string): void => {
    const kind = firmwareKind(identity);
    foreignNote.hidden = kind === 'stock' || kind === 'matryoshka';
    if (foreignNote.hidden) return;
    const text = `This FM-1 runs ${identity}. Returning to official V15 first is recommended.`;
    foreignNote.replaceChildren(el('p', { textContent: `${text} Press Return to official V15, check that it boots, then install Matryoshka.` }));
    log(text);
  };
  const accepted = (): boolean => ack.checked;
  const supported = 'requestMIDIAccess' in navigator;
  /** which FM-1 this button press installs on, among several (D-965): found by its first access(), the same to the end */
  let plan: Exclude<InstallPlan, { refuse: string }> | null = null;
  /** the installer, kept off every FM-1 but the one this press installs on */
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  const access = async (): Promise<any> => {
    const midi = await navigator.requestMIDIAccess({ sysex: true });
    if (!plan) {
      const p = installPlan(await surveyFm1s(new Updater(midi)), choice());
      if ('refuse' in p) throw new Error(`nothing was sent: ${p.refuse}`);
      plan = p;
      if (p.target && p.others.length) log(`installing on ${p.target.label}; the other FM-1${p.others.length > 1 ? 's are' : ' is'} left alone`);
    }
    const avoid = new Set(plan.avoid), others = plan.others.map((d) => d.inputId);
    // (another FM-1 that left meanwhile may come back as an update loader or under new ports: nothing more is written)
    const check = (): void => {
      if (others.some((id) => midi.inputs.get(id)?.state !== 'connected')) throw new Error(OTHER_CHANGED);
    };
    return new Updater(midi, log, { skip: ignoresEditor, avoid: (p: MIDIPort) => avoid.has(p.id), check: others.length ? check : undefined });
  };

  /** the FM-1 an install goes on, its identity and whether it waits in an update loader (null: none found; install()
   *  then says so) */
  const foundFm1 = async (): Promise<{ text: string; loader: boolean } | null> => {
    const up = await access();
    if (plan?.target) return plan.target;
    const dev = await up.find();
    if (!dev) return null;
    dev.link.close();
    return { text: dev.id.text, loader: /^ota-/i.test(dev.id.model) };
  };

  /** every button's action; `installs` (the four install runs, not Check the connection) guards the page against
   *  closing until the run ends */
  const run = async (name: string, fn: () => Promise<void>, installs = false): Promise<void> => {
    if (busy) return;
    busy = true;
    plan = null;
    setButtons();
    if (installs) {
      installing = true;
      unload.arm();
      keepOpen.hidden = false;
    }
    meter = installMeter(show, 1);
    show(0, '');
    log(`\n— ${name}`);
    try {
      await fn();
      if (installs) meter.done();
    } catch (e) {
      const err = e as Error & { code?: string; detail?: string };
      if (err.code === 'whichtarget') (sureRow.hidden = false), sureRow.scrollIntoView({ block: 'nearest' });
      if (err.code === 'otherloader') log(`ERROR: ${otherLoader(err.detail ?? '')}`);
      else log(`ERROR: ${(err.code && ERRORS[err.code]) || err.message}${err.detail ? ` (${err.detail})` : ''}`);
      if (installs) stage.textContent = 'Stopped: see the log below';
    } finally {
      unload.disarm();
      keepOpen.hidden = true;
      escHeld.hidden = true;
      busy = installing = false;
      setButtons();
    }
  };

  const step = (kind: string, a?: unknown): void => {
    if (kind === 'start') log(`starting the update on ${a}`);
    else if (kind === 'verify') {
      if (Number(a) === 1) log('checking the package…');
    } else if (kind === 'loader') log('switching to update mode');
    else if (kind === 'write') meter.write(Number(a));
    else if (kind === 'reboot') meter.restart(), log('restarting');
    else if (kind === 'done') meter.back(), log(`done: the FM-1 runs ${a}`);
  };

  /** A running Felucca needs the extra acknowledgement before a non-stock install. */
  const overFelucca = (dev: OtaDevice): void => {
    noteForeign(dev.id.text);
    if (!runsFelucca(dev.id.text)) return;
    feluccaNote.hidden = false;
    feluccaNote.scrollIntoView({ block: 'nearest' });
    if (!feluccaAck.checked) throw Object.assign(new Error('felucca'), { code: 'felucca', detail: dev.id.text });
    log(`installing over Felucca (${dev.id.text}): its projects and samples in the shared sectors will be overwritten`);
  };

  /** A locally selected sidecar can match the font but never relaxes the bank checks. */
  const install = async (raw: Uint8Array, factory: boolean, side?: PackageInfo, selectedFont?: Uint8Array, patchBytes?: number): Promise<void> => {
    const matryoshka = /^FM-1_7/.test(productOf(raw));
    const { product, expanded, fontImage } = await checkPackageFiles(raw, side, matryoshka ? selectedFont ?? await fetchFont() : null);
    log(`package: ${product}, ${raw.length} bytes`);
    meter = installMeter(show, !matryoshka ? 1 : factory ? 3 : 2);
    const up = await access(), image = logicalImage(raw);
    if (await up.resume(image, step, product, undefined, expanded)) {
      log('an earlier update was unfinished: it is finished now');
    } else {
      await up.install(image, product, step, expanded, async (dev: OtaDevice, proof: Parsed | null) => {
        overFelucca(dev);
        await checkBank(dev, proof, matryoshka ? product : undefined, patchBytes);
      }, readInfo);
    }
    if (matryoshka) await installAfter(fontImage, factory, side?.font, side?.layout);
  };

  const readInfo = (dev: OtaDevice) => linkAsk(dev.link)(helloFrame(), (p) => p?.cmd === CMD.info, 800, 2).catch(() => null);

  /** Every replacement checks for instrument projects on the actual upgrade link. Only Matryoshka
   *  packages (product supplied) also need the patch size and pre-1.26 bank checks. */
  const checkBank = async (dev: OtaDevice, proof: Parsed | null, product?: string, patchBytes?: number): Promise<void> => {
    if (firmwareKind(dev.id.text) !== 'matryoshka') return;   // (no Matryoshka bank on it)
    const ask = linkAsk(dev.link);
    const hello = proof ?? await readInfo(dev);
    const info = hello && parseInfo(hello);
    const problem = bankBackupProblem(info);
    if (problem) throw new Error(`Nothing was installed. ${problem}`);
    if (!product || !info) return;
    let slots: SlotInfo[] | undefined;
    const read = async (): Promise<SlotInfo[]> => {
      if (!slots) {
        log('reading the bank…');
        slots = await readSlots(ask, slotCount(info));
      }
      return slots;
    };
    await checkWideBank(info, patchBytes, read);
    if (packageBeforeStore(product) && storesEveryPattern(info)) return await checkOlder(dev.link, ask, info, read);
    if (!packageHasSmallBank(product) || !needsBankCheck(info)) return;
    const plan = bankPlan(await read());
    if (plan.kind === 'install') return;
    if (plan.kind === 'moves') return log(movesText(plan.moving));
    const erase = await chooseKept(plan.used);
    if (!erase) throw new Error(`nothing was installed, nothing was erased: ${tooManyText(plan.used)}`);
    for (const s of erase) {
      const a = await ask(slotEraseFrame(s), (p) => p?.cmd === CMD.ack && p.payload[0] === CMD.slotErase && p.payload[1] === s, 4000, 1);
      if (a.payload[2]) throw new Error(`nothing was installed: slot ${slotLabel(s)} could not be erased (status ${a.payload[2]})`);
      log(`slot ${slotLabel(s)} erased`);
    }
    const after = bankPlan(await readSlots(ask, slotCount(info)));
    if (after.kind === 'choose') throw new Error(`nothing was installed: ${tooManyText(after.used)}`);
    if (after.kind === 'moves') log(movesText(after.moving));
  };

  /** a bank of more than 48 patches (#1202, G9): every used slot ticked to keep at first; for each one this browser has a
   *  copy of (Library > Patches' match: the slot's name and length), Save to this browser keeps it in Your patches (the FM-1
   *  cannot send a patch). The slots to erase once at most 48 are kept, or null on Cancel */
  const chooseKept = (used: SlotInfo[]): Promise<number[] | null> => {
    const known = bankCandidates();
    const keep = new Map(used.map((s) => [s.slot, true]));
    const saved = new Set<number>();
    const copies = new Map(used.map((s) => [s.slot, knownCopy(s, known)]));
    const count = el('p', { class: 'muted' });
    const go = el('button', { class: 'primary' });
    const cancel = el('button', { textContent: 'Cancel' });
    const erasing = (): SlotInfo[] => used.filter((s) => !keep.get(s.slot));
    const sync = (): void => {
      const n = used.length - erasing().length;
      count.textContent = `Keeping ${n} of ${BANK_SLOTS}.${n > BANK_SLOTS ? ` Untick ${n - BANK_SLOTS} more.` : ''}`;
      go.disabled = n > BANK_SLOTS;
      go.textContent = `Erase ${erasing().length} and install`;
    };
    const rows = used.map((s) => {
      const copy = copies.get(s.slot);
      const box = el('input', { type: 'checkbox', checked: true, ariaLabel: `keep slot ${slotLabel(s.slot)}` });
      box.onchange = () => { keep.set(s.slot, box.checked); sync(); };
      const save = copy && el('button', { textContent: 'Save to this browser', title: `Keep "${copy.name}" in Your patches: this browser's copy of it (the FM-1 cannot send a patch)` });
      if (save && copy) save.onclick = () => {
        const r = savePatch({ ...copy.patch, name: copy.name });
        log(r.msg);
        if (!r.ok) return;
        saved.add(s.slot);
        save.textContent = 'Saved in this browser';
        save.disabled = true;
      };
      return el('div', { class: 'bank-row' },
        el('label', { class: 'grow' }, box, ` ${slotLabel(s.slot)}  ${s.name || '(no name)'}`),
        save || el('span', { class: 'muted', textContent: 'no copy in this browser, and the FM-1 cannot send it' }));
    });
    const dlg = el('dialog', { class: 'help sync-ask flash-bank' },
      el('div', { class: 'sync-ask-body' },
        el('h2', { textContent: `Keep ${BANK_SLOTS} patches` }),
        el('p', { textContent: `${tooManyText(used)} Untick the patches to erase, then install; Cancel leaves the FM-1 as it is. Save to this browser keeps a patch in Your patches first, where this browser has a copy.` }),
        el('div', { class: 'bank-list' }, ...rows),
        count,
        el('div', { class: 'sync-ask-actions' }, go, cancel)));
    sync();
    let result: number[] | null = null;
    cancel.onclick = () => dlg.close();
    go.onclick = () => {
      const gone = erasing().filter((s) => !saved.has(s.slot));
      if (gone.length && !window.confirm(`Erase ${slotList(gone)}? ${gone.some((s) => !copies.get(s.slot)) ? 'This browser has no copy of some of them, so they are gone for good.' : 'They were not saved to this browser.'}`)) return;
      result = erasing().map((s) => s.slot);
      dlg.close();
    };
    return new Promise((done) => {
      dlg.addEventListener('close', () => { dlg.remove(); done(result); }, { once: true });
      root.append(dlg);
      dlg.showModal();
    });
  };

  /** before firmware older than 1.26 (#1202, P2): over an FM-1 that keeps every pattern 2..64 in its pattern store, the
   *  warning first, with a backup of the bank read from the FM-1 offered (bankBackup: every slot by SLOT_GET, the kept
   *  copies; while the FM-1 cannot lend its running patch, it says why and offers Retry); firmware without SLOT_GET gets
   *  the warning alone. Nothing is installed until the user presses Install anyway. */
  const checkOlder = async (link: OtaDevice['link'], ask: Ask, info: Info, readSlots: () => Promise<SlotInfo[]>): Promise<void> => {
    let backup: BankBackup | null = null;
    if (sendsBank(info)) {
      log('this FM-1 keeps its patterns in the pattern store: reading its bank, its patterns and kept copies for a backup…');
      const slots = await readSlots();
      const read = {
        info,
        slot: (s: number, mode: number) => readSlotBinary((f, m) => ask(f, m, 800, 3), s, mode),
        list: () => readPatList(link),
        pattern: (id: number) => readStoredPattern((f, m) => ask(f, m, 800, 3), id),
      };
      while (!backup) {
        try {
          backup = await bankBackup(slots, bankCandidates(), read);
        } catch (e) {
          if (!(e instanceof BackupHeld)) throw e;
          if (!(await retryAsk(e.message))) throw new Error(`nothing was installed: ${e.message}`);
        }
      }
    }
    if (!(await olderAsk(backup))) throw new Error(`nothing was installed: ${OLDER_FIRMWARE_TEXT}`);
    log('installing firmware older than 1.26 anyway: it does not read the patterns in the pattern store');
  };

  /** a dialog that shows `text` before the bank backup with Retry (true) and Cancel */
  const retryAsk = (text: string): Promise<boolean> => {
    const retry = el('button', { class: 'primary', textContent: 'Retry' });
    const cancel = el('button', { textContent: 'Cancel' });
    const dlg = el('dialog', { class: 'help sync-ask flash-bank' },
      el('div', { class: 'sync-ask-body' },
        el('h2', { textContent: 'Back up the bank' }),
        el('p', { textContent: text }),
        el('div', { class: 'sync-ask-actions' }, retry, cancel)));
    let result = false;
    cancel.onclick = () => dlg.close();
    retry.onclick = () => {
      result = true;
      dlg.close();
    };
    return new Promise((done) => {
      dlg.addEventListener('close', () => { dlg.remove(); done(result); }, { once: true });
      root.append(dlg);
      dlg.showModal();
    });
  };

  /** the warning before firmware older than 1.26 goes onto a 1.26 FM-1: Back up to this browser (the patches it has a copy
   *  of into Your patches, the slots and kept copies kept, bank-backup.ts), Back up to a file (a browser backup file of
   *  the same, which Load patch from .json takes), Install anyway (true) or Cancel. `backup` null: the FM-1 cannot send
   *  its bank, and only the warning shows */
  const olderAsk = (backup: BankBackup | null): Promise<boolean> => {
    const go = el('button', { class: 'primary', textContent: 'Install anyway' });
    const cancel = el('button', { textContent: 'Cancel' });
    const texts: string[] = [`${OLDER_FIRMWARE_TEXT} ${backup ? BACKUP_TEXT : NO_BACKUP_TEXT}`];
    const actions: HTMLButtonElement[] = [];
    if (backup) {
      const n = backup.slots.length, k = backup.kept.length, empty = !n && !k;
      const toBrowser = el('button', { textContent: 'Back up to this browser', disabled: empty, title: 'Keep the slots and kept copies in this browser, and the patches it has a copy of in Your patches' });
      const toFile = el('button', { textContent: 'Back up to a file', disabled: empty, title: 'Save the slots, the kept copies and the patches this browser has a copy of as a file: Load patch from .json brings them back' });
      toBrowser.onclick = () => {
        keepBackup(backup.slots, backup.kept);
        const failed = backup.patches.map((p) => savePatch(p)).filter((r) => (log(r.msg), !r.ok));
        log(`the bank's ${n} slot${n === 1 ? '' : 's'} and ${k} kept cop${k === 1 ? 'y' : 'ies'} kept in this browser`);
        if (failed.length) return;
        toBrowser.textContent = 'Backed up in this browser';
        toBrowser.disabled = true;
      };
      toFile.onclick = () => {
        const saved = Date.now();
        const file = backupFile({
          'matryoshka.patches': JSON.stringify(backup.patches.map((p) => ({ name: p.name, patch: p, saved }))),
          [BANK_BACKUP_KEY]: slotsJson(backup.slots),
          [KEPT_PATTERNS_KEY]: keptJson(backup.kept),
        }, location.origin);
        const a = document.createElement('a');
        a.href = URL.createObjectURL(new Blob([JSON.stringify(file, null, 2)], { type: 'application/json' }));
        a.download = `matryoshka-fm1-bank-${file.saved.slice(0, 10)}.json`;
        document.body.append(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(a.href), 1000);
        log(`the bank's ${n} slot${n === 1 ? '' : 's'} and ${k} kept cop${k === 1 ? 'y' : 'ies'} saved to ${a.download}`);
      };
      actions.push(toBrowser, toFile);
      const p = backup.patches.length;
      texts.push(`The backup holds ${n} slot${n === 1 ? '' : 's'} (${p} of ${n === 1 ? 'it' : 'them'} also as ${p === 1 ? 'a patch' : 'patches'} this browser has a copy of) and ${k} kept cop${k === 1 ? 'y' : 'ies'}.`
        + (backup.onlyNew.length ? ` ${onlyNewText(backup.onlyNew)}` : '')
        + (backup.unreadable.length ? ` The FM-1 could not read ${slotList(backup.unreadable)}.` : ''));
    }
    const dlg = el('dialog', { class: 'help sync-ask flash-bank' },
      el('div', { class: 'sync-ask-body' },
        el('h2', { textContent: 'Firmware older than 1.26' }),
        ...texts.map((t) => el('p', { textContent: t })),
        el('div', { class: 'sync-ask-actions' }, ...actions, go, cancel)));
    let result = false;
    cancel.onclick = () => dlg.close();
    go.onclick = () => {
      result = true;
      dlg.close();
    };
    return new Promise((done) => {
      dlg.addEventListener('close', () => { dlg.remove(); done(result); }, { once: true });
      root.append(dlg);
      dlg.showModal();
    });
  };

  /** what a Matryoshka install writes once the FM-1 runs the new firmware, over one link: the screen font its firmware
   *  needs (#602, font-content.ts), always, unless it is there already; then, with `factory` (the box ticked), the
   *  newest factory set it reads (#915, factory-content.ts), unless it holds that one already. `fontImage`: this
   *  site's font, installed only when it is the one the firmware names */
  const installAfter = async (fontImage: Uint8Array | null, factory: boolean, expectedFont?: number, layout?: ImageLayout): Promise<void> => {
    const up = await access();
    let dev = null;
    for (let t = 0; t < 10 && !dev; t++) {
      dev = await up.find((id: { model: string }) => !/^ota-/i.test(id.model));
      if (!dev) await new Promise((r) => setTimeout(r, 1500));
    }
    if (!dev) throw new Error('the FM-1 did not come back after the install: connect it in the editor to install the screen font and the factory sounds');
    try {
      up.check?.();
      const ask = linkAsk(dev.link);
      const info = parseInfo(await ask(helloFrame(), (p) => p?.cmd === CMD.info, 800, 3));
      if (expectedFont !== undefined && info?.font?.id !== expectedFont)
        throw new Error('Firmware installed, but the FM-1 did not confirm the expected screen font. No font or factory sounds were written.');
      if (!info) return log('this firmware did not say what it holds: nothing more to install');
      if (editorSkips(info)) return log(IGNORED_INSTALL);
      const serial = plan?.target?.serial;   // (among several FM-1s: the one installed on, by its serial when it tells it)
      if (serial && (await readFm1Id((frame, match) => ask(frame, match, 800, 3), info.features)).serial !== serial)
        throw new Error(`nothing more was installed: ${OTHER_CHANGED}`);

      const offer = fontOffer(info.font, fontImage);
      if (!info.font) log('screen font: built into this firmware');
      else if (!offer) log(`screen font: current (font ${fontHex(info.font.id)})`);
      else if (!offer.install || !fontImage) log(offer.text);
      else {
        log('installing the screen font…');
        await installFont(ask, fontImage, (done, total) => meter.font(done, total));
        log(`screen font installed (font ${fontHex(info.font.id)}, ${fontImage.length} bytes)`);
      }

      if (!factory) return log('factory sounds: not installed (the box is unticked). The editor offers them when the FM-1 connects.');
      if (!(info.features & FEATURE_FACTORY)) return log('this firmware has no factory region: nothing more to install');
      log('installing the factory instruments and presets…');
      const fi = await factoryInfo(ask);
      const set = pickSet(await loadFactorySets(), fi);
      if (!set || (layout === 'modern146' && set.file !== factoryFile(layout)))
        throw new Error('no matching factory sounds for this firmware come with this copy of the app');
      const stale = staleFactoryPart(fi, set);
      if (!stale) return log(`factory sounds: current (version ${fi.version})`);
      if (stale !== 'set') log(`factory sounds: current, but the ${stale === 'help' ? 'help text' : 'radio program'} is older: installing`);
      const image = await fetchFactoryImage(set);
      await installFactory(ask, image, (done, total) => meter.factory(done, total));
      log(`factory sounds installed (version ${set.version}, ${image.length} bytes)`);
    } finally {
      dev.link.close();
    }
  };

  // ---- Matryoshka
  const installBtn = el('button', { textContent: 'Install Matryoshka firmware', class: 'primary' });
  const bundleInfo = el('p', { class: 'muted', textContent: 'Looking for the firmware package…' });
  const memoryNote = el('p', { class: 'warn', hidden: true, textContent: 'Before upgrading, copy your patches from the FM-1 into Library › Patches. This firmware stores larger patches, but some older patches with long delays or many effects may no longer fit in memory when you play them.' });
  installBtn.onclick = () => {
    const factory = factoryBox.checked;
    void run('install Matryoshka', async () => {
      if (!bundle()) throw new Error('no firmware package is bundled with this copy of the app');
      legacyFor(await foundFm1());                       // (the FM-1 this press installs on: the box's default, D-194)
      const lay = selectedLayout(), b = bundles[lay];
      if (!b) throw new Error(`nothing was sent: this copy of the app has no firmware for ${IMAGE_NAME[lay]}`);
      if (b.wait) throw new Error(`nothing was sent: ${b.wait}`);
      log(`controls: ${IMAGE_NAME[lay]}, ${b.file}`);
      const r = await fetch(`./firmware/${b.file}?v=${b.sha256}`, { cache: 'no-cache' });
      if (!r.ok) throw new Error('the bundled firmware package could not be loaded');
      const raw = new Uint8Array(await r.arrayBuffer());
      await install(raw, factory, b, undefined, b.patchBytes);
      switchNote.hidden = true;
    }, true);
  };
  const showBundle = (): void => {
    memoryNote.hidden = !Object.values(bundles).some((image) => image?.patchBytes === MAX_PATCH_BYTES);
    const b = bundle();
    const what = b && `${/^matryoshka/i.test(b.version) ? b.version : `Matryoshka ${b.version}`} (${b.product}, ${Math.round(b.size / 1024)} KB)`;
    const available = (Object.keys(bundles) as ImageLayout[]).filter(lay => bundles[lay]).map(lay => IMAGE_NAME[lay]).join(', ');
    bundleInfo.textContent = !b && available
      ? `No firmware for ${IMAGE_NAME[selectedLayout()]} comes with this app. Available: ${available}.`
      : !b
      ? 'No firmware package comes with this copy of the app. Run npm run firmware -- --ci in web/ (the newest CI build) and reload; or choose a .fwsc file below.'
      : b.dev
        ? `${b.size ? `${what}: ` : ''}${b.dev}.${b.wait ? ` ${b.wait}` : ''}`
        : `${what} comes with this app. Controls: ${available}. GPL-3.0; three JieLi SDK files inside are Apache-2.0.`;
    setButtons();
  };
  const refreshBundles = async (): Promise<void> => {
    bundles = await loadBundles();
    showBundle();
    if (Object.values(bundles).some(b => b?.wait?.includes('running'))) setTimeout(refreshBundles, 5000);
  };
  void refreshBundles();

  const findBtn = el('button', { textContent: 'Check the connection' });
  findBtn.onclick = () =>
    run('find device', async () => {
      const found = await surveyFm1s(new Updater(await navigator.requestMIDIAccess({ sysex: true })));
      if (found.length > 1) {   // (several FM-1s, D-965: each, and which one the install buttons take)
        for (const d of found) log(`${d.label}  [${d.loader ? 'update loader: an update was not finished' : d.ignored ? 'set to ignore the editor' : 'running'}]`);
        const p = installPlan(found, choice());
        return log('refuse' in p ? `the install buttons send nothing now: ${p.refuse}`
          : p.target ? `the install buttons install on ${p.target.label}` : 'the install buttons leave them alone: each is set to ignore the editor');
      }
      const dev = await (await access()).find();
      if (!dev) throw Object.assign(new Error('not found'), { code: 'notfound' });
      log(`${dev.id.text}  [${/^ota-/i.test(dev.id.model) ? 'update loader: an update was not finished' : 'running'}]  port: ${dev.name}`);
      legacyFor({ text: dev.id.text, loader: /^ota-/i.test(dev.id.model) });
      const ignored = !/^ota-/i.test(dev.id.model) && (await ignoresEditor(dev.link, dev.id));
      dev.link.close();
      if (/^ota-/i.test(dev.id.model)) return;
      if (ignored) log(IGNORED_CHECK);
      const older = updateOffer(runningVersion(null, dev.id.text), bundle()?.dev ? null : bundle()?.version);   // (#216)
      if (older) log(`${older} Install Matryoshka firmware updates it.`);
      noteForeign(dev.id.text);
      if (runsFelucca(dev.id.text)) (feluccaNote.hidden = false), log('this FM-1 runs Felucca: read the note about its projects and samples before installing');
    });

  // ---- another package
  const pkgFile = el('input', { type: 'file', multiple: true, accept: '.fwsc,.json,.bin' });
  const pkgBtn = el('button', { textContent: 'Install this package' });
  pkgBtn.onclick = () => {
    const factory = factoryBox.checked;
    void run('install package', async () => {
      const files = Array.from(pkgFile.files ?? []);
      const one = (ext: string): File | undefined => {
        const matching = files.filter((f) => f.name.toLowerCase().endsWith(ext));
        if (matching.length > 1) throw new Error(`Choose only one ${ext} file.`);
        return matching[0];
      };
      const f = one('.fwsc'), json = one('.json'), bin = one('.bin');
      if (!f || (bin && !json)) throw new Error('Choose one .fwsc package. To include its screen font, select its .json and .bin too.');
      const side = json ? JSON.parse(await json.text()) : undefined;
      if (/^matryoshka-modern146[.-]/i.test(f.name) && side?.layout !== 'modern146')
        throw new Error('Select the matching .json file for MODERN with 1.46.1 shortcuts. Nothing was installed.');
      if (typeof side?.font === 'string' && /^[0-9a-f]{8}$/i.test(side.font)) side.font = Number.parseInt(side.font, 16);
      await install(await readFile(f), factory, side, bin && await readFile(bin));
    }, true);
  };

  // ---- return to stock: M-VAVE's V15 comes with the app (Apache-2.0, from m-vave/fm1_open); validateStockPackage checks
  // its size, SHA-256 and layout before anything is sent, for the bundled file and for one the user picks alike
  /** an M-VAVE package through M-VAVE's loader: a cut-off one is finished only with the package it started with
   *  (mvave-target.ts), so the target is remembered from just before the loader is staged until the FM-1 is back */
  const mvaveInstall = async (target: MvaveTarget, image: Uint8Array, product: string): Promise<void> => {
    const guard = targetGuard(target, sure.checked);
    sure.checked = false;
    const up = await access();
    if (await up.resume(image, step, product, guard)) {
      log('an earlier update was unfinished: it is finished now');
    } else {
      await up.install(image, product, step, false, async (dev: OtaDevice, proof: Parsed | null) => {
        await checkBank(dev, proof);
        rememberTarget(target);
      });
    }
    rememberTarget(null);
    sureRow.hidden = true;
  };
  const returnToStock = async (raw: Uint8Array): Promise<void> => {
    const v = await validateStockPackage(raw);
    log(`package: ${v.product}, ${raw.length} bytes, SHA-256 checked`);
    await mvaveInstall('v15', v.image, v.product); // also finishes a return to stock that was cut off
  };
  // ---- restore Official Open (#183): M-VAVE's own file, not bundled (its engine is proprietary); for an FM-1 whose
  // boot code is Official Open's, which refuses the V15
  const openFile = el('input', { type: 'file', accept: '.fwsc,.html' });
  const openBtn = el('button', { textContent: TARGET_NAME.open });
  openBtn.onclick = () =>
    run('restore Official Open', async () => {
      const f = openFile.files?.[0];
      if (!f) throw new Error("choose M-VAVE's Official Open: the Workbench page (.html) or its .fwsc");
      const v = await validateOpenPackage(await readFile(f));
      log(`package: ${v.product} (M-VAVE Official Open), ${v.size} bytes, its boot code and loader checked`);
      await mvaveInstall('open', v.image, v.product);
    }, true);
  // shown when M-VAVE's loader waits and this browser does not remember for which package
  const sure = el('input', { type: 'checkbox', id: 'mvave-sure' });
  const sureRow = el('div', { class: 'card warn', hidden: true }, el('p', { textContent: WHICH_TARGET }), el('label', {}, sure, ' I know which one was cut off: I press that one next'));
  const stockBtn = el('button', { textContent: 'Return to official V15' });
  stockBtn.onclick = () =>
    run('return to official V15', async () => {
      const r = await fetch(`./firmware/${STOCK_FILE}`, { cache: 'no-cache' });
      if (!r.ok) throw new Error('the bundled official V15 could not be loaded: use your own FM-1.fwsc below');
      await returnToStock(new Uint8Array(await r.arrayBuffer()));
    }, true);
  const stockOnly = el('input', { type: 'file', accept: '.fwsc' });
  const stockFileBtn = el('button', { textContent: 'Return with this file' });
  stockFileBtn.onclick = () =>
    run('return to official V15 (your file)', async () => {
      const f = stockOnly.files?.[0];
      if (!f) throw new Error('choose the unmodified official FM-1.fwsc');
      await returnToStock(await readFile(f));
    }, true);

  function setButtons(): void {
    findBtn.disabled = busy || !supported;
    legacyBox.disabled = shortcutsBox.disabled = busy;
    installBtn.disabled = busy || !supported || !accepted() || !bundle() || !!bundle()?.wait;
    for (const b of [pkgBtn, stockBtn, stockFileBtn, openBtn]) b.disabled = busy || !supported || !accepted();
  }
  ack.onchange = setButtons;

  const card = (title: string, ...kids: (Node | string)[]): HTMLElement => el('div', { class: 'card' }, el('h2', { textContent: title }), ...kids);

  const licences = el('p', { class: 'muted' }, 'Licences: ', el('a', { href: './firmware/LICENSE-GPL-3.0.txt', textContent: 'GPL-3.0' }), ', ', el('a', { href: './firmware/LICENSE-Apache-2.0.txt', textContent: 'Apache-2.0' }), '. Source: ', el('a', { href: 'https://github.com/glvno/matryoshka', textContent: 'Matryoshka source' }), '.');
  const list = (...items: string[]): HTMLElement => el('ul', {}, ...items.map((t) => el('li', { textContent: t })));
  /** a collapsed detail of the warning: its title, opened on a click */
  const more = (title: string, ...kids: Node[]): HTMLElement => el('details', { class: 'flash-more' }, el('summary', { textContent: title }), ...kids);

  root.replaceChildren(
    ...(supported ? [] : [el('div', { class: 'card warn', textContent: 'Web MIDI with SysEx is needed: use Chrome, Edge or Firefox over https (or localhost).' })]),
    el(
      'div',
      { class: 'card warn' },
      el('h2', { textContent: 'Before you flash' }),
      el('p', {
        textContent:
          'Flashing replaces the FM-1 firmware. You can go back with Return to stock below: the official V15, or Official Open for an FM-1 that came from M-VAVE Official Open. If the FM-1 runs Felucca, Sloop or another build, return to stock first. Keep the USB cable connected and this page open until it says done.',
      }),
      more(
        'If an install is cut off',
        el('p', { textContent: 'The FM-1 has one firmware slot and no rollback. A cut-off install leaves it waiting in its update loader: press the same button again to finish (Install for Matryoshka; Return to official V15 or Restore Official Open, whichever was cut off; this page refuses the wrong one).' }),
      ),
      more(
        'What has been tested on a real FM-1',
        el('p', { class: 'muted', textContent: 'With this page and with tools/fm1_install.py (the same update protocol):' }),
        list(
          'installing Matryoshka over the official V15, and over Matryoshka;',
          'update mode (OCT- + OCT+ at power-on, or GLO > SYSTEM > UPDATE > UPDATE MODE) and an install from there;',
          'returning to the official V15 and back; the official firmware boots, plays and saves;',
          'a write cut off at 30 %: the same install run again finishes it;',
          'safe mode (SAVE held at power-on), the boot guard and FACTORY RESET.',
        ),
        el('p', { class: 'muted', textContent: 'Partly: a power cut as the update loader started, and one halfway through a write of the same build; both booted.' }),
        el('p', { class: 'muted', textContent: 'Not tested: a power cut while the firmware is half old and half new; installing over Felucca, Sloop or M-VAVE Open.' }),
      ),
      more(
        'Coming from Felucca',
        el('p', { textContent: 'Matryoshka stores its patches where Felucca keeps its projects, samples and user presets, and overwrites them on its first start. Save them with Felucca first; this page asks again when it sees Felucca.' }),
      ),
      more(
        'Chromium on Linux',
        el('p', { textContent: 'The FM-1 disconnects and comes back several times during an install. Chromium on Linux can close the whole browser when that happens (a bug in its MIDI backend): close other tabs first, or install with tools/fm1_install.py.' }),
      ),
      el('label', {}, ack, ' I understand and accept the risk'),
    ),
    foreignNote,
    feluccaNote,
    // the progress and the log above the buttons, where an install's result is seen without scrolling (#1872)
    el('div', { class: 'card' }, bar, stage, keepOpen, escHeld, logEl),
    card('Install Matryoshka', bundleInfo, memoryNote, el('label', {}, legacyBox, LEGACY_LABEL), el('p', { class: 'muted', textContent: LEGACY_NOTE }),
      el('label', {}, shortcutsBox, ` Use ${IMAGE_NAME.modern146}`), el('p', { class: 'muted', textContent: MODERN_NOTE }), switchNote,
      el('label', {}, factoryBox, FACTORY_LABEL), factoryWarn, el('div', { class: 'row' }, installBtn, findBtn), licences),
    card(
      'Return to stock',
      el('p', { class: 'muted', textContent: "M-VAVE's official firmware V15 comes with this app; its size and checksum are checked before it is sent." }),
      el('div', { class: 'row' }, stockBtn),
      el('p', { class: 'muted' }, 'FM-1_015.fwsc © M-VAVE, ', el('a', { href: './firmware/LICENSE-Apache-2.0.txt', textContent: 'Apache-2.0' }), ' (', el('a', { href: './firmware/NOTICE-FM-1_015.txt', textContent: 'notice' }), ', ', el('a', { href: 'https://github.com/m-vave/fm1_open', textContent: 'source' }), '). Matryoshka is not affiliated with M-VAVE.'),
      el('details', {}, el('summary', { textContent: 'Use your own copy' }), el('p', { class: 'muted', textContent: 'The unmodified official FM-1.fwsc (V15); anything else is refused.' }), el('div', { class: 'row' }, stockOnly, stockFileBtn)),
      el('h3', { textContent: TARGET_NAME.open }),
      el('p', { class: 'muted', textContent: "For an FM-1 that was set up by M-VAVE's Official Open: it refuses the V15 and takes Official Open back safely." }),
      el('p', { class: 'muted' }, OPEN_WHY, ' Download the Workbench page (FM1-Open-…-Workbench.html) from ', el('a', { href: OPEN_RELEASES, textContent: "M-VAVE's release page" }), ' and choose it here (its .fwsc works too). Before anything is sent, this page checks that it is M-VAVE\'s Official Open and that it fits this FM-1.'),
      el('div', { class: 'row' }, openFile, openBtn),
    ),
    sureRow,
    el(
      'details',
      { class: 'card' },
      el('summary', { textContent: 'Install another package' }),
      el('p', { class: 'muted', textContent: 'Select the .fwsc package, its .json file and the screen font (.bin) from the same build together. Older packages can also be installed with the .fwsc alone.' }),
      el('div', { class: 'row' }, pkgFile, pkgBtn),
    ),
  );
  setButtons();
  return {
    escapeHeld: () => {
      if (!installing) return null;
      escHeld.hidden = false;
      return INSTALL_HOLDS_ESCAPE;
    },
    switchControls: (legacy: boolean) => {
      chooseLayout(legacy ? 'legacy' : 'modern');
      switchNote.textContent = `To switch this FM-1 to ${IMAGE_NAME[selectedLayout()]}, click Install Matryoshka firmware. It takes about 2 minutes; your patches, the palette and the settings stay.`;
      switchNote.hidden = false;
      switchNote.scrollIntoView({ block: 'nearest' });
    },
  };
}
