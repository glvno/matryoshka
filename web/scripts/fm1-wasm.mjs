// SPDX-License-Identifier: GPL-3.0-only
// Builds the FM-1's UI (firmware/wasm/fm1_ui.c, #109) into public/fm1-ui.wasm and fm1-ui-modern146.wasm, and its engine
// (firmware/wasm/fm1_engine.c, #941: the editor's FM-1 engine switch) beside them as fm1-engine.wasm (git-ignored; the
// Pages workflow builds them). Needs a clang with the wasm32 target and wasm-ld: $CLANG / $WASM_LD, Homebrew's llvm + lld,
// or a Debian / Ubuntu clang-NN + lld-NN.
//   npm run fm1-wasm [-- OUT.wasm]      (the alternate panel and engine go in OUT's folder)
import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readdirSync, renameSync, rmSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const out = resolve(process.argv[2] ?? resolve(root, 'web/public/fm1-ui.wasm'));
const engineOut = resolve(dirname(out), 'fm1-engine.wasm');
const modern146Out = resolve(dirname(out), 'fm1-ui-modern146.wasm');

const runs = (cmd, args) => { try { execFileSync(cmd, args, { stdio: 'pipe' }); return true; } catch { return false; } };
const usrBin = (re) => (existsSync('/usr/bin') ? readdirSync('/usr/bin').filter((f) => re.test(f)).sort().reverse().map((f) => `/usr/bin/${f}`) : []);

function findClang() {
  const c = [process.env.CLANG, '/opt/homebrew/opt/llvm/bin/clang', '/usr/local/opt/llvm/bin/clang', 'clang', ...usrBin(/^clang-\d+$/)].filter(Boolean);
  return c.find((x) => runs(x, ['--target=wasm32', '-x', 'c', '-c', '-o', '/dev/null', '-']));
}
function findWasmLd() {
  const c = [process.env.WASM_LD, '/opt/homebrew/bin/wasm-ld', '/opt/homebrew/opt/lld/bin/wasm-ld', 'wasm-ld', ...usrBin(/^wasm-ld(-\d+)?$/)].filter(Boolean);
  return c.find((x) => runs(x, ['--version']));
}

/** firmware/wasm/`src` built into `to` */
function build(src, to, flags = []) {
  const clang = findClang();
  const ld = findWasmLd();
  if (!clang || !ld) throw new Error(`fm1-wasm: needs clang with the wasm32 target (${clang ?? 'none found'}) and wasm-ld (${ld ?? 'none found'}): set CLANG / WASM_LD`);
  mkdirSync(dirname(to), { recursive: true });
  // Vitest workers and the emulator can build the same file at once. Share only the finished module.
  const dir = mkdtempSync(resolve(dirname(to), '.fm1-build-'));
  const obj = resolve(dir, 'app.o'), wasm = resolve(dir, 'app.wasm');
  try {
    execFileSync(clang, [
      '--target=wasm32', '-O2', '-ffreestanding', '-nostdlib', '-fno-builtin',
      '-Wall', '-Werror', '-Wno-unused-function', '-Wno-incompatible-library-redeclaration',
      ...flags, '-c', '-o', obj, resolve(root, 'firmware/wasm', src),
    ], { stdio: 'inherit' });
    execFileSync(ld, ['--no-entry', '-z', 'stack-size=262144', '-o', wasm, obj], { stdio: 'inherit' });
    renameSync(wasm, to);
    return to;
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

export const buildFm1Wasm = (to = out) => build('fm1_ui.c', to);
export const buildModern146Wasm = (to = modern146Out) => build('fm1_ui.c', to, ['-DFM1_MODERN146=1']);
export const buildFm1EngineWasm = (to = engineOut) => build('fm1_engine.c', to);

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  console.log(`wrote ${buildFm1Wasm()}`);
  console.log(`wrote ${buildModern146Wasm()}`);
  console.log(`wrote ${buildFm1EngineWasm()}`);
}
