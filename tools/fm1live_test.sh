#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Host tests of FM-1 Live over USB (#1716): screen_mirror.c's own test from pfkellogg/fm1_open (unchanged), and Big
# Screen through the real LCD driver (firmware/test/fm1live_test.c).
#   tools/fm1live_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
${CC:-cc} -Wall -Wextra -Ifirmware/src -o build/screen_mirror_upstream_test firmware/src/screen_mirror.c \
    firmware/test/screen_mirror_upstream_test.c
build/screen_mirror_upstream_test
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -o build/fm1live_test firmware/test/fm1live_test.c
build/fm1live_test
