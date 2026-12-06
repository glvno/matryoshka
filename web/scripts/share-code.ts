// SPDX-License-Identifier: GPL-3.0-only
// The share code of a share link, for a Community entry's `code` (community/submissions.json, issue #211): a `#p=` link's
// value as it is, a stored `#s=` link's fetched from the site (share.ts fetchStored). It checks that the code opens as a
// patch (decodeShare runs validatePatch) and prints the code and the patch's name.
//   npx vite-node scripts/share-code.ts 'https://matryoshka.lol/#s=…'
import { decodeShare, fetchStored, shareCodeOf, storedIdOf } from '../src/share';
import { DEFS } from '../src/modules';

const link = process.argv[2] ?? '';
const id = storedIdOf(link);
const code = shareCodeOf(link) ?? (id ? await fetchStored(id) : null);
if (!code) {
  console.error('usage: npx vite-node scripts/share-code.ts <a share link ending in #p=… or #s=…>');
  process.exit(1);
}
const patch = await decodeShare(code, DEFS);
console.error(`"${patch.name}": ${patch.modules.length} modules, ${code.length} characters`);
console.log(code);
