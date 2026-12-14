#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Bluetooth broadcast sync (firmware/src/ble_sync.h, D-1398, D-1399) on the host: the payload, the leader's choice, the
# follower's transport (start, the announced start, stop, Song Position, tempo, LOST), and the jitter suite (a leader's
# adverts with the radio's and the interrupts' timing, the follower's filter, each tick judged where the follower puts
# it: steady, CPU loads, crystals, packet loss, a tempo jump and a ramp), at the leader's two advertising intervals the
# rig tries, 30 ms (as made) and 50 ms (DIAG 228) (firmware/test/ble_sync_test.c). The jitter suite judges each tick on
# the follower's line; where the engine then plays the ticks handed to it (each on its sample, CLOCK OUT passing them
# on, the start and the stop) is tools/clock_out_test.sh's part, firmware/test/clock_out_test.c.
#   tools/ble_sync_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
for iv in 30000 50000; do
    ${CC:-cc} -O2 -Wall -Wextra -Wno-unused-function -DBS_IV_US=$iv $CFLAGS -o build/ble_sync_test firmware/test/ble_sync_test.c -lm
    build/ble_sync_test
done
