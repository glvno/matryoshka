#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Focused release packaging checks; cross-compiler and SDK mocked, host C compiler real."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import build
import release_manifest

MMIO_CHECK = build.mmio_check


class AppBoundary(unittest.TestCase):
    def test_boot_decoder_needs_nothing_from_the_extension(self):
        text = bytes(range(64))
        raw = text[4:48] + b"abcd" * 32
        with tempfile.TemporaryDirectory() as out:
            boot = build.pack_ram.pack(text, raw, build.crc16(raw, 0xFFFF), Path(out), None)
        image = build.app_image(boot, b"late")
        boundary = 0x93000 - 0x4120
        self.assertEqual(image[:len(boot)], boot)
        self.assertEqual(image[len(boot):boundary], b"\xff" * (boundary - len(boot)))
        self.assertEqual(image[boundary:], b"late")

    def test_packed_stream_and_extension_have_independent_limits(self):
        boot = bytes(0x93000 - 0x4120)
        late = bytes(0x97000 - 0xF24 - 0x93000)
        self.assertEqual(len(build.app_image(boot, late)), build.APP_SLOT)
        with self.assertRaisesRegex(SystemExit, "0x93000"):
            build.app_image(boot + b"x", late[:-1])
        with self.assertRaisesRegex(SystemExit, "SDK configuration"):
            build.app_image(boot[:-1], late + b"x")

    def test_last_byte_fits_before_the_bank_but_one_more_does_not(self):
        pkg = build.fm1pkg_make
        # Tiny SDK files keep the same directory structure; the real files are checked at build time.
        with patch.object(pkg, "sdk_file", return_value=bytes(32)):
            app = bytes(pkg.APP_SLOT - 1) + b"\xAC"
            flash = pkg.flash_image(app, pkg.KEY)
            self.assertEqual(len(flash), 0x97000)
            directory = bytearray(flash[0x4000:])
            pkg.sfc(directory, 0, len(directory), 0, pkg.KEY)
            self.assertEqual(directory[0x120 + len(app) - 1], 0xAC)
            # VM and PRCT must meet without overlapping, with BTIF still at 0xE9000.
            self.assertEqual(struct.unpack_from("<II", directory, 3 * 32 + 4), (0x97000, 0x52000))
            self.assertEqual(struct.unpack_from("<II", directory, 4 * 32 + 4), (0, 0x97000))
            self.assertEqual(struct.unpack_from("<II", directory, 5 * 32 + 4), (0xE9000, 0x1000))
            with self.assertRaisesRegex(SystemExit, "slot"):
                pkg.flash_image(app + b"x", pkg.KEY)

    def test_legacy_loader_and_false_update_records_are_refused(self):
        pkg = build.fm1pkg_make
        flash = bytearray(b"\xff" * pkg.FLASH_SIZE)
        old = bytes(0x48) + b"FELUCCA-LOADER-1"
        with self.assertRaisesRegex(SystemExit, "update loader"):
            pkg.ufw(flash, old, build.PRODUCT)
        record = bytearray(80)
        record[6:8] = b"AT"
        struct.pack_into("<H", record, 0, pkg.crc16(record[2:]))
        for off in range(0x93F00, 0x97000, 4096):
            flash[off:off + 80] = record
            with self.subTest(off=off), self.assertRaisesRegex(SystemExit, f"{off:#x}"):
                pkg.ufw(flash, old + b":97000", build.PRODUCT)
            flash[off:off + 80] = bytes(80)


class ReleaseBuild(unittest.TestCase):
    def setUp(self):
        (build.SRC / "build").mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=build.SRC / "build")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.stack = contextlib.ExitStack()
        self.addCleanup(self.stack.close)
        self.stack.enter_context(patch.multiple(build, PRODUCT=build.PRODUCT, VERSION=None,
                                              FW_VERSION=(0, 0, 0), OUT=build.OUT, GEN=build.GEN, LDR=build.LDR,
                                              SDK_SHA256={}))
        # The host compiler needs PATH to locate its subprocesses; isolate build options only.
        self.stack.enter_context(patch.dict(os.environ, {"PATH": os.environ.get("PATH", os.defpath)}, clear=True))
        self.stack.enter_context(patch.object(build, "use_docker", return_value=False))
        self.stack.enter_context(patch.object(build, "build_loader", return_value=b"loader"))
        self.stack.enter_context(patch.object(build, "build_app", side_effect=self.compile_app))
        self.stack.enter_context(patch.object(build, "check", return_value=([], [])))
        self.stack.enter_context(patch.object(build, "mmio_check", return_value=[]))
        self.stack.enter_context(patch.object(build.fm1pkg_make, "flash_image", side_effect=lambda img, key: b"flash:" + img))
        self.stack.enter_context(patch.object(build.fm1pkg_make, "ufw", side_effect=lambda img, ota, product: product.encode() + img + ota))
        self.stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
        self.stack.enter_context(contextlib.redirect_stderr(io.StringIO()))

    @staticmethod
    def compile_app(stem, layout_defines):
        # Distinct binaries, carrying the actual version parameters chosen by main() and the image's layout.
        img = f"{build.VERSION}/{build.FW_VERSION}/{os.environ['M1_EMU_MIDI']}/{layout_defines}".encode()
        (build.OUT / f"{stem}.bin").write_bytes(img)
        (build.OUT / f"{stem}.elf").write_bytes(b"elf:" + img)
        return img, None, None, None

    def run_build(self, path, bridge="0"):
        with patch.dict(os.environ, {"M1_EMU_MIDI": bridge}), patch("sys.argv", [
            "build.py", "--release", "1.13.0", "--out-dir", str(path)]):
            self.assertEqual(build.main(), 0)

    def test_package_accepts_generated_pattern_metadata(self):
        # presets.h is generated build input: arbitrary uint32 pattern identities
        # must survive the real packaging safeguard without being treated as MMIO.
        # Compiler, SDK and binary checks retain this harness's stubs.
        # Independently compile the header and compare its values with the JSON
        # identity contract, rejecting truncation or a changed ownership identity.
        source = self.root / "patterns.c"
        source.write_text('#include <stdio.h>\n#include "presets.h"\n'
                          'int main(void) {\n'
                          '  for (unsigned i = 0; i < N_PRESET_PATTERNS; ++i)\n'
                          '    printf("%08x %08x\\n", (unsigned)PRESET_PATTERNS[i].identity,\n'
                          '           (unsigned)PRESET_PATTERNS[i].structure);\n'
                          '  return 0;\n}\n')
        binary = self.root / "patterns"
        subprocess.run(["cc", "-I", str(build.FW / "src"), str(source), "-o", str(binary)],
                       check=True, env={**os.environ, "TMPDIR": str(self.root)})
        actual = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout.splitlines()
        patterns = json.loads((build.SRC / "web/src/preset-patterns.json").read_text())
        self.assertEqual(actual, [f"{p['id']} {p['structure']}" for p in patterns])
        with patch.object(build, "mmio_check", MMIO_CHECK):
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                try:
                    self.run_build(self.root / "metadata")
                except SystemExit as error:
                    self.fail(f"{error}\n{output.getvalue()}")

    def pair(self):
        normal = self.root / "normal"
        bridge = self.root / "bridge"
        self.run_build(normal)
        rel = normal / "release-1.13.0"
        before = {p.relative_to(rel): p.read_bytes() for p in rel.rglob("*") if p.is_file()}
        self.run_build(bridge, "1")
        self.assertEqual(before, {p.relative_to(rel): p.read_bytes() for p in rel.rglob("*") if p.is_file()})
        self.assertEqual(build.GEN, bridge / "gen")
        self.assertEqual(build.LDR, bridge / "loader")
        for stem in ("matryoshka", "matryoshka-modern146", "matryoshka-legacy"):
            shutil.copy(normal / f"{stem}.elf", rel / f"{stem}-1.13.0-app.elf")
            for src, dst in ((f"{stem}.bin", f"{stem}-emu.bin"), (f"{stem}.elf", f"{stem}-emu.elf"),
                             (f"{stem}-1.13.0.json", f"{stem}-emu.json")):
                shutil.copy(bridge / src, bridge / dst)
        return rel, bridge

    def test_versioned_variants_preserve_normal_and_bind_hashes(self):
        normal, bridge = self.pair()
        record = release_manifest.artifacts("1.13.0", normal, bridge)
        self.assertEqual((record["version"], record["product"]), ("v1.13.0", "FM-1_7011300"))
        self.assertNotEqual(record["files"]["normal"]["sha256"], record["files"]["bridge"]["sha256"])
        app = (normal / "matryoshka-1.13.0-app.bin").read_bytes()
        self.assertIn(b"flash:" + app, (normal / "matryoshka-1.13.0.fwsc").read_bytes())
        self.assertEqual(record["files"]["normal"]["sha256"], hashlib.sha256(app).hexdigest())
        font = (normal / "matryoshka-1.13.0-font.bin").read_bytes()
        self.assertEqual(record["files"]["font"]["sha256"], hashlib.sha256(font).hexdigest())

    def test_release_carries_all_images_each_with_its_layout(self):
        # D-1962: one image per controls layout, built from the same source, each named by its layout
        normal, bridge = self.pair()
        sums = (normal / "SHA256SUMS").read_text()
        apps = {}
        for lay, stem in (("modern", "matryoshka"), ("modern146", "matryoshka-modern146"), ("legacy", "matryoshka-legacy")):
            record = release_manifest.artifacts("1.13.0", normal, bridge, lay)
            side = json.loads((normal / f"{stem}-1.13.0.json").read_text())
            self.assertEqual((record["layout"], side["layout"]), (lay, lay))
            self.assertEqual(side["factory"], stem.replace("matryoshka", "matryoshka-factory") + ".bin")
            defines = record["shared_build_options"]["defines"]
            self.assertEqual(defines["FM1_LAYOUT"], "0" if lay == "legacy" else "1")
            self.assertEqual(defines.get("FM1_MODERN146"), "1" if lay == "modern146" else None)
            apps[lay] = (normal / f"{stem}-1.13.0-app.bin").read_bytes()
            for name in (f"{stem}-1.13.0.fwsc", f"{stem}-1.13.0-app.bin"):
                self.assertIn(f"  {name}\n", sums)
        self.assertEqual(len(set(apps.values())), 3)
        with self.assertRaisesRegex(ValueError, "not the LEGACY image"):   # (a sidecar of the other image)
            shutil.copy(normal / "matryoshka-1.13.0.json", normal / "matryoshka-legacy-1.13.0.json")
            release_manifest.artifacts("1.13.0", normal, bridge, "legacy")

    def test_release_refuses_one_layout(self):
        for env in ({"FM1_LAYOUT": "modern"}, {"FM1_LAYOUT": "modern146"}, {"FM1_LAYOUT": "legacy"}):
            target = self.root / env["FM1_LAYOUT"]
            with self.subTest(**env), patch.dict(os.environ, env), self.assertRaises(SystemExit):
                self.run_build(target)
            self.assertFalse((target / "release-1.13.0").exists())

    def test_one_layout_builds_that_image_alone(self):
        target = self.root / "legacy-only"
        with patch.dict(os.environ, {"M1_EMU_MIDI": "0"}), patch("sys.argv", [
                "build.py", "--layout", "legacy", "--out-dir", str(target)]):
            self.assertEqual(build.main(), 0)
        self.assertTrue((target / "matryoshka-legacy.fwsc").exists())
        self.assertFalse((target / "matryoshka.fwsc").exists())
        self.assertEqual(json.loads((target / "matryoshka-legacy.json").read_text())["layout"], "legacy")

    def test_reject_existing_outputs_without_changing_them(self):
        target = self.root / "normal"
        self.run_build(target)
        package = target / "release-1.13.0" / "matryoshka-1.13.0.fwsc"
        before = package.read_bytes()
        with self.assertRaises(SystemExit):
            self.run_build(target, "1")
        self.assertEqual(package.read_bytes(), before)

    def test_reject_source_directory_and_release_subdirectory(self):
        for target in (build.SRC / "firmware", self.root / "release-1.13.0" / "bridge"):
            with self.subTest(target=target), self.assertRaises(SystemExit):
                self.run_build(target)

    def test_default_release_directory_cannot_be_replaced(self):
        existing = self.root / "build" / "release-1.13.0"
        existing.mkdir(parents=True)
        marker = existing / "qualified.txt"
        marker.write_text("retain these artifacts")
        with patch.object(build, "SRC", self.root), patch("sys.argv", ["build.py", "--release", "1.13.0"]):
            with self.assertRaises(SystemExit):
                build.main()
        self.assertEqual(marker.read_text(), "retain these artifacts")

    def test_benchmark_build_is_never_released(self):
        # #950: the benchmark build is for the rig; --release refuses it before writing anything
        target = self.root / "M1_BENCH"
        with patch.dict(os.environ, {"M1_BENCH": "1"}), self.assertRaises(SystemExit):
            self.run_build(target)
        self.assertFalse((target / "release-1.13.0").exists())

    def test_manifest_rejects_wrong_version_switch_options_and_binary(self):
        normal, bridge = self.pair()
        side_path = bridge / "matryoshka-emu.json"
        original = json.loads(side_path.read_text())
        for field in ("version", "transport", "options", "binary"):
            side = json.loads(json.dumps(original))
            if field == "version":
                side["version"] = "v1.12.0-DEV"
            elif field == "transport":
                side["build"]["defines"]["M1_EMU_MIDI"] = "0"
            elif field == "options":
                side["build"]["ENG_AOT"] = 1
            else:
                side["app_sha256"] = "0" * 64
            side_path.write_text(json.dumps(side))
            with self.subTest(field=field), self.assertRaises(ValueError):
                release_manifest.artifacts("1.13.0", normal, bridge)
        side_path.write_text(json.dumps(original))
        font = normal / "matryoshka-1.13.0-font.bin"
        good = font.read_bytes()
        font.write_bytes(good[:12] + bytes(4) + good[16:])
        with self.assertRaisesRegex(ValueError, "screen font disagrees"):
            release_manifest.artifacts("1.13.0", normal, bridge)
        font.write_bytes(good)
        (normal / "matryoshka-1.13.0.fwsc").write_bytes(b"tampered")
        with self.assertRaisesRegex(ValueError, "package disagrees"):
            release_manifest.artifacts("1.13.0", normal, bridge)


if __name__ == "__main__":
    unittest.main()
