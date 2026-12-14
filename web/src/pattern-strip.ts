// SPDX-License-Identifier: GPL-3.0-only
// The pattern strip (#375): on a Steps card under its head and in the piano roll's header. ‹ P03 › steps the patch's
// pattern (track.ts SeqState.pattern: every track shows and plays its pattern of that number; while the transport runs a
// track takes it at the end of its pass, and the strip shows the one playing → the one waiting, blinking). Then this
// track's pattern: its own length, rate and swing or the track's, the SWING NOTE it plays (#1930: 16THS or 8THS, its own
// with its own swing, else the track's, which pattern 1 sets), Copy (every track's pattern to the first empty number after it,
// or one asked for, #1177), ×2 (every track's pattern twice as long, its steps repeated, D-838), ÷2 (every track's
// pattern half as long, its notes as they are, D-841), Clear (its notes go: the pattern stays, silent), Clear all (every
// pattern and song, #1178; not on the compact strip) and SONG, which opens the song drawer (song.ts). The editor owns the
// patch: the strip only reports through `ops`.
import { patternName, PATTERNS_MAX, STEPS_MAX, STEPS_RATES, SWING_LEVELS } from './track';

export interface PatternStripOps {
  /** the patch's selected pattern (0-based) and how the editor names patterns */
  pattern(): number;
  names(): '303' | undefined;
  select(p: number): void;
  /** the pattern numbers any track has (a dot on the label) */
  used(): Set<number>;
  /** this track's pattern p: has it its own (else it shows its pattern 1), its own length, rate and swing (undefined: the
   *  track's) and the SWING NOTE it plays (undefined: it cannot be set here, a macro range sets the track's swing) */
  shape(p: number): { own: boolean; len?: number; rate?: number; swing?: number; swingNote?: 8 | 16 };
  setShape(p: number, shape: { len?: number | null; rate?: number | null; swing?: number | null; swingNote?: 8 | 16 }): void;
  clear(p: number): void;
  /** copy pattern `from` of every track to `to`; the first empty number after `from` (-1: none, all 64 used) */
  copy(from: number, to: number): void;
  nextEmpty(from: number): number;
  /** double or halve the selected pattern of every track (an undo step; the editor says what it did or why not) */
  double(): void;
  halve(): void;
  /** clear every pattern of every track and every song (an undo step), and whether there is nothing to clear */
  clearAll(): void;
  empty(): boolean;
  /** open / close the song drawer, and the song that plays (0: none) */
  song(): void;
  playing(): number;
}

export interface PatternStrip {
  el: HTMLElement;
  /** the patch changed (a pattern chosen, edited, copied) */
  refresh(): void;
  /** the pattern this track plays now and the one it takes at the end of its pass (-1 none), from the engine */
  show(pat: number, queued: number): void;
}

export function patternStrip(ops: PatternStripOps, opts: { compact?: boolean } = {}): PatternStrip {
  const el = document.createElement('div');
  el.className = 'pattern-strip' + (opts.compact ? ' compact' : '');
  const btn = (text: string, cls: string, title: string, on: () => void): HTMLButtonElement => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = cls;
    b.textContent = text;
    b.title = title;
    b.onclick = (e) => {
      e.stopPropagation();
      on();
    };
    return b;
  };
  const prev = btn('‹', 'pat-step', 'the previous pattern (on the FM-1: PRESET on the SEQ page; here [ )', () => ops.select(Math.max(0, ops.pattern() - 1)));
  const next = btn('›', 'pat-step', 'the next pattern (on the FM-1: PRESET on the SEQ page; here ] )', () => ops.select(Math.min(PATTERNS_MAX - 1, ops.pattern() + 1)));
  const label = document.createElement('span');
  label.className = 'pat-name';
  const pick = document.createElement('select');
  pick.className = 'pat-pick';
  pick.title = 'the patch’s pattern: every track plays its pattern of this number (one it has not got: its first). While playing, every track takes it together when the longest track’s pass ends';
  pick.onchange = () => ops.select(Number(pick.value));
  pick.onkeydown = (e) => e.stopPropagation();
  const lenSel = document.createElement('select');
  lenSel.className = 'pat-len';
  lenSel.title = 'this pattern’s own length, or the track’s';
  lenSel.onkeydown = (e) => e.stopPropagation();
  lenSel.onchange = () => ops.setShape(ops.pattern(), { len: lenSel.value === '' ? null : Number(lenSel.value) });
  const rateSel = document.createElement('select');
  rateSel.className = 'pat-rate';
  rateSel.title = 'this pattern’s own rate, or the track’s';
  rateSel.onkeydown = (e) => e.stopPropagation();
  rateSel.onchange = () => ops.setShape(ops.pattern(), { rate: rateSel.value === '' ? null : Number(rateSel.value) });
  const swingSel = document.createElement('select');
  swingSel.className = 'pat-swing';
  swingSel.title = 'this pattern’s own swing, or the track’s (on the FM-1: K3 on the SEQ page while it plays)';
  swingSel.onkeydown = (e) => e.stopPropagation();
  swingSel.onchange = () => ops.setShape(ops.pattern(), { swing: swingSel.value === '' ? null : Number(swingSel.value) });
  const noteSel = document.createElement('select');
  noteSel.className = 'pat-note';
  noteSel.title = 'SWING NOTE: which notes the swing moves. 16THS: the 16ths between the eighths (as a TR-909). 8THS: every second eighth, and the 16ths between move with it. On pattern 1 it is the track’s; on another pattern its own, with its own swing (on the FM-1: SEQ held + K3 on the SEQ page while it plays)';
  noteSel.onkeydown = (e) => e.stopPropagation();
  noteSel.onchange = () => ops.setShape(ops.pattern(), { swingNote: noteSel.value === '8' ? 8 : 16 });
  const clear = btn('clear', 'pat-act', 'clear this track’s notes in this pattern (the pattern stays, silent; undo brings them back)', () => ops.clear(ops.pattern()));
  const double = btn('×2', 'pat-act pat-double', 'double this pattern on every track: twice as long, its steps (notes, P-locks, conditions, timing) repeated in the new half, so it plays the same twice; up to 64 steps (on the FM-1: SEQ held + OCT+ on the SEQ page); undo brings it back', () => ops.double());
  const halve = btn('÷2', 'pat-act pat-halve', 'halve this pattern on every track: half as long, rounded down, its notes and P-locks kept as they are (those past the new end wait unplayed, as when you shorten the length); down to 1 step (on the FM-1: SEQ held + OCT- on the SEQ page); undo brings it back', () => ops.halve());
  const copy = btn('copy', 'pat-act', 'copy this pattern of every track to the first empty pattern after it (on the FM-1: SEQ held + SAVE on the SEQ page; Alt-click: to a number you choose)', () => {});
  copy.onclick = (e) => {
    e.stopPropagation();
    const from = ops.pattern();
    let to = ops.nextEmpty(from);
    if (e.altKey || to < 0) {
      const asked = window.prompt(`${to < 0 ? 'All 64 patterns are used. ' : ''}Copy ${patternName(from, ops.names())} of every track to pattern number (1–${PATTERNS_MAX}):`, String((to < 0 ? from + 1 : to) + 1));
      if (asked === null) return;
      to = Math.round(Number(asked)) - 1;
      if (!(to >= 0 && to < PATTERNS_MAX)) return;
    }
    ops.copy(from, to);
    ops.select(to);
  };
  const clearAll = btn('clear all', 'pat-act', 'clear every pattern of every track and every song: pattern 1 stays, empty (on the FM-1: SEQ held + HOME, then HOME again); asks first, undo brings them back', () => {
    if (window.confirm('Clear every pattern of every track (1–64) and all 8 songs? Pattern 1 stays, empty. Undo brings them back.')) ops.clearAll();
  });
  const song = btn('song', 'pat-act pat-song', 'SONG: the patch’s songs, patterns in a row with a shift each (on the FM-1: SEL tapped on the SEQ page)', () => ops.song());
  el.append(prev, label, pick, next, lenSel, rateSel, swingSel, noteSel, copy, double, halve, clear, ...(opts.compact ? [] : [clearAll]), song);

  let playing = -1, waiting = -1;
  const fill = (s: HTMLSelectElement, items: [string, string][], value: string): void => {
    if (s.options.length !== items.length || [...s.options].some((o, i) => o.value !== items[i][0] || o.text !== items[i][1]))
      s.replaceChildren(...items.map(([v, t]) => Object.assign(document.createElement('option'), { value: v, text: t })));
    s.value = value;
  };
  const refresh = (): void => {
    const p = ops.pattern(), names = ops.names(), used = ops.used(), sh = ops.shape(p);
    fill(pick, Array.from({ length: PATTERNS_MAX }, (_, k): [string, string] => [String(k), `${patternName(k, names)}${used.has(k) ? ' •' : ''}`]), String(p));
    const shownName = playing >= 0 && waiting >= 0 && waiting !== playing ? `${patternName(playing, names)} → ${patternName(waiting, names)}` : patternName(p, names);
    label.textContent = shownName;
    label.classList.toggle('waiting', waiting >= 0 && waiting !== playing);
    label.classList.toggle('borrowed', !sh.own);
    label.title = sh.own ? 'this track’s pattern' : 'this track has no pattern of this number: it plays (and shows) its pattern 1; an edit makes this one from it';
    fill(lenSel, [['', p ? 'len: track’s' : 'len: the track’s'], ...Array.from({ length: STEPS_MAX }, (_, k): [string, string] => [String(k + 1), `len ${k + 1}`])], sh.len === undefined ? '' : String(sh.len));
    fill(rateSel, [['', 'rate: track’s'], ...STEPS_RATES.map((r, k): [string, string] => [String(k), `rate ${r}`])], sh.rate === undefined ? '' : String(sh.rate));
    fill(swingSel, [['', 'swing: track’s'], ...SWING_LEVELS.map((v): [string, string] => [String(v), `swing ${v}%`])], sh.swing === undefined ? '' : String(sh.swing));
    fill(noteSel, [['16', '16THS'], ['8', '8THS']], String(sh.swingNote ?? 16));
    noteSel.disabled = sh.swingNote === undefined;
    lenSel.disabled = rateSel.disabled = swingSel.disabled = p === 0;   // (pattern 1 is the track's own length, rate and swing: its card's sliders)
    prev.disabled = p <= 0;
    next.disabled = p >= PATTERNS_MAX - 1;
    song.classList.toggle('on', ops.playing() > 0);
    song.textContent = ops.playing() > 0 ? `song ${ops.playing()}` : 'song';
    clearAll.disabled = ops.empty();
  };
  refresh();
  return {
    el,
    refresh,
    show(pat, queued) {
      if (pat === playing && queued === waiting) return;
      playing = pat;
      waiting = queued;
      refresh();
    },
  };
}
