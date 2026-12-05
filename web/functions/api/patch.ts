// SPDX-License-Identifier: GPL-3.0-only
// POST /api/patch: store a share code too long for a `#p=` link (share-store.ts); answers { id } or { error }, and with
// 429 (too many new patches from the address or the site: storeCode) a Retry-After in seconds.
import { addressKey, STORE_MAX, storeCode } from '../../src/share-store';
import type { Handler } from '../types';

export const onRequestPost: Handler = async ({ request, env }) => {
  if (Number(request.headers.get('content-length')) > STORE_MAX + 64) return Response.json({ error: 'the patch is too large' }, { status: 413 });
  // (Cloudflare sets CF-Connecting-IP to the client's address)
  const r = await storeCode(env.PATCHES, (await request.text()).trim(), addressKey(request.headers.get('cf-connecting-ip') ?? ''));
  if ('id' in r) return Response.json(r);
  return Response.json({ error: r.error }, { status: r.status, headers: r.retryAfter ? { 'retry-after': String(r.retryAfter) } : {} });
};
