#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Exercise editor records, both panel mappings and the RAM bank without opening any MIDI ports.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
(cd web && npx vite-node scripts/golden.ts --panel-fixtures && npx vite-node scripts/instrument-records.ts)
set -- build/glass.ins build/drums.ins build/poly.ins
build_test() {
    name=$1
    shift
    "${CC:-cc}" -O0 -Wno-macro-redefined "$@" "firmware/test/${name}_test.c" -o "build/${name}_test"
}
build_test instrument_store
build/instrument_store_test --record "$1"
build/instrument_store_test --samples build/samples.ins
build_test mt_assign
build/mt_assign_test --assign "$@"
build_test mt_assign -DFM1_MODERN146=1
build/mt_assign_test --assign "$@"
(cd web && npx vite-node scripts/instrument-link-test.ts "../$1" "../$2" "../$3")
build_test mt_bank
(cd web && npx vite-node scripts/instrument-bank-test.ts "../$1" "../$2" "../$3")
