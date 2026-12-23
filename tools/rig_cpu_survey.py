# SPDX-License-Identifier: GPL-3.0-only
# Run with build/venv/bin/python. It drives only the registered rig: the FM-1 at its USB location, once its mark reads back there
# (#771); another FM-1 may stay connected.
# usage: rig_cpu_survey.py PRESETS_H|DIR OUT.json [name,name,...] [--hold SECONDS] [--run]   (DIR: NAME.bin patches)
# For each factory patch in PRESETS_H: upload it (live), then the longest audio ISR (DIAG page 127) at rest and with
# 1 / 4 / 8 notes held over USB MIDI, 2 s each, sampled every 0.5 s; on firmware with DIAG page 119 (#458) also the
# overload guard's mean ISR time at each sample and the late halves of the phase. Reload for EACH phase so a voice shed in an earlier
# phase cannot make the next one look cheaper. Peaks include the first block; a sample need not precede shedding.
# With --run, a factory patch that shipped with patterns up to 1.24.1 (it ships without them now) is uploaded with them,
# as the editor encodes it (firmware/test/pattern_cases.h SURVEY_CASES, cd web && npm run export-defs), so each phase
# measures its pattern 1 playing.
import sys, time, json, argparse, re
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_link as M
import mido


def presets(path):
    if os.path.isdir(path):                      # a directory of patch binaries (NAME.bin): a factory preset's patch, say
        return [(f[:-4], open(os.path.join(path, f), 'rb').read()) for f in sorted(os.listdir(path)) if f.endswith('.bin')]
    return M.factory_presets(path)               # (presets.h stores them packed: m1_link unpacks)


PATTERNED_CASES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "test", "pattern_cases.h")


def patterned(path=PATTERNED_CASES):
    """{name: bytes} of each factory patch with the patterns it shipped with up to 1.24.1, by its name (presets.h's)"""
    src = open(path).read()
    count = int(re.search(r"#define N_PATTERNED_CASES (\d+)", src)[1])
    table = src.split(" SURVEY_CASES[N_PATTERNED_CASES] = {", 1)[1].split("};", 1)[0]
    # PRESET_LIST uses the FM-1's uppercase names; the pattern fixtures use the editor's spelling.
    patches = {}
    for name, key, size in re.findall(r'\{"([^"]+)", (PTC_\w+), (\d+)\}', table):
        data = re.search(rf"static const uint8_t {key}\[{size}\] = \{{([\d,]*)\}};", src)
        patches[name.upper()] = bytes(map(int, data[1].split(",")))
    if len(patches) != count:
        raise ValueError(f"{path}: incomplete CPU survey table")
    return patches


def page(link, n):
    p = link.ask(M.frame(0x2B, [n]), (0x4B, n))
    return [int.from_bytes(bytes(p[1 + 4 * i:5 + 4 * i]), "little") for i in range((len(p) - 1) // 4)]


def cpu(link):
    return page(link, 127)


NOTES = [60, 64, 67, 71, 72, 76, 79, 83]


def phase(link, n, data, hold=2.0, run=False):
    M.upload_chunks(link, data)
    c = M.crc16(data)
    cpu(link)                                  # clear the previous patch's diagnostic peak; commit resets eng_us_max, not diag_us_peak
    link.ack(M.frame(0x11, [len(data) & 0xFF, len(data) >> 8, c & 0xFF, c >> 8]), 0x11, wait=3.0)
    samples = []
    means = []
    muted = shed = 0
    g0 = page(link, 119)                         # the guard's view (#458), firmware with DIAG page 119 only
    try:
        if run:
            link.out.send(mido.Message("start"))
        for k in NOTES[:n]:
            link.out.send(mido.Message("note_on", note=k, velocity=100))
        t = time.monotonic()
        while time.monotonic() - t < hold:
            time.sleep(0.5)
            w = cpu(link)
            samples.append(w[1])
            muted = max(muted, w[3])
            shed = max(shed, w[7]) if len(w) > 7 else None
            g = page(link, 119) if len(g0) == 8 else []
            if g:
                means.append(g[7])
    finally:
        if run:
            link.out.send(mido.Message("stop"))
        for k in NOTES[:n]:
            link.out.send(mido.Message("note_off", note=k))
    late = (g[2] - g0[2]) if means else None
    return max(samples), samples, muted, shed, means, late


parser = argparse.ArgumentParser(description="Measure the registered rig after its identity has been checked.")
parser.add_argument("presets")
parser.add_argument("output")
parser.add_argument("names", nargs="?")
parser.add_argument("--hold", type=float, default=2.0)
parser.add_argument("--run", action="store_true", help="run each patch's transport during every phase")
args = parser.parse_args()
if not 1 <= args.hold <= 60:
    parser.error("--hold must be between 1 and 60 seconds per phase")
ps = presets(args.presets)
if args.run and not os.path.isdir(args.presets):    # (a patch that shipped with patterns up to 1.24.1: with them, its pattern 1 playing)
    withpat = patterned()
    unmatched = withpat.keys() - {name for name, _ in ps}
    if unmatched:
        parser.error("survey patches missing from factory bank: " + ", ".join(sorted(unmatched)))
    ps = [(name, withpat.get(name, data)) for name, data in ps]
filt = args.names.split(',') if args.names else None
unknown = set(filt or []) - {name for name, _ in ps}
if not ps or unknown:
    parser.error("no patches found" if not ps else "unknown patch names: " + ", ".join(sorted(unknown)))
link = M.rig_link()   # (#771: the rig by its USB location and mark; another FM-1 may stay connected)
res = []
for slot, (name, data) in enumerate(ps):
    if filt and name not in filt:
        continue
    r = {"slot": slot, "name": name, "transport": args.run, "hold_seconds": args.hold,
         "patterned": bool(args.run and not os.path.isdir(args.presets) and name in withpat)}
    for n in (0, 1, 4, 8):
        pk, s, ovl, shed, means, late = phase(link, n, data, args.hold, args.run)
        r[f"n{n}_us"] = pk
        r[f"n{n}_samples"] = s
        if means:
            r[f"n{n}_mean_us"] = means                 # the overload guard's mean ISR time at each sample
            r[f"n{n}_late"] = late                     # halves the hardware played before their render ended
        r[f"n{n}_ovl"] = ovl
        r[f"n{n}_shed"] = shed
    r["budget_us"] = 2902
    res.append(r)
    json.dump(res, open(args.output, 'w'), indent=1)
    worst = max(r['n0_us'], r['n1_us'], r['n4_us'], r['n8_us'])
    print(f"{slot:2} {name:16} rest {r['n0_us']:5} 1 {r['n1_us']:5} 4 {r['n4_us']:5} 8 {r['n8_us']:5}  "
          f"({100 * worst / 2902:.1f} %)  s1 {r['n1_samples']} s8 {r['n8_samples']}", flush=True)
json.dump(res, open(args.output, 'w'), indent=1)
