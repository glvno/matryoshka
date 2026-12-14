#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The static conveyance study (tools/fm1_sim/static/README.md): builds the simulator with its screen as text
# (fm1_sim_text.c) into build/fm1_sim/static/fm1_sim_text, then writes every report and the page.
#   tools/fm1_sim/static/build.sh [PAGE.html]   (default: the main checkout's build/design/triage/2026-12-13-conveyance.html)
set -e
cd "$(dirname "$0")/../../.."
mkdir -p build/fm1_sim/static
[ -x build/fm1_sim/fm1_sim ] || tools/fm1_sim/build.sh
gcc -O1 -Wno-unused-function -Wno-unused-result -Wno-macro-redefined -o build/fm1_sim/static/fm1_sim_text tools/fm1_sim/static/fm1_sim_text.c
(cd web && npx vite-node ../tools/fm1_sim/static/conveyance.ts) > tools/fm1_sim/static/conveyance.json
python3 tools/fm1_sim/static/analyze.py
python3 tools/fm1_sim/static/walkthrough.py
python3 tools/fm1_sim/static/page.py "$@"
