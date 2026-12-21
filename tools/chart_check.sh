#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The checker (D-1964) on one slice alone: its chart with the core buttons and each button group, at N held (default 3),
# P groups at a time (default 3: a 4-core, 16 GB runner at about 5 GB each). Exit 1 when any group's check finds a problem.
# CI's controls workflow runs one slice a job; the join check (npm run chart-join) answers for what a slice cannot reach.
#   tools/chart_check.sh S1 [HELD] [P]
set -u
cd "$(dirname "$0")/../web"
slice=$1
held=${2:-3}
par=${3:-3}
out=$(mktemp -d)
printf '%s\n' core play tempo layers keys verbs | xargs -P "$par" -I{} sh -c '
  c=$1; [ "$2" = core ] || c="$1/$2"
  if npm run -s chart-check -- --chart "$c" --held "$3" > "$4/$2.log" 2>&1; then grep -v "not in this slice" "$4/$2.log" | tail -3
  else grep -v "not in this slice" "$4/$2.log"; echo "::error::checker: $c at $3 held"; exit 1; fi' sh "$slice" {} "$held" "$out"
