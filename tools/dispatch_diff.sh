#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Does the panel dispatch its controls as it did? (#552) Builds firmware/test/dispatch_diff.c twice, against the firmware of
# git revision BASE and against the working tree's, feeds both the same input from the same seeds (random passes of the
# main loop, from an opening per seed: tools/dispatch_diff.c's comment), and compares what each did after every pass: the
# screen's pixels, the panel's state, the engine (its state and its audio), the LEDs, the stores and the MIDI out.
# Writes the coverage (gestures x the controls sheet's states exercised, and how often each row of the binding table fired)
# to build/dispatch_diff/cover.txt. Its output is deleted when the logs are equal; KEEP_DIFF=1 keeps it.
#   tools/dispatch_diff.sh [BASE [SEEDS [PASSES]]]     (default origin/main, 240 seeds of 400 passes)
set -e
cd "$(dirname "$0")/.."
BASE="${1:-origin/main}"
SEEDS="${2:-240}"
PASSES="${3:-400}"
T=build/dispatch_diff
rm -rf "$T" && mkdir -p "$T/base"
git archive "$BASE" firmware | tar -x -C "$T/base"
src="$T/base/firmware/src"
legacy=web/public/firmware/matryoshka-factory-legacy.bin
CF="-O1 -w -Wno-macro-redefined -DFM1_LAYOUT=0"
if ! grep -qw MP_MEMORY "$src/ui.c"; then
    # Across the two-image and SOUND > MEMORY boundaries, compare dispatch on
    # the same firmware. Even OUTPUT has a fourth page marker now. Keep the
    # base panel AND its ordered rows, using symbolic effect names.
    echo "Comparing $BASE's panel and bindings on the same LEGACY firmware"
    {
        if grep -q '^#define BI_NOT ' "$src/controls.h"; then
            # The single-layout matcher reads negation from the condition, not the usage byte.
            grep '^#define BI_NOT ' "$src/controls.h"
            # LEGACY has neither a second lock-page axis nor a held HOME device view.
            echo '#define seq_lock_step(d) seq_lock_step(d,0)'
            echo '#define seq_track_knob(k,c,f,h) seq_track_knob(k,c,f,h,0)'
        fi
        echo '#define hl_glo_knob() hl_knob_bar(HL_GLO)'
        sed -n '/^static const ctl_bind_t CLASSIC_EDGES/,/^static const ctl_layout_t CTL_LAYOUT_CLASSIC/p' "$src/controls.h" |
            sed 's/CLASSIC/REFERENCE/g'
        echo '#define CTL_LAYOUT_CLASSIC CTL_LAYOUT_REFERENCE'
        # The only new LEGACY gesture: on MEMORY, FX owns the press and
        # release and opens the selected row instead of cycling the rack.
        # Reuse the base panel's focus and trail handling for the jump.
        sed '
            /^static int fx_takes(/,/^}/ {
                /^{/a\
    if (page == PAGE_MENU && menu_pg == MP_MEMORY) return !sb_on && b == 0;
            }
            /^    e = fx_target();/i\
    if (page == PAGE_MENU && menu_pg == MP_MEMORY) {\
        if (!mem_target(&d, &g)) { ui_msg("NOT ON A PAGE", 1500); return 1; }\
    } else {
            /^    e = fx_target();/,/^    trail_push();/ {
                /^    trail_push();/i\
    }
            }
            s/^    fx_step = trail_n;/    fx_step = page == PAGE_MENU ? 0 : trail_n;/
        ' "$src/panel.c"
    } > "$T/reference.c"
    cp -R firmware/src firmware/test "$T/base/firmware/"
    mv "$T/reference.c" "$src/panel.c"
    mkdir -p "$T/base/$(dirname "$legacy")"
    cp "$legacy" "$T/base/$legacy"
else
    # The HELP signature covers the combined line index, even for MODERN-only
    # additions. Give each LEGACY panel the image built with its own index.
    git archive "$BASE" "$legacy" | tar -x -C "$T/base"
fi
# Compare every SYSTEM pixel with the same displayed build label.
host="$T/base/firmware/test/host_ui.h"
version=$(grep '^#define FELUCCA_VERSION ' firmware/test/host_ui.h)
sed "s/^#define FELUCCA_VERSION .*/$version/" "$host" > "$T/host_ui.h"
mv "$T/host_ui.h" "$host"
cp firmware/test/dispatch_diff.c "$T/base/firmware/test/"
gcc $CF -o "$T/base_dd" "$T/base/firmware/test/dispatch_diff.c" -lm & b=$!
gcc $CF -DDD_BIND_COUNT -o "$T/new_dd" firmware/test/dispatch_diff.c -lm & n=$!
wait $b
wait $n
(cd "$T/base" && ../base_dd "$SEEDS" "$PASSES" ../base.log) & b=$!
"$T/new_dd" "$SEEDS" "$PASSES" "$T/new.log" "$T/cover.txt" & n=$!
wait $b
wait $n
if cmp -s "$T/base.log" "$T/new.log"; then
    echo "ok    the panel's dispatch: $(grep -c '' "$T/new.log") passes the same as $BASE ($SEEDS seeds of $PASSES)"
    head -1 "$T/cover.txt"
    grep '^binding rows fired' "$T/cover.txt"
    cp "$T/cover.txt" build/dispatch_diff_cover.txt
    [ -n "$KEEP_DIFF" ] || rm -rf "$T"
    exit 0
fi
n=$(cmp "$T/base.log" "$T/new.log" | sed -n 's/.* line \([0-9]*\).*/\1/p')
echo "DIFFERS from $BASE at line $n of $T/new.log (the seed, then the passes before it):"
grep -n '^seed' "$T/new.log" | awk -F: -v n="$n" '$1 <= n { s = $0 } END { print s }'
sed -n "$((n > 6 ? n - 6 : 1)),$((n - 1))p" "$T/new.log"
echo "base: $(sed -n "${n}p" "$T/base.log")"
echo "new:  $(sed -n "${n}p" "$T/new.log")"
exit 1
