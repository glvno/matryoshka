#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# MODERN's agreement runs (D-1966) for one slice: every button group, every fixture modern.ts RUNS names for it, at N held
# (default 2). Exit 1 when any run finds a difference or tests nothing. CI's controls workflow runs one slice a job.
#   tools/chart_agree.sh S1 [HELD]       (needs the panel fixtures: cd web && npx vite-node scripts/golden.ts --panel-fixtures)
set -u
cd "$(dirname "$0")/../web"
slice=$1
held=${2:-2}
fail=0
for g in "" /play /tempo /layers /keys /verbs; do
  for f in $(npx vite-node scripts/controls-chart/list-runs.ts "$slice$g"); do
    if ! npx vite-node scripts/controls-chart/agree.ts -- --chart "$slice$g" --fixture "$f" --held "$held"; then
      echo "::error::agreement $slice$g from $f at $held held: differences (above)"
      fail=1
    fi
  done
done
exit $fail
