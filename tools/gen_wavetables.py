#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# The wavetables of the `wavetable` module: banks of eight frames, each frame a band-limited single cycle given by
# its first 32 harmonics. Writes
#   firmware/src/wt_recipe.h   the layout of the tables (three mip levels of 32, 16, 8 harmonics, each frame one cycle of
#                              256, 128 or 64 samples plus one guard sample) and the recipe the engine builds them from
#                              when a patch with a Wavetable loads (engine.c wt_build, D-190): each frame's coefficients as
#                              integers, and the samples their integer sums miss by one
#   firmware/test/wt_tables.h  the tables themselves, int16 (Q15): firmware/test/wt_build_test.c checks that wt_build gives
#                              them sample for sample (the firmware carries only the recipe)
#   web/src/wavetables.json    the mip levels and the harmonics (cos, sin coefficients) per frame; modules.ts builds the
#                              same tables from them
# Run from the repo root:  python3 tools/gen_wavetables.py
import json, math, pathlib
from collections import Counter

ROOT = pathlib.Path(__file__).resolve().parent.parent
NH = 32          # harmonics kept
# the mip levels: (harmonics, samples per cycle). Each level has 8 samples per period of its top harmonic (D-1121).
MIPS = [(32, 256), (16, 128), (8, 64)]
FRAMES = 8

def dft(f, nh=NH, res=4096):
    """cos / sin coefficients of harmonics 1..nh of the periodic function f(t), t in [0, 1)"""
    xs = [f(i / res) for i in range(res)]
    out = []
    for k in range(1, nh + 1):
        c = sum(x * math.cos(2 * math.pi * k * i / res) for i, x in enumerate(xs)) * 2 / res
        s = sum(x * math.sin(2 * math.pi * k * i / res) for i, x in enumerate(xs)) * 2 / res
        out.append((c, s))
    return out

def harm(amps):
    """a frame from harmonic amplitudes {k: a} (sines)"""
    return [(0.0, amps.get(k, 0.0)) for k in range(1, NH + 1)]

def mix(a, b, t):
    return [(x[0] * (1 - t) + y[0] * t, x[1] * (1 - t) + y[1] * t) for x, y in zip(a, b)]

def synth(coef, nh, n):
    return [sum(c * math.cos(2 * math.pi * k * i / n) + s * math.sin(2 * math.pi * k * i / n) for k, (c, s) in enumerate(coef[:nh], 1)) for i in range(n)]

def normalize(coef):
    peak = max(abs(v) for v in synth(coef, NH, 2048))
    return [(c / peak, s / peak) for c, s in coef]

sine = lambda t: math.sin(2 * math.pi * t)
tri = lambda t: 4 * abs(t - math.floor(t + 0.5)) - 1
saw = lambda t: 2 * t - 1
def pulse(d):
    return lambda t: 1.0 if t < d else -1.0

# bank 0 "analog": sine .. triangle .. saw .. square .. narrow pulses
SINE, TRI, SAW, SQ = dft(sine), dft(tri), dft(saw), dft(pulse(0.5))
analog = [SINE, TRI, mix(TRI, SAW, 0.5), SAW, mix(SAW, SQ, 0.5), SQ, dft(pulse(0.25)), dft(pulse(0.1))]

# bank 1 "organ": drawbar-like harmonic sets
organ = [
    harm({1: 1}),
    harm({1: 1, 2: 0.7}),
    harm({1: 1, 3: 0.6}),
    harm({1: 1, 2: 0.8, 3: 0.6, 4: 0.5}),
    harm({1: 0.8, 2: 1, 4: 0.6, 8: 0.4}),
    harm({1: 1, 3: 0.8, 5: 0.6, 7: 0.4}),
    harm({k: 1 / math.sqrt(k) for k in range(1, 9)}),
    harm({1: 1, 6: 0.6, 8: 0.5, 12: 0.4}),
]

# bank 2 "formant": a bump of harmonics that moves up the series, the fundamental always present
def formant(i):
    c = 1.5 + i * 2.2
    w = 1 + i * 0.4
    return harm({k: math.exp(-((k - c) / w) ** 2 / 2) + (0.3 if k == 1 else 0) for k in range(1, NH + 1)})
form = [formant(i) for i in range(FRAMES)]

# bank 3 "digital": shapes with steps and corners
def stair(levels):
    return lambda t: (math.floor((math.sin(2 * math.pi * t) * 0.999 + 1) / 2 * levels) + 0.5) / levels * 2 - 1
half = lambda t: max(0.0, math.sin(2 * math.pi * t)) * 2 - 1
trap = lambda t: max(-1.0, min(1.0, 3 * tri(t)))
synced = lambda t: math.sin(2 * math.pi * ((t * 2.5) % 1))
full = lambda t: abs(math.sin(2 * math.pi * t)) * 2 - 1
cubed = lambda t: math.sin(2 * math.pi * t) ** 3
notch = lambda t: saw(t) if t < 0.5 else -saw(t)
digital = [dft(stair(4)), dft(stair(8)), dft(half), dft(trap), dft(synced), dft(full), dft(cubed), dft(notch)]

# bank 4 "eml color": EML 101 owner's manual pp. 9-10, plus the service notes' "double saw" endpoint.
# Triangle -> sloped square -> square -> saw -> double saw (one octave up, no fundamental).
# The intermediate knob positions are our interpolation, not a measured calibration of the original pot.
SLOPE = mix(TRI, SQ, 0.5)
DOUBLE_SAW = dft(lambda t: saw((2 * t) % 1))
eml_color = [TRI, mix(TRI, SLOPE, 0.5), SLOPE, SQ, mix(SQ, SAW, 0.5), SAW, mix(SAW, DOUBLE_SAW, 0.5), DOUBLE_SAW]

BANKS = [('analog', analog), ('organ', organ), ('formant', form), ('digital', digital), ('eml color', eml_color)]
frames = [normalize(f) for _, bank in BANKS for f in bank]

# the JSON for the reference engine
js = {'banks': [n for n, _ in BANKS], 'mips': [list(m) for m in MIPS],
      'frames': [[[round(c, 7), round(s, 7)] for c, s in f] for f in frames]}
(ROOT / 'web/src/wavetables.json').write_text(json.dumps(js, separators=(',', ':')) + '\n')

# the tables, from the rounded coefficients (so both engines start from the same numbers): level after level
log2n = [n.bit_length() - 1 for _, n in MIPS]
assert all(1 << b == n for b, (_, n) in zip(log2n, MIPS))
offs, total = [], 0
for _, n in MIPS:
    offs.append(total)
    total += len(frames) * (n + 1)
table = []
for nh, n in MIPS:
    for f in js['frames']:
        ys = synth([(c, s) for c, s in f], nh, n)
        ys.append(ys[0])
        table += [max(-32768, min(32767, round(y * 32767))) for y in ys]
assert len(table) == total

# the recipe: each coefficient as an integer C = round(c x 32767 x 2^COEF_F) (24 bits); a sample is
# round(sum C x SIN_T[angle] / 2^(COEF_F + 30)), clamped, with SIN_T (firmware/src/dsp_tables.h: a sine, Q30, 1,024 entries a
# turn), which holds every angle the three levels need. The integer sums miss the table above by one at a few samples:
# WT_FIX lists them, so the engine's tables are this table sample for sample
COEF_F = 7
dsp = (ROOT / 'firmware/src/dsp_tables.h').read_text()
sb = dsp[dsp.index('SIN_T['):]
quarter = [int(x) for x in sb[sb.index('{') + 1:sb.index('};')].replace('\n', ' ').split(',') if x.strip()]
assert len(quarter) == 257
SIN_T = [(-1 if i & 512 else 1) * quarter[abs((i & 511) - 256)] for i in range(1025)]
assert len(SIN_T) == 1025 and SIN_T[256] == 1 << 30
icoef = [[v for c, s in f for v in (round(c * 32767 * (1 << COEF_F)), round(s * 32767 * (1 << COEF_F)))] for f in js['frames']]
assert all(-(1 << 23) <= v < (1 << 23) for f in icoef for v in f)
shift = COEF_F + 30
built = []
for nh, n in MIPS:
    for C in icoef:
        step = 1024 // n
        ys = []
        for i in range(n):
            acc = 0
            for k in range(1, nh + 1):
                a = k * i * step
                acc += C[2 * k - 2] * SIN_T[(a + 256) & 1023] + C[2 * k - 1] * SIN_T[a & 1023]
            ys.append(max(-32768, min(32767, (acc + (1 << (shift - 1))) >> shift)))
        built += ys + [ys[0]]
fixes = [(i, table[i] - b) for i, b in enumerate(built) if table[i] != b]
assert all(abs(d) == 1 for _, d in fixes) and total <= 32768
# Equal frames share a recipe. The high byte distinguishes three ranges without another tag:
# 0..159: three bytes, 160..239: two, 240..255: a common two-byte value at the start of WT_CVAL.
unique = dict.fromkeys(map(tuple, icoef))
counts = Counter(v for f in unique for v in f if v)
common = [v for v, n in counts.most_common() if n > 2 and -10240 <= v < 10240][:16]
cbytes = bytearray()
for v in common:
    cbytes.extend((v + (200 << 8)).to_bytes(2, 'big'))
for f in unique:
    mask = bytes(sum(1 << b for b in range(8) if f[8 * j + b]) for j in range(8))
    width = next(w for w in (1, 2, 4, 8) if mask[:w] * (8 // w) == mask)
    assert len(cbytes) < 4096
    unique[f] = len(cbytes) | (width - 1) << 12
    cbytes.extend(mask[:width])
    for v in f:
        if not v:
            continue
        if v in common:
            cbytes.append(240 + common.index(v))
        elif -10240 <= v < 10240:
            cbytes.extend((v + (200 << 8)).to_bytes(2, 'big'))
        else:
            assert -(80 << 16) <= v < (80 << 16)
            cbytes.extend((v + (80 << 16)).to_bytes(3, 'big'))
mask_at = [unique[tuple(f)] for f in icoef]
fix = [i | (0x8000 if d > 0 else 0) for i, d in fixes]

HEAD = ['/* SPDX-License-Identifier: GPL-3.0-only */', '/* Generated by tools/gen_wavetables.py. Do not edit. */', '#pragma once',
        '#include <stdint.h>']
L = HEAD + [
    f'#define WT_FRAMES {len(frames)}', f'#define WT_MIPS {len(MIPS)}',
    '/* mip 0 = 32 harmonics, 1 = 16, 2 = 8. A frame at mip m is 2^WT_LOG2N[m] samples of one cycle (Q15) and a guard sample',
    ' * that repeats sample 0 for the interpolation; frame f starts at WT_OFF[m] + f x (2^WT_LOG2N[m] + 1) of the tables,',
    ' * WT_TOTAL samples in all (engine.c builds them, wt_build) */',
    f'#define WT_TOTAL {total}u',
    f'static const uint8_t WT_LOG2N[WT_MIPS] = {{{", ".join(map(str, log2n))}}};',
    f'static const uint16_t WT_OFF[WT_MIPS] = {{{", ".join(map(str, offs))}}};',
    '/* WT_CMASK[f]: bits 0..11 locate the frame in WT_CVAL, bits 12..15 give its mask length minus one. Repeat the mask',
    ' * to eight bytes: bit 2(k - 1) says harmonic k\'s cosine is stored, the next bit its sine. The coefficients follow in',
    ' * that order, big-endian. First byte 0..159: three bytes biased by 80 << 16; 160..239: two biased by 200 << 8;',
    ' * 240+i: the two-byte value at WT_CVAL + 2i. Each is',
    f' * round(c x 32767 x 2^{COEF_F}). A sample is round(sum C x SIN_T[angle] / 2^WT_CSHIFT), clamped to int16. WT_FIX: the',
    ' * samples those sums miss by one, by their index in the tables (bits 0..14), bit 15 one more, else one less */',
    f'#define WT_CSHIFT {shift}u', f'#define WT_NFIX {len(fix)}u',
    'static const uint16_t WT_CMASK[WT_FRAMES] = {']
L += ['  ' + ', '.join(map(str, mask_at[i:i + 8])) + ',' for i in range(0, len(mask_at), 8)]
L += ['};', 'static const uint8_t WT_CVAL[] = {']
L += ['  ' + ', '.join(map(str, cbytes[i:i + 24])) + ',' for i in range(0, len(cbytes), 24)]
L += ['};', 'static const uint16_t WT_FIX[WT_NFIX] = {']
L += ['  ' + ', '.join(map(str, fix[i:i + 16])) + ',' for i in range(0, len(fix), 16)]
L += ['};', '/* what every frame plays when a patch leaves no room for the tables: frame 0 (the sine) at mip 0 */',
      f'static const int16_t WT_SINE[{MIPS[0][1] + 1}] = {{']
sine0 = table[0:MIPS[0][1] + 1]
L += ['  ' + ', '.join(map(str, sine0[i:i + 16])) + ',' for i in range(0, len(sine0), 16)]
L.append('};')
(ROOT / 'firmware/src/wt_recipe.h').write_text('\n'.join(L) + '\n')

L = HEAD + ['#include "../src/wt_recipe.h"',
            '/* the tables as wt_build (engine.c) must make them from the recipe: firmware/test/wt_build_test.c checks it */',
            'static const int16_t WT_T[WT_TOTAL] = {']
for m, (nh, n) in enumerate(MIPS):
    L.append(f'  /* mip {m}: {nh} harmonics, {n} samples */')
    for f in range(len(frames)):
        q = table[offs[m] + f * (n + 1):offs[m] + (f + 1) * (n + 1)]
        rows = [', '.join(str(v) for v in q[i:i + 16]) for i in range(0, len(q), 16)]
        L.append('  ' + ',\n  '.join(rows) + ',')
L.append('};')
(ROOT / 'firmware/test/wt_tables.h').write_text('\n'.join(L) + '\n')
print(f'wrote {len(frames)} frames x {len(MIPS)} mips, {total * 2} bytes of tables; {len(unique)} distinct recipes, '
      f'{len(fix)} samples put right, {len(mask_at) * 2 + len(cbytes) + 2 * len(fix) + 2 * len(sine0)} bytes with the sine')
