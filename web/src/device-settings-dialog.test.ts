// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
// FM-1 & MIDI › Name & USB playback (device-settings.ts): ASK TO SAVE (D-908) shows only for firmware that has it, reads
// the FM-1's value, and Save to FM-1 sends the box's state.
import { afterEach, describe, expect, it } from 'vitest';
import { openDeviceSettings } from './device-settings';
import type { DeviceSettings } from './protocol';

const HTML = `<form><input id="device-name"><input id="device-return"><div id="device-ask-row" hidden><input id="device-ask" type="checkbox"></div>
<p id="device-serial"></p><p id="device-settings-status"></p><button type="button" id="device-settings-close"></button><button type="submit" id="device-settings-save"></button></form>`;
/** Save to FM-1: the form's submit handler, awaited to its end */
const submit = (d: HTMLDialogElement) => (d.querySelector('form')!.onsubmit as (e: Event) => Promise<void>)(new Event('submit', { cancelable: true }));

function fake(ask: boolean | null) {
  const sent: (boolean | undefined)[] = [];
  let now = ask;
  return {
    sent,
    deviceSettings: async (s?: Pick<DeviceSettings, 'name' | 'returnLevel'>): Promise<DeviceSettings> => ({ name: s?.name ?? 'RIG', returnLevel: s?.returnLevel ?? 40, serial: '0102' }),
    deviceAskToSave: async (on?: boolean) => { sent.push(on); if (now !== null && on !== undefined) now = on; return now; },
  };
}
function dialog(): HTMLDialogElement {
  const d = document.createElement('dialog');
  d.showModal = function (this: HTMLDialogElement) { this.setAttribute('open', ''); };   // (jsdom's dialog lacks showModal)
  d.innerHTML = HTML;
  document.body.append(d);
  return d;
}

describe('the device settings dialog: ASK TO SAVE', () => {
  afterEach(() => document.body.replaceChildren());
  it('shows the FM-1’s value and sends a change with Save to FM-1', async () => {
    const d = dialog(), dev = fake(true);
    await openDeviceSettings(d, dev);
    const box = d.querySelector<HTMLInputElement>('#device-ask')!;
    expect(d.querySelector<HTMLElement>('#device-ask-row')!.hidden).toBe(false);
    expect(box.checked).toBe(true);
    box.checked = false;
    await submit(d);
    expect(dev.sent).toEqual([undefined, false]);
    expect(box.checked).toBe(false);
    expect(d.querySelector('#device-settings-status')!.textContent).toContain('Ask to save');
  });
  it('hides it for firmware without it, and never sends it', async () => {
    const d = dialog(), dev = fake(null);
    await openDeviceSettings(d, dev);
    expect(d.querySelector<HTMLElement>('#device-ask-row')!.hidden).toBe(true);
    await submit(d);
    expect(dev.sent).toEqual([undefined]);
    expect(d.querySelector('#device-settings-status')!.textContent).not.toContain('Ask to save');
  });
});
