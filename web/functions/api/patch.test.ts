// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { onRequestPost } from './patch';
import { ADDRESS_LIMIT, storeId, STORE_MAX, type Kv } from '../../src/share-store';
import { deflate } from '../../src/share';
import { PRESETS } from '../../src/presets';

const memoryKv = (): Kv & { map: Map<string, string> } => {
  const map = new Map<string, string>();
  return { map, get: async (k) => map.get(k) ?? null, put: async (k, v) => void map.set(k, v) };
};
const post = (env: { PATCHES: Kv }, body: string, ip = '198.51.100.9', headers: Record<string, string> = {}): Promise<Response> =>
  Promise.resolve(onRequestPost({ request: new Request('https://matryoshka.lol/api/patch', { method: 'POST', body, headers: { 'cf-connecting-ip': ip, ...headers } }), env, params: {} }));

describe('POST /api/patch', () => {
  it('stores a patch and answers its id; the same patch again is the same id, written once', async () => {
    const env = { PATCHES: memoryKv() };
    const code = await deflate(JSON.stringify(PRESETS.Init()));
    for (let i = 0; i < 3; i++) {
      const r = await post(env, `${code}\n`);
      expect(r.status).toBe(200);
      expect(await r.json()).toEqual({ id: await storeId(code) });
    }
    expect([...env.PATCHES.map.keys()].filter((k) => k.startsWith('p:'))).toHaveLength(1);
  });

  it('answers 429 with Retry-After once the address has stored its new patches for the hour', async () => {
    const env = { PATCHES: memoryKv() };
    const codes = await Promise.all(Array.from({ length: ADDRESS_LIMIT + 1 }, (_, i) => deflate(JSON.stringify({ ...PRESETS.Init(), name: `p${i}` }))));
    for (const c of codes.slice(0, ADDRESS_LIMIT)) expect((await post(env, c)).status).toBe(200);
    const r = await post(env, codes[ADDRESS_LIMIT]!);
    expect(r.status).toBe(429);
    const wait = Number(r.headers.get('retry-after'));
    expect(wait).toBeGreaterThanOrEqual(1);
    expect(wait).toBeLessThanOrEqual(3600);
    expect(await r.json()).toEqual({ error: expect.stringMatching(/one address/) });
    // counted by address: another one stores it
    expect((await post(env, codes[ADDRESS_LIMIT]!, '2001:db8::5')).status).toBe(200);
  });

  it('refuses an oversized body by its length, and a bad code, without a Retry-After', async () => {
    const env = { PATCHES: memoryKv() };
    expect((await post(env, 'A', undefined, { 'content-length': String(STORE_MAX + 65) })).status).toBe(413);
    const r = await post(env, 'not a code!');
    expect(r.status).toBe(400);
    expect(r.headers.get('retry-after')).toBeNull();
    expect(env.PATCHES.map.size).toBe(0);
  });
});
