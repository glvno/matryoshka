#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Tests of tools/fm1_install.py's package checks, its memory of which M-VAVE package an install was writing (#183),
its boot code read (#264) and its pin to one USB location, the test rig's (#698, tools/fm1_usb.py).
No device and no MIDI library needed. M-VAVE's Official Open is not in the repository (licence): FM1_OPEN_FILE names a
local copy (its .fwsc or the Workbench page) for the one test that needs it.
  python3 tools/fm1_install_test.py"""
import binascii
from contextlib import redirect_stderr
import io
import hashlib
import json
import re
import os
import shutil
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fm1_install as fi  # noqa: E402
import fm1_usb  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
V15 = os.path.join(ROOT, "web/public/firmware/FM-1_015.fwsc")
OURS = os.path.join(ROOT, "web/public/firmware/matryoshka.fwsc")


class Link:
    def __init__(self, head=None):
        self.closed, self.head, self.q = False, head, []

    def close(self):
        self.closed = True

    def drain(self):
        self.q = []

    def send(self, pkt):
        """as ota.c ota_reply_head: firmware with a head answers 64 bytes of it; other firmware stays silent"""
        d = fi.unpack7(pkt[1:-1])
        if self.head is not None and d[:3] == b"\x00\x59\x12" and len(d) == 9:
            off = int.from_bytes(d[6:8], "little")
            body = bytearray([0x00, 0x59, 0x12, 66, 0, 0]) + off.to_bytes(2, "little") + self.head[off:off + 64]
            body.append(~sum(body[6:]) & 0xFF)
            self.q.append(b"\xF0" + fi.pack7(body) + b"\xF7")
        return True

    def read(self, timeout):
        return self.q.pop(0) if self.q else None


def head_of(path):
    """the boot code inside a package"""
    im = fi.logical_image(open(path, "rb").read())
    h = fi.jl_dec(im[:0x40])
    for i in range(int.from_bytes(h[8:10], "little")):
        e = fi.jl_dec(im[0x40 + i * 0x50:0x90 + i * 0x50])
        if int.from_bytes(e[0:2], "little") == 0:
            off = int.from_bytes(e[8:12], "little")
            return im[off:off + 0x4000]
    raise AssertionError("no flash.bin")


def rekey(head, key, bad_crc=False):
    """the boot code with its chip-key block written again in other bytes for `key` (as a JieLi tool did, #264)"""
    h = bytearray(head)
    for off in range(32, 0x400, 32):
        e = fi.jl_dec(h[off:off + 32])
        if e[16:31] == b"isd_config.ini\0":
            break
    blk, size = int.from_bytes(e[4:8], "little"), int.from_bytes(e[8:12], "little")
    h[blk:blk + 16] = bytes([0x20]) * 16
    for i in range(16):
        h[blk + 16 + i] = h[blk + 15 - i] ^ (0x01 if key >> i & 1 else 0xF0)
    h[blk + 32:blk + 34] = (fi.crc16(h[blk:blk + 32]) ^ bad_crc).to_bytes(2, "little")
    e[2:4] = fi.crc16(h[blk:blk + size]).to_bytes(2, "little")
    e[0:2] = fi.crc16(e[2:32]).to_bytes(2, "little")
    h[off:off + 32] = fi.jl_dec(e)
    return bytes(h)


def running(text, head=None):
    """an FM-1 running firmware `text`, with this boot code (None: firmware that does not tell)"""
    return fi.Device(Link(head), fi.Identity(text, text.split("_")[0], 0), "FM-1")


def parked(text):
    """an FM-1 waiting in an update loader"""
    m = text.split("_")[0]
    return fi.Device(Link(), fi.Identity(text, m, 15), "FM-1")


class Packages(unittest.TestCase):
    def test_v15_is_the_v15_target(self):
        product, image, target, wide, extended, font = fi.load_package(V15, False)
        self.assertEqual((extended, font), (False, None))
        self.assertFalse(wide)
        self.assertEqual((product, target), ("FM-1_015", "v15"))

    def test_ours_has_no_mvave_target(self):
        self.assertIsNone(fi.load_package(OURS, False)[2])

    def test_open_checks_refuse_other_packages(self):
        for path in (V15, OURS):
            raw = open(path, "rb").read()
            problem = fi.open_problem(raw)
            self.assertIsNotNone(problem, path)
            self.assertIn(fi.product_of(raw), problem)          # (the identity it has: data, not wording)

    def test_a_page_without_open_is_refused(self):
        with tempfile.NamedTemporaryFile(suffix=".html", delete=False) as f:
            f.write(b"<!doctype html><p>nothing here</p>")
        with self.assertRaises(fi.InstallError) as e:
            fi.load_package(f.name, False)
        self.assertEqual(e.exception.code, "badpkg")

    def test_a_package_starting_with_lt_is_not_a_page(self):
        # an encrypted .fwsc starts with "<" (0x3C) about once in 256 builds (CI run 41178937616): still a package
        self.assertFalse(fi.is_page(b"<\xe1\xd7\x42\xa7\x6e\x75\xf8" + bytes(56)))
        self.assertTrue(fi.is_page(b"\n  <!doctype html><html>"))

    @unittest.skipUnless(os.environ.get("FM1_OPEN_FILE"), "FM1_OPEN_FILE not set")
    def test_mvave_official_open(self):
        product, image, target, wide, extended, font = fi.load_package(os.environ["FM1_OPEN_FILE"], False)
        self.assertEqual((extended, font), (False, None))
        self.assertFalse(wide)
        self.assertRegex(product, r"^FM-1_8\d{6}$")
        self.assertEqual(target, "open")


class PackageFixture:
    def __init__(self, path, product, font):
        self.pkg, self.product, self.font = path, product, font

    def make(self, size=0x97000, marker=b"FELUCCA-LOADER-1:97000", record=False):
        # Construct the directory independently: the production packer won't emit unsafe combinations.
        flash = bytearray(size)
        if record:
            flash[0x93F06:0x93F08] = b"AT"
            struct.pack_into("<H", flash, 0x93F00, fi.crc16(flash[0x93F02:0x93F50]))
        ota = (bytes(0x50) + marker).ljust(512, b"\xff")
        directory = bytearray()
        for typ, off, data in ((0, 0x400, flash), (100, 0x400 + size, ota)):
            e = bytearray(0x50)
            struct.pack_into("<H2xH2xII", e, 0, typ, binascii.crc_hqx(data, 0), off, len(data))
            directory += fi.jl_dec(e)
        hdr = bytearray(0x40)
        struct.pack_into("<HIH", hdr, 2, fi.crc16(directory), 0x400 + size + len(ota), 2)
        struct.pack_into("<H", hdr, 0, fi.crc16(hdr[2:]))
        logical = (fi.jl_dec(hdr) + directory).ljust(0x400, b"\xff")
        raw = bytearray()
        for i, ch in enumerate(self.product.ljust(20, "\0")):
            raw += logical[i * 47:(i + 1) * 47]
            raw.append(ord(ch) + i + 1 if ch != "\0" else 0x7D)
        raw += logical[20 * 47:]
        raw += flash
        raw += ota
        with open(self.pkg, "wb") as f:
            f.write(raw)
        return dict(product=self.product, font=fi.font_image_id(self.font), patchBytes=7680,
                    sha256=hashlib.sha256(raw).hexdigest(), size=len(raw))


def classic_package(path, product="FM-1_7014601"):
    with open(fi.CLASSIC_FONT_BIN, "rb") as f:
        return PackageFixture(path, product, f.read()).make(0x93000, fi.LOADER_MARK)


class ExtendedPackages(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.addCleanup(self.d.cleanup)
        self.stem = os.path.join(self.d.name, "matryoshka")
        self.pkg = self.stem + ".fwsc"
        self.product = "FM-1_7000000"
        with open(fi.EXTENDED_FONT_BIN, "rb") as f:
            self.font = f.read()
        self.make = PackageFixture(self.pkg, self.product, self.font).make

    def sidecar(self, meta):
        with open(self.stem + ".json", "w") as f:
            json.dump(meta, f)

    def test_both_sizes_select_their_own_font(self):
        self.sidecar(self.make())
        product, image, target, wide, extended, font = fi.load_package(self.pkg, False)
        self.assertEqual((product, target, wide, extended, font[1][5]), (self.product, None, True, True, 6))
        self.assertEqual(font[1], self.font)
        self.assertEqual(fi.load_package(OURS, False)[5][1][5], 6)
        meta = classic_package(self.pkg)
        for side in (meta, {}):
            self.sidecar(side)
            if not side:
                shutil.copy(fi.FONT_BIN, self.stem + "-font.bin")   # adjacent, but the wrong layout
            _, _, _, _, extended, font = fi.load_package(self.pkg, False)
            self.assertEqual((extended, font[0], font[1][5]), (False, fi.CLASSIC_FONT_BIN, 10))
            self.assertEqual(fi.font_image_id(font[1]), 0xba34eb8c)

    def test_nearest_matching_font_wins(self):
        pkg = self.stem + "-modern146-1.46.1.fwsc"
        meta = classic_package(pkg)
        for near in (self.stem + "-font.bin", self.stem + "-1.46.1-font.bin", pkg[:-5] + "-font.bin"):
            shutil.copy(fi.CLASSIC_FONT_BIN, near)
            self.assertEqual(fi.package_font(pkg, meta, 10)[0], near)
        shutil.copy(fi.FONT_BIN, near)
        self.assertEqual(fi.package_font(pkg, meta, 10)[0], self.stem + "-1.46.1-font.bin")

    def test_larger_requires_matching_sidecar_and_font_even_with_force(self):
        meta = self.make()
        with self.assertRaises(fi.InstallError):
            fi.load_package(self.pkg, True)
        with open(fi.CLASSIC_FONT_BIN, "rb") as f:
            old = f.read()
        with open(self.stem + "-font.bin", "wb") as f:
            f.write(old)
        for wrong in (dict(font=fi.font_image_id(old)), dict(font=None), dict(sha256="stale"),
                      dict(product="FM-1_7014600"), dict(size=1)):
            self.sidecar({**meta, **wrong})
            with self.assertRaises(fi.InstallError, msg=wrong):
                fi.load_package(self.pkg, True)

    def test_intermediate_sizes_and_wrong_loaders_are_not_packages(self):
        for size, marker in ((0x94000, fi.EXTENDED_MARK), (0x98000, fi.EXTENDED_MARK),
                             (0x97000, fi.LOADER_MARK), (0x93000, fi.EXTENDED_MARK)):
            self.sidecar(self.make(size, marker))
            with self.assertRaises(fi.InstallError) as e:
                fi.load_package(self.pkg, True)
            self.assertEqual(e.exception.code, "badpkg")

    def test_old_loader_must_not_see_an_update_record_in_app_bytes(self):
        self.sidecar(self.make(record=True))
        with self.assertRaisesRegex(fi.InstallError, "downgrade"):
            fi.load_package(self.pkg, True)

    def test_damage_is_rejected_even_when_the_sidecar_matches(self):
        meta = self.make()
        with open(self.pkg, "rb") as f:
            raw = bytearray(f.read())
        for offset in (9, 0x90, 0x94000, -1):
            raw[offset] ^= 1
            with open(self.pkg, "wb") as f:
                f.write(raw)
            self.sidecar(dict(meta, sha256=hashlib.sha256(raw).hexdigest()))
            with self.assertRaises(fi.InstallError):
                fi.load_package(self.pkg, True)
            raw[offset] ^= 1


class Target(unittest.TestCase):
    def setUp(self):
        self.state = os.path.join(tempfile.mkdtemp(), "target")
        self.up = fi.Updater(None)
        self.written = False

        def write(*a):
            self.written = True
        self.up.write = write
        self.up.verify = lambda product, step: product

    def test_extended_requires_bridge_before_staging_or_resuming(self):
        self.up.check = lambda *a: self.fail("started staging")
        for text in ("FM-1_7013999", "FM-1_717", "FM-1_900", "FM-1_015", "FM-1_8000014",
                     "ota-FM-1_700", "ota-FM-1_900", "ota-FM-1_015"):
            dev = parked(text) if text.startswith("ota-") else running(text)
            with self.assertRaisesRegex(fi.InstallError, "1.46.0") as e:
                self.up.install(dev, b"", "FM-1_7000000", extended=True)
            self.assertEqual(e.exception.code, "otherloader")
            self.assertTrue(dev.link.closed)
            self.assertFalse(self.written)

    def test_loader_checked_again_after_staging_and_on_recovery(self):
        product = "FM-1_7000000"
        for extended, wrong, right in ((True, "ota-FM-1_700", "ota-FM-1_701"),
                                       (False, "ota-FM-1_701", "ota-FM-1_700")):
            self.written = False
            self.up.check = lambda *a: parked(wrong)
            with self.assertRaises(fi.InstallError):
                self.up.install(running("FM-1_7014000"), b"", product, extended=extended)
            self.assertFalse(self.written)
            self.up.install(parked(right), b"", product, extended=extended)
            self.assertTrue(self.written)

    def test_instrument_support_without_protected_records_permits_factory_setup(self):
        self.assertIsNone(fi.instrument_bank_error(bytes(35) + bytes([5])))
        self.assertTrue(fi.instrument_bank_error(bytes(35) + bytes([3])))

    def test_instrument_bank_stops_before_staging_or_remembering_a_target(self):
        self.up.check = lambda *a: self.fail("started staging")
        for product, target in (("FM-1_7000000", None), ("FM-1_015", "v15"), ("FM-1_8000014", "open")):
            with self.subTest(product=product):
                dev = running("FM-1_7015000")
                dev.link = WideLink(None)
                dev.link.info.extend((64, 1, 1))
                with self.assertRaisesRegex(fi.InstallError, "backs up and restores instruments") as e:
                    self.up.install(dev, b"", product, target=target, sure=True, state=self.state)
                self.assertEqual(e.exception.code, "bank")
                self.assertTrue(dev.link.closed)
                self.assertFalse(self.written)
                self.assertFalse(os.path.exists(self.state))

    def test_dev_needs_evidence_of_new_firmware(self):
        for fmt, length in ((82, 33), (83, 29), (83, 33)):
            dev = running("FM-1_7000000")
            dev.link = WideLink(None)
            dev.link.info = bank_info(83, 48)[:length]
            dev.link.info[8] = fmt
            self.up.check = lambda *a: parked("ota-FM-1_701")
            if fmt == 83 and length == 33:
                self.up.install(dev, b"", "FM-1_7000000", extended=True)
                self.assertTrue(self.written)
            else:
                with self.assertRaises(fi.InstallError):
                    self.up.install(dev, b"", "FM-1_7000000", extended=True)
                self.assertFalse(self.written)

    def test_loader_fits_open(self):
        self.assertTrue(fi.loader_fits("ota-FM-1_015", "FM-1_8000014"))
        self.assertFalse(fi.loader_fits("ota-FM-1_700", "FM-1_8000014"))

    def test_finished_only_with_the_package_it_started_with(self):
        fi.remember_target("v15", self.state)
        dev = parked("ota-FM-1_015")
        with self.assertRaises(fi.InstallError) as e:
            self.up.install(dev, b"", "FM-1_8000014", target="open", sure=True, state=self.state)
        self.assertEqual(e.exception.code, "wrongtarget")
        self.assertTrue(dev.link.closed)
        self.assertFalse(self.written)

    def test_without_a_record_it_asks_then_goes_ahead_with_sure(self):
        with self.assertRaises(fi.InstallError) as e:
            self.up.install(parked("ota-FM-1_015"), b"", "FM-1_015", target="v15", state=self.state)
        self.assertEqual(e.exception.code, "whichtarget")
        self.assertFalse(self.written)
        self.up.install(parked("ota-FM-1_015"), b"", "FM-1_015", target="v15", sure=True, state=self.state)
        self.assertTrue(self.written)
        self.assertIsNone(fi.remembered_target(self.state))   # forgotten once the FM-1 is back

    def test_the_same_one_finishes(self):
        fi.remember_target("open", self.state)
        self.up.install(parked("ota-FM-1_015"), b"", "FM-1_8000014", target="open", state=self.state)
        self.assertTrue(self.written)

    def test_a_refused_open_does_not_guess(self):
        self.up.product = "FM-1_8000014"
        self.up.serve = lambda *a: (4, False, False)
        self.up.addrs = [0, 512, 472064, 1024]
        dev = parked("FM-1_712")
        dev.link.send = lambda p: True
        old = fi.DELAY["start"]
        fi.DELAY["start"] = 0
        try:
            with self.assertRaises(fi.InstallError) as e:
                self.up.check(dev, b"", lambda *a: None)
        finally:
            fi.DELAY["start"] = old
        self.assertEqual(e.exception.code, "stopped")
        self.assertEqual(str(e.exception), fi.boot_refusal(self.up.product))   # (no boot code named: none was read)


class BootCode(unittest.TestCase):
    """#264: the tool reads the FM-1's boot code and names it before an M-VAVE package is sent"""

    def setUp(self):
        self.old = dict(fi.DELAY)
        fi.DELAY["head"] = 0.01
        self.up = fi.Updater(None)
        self.sent = False

        def check(*a):
            self.sent = True
            raise fi.InstallError("stopped", "the test stops here")
        self.up.check = check
        self.state = os.path.join(tempfile.mkdtemp(), "target")

    def tearDown(self):
        fi.DELAY.update(self.old)

    def test_reads_the_whole_head(self):
        head = bytes(range(256)) * 64
        self.assertEqual(fi.read_head(Link(head)), head)
        self.assertIsNone(fi.read_head(Link(None)))

    def test_names(self):
        v15 = head_of(V15)
        self.assertEqual(hashlib.sha256(v15).hexdigest(), fi.V15_HEAD_SHA256)
        self.assertEqual(fi.head_text(v15), fi.HEAD_NAMES["v15"])
        zeros = b"\0" * 0x4000
        self.assertIsNone(fi.head_which(zeros))
        self.assertIn(hashlib.sha256(zeros).hexdigest(), fi.head_text(zeros))

    def test_v15_over_another_head_is_refused_before_sending(self):
        dev = running("FM-1_712", b"\0" * 0x4000)
        with self.assertRaises(fi.InstallError) as e:
            self.up.install(dev, b"", "FM-1_015", target="v15", state=self.state)
        self.assertEqual(e.exception.code, "bootcode")
        self.assertIn(hashlib.sha256(b"\0" * 0x4000).hexdigest(), str(e.exception))
        self.assertFalse(self.sent)
        self.assertIsNone(fi.remembered_target(self.state))

    def test_open_over_v15s_head_says_return_to_v15(self):
        dev = running("FM-1_712", head_of(V15))
        with self.assertRaises(fi.InstallError) as e:
            self.up.install(dev, b"", "FM-1_8000014", target="open", state=self.state)
        self.assertEqual(e.exception.code, "bootcode")
        self.assertIn(fi.HEAD_NAMES["v15"], str(e.exception))
        self.assertFalse(self.sent)

    def test_matching_or_unreadable_head_goes_on(self):
        for head in (head_of(V15), None):
            self.sent = False
            with self.assertRaises(fi.InstallError):
                self.up.install(running("FM-1_712", head), b"", "FM-1_015", target="v15", state=self.state)
            self.assertTrue(self.sent)

    def test_a_rewritten_key_block_with_the_same_key_is_still_the_same_boot_code(self):
        v15 = head_of(V15)
        rk = rekey(v15, 0x980F)
        self.assertNotEqual(rk, v15)
        self.assertEqual(fi.head_is(v15, "v15"), "exact")
        self.assertEqual(fi.head_is(rk, "v15"), "rekeyed")
        self.assertTrue(fi.head_text(rk).startswith(fi.HEAD_NAMES["v15"]) and fi.head_text(rk) != fi.HEAD_NAMES["v15"])
        self.assertIsNone(fi.head_is(rekey(v15, 0x980F ^ 0x100), "v15"))       # another key
        self.assertIsNone(fi.head_is(rekey(v15, 0x980F, True), "v15"))         # its CRC broken
        other = bytearray(rk)
        other[0x1234] ^= 0x5A
        self.assertIsNone(fi.head_which(bytes(other)))
        self.sent = False
        with self.assertRaises(fi.InstallError):
            self.up.install(running("FM-1_712", rk), b"", "FM-1_015", target="v15", state=self.state)
        self.assertTrue(self.sent)                                              # sent: the firmware takes it too

    @unittest.skipUnless(os.environ.get("FM1_HEAD_FILES"), "FM1_HEAD_FILES not set")
    def test_issue_264s_boot_codes(self):
        """FM1_HEAD_FILES=a:b: boot codes (or flash backups) that must both count as Official Open's"""
        for p in os.environ["FM1_HEAD_FILES"].split(":"):
            self.assertEqual(fi.head_which(open(p, "rb").read()[:0x4000]), "open", p)

    def test_info_saves_the_head(self):
        head = head_of(V15)
        out = os.path.join(tempfile.mkdtemp(), "boot.bin")

        class Backend:
            def input_names(self):
                return ["FM-1"]

            def output_names(self):
                return ["FM-1"]

            def open(self, i, o):
                return Link(head)
        import io
        buf = io.StringIO()
        old = fi.handshake
        fi.handshake = lambda link, tries=3: fi.Identity("FM-1_712", "FM-1", 712)
        try:
            self.assertEqual(fi.main(["--info", "--save-head", out], backend=Backend(), out=buf), 0)
        finally:
            fi.handshake = old
        self.assertIn(fi.HEAD_NAMES["v15"], buf.getvalue())
        self.assertEqual(open(out, "rb").read(), head)


class BluetoothPorts(unittest.TestCase):
    """1.38: the FM-1's Bluetooth MIDI port carries no SysEx (D-1379), so it is never a candidate; USB comes first"""

    def updater(self, names, port=None):
        class Backend:
            def input_names(self):
                return names
        return fi.Updater(Backend(), port)

    def test_the_bluetooth_port_is_skipped(self):
        self.assertEqual(self.updater(["Matryoshka 9F3F Bluetooth", "Matryoshka"]).candidates(True), ["Matryoshka"])
        self.assertEqual(self.updater(["Matryoshka 9F3F Bluetooth"], "matryoshka").candidates(False), [])

    def test_names(self):
        for n in ["Matryoshka 9F3F Bluetooth", "Matryoshka 9F3F BLE", "Matryoshka (Bluetooth)", "BLE-MIDI Matryoshka"]:
            self.assertTrue(fi.BLUETOOTH_RE.search(n), n)
        for n in ["Matryoshka", "Matryoshka Studio", "Matryoshka Bleep", "USB Composite Device", "FM-1"]:
            self.assertFalse(fi.BLUETOOTH_RE.search(n), n)

    def test_only_bluetooth_says_so(self):
        self.assertIn("only over Bluetooth", str(fi.not_found(self.updater(["Matryoshka 9F3F Bluetooth"]))))
        self.assertNotIn("only over Bluetooth", str(fi.not_found(self.updater(["Matryoshka", "Matryoshka 9F3F Bluetooth"]))))


class Identities(unittest.TestCase):
    """#216: Matryoshka's identity has seven digits from 1.8 (FM-1_7MMmmpp), three before (FM-1_7XY); both are read"""
    def test_both_forms(self):
        self.assertEqual(fi.matryoshka_version("FM-1_7010800"), (1, 8, 0))
        self.assertEqual(fi.matryoshka_version("FM-1_7011203"), (1, 12, 3))
        self.assertEqual(fi.matryoshka_version("FM-1_7100000"), (10, 0, 0))
        self.assertEqual(fi.matryoshka_version("FM-1_717"), (1, 7, None))
        self.assertEqual(fi.matryoshka_version("FM-1_7000000"), "dev")
        self.assertEqual(fi.matryoshka_version("FM-1_700"), "dev")
        self.assertEqual(fi.describe("FM-1_7010800"), "Matryoshka 1.8.0")
        self.assertEqual(fi.describe("FM-1_714"), "Matryoshka 1.4")
        self.assertEqual(fi.describe("FM-1_7000000"), "Matryoshka, a dev or CI build")

    def test_others_are_not_matryoshka(self):
        for other in ("FM-1_015", "FM-1_912", "FM-1_900", "FM-1_8000014", "FM-1_800", "ota-FM-1_700", "FM-1_70108", "FM-1_7"):
            self.assertIsNone(fi.matryoshka_version(other), other)
            self.assertEqual(fi.describe(other), "")

    def test_loaders_unchanged(self):
        self.assertTrue(fi.loader_fits("ota-FM-1_700", "FM-1_7010800"))
        self.assertTrue(fi.loader_fits("ota-FM-1_700", "FM-1_7000000"))
        self.assertFalse(fi.loader_fits("ota-FM-1_015", "FM-1_7010800"))

    def test_the_handshake_reads_seven_digits(self):
        body = bytes([0x00, 0x59, 0x11, 27, 0, 0]) + b"FM-1_7010800".ljust(27, b"\0")
        pkt = b"\xF0" + fi.pack7(body + bytes([~sum(body[6:]) & 0xFF])) + b"\xF7"
        self.assertEqual(fi.parse_identity(pkt).text, "FM-1_7010800")


class ControlsDefault(unittest.TestCase):
    """D-194: the installer's box "Use legacy controls layout" (and fm1_install.py without --controls) is ticked when the
    FM-1 runs any Matryoshka or sits in an update loader, and unticked for stock firmware, Felucca, Sloop, Official Open
    and anything else (web/src/install-layout.test.ts checks the editor's rule on the same identities)"""
    def test_each_firmware_identity(self):
        for text, want in (("FM-1_7014400", "legacy"), ("FM-1_7000000", "legacy"), ("FM-1_717", "legacy"),
                           ("FM-1_700", "legacy"), ("ota-FM-1_700", "legacy"), ("ota-FM-1_7014400", "legacy"),
                           ("ota-FM-1_015", "legacy"), ("FM-1_015", "new"), ("FM-1_912", "new"), ("FM-1_900", "new"),
                           ("FM-1_8000014", "new"), ("FM-1_800", "new")):
            m = re.fullmatch(r"([^_]+)_(\d+)", text)
            self.assertEqual(fi.controls_default(fi.Identity(text, m[1], int(m[2]))), want, text)


class EditorLink(Link):
    """a running Matryoshka that answers the editor's HELLO (its bank's slots, INFO byte 25) and SLOT_INFO (`used`: slot ->
    name); silent when `silent`"""
    def __init__(self, slots=60, more=None, used=None, silent=False):
        super().__init__()
        self.slots, self.more, self.used, self.silent, self.asked = slots, more, used or {}, silent, []

    def send(self, pkt):
        if pkt[1:4] != fi.EDITOR_PREFIX:
            return super().send(pkt)
        cmd, d = pkt[4], fi.unpack7(pkt[5:-1])
        self.asked.append(cmd)
        if self.silent:
            return True
        if cmd == fi.C_HELLO:
            info = [1, 128, 255, 3, 1, 0, 0, 31, 59, 1, 25, 0, 0, 0, 2, self.slots, 0, 0, 0, 0] + ([] if self.more is None else [0, 0, 0, 0, 0, self.more])
            self.q.append(fi.editor_frame(fi.R_INFO, info))
        elif cmd == fi.C_SLOT_INFO:
            s, name = d[0], self.used.get(d[0], "")
            self.q.append(fi.editor_frame(fi.R_SLOT, [s, 1 if s in self.used else 0, 0x84, 3, *name.encode().ljust(20, b"\0")]))
        return True


def bank_info(fmt, slots, version=(0, 0, 0)):
    """Bank fields of INFO: 1.44 and the pre-83 dev build end at byte 28."""
    info = bytearray(29)
    info[:3] = 1, 254, 255
    info[7:12] = 31, fmt, *version
    info[14], info[15], info[25] = 2, slots, fi.FEATURE_PATTERNS_STORED
    if fmt >= 83:
        info.extend((0, 30, 0, 2))     # 7680 bytes, 512 cables (u16 LE)
    return info


class WideLink(Link):
    """Format 83: each slot reports (length, format, kind), or stays silent."""
    def __init__(self, *slots):
        super().__init__()
        self.info = bank_info(83, len(slots))
        self.slots = slots

    def send(self, pkt):
        if pkt == fi.editor_frame(fi.C_HELLO):
            self.q.append(fi.editor_frame(fi.R_INFO, self.info))
        elif pkt[4] == fi.C_SLOT_INFO:
            s = fi.unpack7(pkt[5:-1])[0]
            if self.slots[s] is not None:
                size, fmt, used = self.slots[s]
                data = [s, used, size & 255, size >> 8, *b"P".ljust(20, b"\0")]
                if fmt is not None:
                    data.append(fmt)
                self.q.append(fi.editor_frame(fi.R_SLOT, data))
        return True


class Bank(unittest.TestCase):
    """#1202, G9: before a 1.26 package goes onto an FM-1 with an older bank of 60 slots, its bank is read: more than 48
    patches refuse, slots 49 and up used say they move, an FM-1 in update mode cannot be asked"""
    def setUp(self):
        self.old = dict(fi.DELAY)
        fi.DELAY.update(editor=0.01)

    def tearDown(self):
        fi.DELAY.update(self.old)

    def check(self, link, product="FM-1_7012600", text="FM-1_7012500"):
        import io
        buf = io.StringIO()
        fi.bank_check(fi.Device(link, fi.Identity(text, text.split("_")[0], 0), "FM-1"), product, buf)
        return buf.getvalue()

    def test_wide_downgrade_even_between_dev_builds(self):
        link = WideLink((3840, 81, 1), (3841, 73, 1), (2100, 83, 1), (3840, 0, 2), (3840, 82, 1))
        dev = fi.Device(link, fi.Identity("FM-1_7000000", "FM-1", 0), "FM-1")
        fi.check_wide_slots(dev, dev.id.text, True)
        with self.assertRaisesRegex(fi.InstallError, "02 P, 03 P, 05 P") as e:
            fi.check_wide_slots(dev, dev.id.text, False)
        self.assertNotIn("01 P", str(e.exception))
        self.assertNotIn("04 P", str(e.exception))
        self.assertTrue(dev.link.closed)

    def test_packed_firmware_cannot_report_the_format_of_an_occupied_slot(self):
        link = WideLink((0, 0, 0), (2100, None, 1))
        link.info = bank_info(82, 2)
        dev = fi.Device(link, fi.Identity("FM-1_7000000", "FM-1", 0), "FM-1")
        with self.assertRaisesRegex(fi.InstallError, "slot 02"):
            fi.check_wide_slots(dev, "FM-1_7014500", False)
        self.assertTrue(link.closed)

    def test_wide_downgrade_requires_a_known_bank_capacity(self):
        for size, slots in ((32, 48), (33, 0), (33, 65)):
            with self.subTest(size=size, slots=slots):
                link = WideLink()
                link.info = bank_info(83, slots)[:size]
                dev = fi.Device(link, fi.Identity("FM-1_7000000", "FM-1", 0), "FM-1")
                with self.assertRaisesRegex(fi.InstallError, "bank capacity") as e:
                    fi.check_wide_slots(dev, "FM-1_7014400", False)
                self.assertEqual(e.exception.code, "bank")
                self.assertTrue(link.closed)

    def test_wide_downgrade_refuses_a_silent_slot_or_unknown_patch_format(self):
        for slot in (None, (3840, None, 1), (3840, 0, 1)):
            with self.subTest(slot=slot):
                link = WideLink((0, 0, 0), (3840, 0, 2), slot)
                dev = fi.Device(link, fi.Identity("FM-1_7000000", "FM-1", 0), "FM-1")
                with self.assertRaisesRegex(fi.InstallError, "slot 03") as e:
                    fi.check_wide_slots(dev, "FM-1_7014400", False)
                self.assertEqual(e.exception.code, "bank")
                self.assertTrue(link.closed)

    def test_stale_sidecar_does_not_permit_a_downgrade(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'dev.fwsc')
            digest = classic_package(path)["sha256"]
            for checksum, wide in ((digest, True), (hashlib.sha256(b"other").hexdigest(), False)):
                with open(os.path.join(folder, 'dev.json'), 'w') as f:
                    json.dump(dict(patchBytes=7680, sha256=checksum), f)
                self.assertEqual(fi.load_package(path, False)[3], wide)

    def test_which_packages(self):
        self.assertTrue(fi.small_bank_package("FM-1_7012600"))
        self.assertTrue(fi.small_bank_package("FM-1_7020000"))
        self.assertTrue(fi.small_bank_package("FM-1_7000000"))
        self.assertFalse(fi.small_bank_package("FM-1_7012500"))
        self.assertFalse(fi.small_bank_package("FM-1_015"))

    def test_more_than_48_is_refused_naming_the_slots(self):
        link = EditorLink(used={**{s: f"P{s + 1}" for s in range(48)}, 50: "VERONA 1", 59: "BASS"})
        with self.assertRaises(fi.InstallError) as e:
            self.check(link)
        self.assertEqual(e.exception.code, "bank")
        self.assertEqual(fi.EXIT["bank"], 10)
        for part in ("50 patches", "51 VERONA 1, 60 BASS", "Free 2 slots", "Library > Patches"):
            self.assertIn(part, str(e.exception))
        self.assertTrue(link.closed)

    def test_48_or_fewer_say_which_move(self):
        out = self.check(EditorLink(used={0: "A", 51: "VERONA 1"}))
        self.assertIn("52 VERONA 1", out)
        self.assertIn("first start", out)
        self.assertEqual(self.check(EditorLink(used={0: "A", 47: "B"})), "")

    def test_no_check_where_it_is_not_needed(self):
        for link, product, text in ((EditorLink(used={50: "X"}), "FM-1_7012500", "FM-1_7012500"),   # a 1.25 package
                                    (EditorLink(slots=48, more=2), "FM-1_7012600", "FM-1_7012600"),   # 1.26 already
                                    (EditorLink(slots=60, more=2), "FM-1_7012600", "FM-1_7012600"),   # 1.26 that kept 60
                                    (EditorLink(used={50: "X"}), "FM-1_7012600", "FM-1_015")):        # stock firmware
            self.assertEqual(self.check(link, product, text), "")
            self.assertNotIn(fi.C_SLOT_INFO, link.asked)

    def test_update_mode_or_silence_warns(self):
        self.assertIn("could not be checked", self.check(Link(), text="ota-FM-1_700"))
        self.assertIn("could not be checked", self.check(EditorLink(silent=True)))


class OlderOverStore(unittest.TestCase):
    """#1202, P2: a Matryoshka package older than 1.26 over a running FM-1 that keeps every pattern 2..64 in its pattern
    store (INFO byte 25 bit 1) is refused unless --force; anything else is not asked"""
    def setUp(self):
        self.old = dict(fi.DELAY)
        fi.DELAY.update(editor=0.01)

    def tearDown(self):
        fi.DELAY.update(self.old)

    def check(self, link, product="FM-1_7012500", text="FM-1_7012600", force=False):
        import io
        buf = io.StringIO()
        fi.older_check(fi.Device(link, fi.Identity(text, text.split("_")[0], 0), "FM-1"), product, force, buf)
        return buf.getvalue()

    def test_refused_without_force(self):
        link = EditorLink(slots=48, more=2)
        with self.assertRaises(fi.InstallError) as e:
            self.check(link)
        self.assertEqual(e.exception.code, "older")
        self.assertEqual(fi.EXIT["older"], 11)
        for part in ("nothing was sent", "patterns 2 to 64", "older than 1.26 cannot read them", "Back up the bank", "--force"):
            self.assertIn(part, str(e.exception))
        self.assertTrue(link.closed)
        with self.assertRaises(fi.InstallError):
            self.check(EditorLink(slots=60, more=2), product="FM-1_717")      # (a 1.26 that kept 60 slots; the old identity)

    def test_force_installs_with_a_warning(self):
        out = self.check(EditorLink(slots=48, more=2), force=True)
        self.assertIn("cannot read them", out)
        self.assertIn("--force", out)

    def test_no_check_where_it_is_not_needed(self):
        for link, product, text in ((EditorLink(slots=60), "FM-1_7012500", "FM-1_7012500"),               # 1.25 running
                                    (EditorLink(slots=48, more=0), "FM-1_7012500", "FM-1_7012600"),       # bit clear
                                    (EditorLink(slots=48, more=2), "FM-1_7012600", "FM-1_7012600"),       # a 1.26 package
                                    (EditorLink(slots=48, more=2), "FM-1_7000000", "FM-1_7012600"),       # a dev build
                                    (EditorLink(slots=48, more=2), "FM-1_015", "FM-1_7012600"),           # the stock V15
                                    (EditorLink(slots=48, more=2), "FM-1_7012500", "FM-1_015")):          # stock running
            self.assertEqual(self.check(link, product, text), "")
        quiet = EditorLink(slots=48, more=2)
        self.check(quiet, "FM-1_7012600")
        self.assertNotIn(fi.C_HELLO, quiet.asked)

    def test_update_mode_or_silence_warns(self):
        self.assertIn("could not be checked", self.check(Link(), text="ota-FM-1_700"))
        self.assertIn("could not be checked", self.check(EditorLink(silent=True)))


class BuildIdentity(unittest.TestCase):
    """tools/build.py --release X.Y.Z: the identity FM-1_7MMmmpp (#216), checked against the marker and the handshake"""
    def test_release_identity(self):
        import build
        self.assertEqual(build.release_identity("1.8.0"), ("FM-1_7010800", "v1.8.0", (1, 8, 0)))
        self.assertEqual(build.release_identity("10.12.99-rc1"), ("FM-1_7101299", "v10.12.99-RC1", (10, 12, 99)))
        self.assertEqual(build.PRODUCT, "FM-1_7000000")
        for bad in ("1.8", "1.8.0.1", "100.0.0", "0.0.0", "1.x.0"):
            with self.assertRaises(SystemExit, msg=bad):
                build.release_identity(bad)
        with self.assertRaises(SystemExit):
            build.check_identity("FM-1_7" + "0" * 20)


# ---- #698: two FM-1s with the same port name, told apart by USB location (a stand-in CoreMIDI and python-rtmidi)

def identity_packet(text):
    body = bytes([0x00, 0x59, 0x11, 27, 0, 0]) + text.encode().ljust(27, b"\0")
    return b"\xF0" + fi.pack7(body + bytes([~sum(body[6:]) & 0xFF])) + b"\xF7"


def preset_data(values):
    key = fm1_usb.RIG_STRUCTURE.to_bytes(4, "little") + fm1_usb.RIG_PRESET.encode().ljust(16, b"\0")
    if values is None:
        return fm1_usb.frame(fm1_usb.R_PRESET_DATA, key + b"\xFF")
    return fm1_usb.frame(fm1_usb.R_PRESET_DATA, key + bytes([len(values)]) +
                         b"".join(int(v * 65536).to_bytes(4, "little", signed=True) for v in values))


class Usb:
    """FM-1s on USB: each {location, name, identity, mark} has one source and one destination, in this order; the
    CoreMIDI and rtmidi stand-ins read the same list"""

    def __init__(self, devices):
        self.devices = devices
        self.listening = {}     # source index -> callback
        self.sent = []          # (location, packet)

    def endpoints(self, kind):
        return [{"name": d["name"], "device": d["name"], "uid": hash((kind, d["location"], d["name"])) & 0x7FFFFFFF,
                 "location": d["location"], "offline": False} for d in self.devices]

    def answer(self, i, pkt):
        d = self.devices[i]
        self.sent.append((d["location"], bytes(pkt)))
        out = []
        if bytes(pkt) == fi.HS_QUERY:
            out.append(identity_packet(d["identity"]))
        elif bytes(pkt) == fi.editor_frame(fi.C_HELLO) and not d.get("silent"):
            version = fi.matryoshka_version(d["identity"])
            if "info" in d:
                out.append(fi.editor_frame(fi.R_INFO, d["info"]))
            elif version == "dev":
                out.append(fi.editor_frame(fi.R_INFO, bank_info(83, 48)))
            elif version is not None:
                out.append(fi.editor_frame(fi.R_INFO, bank_info(80, 48, version)))
        elif bytes(pkt[:5]) == b"\xF0" + fm1_usb.PREFIX + bytes([fm1_usb.C_PRESET_GET]) and not d["identity"].startswith("ota-"):
            out.append(preset_data(d["mark"]))
        cb = self.listening.get(i)
        for o in out:
            if cb:
                cb((list(o), 0.0), None)

    def rtmidi(self):
        usb = self

        class Port:
            def __init__(self):
                self.i = None

            def get_ports(self):
                return [d["name"] for d in usb.devices]

            def open_port(self, i):
                self.i = i

            def close_port(self):
                usb.listening.pop(self.i, None)

            def delete(self):
                pass

        class MidiIn(Port):
            def ignore_types(self, **k):
                pass

            def set_callback(self, cb):
                usb.listening[self.i] = cb

        class MidiOut(Port):
            def send_message(self, msg):
                usb.answer(self.i, msg)

        return type("rtmidi", (), {"MidiIn": MidiIn, "MidiOut": MidiOut})


OWNER, RIG = 0x01100000, 0x01130000
MARK = [26492, 12530, 1078, 17828]


class RigFakes:
    """two FM-1s by USB location, a rig file, the installer's install stubbed: what RigPin and M1LinkRig share"""

    def setUp(self):
        self.old = dict(fi.DELAY)
        fi.DELAY.update(hs=0.05, editor=0.05)
        self.rig_file = os.path.join(tempfile.mkdtemp(), "rig.json")
        with open(self.rig_file, "w") as f:
            json.dump({"values": MARK, "usbLocation": "0x01130000"}, f)
        self.old_rig, fi.RIG_FILE = fi.RIG_FILE, self.rig_file
        self.installed = []
        self.old_install = fi.Updater.install
        fi.Updater.install = lambda up, dev, image, product, *a, **k: self.installed.append((up.backend.location, dev.id.text))
        self.old_read = fm1_usb.read_mark
        fm1_usb.read_mark = lambda link: self.old_read(link, tries=1, wait=0.05)
        self.pkg = OURS

    def tearDown(self):
        fi.DELAY.update(self.old)
        fi.RIG_FILE = self.old_rig
        fi.Updater.install = self.old_install
        fm1_usb.read_mark = self.old_read

    def usb(self, *devices):
        return Usb([{"location": loc, "name": "Matryoshka", "identity": ident, "mark": mark} for loc, ident, mark in devices])

    def backend(self, usb, location=RIG):
        return fm1_usb.LocatedBackend(location, cm=usb, rtmidi=usb.rtmidi(), delay=0)

    def run_rig(self, usb, *extra):
        buf = io.StringIO()
        code = fi.main([self.pkg, "--rig", "--yes", *extra], backend=self.backend(usb), out=buf)
        return code, buf.getvalue()


class RigPin(RigFakes, unittest.TestCase):
    def test_only_the_ports_at_the_location_are_seen(self):
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        be = self.backend(usb)
        self.assertEqual(be.input_names(), ["Matryoshka"])
        link = be.open("Matryoshka", "Matryoshka")
        link.send(fi.HS_QUERY)
        self.assertEqual(usb.sent, [(RIG, fi.HS_QUERY)])
        self.assertEqual(fi.parse_identity(link.read(0.1)).text, "FM-1_7000000")
        self.assertEqual(self.backend(usb, 0x01200000).input_names(), [])

    def test_the_rig_beside_the_owners_fm1(self):
        """the owner's FM-1 comes first in CoreMIDI's order with the same name: nothing reaches it"""
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        code, out = self.run_rig(usb)
        self.assertEqual(code, 0, out)
        self.assertEqual(self.installed, [(RIG, "FM-1_7000000")])
        self.assertFalse([p for loc, p in usb.sent if loc != RIG])
        self.assertIn(fm1_usb.location_text(RIG), out)

    def test_instrument_bank_refused_even_with_force(self):
        for suffix, blocked in (([64, 1], False), ([64, 1, 2], False), ([64, 1, 1], True), ([64, 1, 3, 0], True)):
            with self.subTest(suffix=suffix):
                self.installed = []
                usb = self.usb((RIG, "FM-1_7000000", MARK))
                usb.devices[0]["info"] = bank_info(84, 48) + bytes(suffix)
                with redirect_stderr(io.StringIO()) as errors:
                    code, out = self.run_rig(usb, "--force", "--no-factory")
                if blocked:
                    self.assertEqual(code, fi.EXIT["bank"], out)
                    self.assertIn("patch slots alone", errors.getvalue())
                    self.assertEqual(self.installed, [])
                    self.assertNotIn(fi.UPGRADE, [p for _, p in usb.sent])
                else:
                    self.assertEqual(code, 0, out)
                    self.assertEqual(self.installed, [(RIG, "FM-1_7000000")])

    def test_no_install_without_info_even_with_force(self):
        # A narrow package requires checking for large patches even with --force.
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.pkg = os.path.join(folder.name, "matryoshka.fwsc")
        classic_package(self.pkg, "FM-1_7014400")
        for identity in ("FM-1_7000000", "FM-1_7014400"):
            with self.subTest(identity=identity):
                usb = self.usb((RIG, identity, MARK))
                usb.devices[0]["silent"] = True     # identity and rig mark still answer
                code, out = self.run_rig(usb, "--force")
                self.assertEqual(code, fi.EXIT["bank"], out)
                self.assertEqual(self.installed, [])
                self.assertNotIn(fi.UPGRADE, [p for _, p in usb.sent])

    def test_another_fm1_in_the_rigs_socket_is_refused(self):
        for mark in (None, [1, 2, 3, 4]):
            self.installed = []
            usb = self.usb((OWNER, "FM-1_7011000", MARK), (RIG, "FM-1_7011000", mark))
            self.assertEqual(self.run_rig(usb)[0], 9, mark)
            self.assertEqual(self.installed, [])

    def test_a_rig_in_update_mode_is_left_for_a_person(self):
        usb = self.usb((RIG, "ota-FM-1_700", None))
        self.assertEqual(self.run_rig(usb)[0], 9)
        self.assertEqual(self.installed, [])

    def test_factory_content_follows_unless_no_factory(self):
        """#915: after a Matryoshka install the factory content goes in over the editor link, at the same location;
        --no-factory leaves it out and says so"""
        import io
        calls = []
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        buf = io.StringIO()
        code = fi.main([self.pkg, "--rig", "--yes"], backend=self.backend(usb), out=buf,
                       factory=lambda a, out: calls.append(a.location))
        self.assertEqual(code, 0, buf.getvalue())
        self.assertEqual(calls, [f"{RIG:#010x}"])
        buf = io.StringIO()
        code = fi.main([self.pkg, "--rig", "--yes", "--no-factory"], backend=self.backend(usb), out=buf,
                       factory=lambda a, out: calls.append(a.location))
        self.assertEqual((code, len(calls)), (0, 1))
        self.assertIn("--no-factory", buf.getvalue())

    def test_screen_font_follows_always_and_matches_the_package(self):
        """#602: after a Matryoshka install its screen font goes in over the editor link, --no-factory or not: the image
        beside the package when its sidecar names that font; a sidecar naming a font no image here has is refused before
        anything reaches the FM-1"""
        import io
        import shutil
        import tempfile
        with open(fi.FONT_BIN, "rb") as f:
            font = f.read()
        fid = f"{fi.font_image_id(font):08x}"
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        pkg = os.path.join(d, "matryoshka.fwsc")
        shutil.copy(OURS, pkg)
        with open(os.path.join(d, "matryoshka-font.bin"), "wb") as f:
            f.write(font)
        with open(os.path.join(d, "matryoshka.json"), "w") as f:
            json.dump({**fi.package_meta(OURS), "font": fid}, f)
        steps = []
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        buf = io.StringIO()
        code = fi.main([pkg, "--rig", "--yes", "--no-factory"], backend=self.backend(usb), out=buf,
                       factory=lambda a, out: steps.append("factory"),
                       font_step=lambda a, out, img: steps.append((a.location, img[0], fi.font_image_id(img[1]))))
        self.assertEqual(code, 0, buf.getvalue())
        self.assertEqual(steps, [(f"{RIG:#010x}", os.path.join(d, "matryoshka-font.bin"), int(fid, 16))])
        with open(os.path.join(d, "matryoshka.json"), "w") as f:
            json.dump({**fi.package_meta(OURS), "font": "0badf00d"}, f)
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        buf = io.StringIO()
        code = fi.main([pkg, "--rig", "--yes"], backend=self.backend(usb), out=buf,
                       font_step=lambda a, out, img: steps.append("font"))
        self.assertEqual((code, len(steps)), (fi.EXIT["nofont"], 1))
        self.assertFalse(usb.sent)
        self.assertEqual(self.installed, [(RIG, "FM-1_7000000")])   # (only the first install)

    def test_package_font_id_hex_or_number(self):
        # the release sidecar names the font as hex, the web bundle's matryoshka.json (sync-firmware.mjs) as a number
        import shutil
        import tempfile
        with open(fi.CLASSIC_FONT_BIN, "rb") as f:
            font = f.read()
        fid = fi.font_image_id(font)
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        pkg = os.path.join(d, "matryoshka.fwsc")
        beside = os.path.join(d, "matryoshka-font.bin")
        with open(beside, "wb") as f:
            f.write(font)
        for named in (f"{fid:08x}", f"{fid:08X}", fid):
            with open(os.path.join(d, "matryoshka.json"), "w") as f:
                json.dump({"font": named}, f)
            self.assertEqual(fi.package_font(pkg, fi.package_meta(pkg), 10), (beside, font), named)
        for wrong in ("0badf00d", 0x0badf00d, "nope", "0x528f19", 1 << 32, -1, True, [fid]):
            with open(os.path.join(d, "matryoshka.json"), "w") as f:
                json.dump({"font": wrong}, f)
            with self.assertRaises(fi.InstallError, msg=repr(wrong)):
                fi.package_font(pkg, fi.package_meta(pkg), 10)

    def test_nothing_at_the_location(self):
        usb = self.usb((OWNER, "FM-1_7011000", MARK))
        self.assertEqual(self.run_rig(usb)[0], 3)
        self.assertFalse(usb.sent)

    def test_without_a_recorded_location_it_refuses(self):
        with open(self.rig_file, "w") as f:
            json.dump({"values": MARK}, f)
        usb = self.usb((RIG, "FM-1_7000000", MARK))
        self.assertEqual(self.run_rig(usb)[0], 2)
        self.assertFalse(usb.sent)

    def test_ports_that_change_during_the_open_are_refused(self):
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        be = self.backend(usb)
        real = usb.endpoints
        calls = []

        def shifting(kind):
            calls.append(kind)
            return real(kind) if len(calls) < 2 else list(reversed(real(kind)))
        usb.endpoints = shifting
        with self.assertRaises(OSError):
            be.open("Matryoshka", "Matryoshka")

    def test_dry_run_checks_everything_and_sends_only_reads(self):
        """--rig --dry-run: the right rig is named and nothing is installed; the wrong FM-1 in the rig's socket is refused
        as without it; only the identity handshake and reads of the mark and bank may go out"""
        reads = lambda usb: all(p == fi.HS_QUERY or p[4] in (fm1_usb.C_PRESET_GET, fi.C_HELLO, fi.C_SLOT_INFO) for _, p in usb.sent)
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        code, out = self.run_rig(usb, "--dry-run")
        self.assertEqual(code, 0, out)
        self.assertIn("FM-1_7000000", out)
        self.assertIn(fm1_usb.location_text(RIG), out)
        self.assertEqual(self.installed, [])
        self.assertTrue(usb.sent and reads(usb) and all(loc == RIG for loc, _ in usb.sent))
        usb = self.usb((OWNER, "FM-1_7011000", MARK), (RIG, "FM-1_7011000", None))   # (the owner's FM-1 in the rig's socket)
        self.assertEqual(self.run_rig(usb, "--dry-run")[0], 9)
        self.assertEqual(self.installed, [])
        self.assertTrue(reads(usb))

    def test_dry_run_never_reaches_install(self):
        """--dry-run returns before Updater.install, with no stand-in for it"""
        fi.Updater.install = self.old_install
        usb = self.usb((RIG, "FM-1_7000000", MARK))
        code, out = self.run_rig(usb, "--dry-run")
        self.assertEqual(code, 0, out)
        self.assertNotIn(fi.UPGRADE, [p for _, p in usb.sent])

    def test_mark_frames(self):
        self.assertEqual(fm1_usb.parse_preset_data(preset_data(MARK)), MARK)
        self.assertEqual(fm1_usb.parse_preset_data(preset_data(None)), [])
        self.assertIsNone(fm1_usb.parse_preset_data(identity_packet("FM-1_7000000")))
        self.assertEqual(fm1_usb.parse_location("1130000"), RIG)
        self.assertEqual(fm1_usb.location_text(RIG), "0x01130000")


class EditorSteps(RigFakes, unittest.TestCase):
    """the font and the factory steps after the write share one editor link, closed at the end, also when a step stops
    the run: the 1.38 rig install hung for good opening the factory step's link while the font step's still took packets
    (m1_link.py Link.close). tools/m1_link.py stood in for, so no mido is needed"""

    def setUp(self):
        super().setUp()
        import types
        fi.DELAY.update(settle=0.01)
        self.links = []
        test = self

        class Link:
            def __init__(self, location=None, backend=None, port=None):
                self.location, self.port, self.closed = location, port, False
                test.links.append(self)

            def close(self):
                self.closed = True

        def live(link):
            self.assertFalse(link.closed)
            return link

        fake = types.ModuleType("m1_link")
        fake.Link, fake.FACTORY_BIN = Link, fi.FONT_BIN
        fake.font_info = lambda link: live(link) and {"valid": True, "writing": False, "id": 1}
        fake.font_info_text = fake.factory_info_text = lambda i: "ok"
        fake.has_factory = lambda link: bool(live(link))
        fake.factory_install = lambda link, img, log: live(link) and self.factory(link)
        self.factory = lambda link: {}
        self.old_mod = sys.modules.get("m1_link")
        sys.modules["m1_link"] = fake

    def tearDown(self):
        if self.old_mod is None:
            sys.modules.pop("m1_link", None)
        else:
            sys.modules["m1_link"] = self.old_mod
        super().tearDown()

    def install(self):
        import io
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        buf = io.StringIO()
        code = fi.main([self.pkg, "--rig", "--yes"], backend=self.backend(usb), out=buf,
                       font_step=fi.install_font, factory=fi.install_factory)
        return code, buf.getvalue()

    def test_one_link_for_both_steps_closed_at_the_end(self):
        code, out = self.install()
        self.assertEqual(code, 0, out)
        self.assertIn("factory content: installing", out)
        self.assertEqual([(k.location, k.closed) for k in self.links], [(RIG, True)])

    def test_closed_when_a_step_stops_the_run(self):
        def stop(link):
            sys.exit("no answer from the FM-1 to command 0x3f")
        self.factory = stop
        with self.assertRaises(SystemExit):
            self.install()
        self.assertEqual([(k.location, k.closed) for k in self.links], [(RIG, True)])


try:
    import mido  # noqa: F401  (tools/m1_link.py needs it; build/venv has it, CI's Python may not)
    import m1_link
except (ImportError, SystemExit):
    m1_link = None


@unittest.skipUnless(m1_link, "needs mido (build/venv/bin/python)")
class M1LinkRig(RigFakes, unittest.TestCase):
    """#771: tools/m1_link.py (and the rig scripts on it) reach the rig by its USB location and mark, never the owner's
    FM-1 of the same name"""

    def setUp(self):
        super().setUp()
        self.old_m1, m1_link.RIG_FILE = m1_link.RIG_FILE, self.rig_file

    def tearDown(self):
        m1_link.RIG_FILE = self.old_m1
        super().tearDown()

    def rig_link(self, usb):
        return m1_link.rig_link(backend=lambda loc: self.backend(usb, loc))

    def test_the_rig_beside_the_owners_fm1(self):
        """the owner's FM-1 first in CoreMIDI's order, the same name: only the rig hears anything"""
        usb = self.usb((OWNER, "FM-1_7011000", None), (RIG, "FM-1_7000000", MARK))
        link = self.rig_link(usb)
        link.out.send(m1_link.frame(fm1_usb.C_PRESET_GET, list(fm1_usb.RIG_STRUCTURE.to_bytes(4, "little")
                                                              + fm1_usb.RIG_PRESET.encode().ljust(16, b"\0"))))
        got = [m for m in link.inp.iter_pending() if m.type == "sysex"]
        self.assertTrue(got, "the rig's answer comes back through the link")
        self.assertFalse([p for loc, p in usb.sent if loc != RIG])

    def test_another_mark_or_none_is_refused_and_nothing_else_sent(self):
        for mark in (None, [1, 2, 3, 4]):
            usb = self.usb((OWNER, "FM-1_7011000", MARK), (RIG, "FM-1_7011000", mark))
            with self.assertRaises(SystemExit) as e:
                self.rig_link(usb)
            self.assertIn(fm1_usb.location_text(RIG), str(e.exception.code))
            self.assertFalse([p for loc, p in usb.sent if loc != RIG])
            self.assertTrue(all(p[4] == fm1_usb.C_PRESET_GET for loc, p in usb.sent), "only the mark's read")

    def test_without_a_recorded_location_it_refuses(self):
        with open(self.rig_file, "w") as f:
            json.dump({"values": MARK}, f)
        usb = self.usb((RIG, "FM-1_7000000", MARK))
        with self.assertRaises(SystemExit):
            self.rig_link(usb)
        self.assertFalse(usb.sent)

    def test_by_name_refuses_two_fm1s(self):
        old = m1_link.fm1s_connected
        m1_link.fm1s_connected = lambda: 2
        try:
            with self.assertRaises(SystemExit) as e:
                m1_link.Link()
            self.assertNotIn(e.exception.code, (None, 0))
        finally:
            m1_link.fm1s_connected = old


class CloseWhileInput(unittest.TestCase):
    """1.27.0's rig: a refused install hung for good in older_check's link close. A packet's callback was waiting for the
    GIL while close_port, keeping the GIL, waited in MIDIPortDispose for that callback. Modelled here: `gil` held by the
    test except in time.sleep, close_port waiting (1 s at most) for the delivery under way, which (as python-rtmidi's
    C++ side) points at the (function, data) pair that cancel_callback drops: freed before the delivery runs, the rig
    crashed (SIGSEGV). RtLink and m1_link's input let the delivery finish, the pair alive, before they close"""

    def setUp(self):
        import threading
        self.gil, self.delivered, self.waiting = threading.Lock(), threading.Event(), threading.Event()
        self.deadlock = self.freed = self.crashed = False
        self.gil.acquire()
        self.old_sleep = fm1_usb.time.sleep
        real = self.old_sleep

        def sleep(s):           # (as Python's sleep: the GIL let go while it sleeps)
            self.gil.release()
            real(s)
            self.gil.acquire()
        fm1_usb.time.sleep = sleep

    def tearDown(self):
        fm1_usb.time.sleep = self.old_sleep
        self.gil.release()

    def port(self):
        import threading
        test = self

        class Data:
            def __del__(self):
                test.freed = True

        class MidiIn:
            __slots__ = ("pair",)  # (the pair a direct referent, as python-rtmidi's _callback)

            def __init__(self):
                self.pair = None

            def ignore_types(self, **k):
                pass

            def set_callback(self, cb):
                self.pair = (cb, Data())
                # (a packet's delivery under way: CoreMIDI's thread waits for the GIL to run the callback)
                threading.Thread(target=self.deliver, args=(cb,), daemon=True).start()
                test.waiting.wait(1.0)

            def deliver(self, cb):
                test.waiting.set()
                with test.gil:
                    if test.freed:
                        test.crashed = True
                    else:
                        cb(([0xF0, 0x7D, 0xF7], 0.0), None)
                test.delivered.set()

            def cancel_callback(self):
                self.pair = None

            def close_port(self):
                if not test.delivered.wait(1.0):
                    test.deadlock = True

        return MidiIn()

    def closed(self):
        self.assertFalse(self.deadlock, "close_port waited on a callback that waited for the GIL")
        self.assertFalse(self.crashed, "the delivery under way ran on a freed callback pair")

    def test_rtlink_close_lets_a_waiting_callback_finish(self):
        out = type("Out", (), {"close_port": lambda self: None})()
        fm1_usb.RtLink(None, "rig", self.port(), out).close()
        self.closed()

    @unittest.skipUnless(m1_link, "needs mido (build/venv/bin/python)")
    def test_m1_link_input_close_lets_a_waiting_callback_finish(self):
        m1_link._RtIn(self.port()).close()
        self.closed()


class ControlsImages(RigFakes, unittest.TestCase):
    """D-194, D-1962: without a PACKAGE the bundled image of --controls or of the default rule goes on, with the factory
    region its sidecar names; a PACKAGE of the other layout than --controls is refused before anything is sent"""
    def setUp(self):
        super().setUp()
        import shutil
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        shutil.copy(fi.FONT_BIN, self.d)
        for stem, lay, fact in (("matryoshka", "modern", "matryoshka-factory.bin"),
                                ("matryoshka-legacy", "legacy", "matryoshka-factory-legacy.bin"),
                                ("matryoshka-modern146", "modern146", "matryoshka-factory-modern146.bin")):
            shutil.copy(OURS, os.path.join(self.d, stem + ".fwsc"))
            with open(os.path.join(self.d, stem + ".json"), "w") as f:
                json.dump({**fi.package_meta(OURS), "layout": lay, "factory": fact}, f)
            with open(os.path.join(self.d, fact), "wb") as f:
                f.write(lay.encode())
        self.old_bundle, fi.BUNDLE = fi.BUNDLE, self.d

    def tearDown(self):
        fi.BUNDLE = self.old_bundle
        super().tearDown()

    def install(self, identity, *args):
        import io
        usb = self.usb((RIG, identity, MARK))
        buf, got = io.StringIO(), []

        def factory(a, out):
            if not a.factory_bin:
                got.append("today's")
                return
            with open(a.factory_bin) as f:
                got.append(f.read())

        code = fi.main([*args, "--rig", "--yes"], backend=self.backend(usb), out=buf, factory=factory,
                       font_step=lambda a, out, img: None)
        return code, buf.getvalue(), got

    def test_the_default_rule_picks_the_image_and_its_factory_region(self):
        code, out, got = self.install("FM-1_7014400")
        self.assertEqual((code, got), (0, ["legacy"]), out)
        self.assertIn("matryoshka-legacy.fwsc", out)
        code, out, got = self.install("FM-1_7014400", "--controls", "new")
        self.assertEqual((code, got), (0, ["modern"]), out)
        self.assertIn(os.path.join(self.d, "matryoshka.fwsc"), out)

    def test_modern146_is_explicit_and_uses_the_shared_font_and_its_own_factory(self):
        pkg = os.path.join(self.d, "matryoshka-modern146.fwsc")
        side = fi.package_meta(pkg)
        del side["factory"]  # the editor's sidecars can omit this field
        with open(os.path.splitext(pkg)[0] + ".json", "w") as f:
            json.dump(side, f)
        code, out, got = self.install("FM-1_015")
        self.assertEqual((code, got), (fi.EXIT["otherloader"], []), out)
        self.assertIn(os.path.join(self.d, "matryoshka.fwsc"), out)
        code, out, got = self.install("FM-1_7014601", "--controls", "new")
        self.assertEqual((code, got), (0, ["modern"]), out)
        code, out, got = self.install("FM-1_7014601", "--controls", "modern146")
        self.assertEqual((code, got), (0, ["modern146"]), out)
        self.assertIn(pkg, out)
        self.assertIn(os.path.join(self.d, "matryoshka-font.bin"), out)

    def test_modern146_never_falls_back_to_modern(self):
        pkg = os.path.join(self.d, "matryoshka-modern146.fwsc")
        code, out, got = self.install("FM-1_7014601", pkg, "--controls", "new")
        self.assertEqual((code, got, self.installed), (fi.EXIT["usage"], [], []), out)
        side = fi.package_meta(pkg)
        for mismatch in (dict(factory="matryoshka-factory.bin"), dict(sha256="stale"), dict(layout="unknown")):
            with open(os.path.splitext(pkg)[0] + ".json", "w") as f:
                json.dump({**side, **mismatch}, f)
            code, out, got = self.install("FM-1_7014601", pkg)
            self.assertEqual((code, got, self.installed), (fi.EXIT["badpkg"], [], []), out)
        code, out, got = self.install("FM-1_7014601", "--controls", "modern146")
        self.assertEqual((code, got, self.installed), (fi.EXIT["usage"], [], []), out)

    def test_a_package_of_the_other_layout_is_refused(self):
        code, out, got = self.install("FM-1_7014400", os.path.join(self.d, "matryoshka.fwsc"), "--controls", "legacy")
        self.assertEqual((code, got, self.installed), (fi.EXIT["usage"], [], []))
        code, out, got = self.install("FM-1_7014400", os.path.join(self.d, "matryoshka-legacy.fwsc"))
        self.assertEqual((code, got), (0, ["legacy"]), out)

    def test_a_release_from_before_the_two_images_is_the_legacy_one(self):
        os.remove(os.path.join(self.d, "matryoshka-legacy.fwsc"))
        classic_package(os.path.join(self.d, "matryoshka.fwsc"), "FM-1_7014400")
        with open(os.path.join(self.d, "matryoshka.json"), "w") as f:
            json.dump({"version": "v1.44.0"}, f)                    # (1.44.0's sidecar: no layout)
        code, out, got = self.install("FM-1_7014400")
        self.assertEqual((code, got), (0, ["today's"]), out)            # (its factory region: today's, as before)
        self.assertIn(os.path.join(self.d, "matryoshka.fwsc"), out)
        code, out, got = self.install("FM-1_015")                    # (stock: the new layout, not bundled here)
        self.assertEqual((code, self.installed[-1:]), (fi.EXIT["usage"], [(RIG, "FM-1_7014400")]))

    def test_a_missing_image_is_refused(self):
        os.remove(os.path.join(self.d, "matryoshka-legacy.fwsc"))
        code, out, got = self.install("FM-1_7014400")
        self.assertEqual((code, got, self.installed), (fi.EXIT["usage"], [], []))


if __name__ == "__main__":
    unittest.main()
