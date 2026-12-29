// SPDX-License-Identifier: GPL-3.0-only
import { BUTTON_ID, LAYOUT_KEYS, LAYOUT_LABEL, type LayoutKey } from './controls';

// v1: version, firmware layout, physical → logical button and encoder ids, shortcut bits.
const buttons: string[] = [];
for (const [name, id] of Object.entries(BUTTON_ID)) if (name !== 'OCT') buttons[id] = name;
const knobs = ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'];
const pages = ['device', 'menu', 'seq', 'song'];
const shortcuts = [...pages.map(page => `${page}-select-algo`), 'undo-redo', 'double-halve'];
const groups = [
  { field: 'buttons', names: buttons, start: 2 },
  { field: 'knobs', names: knobs, start: 16 },
] as const;
const FLAGS = 23;
const VERSION = 1;

export function stockControls(base: LayoutKey): Uint8Array {
  const bytes = new Uint8Array(FLAGS + 1);
  bytes[0] = VERSION;
  bytes[1] = LAYOUT_KEYS.indexOf(base);
  for (const { names, start } of groups) for (let i = 0; i < names.length; i++) bytes[start + i] = i;
  return bytes;
}

function layout(bytes: Uint8Array): LayoutKey {
  if (bytes.length !== FLAGS + 1) throw new Error('Expected 24 bytes of FM-1 controls.');
  if (bytes[0] !== VERSION) throw new Error(`Unsupported controls version ${bytes[0]}. Use version 1.`);
  const base = LAYOUT_KEYS[bytes[1]];
  if (!base) throw new Error('Unknown FM-1 controls layout.');
  return base;
}

export function validateControls(bytes: Uint8Array, base: LayoutKey): void {
  const actual = layout(bytes);
  if (actual !== base) throw new Error(`These controls need ${LAYOUT_LABEL[actual]}. The selected layout is ${LAYOUT_LABEL[base]}.`);
  for (const { field, names, start } of groups) {
    for (let i = 0; i < names.length; i++) {
      const other = bytes[start + i];
      if (other >= names.length || bytes[start + other] !== i) throw new Error(`Invalid ${field}: ${names[i]} must stay put or swap with just one other control.`);
    }
  }
  const flags = bytes[FLAGS];
  if (flags & 0xc0) throw new Error('Unknown controls shortcut bits.');
  if (base === 'classic' && (flags & 16)) throw new Error('The undo-redo shortcut needs MODERN.');
  if (base === 'modern' && (flags & 32)) throw new Error('The double-halve shortcut needs LEGACY.');
}

function list(value: unknown, field: string): unknown[] {
  if (value === undefined) return [];
  if (!Array.isArray(value)) throw new Error(`${field} must be an array.`);
  return value;
}

export function parseControls(text: string): Uint8Array {
  let data: unknown;
  try { data = JSON.parse(text); }
  catch (e) { throw new Error(`Invalid controls JSON: ${(e as Error).message}`); }
  if (!data || typeof data !== 'object' || Array.isArray(data)) throw new Error('Expected a controls JSON object.');
  const file = data as Record<string, unknown>;
  for (const key of Object.keys(file)) {
    if (!['version', 'base', 'buttons', 'knobs', 'shortcuts'].includes(key)) throw new Error(`Unknown controls field “${key}”.`);
  }
  if (file.version !== VERSION) throw new Error('Use controls file version 1.');
  if (file.base !== 'legacy' && file.base !== 'modern') throw new Error('Set base to “legacy” or “modern”.');
  const base = file.base === 'legacy' ? 'classic' : 'modern';
  const bytes = stockControls(base);
  for (const { field, names, start } of groups) {
    for (const pair of list(file[field], field)) {
      if (!Array.isArray(pair) || pair.length !== 2) throw new Error(`Each swap in ${field} needs a pair of names.`);
      const [a, b] = pair.map(name => {
        const id = names.indexOf(name);
        if (id < 0) throw new Error(`Unknown control ${JSON.stringify(name)} in ${field}. Choose from ${names.join(', ')}.`);
        if (bytes[start + id] !== id) throw new Error(`${name} appears in more than one swap.`);
        return id;
      });
      if (a === b) throw new Error(`Choose two different ${field} to swap.`);
      bytes[start + a] = b;
      bytes[start + b] = a;
    }
  }
  for (const name of list(file.shortcuts, 'shortcuts')) {
    const bit = typeof name === 'string' ? shortcuts.indexOf(name) : -1;
    if (bit < 0) throw new Error(`Unknown shortcut ${JSON.stringify(name)}.`);
    if (bytes[FLAGS] & (1 << bit)) throw new Error(`Repeated shortcut “${name}”.`);
    bytes[FLAGS] |= 1 << bit;
  }
  validateControls(bytes, base);
  return bytes;
}

export function describeControls(bytes: Uint8Array): string {
  const base = layout(bytes);
  validateControls(bytes, base);
  const file = { version: VERSION, base: LAYOUT_LABEL[base].toLowerCase(), buttons: [] as string[][], knobs: [] as string[][],
    shortcuts: shortcuts.filter((_, i) => bytes[FLAGS] & (1 << i)) };
  for (const { field, names, start } of groups) {
    names.forEach((name, i) => {
      const other = bytes[start + i];
      if (i < other) file[field].push([name, names[other]]);
    });
  }
  return JSON.stringify(file, null, 2);
}

export function controlsGuide(base: LayoutKey): string {
  const chord = base === 'modern' ? 'undo-redo swaps undo and redo on EDIT + OCT- / OCT+' : 'double-halve swaps double and halve on SEQ + OCT- / OCT+';
  return `Buttons: ${buttons.join(', ')}. Knobs: ${knobs.join(', ')}. Page shortcuts: ${shortcuts.slice(0, 4).join(', ')}. One more shortcut: ${chord}.`;
}

/** Every pair is its own inverse: looking up a role gives the physical control that now does it. */
export function controlsSummary(bytes: Uint8Array): string {
  const base = layout(bytes);
  validateControls(bytes, base);
  const lines: string[] = [];
  for (const { field, names, start } of groups) {
    const swaps: string[] = [];
    names.forEach((name, i) => {
      const other = bytes[start + i];
      if (i < other) swaps.push(`${name} ↔ ${names[other]}`);
    });
    if (swaps.length) lines.push(`${field === 'buttons' ? 'Buttons' : 'Knobs'}: ${swaps.join(', ')}`);
  }
  const flags = bytes[FLAGS];
  const on = pages.filter((_, i) => flags & (1 << i));
  if (on.length) {
    lines.push(`${on.join(', ').toUpperCase()} only, with buttons released and help and dialogs closed:`,
      `${knobs[bytes[16]]} → ALGO · ${knobs[bytes[17]]} → SELECT`);
  }
  const modern = base === 'modern';
  const hold = modern ? BUTTON_ID.EDIT : BUTTON_ID.SEQ;
  if (flags & 48 || bytes[2 + hold] !== hold || bytes[2] !== 0 || bytes[3] !== 1) {
    const action = modern ? ['undo', 'redo'] : ['halve pattern', 'double pattern'];
    if (flags & 48) action.reverse();
    lines.push(`Hold ${buttons[bytes[2 + hold]]}:`, `${buttons[bytes[2]]} → ${action[0]} · ${buttons[bytes[3]]} → ${action[1]}`);
  }
  return lines.length ? lines.join('\n') : 'Stock controls. No swaps.';
}
