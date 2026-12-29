// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
import { expect, it } from 'vitest';
import { CONTROLS, HELP_STATES, knobParts, modern146, plainDoes, rowsOf, setModern146 } from './controls';
import { renderFm1Help } from './controls-help';

it('the ? card\'s FM-1 section: the notes, Everywhere, then each state\'s rows (#553)', () => {
  const s = document.createElement('section');
  s.innerHTML = '<h3>On the FM-1</h3>';
  renderFm1Help(s);
  expect(s.querySelector('h3')!.textContent).toBe('On the FM-1');
  expect(s.querySelectorAll('h4').length).toBe(1 + HELP_STATES.length);
  const text = s.textContent!;
  for (const r of CONTROLS) expect(text, r.id).toContain(knobParts(r.help ?? plainDoes(r)).join(''));   // (a knob's badge reads its number)
  expect(s.querySelector('.cs-dot.k4.cs-inline')?.textContent, 'K4 named in a text: the coloured knob 4 (D-1493)').toBe('4');
  expect(s.querySelector('.hrow .hkeys')!.textContent).toBe('OCT- + OCT+');
  renderFm1Help(s);
  expect(s.querySelectorAll('h4').length, 'drawn again, not twice').toBe(1 + HELP_STATES.length);
});

it('updates the MODERN notes, held roles and gestures on connection and disconnection', () => {
  const before = modern146, s = document.createElement('section');
  const keys = (phrase: string) => [...s.querySelectorAll('.hrow')].find((r) => r.textContent!.includes(phrase))?.querySelector('.hkeys')?.textContent;
  try {
    for (const earlier of [false, true, false]) {
      setModern146(earlier);
      renderFm1Help(s, 'modern');
      const palette = earlier ? 'ENV' : 'GLO';
      expect(s.textContent).toContain(`before switching patches with ${palette} + PRESET`);
      expect(keys('load patches from the bank')).toBe(`${palette} held + PRESET`);
      expect(keys('select its track')).toBe(`${earlier ? 'GLO' : 'ENV'} held + a black key`);
      expect(keys('held: palette,')).toBe(`${palette} held`);
      expect(s.textContent!.includes('white keys solo')).toBe(!earlier);
      expect(s.textContent!.includes('1.46.1 shortcuts')).toBe(earlier);
    }
  } finally {
    setModern146(before);
  }
});

it('the ? card follows the layout (#552): MODERN\'s rows, titles and gestures, named at the top', () => {
  const s = document.createElement('section');
  s.innerHTML = '<h3>On the FM-1</h3>';
  renderFm1Help(s, 'modern');
  expect(s.querySelector('[data-layout]')!.textContent).toContain('MODERN');
  const text = s.textContent!;
  for (const r of rowsOf('modern')) expect(text, r.id).toContain(knobParts(r.help ?? plainDoes(r)).join(''));
  expect([...s.querySelectorAll('h4')].map((h) => h.textContent)).toEqual(expect.arrayContaining(['On TRACKS (ENV)', 'On a device page']));
  expect([...s.querySelectorAll('.hrow')].find((r) => r.textContent!.includes('take back one musical edit'))?.querySelector('.hkeys')?.textContent).toBe('EDIT held + OCT-');
  renderFm1Help(s, 'classic');
  expect(s.querySelector('[data-layout]')!.textContent).toContain('LEGACY');   // (CLASSIC's name for owners, D-1961)
  expect([...s.querySelectorAll('.hrow')].find((r) => r.textContent!.includes('one level of undo'))?.querySelector('.hkeys')?.textContent).toBe('SEQ held + GLO');
  expect([...s.querySelectorAll('h4')].map((h) => h.textContent), 'CLASSIC has no TRACKS').not.toContain('On TRACKS (ENV)');
  expect(s.textContent, 'CLASSIC has no defaults page').not.toContain('DEFAULTS 1/2 (LENGTH');
});
