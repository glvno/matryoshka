// SPDX-License-Identifier: GPL-3.0-only
// changelog.html: the released versions of CHANGELOG.md (changelog-view.ts), one section per release with the anchor
// #v1.2.0 and a button that copies the release's link, for announcing it; its group headings (### On the FM-1) have
// anchors under it, #v1.3.0-on-the-fm-1.
import changelogMd from '../../CHANGELOG.md?raw';
import { inlineWordmarks } from './brand';
import { renderReleases } from './changelog-view';

/** the address of a release's anchor on this page, without a query or another fragment */
const linkTo = (anchor: string): string => `${location.origin}${location.pathname}#${anchor}`;

// only versions whose release tag the build knew (vite.config.ts __RELEASED__; null: no tag list, every version heading)
renderReleases(changelogMd, __RELEASED__, document.getElementById('releases')!, document.querySelector('.cl-toc')!, linkTo, (anchor) => {
  history.replaceState(null, '', `#${anchor}`); // no clipboard: the address bar holds the link
  return 'In the address bar';
});

// the sections are made after the page loaded, so the browser has not scrolled to the address's anchor yet
const target = location.hash ? document.getElementById(decodeURIComponent(location.hash.slice(1))) : null;
target?.scrollIntoView();
void inlineWordmarks();
