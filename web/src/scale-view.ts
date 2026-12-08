// SPDX-License-Identifier: GPL-3.0-only
// The Quantizer card's scale view (#1710). Its scale's notes drawn on one period, as a line with a mark per note, spaced by
// their cents. On a built-in scale: "Edit as custom" copies its notes into the patch's first free custom scale and picks
// it. On a custom scale: a click on a note picks it to retune (cents, or a ratio such as 3/2) or remove (×); + adds a note
// halfway to the next; the period and name are fields; "Fill…" copies a built-in scale. "Import .scl…" (or a .scl file
// dropped onto the card) reads a Scala file into the custom scale shown, or into the first free one. Every edit is one
// undoable change of Patch.scales (ScaleHost.setScales); the patch keeps the scales, the FM-1 plays them.
import { paramHint } from './labels';
import type { ModuleInst } from './patch';
import {
  BUILTIN_SCALES, builtinScale, fixScales, parsePitch, parseScala, SCALE_BUILTIN, SCALE_CUSTOM_MAX, SCALE_NOTES_MAX, SCALE_PERIOD_MAX, type Scale,
} from './scales';

export interface ScaleHost {
  /** the patch's custom scales */
  scales(): readonly Scale[] | undefined;
  /** the patch's scales become `s` (and module `pick.id`'s scale row `pick.scale`): one undoable change */
  setScales(s: Scale[] | undefined, pick?: { id: number; scale: number }): void;
  say(msg: string): void;
  /** draw the canvas again (the card's view changed size) */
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

/** cents as the card shows them: at most two decimals, no trailing zeros */
const centsText = (c: number): string => String(Math.round(c * 100) / 100);
/** a period's usual name */
const periodName = (c: number): string => (c === 1200 ? 'octave' : Math.abs(c - 1901.96) < 0.01 ? 'tritave' : '');

// ------------------------------------------------------------------ drawing

const SVG = 'http://www.w3.org/2000/svg';
const hint = (key: string): string => paramHint('quant', `scales.${key}`) ?? '';

/** the scale's notes on its period: a line, a mark per note (the picked one lit), the period's end as the next root */
function line(s: Scale, sel: number, pick: ((i: number) => void) | null): SVGSVGElement {
  const w = 200, h = 18, x = (c: number): number => 4 + (c / s.period) * (w - 8);
  const svg = document.createElementNS(SVG, 'svg');
  svg.setAttribute('viewBox', `0 0 ${w} ${h}`);
  svg.setAttribute('class', 'qs-line');
  svg.setAttribute('preserveAspectRatio', 'none');
  const el = (tag: string, attrs: Record<string, string | number>): SVGElement => {
    const e = document.createElementNS(SVG, tag);
    for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, String(v));
    svg.append(e);
    return e;
  };
  el('line', { x1: x(0), x2: x(s.period), y1: h / 2, y2: h / 2, class: 'qs-axis' });
  el('line', { x1: x(s.period), x2: x(s.period), y1: 3, y2: h - 3, class: 'qs-end' });
  s.notes.forEach((c, i) => {
    const m = el('line', { x1: x(c), x2: x(c), y1: 2, y2: h - 2, class: `qs-note${i === sel ? ' sel' : ''}${c === 0 ? ' root' : ''}` });
    const t = document.createElementNS(SVG, 'title');
    t.textContent = `${i + 1}: ${centsText(c)} cents`;
    m.append(t);
    if (pick) {
      const hit = el('rect', { x: x(c) - 4, y: 0, width: 8, height: h, class: 'qs-hit' });
      hit.addEventListener('click', (e) => { e.stopPropagation(); pick(i); });
    }
  });
  return svg;
}

interface ViewState {
  /** the picked note of the custom scale shown (-1 none) */
  sel: number;
}

export class ScaleCard {
  private states = new Map<number, ViewState>();
  private redrawTimer = 0;

  constructor(private host: ScaleHost) {}

  private state(id: number): ViewState {
    let s = this.states.get(id);
    if (!s) this.states.set(id, (s = { sel: -1 }));
    return s;
  }

  /** the scale choice module m plays now */
  private shownOf(m: ModuleInst): number {
    return Math.max(0, Math.min(SCALE_BUILTIN + SCALE_CUSTOM_MAX - 1, Math.round(m.params.scale ?? 0)));
  }

  /** a Scala file read into module m's custom scale (or the patch's first free one, picked), or why it cannot be */
  importScala(m: ModuleInst, text: string, file: string): void {
    const r = parseScala(text, file);
    if (!r.ok) return this.host.say(`${file}: ${r.error}`);
    const shown = this.shownOf(m);
    const t = shown >= SCALE_BUILTIN ? shown - SCALE_BUILTIN : freeScale(this.host.scales());
    if (t < 0) return this.host.say('All four custom scales are set: pick one in the scale row, or clear one first');
    this.state(m.id).sel = -1;
    this.host.setScales(withScale(this.host.scales(), t, r.scale), { id: m.id, scale: SCALE_BUILTIN + t });
    const folded = r.folded ? `; ${r.folded} pitch${r.folded > 1 ? 'es' : ''} outside the period moved into it or merged` : '';
    this.host.say(`custom ${t + 1}: ${r.scale.name ?? file}, ${r.scale.notes.length} note${r.scale.notes.length > 1 ? 's' : ''} per ${periodName(r.scale.period) || `${centsText(r.scale.period)} cents`}${folded}`);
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
      this.importScala(m, await f.text(), f.name);
    });
  }

  /** the view for Quantizer module `m`'s card, made again at every rebuild; `update` follows its scale row (a move to
   *  another scale draws the canvas again) */
  element(m: ModuleInst): { el: HTMLElement; update: (values: Record<string, number> | null) => boolean } {
    const s = this.state(m.id);
    const shown = this.shownOf(m);
    const root = document.createElement('div');
    root.className = 'wt qs';
    for (const ev of ['pointerdown', 'dblclick', 'wheel'] as const) root.addEventListener(ev, (e) => { if (e.target !== root) e.stopPropagation(); }, { passive: true });
    root.addEventListener('keydown', (e) => { if (e.key !== 'Escape' && !((e.metaKey || e.ctrlKey) && /^[zy]$/i.test(e.key))) e.stopPropagation(); });
    const button = (text: string, title: string, run: () => void, cls = ''): HTMLButtonElement => {
      const b = document.createElement('button');
      b.type = 'button';
      b.textContent = text;
      b.title = title;
      if (cls) b.className = cls;
      b.addEventListener('click', (e) => { e.stopPropagation(); run(); });
      return b;
    };
    const div = (cls: string, ...kids: (Node | string)[]): HTMLElement => {
      const e = document.createElement('div');
      e.className = cls;
      e.append(...kids);
      return e;
    };
    /** a text field that takes cents or a ratio; `set` gets the cents, or the field goes back to `now` */
    const pitchField = (now: number, label: string, title: string, set: (c: number) => void): HTMLInputElement => {
      const f = document.createElement('input');
      f.type = 'text';
      f.inputMode = 'decimal';
      f.value = centsText(now);
      f.title = title;
      f.setAttribute('aria-label', label);
      f.addEventListener('change', () => {
        const c = parsePitch(f.value, 'cents');
        if (c === null || !Number.isFinite(c)) {
          this.host.say(`“${f.value}” is not a pitch: write cents (701.96) or a ratio (3/2)`);
          f.value = centsText(now);
          return;
        }
        set(c);
      });
      return f;
    };
    const file = document.createElement('input');
    file.type = 'file';
    file.accept = '.scl,text/plain';
    file.hidden = true;
    file.addEventListener('change', async () => {
      const f = file.files?.[0];
      file.value = '';
      if (f) this.importScala(m, await f.text(), f.name);
    });
    const importButton = button('Import .scl…', hint('import'), () => file.click());
    const small = (text: string): HTMLElement => {
      const e = document.createElement('small');
      e.textContent = text;
      return e;
    };
    const perText = (x: Scale): string => periodName(x.period) || `${centsText(x.period)} ct`;

    if (shown < SCALE_BUILTIN) {
      const b = builtinScale(shown);
      const make = button('Edit as custom', hint('custom'), () => {
        const t = freeScale(this.host.scales());
        if (t < 0) return this.host.say('All four custom scales are set: pick one in the scale row, or clear one first');
        this.host.setScales(withScale(this.host.scales(), t, b), { id: m.id, scale: SCALE_BUILTIN + t });
        this.host.say(`custom ${t + 1}: ${BUILTIN_SCALES[shown].name}'s notes`);
      });
      root.append(div('wt-head', div('wt-title', BUILTIN_SCALES[shown].name, small(` · ${b.notes.length} per ${perText(b)}`)), make, importButton, file), line(b, -1, null));
    } else {
      const t = shown - SCALE_BUILTIN;
      const scale = this.host.scales()?.[t];
      const set = (x: Scale): void => this.host.setScales(withScale(this.host.scales(), t, x));
      const fill = document.createElement('select');
      fill.title = hint('fill');
      fill.append(new Option('Fill…', ''), ...BUILTIN_SCALES.map((x, i) => new Option(x.name, String(i))));
      fill.addEventListener('change', () => {
        if (fill.value === '') return;
        s.sel = -1;
        set(builtinScale(Number(fill.value)));
      });
      if (!scale?.notes.length) {
        root.append(div('wt-head', div('wt-title', `custom ${t + 1}`, small(' · not set: plays chromatic')), fill, importButton, file));
      } else {
        if (s.sel >= scale.notes.length) s.sel = scale.notes.length - 1;
        const title = div('wt-title', `custom ${t + 1}`, small(` · ${scale.name ? `${scale.name} · ` : ''}${scale.notes.length} per ${perText(scale)}`));
        title.title = scale.name ?? '';
        root.append(div('wt-head', title, fill, importButton,
          button('Clear', hint('clear'), () => { s.sel = -1; this.host.setScales(withScale(this.host.scales(), t, { period: 1200, notes: [] })); }), file));
        root.append(line(scale, s.sel, (i) => { s.sel = s.sel === i ? -1 : i; this.host.redraw(); }));
        const chips = div('qs-notes', ...scale.notes.map((c, i) => button(centsText(c), `${i + 1}: ${centsText(c)} cents. Click to pick`, () => {
          s.sel = s.sel === i ? -1 : i;
          this.host.redraw();
        }, 'qs-chip' + (i === s.sel ? ' sel' : ''))));
        if (scale.notes.length < SCALE_NOTES_MAX) chips.append(button('+', hint('add'), () => {
          const c = noteAfter(scale, s.sel);
          s.sel = scale.notes.filter((x) => x < c).length;
          set({ ...scale, notes: [...scale.notes, c] });
        }, 'qs-chip qs-add'));
        root.append(chips);
        if (s.sel >= 0) {
          const i = s.sel;
          const lab = document.createElement('label');
          lab.className = 'wt-f';
          lab.append(`note ${i + 1}`, pitchField(scale.notes[i], `note ${i + 1}, cents`, hint('note'), (c) => {
            const v = Math.round(c * 100) / 100;
            if (v < 0 || v >= scale.period) return this.host.say(`A note sits from 0 up to the period, under ${centsText(scale.period)} cents`);
            const notes = scale.notes.map((x, k) => (k === i ? v : x));
            s.sel = notes.filter((x) => x < v).length;
            set({ ...scale, notes });
          }), 'ct');
          root.append(div('wt-tools', lab,
            button('×', 'Remove this note from the scale', () => {
              if (scale.notes.length < 2) return this.host.say('A scale keeps at least one note: Clear unsets it');
              s.sel = Math.min(i, scale.notes.length - 2);
              set({ ...scale, notes: scale.notes.filter((_, k) => k !== i) });
            })));
        }
        const per = document.createElement('label');
        per.className = 'wt-f';
        per.append('period', pitchField(scale.period, 'period, cents', hint('period'), (c) => {
          const v = Math.round(c * 100) / 100;
          if (!(v > 0) || v > SCALE_PERIOD_MAX) return this.host.say(`A period runs from above 0 up to ${SCALE_PERIOD_MAX} cents (eight octaves)`);
          const dropped = scale.notes.filter((x) => x >= v).length;
          if (dropped >= scale.notes.length) return this.host.say('Every note would be past that period: lower the notes first');
          set({ ...scale, period: v });
          if (dropped) this.host.say(`${dropped} note${dropped > 1 ? 's' : ''} past the new period dropped`);
        }), 'ct');
        const name = document.createElement('input');
        name.type = 'text';
        name.value = scale.name ?? '';
        name.placeholder = 'name';
        name.maxLength = 64;
        name.title = hint('name');
        name.setAttribute('aria-label', `custom ${t + 1}'s name`);
        name.className = 'qs-name';
        name.addEventListener('change', () => {
          const n = name.value.trim();
          const { name: _old, ...rest } = scale;
          set(n ? { ...rest, name: n } : rest);
        });
        root.append(div('wt-tools', per, name));
      }
    }
    const update = (): boolean => {
      if (this.shownOf(m) !== shown) {
        clearTimeout(this.redrawTimer);
        this.redrawTimer = window.setTimeout(() => this.host.redraw(), 120);
      }
      return false;
    };
    return { el: root, update };
  }
}
