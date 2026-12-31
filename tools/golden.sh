#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Compare the C engine (firmware/src/engine.c, built for the host) with the TypeScript engine on golden vectors.
#   tools/golden.sh [REL_RMS]      (default: error rms <= 5 % of the reference rms; run inside `nix develop`)
# The metric is rms, not max: waveforms with edges (saw, square) shift by a fraction of a sample between the float
# reference and the Q16 pitch grid, which gives short spikes at the edges but no audible difference.
set -e
cd "$(dirname "$0")/.."
TOL="${1:-0.05}"
CF=""
rm -rf build/golden                          # (kits that are gone must not be compared from an old run)
(cd web && npx vite-node scripts/golden.ts)
mkdir -p build
# (nothing rests, engine.c unheard, but in the rest- kits: an envelope can finish a block apart in the two engines, and a sound
# source then goes on from another place in its wave, which nobody hears and a comparison sample for sample does)
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -DENG_REST=0 -o build/host_test firmware/test/host_test.c -lm -lpthread
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -o build/rest_test firmware/test/host_test.c -lm -lpthread
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -o build/proto_test firmware/test/proto_test.c -lm
build/proto_test --wide-arms
gcc -O1 -Ifirmware/src -o build/wide_cables_test firmware/test/wide_cables_test.c -lm
build/wide_cables_test
# Lines that do not fit as saved: shortened Delays, parked effects (1.49).
gcc -O1 -Ifirmware/src -o build/elastic_test firmware/test/elastic_test.c -pthread -lm
build/elastic_test
gcc -O1 -Ifirmware/src -o build/wide_graph_test firmware/test/wide_graph_test.c -lm -lpthread
build/wide_graph_test
gcc -O1 -Ifirmware/src -o build/part_cut_test firmware/test/part_cut_test.c -lm
build/part_cut_test
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -o build/idle_test firmware/test/idle_test.c -lm
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -o build/ratchet_swing_test firmware/test/ratchet_swing_test.c -lm -lpthread
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -o build/fill_latch_test firmware/test/fill_latch_test.c -lm -lpthread
gcc -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $CF -o build/countin_early_test firmware/test/countin_early_test.c -lm -lpthread
fail=0
build/ratchet_swing_test build/golden/steps-ratchet-swing-trig.m1p || fail=1   # (#1902) a swung step's ratchet hits
build/fill_latch_test build/golden/steps-fill-latch-trig.m1p || fail=1   # (#1903) a latched fill ends with its pass
build/countin_early_test build/golden/steps-countin-early.m1p || fail=1   # (#1918) a note just before a count-in's downbeat
build/idle_test build/golden/idle-stagger.m1p build/golden/idle-stagger.ev || fail=1
build/proto_test build/golden/acid.m1p build/golden/proto.syx $(cat build/golden/proto.args) build/golden/proto-slot.syx build/golden/steps-kit.m1p build/golden/proto-sandbox.syx build/golden/steps-patterns.m1p build/golden/steps-song.m1p build/golden/steps-locks.m1p || fail=1
build/proto_test --grow build/golden/*-counted.m1p build/golden/*-slim.m1p build/golden/*-packed.m1p build/golden/arm-wide*.m1p || fail=1   # (the FM-1's edits of a counted copy, format 51 and 64, and of format 67's wide member counts: grown in place, D-1005)
build/proto_test --maps build/golden/midi-learn.m1p build/golden/acid.m1p || fail=1   # (#1067: the MIDI mapping section, the FM-1's edits of it)
build/proto_test --param-range build/golden/lines-full.m1p || fail=1   # (#1453: PARAM frames the patch cannot take are dropped)
# (D-1025) each format 64 twin in its shorter layout against its counted twin: the same cables per module in the same order,
# panel labels and row names, and the same samples, by proto_test's render and by host_test's with the kit's events
pairs=""
for s in build/golden/*-slim.m1p; do
  c="${s%-slim.m1p}-counted.m1p"
  pairs="$pairs $c $s"
  HOST_TEST_DUMP=build/golden-slim.a build/host_test "$c" "${c%.m1p}.ev" "${c%.m1p}.f32" > /dev/null 2>&1 || true
  HOST_TEST_DUMP=build/golden-slim.b build/host_test "$s" "${c%.m1p}.ev" "${c%.m1p}.f32" > /dev/null 2>&1 || true
  if [ ! -s build/golden-slim.a ] || ! cmp -s build/golden-slim.a build/golden-slim.b; then echo "FAIL $(basename "$s"): renders differently from its counted twin"; fail=1; fi
  rm -f build/golden-slim.a build/golden-slim.b
done
# (#1450) and each packed twin (format 82) against that one
for s in build/golden/*-packed.m1p; do
  c="${s%-packed.m1p}-slim.m1p"
  pairs="$pairs $c $s"
  HOST_TEST_DUMP=build/golden-slim.a build/host_test "$c" "${c%.m1p}.ev" "${c%.m1p}.f32" > /dev/null 2>&1 || true
  HOST_TEST_DUMP=build/golden-slim.b build/host_test "$s" "${c%.m1p}.ev" "${c%.m1p}.f32" > /dev/null 2>&1 || true
  if [ ! -s build/golden-slim.a ] || ! cmp -s build/golden-slim.a build/golden-slim.b; then echo "FAIL $(basename "$s"): renders differently from its plain twin"; fail=1; fi
  rm -f build/golden-slim.a build/golden-slim.b
done
# shellcheck disable=SC2086
build/proto_test --same $pairs || fail=1
# (#1141) the stereo chain renders as its pair of mono chains, sample for sample; every stereo kit renders on two lanes as
# on one (HOST_CORES)
dump() { HOST_CORES="$4" HOST_TEST_DUMP="$1" build/host_test "$2" "${3%.m1p}.ev" "${3%.m1p}.f32" > /dev/null 2>&1 || true; }
dump build/golden-st.a build/golden/stereo-chain.m1p build/golden/stereo-chain.m1p 1
dump build/golden-st.b build/golden/stereo-chain-pair.m1p build/golden/stereo-chain.m1p 1
if [ ! -s build/golden-st.a ] || ! cmp -s build/golden-st.a build/golden-st.b; then echo "FAIL stereo-chain: renders differently from stereo-chain-pair"; fail=1; fi
for p in build/golden/stereo-*.m1p build/golden/fx-drawers-stereo.m1p; do
  dump build/golden-st.a "$p" "$p" 1
  dump build/golden-st.b "$p" "$p" 2
  if [ ! -s build/golden-st.a ] || ! cmp -s build/golden-st.a build/golden-st.b; then echo "FAIL $(basename "$p"): two lanes render differently from one"; fail=1; fi
done
# (#1473) custom tables that list each bank's eight frames in order play exactly as the banks
dump build/golden-st.a build/golden/wavetable-same-builtin.m1p build/golden/wavetable-same-builtin.m1p 1
dump build/golden-st.b build/golden/wavetable-same-custom.m1p build/golden/wavetable-same-builtin.m1p 1
if [ ! -s build/golden-st.a ] || ! cmp -s build/golden-st.a build/golden-st.b; then echo "FAIL wavetable-same-custom: renders differently from wavetable-same-builtin"; fail=1; fi
# (#1710) custom scales that list built-in scales' notes play exactly as those scales
dump build/golden-st.a build/golden/quant-same-builtin.m1p build/golden/quant-same-builtin.m1p 1
dump build/golden-st.b build/golden/quant-same-custom.m1p build/golden/quant-same-builtin.m1p 1
if [ ! -s build/golden-st.a ] || ! cmp -s build/golden-st.a build/golden-st.b; then echo "FAIL quant-same-custom: renders differently from quant-same-builtin"; fail=1; fi
# (#1545) a preset load that changes nothing renders as no load, sample for sample
dump build/golden-st.a build/golden/preset-same.m1p build/golden/preset-same.m1p 1
dump build/golden-st.b build/golden/preset-same-ref.m1p build/golden/preset-same-ref.m1p 1
if [ ! -s build/golden-st.a ] || ! cmp -s build/golden-st.a build/golden-st.b; then echo "FAIL preset-same: renders differently from preset-same-ref"; fail=1; fi
rm -f build/golden-st.a build/golden-st.b
for p in build/golden/*.m1p; do
  n="${p%.m1p}"
  par=""; [ -f "$n.par" ] && par="$n.par"
  case "$(basename "$n")" in rest-*) t=build/rest_test ;; *) t=build/host_test ;; esac
  out="$($t "$p" "$n.ev" "$n.f32" $par)" || { echo "FAIL $(basename "$n"): $out"; fail=1; continue; }
  err="$(echo "$out" | sed 's/.*rel_rms \([0-9.]*\).*/\1/')"
  if awk "BEGIN{exit !($err > $TOL)}"; then echo "FAIL $(basename "$n"): $out"; fail=1; else echo "ok   $(basename "$n"): $out"; fi
done
# (#1469) the Waveshaper's DC filter: a drawer Drive at SYM 1.00, an Overdrive, and a quiet note at a tiny SYM leave the
# C engine's last second, after the note, exactly silent (no DC, no limit cycle; full scale and -22 dBFS without it)
for k in fx-drawer-dc-drive fx-drawer-dc-overdrive shape-dc-quiet; do
  n="build/golden/$k"
  t="$(HOST_TEST_FLOOR=1 build/host_test "$n.m1p" "$n.ev" "$n.f32" | sed -n 's/^tail: C \([-0-9.]*\) dBFS.*/\1/p')"
  if [ "$t" != "-999.0" ]; then echo "FAIL $k: the C engine's last second is not silent (${t:-no tail} dBFS)"; fail=1; else echo "ok   $k: the C engine's last second is silent"; fi
done
exit $fail
