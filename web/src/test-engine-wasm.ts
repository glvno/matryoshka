// SPDX-License-Identifier: GPL-3.0-only
// The FM-1 engine as WebAssembly (scripts/fm1-wasm.mjs: firmware/wasm/fm1_engine.c) for the tests that run it, built at
// most once a test run (#1714). This file's default export is vite.config.ts's globalSetup: it gives the run a folder.
// The first test file that asks for the engine builds it there; the others wait for that build and read it. Each file
// used to build its own copy: nine clang builds at the start of a run, all at once. On a CI runner under coverage, that
// pushed limiter-parity's 10 s beforeAll past its limit.
import { existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';
import { inject } from 'vitest';
import type { TestProject } from 'vitest/node';
import { buildFm1EngineWasm } from '../scripts/fm1-wasm.mjs';

declare module 'vitest' {
  export interface ProvidedContext {
    /** this run's folder for the engine's wasm */
    fm1EngineWasmDir: string;
  }
}

export default function setup(project: TestProject): () => void {
  const dir = mkdtempSync(join(tmpdir(), 'fm1-engine-wasm-'));
  project.provide('fm1EngineWasmDir', dir);
  return () => rmSync(dir, { recursive: true, force: true });
}

/** the FM-1 engine's wasm bytes. The first caller this run builds them; each later caller waits for that build, or for
 *  its error */
export async function fm1EngineWasm(): Promise<Uint8Array<ArrayBuffer>> {
  const dir = inject('fm1EngineWasmDir');
  const wasm = join(dir, 'fm1-engine.wasm'), failed = join(dir, 'failed.txt'), building = join(dir, 'building');
  let first = true;
  try {
    mkdirSync(building);   // (atomic: one caller creates it and builds)
  } catch (e) {
    if ((e as NodeJS.ErrnoException).code !== 'EEXIST') throw e;
    first = false;
  }
  if (first) {
    try {
      // (built inside `building`, then renamed: a waiting caller never reads a half-written file)
      renameSync(buildFm1EngineWasm(join(building, 'fm1-engine.wasm')), wasm);
    } catch (e) {
      writeFileSync(failed, e instanceof Error ? e.message : String(e));
      throw e;
    }
  }
  while (!existsSync(wasm)) {
    if (existsSync(failed)) throw new Error(`the FM-1 engine's wasm did not build: ${readFileSync(failed, 'utf8')}`);
    await sleep(50);
  }
  return new Uint8Array(readFileSync(wasm));
}
