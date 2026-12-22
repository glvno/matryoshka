// SPDX-License-Identifier: GPL-3.0-only
// From candidate02 root: node build/groove-audit/run.mjs. Offline. No product edits.
import { readFileSync, writeFileSync, unlinkSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
const dir='build/groove-audit/', mirror=dir+'builder-snapshot.ts';
// Give the offline probe access to over-limit candidates before the solver discards them.
const src=readFileSync('web/src/groove-pair.ts','utf8').replaceAll("from './", "from '../../web/src/");
writeFileSync(mirror,src+'\nexport {prepare,build};\n',{flag:'wx'});
try { execFileSync('node_modules/.bin/vite-node',['../'+dir+(process.argv[2]??'audit.ts')],{cwd:'web',stdio:'inherit'}); }
finally { unlinkSync(mirror); }
