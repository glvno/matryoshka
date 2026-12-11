// SPDX-License-Identifier: GPL-3.0-only
// Escape's one rule (#1872, D-1525): every surface over the patch canvas (a view other than Patch, the Install panel,
// the workspace drawer, the tutorial, the diff, a card such as What's new) is a layer here, and Escape closes the one on
// top, the one opened last; pressed again it closes the next, until only the canvas is left. A layer can hold Escape
// with a reason (the Install panel while an install runs): then Escape closes nothing and the reason is shown.
// What handles Escape itself goes first and is never a layer: a text field (it keeps its typing), a native dialog, a
// menu or popover (popover.ts), and the canvas's own Escape (a cable in hand, MIDI learn, pick mode, listening).
import { isOpenSelect, isTextEntry } from './input';

export interface Layer {
  /** whether it is open now */
  isOpen(): boolean;
  /** close it (what its Close or × does) */
  close(): void;
  /** why Escape must leave it open now, or null */
  held?(): string | null;
  /** watched for `hidden`, `class` and `open` changes: turning open puts it on top. Without one, `raise` does */
  el?: Element;
  /** dropped once it is closed (a card made for one showing) */
  once?: boolean;
}

export class EscapeStack {
  private layers: Layer[] = [];
  /** when each layer last opened: the top is the open one with the latest */
  private stamps = new Map<Layer, number>();
  private clock = 0;
  private observer: MutationObserver | null = null;
  private open = new Map<Layer, boolean>();

  /** `layer` is closed by Escape from now on; with `el` its opening is noticed by itself */
  add(layer: Layer): Layer {
    if (this.layers.includes(layer)) return layer;
    this.layers.push(layer);
    if (layer.el) {
      this.observer ??= new MutationObserver(() => this.notice());
      this.observer.observe(layer.el, { attributes: true, attributeFilter: ['hidden', 'class', 'open'] });
      this.open.set(layer, layer.isOpen());
      if (layer.isOpen()) this.stamps.set(layer, ++this.clock);
    }
    return layer;
  }

  /** `layer` opened now: it goes on top (added first if new) */
  raise(layer: Layer): void {
    this.add(layer);
    this.stamps.set(layer, ++this.clock);
  }

  /** the layers with an element that turned open since last looked go on top, in the order they are listed */
  private notice(): void {
    for (const l of this.layers) {
      if (!l.el) continue;
      const now = l.isOpen();
      if (now && !this.open.get(l)) this.stamps.set(l, ++this.clock);
      this.open.set(l, now);
    }
  }

  /** the open layer on top, or null when only the canvas is left */
  top(): Layer | null {
    this.notice();
    this.layers = this.layers.filter((l) => !(l.once && !l.isOpen()));
    let best: Layer | null = null, at = -1;
    for (const l of this.layers) {
      const s = this.stamps.get(l) ?? 0;
      if (l.isOpen() && s >= at) (best = l), (at = s);
    }
    return best;
  }

  /** Escape: closes the top layer, or tells `say` why it stays; false when no layer is open */
  escape(say: (why: string) => void): boolean {
    const top = this.top();
    if (!top) return false;
    const why = top.held?.();
    if (why) return say(why), true;
    top.close();
    this.notice();
    return true;
  }
}

/** the app's stack (main.ts handles the key; cards made elsewhere raise themselves on it) */
export const layers = new EscapeStack();

/** an Escape press nothing else has a claim on: no modifier, not handled yet, not in a text field or an open dropdown,
 *  no native dialog or popover open, not in a menu */
export function freeEscape(e: KeyboardEvent): boolean {
  if (e.key !== 'Escape' || e.defaultPrevented || e.metaKey || e.ctrlKey || e.altKey || e.shiftKey) return false;
  const t = e.target;
  if (isTextEntry(t) || isOpenSelect(t)) return false;
  if (t instanceof Element && t.closest('[role=menu]')) return false;
  return !document.querySelector('dialog[open], [popover]:popover-open');
}
