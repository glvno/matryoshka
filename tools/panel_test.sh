#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The panel core (firmware/src/panel.c) driven on the host with no HAL: firmware/test/panel_test.c.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
# Generate test-only source graphs; never overwrite the selected firmware ROM.
(cd web && npx vite-node scripts/golden.ts --panel-fixtures)
gcc -O1 -Wall -Wno-unused-function -Wno-unused-result -Wno-macro-redefined -o build/panel_test firmware/test/panel_test.c
build/panel_test
gcc -O1 -Wno-macro-redefined -DFM1_MODERN146=1 -o build/modern146_test firmware/test/modern146_test.c
build/modern146_test
gcc -O1 -Wno-macro-redefined -DFM1_MODERN146=1 -o build/memory_view_test firmware/test/memory_view_test.c
build/memory_view_test
gcc -O1 -Wno-macro-redefined -DFM1_MODERN146=1 -o build/line_edit_test firmware/test/line_edit_test.c
build/line_edit_test
gcc -O1 -Ifirmware/src firmware/test/mt_voice_pool.c -pthread -lm -o build/mt_voice_pool
build/mt_voice_pool
for test in mt_music mt_cards mt_note_pool track_mix mix_clip; do
    gcc -O1 -Wno-macro-redefined -o "build/${test}_test" "firmware/test/${test}_test.c"
    "build/${test}_test"
done
# MIDI must reach the engine between the same LCD transfers, including direct octave-message draws (#363).
gcc -O1 -Wall -Wno-unused-function -Wno-unused-variable -Wno-macro-redefined -Wno-int-to-pointer-cast -o build/midi_redraw_test firmware/test/midi_redraw_test.c
build/midi_redraw_test
