// SPDX-License-Identifier: GPL-3.0-only
// The released versions of CHANGELOG.md (changelog.ts) as sections, one per release with the anchor #v1.2.0 and a button
// that copies the release's link, and the list of releases that jumps to them. The changelog page (changelog-page.ts)
// and the editor's Changelog dialog (changelog-dialog.ts) both show them.
import { parseChangelog, releaseAnchor, renderBody } from './changelog';

const el = <K extends keyof HTMLElementTagNameMap>(tag: K, cls: string, text = ''): HTMLElementTagNameMap[K] => {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text) e.textContent = text;
  return e;
};

/** the releases in `md` the build knew of (`released`; null: every version heading) into `list`, their links into `toc`;
 *  `linkTo` is the address a release's Copy link copies; `noClipboard` what it does without a clipboard (its words) */
export function renderReleases(md: string, released: readonly string[] | null, list: HTMLElement, toc: Element,
  linkTo: (anchor: string) => string, noClipboard: (anchor: string) => string = () => 'Not copied'): void {
  for (const r of parseChangelog(md, released ? new Set(released) : null)) {
    const anchor = releaseAnchor(r.version);
    const section = el('section', 'cl-release');
    section.id = anchor;
    const head = el('div', 'cl-rhead');
    const h2 = el('h2', '');
    const self = el('a', '', `v${r.version}`);
    self.href = `#${anchor}`;
    h2.append(self);
    head.append(h2);
    if (r.date) {
      const time = el('time', '', r.date);
      time.dateTime = r.date;
      head.append(time);
    }
    const copy = el('button', 'cl-copy', 'Copy link');
    copy.type = 'button';
    copy.title = `Copy the link to v${r.version}`;
    copy.onclick = async () => {
      try {
        await navigator.clipboard.writeText(linkTo(anchor));
        copy.textContent = 'Copied';
      } catch {
        copy.textContent = noClipboard(anchor);
      }
      setTimeout(() => { copy.textContent = 'Copy link'; }, 1600);
    };
    head.append(copy);
    const body = el('div', 'cl-body');
    body.innerHTML = renderBody(r.body, anchor); // markdown-it with raw HTML off: the file's text is escaped (changelog.ts)
    section.append(head, body);
    list.append(section);

    const item = el('a', '', `v${r.version}`);
    item.href = `#${anchor}`;
    toc.append(item);
  }
}
