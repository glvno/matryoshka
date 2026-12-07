#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The boot guard's decision (firmware/src/bootguard.h, issue #1775) on the host: firmware/test/bootguard_test.c.
#   tools/bootguard_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
CC="${CC:-cc}"
$CC -O1 -Wall -Wextra -o build/bootguard_test firmware/test/bootguard_test.c
build/bootguard_test
