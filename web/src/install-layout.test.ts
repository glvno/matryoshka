// SPDX-License-Identifier: GPL-3.0-only
// D-194: the Install panel's box "Use legacy controls layout" by the FM-1's identity (tools/fm1_install_test.py
// ControlsDefault checks fm1_install.py's default on the same identities).
import { describe, expect, it } from 'vitest';
import { legacyByDefault } from './install-layout';

describe('the legacy box by the FM-1 found (D-194)', () => {
  it('is ticked over any Matryoshka and in an update loader, unticked over stock, Felucca, Sloop, Official Open and others', () => {
    const cases: [string, boolean, boolean][] = [
      ['FM-1_7014400', false, true],    // (Matryoshka 1.44.0)
      ['FM-1_7000000', false, true],    // (a dev or CI build)
      ['FM-1_717', false, true],        // (Matryoshka 1.7, before #216's seven digits)
      ['ota-FM-1_700', true, true],     // (Matryoshka's update loader: an install was cut off)
      ['ota-FM-1_015', true, true],     // (M-VAVE's loader: it cannot be asked which firmware it came from)
      ['FM-1_015', false, false],       // (the official V15)
      ['FM-1_912', false, false],       // (Felucca)
      ['FM-1_900', false, false],       // (Sloop, Felucca's identity family)
      ['FM-1_8000014', false, false],   // (Official Open)
      ['FM-1_800', false, false],       // (M-VAVE Open)
    ];
    for (const [identity, loader, legacy] of cases) expect([identity, legacyByDefault(identity, loader)]).toEqual([identity, legacy]);
  });
});
