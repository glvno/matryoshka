// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { deflate } from './share';
import { ADDRESS_LIMIT, ADDRESS_WINDOW, addressKey, codeProblem, fetchCode, ID_LENGTH, SITE_LIMIT, storeCode, storeId, STORE_MAX, type Kv } from './share-store';
import { PRESETS } from './presets';
import { relocatedPatches } from './community-factory';

const memoryKv = (): Kv & { map: Map<string, string>; expires: Map<string, number>; puts: number } => {
  const map = new Map<string, string>();
  const expires = new Map<string, number>();
  const kv = {
    map,
    expires,
    puts: 0,
    get: async (k: string) => map.get(k) ?? null,
    put: async (k: string, v: string, o?: { expiration?: number }) => {
      kv.puts++;
      map.set(k, v);
      if (o?.expiration) expires.set(k, o.expiration);
    },
  };
  return kv;
};
const patches = (n: number): Promise<string[]> =>
  Promise.all(Array.from({ length: n }, (_, i) => deflate(JSON.stringify({ ...PRESETS.Init(), name: `patch ${i}` }))));

describe('stored share links (the site side)', () => {
  it('stores a patch under the hash of its code, once, and serves it back', async () => {
    const kv = memoryKv();
    const code = await deflate(JSON.stringify(relocatedPatches['Oracle V']()));
    const r = await storeCode(kv, code);
    expect(r).toEqual({ id: await storeId(code) });
    const id = (r as { id: string }).id;
    expect(id).toHaveLength(ID_LENGTH);
    expect(await storeCode(kv, code)).toEqual({ id });
    expect(kv.map.size).toBe(3); // the patch and its two counters (the limits)
    expect(await fetchCode(kv, id)).toBe(code);
    expect(await fetchCode(kv, 'nope')).toBeNull();
    expect(await fetchCode(kv, 'AAAAAAAAAAAA')).toBeNull();
  });

  it('keeps only what looks like a patch', async () => {
    expect(await codeProblem('')).toMatch(/share code/);
    expect(await codeProblem('not base64!')).toMatch(/share code/);
    expect(await codeProblem(await deflate('{"hello":1}'))).toMatch(/Matryoshka/);
    expect(await codeProblem(await deflate('plain text'))).toMatch(/not a patch/);
    expect(await codeProblem('A'.repeat(STORE_MAX + 1))).toMatch(/over/);
    // a small code that inflates past the cap (a zip bomb)
    expect(await codeProblem(await deflate(' '.repeat(5_000_000)))).toMatch(/too large/);
    const kv = memoryKv();
    expect(await storeCode(kv, await deflate('{"hello":1}'))).toMatchObject({ status: 400 });
    expect(kv.map.size).toBe(0);
  });

  it('refuses a different code under an id that is taken (a hash collision)', async () => {
    const kv = memoryKv();
    const code = await deflate(JSON.stringify(PRESETS.Init()));
    kv.map.set(`p:${await storeId(code)}`, 'something else');
    expect(await storeCode(kv, code)).toMatchObject({ status: 409 });
  });
});

describe('stored share links: the limits', () => {
  const NOW = Date.UTC(2026, 11, 5, 10, 15); // 10:15 UTC: 45 minutes left in the hour, 13 h 45 min in the day
  const pIds = (kv: { map: Map<string, string> }): number => [...kv.map.keys()].filter((k) => k.startsWith('p:')).length;

  it('posting a patch already stored writes and counts nothing, even over the limits', async () => {
    const kv = memoryKv();
    const [code] = await patches(1);
    expect(await storeCode(kv, code!, '1.2.3.4', NOW)).toHaveProperty('id');
    expect(kv.puts).toBe(3); // the patch and its two counters
    for (let i = 0; i < 5; i++) expect(await storeCode(kv, code!, '1.2.3.4', NOW)).toHaveProperty('id');
    expect(kv.puts).toBe(3);
    for (const k of kv.map.keys()) if (!k.startsWith('p:')) kv.map.set(k, '9999');
    expect(await storeCode(kv, code!, '1.2.3.4', NOW)).toHaveProperty('id');
    expect(kv.puts).toBe(3);
  });

  it(`one address stores ${ADDRESS_LIMIT} new patches an hour, then gets 429 until the hour ends`, async () => {
    const kv = memoryKv();
    const codes = await patches(ADDRESS_LIMIT + 2);
    for (const c of codes.slice(0, ADDRESS_LIMIT)) expect(await storeCode(kv, c, '1.2.3.4', NOW)).toHaveProperty('id');
    const puts = kv.puts;
    expect(await storeCode(kv, codes[ADDRESS_LIMIT]!, '1.2.3.4', NOW)).toEqual({ status: 429, error: expect.stringMatching(/one address/), retryAfter: 45 * 60 });
    expect(kv.puts).toBe(puts);
    expect(pIds(kv)).toBe(ADDRESS_LIMIT);
    // another address is not held up, nor this one in the next hour
    expect(await storeCode(kv, codes[ADDRESS_LIMIT]!, '5.6.7.8', NOW)).toHaveProperty('id');
    expect(await storeCode(kv, codes[ADDRESS_LIMIT + 1]!, '1.2.3.4', NOW + 45 * 60_000)).toHaveProperty('id');
    // the counter expires a minute after its hour (KV's least expiry is 60 s ahead)
    const hour = Math.floor(NOW / 1000 / ADDRESS_WINDOW);
    // (keyed by a hash of the address: no address is kept)
    const counter = `r:${await storeId('1.2.3.4')}:${hour}`;
    expect(kv.map.get(counter)).toBe(String(ADDRESS_LIMIT));
    expect(kv.expires.get(counter)).toBe((hour + 1) * ADDRESS_WINDOW + 60);
    expect([...kv.map.keys()].some((k) => k.includes('1.2.3.4') || k.includes('5.6.7.8'))).toBe(false);
  });

  it(`the site stores ${SITE_LIMIT} new patches a UTC day, then gets 429 until midnight`, async () => {
    const kv = memoryKv();
    const day = Math.floor(NOW / 86_400_000);
    kv.map.set(`n:${day}`, String(SITE_LIMIT - 1));
    const [a, b] = await patches(2);
    expect(await storeCode(kv, a!, '1.2.3.4', NOW)).toHaveProperty('id');
    expect(kv.map.get(`n:${day}`)).toBe(String(SITE_LIMIT));
    expect(kv.expires.get(`n:${day}`)).toBe((day + 1) * 86_400 + 60);
    expect(await storeCode(kv, b!, '5.6.7.8', NOW)).toEqual({ status: 429, error: expect.stringMatching(/in a day/), retryAfter: (13 * 60 + 45) * 60 });
    expect(pIds(kv)).toBe(1);
  });

  it('a counter write KV refuses (one write per key per second) stores nothing: 429, try again in a second', async () => {
    const kv = memoryKv();
    const put = kv.put;
    kv.put = async (k, v, o) => {
      if (k.startsWith('n:')) throw new Error('KV PUT failed: 429 Too Many Requests');
      return put(k, v, o);
    };
    const [code] = await patches(1);
    expect(await storeCode(kv, code!, '1.2.3.4', NOW)).toEqual({ status: 429, error: 'the site is busy', retryAfter: 1 });
    expect(pIds(kv)).toBe(0);
  });

  it('a bad or oversized code is refused before anything is written or counted', async () => {
    const kv = memoryKv();
    expect(await storeCode(kv, await deflate('{"hello":1}'), '1.2.3.4', NOW)).toMatchObject({ status: 400 });
    expect(await storeCode(kv, 'A'.repeat(STORE_MAX + 1), '1.2.3.4', NOW)).toMatchObject({ status: 413 });
    expect(kv.puts).toBe(0);
  });

  it('counts an IPv6 address by its /64 and an IPv4 address as it is', () => {
    expect(addressKey('203.0.113.7')).toBe('203.0.113.7');
    expect(addressKey('')).toBe('unknown');
    expect(addressKey('2001:DB8:0:12:abcd::1')).toBe('2001:db8:0:12::/64');
    expect(addressKey('2001:db8:0000:0012:1:2:3:4')).toBe('2001:db8:0:12::/64');
    expect(addressKey('2001:db8::1')).toBe('2001:db8:0:0::/64');
    expect(addressKey('::1')).toBe('0:0:0:0::/64');
  });
});
