// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
// Send patch without Live over the FM-1's unsaved changes asks Cancel / Replace first (send-ask.ts, #1931, D-580).
import { afterEach, describe, expect, it, vi } from 'vitest';
import { closeFloat } from './popover';
import type { PaletteNow } from './protocol';
import { askReplace, sendOverUnsaved, unsavedSendText } from './send-ask';

const now = (edited: boolean): PaletteNow => ({ version: 1, cur: null, next: null, edited, seq: 0, positions: [] });

describe('Send patch over the FM-1’s unsaved changes', () => {
  afterEach(() => {
    closeFloat();
    document.body.innerHTML = '';
  });

  it('asks, naming the FM-1’s patch, only when the FM-1 says its patch has unsaved changes; the answer decides', async () => {
    const ask = vi.fn(async () => false);
    expect(await sendOverUnsaved({ live: false, readNow: async () => now(true), name: 'MONOLITH D', ask })).toBe(false);
    expect(ask).toHaveBeenCalledWith(unsavedSendText('MONOLITH D'));
    expect(unsavedSendText('MONOLITH D')).toMatch(/^MONOLITH D on the FM-1 has changes that are not saved\./);
    ask.mockResolvedValueOnce(true);
    expect(await sendOverUnsaved({ live: false, readNow: async () => now(true), name: 'MONOLITH D', ask })).toBe(true);
    ask.mockClear();
    expect(await sendOverUnsaved({ live: false, readNow: async () => now(false), name: 'MONOLITH D', ask })).toBe(true);
    expect(ask).not.toHaveBeenCalled();
  });

  it('never asks under Live, nor when the FM-1 cannot say (no palette, or the read fails)', async () => {
    const ask = vi.fn(async () => false);
    const read = vi.fn(async () => now(true));
    expect(await sendOverUnsaved({ live: true, readNow: read, name: 'X', ask })).toBe(true);
    expect(read).not.toHaveBeenCalled();
    expect(await sendOverUnsaved({ live: false, readNow: null, name: 'X', ask })).toBe(true);
    expect(await sendOverUnsaved({ live: false, readNow: async () => { throw new Error('timeout'); }, name: 'X', ask })).toBe(true);
    expect(ask).not.toHaveBeenCalled();
  });

  it('the question: Replace says yes, Cancel and Escape say no', async () => {
    const buttons = (): HTMLButtonElement[] => [...document.querySelectorAll<HTMLButtonElement>('.send-ask button')];
    let answer = askReplace(unsavedSendText(null));
    expect(document.querySelector('.send-ask p')?.textContent).toMatch(/^The patch on the FM-1 has changes/);
    expect(buttons().map((b) => b.textContent)).toEqual(['Cancel', 'Replace']);
    buttons()[1].click();
    expect(await answer).toBe(true);
    answer = askReplace('q');
    buttons()[0].click();
    expect(await answer).toBe(false);
    answer = askReplace('q');
    document.body.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }));
    expect(await answer).toBe(false);
    expect(document.querySelector('.send-ask')).toBeNull();
  });
});
