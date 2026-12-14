// SPDX-License-Identifier: GPL-3.0-only
// The printed manual a real owner has (tools/fm1_sim/run.py gives it to the naive owner unless --no-manual, D-134): the
// FM-1's controls sheet as the FM-1 shows it (OCT- + OCT+, D-913: each state's tab and its EVERYWHERE tab, in the sheet's
// order and words) and the README's list of the FM-1's controls with its notes, all from web/src/controls.ts.
//   cd web && npx vite-node ../tools/fm1_sim/manual.ts > ../build/fm1_sim/manual.md   (build.sh does it)
import { readFileSync } from 'node:fs';
import { FM1_NOTES, HELP_STATES, HELP_STATE_NAME, HELP_STATE_TITLE, README_END, README_START, doesText, gestureText, sheetRows } from '../../web/src/controls';

const L: string[] = ['# The FM-1 with Matryoshka: controls', '',
  'This is the printed controls sheet that comes with the firmware. The FM-1 shows the same sheet on its screen: press OCT- and OCT+ together.', ''];
L.push('## The controls sheet', '');
for (const s of HELP_STATES) {
  if (s === 'sandbox') continue;                   // (the editor's mode: no owner meets it on the FM-1 alone)
  L.push(`### ${HELP_STATE_NAME[s]}: ${HELP_STATE_TITLE[s]}`, '');
  for (const r of sheetRows(s, 'state')) L.push('gesture' in r ? `- **${gestureText(r.gesture)}**: ${doesText(r, s)}` : '- **FX, LFO, EDIT, ARP**: what this patch maps them to');
  L.push('');
}
L.push('### EVERYWHERE', '');
const seen = new Set<string>();
for (const s of HELP_STATES) for (const r of sheetRows(s, 'everywhere')) {
  if (!('gesture' in r) || seen.has(r.id)) continue;
  seen.add(r.id);
  L.push(`- **${gestureText(r.gesture)}**: ${doesText(r)}`);
}
L.push('', '### Notes', '');
for (const n of FM1_NOTES) L.push(`- **${n.keys}**: ${n.text}`);
const readme = readFileSync(new URL('../../README.md', import.meta.url), 'utf8');
const a = readme.indexOf(README_START), b = readme.indexOf(README_END);
const after = readme.slice(b + README_END.length).split('\n\n').slice(0, 2).join('\n\n').trim();   // (its notes: the patch buttons, safe mode)
L.push('', '## The controls, by where the FM-1 is (from the README)', '', readme.slice(a + README_START.length, b).trim(), '', after
  .replace(/\[(D-\d+)\]\([^)]*\)/g, '$1'), '');
process.stdout.write(L.join('\n').replace(/\[(D-\d+)\]\([^)]*\)/g, '$1'));
