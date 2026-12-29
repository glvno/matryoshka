// SPDX-License-Identifier: GPL-3.0-only
// The ? card's "On the FM-1" section, made from the controls table (controls.ts, #553): what the FM-1 does that is no
// single control, then the controls that work everywhere, then each state's, in the controls sheet's order.
import { withKnobs } from './controls-strip';
import { everywhereRows, modern146, FM1_NOTES, modernSheetLines, gestureText, HELP_STATES, LAYOUT_LABEL, onlyIn, rowHelp, stateRows, stateTitle, type HelpState, type LayoutKey } from './controls';

export interface HelpGroup { title: string | null; state?: HelpState; rows: { keys: string; text: string }[] }

/** MODERN's controls sheet (D-1950), as its note says it */
const modernNotes = () => [
  { keys: 'OCT- + OCT+', text: 'open the controls sheet for this page. SELECT changes tabs, ALGO turns pages and HOME closes the sheet' },
  { keys: 'tap or hold', text: 'tap for less than 0.6 seconds. Hold a button to see its combinations. Releasing after a hold or a combination never taps the button' },
  { keys: 'numbered keys', text: 'with most buttons held, black keys choose items and white keys choose positions. Where there are more, tap OCT- or OCT+ to page by eight black keys or sixteen white keys' },
  modern146 ? { keys: 'PLAY held', text: 'black keys mute tracks or drum rows. On SONG they choose songs instead, and white keys cue entries. Hold SEQ there to mute tracks' }
    : { keys: 'PLAY held', text: 'black keys mute and white keys solo. Count each color from the left, starting at track 1 and counting empty slots as ENV does. On a drum grid, start at the first row of the current bank instead. OCT- and OCT+ shift both colors by eight' },
  { keys: 'FX on STEPS', text: 'order matters. Hold FX before playing a key for an accent. Hold or select a step first, then tap FX to repeat the hit. In step record, tap FX at the cursor. For a fill, hold PLAY first, then hold FX or tap it to fill to the end of the pass' },
  { keys: 'save changes?', text: `before switching patches with ${modern146 ? 'ENV' : 'GLO'} + PRESET or the palette, SAVE saves and switches, REC switches without saving and HOME cancels` },
  ...FM1_NOTES.filter((n) => n.keys === 'quick start' || n.keys === 'SAVE held at power-on'),
];

/** the section's groups in a layout (#552): the notes (no title), Everywhere, then one per state */
export function fm1HelpGroups(l: LayoutKey = 'classic'): HelpGroup[] {
  const cap = (t: string): string => t[0].toUpperCase() + t.slice(1);
  return [
    { title: null, rows: l === 'modern' ? modernNotes() : FM1_NOTES },
    ...(l === 'modern' ? [{ title: 'Held buttons', rows: modernSheetLines().filter((r) => r.id.startsWith('role-')).map((r) => ({ keys: gestureText(r.gesture), text: rowHelp(r) })) }] : []),
    { title: 'Everywhere', rows: everywhereRows(l).map((r) => ({ keys: gestureText(r.gesture), text: rowHelp(r) + onlyIn(r) })) },
    ...HELP_STATES.filter((s) => stateRows(s, l).length).map((s) => ({ title: cap(stateTitle(s, l)), state: s, rows: stateRows(s, l).map((r) => ({ keys: gestureText(r.gesture), text: rowHelp(r) })) })),   // (a state a layout never shows: none, CLASSIC's SOUNDS)
  ];
}

/** fills the section (its h3 kept) with a layout's controls, the layout named first */
export function renderFm1Help(section: HTMLElement, l: LayoutKey = 'classic'): void {
  const h3 = section.querySelector('h3');
  const which = document.createElement('p');
  which.className = 'muted';
  which.dataset.layout = l;
  which.textContent = l === 'modern' && modern146
    ? 'MODERN with 1.46.1 shortcuts. To change shortcuts, open Install firmware.'
    : `The ${LAYOUT_LABEL[l]} controls (each has its own firmware: FM-1 & MIDI › Controls switches them by installing the other).`;
  section.replaceChildren(...(h3 ? [h3] : []), which);
  for (const g of fm1HelpGroups(l)) {
    if (g.title) {
      const h = document.createElement('h4');
      h.textContent = g.title;
      section.append(h);
    }
    for (const r of g.rows) {
      const row = document.createElement('div');
      row.className = 'hrow';
      const keys = document.createElement('span');
      keys.className = 'hkeys';
      keys.append(...withKnobs(r.keys));
      const text = document.createElement('span');
      text.append(...withKnobs(r.text));   // (K1..K4 as the FM-1's coloured knobs, D-1493)
      row.append(keys, text);
      section.append(row);
    }
  }
}
