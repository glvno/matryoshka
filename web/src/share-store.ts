// SPDX-License-Identifier: GPL-3.0-only
// Stored share links: every shared patch is kept on the site (Cloudflare Pages Functions, the KV namespace bound as
// PATCHES; web/functions/api/patch*.ts) and shared as `#s=<id>` (share.ts handOut). The id is the start of the SHA-256 of the
// share code, so the same patch always gets the same id and an entry is never overwritten. The server keeps only what
// looks like a patch (inflates within a cap, a JSON object with version, modules and cables); the app runs validatePatch
// when it opens one, as for any link. New entries are rate-limited per address and per site (storeCode); posting a patch
// that is already stored writes nothing. No imports: the functions bundle this file and nothing else of the app.

/** the longest share code the site stores (deflated, base64url characters) */
export const STORE_MAX = 400_000;
/** the most a stored code may inflate to (bytes of JSON) */
export const INFLATED_MAX = 4_000_000;
/** a stored link's id: 12 base64url characters (72 bits of the hash) */
export const ID_LENGTH = 12;
export const isStoreId = (s: string): boolean => new RegExp(`^[A-Za-z0-9_-]{${ID_LENGTH}}$`).test(s);
const CODE_RE = /^[A-Za-z0-9_-]+$/;
/** how many new patches one address (an IPv4 address, or an IPv6 /64) may store per window */
export const ADDRESS_LIMIT = 20;
/** the address window: an hour (seconds) */
export const ADDRESS_WINDOW = 3600;
/** how many new patches the whole site stores per UTC day (with the two counters, at most 3 KV writes each) */
export const SITE_LIMIT = 300;
const DAY = 86_400;

export const b64url = (bytes: Uint8Array): string => {
  let bin = '';
  for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(bin).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
};
export const unb64url = (s: string): Uint8Array => {
  const t = s.replace(/-/g, '+').replace(/_/g, '/');
  const bin = atob(t + '='.repeat((4 - (t.length % 4)) % 4));
  return Uint8Array.from(bin, (c) => c.charCodeAt(0));
};

/** the id a code is stored under */
export async function storeId(code: string): Promise<string> {
  return b64url(new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(code)))).slice(0, ID_LENGTH);
}

/** inflate a share code, giving up past `max` bytes (a small code can inflate to a great deal) */
export async function inflateCapped(code: string, max = INFLATED_MAX): Promise<string> {
  const stream = new Blob([unb64url(code) as BlobPart]).stream().pipeThrough(new DecompressionStream('deflate-raw') as unknown as ReadableWritablePair<Uint8Array, Uint8Array>);
  const reader = stream.getReader();
  const parts: Uint8Array[] = [];
  let size = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    size += value.length;
    if (size > max) {
      await reader.cancel();
      throw new Error('the patch is too large');
    }
    parts.push(value);
  }
  const all = new Uint8Array(size);
  let at = 0;
  for (const p of parts) all.set(p, (at += p.length) - p.length);
  return new TextDecoder().decode(all);
}

/** why the site will not store this code, or null: it must look like a patch */
export async function codeProblem(code: string): Promise<string | null> {
  if (!code || !CODE_RE.test(code)) return 'not a share code';
  if (code.length > STORE_MAX) return `over ${STORE_MAX} characters`;
  let p: unknown;
  try {
    p = JSON.parse(await inflateCapped(code));
  } catch (e) {
    return `not a patch: ${(e as Error).message}`;
  }
  const o = p as { version?: unknown; modules?: unknown; cables?: unknown } | null;
  if (!o || typeof o !== 'object' || (o.version !== 1 && o.version !== 2) || !Array.isArray(o.modules) || !Array.isArray(o.cables)) return 'not a Matryoshka patch';
  return null;
}

/** the part of a KV namespace the store uses */
export interface Kv {
  get(key: string): Promise<string | null>;
  put(key: string, value: string, options?: { expiration?: number }): Promise<void>;
}
const key = (id: string): string => `p:${id}`;

/** what a request is counted under: an IPv4 address as it is, an IPv6 address by its /64 (one subscriber's block) */
export function addressKey(ip: string): string {
  if (!ip.includes(':')) return ip || 'unknown';
  const [head, tail] = ip.toLowerCase().split('::');
  const h = head ? head.split(':') : [];
  const t = tail ? tail.split(':') : [];
  const groups = tail === undefined ? h : [...h, ...Array<string>(Math.max(0, 8 - h.length - t.length)).fill('0'), ...t];
  return `${groups.slice(0, 4).map((g) => g.replace(/^0+(?=.)/, '')).join(':')}::/64`;
}

export type StoreResult = { id: string } | { status: number; error: string; retryAfter?: number };

/** store a code (POST /api/patch) for `address` (addressKey): its id, or an HTTP status and why not (with 429, the
 *  seconds to wait). A patch already stored answers its id and writes and counts nothing. A new one is counted against
 *  ADDRESS_LIMIT per ADDRESS_WINDOW and SITE_LIMIT per UTC day, in KV keys that expire with their window
 *  (`r:<hash of the address>:<window>`, so no address is kept; `n:<day>`); both counters are written before the patch,
 *  so a write KV refuses (it takes one write per key per second) stores nothing. KV is eventually consistent, so the
 *  counts are approximate across locations. */
export async function storeCode(kv: Kv, code: string, address = 'unknown', now = Date.now()): Promise<StoreResult> {
  if (code.length > STORE_MAX) return { status: 413, error: `over ${STORE_MAX} characters` };
  const [id, who] = await Promise.all([storeId(code), storeId(address)]);
  const t = Math.floor(now / 1000);
  const win = Math.floor(t / ADDRESS_WINDOW);
  const day = Math.floor(t / DAY);
  const counters = [
    { key: `r:${who}:${win}`, limit: ADDRESS_LIMIT, ends: (win + 1) * ADDRESS_WINDOW, error: `the most new patches one address may store in an hour is ${ADDRESS_LIMIT}` },
    { key: `n:${day}`, limit: SITE_LIMIT, ends: (day + 1) * DAY, error: `the site has stored the ${SITE_LIMIT} new patches it takes in a day` },
  ];
  const [there, counts] = await Promise.all([kv.get(key(id)), Promise.all(counters.map(async (c) => Number(await kv.get(c.key)) || 0))]);
  if (there === code) return { id };
  for (const [i, c] of counters.entries()) if (counts[i]! >= c.limit) return { status: 429, error: c.error, retryAfter: Math.max(1, c.ends - t) };
  const problem = await codeProblem(code);
  if (problem) return { status: 400, error: problem };
  if (there !== null) return { status: 409, error: 'another patch has this id' }; // (a 72-bit hash collision)
  try {
    // (KV wants an expiry at least 60 s ahead)
    await Promise.all(counters.map((c, i) => kv.put(c.key, String(counts[i]! + 1), { expiration: c.ends + 60 })));
  } catch {
    return { status: 429, error: 'the site is busy', retryAfter: 1 };
  }
  await kv.put(key(id), code);
  return { id };
}

/** a stored code (GET /api/patch/<id>), or null */
export async function fetchCode(kv: Kv, id: string): Promise<string | null> {
  return isStoreId(id) ? kv.get(key(id)) : null;
}
