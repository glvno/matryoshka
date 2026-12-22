#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Development only. Keep each app with its matching link build. Never install the latter.
set -euo pipefail
cd "$(dirname "$0")/.."
boot=0
only=''
if [[ $# == 1 && $1 == --boot ]]; then
    boot=1
elif [[ $# == 2 && $1 == --only && $2 =~ ^[a-zA-Z0-9_]+(,[a-zA-Z0-9_]+)*$ ]]; then
    boot=1
    only=$2
elif [[ $# != 0 ]]; then
    echo 'usage: bash tools/local_build.sh [--boot | --only NAME[,NAME...]]' >&2; exit 2
fi
mkdir -p build
out=$(mktemp -d "$PWD/build/local.XXXXXXXX")
echo "Local development builds: $out"
npm --prefix web run export-defs
python3 tools/gen_font.py
if [[ -n $only ]]; then npm --prefix web run fm1-wasm; fi

compile() {
    local layout=$1 link=$2 dir=$3 log=$4
    M1_EMU_MIDI=$link python3 tools/build.py --layout "$layout" --out-dir "$dir" 2>&1 | tee "$log"
    if grep -E 'warning:' "$log" | grep -v 'SDK .* differs'; then
        echo "Compiler warning in $log" >&2; exit 1
    fi
}
for layout in modern legacy; do
    stem=matryoshka
    if [[ $layout == legacy ]]; then stem=matryoshka-legacy; fi
    dir="$out/$layout"
    mkdir "$dir"
    compile "$layout" 0 "$dir/app" "$dir/build.log"
    factory="web/public/firmware/matryoshka-factory${stem#matryoshka}.bin"
    python3 tools/budget_report.py measure --log "$dir/build.log" --factory "$factory" --out "$dir/budget.json" >/dev/null
    python3 tools/budget_report.py report --current "$dir/budget.json" --out "$dir/budget.md"
    compile "$layout" 1 "$dir/link" "$dir/link.log"
    # Expose only the emulator binary, not an installable package with the test transport.
    link="$dir/app/$stem-emu.bin"
    mv "$dir/link/$stem.bin" "$link"
    rm -rf "$dir/link"
    if [[ $boot == 1 ]]; then
        npm --prefix web run emu:boot -- "$dir/app/$stem.bin" --link "$link" 2>&1 | tee "$dir/boot.log"
    fi
    if [[ -n $only ]]; then
        npm --prefix web run emu:scenarios -- "$link" --only "$only" 2>&1 | tee "$dir/scenarios.log"
    fi
done
echo "Local builds and reports: $out"
