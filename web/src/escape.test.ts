// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
// Escape's one rule (#1872, D-1525): each press closes the surface opened last until only the canvas is left; the
// Install panel holds it while an install runs; a text field, a dialog and a menu keep their own Escape.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { EscapeStack, freeEscape, layers } from './escape';
import { buildFlashTab, INSTALL_HOLDS_ESCAPE } from './flasher';
import { showSandboxCard } from './sandbox';

/** a panel shown by its `hidden`, as the Install panel, the tutorial and the diff are */
const panel = (stack: EscapeStack, held: () => string | null = () => null) => {
  const el = document.createElement('div');
  el.hidden = true;
  document.body.append(el);
  stack.add({ el, isOpen: () => !el.hidden, close: () => (el.hidden = true), held });
  return el;
};
/** the stack's watch of `hidden` (a MutationObserver) reports in a microtask */
const tick = (): Promise<void> => Promise.resolve();
const press = (target: EventTarget, init: KeyboardEventInit = {}): KeyboardEvent => {
  const e = new KeyboardEvent('keydown', { key: 'Escape', bubbles: true, ...init });
  Object.defineProperty(e, 'target', { value: target });
  return e;
};

afterEach(() => {
  document.body.replaceChildren();
  vi.unstubAllGlobals();
  Reflect.deleteProperty(navigator, 'requestMIDIAccess');
});

describe('the Escape stack', () => {
  it('closes the surface opened last, then the next, then has nothing left', async () => {
    const stack = new EscapeStack();
    const say = vi.fn();
    const library = panel(stack), install = panel(stack), drawer = panel(stack);
    library.hidden = false;
    await tick();
    drawer.hidden = false;
    await tick();
    install.hidden = false;
    await tick();
    expect(stack.escape(say)).toBe(true);
    expect([library.hidden, drawer.hidden, install.hidden]).toEqual([false, false, true]);
    expect(stack.escape(say)).toBe(true);
    expect(drawer.hidden).toBe(true);
    expect(stack.escape(say)).toBe(true);
    expect(library.hidden).toBe(true);
    expect(stack.escape(say)).toBe(false);   // (the canvas: Escape is its own again)
    expect(say).not.toHaveBeenCalled();
  });

  it('a surface opened again goes back on top', async () => {
    const stack = new EscapeStack();
    const a = panel(stack), b = panel(stack);
    a.hidden = false;
    b.hidden = false;
    await tick();
    a.hidden = true;
    await tick();
    a.hidden = false;
    await tick();
    stack.escape(() => {});
    expect([a.hidden, b.hidden]).toEqual([true, false]);
  });

  it('a held surface stays open and says why', async () => {
    const stack = new EscapeStack();
    const say = vi.fn();
    let installing = true;
    const install = panel(stack, () => (installing ? 'installing' : null));
    install.hidden = false;
    await tick();
    expect(stack.escape(say)).toBe(true);
    expect(install.hidden).toBe(false);
    expect(say).toHaveBeenCalledWith('installing');
    installing = false;
    stack.escape(say);
    expect(install.hidden).toBe(true);
  });

  it('a card raised on the app stack closes on Escape and is dropped', () => {
    showSandboxCard({ costs: () => {} });
    expect(document.querySelector('.tutorial-offer')).not.toBeNull();
    expect(layers.escape(() => {})).toBe(true);
    expect(document.querySelector('.tutorial-offer')).toBeNull();
    expect(layers.top()).toBeNull();
  });
});

describe('which Escape is the stack’s', () => {
  it('a text field keeps its Escape, a button passes it on', () => {
    const input = document.createElement('input');
    const area = document.createElement('textarea');
    const button = document.createElement('button');
    document.body.append(input, area, button);
    expect(freeEscape(press(input))).toBe(false);
    expect(freeEscape(press(area))).toBe(false);
    expect(freeEscape(press(button))).toBe(true);
    expect(freeEscape(press(document.body))).toBe(true);
  });

  it('an open dialog, a menu, a handled press or a modifier keep it', () => {
    const menu = document.createElement('div');
    menu.setAttribute('role', 'menu');
    const item = document.createElement('button');
    menu.append(item);
    document.body.append(menu);
    expect(freeEscape(press(item))).toBe(false);
    expect(freeEscape(press(document.body, { shiftKey: true }))).toBe(false);
    const handled = press(document.body, { cancelable: true });
    handled.preventDefault();
    expect(freeEscape(handled)).toBe(false);
    expect(freeEscape(new KeyboardEvent('keydown', { key: 'a' }))).toBe(false);
    const dialog = document.createElement('dialog');
    dialog.setAttribute('open', '');
    document.body.append(dialog);
    expect(freeEscape(press(document.body))).toBe(false);
  });
});

describe('the Install panel (#1872)', () => {
  const build = () => {
    Object.defineProperty(navigator, 'requestMIDIAccess', { value: async () => ({}), configurable: true });
    const root = document.createElement('div');
    document.body.append(root);
    const flash = buildFlashTab(root);
    root.querySelector<HTMLInputElement>('input[id="ack"]')!.click();   // (I understand and accept the risk)
    return { root, flash };
  };

  it('holds Escape while an install runs, and says so on the page', () => {
    vi.stubGlobal('fetch', () => new Promise<never>(() => {}));   // (the bundled V15 never arrives: the install stays running)
    const { root, flash } = build();
    expect(flash.escapeHeld()).toBeNull();
    [...root.querySelectorAll('button')].find((b) => b.textContent === 'Return to official V15')!.click();
    expect(flash.escapeHeld()).toBe(INSTALL_HOLDS_ESCAPE);
    const note = [...root.querySelectorAll('p')].find((p) => p.textContent === INSTALL_HOLDS_ESCAPE)!;
    expect(note.hidden).toBe(false);
  });

  it('Check the connection does not hold Escape', () => {
    const { root, flash } = build();
    [...root.querySelectorAll('button')].find((b) => b.textContent === 'Check the connection')!.click();
    expect(flash.escapeHeld()).toBeNull();
  });

  it('shows the progress and the log above the install and return-to-stock buttons', () => {
    const { root } = build();
    const log = root.querySelector('pre.log')!, bar = root.querySelector('progress')!;
    const buttons = [...root.querySelectorAll('button')].filter((b) => ['Return to official V15', 'Check the connection'].includes(b.textContent ?? '') || /^Install/.test(b.textContent ?? ''));
    expect(buttons.length).toBeGreaterThanOrEqual(3);
    for (const b of buttons) {
      expect(bar.compareDocumentPosition(b) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
      expect(log.compareDocumentPosition(b) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    }
  });
});
