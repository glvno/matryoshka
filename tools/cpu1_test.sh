#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The second core's give-up and bar with its record (firmware/hal/fm1_cpu1.h, issues #271, #1702) on the host:
# firmware/test/cpu1_test.c.
#   tools/cpu1_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
CC="${CC:-cc}"
$CC -O1 -Wall -Wextra -Wno-int-to-pointer-cast -o build/cpu1_test firmware/test/cpu1_test.c   # (the start's register addresses)
build/cpu1_test
