// SPDX-License-Identifier: GPL-3.0-only
import { LAYOUT_LABEL, type LayoutKey } from './controls';
import { controlsGuide, controlsSummary, describeControls, parseControls, stockControls, validateControls } from './custom-controls';
import type { DeviceLink } from './device';
import type { Fm1Ui } from './fm1-ui';

function save(bytes: Uint8Array, name: string): void {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([describeControls(bytes)], { type: 'application/json' }));
  a.download = `fm1-${name}.controls.json`;
  a.click();
  URL.revokeObjectURL(a.href);
}

interface ControlsHost {
  device: Pick<DeviceLink, 'readControls' | 'writeControls'>;
  emu: { ready(): Promise<Pick<Fm1Ui, 'setControls'> | null> };
  name(): string;
  offline(): boolean;
  showEmu(): void;
}

/** A file is staged, never automatically installed, including on connect or Live sync. */
export function controlsFile({ device, emu, name, offline, showEmu }: ControlsHost) {
  const el = (id: string) => document.getElementById(`controls-${id}`)!;
  const button = (id: string) => el(id) as HTMLButtonElement;
  const input = el('input') as HTMLInputElement;
  const status = el('status');
  const preview = button('preview');
  let base: LayoutKey;
  let connected: LayoutKey | null | undefined;
  let staged: Uint8Array | undefined;
  let source = '';
  let active: Pick<Fm1Ui, 'setControls'> | undefined;
  let busy = false;

  function render(): void {
    const label = LAYOUT_LABEL[base];
    el('guide').textContent = controlsGuide(base);
    el('source').textContent = `${label} · ${staged ? source : 'Open a file or read the FM-1.'}`;
    el('map').hidden = !staged;
    el('map').textContent = staged ? controlsSummary(staged) : '';
    el('compat').textContent = connected === undefined ? `Connect an FM-1 with ${label} firmware that supports custom controls to read or send.`
      : connected === null ? 'Update the FM-1 firmware to use custom controls.'
      : `${label} firmware. Read FM-1 to check for custom controls support.`;
    button('open').disabled = busy || !!active;
    button('export').disabled = busy || !staged;
    preview.disabled = busy || !staged || connected !== undefined;
    preview.textContent = active ? 'End preview' : 'Preview in Emu';
    button('read').disabled = button('stock').disabled = busy || !connected;
    button('send').disabled = busy || !connected || !staged;
  }

  function update(layout: LayoutKey, fm1: LayoutKey | null | undefined): void {
    if (layout === base && fm1 === connected) return;
    if (layout !== base) {
      staged = undefined;
      active = undefined; // changing the emulator layout resets the map
    }
    base = layout;
    connected = fm1;
    status.textContent = '';
    render();
  }

  function stopPreview(): void {
    if (!active) return;
    active.setControls(stockControls(base));
    active = undefined;
    status.textContent = 'Emu is back to stock controls.';
    render();
  }

  async function run(message: string, action: () => Promise<void>): Promise<void> {
    busy = true;
    status.textContent = message;
    render();
    try { await action(); }
    catch (e) { status.textContent = (e as Error).message; }
    finally { busy = false; render(); }
  }

  function stage(bytes: Uint8Array, from: string): void {
    validateControls(bytes, base);
    staged = bytes;
    source = from;
  }

  button('open').onclick = () => input.click();
  input.onchange = () => {
    const file = input.files?.[0];
    input.value = '';
    if (!file) return;
    staged = undefined; // never leave Send armed for an earlier file after a failed import
    return run('Opening file…', async () => {
      stage(parseControls(await file.text()), file.name);
      status.textContent = 'Ready to review. Nothing sent.';
    });
  };
  button('example').onclick = () => {
    const layout = LAYOUT_LABEL[base].toLowerCase();
    const bytes = parseControls(JSON.stringify({ version: 1, base: layout, buttons: [['FX', 'LFO']], knobs: [['SELECT', 'ALGO']],
      shortcuts: ['menu-select-algo', base === 'modern' ? 'undo-redo' : 'double-halve'] }));
    save(bytes, `${layout}-example`);
  };
  button('export').onclick = () => save(staged!, LAYOUT_LABEL[base].toLowerCase());
  preview.onclick = () => run('Loading Emu…', async () => {
    if (active) return stopPreview();
    const bytes = staged!;
    const ui = await emu.ready();
    if (!ui) throw new Error('Could not load Emu. Reload the editor and try again.');
    if (!offline()) throw new Error('Stop following the FM-1 and disconnect before previewing.');
    if (staged !== bytes) throw new Error('The layout changed. Open a matching file.');
    ui.setControls(bytes);
    active = ui;
    status.textContent = 'Previewing in Emu. End preview to return to stock controls or open another file.';
    showEmu();
  });
  button('read').onclick = () => run('Reading controls…', async () => {
    staged = undefined;
    const from = name();
    stage(await device.readControls(), `Read from ${from}`);
    status.textContent = 'Controls read. Save as .json to keep a copy.';
  });
  function write(stock: boolean): Promise<void> | undefined {
    const bytes = stock ? stockControls(base) : staged!;
    const label = LAYOUT_LABEL[base];
    const target = name();
    const action = stock ? `Restore stock ${label} controls on ${target}` : `Send ${label} controls to ${target}`;
    if (!window.confirm(`${action}? This replaces its saved controls across all patches. Release all panel buttons first.\n\n${controlsSummary(bytes)}`)) return;
    return run('Writing and checking controls…', async () => {
      try { await device.writeControls(bytes); }
      catch (e) { throw new Error(`Save not verified. ${(e as Error).message} Read FM-1 to check its controls.`); }
      if (stock) stage(bytes, 'Stock controls');
      status.textContent = `${target}: ${stock ? 'stock controls restored' : 'controls saved'} and verified.`;
    });
  }
  button('send').onclick = () => write(false);
  button('stock').onclick = () => write(true);
  return { update, stopPreview };
}
