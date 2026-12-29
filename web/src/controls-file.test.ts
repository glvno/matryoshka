// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
import { afterEach, describe, expect, it, vi } from 'vitest';
import html from '../index.html?raw';
import { controlsFile } from './controls-file';
import { parseControls, stockControls } from './custom-controls';
import modern from './test-fixtures/modern.controls.json?raw';
import legacy from './test-fixtures/legacy.controls.json?raw';

const element = (id: string) => document.getElementById(`controls-${id}`)!;
const button = (id: string) => element(id) as HTMLButtonElement;
async function click(id: string) {
  const b = button(id);
  expect(b.disabled).toBe(false);
  await b.onclick!(new PointerEvent('click'));
}
async function openFile(text: string) {
  const input = element('input') as HTMLInputElement;
  Object.defineProperty(input, 'files', { configurable: true, value: [{ name: 'example.json', text: async () => text }] });
  await input.onchange!(new Event('change'));
}

function dialog() {
  const page = new DOMParser().parseFromString(html, 'text/html');
  document.body.replaceChildren(page.getElementById('controls-file')!);
  const writes: Uint8Array[] = [], previews: Uint8Array[] = [];
  const device = {
    readControls: async () => parseControls(modern),
    writeControls: async (bytes: Uint8Array) => { writes.push(bytes); },
  };
  const emu = { ready: async () => ({ setControls(bytes: Uint8Array) { previews.push(bytes); } }) };
  const host = { device, emu, name: () => 'FM-1', offline: () => true, showEmu: vi.fn() };
  return { ...controlsFile(host), writes, previews, device, host };
}

describe('FM-1 & MIDI › Controls', () => {
  afterEach(() => { document.body.replaceChildren(); vi.restoreAllMocks(); });

  it('stages locally, applies only on Preview, and ends preview without a write', async () => {
    const d = dialog();
    d.update('classic', undefined);
    await openFile(legacy);
    expect(element('map').textContent).toContain('Hold PLAY');
    expect(d.previews).toEqual([]);
    expect(button('send').disabled).toBe(true);
    await click('preview');
    expect(d.host.showEmu).toHaveBeenCalledOnce();
    expect(button('open').disabled).toBe(true);
    await click('preview');
    expect(d.previews).toEqual([parseControls(legacy), stockControls('classic')]);
    d.update('classic', 'classic');
    expect(d.writes).toEqual([]);
    expect(button('preview').disabled).toBe(true);
  });

  it('never arms Send for a rejected file, a previous layout or an unidentified image', async () => {
    const d = dialog();
    d.update('modern', 'modern');
    await openFile(modern);
    expect(button('send').disabled).toBe(false);
    await openFile(legacy);
    expect(element('status').textContent).toMatch(/LEGACY.*MODERN/);
    expect(button('send').disabled).toBe(true);
    await click('read');
    expect(element('map').textContent).toContain('Hold HOME');
    d.update('classic', 'classic');
    expect(button('send').disabled).toBe(true);
    d.update('classic', null);
    expect(button('stock').disabled).toBe(true);
    expect(d.writes).toEqual([]);
  });

  it('requires confirmation, keeps recovery independent of import, and never claims success on failed verification', async () => {
    const d = dialog();
    d.update('modern', 'modern');
    const confirm = vi.spyOn(window, 'confirm').mockReturnValueOnce(false).mockReturnValue(true);
    await click('stock');
    expect(d.writes).toEqual([]);
    await click('stock');
    expect(d.writes).toEqual([stockControls('modern')]);
    await openFile(modern);
    await click('send');
    expect(confirm).toHaveBeenLastCalledWith(expect.stringContaining('GLO → redo'));
    expect(d.writes).toEqual([stockControls('modern'), parseControls(modern)]);
    expect(element('status').textContent).toContain('saved and verified');
    d.device.writeControls = async () => { throw new Error('Readback differs'); };
    await click('stock');
    expect(element('status').textContent).toContain('Save not verified. Readback differs');
    expect(element('map').textContent).toContain('Hold HOME');
  });
});
