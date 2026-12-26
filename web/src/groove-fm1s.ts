// SPDX-License-Identifier: GPL-3.0-only
// Build a groovebox's FM-1s (#2137): which connected FM-1 is A and which is B, sending each its patch, and FM-1 LINK
// between them. A is the FM-1 the editor is linked to. B gets a link of its own, let go of when the builder closes.
import { deviceName } from './bank';
import { DeviceLink, storeFullText, syncsWith, syncUpdateNotice } from './device';
import { fm1Label } from './fm1-choice';
import type { Patch } from './patch';
import { FM1_LINK } from './protocol';

export const labelOf = (link: DeviceLink): string => (link.identity ? fm1Label(link.identity) : 'FM-1');

export class GrooveFm1s {
  /** the FM-1s that answered, the editor's first */
  found: DeviceLink[] = [];
  /** the FM-1 for A and the one for B */
  targets: (DeviceLink | undefined)[] = [];
  constructor(private linked: DeviceLink) {}

  /** Look again. A choice stays while its FM-1 is there. A starts as the editor's FM-1, and whichever is still open gets the
   *  FM-1 left over when there is only one. The test rig is never taken that way (D-965) */
  async find(): Promise<void> {
    if (!this.linked.connected) return this.close();
    const chosen = this.targets.map((t) => t?.input?.id);
    this.close();
    const others = await DeviceLink.others(this.linked);
    this.found = [this.linked, ...others];
    const again = chosen.map((id) => this.found.find((l) => id !== undefined && l.input?.id === id));
    if (!again.includes(this.linked)) again[0] ??= this.linked;
    const free = this.found.filter((l) => !again.includes(l) && !l.identity?.rig), left = free.length === 1 ? free[0] : undefined;
    this.targets = again[0] ? [again[0], again[1] ?? left] : [left, again[1]];
  }

  /** `link` for A (0) or B (1); the other one takes what this one had when both would be the same */
  choose(i: number, link: DeviceLink): void {
    if (this.targets[1 - i] === link) this.targets[1 - i] = this.targets[i];
    this.targets[i] = link;
  }

  /** let go of every FM-1 but the editor's */
  close(): void {
    for (const l of this.found) if (l !== this.linked) l.close();
    this.found = [];
    this.targets = [];
  }
}

/** why `link` cannot take a patch from this editor, or null */
export const refusal = (link: DeviceLink): string | null => (syncsWith(link.info) ? null : `${labelOf(link)}: ${syncUpdateNotice(link.info).message}`);

/** `patch` plays on the FM-1 at once and is not stored. Its name goes too, so a SAVE on the FM-1 names the slot. What the
 *  user should know about it, or '' */
export async function play(link: DeviceLink, patch: Patch): Promise<string> {
  const sent = await link.upload(patch);
  link.sendLiveName(deviceName(patch.name));
  return sent.inline.length ? storeFullText(patch.name, sent.inline) : '';
}

/** What to do by hand when the firmware takes no FM-1 LINK setting from the editor */
export const LINK_BY_HAND = 'To play them together, set BLUETOOTH to ON on both FM-1s, in GLO › LINK › CONNECTIONS. Then set FM-1 LINK to ON on A, on the same page. This firmware can’t take these settings from the editor.';

/** why an FM-1's Bluetooth does not start (midi_ble.c ble_quiet) */
const noRadio = (l: DeviceLink): string => `Bluetooth has not started on ${labelOf(l)}. It starts once that FM-1 is stopped and silent, with nothing recording it over USB.`;

/** FM-1 LINK between two FM-1s: `b` follows and `a` leads it, by its Bluetooth address, then a wait until `a` says it is
 *  linked. Their radios start only after two silent seconds with the transport stopped, so this can take a while: `tries`
 *  seconds, or until `live` says to stop. '' linked, else what to tell the user; LINK_BY_HAND: the firmware of one of them
 *  cannot be told, and neither is changed */
export async function linkFm1s(a: DeviceLink, b: DeviceLink, live: () => boolean, tries = 40, pause = 1000): Promise<string> {
  const [now, before] = await Promise.all([a.fm1Link(), b.fm1Link()]);
  if (!now || !before) return LINK_BY_HAND;
  let peer = await b.fm1Link('follow'), state: number = FM1_LINK.off, told = false;
  for (let i = 0; i < tries && live(); i++) {
    // (firmware before the prototype of 2026-12-23 has no address, all 0, until its radio first starts)
    if (!told && peer?.address.some(Boolean)) {
      await a.fm1Link({ lead: peer.address });
      told = true;
    }
    if (told) state = (await a.fm1Link())?.state ?? FM1_LINK.off;
    else peer = await b.fm1Link();
    if (state === FM1_LINK.linked) return '';
    await new Promise((r) => setTimeout(r, pause));
  }
  return !told ? noRadio(b) : state === FM1_LINK.off ? noRadio(a)
    : `${labelOf(a)} is still looking for ${labelOf(b)}. Keep both stopped, silent and near each other.`;
}
