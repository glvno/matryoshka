#!/bin/sh
# build/ab/groove.sh NAME..: the builder's grooves playing (transport on, no keys) under the timing model, a column per build
cd "$(dirname "$0")/../.."
for b in "$@"; do for s in 0 1 2 3; do [ "$b" = old ] && [ -f build/ab/g-old-$s.json ] || echo "$b $s"; done; done | xargs -P 8 -L1 sh -c 'M1EMU_TIMING=tools/emu/timing.txt tools/emu/target/release/m1emu cpu build/ab/$0.bin --elf build/ab/$0.elf --bank build/ab/groove/bank.txt --slots $1 --run --modtime --mt-run --keys "" --out build/ab/g-$0-$1.json > build/ab/g-$0-$1.log 2>&1 || echo FAIL $0 $1'
python3 - "$@" <<'PY'
import json,sys
B=sys.argv[1:]; W={}
for s in range(4):
    r=[json.load(open(f'build/ab/g-{b}-{s}.json')) for b in B]; q=[x['survey'][0] for x in r]; m=[next(iter(x['modtime']['patches'].values())) for x in r]
    W[q[0]['name']]=[sum(map(sum,x['modules_ns']))/1000 for x in m]
    print(f"{q[0]['name']:7} mean",[round(sum(x['n0_mean_us'])/len(x['n0_mean_us'])) for x in q],'steady peak',[max(x['n0_samples'][1:]) for x in q],'both-core work',[round(w) for w in W[q[0]['name']]])
print('lineup (verona + 2 mono + hera3) work, % of both cores:',[round(100*(W['verona'][i]+2*W['mono'][i]+W['hera3'][i])/5804) for i in range(len(B))])
PY
