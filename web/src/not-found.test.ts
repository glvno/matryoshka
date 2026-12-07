// SPDX-License-Identifier: GPL-3.0-only
// public/404.html: Cloudflare Pages serves it with status 404 for any path that is not a file, but only when it sits at
// the top of the deployed folder (D-1756). Vite copies public/ to dist/ as it is, so public/404.html becomes dist/404.html.
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';

const page = readFileSync(new URL('../public/404.html', import.meta.url), 'utf8');
const config = readFileSync(new URL('../vite.config.ts', import.meta.url), 'utf8');

describe('the not-found page', () => {
  it('is copied to the top of dist: public/ is Vite\'s default public folder', () => {
    expect(config).not.toMatch(/publicDir/);
  });
  it('makes no requests: no scripts, no stylesheets or images from elsewhere', () => {
    expect(page).not.toMatch(/<script|<link|<img|src=/i);
  });
  it('links to the editor and the changelog', () => {
    expect(page).toContain('href="https://matryoshka.lol/"');
    expect(page).toContain('href="https://matryoshka.lol/changelog"');
  });
});
