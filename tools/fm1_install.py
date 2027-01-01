#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Install a Felucca package (.fwsc) on an FM-1 over USB-MIDI.

The same update as the web installer (web/fm1ota.js): step 1, the
running firmware reads parts of the package and starts the update loader;
step 2, the loader reads the whole package and writes it. In both steps the
device asks (SysEx read requests on the logical image) and we answer. Then
the FM-1 restarts and the installed identity is checked.

  fm1_install.py [PACKAGE.fwsc] [--controls legacy|new|modern146] [--port NAME] [--yes] [--force] [--no-factory]
                                      (a Matryoshka package: then its screen font, NAME-font.bin or matryoshka-font.bin
                                      beside it or a matching font in web/public/firmware or firmware/src, into the FM-1's font area,
                                      #602: always, and refused before anything is written when the package's NAME.json
                                      names another font; then the factory content of its image, the factory region
                                      image its NAME.json names (beside it, else in web/public/firmware), into the FM-1's
                                      factory region over the editor link, #915; --no-factory leaves it out: the FM-1
                                      plays its firmware tier until it is installed.
                                      Each controls layout has its own image (D-1962, D-194): without a PACKAGE, the one
                                      this checkout bundles in web/public/firmware, picked by --controls. Use modern146
                                      for MODERN with 1.46.1 shortcuts. Otherwise the default follows the editor's box
                                      "Use legacy controls layout": legacy when the FM-1 runs any Matryoshka or sits in
                                      an update loader, new over stock firmware, Felucca, Sloop or Official Open. With a
                                      PACKAGE, --controls must be the layout its NAME.json names. Patches, the palette and
                                      the settings stay: switching layout is installing the other image)
  fm1_install.py FM-1.fwsc            (the official V15 file: back to the stock firmware)
  fm1_install.py FM1-Open-V14-Workbench.html   (M-VAVE Official Open, from its Workbench page or its .fwsc:
                                      for an FM-1 set up by Official Open, #183; not shipped with Matryoshka:
                                      it includes M-VAVE's own sound engine, which is not open source, so
                                      download it from https://github.com/m-vave/fm1_open/releases)
  fm1_install.py --info [--port NAME] [--save-head FILE]
                                      (--info also names the FM-1's boot code: V15's, Official Open's or another;
                                      --save-head writes it, flash 0x0000-0x3FFF, to FILE; Matryoshka 1.7 and later)
  fm1_install.py PACKAGE.fwsc --location HEX   (macOS: only the FM-1 at that USB location, #698: the tool does not see
                                      any other port; tools/fm1_usb.py list names the locations)
  fm1_install.py PACKAGE.fwsc --rig   (the test rig, D-122 / D-123: its USB location and mark from
                                      ~/.config/matryoshka/rig.json; installs only when the FM-1 at that location runs
                                      and carries the mark. A rig left in update mode is finished by hand with --location)
  fm1_install.py PACKAGE.fwsc --dry-run [--rig | --location HEX]   (every check, then what would be installed where;
                                      only the identity handshake, with --rig the mark's read, and before a 1.26
                                      package the bank's read go to the FM-1)

If the FM-1 is still in update mode (an earlier install was cut off), the
install finishes the write, when that loader may write this package. Needs mido with python-rtmidi.

Exit codes: 0 done, 1 cancelled or other error, 2 bad arguments or package,
3 FM-1 not found, 4 connection lost or the device stopped, 5 timeout (no
loader / no restart), 6 wrong model, or another identity after the install,
7 the FM-1 needs an intermediate release or waits in an update loader that must not write this package,
8 the FM-1's boot code is not the one in this M-VAVE package (nothing was sent),
9 --rig: the FM-1 at the rig's USB location is not the rig (no mark, another mark, or in update mode; nothing was sent),
10 a package of Matryoshka 1.26 or later (48 slots) and a running FM-1 whose bank holds more than 48 patches (nothing
was sent: free slots in the editor's Library > Patches first, #1202), 11 a Matryoshka package older than 1.26 and a
running FM-1 that keeps patterns 2 to 64 in its pattern store (1.26: older firmware cannot read them; nothing was sent
without --force, #1202).
A package without verified support for large patches cannot replace Matryoshka while the bank contains one.
Copy these patches to the editor and erase them from the FM-1 first. This check also applies with --force.

Before a package of Matryoshka 1.26 or later goes onto a running Matryoshka FM-1 whose older firmware has more than 48
slots, the tool reads the bank (SLOT_INFO, as the editor's Install panel does): slots 49 and up empty, it installs; used,
with 48 patches or fewer, it says that they move to free lower slots at the first start and installs; more than 48, it
refuses. An FM-1 already in update mode cannot be asked: the tool says the check did not run.

Before a Matryoshka package older than 1.26 goes onto a running FM-1 whose firmware keeps patterns 2 to 64 of its patches
in the pattern store (1.26, INFO byte 25 bit 1), the tool refuses unless --force: the older firmware cannot read those
patterns. Back up the bank first: the editor's Install panel offers a backup (each patch with every pattern inside it)
when it is given the same package.

M-VAVE's loader also writes the small piece of software at the start of the FM-1's memory
that starts it when switched on (its boot code, flash 0x0000-0x3FFF), from its package, and
V15 and Official Open carry different ones. The running firmware refuses a package whose one
differs ("update failed -5"), so it is never replaced by another. Matryoshka 1.7 and later also let the
tool read the boot code (#264), so such a package is refused before anything is sent, with which boot code
the FM-1 has. Which package an install was
writing is kept in ~/.config/matryoshka/fm1-mvave-target until the FM-1 is back, so a cut-off
install is finished only with the same package (--sure: you know which one it was).
"""
import argparse
import base64
import binascii
from functools import cached_property
import hashlib
import json
import os
import queue
import re
import sys
import time
import zlib

HS_QUERY = bytes([0xF0, 0x00, 0x32, 0x45, 0x00, 0x00, 0x00, 0x40, 0x7F, 0xF7])
UPGRADE = bytes([0xF0, 0x22, 0x24, 0x35, 0x7F, 0xF7])
HEAD_LEN, HEAD_PIECE = 0x4000, 64           # the boot code, read 64 bytes at a time (ota.c ota_reply_head, #264)
FINISH_CHECK, FINISH_WRITE = 0xE0000000, 0xF0000000
SUCCESS = b"success\0"
MAXDATA = 512
BLOCKS, BLK, KEEP = 20, 0x30, 0x2F
LOADER_MARK = b"FELUCCA-LOADER-1"
# the unmodified official FM-1 V15 (FM-1.fwsc from M-VAVE): returning to it is allowed without --force,
# as the web installer's "Return to official V15" (web/fm1pkg.js validateStockPackage)
STOCK_V15_SHA256 = "db1642b2b6fa5c2cccb11ffd13878068bb28601678d3644049f99dc40e7edb8a"
# M-VAVE Official Open (#183, as web/src/flasher/fm1pkg.js validateOpenPackage): the user's own file, never bundled
OPEN_PRODUCT_RE = re.compile(r"FM-1_8\d{6}")
MVAVE_LOADER_SHA256 = "ef1f2db89b011fa53e71df363f0122de0ea896618c53fb53e8da676322004541"
OPEN_HEAD_SHA256 = "2981ccf8d12a132c82d8b5e959c2d27d62f13bc51419225cacc87a6e82d58171"
V15_HEAD_SHA256 = "d9f43191777656de01c7bed4f9e9ba2e34e94832c5d2ed02c3fc7ab7a6d9bd67"
FL_LEN = 0x93000
EXTENDED_LEN = 0x97000
EXTENDED_MARK = LOADER_MARK + b":97000"
EXTENDED_LOADER = "ota-FM-1_701"
BRIDGE = ("This larger package needs Matryoshka 1.40 or later running on the FM-1. "
          "Install Matryoshka 1.46.0 first: download the .fwsc, its .json and the matching -font.bin from "
          "https://github.com/glvno/matryoshka/releases/tag/v1.46.0 into one folder. "
          "Run fm1_install.py with that .fwsc, let the FM-1 restart, then retry this package.")
OPEN_RELEASES = "https://github.com/m-vave/fm1_open/releases"
TARGET_FILE = os.path.join(os.path.expanduser("~"), ".config", "matryoshka", "fm1-mvave-target")
PORT_RE = re.compile(r"fm-1|felucca|matryoshka|modular|ota|composite|sinco|usb-midi", re.I)   # never probe other gear
# a Bluetooth MIDI port (1.38, D-1377): notes and clock only, no SysEx (D-1379), so never an update's port. macOS names it
# "<advertised name> Bluetooth" ("Matryoshka 9F3F Bluetooth"); as web/src/flasher/fm1ota.js isBluetoothPort
BLUETOOTH_RE = re.compile(r"(^|[\s_()-])(bluetooth|ble)($|[\s_()-])", re.I)

# seconds; the tests shorten them
DELAY = {"open": 0.3, "start": 2.0, "reply": 0.01, "loader": 3.0, "reboot": 3.0, "retry": 1.0,
         "poll": 1.0, "hs": 1.0, "idle_check": 8.0, "idle_write": 180.0,
         "wait_loader": 30.0, "wait_reboot": 40.0, "settle": 0.6, "head": 1.0, "editor": 0.8}

EXIT = {"usage": 2, "badpkg": 2, "notfound": 3, "model": 6, "lost": 4, "stopped": 4, "badreq": 4,
        "phase": 4, "noloader": 5, "noreturn": 5, "mismatch": 6, "otherloader": 7, "wrongtarget": 7, "whichtarget": 7,
        "bootcode": 8, "notrig": 9, "bank": 10, "older": 11, "nofont": 12}


class InstallError(Exception):
    def __init__(self, code, msg):
        super().__init__(msg)
        self.code = code


# ------------------------------------------------------------ wire format ---

def pack7(data):
    out, acc, nb = [], 0, 0
    for b in data:
        acc |= b << nb
        nb += 8
        while nb >= 7:
            out.append(acc & 0x7F)
            acc >>= 7
            nb -= 7
    if nb:
        out.append(acc & 0x7F)
    return bytes(out)


def unpack7(s):
    out, acc, nb = [], 0, 0
    for b in s:
        acc |= (b & 0x7F) << nb
        nb += 7
        while nb >= 8:
            out.append(acc & 0xFF)
            acc >>= 8
            nb -= 8
    return bytes(out)


def response(addr, data, fl=0):
    n = len(data)
    body = bytearray([0x00, 0x59, 0x30, (n + 8) & 0xFF, ((n + 8) >> 8) & 0xFF, 0, fl])
    body += addr.to_bytes(4, "little") + bytes([n & 0xFF, (n >> 8) & 0xFF, 0]) + bytes(data)
    body.append(~sum(body[6:]) & 0xFF)
    return b"\xF0" + pack7(body) + b"\xF7"


def parse_request(pkt):
    """-> (flags, addr, len) or None"""
    if len(pkt) < 2 or pkt[0] != 0xF0 or pkt[-1] != 0xF7:
        return None
    u = unpack7(pkt[1:-1])
    if len(u) != 15 or u[:3] != b"\x00\x59\x30" or ~sum(u[6:14]) & 0xFF != u[14]:
        return None
    return u[6], int.from_bytes(u[7:11], "little"), int.from_bytes(u[11:14], "little")


class Identity:
    def __init__(self, text, model, version):
        self.text, self.model, self.version = text, model, version

    @property
    def loader(self):
        return self.model.lower().startswith("ota-")


def printable(b):
    """bytes from the device as text for the terminal: printable ASCII only (no escape sequences)"""
    return "".join(chr(c) if 32 <= c < 127 else "?" for c in b)


def parse_identity(pkt):
    if len(pkt) < 2 or pkt[0] != 0xF0 or pkt[-1] != 0xF7:
        return None
    d = unpack7(pkt[1:-1])
    if len(d) != 34 or d[:3] != b"\x00\x59\x11":
        return None
    txt = printable(d[6:33].rstrip(b"\0"))
    m = re.fullmatch(r"([^_]+)_(\d+)", txt)
    return Identity(txt, m[1], int(m[2])) if m else None


def head_request(off):
    body = bytearray([0x00, 0x59, 0x12, 2, 0, 0, off & 0xFF, off >> 8])
    body.append(~sum(body[6:]) & 0xFF)
    return b"\xF0" + pack7(body) + b"\xF7"


def parse_head_piece(pkt):
    """-> (offset, 64 bytes) or None"""
    if len(pkt) < 2 or pkt[0] != 0xF0 or pkt[-1] != 0xF7:
        return None
    d = unpack7(pkt[1:-1])
    if len(d) < 73 or d[:6] != bytes([0x00, 0x59, 0x12, 66, 0, 0]) or ~sum(d[6:72]) & 0xFF != d[72]:
        return None
    return int.from_bytes(d[6:8], "little"), d[8:72]


def read_head(link, tries=2):
    """the FM-1's boot code (flash 0x0000-0x3FFF), or None when its firmware does not answer (before Matryoshka 1.7,
    Felucca, Sloop, stock; the update loaders)"""
    link.drain()
    out = bytearray()
    for off in range(0, HEAD_LEN, HEAD_PIECE):
        for _ in range(tries):
            if not link.send(head_request(off)):
                return None
            end, got = time.monotonic() + DELAY["head"], None
            while got is None and (left := end - time.monotonic()) > 0:
                p = link.read(left)
                if p is None:
                    break
                r = parse_head_piece(p)
                if r and r[0] == off:
                    got = r[1]
            if got is not None:
                break
        if got is None:
            return None
        out += got
    return bytes(out)


# #264: a JieLi tool may write the boot code's chip-key block again, other bytes for the same key. As ota.c ota_stage,
# a boot code is still V15's / Official Open's when it is apart from that block and its entry's two CRCs, and the block
# holds the same key: SHA-256 with those bytes zeroed, and the key (0x980F in both)
HEADS = {"v15": (V15_HEAD_SHA256, "fc767f6fcc5dbd69adbc4a5bc7b8d56d68516bb7d5b1a3a84d615140b2c481a0", 0x980F),
         "open": (OPEN_HEAD_SHA256, "70f51774cbc1ed1b8b41c272c5b8eebee49bf620e45543a86336fd090cf3b30c", 0x980F)}
HEAD_NAMES = {"v15": "V15's", "open": "Official Open's"}


def chip_key(blob):
    """the chip key a 34-byte key block decodes to (ota.c ota_key_of), None if its CRC fails"""
    if crc16(blob[:32]) != int.from_bytes(blob[32:34], "little"):
        return None
    t = sum(blob[:16]) & 0xFF
    t = 0xAA if t >= 0xE0 else 0x55 if t <= 0x10 else t
    return sum(1 << i for i in range(16) if (blob[16 + i] ^ blob[15 - i]) < t)


def head_core(head):
    """(SHA-256 with the chip-key block and its entry's CRCs zeroed, the key), or None (as ota.c ota_key_area)"""
    for off in range(32, 0x400, 32):
        e = jl_dec(head[off:off + 32])
        if crc16(e[2:32]) != int.from_bytes(e[0:2], "little"):
            return None
        if e[16:31] == b"isd_config.ini\0":
            blk = int.from_bytes(e[4:8], "little")
            if not 0x400 <= blk <= len(head) - 34:
                return None
            x = bytearray(head)
            x[off:off + 4] = bytes(4)
            x[blk:blk + 34] = bytes(34)
            return hashlib.sha256(x).hexdigest(), chip_key(head[blk:blk + 34])
        if int.from_bytes(e[14:16], "little"):
            return None
    return None


def head_is(head, which):
    """"exact" / "rekeyed" (the same apart from the chip-key block, same key) / None"""
    sha, core, key = HEADS[which]
    if hashlib.sha256(head).hexdigest() == sha:
        return "exact"
    return "rekeyed" if head_core(head) == (core, key) else None


def head_which(head):
    return next((w for w in HEADS if head_is(head, w)), None)


def head_text(head):
    """which boot code this is, for the terminal"""
    w = head_which(head)
    if w is None:
        return f"neither V15's nor Official Open's (SHA-256 {hashlib.sha256(head).hexdigest()})"
    if head_is(head, w) == "rekeyed":
        return HEAD_NAMES[w] + ", with its chip-key block written again in other bytes (the same key)"
    return HEAD_NAMES[w]


# --------------------------------------------------------------- package ---

def product_of(raw):
    """the package identity ("FM-1_906"): one marker byte after each of the first 20 blocks"""
    if len(raw) < BLOCKS * BLK:
        raise InstallError("badpkg", "not an FM-1 package (too short)")
    return "".join(chr((m - i - 1) & 0xFF) for i in range(BLOCKS) if (m := raw[i * BLK + KEEP]) != 0x7D)


def logical_image(raw):
    """the image the device reads during an update: the package without the 20 marker bytes"""
    out = bytearray()
    for i in range(BLOCKS):
        out += raw[i * BLK:i * BLK + KEEP]
    return bytes(out + raw[BLOCKS * BLK:])


def model_of(text):
    return text.split("_")[0].removeprefix("ota-")


STOCK_PRODUCT = "FM-1_015"
# Matryoshka's identity (as web/src/flasher/fm1pkg.js matryoshkaVersion): FM-1_7MMmmpp since #216 (major, minor, patch as two
# digits each, 7000000 = a dev or CI build), FM-1_7XY before (1.0 .. 1.7: major and minor, 700 = a dev or CI build)
MATRYOSHKA_RE = re.compile(r"FM-1_7(\d\d|\d{6})")


def matryoshka_version(identity):
    """-> (major, minor, patch) of a Matryoshka identity, patch None for the old FM-1_7XY; "dev" for a dev or CI build;
    None for anything that is not Matryoshka (stock, Felucca, M-VAVE Open, an update loader)"""
    m = MATRYOSHKA_RE.fullmatch(identity)
    if not m:
        return None
    d = m[1]
    v = (int(d[0]), int(d[1]), None) if len(d) == 2 else (int(d[0:2]), int(d[2:4]), int(d[4:6]))
    return "dev" if v[:2] == (0, 0) and not v[2] else v


def describe(identity):
    """what --info says after the identity: "Matryoshka 1.8.0", "Matryoshka 1.7", "Matryoshka, a dev or CI build", ""."""
    v = matryoshka_version(identity)
    if v is None:
        return ""
    if v == "dev":
        return "Matryoshka, a dev or CI build"
    return "Matryoshka " + ".".join(str(x) for x in v if x is not None)


def is_mvave(product):
    """M-VAVE's own packages: the official V15 and Official Open, written by M-VAVE's loader"""
    return product == STOCK_PRODUCT or OPEN_PRODUCT_RE.fullmatch(product) is not None


def loader_fits(loader, product, extended=False):
    """may this waiting loader finish a write of this package? (as web/src/flasher/fm1ota.js loaderFits)
    M-VAVE's loader (ota-FM-1_015) writes the flash head from the package: only M-VAVE's packages (V15, Official Open).
    Felucca-lineage loaders never write the head. The larger app and loader 701 require each other;
    the earlier loaders take the original size. Unknown loaders: nothing."""
    if extended or loader == EXTENDED_LOADER:
        return extended and loader == EXTENDED_LOADER and matryoshka_version(product) is not None
    if is_mvave(product):
        return loader == "ota-" + STOCK_PRODUCT
    return re.fullmatch(r"ota-FM-1_[789]\d\d", loader) is not None


def boot_mismatch(addrs):
    """#183 (as fm1ota.js bootMismatch): before staging M-VAVE's loader, which rewrites the flash head from the
    package, the running firmware (ota.c ota_stage) compares the package's head with its own and stops answering
    when they differ ("update failed -5" on its screen, nothing erased). No code reaches the host: it sees the entry
    list (0, 512), the loader's header, head reads below it, then silence."""
    return len(addrs) >= 4 and addrs[0] == 0 and addrs[1] == 512 and addrs[-1] < addrs[2]


STARTUP = "the small piece of software at the start of its memory that starts the FM-1 (its boot code)"
MVAVE_WORKBENCH = "https://open.m-vave.com/fm1-workbench"
ROM_BOOT = ("As a last resort: put the FM-1 in the chip's own repair mode (from Matryoshka, the SysEx F0 22 24 35 7D F7) "
            "and write V15's firmware part (0x4000-0x92FFF) with MvaveFM1Unbricker; that leaves the start-up part as "
            "it is. Details: https://github.com/glvno/matryoshka/issues/183")
ISSUES = "https://github.com/glvno/matryoshka/issues"
# #264: the ways on, by the boot code the FM-1 has; a package of M-VAVE's is written only over its own boot code
WAY_OPEN_HEAD = (f"Two safe ways on: keep Matryoshka, or put Official Open back (M-VAVE's Workbench page or .fwsc from "
                 f"{OPEN_RELEASES}) and, if you then want V15, use M-VAVE's own Workbench ({MVAVE_WORKBENCH}) while it "
                 f"runs Official Open. {ROM_BOOT}")
WAY_V15_HEAD = "Return to the official V15 (FM-1.fwsc) instead."
WAY_OTHER_HEAD = ("Neither M-VAVE package can be installed over it. Keep Matryoshka, save the boot code with "
                  f"\"fm1_install.py --info --save-head boot.bin\" and attach it to an issue at {ISSUES}.")


def boot_refusal(product, head=None):
    """the message for an M-VAVE package whose boot code is not the FM-1's: head = the FM-1's, when it could be read"""
    name = "the official V15" if product == STOCK_PRODUCT else "Official Open"
    if head is None:     # refused by the running firmware: which boot code it has is not known here
        return (f"nothing was changed: the FM-1 refused {name} (its screen says \"update failed -5\"), because "
                f"{STARTUP} is not the one in this package. Which one it has could not be read: install the current "
                "Matryoshka, then run \"fm1_install.py --info\" to see it.")
    w = head_which(head)
    way = WAY_OPEN_HEAD if w == "open" else WAY_V15_HEAD if w == "v15" else WAY_OTHER_HEAD
    return (f"nothing was sent: {STARTUP} is {head_text(head)}, and {name} carries a different one, so the FM-1 "
            f"would refuse it (\"update failed -5\"). {way}")


# ------------------------------------------------- which M-VAVE package ---

POWER_CUT = ("if the power is cut while that part is being replaced, the FM-1 will most likely not start any more "
             "until it is repaired in the chip's own repair mode")
WRONG_TARGET = ("the FM-1 waits in M-VAVE's update loader from an unfinished install of {was}; nothing was sent. "
                "Finish it with {was}. The other package would also replace " + STARTUP + ", and " + POWER_CUT)
WHICH_TARGET = ("the FM-1 waits in M-VAVE's update loader from an unfinished install, and it is not recorded whether "
                "that was the official V15 or Official Open; nothing was sent. Run the same command again with --sure "
                "if this is the package that was cut off. The loader takes the other one too, but then also replaces "
                + STARTUP + ", and " + POWER_CUT)
TARGET_NAMES = {"v15": "the official V15", "open": "Official Open"}


def remembered_target(path=None):
    try:
        with open(path or TARGET_FILE) as f:
            v = f.read().strip()
        return v if v in TARGET_NAMES else None
    except OSError:
        return None


def remember_target(target, path=None):
    """target None forgets it (the install finished)"""
    path = path or TARGET_FILE
    try:
        if target:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w") as f:
                f.write(target + "\n")
        elif os.path.exists(path):
            os.remove(path)
    except OSError:
        pass


# ---------------------------------------------- the bank of 1.26 (#1202) ---

BANK_SLOTS = 48                         # the bank of firmware 1.26 (web/src/protocol.ts BANK_SLOTS)
FEATURE_PATTERNS_STORED = 2             # INFO byte 25 bit 1: the firmware keeps patterns 2..64 in the pattern store (1.26)
EDITOR_PREFIX = bytes([0x7D, 0x4D, 0x31])
C_HELLO, R_INFO, C_SLOT_INFO, R_SLOT = 0x01, 0x41, 0x15, 0x42


def editor_frame(cmd, payload=()):
    """a frame of the editor protocol (web/src/protocol.ts frame): F0 7D 4D 31 cmd, the payload packed to 7 bits, F7"""
    return b"\xF0" + EDITOR_PREFIX + bytes([cmd]) + pack7(bytes(payload)) + b"\xF7"


def editor_ask(link, cmd, payload, want, first=None, tries=3):
    """the editor protocol over an open link: the payload of the first answer `want` (with `first` its first byte), None
    when none comes (an update loader, firmware that is not Matryoshka)"""
    link.drain()
    for _ in range(tries):
        if not link.send(editor_frame(cmd, payload)):
            return None
        end = time.monotonic() + DELAY["editor"]
        while (left := end - time.monotonic()) > 0:
            p = link.read(left)
            if p is None:
                break
            if len(p) > 6 and p[1:4] == EDITOR_PREFIX and p[4] == want:
                d = unpack7(p[5:-1])
                if first is None or (d and d[0] == first):
                    return d
    return None


def instrument_bank_error(info):
    if len(info) >= 36 and info[35] & 1 and not info[35] & 4:
        return ("This FM-1 bank uses instruments. A backup of the patch slots alone cannot restore them. "
                "Leave the bank and firmware in place until you have a tool that backs up and restores instruments.")
    return None


def check_update_path(dev, product, extended):
    """Check both a parked loader and the one that reappears after the firmware stages the update."""
    v = matryoshka_version(dev.id.text)
    if not dev.id.loader and v is not None:
        info = dev.bank_info
        error = instrument_bank_error(info) if info else None
        if not info and (v == "dev" or v[:2] >= (1, 50)):
            error = "Cannot check whether this bank uses instruments. Reconnect the FM-1 and try again."
        if error:
            dev.link.close()
            raise InstallError("bank", f"nothing was sent. {error}")
    if dev.id.loader:
        if loader_fits(dev.id.text, product, extended):
            return
        hint = "Finish the interrupted update with its original package."
        if extended:
            hint += " " + BRIDGE
    elif extended:
        if v and v != "dev" and v[:2] >= (1, 40):
            return
        # The dev identity is shared with pre-1.40 builds. Format 83 and its capacity fields came later.
        if dev.id.text == "FM-1_7000000":
            if info and len(info) >= 33 and info[8] >= 83:
                return
        hint = BRIDGE
    else:
        return
    dev.link.close()
    raise InstallError("otherloader", f"Cannot send {product} to {dev.id.text}. {hint}")


def small_bank_package(product):
    """a package whose bank has 48 slots: Matryoshka 1.26 or later, or a dev or CI build (made from the current source)"""
    v = matryoshka_version(product)
    return v == "dev" or (v is not None and v[:2] >= (1, 26))


def slot_list(used):
    """slots as a list: "52 VERONA 1, 57 BASS" (used: (slot, name) pairs, slot from 0)"""
    return ", ".join(f"{s + 1:02d} {n or '(no name)'}" for s, n in used)


def too_many_text(used):
    """the explanation for a bank of more than 48 patches, as the editor's Install panel gives it (install-bank.ts
    tooManyText)"""
    past = [u for u in used if u[0] >= BANK_SLOTS]
    free = len(used) - BANK_SLOTS
    return (f"This FM-1 holds {len(used)} patches, and firmware 1.26 has {BANK_SLOTS} slots. "
            + (f"Slots {BANK_SLOTS + 1} and up hold {slot_list(past)}. " if past else "")
            + f"Free {free} slot{'' if free == 1 else 's'} first (the editor's Library > Patches erases a slot), then install.")


def moves_text(moving):
    """what moves at the first start (install-bank.ts movesText)"""
    one = len(moving) == 1
    return (f"Firmware 1.26 has {BANK_SLOTS} slots. At its first start the FM-1 moves the patch{'' if one else 'es'} in "
            f"slot{'' if one else 's'} {slot_list(moving)} to free slots below {BANK_SLOTS + 1}.")


def package_meta(path):
    try:
        with open(os.path.splitext(path)[0] + ".json") as f:
            meta = json.load(f)
    except (OSError, ValueError):
        return {}
    return meta if isinstance(meta, dict) else {}


def check_wide_slots(dev, product, wide):
    """Protect packed patches as well as records spanning two sectors on downgrade."""
    if wide or dev.id.loader or matryoshka_version(product) is None:
        return
    source = matryoshka_version(dev.id.text)
    if source is None or (source != "dev" and source[:2] < (1, 44)):
        return

    def refuse(why):
        dev.link.close()
        raise InstallError("bank", f"nothing was sent. {why}")

    info = dev.bank_info
    if not info or len(info) < 9:
        refuse("Cannot check for large patches. Reconnect the FM-1 and try again.")
    if info[8] < 82:
        return
    if len(info) < (33 if info[8] >= 83 else 29) or not 1 <= info[15] <= 64:
        refuse("The FM-1 did not report its bank capacity.")
    large = []
    for slot in range(info[15]):
        p = editor_ask(dev.link, C_SLOT_INFO, [slot], R_SLOT, slot)
        if not p or len(p) < 24 or (p[1] == 1 and (len(p) < 25 or not p[24])):
            refuse(f"Could not check the patch in slot {slot + 1:02d}.")
        if p[1] == 1 and (p[24] >= 82 or (p[2] | p[3] << 8) > 3840):
            large.append((slot, printable(p[4:24].rstrip(b"\0"))))
    if large:
        refuse(f"This package may not read {slot_list(large)}. Copy those patches to the editor in Library > Patches, "
               "then erase them from the FM-1 before installing.")


def bank_check(dev, product, out):
    """#1202, G9: before a 1.26 or later package goes onto a running Matryoshka whose older firmware has more than 48
    slots, its bank: refused (InstallError "bank") with more than 48 patches; told which move with slots 49 and up used"""
    if not small_bank_package(product):
        return
    if dev.id.loader:
        print(f"warning: the bank could not be checked (the FM-1 waits in update mode). Firmware 1.26 has {BANK_SLOTS} "
              "slots: an FM-1 that holds more patches keeps its old bank until slots are freed", file=out)
        return
    if matryoshka_version(dev.id.text) is None:
        return                          # (stock, Felucca, Official Open: no Matryoshka bank)
    info = dev.bank_info
    if info is None:
        print("warning: the bank could not be checked (the FM-1 did not answer the editor's HELLO)", file=out)
        return
    slots = info[15] if len(info) >= 16 and info[15] else 64
    if slots <= BANK_SLOTS or (len(info) >= 26 and info[25] & FEATURE_PATTERNS_STORED):
        return
    used = []
    for slot in range(slots):
        p = editor_ask(dev.link, C_SLOT_INFO, [slot], R_SLOT, slot)
        if p is None or len(p) < 24:
            print(f"warning: the bank could not be checked (no answer for slot {slot + 1:02d})", file=out)
            return
        if p[1]:
            used.append((slot, printable(p[4:24].rstrip(b"\0"))))
    if len(used) > BANK_SLOTS:
        dev.link.close()
        raise InstallError("bank", f"nothing was sent. {too_many_text(used)}")
    moving = [u for u in used if u[0] >= BANK_SLOTS]
    if moving:
        print(moves_text(moving), file=out)


# install-bank.ts OLDER_FIRMWARE_TEXT
OLDER_FIRMWARE_TEXT = ("This FM-1 runs firmware 1.26 or later, which keeps patterns 2 to 64 of its patches in the pattern "
                       "store. Firmware older than 1.26 cannot read them.")


def older_check(dev, product, force, out):
    """#1202, P2: before a Matryoshka package older than 1.26 goes onto a running FM-1 that keeps every pattern 2..64 in its
    pattern store (1.26): refused (InstallError "older") unless `force`, with the editor's explanation"""
    if matryoshka_version(product) is None or small_bank_package(product):
        return
    unchecked = ("Firmware older than 1.26 cannot read the patterns 2 to 64 that firmware 1.26 keeps in the pattern "
                 "store")
    if dev.id.loader:
        print(f"warning: the patterns could not be checked (the FM-1 waits in update mode). {unchecked}", file=out)
        return
    if matryoshka_version(dev.id.text) is None:
        return                          # (stock, Felucca, Official Open: no pattern store)
    info = dev.bank_info
    if info is None:
        print(f"warning: the patterns could not be checked (the FM-1 did not answer the editor's HELLO). {unchecked}",
              file=out)
        return
    if not (len(info) >= 26 and info[25] & FEATURE_PATTERNS_STORED):
        return
    if force:
        print(f"warning: {OLDER_FIRMWARE_TEXT} --force: installing anyway", file=out)
        return
    dev.link.close()
    raise InstallError("older", f"nothing was sent. {OLDER_FIRMWARE_TEXT} Back up the bank first (the editor's Install "
                                "firmware > Install another package offers a backup for this package), then run again "
                                "with --force.")


# ------------------------------------------------------------------ MIDI ---

class MidoLink:
    """one MIDI in/out pair with a SysEx queue"""

    def __init__(self, backend, in_name, out_name):
        import mido
        self.backend, self.name, self.mido = backend, in_name, mido
        self.q = queue.Queue()
        self.inp = mido.open_input(in_name, callback=self._rx)
        try:
            self.out = mido.open_output(out_name)
        except Exception:
            self.inp.close()
            raise
        time.sleep(DELAY["open"])   # CoreMIDI may drop a message sent just after opening

    def _rx(self, msg):
        if msg.type == "sysex":
            self.q.put(bytes([0xF0, *msg.data, 0xF7]))

    @property
    def lost(self):
        return self.name not in self.backend.input_names()

    def send(self, pkt):
        try:
            self.out.send(self.mido.Message("sysex", data=pkt[1:-1]))
            return True
        except Exception:
            return False

    def read(self, timeout):
        try:
            return self.q.get(timeout=max(timeout, 0))
        except queue.Empty:
            return None

    def drain(self):
        while not self.q.empty():
            self.q.get_nowait()

    def close(self):
        for p in (self.inp, self.out):
            try:
                p.close()
            except Exception:
                pass


class MidoBackend:
    def __init__(self):
        import mido
        self.mido = mido

    def input_names(self):
        return list(dict.fromkeys(self.mido.get_input_names()))

    def output_names(self):
        return list(dict.fromkeys(self.mido.get_output_names()))

    def open(self, in_name, out_name):
        return MidoLink(self, in_name, out_name)


def pair_output(name, outs):
    if name in outs:
        return name
    base = re.sub(r"\s+\d+$", "", name)     # Windows numbers each port
    same = [o for o in outs if re.sub(r"\s+\d+$", "", o) == base]
    if len(same) == 1:
        return same[0]
    return outs[0] if len(outs) == 1 else None


# --------------------------------------------------------------- updater ---

class Device:
    def __init__(self, link, ident, name):
        self.link, self.id, self.name = link, ident, name

    @cached_property
    def bank_info(self):
        """One HELLO per connection, shared by the install checks before staging."""
        return editor_ask(self.link, C_HELLO, (), R_INFO)


def handshake(link, tries=3):
    link.drain()
    for _ in range(tries):
        if not link.send(HS_QUERY):
            return None
        end = time.monotonic() + DELAY["hs"]
        while (left := end - time.monotonic()) > 0:
            p = link.read(left)
            if p is None:
                break
            ident = parse_identity(p)
            if ident:
                return ident
    return None


class Updater:
    def __init__(self, backend, port=None):
        self.backend = backend
        self.port = port

    def candidates(self, only_port):
        names = [n for n in self.backend.input_names() if not BLUETOOTH_RE.search(n)]   # (no SysEx over Bluetooth)
        if self.port:
            mine = [n for n in names if self.port.lower() in n.lower()]
            if only_port:
                return mine
            return mine + [n for n in names if n not in mine and PORT_RE.search(n)]
        return [n for n in names if PORT_RE.search(n)]

    def find(self, want=None, only_port=True):
        """the first matching port that answers the handshake (and want(identity))"""
        outs = self.backend.output_names()
        for name in self.candidates(only_port):
            out = pair_output(name, outs)
            if not out:
                continue
            try:
                link = self.backend.open(name, out)
            except Exception:
                continue
            ident = handshake(link, 2)
            if ident and (want is None or want(ident)):
                return Device(link, ident, name)
            link.close()
        return None

    def wait_for(self, want, secs):
        end = time.monotonic() + secs
        while time.monotonic() < end:
            dev = self.find(want, only_port=False)
            if dev:
                return dev
            time.sleep(DELAY["retry"])
        return None

    def serve(self, link, image, finish, idle, progress):
        """answer read requests until the device asks for `finish`; -> (served, finished, lost)"""
        served, last = 0, time.monotonic()
        self.addrs = []
        while True:
            pkt = link.read(DELAY["poll"])
            if pkt is None:
                if link.lost:
                    return served, False, True
                if time.monotonic() - last > idle:
                    return served, False, False
                continue
            r = parse_request(pkt)
            if not r:
                continue
            fl, addr, n = r
            last = time.monotonic()
            if n == 0 or n > MAXDATA:
                raise InstallError("badreq", f"the device asked for {addr:#x}+{n}: bad length")
            if addr in (FINISH_CHECK, FINISH_WRITE):
                # as M-VAVE's WebUpdate.js: only this phase's finish address, 8 bytes, then answer repeats for a while
                if addr != finish or n != len(SUCCESS):
                    raise InstallError("phase", f"the device asked for the finish address {addr:#x}+{n} "
                                       f"in the {'check' if finish == FINISH_CHECK else 'write'} step")
                link.send(response(addr, SUCCESS, fl))
                self.settle(link, finish)
                return served, True, False
            if addr + n > len(image):
                raise InstallError("badreq", f"the device asked for {addr:#x}+{n}, outside the package")
            time.sleep(DELAY["reply"])
            if not link.send(response(addr, image[addr:addr + n], fl)):
                return served, False, True
            served += 1
            self.addrs.append(addr)
            progress(served, addr + n)

    def settle(self, link, finish):
        """the answer may still be queued and the device may ask again: answer the same finish request only"""
        end = time.monotonic() + DELAY["settle"]
        while time.monotonic() < end and not link.lost:
            pkt = link.read(min(0.1, end - time.monotonic()))
            r = pkt and parse_request(pkt)
            if r and r[1] == finish and r[2] == len(SUCCESS):
                link.send(response(finish, SUCCESS, r[0]))

    def check(self, dev, image, step):
        """step 1: the running firmware checks the package and starts the loader"""
        step("start", dev.id.text)
        dev.link.send(UPGRADE)
        time.sleep(DELAY["start"])
        served, finished, lost = self.serve(dev.link, image, FINISH_CHECK, DELAY["idle_check"],
                                            lambda k, end: step("check", k))
        dev.link.close()
        if not finished and not lost and is_mvave(self.product) and boot_mismatch(self.addrs):
            raise InstallError("stopped", boot_refusal(self.product))
        if not finished:
            raise InstallError("lost" if lost else "stopped",
                               f"the FM-1 {'was disconnected' if lost else 'stopped answering'} after "
                               f"{served} requests; nothing was written")
        step("loader")
        time.sleep(DELAY["loader"])
        ota = self.wait_for(lambda i: i.loader, DELAY["wait_loader"])
        if not ota:
            raise InstallError("noloader", "the update loader did not appear. Replug the USB cable and "
                                           "run the install again: the FM-1 stays in update mode until it is done")
        return ota

    def write(self, ota, image, step):
        """step 2: the loader reads and writes the whole package, then restarts"""
        step("write", 0)
        ota.link.send(UPGRADE)
        time.sleep(DELAY["start"])
        served, finished, lost = self.serve(ota.link, image, FINISH_WRITE, DELAY["idle_write"],
                                            lambda k, end: step("write", min(99, end * 100 // len(image))))
        ota.link.close()
        if not finished:
            raise InstallError("lost" if lost else "stopped",
                               f"the loader {'was disconnected' if lost else 'stopped answering'} after "
                               f"{served} requests. Replug the USB cable and run the install again to finish")
        step("write", 100)

    def verify(self, product, step):
        step("reboot")
        time.sleep(DELAY["reboot"])
        back = self.wait_for(lambda i: not i.loader, DELAY["wait_reboot"])
        if not back:
            raise InstallError("noreturn", "the FM-1 did not come back: power-cycle it")
        back.link.close()
        if back.id.text != product:
            raise InstallError("mismatch", f"written, but the FM-1 reports {back.id.text} (expected {product})")
        step("done", back.id.text)
        return back.id.text

    def install(self, dev, image, product, step=lambda *a: None, target=None, sure=False, state=None, extended=False):
        """running firmware -> loader -> new firmware; dev from find(). A device already in
        update mode only needs the write. target: "v15" / "open" for M-VAVE's packages (kept in `state` until
        the FM-1 is back, so a cut-off install is finished only with the same one)."""
        self.product = product
        if model_of(dev.id.text) != model_of(product):
            dev.link.close()
            raise InstallError("model", f"the device is {dev.id.text}, the package is for {product}")
        check_update_path(dev, product, extended)
        if target and dev.id.loader and dev.id.text == "ota-" + STOCK_PRODUCT:
            was = remembered_target(state)
            if was and was != target:
                dev.link.close()
                raise InstallError("wrongtarget", WRONG_TARGET.format(was=TARGET_NAMES[was]))
            if not was and not sure:
                dev.link.close()
                raise InstallError("whichtarget", WHICH_TARGET)
        if target and not dev.id.loader:      # #264: the FM-1's boot code against the package's, before anything is sent
            head = read_head(dev.link)
            if head is not None and not head_is(head, target):
                dev.link.close()
                raise InstallError("bootcode", boot_refusal(product, head))
        if target:
            remember_target(target, state)
        ota = dev if dev.id.loader else self.check(dev, image, step)
        if ota is not dev:
            check_update_path(ota, product, extended)
        self.write(ota, image, step)
        back = self.verify(product, step)
        if target:
            remember_target(None, state)
        return back


# ------------------------------------------------------------------- CLI ---

def crc16(d, c=0):
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def jl_dec(b):
    b, k = bytearray(b), 0xFFFF
    for i in range(len(b)):
        b[i] ^= k & 0xFF
        k = ((k << 1) ^ (0x1021 if k & 0x8000 else 0)) & 0xFFFF
    return b


def extended_image(image, product):
    """Read the same UFW entries as ota.c. A marker somewhere in the app is not a loader."""
    h = jl_dec(image[:0x40])
    n = int.from_bytes(h[8:10], "little")
    if (not 0 < n <= 11 or crc16(h[2:]) != int.from_bytes(h[:2], "little")
            or crc16(image[0x40:0x40 + n * 0x50]) != int.from_bytes(h[2:4], "little")):
        raise InstallError("badpkg", "the package header does not check out")
    parts = {}
    for i in range(n):
        e = jl_dec(image[0x40 + i * 0x50:0x90 + i * 0x50])
        typ = int.from_bytes(e[:2], "little")
        if typ not in (0, 100):
            continue
        off, size = int.from_bytes(e[8:12], "little"), int.from_bytes(e[12:16], "little")
        if typ in parts or off < 0x400 or not size or off + size > len(image):
            raise InstallError("badpkg", "invalid firmware or loader entry")
        parts[typ] = off, size, int.from_bytes(e[4:6], "little")
    if len(parts) != 2:
        raise InstallError("badpkg", "missing firmware or loader")
    f, size, _ = parts[0]
    o, length, _ = parts[100]
    if size not in (FL_LEN, EXTENDED_LEN) or (f < o + length and o < f + size):
        raise InstallError("badpkg", f"invalid firmware image size or placement ({size:#x} bytes)")
    for off, count, checksum in parts.values():
        if binascii.crc_hqx(memoryview(image)[off:off + count], 0) != checksum:
            raise InstallError("badpkg", "the firmware or loader checksum does not match")
    if size == EXTENDED_LEN:
        if n != 2 or f != 0x400 or o != f + size or o + length != len(image) or length < 512:
            raise InstallError("badpkg", "the larger firmware and its loader do not fit the package")
        # Old loaders scan the four extra sectors for update records during a downgrade (ldr_record.h).
        for offset in range(f + FL_LEN + 0xF00, f + size, 0x1000):
            rec = image[offset:offset + 80]
            if rec[6:8] == b"AT" and any(rec[:2]) and crc16(rec[2:]) == int.from_bytes(rec[:2], "little"):
                raise InstallError("badpkg", "the larger firmware would interfere with a later downgrade")
    marked = EXTENDED_MARK in image[o + 0x48:o + min(length, 0x88)]
    if marked != (size == EXTENDED_LEN) or (marked and matryoshka_version(product) is None):
        raise InstallError("badpkg", "the update loader does not match the firmware image size or identity")
    return marked


def open_problem(raw):
    """what is wrong with this as M-VAVE Official Open, or None (as fm1pkg.js validateOpenPackage)"""
    if len(raw) < 2048:
        return "it is not an FM-1 package"
    product = product_of(raw)
    if not OPEN_PRODUCT_RE.fullmatch(product):
        return f"its identity is {product}, not M-VAVE Official Open's (FM-1_8xxxxxx)"
    im = logical_image(raw)
    h = jl_dec(im[:0x40])
    n = int.from_bytes(h[8:10], "little")
    if crc16(h[2:0x40]) != int.from_bytes(h[0:2], "little") or not 0 < n <= 11 or \
            crc16(im[0x40:0x40 + n * 0x50]) != int.from_bytes(h[2:4], "little"):
        return "its header does not check out"
    flash = loader = None
    for i in range(n):
        e = jl_dec(im[0x40 + i * 0x50:0x90 + i * 0x50])
        typ, off, size = int.from_bytes(e[0:2], "little"), int.from_bytes(e[8:12], "little"), int.from_bytes(e[12:16], "little")
        if typ == 0:
            flash = (off, size, int.from_bytes(e[4:6], "little"))
        if typ == 100:
            loader = im[off:off + size]
    if not flash or crc16(im[flash[0]:flash[0] + flash[1]]) != flash[2]:
        return "its firmware image does not check out"
    if not loader or hashlib.sha256(loader).hexdigest() != MVAVE_LOADER_SHA256:
        return "it does not carry M-VAVE's update loader"
    if not (0x4000 < flash[1] <= FL_LEN and flash[1] % 0x1000 == 0):
        return f"its firmware image ({flash[1]} bytes) does not fit the FM-1"
    head = hashlib.sha256(im[flash[0]:flash[0] + 0x4000]).hexdigest()
    if head != OPEN_HEAD_SHA256:
        return "its boot code is V15's, not Official Open's" if head == V15_HEAD_SHA256 else "its boot code is not Official Open's"
    return None


def is_page(raw):
    """a web page (M-VAVE's Workbench page), not a package: text starting with "<". A .fwsc is encrypted, so its first
    byte is "<" (0x3C) about once in 256 builds; its first bytes are not text (CI run 41178937616)"""
    head = raw[:64].lstrip()
    return head.startswith(b"<") and all(32 <= c < 127 or c in b"\t\r\n" for c in head)


def workbench_packages(raw):
    """M-VAVE publishes Official Open inside its Workbench page as base64: the packages in it (a .fwsc: itself)"""
    if not is_page(raw):
        return [raw]
    out = []
    for m in re.finditer(rb'"data":"([A-Za-z0-9+/=]{100000,})"', raw):
        try:
            out.append(base64.b64decode(m[1]))
        except ValueError:
            pass
    return out


def load_package(path, force, meta=None):
    """-> (product, logical image, target, supports large patches, extended, screen font)."""
    try:
        with open(path, "rb") as f:
            raw = f.read()
    except OSError as e:
        raise InstallError("badpkg", f"cannot read {path}: {e.strerror}")
    why = None
    for pkg in workbench_packages(raw):
        why = open_problem(pkg)
        if why is None:
            return product_of(pkg), logical_image(pkg), "open", False, False, None
    if is_page(raw):
        raise InstallError("badpkg", f"{path}: no M-VAVE Official Open in this page ({why or 'no packages'})")
    product = product_of(raw)
    if OPEN_PRODUCT_RE.fullmatch(product):
        raise InstallError("badpkg", f"{path}: not M-VAVE's Official Open as published: {why}")
    if not re.fullmatch(r"[^_]+_\d+", product):
        raise InstallError("badpkg", f"{path}: not an FM-1 package (identity {product!r})")
    official = hashlib.sha256(raw).hexdigest() == STOCK_V15_SHA256
    if LOADER_MARK not in raw and not official and not force:
        raise InstallError("badpkg", f"{path}: no Felucca update loader in this package; only Felucca's own "
                                     "packages, the unmodified official V15 (FM-1.fwsc) and M-VAVE Official Open "
                                     "are installed (--force overrides)")
    image = logical_image(raw)
    if official:
        return product, image, "v15", False, False, None
    extended = extended_image(image, product)
    if meta is None:
        meta = package_meta(path)
    # Layouts share an identity. Trust layout metadata only for the exact package it describes.
    matched = meta.get("sha256") == hashlib.sha256(raw).hexdigest()
    exact = matched and meta.get("product") == product and meta.get("size") == len(raw)
    if "layout" in meta and not exact:
        raise InstallError("badpkg", f"{path}: the controls layout needs its matching .json file: nothing was sent")
    if extended and (not exact or meta.get("font") is None):
        raise InstallError("badpkg", f"{path}: this larger package needs its matching .json file beside it")
    font = package_font(path, meta, 6 if extended else 10) if product.startswith("FM-1_7") else None
    return product, image, None, matched and meta.get("patchBytes") == 7680, extended, font


def not_found(up):
    names = up.backend.input_names()
    where = f"no MIDI port matching {up.port!r} answered" if up.port else "FM-1 not found"
    if any(BLUETOOTH_RE.search(n) and PORT_RE.search(n) for n in names) and not up.candidates(False):
        where += ("; the FM-1 is connected only over Bluetooth, which carries notes and clock only: updates need it on "
                  "USB")
    return InstallError("notfound", f"{where} (USB data cable? another app using it?)"
                        f"\n  MIDI inputs: {', '.join(names) if names else '(none)'}")


class Progress:
    def __init__(self, out):
        self.out, self.line = out, False

    def __call__(self, k, a=None):
        if k == "check":
            self.put(f"checking the package ({a} reads)")
        elif k == "write":
            self.put(f"writing {a:3d}%")
        else:
            self.end()
            msg = {"start": f"starting the update on {a}", "loader": "switching to update mode",
                   "reboot": "restarting", "done": f"done: the FM-1 runs {a}"}[k]
            print(msg, file=self.out, flush=True)

    def put(self, s):
        print(f"\r{s}\033[K", end="", file=self.out, flush=True)
        self.line = True

    def end(self):
        if self.line:
            print(file=self.out, flush=True)
            self.line = False


RIG_FILE = os.environ.get("MATRYOSHKA_RIG_FILE") or os.path.join(os.path.expanduser("~"), ".config", "matryoshka", "rig.json")


def load_rig(path=None):
    """the registered test rig (web/scripts/rig.mjs register): {values, usbLocation} with the location an int"""
    path = path or RIG_FILE
    try:
        with open(path) as f:
            r = json.load(f)
    except (OSError, ValueError):
        raise InstallError("usage", f"no test rig registered ({path}): connect the rig alone and run npm run rig -- register")
    if not isinstance(r.get("values"), list) or len(r["values"]) != 4:
        raise InstallError("usage", f"{path} holds no rig mark: npm run rig -- register")
    if not r.get("usbLocation"):
        raise InstallError("usage", f"the rig's USB location is not recorded in {path}: connect the rig alone and run "
                                    "npm run rig -- register again (it keeps the mark and adds the location)")
    r["usbLocation"] = int(str(r["usbLocation"]), 16)
    return r


def check_rig(dev, rig, read_mark, loc_text):
    """--rig: the FM-1 found at the rig's location is the rig: it runs (an update loader cannot show the mark) and its
    mark reads back as the one the Mac keeps. Else nothing is sent"""
    if dev.id.loader:
        dev.link.close()
        raise InstallError("notrig", f"the FM-1 at the rig's USB location {loc_text} waits in update mode ({dev.id.text}), "
                                     "so its mark cannot be read: nothing was sent. If it is the rig, finish the install by "
                                     f"hand: tools/fm1_install.py PACKAGE --location {loc_text}")
    got = read_mark(dev.link)
    want = rig["values"]
    if not got or len(got) != len(want) or any(round(x) != round(y) for x, y in zip(got, want)):
        dev.link.close()
        what = "does not answer the editor's PRESET_GET" if got is None else "carries no rig mark" if not got else "carries another mark"
        raise InstallError("notrig", f"the FM-1 at the rig's USB location {loc_text} {what}: it is not the registered "
                                     "rig, nothing was sent (another FM-1 in the rig's socket? register the rig again)")


def editor_link(a):
    """the editor protocol to the FM-1 just installed (tools/m1_link.py), at the same USB location, or on the same port
    with --port. One link for the font and the factory steps, kept in `a` and closed by run() (close_editor): a second
    link opened while the first one's input still took packets hung the 1.38 rig install for good between the two steps
    (m1_link.py Link.close)"""
    if getattr(a, "editor", None) is None:
        import m1_link
        loc = None
        if a.location:
            import fm1_usb
            loc = fm1_usb.parse_location(a.location)
        a.editor = m1_link.Link(loc, port=None if loc is not None else a.port)
    return a.editor


def close_editor(a):
    if getattr(a, "editor", None) is not None:
        a.editor.close()
        a.editor = None


BUNDLE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "web", "public", "firmware")   # (the editor's)
# the controls layouts' images (D-1962, tools/build.py LAYOUTS): --controls -> the sidecar's layout, the package's stem
CONTROLS = {"legacy": ("legacy", "matryoshka-legacy"), "new": ("modern", "matryoshka"),
            "modern146": ("modern146", "matryoshka-modern146")}


def controls_default(ident):
    """D-194: the layout the editor's box "Use legacy controls layout" picks from the FM-1's identity: legacy (ticked) when
    it runs any Matryoshka or sits in an update loader, new over stock firmware, Felucca, Sloop, Official Open or
    anything else"""
    return "legacy" if ident.loader or matryoshka_version(ident.text) is not None else "new"


def package_image(path, side):
    """a Matryoshka package's image (D-1962): (its layout as --controls names it, its factory region image's path), from
    its sidecar NAME.json (tools/build.py "layout", "factory": beside it, else web/public/firmware); (None, None) for a
    package from before the two images (one image with every layout it had: today's factory region image)"""
    if "layout" not in side and "factory" not in side:
        return None, None
    lay = next((k for k, (v, _) in CONTROLS.items() if v == side.get("layout")), None)
    if not lay:
        raise InstallError("badpkg", f"{path}: unknown controls layout in its .json file: nothing was sent")
    # The web bundle's sidecars can omit the factory file. Its name follows the layout, not a renamed package.
    fact = CONTROLS[lay][1].replace("matryoshka", "matryoshka-factory") + ".bin"
    if side.get("factory", fact) != fact:
        raise InstallError("badpkg", f"{path}: the {lay} layout needs {fact}: nothing was sent")
    near = os.path.join(os.path.dirname(os.path.abspath(path)), fact)
    return lay, near if os.path.exists(near) else os.path.join(BUNDLE, fact)


def bundled(lay):
    """the bundled package of a layout (BUNDLE): its path, or None. A matryoshka.fwsc whose sidecar names no layout is a
    release from before the two images (1.44 and older), whose controls are LEGACY's alone"""
    own = os.path.join(BUNDLE, CONTROLS[lay][1] + ".fwsc")
    if os.path.exists(own) and package_meta(own).get("layout") == CONTROLS[lay][0]:
        return own
    old = os.path.join(BUNDLE, CONTROLS["new"][1] + ".fwsc")
    if lay == "legacy" and os.path.exists(old):
        side = package_meta(old)
        if "layout" not in side and re.match(r"v?1\.([0-9]|[1-3]\d|4[0-4])\.", str(side.get("version"))):
            return old
    return None


def install_factory(a, out):
    """#915: the factory content of the package's image (a.factory_bin, else web/public/firmware/matryoshka-factory.bin)
    into the FM-1's factory region over the editor link, once the new firmware runs (tools/m1_link.py factory-install; run
    that again to finish a cut install)"""
    import m1_link
    link = editor_link(a)
    if not m1_link.has_factory(link):
        print("factory content: not needed (this firmware carries its factory sounds itself: 1.17 and older)", file=out)
        return
    path = getattr(a, "factory_bin", None) or m1_link.FACTORY_BIN
    print(f"factory content: installing {os.path.basename(path)} (FACTORY SOUNDS MISSING on the FM-1 until it is done)",
          file=out)
    info = m1_link.factory_install(link, open(path, "rb").read(), log=lambda s: print(f"  {s}", file=out))
    print(m1_link.factory_info_text(info), file=out)


FONT_BIN = os.path.join(BUNDLE, "matryoshka-font.bin")
CLASSIC_FONT_BIN = os.path.join(BUNDLE, "matryoshka-font-1.46.1.bin")  # ten sectors, before the larger firmware
EXTENDED_FONT_BIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "src", "font_area.bin")
FONT_RUNS = bytes.fromhex("d000 d100 d200 fc00 fd00 fe00")
FONT_MAPS = {6: FONT_RUNS, 10: bytes.fromhex("9300 9400 9500 9600") + FONT_RUNS}


def font_image_id(img):
    """Validate MFN1 before BEGIN erases the current header. The sector map is part of the CRC, the count is not."""
    if (len(img) < 64 or img[:5] != b"MFN1\x01" or img[5] not in FONT_MAPS
            or img[5] != (len(img) + 4095) // 4096 or int.from_bytes(img[8:12], "little") != len(img)
            or not img.startswith(FONT_MAPS[img[5]], 16)):
        return None
    fid = int.from_bytes(img[12:16], "little")
    return fid if zlib.crc32(memoryview(img)[16:]) == fid else None


def package_font(path, meta, sectors):
    """#602: the screen font a Matryoshka package needs: (path, image), or None when it is not known here. The build puts
    <name>-font.bin beside <name>.fwsc and names its id in <name>.json ("font"); with that id named, an image of another
    font is not taken and the install is refused before anything is written (a firmware without its font shows only the
    small type). Without a sidecar the image beside the package or this checkout's is taken, and the installed firmware
    says after the install whether it is the one it needs"""
    stem = os.path.splitext(path)[0]
    want = meta.get("font")
    fallback = (FONT_BIN, EXTENDED_FONT_BIN) if sectors == 6 else (CLASSIC_FONT_BIN,)
    # the release sidecar names the id as hex ("528f1926"), the web bundle's matryoshka.json as a number
    if want is None:
        want_id = None
    elif isinstance(want, int) and not isinstance(want, bool) and 0 <= want <= 0xFFFFFFFF:
        want_id = want
    elif isinstance(want, str) and len(want) == 8 and all(c in "0123456789abcdefABCDEF" for c in want):
        want_id = int(want, 16)
    else:
        raise InstallError("nofont", f"{stem}.json names screen font {want!r}, which is neither an 8-digit hex string "
                                     f"nor a 32-bit number: nothing was written")
    folder, name = os.path.split(stem)
    shared = re.sub(r"^matryoshka-(legacy|modern146)(?=-|$)", "matryoshka", name)
    for p in dict.fromkeys((stem + "-font.bin", os.path.join(folder, shared + "-font.bin"),
                            os.path.join(folder, "matryoshka-font.bin"), *fallback)):
        try:
            with open(p, "rb") as f:
                img = f.read()
        except OSError:
            continue
        fid = font_image_id(img)
        if fid is not None and img[5] == sectors and (want_id is None or fid == want_id):
            return p, img
    if want is None:
        return None
    raise InstallError("nofont", f"{path} needs the matching {sectors}-sector screen font {want}. "
                                 f"Put it beside the package as {stem}-font.bin: nothing was written")


def install_font(a, out, font):
    """#602: the screen font into the FM-1's font area over the editor link, once the new firmware runs (tools/m1_link.py
    font-install; run that again to finish a cut install). Always, unlike the factory content: until it is there the FM-1
    draws every size with the small type"""
    import m1_link
    link = editor_link(a)
    i = m1_link.font_info(link)
    if i is None:
        print("screen font: built into this firmware (1.25 and older)", file=out)
        return
    if i["valid"] and not i["writing"]:
        print(f"screen font: current (font {i['id']:08x})", file=out)
        return
    if i.get("blocked"):                                  # (a bank of more than 48 patches keeps the font's sectors)
        print(f"screen font: not installed: {m1_link.FONT_BLOCKED}", file=out)
        return
    if font is None or font_image_id(font[1]) != i["id"]:
        raise InstallError("nofont", f"the firmware needs screen font {i['id']:08x}, which is not here"
                                     f"{f' ({font[0]} is font {font_image_id(font[1]):08x})' if font else ''}: the FM-1 "
                                     "shows the small type and SCREEN FONT MISSING until tools/m1_link.py font-install FILE "
                                     "puts that font on it")
    print(f"screen font: installing font {i['id']:08x} from {font[0]}", file=out)
    m1_link.font_install(link, font[1], log=lambda s: print(f"  {s}", file=out))
    print(m1_link.font_info_text(m1_link.font_info(link)), file=out)


def run(a, backend, out, ask, factory=None, font_step=None):
    real = backend is None                                # (a real FM-1: the tests pass their own backend, `factory`, `font_step`)
    rig = None
    if a.rig:
        rig = load_rig()
        a.location = f"{rig['usbLocation']:#010x}"
    if a.location and backend is None:
        import fm1_usb
        try:
            backend = fm1_usb.LocatedBackend(fm1_usb.parse_location(a.location))
        except ValueError as e:
            raise InstallError("usage", str(e))
        except (OSError, ImportError) as e:
            raise InstallError("usage", f"--location: {e}")
    if backend is None:
        backend = MidoBackend()
    up = Updater(backend, a.port)
    if a.info:
        dev = up.find()
        if not dev:
            raise not_found(up)
        mode = "update loader (update not finished)" if dev.id.loader else "running"
        what = "" if dev.id.loader else describe(dev.id.text)
        print(f"{dev.id.text}  [{mode}]  port: {dev.name}" + (f"  ({what})" if what else ""), file=out)
        head = None if dev.id.loader else read_head(dev.link)
        dev.link.close()
        if head is None:
            print("boot code: not readable (needs Matryoshka 1.7 or later running)", file=out)
            if a.save_head:
                raise InstallError("usage", "the boot code could not be read, nothing was saved")
            return 0
        print(f"boot code: {head_text(head)}", file=out)
        if a.save_head:
            try:
                with open(a.save_head, "wb") as f:
                    f.write(head)
            except OSError as e:
                raise InstallError("usage", f"cannot write {a.save_head}: {e.strerror}")
            print(f"saved to {a.save_head} ({len(head)} bytes)", file=out)
        return 0
    def take(path, picked=False):                         # (the package, its font, its image's layout and factory
        nonlocal product, image, target, font, wide, extended
        side = package_meta(path)
        if re.match(r"matryoshka-modern146[.-]", os.path.basename(path), re.I) and side.get("layout") != "modern146":
            raise InstallError("badpkg", f"{path}: put its matching modern146 .json file beside it: nothing was sent")
        product, image, target, wide, extended, font = load_package(path, a.force, side)
        print(f"package: {product}  ({path})", file=out)
        if font:
            print(f"screen font: {font[0]} (font {font_image_id(font[1]):08x})", file=out)
        lay, a.factory_bin = package_image(path, side) if product.startswith("FM-1_7") else (None, None)
        old_legacy = picked and a.controls == "legacy" and lay is None and product.startswith("FM-1_7") and (
            os.path.basename(path) == "matryoshka.fwsc")
        if a.controls and lay != a.controls and not old_legacy:
            raise InstallError("usage", f"--controls {a.controls}: {path} is " + (
                f"the {lay} layout's image" if lay else "not one layout's image (no layout in its sidecar)")
                + ": nothing was sent")
        if lay:
            if not a.no_factory and not os.path.isfile(a.factory_bin):
                raise InstallError("badpkg", f"{path}: missing {a.factory_bin}: nothing was sent")
            print(f"controls: the {lay} layout (its factory region: {os.path.basename(a.factory_bin)})", file=out)
    product = image = target = font = None
    wide = extended = False
    if a.package:
        take(a.package)
    dev = up.find()
    if not dev:
        if a.location:
            raise InstallError("notfound", f"no FM-1 answered at USB location {a.location}"
                                           f"{' (the test rig)' if rig else ''}: nothing was sent")
        raise not_found(up)
    if rig:
        import fm1_usb
        check_rig(dev, rig, fm1_usb.read_mark, a.location)
        print(f"the test rig: its mark reads back at USB location {a.location}", file=out)
    if not a.package:                                     # (D-194: the bundled image of --controls, else of the box's rule)
        lay = a.controls or controls_default(dev.id)
        how = "--controls" if a.controls else f"as the installer's box: {'an update loader' if dev.id.loader else describe(dev.id.text) or dev.id.text}"
        print(f"controls: {lay} ({how}; choose with --controls legacy|new|modern146)", file=out)
        path = bundled(lay)
        if not path:
            dev.link.close()
            raise InstallError("usage", f"this checkout bundles no {lay} layout's image in {os.path.relpath(BUNDLE)} "
                                        f"(npm run firmware in web/): nothing was sent")
        a.controls = lay
        try:
            take(path, picked=True)
        except InstallError:
            dev.link.close()
            raise
    check_update_path(dev, product, extended)
    if wide and not dev.id.loader and matryoshka_version(dev.id.text) is not None:
        print("Before upgrading, copy your patches from the FM-1 into Library > Patches. This firmware stores larger "
              "patches, but some older patches with long delays or many effects may no longer fit in memory.", file=out)
    check_wide_slots(dev, product, wide)
    bank_check(dev, product, out)
    older_check(dev, product, a.force, out)
    if a.dry_run:
        dev.link.close()
        where = f" at USB location {a.location}" if a.location else ""
        what = "finish the write of" if dev.id.loader else "install"
        print(f"dry run: would {what} {product} on {dev.id.text} ({dev.name}){where}; nothing was sent that changes the FM-1",
              file=out)
        return 0
    print(f"device:  {dev.id.text}  ({dev.name})" + ("  in update mode: the write will be finished" if dev.id.loader else ""),
          file=out)
    if not a.yes and not ask("Install? Do not unplug the FM-1 while writing. [y/N] "):
        dev.link.close()
        print("cancelled", file=out)
        return 1
    prog = Progress(out)
    try:
        up.install(dev, image, product, prog, target=target, sure=a.sure, extended=extended)
    finally:
        prog.end()
    try:
        if product.startswith("FM-1_7") and (font_step or real):   # (Matryoshka: its screen font, always, #602)
            time.sleep(DELAY["settle"] * 3)
            (font_step or install_font)(a, out, font)
        if product.startswith("FM-1_7") and not a.no_factory:   # (Matryoshka only: its factory content, #915)
            if factory or real:
                if not (font_step or real):
                    time.sleep(DELAY["settle"] * 3)
                (factory or install_factory)(a, out)
        elif product.startswith("FM-1_7"):
            print("factory content: not installed (--no-factory): the FM-1 plays its firmware tier until the editor or "
                  "tools/m1_link.py factory-install installs it", file=out)
    finally:
        close_editor(a)
    return 0


def ask_tty(prompt):
    try:
        return input(prompt).strip().lower() in ("y", "yes")
    except EOFError:
        return False


def main(argv=None, backend=None, out=sys.stdout, ask=ask_tty, factory=None, font_step=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("package", nargs="?", help="Felucca package (.fwsc)")
    ap.add_argument("--info", action="store_true", help="print the identity of the connected FM-1")
    ap.add_argument("--save-head", metavar="FILE", help="with --info: write the FM-1's boot code (0x0000-0x3FFF) to FILE")
    ap.add_argument("--port", metavar="NAME", help="MIDI port to use (part of its name)")
    ap.add_argument("--location", metavar="HEX", help="macOS: only the FM-1 at this USB location (tools/fm1_usb.py list)")
    ap.add_argument("--rig", action="store_true", help="the registered test rig only: its USB location and mark from "
                                                       "~/.config/matryoshka/rig.json (npm run rig -- register)")
    ap.add_argument("--yes", action="store_true", help="do not ask for confirmation")
    ap.add_argument("--dry-run", action="store_true", help="run every check (location, mark, package) and say what would "
                                                           "be installed where, then stop: nothing that changes the FM-1 is sent")
    ap.add_argument("--force", action="store_true", help="install a package without the Felucca loader marker, or a "
                                                         "Matryoshka package older than 1.26 over firmware 1.26, whose "
                                                         "patterns 2..64 the older firmware cannot read")
    ap.add_argument("--sure", action="store_true", help="finish a cut-off install in M-VAVE's loader with this package "
                                                        "although it is not recorded which one it was writing")
    ap.add_argument("--no-factory", action="store_true", help="Matryoshka: leave out the factory content after the firmware "
                                                              "(#915: the FM-1 plays its firmware tier until it is installed)")
    ap.add_argument("--controls", choices=tuple(CONTROLS), help="Matryoshka: the controls layout's image (D-194, D-1962); "
                                                                "without a PACKAGE the bundled one, by default legacy over "
                                                                "Matryoshka or an update loader, else new (MODERN). "
                                                                "Choose modern146 for MODERN with 1.46.1 shortcuts")
    a = ap.parse_args(argv)
    if a.info and (a.package or a.controls):
        ap.error("--info goes alone: no PACKAGE or --controls")
    if a.save_head and not a.info:
        ap.error("--save-head goes with --info")
    if a.rig and a.location:
        ap.error("--rig takes the rig's own location: give one of --rig and --location")
    try:
        try:
            return run(a, backend, out, ask, factory, font_step)
        except ImportError:
            raise InstallError("usage", "needs mido and python-rtmidi (pip install mido python-rtmidi)")
    except InstallError as e:
        print(f"error: {e}", file=sys.stderr)
        return EXIT.get(e.code, 1)
    except KeyboardInterrupt:
        print("\ninterrupted: if the FM-1 is in update mode, run the install again to finish", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
