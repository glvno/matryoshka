// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// The New patch dialog (#160, D-581): From scratch is the first tile, drawn as an engine tile is (#1700), and picking it
// gives the empty canvas; the engines follow in their shelf's order.
import { describe, expect, it, vi, type Mock } from 'vitest';
import { EngineStart, engineTiles, scratchTile } from './engine-start';

/** the dialog opened; jsdom's dialog lacks showModal / close (as snapshot-presets.test.ts) */
function opened(): { dlg: HTMLDialogElement; ev: { pick: Mock; empty: Mock; openPicker: Mock } } {
  const dlg = document.createElement('dialog');
  document.body.append(dlg);
  dlg.showModal = function (this: HTMLDialogElement) { this.setAttribute('open', ''); };
  dlg.close = function (this: HTMLDialogElement) { this.removeAttribute('open'); this.dispatchEvent(new Event('close')); };
  const ev = { pick: vi.fn(), empty: vi.fn(), openPicker: vi.fn() };
  new EngineStart(dlg, ev).open();
  return { dlg, ev };
}
const tiles = (dlg: HTMLDialogElement): HTMLButtonElement[] => [...dlg.querySelectorAll<HTMLButtonElement>('.engine-grid > button')];

describe('the New patch dialog (#1700)', () => {
  it('shows From scratch first, as an engine tile, then every engine', () => {
    const { dlg } = opened();
    const [first, ...rest] = tiles(dlg);
    expect(first.className).toBe('engine-tile');
    expect(first.querySelector('.engine-out')?.textContent).toBe('EMPTY');
    expect(first.querySelector('.engine-name')?.textContent).toBe('From scratch');
    expect(first.querySelector('.engine-line')?.textContent).toBe(scratchTile().line);
    expect(first.querySelector('.engine-cpu')?.textContent).toMatch(/^CPU \d+ %$/);
    expect(rest.map((b) => b.querySelector('.engine-name')?.textContent)).toEqual(engineTiles().map((t) => t.name));
    expect(document.activeElement).toBe(first);
    expect(dlg.textContent).not.toContain('Start from an empty canvas'); // (the old link under the grid is gone)
  });
  it('From scratch gives the empty canvas once; an engine tile gives its engine', () => {
    const a = opened();
    tiles(a.dlg)[0].click();
    expect(a.ev.empty).toHaveBeenCalledTimes(1);
    expect(a.ev.pick).not.toHaveBeenCalled();
    const b = opened();
    tiles(b.dlg)[1].click();
    expect(b.ev.pick).toHaveBeenCalledWith(engineTiles()[0].def);
    expect(b.ev.empty).not.toHaveBeenCalled();
  });
});
