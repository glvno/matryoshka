// SPDX-License-Identifier: GPL-3.0-only
import { readFileSync, writeFileSync } from 'node:fs';
import { MODERN146 } from '../src/modern146';
import { readProof, staleProof, PROOF } from './controls-chart/proof';
import { controlsHeader } from './controls-h';
import { helpText, type HelpText } from './help-section';

export function controlsForImage(): HelpText {
  const proof = readProof(), reason = staleProof(proof);
  if (!proof || reason) throw new Error(`export-defs: ${reason}. Run ${MODERN146 ? 'MODERN146=1 ' : ''}npm run chart-join -- --stamp and commit ${PROOF.pathname}`);
  if (proof.problems.length) console.warn(`${PROOF.pathname}: the release gate refuses these problems:\n${proof.problems.join('\n')}`);
  const src = (name: string) => new URL(`../../firmware/src/${name}`, import.meta.url);
  const read = (name: string) => readFileSync(src(name), 'utf8');
  writeFileSync(src(MODERN146 ? 'controls146.h' : 'controls.h'), controlsHeader(read('help_ui.c'), read('font_bc.h'), read('panel.c')));
  return helpText('modern');
}

if (MODERN146) process.stdout.write(JSON.stringify(controlsForImage()));
