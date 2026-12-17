// SPDX-License-Identifier: GPL-3.0-only
// The ? card's "On the FM-1" section, made from the controls table (controls.ts, #553): what the FM-1 does that is no
// single control, then the controls that work everywhere, then each state's, in the controls sheet's order.
import { withKnobs } from './controls-strip';
import { everywhereRows, FM1_NOTES, modernSheetLines, gestureText, HELP_STATES, LAYOUT_LABEL, onlyIn, rowHelp, stateRows, stateTitle, type HelpState, type LayoutKey } from './controls';

export interface HelpGroup { title: string | null; state?: HelpState; rows: { keys: string; text: string }[] }

/** MODERN's controls sheet (D-1950), as its note says it */
const SHEET_MODERN = 'the controls sheet: each control alone where the FM-1 is now (its tab) and everywhere (EVERYWHERE), a line for what each held button does, and the combinations that delete or overwrite; the other combinations are on a button’s layer (held alone a moment). Its header names the tabs and has a bar per page: SELECT turns the page, ALGO the tab, HOME closes it; the note keys and PLAY still work, the other controls do nothing meanwhile';

/** the section's groups in a layout (#552): the notes (no title), Everywhere, then one per state */
export function fm1HelpGroups(l: LayoutKey = 'classic'): HelpGroup[] {
  const cap = (t: string): string => t[0].toUpperCase() + t.slice(1);
  return [
    { title: null, rows: l === 'modern' ? FM1_NOTES.map((n) => (n.keys === 'OCT- + OCT+' ? { keys: n.keys, text: SHEET_MODERN } : n)) : FM1_NOTES },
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
  which.textContent = `The ${LAYOUT_LABEL[l]} controls (each has its own firmware: FM-1 & MIDI › Controls switches them by installing the other).`;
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
