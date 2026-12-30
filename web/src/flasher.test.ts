// SPDX-License-Identifier: GPL-3.0-only
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
// @ts-ignore untyped JS module
import { isMatryoshkaProduct, OPEN_HEAD_SHA256, MVAVE_LOADER_SHA256, OPEN_RELEASES, Package, STOCK_V15_SHA256, V15_HEAD_SHA256, crc16, headIs, headWhich, logicalImage, openPackageProblem, productOf, validateOpenPackage, validateStockPackage, workbenchPackages } from './flasher/fm1pkg.js';
// @ts-ignore untyped JS module
import { Updater, bootMismatch, checkExpandedSource, headProblem, loaderFits, pack7, readHead, unpack7 } from './flasher/fm1ota.js';
import { BOOT_CODE_IS_OPEN, INSTALL_SHARE, MVAVE_WORKBENCH, checkPackageFiles, guardUnload, ignoresEditor, installMeter, surveyFm1s, type InstallMeter } from './flasher';
import { CMD, FACT, FONT, frame, parse } from './protocol';
import { CHOOSE_FIRST, installPlan, LOADER_AMONG_SEVERAL, OTHER_CHANGED } from './fm1-choice';
import { installFactory, type Ask } from './factory-content';
import { installFont } from './font-content';
import { commands, fakeAccess, fakeFactoryRegion, fakeFm1 } from './test-fm1s';

const stock = (): Uint8Array => new Uint8Array(readFileSync(new URL('../public/firmware/FM-1_015.fwsc', import.meta.url)));

describe('bundled stock firmware', () => {
  it('is the unmodified official V15 the Return to stock button sends', async () => {
    const v = await validateStockPackage(stock());
    expect(v.product).toBe('FM-1_015');
    expect(v.sha256).toBe(STOCK_V15_SHA256);
  });

  it('a changed byte is refused', async () => {
    const raw = stock();
    raw[5000] ^= 1;
    await expect(validateStockPackage(raw)).rejects.toThrow();
  });

  it('ships with its notice naming the checksum', () => {
    const notice = readFileSync(new URL('../public/firmware/NOTICE-FM-1_015.txt', import.meta.url), 'utf8');
    expect(notice).toContain(STOCK_V15_SHA256);
    expect(notice).toContain('Apache License, Version 2.0');
  });
});

describe('bundled Matryoshka firmware (#161)', () => {
  it.each([['modern', 'matryoshka'], ['legacy', 'matryoshka-legacy'], ['modern146', 'matryoshka-modern146']])('%s sidecar names its package and matching screen font', async (layout, stem) => {
    const raw = new Uint8Array(readFileSync(new URL(`../public/firmware/${stem}.fwsc`, import.meta.url)));
    const json = JSON.parse(readFileSync(new URL(`../public/firmware/${stem}.json`, import.meta.url), 'utf8'));
    expect(json.layout).toBe(layout);
    expect(productOf(raw)).toBe(json.product);
    expect(isMatryoshkaProduct(json.product)).toBe(true);   // FM-1_7MMmmpp, or FM-1_7XY before 1.8 (#216)
    expect(json.size).toBe(raw.length);
    expect(json.sha256).toBe(createHash('sha256').update(raw).digest('hex'));
    const font = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-font.bin', import.meta.url)));
    expect(font[5]).toBe(6);
    const checked = await checkPackageFiles(raw, json, font);
    expect(checked).toMatchObject({ product: json.product, expanded: true });
    expect(checked.fontImage).toBe(font);
    await expect(checkPackageFiles(raw, { ...json, sha256: '0'.repeat(64) }, font)).rejects.toThrow(/checksum/);
    await expect(checkPackageFiles(raw, json, null)).rejects.toThrow(/screen font/);
    await expect(checkPackageFiles(raw, { ...json, layout: 'modern146', factory: 'matryoshka-factory.bin' }, font)).rejects.toThrow(/factory sounds/);
    raw[raw.length - 1] ^= 1;
    await expect(checkPackageFiles(raw, undefined, font)).rejects.toThrow(/loader/);
  });
});

describe('the expanded app area', () => {
  const font = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-font.bin', import.meta.url)));
  const old = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-font-1.46.1.bin', import.meta.url)));
  const oldId = new DataView(old.buffer).getUint32(12, true);

  it('accepts the ten-sector font on downgrade but never pairs the shorter app with the bundled font', async () => {
    // Build a pre-expansion image. The current packer only wraps expanded images, so write the old UFW directory here.
    const raw = new Uint8Array(execFileSync('python3', ['-B', '-c', `
import struct, sys
sys.path.insert(0, '../tools')
import fm1pkg_make as pkg
pkg.sdk_file = lambda name: bytes(32)
pkg.FLASH_SIZE, pkg.APP_SLOT = 0x93000, 0x8dfbc
flash = pkg.flash_image(bytes(pkg.APP_SLOT), pkg.KEY)
body = bytearray(448)
body[8:24] = b'FELUCCA-LOADER-1'
inner = pkg.entry(pkg.crc16(body), 8192, 0x01C0A800, 0, 0, 0, 'usb_hid_ota.bin') + body
ota = pkg.entry(pkg.crc16(inner), 32, len(inner), 0x41, 0, 0, 'usb_hid_ota.bin') + inner
directory = bytearray()
for typ, name, off, data in [(0, b'flash.bin', 0x400, flash), (100, b'ota.bin', 0x400 + len(flash), ota)]:
    entry = bytearray(0x50)
    struct.pack_into('<H2xH2xII', entry, 0, typ, pkg.crc16(data), off, len(data))
    entry[0x40:0x40+len(name)] = name
    pkg.enc(entry, 0, len(entry))
    directory += entry
hdr = bytearray(0x40)
struct.pack_into('<HIH', hdr, 2, pkg.crc16(directory), off + len(ota), 2)
struct.pack_into('<H', hdr, 0, pkg.crc16(hdr[2:]))
pkg.enc(hdr, 0, len(hdr))
logical = (hdr + directory).ljust(0x400, bytes([255]))
for i, ch in enumerate(b'FM-1_7014601'.ljust(20, bytes(1))):
    sys.stdout.buffer.write(logical[i*47:(i+1)*47] + bytes([ch+i+1 if ch else 0x7d]))
sys.stdout.buffer.write(logical[20*47:] + flash + ota)
`]));
    const side = { product: 'FM-1_7014601', sha256: createHash('sha256').update(raw).digest('hex'), size: raw.length, font: oldId };
    expect(old[5]).toBe(10);
    const checked = await checkPackageFiles(raw, side, old);
    expect(checked.expanded).toBe(false);
    expect(checked.fontImage).toBe(old);
    await expect(checkPackageFiles(raw, undefined, font)).resolves.toMatchObject({ expanded: false, fontImage: null });
    await expect(checkPackageFiles(raw, { ...side, font: new DataView(font.buffer).getUint32(12, true) }, font)).rejects.toThrow(/screen font/);
  });

  it('requires the exact sidecar and six-sector screen font before installing a longer package', async () => {
    const raw = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka.fwsc', import.meta.url)));
    const side = JSON.parse(readFileSync(new URL('../public/firmware/matryoshka.json', import.meta.url), 'utf8'));
    await expect(checkPackageFiles(raw, side, font)).resolves.toMatchObject({ product: side.product, expanded: true });
    await expect(checkPackageFiles(raw, undefined, font)).rejects.toThrow(/\.json/);
    await expect(checkPackageFiles(raw, { ...side, font: side.font ^ 1 }, font)).rejects.toThrow(/screen font/);
    await expect(checkPackageFiles(raw, { ...side, font: oldId }, old)).rejects.toThrow(/screen font/);
    // Even a CRC-correct package must not put a false update record where older loaders scan on downgrade.
    const pkg = new Package(raw);
    const record = pkg.flash.subarray(0x96f00, 0x96f00 + 80);
    record.set([0x41, 0x54], 6);
    new DataView(record.buffer, record.byteOffset).setUint16(0, crc16(record.subarray(2)), true);
    await expect(checkPackageFiles(pkg.serialize(), undefined, font)).rejects.toThrow(/unfinished update/);
  });
});

describe('finishing an interrupted write (resume)', () => {
  it('M-VAVE\'s loader only gets the official V15, Felucca-type loaders everything else', () => {
    expect(loaderFits('ota-FM-1_015', 'FM-1_015')).toBe(true);
    expect(loaderFits('ota-FM-1_015', 'FM-1_700')).toBe(false); // it would write our flash head
    expect(loaderFits('ota-FM-1_015', 'FM-1_910')).toBe(false);
    expect(loaderFits('ota-FM-1_700', 'FM-1_700')).toBe(true);
    expect(loaderFits('ota-FM-1_700', 'FM-1_710')).toBe(true); // our loader reports 700 in release builds too
    expect(loaderFits('ota-FM-1_800', 'FM-1_700')).toBe(true); // a loader of ours from before #79 finishes a new package
    expect(loaderFits('ota-FM-1_900', 'FM-1_700')).toBe(true); // Felucca's loader
    expect(loaderFits('ota-FM-1_800', 'FM-1_015')).toBe(false);
    expect(loaderFits('ota-FM-1_8123456', 'FM-1_800')).toBe(false); // M-VAVE Official Open
    expect(loaderFits('ota-FM1C_0123456789abcdef', 'FM-1_800')).toBe(false);
    expect(loaderFits('ota-FM-1_015', 'FM-1_8000014')).toBe(true); // Official Open carries M-VAVE's loader (#183)
    expect(loaderFits('ota-FM-1_700', 'FM-1_8000014')).toBe(false);
    expect(loaderFits('ota-FM-1_700', 'FM-1_7010800')).toBe(true);   // #216: the seven-digit identity, the same loader
    expect(loaderFits('ota-FM-1_015', 'FM-1_7010800')).toBe(false);
  });

  const parked = (text: string) => {
    // eslint-disable-next-line @typescript-eslint/no-explicit-any
    const up: any = new Updater({ inputs: new Map(), outputs: new Map() });
    let closed = false, written = false;
    up.find = async () => ({ link: { close: () => (closed = true) }, id: { text, model: text.split('_')[0] } });
    up.write = async () => ((written = true), { finished: true });
    up.waitFor = async () => ({ link: { close() {} }, id: { text: 'FM-1_015', model: 'FM-1' } });
    return { up, state: () => ({ closed, written }) };
  };

  it('the expanded loader and image can only resume together', async () => {
    expect(loaderFits('ota-FM-1_701', 'FM-1_7000000', true)).toBe(true);
    for (const loader of ['ota-FM-1_700', 'ota-FM-1_800', 'ota-FM-1_900', 'ota-FM-1_015', 'ota-FM-1_701']) {
      const { up, state } = parked(loader);
      await expect(up.resume(new Uint8Array(8), undefined, 'FM-1_7000000', undefined, loader !== 'ota-FM-1_701')).rejects.toThrow(/loader|interrupted/);
      expect(state()).toEqual({ closed: true, written: false });
    }
  });

  it('refuses older, foreign and unknown dev firmware before UPGRADE, with an intermediate release', async () => {
    for (const identity of ['FM-1_7013999', 'FM-1_711', 'FM-1_900', 'FM-1_015', 'FM-1_8000014', 'FM-1_7000000']) {
      const { up, state } = parked(identity);
      await expect(up.install(new Uint8Array(8), 'FM-1_7000000', undefined, true)).rejects.toThrow(/1\.40.*1\.46\.0/);
      expect(state()).toEqual({ closed: true, written: false });
    }
    const info = new Uint8Array(33);
    info[8] = 83;
    expect(() => checkExpandedSource('FM-1_7000000', info.subarray(0, 32))).toThrow(/1\.40/);
    expect(() => checkExpandedSource('FM-1_7013900', info)).toThrow(/1\.40/);
    info[8] = 82;
    expect(() => checkExpandedSource('FM-1_7000000', info)).toThrow(/1\.40/);
  });

  it('passes 1.40 and a recent dev build on to the bank check before staging the loader', async () => {
    for (const identity of ['FM-1_7014000', 'FM-1_7000000']) {
      const { up, state } = parked(identity);
      const info = new Uint8Array(33);
      info[8] = 83;
      const bank = () => { throw new Error('bank refused'); };
      await expect(up.install(new Uint8Array(8), 'FM-1_7000000', undefined, true, bank, () => ({ payload: info }))).rejects.toThrow('bank refused');
      expect(state()).toEqual({ closed: true, written: false });
    }
  });

  it('refuses to give our package to M-VAVE\'s loader, sending nothing', async () => {
    const { up, state } = parked('ota-FM-1_015');
    await expect(up.resume(new Uint8Array(8), () => {}, 'FM-1_800')).rejects.toMatchObject({ code: 'otherloader', detail: 'ota-FM-1_015' });
    expect(state()).toEqual({ closed: true, written: false });
  });

  it('finishes a cut-off return to stock in M-VAVE\'s loader', async () => {
    const { up, state } = parked('ota-FM-1_015');
    expect(await up.resume(new Uint8Array(8), () => {}, 'FM-1_015')).toBe(true);
    expect(state().written).toBe(true);
  });

  it('refuses to give the V15 to our loader', async () => {
    const { up, state } = parked('ota-FM-1_800');
    await expect(up.resume(new Uint8Array(8), () => {}, 'FM-1_015')).rejects.toMatchObject({ code: 'otherloader' });
    expect(state().written).toBe(false);
  });
});

/** a device read request (cmd 0x30) as the firmware's ota_read sends it */
const request = (addr: number, len: number): number[] => {
  const u = [0x00, 0x59, 0x30, 8, 0, 0, 0, addr & 0xff, (addr >>> 8) & 0xff, (addr >>> 16) & 0xff, (addr >>> 24) & 0xff, len & 0xff, (len >> 8) & 0xff, 0];
  let s = 0;
  for (let i = 6; i < 14; i++) s += u[i];
  return [0xf0, ...pack7([...u, ~s & 0xff]), 0xf7];
};
/** the address a response answers */
const answered = (pkt: number[]): number => {
  const u = unpack7(pkt.slice(1, -1));
  return (u[7] | (u[8] << 8) | (u[9] << 16) | (u[10] << 24)) >>> 0;
};
/** a link that hands out the given packets, then nothing */
const fakeLink = (pkts: number[][]) => {
  const sent: number[][] = [];
  return { sent, lost: false, read: async () => pkts.shift() ?? null, send: (b: number[]) => (sent.push(b), true) };
};

describe('serving read requests', () => {
  const image = new Uint8Array(1024).map((_, i) => i & 0xff);
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  const up: any = new Updater({ inputs: new Map(), outputs: new Map() });

  it('answers data, then this step\'s finish request and its repeats', async () => {
    const link = fakeLink([request(0, 16), request(0xe0000000, 8), request(0xe0000000, 8)]);
    expect(await up.serve(link, image, 0xe0000000, 1000)).toEqual({ served: 1, finished: true, addrs: [0] });
    expect(link.sent.map(answered)).toEqual([0, 0xe0000000, 0xe0000000]);
  });

  it('refuses the other step\'s finish address, sending nothing for it', async () => {
    const link = fakeLink([request(0xf0000000, 8)]);
    await expect(up.serve(link, image, 0xe0000000, 1000)).rejects.toMatchObject({ code: 'phase' });
    expect(link.sent).toEqual([]);
  });

  it('refuses zero-length requests and finish requests of the wrong length', async () => {
    await expect(up.serve(fakeLink([request(0, 0)]), image, 0xe0000000, 1000)).rejects.toMatchObject({ code: 'badreq' });
    await expect(up.serve(fakeLink([request(0xe0000000, 4)]), image, 0xe0000000, 1000)).rejects.toMatchObject({ code: 'phase' });
  });
});

describe('a boot code that is not V15\'s (#183)', () => {
  // what issue #183's FM-1 asked for before it went silent ("update failed -5" on its screen)
  const refused = [0, 512, 679680, 1024];

  it('is told by the reads: the entry list, the loader\'s header, then the head below it', () => {
    expect(bootMismatch(refused)).toBe(true);
    expect(bootMismatch([0, 512, 679680, 1024, 1536])).toBe(true);           // refused at a later head block
    expect(bootMismatch([0, 512, 679680, 679712])).toBe(false);              // head equal: staging the loader
    expect(bootMismatch([0, 512, 679680])).toBe(false);
    expect(bootMismatch([])).toBe(false);
  });

  it('serving the official V15 records those reads in order', async () => {
    const image = logicalImage(stock());
    // eslint-disable-next-line @typescript-eslint/no-explicit-any
    const up: any = new Updater({ inputs: new Map(), outputs: new Map() });
    const r = await up.serve(fakeLink(refused.map((a) => request(a, 512))), image, 0xe0000000, 0);
    expect(r).toMatchObject({ served: 4, finished: false, addrs: refused });
  });

  it('a return to V15 that stops so ends with the bootcode error, other stops stay generic', async () => {
    const run = async (addrs: number[], product: string): Promise<unknown> => {
      // eslint-disable-next-line @typescript-eslint/no-explicit-any
      const up: any = new Updater({ inputs: new Map(), outputs: new Map() });
      // firmware that cannot tell its boot code (before #264): head reads go unanswered
      up.find = async () => ({ link: { send: () => true, close: () => {}, drain: () => {}, read: async () => null }, id: { text: 'FM-1_712', model: 'FM-1' } });
      up.serve = async () => ({ served: addrs.length, finished: false, addrs });
      return up.install(new Uint8Array(0), product).catch((e: { code: string }) => e.code);
    };
    expect(await run(refused, 'FM-1_015')).toBe('bootcode');
    expect(await run([0, 512], 'FM-1_015')).toBe('stopped');
    expect(await run(refused, 'FM-1_712')).toBe('stopped');
    expect(await run([0, 512, 472064, 1024], 'FM-1_8000014')).toBe('bootcode');
  }, 10000);

  it('help text includes the URL constants and the repair-mode SysEx command (#264)', () => {
    expect(BOOT_CODE_IS_OPEN).toContain(OPEN_RELEASES);
    expect(BOOT_CODE_IS_OPEN).toContain(MVAVE_WORKBENCH);
    expect(BOOT_CODE_IS_OPEN).toContain('F0 22 24 35 7D F7');
  });
});

describe('the boot code read from the FM-1 (#264)', () => {
  // as ota.c ota_reply_head: 64 bytes at a time, answered only by firmware that has it
  const device = (head: Uint8Array | null) => {
    const q: number[][] = [];
    return {
      q,
      drain: () => { q.length = 0; },
      read: async () => q.shift() ?? null,
      close: () => {},
      send: (pkt: number[]) => {
        const d = unpack7(pkt.slice(1, -1));
        if (head && d.length === 9 && d[2] === 0x12) {
          const off = d[6] | (d[7] << 8);
          const body = [0, 0x59, 0x12, 66, 0, 0, off & 0xff, off >> 8, ...head.subarray(off, off + 64)];
          body.push(~body.slice(6).reduce((a, b) => a + b, 0) & 0xff);
          q.push([0xf0, ...pack7(body), 0xf7]);
        }
        return true;
      },
    };
  };
  const v15Head = (): Uint8Array => {
    const im = logicalImage(stock());
    const flash = new Uint8Array(0x4000);
    // the V15 package's flash.bin sits where its entry list says; find it by the known head hash instead of parsing
    for (let at = 0; at + 0x4000 <= im.length; at += 0x20) {
      if (createHash('sha256').update(im.subarray(at, at + 0x4000)).digest('hex') === V15_HEAD_SHA256) return im.slice(at, at + 0x4000);
    }
    return flash;
  };

  it('reads the whole boot code, or nothing from firmware that does not tell', async () => {
    const head = new Uint8Array(0x4000).map((_, i) => (i * 7 + 3) & 0xff);
    expect(await readHead(device(head), 5)).toEqual(head);
    expect(await readHead(device(null), 5)).toBeNull();
  });

  it('names a boot code that is not the package\'s', async () => {
    const v15 = v15Head();
    expect(createHash('sha256').update(v15).digest('hex')).toBe(V15_HEAD_SHA256);
    expect(await headProblem(v15, 'FM-1_015')).toBeNull();
    expect(await headProblem(null, 'FM-1_015')).toBeNull();
    expect(await headProblem(v15, 'FM-1_8000014')).toMatchObject({ code: 'bootcode-is-v15' });
    expect(await headProblem(new Uint8Array(0x4000), 'FM-1_015')).toMatchObject({ code: 'bootcode-is-other' });
  });

  // the chip-key block written again in other bytes for `key`, its CRC and its entry's CRCs made to hold (#264)
  const rekey = (head: Uint8Array, key: number, badCrc = false): Uint8Array => {
    const h = head.slice();
    const jl = (b: Uint8Array): void => {
      let k = 0xffff;
      for (let i = 0; i < b.length; i++) (b[i] ^= k & 0xff), (k = ((k << 1) ^ (k & 0x8000 ? 0x1021 : 0)) & 0xffff);
    };
    let off = 32, e = new Uint8Array(32);
    for (; off < 0x400; off += 32) {
      e = h.slice(off, off + 32);
      jl(e);
      if (String.fromCharCode(...e.subarray(16, 30)) === 'isd_config.ini') break;
    }
    const dv = new DataView(e.buffer);
    const blk = dv.getUint32(4, true), size = dv.getUint32(8, true);
    h.fill(0x20, blk, blk + 16);
    for (let i = 0; i < 16; i++) h[blk + 16 + i] = h[blk + 15 - i] ^ ((key >> i) & 1 ? 0x01 : 0xf0);
    new DataView(h.buffer).setUint16(blk + 32, crc16(h.subarray(blk, blk + 32)) ^ (badCrc ? 1 : 0), true);
    dv.setUint16(2, crc16(h.subarray(blk, blk + size)), true);
    dv.setUint16(0, crc16(e.subarray(2, 32)), true);
    jl(e);
    h.set(e, off);
    return h;
  };

  it('a chip-key block written again with the same key is still the same boot code (#264)', async () => {
    const v15 = v15Head(), rk = rekey(v15, 0x980f);
    expect(rk).not.toEqual(v15);
    expect(await headIs(v15, 'v15')).toBe('exact');
    expect(await headIs(rk, 'v15')).toBe('rekeyed');
    expect(await headIs(rekey(v15, 0x990f), 'v15')).toBeNull();
    expect(await headIs(rekey(v15, 0x980f, true), 'v15')).toBeNull();
    const other = rk.slice();
    other[0x1234] ^= 0x5a;
    expect(await headWhich(other)).toBeNull();
    expect(await headProblem(rk, 'FM-1_015')).toBeNull();
    expect(await headProblem(rk, 'FM-1_8000014')).toMatchObject({ code: 'bootcode-is-v15' });
  });

  // FM1_HEAD_FILES=a:b: boot codes (or flash backups) that must count as Official Open's (issue #264's are not ours to ship)
  it.skipIf(!process.env.FM1_HEAD_FILES)("issue #264's boot codes are Official Open's", async () => {
    for (const p of (process.env.FM1_HEAD_FILES ?? '').split(':')) {
      expect(await headWhich(new Uint8Array(readFileSync(p)).slice(0, 0x4000))).toBe('open');
    }
  });

  it('refuses before sending anything', async () => {
    // eslint-disable-next-line @typescript-eslint/no-explicit-any
    const up: any = new Updater({ inputs: new Map(), outputs: new Map() });
    const link = device(new Uint8Array(0x4000));
    const sent: number[][] = [];
    const send = link.send;
    link.send = (p: number[]) => (sent.push(p), send(p));
    up.find = async () => ({ link, id: { text: 'FM-1_712', model: 'FM-1' } });
    up.serve = async () => { throw new Error('served'); };
    await expect(up.install(new Uint8Array(0), 'FM-1_015')).rejects.toMatchObject({ code: 'bootcode-is-other', detail: expect.stringMatching(/^SHA-256 [0-9a-f]{64}$/) });
    expect(sent.some((p) => p.length === 6 && p[1] === 0x22)).toBe(false); // never the upgrade command
  });
});

describe("Restore Official Open: the user's own M-VAVE file (#183)", () => {
  const good = { product: 'FM-1_8000014', flashSize: 0x73000, headSha: OPEN_HEAD_SHA256, loaderSha: MVAVE_LOADER_SHA256 };

  it("takes Official Open's identity, M-VAVE's loader, a fitting image and Open's boot code, nothing else", () => {
    expect(openPackageProblem(good)).toBeNull();
    expect(openPackageProblem({ ...good, product: 'FM-1_8000012', flashSize: 0x6f000 })).toBeNull(); // V12
    expect(openPackageProblem({ ...good, product: 'FM-1_015' })).toMatch(/identity/);
    expect(openPackageProblem({ ...good, product: 'FM-1_800' })).toMatch(/identity/); // ours, before #79
    expect(openPackageProblem({ ...good, loaderSha: '0'.repeat(64) })).toMatch(/loader/);
    expect(openPackageProblem({ ...good, flashSize: 0x94000 })).toMatch(/does not fit/);
    expect(openPackageProblem({ ...good, flashSize: 0x73001 })).toMatch(/does not fit/);
    expect(openPackageProblem({ ...good, headSha: V15_HEAD_SHA256 })).toMatch(/V15's/); // never crossed over
    expect(openPackageProblem({ ...good, headSha: '0'.repeat(64) })).toMatch(/boot code/);
  });

  it("refuses the V15, Matryoshka's package and a page without firmware", async () => {
    await expect(validateOpenPackage(stock())).rejects.toThrow(/FM-1_015/);
    const ours = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka.fwsc', import.meta.url)));
    await expect(validateOpenPackage(ours)).rejects.toThrow(/not M-VAVE Official Open/);
    await expect(validateOpenPackage(new TextEncoder().encode('<!doctype html><p>no firmware here'))).rejects.toThrow(/not an FM-1 package/);
  });

  it('takes a package whose first byte is "<" for a package, not a page', () => {
    const pkg = new Uint8Array([0x3c, 0xe1, 0xd7, 0x42, 0xa7, 0x6e, 0x75, 0xf8, ...new Array(56).fill(0)]);   // CI run 41178937616
    expect(workbenchPackages(pkg)).toEqual([pkg]);
    expect(workbenchPackages(new TextEncoder().encode('\n <!doctype html><p>no firmware here'))).toEqual([]);
  });

  // M-VAVE's files are not in the repository (licence): FM1_OPEN_FILE names a local copy, a .fwsc or the Workbench page
  it.skipIf(!process.env.FM1_OPEN_FILE)("takes M-VAVE's own Official Open", async () => {
    const v = await validateOpenPackage(new Uint8Array(readFileSync(process.env.FM1_OPEN_FILE!)));
    expect(v.product).toMatch(/^FM-1_8\d{6}$/);
  });
});

describe('the flasher\'s MIDI listener', () => {
  it('leaves the port\'s onmidimessage (the editor\'s link) alone', async () => {
    const id = [0x00, 0x59, 0x11, 0, 0, 0, ...Array.from('FM-1_800', (c) => c.charCodeAt(0))];
    const identity = [0xf0, ...pack7([...id, ...new Array(34 - id.length).fill(0)]), 0xf7];
    const listeners = new Set<(ev: { data: Uint8Array }) => void>();
    const editor = (): void => {};
    const input = {
      name: 'Matryoshka', state: 'connected', onmidimessage: editor, open: async () => {},
      addEventListener: (_: string, f: (ev: { data: Uint8Array }) => void) => listeners.add(f),
      removeEventListener: (_: string, f: (ev: { data: Uint8Array }) => void) => listeners.delete(f),
    };
    const output = { name: 'Matryoshka', state: 'connected', open: async () => {}, send: () => setTimeout(() => listeners.forEach((f) => f({ data: new Uint8Array(identity) })), 1) };
    const up = new Updater({ inputs: new Map([['i', input]]), outputs: new Map([['o', output]]) });
    const dev = (await up.find())!;
    expect(dev.id.text).toBe('FM-1_800');
    dev.link.close();
    expect(listeners.size).toBe(0);
    expect(input.onmidimessage).toBe(editor);
  });
});

describe('the unload guard during an install (#147)', () => {
  const leave = (t: EventTarget): boolean => {
    const ev = new Event('beforeunload', { cancelable: true });
    t.dispatchEvent(ev);
    return ev.defaultPrevented;
  };

  it('asks before leaving while armed, not before or after', () => {
    const t = new EventTarget();
    const g = guardUnload(t);
    expect(leave(t)).toBe(false);
    g.arm();
    expect(leave(t)).toBe(true);
    g.disarm();
    expect(leave(t)).toBe(false);
  });
});

describe('an FM-1 set to ignore the editor (#702)', () => {
  /** a running FM-1's link: INFO (EDITOR at IGNORE or ALLOW) to HELLO, after a frame of something else */
  const fm1Link = (ignore: boolean | null) => {
    const q: number[][] = [];
    const sent: number[][] = [];
    return {
      sent,
      send: (b: number[] | Uint8Array) => {
        sent.push(Array.from(b));
        if (ignore !== null && parse(b)?.cmd === CMD.hello)
          q.push(Array.from(frame(CMD.tempoNow, [0, 120, 0])), Array.from(frame(CMD.info, [1, 64, 255, 1 | (ignore ? 8 : 0), 8, 246, 255, 31, 48, 1, 11, 0, 15])));
        return true;
      },
      read: async () => q.shift() ?? null,
    };
  };
  it('the Install panel asks a running Matryoshka HELLO and passes over one at IGNORE', async () => {
    expect(await ignoresEditor(fm1Link(true), { text: 'FM-1_7011100' })).toBe(true);
    expect(await ignoresEditor(fm1Link(false), { text: 'FM-1_7011100' })).toBe(false);
    expect(await ignoresEditor(fm1Link(null), { text: 'FM-1_7011100' })).toBe(false);   // (no answer: ALLOW)
    const stock = fm1Link(true);
    expect(await ignoresEditor(stock, { text: 'FM-1_015' })).toBe(false);   // (other firmware is never asked)
    expect(stock.sent).toEqual([]);
  });
  it('an install with only an ignored FM-1 on USB sends nothing and says how to undo it', async () => {
    // eslint-disable-next-line @typescript-eslint/no-explicit-any
    const up: any = new Updater({ inputs: new Map(), outputs: new Map() }, () => {}, { skip: async () => true });
    let skipArg: unknown = null;
    up.find = async (_f: unknown, skip: unknown) => ((skipArg = skip), (up.skipped = 'FM-1_7011100'), null);
    await expect(up.install(new Uint8Array(8), 'FM-1_7011100')).rejects.toMatchObject({ code: 'ignored' });
    expect(skipArg).toBe(up.skip);
  });
});

describe('several FM-1s: an install goes to the chosen one only (D-965)', () => {
  const HOME = '0123456789ABCDEF0123456789AB0001', RIG = '0123456789ABCDEF0123456789AB7E57';
  const twoFm1s = () => {
    const rig = fakeFm1('r', { serial: RIG, rig: true }), home = fakeFm1('h', { name: 'HOME', serial: HOME });
    return { rig, home, access: fakeAccess(rig, home) };
  };
  it('tells two FM-1s of one port name apart by serial, each on its own ports', async () => {
    const { access } = twoFm1s();
    const found = await surveyFm1s(new Updater(access));
    expect(found.map((d) => [d.inputId, d.outputId, d.serial, d.loader, d.ignored])).toEqual([['r', 'R', RIG, false, false], ['h', 'H', HOME, false, false]]);
    expect(found.map((d) => d.label)).toEqual(['Test rig (FM-1_7011100)', 'FM-1 HOME (FM-1_7011100)']);
  });
  it('with no choice nothing is sent; with one the installer never asks or writes to the other', async () => {
    const { rig, home, access } = twoFm1s();
    const found = await surveyFm1s(new Updater(access));
    expect(installPlan(found, null)).toEqual({ refuse: CHOOSE_FIRST(2) });
    const plan = installPlan(found, { serial: HOME, inputId: null, label: 'FM-1 HOME', linked: false });
    if ('refuse' in plan) throw new Error(plan.refuse);
    expect(plan.avoid).toEqual(['r', 'R']);
    const rigSent = rig.o.sent.length;
    const up = new Updater(access, () => {}, { avoid: (p: { id: string }) => plan.avoid.includes(p.id) });
    const dev = (await up.find((id: { model: string }) => !/^ota-/i.test(id.model)))!;
    expect(dev.input).toBe(home.i);
    expect(dev.output).toBe(home.o);
    dev.link.close();
    expect(rig.o.sent.length).toBe(rigSent);
    expect(commands(home.o).at(-1)).toBe(-1);   // (the handshake went to HOME)
  });
  it('the FM-1 the editor is linked to, by its port, when its firmware tells no serial', async () => {
    const one = fakeFm1('a', { features: 0 }), two = fakeFm1('b', { features: 0 });
    const found = await surveyFm1s(new Updater(fakeAccess(one, two)));
    expect(found.map((d) => d.serial)).toEqual([null, null]);
    expect(installPlan(found, { serial: null, inputId: 'b', label: 'FM-1 #2', linked: true })).toMatchObject({ target: found[1], avoid: ['a', 'A'] });
  });
  it('an FM-1 waiting in update mode beside another is refused, before anything is written', async () => {
    const loader = fakeFm1('l', { port: 'Felucca Update', identity: 'ota-FM-1_700' }), home = fakeFm1('h', { serial: HOME });
    const found = await surveyFm1s(new Updater(fakeAccess(loader, home)));
    expect(found.map((d) => d.loader)).toEqual([true, false]);
    expect(installPlan(found, { serial: HOME, inputId: 'h', label: 'FM-1 HOME', linked: true })).toEqual({ refuse: LOADER_AMONG_SEVERAL });
    expect(commands(loader.o)).toEqual([-1]);   // (the handshake only)
  });
  it('an update loader is not written to when another FM-1 left during the install', async () => {
    const sent: number[][] = [];
    const up = new Updater({ inputs: new Map(), outputs: new Map() }, () => {}, { check: () => { throw new Error(OTHER_CHANGED); } });
    const ota = { link: { send: (b: number[]) => (sent.push(b), true), close: () => {} }, id: { text: 'ota-FM-1_700' } };
    await expect(up.write(ota, new Uint8Array(8), () => {})).rejects.toThrow(OTHER_CHANGED);
    expect(sent).toEqual([]);
  });
});

describe("the Install panel's one bar: firmware, screen font, factory sounds", () => {
  const factoryImage = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-factory.bin', import.meta.url)));
  const fontImage = new Uint8Array(readFileSync(new URL('../public/firmware/matryoshka-font.bin', import.meta.url)));
  /** an install's bar as the panel's step() drives it: the write's request counts, the restart, the FM-1 back */
  const firmware = (meter: InstallMeter): void => {
    for (let n = 1; n <= 2400; n += 7) meter.write(n);
    meter.restart();
    meter.back();
  };
  const monotonic = (values: number[]): boolean => values.every((v, k) => !k || v >= values[k - 1]);
  /** an FM-1's font area that takes every page and answers the commit with `commit` (each sector's SUM differs) */
  const fakeFontArea = (commit = 0): { ask: Ask; sent: number[] } => {
    const sent: number[] = [];
    const ask: Ask = async (f, match) => {
      const [op, s] = parse(f)!.payload;
      sent.push(op);
      const r = op === FONT.sum ? { cmd: FONT.sumReply, payload: [s, 0, 0, 0] } : { cmd: 0x40, payload: [FONT.cmd, op, op === FONT.commit ? commit : 0, 0] };
      if (!match(r)) throw new Error('the answer does not match');
      return r;
    };
    return { ask, sent };
  };

  it('ticked: three steps; 100 % only after FACT_COMMIT is acknowledged, never going back, each step named', async () => {
    const font = fakeFontArea(), region = fakeFactoryRegion();
    const seen: { value: number; step: string; committed: boolean }[] = [];
    const meter = installMeter((value, step) => seen.push({ value, step, committed: region.sent.includes(FACT.commit) }), 3);
    firmware(meter);
    expect(Math.max(...seen.map((s) => s.value))).toBe(INSTALL_SHARE.factory.back);
    await installFont(font.ask, fontImage, meter.font);
    expect(font.sent.at(-1)).toBe(FONT.commit);
    expect(seen.at(-1)?.value).toBe(INSTALL_SHARE.factory.font);
    await installFactory(region.ask, factoryImage, meter.factory);
    expect(region.sent.at(-1)).toBe(FACT.commit);
    expect(seen.every((s) => s.value < 100)).toBe(true);   // (the last page's progress comes before the commit)
    meter.done();
    expect(seen.at(-1)).toEqual({ value: 100, step: 'Done', committed: true });
    expect(monotonic(seen.map((s) => s.value))).toBe(true);
    expect(seen[0].step).toMatch(/^Step 1 of 3: installing the firmware/);
    expect(seen.find((s) => s.value > INSTALL_SHARE.factory.write)?.step).toBe('Step 2 of 3: installing the screen font');
    expect(seen.find((s) => s.value > INSTALL_SHARE.factory.font)?.step).toBe('Step 3 of 3: installing the factory instruments and presets');
  });
  it('ticked: a refused factory commit leaves the bar short of complete', async () => {
    const region = fakeFactoryRegion(2);
    const values: number[] = [];
    const meter = installMeter((value) => values.push(value), 3);
    firmware(meter);
    await installFont(fakeFontArea().ask, fontImage, meter.font);
    await expect(installFactory(region.ask, factoryImage, meter.factory)).rejects.toThrow();
    expect(Math.max(...values)).toBeLessThan(100);
  });
  it('ticked, the font already there: the factory sounds go on from where the font would end', async () => {
    const values: number[] = [];
    const meter = installMeter((value) => values.push(value), 3);
    firmware(meter);
    await installFactory(fakeFactoryRegion().ask, factoryImage, meter.factory);
    expect(values.find((v) => v > INSTALL_SHARE.factory.back)).toBe(INSTALL_SHARE.factory.font);
    meter.done();
    expect(values.at(-1)).toBe(100);
    expect(monotonic(values)).toBe(true);
  });
  it('unticked: two steps, the font fills the rest; 100 % only after FONT COMMIT is acknowledged', async () => {
    const font = fakeFontArea();
    const seen: { value: number; step: string }[] = [];
    const meter = installMeter((value, step) => seen.push({ value, step }), 2);
    firmware(meter);
    expect(Math.max(...seen.map((s) => s.value))).toBe(INSTALL_SHARE.firmware.back);
    await installFont(font.ask, fontImage, meter.font);
    expect(font.sent.at(-1)).toBe(FONT.commit);
    expect(seen.every((s) => s.value < 100)).toBe(true);
    meter.factory(1, 1);   // (no factory step: ignored)
    expect(seen.at(-1)?.value).toBe(99);
    meter.done();
    expect(seen.at(-1)).toEqual({ value: 100, step: 'Done' });
    expect(monotonic(seen.map((s) => s.value))).toBe(true);
    expect(seen[0].step).toMatch(/^Step 1 of 2: installing the firmware/);
    expect(seen.find((s) => s.value > INSTALL_SHARE.firmware.write)?.step).toBe('Step 2 of 2: installing the screen font');
  });
  it('unticked: a refused font commit leaves the bar short of complete', async () => {
    const values: number[] = [];
    const meter = installMeter((value) => values.push(value), 2);
    firmware(meter);
    await expect(installFont(fakeFontArea(3).ask, fontImage, meter.font)).rejects.toThrow(/FONT COMMIT/);
    expect(Math.max(...values)).toBeLessThan(100);
  });
  it('another firmware: the write alone fills the bar, 100 % once the write is done', () => {
    const values: number[] = [];
    const meter = installMeter((value) => values.push(value), 1);
    for (let n = 1; n <= 2400; n += 7) meter.write(n);
    expect(values.at(-1)).toBe(99);
    meter.restart();
    expect(values.at(-1)).toBe(100);
    expect(monotonic(values)).toBe(true);
  });
});
