# Licensing

Matryoshka is GPL-3.0-only (`LICENSE`). It is derived from [Modular-1](https://github.com/WiggisModular/Modular-1) by [@morgulbrut](https://github.com/morgulbrut) / [WiggisModular](https://github.com/WiggisModular), also GPL-3.0-only. Original copyright and licence notices are retained.

## Copied from Felucca

Source: <https://github.com/hugelton/Felucca> at commit `a4d7ca2e5d52a4c35e2468401f00d883cadbda03`.
Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments. GPL-3.0-only.

Copied files, to be changed only as part of Matryoshka's own work:

- `firmware/hal/`, `firmware/loader/`, `firmware/crt0.S`, `firmware/app.ld`
- `tools/build.py`, `tools/fm1_install.py`, `tools/fm1pkg_make.py`, `tools/lz4blk.py`, `tools/get_toolchain.sh`
- `web/src/flasher/fm1ota.js`, `web/src/flasher/fm1pkg.js`

Every one of these keeps its original `SPDX-License-Identifier` and copyright header.

## Copied from X0X

Source: <https://github.com/charlesvestal/fm1-x0x> (Charles Vestal, a Felucca fork) at commit `ca2d377e3b9522579245152a81781a575f4d2fea`. GPL-3.0-only.

- `firmware/hal/fm1_cpu1.h`, `firmware/hal/fm1_cpu1.S`: the second core's start-up and job hand-off, after what Melodee (keremimo) and Jangada (zednaked) found. Built since issue #271. The notice at the top of each file lists what Matryoshka changed: the stacks are placed by `firmware/app.ld`, the hold is Melodee's (below), and two helpers are added at the end.
- The additions to `firmware/hal/fm1_guard.h` (`fm1_guard_pc_open`, `fm1_guard_top_locked`), the holds in `firmware/hal/fm1_sys.h` and the fault on the second core in `firmware/hal/fm1_irq.h` follow X0X's files at the same commit.

## Copied from Melodee

Source: <https://github.com/keremimo/melodee> (Kerem Kilic, Ellic Studio, a Felucca fork) at commit `165d177`. GPL-3.0-only.

- `firmware/hal/fm1_core1_stop.h`: the safe hold of the second core, adapted there from Felucca 1.6.1. Its notice lists what Matryoshka changed. It keeps Melodee's copyright lines, Kerem Kilic and Leo Kuroshita.
- `firmware/hal/fm1_power.h`: the stock V15 supply setup at power-on, and `firmware/test/power_test.c`, its host test (Melodee's `tests/power_test.c`). Built since issue #735. The notice at the top of each file lists what Matryoshka changed. They keep Melodee's copyright line, Kerem Kilic.
- `firmware/src/midi_uart.c`: the TRS jack's ring is read by content, not by the DMA's count, as Melodee's `firmware/src/midi_uart.c` reads it (a slot not yet read holds 0xFD). The file keeps Felucca's parser and Leo Kuroshita's notice, and adds Kerem Kilic's.

- `firmware/src/usb.c`: the playback endpoint setup and receive-buffer release follow `firmware/src/usb_audio.c` at full commit `165d177a425944f3d30b0b669255a6ed0050c3a5`. The feedback endpoint layout follows `usb_audio_desc.h`. Matryoshka keeps its capture endpoint and uses its own smaller playback ring and interrupt hand-off. The copied hardware sequence keeps Kerem Kilic’s notice.

## Bluetooth radio start-up values (Apache-2.0)

`firmware/hal/ble_rf_tables_v15.h` is w0ts/optimist's file of the same name, unchanged, from <https://github.com/w0ts/optimist> at commit `ef0504aa` ([D-1372](docs/ledger/link-and-midi.md#D-1372)). It holds the radio's start-up program, which Optimist's `tools/ble_rf_capture.py` recorded from M-VAVE's stock firmware V15 (below) running in an emulator: the register writes of JieLi's radio start-up, which JieLi publishes under Apache-2.0 in its AC79 SDK. Its header keeps the Apache-2.0 notice, both copyright lines and Optimist's statement of what it changed (Apache-2.0 section 4(b)). The firmware does not compile it: `web/scripts/radio-section.ts` puts its tables into the factory region image as the radio section ([D-1374](docs/ledger/link-and-midi.md#D-1374), [D-1388](docs/ledger/link-and-midi.md#D-1388)). The licence text is `LICENSES/Apache-2.0.txt`.

## Bluetooth MIDI stack and radio driver (GPL-3.0-only)

Source: <https://github.com/w0ts/optimist> (w0ts), GPL-3.0-only, at commit `ef0504aa` ([D-1372](docs/ledger/link-and-midi.md#D-1372), [D-1377](docs/ledger/link-and-midi.md#D-1377)). The whole stack in `firmware/src/ble/` (link layer, L2CAP, ATT, the security manager that refuses pairing, BLE-MIDI) and the radio driver `firmware/src/ble/ble_hw_wl82.c` are Optimist's files of the same names (`firmware/src/midi_ble.c` sets the options before it includes them: the central role at its minimal level, no pairing, no diagnostics log). Matryoshka changed two things, each marked in its file: where the stack's state lives (`ble_cfg.h`, "Matryoshka (#594)", [D-1375](docs/ledger/link-and-midi.md#D-1375)), and the radio's start-up program, which `fm1_ble_rf.h` runs from the factory region's radio section (above) in place of the compiled tables. The central role's files (`ble_central.c`, `ble_gattc.c`, `ble_scan.c`, `ble_ll_central.c`, `ble_hw_wl82_central.c`, for FM-1 LINK, [D-1396](docs/ledger/link-and-midi.md#D-1396)) are Melodee's (keremimo/melodee `165d177`, GPL-3.0-only), which keep Optimist's code from `498a3ae` with Kerem Kilic's notice where Melodee changed it; Matryoshka put their state in the pool and dropped Melodee's quiet-when-idle advertising and its accept-any-packet link keeping, each marked "Matryoshka" in its file. `firmware/hal/fm1_ble.h` and `firmware/hal/fm1_ble_rf.h` are Optimist's as Melodee (keremimo/melodee `165d177`, GPL-3.0-only) carries them, with Kerem Kilic's notice for the hooks of the measured calibration. `firmware/src/midi_ble.c` and `firmware/src/ble_link.h` are Matryoshka's own, the first after Optimist's `io/midi/midi_ble.c`.

## MIDI clock follower (GPL-3.0-only)

Source: <https://github.com/w0ts/optimist> (w0ts), GPL-3.0-only, at commit `1ef9080` ([D-1397](docs/ledger/link-and-midi.md#D-1397), issue #1776). `firmware/src/clock_follow.h` is the tracking filter of Optimist's `firmware/src/io/midi/clock_sync.c`, whose tempo filter Optimist credits to SLOOP (isod89/sloop-fm1) and whose clock input to Melodee (Kerem Kilic, keremimo/melodee). `firmware/src/midi_ble_time.h` is `ble_in_time` of Optimist's `firmware/src/io/midi/midi_ble.c`. Both keep Optimist's SPDX line, and the notice at the top of each lists what Matryoshka changed. The scenarios of `firmware/test/clock_in_test.c`'s jitter suite follow Optimist's `tests/clock_sync_test.c`.

## Bluetooth radio calibration (Apache-2.0)

`firmware/hal/fm1_rf_cal.h` is Melodee's file of the same name, from <https://github.com/keremimo/melodee> at commit `165d177`, unchanged except for one added paragraph that says so ([D-1387](docs/ledger/link-and-midi.md#D-1387)). Charles Vestal wrote it in C from the radio calibration in JieLi's AC79 SDK (`wl_rf_common.a`), which JieLi publishes under Apache-2.0. Its header keeps the Apache-2.0 notice, both copyright lines (Zhuhai Jieli Technology Co., Ltd. and Charles Vestal) and the statement of what was changed (Apache-2.0 section 4(b)). It is compiled into the firmware, so a release ships `LICENSES/Apache-2.0.txt`, which it already does for the JieLi SDK files (below).

## FM-1 Big Screen's screen mirror (MIT)

Source: <https://github.com/pfkellogg/fm1_open/tree/screen-out/screen_mirror> (Patrick F. Kellogg) at commit `ba7f7c5`. MIT (`LICENSES/MIT-screen-mirror.txt`).

- `firmware/src/screen_mirror.c`, `firmware/src/screen_mirror.h`: unchanged, with their SPDX headers. `firmware/src/fm1live.c` includes them and gives the queue `bank_buf`'s memory ([D-1379](docs/ledger/link-and-midi.md#D-1379)).
- `firmware/test/screen_mirror_upstream_test.c`: the folder's `test.c`, unchanged; `tools/fm1live_test.sh` runs it.

The message formats are Big Screen's (`BIG_SCREEN.md`, MIT). The FM-1 Big Screen app (pfkellogg/fm1-mirror) is GPL-3.0; none of it is shipped here.

## PANEL OUT (MIT code, CC0 protocol)

Source: <https://github.com/PolarPatch/Arctic-scream-FM-1> (PolarPatch) at commit `570eb73`. `firmware/src/panel_out.c` is MIT on its own (`LICENSES/MIT-panel-out.txt`), unchanged, with its SPDX header; the protocol (`docs/PANEL_OUT.md` there) is CC0. The rest of Arctic Scream is GPL-3.0; none of it is shipped here. `firmware/test/fm1live_test.c` repeats the checks of its `tests/panel_out_test.py` ([D-1380](docs/ledger/link-and-midi.md#D-1380)).

## Screen reader: fm1-base's announce.c and gen_words.py (MPL-2.0)

Source: <https://github.com/charlesvestal/fm1-base> (Charles Vestal) at commit `12f0a0d`. MPL-2.0 (`LICENSES/MPL-2.0.txt`), file by file: these files stay MPL-2.0 inside the GPL-3.0-only firmware, and their source is the files themselves.

- `firmware/src/announce.c`: `device/announce.c`, unchanged, with its SPDX header. `firmware/src/fm1live.c` includes it ([D-1381](docs/ledger/link-and-midi.md#D-1381)).
- `tools/gen_words.py`: unchanged. It makes `web/public/words/<id>.json` and `firmware/src/ann_words.h` from `firmware/words.tsv` (ours, GPL-3.0-only).
- `firmware/test/announce_test.c` and `tools/gen_words_test.py`: its `tests/announce_test.c` (only the include of `announce.c` points into `firmware/src`) and `tests/gen_words_test.py` (unchanged); `tools/reader_test.sh` runs them.

The protocol is fm1-reader's (<https://github.com/charlesvestal/fm1-reader>, `PROTOCOL.md`, MIT). Its page, which speaks what the FM-1 sends, is not shipped here; its `tools/audit.mjs` checks `firmware/words.tsv` and is not shipped either.

## Bundled samples (CC0)

`web/public/samples/grand-piano-c4.wav` is made from one note of the Versilian Community Sample Library (VCSL, <https://github.com/sgossner/VCSL>, Versilian Studios LLC), released under CC0 1.0 Universal (public domain). `web/public/samples/trumpet-bb3.wav` is made from one note of VS Chamber Orchestra: Community Edition (VSCO 2 CE, <https://github.com/sgossner/VSCO-2-CE>, Versilian Studios, recorded by Sam Gossner and Simon Dalzell), also CC0 1.0 Universal. `web/public/samples/guitar-c4.wav` is made from one note of FreePats' Spanish classical guitar (<https://github.com/freepats/spanish-classical-guitar>, recorded by roberto@zenvoid.org), also CC0 1.0 Universal. Their source files and processing are listed in `web/public/samples/README.md`.

## JieLi SDK files (Apache-2.0)

Packages made by `tools/build.py` embed three files from the JieLi AC79 SDK (`uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`), Apache-2.0. They are not in this repository as files, but the prebuilt package that the web app bundles (`web/public/firmware/matryoshka.fwsc`, made by `tools/build.py` and `npm run firmware`, published on Cloudflare Pages) contains them, so the licence texts (`LICENSE-GPL-3.0.txt`, `LICENSE-Apache-2.0.txt`) are published next to it and linked from the Flash tab. Ship `LICENSES/Apache-2.0.txt` with every package. Other than the ymfm and msfa notices described below, the remaining texts in `LICENSES/` belong to Felucca's own bundled material (fonts, DSP ports) and apply only to files not copied here; they are kept so any later copy stays correctly attributed, and releases do not ship them.

**What a release ships** (`tools/build.py --release X.Y.Z`, the folder `release-X.Y.Z/`): the package, its sidecar and the app image, `SHA256SUMS`, `LICENSE` (GPL-3.0), this file, and in `LICENSES/` exactly the texts for what the package embeds: `Apache-2.0.txt` (the JieLi SDK files), `OFL-BarlowCondensed.txt` (the LCD font's bitmaps, below), and `BSD-3-Clause-ymfm.txt` (the rate-envelope clock, below).

## M-VAVE stock firmware V15 (Apache-2.0)

`web/public/firmware/FM-1_015.fwsc` is M-VAVE's official FM-1 firmware V15, unmodified, from [m-vave/fm1_open](https://github.com/m-vave/fm1_open) (`sdk/firmware/FM-1_015.fwsc` at commit `b178ac43c25f010c60a878056fb5331fe693fd62`, SHA-256 `db1642b2…edb8a`), which M-VAVE distributes under the Apache License 2.0. The Flash tab's Return to stock sends it. Next to it: `LICENSE-Apache-2.0.txt`, `NOTICE-FM-1_015.txt` (copyright, source, checksum) and M-VAVE's notice file reproduced unchanged as `FM-1_015-THIRD_PARTY.md`. Matryoshka is not affiliated with M-VAVE.

The self-hosted Alegreya SC Bold heading font is by Juan Pablo del Peral / Huerta Tipográfica, distributed under the SIL Open Font License 1.1. Its licence is included at `web/public/fonts/OFL-AlegreyaSC.txt`; source: https://github.com/google/fonts/tree/main/ofl/alegreyasc.

The patch editor and earlier wordmark use Barlow Semi Condensed Bold, Barlow Condensed SemiBold and Barlow Medium by Jeremy Tribby, distributed under the SIL Open Font License 1.1. Their licences are included at `web/public/fonts/OFL-BarlowSemiCondensed.txt`, `web/public/fonts/OFL-BarlowCondensed.txt` and `web/public/fonts/OFL-Barlow.txt`; sources: https://github.com/google/fonts/tree/main/ofl/barlowsemicondensed, https://github.com/google/fonts/tree/main/ofl/barlowcondensed and https://github.com/google/fonts/tree/main/ofl/barlow. `web/scripts/wordmark.py` regenerates the legacy K-stem wordmark as a study without replacing the current branding.

The firmware's LCD type (`firmware/src/font_bc.h`) is Barlow Condensed SemiBold rasterised to bitmaps by `tools/gen_font.py` from `web/public/fonts/BarlowCondensed-SemiBold.ttf`; the bitmaps are a derivative of the font and stay under the SIL Open Font License 1.1 (`web/public/fonts/OFL-BarlowCondensed.txt`), named as such in the header. Every release ships that licence in `LICENSES/`.

The active SVG wordmark uses Roboto Flex under SIL OFL 1.1, with the selected axes and preset recorded in `web/public/brand/wordmark-settings.json`. `npm run brand:flex` generates its outlines from preset `p13` and promotes `round-three/29-hidden-arm-ends.png` to the app’s `brand/matryoshka.png`. The app displays the outlined SVG without loading a font renderer or the variable font at runtime.

The ten logo concept PNGs in `web/public/brand/candidates/` were generated with the built-in image generation tool using the current project logo as reference. Their prompts are recorded in `docs/logo-candidate-prompts.json`. They are review candidates; the app continues to use `web/public/brand/matryoshka.png`.

The twelve further pictorial concepts in `web/public/brand/round-two/` were generated with the built-in image tool; their exact prompts are in `docs/logo-round-two-prompts.json`. The comparison uses Nick Dawson's [design-partner skill](https://github.com/nickpdawson/claude-studio-design-partner-skill/blob/main/SKILL.md). The twelve SVG wordmark studies use Barlow, Barlow Condensed, Barlow Semi Condensed, Space Grotesk, Rajdhani, Archivo Black, and one custom line drawing. The additional font sources and OFL licence texts are included in `web/public/brand/round-two/fonts/`.

The third-round wordmarks use Roboto Flex from https://github.com/google/fonts/tree/main/ofl/robotoflex under the SIL Open Font License 1.1. The unmodified variable font and licence are included in `web/public/brand/round-three/fonts/`. `web/scripts/wordmark-flex.py` generates the SVG outlines and replaces the R stem in MATRYOSHKA with a custom footless numeral 1, so the accented letters read FM1. The two-sibling pictorial study was edited with the built-in image generator; its initial prompts are recorded in `web/public/brand/round-three/prompts.json` and its brand-color correction in `web/public/brand/round-three/brand-color-edit.json`.

The fourth-round type lab uses the same Roboto Flex font and existing brand artwork. `npm run brand:flex` in `web/` builds its SVG starting points and browser renderer. The browser bundle includes Fontkit (MIT, Devon Govett) and dependencies; their notices are included in `web/public/brand/round-four/third-party-notices.txt` and the generated bundle’s linked licence comments.

The lab’s revised doll artwork, `web/public/brand/round-three/25-routed-smile.png`, was edited with the built-in image generator. Its exact cable-routing and smile prompt is recorded in `web/public/brand/round-three/routing-smile-edit.json`.

The subsequent revision, `web/public/brand/round-three/26-port-aligned-faces.png`, gives the smallest dolls white faces with black eyes and aligns the outer shell’s internal cable origins with its external ports. It was edited with the built-in image generator; the exact prompt is in `web/public/brand/round-three/port-aligned-faces-edit.json`.

The all-coral cable variant, `web/public/brand/round-three/27-coral-cables.png`, was edited with the built-in image generator. Its prompt is in `web/public/brand/round-three/coral-cables-edit.json`.

The doll-colored cable-arm variant, `web/public/brand/round-three/28-doll-colored-arms.png`, was edited with the built-in image generator. Its prompt is in `web/public/brand/round-three/doll-colored-arms-edit.json`.

The hidden cable-end revision, `web/public/brand/round-three/29-hidden-arm-ends.png`, was edited with the built-in image generator. Its prompt is in `web/public/brand/round-three/hidden-arm-ends-edit.json`.

The active Matryoshka wordmark uses preset p13: the approved narrow Roboto Flex capitals, both T arms shortened to 55%, custom A–T / T–R spacing, and a small foot on the teal R/1. The earlier FM1 wordmarks remain historical studies. The active logo is `web/public/brand/matryoshka.png`. The browser tab icon, `web/public/brand/icon-96.png`, is that logo scaled to 96 px (`sips -Z 96`), so a visit does not download the full 1254 px picture.

## M-VAVE Official Open (not shipped)

The Install panel's Restore Official Open and `tools/fm1_install.py` accept M-VAVE Official Open, but Matryoshka does not ship it: the user downloads it from [M-VAVE's release page](https://github.com/m-vave/fm1_open/releases) (the Workbench page or its `.fwsc`). Official Open is a mix: M-VAVE's app sources are GPL-3.0 with an extra linking permission ([LICENSE.md](https://github.com/m-vave/fm1_open/blob/main/LICENSE.md)); its boot and update files are Apache-2.0; and its sound engine (`sdk/lib/libfm1_engine.a`) is M-VAVE's own and not open source ([THIRD_PARTY.md](https://github.com/m-vave/fm1_open/blob/main/THIRD_PARTY.md), "Binary SDK"). That licence lets anyone pass the engine on as part of firmware for FM-1 devices, with its notices; so shipping it would be allowed. Matryoshka ships only open-source files, so it leaves that to M-VAVE. This repository holds no part of Official Open: the checks name it by SHA-256 only (its update loader and its start-up part, flash 0x0000–0x3FFF), and the tests that use M-VAVE's file read a local copy (`FM1_OPEN_FILE`, `FM1_OPEN_FWSC`).

## Community patches and archived factory data

The Community shelf displays each entry’s author, source and licence. The shelf’s location does not determine the licence.

Existing submitted Community patches retain the [Creative Commons Attribution-ShareAlike 4.0 International](https://creativecommons.org/licenses/by-sa/4.0/) licence their authors granted. These submissions are kept in `web/community/submissions.json` and included in the bundled `web/src/community.json` catalogue. They are data distinct from the GPL-3.0-only code; the code’s licence does not cover them. A submitter confirms on `.github/ISSUE_TEMPLATE/community-patch.yml` that they may license the patch so.

Archived factory and XL patch data in `web/community/factory/`, catalogued by `web/community/factory.json`, retain **GPL-3.0-only**, their named author and their source attribution. Moving these patches to Community does not grant CC BY-SA 4.0 or otherwise relicense them. Likewise, existing CC BY-SA submissions do not become GPL-licensed when bundled beside factory data.

## Ideas taken from other FM-1 projects (no code copied)

- The FM-1 tab's panel geometry (`web/src/fm1-view.ts`) follows the panel that
  [fm1-emu](https://github.com/joakimeriksson/fm1-emu) (MIT) draws in fm1-live, itself after Felucca's controls diagram.
- The FM-1 tab's lights (the wasm exports the panel's LEDs as lit / dim / mid / breathing bits, the page colours buttons
  and keys from them) follow the browser emulator of [X0X](https://github.com/charlesvestal/fm1-x0x) by Charles Vestal
  (GPL-3.0-only), including its light colours.

## Rate-envelope clock (BSD-3-Clause)

The standalone rate envelope in `web/src/rate-envelope.ts` and `firmware/src/rate_envelope.h` adapts the envelope clock and increment patterns from Aaron Giles’s [ymfm](https://github.com/aaronsgiles/ymfm/blob/81aec25ccbb98f4873a255f7551ac4dadac59b4a/src/ymfm_fm.ipp), Copyright (c) 2021, Aaron Giles, BSD-3-Clause. The complete notice is in `LICENSES/BSD-3-Clause-ymfm.txt` and is published with the editor as `web/public/LICENSE-ymfm.txt`. Firmware release packages carry it in `LICENSES/`. The FM chip emulator is not included.

## DX7 voice: msfa (Apache-2.0)

The DX7 module's voice (`firmware/src/dx7.h`, its TypeScript twin `web/src/dx7.ts`, `tools/gen_dx7_tables.py` and its output `firmware/src/dx7_tables.h`) is a port of msfa, the synthesis core of [Dexed](https://github.com/asb2m10/dexed) (`Source/msfa` at c314161a), Copyright 2012 Google Inc. and 2016-2025 Pascal Gauthier, Apache-2.0. Those files keep msfa's licence header, and every change is marked `FM-1:` in `dx7.h`. Only msfa is taken, not the rest of Dexed (GPL-3.0). The complete notice is in `LICENSES/Apache-2.0-msfa.txt`. The test `firmware/test/dx7_test.c` carries the DX7 OPS chip's algorithm table as Ken Shirriff read it from die photos ([part 4](https://www.righto.com/2021/12/yamaha-dx7-chip-reverse-engineering.html)), as facts for a check, not code.

## Speech: published research (no code copied)

The Speak module (`web/src/speak.ts`, `firmware/src/engine.c` `m_speak`) takes its phoneme targets and lengths from Dennis Klatt's published papers ("Software for a cascade/parallel formant synthesizer", J. Acoust. Soc. Am. 67, 1980; and his 1979 work on segment durations). Typing words (`web/src/speak-text.ts`) uses letter-to-sound rules after Elovitz, Johnson, McHugh and Shore, "Automatic translation of English text to phonetics by means of letter-to-sound rules", NRL Report 7948 (1976), a work of the US government. The handful of listed word spellings follow the CMU Pronouncing Dictionary's ARPAbet notation; the dictionary itself is not included.
