#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Adaptive just intonation in the C engine (firmware/src/engine.c ad_block, #1834) on the host: firmware/test/adapt_test.c.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -o build/adapt_test firmware/test/adapt_test.c -lm
build/adapt_test
