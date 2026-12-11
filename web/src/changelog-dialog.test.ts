// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
// The editor's Changelog (#1872): CHANGELOG.md's releases in a dialog over the editor, the full page a link in its head;
// its own links scroll it and leave the address (the view's) alone.
import { describe, expect, it } from 'vitest';
import { openChangelog } from './changelog-dialog';

describe('the Changelog dialog', () => {
  it('opens over the editor with the releases, a link to the full page, and links that keep the address', () => {
    const dialog = document.createElement('dialog');
    dialog.showModal = function (this: HTMLDialogElement) { this.setAttribute('open', ''); };   // (jsdom's dialog lacks showModal)
    document.body.append(dialog);
    history.replaceState(null, '', '/#library');
    openChangelog(dialog);
    expect(dialog.open).toBe(true);
    const releases = dialog.querySelectorAll('.cl-release');
    expect(releases.length).toBeGreaterThan(0);
    expect(dialog.querySelector<HTMLAnchorElement>('a.cl-full')!.getAttribute('href')).toBe('./changelog');
    const jump = dialog.querySelector<HTMLAnchorElement>('.cl-toc a')!;
    let scrolled = '';
    for (const r of releases) (r as HTMLElement).scrollIntoView = function (this: HTMLElement) { scrolled = this.id; };
    jump.click();
    expect(scrolled).toBe(jump.hash.slice(1));
    expect(location.hash).toBe('#library');
    openChangelog(dialog);   // (again: built once)
    expect(dialog.querySelectorAll('.cl-release').length).toBe(releases.length);
  });
});
