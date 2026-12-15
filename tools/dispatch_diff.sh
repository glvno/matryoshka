#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Does the panel dispatch its controls as it did? (#552) Builds firmware/test/dispatch_diff.c twice, against the firmware of
# git revision BASE and against the working tree's, feeds both the same input from the same seeds (random passes of the
# main loop, from an opening per seed: tools/dispatch_diff.c's comment), and compares what each did after every pass: the
# screen's pixels, the panel's state, the engine (its state and its audio), the LEDs, the stores and the MIDI out.
# Writes the coverage (gestures x the controls sheet's states exercised, and how often each row of the binding table fired)
# to build/dispatch_diff/cover.txt. Its output is deleted when the logs are equal; KEEP_DIFF=1 keeps it.
#   tools/dispatch_diff.sh [BASE [SEEDS [PASSES]]]     (default origin/main, 240 seeds of 400 passes)
set -e
cd "$(dirname "$0")/.."
BASE="${1:-origin/main}"
SEEDS="${2:-240}"
PASSES="${3:-400}"
T=build/dispatch_diff
rm -rf "$T" && mkdir -p "$T/base"
git archive "$BASE" firmware | tar -x -C "$T/base"
cp firmware/test/dispatch_diff.c "$T/base/firmware/test/"
CF="-O1 -w -Wno-macro-redefined"
gcc $CF -o "$T/base_dd" "$T/base/firmware/test/dispatch_diff.c" -lm & b=$!
gcc $CF -DDD_BIND_COUNT -o "$T/new_dd" firmware/test/dispatch_diff.c -lm & n=$!
wait $b && wait $n
"$T/base_dd" "$SEEDS" "$PASSES" "$T/base.log" & b=$!
"$T/new_dd" "$SEEDS" "$PASSES" "$T/new.log" "$T/cover.txt" & n=$!
wait $b && wait $n
if cmp -s "$T/base.log" "$T/new.log"; then
    echo "ok    the panel's dispatch: $(grep -c '' "$T/new.log") passes the same as $BASE ($SEEDS seeds of $PASSES)"
    head -1 "$T/cover.txt"
    grep '^binding rows fired' "$T/cover.txt"
    cp "$T/cover.txt" build/dispatch_diff_cover.txt
    [ -n "$KEEP_DIFF" ] || rm -rf "$T"
    exit 0
fi
n=$(cmp "$T/base.log" "$T/new.log" | sed -n 's/.* line \([0-9]*\).*/\1/p')
echo "DIFFERS from $BASE at line $n of $T/new.log (the seed, then the passes before it):"
grep -n '^seed' "$T/new.log" | awk -F: -v n="$n" '$1 <= n { s = $0 } END { print s }'
sed -n "$((n > 6 ? n - 6 : 1)),$((n - 1))p" "$T/new.log"
echo "base: $(sed -n "${n}p" "$T/base.log")"
echo "new:  $(sed -n "${n}p" "$T/new.log")"
exit 1
