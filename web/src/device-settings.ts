// SPDX-License-Identifier: GPL-3.0-only
import type { DeviceSettings } from './protocol';
interface SettingsDevice {
  deviceSettings(settings?: Pick<DeviceSettings, 'name' | 'returnLevel'>): Promise<DeviceSettings>;
  /** ASK TO SAVE (D-908), set first when `on` is given; null: the FM-1's firmware has none */
  deviceAskToSave(on?: boolean): Promise<boolean | null>;
}
/** Read before editing, and keep the dialog open on failed reads or writes. ASK TO SAVE shows only for firmware that has
 *  it (1.45 on). */
export async function openDeviceSettings(dialog: HTMLDialogElement, device: SettingsDevice): Promise<void> {
  const name = dialog.querySelector<HTMLInputElement>('#device-name')!;
  const level = dialog.querySelector<HTMLInputElement>('#device-return')!;
  const ask = dialog.querySelector<HTMLInputElement>('#device-ask')!;
  const askRow = dialog.querySelector<HTMLElement>('#device-ask-row')!;
  const status = dialog.querySelector<HTMLElement>('#device-settings-status')!;
  const serial = dialog.querySelector<HTMLElement>('#device-serial')!;
  const save = dialog.querySelector<HTMLButtonElement>('#device-settings-save')!;
  const form = dialog.querySelector<HTMLFormElement>('form')!;
  dialog.querySelector<HTMLButtonElement>('#device-settings-close')!.onclick = () => dialog.close();
  const busy = (on: boolean): void => { save.disabled = name.disabled = level.disabled = ask.disabled = on; };
  busy(true); name.value = ''; level.value = ''; serial.textContent = ''; askRow.hidden = true;
  status.textContent = 'Reading the FM-1’s settings…';
  form.onsubmit = (e) => e.preventDefault();
  dialog.showModal();
  try {
    const settings = await device.deviceSettings();
    const asks = await device.deviceAskToSave();
    if (!dialog.open) return;
    name.value = settings.name; level.value = String(settings.returnLevel);
    askRow.hidden = asks === null; ask.checked = asks !== false;
    serial.textContent = /^0+$|^F+$/.test(settings.serial) ? 'Device serial is unavailable.' : `Device serial: ${settings.serial}`;
    status.textContent = ''; busy(false); name.focus();
    form.onsubmit = async (e) => {
      e.preventDefault(); busy(true); status.textContent = 'Saving to the FM-1…';
      try {
        const saved = await device.deviceSettings({ name: name.value, returnLevel: Number(level.value) });
        name.value = saved.name; level.value = String(saved.returnLevel);
        if (asks !== null) ask.checked = (await device.deviceAskToSave(ask.checked)) !== false;
        status.textContent = `Saved. Reconnect USB or restart the FM-1 to apply its name. USB return level ${asks === null ? 'is' : 'and Ask to save are'} ready now.`;
      } catch (err) { status.textContent = err instanceof Error ? err.message : String(err); }
      finally { busy(false); }
    };
  } catch (err) { status.textContent = err instanceof Error ? err.message : String(err); }
}
