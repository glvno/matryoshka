// SPDX-License-Identifier: GPL-3.0-only
// Send patch over the FM-1's unsaved changes (#1931): without Live, sending the open patch replaces the patch the FM-1
// plays, and with it any changes made there that are not saved. The editor asks first, Cancel / Replace, as it does
// before its other writes to the FM-1 (D-580). It reads the FM-1's edited flag fresh (PALETTE_NOW flags bit 0, from an
// FM-1 that keeps a palette); an FM-1 that cannot say is sent to as before. Under Live the patch is the editor's own and
// nothing asks.
import { closeFloat, openFloat } from './popover';
import type { PaletteNow } from './protocol';

/** the question: the FM-1's running patch by name (its slot's, else "The patch") */
export const unsavedSendText = (name: string | null | undefined): string =>
  `${name?.trim() || 'The patch'} on the FM-1 has changes that are not saved. Sending this patch replaces it, and the changes are lost.`;

/** may Send patch go ahead? `live`: Live is on (never asks); `readNow`: the FM-1's PALETTE_NOW, null when it keeps no
 *  palette; `ask`: the question, true for Replace. A read that fails asks nothing, as an FM-1 that cannot say */
export async function sendOverUnsaved(o: { live: boolean; readNow: (() => Promise<PaletteNow>) | null; name: string | null | undefined;
  ask: (text: string) => Promise<boolean> }): Promise<boolean> {
  if (o.live || !o.readNow) return true;
  let edited: boolean;
  try {
    edited = (await o.readNow()).edited;
  } catch {
    return true;
  }
  return !edited || o.ask(unsavedSendText(o.name));
}

/** the question as a small popover under `anchor` (else in the middle of the window): Cancel and Replace, neither the
 *  default, so the words are read (Escape, a press elsewhere or Cancel: false) */
export function askReplace(text: string, anchor?: HTMLElement | null): Promise<boolean> {
  return new Promise((resolve) => {
    let answer = false;
    const box = document.createElement('div');
    box.className = 'name-prompt send-ask';
    box.setAttribute('role', 'alertdialog');
    box.setAttribute('aria-label', 'Replace the FM-1’s patch?');
    const p = document.createElement('p');
    p.className = 'name-prompt-title';
    p.textContent = text;
    const actions = document.createElement('div');
    actions.className = 'name-prompt-actions';
    const cancel = document.createElement('button');
    cancel.type = 'button';
    cancel.textContent = 'Cancel';
    cancel.onclick = () => closeFloat(true, box);
    const replace = document.createElement('button');
    replace.type = 'button';
    replace.textContent = 'Replace';
    replace.onclick = () => {
      answer = true;
      closeFloat(true, box);
    };
    actions.append(cancel, replace);
    box.append(p, actions);
    (anchor?.closest('dialog[open]') ?? document.body).append(box);   // (outside an open dialog nothing takes a press)
    openFloat(box, { owner: box, anchor: anchor ?? null, back: anchor ?? undefined, onClose: () => resolve(answer) });
    const r = box.getBoundingClientRect();
    const a = anchor?.isConnected ? anchor.getBoundingClientRect() : null;
    const left = a ? a.left : (innerWidth - r.width) / 2;
    const top = a ? (a.bottom + 4 + r.height <= innerHeight - 8 ? a.bottom + 4 : a.top - 4 - r.height) : innerHeight / 3;
    Object.assign(box.style, { left: `${Math.max(8, Math.min(left, innerWidth - r.width - 8))}px`, top: `${Math.max(8, top)}px` });
  });
}
