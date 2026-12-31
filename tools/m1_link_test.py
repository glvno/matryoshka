#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 morgulbrut
"""tools/m1_link.py's bank commands against a fake FM-1 (no device, no mido needed): #955, they walk the slots the FM-1's
INFO reports (60 with the pattern store on), as proto.c answers S_RANGE past them. #950: fpubench reads the CPU
benchmark's DIAG pages (firmware/src/bench.c bench_diag) as they are laid out."""
import os
import re
import sys
import types
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import mido  # noqa: F401
except ImportError:
    stub = sys.modules["mido"] = types.ModuleType("mido")
    stub.Message = lambda kind, data: types.SimpleNamespace(type=kind, data=list(data))
import m1_link  # noqa: E402

S_RANGE = 1


class FakeFM1:
    """answers HELLO, SLOT_INFO and SLOT_ERASE as firmware/src/proto.c does, for a bank of `slots` (None: INFO without
    byte 15, firmware before the pattern store)"""

    def __init__(self, slots, used=(), instruments=False):
        self.slots, self.used, self.erased, self.named = slots, set(used), [], {}
        self.instruments = instruments

    def bank(self):
        return self.slots or 64

    def ask(self, msg, want, tries=3, wait=0.8):
        cmd, d = msg.data[3], m1_link.unpack7(msg.data[4:])
        if cmd == 0x01:
            info = [5, 32, 64, 1, 2, 0, 0, 0, 0, 1, 17, 0, 0, 0, 0]
            if self.instruments:
                return info + [self.slots] + [0] * 19 + [1]
            return info + [self.slots] if self.slots else info
        if cmd == 0x15:
            if d[0] >= self.bank():
                sys.exit(f"no answer from the FM-1 to command {cmd:#04x}")
            name = list(b"Monolith D".ljust(20, b"\0"))
            return [d[0], int(d[0] in self.used), 100, 0, *name]
        if cmd in (0x10, 0x13):                 # PATCH_CHUNK; SLOT_WRITE: slot, name[20], len, CRC
            if cmd == 0x13:
                self.named[d[0]] = bytes(d[1:21]).rstrip(b"\0").decode()
            return [0x40, cmd, 0, 0]
        if cmd == 0x14:
            if d[0] >= self.bank():
                return [0x40, cmd, S_RANGE, 0]
            self.erased.append(d[0])
            return [0x40, cmd, 0, 0]
        raise AssertionError(f"unexpected command {cmd:#04x}")

    def ack(self, msg, cmd, wait=0.8, tries=3):
        p = self.ask(msg, (0x40, cmd))
        if p[2]:
            sys.exit(f"FM-1: bad offset or size (aux {p[3]})")


class FontInstall(unittest.TestCase):
    def setUp(self):
        import fm1_install
        self.images = []
        for path in (fm1_install.CLASSIC_FONT_BIN, fm1_install.FONT_BIN):
            with open(path, "rb") as f:
                self.images.append(f.read())
        self.commands = []

    def ask(self, msg, want, wait=0.8):
        if msg.data[3] == 0x01:
            return bytes(20) + bytes([1]) + self.img[12:16]
        sector = want[1]
        self.commands.append(("sum", sector))
        return bytes([sector, 1]) + m1_link.sector_sum(self.img, sector).to_bytes(2, "little")

    def ack(self, msg, cmd, wait):
        self.commands.append(("ack", m1_link.unpack7(msg.data[4:])[0]))

    def test_resume_uses_only_the_running_firmwares_sectors(self):
        for self.img, count in zip(self.images, (10, 6)):
            self.commands.clear()
            m1_link.font_install(self)
            self.assertEqual(self.commands, [("ack", 1), *(("sum", s) for s in range(count)), ("ack", 4)])

    def test_no_matching_local_font_never_erases_the_header(self):
        self.img = bytearray(self.images[1])
        self.img[12] ^= 1
        with self.assertRaisesRegex(SystemExit, "no local screen font matches"):
            m1_link.font_install(self)
        self.assertFalse(self.commands)

    def test_mismatch_or_damaged_font_never_erases_the_header(self):
        self.img = self.images[1]
        for offset in (5, 8, 16, -1):
            damaged = bytearray(self.img)
            damaged[offset] ^= 1
            with self.assertRaises(SystemExit):
                m1_link.font_install(self, damaged)
        with self.assertRaises(SystemExit):
            m1_link.font_install(self, self.images[0])
        self.assertFalse(self.commands)


class ModuleCapacity(unittest.TestCase):
    def test_info_requires_the_complete_wide_limit_and_format(self):
        from contextlib import redirect_stdout
        from io import StringIO
        from unittest.mock import patch
        for version, size, expected in [(83, 35, 254), (84, 33, 254), (84, 34, 254), (84, 35, 320)]:
            with self.subTest(version=version, size=size), patch.object(sys, "argv", ["m1_link", "info"]), \
                    patch.object(m1_link, "link_from_args") as link, redirect_stdout(StringIO()) as out:
                info = bytearray(35)
                info[1], info[8] = 254, version
                info[29:] = bytes([0, 30, 0, 2, 64, 1])
                link.return_value.ask.return_value = info[:size]
                m1_link.main()
                self.assertIn(f"max modules {expected}, max cables 512, max patch bytes 7680", out.getvalue())


class Bank(unittest.TestCase):
    def run_bank(self, fm1, *a, answer="y"):
        out, asked = [], []
        m1_link.bank_command(fm1, list(a), ask=lambda q: asked.append(q) or answer, out=out.append)
        return out, asked

    def test_info_walks_the_60_slots(self):
        out, _ = self.run_bank(FakeFM1(60, used=(0, 59)), "bank-info")
        self.assertEqual(out[-1], "2 of 60 slots used")
        self.assertTrue(out[1].startswith("slot 60  Monolith D"))

    def test_info_without_byte_15_is_64(self):
        out, _ = self.run_bank(FakeFM1(None), "bank-info")
        self.assertTrue(out[-1].startswith("0 of 64 slots used"))

    def test_clear_asks_then_erases_the_60(self):
        fm1 = FakeFM1(60)
        out, asked = self.run_bank(fm1, "bank-clear")
        self.assertIn("60 slots", asked[0])
        self.assertEqual(fm1.erased, list(range(60)))
        self.assertEqual(out, ["bank emptied"])

    def test_clear_refused_erases_nothing(self):
        fm1 = FakeFM1(60)
        out, _ = self.run_bank(fm1, "bank-clear", answer="")
        self.assertEqual(fm1.erased, [])
        self.assertEqual(out, ["bank left as it is"])

    def test_clear_yes_skips_the_question(self):
        fm1 = FakeFM1(60)
        _, asked = self.run_bank(fm1, "bank-clear", "--yes")
        self.assertEqual(asked, [])
        self.assertEqual(len(fm1.erased), 60)

    def test_instrument_bank_can_be_listed_but_not_changed(self):
        from unittest.mock import patch
        fm1 = FakeFM1(48, used=(0,), instruments=True)
        out, _ = self.run_bank(fm1, "bank-info")
        self.assertIn("1 of 48 slots used", out)
        for args in (["bank"], ["bank-clear", "--yes"], ["store"]):
            with self.subTest(args=args), patch.object(sys, "argv", ["m1_link", *args]), \
                    patch.object(m1_link, "link_from_args", return_value=fm1), \
                    self.assertRaisesRegex(SystemExit, "backs up and restores instruments"):
                m1_link.main()
        with self.assertRaisesRegex(SystemExit, "backs up and restores instruments"):
            m1_link.factory_install(fm1, b"MFC1" + bytes(m1_link.FACTORY_HDR - 4))
        self.assertEqual(fm1.erased, [])
        self.assertEqual(fm1.named, {})

    def test_bank_writes_the_names_factory_reset_writes(self):
        # #1439: firmware/src/presets.h's PRESET_LIST names ("ORACLE V"), the ones factory.c's tier hands main.c
        # factory_bank, not the comments' ("Oracle V"): D-887 matches bank records by name
        src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "src", "presets.h")).read()
        firmware = re.findall(r'\{"([^"]*)", PRESET_\d+, sizeof PRESET_\d+, \d+\}', src)
        fm1 = FakeFM1(60)
        self.run_bank(fm1, "bank")
        self.assertEqual([fm1.named[s] for s in sorted(fm1.named)], firmware[:32])
        self.assertIn("ORACLE V", fm1.named.values())


class Factory(unittest.TestCase):
    def test_factory_commands_follow_feature_bit_26(self):
        class Info:
            def __init__(self, byte14):
                self.byte14 = byte14

            def ask(self, msg, want, tries=3, wait=0.8):
                return [5, 32, 64, 1, 2, 0, 0, 0, 0, 1, 17, 0, 0, 0, self.byte14, 60]
        self.assertFalse(m1_link.has_factory(Info(0x02)))  # 1.17.0: the pattern store (bit 25), no factory region
        self.assertTrue(m1_link.has_factory(Info(0x06)))   # bit 26: the factory region's commands


class FpuBench(unittest.TestCase):
    class Bench:
        """DIAG pages 178.. as bench.c bench_diag answers them: two kernels, the clock probe at 384 MHz (16 cycles a tick)"""
        KERNELS = [("loop ld+add", 1, 240, 300, 7), ("f add x8", 8, 1264, 1900, 0x3F000000)]

        def __init__(self):
            self.waits = {}

        def ask(self, msg, want, tries=3, wait=0.8):
            cmd, d = msg.data[3], m1_link.unpack7(msg.data[4:])
            assert cmd == 0x2B
            page = d[0]
            self.waits[page] = (tries, wait)
            le = lambda *w: [b for x in w for b in x.to_bytes(4, "little")]
            if page == 178:   # version, kernels, FPU, frames, runs, 16384 adds, 49152 adds (2048 ticks: 16 a tick), PLL
                return [page, *le(1, len(self.KERNELS), 1, 128, 8, 1000, 1000 + 2048, 0x123)]
            name, ops, lo, hi, res = self.KERNELS[page - 179]
            return [page, *le(lo, hi, res), ops, *list(name.encode().ljust(19, b"\0"))]

    def test_reads_the_build_and_each_kernel(self):
        fm1 = self.Bench()
        r = m1_link.fpubench_read(fm1)
        self.assertEqual(fm1.waits[178], (1, 30.0))           # the run takes about a second: asked once, waited for
        self.assertEqual((r["fpu"], r["frames"], r["runs"]), (1, 128, 8))
        self.assertEqual(r["cycles_per_tick"] * 24, 384)
        self.assertEqual([k["name"] for k in r["kernels"]], ["loop ld+add", "f add x8"])
        self.assertEqual(r["kernels"][1]["ops"], 8)
        self.assertEqual(r["kernels"][1]["result_f32"], 0.5)

    def test_prints_cycles_per_sample_less_the_loop(self):
        out = []
        m1_link.print_fpubench(m1_link.fpubench_read(self.Bench()), out=out.append)
        self.assertIn("build: FPU; CPU 384 MHz", out[0])
        loop, fadd = out[2].split(), out[3].split()
        self.assertEqual(loop[2], "30.0")                        # 240 ticks x 16 / 128
        self.assertEqual(fadd[3:6], ["158.0", "128.0", "16.0"])  # less the loop: 128 cycles, 16 per add



class Palette(unittest.TestCase):
    """#1196: the palette's link vectors (firmware/test/palette_test.c, web/src/protocol.test.ts assert the same bytes)"""
    V1 = bytes.fromhex("00024D4F4E4F4C49544820440000000000000000000001007856341278563412055741524D31")
    V2 = bytes.fromhex("1000383038204B4954" + "00" * 14)

    def test_vectors(self):
        self.assertEqual(m1_link.crc16(b"123456789"), 0x29B1)
        self.assertEqual((len(self.V1), m1_link.crc16(self.V1)), (38, 0x9B74))
        self.assertEqual((len(self.V2), m1_link.crc16(self.V2)), (23, 0x3659))
        self.assertEqual(m1_link.palette_entry(list(self.V1)), (0, 2, "MONOLITH D", [(0, 0x12345678, 0x12345678, "WARM1")]))
        self.assertEqual(m1_link.palette_entry(list(self.V2)), (16, 0, "808 KIT", []))

    def test_scene(self):
        """#1481: V1 made the scene DROP is the shared scene vector (52 bytes, 0xE0F8); DIAG 202's words as text"""
        s = bytes(m1_link.palette_scene(list(self.V1), "drop"))
        self.assertEqual((len(s), m1_link.crc16(s)), (52, 0xE0F8))
        self.assertEqual(m1_link.palette_entry(list(s))[3][1], (0xFF, 0x314E4353, 0, "DROP"))
        self.assertEqual(m1_link.palette_scene(list(self.V1) + [0, 0, 0x61, 0], "x", True)[38:], [0xFF, 0x53, 0x43, 0x4E, 0x31, 1, 0, 0, 0, 1, 0x58, 0, 0, 0x61, 0])
        with self.assertRaises(ValueError):
            m1_link.palette_scene(list(self.V2), "none")
        t = m1_link.palette_timing([0xFFFFFFFF, 96, 2, 1, 384, 100, 850, 1 | 6 << 8 | 1 << 16 | 3 << 24])
        self.assertIn("run tick -1", t[0])
        self.assertIn("bar line 384, 100 samples ahead of it at the pass, heard 850 us into it over 1 audio halves, the whole pass 3 halves, 6 devices loaded, 1 left out; 1 scenes", t[1])

    def test_now(self):
        p = [1, 0, 0xFF, 1, 7, 0] + [0] * 27 * 8
        p[6:6 + 27] = [1, 16, 0, 0x59, 0x36, 0x4B, 0x0E, *b"808 KIT", *[0] * 13]
        cur, nxt, edited, seq, rows = m1_link.palette_now(p)
        self.assertEqual((cur, nxt, edited, seq), (0, 0xFF, 1, 7))
        self.assertEqual(rows[0], (1, 16, 0, 0x3659, 3659, "808 KIT"))
        self.assertEqual(rows[1][0], 0)


class BusyAfterCommit(unittest.TestCase):
    """#1780: after a FACT_COMMIT that brings new content the FM-1's main loop brings the bank to it (main.c
    factory_installed) before it reads the link again; on the rig's full bank that outlasted Link.ask's three asks, and
    factory_install's caller exited 1 with the content installed. factory_install itself now reads FACT_INFO, asking
    for about 10 s. Here the FM-1 answers FACT_INFO from the fifth ask on, over Link.ask itself"""

    class Ports:
        def __init__(self, img, busy_asks):
            self.img, self.busy, self.pending, self.asks = img, busy_asks, [], 0

        def reply(self, cmd, payload):
            self.pending.append(types.SimpleNamespace(type="sysex", data=m1_link.PREFIX + [cmd] + m1_link.pack7(payload)))

        def send(self, msg):                    # (the output)
            cmd, d = msg.data[3], m1_link.unpack7(list(msg.data[4:]))
            if cmd == 0x01:
                self.reply(0x41, [0] * 35)
            elif cmd in (m1_link.C_FACT_BEGIN, m1_link.C_FACT_COMMIT):
                self.reply(0x40, [cmd, 0, 0, 0])
            elif cmd == m1_link.C_FACT_SUM:     # (every sector already there)
                s = m1_link.sector_sum(self.img, d[0])
                self.reply(m1_link.R_FACT_SUM, [d[0], 1, s & 0xFF, s >> 8])
            elif cmd == m1_link.C_FACT_INFO:
                self.asks += 1
                if self.asks == 1 or self.asks > self.busy + 1:
                    self.reply(m1_link.R_FACT_INFO, [1, 7, 7, 73] + [0] * 28)
            else:
                raise AssertionError(f"unexpected command {cmd:#04x}")

        def iter_pending(self):                 # (the input)
            while self.pending:
                yield self.pending.pop(0)

    def test_the_last_fact_info_waits_for_a_busy_fm1(self):
        img = b"MFC1" + bytes(m1_link.FACTORY_HDR - 4) + bytes(range(200))
        ports = self.Ports(img, busy_asks=4)
        link = m1_link.Link.__new__(m1_link.Link)
        link.inp = link.out = ports
        info = m1_link.factory_install(link, img)
        self.assertEqual((info["state"], info["layout"], ports.asks), (1, 7, 6))

    def test_mismatched_track_instruments_stop_before_erase(self):
        for tier, version in [(36, 37), (37, 36)]:
            payload = bytearray(32)
            payload[22] = tier
            link = types.SimpleNamespace(ask=lambda *args: payload)
            img = b"MFC1" + bytes([7, 83, version]) + bytes(m1_link.FACTORY_HDR - 7)
            with self.assertRaisesRegex(SystemExit, "nothing written"):
                m1_link.factory_install(link, img)


class ByPort(unittest.TestCase):
    """Link(port=NAME) (fm1_install.py --port, the emulator's `m1emu serve --name`): the one USB input and output whose
    names hold NAME, never a Bluetooth port of the same name (D-1379)"""

    def test_the_usb_port_not_its_bluetooth_twin(self):
        names = ["FM-1 (emu)", "Matryoshka 9F3F Bluetooth", "Matryoshka"]
        opened = []
        saved = {k: getattr(m1_link.mido, k, None) for k in ("get_input_names", "get_output_names", "open_input", "open_output")}
        m1_link.mido.get_input_names = m1_link.mido.get_output_names = lambda: names
        m1_link.mido.open_input = m1_link.mido.open_output = lambda n: opened.append(n) or types.SimpleNamespace(close=lambda: None)
        try:
            m1_link.Link(port="matryoshka")
            self.assertEqual(opened, ["Matryoshka", "Matryoshka"])
            with self.assertRaises(SystemExit):
                m1_link.Link(port="emu Fix143")
        finally:
            for k, v in saved.items():
                setattr(m1_link.mido, k, v)


class DiagPages(unittest.TestCase):
    def test_module_timer_reads_all_counters_across_page_gaps(self):
        for count in (254, 257, 320):
            with self.subTest(count=count):
                self.check_timer(count)

    def check_timer(self, count):
        from contextlib import redirect_stdout
        from io import StringIO
        from unittest.mock import patch

        pages = list(range(145, 177)) + list(range(203, 210)) + list(range(231, 256)) + list(range(48, 64))
        requested = []

        class Link:
            def ask(self, msg, want, **kwargs):
                page = m1_link.unpack7(msg.data[4:])[0]
                requested.append(page)
                if page == 144:
                    words = [10, count, 0, 254 if count == 254 else 320, 0, 0, 0, 0]
                else:
                    start = pages.index(page) * 4
                    words = [v for i in range(start, start + 4) for v in (1000 * (i + 1), 1000 * (i + 1001))]
                return [page, *b"".join(w.to_bytes(4, "little") for w in words)]

        output = StringIO()
        with patch.object(m1_link.time, "sleep"), redirect_stdout(output):
            m1_link.modtime(Link(), ["0"])
        self.assertEqual(requested, [144, 144, 144, *pages[:(count + 3) // 4]])
        rows = [line.split() for line in output.getvalue().splitlines()[2:-1]]
        self.assertEqual(rows, [[str(i), f"{i + 1}.0", f"{i + 1001}.0"] for i in range(count)])

    def test_module_timer_rejects_overflow_instead_of_printing_wrapped_times(self):
        from unittest.mock import patch

        with patch.object(m1_link.time, "sleep"), patch.object(m1_link, "diag_words", return_value=[10, 320, 0, 320, 1, 0, 0, 0]):
            with self.assertRaisesRegex(SystemExit, "overflow"):
                m1_link.modtime(None, ["0"])


if __name__ == "__main__":
    unittest.main()
