// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { afterEach, expect, it, vi } from 'vitest';
import { buildFm1Wasm } from '../scripts/fm1-wasm.mjs';
import { Fm1View } from './fm1-view';

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

it('a late 1.46.1 panel load cannot replace the offline panel after disconnect', async () => {
  const file = resolve('public/fm1-ui.wasm');
  if (!existsSync(file)) buildFm1Wasm(file);
  const bytes = new Uint8Array(readFileSync(file));
  let finish!: () => void;
  const delayed = new Promise<void>(resolve => { finish = resolve; });
  vi.stubGlobal('fetch', vi.fn(async (url: string) => {
    if (url === '/fm1-ui.wasm') return { ok: true, arrayBuffer: async () => bytes.buffer };
    if (url !== '/fm1-ui-modern146.wasm') return { ok: false };
    // Even when the download has finished, instantiation can outlive a change of device.
    return { ok: true, arrayBuffer: async () => { await delayed; return bytes.buffer; } };
  }));
  vi.stubGlobal('ImageData', class { data = new Uint8ClampedArray(240 * 240 * 4); });
  vi.spyOn(HTMLCanvasElement.prototype, 'getContext').mockReturnValue({ clearRect: vi.fn() } as unknown as CanvasRenderingContext2D);
  const root = document.createElement('div');
  root.hidden = true;
  const view = new Fm1View(root, '/fm1-ui.wasm', {});
  const ready = vi.fn();
  view.onReady = ready;
  view.setModern146(true);
  const pending = view.ready();
  expect(fetch).toHaveBeenCalledWith('/fm1-ui-modern146.wasm', expect.anything());
  view.setModern146(false);
  const offline = await view.ready();
  expect(offline?.layout).toBe('classic');
  finish();
  expect(await pending).toBeNull();
  expect(view.ui).toBe(offline);
  expect(ready).toHaveBeenCalledTimes(1);
}, 120_000);
