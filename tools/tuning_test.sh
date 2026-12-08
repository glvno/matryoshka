#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The global tuning's firmware side (firmware/src/tuning.h, #1795) on the host: firmware/test/tuning_test.c.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-function -o build/tuning_test firmware/test/tuning_test.c
build/tuning_test
