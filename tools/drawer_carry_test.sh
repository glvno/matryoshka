#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Compare every rendered half against the same transport with no load at the fade boundary.
set -eu
cd "$(dirname "$0")/.."
d=build/drawer-carry
mkdir -p "$d"
(cd web && node_modules/.bin/vite-node scripts/drawer-carry.ts)
${CC:-cc} -O1 -Wno-macro-redefined -o "$d/test" firmware/test/drawer_carry_test.c
"$d/test" song double-failure
for scenario in song cue pattern external stopped; do
    "$d/test" "$scenario" reference > "$d/reference"
    for mode in rebuild rollback; do
        "$d/test" "$scenario" "$mode" > "$d/result"
        cmp "$d/reference" "$d/result"
    done
    echo "drawer carry: $scenario matched uninterrupted playback and rollback"
done
