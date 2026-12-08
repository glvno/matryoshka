// SPDX-License-Identifier: GPL-3.0-only
// A card with more pages than the FM-1 keeps (#1762): the binary lists a device's first MAX_PAGES pages of its own, and
// the editor says so on the card (patchbin.ts pagesLeftOut).
import { describe, expect, it } from 'vitest';
import './factory-presets';
import { applyPreset, presetsOf } from './device-presets';
import { DEFS } from './modules';
import { devicesOf } from './pages';
import { binaryPage, deviceSection, MAX_PAGES, pagesLeftOut } from './patchbin';
import { deviceView } from './poly';
import { PRESETS } from './presets';

/** the factory cards over the limit, and their pages: Cassia 1's 146 rows need 37 pages, and its last 5 hold envelope steps
 *  no factory preset uses (#1762, D-1472). A factory card that passes the limit fails here */
const FACTORY_OVER: Record<string, number> = { 'Cassia 1': 37 };

/** Cassia 1's pages on the editor's card only, in order: the owner's list (#1762) */
const CASSIA_LATE = ['dco1 7-8', 'dco2 5-8', 'dco2 5-8', 'dcw2 7-8', 'dca2 7-8'];

const cassia = () => {
  const p = PRESETS['Cassia 1']();
  const [{ key }] = pagesLeftOut(p);
  return { p, key, card: devicesOf(p, DEFS).find((d) => d.key === key)! };
};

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

  it('Cassia 1: page 32 (dca2 4/4) reaches the FM-1, the 5 pages after it (envelope steps) are on the card only', () => {
    const { p, key, card } = cassia();
    const last = card.pages[MAX_PAGES - 1];
    expect([last.name, last.part + 1, last.parts]).toEqual(['dca2', 4, 4]);
    expect(last.rows.map((r) => r.label)).toEqual(['sus', 'end', 'dca kf2', 'vel dca2']);
    expect(card.pages.slice(MAX_PAGES).map((pg) => pg.name)).toEqual(CASSIA_LATE);
    expect(binaryPage(p, key, MAX_PAGES - 1)?.[1]).toBe(MAX_PAGES - 1);
    expect(binaryPage(p, key, MAX_PAGES)).toBeNull();
  });

  it('Cassia 1: every page the FM-1 gets is full but two, and the card has the fewest pages its rows allow', () => {
    const { card } = cassia();
    const rows = card.pages.reduce((n, pg) => n + pg.rows.length, 0);
    expect(card.pages.length).toBe(Math.ceil(rows / 4));
    expect(card.pages.filter((pg) => pg.rows.length < 4).map((pg) => pg.name)).toEqual(['touch', 'line 2']);
  });

  it('Cassia 1: nothing a factory preset uses is left off the FM-1 (each envelope up to its end step, every row it sets)', () => {
    const { card } = cassia();
    const late = new Set(card.pages.slice(MAX_PAGES).flatMap((pg) => pg.rows.map((r) => `${r.module}/${r.param}`)));
    const base = PRESETS['Cassia 1']();
    const a0 = base.assemblies!.find((x) => x.label === 'Cassia 1')!;
    const envs = [...new Set(a0.params.filter((r) => base.modules.find((m) => m.id === r.module)?.type === 'env8').map((r) => r.module))];
    expect(envs).toHaveLength(6);
    const init = new Map(base.modules.map((m) => [m.id, { ...m.params }]));
    const list = presetsOf(base, a0);
    expect(list.length).toBeGreaterThan(1);
    for (const pr of list) {
      const p = PRESETS['Cassia 1']();
      const a = p.assemblies!.find((x) => x.label === 'Cassia 1')!;
      expect(applyPreset(p, a, pr), pr.name).toBe(true);
      for (const id of envs) {
        const end = p.modules.find((m) => m.id === id)!.params.end;
        for (let k = 1; k <= end; k++) for (const s of ['r', 'l']) expect(late.has(`${id}/${s}${k}`), `${pr.name}: env ${id} step ${k}`).toBe(false);
      }
      for (const r of late) {
        const [id, param] = r.split('/');
        const v = p.modules.find((m) => m.id === Number(id))!.params[param];
        expect(v, `${pr.name}: ${r} stays at Init's value`).toBe(init.get(Number(id))![param]);
      }
    }
  });

  it('a card brought down to the limit is no longer listed, and the FM-1 gets every page of it', () => {
    const { p, key, card } = cassia();
    const late = new Set(card.pages.slice(MAX_PAGES).flatMap((pg) => pg.rows.map((r) => `${r.module}/${r.param}`)));
    const a = p.assemblies!.find((x) => `a${x.id}` === key)!;
    a.params = a.params.filter((r) => !late.has(`${r.module}/${r.param}`));
    expect(pagesLeftOut(p)).toEqual([]);
    const pages = devicesOf(p, DEFS).find((d) => d.key === key)!.pages.length;
    expect(pages).toBe(MAX_PAGES);
    expect(binaryPage(p, key, pages - 1)?.[1]).toBe(pages - 1);
  });
});
