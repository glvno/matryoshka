// SPDX-License-Identifier: GPL-3.0-only
// A card with more pages than the FM-1 keeps (#1762): the binary lists a device's first MAX_PAGES pages of its own, and
// the editor says so on the card (patchbin.ts pagesLeftOut).
import { describe, expect, it } from 'vitest';
import './factory-presets';
import { DEFS } from './modules';
import { devicesOf } from './pages';
import { binaryPage, deviceSection, MAX_PAGES, pagesLeftOut } from './patchbin';
import { deviceView } from './poly';
import { PRESETS } from './presets';

/** the factory cards over the limit, and their pages: Cassia 1's line 2 DCW (after its first page) and DCA envelopes are
 *  on the editor's card only until the owner rules on #1762's options. A factory card that passes the limit fails here */
const FACTORY_OVER: Record<string, number> = { 'Cassia 1': 41 };

describe('cards with more pages than the FM-1 keeps (#1762)', () => {
  for (const [name, make] of Object.entries(PRESETS)) {
    it(`${name}: listed exactly when a device has more pages of its own than the binary keeps`, () => {
      const p = make();
      const over = pagesLeftOut(p);
      expect(Object.fromEntries(over.map((x) => [x.name, x.pages]))).toEqual(FACTORY_OVER[name] ? { [name]: FACTORY_OVER[name] } : {});
      const devs = deviceSection(p, deviceView(p, true).patch);
      for (const d of devs) {
        const own = d.pages.filter((pg) => !pg.voice).length;
        expect(own).toBeLessThanOrEqual(MAX_PAGES);
        if (over.some((x) => x.key === d.key)) expect(own).toBe(MAX_PAGES);
      }
    });
  }

  it('Cassia 1: page 32 reaches the FM-1, page 33 (dcw2, r3 ..) is on the card only', () => {
    const p = PRESETS['Cassia 1']();
    const [{ key }] = pagesLeftOut(p);
    const card = devicesOf(p, DEFS).find((d) => d.key === key)!;
    expect(card.pages[MAX_PAGES - 1].name).toBe('dcw2');
    expect(binaryPage(p, key, MAX_PAGES - 1)?.[1]).toBe(MAX_PAGES - 1);
    expect(binaryPage(p, key, MAX_PAGES)).toBeNull();
  });

  it('a card brought down to the limit is no longer listed, and the FM-1 gets every page of it', () => {
    const p = PRESETS['Cassia 1']();
    const [{ key }] = pagesLeftOut(p);
    const card = devicesOf(p, DEFS).find((d) => d.key === key)!;
    const late = new Set(card.pages.slice(MAX_PAGES).flatMap((pg) => pg.rows.map((r) => `${r.module}/${r.param}`)));
    const a = p.assemblies!.find((x) => `a${x.id}` === key)!;
    a.params = a.params.filter((r) => !late.has(`${r.module}/${r.param}`));
    expect(pagesLeftOut(p)).toEqual([]);
    const pages = devicesOf(p, DEFS).find((d) => d.key === key)!.pages.length;
    expect(pages).toBe(MAX_PAGES);
    expect(binaryPage(p, key, pages - 1)?.[1]).toBe(pages - 1);
  });
});
