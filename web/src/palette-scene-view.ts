// SPDX-License-Identifier: GPL-3.0-only
// Save scene… and Edit scene… (#1481): the one dialog that makes a palette scene. Its name (SCENE n to start, up to 16
// characters, which the FM-1 shows in capitals), its position (the 8 as chips, each saying what it holds; a full one other
// than the scene's own is replaced only after a confirmation, as Replace… asks, D-1319), when it lands (at the next bar
// line, the default, or at once), and one row per device of the patch that has presets (palette-scene.ts sceneRows):
// Unchanged or one of its presets, at most SCENE_DEVS set. Save takes the answer, Escape, Cancel or a press elsewhere none.
// A popover like every other (popover.ts, D-1423), styled as Update palette's (.consolidate). The saving is palette.ts's.
import { closeFloat, openFloat } from './popover';
import type { Preset } from './device-presets';
import type { SceneRow } from './palette-scene';
import { devicePresetName, PRESET_NAME_BYTES, SCENE_DEVS } from './protocol';

/** a palette position as the dialog's chip says it: "3 · SCENE DROP", "4 · EMPTY"; `full`: it holds something */
export interface ScenePosition { text: string; full: boolean }

/** what Save takes: the name (printable, cut to 16), when it lands, the position, each device set and its preset */
export interface SceneAnswer { name: string; atOnce: boolean; pos: number; picks: { asm: number; preset: Preset }[] }

/** what the dialog says under its title */
export const SCENE_TEXT = 'A scene loads the presets picked here into its patch while it plays: no patch load, the pattern and the song go on. A device left Unchanged keeps what it plays.';

/**
 * Ask for a scene. `pos`: the position chosen to start (the scene's own when editing: `own`, which is replaced without a
 * question); `rows` the devices (their `pick` the preset each starts on). `confirm` asks before replacing another full
 * position (window.confirm by default). The answer, or null when cancelled.
 */
export function askScene(o: {
  title: string; name: string; atOnce: boolean; pos: number; own?: number; positions: readonly ScenePosition[]; rows: readonly SceneRow[];
  anchor?: HTMLElement | null; confirm?: (text: string) => boolean;
}): Promise<SceneAnswer | null> {
  return new Promise((resolve) => {
    let answer: SceneAnswer | null = null;
    let pos = o.pos;
    const form = document.createElement('form');
    form.className = 'consolidate scene-dialog';
    form.setAttribute('role', 'dialog');
    form.setAttribute('aria-label', o.title);
    const head = document.createElement('h3');
    head.className = 'consolidate-title';
    head.textContent = o.title;
    const text = document.createElement('p');
    text.className = 'consolidate-text';
    text.textContent = SCENE_TEXT;

    const field = (label: string, ...body: HTMLElement[]): HTMLElement => {
      const f = document.createElement('div');
      f.className = 'scene-field';
      const l = document.createElement('span');
      l.className = 'scene-label';
      l.textContent = label;
      f.append(l, ...body);
      return f;
    };
    const name = document.createElement('input');
    name.type = 'text';
    name.className = 'scene-name';
    name.maxLength = PRESET_NAME_BYTES;
    name.value = o.name;
    name.spellcheck = false;
    name.setAttribute('aria-label', 'Scene name');
    const caps = document.createElement('span');
    caps.className = 'consolidate-note';
    caps.textContent = 'The FM-1 shows it in capitals';

    const grid = document.createElement('div');
    grid.className = 'scene-positions';
    grid.setAttribute('role', 'radiogroup');
    grid.setAttribute('aria-label', 'Position');
    const chips = o.positions.map((p, i) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = `scene-pos${p.full ? ' full' : ''}`;
      b.setAttribute('role', 'radio');
      b.textContent = p.text;
      b.title = p.full && i !== o.own ? `${p.text}: saving here replaces it (asks first)` : p.text;
      b.onclick = () => { pos = i; refresh(); };
      return b;
    });
    grid.append(...chips);

    const when = document.createElement('div');
    when.className = 'scene-when';
    when.setAttribute('role', 'radiogroup');
    when.setAttribute('aria-label', 'When');
    const radio = (label: string, on: boolean): HTMLInputElement => {
      const l = document.createElement('label');
      const r = document.createElement('input');
      r.type = 'radio';
      r.name = 'scene-when';
      r.checked = on;
      l.append(r, ` ${label}`);
      when.append(l);
      return r;
    };
    radio('At the next bar line', !o.atOnce);
    const atOnce = radio('At once', o.atOnce);

    const count = document.createElement('span');
    count.className = 'consolidate-note scene-count';
    const list = document.createElement('div');
    list.className = 'scene-devices';
    const selects = o.rows.map((r) => {
      const row = document.createElement('label');
      row.className = 'scene-device';
      const l = document.createElement('span');
      l.textContent = r.label;
      const s = document.createElement('select');
      s.setAttribute('aria-label', r.label);
      s.append(new Option('Unchanged', ''), ...r.options.map((p, i) => new Option(p.name, String(i))));
      s.value = r.pick === null ? '' : String(r.pick);
      row.append(l, s);
      list.append(row);
      return s;
    });

    const actions = document.createElement('div');
    actions.className = 'consolidate-actions';
    const ok = document.createElement('button');
    ok.type = 'submit';
    ok.className = 'primary';
    ok.textContent = 'Save';
    const cancel = document.createElement('button');
    cancel.type = 'button';
    cancel.textContent = 'Cancel';
    cancel.onclick = () => closeFloat(true, form);
    actions.append(cancel, ok);

    const set = (): number => selects.filter((s) => s.value !== '').length;
    function refresh(): void {
      chips.forEach((b, i) => b.setAttribute('aria-checked', String(i === pos)));
      const n = set(), full = n >= SCENE_DEVS;
      count.textContent = `${n} of ${Math.min(SCENE_DEVS, o.rows.length)} set${o.rows.length > SCENE_DEVS ? ` (a scene sets ${SCENE_DEVS} devices at most)` : ''}`;
      // (at SCENE_DEVS set, a device still on Unchanged takes no preset until one goes back to Unchanged)
      for (const s of selects) for (const opt of [...s.options].slice(1)) opt.disabled = full && s.value === '';
      ok.disabled = !n || !devicePresetName(name.value);
    }
    form.onchange = refresh;
    name.oninput = refresh;
    refresh();
    form.onsubmit = (e) => {
      e.preventDefault();
      if (ok.disabled) return;
      const at = o.positions[pos];
      if (at?.full && pos !== o.own && !(o.confirm ?? ((t: string) => window.confirm(t)))(`Palette ${pos + 1} holds ${at.text.replace(/^\d+ · /, '')}. Replace it with the scene?`)) return;
      answer = {
        name: devicePresetName(name.value),
        atOnce: atOnce.checked,
        pos,
        picks: o.rows.flatMap((r, i) => (selects[i].value === '' ? [] : [{ asm: r.asm, preset: r.options[Number(selects[i].value)] }])),
      };
      closeFloat(true, form);
    };
    // Enter in the name or on a radio saves too; Enter on a button is that button's
    form.onkeydown = (e) => {
      if (e.key !== 'Enter' || e.target instanceof HTMLButtonElement || e.target instanceof HTMLSelectElement) return;
      e.preventDefault();
      form.requestSubmit();
    };
    form.append(head, text, field('Name', name, caps), field('Position', grid), field('When', when),
      field('Devices', count, ...(o.rows.length ? [list] : [])), actions);
    document.body.append(form);
    openFloat(form, { owner: form, anchor: o.anchor ?? null, back: o.anchor ?? undefined, onClose: () => resolve(answer) });
    const r = form.getBoundingClientRect();
    const a = o.anchor?.isConnected ? o.anchor.getBoundingClientRect() : null;
    const left = a ? a.right - r.width : (innerWidth - r.width) / 2;
    const top = a ? (a.bottom + 4 + r.height <= innerHeight - 8 ? a.bottom + 4 : a.top - 4 - r.height) : innerHeight / 6;
    Object.assign(form.style, { left: `${Math.max(8, Math.min(left, innerWidth - r.width - 8))}px`, top: `${Math.max(8, top)}px` });
    name.focus();
    name.select();
  });
}
