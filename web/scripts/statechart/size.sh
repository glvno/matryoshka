#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The statechart interpreter's flash and RAM (spike): firmware/test/statechart_interp.c with the slice's tables, compiled with
# the app's flags (tools/build.py CFLAGS, FPU_FLAGS, APP_SIZE_FLAGS) by JieLi's pi32v2 clang (JIELI_TOOLCHAIN, in docker as
# build.py does off Linux), and for comparison by arm-none-eabi-gcc -Os for a Cortex-M0+.
#   web/scripts/statechart/size.sh
set -e
cd "$(dirname "$0")/../../.."
T=build/statechart
mkdir -p "$T"
node web/scripts/statechart/encode.ts "$T/sc_tables.h" >/dev/null
TC="$(cd "${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}" && pwd -P)"
FLAGS="-target pi32v2 -Os -ffunction-sections -fdata-sections -fno-builtin -Wall -Wno-unused-function -mcpu=r3 -mfprev1 -ffp-contract=off -mllvm -optsize-jump-table-density=60"
docker run --rm --platform linux/amd64 -v "$PWD":/work -v "$TC":/opt/jieli:ro -w /work debian:bookworm-slim sh -c \
  "/opt/jieli/pi32v2/bin/clang $FLAGS -fno-common -DSC_TABLES='\"/work/$T/sc_tables.h\"' -c firmware/test/statechart_interp.c -o $T/sc_pi32.o && /opt/jieli/common/bin/objdump -h $T/sc_pi32.o" \
  | awk 'function hex(h,  i, v) { v = 0; for (i = 1; i <= length(h); i++) v = v * 16 + index("0123456789abcdef", substr(tolower(h), i, 1)) - 1; return v }
         $2 ~ /^\.(text|rodata|bss|data)\./ { n = hex($3); k = $2 ~ /^\.text/ ? "code" : $2 ~ /^\.rodata/ ? "tables" : "ram"; s[k] += n; printf "  %-22s %5d\n", $2, n }
         END { printf "pi32v2 -Os: code %d B, tables %d B, flash %d B, RAM %d B\n", s["code"], s["tables"], s["code"] + s["tables"], s["ram"] }'
if command -v arm-none-eabi-gcc >/dev/null; then
  arm-none-eabi-gcc -mcpu=cortex-m0plus -mthumb -Os -ffunction-sections -fdata-sections -fno-common -DSC_TABLES="\"$PWD/$T/sc_tables.h\"" -c firmware/test/statechart_interp.c -o "$T/sc_arm.o"
  arm-none-eabi-size -A "$T/sc_arm.o" | awk '$1 ~ /^\.(text|rodata|bss)/ { k = $1 ~ /^\.text/ ? "code" : $1 ~ /^\.rodata/ ? "tables" : "ram"; s[k] += $2 }
    END { printf "arm Cortex-M0+ -Os: code %d B, tables %d B, flash %d B, RAM %d B\n", s["code"], s["tables"], s["code"] + s["tables"], s["ram"] }'
fi
