// SPDX-License-Identifier: GPL-3.0-only
// The fixtures a chart's agreement runs start from (modern.ts RUNS), space separated: for scripts that run them all.
//   (in web/) npx vite-node scripts/controls-chart/list-runs.ts S3/keys
import { execFileSync } from 'node:child_process';
import { GROUPS, RUNS } from '../../src/controls-chart/modern/modern.ts';
import { agreementJobs } from './matrix.ts';

if (process.argv.includes('--ci')) {
  const { MODE = 'targeted', RC_SHA } = process.env;
  if (!['targeted', 'exhaustive', 'rc'].includes(MODE)) throw new Error(`Unknown controls mode: ${MODE}`);
  if (MODE === 'rc' && (!RC_SHA || RC_SHA !== execFileSync('git', ['rev-parse', 'HEAD'], { encoding: 'utf8' }).trim()))
    throw new Error('Expected the frozen commit');
  const full = MODE !== 'targeted';
  console.log(`charts=${JSON.stringify(full ? agreementJobs(Object.keys(RUNS), true) : [])}`);
  console.log(`groups=${JSON.stringify(full ? Object.keys(GROUPS).map((g) => g || 'core') : [])}`);
} else {
  const name = process.argv.at(-1)!;
  if (!RUNS[name]?.length) throw new Error(`No agreement fixtures for ${name}`);
  console.log(RUNS[name].join(' '));
}
