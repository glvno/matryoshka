// SPDX-License-Identifier: GPL-3.0-only
// Copies the firmware packages into the app (public/firmware/), so the Install panel can install them with one click: one
// image per controls layout (D-1962). Run from web/:
//   npm run firmware                      all three packages from build/ (tools/build.py)
//   npm run firmware -- --release DIR     all three versioned packages from an extracted release artifact
//   npm run firmware -- --verify          validate the bundled images without changing them
//   npm run firmware -- path/to/x.fwsc    that package, as the image its sidecar's layout names
//   npm run firmware -- --ci [run-id]     the matryoshka-firmware artifact of that firmware CI run, else of the newest
//                                         successful one on main (needs `gh`)
// Each image's JSON gets the product read from the package itself, and the version and layout from the
// package's sidecar (x.fwsc -> x.json, written by build.py) if there is one, else the version from firmware/src/modular.c
// with a warning and the layout from the file's name. The screen font the sidecar names (#602, "font") is copied too:
// x-font.bin or matryoshka-font.bin beside the package (build.py writes one for all) to public/firmware/matryoshka-font.bin,
// its id into the json as a number; a named font that is missing or another one stops it, as the Install panel would
// refuse that package.
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { basename, dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { isMatryoshkaProduct, productOf } from '../src/flasher/fm1pkg.js';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const REPO = 'glvno/matryoshka';

const fail = (msg) => {
  console.error(msg);
  process.exit(1);
};

/** the packages of a firmware CI run (the newest successful one on main without an id), downloaded to build/ci-firmware */
function fromCi(runId) {
  let id = runId;
  if (!id) {
    const r = spawnSync('gh', ['run', 'list', '-R', REPO, '--workflow', 'firmware', '--branch', 'main', '--status', 'success',
      '-L', '1', '--json', 'databaseId', '--jq', '.[0].databaseId'], { encoding: 'utf8' });
    if (r.error || r.status !== 0 || !r.stdout.trim()) fail(`no successful firmware run on ${REPO}'s main found (is gh installed and logged in?)`);
    id = r.stdout.trim();
  }
  const dir = join(ROOT, 'build/ci-firmware');
  rmSync(dir, { recursive: true, force: true }); // gh run download refuses to overwrite
  mkdirSync(dir, { recursive: true });
  const d = spawnSync('gh', ['run', 'download', id, '-R', REPO, '-n', 'matryoshka-firmware', '-D', dir], { stdio: 'inherit' });
  if (d.error || d.status !== 0 || !existsSync(join(dir, 'matryoshka.fwsc'))) fail(`firmware CI run ${id}: its matryoshka-firmware artifact could not be downloaded`);
  console.log(`packages: CI run ${id} of ${REPO}`);
  return packages(dir);
}

/** The images' stems (tools/build.py LAYOUTS). */
const IMAGES = new Map([['modern', 'matryoshka'], ['modern146', 'matryoshka-modern146'], ['legacy', 'matryoshka-legacy']]);
function packages(dir, suffix = '') {
  return Array.from(IMAGES, ([layout, stem]) => ({ src: join(dir, `${stem}${suffix}.fwsc`), expected: layout }));
}

function sourcesFor([arg, value]) {
  if (!arg) return packages(join(ROOT, 'build'));
  if (arg === '--ci') return fromCi(value);
  if (arg === '--verify') return packages(join(ROOT, 'web/public/firmware'));
  if (arg === '--release') {
    if (!value || !existsSync(value)) fail('--release needs the extracted release directory');
    const files = readdirSync(value).filter((f) => /^matryoshka-\d+\.\d+\.\d+(?:-[a-z0-9]+)?\.fwsc$/i.test(f));
    if (files.length !== 1) fail(`${value}: expected one versioned MODERN package`);
    return packages(resolve(value), files[0].slice('matryoshka'.length, -'.fwsc'.length));
  }
  return [{ src: resolve(arg) }];
}
const sources = sourcesFor(process.argv.slice(2));
const missing = sources.map(({ src }) => src).filter((f) => !existsSync(f));
if (missing.length) fail(`${missing.join(', ')} missing: build them with tools/build.py (the JieLi toolchain, tools/get_toolchain.sh), pass a .fwsc, or use --ci to take the newest CI build`);

const dir = new URL('../public/firmware/', import.meta.url);
let fontBytes;
const images = sources.map(({ src, expected }) => {
  const bytes = readFileSync(src);
  let product;
  try {
    product = productOf(bytes);
  } catch (e) {
    fail(`${src}: ${e.message}`);
  }
  if (!isMatryoshkaProduct(product)) fail(`${src}: identity ${product} is not a Matryoshka package (FM-1_7MMmmpp, or FM-1_7XY before 1.8)`);

  const sidecar = src.replace(/\.fwsc$/i, '') + '.json';
  const sha256 = createHash('sha256').update(bytes).digest('hex');
  let version, fontHex, layout, patchBytes;
  if (sidecar !== src && existsSync(sidecar)) {
    const side = JSON.parse(readFileSync(sidecar, 'utf8'));
    ({ version, font: fontHex, layout } = side);
    if (expected && (side.sha256 !== sha256 || side.product !== product || layout !== expected))
      fail(`${sidecar}: package hash, product or layout does not match the ${expected} image`);
    // A dev build has the same product id as earlier builds. Never carry a different build's patch limit across.
    if (side.sha256 === sha256) patchBytes = side.patchBytes;
  }
  if (expected && (!layout || !version || fontHex === undefined)) fail(`${sidecar}: a complete build sidecar is required`);
  layout ??= /^matryoshka-(legacy|modern146)\b/.exec(basename(src))?.[1] ?? 'modern';
  const stem = IMAGES.get(layout);
  if (!stem) fail(`${sidecar}: unknown layout ${layout}`);
  let font;
  if (fontHex !== undefined) {
    font = typeof fontHex === 'number' ? fontHex : Number.parseInt(fontHex, 16);
    const shared = basename(src).replace(/^matryoshka-(legacy|modern146)\b/, 'matryoshka').replace(/\.fwsc$/i, '-font.bin');
    const fontSrc = expected ? join(dirname(src), shared)
      : [src.replace(/\.fwsc$/i, '') + '-font.bin', join(dirname(src), shared), join(dirname(src), 'matryoshka-font.bin')].find((f) => existsSync(f));
    if (!fontSrc || !existsSync(fontSrc)) fail(`${sidecar} names screen font ${fontHex}, but neither its -font.bin nor matryoshka-font.bin is beside it: the package needs it (tools/build.py writes it beside the packages)`);
    const img = fontBytes ?? readFileSync(fontSrc);
    const id = img.length >= 64 && img.toString('latin1', 0, 4) === 'MFN1' ? img.readUInt32LE(12) : null;
    if (id !== font) fail(`${fontSrc} is ${id === null ? 'not a screen font' : `screen font ${id.toString(16).padStart(8, '0')}`}, but ${sidecar} names ${fontHex}`);
    fontBytes = img;
  }
  if (typeof version !== 'string') {
    version = /#define FELUCCA_VERSION "([^"]+)"/.exec(readFileSync(join(ROOT, 'firmware/src/modular.c'), 'utf8'))?.[1] ?? '?';
    console.warn(`warning: no version sidecar (${sidecar}); the version is this checkout's firmware/src/modular.c (${version}), which may not be the package's`);
  }
  return { src, stem, meta: { version, product, layout, size: bytes.length, sha256, patchBytes, font } };
});
const first = images[0];
if (new Set(images.map(({ meta }) => meta.sha256)).size !== images.length)
  fail('Each controls layout needs its own separately compiled firmware image');
for (const { meta } of images) {
  if (meta.product !== first.meta.product || meta.version !== first.meta.version || meta.font !== first.meta.font)
    fail('The firmware images must have the same product, version and screen font');
}
if (process.argv[2] === '--verify') {
  for (const { stem } of images) {
    const factory = stem.replace('matryoshka', 'matryoshka-factory') + '.bin';
    if (!existsSync(new URL(factory, dir))) fail(`Missing factory image ${factory}`);
  }
  console.log(`Verified ${images.length} firmware images for ${first.meta.version}`);
  process.exit(0);
}
mkdirSync(dir, { recursive: true });
if (fontBytes) writeFileSync(new URL('matryoshka-font.bin', dir), fontBytes);
for (const { src, stem, meta } of images) {
  copyFileSync(src, new URL(`${stem}.fwsc`, dir));
  writeFileSync(new URL(`${stem}.json`, dir), JSON.stringify(meta));
  console.log(`public/firmware/${stem}.fwsc: ${meta.version}, ${meta.product}, ${meta.layout.toUpperCase()}, ${meta.size} bytes`);
}
// the packages carry three Apache-2.0 SDK files and GPL-3.0 firmware: ship both licence texts with them
copyFileSync(join(ROOT, 'LICENSE'), new URL('LICENSE-GPL-3.0.txt', dir));
copyFileSync(join(ROOT, 'LICENSES/Apache-2.0.txt'), new URL('LICENSE-Apache-2.0.txt', dir));
