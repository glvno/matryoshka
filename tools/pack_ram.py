# SPDX-License-Identifier: GPL-3.0-only
"""Pack the app's RAM sections for ram_unpack.h. Use the unchanged .text as a free dictionary of pi32v2 code."""
import shutil
import struct
import subprocess
from pathlib import Path

from gen_splash import RangeEncoder


def tokens(text, raw):
    """Least estimated cost at each halfword, working backwards. A match uses either a 19-bit halfword index in
    .text or a distance back in raw, shortest distance first. Only index prefixes that can start a match in raw."""
    starts = {raw[i:i + 4]: [] for i in range(0, len(raw) - 2, 2)}
    # hits is searched backwards. Prefer the lowest flash index on ties: the range coder sees more
    # leading zeros in the 19 address bits. RAM matches still come first, nearest first.
    for pos in range(len(text) - 4, -1, -2):
        hits = starts.get(text[pos:pos + 4])
        if hits is not None:
            hits.append(pos)
    # A nonnegative start means flash, a negative one a distance back in RAM. Limit the match search on long runs
    # (a nearer match already reaches all the way to the end of the run).
    choices = []
    for at in range(0, len(raw) - 2, 2):
        hits = starts[raw[at:at + 4]]
        longest, options = 2, []
        for pos in reversed(hits):
            src = raw if pos < 0 else text
            j = ~pos if pos < 0 else pos
            limit = min(len(raw) - at, len(src) - j, 256)
            if limit <= longest or src[j + longest:j + longest + 2] != raw[at + longest:at + longest + 2]:
                continue
            length = 4
            while length < limit and src[j + length:j + length + 2] == raw[at + length:at + length + 2]:
                length += 2
            if length > longest:
                options.append((j - at if pos < 0 else pos, length // 2))
                longest = length
                if longest == 256:
                    break
        choices.append(options)
        hits.append(~at)
    # Estimate literal prices from the same five byte distributions as pack(): one for the high byte,
    # four for the low byte selected by the high two bits. Round log2(total / frequency) up to whole bits.
    count = len(raw) // 2
    high = [0] * 256
    low = [[0] * 256 for _ in range(4)]
    for at in range(0, len(raw), 2):
        hi = raw[at + 1]
        high[hi] += 1
        low[hi >> 6][raw[at]] += 1
    totals = [sum(row) for row in low]
    costs = [0] * (count + 1)
    plan = [(0, 1)] * count
    for i in reversed(range(count)):
        hi = raw[2 * i + 1]
        tree = hi >> 6
        costs[i] = (1 + ((count - 1) // high[hi]).bit_length()
                    + ((totals[tree] - 1) // low[tree][raw[2 * i]]).bit_length() + costs[i + 1])
        for pos, longest in choices[i] if i < len(choices) else ():
            address = 19 if pos >= 0 else 3 + (-pos // 2).bit_length()
            for size in range(2, longest + 1):
                cost = address + 2 * (size - 1).bit_length() + 1 + costs[i + size]
                if cost < costs[i]:
                    costs[i], plan[i] = cost, (pos, size)
    i = 0
    while i < count:
        pos, size = plan[i]
        yield 2 * i, pos, size
        i += size


def checker(out, clang):
    """Build the same C decoder on the host or in the Linux toolchain container. The latter has LLVM but no host
    compiler: the JieLi compiler can emit x86-64 LLVM IR, which lli runs against the container's libc."""
    src = Path(__file__).with_name('check_ram.c')
    if shutil.which('cc'):
        exe = out / 'check-ram'
        subprocess.run(['cc', '-std=c99', '-O2', src, '-o', exe], check=True)
        return [exe]
    ir = out / 'check-ram.ll'
    subprocess.run([clang, '-target', 'x86_64-linux-gnu', '-ffreestanding', '-S', '-emit-llvm', '-O2', src, '-o', ir],
                   check=True)
    return ['lli', ir]


def pack(text, raw, crc, out, clang):
    """Return the app only after the actual boot decoder has reproduced every byte of the linked RAM sections."""
    if len(text) >= 1 << 20 or len(raw) >= 1 << 16 or (len(text) | len(raw)) % 4:
        raise SystemExit('build: RAM packing needs word-aligned sections, text under 1 MiB and RAM image under 64 KiB')
    enc = RangeEncoder()
    p = [0x8001] * (128 + 5 * 256)

    def number(k, value):
        bits = value.bit_length() - 1
        for j in range(bits + 1):
            enc.bit(p, k + j, int(j < bits))
        for j in reversed(range(bits)):
            enc.bit(p, k + 16 + j, value >> j & 1)

    def literal(tree, value):
        node = 1
        for j in reversed(range(8)):
            node = node * 2 + enc.bit(p, 128 + 256 * tree + node, value >> j & 1)

    for at, pos, size in tokens(text, raw):
        if not enc.bit(p, 0, int(size > 1)):
            hi = raw[at + 1]
            literal(0, hi)
            literal(1 + (hi >> 6), raw[at])
        else:
            number(2, size - 1)
            if enc.bit(p, 1, int(pos < 0)):
                number(34, -pos // 2)
            else:
                for k in range(19):
                    enc.bit(p, 66 + k, pos >> (19 - k) & 1)
    stream = enc.finish()
    packed = struct.pack('<HH', len(stream), crc) + stream
    app = text + (packed + b'\xff' * (-len(packed) % 4))
    decoded = subprocess.run([*checker(out, clang), str(len(text)), str(len(raw))], input=app, stdout=subprocess.PIPE)
    if decoded.returncode or decoded.stdout != raw:
        raise SystemExit('build: boot decoder did not reproduce the linked RAM sections')
    print(f'RAM image: {len(raw)} B packed to {len(packed)} B, decoded byte for byte')
    return app
