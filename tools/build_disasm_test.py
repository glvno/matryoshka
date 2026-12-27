#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/build.py's disassembly checks read the FPU's instructions (#979). No toolchain: the listings below are what
JieLi's objdump prints. LISTING is a part of the FPU benchmark build (firmware CI run 43928668815, artifact
matryoshka-fpu-measure, bench-fpu/matryoshka.dis, k_res_f_sub); AGAIN is what it prints for the same bytes with the FPU's
instructions replaced by nops (each instruction's text as the same listing prints those bytes elsewhere)."""
import struct
import tempfile
import unittest
from pathlib import Path

import build

LISTING = """\
k_res_f_sub:
 2052f08:    00 3a             \tr0 = [sp+104]
 2052f0a:    3f f5              <unknown instruction>
 2052f0c:    02 03             \trep 2 r2 {
 2052f0e:    01 20             \t\tr1 = [sp]
                               \t}
 2052f10:    3f e5              <unknown instruction>
 2052f12:    12 1b             \tr2 *= r1
 2052f14:    3f e5              <unknown instruction>
 2052f16:    40 31             \tr0 = 17
 2052f18:    83 35             \t[sp+84] = r3
 2052f1a:    01 3b             \tr1 = [sp+108]
 2052f1c:    3f e5              <unknown instruction>
 2052f1e:    12 13             \tr2 = b[r1++=r14] (u)
 2052f20:    3f f5              <unknown instruction>
 2052f22:    00 e1 00 22       \tr0 = r2 + 512
 2052f26:    3f e5              <unknown instruction>
 2052f28:    02 1b             \tr2 *= r0
 2052f2a:    3f e5              <unknown instruction>
 2052f2c:    a0 31             \t[sp+196] = r0
 2052f2e:    83 34             \t[sp+80] = r3
 2052f30:    00 3e             \tr0 = [sp+120]
 2052f32:    3f f5              <unknown instruction>
 2052f34:    02 17             \tr2 = r0.b0 (u)
"""

AGAIN = """\
k_res_f_sub:
 2052f08:    00 3a             \tr0 = [sp+104]
 2052f0a:    00 00             \tnop
 2052f0c:    00 00             \tnop
 2052f0e:    01 20             \tr1 = [sp]
 2052f10:    00 00             \tnop
 2052f12:    00 00             \tnop
 2052f14:    00 00             \tnop
 2052f16:    00 00             \tnop
 2052f18:    83 35             \t[sp+84] = r3
 2052f1a:    01 3b             \tr1 = [sp+108]
 2052f1c:    00 00             \tnop
 2052f1e:    00 00             \tnop
 2052f20:    00 00             \tnop
 2052f22:    00 00             \tnop
 2052f24:    00 22             \tr0 = [sp+8]
 2052f26:    00 00             \tnop
 2052f28:    00 00             \tnop
 2052f2a:    00 00             \tnop
 2052f2c:    00 00             \tnop
 2052f2e:    83 34             \t[sp+80] = r3
 2052f30:    00 3e             \tr0 = [sp+120]
 2052f32:    00 00             \tnop
 2052f34:    00 00             \tnop
"""

FPU = {   # what fm1-emu's fpu.rs makes of each: op = byte 2 & 15, a = byte 2 >> 4, d = byte 3 >> 4, b = byte 3 & 15
    0x2052F0A: ("3f f5 02 03", "r0 = r0 * r3 (f) #"),
    0x2052F10: ("3f e5 12 1b", "r1 = r1 * r11 (f)"),
    0x2052F14: ("3f e5 40 31", "r3 = r4 + r1 (f)"),
    0x2052F1C: ("3f e5 12 13", "r1 = r1 * r3 (f)"),
    0x2052F20: ("3f f5 00 e1", "r14 = r0 + r1 (f) #"),   # objdump read "00 e1 00 22": it swallowed 2052f24
    0x2052F26: ("3f e5 02 1b", "r1 = r0 * r11 (f)"),
    0x2052F2A: ("3f e5 a0 31", "r3 = r10 + r1 (f)"),
    0x2052F32: ("3f f5 02 17", "r1 = r0 * r7 (f) #"),
}


def found(listing):
    return {a: (b.hex(" "), t) for a, (b, t) in build.fpu_scan(listing).items()}


def ram_listing(*lines):
    return "Disassembly of section .ram_text:\n\nfm1_flash_job:\n" + "".join(f" {ln}\n" for ln in lines)


C1 = "Disassembly of section .c1_text:\n\nfm1_c1_main:\n 1c07000:    c5 00             \tcall r5\n"


class FpuText(unittest.TestCase):
    def test_every_form_of_fpu_rs(self):
        cases = {
            "3f e5 72 00": "r0 = r7 * r0 (f)",
            "3f e5 31 42": "r4 = r3 - r2 (f)",
            "3f e5 23 15": "r1 = r2 / r5 (f)",
            "3f e5 15 32": "r3 = fmin(r1, r2) (f)",
            "3f e5 26 32": "r3 = fmax(r2, r2) (f)",
            "3f e5 47 65": "r6 += r4 * r5 (f)",
            "3f e5 48 65": "r6 -= r4 * r5 (f)",
            "3f e5 1f 20": "r2 = ftoi(r0) (f)",
            "3f e5 5f 20": "r2 = ftou(r0) (f)",
            "3f e5 8f 31": "r3 = itof(r1) (f)",
            "3f e5 9f 31": "r3 = utof(r1) (f)",
            "3f f5 8f 31": "r3 = itof(r1) (f) #",
            "97 ee 80 04": "iff (r0 u<= r7) {",               # the benchmark's: r6 = 1, then r6 = 0 unless r0 > r7
            "12 e9 80 05": "iff (r0 u>= r2) {",
            "01 e8 fc 69": "iff (r6 == r1) goto -8",
            "00 ec 12 28": "iff (r2 u> r0) goto 36",
            "4a ff 80 21 10 00": "iff (r2 >= r1) goto 32",
            "4b ff 80 21 f0 ff": "iff (r2 u< r1) goto -32",
        }
        for raw, text in cases.items():
            with self.subTest(raw=raw):
                self.assertEqual(build.fpu_text(bytes.fromhex(raw)), text)

    def test_integer_instructions_are_not_the_fpus(self):
        for raw in ("00 e1 00 22", "3f e5 04 31", "01 e8 fc 61", "4a ff 00 21 10 00", "d8 ec 63 71"):
            with self.subTest(raw=raw):
                self.assertIsNone(build.fpu_text(bytes.fromhex(raw)))

    def test_lengths_follow_the_second_byte(self):
        self.assertEqual([build.insn_len(0x3F, b) for b in (0x20, 0xE5, 0xF5, 0xFF)], [2, 4, 4, 6])


class Reread(unittest.TestCase):
    def test_finds_each_fpu_instruction_and_the_one_objdump_swallowed(self):
        self.assertEqual(found(LISTING), FPU)

    def test_merged_listing_covers_every_byte_once(self):
        merged = build.fpu_merge(AGAIN, build.fpu_scan(LISTING), whole=True)
        rows = [m for m in map(build.LINE.match, merged.splitlines()) if m]
        at = 0x2052F08
        for m in rows:
            self.assertEqual(int(m.group(1), 16), at)
            at += len(m.group(2).split())
        self.assertEqual(at, 0x2052F36)
        texts = {int(m.group(1), 16): m.group(3) for m in rows}
        for a, (_, t) in FPU.items():
            self.assertEqual(texts[a], t)
        self.assertEqual(texts[0x2052F24], "r0 = [sp+8]")
        self.assertEqual(build.unknown(merged), [])
        self.assertTrue(merged.startswith("k_res_f_sub:\n"))

    def test_a_listing_without_fpu_needs_no_second_objdump(self):
        plain = "\n".join(ln for ln in AGAIN.splitlines() if "nop" not in ln)
        self.assertEqual(build.fpu_scan(plain), {})
        self.assertEqual(build.fpu_reread(Path("/nonexistent.elf"), plain, "", ""), (plain, "", ""))

    def test_merge_refuses_a_listing_without_one_of_them(self):
        short = "\n".join(ln for ln in AGAIN.splitlines() if not ln.startswith(" 2052f32"))
        with self.assertRaises(SystemExit):
            build.fpu_merge(short, build.fpu_scan(LISTING), whole=True)

    def test_elf_blank_puts_nops_at_the_file_offset(self):
        code = bytes.fromhex("00 3a 3f e5 12 1b 4a ff 80 21 10 00 c5 00")
        names = b"\0.text\0"
        shoff = 52 + len(code) + len(names)
        head = bytearray(52)
        head[:6] = b"\x7fELF\x01\x01"
        struct.pack_into("<I", head, 32, shoff)
        struct.pack_into("<HH", head, 46, 40, 3)               # section headers: 40 bytes each, three of them
        sections = bytes(40) + struct.pack("<10I", 1, 1, 6, 0x1C00F00, 52, len(code), 0, 0, 2, 0) \
            + struct.pack("<10I", 0, 3, 0, 0, 52 + len(code), len(names), 0, 0, 1, 0)
        with tempfile.TemporaryDirectory() as d:
            elf, out = Path(d) / "a.elf", Path(d) / "b.elf"
            elf.write_bytes(bytes(head) + code + names + sections)
            fpu = {0x1C00F02: (bytes.fromhex("3f e5 12 1b"), "r1 = r1 * r11 (f)"),
                   0x1C00F06: (bytes.fromhex("4a ff 80 21 10 00"), "iff (r2 >= r1) goto 32")}
            build.elf_blank(elf, fpu, out)
            self.assertEqual(out.read_bytes()[52:52 + len(code)], bytes.fromhex("00 3a" + " 00" * 10 + " c5 00"))
            with self.assertRaises(SystemExit):        # bytes that are not there: refused
                build.elf_blank(elf, {0x1C00F00: (bytes.fromhex("3f e5 12 1b"), "")}, out)


class JumpTables(unittest.TestCase):
    def check(self, code):
        base = 0x1C7EA9A
        syms = (f"{base + len(code):08x} l       .fast_text 00000000 .GJTIE1226_0_0_\n"
                f"{base + 2:08x} l       .fast_text 00000000 .GJTIS1226_0_0_\n")
        build.check_jump_tables(syms, [(base, code)])

    def test_byte_offset_wraps_into_table(self):
        # process: T_NOUT's target is 0x11d halfwords away, encoded as 0x1d.
        with self.assertRaisesRegex(SystemExit, r"entry 61 .*0x1c7ead6"):
            self.check(b"\x03\x01" + b"\x20" * 61 + bytes.fromhex("1d 20 25"))

    def test_alignment_and_first_instruction_after_table(self):
        self.check(bytes.fromhex("03 01 03 ff 04 05 06 00"))

    def test_zero_inside_table_is_not_padding(self):
        with self.assertRaisesRegex(SystemExit, r"entry 2 "):
            self.check(bytes.fromhex("03 01 03 ff 00 05 06 00"))

    def test_halfword_table_can_reach_past_255_halfwords(self):
        self.check(bytes.fromhex("13 01 03 00 00 01 1d 01"))


class RamCode(unittest.TestCase):
    def check(self, listing, again):
        """.ram_text as build_app reads it: objdump's listing, re-read when it holds the FPU's instructions"""
        f = build.fpu_scan(listing)
        return build.ram_code_check(build.fpu_merge(again, f) if f else listing, C1)

    def test_a_call_objdump_hid_behind_an_fpu_instruction_fails(self):
        # objdump reads the FPU instruction's second half "00 e1" and the call after it as one instruction
        listing = ram_listing("1c00f00:    3f e5              <unknown instruction>",
                              "1c00f02:    00 e1 c3 00       \tr0 = r12 + 0",
                              "1c00f06:    00 00             \tnop")
        old = build.ram_code_check(listing, C1)[0]
        self.assertEqual([e for e in old if "call" in e], [])
        again = ram_listing("1c00f00:    00 00             \tnop", "1c00f02:    00 00             \tnop",
                            "1c00f04:    c3 00             \tcall r3", "1c00f06:    00 00             \tnop")
        errors, _ = self.check(listing, again)
        self.assertEqual(len(errors), 1)
        self.assertIn(".ram_text contains calls", errors[0])
        self.assertIn("call r3", errors[0])

    def test_a_call_objdump_read_into_an_fpu_instruction_passes(self):
        # "3f e5 92 ea" is r14 = r9 * r10 (f); objdump reads its "92 ea" and the next two bytes as a call
        listing = ram_listing("1c00f00:    3f e5              <unknown instruction>",
                              "1c00f02:    92 ea 00 22       \tcall 1234 <fm1_flash_wait : 1c013d8 >",
                              "1c00f06:    00 00             \tnop")
        self.assertNotEqual(build.ram_code_check(listing, C1)[0], [])     # objdump's listing alone cannot pass
        again = ram_listing("1c00f00:    00 00             \tnop", "1c00f02:    00 00             \tnop",
                            "1c00f04:    00 22             \tr0 = [sp+8]", "1c00f06:    00 00             \tnop")
        errors, notes = self.check(listing, again)
        self.assertEqual(errors, [])
        self.assertIn(".ram_text: 3 insns, no calls, no flash address", notes)

    def test_an_instruction_nobody_can_read_fails(self):
        listing = ram_listing("1c00f00:    12 e7              <unknown instruction>", "1c00f02:    00 22             \tr0 = [sp+8]")
        errors, _ = self.check(listing, listing)
        self.assertEqual(len(errors), 1)
        self.assertIn("nobody can read", errors[0])


# The main stack's deepest chain (#1450): the forms the firmware's listing uses (main CI run 46320808879), cut down.
STACKS = """\
fm1_cstart:
 2064166:    c8 04             \t[--sp] = {rets}
 206416a:    80 ea 7d 01       \tcall 762 <fm1_main : 2000458 >

fm1_main:
 2000458:    c8 04             \t[--sp] = {rets, r15-r4}
 200045a:    c2 88             \tsp += -224
 200045c:    80 ea 7d 01       \tcall 762 <big : 2000600 >
.GJTIS152_0_0_:
 2000460:    80 ea 7d 01       \tcall 762 <loop : 2000700 >
 2000464:    c3 00             \tcall r3
 2000466:    f7 9f             \tgoto -2 <fm1_main+0xe : 2000466 >

big:
 2000600:    c8 04             \t[--sp] = {rets, r5, r4}
 2000602:    c2 88             \tsp += -1000
 2000604:    f7 9f             \tgoto 2 <leaf : 2000800 >

loop:
 2000700:    c8 04             \t[--sp] = {rets}
 2000702:    80 ea 7d 01       \tcall 762 <fm1_main : 2000458 >
 2000706:    80 ea 7d 01       \tcall 762 <loop : 2000700 >

leaf:
 2000800:    e2 9f             \tsp += -4
 2000802:    80 00             \trts
"""

# A call the compiler made conditional (#1452): objdump prints its target on the line that closes the condition.
COND = """\
fm1_cstart:
 2000000:    c8 04             \t[--sp] = {rets}
 2000002:    30 e9 56 0a       \tif (r0 >= 2646) {
 2000006:    bf ea a7 eb       \t\tcall -10418
                               \t} <deep : 2000100 >
 200000a:    30 e9 56 0a       \tif (r0 == 0) {
 200000e:    bf ea a7 eb       \t\tcall -10418
                               \t} else { <other : 2000200 >
 2000012:    30 e9 56 0a       \tif (r0 == 1) {
 2000016:    4a e0 7f 00       \t\tr10 = 127
                               \t} <fm1_cstart+0x1E : 200001e >

deep:
 2000100:    c2 88             \tsp += -100

other:
 2000200:    c2 88             \tsp += -8
"""

# A guarded re-entry (D-1135, as lcd_sync > midi_yield > midi_drain_mode): g is entered from x and again from y through d,
# which calls g back. The deepest chain is y's (4 + 504 + 4 + 44 + 1000); a search that cut d's call back into g on x's
# chain and kept d's depth found 1152, and 1556 when it visited y first.
REENTER = """\
fm1_cstart:
 2000000:    c8 04             \t[--sp] = {rets}
 2000002:    80 ea 7d 01       \tcall 762 <x : 2000100 >
 2000006:    80 ea 7d 01       \tcall 762 <y : 2000200 >

x:
 2000100:    c8 04             \t[--sp] = {rets}
 2000102:    c2 88             \tsp += -100
 2000104:    80 ea 7d 01       \tcall 762 <g : 2000300 >

y:
 2000200:    c8 04             \t[--sp] = {rets}
 2000202:    c2 88             \tsp += -500
 2000204:    80 ea 7d 01       \tcall 762 <d : 2000400 >

g:
 2000300:    c8 04             \t[--sp] = {rets}
 2000302:    c2 88             \tsp += -40
 2000304:    80 ea 7d 01       \tcall 762 <d : 2000400 >
 2000308:    80 ea 7d 01       \tcall 762 <big : 2000500 >

d:
 2000400:    c8 04             \t[--sp] = {rets}
 2000402:    80 ea 7d 01       \tcall 762 <g : 2000300 >

big:
 2000500:    c2 88             \tsp += -1000

hook:
 2000600:    c2 88             \tsp += -2000
"""
NONE = {"guarded": {}, "untaken": {}, "pointers": {}}
GUARD_G = {"guarded": {"g": "a flag"}, "untaken": {}, "pointers": {}}


class MainStack(unittest.TestCase):
    def test_frames_count_pushes_and_sp_and_keep_local_labels_in_their_function(self):
        f = build.stack_frames(STACKS)
        self.assertEqual(f["fm1_main"], (13 * 4 + 224, ["big", "loop"]))   # (the call after .GJTIS..: still fm1_main's)
        self.assertEqual(f["big"], (12 + 1000, ["leaf"]))                    # (a tail jump is a call)
        self.assertNotIn(".GJTIS152_0_0_", f)

    def test_a_recursion_no_list_bounds_fails_the_gate(self):
        depth, chain, loops = build.deepest_chain(build.stack_frames(STACKS), **NONE)
        self.assertEqual((depth, chain), (4 + 276 + 1012 + 4, ["fm1_cstart", "fm1_main", "big", "leaf"]))
        self.assertEqual(loops, ["fm1_main > loop > fm1_main", "loop > loop"])
        errors, _ = build.stack_check(STACKS, 99999, **NONE)
        self.assertEqual(len(errors), 2)
        self.assertIn("a recursion no list bounds: fm1_main > loop > fm1_main", errors[0])

    def test_a_conditional_call_is_a_call(self):
        f = build.stack_frames(COND)
        self.assertEqual(f["fm1_cstart"], (4, ["deep", "other"]))         # (the third condition holds no call)
        self.assertEqual(build.deepest_chain(f, **NONE), (104, ["fm1_cstart", "deep"], []))

    def test_gate_wants_the_margin(self):
        rules = {**NONE, "guarded": {"fm1_main": "", "loop": ""}}        # (each nested call: its frame only)
        self.assertEqual(build.stack_check(STACKS, 1944, **rules)[0], [])
        errors, _ = build.stack_check(STACKS, 1943, **rules)
        self.assertIn("1.5x the deepest chain", errors[0])

    def test_the_deepest_chain_does_not_depend_on_the_order_calls_are_visited(self):
        f = build.stack_frames(REENTER)
        back = {k: (size, callees[::-1]) for k, (size, callees) in f.items()}
        want = (4 + 504 + 4 + 44 + 1000, ["fm1_cstart", "y", "d", "g", "big"], [])
        self.assertEqual(build.deepest_chain(f, **GUARD_G), want)
        self.assertEqual(build.deepest_chain(back, **GUARD_G), want)
        self.assertEqual(build.deepest_chain(f, **NONE)[2], ["g > d > g"])

    def test_a_guarded_function_entered_again_counts_its_frame_and_untaken_calls_are_not_followed(self):
        rules = {**GUARD_G, "untaken": {("y", "d"): ({("g", "big")}, "")}}
        f = build.stack_frames(REENTER)
        self.assertEqual(build.deepest_chain(f, "y", **rules), (504 + 4 + 44 + 4 + 44, ["y", "d", "g", "d", "g"], []))
        self.assertEqual(build.deepest_chain(f, **rules)[:2], (4 + 104 + 44 + 1000, ["fm1_cstart", "x", "g", "big"]))

    def test_a_register_call_counts_only_below_the_function_that_sets_it(self):
        rules = {**GUARD_G, "pointers": {("d", "hook"): ("y", "")}}
        depth, chain, _ = build.deepest_chain(build.stack_frames(REENTER), **rules)
        self.assertEqual((depth, chain), (4 + 504 + 4 + 44 + 4 + 2000, ["fm1_cstart", "y", "d", "g", "d", "hook"]))
        rules = {**GUARD_G, "pointers": {("d", "hook"): ("x", "")}}
        depth, chain, _ = build.deepest_chain(build.stack_frames(REENTER), **rules)
        self.assertEqual((depth, chain), (4 + 104 + 44 + 4 + 2000, ["fm1_cstart", "x", "g", "d", "hook"]))

    def test_a_list_entry_the_listing_no_longer_has_fails_the_gate(self):
        rules = {"guarded": {"g": "", "gone": ""}, "untaken": {("x", "d"): (set(), "")}, "pointers": {}}
        errors, _ = build.stack_check(REENTER, 99999, **rules)
        self.assertEqual(len(errors), 2)
        self.assertIn("STACK_GUARDED gone no longer matches", errors[0])
        self.assertIn("STACK_UNTAKEN x > d no longer matches", errors[1])


if __name__ == "__main__":
    unittest.main()
