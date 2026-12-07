#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Mixed versions: a released firmware's factory region reader (factory.c, its firmware tier and host flash, from the git
# tag) against today's region image and the image kept for that firmware: firmware/test/factory_downgrade_test.c, built
# inside a copy of that release's firmware/ tree with today's factory_region.h and the kept image's presets.h put in. 1.34
# and 1.35 read up to layout 5 and keep v1.35.0's v30 image; 1.36 and 1.37 read up to layout 6 and keep v1.37.0's v31
# (D-1703, D-1705).
#   tools/factory_downgrade_test.sh [tag ...]  (default v1.34.1 v1.35.0 v1.36.3 v1.37.0; needs the tags: CI checks out with
#   fetch-depth 0)
set -e
cd "$(dirname "$0")/.."
OLD=build/fw-old
for REF in ${@:-v1.34.1 v1.35.0 v1.36.3 v1.37.0}; do
    case "$REF" in                              # (the kept image, the release whose presets.h it holds, 1: a tier older than that)
        v1.34.*|v1.35.*) KEPT=web/public/firmware/factory/matryoshka-factory-v30-c8ed42.bin; FROM=v1.35.0; OLDER=0 ;;
        v1.36.*) KEPT=web/public/firmware/factory/matryoshka-factory-v31-4a1ac0.bin; FROM=v1.37.0; OLDER=1 ;;
        *) KEPT=web/public/firmware/factory/matryoshka-factory-v31-4a1ac0.bin; FROM=v1.37.0; OLDER=0 ;;
    esac
    rm -rf "$OLD"
    mkdir -p "$OLD"
    git archive "$REF" firmware/src firmware/test firmware/loader | tar -x -C "$OLD"
    cp firmware/test/factory_region.h "$OLD/firmware/test/factory_region.h"
    git show "$FROM:firmware/src/presets.h" | grep -v '#include "lz_unpack.h"' > "$OLD/firmware/src/presets_kept.h"   # (factory.c includes it)
    cp firmware/test/factory_downgrade_test.c "$OLD/firmware/test/"
    ${CC:-cc} -O2 -Wall -Wextra -Wno-unused-function -DKEPT="\"$KEPT\"" -DKEPT_FROM="\"$FROM\"" -DOLDER_TIER=$OLDER \
        -o build/factory_downgrade_test "$OLD/firmware/test/factory_downgrade_test.c"
    echo "$REF:"
    build/factory_downgrade_test
done
