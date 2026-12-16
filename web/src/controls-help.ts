// SPDX-License-Identifier: GPL-3.0-only
// The ? card's "On the FM-1" section, made from the controls table (controls.ts, #553): what the FM-1 does that is no
// single control, then the controls that work everywhere, then each state's, in the controls sheet's order.
import { withKnobs } from './controls-strip';
import { everywhereRows, FM1_NOTES, gestureText, HELP_STATES, LAYOUT_NAME, onlyIn, rowHelp, stateRows, stateTitle, type HelpState, type LayoutKey } from './controls';

export interface HelpGroup { title: string | null; state?: HelpState; rows: { keys: string; text: string }[] }

/** the section's groups in a layout (#552): the notes (no title), Everywhere, then one per state */
export function fm1HelpGroups(l: LayoutKey = 'classic'): HelpGroup[] {
  const cap = (t: string): string => t[0].toUpperCase() + t.slice(1);
  return [
    { title: null, rows: FM1_NOTES },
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
  which.textContent = `The ${LAYOUT_NAME[l]} controls (GLO › SYSTEM › PANEL › CONTROLS; FM-1 & MIDI › Controls switches them).`;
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
