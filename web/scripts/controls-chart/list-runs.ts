// SPDX-License-Identifier: GPL-3.0-only
// The fixtures a chart's agreement runs start from (modern.ts RUNS), space separated: for scripts that run them all.
//   (in web/) npx vite-node scripts/controls-chart/list-runs.ts S3/keys
import { execFileSync } from 'node:child_process';
import { GROUPS, RUNS } from '../../src/controls-chart/modern/modern.ts';
import { agreementJobs } from './matrix.ts';

if (process.argv.includes('--ci')) {
  const { MODE, BASE, RC_SHA } = process.env;
  const git = (...args: string[]) => execFileSync('git', args, { encoding: 'utf8' }).trim();
  if (MODE === 'rc' && (!RC_SHA || RC_SHA !== git('rev-parse', 'HEAD'))) throw new Error('Expected the frozen commit');
  const full = MODE === 'nightly' || MODE === 'rc';
  const changed = full ? [] : git('diff', '--name-only', `${BASE && !/^0+$/.test(BASE) ? BASE : 'HEAD^'}...HEAD`).split('\n');
  const slices = ['steps', 'tracks', 'device', 'song', 'steprec', 'take', 'menu', 'cards'];
  const hits = slices.flatMap((s, i) => changed.includes(`web/src/controls-chart/modern/slices/${s}.ts`) ? [`S${i + 1}`] : []);
  const shared = full || changed.some((p) => p === '.github/workflows/controls.yml' ||
    /^web\/(src\/controls(-layout)?\.ts|scripts\/controls-chart\/|src\/controls-chart\/(?!modern\/slices\/|.*\.test\.ts$).*\.ts$)/.test(p));
  const panel = changed.some((p) => /^firmware\/(src\/(.*ui\.c|panel\.c|menu\.c|palette\.c|midi_learn\.c|controls\.h|poly_edit\.h|oct_leds\.h)|test\/(statechart_agree\.c|controls_test\.h|panel_test\.c|host_ui\.h))$/.test(p) || p === 'web/scripts/golden.ts');
  const charts = Object.keys(RUNS).filter((name) => {
    const ids = name === 'mini' ? ['S1', 'S2'] : name.split('/')[0].split('+');
    return shared || panel || ids.some((s) => hits.includes(s));
  });
  console.log(`charts=${JSON.stringify(agreementJobs(charts, full))}`);
  console.log(`groups=${JSON.stringify(shared || hits.length || changed.includes('web/src/controls-chart/proof.json') ? Object.keys(GROUPS).map((g) => g || 'core') : [])}`);
  console.log(`check=${shared || hits.length > 0}`);
  console.log(`held=${full ? 3 : 2}`);
} else {
  const name = process.argv.at(-1)!;
  if (!RUNS[name]?.length) throw new Error(`No agreement fixtures for ${name}`);
  console.log(RUNS[name].join(' '));
}
