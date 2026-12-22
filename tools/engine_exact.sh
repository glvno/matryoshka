#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Is the C engine's output unchanged? Renders every golden kit (build/golden, made by tools/golden.sh) and every factory
# patch (firmware/test/exact_factory.c) with the engine of git revision BASE and with the working tree's, and compares the
# two outputs sample for sample (for optimizations that must not change a single bit).
#   EXACT_CFLAGS=-DENG_AOT=1 also checks the compiled assemblies against BASE.
#   Each check's renders are deleted once they match, the rest (build/exact) when every check passes; KEEP_EXACT=1 keeps them
#   all (about 1.3 GB).
#   tools/engine_exact.sh [BASE]        (default HEAD)
set -e
cd "$(dirname "$0")/.."
BASE="${1:-HEAD}"
T=build/exact
rm -rf "$T" && mkdir -p "$T/base/src" "$T/base/test" "$T/out"
[ -d build/golden ] || (cd web && npx vite-node scripts/golden.ts)
for f in $(git ls-tree --name-only "$BASE" firmware/src/); do git show "$BASE:$f" > "$T/base/src/$(basename "$f")"; done
cp firmware/test/host_test.c firmware/test/lanes_host.h "$T/base/test/"
gcc -O1 -w -o "$T/base_test" "$T/base/test/host_test.c" -lm -lpthread
gcc -O1 -w ${EXACT_CFLAGS:-} -o "$T/new_test" firmware/test/host_test.c -lm -lpthread
# (#800) the working tree's engine once more with every signal buffer filled with noise outside its value's life (ENG_POISON):
# a module that read a buffer before writing it, or after its last reader, would change the output (an older engine has no hooks)
gcc -O1 -w ${EXACT_CFLAGS:-} -DENG_POISON -o "$T/poison_test" firmware/test/host_test.c -lm -lpthread
gcc -O1 -w -o "$T/exact_test" firmware/test/exact_test.c -lm
"$T/exact_test" || exit 1                 # the division-free helpers against the divisions they replace
fail=0 n=0
for p in build/golden/*.m1p; do
  k="${p%.m1p}"; b="$(basename "$k")"
  if ! HOST_TEST_DUMP="$T/out/$b.base" "$T/base_test" "$p" "$k.ev" "$k.f32" 2>&1 > /dev/null | grep -q "eng_load failed"; then :
  else echo "new  $b (BASE does not load it: nothing to compare)"; continue; fi
  HOST_TEST_DUMP="$T/out/$b.new" "$T/new_test" "$p" "$k.ev" "$k.f32" > /dev/null || true
  n=$((n + 1))
  same=1
  if ! cmp -s "$T/out/$b.base" "$T/out/$b.new"; then echo "DIFFERS $b"; fail=1 same=0; fi
  HOST_TEST_DUMP="$T/out/$b.poison" "$T/poison_test" "$p" "$k.ev" "$k.f32" > /dev/null || true
  if ! cmp -s "$T/out/$b.base" "$T/out/$b.poison"; then echo "DIFFERS $b (buffers poisoned outside their life)"; fail=1 same=0; fi
  if [ $same = 1 ] && [ "${KEEP_EXACT:-0}" != 1 ]; then rm -f "$T/out/$b.base" "$T/out/$b.new" "$T/out/$b.poison"; fi
done
# Changing modes exercises retained oscillator state; partial blocks and idle/wake exercise shared-input means.
gcc -O1 -w -I"$T/base/src" -o "$T/base_transition" firmware/test/exact_transition.c -lm -lpthread
gcc -O1 -w ${EXACT_CFLAGS:-} -Ifirmware/src -o "$T/new_transition" firmware/test/exact_transition.c -lm -lpthread
for b in fm-2op simple-fm fm-pm2-only fm-3pm-index fm-3pm-index-fb poly-feedback poly-shared part-flaws side-input-fanout; do
    [ -f "build/golden/$b.m1p" ] || continue
    HOST_CORES=2 "$T/base_transition" "build/golden/$b.m1p" > "$T/out/$b.transitions.base"
    HOST_CORES=2 "$T/new_transition" "build/golden/$b.m1p" > "$T/out/$b.transitions.new"
    if ! cmp -s "$T/out/$b.transitions.base" "$T/out/$b.transitions.new"; then
        echo "DIFFERS $b transitions"; fail=1
    fi
done
# Live controls, partial blocks, ring wraps and state/key-event transitions in the optimized kernels (steps: the stopped
# Steps pass and every way out of it, alone and through the factory patches).
for kind in reverb filter filter_outputs chorus control pd steps; do
    gcc -O1 -w -I"$T/base/src" -Ifirmware/src -o "$T/base_$kind" "firmware/test/exact_$kind.c" -lm
    gcc -O1 -w ${EXACT_CFLAGS:-} -Ifirmware/src -o "$T/new_$kind" "firmware/test/exact_$kind.c" -lm
    "$T/base_$kind" > "$T/out/$kind.base"
    "$T/new_$kind" > "$T/out/$kind.new"
    if ! cmp -s "$T/out/$kind.base" "$T/out/$kind.new"; then
        echo "DIFFERS $kind transitions/state"; fail=1
    elif [ "${KEEP_EXACT:-0}" != 1 ]; then rm -f "$T/out/$kind.base" "$T/out/$kind.new"
    fi
done
# Every factory patch, the working tree's set for both engines (#781: the kits hold none of them).
cp firmware/src/presets.h firmware/src/lz_unpack.h "$T/base/src/"
cp firmware/test/exact_factory.c "$T/base/test/"
gcc -O1 -w -o "$T/base_factory" "$T/base/test/exact_factory.c" -lm -lpthread
gcc -O1 -w ${EXACT_CFLAGS:-} -o "$T/new_factory" firmware/test/exact_factory.c -lm -lpthread
gcc -O1 -w ${EXACT_CFLAGS:-} -DENG_POISON -o "$T/poison_factory" firmware/test/exact_factory.c -lm -lpthread
"$T/base_factory" > "$T/out/factory.base"
"$T/new_factory" > "$T/out/factory.new"
"$T/poison_factory" > "$T/out/factory.poison"
for o in new poison; do
  if ! cmp -s "$T/out/factory.base" "$T/out/factory.$o"; then
      diff "$T/out/factory.base" "$T/out/factory.$o" | sed -n "s/^> /DIFFERS ($o) factory patch /p"; fail=1
  fi
done
[ $fail = 0 ] && echo "all $n kits, the transition checks and the $(wc -l < "$T/out/factory.new" | tr -d ' ') factory patches bit-identical to $BASE (also with the buffers poisoned outside their life)"
if [ $fail != 0 ]; then echo "kept $T to look into"
elif [ "${KEEP_EXACT:-0}" = 1 ]; then echo "kept $T (KEEP_EXACT=1)"
else rm -rf "$T"; echo "deleted $T (KEEP_EXACT=1 keeps it)"; fi
exit $fail
