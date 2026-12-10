// SPDX-License-Identifier: GPL-3.0-only
// The Quantizer card's scale (#1710). Under its rows the card names the scale it plays and how many notes it has per
// period, and "Edit scale…" opens the scale panel beside the card. The panel is a popover (popover.ts openFloat) kept
// across redraws, as the button editor is: it is filled again after every change, undo and redraw, and follows the
// scale row while it is open. It draws the scale on a circle, one turn per period: each note a dot labelled with its
// cents and, when it is at or near a simple ratio, that ratio; the period is named in the middle. Beside it the note
// list: a field per note that takes cents or a ratio, and × to remove it; then Add note, the period, the name, Fill
// (a built-in scale's notes), Import .scl… and Clear. On a built-in scale the panel shows its notes, and "Edit as
// custom N" copies them into the patch's first free custom scale and plays it. A .scl file dropped onto the card is
// imported too. Every edit is one undoable change of Patch.scales (ScaleHost.setScales); the patch keeps the scales,
// the FM-1 plays them.
import { choiceName, paramHint } from './labels';
import type { ModuleInst } from './patch';
import { closeButton, closeFloat, floatOpen, openFloat } from './popover';
import {
  BUILTIN_SCALES, builtinScale, fixScales, parsePitch, parseScala, SCALE_ADAPT, SCALE_ADAPT_NAMES, SCALE_BUILTIN, SCALE_CUSTOM_MAX, SCALE_PERIOD_MAX, SCALE_POOL, SCALE_TOP, type Scale,
  scaleNotesUsed, scaleRoom,
} from './scales';

export interface ScaleHost {
  /** the patch's custom scales */
  scales(): readonly Scale[] | undefined;
  /** the patch's scales become `s` (and module `pick.id`'s scale row `pick.scale`): one undoable change */
  setScales(s: Scale[] | undefined, pick?: { id: number; scale: number }): void;
  /** the patch's module `id` now (a redraw or an undo makes new ones) */
  module(id: number): ModuleInst | undefined;
  say(msg: string): void;
  /** draw the canvas again (the card's view changed height) */
  redraw(): void;
}

// ------------------------------------------------------------------ the edits (pure: the scales in, new scales out)

/** the scales with scale t set to `s` (unset ones before it), validated */
export function withScale(scales: readonly Scale[] | undefined, t: number, s: Scale): Scale[] | undefined {
  const out = Array.from({ length: Math.max(scales?.length ?? 0, t + 1) }, (_, k): Scale => scales?.[k] ?? { period: 1200, notes: [] });
  out[t] = s;
  return fixScales(out);
}
/** the first custom scale the patch has not set (0-based), -1 when all are */
export const freeScale = (scales: readonly Scale[] | undefined): number => {
  for (let t = 0; t < SCALE_CUSTOM_MAX; t++) if (!scales?.[t]?.notes.length) return t;
  return -1;
};
/** a new note for scale `s` after note i (-1: before the first): halfway to the next one (past the last, to the period) */
export function noteAfter(s: Scale, i: number): number {
  const lo = i >= 0 ? s.notes[i] : 0, hi = i + 1 < s.notes.length ? s.notes[i + 1] : s.period;
  return Math.round(((lo + hi) / 2) * 100) / 100;
}

// ------------------------------------------------------------------ how a scale reads

/** cents as the panel shows them: at most two decimals, no trailing zeros */
export const centsText = (c: number): string => String(Math.round(c * 100) / 100);

const gcd = (a: number, b: number): number => (b ? gcd(b, a % b) : a);
/** n has no prime factor above 13 (the primes just intonation is built from: a ratio of 43 or 47 is a coincidence) */
const limit13 = (n: number): boolean => {
  for (const f of [2, 3, 5, 7, 11, 13]) while (n % f === 0) n /= f;
  return n === 1;
};

/** the just ratio p/q a pitch in cents is at or near (both of at most 13-limit): one it is at (to the 0.01 cent the
 *  patch keeps: within 0.02 cent, p × q at most 13000, so 45/32 and Partch's 81/80 and 160/81 are found), else a simple
 *  one (p × q at most 100: 3/2, 5/4, 7/4, 9/8 …) within `tol` cents; the one with the smallest q, with how many cents
 *  the pitch is above it. null when there is none */
export function nearRatio(c: number, tol = 2): { p: number; q: number; off: number } | null {
  if (!Number.isFinite(c) || c < 0) return null;
  const r = 2 ** (c / 1200);
  let near: { p: number; q: number; off: number } | null = null;
  for (let q = 1; q * q * r <= 13000; q++) {
    const p = Math.round(r * q);
    if (p < 1 || p * q > 13000 || gcd(p, q) !== 1 || !limit13(p) || !limit13(q)) continue;
    const off = c - 1200 * Math.log2(p / q);
    if (Math.abs(off) < 0.02) return { p, q, off };
    if (!near && Math.abs(off) <= tol && p * q <= 100) near = { p, q, off };
  }
  return near;
}

/** a pitch's ratio as the panel labels it: "3/2" when it is that ratio (to the 0.01 cent the patch keeps), "≈3/2"
 *  within 2 cents of it, '' when it is near no simple ratio */
export function ratioText(c: number): string {
  const r = nearRatio(c);
  return !r ? '' : `${Math.abs(r.off) < 0.02 ? '' : '≈'}${r.p}/${r.q}`;
}

/** a period's name: "octave" (2/1), "tritave" (3/1), else its cents ("1750 ct") */
export function periodLabel(c: number): string {
  if (Math.abs(c - 1200) < 0.01) return 'octave';
  if (Math.abs(c - 1200 * Math.log2(3)) < 0.01) return 'tritave';
  return `${centsText(c)} ct`;
}

/** a scale's name as the card shows it: a Scala description up to its first aside ("Maqam Rast (quarter-tone
 *  approximation…)" is "Maqam Rast", "Bohlen-Pierce: 13 equal steps…" is "Bohlen-Pierce"); the panel shows all of it */
export function shortName(name: string): string {
  const t = name.trim();
  const m = /^(.+?)(?:\s+[([]|[:;,.]\s|\s+[-–—]\s)/.exec(t);
  return m && m[1].trim().length >= 3 ? m[1].trim() : t;
}

const notesText = (n: number): string => `${n} note${n === 1 ? '' : 's'}`;
/** why an edit is refused that needs `want` notes of a custom scale for which the pool has `room` free (scaleRoom) */
export const poolFull = (want: number, room: number): string =>
  `There is no room for ${want === 1 ? 'another note' : `${want} notes`}: the patch's custom scales share ${SCALE_POOL} notes, ${room ? `and only ${room} are free for this one` : 'and they are all used'}. Remove notes or clear a custom scale first.`;
/** a built-in scale's name, as its choice reads in the scale row ("harmonic minor"), in sentence case */
const builtinName = (k: number): string => {
  const n = choiceName('quant', 'scale', BUILTIN_SCALES[k].name);
  return n.charAt(0).toUpperCase() + n.slice(1);
};

/** an adapt scale's name, as its choice reads in the scale row ("adaptive just (zero-sum)"), in sentence case (#1834) */
const adaptName = (k: number): string => {
  const n = choiceName('quant', 'scale', SCALE_ADAPT_NAMES[k - SCALE_ADAPT]);
  return n.charAt(0).toUpperCase() + n.slice(1);
};
/** the note under an adapt scale's line: it overrides the global tuning on this Quantizer's path (#1834, D-1394) */
export const ADAPT_OVERRIDE = 'Overrides the global tuning for what passes through here';

/** the card's line for scale choice k: the scale's name and its notes per period ("Maqam Rast", "7 notes per octave");
 *  `full` the whole name, for the hover; `over` a note that the scale overrides the global tuning (an adapt scale) */
export function scaleSummary(k: number, scales: readonly Scale[] | undefined): { name: string; count: string; full: string; over?: string } {
  if (k >= SCALE_ADAPT) {
    const name = adaptName(k);
    return { name, count: 'every semitone, tuned to each chord', full: `${name}: every semitone, tuned pure to the chord that sounds. ${ADAPT_OVERRIDE}.`, over: ADAPT_OVERRIDE };
  }
  if (k < SCALE_BUILTIN) {
    const name = builtinName(k);
    return { name, count: `${notesText(BUILTIN_SCALES[k].deg.length)} per octave`, full: name };
  }
  const t = k - SCALE_BUILTIN, s = scales?.[t];
  if (!s?.notes.length) return { name: 'Not set', count: 'plays every semitone', full: `Custom ${t + 1} is not set: it plays every semitone` };
  const name = s.name ? shortName(s.name) : `Custom ${t + 1}`;
  return { name, count: `${notesText(s.notes.length)} per ${periodLabel(s.period)}`, full: s.name ?? `Custom ${t + 1}` };
}

/** the scale choice a scale row value means (rounded, inside the choices) */
const choiceOf = (v: number | undefined): number => Math.max(0, Math.min(SCALE_TOP, Math.round(v ?? 0)));

// ------------------------------------------------------------------ the picture

const SVG = 'http://www.w3.org/2000/svg';
const hint = (key: string): string => paramHint('quant', `scales.${key}`) ?? '';

/** the scale on a circle, one turn per period, the root at the top: a dot per note labelled with its cents (and its
 *  ratio when near a simple one), faint marks every 100 cents, the period named in the middle. `on` the note lit,
 *  `pick` a click on a note (null: none) */
export function scaleWheel(s: Scale, on: number, pick: ((i: number) => void) | null): SVGSVGElement {
  const R = 78, svg = document.createElementNS(SVG, 'svg');
  svg.setAttribute('class', 'qs-wheel');
  svg.setAttribute('role', 'img');
  svg.setAttribute('aria-label', `${notesText(s.notes.length)} per ${periodLabel(s.period)}`);
  const el = (tag: string, attrs: Record<string, string | number>, parent: Element = svg): SVGElement => {
    const e = document.createElementNS(SVG, tag);
    for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, String(v));
    parent.append(e);
    return e;
  };
  const ang = (c: number): number => (c / s.period) * 2 * Math.PI - Math.PI / 2;
  const at = (c: number, r: number): [number, number] => [r * Math.cos(ang(c)), r * Math.sin(ang(c))];
  el('circle', { r: R, class: 'qs-ring' });
  if (s.period / 100 <= 96) for (let c = 100; c < s.period - 1e-6; c += 100) {
    const [x1, y1] = at(c, R - 4), [x2, y2] = at(c, R);
    el('line', { x1, y1, x2, y2, class: 'qs-grid' });
  }
  // where the period closes the circle: a mark across the ring at the top
  el('line', { x1: 0, y1: -R - 7, x2: 0, y2: -R + 7, class: 'qs-seam' });
  // the period, named in the middle
  const mid = el('text', { class: 'qs-mid', 'text-anchor': 'middle' });
  const per = periodLabel(s.period), ratio = ratioText(s.period);
  const sub = per.endsWith(' ct') ? ratio : `${centsText(s.period)} ct${ratio ? `, ${ratio}` : ''}`;
  for (const [text, cls, dy] of [['repeats every', 'qs-mid-k', -14], [per, 'qs-mid-v', 15], [sub, 'qs-mid-k', 13]] as const) {
    const ts = el('tspan', { x: 0, dy, class: cls }, mid);
    ts.textContent = text;
  }
  // the labels: outside the ring, in the first lane round it where they clear the ones placed already (only the ring's
  // own lane when the scale has more than 48 notes); a label that clears none is left out, its note still a dot with its
  // hover text and a row of the list. The dots shrink to the room between notes
  const many = s.notes.length > 12, lanes = s.notes.length > 48 ? 0 : 4;
  const dotR = Math.min(4.5, Math.max(1.5, ((Math.PI * R) / s.notes.length) * 0.75));
  const boxes: { x: number; y: number; w: number; h: number }[] = [];
  const hits = (b: { x: number; y: number; w: number; h: number }): boolean =>
    boxes.some((o) => b.x < o.x + o.w + 2 && o.x < b.x + b.w + 2 && b.y < o.y + o.h + 1 && o.y < b.y + b.h + 1);
  let minX = -R - 10, maxX = R + 10, minY = -R - 10, maxY = R + 10;
  s.notes.forEach((c, i) => {
    const cents = many ? String(Math.round(c)) : String(Math.round(c * 10) / 10);
    const rt = many ? '' : ratioText(c);
    const w = Math.max(cents.length * 5.9, rt.length * 5.1), h = rt ? 21 : 11;
    const cos = Math.cos(ang(c)), sin = Math.sin(ang(c));
    const box = (r: number): { x: number; y: number; w: number; h: number } => {
      const px = r * cos, py = r * sin;
      return { x: cos > 0.3 ? px : cos < -0.3 ? px - w : px - w / 2, y: sin > 0.3 ? py : sin < -0.3 ? py - h : py - h / 2, w, h };
    };
    // a label in lane L hangs on a leader line from the ring: neither may cross a label or a leader placed already
    const lead = (l: number): { x: number; y: number; w: number; h: number }[] =>
      Array.from({ length: l * 5 }, (_, k) => ({ x: (R + 8 + k * 4) * cos - 0.5, y: (R + 8 + k * 4) * sin - 0.5, w: 1, h: 1 }));
    const clear = (l: number): boolean => !hits(box(R + 11 + l * 20)) && !lead(l).some(hits);
    let lane = 0;
    while (lane < lanes && !clear(lane)) lane++;
    const labelled = clear(lane), b = box(R + 11 + lane * 20);
    if (labelled) {
      boxes.push(b, ...lead(lane));
      minX = Math.min(minX, b.x); maxX = Math.max(maxX, b.x + b.w); minY = Math.min(minY, b.y); maxY = Math.max(maxY, b.y + b.h);
    }
    const g = el('g', { class: `qs-n${c === 0 ? ' root' : ''}${i === on ? ' on' : ''}`, 'data-i': i });
    if (labelled && lane) {
      const [x1, y1] = at(c, R + 6), [x2, y2] = at(c, R + 8 + lane * 20);
      el('line', { x1, y1, x2, y2, class: 'qs-lead' }, g);
    }
    const [dx, dy] = at(c, R);
    el('circle', { cx: dx, cy: dy, r: dotR, class: 'qs-dot', ...(dotR < 3 ? { style: 'stroke-width: .5px' } : {}) }, g);
    if (labelled) {
      const t = el('text', { class: 'qs-lab' }, g);
      const tx = b.x + (cos > 0.3 ? 0 : cos < -0.3 ? b.w : b.w / 2);
      t.setAttribute('text-anchor', cos > 0.3 ? 'start' : cos < -0.3 ? 'end' : 'middle');
      const c1 = el('tspan', { x: tx, y: b.y + 9, class: 'qs-lab-c' }, t);
      c1.textContent = cents;
      if (rt) {
        const c2 = el('tspan', { x: tx, y: b.y + 19.5, class: 'qs-lab-r' }, t);
        c2.textContent = rt;
      }
    }
    const title = el('title', {}, g);
    title.textContent = `Note ${i + 1}: ${centsText(c)} cents${ratioText(c) ? ` (${ratioText(c)})` : ''}`;
    if (pick) {
      el('circle', { cx: dx, cy: dy, r: 10, class: 'qs-hit' }, g);
      g.addEventListener('click', (e) => { e.stopPropagation(); pick(i); });
    }
  });
  const pad = 4;
  svg.setAttribute('viewBox', `${minX - pad} ${minY - pad} ${maxX - minX + 2 * pad} ${maxY - minY + 2 * pad}`);
  return svg;
}

// ------------------------------------------------------------------ the card and its panel

/** the scale panel open: whose it is, the scale choice it shows, the field to focus again after it is filled */
interface Pop {
  el: HTMLElement;
  id: number;
  shown: number;
  focus?: string;
  /** the note lit in the picture */
  on: number;
}

const tag = <K extends keyof HTMLElementTagNameMap>(name: K, cls: string, ...kids: (Node | string)[]): HTMLElementTagNameMap[K] => {
  const e = document.createElement(name);
  if (cls) e.className = cls;
  e.append(...kids);
  return e;
};
const button = (text: string, title: string, run: () => void, cls = ''): HTMLButtonElement => {
  const b = tag('button', cls, text);
  b.type = 'button';
  if (title) b.title = title;
  b.addEventListener('click', (e) => { e.stopPropagation(); run(); });
  return b;
};
/** run fn after the event that asked for it has finished (a Tab's focus move lands first, so the panel filled again
 *  can focus the field the Tab went to) */
const soon = (fn: () => void): void => { setTimeout(fn, 0); };

export class ScaleCard {
  private redrawTimer = 0;
  private pop: Pop | null = null;
  private fillQueued = false;

  constructor(private host: ScaleHost) {}

  /** a Scala file read into module m's custom scale (or the patch's first free one, picked), or why it cannot be: all
   *  four set, or more notes than the pool has free for it */
  importScala(m: ModuleInst, text: string, file: string): void {
    const shown = choiceOf(m.params.scale);
    const t = shown >= SCALE_BUILTIN && shown < SCALE_ADAPT ? shown - SCALE_BUILTIN : freeScale(this.host.scales());
    if (t < 0) return this.host.say('All four custom scales are set: pick one in the scale row, or clear one first');
    const r = parseScala(text, file, scaleRoom(this.host.scales(), t));
    if (!r.ok) return this.host.say(`${file}: ${r.error}`);
    this.host.setScales(withScale(this.host.scales(), t, r.scale), { id: m.id, scale: SCALE_BUILTIN + t });
    const folded = r.folded ? `; ${r.folded} pitch${r.folded > 1 ? 'es' : ''} outside the period moved into it or merged` : '';
    this.host.say(`Custom ${t + 1}: ${r.scale.name ?? file}, ${notesText(r.scale.notes.length)} per ${periodLabel(r.scale.period)}${folded}`);
  }

  /** a .scl file dropped onto Quantizer card `card` imports it */
  dropOnto(card: HTMLElement, m: ModuleInst): void {
    card.addEventListener('dragover', (e) => {
      if (!e.dataTransfer?.types.includes('Files')) return;
      e.preventDefault();
      e.dataTransfer.dropEffect = 'copy';
      card.classList.add('syx-over');
    });
    card.addEventListener('dragleave', (e) => {
      if (!(e.relatedTarget instanceof Node && card.contains(e.relatedTarget))) card.classList.remove('syx-over');
    });
    card.addEventListener('drop', async (e) => {
      const f = e.dataTransfer?.files[0];
      card.classList.remove('syx-over');
      if (!f) return;
      e.preventDefault();
      e.stopPropagation();
      this.importScala(this.host.module(m.id) ?? m, await f.text(), f.name);
    });
  }

  /** the view under Quantizer module `m`'s rows, made again at every redraw: the scale's name and note count, and "Edit
   *  scale…". `update` follows the scale row (the value it shows: a modulated one too), whatever moved it, audio on or
   *  off; the open panel follows the row's own value */
  element(m: ModuleInst): { el: HTMLElement; update: (values: Record<string, number> | null) => boolean } {
    const sum = tag('p', 'qs-sum');
    const edit = button('Edit scale…', 'Open the scale: its notes on a circle, and a field for each to retune it', () => this.toggle(m.id), 'qs-edit');
    edit.dataset.mod = String(m.id);
    edit.setAttribute('aria-haspopup', 'dialog');
    edit.setAttribute('aria-expanded', String(this.pop?.id === m.id));
    const root = tag('div', 'qs', sum, edit);
    for (const ev of ['pointerdown', 'dblclick'] as const) edit.addEventListener(ev, (e) => e.stopPropagation());
    let drawn = -1;
    const draw = (k: number): void => {
      drawn = k;
      const s = scaleSummary(k, this.host.scales());
      sum.replaceChildren(tag('strong', '', s.name), ', ', tag('span', '', s.count), ...(s.over ? [tag('small', 'qs-over', s.over)] : []));
      sum.title = s.full;
    };
    draw(choiceOf(m.params.scale));
    if (this.pop?.id === m.id) this.fillSoon();
    const update = (values: Record<string, number> | null): boolean => {
      const k = choiceOf(values?.scale ?? m.params.scale);
      if (k !== drawn) {
        const h = root.offsetHeight;
        draw(k);
        if (root.isConnected && root.offsetHeight !== h) {   // (a name on two lines: the card is laid out again)
          clearTimeout(this.redrawTimer);
          this.redrawTimer = window.setTimeout(() => this.host.redraw(), 120);
        }
      }
      if (this.pop?.id === m.id && this.pop.shown !== choiceOf(m.params.scale)) this.fill();
      return false;
    };
    return { el: root, update };
  }

  /** the "Edit scale…" button of module id's card on the page now */
  private anchorOf(id: number): HTMLElement | null {
    return document.querySelector<HTMLElement>(`.qs-edit[data-mod="${id}"]`);
  }

  /** open module id's scale panel (whatever else was open closes); open on it already: close it */
  toggle(id: number): void {
    if (this.pop?.id === id && floatOpen(this.pop)) return closeFloat(true, this.pop);
    const el = tag('div', 'routing-controls qs-panel');
    el.setAttribute('role', 'dialog');
    el.addEventListener('keydown', (e) => { if (e.key !== 'Escape') e.stopPropagation(); });
    el.addEventListener('pointerdown', (e) => e.stopPropagation());
    const pop: Pop = { el, id, shown: -1, on: -1 };
    el.addEventListener('focusin', (e) => {
      const f = (e.target as HTMLElement).dataset?.f;
      pop.focus = f;
      if (f?.startsWith('n')) this.light(Number(f.slice(1)));
    });
    el.addEventListener('focusout', (e) => { if (e.relatedTarget instanceof Node && !el.contains(e.relatedTarget)) pop.focus = undefined; });
    openFloat(el, {
      owner: pop,
      anchor: () => this.anchorOf(id),
      back: this.anchorOf(id) ?? undefined,
      onClose: () => {
        if (this.pop === pop) this.pop = null;
        this.anchorOf(id)?.setAttribute('aria-expanded', 'false');
      },
      // a press on its card (the scale and root rows) leaves it open: it follows them
      keepOn: (e) => e.target instanceof Node && !!this.anchorOf(id)?.closest('.module')?.contains(e.target),
    });
    this.pop = pop;
    this.anchorOf(id)?.setAttribute('aria-expanded', 'true');
    this.fill();
  }

  /** fill the open panel again once the redraw under way has put its card on the page */
  private fillSoon(): void {
    if (this.fillQueued) return;
    this.fillQueued = true;
    queueMicrotask(() => {
      this.fillQueued = false;
      this.fill();
    });
  }

  /** light note i in the open panel's picture and list */
  private light(i: number): void {
    const pop = this.pop;
    if (!pop) return;
    pop.on = i;
    for (const g of pop.el.querySelectorAll('.qs-n')) g.classList.toggle('on', Number(g.getAttribute('data-i')) === i);
    for (const li of pop.el.querySelectorAll<HTMLElement>('.qs-notes > li')) li.classList.toggle('on', Number(li.dataset.i) === i);
  }

  /** the open panel filled for its module's scale now, placed beside its card, the field that had the focus focused again */
  private fill(): void {
    const pop = this.pop;
    if (!pop) return;
    const m = this.host.module(pop.id);
    const anchor = this.anchorOf(pop.id);
    if (!m || !anchor) return closeFloat(false, pop);
    const k = choiceOf(m.params.scale);
    if (k !== pop.shown) pop.on = -1;
    pop.shown = k;
    pop.el.replaceChildren(...this.content(m, k, pop));
    // every control keyed by its place, so the one a Tab or a click went to has the focus again in the new content
    pop.el.querySelectorAll<HTMLElement>('button, select, input:not([type=file])').forEach((e, i) => { e.dataset.f ??= `c${i}`; });
    pop.el.setAttribute('aria-label', `Scale of the Quantizer: ${scaleSummary(k, this.host.scales()).full}`);
    this.place(pop.el, anchor);
    const f = pop.focus && pop.el.querySelector<HTMLInputElement>(`[data-f="${pop.focus}"]`);
    if (f && (!document.activeElement || document.activeElement === document.body || !document.activeElement.isConnected)) {
      f.focus();
      if (f instanceof HTMLInputElement) f.select();
    }
  }

  /** beside the card (right, else left), its top at the card's; below it when neither side has room; inside the window */
  private place(el: HTMLElement, anchor: HTMLElement): void {
    const card = (anchor.closest('.module') ?? anchor).getBoundingClientRect();
    const r = el.getBoundingClientRect();
    const gap = 10, margin = 12, W = window.innerWidth, H = window.innerHeight;
    let left = card.right + gap, top = card.top;
    if (left + r.width > W - margin) left = card.left - gap - r.width;
    if (left < margin) {
      left = Math.max(margin, Math.min(card.left, W - r.width - margin));
      top = card.bottom + gap;
    }
    el.style.left = `${Math.round(left)}px`;
    el.style.top = `${Math.round(Math.max(margin, Math.min(top, H - r.height - margin)))}px`;
  }

  /** the panel's content for module m on scale choice k */
  private content(m: ModuleInst, k: number, pop: Pop): HTMLElement[] {
    const file = document.createElement('input');
    file.type = 'file';
    file.accept = '.scl,text/plain';
    file.hidden = true;
    file.addEventListener('change', async () => {
      const f = file.files?.[0];
      file.value = '';
      if (f) this.importScala(this.host.module(m.id) ?? m, await f.text(), f.name);
    });
    const importButton = button('Import .scl…', hint('import'), () => file.click());
    const head = (title: string, scope: string): HTMLElement =>
      tag('div', 'qs-head', tag('strong', '', title), tag('span', '', scope), closeButton('the scale'));
    const label = (text: string, sub = ''): HTMLElement => tag('div', 'qs-label', text, ...(sub ? [tag('span', '', sub)] : []));

    if (k >= SCALE_ADAPT) {   // (#1834: nothing to edit; what it does, and that it overrides the global tuning)
      const anchored = k > SCALE_ADAPT;
      return [
        head(adaptName(k), 'adaptive scale'),
        tag('div', 'qs-foot',
          tag('p', 'qs-note', `Every semitone, each tuned pure to the chord that sounds on the FM-1 or in this browser (major, minor, sevenths, diminished, suspended). ${anchored ? 'Anchored on the root: the root never moves, and the other notes take the just place the chord needs.' : 'Zero-sum: the chord\'s notes average to equal temperament, so nothing drifts.'} When the chord changes, held notes glide to it.`),
          tag('p', 'qs-note', `${ADAPT_OVERRIDE}: the FM-1's TUNING and a tuning it receives apply everywhere else.`),
          tag('div', 'qs-actions', importButton, file)),
      ];
    }
    if (k < SCALE_BUILTIN) {
      const s = builtinScale(k);
      const t = freeScale(this.host.scales());
      const fits = t >= 0 && s.notes.length <= scaleRoom(this.host.scales(), t);
      const copy = button(t < 0 ? 'Edit as custom' : `Edit as custom ${t + 1}`, t < 0 ? 'All four custom scales are set: clear one first' : fits ? hint('custom') : poolFull(s.notes.length, scaleRoom(this.host.scales(), t)), () => {
        const free = freeScale(this.host.scales());
        if (free < 0) return this.host.say('All four custom scales are set: pick one in the scale row, or clear one first');
        const room = scaleRoom(this.host.scales(), free);
        if (s.notes.length > room) return this.host.say(poolFull(s.notes.length, room));
        this.host.setScales(withScale(this.host.scales(), free, s), { id: m.id, scale: SCALE_BUILTIN + free });
        this.host.say(`Custom ${free + 1}: ${builtinName(k)}'s notes, to edit`);
      }, 'qs-primary');
      copy.disabled = !fits;
      const rows = s.notes.map((c, i) => this.noteRow(i, tag('span', 'qs-c', centsText(c)), null, ratioText(c)));
      return [
        head(builtinName(k), 'built-in scale'),
        tag('div', 'qs-body', scaleWheel(s, pop.on, (i) => this.light(i)),
          tag('div', 'qs-side', label('Notes', 'cents above the root'), tag('ol', rows.length > 8 ? 'qs-notes long' : 'qs-notes', ...rows), this.pool(-1))),
        tag('div', 'qs-foot',
          tag('p', 'qs-note', 'A built-in scale stays as it is. To change it, edit a copy: it becomes one of the patch\'s four custom scales.'),
          tag('div', 'qs-actions', copy, importButton, file)),
      ];
    }

    const t = k - SCALE_BUILTIN;
    const cur = (): Scale | undefined => this.host.scales()?.[t];
    const put = (x: Scale): void => this.host.setScales(withScale(this.host.scales(), t, x));
    const fill = document.createElement('select');
    fill.className = 'qs-fill';
    fill.title = hint('fill');
    fill.setAttribute('aria-label', 'Fill with a built-in scale');
    fill.append(new Option('Fill from a built-in scale…', ''), ...BUILTIN_SCALES.map((_, i) => new Option(builtinName(i), String(i))));
    fill.addEventListener('change', () => {
      if (fill.value === '') return;
      const from = builtinScale(Number(fill.value));
      const room = scaleRoom(this.host.scales(), t);
      if (from.notes.length > room) {
        fill.value = '';
        return this.host.say(poolFull(from.notes.length, room));
      }
      const name = cur()?.name;
      pop.on = -1;
      put(name ? { ...from, name } : from);
    });
    const title = `Custom ${t + 1}`, scope = 'custom scale of this patch';
    const scale = cur();
    if (!scale?.notes.length) {
      return [
        head(title, scope),
        tag('div', 'qs-empty',
          tag('p', '', `${title} has no notes yet, so a Quantizer set to it plays every semitone.`),
          tag('p', '', 'Fill it from a built-in scale, import a Scala file, or start from the root and add notes.'),
          this.pool(t)),
        tag('div', 'qs-foot', tag('div', 'qs-actions', fill, importButton,
          button('Start from the root', 'One note, the root, repeating every octave: add notes from there', () => {
            if (scaleRoom(this.host.scales(), t) < 1) return this.host.say(poolFull(1, 0));
            pop.focus = 'n0';
            put({ period: 1200, notes: [0] });
          }), file)),
      ];
    }

    /** a field that takes cents or a ratio; `set` gets the cents (after the event, see `soon`), or the field goes back */
    const pitchField = (now: number, key: string, aria: string, title: string, set: (c: number, f: HTMLInputElement) => void): HTMLInputElement => {
      const f = document.createElement('input');
      f.type = 'text';
      f.inputMode = 'decimal';
      f.spellcheck = false;
      f.autocomplete = 'off';
      f.value = centsText(now);
      f.title = title;
      f.dataset.f = key;
      f.setAttribute('aria-label', aria);
      f.addEventListener('change', () => {
        const c = parsePitch(f.value, 'cents');
        if (c === null || !Number.isFinite(c)) {
          this.host.say(`“${f.value}” is not a pitch: write cents (701.96) or a ratio (3/2)`);
          f.value = centsText(now);
          return;
        }
        soon(() => set(Math.round(c * 100) / 100, f));
      });
      return f;
    };
    const rows = scale.notes.map((c, i) => {
      const field = pitchField(c, `n${i}`, `Note ${i + 1}, cents or a ratio`, hint('note'), (v, f) => {
        const s = cur();
        const at = s?.notes.indexOf(c) ?? -1;
        if (!s || at < 0) return;
        if (v < 0 || v >= s.period) {
          f.value = centsText(c);
          return this.host.say(`A note sits from 0 up to the period, under ${centsText(s.period)} cents`);
        }
        if (v !== c && s.notes.includes(v)) {
          f.value = centsText(c);
          return this.host.say(`Note ${s.notes.indexOf(v) + 1} is already at ${centsText(v)} cents`);
        }
        const notes = s.notes.map((x, j) => (j === at ? v : x));
        if (document.activeElement === f) pop.focus = `n${notes.filter((x) => x < v).length}`;   // (Enter: the note it became)
        put({ ...s, notes });
      });
      const del = button('×', 'Remove this note', () => {
        const s = cur();
        if (!s) return;
        if (s.notes.length < 2) return this.host.say('A scale keeps at least one note: Clear unsets it');
        pop.on = -1;
        put({ ...s, notes: s.notes.filter((x) => x !== c) });
      }, 'qs-del');
      del.setAttribute('aria-label', `Remove note ${i + 1}`);
      del.disabled = scale.notes.length < 2;
      return this.noteRow(i, field, del, ratioText(c));
    });
    const full = scaleNotesUsed(this.host.scales()) >= SCALE_POOL;
    const add = button('+ Add note', full ? poolFull(1, 0) : hint('add'), () => {
      const s = cur();
      if (!s) return;
      if (scaleNotesUsed(this.host.scales()) >= SCALE_POOL) return this.host.say(poolFull(1, 0));
      const after = pop.on >= 0 && pop.on < s.notes.length ? pop.on : s.notes.length - 1;
      const c = noteAfter(s, after);
      if (s.notes.includes(c)) return this.host.say('There is no room for a note there: retune one first');
      const at = s.notes.filter((x) => x < c).length;
      pop.focus = `n${at}`;
      pop.on = at;
      put({ ...s, notes: [...s.notes, c] });
    }, 'qs-add');
    add.disabled = full;
    const period = pitchField(scale.period, 'period', 'Period, cents or a ratio', hint('period'), (v, f) => {
      const s = cur();
      if (!s) return;
      if (!(v > 0) || v > SCALE_PERIOD_MAX) {
        f.value = centsText(s.period);
        return this.host.say(`A period runs from above 0 up to ${SCALE_PERIOD_MAX} cents (eight octaves)`);
      }
      const dropped = s.notes.filter((x) => x >= v).length;
      if (dropped >= s.notes.length) {
        f.value = centsText(s.period);
        return this.host.say('Every note would be past that period: lower the notes first');
      }
      put({ ...s, period: v });
      if (dropped) this.host.say(`${dropped} note${dropped > 1 ? 's' : ''} past the new period dropped`);
    });
    const name = document.createElement('input');
    name.type = 'text';
    name.value = scale.name ?? '';
    name.placeholder = `Custom ${t + 1}`;
    name.maxLength = 64;
    name.title = hint('name');
    name.spellcheck = false;
    name.autocomplete = 'off';
    name.dataset.f = 'name';
    name.setAttribute('aria-label', `Custom ${t + 1}'s name`);
    name.addEventListener('change', () => soon(() => {
      const s = cur();
      if (!s) return;
      const n = name.value.trim();
      const { name: _old, ...rest } = s;
      put(n ? { ...rest, name: n } : rest);
    }));
    const clear = button('Clear', hint('clear'), () => { pop.on = -1; put({ period: 1200, notes: [] }); }, 'qs-clear');
    const field = (text: string, ...kids: Node[]): HTMLLabelElement => tag('label', 'qs-field', tag('span', 'qs-label', text), ...kids);
    return [
      head(title, scope),
      tag('div', 'qs-body', scaleWheel(scale, pop.on, (i) => {
        pop.el.querySelector<HTMLInputElement>(`[data-f="n${i}"]`)?.focus();
        this.light(i);
      }),
      tag('div', 'qs-side', label('Notes', 'cents, or a ratio such as 5/4'), tag('ol', rows.length > 8 ? 'qs-notes long' : 'qs-notes', ...rows), add, this.pool(t))),
      tag('div', 'qs-foot',
        tag('div', 'qs-fields',
          field('Period', tag('span', 'qs-unit', period, 'ct', ...(periodLabel(scale.period).endsWith(' ct') ? [] : [tag('span', 'qs-per', periodLabel(scale.period))]))),
          field('Name', name)),
        tag('div', 'qs-actions', fill, importButton, clear, file)),
    ];
  }

  /** the pool line: how many of the SCALE_POOL notes the patch's custom scales use, and how many of them the scales
   *  other than custom scale t use (-1: a built-in scale is shown) */
  private pool(t: number): HTMLElement {
    const scales = this.host.scales(), used = scaleNotesUsed(scales), others = scaleNotesUsed(scales, t);
    const rest = t < 0 ? (used ? ' by the custom scales' : '') : others && others !== used ? `, ${others} by the other custom scales` : '';
    const p = tag('p', used >= SCALE_POOL ? 'qs-pool full' : 'qs-pool', tag('strong', '', String(used)), ` of ${SCALE_POOL} notes used${rest}`);
    p.title = `The patch's four custom scales share ${SCALE_POOL} notes. One scale may use all of them.`;
    return p;
  }

  /** a row of the note list: its number, its pitch (a field, or the cents of a built-in scale), its ratio, × */
  private noteRow(i: number, pitch: HTMLElement, del: HTMLButtonElement | null, ratio: string): HTMLLIElement {
    const li = tag('li', i === this.pop?.on ? 'on' : '', tag('span', 'qs-i', String(i + 1)), pitch, tag('span', 'qs-r', ratio));
    if (del) li.append(del);
    li.dataset.i = String(i);
    return li;
  }
}
