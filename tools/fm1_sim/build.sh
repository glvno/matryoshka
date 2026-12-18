#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the FM-1 simulator for onboarding tests (firmware/test/fm1_sim.c) into build/fm1_sim/fm1_sim, and the owner's
# printed controls sheet (tools/fm1_sim/manual.ts) into build/fm1_sim/manual.md (MODERN's, the layout the simulator starts
# in) and build/fm1_sim/manual-legacy.md (LEGACY's, for the goals written for it: goals.py use_layout).
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/fm1_sim
gcc -O1 -Wno-unused-function -Wno-unused-result -Wno-macro-redefined -o build/fm1_sim/fm1_sim.new firmware/test/fm1_sim.c
mv build/fm1_sim/fm1_sim.new build/fm1_sim/fm1_sim   # (a rename: runs going on keep the binary they started with)
(cd web && FM1_SIM_LAYOUT=modern npx vite-node ../tools/fm1_sim/manual.ts) > build/fm1_sim/manual.md   # the printed controls sheet (run.py)
(cd web && FM1_SIM_LAYOUT=legacy npx vite-node ../tools/fm1_sim/manual.ts) > build/fm1_sim/manual-legacy.md
