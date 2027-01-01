// SPDX-License-Identifier: GPL-3.0-only
// A patch as a link. Every share is stored on the site (share-store.ts, web/functions/) and handed out as `#s=<id>`, a
// short link whatever the patch's size. When storing fails (offline, the site's limits, a KV error), the fallback is the
// plain link: the patch JSON (layout and assemblies included) deflated and base64url-encoded in the URL fragment, `#p=…`,
// without the card positions when the whole of it is over LINK_MAX characters (the assemblies stay; the editor tidies the
// pile it opens as). Opening either loads the patch into the editor without touching the saved one until the user acts;
// a `#p=` link keeps opening forever.
import { DEFS } from './modules';
import { validatePatch, type ModuleDef, type Patch } from './patch';
import { SITE_URL } from './site';
import { b64url, inflateCapped, isStoreId, STORE_MAX } from './share-store';
import { portablePatch, withFactoryPatterns } from './pattern-store';
import { sampleNumbers } from './instrument-library';

export const LINK_MAX = 8000;

async function pipe(bytes: Uint8Array, stream: CompressionStream | DecompressionStream): Promise<Uint8Array> {
  const out = new Blob([bytes as BlobPart]).stream().pipeThrough(stream as unknown as ReadableWritablePair<Uint8Array, Uint8Array>);
  return new Uint8Array(await new Response(out).arrayBuffer());
}

export async function deflate(text: string): Promise<string> {
  return b64url(await pipe(new TextEncoder().encode(text), new CompressionStream('deflate-raw')));
}

export async function inflate(code: string): Promise<string> {
  return inflateCapped(code);
}

export interface Share {
  /** the plain `#p=` link, the fallback when storing fails: its fragment value and the whole link (with the layout when
   *  that was asked for and fits under LINK_MAX) */
  code: string;
  link: string;
  /** the plain link's length in characters */
  length: number;
  /** the card positions are in `link` */
  layout: boolean;
  /** `link` is under LINK_MAX: it can be the fallback when storing fails */
  fits: boolean;
  /** the code a stored link holds: the form asked for (with the layout unless it was unticked) while the site takes it */
  store: string;
  /** the card positions are in `store` */
  storeLayout: boolean;
  /** neither the site nor a `#p=` link can hold it: Save file instead */
  tooLong: boolean;
}

/** the patch without its card positions (and frame sizes, and the view): the cards open as a pile the editor tidies.
 *  The assemblies stay: which modules they hold is the patch's structure (device pages, poly racks), not layout. The
 *  comment boxes go: placed among cards that are tidied anew, they would point at the wrong ones (#518; the notes stay).
 *  A parameter appended in a later format (`since`) that sits at its default goes too, as a patch binary leaves it out;
 *  validatePatch puts it back on opening. One whose absence migrates an older patch (`grew`: the Delay's length) stays */
const slim = (p: Patch): Patch => {
  const lean = (m: Patch['modules'][number]): Patch['modules'][number]['params'] => {
    const out = { ...m.params };
    for (const pd of DEFS[m.type]?.params ?? []) if (pd.since !== undefined && !pd.grew && out[pd.name] === pd.default) delete out[pd.name];
    return out;
  };
  const s: Patch = { ...p, modules: p.modules.map((m) => ({ ...m, x: 0, y: 0, params: lean(m) })) };
  if (p.assemblies) s.assemblies = p.assemblies.map(({ size: _s, frameSize: _f, ...a }) => ({ ...a, x: 0, y: 0 }));
  delete s.view;
  delete s.comments;
  return s;
};

/** where the app lives (site.ts): the base of a link made outside a browser page (tests, scripts) */
export const PAGES_URL = SITE_URL;
const here = (): string => (typeof location === 'undefined' ? PAGES_URL : location.href);

/**
 * A patch as a link: what a stored link holds (`store`, handed out by `handOut`) and the plain `#p=` link that is the
 * fallback. Both carry the layout (`layout`, the default) unless it was unticked; the plain link also drops it when the
 * whole patch does not fit under LINK_MAX characters (the assemblies are always kept). A link carries every pattern
 * inside the patch and no link to a pattern store (portablePatch, G2 of #1202): a link belongs to one FM-1, and whoever
 * opens it may have another or none. A link made before 1.26 left out the patterns its factory links held: decodeShare
 * puts them back (#923).
 */
export async function encodeShare(patch: Patch, opts: { layout?: boolean; base?: string } = {}): Promise<Share> {
  const p = portablePatch(patch);
  if (patch.modules.some(m => m.instrumentLink) && p.modules.some(m => m.type === 'sampler')) {
    const samples = new Set<number>();
    sampleNumbers(p, [], samples);
    if (samples.size) throw new Error('A link cannot include this project’s samples. Choose Save file (.json) instead.');
  }
  const base = opts.base ?? here();
  const make = (code: string): { code: string; link: string; length: number } => {
    const link = shareLink(code, base);
    return { code, link, length: link.length };
  };
  const full = make(await deflate(JSON.stringify(p)));
  const wanted = opts.layout !== false;
  // (a full form that fits a plain link fits the site too: LINK_MAX is far under STORE_MAX)
  const lean = wanted && full.length <= LINK_MAX ? null : make(await deflate(JSON.stringify(slim(p))));
  const plain = lean ?? full;
  const kept = wanted && full.code.length <= STORE_MAX ? full : lean!;
  return { ...plain, layout: !lean, fits: plain.length <= LINK_MAX, store: kept.code, storeLayout: kept === full, tooLong: kept.code.length > STORE_MAX };
}

/** the API that stores and serves patches (web/functions/api/patch*.ts): on the page's own site */
const api = (path: string): string => new URL(`/api/patch${path}`, typeof location === 'undefined' ? PAGES_URL : location.origin).href;

/** "in 5 minutes": a Retry-After in words */
export function retryText(seconds: number): string {
  if (!(seconds > 0)) return 'later';
  const [n, unit] = seconds < 60 ? [Math.ceil(seconds), 'second'] : seconds < 3600 ? [Math.ceil(seconds / 60), 'minute'] : [Math.ceil(seconds / 3600), 'hour'];
  return `in ${n} ${unit}${n === 1 ? '' : 's'}`;
}

/** store a share code on the site: its id. A 429 (share-store.ts storeCode's limits) throws why and when to try again. */
export async function storeShare(code: string, fetchImpl: typeof fetch = fetch): Promise<string> {
  let r: Response;
  try {
    r = await fetchImpl(api(''), { method: 'POST', headers: { 'content-type': 'text/plain' }, body: code });
  } catch {
    throw new Error('the site could not be reached');
  }
  const body = (await r.json().catch(() => ({}))) as { id?: unknown; error?: unknown };
  const why = typeof body.error === 'string' ? body.error : null;
  if (r.status === 429) throw new Error(`${why ?? 'too many patches stored'}; try again ${retryText(Number(r.headers.get('retry-after')))}`);
  if (!r.ok || typeof body.id !== 'string' || !isStoreId(body.id)) throw new Error(why ?? `the site answered ${r.status}`);
  return body.id;
}

/** a stored patch's code */
export async function fetchStored(id: string, fetchImpl: typeof fetch = fetch): Promise<string> {
  const r = await fetchImpl(api(`/${id}`));
  if (r.status === 404) throw new Error('no patch is stored under this link');
  if (!r.ok) throw new Error(`the site answered ${r.status}`);
  return (await r.text()).trim();
}

export interface HandedOut {
  link: string;
  length: number;
  /** the card positions are in it */
  layout: boolean;
  stored: boolean;
  /** storing failed and this is the `#p=` fallback: why */
  fallback?: string;
}

/** the link to hand out: the patch stored on the site (`#s=`), or that failing the plain `#p=` one while it fits. The
 *  same patch always gets the same id, and the site writes nothing for one it already holds. Throws when nothing can be
 *  handed out. */
export async function handOut(s: Share, opts: { base?: string; store?: (code: string) => Promise<string> } = {}): Promise<HandedOut> {
  if (s.tooLong) throw new Error('the patch is too big for a link: save the file instead');
  try {
    const link = storedLink(await (opts.store ?? storeShare)(s.store), opts.base);
    return { link, length: link.length, layout: s.storeLayout, stored: true };
  } catch (e) {
    if (!s.fits) throw new Error(`the patch is too big for a plain link and the site could not store it (${(e as Error).message})`);
    return { link: s.link, length: s.length, layout: s.layout, stored: false, fallback: (e as Error).message };
  }
}

/** what to say once a handed-out link is copied (`host`: the site that keeps stored patches) */
export function copiedText(h: HandedOut, host: string): string {
  const tidied = h.layout ? '' : ', without the layout: the cards are tidied when it opens';
  if (h.stored) return `Link copied. The patch is kept on ${host}${tidied}.`;
  return `Link copied, but ${host} could not store the patch (${h.fallback}). The link holds the whole patch instead: ${h.length.toLocaleString('en')} characters${tidied}.`;
}

/** copy a link that is still being made (storing the patch takes a trip to the site). Call it within the press, before
 *  any await: Safari lets a page write the clipboard only there, so the text goes in as a promise in a ClipboardItem.
 *  Without ClipboardItem the text is written once it is ready. Rejects when `text` does. */
export async function copyWhenReady(text: Promise<string>): Promise<void> {
  if (typeof ClipboardItem !== 'undefined' && typeof navigator.clipboard.write === 'function')
    await navigator.clipboard.write([new ClipboardItem({ 'text/plain': text.then((t) => new Blob([t], { type: 'text/plain' })) })]);
  else await navigator.clipboard.writeText(await text);
}

export async function decodeShare(code: string, defs: Record<string, ModuleDef>): Promise<Patch> {
  return withFactoryPatterns(validatePatch(JSON.parse(await inflate(code)), defs));
}

/** the `p` value of a link's fragment (`#p=…`), or null */
export const shareCodeOf = (url: string): string | null => fragmentValue(url, 'p');
/** the `s` value of a stored link's fragment (`#s=…`), or null */
export const storedIdOf = (url: string): string | null => {
  const id = fragmentValue(url, 's');
  return id && isStoreId(id) ? id : null;
};
function fragmentValue(url: string, name: string): string | null {
  const i = url.indexOf('#');
  if (i < 0) return null;
  const m = new RegExp(`(?:^|&)${name}=([A-Za-z0-9_-]+)`).exec(url.slice(i + 1));
  return m ? m[1] : null;
}

/** the patch a link holds, `#p=` or `#s=` (fetched from the site), or null when it is neither */
export async function openShareLink(url: string, defs: Record<string, ModuleDef>, fetchImpl: typeof fetch = fetch): Promise<Patch | null> {
  const code = shareCodeOf(url);
  if (code) return decodeShare(code, defs);
  const id = storedIdOf(url);
  return id ? decodeShare(await fetchStored(id, fetchImpl), defs) : null;
}

/** a link holds a patch (`#p=` or `#s=`) */
export const isShareLink = (url: string): boolean => !!(shareCodeOf(url) ?? storedIdOf(url));

export const shareLink = (code: string, base = here()): string => `${base.split('#')[0]}#p=${code}`;
export const storedLink = (id: string, base = here()): string => `${base.split('#')[0]}#s=${id}`;
