// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { CONTROLS, HELP_STATES, knobParts, plainDoes, rowsOf } from './controls';
import { renderFm1Help } from './controls-help';

it('the ? card\'s FM-1 section: the notes, Everywhere, then each state\'s rows (#553)', () => {
  const s = document.createElement('section');
  s.innerHTML = '<h3>On the FM-1</h3>';
  renderFm1Help(s);
  expect(s.querySelector('h3')!.textContent).toBe('On the FM-1');
  expect(s.querySelectorAll('h4').length).toBe(1 + HELP_STATES.filter((x) => x !== 'sounds').length);   // (SOUNDS: MODERN's alone)
  const text = s.textContent!;
  for (const r of CONTROLS) expect(text, r.id).toContain(knobParts(r.help ?? plainDoes(r)).join(''));   // (a knob's badge reads its number)
  expect(s.querySelector('.cs-dot.k4.cs-inline')?.textContent, 'K4 named in a text: the coloured knob 4 (D-1493)').toBe('4');
  expect(s.querySelector('.hrow .hkeys')!.textContent).toBe('OCT- + OCT+');
  renderFm1Help(s);
  expect(s.querySelectorAll('h4').length, 'drawn again, not twice').toBe(1 + HELP_STATES.filter((x) => x !== 'sounds').length);
});

it('the ? card follows the layout (#552): MODERN\'s rows, titles and gestures, named at the top', () => {
  const s = document.createElement('section');
  s.innerHTML = '<h3>On the FM-1</h3>';
  renderFm1Help(s, 'modern');
  expect(s.querySelector('[data-layout]')!.textContent).toContain('MODERN');
  const text = s.textContent!;
  for (const r of rowsOf('modern')) expect(text, r.id).toContain(knobParts(r.help ?? plainDoes(r)).join(''));
  expect([...s.querySelectorAll('h4')].map((h) => h.textContent)).toEqual(expect.arrayContaining(['On TRACKS (SEQ)', 'On SOUNDS (the palette and the patches)']));
  const undo = (sec: HTMLElement) => [...sec.querySelectorAll('.hrow')].find((r) => r.textContent!.includes('one level of undo') || r.textContent!.includes('undo or redo'))!.querySelector('.hkeys')!.textContent;
  expect(undo(s)).toBe('HOME held + OCT-');
  renderFm1Help(s, 'classic');
  expect(s.querySelector('[data-layout]')!.textContent).toContain('CLASSIC');
  expect(undo(s)).toBe('SEQ held + GLO');
  expect([...s.querySelectorAll('h4')].map((h) => h.textContent), 'CLASSIC has no SOUNDS').not.toContain('On SOUNDS (the palette and the patches)');
  expect(s.textContent, 'CLASSIC has no defaults page').not.toContain('DEFAULTS 1/2 (LENGTH');
});
