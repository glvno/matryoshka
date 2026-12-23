#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Pick tools/build.py FAST_TEXT, the functions that run from SRAM, from profiles of the current engine.

Code in the flash is fetched again every block, about 2 us a 64-byte line, so the functions worth the room are those with
the most line fetches a byte. Do this again after a change to the engine's hot code:
  1. Build with ENG_RAMCODE=0 (everything in the flash) and keep the app's .bin and .elf, and build/matryoshka.ll.
  2. Profile it over the factory patches held, and over playing patches with their effects on, one folder a patch:
     M1EMU_PROF=DIR M1EMU_TIMING=tools/emu/timing.txt m1emu cpu APP.bin --elf APP.elf --slots N --modtime --no-survey --out F
  3. tools/pick_fast_text.py APP.elf CAPACITY DIR.. [--and DIR..]   (the two sets count half each) and paste the list.
CAPACITY: what build.py reports as .fast_text plus the bytes free after it, less about 150 (a function can grow a little
when it moves). Then compare the whole bank: a patch can lose as well as win."""
import collections
import glob
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import size_fns  # noqa: E402

# may run before main.c copies the list to SRAM, or not worth moving: the hardware layer, libc, the updater
EARLY = re.compile(r"^(fm1_wdt|fm1__p33|fm1__sr|fm1_input|fm1__tick|ota_|batt_|memcpy|memset|__|midi_out_ble|midi_drain$)")
MAIN_LOOP = 0.3      # what a fetch outside the audio path counts against one on it: only the audio has a deadline
KEEP = ("reverb_kernel",)   # always in, whatever its fetches a byte: without it Briefcase 3 and Canvas lost over 60 us a block on the rig (1.45)
MAIN_LOOP_MAX = 60   # and only small main-loop functions, or ones already in the list


def functions(elf):
    """name -> size of every function in a 32-bit little-endian ELF"""
    b, out = elf.read_bytes(), {}
    shoff, = struct.unpack_from("<I", b, 32)
    size, count = struct.unpack_from("<HH", b, 46)
    sections = [struct.unpack_from("<10I", b, shoff + i * size) for i in range(count)]
    for s in (s for s in sections if s[1] == 2):
        names = sections[s[6]][4]
        for at in range(s[4], s[4] + s[5], 16):
            name, _, length, info = struct.unpack_from("<IIIB", b, at)
            if info & 15 == 2 and length:
                out[b[names + name:b.index(b"\0", names + name)].decode()] = length
    return out


def fetches(folders):
    """function -> instruction line fetches a block, the mean over the profiles (DIR/*.tsv) of the folders"""
    files = [f for d in folders for f in glob.glob(f"{d}/*.tsv")]
    if not files:
        raise SystemExit(f"no profile in {' '.join(folders)}")
    total = collections.Counter()
    for f in files:
        for line in Path(f).read_text().splitlines():
            if not line.startswith("#"):
                name, _, _, fills, _ = line.split("\t")
                total[name] += float(fills) / len(files)
    return total


def main(elf, capacity, *folders):
    cut = folders.index("--and") if "--and" in folders else len(folders)
    sets = [fetches(s) for s in (folders[:cut], folders[cut + 1:]) if s]
    fills = {k: sum(s[k] for s in sets) / len(sets) for s in sets for k in s}
    size = {k: (v + 3) & ~3 for k, v in functions(Path(elf)).items()}
    ir = (ROOT / "build/matryoshka.ll").read_text()
    audio = size_fns.speed_set(ir) | size_fns.speed_set(ir, ("fm1_c1_main",))
    now = re.findall(r'"(\w+)"', re.search(r"FAST_TEXT = \((.*?)\)", (ROOT / "tools/build.py").read_text(), re.S).group(1))
    worth = {k: v * (1 if k in audio else MAIN_LOOP) for k, v in fills.items()
             if k in size and not EARLY.match(k) and (k in audio or k in now or size[k] <= MAIN_LOOP_MAX)}
    left, picked = int(capacity), []
    for k in sorted(worth, key=lambda k: (k not in KEEP, -worth[k] / size[k])):
        if size[k] <= left and worth[k] > 0.25:
            picked.append(k)
            left -= size[k]
    line = "   "
    for k in picked:
        if len(line) + len(k) + 4 > 118:
            print(line)
            line = "   "
        line += f' "{k}",'
    print(line)
    saved = lambda names: sum(fills.get(k, 0) for k in names if k in audio)
    print(f"# {len(picked)} functions, {left} B left; audio line fetches a block: {saved(picked):.0f} (the list now: {saved(now):.0f})", file=sys.stderr)


if __name__ == "__main__":
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
