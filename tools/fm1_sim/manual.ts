// SPDX-License-Identifier: GPL-3.0-only
// The printed manual a real owner has (tools/fm1_sim/run.py gives it to the naive owner unless --no-manual, D-134): the
// FM-1's controls sheet as the FM-1 shows it (OCT- + OCT+, D-913: each state's tab and its EVERYWHERE tab, in the sheet's
// order and words) and the README's list of the FM-1's controls with its notes, all from web/src/controls.ts. The layout
// is the simulator's (fm1_sim.c): MODERN, its own sheet (D-1950: every control alone, a line per held button, the
// destructive combinations), unless FM1_SIM_LAYOUT=legacy.
//   cd web && npx vite-node ../tools/fm1_sim/manual.ts > ../build/fm1_sim/manual.md   (build.sh does it)
import { readFileSync } from 'node:fs';
import { fm1HelpGroups } from '../../web/src/controls-help';
import { HELP_STATES, HELP_STATE_NAME, HELP_STATE_NAME_MODERN, LAYOUT_LABEL, README_END, README_START, doesText, gestureText, sheetRows, stateTitle, type LayoutKey } from '../../web/src/controls';

const lay: LayoutKey = process.env.FM1_SIM_LAYOUT === 'legacy' ? 'classic' : 'modern';
const NAME = lay === 'modern' ? HELP_STATE_NAME_MODERN : HELP_STATE_NAME;
const L: string[] = ['# The FM-1 with Matryoshka: controls', '',
  'This is the printed controls sheet that comes with the firmware. The FM-1 shows the same sheet on its screen: press OCT- and OCT+ together.', ''];
L.push('## The controls sheet', '');
for (const s of HELP_STATES) {
  if (s === 'sandbox') continue;                   // (the editor's mode: no owner meets it on the FM-1 alone)
  const rows = sheetRows(s, 'state', false, lay);
  if (!rows.length) continue;                      // (a state the layout's sheet has no tab for)
  L.push(`### ${NAME[s]}: ${stateTitle(s, lay)}`, '');
  for (const r of rows) L.push('gesture' in r ? `- **${gestureText(r.gesture)}**: ${doesText(r, s)}` : '- **FX, LFO, EDIT, ARP**: what this patch maps them to');
  L.push('');
}
L.push('### EVERYWHERE', '');
const seen = new Set<string>();
for (const s of HELP_STATES) for (const r of sheetRows(s, 'everywhere', false, lay)) {
  if (!('gesture' in r) || seen.has(r.id)) continue;
  seen.add(r.id);
  L.push(`- **${gestureText(r.gesture)}**: ${doesText(r)}`);
}
const groups = fm1HelpGroups(lay);                  // (the notes, and MODERN's held buttons, as the editor's ? card says them)
for (const g of groups.filter((g) => !g.state && g.title !== 'Everywhere')) {
  L.push('', `### ${g.title ?? 'Notes'}`, '');
  for (const n of g.rows) L.push(`- **${n.keys}**: ${n.text}`);
}
const readme = readFileSync(new URL('../../README.md', import.meta.url), 'utf8');
const a = readme.indexOf(README_START), b = readme.indexOf(README_END);
const list = readme.slice(a + README_START.length, b);
const label = `**${LAYOUT_LABEL[lay]}**`, other = `**${LAYOUT_LABEL[lay === 'modern' ? 'classic' : 'modern']}**`;
const from = list.indexOf(label), to = list.indexOf(other, from);   // (this layout's part of the list alone)
const after = readme.slice(b + README_END.length).split('\n\n').slice(0, 2).join('\n\n').trim();   // (its notes: the patch buttons, safe mode)
L.push('', '## The controls, by where the FM-1 is (from the README)', '', list.slice(from, to < 0 ? undefined : to).replace(/^\*\*\w+\*\* \([^)]*\)\s*/, '').trim(), '', after, '');
process.stdout.write(L.join('\n').replace(/\[(D-\d+)\]\([^)]*\)/g, '$1'));
