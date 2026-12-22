#!/bin/sh
# build/ab/bank.sh NAME: build/ab/NAME.bin + .elf over the factory bank under the timing model -> build/ab/NAMEall.json
cd "$(dirname "$0")/../.."; B=$1
for g in 0,7,14 1,8,15 2,9,16 3,10,17 4,11,18 5,12,19 6,13,20; do echo $g; done | xargs -P 7 -L1 sh -c 'M1EMU_TIMING=tools/emu/timing.txt tools/emu/target/release/m1emu cpu build/ab/'$B'.bin --elf build/ab/'$B'.elf --slots $0 --modtime --out build/ab/'$B'-$0.json --factory web/public/firmware/matryoshka-factory.bin > build/ab/'$B'-$0.log 2>&1 || echo FAIL $0'
python3 - $B <<'PY'
import json,glob,sys
b=sys.argv[1]; m=None
for f in sorted(glob.glob(f'build/ab/{b}-*.json')):
    j=json.load(open(f))
    if m is None: m=j
    else: m['survey']+=j['survey']; m['modtime']['patches'].update(j['modtime']['patches'])
m['survey'].sort(key=lambda r:r['slot']); assert len(m['survey'])==21; json.dump(m,open(f'build/ab/{b}all.json','w'))
PY
rm -f build/ab/$B-*.json build/ab/$B-*.log
