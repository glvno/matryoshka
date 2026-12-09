#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# MIDI clock in (D-452, #870, firmware/src/clock_in.h) on the host: a looper's clock with stalls, bursts and restarts, the
# Steps tracks on its ticks, and the steps' timing from jittered and bunched clock (#1776, firmware/test/clock_in_test.c).
#   tools/clock_in_test.sh                 every check
#   tools/clock_in_test.sh --jitter        the timing alone
#   tools/clock_in_test.sh --before BASE   the timing of the firmware at BASE (a commit before the follower), for comparison
set -e
cd "$(dirname "$0")/.."
mkdir -p build
CFLAGS="-O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter"
if [ "$1" = "--before" ]; then
    src=build/clock-in-before
    rm -rf "$src"
    mkdir -p "$src"
    git archive "$2" firmware | tar -x -C "$src"
    cp firmware/test/clock_in_test.c "$src/firmware/test/"
    ${CC:-cc} $CFLAGS -DBEFORE -o build/clock_in_before "$src/firmware/test/clock_in_test.c" -lm
    rm -rf "$src"
    JITTER_ONLY=1 build/clock_in_before
    exit 0
fi
${CC:-cc} $CFLAGS -o build/clock_in_test firmware/test/clock_in_test.c -lm
if [ "$1" = "--jitter" ]; then
    JITTER_ONLY=1 build/clock_in_test
else
    build/clock_in_test
fi
