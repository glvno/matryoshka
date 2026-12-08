// SPDX-License-Identifier: GPL-3.0-only
// @vitest-environment jsdom
// The Quantizer card's scale (#1710), redone after the owner's review of the first card: the card names its scale and
// note count and opens the scale panel; the panel draws and lists the notes. The owner saw the scale row say chromatic
// while the view said harm minor: the view followed the row only through the engine's reports, so with the audio off
// it kept the old scale. The Scala files are the ones the owner's preview offers (src/test-fixtures/scales).
import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { afterEach, describe, expect, it, vi, type Mock } from 'vitest';
import { Editor, type EditorEvents } from './editor';
import { DEFS } from './modules';
import { addModule, emptyPatch, type ModuleInst, type Patch } from './patch';
import { closeFloat } from './popover';
import {
  freeScale, nearRatio, noteAfter, periodLabel, ratioText, ScaleCard, scaleSummary, scaleWheel, shortName, withScale, type ScaleHost,
} from './scale-view';
import { parseScala, SCALE_BUILTIN, type Scale } from './scales';

vi.hoisted(() => {
  const g = globalThis as unknown as Record<string, unknown>;
  g.ResizeObserver ??= class { observe(): void {} unobserve(): void {} disconnect(): void {} };
  if (!(document as unknown as { fonts?: unknown }).fonts) Object.defineProperty(document, 'fonts', { value: { addEventListener() {}, ready: Promise.resolve() } });
  const proto = HTMLElement.prototype as unknown as Record<string, unknown>;
  proto.checkVisibility ??= () => true;
  proto.scrollTo ??= () => {};
});

const scl = (name: string): string => readFileSync(join(dirname(fileURLToPath(import.meta.url)), 'test-fixtures', 'scales', name), 'utf8');
const HARM_MINOR = 14;

afterEach(() => {
  closeFloat();
  vi.useRealTimers();
});

describe('how a scale reads', () => {
  it('names the just ratio a pitch is at, or near when the ratio is simple', () => {
    expect(ratioText(0)).toBe('1/1');
    expect(ratioText(701.96)).toBe('3/2');
    expect(ratioText(386.31)).toBe('5/4');
    expect(ratioText(590.22)).toBe('45/32');
    expect(ratioText(700)).toBe('≈3/2');
    expect(ratioText(500)).toBe('≈4/3');
    expect(nearRatio(700)?.off).toBeCloseTo(-1.955, 2);
    // a pitch near no simple ratio has none: not 25/21 for 300, not 47/43 for 154
    expect(ratioText(300)).toBe('');
    expect(ratioText(154)).toBe('');
    expect(ratioText(350)).toBe('');
  });

  it('names the period: octave, tritave, or its cents', () => {
    expect(periodLabel(1200)).toBe('octave');
    expect(periodLabel(1901.96)).toBe('tritave');
    expect(periodLabel(1750)).toBe('1750 ct');
  });

  it('shortens a Scala description to its name for the card', () => {
    expect(shortName('Bohlen-Pierce: 13 equal steps of the tritave (3/1)')).toBe('Bohlen-Pierce');
    expect(shortName('Maqam Rast (quarter-tone approximation: E and B half-flat)')).toBe('Maqam Rast');
    expect(shortName('Javanese slendro (an average tuning; real gamelans vary)')).toBe('Javanese slendro');
    expect(shortName('12-tone just intonation (Ptolemy / Zarlino)')).toBe('12-tone just intonation');
    expect(shortName('31-tone equal temperament')).toBe('31-tone equal temperament');
  });

  it('says the scale and its notes per period on the card', () => {
    const scales: Scale[] = [{ name: 'Bohlen-Pierce: 13 equal steps of the tritave (3/1)', period: 1901.96, notes: [0, 146.3, 292.61] }];
    expect(scaleSummary(HARM_MINOR, scales)).toEqual({ name: 'Harmonic minor', count: '7 notes per octave', full: 'Harmonic minor' });
    expect(scaleSummary(SCALE_BUILTIN, scales)).toEqual({ name: 'Bohlen-Pierce', count: '3 notes per tritave', full: scales[0].name });
    expect(scaleSummary(SCALE_BUILTIN + 1, scales).name).toBe('Not set');
  });

  it('edits scales as pure functions', () => {
    expect(withScale(undefined, 1, { period: 1200, notes: [0, 700] })).toEqual([{ period: 1200, notes: [] }, { period: 1200, notes: [0, 700] }]);
    expect(freeScale([{ period: 1200, notes: [0] }])).toBe(1);
    expect(noteAfter({ period: 1200, notes: [0, 700] }, 1)).toBe(950);
  });

  it('draws every note with its cents, its ratio near a simple one, and the period named in the middle', () => {
    const svg = scaleWheel({ period: 1200, notes: [0, 386.31, 700] }, 1, null);
    const labels = [...svg.querySelectorAll('.qs-n')].map((g) => [...g.querySelectorAll('tspan')].map((t) => t.textContent).join(' '));
    expect(labels).toEqual(['0 1/1', '386.3 5/4', '700 ≈3/2']);
    expect([...svg.querySelectorAll('.qs-mid tspan')].map((t) => t.textContent)).toEqual(['repeats every', 'octave', '1200 ct, 2/1']);
    expect(svg.querySelector('.qs-n.on')?.getAttribute('data-i')).toBe('1');
    expect(svg.querySelector('.qs-seam')).not.toBeNull();
  });

  it('a scale of 128 notes keeps every dot but only the labels that clear each other, with no leader lines', () => {
    const svg = scaleWheel({ period: 1200, notes: Array.from({ length: 128 }, (_, i) => Math.round((i * 120000) / 128) / 100) }, -1, null);
    expect(svg.querySelectorAll('.qs-n .qs-dot')).toHaveLength(128);
    const labels = [...svg.querySelectorAll('.qs-lab')];
    expect(labels.length).toBeGreaterThan(20);
    expect(labels.length).toBeLessThan(128);
    expect(svg.querySelector('.qs-lead')).toBeNull();
    expect(svg.querySelector('.qs-n title')!.textContent).toBe('Note 1: 0 cents (1/1)');
  });
});

describe('Scala files from the preview', () => {
  const host = (): ScaleHost & { set: Mock; said: string[]; patch: { scales?: Scale[] } } => {
    const patch: { scales?: Scale[] } = {};
    const said: string[] = [];
    const set = vi.fn((s: Scale[] | undefined) => { patch.scales = s; });
    return { patch, said, set, scales: () => patch.scales, setScales: set, module: () => undefined, say: (m) => said.push(m), redraw: () => {} };
  };
  const quant = (scale: number): ModuleInst => ({ id: 7, type: 'quant', x: 0, y: 0, params: { scale, root: 0 } });

  it.each([
    ['bohlen-pierce.scl', 13, 1901.96, 'Bohlen-Pierce: 13 equal steps of the tritave (3/1)', 'Bohlen-Pierce: 13 equal steps of the tritave (3/1), 13 notes per tritave'],
    ['maqam-rast.scl', 7, 1200, 'Maqam Rast (quarter-tone approximation: E and B half-flat)', 'Maqam Rast (quarter-tone approximation: E and B half-flat), 7 notes per octave'],
    ['slendro.scl', 5, 1200, 'Javanese slendro (an average tuning; real gamelans vary)', 'Javanese slendro (an average tuning; real gamelans vary), 5 notes per octave'],
  ])('%s imports into the first free custom scale and picks it', (file, n, period, name, toast) => {
    const h = host();
    new ScaleCard(h).importScala(quant(HARM_MINOR), scl(file), file);
    expect(h.set).toHaveBeenCalledWith([{ name, period, notes: expect.any(Array) }], { id: 7, scale: SCALE_BUILTIN });
    expect(h.patch.scales![0].notes).toHaveLength(n);
    expect(h.patch.scales![0].notes[0]).toBe(0);
    expect(h.said).toEqual([`Custom 1: ${toast}`]);
  });

  it('the preview\'s 12-tone just intonation reads back as its ratios', () => {
    const ji = parseScala(scl('ji_12.scl'));
    expect(ji.ok && ji.scale.notes.map(ratioText)).toEqual(['1/1', '16/15', '9/8', '6/5', '5/4', '4/3', '45/32', '3/2', '8/5', '5/3', '9/5', '15/8']);
  });

  it('maqam rast keeps its quarter tones; bohlen-pierce its tritave steps', () => {
    const rast = parseScala(scl('maqam-rast.scl'));
    const bp = parseScala(scl('bohlen-pierce.scl'));
    expect(rast.ok && rast.scale.notes).toEqual([0, 200, 350, 500, 700, 900, 1050]);
    expect(bp.ok && bp.scale.notes[1]).toBe(146.3);
  });

  it('partch-43 imports: 43 notes per octave, its 2/1 period, the ratios Partch named as cents', () => {
    const h = host();
    new ScaleCard(h).importScala(quant(SCALE_BUILTIN + 2), scl('partch-43.scl'), 'partch-43.scl');
    const name = 'Harry Partch\'s 43-tone just scale (11-limit, Genesis of a Music)';
    expect(h.set).toHaveBeenCalledWith([{ period: 1200, notes: [] }, { period: 1200, notes: [] }, { name, period: 1200, notes: expect.any(Array) }], { id: 7, scale: SCALE_BUILTIN + 2 });
    const notes = h.patch.scales![2].notes;
    expect(notes).toHaveLength(43);
    expect([notes[1], notes[21], notes[42]]).toEqual([21.51, 582.51, 1178.49]);   // (81/80, 7/5, 160/81)
    expect(h.said).toEqual([`Custom 3: ${name}, 43 notes per octave`]);
    expect(scaleSummary(SCALE_BUILTIN + 2, h.patch.scales)).toMatchObject({ name: 'Harry Partch\'s 43-tone just scale', count: '43 notes per octave' });
  });

  it('a file with more notes than the pool has free is refused with how many fit, and changes nothing; over its own scale it fits', () => {
    const h = host();
    h.patch.scales = [{ period: 1200, notes: Array.from({ length: 100 }, (_, i) => i * 12) }];
    const card = new ScaleCard(h);
    card.importScala(quant(SCALE_BUILTIN + 1), scl('partch-43.scl'), 'partch-43.scl');
    expect(h.set).not.toHaveBeenCalled();
    expect(h.said).toEqual(['partch-43.scl: This scale has 43 notes per period. The patch\'s custom scales hold 128 notes together, and the others use 100, so this one has room for 28. Clear or shorten another custom scale first.']);
    card.importScala(quant(SCALE_BUILTIN), scl('partch-43.scl'), 'partch-43.scl');
    expect(h.patch.scales!.map((s) => s.notes.length)).toEqual([43]);
  });
});

describe('the card and its panel follow the scale row, audio on or off', () => {
  function open(scales?: Scale[]): { editor: Editor; p: Patch; q: ModuleInst } {
    document.body.innerHTML = '<div id="canvas"><div id="canvas-space"><div id="patch-world"><svg id="cables"></svg><div id="modules"></div><svg id="cable-glow"></svg><svg id="patch-preview"></svg></div></div></div><div id="dock"></div>';
    const p = emptyPatch();
    const q = addModule(p, DEFS.quant, 300, 100);
    q.params.scale = HARM_MINOR;
    if (scales) p.scales = scales;
    const ev: EditorEvents = { onStructure() {}, onParam() {}, onAtt() {}, onBypass() {}, onRange() {}, onTrack() {}, onTransport() {}, onLayout() {}, onError() {}, onSaveAssembly() {} };
    const editor = new Editor(document.getElementById('canvas')!, p, ev, document.getElementById('dock'));
    editor.rebuild();
    return { editor, p, q };
  }
  const summary = (id: number): string => document.querySelector(`.module:has(.qs-edit[data-mod="${id}"]) .qs-sum`)!.textContent!;
  const step = (id: number, key: string): void => {
    document.querySelector(`.param[data-mod="${id}"][data-param="scale"] .sel-track`)!.dispatchEvent(new KeyboardEvent('keydown', { key, bubbles: true, cancelable: true }));
  };
  const panelTitle = (): string | undefined => document.querySelector('.qs-panel .qs-head strong')?.textContent ?? undefined;
  /** the panel's deferred edit (scale-view.ts `soon`: after the event, so a Tab's focus move lands first) and the
   *  refill the redraw queues */
  const flush = async (): Promise<void> => {
    vi.runAllTimers();
    await Promise.resolve();
  };

  it('a step of the scale row (no engine running, so no reports) redraws the card at once', () => {
    const { q } = open();
    expect(summary(q.id)).toBe('Harmonic minor, 7 notes per octave');
    step(q.id, 'ArrowRight');
    expect(q.params.scale).toBe(HARM_MINOR + 1);
    expect(summary(q.id)).toBe('Melodic minor, 7 notes per octave');
    step(q.id, 'ArrowLeft');
    step(q.id, 'ArrowLeft');
    expect(summary(q.id)).toBe('Locrian, 7 notes per octave');
  });

  it('a knob (setParam) and a report from the engine redraw it too', () => {
    const { editor, q } = open();
    editor.setParam(q.id, 'scale', 0);
    expect(summary(q.id)).toBe('Chromatic, 12 notes per octave');
    editor.showParameterValues([{ id: q.id, params: { scale: 3, root: 0 } }]);
    expect(summary(q.id)).toBe('Pentatonic major, 5 notes per octave');
  });

  it('the open panel follows the row, and stays open while the card is used', () => {
    const { q } = open([{ name: 'Maqam Rast (quarter-tone approximation: E and B half-flat)', period: 1200, notes: [0, 200, 350, 500, 700, 900, 1050] }]);
    document.querySelector<HTMLButtonElement>(`.qs-edit[data-mod="${q.id}"]`)!.click();
    expect(panelTitle()).toBe('Harmonic minor');
    step(q.id, 'ArrowRight');
    step(q.id, 'ArrowRight');
    step(q.id, 'ArrowRight');
    expect(q.params.scale).toBe(SCALE_BUILTIN);
    expect(panelTitle()).toBe('Custom 1');
    expect(summary(q.id)).toBe('Maqam Rast, 7 notes per octave');
    expect([...document.querySelectorAll<HTMLInputElement>('.qs-panel .qs-notes input')].map((f) => f.value)).toEqual(['0', '200', '350', '500', '700', '900', '1050']);
  });

  it('a note typed as a ratio retunes it, in one undo step; the panel is filled again and keeps the focus', async () => {
    const { editor, p, q } = open([{ period: 1200, notes: [0, 200, 350] }]);
    q.params.scale = SCALE_BUILTIN;
    editor.rebuild();
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] });
    document.querySelector<HTMLButtonElement>(`.qs-edit[data-mod="${q.id}"]`)!.click();
    const f = document.querySelector<HTMLInputElement>('.qs-panel [data-f="n2"]')!;
    f.focus();
    f.value = '5/4';
    f.dispatchEvent(new Event('change', { bubbles: true }));
    await flush();
    expect(p.scales![0].notes).toEqual([0, 200, 386.31]);
    expect(document.activeElement).toBe(document.querySelector('.qs-panel [data-f="n2"]'));
    expect(document.querySelector('.qs-panel [data-f="n2"]')!.closest('li')!.querySelector('.qs-r')!.textContent).toBe('5/4');
    editor.undo();
    await flush();
    expect(editor.patch.scales![0].notes).toEqual([0, 200, 350]);
    expect(document.querySelector<HTMLInputElement>('.qs-panel [data-f="n2"]')!.value).toBe('350');
  });

  it('Edit as custom on a built-in scale copies it and the panel shows the copy', async () => {
    const { editor, q } = open();
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] });
    document.querySelector<HTMLButtonElement>(`.qs-edit[data-mod="${q.id}"]`)!.click();
    document.querySelector<HTMLButtonElement>('.qs-panel .qs-primary')!.click();
    await flush();
    expect(editor.patch.scales![0]).toEqual({ name: 'harm minor', period: 1200, notes: [0, 200, 300, 500, 700, 800, 1100] });
    expect(editor.patch.modules.find((m) => m.id === q.id)!.params.scale).toBe(SCALE_BUILTIN);
    expect(panelTitle()).toBe('Custom 1');
  });

  it('the panel says how many of the 128 notes the custom scales use; Add note and Fill refuse to pass 128, saying why', async () => {
    const { editor, p, q } = open([{ period: 1200, notes: Array.from({ length: 120 }, (_, i) => i * 10) }, { period: 1200, notes: [0, 300, 700] }]);
    q.params.scale = SCALE_BUILTIN + 1;
    editor.rebuild();
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] });
    document.querySelector<HTMLButtonElement>(`.qs-edit[data-mod="${q.id}"]`)!.click();
    expect(document.querySelector('.qs-panel .qs-pool')!.textContent).toBe('123 of 128 notes used, 120 by the other custom scales');
    const fill = document.querySelector<HTMLSelectElement>('.qs-panel .qs-fill')!;
    fill.value = '0';   // (chromatic: 12 notes, 8 fit)
    fill.dispatchEvent(new Event('change', { bubbles: true }));
    expect(document.querySelector('.toast span')!.textContent).toBe('There is no room for 12 notes: the patch\'s custom scales share 128 notes, and only 8 are free for this one. Remove notes or clear a custom scale first.');
    await flush();
    expect(p.scales![1].notes).toEqual([0, 300, 700]);
    for (let i = 0; i < 5; i++) {
      document.querySelector<HTMLButtonElement>('.qs-panel .qs-add')!.click();
      await flush();
    }
    expect(editor.patch.scales![1].notes).toHaveLength(8);
    expect(document.querySelector('.qs-panel .qs-pool')!.textContent).toBe('128 of 128 notes used, 120 by the other custom scales');
    const add = document.querySelector<HTMLButtonElement>('.qs-panel .qs-add')!;
    expect(add.disabled).toBe(true);
    expect(add.title).toBe('There is no room for another note: the patch\'s custom scales share 128 notes, and they are all used. Remove notes or clear a custom scale first.');
  });
});
