// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { copiedText, decodeShare, encodeShare, handOut, LINK_MAX, openShareLink, PAGES_URL, retryText, shareCodeOf, shareLink, storedIdOf, storedLink, storeShare } from './share';
import { fetchCode, storeCode, storeId, type Kv } from './share-store';
import { DEFS } from './modules';
import { PRESETS } from './presets';
import { relocatedPatches } from './community-factory';
import { xlBase } from './community';
import { FACTORY } from './assemblies';
import { insertAssembly } from './assembly';
import { demoPatch } from './demo';
import { emptyPatch, addModule, validatePatch } from './patch';
import { stockPart } from './groove-pair';
import { refreshLinked } from './instrument-project';
import { portablePatch } from './pattern-store';

const memoryKv = (): Kv & { size(): number; writes: number } => {
  const m = new Map<string, string>();
  const kv = { writes: 0, get: async (k: string) => m.get(k) ?? null, put: async (k: string, v: string) => void (kv.writes++, m.set(k, v)), size: () => m.size };
  return kv;
};
/** handOut's `store`, through the site's own storeCode on `kv` */
const storeIn = (kv: Kv) => async (code: string): Promise<string> => {
  const r = await storeCode(kv, code);
  if (!('id' in r)) throw new Error(r.error);
  return r.id;
};
const tooMany = (async () =>
  Response.json({ error: 'the most new patches one address may store in an hour is 20' }, { status: 429, headers: { 'retry-after': '840' } })) as unknown as typeof fetch;

describe('share links', () => {
  it('shares the playable graph and parked music without requiring the sender’s instrument library', async () => {
    const p = stockPart('Basic Poly', false)!;
    const lane = p.modules.find(m => m.type === 'steps')!;
    lane.instrumentLink = { id: 'u:glass', revision: 2, edits: [] };
    lane.notes = [{ at: 0, note: 61, len: 2, vel: 90 }];
    lane.parkedMusic = {
      notes: [{ exact: 'kit', role: 'kick', pattern: 2, hit: { at: 1, note: 36, len: 1, vel: 99 } }],
      locks: [{ exact: 'filter', role: 'tone', pattern: 0, lock: { at: 0, param: 'cutoff', value: 40 } }],
    };
    const expected = structuredClone(p);
    delete expected.modules.find(m => m.id === lane.id)!.instrumentLink;
    const share = await encodeShare(p);
    expect(portablePatch(p)).toEqual(expected);
    expect(refreshLinked(await decodeShare(share.store, DEFS), [])).toEqual(validatePatch(expected, DEFS));
    const lean = await encodeShare(p, { layout: false });
    const opened = refreshLinked((await openShareLink(lean.link, DEFS))!, []);
    expect(opened.modules.find(m => m.id === lane.id)).toMatchObject({ notes: lane.notes, parkedMusic: lane.parkedMusic });
    expect(opened.cables).toEqual(p.cables);
    expect(portablePatch(p, 'project').modules.find(m => m.id === lane.id)!.instrumentLink?.id).toBe('u:glass');
    expect(lane.instrumentLink.id).toBe('u:glass');
  });

  it('directs a linked project that needs sample audio to file export instead of sharing silent tracks', async () => {
    const p = stockPart('Basic Poly', false)!;
    p.modules.find(m => m.type === 'steps')!.instrumentLink = { id: 'u:glass', revision: 1, edits: [] };
    addModule(p, DEFS.sampler, 0, 0);
    await expect(encodeShare(p)).rejects.toThrow(/samples.*Save file/);
  });

  it('round-trips factory and relocated community patches through share links', async () => {
    for (const make of Object.values({ ...PRESETS, ...relocatedPatches })) {
      const p = validatePatch(make(), DEFS);   // (as a patch opens: an old master FX bus is an FX drawer)
      const s = await encodeShare(p, { base: 'https://example.test/x/' });
      expect(s.length).toBe(s.link.length);
      expect(/^[A-Za-z0-9_-]+$/.test(s.code)).toBe(true);
      if (xlBase(p.name)) {
        // an XL may be over LINK_MAX: the stored link still holds it whole, with its layout (docs/ledger/editor.md D-586)
        expect(s.tooLong, p.name).toBe(false);
        const h = await handOut(s, { base: 'https://example.test/x/', store: async () => 'abcdefghijkl' });
        expect(h.layout, p.name).toBe(true);
        expect(await decodeShare(s.store, DEFS)).toEqual(p);
      } else {
        // a working link: with its layout, or (the 909 Kit, the whole TR-909 with its FX drawer, D-1055: about 7,980) without it
        expect(s, p.name).toMatchObject({ fits: true, tooLong: false });
        expect(s.length).toBeLessThan(LINK_MAX * 0.998);
        if (!s.layout) expect((await decodeShare(s.code, DEFS)).modules.map((m) => m.type)).toEqual(p.modules.map((m) => m.type));
      }
      if (s.layout) expect(await decodeShare(s.code, DEFS)).toEqual(p);
      expect(shareCodeOf(s.link)).toBe(s.code);
      expect(s.link).toBe(shareLink(s.code, 'https://example.test/x/'));
    }
    expect(shareCodeOf('https://example.test/')).toBeNull();
    expect(storedIdOf(storedLink('abcdefghijkl', 'https://example.test/x/#p=zz'))).toBe('abcdefghijkl');
    expect(storedIdOf('https://example.test/#s=short')).toBeNull();
  });

  it('keeps assemblies and layout, and drops them only when the link would be too long', async () => {
    const p = emptyPatch('big');
    addModule(p, DEFS.fm1, 0, 0);
    const a = insertAssembly(p, DEFS, FACTORY.find((d) => d.name === 'voice')!, 300, 100);
    const { code } = await encodeShare(p);
    const q = await decodeShare(code, DEFS);
    expect(q.assemblies?.[0].label).toBe(a.label);
    expect(q.modules[1].x).toBe(p.modules[1].x);
  });

  it('drops the layout when asked to, or when it does not fit (the Demo); the slim form is still checked', async () => {
    const oracle = relocatedPatches['Oracle V']();
    const lean = await encodeShare(oracle, { layout: false });
    expect(lean).toMatchObject({ layout: false, storeLayout: false, tooLong: false });
    // the positions go, the assemblies (which modules they hold) stay
    const back = await decodeShare(lean.code, DEFS);
    expect(back.modules.every((m) => m.x === 0 && m.y === 0)).toBe(true);
    expect(back.assemblies?.map((a) => [a.label, a.modules, a.children, !!a.poly])).toEqual(oracle.assemblies?.map((a) => [a.label, a.modules, a.children, !!a.poly]));
    expect(lean.link.startsWith(PAGES_URL)).toBe(true);
  });

  it('the Demo: too long for a plain link, so it is stored whole (layout and assemblies) and opens as it was', async () => {
    const demo = demoPatch();
    const s = await encodeShare(demo, { base: PAGES_URL });
    expect(s).toMatchObject({ layout: false, fits: false, storeLayout: true, tooLong: false });
    const kv = memoryKv();
    const store = storeIn(kv);
    const h = await handOut(s, { base: PAGES_URL, store });
    expect(h).toMatchObject({ stored: true, layout: true });
    expect(h.length).toBeLessThan(100);
    const fetchKv = (async (url: string) => {
      const code = await fetchCode(kv, String(url).split('/').pop()!);
      return new Response(code ?? 'no', { status: code === null ? 404 : 200 });
    }) as typeof fetch;
    const back = await openShareLink(h.link, DEFS, fetchKv);
    expect(back).toEqual(validatePatch(JSON.parse(JSON.stringify(demo)), DEFS));
    expect(back!.modules.map((m) => [m.x, m.y])).toEqual(demo.modules.map((m) => [m.x, m.y]));
    expect(back!.assemblies?.length).toBe(demo.assemblies?.length);
    // the same patch, the same id: nothing is stored twice
    expect((await handOut(s, { base: PAGES_URL, store })).link).toBe(h.link);
    expect(kv.size()).toBe(3); // the patch and the limits' two counters
  });

  it('the Demo when the site cannot store it: no link (its lean form keeps the assemblies and is over the limit too)', async () => {
    const s = await encodeShare(demoPatch(), { base: PAGES_URL });
    expect(s.fits).toBe(false);
    await expect(handOut(s, { store: async () => { throw new Error('offline'); } })).rejects.toThrow(/offline/);
  });

  it('a 429 from the site (its limits on new stored patches) says why and when to try again', async () => {
    await expect(storeShare('abc', tooMany)).rejects.toThrow('the most new patches one address may store in an hour is 20; try again in 14 minutes');
    const s = await encodeShare(demoPatch(), { base: PAGES_URL });
    await expect(handOut(s, { store: (c) => storeShare(c, tooMany) })).rejects.toThrow(/could not store it \(the most new patches .* try again in 14 minutes\)/);
    // a patch that fits a plain link gets that instead
    const init = await encodeShare(PRESETS.Init(), { base: PAGES_URL });
    expect(await handOut(init, { store: (c) => storeShare(c, tooMany) })).toMatchObject({ link: init.link, stored: false, fallback: 'the most new patches one address may store in an hour is 20; try again in 14 minutes' });
    expect([retryText(1), retryText(59.2), retryText(3600), retryText(20_000), retryText(NaN)]).toEqual(['in 1 second', 'in 60 seconds', 'in 1 hour', 'in 6 hours', 'later']);
  });

  it('a short patch is stored too; sharing it again is the same id and writes nothing', async () => {
    const init = PRESETS.Init();
    const s = await encodeShare(init, { base: PAGES_URL });
    expect(s).toMatchObject({ layout: true, fits: true, storeLayout: true, tooLong: false });
    expect(s.store).toBe(s.code);   // (the stored link holds what the plain link would)
    const kv = memoryKv();
    const h = await handOut(s, { base: PAGES_URL, store: storeIn(kv) });
    expect(h).toMatchObject({ stored: true, layout: true });
    expect(h.link).toBe(storedLink(await storeId(s.store), PAGES_URL));
    expect(storedIdOf(h.link)).not.toBeNull();
    expect(h.length).toBeLessThan(s.length);
    expect(kv.writes).toBe(3); // the patch and the limits' two counters
    const again = await handOut(await encodeShare(init, { base: PAGES_URL }), { base: PAGES_URL, store: storeIn(kv) });
    expect(again.link).toBe(h.link);
    expect(kv.writes).toBe(3);
    expect(copiedText(h, 'matryoshka.lol')).toBe('Link copied. The patch is kept on matryoshka.lol.');
  });

  it('when storing fails, the plain `#p=` link is handed out with why', async () => {
    const s = await encodeShare(PRESETS.Init(), { base: PAGES_URL });
    const offline = (async () => {
      throw new TypeError('Failed to fetch');
    }) as unknown as typeof fetch;
    const h = await handOut(s, { base: PAGES_URL, store: (c) => storeShare(c, offline) });
    expect(h).toEqual({ link: s.link, length: s.length, layout: true, stored: false, fallback: 'the site could not be reached' });
    expect(shareCodeOf(h.link)).toBe(s.code);
    expect(copiedText(h, 'matryoshka.lol')).toBe(
      `Link copied, but matryoshka.lol could not store the patch (the site could not be reached). The link holds the whole patch instead: ${s.length.toLocaleString('en')} characters.`,
    );
    const kvDown = (async () => Response.json({ error: 'KV PUT failed: 500' }, { status: 500 })) as unknown as typeof fetch;
    expect((await handOut(s, { store: (c) => storeShare(c, kvDown) })).fallback).toBe('KV PUT failed: 500');
  });

  it('the layout unticked: the lean form is stored', async () => {
    const s = await encodeShare(relocatedPatches['Oracle V'](), { layout: false });
    expect(s).toMatchObject({ layout: false, storeLayout: false });
    expect(s.store).toBe(s.code);
    const h = await handOut(s, { store: async () => 'abcdefghijkl' });
    expect(h).toMatchObject({ stored: true, layout: false });
    expect(copiedText(h, 'matryoshka.lol')).toBe('Link copied. The patch is kept on matryoshka.lol, without the layout: the cards are tidied when it opens.');
  });

  it('a patch too long for any plain link is stored', async () => {
    const p = emptyPatch('huge');
    addModule(p, DEFS.fm1, 0, 0);
    let seed = 1;
    const rnd = (): number => (seed = (seed * 16807) % 2147483647) / 2147483647;
    for (let i = 0; i < 400; i++) {
      const m = addModule(p, DEFS.osc, i * 10, 0);
      for (const k of Object.keys(m.params)) m.params[k] = rnd();
    }
    const s = await encodeShare(p);
    expect(s).toMatchObject({ layout: false, fits: false, storeLayout: true, tooLong: false });
    expect(s.length).toBeGreaterThan(LINK_MAX);
    expect((await handOut(s, { store: async () => 'abcdefghijkl' })).link.endsWith('#s=abcdefghijkl')).toBe(true);
  });

  it('carries the notes through a link and through Save .json / Load .json', async () => {
    const p = { ...PRESETS.Init(), notes: 'The clap retriggers the LFO. Play anything in C.' };
    for (const layout of [true, false]) expect((await decodeShare((await encodeShare(p, { layout })).code, DEFS)).notes).toBe(p.notes);
    expect(validatePatch(JSON.parse(JSON.stringify(p, null, 2)), DEFS).notes).toBe(p.notes);
  });
});
