#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Host test of the engine's ear guard and parameter clamp (firmware/test/ear_guard_test.c, D-1128, D-1129).
#   tools/ear_guard_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result -o build/ear_guard_test firmware/test/ear_guard_test.c -lm -lpthread
build/ear_guard_test
