// SPDX-License-Identifier: GPL-3.0-only
// The editor's Changelog (#1872, D-632): the changelog page's releases (changelog-view.ts) in a dialog over the editor,
// so Escape or × brings the patch back. Loaded the first time it opens (main.ts), with CHANGELOG.md and markdown-it; the
// full page stays a link in its head. Its links to a release or a group heading scroll the dialog; the address is left
// alone, as it names the view (main.ts showAddress).
import changelogMd from '../../CHANGELOG.md?raw';
import './changelog-releases.css';
import { renderReleases } from './changelog-view';

/** the changelog page, where Copy link points */
const PAGE = new URL('./changelog', location.href).href.split('#')[0];

/** builds the Changelog into `dialog` (once) and opens it */
export function openChangelog(dialog: HTMLDialogElement): void {
  if (!dialog.childElementCount) build(dialog);
  if (!dialog.open) dialog.showModal();
}

function build(dialog: HTMLDialogElement): void {
  dialog.innerHTML = `<div class="shead"><span class="mtag util">LOG</span><span class="stitle" id="changelog-title">Changelog</span>
    <a class="cl-full" href="./changelog" target="_blank" rel="noopener" title="The changelog as its own page, in a new tab">Full page ↗</a>
    <form method="dialog"><button class="help-close" aria-label="Close" title="Close (Esc)">×</button></form></div>
    <div class="cl-scroll"><p class="cl-intro">What changed in each release of the web editor and the FM-1 firmware, which are released together.</p>
    <nav class="cl-toc" aria-label="Releases"></nav><div class="cl-list"></div></div>`;
  const scroll = dialog.querySelector<HTMLElement>('.cl-scroll')!;
  renderReleases(changelogMd, __RELEASED__, dialog.querySelector('.cl-list')!, dialog.querySelector('.cl-toc')!, (anchor) => `${PAGE}#${anchor}`);
  scroll.addEventListener('click', (e) => {
    const a = (e.target as Element).closest<HTMLAnchorElement>('a[href^="#"]');
    if (!a) return;
    e.preventDefault();
    const id = decodeURIComponent(a.hash.slice(1));
    [...scroll.querySelectorAll<HTMLElement>('[id]')].find((x) => x.id === id)?.scrollIntoView({ block: 'start' });
  });
}
