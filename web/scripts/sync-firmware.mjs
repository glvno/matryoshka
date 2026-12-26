// SPDX-License-Identifier: GPL-3.0-only
// Copies the firmware packages into the app (public/firmware/), so the Install panel can install them with one click: one
// image per controls layout (D-1962), MODERN as matryoshka.fwsc and LEGACY as matryoshka-legacy.fwsc. Run from web/:
//   npm run firmware                      build/matryoshka.fwsc and build/matryoshka-legacy.fwsc (tools/build.py; CI
//                                         builds them, .github/workflows/firmware.yml)
//   npm run firmware -- path/to/x.fwsc    that package, as the image its sidecar's layout names
//   npm run firmware -- --ci [run-id]     the matryoshka-firmware artifact of that firmware CI run, else of the newest
//                                         successful one on main (needs `gh`)
// Each matryoshka[-legacy].json gets the product read from the package itself, and the version and layout from the
// package's sidecar (x.fwsc -> x.json, written by build.py) if there is one, else the version from firmware/src/modular.c
// with a warning and the layout from the file's name. The screen font the sidecar names (#602, "font") is copied too:
// x-font.bin or matryoshka-font.bin beside the package (build.py writes one for both) to public/firmware/matryoshka-font.bin,
// its id into the json as a number; a named font that is missing or another one stops it, as the Install panel would
// refuse that package.
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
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
  return IMAGES.map((stem) => join(dir, `${stem}.fwsc`)).filter((f) => existsSync(f));
}

/** the images' stems (tools/build.py LAYOUTS): MODERN, LEGACY */
const IMAGES = ['matryoshka', 'matryoshka-legacy'];
const args = process.argv.slice(2);
const ci = args.indexOf('--ci');
const sources = ci >= 0
  ? fromCi(args[ci + 1] && !args[ci + 1].startsWith('--') ? args[ci + 1] : undefined)
  : args[0]
    ? [resolve(process.cwd(), args[0])]
    : IMAGES.map((stem) => join(ROOT, `build/${stem}.fwsc`));
const missing = sources.filter((f) => !existsSync(f));
if (missing.length) fail(`${missing.join(', ')} missing: build them with tools/build.py (the JieLi toolchain, tools/get_toolchain.sh), pass a .fwsc, or use --ci to take the newest CI build`);

const dir = new URL('../public/firmware/', import.meta.url);
mkdirSync(dir, { recursive: true });
for (const src of sources) {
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
    // A dev build has the same product id as earlier builds. Never carry a different build's patch limit across.
    if (side.sha256 === sha256) patchBytes = side.patchBytes;
  }
  layout ??= basename(src).startsWith('matryoshka-legacy') ? 'legacy' : 'modern';
  if (layout !== 'legacy' && layout !== 'modern') fail(`${sidecar}: layout ${layout} is neither legacy nor modern`);
  let font, fontBytes;
  if (fontHex !== undefined) {
    font = typeof fontHex === 'number' ? fontHex : Number.parseInt(fontHex, 16);
    const fontSrc = [src.replace(/\.fwsc$/i, '') + '-font.bin', join(dirname(src), 'matryoshka-font.bin')].find((f) => existsSync(f));
    if (!fontSrc) fail(`${sidecar} names screen font ${fontHex}, but neither its -font.bin nor matryoshka-font.bin is beside it: the package needs it (tools/build.py writes it beside the packages)`);
    const img = readFileSync(fontSrc);
    const id = img.length >= 64 && img.toString('latin1', 0, 4) === 'MFN1' ? img.readUInt32LE(12) : null;
    if (id !== font) fail(`${fontSrc} is ${id === null ? 'not a screen font' : `screen font ${id.toString(16).padStart(8, '0')}`}, but ${sidecar} names ${fontHex}`);
    fontBytes = img;
  }
  if (typeof version !== 'string') {
    version = /#define FELUCCA_VERSION "([^"]+)"/.exec(readFileSync(join(ROOT, 'firmware/src/modular.c'), 'utf8'))?.[1] ?? '?';
    console.warn(`warning: no version sidecar (${sidecar}); the version is this checkout's firmware/src/modular.c (${version}), which may not be the package's`);
  }
  const stem = layout === 'legacy' ? 'matryoshka-legacy' : 'matryoshka';
  copyFileSync(src, new URL(`${stem}.fwsc`, dir));
  if (fontBytes) writeFileSync(new URL('matryoshka-font.bin', dir), fontBytes);
  writeFileSync(new URL(`${stem}.json`, dir), JSON.stringify({ version, product, layout, size: bytes.length, sha256, patchBytes, font }));
  console.log(`public/firmware/${stem}.fwsc: ${version}, ${product}, ${layout.toUpperCase()}, ${bytes.length} bytes${fontBytes ? `; matryoshka-font.bin: font ${fontHex}, ${fontBytes.length} bytes` : ''}`);
}
// the packages carry three Apache-2.0 SDK files and GPL-3.0 firmware: ship both licence texts with them
copyFileSync(join(ROOT, 'LICENSE'), new URL('LICENSE-GPL-3.0.txt', dir));
copyFileSync(join(ROOT, 'LICENSES/Apache-2.0.txt'), new URL('LICENSE-Apache-2.0.txt', dir));
