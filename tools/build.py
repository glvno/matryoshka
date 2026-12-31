#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Build Matryoshka: the app, the update loader and an installable .fwsc package.

  tools/build.py [--release X.Y.Z[-suffix]] [--out-dir build/variant] [--layout legacy|modern|modern146|both]

One firmware image per controls layout (D-1962): MODERN (matryoshka.*), MODERN with 1.46.1 shortcuts
(matryoshka-modern146.*) and LEGACY (matryoshka-legacy.*), each with its own factory region and HELP section.
--layout (or FM1_LAYOUT) selects one; the default "both" builds all three.
Outputs in build/ (or --out-dir, within build/), per image: <stem>.bin (app),
<stem>.fwsc (package) and <stem>.json (its version, identity, size, sha256 and layout); once: loader/ota.bin (update
loader) and matryoshka-font.bin (the shared font image). A release build (--release X.Y.Z) writes
<stem>-X.Y.Z.fwsc / .json and a folder release-X.Y.Z/ with those, the apps, the font, SHA256SUMS, the sample attribution
and the licence files.
Identity: FM-1_7MMmmpp (7, then major, minor and patch as two digits each: 1.8.0 = FM-1_7010800); dev and CI builds
FM-1_7000000 (#216).
See docs/EMULATOR.md, "Local development builds", for the toolchain and the SDK.

Every build is for the AC791N's single-precision FPU (FPU_FLAGS, the toolchain's r3 libraries; #979, D-1111). M1_BENCH=1
(a measurement build, never released, #950) compiles in the CPU benchmark (firmware/src/bench.c, DIAG pages 178..,
tools/m1_link.py fpubench) and links the toolchain's libm. It defaults to 0.

The JieLi toolchain is Linux x86-64 only. JIELI_TOOLCHAIN points at it; on
macOS (or with JIELI_DOCKER=1) the build runs in one linux/amd64 container.
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
FW = SRC / "firmware"
FONT_BIN = FW / "src" / "font_area.bin"   # generated with font_bc.h, independent of the website's released bundle
OUT = SRC / "build"
GEN = OUT / "gen"
LDR = OUT / "loader"
sys.path.insert(0, str(SRC / "tools"))
import fm1pkg_make  # noqa: E402
import lz4blk  # noqa: E402
import pack_ram  # noqa: E402
import size_fns  # noqa: E402

APP_XIP = 0x02000120                # app.bin offset 0 in the XIP map; the SPL jumps here
APP_SLOT = fm1pkg_make.APP_SLOT
BOOT_SLOT = 0x93000 - 0x4120       # physical app.bin start through the last byte before the expansion
LOADER_LOAD = 0x01C0A800
LOADER_NAME = b"usb_hid_ota.bin"    # the file name the SPL looks for
DOCKER_IMAGE = os.environ.get("JIELI_DOCKER_IMAGE", "m1build:latest")
CFLAGS = ["-Os", "-ffunction-sections", "-fno-builtin", "-Wall", "-Wno-unused-function"]
APP_SWITCHES = ("FELUCCA_FLASH", "FELUCCA_OTA", "FELUCCA_OTA_DRYRUN", "FELUCCA_OTA_RAMONLY", "FELUCCA_CDC",
                "FELUCCA_UAC", "FELUCCA_UAC_TONE", "FELUCCA_UAC_48K", "FELUCCA_ICONS", "FELUCCA_SLICE", "FELUCCA_FM4",
                "FELUCCA_CDC_DEFAULT", "FELUCCA_UAC_AS_FIRST", "FELUCCA_UAC_MIDI_LAST", "FELUCCA_USB_HS", "M1_EMU_MIDI",
                "ENG_AOT", "ENG_BUF_REUSE", "M1_BENCH")
# the images (D-1962): layout -> (FM1_LAYOUT, its index in controls.h CTL_LAYOUT_*: the firmware compiles that layout
# alone; the stem of its files; its factory region's image). MODERN keeps the names a build had before
LAYOUTS = {"modern": (1, "matryoshka", "matryoshka-factory.bin"),
           "modern146": (1, "matryoshka-modern146", "matryoshka-factory-modern146.bin"),
           "legacy": (0, "matryoshka-legacy", "matryoshka-factory-legacy.bin")}
SPEED = "-O2"                       # LEGACY baseline; app_optimization selects MODERN's compact pipeline
# what JieLi's AC79 SDK and FM1 Open compile with (#950, #979): the single-precision FPU (-mcpu=r3 -mfprev1), and every
# float result rounded as written (no fused multiply-add)
FPU_FLAGS = ["-mcpu=r3", "-mfprev1", "-ffp-contract=off"]
# the app's code built for size takes a switch's jump table only when 60 % of its entries are cases (the compiler's 40 %
# before; #1904: 176 B less, and no function the audio interrupt or the other interrupts reach compiles differently). The
# speed-built audio path keeps its own density (-jump-table-density), and the loader keeps the compiler's
APP_SIZE_FLAGS = ["-mllvm", "-optsize-jump-table-density=60",
                  "-mllvm", "-pi32v2-merge-max-offset=64", "-mllvm", "-tail-merge-size=1"]
# Functions that run from SRAM (#1072, #803): their compiled sections (-ffunction-sections: .text.NAME) are renamed
# .fast_text.NAME in matryoshka.o before the link, so the code is the compiler's own, only placed elsewhere (app.ld .fast_text,
# in NOINIT, copied there at boot by main.c). Only functions the compiler keeps out of line everywhere: a section attribute in
# the source would instead stop this compiler inlining across the two sections and change the code. Code from the flash
# runs through a 32 KB instruction cache that a block's code overflows, so most of it is fetched again every block (about
# 2 us a 64-byte line); the list is the code with the most of those fetches per byte, in the emulator's timing model:
# tools/pick_fast_text.py, over the 21 factory patches held and playing groovebox patches, half each (#2140). Main-loop
# fills count 30 % of audio fills. Keep the note allocation helpers here for attacks during playback.
# Check all layouts: changing this list also changes inlining and placement in flash
# (size_fns.py).
# It must fit in NOINIT after .noinit (build.py checks), and nothing in it may run before fm1_cstart copies it there (the
# P33 helpers that read the reset reason do). Only this file's functions: the compiler-rt helpers are not renamed.
# Calls and tail calls between the flash and NOINIT are the 4-byte forms, within their +-4 MiB reach
# (tools/emu/src/isa_tests.rs). ENG_RAMCODE=0 leaves everything in the flash. A benchmark build (M1_BENCH=1) defaults to
# 0: its buffers in NOINIT (bench.c, about 4.8 KB) leave no room for the list there.
RAMCODE = os.environ.get("ENG_RAMCODE", "0" if os.environ.get("M1_BENCH") == "1" else "1")
FAST_TEXT = (
    "steps_sounding", "mset_none", "steps_len", "bt_c1_job", "m_const",
    "steps_countdown", "m_vca", "steps_swing_of", "ear_guard", "steps_quiet", "steps_ht",
    "steps_span_out", "ctl_keeps", "ctl_ramp30", "osc_pitch_held", "sig_held", "ring_quiet", "steps_keys",
    "sum_plain", "process", "fm1_alnk0_irq", "sparse_scale", "sin_turn", "input_unused", "fill",
    "signal_mean", "sparse_sum", "steps_skip", "steps_start", "blep_edge",
    "m_noise", "render_item", "eng_lane_run", "sig_low", "inc_span", "m_scale", "osc_quiet", "sch_lane",
    "filter_driven", "sig_forget", "svf_g", "key_sets", "bt_span", "group_off", "group_on",
    "m_env", "sig_fill",
) if RAMCODE == "1" else ()
LINE = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*\t(.*)$")

# SDK files of AC79NN_SDK_V1.2.1_2023-12-13 (the tested version)
SDK_SHA256 = {
    "uboot.boot": "4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4",
    "cfg_tool.bin": "276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b",
    "cfg/eq_cfg_hw.bin": "41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d",
}

PRODUCT = "FM-1_7000000"            # package identity (#216: Matryoshka = FM-1_7MMmmpp, dev and CI builds 7000000; before 1.8
                                     # FM-1_7XY; M-VAVE stock 0XX, M-VAVE Open 8 + 6 digits, Felucca 9XY); must match FELUCCA_ID
                                     # in firmware/src/modular.c
VERSION = None                      # FELUCCA_VERSION for release builds (default: firmware/src/modular.c)
FW_VERSION = (0, 0, 0)              # major, minor, patch: INFO's last three bytes (proto.c), 0.0.0 = a dev or CI build
MARKER_MAX = 20                     # the .fwsc marker: one character after each of the first 20 blocks (fm1pkg_make.ufw)
HANDSHAKE_MAX = 27                  # the identity handshake's body (ota.c ota_reply_identity)


def release_identity(release):
    """--release X.Y.Z[-suffix] -> (identity, version string, (major, minor, patch)); SystemExit when it does not fit"""
    m = re.fullmatch(r"(\d{1,2})\.(\d{1,2})\.(\d{1,2})(?:-([A-Za-z0-9]+))?", release)
    if not m:
        raise SystemExit(f"--release {release}: use X.Y.Z or X.Y.Z-suffix (patch required), each 0..99")
    ver = tuple(int(x) for x in m.groups()[:3])
    if ver == (0, 0, 0):
        raise SystemExit("--release 0.0.0: that is the identity of dev and CI builds")
    product = "FM-1_7" + "".join(f"{x:02d}" for x in ver)
    version = "v" + ".".join(map(str, ver)) + ("-" + m[4].upper() if m[4] else "")   # v1.8.0, v1.8.0-RC1
    check_identity(product)
    return product, version, ver


def check_identity(product):
    """the identity fits the .fwsc marker and the handshake, and no marker byte encodes to 0x7D (fm1pkg_make.ufw)"""
    if len(product) > MARKER_MAX or len(product) > HANDSHAKE_MAX:
        raise SystemExit(f"identity {product!r}: at most {MARKER_MAX} characters")
    if any((ord(c) + i + 1) & 0xFF == 0x7D for i, c in enumerate(product)):
        raise SystemExit(f"identity {product!r}: a character encodes to the unused marker 0x7D")


def toolchain():
    tc = os.environ.get("JIELI_TOOLCHAIN", Path.home() / ".jieli/toolchain")
    if not tc or not (Path(tc) / "pi32v2" / "bin" / "clang").exists():
        raise SystemExit("JIELI_TOOLCHAIN must point at the JieLi Linux toolchain "
                         "(the directory with pi32v2/ and common/; see tools/get_toolchain.sh)")
    return Path(tc).resolve()


def use_docker():
    native = platform.system() == "Linux" and platform.machine() in ("x86_64", "AMD64")
    return os.environ.get("JIELI_DOCKER", "0" if native else "1") == "1"


def docker_build(args):
    """Keep clang, objcopy and ld in the same filesystem. In particular ld needs the container's r3 libraries."""
    sdk = Path(args.sdk or os.environ.get("AC79_SDK", Path.home() / ".jieli/ac79-sdk")).resolve()
    if not (sdk / "cpu/wl82/tools").is_dir():
        raise SystemExit(f"build: no AC79 SDK at {sdk}; set AC79_SDK or pass --sdk")
    cmd = ["docker", "run", "--rm", "--platform", "linux/amd64", "--network", "none",
           "-v", f"{SRC}:/work:ro", "-v", f"{OUT}:/work/{OUT.relative_to(SRC)}",
           "-v", f"{toolchain()}:/opt/jieli:ro", "-v", f"{sdk}:/sdk:ro", "-w", "/work",
           "-e", "JIELI_TOOLCHAIN=/opt/jieli", "-e", "AC79_SDK=/sdk", "-e", "JIELI_DOCKER=0"]
    for name in (*APP_SWITCHES, "ENG_RAMCODE", "FELUCCA_SPEED", "FELUCCA_USB_LAYOUT"):
        if name in os.environ:
            cmd.extend(["-e", name])
    cmd.extend([DOCKER_IMAGE, "python3", "tools/build.py", "--layout", args.layout])
    if args.out_dir:
        cmd.extend(["--out-dir", str(OUT.relative_to(SRC))])
    if args.release:
        cmd.extend(["--release", args.release])
    return subprocess.run(cmd, cwd=SRC).returncode


def tc(tool, *args):
    """run a toolchain binary (pi32v2/bin/..., common/bin/...) with cwd SRC; paths relative to SRC"""
    rel = [str(Path(a).resolve().relative_to(SRC)) if isinstance(a, Path) else a for a in args]
    if tool == "cc":                # the toolchain's cc wrapper needs python3; call clang directly
        tool, rel = "pi32v2/bin/clang", ["-target", "pi32v2", *rel]
    cmd = [str(toolchain() / tool), *rel]
    r = subprocess.run(cmd, cwd=SRC, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit(f"build: {tool} failed")
    if r.stderr.strip():
        sys.stderr.write(r.stderr)
    return r.stdout


def tc_all(*cmds):
    with ThreadPoolExecutor(len(cmds)) as ex:
        return list(ex.map(lambda c: tc(*c), cmds))


def generate():
    """generated headers (UI fonts, icons, keycaps, palettes, tables, samples)"""
    GEN.mkdir(parents=True, exist_ok=True)
    for old in ("felucca_font.h", "felucca_icons.h"):     # headers of the bitmap font and icon atlas
        (GEN / old).unlink(missing_ok=True)
    tools = SRC / "tools"
    cmds = [[tools / "gen_aa_font.py", GEN / "ui_fonts.h", "--preset", "inter-tight"],
            [tools / "gen_aa_icons.py", GEN / "ui_icons.h"],
            [tools / "gen_aa_keycaps.py", GEN / "ui_keycaps.h"],
            [tools / "gen_ui_palettes.py", GEN / "ui_palettes.h"],
            [tools / "gen_tables.py", GEN / "felucca_tables.h"],
            [tools / "gen_fm6_patches.py", GEN / "felucca_fm6.h"],
            [tools / "gen_samples.py", GEN / "felucca_samples.h"]]
    procs = [subprocess.Popen([sys.executable, *map(str, c)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True) for c in cmds]
    failed = []
    for c, p in zip(cmds, procs):
        sys.stdout.write(p.communicate()[0])
        if p.returncode:
            failed.append(c[0].name)
    if failed:
        raise SystemExit(f"build: {', '.join(failed)} failed")


# ---- update loader

def crc16(d, c=0):
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def ldr_head(dcrc, a, b, attr, name):
    body = struct.pack("<HIIBBH16s", dcrc, a, b, attr, 0, 0, name)
    return struct.pack("<H", crc16(body)) + body


def ldr_wrap(image):
    """ota.bin = outer JLFS head (32 B) + inner head (32 B, load address) +
    blocks [clen u32][dlen u32][LZ4 block], dlen 4096 except the last"""
    blocks = bytearray()
    for i in range(0, len(image), 4096):
        raw = image[i:i + 4096]
        c = lz4blk.compress(raw)
        if len(c) > 4096 or lz4blk.decompress(c) != raw:
            raise SystemExit(f"loader: block {i // 4096} does not compress below 4096 B")
        blocks += struct.pack("<II", len(c), len(raw)) + c
    inner = ldr_head(crc16(image), len(image), LOADER_LOAD, 0, LOADER_NAME)
    body = inner + bytes(blocks)
    return ldr_head(crc16(body), 0x20, len(body), 0x41, LOADER_NAME) + body


def build_loader():
    LDR.mkdir(parents=True, exist_ok=True)
    src = FW / "loader"
    for switch in ("ENG_AOT", "ENG_RAMCODE", "ENG_BUF_REUSE"):
        if os.environ.get(switch, "0") not in ("0", "1"):
            raise SystemExit(f"{switch} must be 0 or 1")
    flags = [*CFLAGS, "-Ifirmware/hal", "-Ifirmware/src"]
    tc_all(("cc", "-c", src / "crt0_ldr.S", "-o", LDR / "crt0_ldr.o"),
           ("cc", *flags, "-c", src / "loader.c", "-o", LDR / "loader.o"))
    elf = LDR / "loader.elf"
    tc("pi32v2/bin/ld", "--gc-sections", "-e", "_start", "-T", src / "loader.ld",
       LDR / "crt0_ldr.o", LDR / "loader.o", "-o", elf)
    _, dis, hdr, syms = tc_all(("common/bin/objcopy", "-O", "binary", "-j", ".text", elf, LDR / "loader.bin"),
                               ("common/bin/objdump", "-d", elf),
                               ("common/bin/objdump", "-h", elf),
                               ("common/bin/objdump", "-t", elf))
    (LDR / "loader.dis").write_text(dis)
    for ln in hdr.splitlines():     # the loader rewrites the flash: nothing may run from XIP
        p = ln.split()
        if len(p) > 4 and p[1].startswith(".") and int(p[3], 16) >= 0x02000000 and int(p[2], 16):
            raise SystemExit(f"loader: section {p[1]} at {p[3]} is outside RAM")
    image = (LDR / "loader.bin").read_bytes()
    if not image or len(image) > 0x14000:
        raise SystemExit("loader: image empty or too big")
    ota = ldr_wrap(image)
    (LDR / "ota.bin").write_bytes(ota)
    bss = [int(ln.split()[0], 16) for ln in syms.splitlines() if ln.rstrip().endswith("_bss_end")]
    print(f"loader: image {len(image)} B at {LOADER_LOAD:#x}" + (f", bss end {bss[0]:#x}" if bss else ""))
    print(f"loader: ota.bin {len(ota)} B")
    return ota


# ---- app

def ld_regions():
    """firmware/app.ld's MEMORY regions: name -> (origin, length)"""
    regs = {}
    for m in re.finditer(r"^\s*(\w+)\s*\([rwx]+\)\s*:\s*ORIGIN\s*=\s*(\w+),\s*LENGTH\s*=\s*(\w+)",
                         (FW / "app.ld").read_text(), re.M):
        n = m.group(3)
        regs[m.group(1)] = (int(m.group(2), 0), int(n[:-1], 0) * 1024 if n.endswith("K") else int(n, 0))
    return regs


def llvm_objcopy():
    """the host's llvm-objcopy (any version: it copies an ELF of a machine it does not know, relocations and all)"""
    import glob
    for c in ("llvm-objcopy", *(f"llvm-objcopy-{v}" for v in range(25, 13, -1))):
        if shutil.which(c):
            return shutil.which(c)
    found = sorted(glob.glob("/usr/lib/llvm-*/bin/llvm-objcopy")) + sorted(glob.glob("/opt/homebrew/opt/llvm/bin/llvm-objcopy"))
    if found:
        return found[-1]
    raise SystemExit("build: FAST_TEXT and the merged variables' alignment need llvm-objcopy on the host (apt install llvm, "
                     "brew install llvm)")


# ---- the FPU's instructions in the disassembly (#979)
# JieLi's objdump cannot print the FPU's instructions (`3f e5` / `3f f5`) nor the float compares: it prints their first two
# bytes as "<unknown instruction>" and reads the rest as an instruction of its own, which can run on into the instruction
# after it and hide that one. The checks read every instruction (check, ram_code_check), so fpu_reread finds the FPU's
# instructions by their encodings (fm1-emu's crates/fm1-isa/src/fpu.rs at the commit tools/emu/Cargo.toml pins),
# disassembles a copy of the ELF with each one replaced by nops, and puts them back in that listing, one line each.
INSN = re.compile(r"^\s*([0-9a-f]+): +((?:[0-9a-f]{2} )+)\s*(\t.*|<unknown instruction>)$")   # also objdump's unknowns
NOP = b"\x00\x00"
FPU_UNARY = {0x1F: "ftoi", 0x5F: "ftou", 0x8F: "itof", 0x9F: "utof"}       # ftoi / ftou truncate
FPU_BINARY = {0: "{d} = {a} + {b}", 1: "{d} = {a} - {b}", 2: "{d} = {a} * {b}", 3: "{d} = {a} / {b}", 5: "{d} = fmin({a}, {b})",
              6: "{d} = fmax({a}, {b})", 7: "{d} += {a} * {b}", 8: "{d} -= {a} * {b}"}
FCMP = {0: ("==", "!="), 1: ("u>=", "<"), 4: ("u>", "<="), 5: (">=", "u<"), 6: (">", "u<=")}   # family: (plain, negated)


def insn_len(b0, b1):
    """an instruction's length from its first two bytes (every instruction objdump prints in the firmware has it)"""
    return 6 if b1 == 0xFF else 4 if b1 >= 0xE0 else 2


def fpu_text(b):
    """what the FPU instruction or float compare b (its bytes) does, as objdump would print it; None if it is neither"""
    w = int.from_bytes(b, "little")
    if len(b) == 4 and b[0] == 0x3F and b[1] in (0xE5, 0xF5):     # f5: the head of a dual-issue pair
        pair = " #" if b[1] == 0xF5 else ""
        if b[2] in FPU_UNARY:
            return f"r{b[3] >> 4} = {FPU_UNARY[b[2]]}(r{b[3] & 15}) (f){pair}"
        op = FPU_BINARY.get(b[2] & 15)
        return op and op.format(d=f"r{b[3] >> 4}", a=f"r{b[2] >> 4}", b=f"r{b[3] & 15}") + f" (f){pair}"
    if len(b) == 4 and b[1] in (0xE8, 0xE9, 0xEC, 0xED, 0xEE):
        op = FCMP[b[1] & 7][b[0] >> 7]
        if b[0] & 0x70 == 0 and w >> 27 & 1:                     # if (rA op rB) goto, the float flag in bit 27
            off = (w >> 16 & 0xFF) | (w >> 24 & 1) << 8
            return f"iff (r{w >> 28} {op} r{w & 15}) goto {2 * (off - 512 if off & 256 else off)}"
        if b[0] & 0x70 == 0x10 and w >> 23 & 1:                  # if (rA op rB) {, the float flag in bit 23
            return f"iff (r{w >> 28} {op} r{w & 15}) {{"
    if len(b) == 6 and b[1] == 0xFF and b[0] >> 4 == 4 and w >> 23 & 1 and b[0] >> 1 & 7 in FCMP:
        off = w >> 32 & 0xFFFF
        return (f"iff (r{w >> 28 & 15} {FCMP[b[0] >> 1 & 7][b[0] & 1]} r{w >> 24 & 15}) goto "
                f"{2 * (off - 65536 if off & 32768 else off)}")
    return None


def fpu_scan(dis):
    """the FPU's instructions in an objdump listing: address -> (bytes, what it does). Each run of instruction lines
    (contiguous addresses, restarted at every label) is walked by instruction length (insn_len), so an instruction that
    objdump's misread swallowed is found as well; one objdump printed itself is left to objdump"""
    found, run = {}, []

    def walk():
        mem, said = {}, {}
        for a, b, t in run:
            said[a] = (len(b), t)
            mem.update((a + i, x) for i, x in enumerate(b))
        pc, end = (run[0][0], run[-1][0] + len(run[-1][1])) if run else (0, 0)
        while pc + 1 < end:
            n = insn_len(mem[pc], mem[pc + 1])
            s = said.get(pc)
            if pc + n <= end and not (s and s[0] == n and "unknown instruction" not in s[1]):
                b = bytes(mem[pc + i] for i in range(n))
                if t := fpu_text(b):
                    found[pc] = (b, t)
            pc += n
        run.clear()

    for ln in dis.splitlines():
        m = INSN.match(ln)
        if m:
            a = int(m.group(1), 16)
            if run and run[-1][0] + len(run[-1][1]) != a:
                walk()
            run.append((a, bytes.fromhex(m.group(2)), m.group(3)))
        elif ln.rstrip().endswith(":"):                          # a label, or a section's start
            walk()
    walk()
    return found


def elf_blank(elf, found, out):
    """write a copy of the ELF with each instruction of found (address -> (bytes, _)) replaced by nops"""
    d = bytearray(elf.read_bytes())
    if d[:6] != b"\x7fELF\x01\x01":
        raise SystemExit(f"{elf}: not a 32-bit little-endian ELF")
    shoff, = struct.unpack_from("<I", d, 32)
    size, count = struct.unpack_from("<HH", d, 46)
    code = [s for s in (struct.unpack_from("<6I", d, shoff + i * size) for i in range(count))
            if s[1] == 1 and s[2] & 4]                          # name, type, flags, address, offset, size: code
    for a, (b, _) in found.items():
        s = next((s for s in code if s[3] <= a and a + len(b) <= s[3] + s[5]), None)
        o = s and s[4] + a - s[3]
        if s is None or d[o:o + len(b)] != b:
            raise SystemExit(f"{elf}: no code section holds {b.hex(' ')} at {a:#x}")
        d[o:o + len(b)] = NOP * (len(b) // 2)
    out.write_bytes(d)


def fpu_merge(dis, found, whole=False):
    """the listing of elf_blank's copy with the FPU's instructions back in place of their nops (whole: the listing of
    every section, which must hold each of them)"""
    out, put, lo, hi = [], set(), 0, 0
    for ln in dis.splitlines():
        m = INSN.match(ln)
        a = int(m.group(1), 16) if m else -1
        if a in found:
            b, t = found[a]
            out.append(f" {a:x}:    {b.hex(' ') + ' ':<18}\t{t}")
            put.add(a)
            lo, hi = a, a + len(b)
        elif not lo < a < hi:
            out.append(ln)
    if whole and put != found.keys():
        raise SystemExit(f"build: the second listing has no instruction at {min(found.keys() - put):#x}")
    return "\n".join(out) + "\n"


def fpu_reread(elf, dis, rt, c1):
    """the listings (whole, .ram_text, .c1_text) with every FPU instruction on a line of its own and every other
    instruction as objdump prints it; unchanged, with no second objdump, when the firmware has none"""
    found = fpu_scan(dis)
    if not found:
        return dis, rt, c1
    copy = elf.with_name(elf.stem + "-nofpu.elf")
    elf_blank(elf, found, copy)
    again = tc_all(("common/bin/objdump", "-d", copy), ("common/bin/objdump", "-d", "-j", ".ram_text", copy),
                   ("common/bin/objdump", "-d", "-j", ".c1_text", copy))
    return tuple(fpu_merge(t, found, i == 0) for i, t in enumerate(again))


def check_jump_tables(syms, sections):
    """Check the linked table bytes, not objdump's interpretation of embedded data as instructions."""
    # JieLi can emit tbb even when a case is more than 255 halfwords away. The truncated offset then
    # branches into the table itself (process, 1.46), or aliases another case. Only the former is detectable here.
    labels = {name: int(addr, 16) for addr, name in re.findall(r"^([0-9a-f]+) .*\s(\.GJTI[SE]\S+)$", syms, re.M)}
    for name, start in labels.items():
        if not name.startswith(".GJTIS"):
            continue
        end = labels.get(".GJTIE" + name[6:])
        if not end or end <= start:
            raise SystemExit(f"build: missing jump table end for {name} at {start:#x}")
        for base, code in sections:
            if base <= start - 2 and end <= base + len(code):
                break
        else:
            raise SystemExit(f"build: no code section holds jump table {name} at {start:#x}")
        op = struct.unpack_from("<H", code, start - base - 2)[0] & 0xfff0
        if op not in (0x0100, 0x0110):           # tbb [R], tbh [R]
            raise SystemExit(f"build: no table branch before {name} at {start:#x}")
        width = 1 if op == 0x0100 else 2
        limit = end - base
        if width == 1 and code[limit - 1] == 0:  # an odd number of byte entries is padded to a halfword
            limit -= 1
        for i, pos in enumerate(range(start - base, limit, width)):
            offset = code[pos] if width == 1 else struct.unpack_from("<H", code, pos)[0]
            target = start + 2 * offset
            if target < end:
                raise SystemExit(f"build: jump table {name} at {start:#x} entry {i} branches into the table "
                                 f"at {target:#x}; split the switch to avoid offset overflow")


# Only individually sectioned constants used by the panel or after patch loading starts. In particular, the
# splash looks up the factory logo (including FC_TIER) before fl_plain_window_init; it and USB recovery use
# font5x7, not the panel's font_s. Never move shared string pools, compiler-merged globals or executable code.
LATE_TABLES = (
    "font_s_bits", "font_s_g", "font_s_map", "coverage_codes",
    "WT_CVAL", "WT_CMASK", "WT_FIX", "WT_SINE",
    "CHOICE_NAMES", "CHOICE_AT", "DEF_PNAMES", "DEF_PNAME_AT", "DEF_NAMES", "DEF_NAME_AT", "DEF_UNITS",
    "CTL_COND", "HL_TXT", "HL_AT", "HL_COND", "HL_START", "HL_LIST", "SIDE_TAB", "SIDE_COND",
    "MODERN_EDGES", "MODERN_KNOBS", "MODERN_KEYS", "CLASSIC_EDGES", "CLASSIC_KNOBS", "CLASSIC_KEYS",
    "MT_NAMES", "MT_PARTS", "PAR_KINDS", "DEF_PARAMS", "DEF_VALS", "DEFS", "DEF_AOUT", "PACK_FRAC",
)


def late_sections(obj):
    """Fill the extension with whole tables, allowing for different layouts and compiler alignment."""
    _, headers, names, _ = size_fns.elf_object(obj)
    tables = {name: (h[5], h[8]) for name, h in zip(names, headers)
              if h[1] == 1 and h[2] == 2}  # PROGBITS, SHF_ALLOC only (no write, execute, merge)
    # Leave the release reserve contiguous at the end, not in padding before the tables.
    room = APP_SLOT - BOOT_SLOT - 2048
    args = []
    for table in LATE_TABLES:
        name = ".rodata." + table
        if name not in tables:
            continue
        size, align = tables[name]
        # app.ld sorts by decreasing alignment: rounding each table up to its own alignment covers every gap.
        align = max(4, align)
        cost = (size + align - 1) & -align
        if cost <= room:
            room -= cost
            args += ["--rename-section", f"{name}=.late.{table}"]
    return args


def app_image(boot, late):
    """The boot decoder has already checked boot in isolation. Never let its stream spill into late data."""
    if len(boot) > BOOT_SLOT:
        raise SystemExit(f"build: code and packed RAM exceed physical 0x93000 by {len(boot) - BOOT_SLOT} B")
    if len(late) > APP_SLOT - BOOT_SLOT:
        raise SystemExit("build: late data overlaps SDK configuration")
    print(f"Boot image: {len(boot)} B ({BOOT_SLOT - len(boot)} B free); "
          f"late data: {len(late)} B ({APP_SLOT - BOOT_SLOT - len(late)} B free)")
    return boot.ljust(BOOT_SLOT, b"\xff") + late if late else boot


def app_optimization(layout):
    """Use the compact pipeline for MODERN only. Benchmarks may override both passes."""
    return os.environ.get("FELUCCA_SPEED", "-Oz" if layout == "1" else SPEED)


def build_app(stem, layout_defines):
    """Build one image using the same layout defines recorded in its sidecar."""
    for switch in ("ENG_AOT", "ENG_RAMCODE", "ENG_BUF_REUSE", "M1_BENCH"):
        if os.environ.get(switch, "0") not in ("0", "1"):
            raise SystemExit(f"{switch} must be 0 or 1")
    flags = [*CFLAGS, *FPU_FLAGS, *APP_SIZE_FLAGS, "-Ifirmware/hal", "-Ifirmware/src"]
    flags.extend(f"-D{k}={v}" for k, v in layout_defines.items())
    for flag in APP_SWITCHES:      # unset: defaults in the pinned firmware source
        v = os.environ.get(flag)    # unset: the default in firmware/src/modular.c
        if v in ("0", "1"):
            flags.append(f"-D{flag}={v}")
    v = os.environ.get("FELUCCA_USB_LAYOUT")   # firmware/src/usb.c: how the USB composite presents itself (#67), 0..3
    if v in ("0", "1", "2", "3"):
        flags.append(f"-DFELUCCA_USB_LAYOUT={v}")
    flags.append(f'-DFELUCCA_ID="{PRODUCT}"')
    flags += [f"-DM1_FW_{k}={v}" for k, v in zip(("MAJOR", "MINOR", "PATCH"), FW_VERSION)]
    if VERSION:
        flags.append(f'-DFELUCCA_VERSION="{VERSION}"')
    # #798: the audio path for speed. modular.c goes to LLVM IR at SPEED without the optimizer, tools/size_fns.py marks
    # every function the audio interrupt cannot reach 'optsize' (what -Os gives each function; the UI's 'minsize' too,
    # with internal linkage), then the IR is compiled at SPEED. FELUCCA_SPEED=0: -Os everywhere, compiled directly (the
    # build before #798). Each function and variable in a section of its own: the link drops those nothing uses
    speed = app_optimization(layout_defines["FM1_LAYOUT"])
    size = speed != "0"
    flags.append("-fdata-sections")
    sflags = [f for f in flags if f != "-Os"] + [speed] if size else flags
    cmain = (("cc", *sflags, "-S", "-emit-llvm", "-Xclang", "-disable-llvm-optzns", "-c",
              FW / "src" / "modular.c", "-o", OUT / f"{stem}.ll") if size else
             ("cc", *flags, "-c", FW / "src" / "modular.c", "-o", OUT / f"{stem}.o"))
    tc_all(("cc", "-c", FW / "crt0.S", "-o", OUT / "crt0.o"),
           ("cc", "-c", FW / "hal" / "fm1_vec.S", "-o", OUT / "fm1_vec.o"),
           ("cc", "-c", FW / "hal" / "fm1_isr.S", "-o", OUT / "fm1_isr.o"),
           ("cc", "-c", FW / "hal" / "fm1_cpu1.S", "-o", OUT / "fm1_cpu1.o"),   # the second core's entry (#271)
           cmain)
    if size:
        subprocess.run([sys.executable, SRC / "tools" / "size_fns.py", OUT / f"{stem}.ll", OUT / f"{stem}_size.ll",
                        *FAST_TEXT], check=True)
        # Fold identical internal helpers (e.g. the stores' little-endian readers) after size_fns has
        # established linkage. Keep the loader and the direct -Os build on their original flags.
        tc("cc", *[f for f in sflags if not f.startswith(("-I", "-D", "-W"))], "-Xclang", "-fmerge-functions",
           "-c", OUT / f"{stem}_size.ll", "-o", OUT / f"{stem}.o")
    # FAST_TEXT's renames, the code that calls to or from it first in .text (size_fns.py near_fast, app.ld), and the merged
    # variables' blocks to their members' alignment (size_fns.py merged_align); the toolchain's objcopy can do none of them
    fix = [a for f in FAST_TEXT for a in ("--rename-section", f".text.{f}=.fast_text.{f}")]
    fix += size_fns.near_fast(OUT / f"{stem}.o", FAST_TEXT)
    fix += late_sections(OUT / f"{stem}.o")
    if size:
        fix += size_fns.merged_align(OUT / f"{stem}.o", (OUT / f"{stem}_size.ll").read_text())
    if fix:
        subprocess.run([llvm_objcopy(), *fix, OUT / f"{stem}.o"], check=True)
    elf = OUT / f"{stem}.elf"
    lib = toolchain() / "pi32v2" / "lib" / "r3"     # the FPU's libm and float helpers (FPU_FLAGS)
    libm = [str(lib / "libm.a")] if os.environ.get("M1_BENCH") == "1" else []   # the benchmark's sinf, expf, ...
    tc("pi32v2/bin/ld", "--gc-sections", "-e", "_start", "-T", FW / "app.ld", OUT / "crt0.o", OUT / "fm1_vec.o",
       OUT / "fm1_isr.o", OUT / "fm1_cpu1.o", OUT / f"{stem}.o", *libm, str(lib / "libcompiler-rt.a"), "-o", elf)
    for sect in ("text.bin", "late.bin", "data.bin", "ramtext.bin", "c1text.bin", "fasttext.bin"):
        (OUT / sect).unlink(missing_ok=True)
    *_, syms, dis, rt, c1 = tc_all(("common/bin/objcopy", "-O", "binary", "-j", ".text", elf, OUT / "text.bin"),
                                   ("common/bin/objcopy", "-O", "binary", "-j", ".late", elf, OUT / "late.bin"),
                                   ("common/bin/objcopy", "-O", "binary", "-j", ".data", elf, OUT / "data.bin"),
                                   ("common/bin/objcopy", "-O", "binary", "-j", ".ram_text", elf, OUT / "ramtext.bin"),
                                   ("common/bin/objcopy", "-O", "binary", "-j", ".c1_text", elf, OUT / "c1text.bin"),
                                   ("common/bin/objcopy", "-O", "binary", "-j", ".fast_text", elf, OUT / "fasttext.bin"),
                                   ("common/bin/objdump", "-t", elf),
                                   ("common/bin/objdump", "-d", elf),
                                   ("common/bin/objdump", "-d", "-j", ".ram_text", elf),
                                   ("common/bin/objdump", "-d", "-j", ".c1_text", elf))
    dis, rt, c1 = fpu_reread(elf, dis, rt, c1)
    (OUT / f"{stem}.dis").write_text(dis)

    def symv(name):
        return int(re.search(r"^([0-9a-f]+) .*\s" + name + r"$", syms, re.M).group(1), 16)
    text = (OUT / "text.bin").read_bytes()
    # .text stays in place. The boot decoder uses it as a dictionary and unpacks the rest into the pool before the
    # pool's clear. Match main.c's four word copies exactly: even padding before START would shift a copy (#1072).
    late = (OUT / "late.bin").read_bytes()
    if (symv("_app_start") != APP_XIP or symv("_etext") != APP_XIP + len(text)
            or symv("_app_limit") != APP_XIP + BOOT_SLOT or symv("_late_start") != APP_XIP + BOOT_SLOT
            or symv("_late_end") != APP_XIP + BOOT_SLOT + len(late)):
        raise SystemExit("build: app.ld and the packed image disagree on the XIP addresses")
    sections = [(APP_XIP, text)]
    raw = bytearray()
    for sect, start, end in (("ramtext.bin", "_rt_start", "_rt_end"), ("c1text.bin", "_c1_start", "_c1_end"),
                             ("data.bin", "_data_start", "_data_end"), ("fasttext.bin", "_ft_start", "_ft_end")):
        lo, hi = symv(start), symv(end)
        if lo % 4 or hi % 4:
            raise SystemExit(f"{sect}: {start}..{end} is not word aligned")
        blob = (OUT / sect).read_bytes() if (OUT / sect).exists() else b""
        if len(blob) != hi - lo:
            raise SystemExit(f"{sect}: {len(blob)} B, but the boot copies {start}..{end} ({hi - lo} B)")
        if sect != "data.bin":
            sections.append((lo, blob))
        raw += blob
    check_jump_tables(syms, sections)
    if len(raw) != symv("_ram_bytes") or len(raw) > symv("_pool_end") - symv("_pool_start"):
        raise SystemExit("build: RAM image size disagrees with app.ld or exceeds the pool")
    boot = pack_ram.pack(text, bytes(raw), crc16(raw, 0xFFFF), OUT, toolchain() / "pi32v2" / "bin" / "clang")
    img = app_image(boot, late)
    (OUT / f"{stem}.bin").write_bytes(img)
    return img, syms, dis, (rt, c1)


def unknown(dis):
    """the instructions objdump could not print that fpu_reread did not put back: neither the FPU's nor known to objdump"""
    return [ln.strip() for ln in dis.splitlines() if "<unknown instruction>" in ln]


def ram_code_check(rt, c1):
    """.ram_text and .c1_text (their listings after fpu_reread): (errors, notes)"""
    errors, notes = [], []
    rt_calls = [ln for ln in rt.splitlines() if re.search(r"\bcall\b", ln)]
    # (#656) nor an address in the XIP window: a constant or a jump table the compiler put in .rodata would be read there
    rt_xip = [mm.group(3) for mm in map(LINE.match, rt.splitlines()) if mm
              for v in re.findall(r"(?<![\w.])(-?\d+)\b", mm.group(3)) if 0x02000000 <= int(v) & 0xFFFFFFFF < 0x02100000]
    if unknown(rt):                 # (#979) an instruction the checks cannot read
        errors.append(f".ram_text holds instructions nobody can read: {unknown(rt)[:3]}")
    elif rt_calls:                  # RAM code runs with the flash off: no calls into XIP
        errors.append(f".ram_text contains calls: {rt_calls[:3]}")
    elif rt_xip:
        errors.append(f".ram_text reaches the flash: {rt_xip[:3]}")
    else:
        notes.append(f".ram_text: {len([ln for ln in rt.splitlines() if LINE.match(ln)])} insns, no calls, no flash address")
    # .c1_text (#271): the second core waits in it while core 0 may have the flash off. Its one way out to the flash is
    # the job it was handed (a call through a register); no call to a fixed address, no address in the XIP window
    c1_ins = [mm.group(3) for mm in map(LINE.match, c1.splitlines()) if mm]
    c1_fixed = [i for i in c1_ins if re.search(r"\bcall\b", i) and not re.search(r"\bcall\s+r\d+\b", i)]
    c1_xip = [i for i in c1_ins for v in re.findall(r"(?<![\w.])(-?\d+)\b", i)
              if 0x02000000 <= int(v) & 0xFFFFFFFF < 0x02100000]
    c1_jobs = sum(1 for i in c1_ins if re.search(r"\bcall\b", i))
    if not c1_ins:
        errors.append(".c1_text is empty: the second core's waiting loop is missing (hal/fm1_cpu1.h)")
    elif unknown(c1):
        errors.append(f".c1_text holds instructions nobody can read: {unknown(c1)[:3]}")
    elif c1_fixed or c1_xip:
        errors.append(f".c1_text reaches the flash: {(c1_fixed + c1_xip)[:3]}")
    else:
        notes.append(f".c1_text: {len(c1_ins)} insns, {c1_jobs} call through a register (the job), no flash address")
    return errors, notes


# ---- the main stack's deepest call chain (#1450). The main loop runs on the main stack (fm1_cstart, app.ld _ustack_lo..
# _ustack_top); the interrupts have their own. Each function's frame is what its code takes from sp: the registers it
# pushes (4 B each) and its `sp += -N`. A chain follows every call and tail jump to a named function, also one the
# compiler made conditional (`if (..) {` / `call N` / `} <name : ..>`: the name on the line that closes it). The search
# is the longest path over every chain, so its result never depends on the order it visits functions (D-1135). A call
# that comes back into a function already on the chain fails the gate unless one of the three lists below says how the
# code bounds it: STACK_GUARDED (a nested call returns at once), STACK_UNTAKEN (calls the code never makes below a call)
# and STACK_POINTERS (a call through a register, and the function that sets it). An entry that no longer matches the
# listing fails the gate too. Other calls through a register are not seen, so the rig's and the emulator's readings stay
# the evidence (docs/measurements/2026-11-30-stack.md); the gate keeps the main stack STACK_MARGIN times the chain
# (D-1124).
STACK_ROOT = "fm1_cstart"
STACK_MARGIN = 1.5
# function: why a call to it while it is already on the chain returns at once (that call counts its frame only)
STACK_GUARDED = {
    "midi_drain_mode": "midi_draining: a drain started inside a drain returns at once (midi_input.h)",
    "pages_ensure": "pages_build marks the pages built first, so the nested call (dn_rebase > dp_pattern_hash > "
                    "dp_pattern_tracks) finds them current (pages_ui.c)",
}
# (caller, callee): (the calls (a, b) never made anywhere below that call, why)
_MIDI_QUICK = ("preset_load", "pages_patch_ask", "poly_row_set", "panel_button_set", "eng_knob_param", "pages_also",
               "m1_param_now", "pages_now", "row_set_unit", "ui_msg_ms", "learn_mode", "pad_prompt", "pad_name", "pad_set",
               "gt_changed", "m1_pads_now")
_MAP_QUICK = ("eng_get_param", "eng_knob_param", "eng_type", "lag_note", "learn_bind", "m1_param_now", "m1_patch_param",
              "map_switch", "more_set", "pages_now", "row_find", "row_more", "row_set_unit")
_HARM_AGAIN = {(f, h) for f in ("processor_keys_in",) for h in ("harm_root_on_snapshot", "harm_root_off")}
STACK_UNTAKEN = {
    ("midi_yield", "midi_drain_mode"): (
        {("midi_drain_mode", f) for f in _MIDI_QUICK} | {("map_midi", f) for f in _MAP_QUICK},
        "midi_yield drains quick (midi_input.h): the events that load, set rows, press buttons or learn (a program change, "
        "CC 16..19 and 80..86 on the MIDI channel, a learned or learning control or note) stop it for the main loop, "
        "and map_poll is not run, so a screen write never loads a patch; map_midi then finds no learn and no mapping"),
    ("harm_emit_on", "processor_keys"): (
        _HARM_AGAIN, "a Harmonizer's notes reach no Harmonizer: a patch with two on one key path does not load (eng_load)"),
    ("harm_emit_off", "processor_keys"): (
        _HARM_AGAIN, "a Harmonizer's notes reach no Harmonizer: a patch with two on one key path does not load (eng_load)"),
    ("pal_draw", "pal_hold"): (
        {("pal_hold", "pal_draw")}, "pal_draw sets pal_hold_px to 0 first, so its pal_hold never draws again (pal_ui.c)"),
    ("ds_fxd_key", "ds_fxd_key"): (
        {("ds_fxd_key", "ds_fxd_key")}, "only form 2 calls itself, with form 0, which does not (pages_ui.c)"),
    ("fm1_ble_rf_exec", "fm1_ble_rf_exec"): (
        {("fm1_ble_rf_exec", "fm1_ble_rf_exec")}, "only depth 0 calls itself, with depth 1 (hal/fm1_ble_rf.h)"),
}
# (caller, target): (the function that points the register at target while it runs, why)
STACK_POINTERS = {
    ("lcd_sync", "panel_draw_yield"): (
        "panel_draw", "lcd_yield: panel_draw sets it for its redraw; panel_draw_yield clears it while it runs (panel.c)"),
}
FUNC = re.compile(r"^([A-Za-z_][\w$]*):\s*$")       # a function's label; local labels (.GJTI.., fn.X) stay in theirs
PUSH = re.compile(r"^\[--sp\] = \{?([^}]*)\}?$")
CALLED = re.compile(r"^(call|goto) -?\d+ <([A-Za-z_][\w$]*) :")     # (no +offset: the start of a function)
CALL_BARE = re.compile(r"^(call|goto) -?\d+$")                       # a conditional one: its target on the next line
CALL_CLOSE = re.compile(r"^\s+\}(?: else \{)? <([A-Za-z_][\w$]*) : ")   # ... which closes the condition


def stack_frames(dis):
    """{function: (frame bytes, the functions it calls or jumps to by name)} from an objdump listing. A function's call
    to itself is kept (a recursion); its jump back to its own start is a loop and is not"""
    funcs, fn, bare = {}, None, None
    for ln in dis.splitlines():
        mm = FUNC.match(ln)
        if mm:
            fn = mm.group(1)
            funcs.setdefault(fn, [0, set()])
            bare = None
            continue
        mm = LINE.match(ln)
        if not mm or fn is None:
            if bare and fn is not None and (cm := CALL_CLOSE.match(ln)) and (bare == "call" or cm.group(1) != fn):
                funcs[fn][1].add(cm.group(1))
            bare = None
            continue
        ins = mm.group(3).strip()
        bare = (cm := CALL_BARE.match(ins)) and cm.group(1)
        if pm := PUSH.match(ins):
            for reg in filter(None, (r.strip() for r in pm.group(1).split(","))):
                rm = re.fullmatch(r"r(\d+)-r(\d+)", reg)
                funcs[fn][0] += 4 * (abs(int(rm.group(1)) - int(rm.group(2))) + 1 if rm else 1)
        elif sm := re.fullmatch(r"sp \+= -(\d+)", ins):
            funcs[fn][0] += int(sm.group(1))
        elif (cm := CALLED.match(ins)) and (cm.group(1) == "call" or cm.group(2) != fn):
            funcs[fn][1].add(cm.group(2))
    return {f: (size, sorted(callees)) for f, (size, callees) in funcs.items()}


def stack_rules_unmatched(funcs, guarded, untaken, pointers):
    """the entries of the three lists that no longer match the listing (a function or a call it no longer has)"""
    def calls(a, b):
        return a in funcs and b in funcs[a][1]
    bad = [f"STACK_GUARDED {f}" for f in guarded if f not in funcs]
    for (a, b), (edges, _) in untaken.items():
        bad += [f"STACK_UNTAKEN {e[0]} > {e[1]}" for e in [(a, b), *sorted(edges)] if not calls(*e)]
    for (a, b), (setter, _) in pointers.items():
        bad += [f"STACK_POINTERS {f}" for f in (a, b, setter) if f not in funcs]
    return bad


def deepest_chain(funcs, root=STACK_ROOT, guarded=STACK_GUARDED, untaken=STACK_UNTAKEN, pointers=STACK_POINTERS):
    """(bytes, [function, ...], [recursion, ...]): the call chain from root that takes the most stack, the longest path
    over every chain (so the same whatever order the calls are listed in), and each recursion none of the lists bounds.
    A chain's state is the function, the calls untaken below it, the guarded functions on it and the register calls
    set: a state met again on its own chain is a recursion, cut there and reported. Of two chains as deep, the one
    first in name order is shown."""
    best, path, loops = {}, [], set()

    def walk(f, cut, busy, armed):
        key = (f, cut, busy, armed)
        if key in best:
            return best[key]
        size, callees = funcs.get(f, (0, []))
        if f in busy:                                   # (a guarded function entered again: its frame only)
            return size, [f]
        if key in path:
            loops.add(" > ".join(k[0] for k in path[path.index(key):]) + f" > {f}")
            return 0, []
        path.append(key)
        busy = busy | {f} if f in guarded else busy
        armed = (armed | {e for e, (setter, _) in pointers.items() if setter == f}) - {e for e in armed if e[1] == f}
        top = (0, [])
        for c in [*callees, *(t for (a, t) in armed if a == f)]:
            if (f, c) not in cut:
                r = walk(c, cut | untaken[(f, c)][0] if (f, c) in untaken else cut, busy, armed)
                if r[0] > top[0] or (r[0] == top[0] and (not top[1] or r[1] < top[1])):
                    top = r
        path.pop()
        best[key] = (size + top[0], [f, *top[1]])
        return best[key]

    depth, chain = walk(root, frozenset(), frozenset(), frozenset())
    return depth, chain, sorted(loops)


def stack_check(dis, ustack, guarded=STACK_GUARDED, untaken=STACK_UNTAKEN, pointers=STACK_POINTERS):
    """(errors, notes): the deepest chain against the main stack's size"""
    funcs = stack_frames(dis)
    if STACK_ROOT not in funcs:
        return [f"main stack: {STACK_ROOT} is not in the listing"], []
    errors = [f"main stack: {e} no longer matches the listing; update the list (tools/build.py)"
              for e in stack_rules_unmatched(funcs, guarded, untaken, pointers)]
    depth, chain, loops = deepest_chain(funcs, STACK_ROOT, guarded, untaken, pointers)
    errors += [f"main stack: a recursion no list bounds: {r}; say how the code bounds it in STACK_GUARDED, "
               f"STACK_UNTAKEN or STACK_POINTERS (tools/build.py, D-1135)" for r in loops]
    text = " > ".join(f"{f} {funcs.get(f, (0,))[0]}" for f in chain)
    note = f"main stack: deepest call chain {depth} B of {ustack} B ({ustack / depth:.2f}x): {text}"
    if depth * STACK_MARGIN > ustack:
        errors.append(f"{note}; the main stack must stay {STACK_MARGIN}x the deepest chain (#1450)")
    return (errors, []) if errors else ([], [note])



def check(img, syms, dis, rts):
    errors, notes = ram_code_check(*rts)
    m = re.search(r"^([0-9a-f]+) .*\s_start$", syms, re.M)
    if not m or int(m.group(1), 16) != APP_XIP:
        errors.append(f"_start is not at {APP_XIP:#x}")
    if img[:4] != bytes.fromhex("04818000"):
        errors.append(f"image starts with {img[:4].hex()}, not the entry stub")
    if unknown(dis):
        errors.append(f"{len(unknown(dis))} instructions nobody can read (not the FPU's, unknown to objdump): "
                      f"{unknown(dis)[:3]}")
    fn = "?"
    for ln in dis.splitlines():     # nothing may call an address in the chip ROM
        mm = LINE.match(ln)
        if not mm and ln.rstrip().endswith(":") and not re.search(r"[<\s]\.", " " + ln):
            fn = ln.strip()[:60]
        if not mm:
            continue
        # (immediate loads are not checked: objdump annotates every constant, and Q16 values such as -64 << 16 fall in
        # the ROM window, so a load check only ever reported harmless arithmetic)
        for v in re.findall(r"call -?\d+ <[^:>]*: ([0-9a-f]+) >", mm.group(3)):
            val = int(v, 16) & 0xFFFFFFFF
            if 0xFFC00000 <= val < 0xFFD00000:
                errors.append(f"call to ROM address {val:#010x} in {fn}: {mm.group(3).strip()[:100]}")
    if len(img) > APP_SLOT:
        errors.append(f"image {len(img)} B exceeds the app slot")

    def sym(name):
        mm = re.search(r"^([0-9a-f]+) .*\s" + name + r"$", syms, re.M)
        return int(mm.group(1), 16) if mm else 0
    region = ld_regions()
    ram_org, ram_len = region["RAM"]
    pool_len = region["POOL"][1]
    bss = max(sym("_bss_end"), sym("_data_end")) - ram_org   # (app.ld: .bss, then .data)
    pool = sym("_pool_end") - sym("_pool_start")
    notes.append(f"image {len(img)} B; RAM .data+.bss {bss} B of {ram_len}; pool {pool} B of {pool_len}")
    lowram, lr_free = sym("_lr_end") - sym("_lr_start"), sym("_lr_limit") - sym("_lr_end")
    ustack, sstack = sym("_ustack_top") - sym("_ustack_lo"), sym("_sstack_top") - sym("_sstack_lo")
    c1u, c1s = sym("_c1_ustack_top") - sym("_c1_ustack"), sym("_c1_sstack_top") - sym("_c1_ustack_top")
    notes.append(f".lowram {lowram} B ({lr_free} B free after it, .ram_text and .c1_text); stacks: main {ustack} B, "
                 f"supervisor {sstack} B, core 1 {c1u} + {c1s} B")
    stack_err, stack_notes = stack_check(dis, ustack)
    errors += stack_err
    notes += stack_notes
    ft, ni_org, ni_len = sym("_ft_end") - sym("_ft_start"), *region["NOINIT"]
    notes.append(f".fast_text {ft} B at {sym('_ft_start'):#x} (NOINIT {ni_org + ni_len - sym('_ft_end')} B free after it)")
    if ft and not ni_org <= sym("_ft_start") <= sym("_ft_end") <= ni_org + ni_len:
        errors.append(".fast_text is not inside NOINIT")
    if ft:                                        # (calls to and from it reach 4 MiB: size_fns.py near_fast)
        notes.append(f".text.near (the code that calls to or from .fast_text) ends {sym('_ft_start') + 0x400000 - sym('_near_end')}"
                     f" B before a call's reach; {sym('_etext') - sym('_near_end')} B of code and constants after it")
    placed = {mm.group(2): mm.group(1) for mm in re.finditer(r"^[0-9a-f]+ .*\sF\s+(\S+)\s+[0-9a-f]+\s+(\S+)$", syms, re.M)}
    off = [f"{f} ({placed.get(f, 'not in the build')})" for f in FAST_TEXT if placed.get(f) != ".fast_text"]
    # (FAST_TEXT comes from the -O2 build's profile: at -Os, FELUCCA_SPEED=0, a function the compiler did not keep as one of
    # its own, such as sch_lane, is in its callers, so only one compiled elsewhere fails there)
    gone = [f for f in FAST_TEXT if f not in placed] if os.environ.get("FELUCCA_SPEED", SPEED) == "0" else []
    if gone:
        notes.append(f"FAST_TEXT functions not compiled as their own at -Os (in their callers): {', '.join(gone)}")
        off = [o for o in off if o.split(" ", 1)[0] not in gone]
    if off:                                       # renamed, so out of line: else it was inlined, or is gone
        errors.append(f"FAST_TEXT functions not in .fast_text: {', '.join(off)}")
    if not sym("_pool_end") <= sym("_c1_ustack") < sym("_c1_sstack_top") <= sym("_guard0"):
        errors.append("app.ld: core 1's stacks are not between the pool and the main stack's guard band")
    if region["POOL"][0] + pool_len != sym("_c1_ustack"):   # (the pool's spare is SRAM only while nothing else is there)
        errors.append("app.ld: POOL does not end where core 1's stacks start")
    if region["RAM"][0] + ram_len != region["POOL"][0]:
        errors.append("app.ld: POOL does not start where RAM ends")
    if ram_len - bss < 4096:                      # keep >= 4 KiB of .bss spare (state the audio side touches)
        errors.append(f"RAM headroom {ram_len - bss} B < 4096 B")
    if pool_len - pool < 8192:                    # keep >= 8 KiB of the pool spare
        errors.append(f"pool headroom {pool_len - pool} B < 8192 B")
    return errors, notes


# Every hardware register access lives in hal/. In src/ and loader/ (comments stripped):
#  - no volatile pointer cast, except of a C object's address (`*(volatile T *)&x`: a read-once
#    of a RAM flag shared with an ISR, e.g. usb.c ota_wire_send);
#  - no literal in a register or reserved window (core SFRs 0x10000-0x13FFF, SFC 0x40000-0x43FFF,
#    GPIO/IOMAP 0x50000-0x51FFF, CPU 0x1EE0000-0x1EEFFFF, RAM top 0x01C7F000- (boot info,
#    mailbox, vectors), XIP 0x02000000-0x020FFFFF);
#  - no inline asm, except the empty compiler barrier RING_PUBLISH() (emits no instruction);
#  - no HAL register macro (a hal/ #define that is, or expands to, a volatile access).
# Linker symbols (_bss_start[], _rt_load[], ...) are plain C objects and pass.
MMIO_LIT = re.compile(r"\b0x0*(1[0-3][0-9a-f]{3}|4[0-3][0-9a-f]{3}|5[01][0-9a-f]{3}|1ee[0-9a-f]{4}|"
                      r"1c7f[0-9a-f]{3}|20[0-9a-f]{5})u?l?\b", re.I)
MMIO_CAST = re.compile(r"\(\s*(?:const\s+)?volatile\b[^()]*\*\s*\)(?!\s*&)")
MMIO_ASM = re.compile(r"\b(?:__asm__|asm)\b(?!\s+volatile\s*\(\s*\"\"\s*:::\s*\"memory\"\s*\))")


def mmio_check():
    def strip(s):
        s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
        return re.sub(r"//[^\n]*", "", s)
    defs = {}
    for h in sorted((FW / "hal").glob("*.h")):
        for m in re.finditer(r"^#define\s+(\w+)(?:\([^)]*\))?\s+(.*)$", strip(h.read_text()), re.M):
            defs[m.group(1)] = m.group(2)
    regs = {n for n, b in defs.items() if re.search(r"\bvolatile\b", b)}
    while True:                                   # macros built on register macros (FM1_WR_LIMIT_H -> FM1_X2)
        more = {n for n, b in defs.items() if n not in regs and set(re.findall(r"\w+", b)) & regs}
        if not more:
            break
        regs |= more
    errors = []
    for f in sorted([*(FW / "src").glob("*.[ch]"), *(FW / "loader").glob("*.c")]):
        text = f.read_text()
        # generated tables (presets.h, defs.h, ...) hold data words, not addresses: no literal check there
        generated = re.search(r"generated|do not edit", "\n".join(text.splitlines()[:3]), re.I)
        for no, ln in enumerate(strip(text).splitlines(), 1):
            where = f"{f.relative_to(FW)}:{no}"
            for rx, what in ((MMIO_LIT, "register/window address"), (MMIO_CAST, "volatile pointer cast"),
                             (MMIO_ASM, "inline asm")):
                m = None if generated and rx is MMIO_LIT else rx.search(ln)
                if m:
                    errors.append(f"{where}: {what} outside hal/ ({m.group(0).strip()}); add a hal/ helper")
            used = set(re.findall(r"\b[A-Z_][A-Z0-9_]*\b", ln)) & regs
            if used:
                errors.append(f"{where}: HAL register macro {sorted(used)[0]} outside hal/; use a hal/ helper")
    return errors


def main():
    global PRODUCT, VERSION, FW_VERSION, OUT, GEN, LDR
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", metavar="X.Y.Z", help="release build: identity FM-1_7MMmmpp, version string vX.Y.Z")
    ap.add_argument("--sdk", type=Path, help="JieLi AC79 SDK checkout (default: $AC79_SDK)")
    ap.add_argument("--out-dir", type=Path, help="new, empty output directory within build/ (default: build/)")
    ap.add_argument("--layout", choices=(*LAYOUTS, "both"), default=os.environ.get("FM1_LAYOUT") or "both",
                    help="one controls layout, or 'both' for all three (default: $FM1_LAYOUT, else both)")
    a = ap.parse_args()
    if a.layout not in (*LAYOUTS, "both"):
        ap.error(f"FM1_LAYOUT={a.layout}: use legacy, modern, modern146 or both")
    layouts = tuple(LAYOUTS) if a.layout == "both" else (a.layout,)
    OUT = (SRC / (a.out_dir or Path("build"))).resolve()
    if not OUT.is_relative_to((SRC / "build").resolve()):
        ap.error("--out-dir must be within the repository's build/ directory")
    if a.out_dir and (any(p.name.startswith("release-") for p in OUT.relative_to(SRC / "build").parents)
                      or OUT.name.startswith("release-")):
        ap.error("--out-dir cannot be a release artifact directory or inside one")
    if a.out_dir and OUT.exists() and any(OUT.iterdir()):
        ap.error("--out-dir must be empty; choose a new build directory")
    if a.release and (OUT / f"release-{a.release}").exists():
        ap.error("release artifacts already exist; choose a new --out-dir instead of replacing them")
    GEN, LDR = OUT / "gen", OUT / "loader"
    check_identity(PRODUCT)
    if a.release:                   # two digits each for major, minor and patch (#216); VERSION: GLO > SYSTEM > INFO, the splash
        if os.environ.get("M1_BENCH") == "1":
            ap.error("M1_BENCH=1 is a measurement build (#950), never a release")
        if a.layout != "both":
            ap.error("a release carries all three images: leave out --layout and FM1_LAYOUT")
        PRODUCT, VERSION, FW_VERSION = release_identity(a.release)
    OUT.mkdir(parents=True, exist_ok=True)
    if use_docker():
        return docker_build(a)
    fm1pkg_make.SDK = a.sdk
    for rel, sha in SDK_SHA256.items():          # fail early without the SDK
        if hashlib.sha256(fm1pkg_make.sdk_file(rel)).hexdigest() != sha:
            print(f"warning: SDK {rel} differs from AC79NN_SDK_V1.2.1; the package will not match the reference")
    # the shared font image (#602, firmware/src/font_area.c): next to the packages as
    # matryoshka[-X.Y.Z]-font.bin, its id in each sidecar, so the installers write the font that goes with the firmware
    font = FONT_BIN.read_bytes()
    font_id = struct.unpack_from("<I", font, 12)[0]
    want = int(re.search(r"#define FA_ID 0x([0-9A-F]+)u", (FW / "src" / "font_bc.h").read_text())[1], 16)
    if font_id != want:
        raise SystemExit(f"build: {FONT_BIN.relative_to(SRC)} is font {font_id:08x}, font_bc.h needs {want:08x}: run tools/gen_font.py")
    with ThreadPoolExecutor(2) as ex:
        ota = ex.submit(build_loader).result()
    hal_err = mmio_check()
    version = VERSION or re.search(r'#define FELUCCA_VERSION "([^"]+)"', (FW / "src" / "modular.c").read_text())[1]
    built = []                      # (layout, package name, package, app name, app, sidecar)
    for lay in layouts:             # each image's app, its checks (the slot, RAM, pool, stacks: per image) and package
        index, stem, factory = LAYOUTS[lay]
        print(f"{lay.upper()} image ({stem}, FM1_LAYOUT={index})")
        layout_defines = {"FM1_LAYOUT": str(index)}
        if lay == "modern146":
            layout_defines["FM1_MODERN146"] = "1"
        img, syms, dis, rt = build_app(stem, layout_defines)
        errors, notes = check(img, syms, dis, rt)
        errors += hal_err
        if not hal_err:
            notes.append("register access: hal/ only (src/, loader/ clean)")
        for n in notes:
            print("  ok   ", n)
        for e in errors:
            print("  FAIL ", e)
        if errors:
            raise SystemExit(f"build: {lay.upper()} image: checks failed")
        name = f"{stem}-{a.release}.fwsc" if a.release else f"{stem}.fwsc"
        pkg = fm1pkg_make.ufw(fm1pkg_make.flash_image(img, fm1pkg_make.KEY), ota, PRODUCT)
        (OUT / name).write_bytes(pkg)
        # the package's image is encrypted: its version, layout and factory region's image (web/public/firmware) go in a
        # sidecar for web/scripts/sync-firmware.mjs (x.fwsc -> x.json) and the installers
        side = json.dumps({"version": version, "product": PRODUCT, "layout": lay, "factory": factory, "size": len(pkg),
                           "patchBytes": 7680,
                           "sha256": hashlib.sha256(pkg).hexdigest(),
                           "app_sha256": hashlib.sha256(img).hexdigest(), "font": f"{font_id:08x}",
                           "build": {"ENG_AOT": int(os.environ.get("ENG_AOT", "0")),
                                     "ENG_RAMCODE": int(RAMCODE),
                                     "ENG_BUF_REUSE": int(os.environ.get("ENG_BUF_REUSE", "1")),
                                     "FELUCCA_SPEED": app_optimization(layout_defines["FM1_LAYOUT"]),
                                     # Missing overrides use defaults in the recorded source commit.
                                     "defines": layout_defines | {k: os.environ[k] for k in APP_SWITCHES
                                                 if os.environ.get(k) in ("0", "1")},
                                     "FELUCCA_USB_LAYOUT": os.environ.get("FELUCCA_USB_LAYOUT")
                                         if os.environ.get("FELUCCA_USB_LAYOUT") in ("0", "1", "2", "3") else None}})
        (OUT / name).with_suffix(".json").write_text(side)
        print(f"app      {OUT / f'{stem}.bin'}  {len(img)} B")
        print(f"package  {OUT / name}  {len(pkg)} B, identity {PRODUCT}")
        built.append((lay, name, pkg, f"{stem}-{a.release}-app.bin", bytes(img), side))
    font_name = f"matryoshka-{a.release}-font.bin" if a.release else "matryoshka-font.bin"
    (OUT / font_name).write_bytes(font)
    att = SRC / "assets" / "samples-cc0" / "ATTRIBUTION.txt"
    if att.exists():
        shutil.copy(att, OUT / "ATTRIBUTION.txt")
    print(f"loader   {LDR / 'ota.bin'}  {len(ota)} B")
    print(f"font     {OUT / font_name}  {len(font)} B, font {font_id:08x}")
    if a.release:                   # all packages and apps, the font and every licence they need
        rel = OUT / f"release-{a.release}"
        (rel / "LICENSES").mkdir(parents=True)
        sums = []
        for _, name, pkg, app, img, side in built:
            (rel / name).write_bytes(pkg)
            (rel / app).write_bytes(img)
            (rel / name).with_suffix(".json").write_text(side)
            sums += [(name, pkg), (app, img)]
        (rel / font_name).write_bytes(font)
        (rel / "SHA256SUMS").write_text("".join(f"{hashlib.sha256(b).hexdigest()}  {n}\n"
                                                for n, b in (*sums, (font_name, font))))
        # only the texts for what the package embeds (LICENSING.md): the JieLi SDK files, LCD font bitmaps, rate-envelope implementation and the DX7's msfa
        for f in (SRC / "LICENSES" / "Apache-2.0.txt", SRC / "web" / "public" / "fonts" / "OFL-BarlowCondensed.txt", SRC / "LICENSES" / "BSD-3-Clause-ymfm.txt", SRC / "LICENSES" / "Apache-2.0-msfa.txt"):
            shutil.copy(f, rel / "LICENSES" / f.name)
        for doc in ("LICENSE", "LICENSING.md"):
            shutil.copy(SRC / doc, rel / doc)
        if att.exists():
            shutil.copy(att, rel / "ATTRIBUTION.txt")
        print(f"release  {rel}/")
    return 0


if __name__ == "__main__":
    sys.exit(main())
