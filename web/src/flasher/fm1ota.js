// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
//
// The FM-1 USB-MIDI update protocol over WebMIDI (after tools/fm1_install.py).
// Step 1: the running firmware (official
// or Felucca) reads parts of the package and stages the update loader. Step 2:
// the loader reads the whole image and writes it. Both steps are "the device
// asks, we answer": cmd 0x30 read requests on the logical image.

import { headIs, headWhich, isMatryoshkaProduct, matryoshkaVersion, sha256hex } from "./fm1pkg.js";

const HS_QUERY = [0xF0, 0x00, 0x32, 0x45, 0x00, 0x00, 0x00, 0x40, 0x7F, 0xF7];
const UPGRADE = [0xF0, 0x22, 0x24, 0x35, 0x7F, 0xF7];
const MAXDATA = 512;
const FINISH_CHECK = 0xE0000000, FINISH_WRITE = 0xF0000000;
const SUCCESS = [...new TextEncoder().encode("success"), 0];
const SETTLE_MS = 600; // after the finish answer: keep the port and answer repeated finish requests (as M-VAVE's WebUpdate.js)
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const IS_OTA = (id) => /^ota-/i.test(id.model);

// errors carry a code the pages translate: notfound, model, stopped, noloader, lost, noreturn,
// mismatch (detail: the identity the device reports), badreq, phase, bootcode (bootMismatch: the FM-1 refused an
// M-VAVE package, its boot code unknown here), bootcode-is-v15 / bootcode-is-open / bootcode-is-other (read before
// sending, #264: the FM-1's boot code is V15's / Official Open's / another, detail: its SHA-256)
// A Bluetooth MIDI port (1.38, D-1377): it carries notes and clock only, never the SysEx of the editor link, updates or
// FM-1 Live (D-1379), so it is never taken for the FM-1's link. macOS and iPadOS (CoreMIDI, so Chrome's Web MIDI too) name
// a BLE-MIDI device "<advertised name> Bluetooth" ("Matryoshka 9F3F Bluetooth"); other hosts that tag it say Bluetooth or
// BLE as a word. An FM-1 on USB is "Matryoshka" or "Matryoshka <its name>", so a USB FM-1 the user named "BLE" would
// be left out too: the word alone, never inside another word.
export const isBluetoothPort = (name) => /(^|[\s_()-])(bluetooth|ble)($|[\s_()-])/i.test(name || "");
/** what the editor says when the only FM-1 port is a Bluetooth one */
export const bluetoothOnly = (port) =>
  `The FM-1 is connected only over Bluetooth (${port}): the editor, updates and FM-1 Live need it on USB, because Bluetooth carries notes and clock only. Connect it with a USB cable`;

// Which loader may finish an interrupted write of which package. M-VAVE's loader (ota-FM-1_015)
// writes the flash head (boot code) from the package, so it only ever gets M-VAVE's own packages: the official V15 or
// Official Open (FM-1_8xxxxxx, the user's file, #183), the one that was being installed (the page remembers it).
// Felucca-lineage loaders (Felucca FM-1_9XY, ours FM-1_7XY since #79 and FM-1_800 before; three digits) never write the head
// and take the old app size, except ota-FM-1_701 which takes only the expanded one. Unknown loaders get nothing.
export const STOCK_PRODUCT = "FM-1_015";
export const isOpenProduct = (p) => /^FM-1_8\d{6}$/.test(p);
/** M-VAVE's packages: written by M-VAVE's loader, which rewrites the boot code from them */
export const isMvaveProduct = (p) => p === STOCK_PRODUCT || isOpenProduct(p);

// #183: before a package with M-VAVE's loader is staged, the running firmware (ota.c ota_stage, step 2) compares the
// package's flash head (boot code, 0x0000-0x3FFF) with its own, because that loader rewrites the head from the package;
// when they differ it stops answering, erases nothing and shows "update failed -5". No error code reaches the host:
// it sees the entry list (0, 512), the loader's header, head reads below it, then silence. `addrs`: the read requests
// served in the check step, in order.
export function bootMismatch(addrs) {
  return addrs.length >= 4 && addrs[0] === 0 && addrs[1] === 512 && addrs[addrs.length - 1] < addrs[2];
}
export const BOOT_MISMATCH =
  "this FM-1's boot code (flash 0x0000-0x3FFF) is not the one inside this package, so it refused the update before " +
  "erasing anything (its screen says update failed -5); the device is safe";

// #264: Matryoshka 1.3 and later answer cmd 0x12 (ota.c ota_reply_head) with 64 bytes of the boot code
const HEAD_LEN = 0x4000, HEAD_PIECE = 64;
function headRequest(off) {
  const body = [0x00, 0x59, 0x12, 2, 0, 0, off & 0xFF, off >> 8];
  body.push(~(body[6] + body[7]) & 0xFF);
  return [0xF0, ...pack7(body), 0xF7];
}
function parseHeadPiece(pkt) {
  if (pkt[0] !== 0xF0 || pkt[pkt.length - 1] !== 0xF7) return null;
  const d = unpack7(pkt.slice(1, -1));
  if (d.length < 73 || d[0] !== 0 || d[1] !== 0x59 || d[2] !== 0x12 || d[3] !== 66 || d[4] || d[5]) return null;
  let s = 0;
  for (let i = 6; i < 72; i++) s += d[i];
  if ((~s & 0xFF) !== d[72]) return null;
  return { off: d[6] | (d[7] << 8), data: d.slice(8, 72) };
}
/** the FM-1's boot code (flash 0x0000-0x3FFF), or null when its firmware does not answer (before Matryoshka 1.3,
 *  Felucca, Sloop, stock, the update loaders) */
export async function readHead(link, ms = 1000) {
  link.drain();
  const out = new Uint8Array(HEAD_LEN);
  for (let off = 0; off < HEAD_LEN; off += HEAD_PIECE) {
    let got = null;
    for (let t = 0; t < 2 && !got; t++) {
      if (!link.send(headRequest(off))) return null;
      const end = Date.now() + ms;
      while (!got && Date.now() < end) {
        const p = await link.read(end - Date.now());
        if (!p) break;
        const r = parseHeadPiece(p);
        if (r && r.off === off) got = r.data;
      }
    }
    if (!got) return null;
    out.set(got, off);
  }
  return out;
}
/** -> null when the FM-1's boot code is the package's or could not be read, else the error code naming it */
export async function headProblem(head, product) {
  if (!head) return null;
  if (await headIs(head, product === STOCK_PRODUCT ? "v15" : "open")) return null;
  const w = await headWhich(head);
  return { code: w === "v15" ? "bootcode-is-v15" : w === "open" ? "bootcode-is-open" : "bootcode-is-other", sha: await sha256hex(head) };
}
const EXPANDED_LOADER = "ota-FM-1_701";
export function loaderFits(loader, product, expanded = false) {
  if (expanded || loader === EXPANDED_LOADER)
    return expanded && loader === EXPANDED_LOADER && isMatryoshkaProduct(product);
  if (isMvaveProduct(product)) return loader === "ota-" + STOCK_PRODUCT;
  return /^ota-FM-1_[789]\d\d$/.test(loader);
}

function fail(code, msg, detail = "") { const e = new Error(msg); e.code = code; e.detail = detail; return e; }

// 1.40 added the running firmware's size check. A dev identity alone proves nothing: the 33-byte INFO reply
// with patch format 83 came later, so it also establishes that the running build can stage the new loader.
export function checkExpandedSource(identity, info) {
  const v = matryoshkaVersion(identity);
  if (v && v !== "dev" && v.patch !== null && (v.major > 1 || (v.major === 1 && v.minor >= 40))) return;
  if (identity === "FM-1_7000000" && info?.length >= 33 && info[8] >= 83) return;
  throw new Error(`Nothing was installed. This larger package needs Matryoshka 1.40 or later already running on the FM-1 (${identity}). Save your work, install Matryoshka 1.46.0 first with Install another package, then try again.`);
}

function wrongLoader(loader, product, expanded) {
  if (expanded && /^ota-FM-1_[789]\d\d$/.test(loader))
    return new Error(`This older update loader (${loader}) cannot write the larger package. Finish the interrupted install with its original package. If needed, install Matryoshka 1.46.0 next, then try again.`);
  if (loader === EXPANDED_LOADER)
    return new Error("Finish the interrupted install with its original larger Matryoshka package before installing another firmware.");
  return fail("otherloader", `the loader ${loader} must not be given ${product}`, loader);
}

export function pack7(data) {
  const out = []; let acc = 0, nb = 0;
  for (const b of data) {
    acc |= b << nb; nb += 8;
    while (nb >= 7) { out.push(acc & 0x7F); acc >>>= 7; nb -= 7; }
  }
  if (nb) out.push(acc & 0x7F);
  return out;
}

export function unpack7(s) {
  const out = []; let acc = 0, nb = 0;
  for (const b of s) {
    acc |= (b & 0x7F) << nb; nb += 7;
    while (nb >= 8) { out.push(acc & 0xFF); acc >>>= 8; nb -= 8; }
  }
  return out;
}

function response(addr, data, fl = 0) {
  const len = data.length;
  const body = [0x00, 0x59, 0x30, (len + 8) & 0xFF, ((len + 8) >> 8) & 0xFF, 0, fl,
    addr & 0xFF, (addr >>> 8) & 0xFF, (addr >>> 16) & 0xFF, (addr >>> 24) & 0xFF,
    len & 0xFF, (len >> 8) & 0xFF, 0, ...data];
  let s = 0;
  for (let i = 6; i < body.length; i++) s += body[i];
  body.push(~s & 0xFF);
  return [0xF0, ...pack7(body), 0xF7];
}

function parseRequest(pkt) {
  if (pkt[0] !== 0xF0 || pkt[pkt.length - 1] !== 0xF7) return null;
  const u = unpack7(pkt.slice(1, -1));
  if (u.length !== 15 || u[0] !== 0 || u[1] !== 0x59 || u[2] !== 0x30) return null;
  let s = 0;
  for (let i = 6; i < 14; i++) s += u[i];
  if ((~s & 0xFF) !== u[14]) return null;
  return { fl: u[6], addr: (u[7] | (u[8] << 8) | (u[9] << 16) | (u[10] << 24)) >>> 0, len: u[11] | (u[12] << 8) | (u[13] << 16) };
}

function parseIdentity(pkt) {
  const d = unpack7(pkt.slice(1, -1));
  if (d.length !== 34 || d[0] !== 0 || d[1] !== 0x59 || d[2] !== 0x11) return null;
  const txt = String.fromCharCode(...d.slice(6, 33)).replace(/\0+$/, "");
  const m = /^([^_]+)_(\d+)$/.exec(txt);
  return m ? { text: txt, model: m[1], version: parseInt(m[2], 10) } : null;
}

// one MIDI in/out pair with a SysEx queue
class Link {
  constructor(input, output) {
    this.input = input; this.output = output; this.q = []; this.waiter = null;
    // a listener of its own, not onmidimessage: the editor's live link and the MIDI keyboard may use the same port
    this.onmsg = (ev) => {
      if (ev.data[0] !== 0xF0) return;
      this.q.push(Array.from(ev.data));
      if (this.waiter) { const w = this.waiter; this.waiter = null; w(); }
    };
    input.addEventListener("midimessage", this.onmsg);
  }
  get lost() { return this.input.state === "disconnected" || this.output.state === "disconnected"; }
  // false when the port is gone (unplugged): WebMIDI throws on a disconnected output
  send(bytes) {
    try { this.output.send(bytes); return true; } catch (_) { return false; }
  }
  drain() { this.q.length = 0; }
  async read(ms) {
    if (!this.q.length) {
      let tm;
      await Promise.race([new Promise((r) => { this.waiter = r; }), new Promise((r) => { tm = setTimeout(r, ms); })]);
      clearTimeout(tm);
      this.waiter = null;
    }
    return this.q.shift() || null;
  }
  close() { this.input.removeEventListener("midimessage", this.onmsg); }
}

async function handshake(link, tries = 3) {
  link.drain();
  for (let t = 0; t < tries; t++) {
    if (!link.send(HS_QUERY)) return null;
    const end = Date.now() + 1000;
    while (Date.now() < end) {
      const p = await link.read(end - Date.now());
      if (!p) break;
      const id = parseIdentity(p);
      if (id) return id;
    }
  }
  return null;
}

export class Updater {
  // opts.skip(link, id): an async test that passes over a running FM-1 when installing (#702)
  // opts.avoid(port): ports never probed or written to: the other FM-1s while several are connected (D-965)
  // opts.check(): throws (nothing written) when an avoided FM-1 changed, before an update loader is written to (D-965)
  constructor(access, log, opts) {
    this.access = access;
    this.log = log || (() => {});
    this.skip = opts && opts.skip;
    this.avoid = (opts && opts.avoid) || (() => false);
    this.check = opts && opts.check;
    this.skipped = null;
  }

  // the in/out pairs that may be an FM-1: the same port name, the outputs of one name taken in order (two FM-1s show
  // the same name), never an avoided port
  pairs() {
    const outs = [...this.access.outputs.values()].filter((o) => o.state !== "disconnected" && !this.avoid(o));
    const used = new Set(), list = [];
    for (const input of this.access.inputs.values()) {
      if (input.state === "disconnected" || this.avoid(input)) continue;
      if (!/fm-1|felucca|matryoshka|modular|ota|composite|sinco|usb-midi/i.test(input.name || "")) continue;   // never probe other gear
      if (isBluetoothPort(input.name)) continue;   // (no SysEx over Bluetooth, D-1379)
      const output = outs.find((o) => o.name === input.name && !used.has(o));
      if (!output) continue;
      used.add(output);
      list.push([input, output]);
    }
    return list;
  }

  // the first in/out pair that answers the handshake; `skip(link, id)` (async) passes over a device
  // that answered (an FM-1 set to ignore the editor, #702: its identity goes to this.skipped)
  async find(filter, skip) {
    for (const [input, output] of this.pairs()) {
      try { await input.open(); await output.open(); } catch (_) { continue; }
      const link = new Link(input, output);
      const id = await handshake(link, 2);
      if (id && (!filter || filter(id))) {
        if (!skip || !(await skip(link, id))) return { link, id, name: input.name, input, output };
        this.skipped = id.text;
      }
      link.close();
    }
    return null;
  }

  // every pair that answers the handshake, its link open (the caller closes each)
  async findAll() {
    const found = [];
    for (const [input, output] of this.pairs()) {
      try { await input.open(); await output.open(); } catch (_) { continue; }
      const link = new Link(input, output);
      const id = await handshake(link, 2);
      if (id) found.push({ link, id, name: input.name, input, output });
      else link.close();
    }
    return found;
  }

  async waitFor(filter, ms) {
    const end = Date.now() + ms;
    while (Date.now() < end) {
      const dev = await this.find(filter);
      if (dev) return dev;
      await sleep(1000);
    }
    return null;
  }

  // serve read requests until the device asks for the finish address of this phase (M-VAVE's WebUpdate.js is the
  // model: a finish request must be this phase's address and 8 bytes long, anything else is refused, and repeated
  // finish requests are answered for SETTLE_MS); stops early when the port disappears (lost: true) instead of waiting
  // out idleMs
  async serve(link, image, finishAddr, idleMs, onProgress) {
    let served = 0, last = Date.now();
    const addrs = [];
    for (;;) {
      const pkt = await link.read(1000);
      if (!pkt) {
        if (link.lost) return { served, finished: false, lost: true, addrs };
        if (Date.now() - last > idleMs) return { served, finished: false, addrs };
        continue;
      }
      const r = parseRequest(pkt);
      if (!r) continue;
      last = Date.now();
      if (r.len === 0 || r.len > MAXDATA) throw fail("badreq", `bad request length ${r.addr.toString(16)}+${r.len}`);
      if (r.addr === FINISH_CHECK || r.addr === FINISH_WRITE) {
        if (r.addr !== finishAddr || r.len !== SUCCESS.length) throw fail("phase", `finish request ${r.addr.toString(16)}+${r.len} in the ${finishAddr === FINISH_CHECK ? "check" : "write"} step`);
        link.send(response(r.addr, SUCCESS, r.fl));
        await this.settle(link, finishAddr);
        return { served, finished: true, addrs };
      }
      if (r.addr + r.len > image.length) throw fail("badreq", `bad request ${r.addr.toString(16)}+${r.len}`);
      await sleep(10);
      if (!link.send(response(r.addr, Array.from(image.subarray(r.addr, r.addr + r.len)), r.fl))) {
        return { served, finished: false, lost: true, addrs };
      }
      served++;
      addrs.push(r.addr);
      if (onProgress) onProgress(served, r.addr);
    }
  }

  // the answer may still sit in the send queue and the device may ask again: answer the same finish request only
  async settle(link, finishAddr) {
    const end = Date.now() + SETTLE_MS;
    while (Date.now() < end && !link.lost) {
      const pkt = await link.read(Math.min(100, end - Date.now()));
      const r = pkt && parseRequest(pkt);
      if (r && r.addr === finishAddr && r.len === SUCCESS.length) link.send(response(r.addr, SUCCESS, r.fl));
    }
  }

  // full install: running firmware -> loader -> new firmware. `this.skip` (the constructor's option) passes over a running
  // FM-1 the install must leave alone (#702); the FM-1 coming back after the install is never skipped
  async install(image, product, onStep, expanded = false, beforeUpgrade, readDevInfo) {
    const step = onStep || (() => {});
    this.skipped = null;
    const dev = await this.find((id) => !IS_OTA(id), this.skip);
    if (!dev && this.skipped) throw fail("ignored", `${this.skipped} is set to ignore the editor`);
    if (!dev) throw fail("notfound", "FM-1 not found (USB cable, and no other app using it?)");
    const [model] = product.split("_");
    if (dev.id.model !== model) { dev.link.close(); throw fail("model", `the device is ${dev.id.text}, the package is for ${product}`); }
    if (isMvaveProduct(product)) {          // #264: the boot code first; a package of M-VAVE's only goes over its own
      const bad = await headProblem(await readHead(dev.link), product);
      if (bad) { dev.link.close(); throw fail(bad.code, `the FM-1's boot code is not the one in ${product}`, bad.code === "bootcode-is-other" ? `SHA-256 ${bad.sha}` : ""); }
    }
    // Do the bank and source checks on this very link, before UPGRADE. A different device must not inherit them.
    try {
      const proof = expanded && dev.id.text === "FM-1_7000000" ? await readDevInfo?.(dev) : null;
      if (expanded) checkExpandedSource(dev.id.text, proof?.payload);
      if (beforeUpgrade) await beforeUpgrade(dev, proof);
    } catch (e) { dev.link.close(); throw e; }
    step("start", dev.id.text);
    dev.link.send(UPGRADE);
    await sleep(2000);
    const s1 = await this.serve(dev.link, image, FINISH_CHECK, 8000, (n) => step("verify", n));
    dev.link.close();
    if (!s1.finished && !s1.lost && isMvaveProduct(product) && bootMismatch(s1.addrs))
      throw fail("bootcode", BOOT_MISMATCH);
    if (!s1.finished) throw fail(s1.lost ? "lost" : "stopped", `the device ${s1.lost ? "was disconnected" : "stopped"} after ${s1.served} requests: nothing was written`);
    step("loader");
    await sleep(3000);
    const ota = await this.waitFor((id) => id.model === "ota-" + model, 30000);
    if (!ota) throw fail("noloader", "the update loader did not appear. Replug the USB cable and press Install again: the device stays in update mode until it is finished.");
    if (!loaderFits(ota.id.text, product, expanded)) { ota.link.close(); throw wrongLoader(ota.id.text, product, expanded); }
    const s2 = await this.write(ota, image, step);
    if (!s2.finished) throw fail(s2.lost ? "lost" : "stopped", `the loader ${s2.lost ? "was disconnected" : "stopped"} after ${s2.served} requests. Replug and press Install again to resume.`);
    step("reboot");
    await sleep(3000);
    const back = await this.waitFor((id) => !IS_OTA(id), 40000);
    if (!back) throw fail("noreturn", "the device did not come back: power-cycle it");
    back.link.close();
    if (back.id.text !== product) throw fail("mismatch", `installed, but the device reports ${back.id.text}`, back.id.text);
    step("done", back.id.text);
    return back.id.text;
  }

  // step 2 with the loader found by find()/waitFor()
  async write(ota, image, step) {
    if (this.check) {
      try { this.check(); } catch (e) { ota.link.close(); throw e; }
    }
    ota.link.send(UPGRADE);
    await sleep(2000);
    const s2 = await this.serve(ota.link, image, FINISH_WRITE, 180000, (n) => step("write", n));
    ota.link.close();
    return s2;
  }

  // resume: the device is already in update mode (loader) -> true when the write finished.
  // Only a loader that may write this package is fed (loaderFits); any other loader is refused,
  // never written to: M-VAVE's own loader rewrites the flash head with whatever it is given, so `guard(loader)` (the
  // page's memory of which M-VAVE package was being written) may refuse too, by throwing, before anything is sent.
  async resume(image, onStep, product, guard, expanded = false) {
    const model = product.split("_")[0];
    const ota = await this.find(IS_OTA);
    if (!ota) return false;
    if (!loaderFits(ota.id.text, product, expanded)) {
      ota.link.close();
      throw wrongLoader(ota.id.text, product, expanded);
    }
    if (guard) {
      try { guard(ota.id.text); } catch (e) { ota.link.close(); throw e; }
    }
    const step = onStep || (() => {});
    const result = await this.write(ota, image, step);
    if (!result.finished) return false;
    if (product) {
      step("reboot");
      await sleep(3000);
      const back = await this.waitFor((id) => id.model === model, 40000);
      if (!back) throw fail("noreturn", "The FM-1 did not return after resuming the write.");
      back.link.close();
      if (back.id.text !== product) throw fail("mismatch", "The FM-1 reports a different firmware after resuming.", back.id.text);
      step("done", back.id.text);
    }
    return true;
  }
}
