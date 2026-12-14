// SPDX-License-Identifier: GPL-3.0-only
// The FM-1's controls table (web/src/controls.ts) and its GUIDE (web/src/fm1-guide.ts) as JSON, for the static conveyance
// study (tools/fm1_sim/static/analyze.py): every row with its gesture, words, sheet places, condition and hint; the hint
// lines in full; each state's sheet tabs in the sheet's order (rows the sheet leaves out marked). Nothing is computed here
// but what controls.ts itself says, so the analysis reads the same table the FM-1, the sheet and the README are made from.
//   cd web && npx vite-node ../tools/fm1_sim/static/conveyance.ts > ../tools/fm1_sim/static/conveyance.json
import {
  CONDITION_TEXT, CONDITIONS, CONTROLS, FM1_NOTES, HELP_STATE_NAME, HELP_STATE_TITLE, HELP_STATES, HINT_ROWS, HINTS, PATCH_BUTTONS,
  doesText, gestureText, hintText, sheetRows,
} from '../../../web/src/controls';
import { GUIDE } from '../../../web/src/fm1-guide';

const rows = CONTROLS.map((r) => ({
  id: r.id, gesture: r.gesture, gestureText: gestureText(r.gesture), does: doesText(r), doesIn: Object.fromEntries(HELP_STATES.map((s) => [s, doesText(r, s)])),
  sheet: r.sheet ?? {}, everywhere: r.everywhere ?? {}, listed: r.listed !== false, when: r.when ?? null, effect: r.effect,
  hint: r.hint ?? null, side: r.side ?? null, help: r.help ?? null,
}));
const tabs = Object.fromEntries(HELP_STATES.map((s) => [s, {
  state: sheetRows(s, 'state', true).map((r) => r.id),
  everywhere: sheetRows(s, 'everywhere', true).map((r) => r.id),
}]));
const hints = HINTS.map((h) => ({ id: h.id, text: hintText(h), lead: h.lead ?? null,
  items: h.items.map((it) => (typeof it === 'string' ? { rows: [it], text: CONTROLS.find((r) => r.id === it)!.hint } : { rows: [it.row].flat(), text: it.text })) }));
const hintRows = HINT_ROWS.map((id) => ({ id, text: CONTROLS.find((r) => r.id === id)!.hint }));
process.stdout.write(JSON.stringify({
  source: 'web/src/controls.ts, web/src/fm1-guide.ts',
  states: HELP_STATES, stateName: HELP_STATE_NAME, stateTitle: HELP_STATE_TITLE, conditions: CONDITIONS, conditionText: CONDITION_TEXT,
  patchButtons: PATCH_BUTTONS, rows, tabs, hints, hintRows, notes: FM1_NOTES, guide: GUIDE,
}, null, 1) + '\n');
