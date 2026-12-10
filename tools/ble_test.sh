#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Bluetooth MIDI on the host (#1767, firmware/test/ble_test.c): the link layer's supervision timeout and advertising
# again, its control-message counters (DIAG 215), BLE-MIDI timestamps both ways, the incoming send times (D-1397) and
# FM-1 LINK's clock from one FM-1 to another, within 2 ms of the leader once the main loop flushes MIDI out (#595);
# FM-1 LINK's state machine (#595, firmware/test/ble_link_test.c: search, connect, remember, rest, FORGET) and its ATT
# client (#1814, firmware/test/ble_gattc_test.c: a BLE-MIDI service that asks for security passed over).
#   tools/ble_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -o build/ble_test firmware/test/ble_test.c -lm
build/ble_test
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -o build/ble_link_test firmware/test/ble_link_test.c
build/ble_link_test
${CC:-cc} -O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -o build/ble_gattc_test firmware/test/ble_gattc_test.c
build/ble_gattc_test
