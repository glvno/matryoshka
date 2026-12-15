// SPDX-License-Identifier: GPL-3.0-only
// firmware/src/controls.h from web/src/controls.ts (#553): the controls sheet's lines' conditions, the conditions
// (help_ui.c hc_<name>), the pages' hint lines, and for firmware/test/controls_test.h each row's gesture and effect. The
// lines' words and each tab's lines are the factory region's HELP section (help-section.ts, D-1466), not the firmware's.
// Checked here: each line fits the sheet's card (help_ui.c help_row's layout in FONT_S), each hint line its field, each
// condition is a function in help_ui.c, no tab holds more lines than the sheet takes (HC_ROWS).
import { BUTTON_ID, CONDITIONS, CONTROLS, EFFECTS, ENCODER_ID, HELP_STATES, HELP_STATE_NAME, HINT_ROWS, HINTS, hintText, knobCodes, LIST_MARK, PATCH_BUTTONS, README_END, README_START, readmeControls, rowSpec, sheetRows, type ControlRow, type HelpState, type Part } from '../src/controls';
import { BIND_CONDITIONS, bindRow, checkLayout, fireNames, LAYOUTS, PAGES, type Table } from '../src/controls-layout';

/** FONT_S's advance per ASCII character (firmware/src/font_bc.h font_s_g, map 0x20.. in order, then the entry that ends
 * the last glyph's rows) */
export function fontAdvances(fontH: string): number[] {
  const body = /font_s_g\[96\] = \{([\s\S]*?)\n\};/.exec(fontH)?.[1];
  if (!body) throw new Error('controls: font_s_g not found in font_bc.h');
  const adv = [...body.matchAll(/\{(-?\d+), (-?\d+), (-?\d+), (\d+), (\d+)\}/g)].map((m) => Number(m[2]));
  if (adv.length !== 96) throw new Error(`controls: font_s_g has ${adv.length} entries, not 95 glyphs and the end`);
  return adv.slice(0, 95);
}

/** help_ui.c help_row's layout: where a line's parts end, and its right edge with the description (HC_X0 24, the
 * description column 124, 4 px between parts) */
export function lineWidth(spec: string, adv: number[]): { parts: number; right: number } {
  const tw = (s: string): number => textWidth(knobCodes(s), adv);
  const [head, desc] = spec.includes('~') ? [spec.slice(0, spec.indexOf('~')), spec.slice(spec.indexOf('~') + 1)] : [spec, undefined];
  let x = 24;
  for (const p of head.split('|')) {
    const t = p.slice(2, 33);
    const w = p[0] === 'k' ? tw(t) + 8 : p[0] === 'n' ? 20 + tw(t) : p[0] === 'c' ? t.length * 17 - 1 : p[0] === 'w' ? 11 + tw('WHITE')
      : p[0] === 'b' ? 11 + tw('BLACK') + (t ? tw(' ') + tw(t) : 0) : tw(t);
    x += w + 4;
  }
  return { parts: x, right: desc === undefined ? x : (x > 124 ? x + 2 : 124) + tw(desc) };
}

/** FONT_S's width of a text in the FM-1's bytes (knobCodes): a knob is FONT_S's base and a pixel (font_bc.c KNOB_ADV) */
const KNOB_ADV = 12;
const textWidth = (s: string, adv: number[]): number => [...s].reduce((w, c) => w + (c.charCodeAt(0) < 5 ? KNOB_ADV : adv[c.charCodeAt(0) - 32] ?? 0), 0);
/** a text as a C string: its knobs as octal escapes (three digits, so a digit after one stays a digit) */
const cString = (s: string): string => `"${[...s].map((c) => (c.charCodeAt(0) < 5 ? `\\00${c.charCodeAt(0)}` : c === '"' || c === '\\' ? `\\${c}` : c)).join('')}"`;

const C_ROWS = 30;          // help_ui.c HC_ROWS: the most lines a tab holds
const RIGHT = 222;          // a line's last pixel column (the card's inside, help_row's text field)
const PATCH_ROWS = 4;       // help_patch_rows: at most four
const PAGE_BUTTONS = ['FX', 'LFO', 'EDIT', 'ARP'];   // the buttons a Page button's list can be on (help_ui.c help_fill names one)

const cname = (s: string): string => s.toUpperCase().replace(/[^A-Z0-9]/g, '_');
const SIDE_ROOM = 88;       // SEQ's sidebar (help_ui.c seq_side): a row's words from x 6 of its 96 px, 2 px short of the edge
const SIDE_MAX = 14;        // .. the most rows it lists: 12 px apart under its title (help_ui.c SS_PITCH; the small font's caps and
                            // descenders fit 12 px, #1930's swing note being the drum tab's 14th)

/** a line of the sheet: its spec (null: the patch buttons' place), the row it belongs to (255: the patch buttons), shown
 *  when condition `cond` (1.., CONDITIONS from 1; 0 always) holds, or with `neg` when it does not */
export interface SheetLine { spec: string | null; row: number; cond: number; neg: number }
/** the sheet's lines (a row's heading, then the row, then its words in a state of `doesIn`; the patch buttons' place last)
 *  and each tab's lines in order: tabs[0] the state's tab, tabs[1] EVERYWHERE, per state in HELP_STATES order; unlisted:
 *  the rows the sheet leaves out (`listed: false`) in the tabs where they work, for the test */
export function sheetLines(): { lines: SheetLine[]; tabs: number[][][]; unlisted: number[][][] } {
  const lines: SheetLine[] = [];
  const lineOf = new Map<string, number[]>();
  const condOf = (r: ControlRow): { cond: number; neg: number } => {
    if (!r.when) return { cond: 0, neg: 0 };
    const neg = r.when.startsWith('!');
    return { cond: CONDITIONS.indexOf(r.when.replace('!', '') as (typeof CONDITIONS)[number]) + 1, neg: neg ? 1 : 0 };
  };
  CONTROLS.forEach((r, i) => {
    const c = condOf(r), at: number[] = [];
    if (r.heading) at.push(lines.push({ spec: `t:${r.heading}`, row: i, ...c }) - 1);
    at.push(lines.push({ spec: rowSpec(r), row: i, ...c }) - 1);
    lineOf.set(r.id, at);
    for (const s of Object.keys(r.doesIn ?? {}))
      lineOf.set(`${r.id}@${s}`, [...at.slice(0, -1), lines.push({ spec: rowSpec(r, s as HelpState), row: i, ...c }) - 1]);
  });
  lineOf.set(PATCH_BUTTONS.id, [lines.push({ spec: null, row: 255, cond: 0, neg: 0 }) - 1]);
  if (lines.length >= 255) throw new Error('controls: more than 254 lines');
  if (CONDITIONS.length >= 128) throw new Error('controls: more than 127 conditions (CTL_COND keeps neg in bit 7)');
  const tabs = (['state', 'everywhere'] as const).map((tab) => HELP_STATES.map((s) => {
    const rows = sheetRows(s, tab);
    const at = rows.flatMap((r) => (tab === 'state' && lineOf.get(`${r.id}@${s}`)) || lineOf.get(r.id)!);
    const most = at.length + (rows.includes(PATCH_BUTTONS) ? PATCH_ROWS - 1 : 0);
    if (most > C_ROWS) throw new Error(`controls: ${s}'s ${tab} tab can hold ${most} lines, more than the sheet's ${C_ROWS}`);
    return at;
  }));
  const unlisted = (['state', 'everywhere'] as const).map((tab) => HELP_STATES.map((s) =>
    sheetRows(s, tab, true).filter((r) => 'gesture' in r && r.listed === false).flatMap((r) => lineOf.get(r.id)!.slice(-1))));
  return { lines, tabs, unlisted };
}

/** the layouts (controls-layout.ts) as panel.c walks them: each a row of 7 bytes per binding (bindRow), each table's
 *  rows in order; every effect and condition must be a case of panel.c (BF_<TABLE>_<FIRE>, BI_<NAME>) */
function layoutLines(panelC: string): string[] {
  const L: string[] = [];
  const w = (s = ''): number => L.push(s);
  const fires = fireNames();
  for (const f of fires)
    if (!f.endsWith('_none') && !panelC.includes(`case BF_${cname(f)}:`)) throw new Error(`controls: the effect ${f} has no case BF_${cname(f)} in panel.c`);
  for (const c of BIND_CONDITIONS)
    if (!panelC.includes(`case BI_${cname(c)}:`)) throw new Error(`controls: the condition ${c} has no case BI_${cname(c)} in panel.c bind_if`);
  w('/* the layouts (#552, web/src/controls-layout.ts): for each pass of input panel.c walks a list of bindings, the buttons\'');
  w(' * (bind_edges), the knobs\' (bind_knobs) and the keys held with a button (bind_keys), in order. A row: the trigger\'s');
  w(' * mask (buttons by matrix id; knobs by panel_encoders\' index; keys BK_BLACK, BK_WHITE, BK_ANY), its bits 8..13 and its');
  w(' * kind (on_hi: BK_* << 6); in one word (BH) the button that must be held (CB_NONE: none), the pages (BP_*, 0 any) and');
  w(' * the condition (bind_if\'s BI_*, BI_NOT: it must not hold); the effect (BF_*), what it uses (BU_*) */');
  w('#define CB_NONE 15u');
  w('#define BH(held, pages, cond) ((held) | (pages) << 4 | (cond) << 10)');
  w('enum { BK_PASS, BK_ON, BK_OFF };   /* every pass; a press, a turn or a key down; a release or a key up */');
  w('#define BK_BLACK 1u');
  w('#define BK_WHITE 2u');
  w('#define BK_ANY 4u');
  PAGES.forEach((p, i) => w(`#define BP_${cname(p)} ${1 << i}u`));
  ['HELD', 'TRIG', 'PEN', 'EAT', 'ELSE', 'UNLESS', 'STOP'].forEach((u, i) => w(`#define BU_${u} ${1 << i}u`));
  w('#define BI_NOT 32u');
  w(`enum { BI_NONE, ${BIND_CONDITIONS.map((c) => `BI_${cname(c)}`).join(', ')}, BI_COUNT };`);
  w(`enum { ${fires.map((f) => `BF_${cname(f)}`).join(', ')}, BF_COUNT };`);
  w('typedef struct { uint8_t on, on_hi; uint16_t hpc; uint8_t fire, uses; } ctl_bind_t;');
  w('typedef struct { const ctl_bind_t *edges, *knobs, *keys; uint8_t n_edges, n_knobs, n_keys; } ctl_layout_t;');
  const what: string[] = [];
  for (const l of LAYOUTS) {
    checkLayout(l);
    for (const t of ['edges', 'knobs', 'keys'] as Table[]) {
      w(`static const ctl_bind_t ${cname(l.name)}_${cname(t)}[${l[t].length}] = {`);
      l[t].forEach((b) => {
        const r = bindRow(t, b, fires);
        const say = `${b.on}${b.held ? `, ${b.held} held` : ''}${b.pages ? `, ${b.pages.join(' ')}` : ''}${b.if ? `, if ${b.if}` : ''}: ${b.fire}${b.uses ? ` (${b.uses})` : ''}`;
        const cond = r[4] ? `BI_${cname(BIND_CONDITIONS[(r[4] & 31) - 1])}${r[4] & 32 ? ' | BI_NOT' : ''}` : '0';
        w(`    {${r[0]}, ${r[1]}, BH(${r[2] === 15 ? 'CB_NONE' : r[2]}, ${r[3]}, ${cond}), BF_${cname(`${t}_${b.fire}`)}, ${r[6]}},   /* ${say} */`);
        what.push(`"${l.name} ${t}: ${say.replace(/"/g, '')}"`);
      });
      w('};');
    }
    w(`static const ctl_layout_t CTL_LAYOUT_${cname(l.name)} = {${(['edges', 'knobs', 'keys'] as Table[]).map((t) => `${cname(l.name)}_${cname(t)}`).join(', ')}, `
      + `${(['edges', 'knobs', 'keys'] as Table[]).map((t) => l[t].length).join(', ')}};`);
  }
  w('#ifdef BIND_COUNT');
  w('/* each row\'s words, the layouts\' tables in order (dispatch_diff.c\'s coverage) */');
  w(`#define BIND_N ${what.length}u`);
  w(`static const char *const BIND_WHAT[BIND_N] = {\n    ${what.join(',\n    ')}};`);
  w('#endif');
  return L;
}

export function controlsHeader(helpUi: string, fontH: string, panelC: string): string {
  const adv = fontAdvances(fontH);
  for (const c of CONDITIONS)
    if (!new RegExp(`static int hc_${c}\\(void\\)`).test(helpUi)) throw new Error(`controls: the condition ${c} has no hc_${c}(void) in help_ui.c`);
  const ids = new Set<string>();
  for (const r of CONTROLS) {
    if (ids.has(r.id)) throw new Error(`controls: two rows named ${r.id}`);
    ids.add(r.id);
    if (!r.sheet && !r.everywhere) throw new Error(`controls: ${r.id} shows nowhere`);
    if (r.gesture.where && r.gesture.where !== 'on END') throw new Error(`controls: ${r.id}: where "${r.gesture.where}" is not known to controls_test.h`);
    for (const s of Object.keys(r.doesIn ?? {})) if (!r.sheet?.[s as HelpState]) throw new Error(`controls: ${r.id}: doesIn names ${s}, a tab it is not on`);
    // (`{list}`: checked with each patch button's name; help_fill puts a label that does not fit back to the name)
    const specs = [rowSpec(r), ...Object.keys(r.doesIn ?? {}).map((s) => rowSpec(r, s as HelpState))];
    const lines = [...specs, ...(r.heading ? [`t:${r.heading}`] : [])].flatMap((l) => (l.includes(LIST_MARK) ? PAGE_BUTTONS.map((b) => l.replace(LIST_MARK, b)) : [l]));
    if (r.does.split(LIST_MARK).length > 2) throw new Error(`controls: ${r.id}: more than one ${LIST_MARK}`);
    for (const line of lines) {
      const w = lineWidth(line, adv);
      if (w.right > RIGHT) throw new Error(`controls: ${r.id}: "${line}" is ${w.right - RIGHT} px wider than the sheet`);
    }
  }
  const L: string[] = [];
  const w = (s = ''): number => L.push(s);
  w('/* SPDX-License-Identifier: GPL-3.0-only */');
  w('/* Generated by web/scripts/export-defs.ts from web/src/controls.ts (#553). Do not edit: change the table there. */');
  w('#pragma once');
  w('#include <stdint.h>');
  w();
  w('/* the states (D-245): the sheet\'s first tab is named after the one the FM-1 is in (help_ui.c help_state) */');
  w(`enum { ${HELP_STATES.map((s) => `HS_${cname(s)}`).join(', ')}, HS_COUNT };`);
  w(`static const char *const HS_NAME[HS_COUNT] = {${HELP_STATES.map((s) => `"${HELP_STATE_NAME[s]}"`).join(', ')}};`);
  w();
  w('/* the conditions a line shows under: help_ui.c hc_<name> */');
  for (const c of CONDITIONS) w(`static int hc_${c}(void);`);
  w(`enum { HC_NONE, ${CONDITIONS.map((c) => `HC_${cname(c)}`).join(', ')}, HC_COUNT };`);
  w(`static int (*const HC_FN[HC_COUNT])(void) = {0, ${CONDITIONS.map((c) => `hc_${c}`).join(', ')}};`);
  w();
  const { lines, tabs, unlisted } = sheetLines();
  const patch = lines.findIndex((l) => l.spec === null);
  const max = Math.max(...tabs.flat().map((t) => t.length)) + 1;
  const umax = Math.max(...unlisted.flat().map((t) => t.length)) + 1;
  w('/* the sheet\'s lines (help_ui.c help_lines): line i shows when HC_FN[CTL_COND[i] & 127]() is not CTL_COND[i] >> 7. Its');
  w(' * words (help_ui.c help_part\'s specs) and the lines of each tab are the factory region\'s HELP section (factory.c');
  w(' * fc_help_str, fc_help_tab; web/scripts/help-section.ts): string i, and tab t * HS_COUNT + state, CTL_END after the');
  w(' * last, at most CTL_TAB_MAX bytes with it. CTL_PATCH_LINE: the patch buttons go there (help_patch_rows) */');
  w(`#define CTL_NLINES ${lines.length}u`);
  w(`#define CTL_PATCH_LINE ${patch}u`);
  w('#define CTL_PATCH 255u');
  w('#define CTL_END 255u');
  w(`#define CTL_TAB_MAX ${max}u`);
  w(`static const uint8_t CTL_COND[CTL_NLINES] = {${lines.map((l) => l.cond | l.neg << 7).join(', ')}};`);
  // the hint lines (FONT_S, each within its field)
  const tw = (t: string): number => textWidth(knobCodes(t), adv);
  w();
  w('/* the pages\' hint lines, in the rows\' words (controls.ts HINTS): the text and the field it fits */');
  for (const h of HINTS) {
    const t = hintText(h);
    if (tw(t) > h.width) throw new Error(`controls: the hint ${h.id} "${t}" is ${tw(t) - h.width} px wider than its ${h.width}`);
    w(`#define HINT_${cname(h.id)} ${cString(knobCodes(t))}   /* ${tw(t)} of ${h.width} px */`);
  }
  for (const id of HINT_ROWS) {
    const t = CONTROLS.find((r) => r.id === id)?.hint;
    if (!t) throw new Error(`controls: HINT_ROWS: ${id} has no hint`);
    w(`#define HINT_ROW_${cname(id)} ${cString(knobCodes(t))}`);
  }
  w();
  for (const l of layoutLines(panelC)) w(l);
  // SEQ's sidebar (help_ui.c seq_side): per state, the rows held with SEQ that work there (EVERYWHERE's, then the state's)
  const side = CONTROLS.filter((r) => r.gesture.hold === 'SEQ');
  for (const r of side) {
    if (!r.side) throw new Error(`controls: ${r.id} is held with SEQ but has no words for SEQ's sidebar (SIDE)`);
    if (!/^\S+ \S/.test(r.side)) throw new Error(`controls: ${r.id}: SEQ's sidebar words "${r.side}" are not "CONTROL word"`);
    if (tw(r.side) > SIDE_ROOM) throw new Error(`controls: ${r.id}: "${r.side}" is ${tw(r.side) - SIDE_ROOM} px wider than SEQ's sidebar`);
  }
  const sideTabs = HELP_STATES.map((s) => {
    const rows = [...new Set([...sheetRows(s, 'everywhere', true), ...sheetRows(s, 'state', true)])]
      .filter((r): r is ControlRow => 'gesture' in r && r.gesture.hold === 'SEQ');
    if (rows.length > SIDE_MAX) throw new Error(`controls: SEQ's sidebar in ${s} can list ${rows.length} rows, more than its ${SIDE_MAX}`);
    return rows.map((r) => side.indexOf(r));
  });
  const smax = Math.max(...sideTabs.map((t) => t.length)) + 1;
  w();
  w('/* SEQ\'s sidebar (help_ui.c seq_side, SEQ held alone a moment): the rows held with SEQ, each its control (ink) and');
  w(' * its word (grey), shown when HC_FN[SIDE_COND[i] & 127]() is not SIDE_COND[i] >> 7; each state\'s rows in order,');
  w(' * CTL_END after the last */');
  w(`#define SIDE_N ${side.length}u`);
  w(`#define SIDE_MAX ${SIDE_MAX}u`);
  w(`static const char *const SIDE_KEY[SIDE_N] = {${side.map((r) => cString(knobCodes(r.side!.slice(0, r.side!.indexOf(' '))))).join(', ')}};`);
  w(`static const char *const SIDE_WORD[SIDE_N] = {${side.map((r) => JSON.stringify(r.side!.slice(r.side!.indexOf(' ') + 1))).join(', ')}};`);
  w(`static const uint8_t SIDE_COND[SIDE_N] = {${side.map((r) => (r.when
    ? (CONDITIONS.indexOf(r.when.replace('!', '') as (typeof CONDITIONS)[number]) + 1) | (r.when.startsWith('!') ? 128 : 0) : 0)).join(', ')}};`);
  w(`static const uint8_t SIDE_TAB[HS_COUNT][${smax}] = {`);
  sideTabs.forEach((t, i) => w(`    {${[...t, 'CTL_END'].join(', ')}},   /* ${HELP_STATES[i]} */`));
  w('};');
  // the gestures and effects, for the test
  w();
  w('#ifdef CTL_GESTURES');
  w('/* each line\'s row (CTL_ROW; CTL_PATCH the patch buttons\' place) and each tab\'s lines, as the HELP section has them */');
  w(`static const uint8_t CTL_LINE_ROW[CTL_NLINES] = {${lines.map((l) => (l.row === 255 ? 'CTL_PATCH' : l.row)).join(', ')}};`);
  w(`static const uint8_t CTL_SHEET[2][${HELP_STATES.length}][${max}] = {`);
  tabs.forEach((states) => {
    w('    {');
    states.forEach((at, i) => w(`        {${[...at, 'CTL_END'].join(', ')}},   /* ${HELP_STATES[i]} */`));
    w('    },');
  });
  w('};');
  w('/* the lines of the rows the sheet leaves out (controls.ts `listed: false`) in the tabs where they work, as CTL_SHEET */');
  w(`static const uint8_t CTL_UNLISTED[2][${HELP_STATES.length}][${umax}] = {`);
  unlisted.forEach((states) => {
    w('    {');
    states.forEach((at, i) => w(`        {${[...at, 'CTL_END'].join(', ')}},   /* ${HELP_STATES[i]} */`));
    w('    },');
  });
  w('};');
  w('/* what each row does (firmware/test/controls_test.h checks it) */');
  w(`enum { ${EFFECTS.map((e) => `CE_${cname(e)}`).join(', ')}, CE_COUNT };`);
  w('/* a gesture part: a button (id: its matrix id), an encoder (id: panel_encoders\' index), K1..K4 (id: a mask, bit 0 K1), a');
  w(' * white key, a black key (n: black key n, 0 any), any key, the keys played, keys together, the three highest keys */');
  w('enum { CK_BUTTON, CK_ENCODER, CK_KNOBS, CK_WHITE, CK_BLACK, CK_ANY, CK_KEYS, CK_CHORD, CK_TOP };');
  w('/* hold: nothing held (CH_NONE); a step held, its white key (CH_STEP); a drum row held, its black key (CH_ROW); else a');
  w(' * matrix id */');
  w('#define CH_NONE 255u');
  w('#define CH_STEP 254u');
  w('#define CH_ROW 253u');
  w('enum { CW_PRESS, CW_TAP, CW_HELD, CW_HOLD2S, CW_HOLD1S, CW_TWICE };   /* how: as the handler takes it, a tap, held while keys play, held 2 s, held 1 s, twice */');
  w('typedef struct { uint8_t kind, id, n; } ctl_part_t;');
  w('/* first: a button tapped before the rest (ENV then SEL), CH_NONE none; all: the parts are buttons pressed together (nalt 1,');
  w(' * all of them in alt), 0: alternatives */');
  w('typedef struct { const char *id; uint8_t effect, first, hold, how, at_end, nalt, all; ctl_part_t alt[5]; } ctl_row_t;');
  const part = (p: Part): string => {
    if ('button' in p) return `{CK_BUTTON, ${BUTTON_ID[p.button]}, 0}`;
    if ('encoder' in p) return `{CK_ENCODER, ${ENCODER_ID[p.encoder]}, 0}`;
    if ('knobs' in p) return `{CK_KNOBS, ${[...p.knobs].reduce((m, d) => m | 1 << (Number(d) - 1), 0)}, 0}`;
    return `{CK_${p.key === 'white' ? 'WHITE' : p.key === 'black' ? 'BLACK' : p.key === 'any' ? 'ANY' : p.key === 'keys' ? 'KEYS' : p.key === 'top' ? 'TOP' : 'CHORD'}, 0, ${p.n ?? 0}}`;
  };
  w(`#define CTL_NROWS ${CONTROLS.length}`);
  w('static const ctl_row_t CTL_ROW[CTL_NROWS] = {');
  for (const r of CONTROLS) {
    const g = r.gesture;
    const hold = g.hold === undefined ? 'CH_NONE' : g.hold === 'step' ? 'CH_STEP' : g.hold === 'row' ? 'CH_ROW' : String(BUTTON_ID[g.hold]);
    const how = g.how === 'tap' ? 'CW_TAP' : g.how === 'held' ? 'CW_HELD' : g.how === 'hold 2 s' ? 'CW_HOLD2S' : g.how === 'hold 1 s' ? 'CW_HOLD1S' : g.how === 'twice' ? 'CW_TWICE' : 'CW_PRESS';
    if (g.do.length > 5) throw new Error(`controls: ${r.id}: more than 5 parts`);
    const first = g.first === undefined ? 'CH_NONE' : String(BUTTON_ID[g.first]);
    const all = g.join === 'together';
    if (all && g.do.some((p) => !('button' in p))) throw new Error(`controls: ${r.id}: only buttons are pressed together`);
    w(`    {"${r.id}", CE_${cname(r.effect)}, ${first}, ${hold}, ${how}, ${g.where ? 1 : 0}, ${all ? 1 : g.do.length}, ${all ? g.do.length : 0}, {${g.do.map(part).join(', ')}}},`);
  }
  w('};');
  w('#endif');
  w();
  return L.join('\n');
}

/** the README with its list of controls made again from the table (between README_START and README_END) */
export function readmeWithControls(readme: string): string {
  const a = readme.indexOf(README_START), b = readme.indexOf(README_END);
  if (a < 0 || b < a) throw new Error('controls: README.md has no controls markers');
  return readme.slice(0, a) + readmeControls() + readme.slice(b + README_END.length);
}
