// SPDX-License-Identifier: GPL-3.0-only
// MODERN's 6-byte rows come from the chart's bindings (modern-bindings.ts) and are, byte for byte, the rows the firmware
// builds with (firmware/src/controls.h, written by export-defs): the rebuild's refactor gate (D-1965). A binding change
// shows here until export-defs has written it.
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { BIND_CONDITIONS, bindRow, fireNames, type Table } from '../controls-layout.ts';
import { MODERN146 } from '../modern146.ts';
import { MODERN } from './modern-bindings.ts';

const HEADER = readFileSync(new URL(`../../../firmware/src/${MODERN146 ? 'controls146.h' : 'controls.h'}`, import.meta.url), 'utf8');
const ROW = /^\s*\{(\d+), (\d+), BH\((\w+), (\d+), (\w+)\), BF_(\w+), (\d+)\},/;

describe("MODERN's rows", () => {
  for (const t of ['edges', 'knobs', 'keys'] as Table[]) {
    it(`${t}: the chart's bindings are controls.h's rows`, () => {
      const at = HEADER.indexOf(`static const ctl_bind_t MODERN_${t.toUpperCase()}[`);
      expect(at).toBeGreaterThan(0);
      const lines = HEADER.slice(at).split('\n').slice(1);
      const got = lines.slice(0, lines.findIndex((l) => l.startsWith('};'))).map((l) => {
        const m = ROW.exec(l);
        if (!m) throw new Error(`rows.test: not a row: ${l}`);
        return m.slice(1).join(' ');
      });
      const fires = fireNames();
      const want = MODERN[t].map((b) => {
        const r = bindRow(t, b, fires);
        return [r[0], r[1], r[2] === 15 ? 'CB_NONE' : r[2], r[3], r[4] ? `BI_${BIND_CONDITIONS[r[4] - 1].toUpperCase()}` : '0',
          `${t}_${b.fire}`.toUpperCase(), r[6]].join(' ');
      });
      expect(got).toEqual(want);
    });
  }
});
