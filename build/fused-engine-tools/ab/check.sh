#!/bin/sh
# Same output as origin/main? The factory bank held and released, then under live edits (one core, and the two-core schedule on threads).
set -e
cd "$(dirname "$0")/../.."
W="-O1 -w"
[ -x build/ab/live_base ] || clang $W -DENGINE='"src/engine.c"' -DPRESETS='"src/presets.h"' -o build/ab/live_base build/ab/live.c -lm -lpthread
clang $W -DENGINE='"../../firmware/src/engine.c"' -DPRESETS='"src/presets.h"' -o build/ab/live_new build/ab/live.c -lm -lpthread
clang $W -DENG_POISON -DENGINE='"../../firmware/src/engine.c"' -DPRESETS='"src/presets.h"' -o build/ab/live_poi build/ab/live.c -lm -lpthread
clang $W -o build/ab/fac_new firmware/test/exact_factory.c -lm -lpthread
build/ab/fac_new > build/ab/new.txt; cmp build/ab/base.txt build/ab/new.txt && echo "bank: identical"
[ -f build/ab/lb.txt ] || build/ab/live_base > build/ab/lb.txt
build/ab/live_new > build/ab/ln.txt; build/ab/live_poi > build/ab/lp.txt; HOST_CORES=2 build/ab/live_new > build/ab/l2.txt
for f in ln lp l2; do diff build/ab/lb.txt build/ab/$f.txt > build/ab/$f.diff && echo "live $f: $(wc -l < build/ab/$f.txt | tr -d ' ') checkpoints identical" || { echo "live $f DIFFERS"; head -6 build/ab/$f.diff; }; done
grep -c failed build/ab/lb.txt || true
