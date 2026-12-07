#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Factory updates reach untouched slots (firmware/src/bank_upgrade.h, D-887) on the host: firmware/test/bank_upgrade_test.c
# (the bank over RAM NOR, the firmware tier and the factory region merged, a power cut after every byte, an update from
# 1.36.x with v1.36.4's factory region image: D-185, needs the tag, CI checks out with fetch-depth 0; an update from 1.37.x
# with v1.37.0's image, the one web/public/firmware/factory/ keeps for it: D-187).
#   tools/bank_upgrade_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
git show v1.36.4:web/public/firmware/matryoshka-factory.bin > build/factory-region-v1.36.4.bin
${CC:-cc} -O2 -Wall -Wextra -Wno-unused-function -o build/bank_upgrade_test firmware/test/bank_upgrade_test.c
build/bank_upgrade_test build/factory-region-v1.36.4.bin
