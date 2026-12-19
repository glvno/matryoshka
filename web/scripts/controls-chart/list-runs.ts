// SPDX-License-Identifier: GPL-3.0-only
// The fixtures a chart's agreement runs start from (modern.ts RUNS), space separated: for scripts that run them all.
//   (in web/) npx vite-node scripts/controls-chart/list-runs.ts S3/keys
import { RUNS } from '../../src/controls-chart/modern/modern.ts';
console.log((RUNS[process.argv[2]] ?? []).join(' '));
