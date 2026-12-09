#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The Wavetable's tables built at load (engine.c wt_build, D-190): sample for sample the tables tools/gen_wavetables.py
# writes, and the sine when a patch leaves no room for them (D-1475), on the host: firmware/test/wt_build_test.c, with
# the golden kits `wavetable` (four Wavetables) and `chorus` (none; build/golden, made here when missing).
set -e
cd "$(dirname "$0")/.."
mkdir -p build
[ -f build/golden/wavetable.m1p ] || (cd web && npx vite-node scripts/golden.ts)
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -o build/wt_build_test firmware/test/wt_build_test.c -lm -lpthread
build/wt_build_test build/golden/wavetable.m1p build/golden/chorus.m1p
