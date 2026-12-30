// SPDX-License-Identifier: GPL-3.0-only
// The device checks that cross the editor link, scripted (#290): the real editor (this checkout's dev server, in Chrome)
// against our firmware on the emulated FM-1, whose USB MIDI is a virtual MIDI port (`m1emu serve`, docs/EMULATOR.md).
//   npm run emu:scenarios [-- FIRMWARE] [--only NAME,..] [--shards N] [--headed] [--keep]
//   (--shards N: the scenarios dealt over N emulators at once, inside the one emulator slot: runShards, D-1157)
//   npm run emu:scenarios -- FIRMWARE --part K/N [--timings FILE]   part K of the full run dealt over N machines (the
//                                       firmware CI's emulator jobs, D-1195): an --only run of that part's scenarios
//   npm run emu:scenarios -- --list     the scenarios' names, for --only (`-- --only tieLire` reruns one; connect always
//                                       runs first: it opens the editor and syncs, which the others need)
// FIRMWARE: an M1_EMU_MIDI=1 build (matryoshka-emu.bin). Without one: the `matryoshka-emu-midi` artifact of the firmware
// CI run of this checkout's commit, else its branch, else main (needs gh). --url: an editor already running (default: a
// dev server of this checkout on a free port). --headed shows Chrome.
// Chrome sees only the emulator's port (the page's Web MIDI is filtered), so a real FM-1 plugged in is never touched.
// Results, LCD snapshots and page screenshots go to build/emu/scenarios/. Exit code 1 when a check fails.
//
// On the test rig, a real FM-1 (the device test mode, #291; npm run device:scenarios), only the scenarios whose verdict
// needs the hardware, RIG_SCENARIOS (D-1151); the emulator stands in for the rest, which run in emu:scenarios only:
//   npm run device:scenarios [-- --install RUN [--controls legacy|new] [--gate full]] [--only NAME,..] [--headed]
// drives the registered rig (scripts/rig.mjs) over the editor link: its panel (TEST_KEY / TEST_TURN), its screen as text
// (TEST_SCREEN) and its output's peak (TEST_PEAK). The page sees only the rig's ports; another FM-1 connected is asked
// HELLO and PRESET_GET (to tell it from the rig) and nothing else. --install RUN first installs that firmware CI run on
// the rig, after its gate (below) passed on that run's builds, through
// fm1_install.py --rig: only on the FM-1 at the rig's USB location, and only when its mark reads back there (#698), so
// another FM-1 may stay connected. A rig registered before #698 (no location kept) still has to be the one FM-1
// connected. The rig's USB audio is recorded by that location too (tools/fm1_rec.swift). The gate is the boot check
// (emu:boot, about 30 s, D-123), as the rig's iteration checks and candidate runs take it (D-141); --gate full takes D-144's
// (emu:smoke and these scenarios) instead. This install gate is separate from D-144's qualification stages;
// consult that row before selecting targeted checks or a full release-candidate run. A release run's
// package installs as a CI build's does (#783). Which gate a build passed goes to build/device/scenarios/install.json.
// Before the scenarios a rig gets MIDI OUT and CLOCK OUT on and COUNT-IN OFF (#779), whatever a run before left. A
// scenario that changes another GLO setting (the tempo and its mode, QUANTIZE) reads it first and puts it back in a
// finally, so a failed check or a throw leaves the FM-1 as the scenario found it.
// --via-emu: the device path against the emulator (m1emu serve), to check the runner itself without a rig. --port NAME:
// the rig's page looks only at that MIDI port (an emulator serving as a registered rig, to check the rig's path).
// Results go to build/device/scenarios/.
import { spawn, spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, openSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:net';
import { basename, dirname, join, resolve } from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright-core';
import { boot, download, downloadEmuMidi, gateDir, smoke, smokeState, venvPython } from './branch-firmware.mjs';
import { DEV_ENV, RigIsolationError, ensureRigIgnored, audioLocation, fm1Label, loadRig, pickRig, rigAtLocation, rigPage, survey } from './rig-link.mjs';
import { hz, parseWav, startCapture, toneLevel } from './audio-capture.mjs';
import { CHECK_SCENARIOS, checkScenarios } from './device-check.mjs';
import { EmuChannel } from './emu-channel.mjs';
import { acquireEmulatorSlot, withDeadline } from './emu-slot.mjs';
import { factoryFor, runEmulatorProcess } from './emu-process.mjs';
import { mergeShards, partOf, planShards, scenarioTiming, stamp } from './emu-shards.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const REPO = 'glvno/matryoshka';
const args = process.argv.slice(2);
const flag = (n) => args.includes(n);
const opt = (n) => { const i = args.indexOf(n); return i >= 0 ? args[i + 1] : undefined; };
const given = args.find((a, i) => !a.startsWith('--') && !['--only', '--install', '--controls', '--url', '--port', '--gate', '--shards', '--shard', '--smoke', '--part', '--timings'].includes(args[i - 1]));
const DEVICE = flag('--device') || flag('--via-emu');   // the device test mode's path (a rig, or the emulator through it)
const REAL = flag('--device') && !flag('--via-emu');    // a real FM-1: the registered rig
/** --shards N: a run split over N emulators, each with its own browser, all in the one emulator slot (runShards); --shard K:
 *  one of them, started by that run, its results in shard-K/. A full run on the emulator takes four (D-1157); a run of
 *  --only, a part, a shard and the rig take one */
const SHARDS = opt('--shards') !== undefined ? Number(opt('--shards')) : DEVICE || flag('--only') || opt('--part') || opt('--shard') ? 1 : 4;
const SHARD = opt('--shard');
/** --part K/N: one of N machines' parts of a full run (D-1195), as a shard is one of a run's emulators */
const PART = opt('--part');
const RUN_OUT = join(ROOT, DEVICE ? 'build/device/scenarios' : 'build/emu/scenarios');
const OUT = SHARD ? join(RUN_OUT, `shard-${SHARD}`) : RUN_OUT;
const GATE = opt('--gate') ?? 'boot';   // --install's gate: boot (the boot check, the rig only: D-123, D-141) or full (D-144)
/** the scenarios' names, read from this file (so --list and a wrong --only answer before anything starts) */
const SCENARIOS = (() => {
  const src = readFileSync(fileURLToPath(import.meta.url), 'utf8');
  const from = src.search(/^ {2}const scenarios = \{$/m);
  const body = src.slice(from, src.indexOf('\n  };\n', from));
  return [...[...body.matchAll(/^    async (\w+)\(\)/gm)].map((m) => m[1]), ...CHECK_SCENARIOS];
})();
/** the scenarios a real rig runs (D-1151): only those whose verdict depends on what the emulator does not model (D-141).
 *  Every other scenario runs in emu:scenarios only. A scenario joins this list only with the hardware it needs */
const RIG_SCENARIOS = {
  clock: 'MIDI clock rate and jitter over USB, timed on the Mac',
  drumHold: 'the hold time across USB MIDI, timed on the Mac',
  checkOutput: "STEREO's left and right heard on USB audio (MONO and MONO L only on the emulator, D-140)",
  checkFlashWrite: 'real flash erase and program timing under a held note',
  checkDualCore: "the second core's real timing: shed, overload and late halves",
  noteOut: "a Note Out's notes over USB MIDI, each half period of its gate timed on the Mac",
};
for (const n of Object.keys(RIG_SCENARIOS)) if (!SCENARIOS.includes(n)) throw new Error(`RIG_SCENARIOS names ${n}, which is no scenario`);
/** editor-side scenarios a full run leaves out (D-1158): each pull request that changes what they check runs them with
 *  --only (tools/ci_checks.json's rule names the command); a release candidate's run does not. oneCore too: it leaves the
 *  FM-1 on one core until power-off, which the emulator does not end, so it runs alone (#1702) */
const PER_PR_SCENARIOS = ['signalBuffers', 'liveCompile', 'rollPen', 'mirrorKeys', 'longPreset', 'abFlip', 'editorIgnore', 'factoryOffer', 'updatePalette', 'olderDrawer', 'oneCore'];
for (const n of PER_PR_SCENARIOS) if (!SCENARIOS.includes(n)) throw new Error(`PER_PR_SCENARIOS names ${n}, which is no scenario`);
/** scenarios that read the screen's texts and DIAG pages through the rig's page on the emulator's port, as the device
 *  check's do (their own reason: the palette's switch tick, DIAG 202, and paletteWavetable's late halves, DIAG 119; fm1Save:
 *  the footer's names and SAVE's bar; oneCore: DIAG 113..115 and SYSTEM > INFO's PROCESSOR row) */
const RP_SCENARIOS = ['paletteFm1', 'paletteNames', 'paletteScene', 'paletteWavetable', 'fm1Save', 'oneCore', 'liveLockErase',
  'scroungeArmed', 'arming', 'armWide', 'velocity808', 'velocity909', 'selFx909', 'selCanvas', 'recCountIn', 'olderDrawerRebuild',
  'tieLire', 'tieElvira', 'tie808', 'seqTiming', 'seqFlam', 'rowDrone', 'seqKnobs', 'patternLength', 'patternSwing', 'seqRowMute', 'tapTempo'];
const readJson = (f) => { try { return JSON.parse(readFileSync(f, 'utf8')); } catch { return null; } };
/** the scenario names a run takes (null: every scenario but PER_PR_SCENARIOS). --part K/N: its share of that full run,
 *  dealt by the times in --timings FILE (else the last run's timings.json), so N machines given the same file run each
 *  scenario once (partOf) */
const only = (() => {
  if (!PART) return opt('--only')?.split(',');
  if (flag('--only') || DEVICE || SHARD) {
    console.error('--part K/N is a share of the full run on the emulator: not with --only, --device, --via-emu or --shard');
    process.exit(2);
  }
  const times = readJson(opt('--timings') ?? join(RUN_OUT, 'timings.json')) ?? [];
  const full = SCENARIOS.filter((n) => n !== 'connect' && !PER_PR_SCENARIOS.includes(n));
  try {
    return partOf(full, PART, Object.fromEntries(times.map((t) => [t.scenario, t.wallMs])));
  } catch (e) {
    console.error(e.message);
    process.exit(2);
  }
})();
if (PART) console.log(`part ${PART} of the full run: ${only.join(' ') || '(none: more parts than scenarios)'}`);
if (flag('--list')) {
  console.log(SCENARIOS.join('\n'));
  process.exit(0);
}
{
  const unknown = only?.filter((n) => !SCENARIOS.includes(n)) ?? [];
  if (unknown.length) {
    console.error(`no scenario named ${unknown.join(', ')}; the scenarios: ${SCENARIOS.join(' ')}`);
    process.exit(2);
  }
  const emulated = REAL ? (only?.filter((n) => n !== 'connect' && !(n in RIG_SCENARIOS)) ?? []) : [];
  if (emulated.length) {
    console.error(`${emulated.join(', ')}: the emulator stands in for ${emulated.length > 1 ? 'these' : 'it'}, so the rig does not run ${emulated.length > 1 ? 'them' : 'it'} (D-1151): npm run emu:scenarios -- --only ${emulated.join(',')}. The rig's: ${Object.keys(RIG_SCENARIOS).join(' ')}`);
    process.exit(2);
  }
  if (!['full', 'boot'].includes(GATE)) {
    console.error(`--gate ${GATE}: full or boot`);
    process.exit(2);
  }
  if (!Number.isInteger(SHARDS) || SHARDS < 1 || (SHARDS > 1 && (DEVICE || flag('--install') || SHARD))) {
    console.error(`--shards ${opt('--shards')}: a whole number from 1, for emu:scenarios on the emulator only (one test rig, one run)`);
    process.exit(2);
  }
  if (SHARD && (DEVICE || !opt('--url') || !given || !only)) {
    console.error('--shard K is started by --shards N, with the firmware, --url and --only');
    process.exit(2);
  }
}
const PORT_NAME = `FM-1 (emu ${process.pid})`;

// panel ids (web/src/fm1-ui.ts BUTTONS, fm1-emu's key matrix): 14.. the note keys from F3
/** the device page's footer: the help hint's text, HELP:, before its OCT- + OCT+ keycaps (pages_ui.c foot_layout, D-1494),
 *  on every device page, a kit's too */
const FOOT_HELP = 'HELP:';
const B = { octDown: 0, octUp: 1, fx: 2, scl: 3, env: 4, lfo: 5, edit: 6, glo: 7, home: 8, save: 9, arp: 10, seq: 11, play: 12, rec: 13 };
let modern146 = opt('--controls') === 'modern146' || basename(given ?? '').startsWith('matryoshka-modern146');
const patchButtonName = button => button === B.glo ? 'GLO' : button === B.env ? 'ENV' : 'HOME';
const C4 = 14 + 7;
const BLACK = [15, 17, 19, 22, 24, 27, 29, 31];   // F#3 .. A#4's black keys: a drum grid's rows 1..8
const WHITE = [14, 16, 18, 20, 21, 23, 25, 26, 28, 30, 32, 33, 35, 37, 38, 40];   // F3 .. G5's white keys: steps 1..16 on the grid
const ENC = { select: 0, algo: 1, k1: 2, k2: 3, k3: 4, k4: 5, preset: 6 };
const QUIET = 64;
const LOUD = 1000;
/** how many times its usual time a wait for a condition may take before it counts as failed (#588: a busy machine, a
 *  second run beside this one). A wait that is met returns at once, so the slack costs time only when a check fails */
const SLACK = Number(process.env.M1_SCENARIO_SLACK ?? 3);

/** where two JSON values differ: paths with the two values, at most `n` */
function diff(a, b, path = '', out = [], n = 6) {
  if (out.length >= n) return out;
  if (typeof a !== 'object' || typeof b !== 'object' || a === null || b === null) {
    if (a !== b) out.push(`${path || '.'}: ${JSON.stringify(a)} -> ${JSON.stringify(b)}`);
    return out;
  }
  for (const k of new Set([...Object.keys(a), ...Object.keys(b)])) diff(a[k], b[k], `${path}.${k}`, out, n);
  return out;
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
/** child processes (the dev server, m1emu serve): killed however this script ends, so none is left running */
const children = [];
const own = (c) => { children.push(c); return c; };
let testBrowser;
/** a --shards run's own runners: stopped, and waited for (10 s at most), before the run lets go of the slot (D-143) */
const shardRunners = [];
const stopShards = async () => {
  const live = shardRunners.filter((c) => c.exitCode === null && c.signalCode === null);
  for (const c of live) try { c.kill('SIGTERM'); } catch { /* gone */ }
  await withDeadline(() => Promise.all(live.map((c) => new Promise((r) => c.once('exit', r)))), 10000, 'shard shutdown').catch(() => {});
  for (const c of live) try { c.kill('SIGKILL'); } catch { /* gone */ }
};
let ending = false;
process.on('exit', () => { for (const c of children) try { c.kill(); } catch { /* gone */ } });
for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(signal, async () => {
  if (ending) return;
  ending = true;
  if (existsSync(OUT)) writeFileSync(join(OUT, 'interrupted.json'), JSON.stringify({ signal, at: new Date().toISOString() }));
  await stopShards();
  await withDeadline(() => testBrowser?.close() ?? Promise.resolve(), 5000, 'browser shutdown').catch(() => {});
  process.exit(130);
});

function firmware() {
  if (given) return resolve(process.cwd(), given);
  // the CI build of this checkout's commit, else the newest of its branch, else the newest of main
  const dir = join(ROOT, 'build/emu/bridge/ci');
  const git = (a) => (spawnSync('git', a, { cwd: ROOT, encoding: 'utf8' }).stdout ?? '').trim();
  const tries = [['--commit', git(['rev-parse', 'HEAD'])], ['--branch', git(['rev-parse', '--abbrev-ref', 'HEAD'])], ['--branch', 'main']]
    .filter(([, v]) => v && v !== 'HEAD');
  for (const [f, v] of tries) {
    const id = spawnSync('gh', ['run', 'list', '-R', REPO, '--workflow', 'firmware', f, v, '--status', 'success', '-L', '1',
      '--json', 'databaseId', '--jq', '.[0].databaseId'], { encoding: 'utf8' });
    if (id.status !== 0 || !id.stdout.trim()) continue;
    rmSync(dir, { recursive: true, force: true });  // gh run download refuses to overwrite
    mkdirSync(dir, { recursive: true });
    spawnSync('gh', ['run', 'download', id.stdout.trim(), '-R', REPO, '-n', 'matryoshka-emu-midi', '-D', dir], { stdio: 'inherit' });
    if (existsSync(join(dir, 'matryoshka-emu.bin'))) {
      console.log(`firmware: CI run ${id.stdout.trim()} (${f.slice(2)} ${v}), artifact matryoshka-emu-midi`);
      return join(dir, 'matryoshka-emu.bin');
    }
  }
  throw new Error('no M1_EMU_MIDI firmware: pass a matryoshka-emu.bin (CI artifact matryoshka-emu-midi; needs gh to fetch it)');
}

function buildEmu() {
  const isa = spawnSync('tools/emu/isa_fix.sh', { cwd: ROOT, encoding: 'utf8', stdio: ['ignore', 'pipe', 'inherit'] });
  if (isa.status !== 0) throw new Error('tools/emu/isa_fix.sh failed');
  const r = spawnSync('cargo', ['build', '--release', '--quiet', '--manifest-path', 'tools/emu/Cargo.toml', '--config', isa.stdout.trim()],
    { cwd: ROOT, stdio: 'inherit' });
  if (r.status !== 0) throw new Error('cargo build of tools/emu failed');
  return join(ROOT, 'tools/emu/target/release/m1emu');
}

const freePort = () => new Promise((res) => {
  const s = createServer();
  s.listen(0, '::1', () => { const p = s.address().port; s.close(() => res(p)); });
});

/** what both targets do with these (Emu's own, RigTarget's through the device test mode). Waits after a panel action
 *  count on the FM-1's clock (`elapse`), and waits for something to show poll a condition up to a limit times SLACK (#588):
 *  the emulator falls behind the wall clock under load, so a wall-clock wait after a press could end before the FM-1 got
 *  there */
class Target {
  /** the keys this script holds down: let go before each scenario (`fresh`), so a failed one leaves none held */
  held = new Set();
  key(id, down) {
    if (down) this.held.add(id);
    else this.held.delete(id);
    return this.down(id, down);
  }
  /** press and let go; resolves once the key is up again (a press of a key still held would be no press) */
  async tap(id, hold = 80) { await this.press(id, hold); await this.elapse(hold + 120); }
  /** the loudest output while `id` (a note key) is held for `ms` */
  async notePeak(id = C4, ms = 400) {
    const m = await this.mark();
    await this.key(id, true);
    await this.elapse(ms);
    const p = await this.peak(m);
    await this.key(id, false);
    await this.elapse(150);
    return p;
  }
  /** the loudest output of `id` (a note key) held, from `skip` ms after the press for `ms` more: the level the note holds
   *  once its attack and decay are past, the same at every press (#1485: a note's first few ms peak wherever the free
   *  oscillator's phase happens to be, so the peak of a short attack scattered by a factor of six between presses) */
  async heldPeak(id = C4, skip = 300, ms = 100) {
    await this.key(id, true);
    await this.elapse(skip);
    const m = await this.mark();
    await this.elapse(ms);
    const p = await this.peak(m);
    await this.key(id, false);
    await this.elapse(150);
    return p;
  }
  /** let `ms` pass on the FM-1 (a real one: the wall clock; the emulator overrides it with its own time) */
  elapse(ms) { return sleep(ms); }
  /** the FM-1's time in ms (a real one: the wall clock; the emulator: its own) */
  now() { return Date.now(); }
  /** wait until `f()` holds, up to `ms` (times SLACK) on the FM-1's clock, polling every 100 ms of it; whether it held */
  async waitFor(f, ms) {
    const end = (await this.now()) + ms * SLACK;
    do {
      if (await f()) return true;
      await this.elapse(100);
    } while ((await this.now()) < end);
    return !!(await f());
  }
  /** the output's peak in `n` windows of about `ms` each: [ms since the first window began, peak, gap] per window (#368:
   *  how long a note sounds; the rig's windows are a round trip longer, hence the times, which are when each answer came).
   *  A window that took far longer is left out (#385): now and then a TEST_PEAK gets no answer, the rig's link asks again
   *  2 s later, and that answer holds the loudest sample of the whole 2 s, so it read as one window at a hit's level out
   *  of nowhere. The window after it says so (`gap`): what happened in the gap is unknown (#520). */
  async windows(n, ms) {
    const out = [];
    const t0 = Date.now();
    await this.mark();
    let last = Date.now(), gap = false;
    for (let i = 0; i < n; i++) {
      await sleep(ms);
      const p = await this.peak();
      const now = Date.now();
      if (now - last > ms + 500) {
        console.log(`  note: a window of ${now - last} ms left out (a TEST_PEAK asked again, #385)`);
        gap = true;
      } else {
        out.push([now - t0, p, gap]);
        gap = false;
      }
      last = now;
    }
    return out;
  }
  /** wait up to `ms` (times SLACK) for `s` on the LCD */
  waitText(s, ms = 3000) { return this.waitFor(() => this.text(s), ms); }
  /** wait up to `ms` for the FM-1's own device page (the help hint in the footer, D-1494),
   *  not the sandbox page, which has the same footer with SANDBOX in it (D-232) */
  waitOwnPage(ms = 3000) { return this.waitFor(async () => (await this.text(FOOT_HELP)) && !(await this.text('SANDBOX')), ms); }
  /** wait up to `ms` for the sandbox page with the editor's page on it (D-232): a device page (the help hint in the footer)
   *  with SANDBOX where the patch's name goes, and not the card that shows before the first page */
  waitSandboxPage(ms = 3000) {
    return this.waitFor(async () => (await this.text('SANDBOX')) && (await this.text(FOOT_HELP)) && !(await this.text('KEYS AND KNOBS')), ms);
  }
  /** the screen's texts as drawn (TEST_SCREEN; the emulator's through the rig's page on its port, `rp`) */
  async texts() { return (await this.screen()).texts.map((t) => t.s); }
  /** `s` is one of the screen's texts, whole (`text` also takes a part of one: MONO is part of MONO L) */
  async shows(s) { return (await this.texts()).includes(s); }
  /** wait up to `ms` (times SLACK) for `s` as a whole text */
  waitShows(s, ms = 3000) { return this.waitFor(() => this.shows(s), ms); }
  /** DIAG page n's bytes as 32-bit words (main.c m1_diag) */
  async diagWords(n) {
    const b = await this.diag(n);
    return Array.from({ length: b.length >> 2 }, (_, i) => (b[4 * i] | b[4 * i + 1] << 8 | b[4 * i + 2] << 16 | b[4 * i + 3] << 24) >>> 0);
  }
}

/** a real FM-1 (or the emulator) over the editor link's device test mode (#291): the rig's page (dev/rig-client.ts) */
class RigTarget extends Target {
  constructor(page) { super(); this.page = page; this.rp = page; }
  info() { return this.page.evaluate(() => window.__rig.info()); }
  diag(n) { return this.page.evaluate((x) => window.__rig.diag(x), n); }
  /** a recording of what the FM-1 plays: its USB audio on this Mac (audio-capture.mjs), the input at the rig's USB
   *  location (`audioInput`; by its name while the rig is the one FM-1 connected); `audioWhy` says why there is none.
   *  { stop() } or { why } */
  async record(name) {
    if (this.audioWhy) return { why: this.audioWhy };
    // (USB audio is taken after MASTER: with the knob all the way down it is silent, and the volume never fails a check, D-125;
    // not while the device test mode holds it at a fixed level, #1170: device-check.mjs recorded)
    const pk = await this.page.evaluate(() => window.__rig.peak());
    if (pk.masterDown && !pk.usbFixed) return { why: 'MASTER down (the USB audio comes after it)' };
    return startCapture(join(OUT, `${name}.wav`), this.audioInput);
  }
  press(id, hold) { return this.page.evaluate(([i, h]) => window.__rig.tap(i, h), [id, hold]); }
  down(id, down) { return this.page.evaluate(([i, d]) => window.__rig.key(i, d), [id, down]); }
  turn(enc, clicks) { return this.page.evaluate(([e, c]) => window.__rig.turn(e, c), [enc, clicks]); }
  screen() { return this.page.evaluate(() => window.__rig.screen()); }
  async text(s) { return (await this.screen()).texts.some((t) => t.s.includes(s.trim()) && (s === s.trim() || `${t.s} `.includes(s))); }
  async mark() { await this.page.evaluate(() => window.__rig.peak()); return 0; }   // (reads and so resets the peak)
  async peak() { return (await this.page.evaluate(() => window.__rig.peak())).peak; }
  async snap(name) { writeFileSync(join(OUT, `${name}.json`), JSON.stringify(await this.screen(), null, 1)); }
  quit() {}
  /** back to a device page from wherever the FM-1 was left (the menu, SEQ, the environment, the SONG page): HOME taps,
   *  one step back each (on a device page a tap moves to its first page or the patch's home page, #391, and the screen
   *  already reports page 0), reading the screen between; false after `tries` */
  async home(tries = 6, bootMs = 20000) {
    const t0 = Date.now();
    for (let i = 0; ; ) {
      const h = await this.screen();
      if (h.booting) {                              // (the boot screen: wait, it is no wrong page)
        if (Date.now() - t0 > bootMs) return false;
        await sleep(500);
        continue;
      }
      if (h.page === 0) return true;
      if (i++ >= tries) return false;
      await this.tap(B.home);
      await this.elapse(300);
    }
  }
}

/** m1emu serve: one command line out, one answer line back (serve.rs) */
class Emu extends Target {
  constructor(bin, fw) {
    super();
    this.proc = own(spawn(bin, ['serve', fw, '--name', PORT_NAME, '--factory', factoryFor(ROOT, fw)],   // (the image's, D-1962)
      { cwd: ROOT, stdio: ['pipe', 'pipe', 'inherit'] }));
    this.cutSysex = 0;
    this.channel = new EmuChannel(this.proc, { onComment: (line) => {
      console.log(`  emu ${line.slice(2)}`);
      if (line.includes('ended without F7')) this.cutSysex++;
    } });
    this.ready = this.channel.ready;
  }
  cmd(line) { return this.channel.cmd(line); }
  press(id, hold) { return this.cmd(`tap ${id} ${hold}`); }
  down(id, down) { return this.cmd(`key ${id} ${down ? 1 : 0}`); }
  turn(enc, clicks) { return this.cmd(`turn ${enc} ${clicks}`); }
  async text(s) { return (await this.cmd(`text ${s}`)) === 'text 1'; }
  async mark() { return Number((await this.cmd('mark')).split(' ')[1]); }
  async peak(m) { return Number((await this.cmd(`peak ${m}`)).split(' ')[1]); }
  snap(name) { return this.cmd(`snap ${join(OUT, `${name}.png`)}`); }
  /** emulated time (the checks below count in it: the interpreter runs slower than the wall clock) */
  async ms() { return Number((await this.cmd('ms')).split(' ')[1]); }
  /** The bridge parses integer milliseconds only. A fractional beat would wait zero. */
  wait(ms) { return this.cmd(`wait ${Math.round(ms)}`); }
  /** (Target's, in emulated ms: the interpreter falls behind the wall clock under load, #487, so a key held for a wall
   *  clock time was held for less on the FM-1) */
  elapse(ms) { return this.wait(ms); }
  now() { return this.ms(); }
  /** (Target's, as one `until`: the LCD looked at every 10 emulated ms) */
  async waitText(s, ms = 3000) { return (await this.until(Math.round(ms * SLACK), s)) !== null; }
  /** back to a device page (its own, or the sandbox page) from wherever a scenario left the FM-1: HOME taps, one step
   *  back each, none when a device page shows (there a tap would move to its first page); false after `tries` */
  async home(tries = 6) {
    for (let i = 0; ; i++) {
      if (await this.text(FOOT_HELP)) return true;
      if (i >= tries) return false;
      await this.tap(B.home);
      await this.elapse(300);
    }
  }
  /** (Target's, in emulated ms: exact windows) */
  async windows(n, ms) {
    const out = [];
    let m = await this.mark();
    for (let i = 0; i < n; i++) {
      await this.wait(ms);
      out.push([(i + 1) * ms, await this.peak(m)]);
      m = await this.mark();
    }
    return out;
  }
  /** the emulated ms until `s` is on the LCD, null if not within `ms` */
  async until(ms, s) { const [, seen, n] = (await this.cmd(`until ${ms} ${s}`)).split(' '); return seen === '1' ? Number(n) : null; }
  /** a host that takes nothing from the FM-1 (a computer where no app reads its MIDI, #375), or one that reads again */
  deaf(on) { return this.cmd(`deaf ${on ? 1 : 0}`); }
  /** (Target's, through the rig's page on the emulator's port: TEST_SCREEN, DIAG; main makes it before the editor's page
   *  when a scenario of device-check.mjs runs) */
  screen() { if (!this.rp) throw new Error('no rig page on the emulator\'s port'); return this.rp.evaluate(() => window.__rig.screen()); }
  diag(n) { if (!this.rp) throw new Error('no rig page on the emulator\'s port'); return this.rp.evaluate((x) => window.__rig.diag(x), n); }
  /** a recording of the FM-1's I2S output (the emulator's audio from now until stop(), as `wav` writes it) */
  async record(name) {
    const m = await this.mark(), file = join(OUT, `${name}.wav`);
    return { stop: async () => { await this.cmd(`wav ${m} ${file}`); return parseWav(readFileSync(file)); } };
  }
  quit() { try { this.proc.stdin.write('quit\n'); } catch { /* gone */ } }
}

// ---- the page: only the emulator's MIDI ports, a dev hook (main.ts __m1test)
const FILTER_MIDI = (only) => {
  const orig = navigator.requestMIDIAccess?.bind(navigator);
  if (!orig) return;
  navigator.requestMIDIAccess = async (o) => {
    const a = await orig(o);
    if (only.except && location.pathname === only.except) return a;   // (the rig's page tells the rig from other FM-1s itself)
    const keep = (m) => new Map([...m].filter(([, p]) => (only.ids ? only.ids.includes(p.id) : p.name === only.name)));
    window.__midiLog = window.__midiLog ?? [];
    window.__midiLogged = window.__midiLogged ?? new Set();
    for (const p of keep(a.inputs).values()) {
      if (window.__midiLogged.has(p.id)) continue;
      window.__midiLogged.add(p.id);
      p.addEventListener('midimessage', (e) => {
        if (e.data[0] === 0xb0) window.__midiLog.push([Math.round(performance.now()), ...e.data]);
        else if ((e.data[0] & 0xe0) === 0x80 || (e.data[0] & 0xf0) === 0xb0) {   // #1053: the FM-1's notes; D-1366: a Note Out's (with their times); D-1368: its CCs (channels 2..16)
          (window.__noteLog = window.__noteLog ?? []).push(Array.from(e.data));
          (window.__noteAt = window.__noteAt ?? []).push(e.timeStamp || performance.now());
        }
        else if (e.data[0] === 0xf8) (window.__clockLog = window.__clockLog ?? []).push(e.timeStamp || performance.now());   // #473: the FM-1's clock
        // (the FM-1's SysEx: the tuning scenario's own access; this one's may be input.ts's, asked without sysex, which sees none)
      });
    }
    // what the editor sends: the protocol's command bytes (F0 7D 4D 31 CMD ..), for the reports
    window.__sent = window.__sent ?? [];
    for (const p of keep(a.outputs).values()) {
      if (p.__wrapped) continue;
      const send = p.send.bind(p);
      p.send = (d, t) => { if (d[0] === 0xf0 && d[1] === 0x7d) window.__sent.push([Math.round(performance.now()), d[4], d.length, Array.from(d.slice(5, 9))]); return send(d, t); };
      p.__wrapped = true;
      window.__m1out = p;                               // (a raw frame to the FM-1: olderDrawerPreset's 1.33-style PRESET_PUT)
    }
    return new Proxy(a, {
      get(t, k) {
        if (k === 'inputs') return keep(t.inputs);
        if (k === 'outputs') return keep(t.outputs);
        const v = Reflect.get(t, k, t);
        return typeof v === 'function' ? v.bind(t) : v;
      },
      set(t, k, v) { return Reflect.set(t, k, v, t); },
    });
  };
};

const results = [];
/** the scenario running and when its last check came: each check records its scenario and the wall ms it took (`ms`,
 *  since the scenario's previous check or its start), timings.json each scenario's wall and emulated time */
const clock = { scenario: null, last: 0 };
const record = (r) => { results.push(stamp(r, clock, Date.now())); writeFileSync(join(OUT, 'results.json'), JSON.stringify(results, null, 1)); };
async function check(name, ok, detail = '') {
  record({ name, status: ok ? 'pass' : 'fail', ok, detail });
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${detail ? `: ${detail}` : ''}`);
}
/** a check that hears the FM-1. It needs MASTER up only on a rig whose TEST_PEAK reads after MASTER (firmware without INFO
 *  feature bit 10): there a silent result is skipped, not failed, since a knob left down is no fault (the owner's rule:
 *  the run never stops for the volume) */
let masterMatters = false;
async function loudCheck(name, p, ok, detail) {
  if (!ok && masterMatters && p < QUIET) {
    record({ name, status: 'skip', ok: true, skipped: true, reason: 'MASTER down', detail });
    console.log(`SKIP ${name}: MASTER down? (this firmware reads its peak after MASTER) ${detail}`);
    return;
  }
  await check(name, ok, detail);
}
/** a check this target cannot make (the rig's USB audio while another FM-1 is connected, the analog mix on the rig): counted
 *  apart, as MASTER down is, and no failure */
async function skip(name, reason) {
  record({ name, status: 'skip', ok: true, skipped: true, reason });
  console.log(`SKIP ${name}: ${reason}`);
}
/** wait until `f()` gives something, up to `ms` times SLACK on the wall clock (the editor's side of the link); that, or the
 *  last `f()` */
const until = async (f, ms = 3000) => {
  const t = Date.now();
  do {
    const v = await f();
    if (v) return v;
    await sleep(100);
  } while (Date.now() - t < ms * SLACK);
  return f();
};

/** A passed run of these scenarios on an M1_EMU_MIDI build, kept next to the download (#588, as smoke.passed): the file
 *  `scenarios.passed` in build/flash/<run>/ (the folder above emu-midi/; else the build's own folder) holds the build's
 *  sha256, written by a run of every scenario that passed. `--install` skips the rerun when it matches */
const sha256 = (f) => createHash('sha256').update(readFileSync(f)).digest('hex');
const scenariosMark = (bin) => join(basename(dirname(bin)) === 'emu-midi' ? dirname(dirname(bin)) : dirname(bin),
  basename(bin).startsWith('matryoshka-legacy') ? 'scenarios-legacy.passed'
    : basename(bin).startsWith('matryoshka-modern146') ? 'scenarios-modern146.passed' : 'scenarios.passed');
const scenariosPassed = (bin) => {
  try { return readFileSync(scenariosMark(bin), 'utf8').split('\n')[0] === sha256(bin); } catch { return false; }
};

// fm1_install.py's Python (mido + python-rtmidi): build/venv, this checkout's or the main checkout's (npm run flash -- --info sets it up)
const NO_VENV = 'build/venv is missing (here and in the main checkout): run npm run flash -- --info once (it sets it up)';

async function launch(url) {
  const browser = await chromium.launch({ channel: 'chrome', headless: !flag('--headed'), args: ['--autoplay-policy=no-user-gesture-required'] });
  const context = await browser.newContext({ viewport: { width: 1400, height: 900 } });
  await context.grantPermissions(['midi', 'midi-sysex'], { origin: new URL(url).origin });
  return { browser, context };
}

/** --install RUN: that firmware CI run onto the rig, once the gate passed on its builds: fm1_install.py --rig, which sees
 *  only the ports at the rig's USB location and installs only when the rig's mark reads back there (#698); a rig
 *  registered without its location must be the one FM-1 connected, as before (the installer then takes the first FM-1
 *  that answers). The gate (`--gate`): boot (the default) = the boot check, emu:boot (D-123: the rig only; D-141: its
 *  candidate runs); full = emu:smoke and these scenarios on the run's builds (D-144) */
async function installOnRig(run, url) {
  console.log(`-- install: firmware CI run ${run} on the rig (gate: ${GATE === 'boot' ? 'the boot check, emu:boot' : 'emu:smoke and emu:scenarios'})`);
  const dir = await download(run);
  const stem = modern146 ? 'matryoshka-modern146' : opt('--controls') === 'legacy' ? 'matryoshka-legacy' : 'matryoshka';
  const pkg = join(dir, `${stem}.fwsc`);
  const evidence = gateDir(dir, stem);
  if (!existsSync(pkg)) throw new Error(`run ${run} has no ${stem}.fwsc: nothing installed`);
  if (GATE === 'boot') {
    console.log('emu:boot on its builds (about 30 s)');
    if (!(await boot(dir, stem))) throw new Error(`the gate: the boot check failed on run ${run} (${evidence}/boot.log): nothing installed`);
  } else {
    if (smokeState(dir, stem) !== 'passed') {
      console.log('emu:smoke on its build (about four minutes)');
      if (!(await smoke(dir, stem))) throw new Error(`the gate: emu:smoke failed on run ${run} (${evidence}/smoke.log): nothing installed`);
    }
    const emuBin = await downloadEmuMidi(run, dir, stem);
    if (!emuBin) throw new Error(`run ${run} has no ${stem}-emu.bin: no gate, nothing installed`);
    if (scenariosPassed(emuBin)) console.log(`emu:scenarios passed on its M1_EMU_MIDI build before (${scenariosMark(emuBin)}, the same sha256): not run again`);
    else {
      console.log('emu:scenarios on its M1_EMU_MIDI build (about five minutes)');
      if (spawnSync('node', [fileURLToPath(import.meta.url), emuBin], { cwd: join(ROOT, 'web'), stdio: 'inherit' }).status !== 0)
        throw new Error(`the gate: emu:scenarios failed on run ${run}: nothing installed`);
    }
  }
  // the gate's own emulator ("FM-1 (emu …)") can outlive its run by a moment: wait for its port to go, so it is not counted as
  // a second FM-1 (the first try on the owner's rig was refused for it); a real second FM-1 still refuses the install below
  const PY = venvPython();
  if (!PY) throw new Error(NO_VENV);
  const emuPorts = () => spawnSync(PY, ['-c', 'import mido; print(sum("(emu " in n for n in mido.get_input_names()))'], { encoding: 'utf8' }).stdout.trim();
  for (let t = Date.now(); emuPorts() !== '0' && Date.now() - t < 15000; ) await sleep(500);
  const pinned = !!loadRig()?.usbLocation;
  const { browser, context } = await launch(url);
  try {
    const page = await rigPage(context, url);
    const s = await survey(page);
    if (!s.rig) throw new Error('the registered rig is not connected: nothing installed');
    if (!pinned && (s.ports !== 1 || s.pairs.length !== 1))
      throw new Error(`${s.ports} FM-1 ports are connected and the rig's USB location is not recorded: the rig must be the only FM-1 for an install (unplug the other, or register the rig again with it alone to record its location): nothing installed`);
    if (pinned && s.pairs.length > 1) console.log(`  ${s.pairs.length - 1} other FM-1${s.pairs.length === 2 ? '' : 's'} connected: the installer sees only the rig's USB location (${loadRig().usbLocation})`);
    await page.evaluate((p) => window.__rig.pick(p), s.rig);
    await ensureRigIgnored(new RigTarget(page), B, ENC, true);
  } finally {
    await browser.close();
  }
  console.log(`installing ${pkg} on the rig`);
  const how = pinned ? ['--rig'] : [];
  if (spawnSync(PY, [join(ROOT, 'tools/fm1_install.py'), pkg, '--yes', ...how], { cwd: ROOT, stdio: 'inherit' }).status !== 0)
    throw new Error(`fm1_install.py failed (if the rig is in update mode, it stays there until an install finishes: tools/fm1_install.py ${pkg}${pinned ? ` --location ${loadRig().usbLocation}` : ''})`);
  await sleep(4000);   // (its restart)
  const gate = GATE === 'boot' ? 'boot (emu:boot, D-123: the rig only)' : 'full (emu:smoke and emu:scenarios, D-144)';
  writeFileSync(join(OUT, 'install.json'), JSON.stringify({ run: String(run), package: basename(pkg), gate: GATE, at: new Date().toISOString() }, null, 1));
  console.log(`installed run ${run} on the rig; the gate it passed: ${gate}`);
  return gate;
}

/** this checkout's dev server on a free port: { url, vite } */
async function devServer() {
  const port = await freePort();
  const vite = own(spawn(process.execPath, [join(ROOT, 'web/node_modules/vite/bin/vite.js'), '--port', String(port), '--strictPort', '--host', '::1'], { cwd: join(ROOT, 'web'), stdio: ['ignore', 'pipe', 'inherit'], env: DEV_ENV }));
  await withDeadline(() => new Promise((res, reject) => {
    vite.on('error', reject);
    vite.on('exit', (code) => reject(new Error(`vite exited (${code}) before readiness`)));
    vite.stdout.on('data', (d) => { if (/ready in|Local:/.test(String(d))) res(); });
  }), 60000, 'dev server startup');
  vite.stdout.on('data', (d) => { for (const l of String(d).split('\n')) if (/reload|optimiz/i.test(l)) console.log(`  note (vite): ${l.trim()}`); });
  return { url: `http://[::1]:${port}/`, vite };
}

/** --shards N: the scenarios dealt over N runners of this script (`--shard K`), each with its own emulator and browser
 *  on one dev server, all inside the one emulator slot. Each runner opens the editor and syncs first (`connect`). The
 *  deal evens out the scenarios' times in the last run's timings.json (planShards). The runners' checks come together
 *  in results.json and timings.json here, each with its shard; their snapshots stay in shard-K/. A run of every
 *  scenario that passes marks its build, as a run in one emulator does */
async function runShards() {
  const release = await acquireEmulatorSlot();
  const fw = firmware();
  console.log(`firmware: ${fw}`);
  const before = Object.fromEntries((readJson(join(OUT, 'timings.json')) ?? []).map((t) => [t.scenario, t.wallMs]));
  rmSync(OUT, { recursive: true, force: true });
  mkdirSync(OUT, { recursive: true });
  if (!only) rmSync(scenariosMark(fw), { force: true });
  const names = SCENARIOS.filter((n) => n !== 'connect' && (only ? only.includes(n) : !PER_PR_SCENARIOS.includes(n)));
  const plan = planShards(names, SHARDS, before);
  writeFileSync(join(OUT, 'run.json'), JSON.stringify({ firmware: fw, sha256: sha256(fw), scenarios: only ?? 'all', shards: plan.map((s) => s.names), started: new Date().toISOString() }, null, 1));
  buildEmu();
  if (spawnSync('npm', ['run', '-s', 'fm1-wasm'], { cwd: join(ROOT, 'web'), stdio: 'inherit' }).status !== 0) throw new Error('npm run fm1-wasm failed');
  const { url, vite } = opt('--url') ? { url: opt('--url') } : await devServer();
  console.log(`editor: ${url}; ${plan.length} shards: ${plan.map((s, i) => `[${i + 1}] ${s.names.length} scenarios`).join(', ')}`);
  const started = Date.now();
  // --smoke APP (D-143): a frozen candidate's emu:smoke on its release app, beside the shards in the same slot; its output
  // goes to build/emu/smoke.log
  const smokeApp = opt('--smoke') && resolve(process.cwd(), opt('--smoke'));
  const smokeLog = join(ROOT, 'build/emu/smoke.log');
  const smokeRun = smokeApp ? (mkdirSync(dirname(smokeLog), { recursive: true }), runEmulatorProcess('sh', [join(ROOT, 'tools/emu_smoke.sh'), smokeApp],
    { cwd: ROOT, stdio: ['ignore', openSync(smokeLog, 'w'), openSync(smokeLog, 'a')], log: () => {} })) : null;
  if (smokeApp) console.log(`emu:smoke on ${smokeApp} beside the scenarios (${smokeLog})`);
  const exits = await Promise.all(plan.map((s, i) => new Promise((res) => {
    const k = i + 1;
    const c = own(spawn(process.execPath, [fileURLToPath(import.meta.url), fw, '--only', ['connect', ...s.names].join(','), '--url', url, '--shard', String(k),
      ...(flag('--headed') ? ['--headed'] : [])], { cwd: join(ROOT, 'web'), stdio: ['ignore', 'pipe', 'pipe'] }));
    shardRunners.push(c);
    for (const stream of [c.stdout, c.stderr]) createInterface({ input: stream }).on('line', (l) => console.log(`[${k}] ${l}`));
    c.on('exit', (code, signal) => res(code ?? (signal ? 128 : 1)));
  })));
  vite?.kill();
  const shards = exits.map((exit, i) => ({ exit, results: readJson(join(OUT, `shard-${i + 1}`, 'results.json')) ?? [] }));
  const merged = mergeShards(names, shards);
  writeFileSync(join(OUT, 'results.json'), JSON.stringify(merged, null, 1));
  const timings = shards.flatMap((_, i) => (readJson(join(OUT, `shard-${i + 1}`, 'timings.json')) ?? []).map((t) => ({ ...t, shard: i + 1 })));
  writeFileSync(join(OUT, 'timings.json'), JSON.stringify(timings, null, 1));
  const failed = merged.filter((r) => !r.ok), skipped = merged.filter((r) => r.skipped);
  if (!only) {
    if (!failed.length) writeFileSync(scenariosMark(fw), `${sha256(fw)}\n${new Date().toISOString()}\n`);
    else rmSync(scenariosMark(fw), { force: true });
  }
  const smokeExit = smokeRun ? await smokeRun : null;
  release();
  console.log(`\n${plan.length} shards in ${((Date.now() - started) / 1000).toFixed(0)} s (each: ${exits.map((e, i) => `[${i + 1}] exit ${e}`).join(', ')})`);
  if (smokeRun) console.log(`emu:smoke: ${smokeExit === 0 ? 'passed' : `FAILED (exit ${smokeExit})`}; ${readFileSync(smokeLog, 'utf8').split('\n').find((l) => / checks, \d+ failed/.test(l)) ?? ''} (${smokeLog})`);
  console.log(`${merged.length - failed.length - skipped.length} of ${merged.length} checks passed${skipped.length ? `, ${skipped.length} skipped (${skipped.map((f) => `${f.name}: ${f.reason}`).join('; ')})` : ''}${failed.length ? `; failed: ${failed.map((f) => `[${f.shard}] ${f.name}`).join('; ')}` : ''}`);
  process.exit(failed.length || (smokeRun && smokeExit !== 0) ? 1 : 0);
}

async function main() {
  if (flag('--controls') && (!opt('--install') || !['legacy', 'new', 'modern146'].includes(opt('--controls'))))
    throw new Error('--controls legacy|new|modern146 goes with --install RUN');
  if (opt('--gate') && !flag('--install')) throw new Error('--gate goes with --install RUN');
  if (flag('--install') && !REAL) throw new Error('--install is for the rig: npm run device:scenarios -- --install RUN');
  if (REAL && !loadRig()) throw new Error('no rig registered: connect the rig alone and run npm run rig -- register');
  if (opt('--smoke') && (SHARDS < 2 || only)) throw new Error('--smoke APP goes with a full run over several emulators (D-143)');
  if (SHARDS > 1) return runShards();
  const runStart = Date.now();
  if (!REAL && !SHARD) await acquireEmulatorSlot();   // (a shard runs inside its --shards run's slot)
  const fw = REAL ? null : firmware();
  if (fw) console.log(`firmware: ${fw}`);
  rmSync(OUT, { recursive: true, force: true });
  mkdirSync(OUT, { recursive: true });
  if (fw && !DEVICE && !only) rmSync(scenariosMark(fw), { force: true });
  writeFileSync(join(OUT, 'run.json'), JSON.stringify({ firmware: fw, sha256: fw ? sha256(fw) : null, scenarios: only ?? 'all', started: new Date().toISOString() }, null, 1));
  const m1emu = REAL ? null : SHARD ? join(ROOT, 'tools/emu/target/release/m1emu') : buildEmu();
  // the editor's copy of the panel logic (the FM-1 tab, following the FM-1): built from this checkout, not committed
  if (!SHARD && spawnSync('npm', ['run', '-s', 'fm1-wasm'], { cwd: join(ROOT, 'web'), stdio: 'inherit' }).status !== 0) throw new Error('npm run fm1-wasm failed');

  let url = opt('--url');
  let vite;
  if (!url) ({ url, vite } = await devServer());
  console.log(`editor: ${url}`);
  let installedGate = null;
  if (flag('--install')) {
    try {
      installedGate = await installOnRig(opt('--install'), url);
    } catch (e) {
      vite?.kill();
      throw e;
    }
  }

  let emuProc = null;
  if (!REAL) {
    emuProc = new Emu(m1emu, fw);
    await emuProc.ready;
    await emuProc.elapse(1500);   // the boot screen, then the device page (on its clock)
  }

  const { browser, context } = await launch(url);
  testBrowser = browser;
  let emu = emuProc;
  let rigAudioWhy = '', rigAudioIn = 'Matryoshka';
  if (DEVICE) {
    if (!REAL || opt('--port')) await context.addInitScript(FILTER_MIDI, { name: REAL ? opt('--port') : PORT_NAME });
    // the test tools' page: the editor connects to the rig though it is set to ignore the editor (#702, protocol.ts rigTools)
    await context.addInitScript(() => { window.__m1RigTools = true; });
    const rp = await rigPage(context, url);
    let pair;
    if (REAL) {
      const s = await pickRig(rp);
      pair = s.rig;
      if (installedGate && (pair.info?.layout !== (opt('--controls') === 'legacy' ? 'classic' : 'modern')
          || !!pair.info?.modern146 !== modern146))
        throw new Error(`installed image mismatch: INFO reports ${pair.info?.layout ?? 'no layout'}`);
      modern146 = !!pair.info?.modern146;
      console.log(`rig: ${fm1Label(pair)};${s.pairs.length - 1} other FM-1${s.pairs.length === 2 ? '' : 's'} left alone`);
      masterMatters = !((pair.info?.features ?? 0) & 1024);   // (protocol.ts FEATURE_PEAK_PRE)
      await context.addInitScript(FILTER_MIDI, { ids: [pair.inId, pair.outId], except: '/__rig' });
      // the rig's USB audio: the input at its USB location when the mark reads back there (#698); else by its name, which
      // only works while it is the one FM-1 connected (D-140)
      const alone = s.pairs.length === 1 && s.ports === 1;
      const at = rigAtLocation();
      rigAudioIn = at.ok ? `usb-location:${audioLocation(at.location)}` : 'Matryoshka';
      rigAudioWhy = at.ok || alone ? '' : `${s.pairs.length} FM-1s connected and ${at.why}: which audio input is the rig's is not known`;
      if (!at.ok && loadRig()?.usbLocation) console.log(`  note: ${at.why}`);
    } else {
      [pair] = await rp.evaluate(() => window.__rig.pairs());
      if (!pair) throw new Error('the emulated FM-1 did not answer on its port');
      await rp.evaluate((x) => window.__rig.pick(x), pair);
    }
    emu = new RigTarget(rp);
    emu.audioWhy = REAL ? rigAudioWhy : 'the emulator through the device test mode has no USB audio';
    emu.audioInput = rigAudioIn;
    await ensureRigIgnored(emu, B, ENC, true);
    // a known start: the device page (the owner's rig was once left on HOME held's SYSTEM page, and every check failed)
    if (!(await emu.home())) { const h = await emu.screen(); throw new Error(`the FM-1 did not come back to its device page with HOME (screen page ${h.page}${h.booting ? ', still booting' : ''}): bring it there by hand and run again`); }
    // MASTER does not matter to the checks (TEST_PEAK reads before it), but say so when nothing can be heard
    if ((await rp.evaluate(() => window.__rig.peak())).masterDown) console.log('  note: MASTER is all the way down: the checks do not depend on it, but you will hear nothing');
  } else {
    await context.addInitScript(FILTER_MIDI, { name: PORT_NAME });
    // the device check's scenarios read the screen's texts and DIAG pages: through the rig's page on the emulator's port,
    // made before the editor's page (its HELLO goes out before the editor connects, as with --via-emu); a shard or a part
    // always, for the main stack's canary at its end
    if (!only || SHARD || PART || only.some((n) => CHECK_SCENARIOS.includes(n) || RP_SCENARIOS.includes(n))) {
      const rp = await rigPage(context, url);
      const [pair] = await rp.evaluate(() => window.__rig.pairs());
      if (!pair) throw new Error('the emulated FM-1 did not answer on its port');
      await rp.evaluate((x) => window.__rig.pick(x), pair);
      emu.rp = rp;
    }
  }
  // after power-on the quick start shows over the first page (D-247) and takes the panel until HOME closes it
  if (await emu.waitText('QUICK START', (DEVICE ? 1000 : 8000) / SLACK)) {   // (a probe: not stretched by SLACK)
    await emu.tap(B.home);
    await emu.elapse(300);
  }
  // the keys' octave back to 0: pitches count from it (the owner's rig was left at OCT + after a by-hand check, 2026-11-06,
  // and every device-page check failed). The screen does not show it (D-1494: the OCT lights do), so OCT- three times
  // reaches -3 from anywhere and OCT+ three times 0; where the black keys play drum banks OCT picks the bank instead
  // (D-520), left on the last by then (the last press's nudge names its ROWS), and OCT- three times more brings the first
  // back. After the quick start, which hides the footer: a run that installs firmware boots into it (1.14.0's first rig
  // run kept - OCT)
  if (DEVICE) {
    for (const b of [B.octDown, B.octDown, B.octDown, B.octUp, B.octUp, B.octUp]) {
      await emu.tap(b);
      await emu.elapse(150);
    }
    if (await emu.text('ROWS ')) for (let i = 0; i < 3; i++) { await emu.tap(B.octDown); await emu.elapse(150); }
  }
  // #779: the settings the checks count on, whatever a run before left. A failed run once left the rig with MIDI OUT off
  // and COUNT-IN at 1 BAR, both saved, and every later run failed its clock, sandbox and live-take checks. The emulator
  // starts from its defaults each run
  if (DEVICE) await settingsFixture();
  /** the editor's page: its errors, and a load after its first (a reload drops the link to the FM-1: say when) */
  const watch = (p) => {
    let loaded = 0;
    p.on('pageerror', (e) => console.log(`  page error: ${e.message}`));
    p.on('framenavigated', (f) => { if (f === p.mainFrame() && loaded++) console.log(`  note: the editor's page loaded again (${new Date().toISOString()})`); });
    p.on('console', (m) => { if (/^\[vite\]/.test(m.text()) && !/connect/.test(m.text())) console.log(`  note: ${m.text()}`); });
    return p;
  };
  let page = watch(await context.newPage());
  const T = () => page.evaluate(() => window.__m1test.state());
  /** nothing armed (#395), on the FM-1 and in the editor: the FM-1's device page names no armed track in its footer
   *  (D-1494: no KEYS WIRED there any more) and the editor's armed set, which follows the FM-1's (ARMS_NOW, #191), is empty */
  // The emulator also sees ARM in the previous page's STAYS ARMED message. It expires on the FM-1's clock.
  const noneArmed = (ms = 3000) => emu.waitFor(async () => {
    const state = await T();
    if (state.armed.length || !(await emu.text(FOOT_HELP))) return false;
    // TEST_SCREEN spells the MODERN footer's arm mark ARMED (not UNARMED).
    const armed = state.layout.fm1 === 'modern' ? (await emu.texts()).some(t => /\bARMED\b/.test(t)) : await emu.text('ARM ');
    return !armed;
  }, ms);
  // The mirror's device number is patch-wide. MODERN numbers the selected track first,
  // then shared devices. Read the shortcuts on the held layer, as a player would.
  async function deviceKey(name, optional = false) {
    const label = name.toUpperCase();
    const seen = [];
    for (let bank = 0; bank < 4; bank++) {   // panel.c: OCT pages through up to 32 devices
      if (bank) {
        await emu.tap(B.octUp);
        await emu.elapse(300);
      }
      // held_ui.c: each black key's label starts at x = 144 + 30 + 2, cut at its end.
      const keys = (await emu.screen()).texts.filter(t => t.x === 176 && t.y >= 60 && t.y < 220);
      const i = keys.findIndex(t => t.s && label.startsWith(t.s));
      if (i >= 0) return BLACK[i];
      seen.push(...keys.map(t => t.s));
      if (keys.length < BLACK.length) break;
    }
    if (optional) return null;
    throw new Error(`no device key for ${name}: ${seen.join(', ')}`);
  }
  async function omittedDevice(button, name) {
    await seqWith(button, async () => {
      await emu.elapse(800);
      const texts = await emu.texts();
      const shown = button === B.fx ? texts.some(t => /FX on\/off|No effects/.test(t))
        : texts.some(t => t.includes('Play only')) || (texts.some(t => t.includes(modern146 ? 'GLO:' : 'ENV:')) && texts.some(t => t.includes('PLAY:')));
      await check(`held layer omits ${name}`, shown && await deviceKey(name, true) === null);
    });
  }
  async function deviceVerb(button) {
    const { layout, focusName } = await T();
    if (layout.fm1 !== 'modern') {
      if (button === B.save) return seqWith(B.env, () => emu.tap(B.save));
      return emu.tap(B.scl);
    }
    await seqWith(button, async () => {
      await emu.elapse(750);   // show the held layer
      await emu.tap(await deviceKey(focusName));
    });
  }
  const trackButton = modern146 ? B.glo : B.env;
  const patchButton = async () => (await T()).layout.fm1 === 'modern' ? (modern146 ? B.env : B.glo) : B.home;
  async function paletteKey(key, ms = 80) {
    await seqWith(await patchButton(), () => emu.tap(key, ms));
  }
  // MODERN can split a message across two lines, with the device name between them in TEST_SCREEN draw order.
  async function headerMessage() {
    const { texts } = await emu.screen();
    return texts.filter(t => t.y < 36).sort((a, b) => a.x - b.x || a.y - b.y).map(t => t.s).join(' ');
  }
  const waitMessage = (s, ms) => emu.waitFor(async () => (await headerMessage()).includes(s), ms);
  const open = (name) => page.evaluate(async (n) => {
    const { loadCommunity, addCommunity } = await import('/src/community.ts');
    const entry = (await loadCommunity()).find(c => c.entry.title === n);
    if (entry) addCommunity(n);
    return window.__m1test.open(n);
  }, name);
  /** 8 Lire with its MOD DELAY's mix at 0 (D-748: two lines, mono, 0.35 at Init): a held plate summed with its own echoes 330
   *  and 470 ms on rises and falls by a quarter as each arrives in or out of phase (the browser engine renders the same; dry
   *  it is flat), so the checks of a voice that holds hear the voice, not the delay */
  const openDry = (name) => page.evaluate((n) => window.__m1test.openRows(n, [['mix', 0]]), name);
  const patchJson = () => page.evaluate(() => window.__m1test.patchJson());
  /** the patch without its view: a patch opened without one gets the fitted view a moment later (D-1447), which is no edit
   *  (undo and unsaved changes leave it out, saved.ts) */
  const soundJson = () => page.evaluate(() => { const { view: _view, ...p } = JSON.parse(window.__m1test.patchJson()); return JSON.stringify(p); });
  /** the name a patch's sound shows (sound-names.ts soundLabel, as saved: no asterisk), in the FM-1's capitals: the device
   *  page's footer names a sound so since firmware 1.34 (D-1694, "the FM-1 names sounds as the editor does"), its engines'
   *  presets, else the patch's name */
  const soundName = (json) => page.evaluate(async (j) => (await import('/src/sound-names.ts')).soundLabel(JSON.parse(j), () => false).text.toUpperCase(), json);
  /** an assembly's factory presets in the editor's table, in its order: their names and row counts */
  const factoryPresets = (label) => page.evaluate(async (l) => {
    const { presetsOf } = await import('/src/device-presets.ts');
    const p = JSON.parse(window.__m1test.patchJson()), a = (p.assemblies ?? []).find((x) => x?.label === l);
    return a ? presetsOf(p, a).filter((x) => x.factory).map((x) => ({ name: x.name, rows: x.values.length })) : [];
  }, label);
  /** the editor's tempo (bpm): the global one, else the patch's FM-1 module's */
  const tempo = async () => {
    const g = await page.evaluate(() => { try { return JSON.parse(localStorage.getItem('matryoshka.tempo') ?? 'null'); } catch { return null; } });
    return g?.mode === 'global' ? g.bpm : JSON.parse(await patchJson()).modules.find((m) => m.type === 'fm1')?.params.tempo;
  };
  /** the FM-1's tempo setting as the editor holds it (TEMPO_NOW, D-907): GLO > TIME > TEMPO > TEMPO's mode, 'global' or 'patch',
   *  and the tempo it plays at (the global one, else Main's) */
  const tempoSetting = () => page.evaluate(async () => {
    const { tempo: t, tempoNow } = await import('/src/tempo.ts');
    return { mode: t.mode, bpm: tempoNow(t.setting, JSON.parse(window.__m1test.patchJson())) };
  });
  /** the tempo setting `s` (tempoSetting's) back on the FM-1 through the editor: the mode (TEMPO), and the tempo (TEMPO
   *  under Global, Main's PARAM under Patch). The editor sends only a change, and its copy may say `s` while the FM-1
   *  plays another: a bpm off first, then `s` */
  const setTempo = (s) => page.evaluate(async ({ mode, bpm }) => {
    const { tempo: t } = await import('/src/tempo.ts');
    const off = bpm < 300 ? bpm + 1 : bpm - 1;
    t.set({ mode });
    if (mode === 'global') {
      t.set({ bpm: off });
      t.set({ bpm });
      return;
    }
    const main = JSON.parse(window.__m1test.patchJson()).modules.find((m) => m.type === 'fm1');
    if (main) for (const v of [off, bpm]) window.__m1test.param(main.id, 'tempo', v);
  }, s);
  const shot = (n) => page.screenshot({ path: join(OUT, `${n}-page.png`) }).catch(() => {});
  async function load() {
    await page.goto(url);
    await page.waitForFunction(() => !!window.__m1test, null, { timeout: 20000 });
    await page.keyboard.press('Escape');   // a welcome card or dialog of a first visit
    await page.waitForFunction(() => !document.querySelector('dialog[open]'), null, { timeout: 5000 * SLACK }).catch(() => {});
  }
  async function connect(sync = true) {
    await page.evaluate(() => document.getElementById('fm1-connect')?.click());
    // Live stays on across a disconnect. Even a refused FM-1 has open ports during discovery.
    const asked = await until(async () => {
      const s = await T();
      return s.identified && (s.syncAsk || s.live) ? s : null;
    }, 4000);
    if (!asked) return false;
    const { layout, syncAsk } = asked;
    const expected = layout.fm1 ?? 'classic';
    await check('connect: Controls and help follow the identified FM-1',
      layout.chosen === expected && layout.help === expected && layout.earlierShortcuts === modern146, JSON.stringify(layout));
    if (sync && syncAsk) {
      await page.click('#sync-ask button[value="sync"]');
      await until(async () => (await T()).live, 4000);
    }
    return true;
  }


  // ---- #368: ties on the SEQ page (a drum track's grid and the piano roll), read back through the link (TRACK_NOW: the
  // editor's copy of the track), heard through the peak, and Main's LFO jack through TEST_SCREEN's head (DEVICE only)
  const trackNotes = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps')?.notes ?? [];
  const noteAt = (ns, at, note) => ns.find((n) => n.at === at && (note === undefined || n.note === note));
  const fmt = (ns) => ns.map((n) => `${n.note}@${n.at}x${n.len}${n.wrap ? '~' : ''}`).join(' ') || 'none';
  /** the editor's copy of the track until `f` holds of it (the FM-1's TRACK_NOW arrived), else the last read */
  const notesUntil = async (f, ms = 3000) => (await until(async () => { const ns = await trackNotes(); return f(ns) ? ns : null; }, ms)) ?? (await trackNotes());
  /** the patch the editor opened last is on the FM-1: its upload finished (not the one before's: the upload starts 150 ms
   *  after the change, #588), Live on, synced */
  const sentAfter = (n) => until(async () => {
    const x = await T();
    return x.loads > n && x.uploadedLoad === x.loads && !x.sandbox && x.live && x.chip === 'synced' && x.status === 'patch on the FM-1' ? x : null;
  }, 10000);
  /** GLO's settings menu (D-240), opened from a device page on TIME > TEMPO and stepped as a person does (#1861): ALGO
   *  through an area's pages, SELECT to the next area, until the page with the row `row` shows (TIME > TEMPO: TEMPO,
   *  TIME SIG, COUNT-IN, CLICK; SYNC OUT: CLOCK OUT; MIDI > NOTES: MIDI OUT; SYSTEM > UPDATE: FACTORY RESET); whether it
   *  got there. A caller turns a knob only after this said yes (#779: K3 turned on the wrong page switched MIDI OUT off
   *  on the rig) */
  async function menuTo(row) {
    await emu.tap(B.glo);
    if (!(await emu.waitText('TEMPO', 3000))) return false;   // (the menu opens on TIME > TEMPO; the emulator reads no
                                                               // label a row's bar crosses, as TIME SIG's 4/4 does)
    // CLICK can read COUNT-IN on TEMPO. Never turn K3 there on MODERN: COUNT-IN is on RECORD.
    // Rig setup runs before the editor connects. Read the layout from the rig itself in that case.
    const target = row === 'COUNT-IN' && (DEVICE ? (await emu.info()).layout : (await T()).layout.fm1) === 'modern'
      ? 'QUANTIZE' : row;
    for (const pages of [4, 3, 3, 2, 4]) {                       // (TIME, MIDI, SOUND, LINK, SYSTEM: their pages)
      for (let i = 0; i < pages; i++) {
        if (await emu.waitText(target, 600 / SLACK)) return target === row || await emu.waitText(row, 1500);
        if (i + 1 < pages) await emu.turn(ENC.algo, 1);
      }
      await emu.turn(ENC.select, 1);
    }
    return false;
  }
  /** MODERN-only scenarios do not apply to the LEGACY image (D-1962). */
  async function modern(tag, body) {
    const lay = (await T()).layout;
    if (lay.fm1 !== 'modern') return skip(tag, `a MODERN scenario: this firmware is ${lay.fm1 === 'classic' ? 'the LEGACY image' : 'without the controls layout'} (D-1962)`);
    await check(`${tag}: the FM-1 says MODERN, FM-1 & MIDI and the ? card follow`, lay.chosen === 'modern' && lay.help === 'modern', JSON.stringify(lay));
    try {
      await body();
    } finally {
      await emu.elapse(300);   // (the keys still held are let go before the next scenario)
    }
  }
  // The upload's FOCUS can still be in flight when the editor says "patch on the FM-1" (#1044).
  // Seeing two later FOCUS commands arrive in order distinguishes the new kit page from the old one.
  async function focusDevice(name) {
    const via = async (device, label) => (await page.evaluate((x) => window.__m1test.focus(x), device))
      && await emu.waitText(label, 3000);
    return await via('Main', 'TEMPO') && await via(name, name.toUpperCase());
  }
  const focusKit = () => focusDevice('808 kit');
  async function armFirstTrack() {
    if ((await T()).layout.fm1 !== 'modern') return emu.tap(B.scl);
    await seqWith(trackButton, () => emu.tap(BLACK[0]));
  }
  /** Start on the 808 Kit's device page. On MODERN, opening STEPS arms DRUMS and HOME keeps it armed.
   * Start playback first to punch in without a count-in. */
  async function startKitTake(tag) {
    if ((await T()).layout.fm1 === 'modern') {
      await check(`${tag}: the uploaded kit has focus`, await focusKit());
      await emu.tap(B.seq, 120);
      await check(`${tag}: STEPS opens and arms the kit`, await emu.waitText('PATTERN 1:', 3000)
        && !!(await until(async () => (await T()).armed.length, 2000)));
      await emu.tap(B.home, 120);
      await check(`${tag}: STEPS armed DRUMS, back on the kit page`,
        await emu.waitOwnPage() && await emu.waitText('DRUMS', 1500) && (await T()).armed.length > 0);
    } else {
      await emu.tap(B.scl);
      await check(`${tag}: SEL arms the kit with DRUMS`, await emu.waitText('808 KIT ARMED', 1500));
      await emu.elapse(1300);
    }
    await emu.tap(B.play);
    await emu.tap(B.rec);
    await emu.elapse(600);
  }
  /** GLO again: from the menu back to the device page */
  async function menuClose() {
    await emu.tap(B.glo);
    return emu.waitOwnPage(3000);
  }
  /** the value beside the settings row `name` on the page shown: the text right of the name, on its line (TEST_SCREEN's
   *  boxes); null when there is no such row, undefined when the screen has no boxes (the emulator without a rig page,
   *  whose `text` reads pixels) */
  async function rowValue(name) {
    let sc;
    try { sc = await emu.screen(); } catch { return undefined; }
    for (const label of sc.texts.filter((t) => t.s === name)) {   // (a row, not the header's page name: TIME > TEMPO)
      const mid = label.y + label.h / 2;
      const v = sc.texts.find((t) => t !== label && t.x > label.x + label.w && t.y <= mid && mid <= t.y + t.h)?.s;
      if (v) return v;
    }
    return null;
  }
  /** GLO > TIME > TEMPO > TEMPO on the FM-1's screen reads the tempo setting `s` (tempoSetting's: GLOBAL 120, PATCH 96), then
   *  back to the device page; and what the row read (the emulator's pixels: only whether `s` showed) */
  async function tempoShows({ mode, bpm }) {
    const want = `${mode === 'global' ? 'GLOBAL' : 'PATCH'} ${bpm}`;
    const label = (await T()).layout.fm1 === 'modern' ? 'TEMPO IS' : 'TEMPO';
    const tab = await menuTo('CLICK');              // TIME > TEMPO in both layouts
    const v = tab ? await rowValue(label) : null;
    const ok = tab && (v === undefined ? await emu.waitText(want, 2000) : v === want);
    await menuClose();
    return { ok, want, read: !tab ? 'no TEMPO page' : v === undefined ? (ok ? want : `not ${want}`) : v };
  }
  /** GLO > TIME > TEMPO > COUNT-IN set to `bars` (0 OFF, 1, 2): K3 two steps left first, which reaches OFF from any value (menu.c
   *  menu_turn clamps it), then `bars` right, then back to the device page. Its value after (OFF, 1 BAR, 2 BARS), or null
   *  when the TEMPO page never showed (then nothing was turned) */
  async function setCountIn(bars) {
    if (!(await menuTo('COUNT-IN'))) {
      await menuClose();
      return null;
    }
    await emu.turn(ENC.k3, -2);
    await emu.elapse(300);
    if (bars) {
      await emu.turn(ENC.k3, bars);
      await emu.elapse(300);
    }
    const want = ['OFF', '1 BAR', '2 BARS'][bars];
    const v = (await rowValue('COUNT-IN')) ?? ((await emu.text(want)) ? want : '?');   // (pixels: the value wanted is on the page)
    await menuClose();
    return v;
  }
  /** the run's known start on a rig (#779): MIDI OUT and CLOCK OUT on, COUNT-IN OFF. A turn right sets an ON / OFF row ON
   *  whatever it was (menu.c menu_turn), and COUNT-IN goes as setCountIn says; a row is turned only once its page shows.
   *  What it changed is printed, so a run that inherited a setting says so */
  async function settingsFixture() {
    const changed = [];
    let ok = true;
    for (const [k, name] of [[ENC.k2, 'MIDI OUT'], [ENC.k1, 'CLOCK OUT']]) {   // (MIDI > NOTES K2, TIME > SYNC OUT K1)
      const shown = await menuTo(name);
      ok &&= shown;
      if (shown) {
        const was = await rowValue(name);
        await emu.turn(k, 1);
        await emu.elapse(300);
        const now = await rowValue(name);
        if (was && was !== 'ON') changed.push(`${name} ${was} -> ${now}`);
        ok &&= now === undefined || now === 'ON';
      }
      await menuClose();
    }
    const cin = await setCountIn(0);
    ok &&= cin === 'OFF';
    if (changed.length) console.log(`  note: a run before left ${changed.join(', ')}: set back`);
    await check('setup: GLO > MIDI > NOTES > MIDI OUT and CLOCK OUT on, GLO > TIME > TEMPO > COUNT-IN OFF (#779)', ok,
      ok ? '' : `the menu's pages did not show as expected (COUNT-IN ${cin ?? 'not found'}): bring the FM-1 to its device page and run again`);
  }
  /** the output around `act` (a preset load, #1545), recorded on the emulator: `lead` ms before it, then `ms` ms. peak(a, b):
   *  the loudest sample from a to b ms (0: the emulated time when act had returned; the emulator runs on between commands,
   *  so it is asked); low(a, b): the quietest peak of a 5 ms window slid a sample at a time across a..b, and lowAt(a, b)
   *  when that window began. A dip is judged against low before it, never against peak: Silver Box's note (130 Hz, a
   *  period of 7.6 ms) has one tall peak a period, so a 5 ms window can miss it and the steady sound's lowest window reads
   *  0.7 of its peak. (A preset's dip is a V, 12 ms down and 12 up: windows on a fixed grid can straddle its bottom, so
   *  their lowest against the peak before swung between 0.3 and 0.75 from run to run; a slid window finds the bottom
   *  whatever the phase.) In the units of emu.windows (a full-scale sample 32768) */
  async function heardAround(name, lead, ms, act) {
    const rec = await emu.record(name), t0 = await emu.ms();
    await emu.wait(lead);
    await act();
    const t1 = await emu.ms();
    await emu.wait(ms);
    const { rate, l, r } = await rec.stop();
    const at = (t) => Math.max(0, Math.min(l.length, Math.round(((t + t1 - t0) * rate) / 1000))), w = Math.round(rate / 200);
    const abs = Float32Array.from(l, (x, i) => Math.max(Math.abs(x), Math.abs(r[i])));
    const peakAt = (a, b) => { let p = 0; for (let i = a; i < b; i++) p = Math.max(p, abs[i]); return p; };
    const peak = (a, b) => Math.round(peakAt(at(a), at(b)) * 32768);
    const lowest = (a, b) => {
      let lo = Infinity, k = at(a);
      for (let i = at(a); i + w <= at(b); i++) {
        const p = peakAt(i, i + w);
        if (p < lo) [lo, k] = [p, i];
      }
      return { v: Math.round(lo * 32768), ms: Math.round((k * 1000) / rate - (t1 - t0)) };
    };
    // jump(a, b): the largest step from one sample to the next, either side: what a click is (a level's swell is not)
    const jump = (a, b) => {
      let j = 0;
      for (let i = Math.max(1, at(a)); i < at(b); i++) j = Math.max(j, Math.abs(l[i] - l[i - 1]), Math.abs(r[i] - r[i - 1]));
      return Math.round(j * 32768);
    };
    // silence(a, b): the longest run of silent samples from a to b ms, both sides under 2 of 32768, in ms: a switch's
    // gap between the old sound's fade-out and the new one's fade-in
    const silence = (a, b) => {
      let run = 0, most = 0;
      for (let i = at(a); i < at(b); i++) {
        run = Math.abs(l[i]) * 32768 < 2 && Math.abs(r[i]) * 32768 < 2 ? run + 1 : 0;
        most = Math.max(most, run);
      }
      return (most * 1000) / rate;
    };
    return { peak, low: (a, b) => lowest(a, b).v, lowAt: (a, b) => lowest(a, b).ms, jump, silence };
  }
  /** a patch opened in the editor and on the FM-1 (synced), the FM-1 on its device page */
  async function openSynced(name, opener = open) {
    const n = (await T()).loads;
    if (!(await opener(name))) {
      console.log(`patch open failed: ${name}; editor state: ${JSON.stringify(await T())}`);
      return false;
    }
    const s = await sentAfter(n);
    if (!s) {
      console.log(`patch upload did not settle: ${name}; editor state: ${JSON.stringify(await T())}`);
      await shot('sync-failure');
    }
    return !!s && (await emu.waitOwnPage(6000));
  }
  /** keep the Undo button of the next toast whose text has `text`, from the moment it shows: a toast goes after 8 s of
   *  wall clock or when another replaces it, and under a full run's load the checks between an action and its Undo can
   *  outlast it (fxDrawerUpdate failed so in two full runs, passing alone) */
  const keepUndo = (text) => page.evaluate((t) => {
    window.__keptUndo = null;
    window.__keepUndo?.disconnect();
    window.__keepUndo = new MutationObserver((rs) => {
      for (const r of rs) for (const n of r.addedNodes)
        if (n.classList?.contains('toast') && n.textContent.includes(t)) window.__keptUndo = [...n.querySelectorAll('button')].find((b) => b.textContent === 'Undo') ?? window.__keptUndo;
    });
    window.__keepUndo.observe(document.body, { childList: true });
  }, text);
  /** run the Undo keepUndo kept: the toast's own button, which runs its Undo also once the toast went; whether there was one */
  const keptUndo = () => page.evaluate(() => {
    const b = window.__keptUndo;
    window.__keptUndo = null;
    window.__keepUndo?.disconnect();
    window.__keepUndo = null;
    b?.click();
    return !!b;
  });
  /** the SEQ page, its selected track cleared (SEQ held + REC, REC again), so the steps measured are the only ones */
  async function seqCleared() {
    const { layout, focusName } = await T();
    if (layout.fm1 === 'modern' && focusName && focusName !== 'Main' && !(await focusDevice(focusName))) return false;
    await emu.tap(B.seq, 120);
    const shown = await emu.waitText(stepsHeading(layout.fm1 === 'modern'), 3000);
    await emu.key(B.seq, true);
    await emu.elapse(150);
    await emu.tap(B.rec);
    await emu.elapse(200);
    await emu.tap(B.rec);
    await emu.elapse(200);
    await emu.key(B.seq, false);
    await emu.elapse(300);
    return shown && (await notesUntil((ns) => !ns.length)).length === 0;
  }

  const stepsHeading = (modern, n = 1) => modern ? `PATTERN ${n}:` : 'ALGO track';
  const cursorAt = (modern, n) => `STEP ${modern ? String(n).padStart(2, '0') : n}/`;
  async function seqWith(key, action) {
    await emu.key(key, true);
    try {
      await emu.elapse(150);
      return await action();
    } finally {
      await emu.key(key, false);
      await emu.elapse(150);
    }
  }
  // MODERN's slider fill crosses the value glyphs. Check the firmware's text
  // for both the label and value in the same knob column on the same frame.
  function waitCap(k, label, value) {
    return emu.waitFor(async () => {
      const { texts } = await emu.screen();
      const col = texts.filter(t => t.x >= k * 60 && t.x < (k + 1) * 60);
      const name = col.find(t => t.s === label);
      if (!name) return false;
      // hb_draw draws the unit separately when the number fits in the larger font.
      return col.filter(t => t.y > name.y && t.y < name.y + 26)
        .sort((a, b) => a.x - b.x).map(t => t.s).join('') === value;
    }, 2000);
  }
  async function pickPattern(modern, n) {
    if (modern) await seqWith(B.seq, () => emu.tap(BLACK[n - 1]));
    else await emu.turn(ENC.preset, n === 1 ? -1 : 1);
  }
  async function leaveSteps() {
    await emu.tap((await T()).layout.fm1 === 'modern' ? B.home : B.seq, 120);
    await emu.waitOwnPage(3000);
  }
  // MODERN: K3 edits the length in place. For a drone, step record's LFO ties the
  // held pitch all the way back to its start (K3 alone stops at one pattern).
  async function drumLength(at, clicks, want) {
    return seqWith(WHITE[at], async () => {
      await emu.turn(ENC.k3, clicks);
      // m1emu queues four 2 ms transitions per click. LEN can appear on the first
      // click; releasing then sends the rest of a long turn to the track's swing.
      if (!DEVICE) await emu.elapse(8 * Math.abs(clicks));
      return emu.waitFor(async () => {
        const { texts } = await emu.screen();
        return texts.some(t => t.s === 'VEL') && texts.some(t => t.s === 'LEN')
          && (want === undefined || texts.some(t => t.x >= 120 && t.x < 180 && t.s === String(want)));
      }, 1500);
    });
  }
  async function drumDrone(at, row) {
    const len = JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps').params.len ?? 16;
    await seqWith(B.rec, () => emu.tap(WHITE[at]));
    const cursor = cursorAt(true, at + 1) + len;
    const started = await emu.waitText(cursor, 2000);
    await seqWith(BLACK[row], async () => {
      for (let i = 0; i < len; i++) await emu.tap(B.lfo);
    });
    const round = await emu.waitText(cursor, 2000);
    await emu.tap(B.rec);
    return started && round && await emu.waitText(stepsHeading(true), 2000);
  }
  /** LFO held + the white keys of `steps` (0-based); Main's patch buttons as TEST_SCREEN says while LFO is held (DEVICE) */
  async function lfoKeys(steps) {
    await emu.key(B.lfo, true);
    await emu.elapse(150);
    for (const k of steps) await emu.tap(WHITE[k]);
    const buttons = DEVICE ? (await emu.screen()).buttons : undefined;
    await emu.key(B.lfo, false);
    await emu.elapse(200);
    return buttons;
  }
  /** a pass and a bit with the transport running: the peak in windows of 25 ms (one step of 1/16 at 120 BPM = 125 ms) */
  async function passProfile() {
    await emu.tap(B.play);
    await emu.elapse(300);                          // (on the FM-1's clock, #487)
    const w = await emu.windows(100, 25);
    await emu.tap(B.play);
    await emu.elapse(600);
    return w;
  }
  /** the hit in a profile: its onset (the window with the biggest rise that the next two windows keep at least half of),
   *  its peak (that window or the next: an attack can span two) and how much of it the windows of the next `ms` keep at
   *  least (their lowest / the peak): a voice held by its gate keeps about all of it, one let go decays. Only a hit whose
   *  next `ms` the profile covers whole counts (#520): the pass loops, so on the rig, whose windows are a round trip longer
   *  than 25 ms, a profile also holds the start of the next pass's hit, and that one's `ms` ran past the profile's end
   *  (the lowest of two or three windows read as kept); a window after a TEST_PEAK asked again (#385, `gap`) starts no
   *  onset and ends the cover, since what happened in the gap is unknown. No such hit: top 0 (the check fails, saying so). */
  function hold(w, ms = 300) {
    const end = w.length ? w[w.length - 1][0] : 0;
    // (a gap runs from the window before the flagged one to it: none may overlap the onset's next `ms`)
    const covered = (k) => w[k][0] + ms <= end && !w.some((x, j) => x[2] && j > k && w[j - 1][0] < w[k][0] + ms);
    const rise = (k) => (k + 2 < w.length && !w[k][2] && !w[k + 1][2] && !w[k + 2][2] && covered(k)
      && w[k + 1][1] * 2 >= w[k][1] && w[k + 2][1] * 2 >= w[k][1] ? w[k][1] - w[k - 1][1] : -Infinity);
    let i = -1;
    for (let k = 1; k < w.length; k++) if (rise(k) > (i < 0 ? -Infinity : rise(i))) i = k;
    if (i < 0) return { at: -1, top: 0, low: 0, kept: 0 };
    const top = Math.max(w[i][1], w[i + 1][1]);
    const after = w.filter((x) => x[0] > w[i + 1][0] && x[0] <= w[i][0] + ms).map((x) => x[1]);
    const low = after.length ? Math.min(...after) : 0;
    return { at: w[i][0], top, low, kept: top ? +(low / top).toFixed(2) : 0 };
  }
  const prof = (w) => w.map((x) => x[1]).join(',');
  const LFO_BIT = 1 << 3;
  /** a 4-step note on step 1 back to one step, as D-531 says (2026-10-28): LFO + step 2 (inside it) ends it there, LFO +
   *  step 2 again (its last step) makes it one step */
  async function untie(tag, note, modern) {
    if (modern) await drumLength(0, -2); else await lfoKeys([1]);
    let ns = await notesUntil((x) => noteAt(x, 0, note)?.len === 2);
    await check(`${tag}: ${modern ? 'K3 two left' : 'LFO + step 2, inside the tie'}: it ends there (2 steps)`, noteAt(ns, 0, note)?.len === 2 && ns.length === 1, fmt(ns));
    if (modern) await drumLength(0, -1); else await lfoKeys([1]);
    ns = await notesUntil((x) => noteAt(x, 0, note)?.len === 1);
    await check(`${tag}: ${modern ? 'K3 one left' : 'LFO + step 2 again, its last step'}: one step`, noteAt(ns, 0, note)?.len === 1 && ns.length === 1, fmt(ns));
  }   // Main's patch buttons: FX SCL ENV LFO EDIT GLO ARP (engine.h ENG_PANEL_BUTTONS)

  /** LFO + step `k` (0-based) with the bar's word `say` checked while LFO is held */
  async function lfoSay(k, say) {
    await emu.key(B.lfo, true);
    await emu.elapse(150);
    await emu.tap(WHITE[k]);
    const said = await emu.waitText(say, 1500);
    await emu.key(B.lfo, false);
    await emu.elapse(300);
    return said;
  }
  /** #384: the one-step hit on step 1, the only note of its track. LFO + its own step makes it a drone (DRONE): tied round
   *  the loop onto itself, it never starts again. `sustains`: its voice holds while its gate is up, so a pass and more
   *  must stay loud throughout (no new hit, no decay at the loop point). LFO + step 1 again: one step (TIE OFF) */
  async function droneTie(tag, note, sustains, modern, row) {
    let said = modern ? await drumDrone(0, row) : await lfoSay(0, 'DRONE');
    let ns = await notesUntil((x) => noteAt(x, 0, note)?.wrap === true);
    await check(`${tag}: ${modern ? 'LFO through the loop in step record' : 'LFO + step 1'}: a drone (tied round the loop, DRONE)`,
      said && noteAt(ns, 0, note)?.wrap === true && noteAt(ns, 0, note)?.len === 64 && ns.length === 1, fmt(ns));
    if (sustains) {
      // (from the window the attack reaches 80 % of the peak on: PLAY started the drone just before the profile)
      const w = await passProfile(), all = w.filter((x) => !x[2]).map((x) => x[1]);
      const top = all.length ? Math.max(...all) : 0, v = all.slice(Math.max(0, all.findIndex((x) => x >= 0.8 * top)));
      const low = v.length ? Math.min(...v) : 0;
      console.log(`  ${tag} a drone, peaks per 25 ms: ${prof(w)}`);
      await loudCheck(`${tag}: the drone holds through the loop point (every window after its attack keeps 80 % and more, above ${QUIET})`, top,
        top > LOUD && low >= 0.8 * top && low > QUIET, `peak ${top}, lowest ${low}`);
    }
    said = modern ? await drumLength(0, -63, 1) : await lfoSay(0, 'TIE OFF');
    ns = await notesUntil((x) => noteAt(x, 0, note)?.len === 1 && !noteAt(x, 0, note)?.wrap);
    await check(`${tag}: ${modern ? 'K3 left' : 'LFO + step 1 again'}: one step (TIE OFF)`, said && noteAt(ns, 0, note)?.len === 1 && !noteAt(ns, 0, note)?.wrap && ns.length === 1, fmt(ns));
  }

  /** a drum track's grid (D-531 as of 2026-10-28): a hit on step 1 of row `row`, LFO + step 4 ties it through step 4 in one
   *  press, heard; LFO + step 2 (inside it) ends it there, LFO + step 2 again (its last step) makes it one step, heard again
   *  at the same place; LFO + step 1 (its own step, nothing before it) makes it a drone, heard holding, and again one step
   *  (#384); tied again and cut by a plain white key on step 3. `sustains`: the row's voice holds
   *  while its gate is up (8 Lire's plates), else a one-shot whose sound must not change (the 808 Kit) */
  async function drumTie(tag, name, row, sustains, opener = open) {
    await check(`${tag}: ${name} opens, synced`, await openSynced(name, opener));
    await check(`${tag}: the SEQ page, the track cleared`, await seqCleared(), fmt(await trackNotes()));
    const modern = (await T()).layout.fm1 === 'modern';
    await emu.tap(BLACK[row]);
    await emu.elapse(200);
    await emu.tap(WHITE[0]);
    let ns = await notesUntil((x) => x.length === 1);
    const note = ns[0]?.note;
    await check(`${tag}: a hit on step 1 of row ${row + 1}`, ns.length === 1 && ns[0].at === 0 && ns[0].len === 1, fmt(ns));
    const untiedW = await passProfile();
    const buttons = modern ? await seqWith(B.lfo, async () => DEVICE ? (await emu.screen()).buttons : undefined) : await lfoKeys([3]);
    if (modern) await drumLength(0, 3);
    ns = await notesUntil((x) => noteAt(x, 0, note)?.len === 4);
    await check(`${tag}: ${modern ? 'K3 three right' : 'LFO + step 4'}: the hit tied through step 4`, noteAt(ns, 0, note)?.len === 4 && ns.length === 1, fmt(ns));
    if (DEVICE) await check(`${tag}: LFO held on the SEQ page: Main's LFO jack stays down`, buttons !== undefined && !(buttons & LFO_BIT), `buttons ${buttons}`);
    const tiedW = await passProfile();
    await untie(tag, note, modern);
    await droneTie(tag, note, sustains, modern, row);
    const againW = await passProfile();
    const u = hold(untiedW), t = hold(tiedW), a = hold(againW);
    console.log(`  ${tag} peaks per 25 ms, untied: ${prof(untiedW)}`);
    console.log(`  ${tag} tied (4 steps): ${prof(tiedW)}`);
    console.log(`  ${tag} untied again: ${prof(againW)}`);
    const detail = `the hit's peak, the lowest in the 300 ms after it, kept: untied ${u.top} ${u.low} ${u.kept}, tied ${t.top} ${t.low} ${t.kept}, untied again ${a.top} ${a.low} ${a.kept}`;
    if (sustains) {
      await loudCheck(`${tag}: tied, the voice holds through the tied steps (keeps 90 % and more, above ${QUIET})`, t.top, t.kept >= 0.9 && t.low > QUIET, detail);
      await loudCheck(`${tag}: untied, it decays at the same place (keeps under 85 %)`, u.top, u.kept < 0.85 && a.kept < 0.85, detail);
    } else {
      const near = (x, y, tol) => Math.abs(x - y) <= tol * Math.max(x, y);
      await loudCheck(`${tag}: a one-shot sounds the same tied (peak within 15 %, kept within 0.1)`, t.top,
        t.top > LOUD && near(t.top, u.top, 0.15) && near(a.top, u.top, 0.15) && Math.abs(t.kept - u.kept) <= 0.1 && Math.abs(a.kept - u.kept) <= 0.1, detail);
    }
    if (modern) await drumLength(0, 3); else await lfoKeys([3]);
    await emu.tap(WHITE[2]);
    ns = await notesUntil((x) => noteAt(x, 2, note) !== undefined);
    await check(`${tag}: a plain white key on step 3, which the tie runs through: the tie cut before it, a hit there`,
      noteAt(ns, 0, note)?.len === 2 && noteAt(ns, 2, note)?.len === 1 && ns.length === 2, fmt(ns));
    await leaveSteps();
  }

  /** before each scenario after connect (#588): the keys this script held let go, the FM-1 on a device page (HOME), the
   *  transport stopped, so a scenario that failed halfway leaves the next nothing to trip on (PR #584's run failed 146
   *  of 217 checks after one step found the transport still running) */
  async function fresh(name) {
    for (const id of [...emu.held]) await emu.key(id, false);
    const home = await emu.home();
    let st = await T();
    if (st.playing || st.deviceRunning) {
      console.log(`  note: the transport was running before ${name}: PLAY stops it`);
      await emu.tap(B.play);
      st = (await until(async () => { const x = await T(); return !x.playing && !x.deviceRunning ? x : null; }, 3000)) ?? (await T());
    }
    if (!home || st.playing || st.deviceRunning)
      console.log(`  note: ${name} starts ${home ? '' : 'off a device page (HOME did not bring one back) '}${st.playing || st.deviceRunning ? 'with the transport running' : ''}`);
  }
  // Hera 6 XL itself fits now. Keep its controls but ask for 16 voices, past the FM-1's eight regardless of CPU estimates.
  const sandboxName = 'Hera 16 Sandbox';
  const openSandbox = () => page.evaluate(async (name) => {
    const { loadCommunity, openCommunity } = await import('/src/community.ts');
    const p = openCommunity((await loadCommunity()).find(c => c.entry.title === 'Hera 6 XL'));
    p.name = name;
    p.modules.find(m => m.type === 'alloc').params.voices = 16;
    window.__m1test.save(JSON.stringify(p));
    return window.__m1test.open(name);
  }, sandboxName);
  /** A shard can start with any of the sandbox controls, or follow a different sandbox patch. */
  async function inSandbox() {
    const s = await T();
    if (s.patch === sandboxName && s.sandbox && (await emu.waitSandboxPage(1000))) return;
    await openSandbox();
    await until(async () => (await T()).sandbox, 4000);
    await emu.waitSandboxPage(4000);
  }

  /** why a check of the count-in's click cannot be made here: the click goes to the analog output only (D-820), after
   *  TEST_PEAK and USB audio took the block (audio.c), so the device path never hears it; the emulator's peak is its I2S */
  const CLICK_UNHEARD = DEVICE ? 'the click goes to the analog output only (D-820), after TEST_PEAK and USB audio took the sound (audio.c): emu:scenarios hears it on the I2S, the owner by ear' : '';

  const scenarios = {
    async connect() {
      await load();
      await open('Init');
      await connect();
      const s = (await until(async () => { const x = await T(); return x.live ? x : null; })) ?? (await T());
      await emu.snap('connect-0');
      await check('connect: the editor finds the emulated FM-1', s.connected, s.status ?? '');
      await check('connect: Sync turns Live on', s.live && s.chip === 'synced', `chip ${s.chip}`);
      await until(async () => !/sending/i.test((await T()).status ?? ''), 8000);
      await check('connect: the FM-1 shows its device page', await emu.waitOwnPage(6000));
      const p = await emu.notePeak();
      await loudCheck('connect: the FM-1 plays Init from a key', p, p > LOUD, `peak ${p}`);
      await emu.snap('connect');
    },
    async signalBuffers() {
      const fixture = await page.evaluate(async () => {
        const { recoveredLines } = await import('/src/test-buffer-budget.ts');
        const { deviceBudget } = await import('/src/patchbin.ts');
        const patch = recoveredLines(), legacy = deviceBudget(patch), shared = deviceBudget(patch, 1);
        window.__m1test.save(JSON.stringify(patch));
        return { name: patch.name, legacyFits: legacy.fits, sharedFits: shared.fits,
          recovered: legacy.lines.used - shared.lines.used, cpuEstimate: shared.cpu.use };
      });
      await check('signal buffers: legacy memory rejects, physical memory fits', !fixture.legacyFits && fixture.sharedFits && fixture.recovered > 0,
        JSON.stringify(fixture));
      await check('signal buffers: connected firmware explicitly advertises rule 1', (await T()).bufferAllocation === 1);
      await check('signal buffers: recovered-memory patch opens and uploads', await openSynced(fixture.name));
      const state = await T();
      await check('signal buffers: editor budget and upload agree', state.fits && !state.sandbox && state.chip === 'synced', JSON.stringify(state));
      const peak = await emu.notePeak();
      await loudCheck('signal buffers: newly admitted patch renders nonzero audio', peak, peak > 0, `peak ${peak}; CPU estimate ${fixture.cpuEstimate}, not device timing`);
      await emu.snap('signal-buffers');
      await openSynced('Init');
    },
    async liveCompile() {
      const fixture = await page.evaluate(async () => {
        const { newPatch, addModule, connect } = await import('/src/patch.ts');
        const { DEFS } = await import('/src/modules.ts');
        const { makeAssembly } = await import('/src/assembly.ts');
        const p = newPatch(DEFS);
        p.name = 'T112 LIVE COMPILE';
        const main = p.modules.find((m) => m.type === 'fm1'), out = p.modules.find((m) => m.type === 'output');
        addModule(p, DEFS.lfo, 0, 0);
        const osc = addModule(p, DEFS.osc, 200, 0);
        connect(p, DEFS, { module: main.id, port: 'pitch' }, { module: osc.id, port: 'pitch' });
        connect(p, DEFS, { module: osc.id, port: 'out' }, { module: out.id, port: 'l' });
        makeAssembly(p, [osc.id], 'voice');
        window.__m1test.save(JSON.stringify(p));
        return { name: p.name, id: osc.id };
      });
      await check('live compile: fixture opens, synced', !!(await openSynced(fixture.name)));
      await check('live compile: unused LFO starts omitted', (await page.evaluate(() => window.__m1test.deviceModules())) === 3);
      const immediate = await page.evaluate((id) => {
        window.__sent.splice(0);
        window.__m1test.param(id, 'analog', 1);
        return window.__sent.slice();
      }, fixture.id);
      await check('live compile: layout-changing value sends no stale PARAM', !immediate.some((x) => x[1] === 0x20));
      await until(async () => { const s = await T(); return !s.uploadPending && s.status === 'patch on the FM-1'; }, 15000);
      const uploaded = await page.evaluate(() => window.__sent.slice());
      await check('live compile: changed layout uploads before live values', uploaded.some((x) => x[1] === 0x11)
        && !uploaded.some((x) => x[1] === 0x20) && (await page.evaluate(() => window.__m1test.deviceModules())) === 4);
      await page.evaluate((id) => {
        window.__sent.splice(0);
        window.__m1test.param(id, 'level', 0.5);
      }, fixture.id);
      await until(() => page.evaluate(() => window.__sent.some((x) => x[1] === 0x20)), 2000);
      const ordinary = await page.evaluate(() => window.__sent.slice());
      await check('live compile: next ordinary value uses the installed index', ordinary.some((x) => x[1] === 0x20 && x[3][0] === 3));

      const load = (await T()).loads;
      const queued = await page.evaluate(() => {
        window.__sent.splice(0);
        window.__m1test.openPadded('Silver Box', 4);
        const p = JSON.parse(window.__m1test.patchJson()), track = p.modules.find((m) => m.type === 'steps');
        window.__m1test.arm([`m${track.id}`]);
        window.__m1test.mute(track.id, true);
        return window.__sent.slice();
      });
      await check('live compile: queued upload holds arms, mute and focus', !queued.some((x) => [0x39, 0x27, 0x29].includes(x[1])));
      await sentAfter(load);
      await until(async () => !(await T()).uploadPending, 15000);
      const final = await page.evaluate(() => window.__sent.slice());
      const commit = final.findLastIndex((x) => x[1] === 0x11);
      await check('live compile: arms and mute follow the final upload', commit >= 0
        && final.some((x, i) => i > commit && x[1] === 0x39) && final.some((x, i) => i > commit && x[1] === 0x27)
        && !final.some((x, i) => i < commit && [0x39, 0x27, 0x29].includes(x[1])));
      await page.evaluate(() => {
        const track = JSON.parse(window.__m1test.patchJson()).modules.find((m) => m.type === 'steps');
        window.__m1test.mute(track.id, false);
      });
    },
    async clock() {   // #473: the FM-1 sends MIDI clock all the time, at its tempo; GLO > TIME > SYNC OUT > CLOCK OUT (K4) turns it off
      const ticks = async (ms) => {
        await page.evaluate(() => { window.__clockLog = []; });
        await sleep(ms);   // (the wall clock: the browser's timestamps)
        return page.evaluate(() => window.__clockLog.splice(0));
      };
      const bpm = Math.round((await tempo()) ?? 120), secs = 4;
      const t = await ticks(secs * 1000);
      const want = (bpm * 24 * secs) / 60;
      // the emulator's time is not the wall clock's: there the clock only has to come; on the rig it has to keep the tempo
      const per = t.slice(1).map((x, i) => x - t[i]);
      const mean = per.length ? per.reduce((a, b) => a + b, 0) / per.length : 0;
      const dev = per.map((x) => Math.abs(x - mean));
      const jitter = per.length ? `mean period ${mean.toFixed(2)} ms (${(60000 / 24 / mean).toFixed(1)} bpm), period deviation mean ${(dev.reduce((a, b) => a + b, 0) / dev.length).toFixed(2)} ms, max ${Math.max(...dev).toFixed(2)} ms (the browser's timestamps)` : '';
      await check('clock: the FM-1 sends MIDI clock while stopped', REAL ? Math.abs(t.length - want) <= want * 0.05 : t.length > 0,
        `${t.length} clocks in ${secs} s at ${bpm} bpm (want ${REAL ? want : 'some'}); ${jitter}`);
      await check('clock: the editor\'s tempo stays its own', Math.round((await tempo()) ?? 120) === bpm);
      const menu = await menuTo('CLOCK OUT');
      await emu.turn(ENC.k1, -1);
      await emu.elapse(600);
      const off = await ticks(1500);
      await check('clock: GLO > TIME > SYNC OUT > CLOCK OUT off: no clock', menu && off.length === 0, `${menu ? '' : 'no CLOCK OUT row; '}${off.length} clocks in 1.5 s`);
      await emu.snap('clock-out-off');
      await emu.turn(ENC.k1, 1);
      await emu.elapse(600);
      const on = await ticks(1500);
      await check('clock: CLOCK OUT on again: the clock comes back', on.length > 0, `${on.length} clocks in 1.5 s`);
      await emu.tap(B.glo);
      await check('clock: GLO again: the device page', await emu.waitOwnPage(3000));
    },
    async noteOut() {   // D-1271, D-1366: a Note Out's gate sends its notes over USB MIDI, at the samples its gate moves, with
                        // GLO > MIDI > NOTES > MIDI OUT on or off; a patch change sends the Note Off of a note it left on
      /** a patch named `name`: with `held` false a 2 Hz square LFO (a rise and a fall each 250 ms) into a Note Out set to
       *  send notes on channel 5 (note 36), with `held` true a Constant at 1 into one on note 50, without `held` no Note Out */
      const fixture = (name, held) => page.evaluate(async ([nm, h]) => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const p = newPatch(DEFS, nm);
        if (h != null) {
          const src = h ? addModule(p, DEFS.const, 0, 0) : addModule(p, DEFS.lfo, 0, 0), n = addModule(p, DEFS.nout, 300, 0);
          Object.assign(src.params, h ? { value: 1 } : { wave: 3, rate: 2, depth: 1 });
          Object.assign(n.params, { send: 0, channel: 5 }, h ? { note: 50 } : {});
          connect(p, DEFS, { module: src.id, port: 'out' }, { module: n.id, port: 'gate' });
        }
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      }, [name, held ?? null]);
      /** the notes the FM-1 sends while `act` runs and `ms` after it */
      const take = async (ms, act = async () => true) => {
        await page.evaluate(() => { window.__noteLog = []; window.__noteAt = []; });
        const ok = await act();
        await emu.elapse(ms);
        return { ok, ...(await page.evaluate(() => ({ log: window.__noteLog.splice(0), at: window.__noteAt.splice(0) }))) };
      };
      const on = (d, note) => d[0] === 0x94 && d[1] === note && d[2] > 0;
      const off = (d, note) => (d[0] === 0x84 || (d[0] === 0x94 && d[2] === 0)) && d[1] === note;
      const show = (t) => `${t.log.length} messages: ${t.log.slice(0, 12).map((d) => d.map((b) => b.toString(16)).join(' ')).join(', ')}`;
      /** the notes alternate on, off, on.. (the first may be either), all of note 36 on channel 5, Note On at velocity 100 */
      const paced = (t) => t.log.length >= 4 && t.log.every((d) => (on(d, 36) && d[2] === 100) || off(d, 36))
        && t.log.every((d, i) => i === 0 || on(d, 36) !== on(t.log[i - 1], 36));
      /** on the rig: each half period of the 2 Hz gate (250 ms) as the Mac heard it, within `tol` ms */
      const halves = (t) => t.at.slice(1).map((x, i) => x - t.at[i]);
      const timed = (t, tol) => !REAL || halves(t).every((h) => Math.abs(h - 250) <= tol);
      const timing = (t) => (halves(t).length ? `half periods ${Math.min(...halves(t)).toFixed(1)}..${Math.max(...halves(t)).toFixed(1)} ms (want 250)` : '');
      await check('note out: a 2 Hz square into a Note Out opens, synced', await openSynced(await fixture('T1242 NOTE OUT', false)));
      await emu.elapse(600);
      const a = await take(3000);
      await check('note out: Note On 0x94 36 100 as the gate rises, Note Off as it falls, in turn', paced(a) && timed(a, 6), `${show(a)}; ${timing(a)}`);
      const menu = await menuTo('MIDI OUT');
      await emu.turn(ENC.k2, -1);
      await emu.elapse(300);
      const was = await rowValue('MIDI OUT');
      await menuClose();
      const b = await take(3000);
      await check('note out: GLO > MIDI > NOTES > MIDI OUT off: the notes still go out', menu && (was === undefined || was === 'OFF') && paced(b) && timed(b, 6),
        `${menu ? `MIDI OUT ${was ?? '(not read)'}` : 'no MIDI OUT row'}; ${show(b)}; ${timing(b)}`);
      await menuTo('MIDI OUT');
      await emu.turn(ENC.k2, 1);
      await emu.elapse(300);
      await menuClose();
      const c = await take(1500, async () => openSynced(await fixture('T1242 NOTE HELD', true)));
      await check('note out: a gate held high opens, synced', c.ok);
      await check('note out: held: one Note On of note 50 as the patch starts, and no Note Off while the gate stays high',
        c.log.filter((d) => on(d, 50)).length === 1 && !c.log.some((d) => off(d, 50)), show(c));
      const d = await take(600, async () => openSynced(await fixture('T1242 NO NOTE OUT')));
      await check('note out: another patch opens, synced', d.ok);
      await check('note out: the patch change sends note 50\'s Note Off, once, and nothing after', d.log.filter((x) => off(x, 50)).length === 1
        && !d.log.some((x) => on(x, 50) || x[1] === 36), show(d));
    },
    async customWavetable() {   // #1473 (format 73): a patch's own wavetables reach the FM-1 and play the frames they point at.
                                // A Wavetable drone on custom 1 at pos 0.5 mixes its table's two frames half and half:
                                // [analog 4, organ 7] nearly cancel (the mix peaks at 0.284 of a frame, wavetables.json at
                                // mip 0), [analog 4, analog 4] peaks at 1
      const fixture = (name, frames) => page.evaluate(async ([nm, f]) => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const p = newPatch(DEFS, nm);
        const w = addModule(p, DEFS.wavetable, 300, 0), out = p.modules.find((m) => m.type === 'output');
        Object.assign(w.params, { bank: 5, pos: 0.5 });
        connect(p, DEFS, { module: w.id, port: 'out' }, { module: out.id, port: 'l' });
        p.wavetables = [{ frames: f }];
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      }, [name, frames]);
      const level = async () => {
        await emu.elapse(500);
        const m = await emu.mark();
        await emu.elapse(500);
        return emu.peak(m);
      };
      await check('custom wavetable: custom 1 = [analog 4, analog 4] opens, synced', await openSynced(await fixture('T1473 WT SAME', [3, 3])));
      const same = await level();
      await loudCheck('custom wavetable: it plays', same, same > LOUD, `peak ${same}`);
      await check('custom wavetable: custom 1 = [analog 4, organ 7] opens, synced', await openSynced(await fixture('T1473 WT PAIR', [3, 14])));
      const pair = await level();
      await emu.snap('custom-wavetable');
      await check('custom wavetable: the two frames it points at, mixed half and half, peak at 0.284 of one',
        Math.abs(pair / same - 0.284) < 0.04, `peak ${same} -> ${pair} (${(pair / same).toFixed(3)})`);
      await openSynced('Init');   // (its drone takes no keys: the next scenario on this shard gets a playable patch)
    },
    async quantRoot() {   // #1830 (D-1280, D-1281, format 78): the Quantizer's ROOT input moves its key. An Offset at 0.45 (5.4
                          // semitones) into a Quantizer on major, root C, fifths order; another Offset into ROOT. Two
                          // Comparators read its output against 0.43 and 0.47 and gate Note Outs (notes 50 and 52, channel 5):
                          // STEP, ROOT 0: F (0.417), neither; ROOT 1/12: G major's F# (0.5), both; ROOT 0.4/12 rounds to C: F,
                          // neither; GLIDE, ROOT 0.4/12: 0.4 of the way from F to F# (0.45), only the first
      const fixture = (name, root, move) => page.evaluate(async ([nm, r, mv]) => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const p = newPatch(DEFS, nm);
        const inp = addModule(p, DEFS.const, 0, 0), rt = addModule(p, DEFS.const, 0, 150), q = addModule(p, DEFS.quant, 200, 0);
        Object.assign(inp.params, { value: 0.45 });
        Object.assign(rt.params, { value: r });
        Object.assign(q.params, { scale: 1, root: 0, move: mv, order: 1 });
        connect(p, DEFS, { module: inp.id, port: 'out' }, { module: q.id, port: 'in' });
        connect(p, DEFS, { module: rt.id, port: 'out' }, { module: q.id, port: 'root' });
        [[0.43, 50], [0.47, 52]].forEach(([t, note], i) => {
          const c = addModule(p, DEFS.comp, 400, i * 150), n = addModule(p, DEFS.nout, 600, i * 150);
          Object.assign(c.params, { thresh: t });
          Object.assign(n.params, { send: 0, channel: 5, note });
          connect(p, DEFS, { module: q.id, port: 'out' }, { module: c.id, port: 'a' });
          connect(p, DEFS, { module: c.id, port: 'gt' }, { module: n.id, port: 'gate' });
        });
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      }, [name, root, move]);
      /** the Note Ons on channel 5 the FM-1 sends while a patch opens and 1.5 s after */
      const notes = async (name, root, move) => {
        await page.evaluate(() => { window.__noteLog = []; });
        const ok = await openSynced(await fixture(name, root, move));
        await emu.elapse(1500);
        const log = await page.evaluate(() => window.__noteLog.splice(0));
        return { ok, on: [50, 52].filter((k) => log.some((d) => d[0] === 0x94 && d[1] === k && d[2] > 0)) };
      };
      for (const [name, root, move, want] of [['T1830 STEP 0', 0, 0, []], ['T1830 STEP 1', 1 / 12, 0, [50, 52]],
        ['T1830 STEP 0.4', 0.4 / 12, 0, []], ['T1830 GLIDE 0.4', 0.4 / 12, 1, [50]]]) {
        const r = await notes(name, root, move);
        await check(`quant root: ${name} opens, synced`, r.ok);
        await check(`quant root: ${name}: notes ${want.join(', ') || 'none'}`, r.on.join() === want.join(), `notes ${r.on.join(', ') || 'none'}`);
      }
      await openSynced('Init');
    },
    async paletteWavetable() {   // D-190: a palette switch at the bar line to a patch with a Wavetable builds its tables in
                                 // the load, the gap between the old sound's fade-out and the new one's fade-in: the switch
                                 // still loads on the bar line, no audio half is late (DIAG 119), and the gap stays short.
                                 // Two drones in palettes 6 and 7, a saw and a Wavetable on custom 1 = [analog 4, organ 7];
                                 // the transport runs; saw -> Wavetable -> saw -> Wavetable, each gap logged
      const made = await page.evaluate(async () => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const drone = (name, wavetable) => {
          const p = newPatch(DEFS, name), out = p.modules.find((m) => m.type === 'output');
          const m = addModule(p, wavetable ? DEFS.wavetable : DEFS.osc, 300, 0);
          if (wavetable) {
            Object.assign(m.params, { bank: 5, pos: 0.5 });
            p.wavetables = [{ frames: [3, 14] }];
          } else Object.assign(m.params, { wave: 2, level: 0.5 });
          connect(p, DEFS, { module: m.id, port: 'out' }, { module: out.id, port: 'l' });
          connect(p, DEFS, { module: m.id, port: 'out' }, { module: out.id, port: 'r' });
          const json = JSON.stringify(p);
          return { json, bytes: window.__m1test.binFor(json) };
        };
        return { saw: drone('T PAL SAW', false), wt: drone('T PAL WT', true) };
      });
      const free = (await page.evaluate(() => window.__m1test.slots())).filter((s) => !s.used).map((s) => s.slot).slice(-2);
      await check('palette wavetable: the FM-1 has two free slots', free.length === 2);
      if (free.length < 2) return;
      const P = [5, 6], kept = await page.evaluate((ps) => Promise.all(ps.map((k) => window.__m1test.paletteEntry(k))), P);
      const late = async () => (await emu.diagWords(119))[2];
      try {
        await page.evaluate(async ([slots, m, ps]) => {
          await window.__m1test.storeBin(slots[0], 'T PAL SAW', m.saw.bytes);
          await window.__m1test.storeBin(slots[1], 'T PAL WT', m.wt.bytes);
          await window.__m1test.putPaletteEntry(ps[0], window.__m1test.entryFor(slots[0], 'T PAL SAW', m.saw.json));
          await window.__m1test.putPaletteEntry(ps[1], window.__m1test.entryFor(slots[1], 'T PAL WT', m.wt.json));
        }, [free, made, P]);
        await paletteKey(BLACK[P[0]], 150);
        await check('palette wavetable: palette 6 plays the saw', await emu.waitFor(async () => (await T()).slot === free[0], 6000), JSON.stringify(await T()));
        await emu.elapse(1000);
        await emu.tap(B.play);
        await emu.elapse(700);
        let n = 0;
        for (const [k, to] of [[P[1], 'the Wavetable'], [P[0], 'the saw'], [P[1], 'the Wavetable']]) {
          const l0 = await late(), d0 = await emu.diagWords(202);
          const h = await heardAround(`palette-wavetable-${++n}`, 100, 3000, () => paletteKey(BLACK[k], 150));
          const d = await emu.diagWords(202), l1 = await late();
          const gap = h.silence(-100, 3000), loud = h.peak(2500, 3000);
          const how = `run tick ${d[0] | 0}, bar ${d[1]} ticks, gap ${gap.toFixed(1)} ms, ${l1 - l0} late halves, peak after ${loud}`;
          console.log(`  palette wavetable: to ${to}: ${how}`);
          // (the Wavetable's pair peaks at 0.284 of a frame, about 430 here; the saw about 940)
          await check(`palette wavetable: to ${to}: loaded on a bar line, no late half, a gap under 30 ms, then it plays (DIAG 202, 119)`,
            d[2] === d0[2] + 1 && (d[0] | 0) > 0 && d[0] % d[1] === 0 && l1 === l0 && gap > 0 && gap < 30 && loud > 300, how);
        }
      } finally {
        await emu.tap(B.play).catch(() => {});
        await page.evaluate(async ([ps, es, slots]) => {
          for (let i = 0; i < ps.length; i++) await window.__m1test.putPaletteEntry(ps[i], es[i]);
          for (const s of slots) await window.__m1test.eraseSlot(s);
        }, [P, kept, free]).catch(() => {});
      }
      await openSynced('Init');
    },
    async bigScreen() {   // #1716 (D-1379): FM-1 Big Screen's hello (F0 7D 'F' 'S' 00/01 F7, about once a second) asks for
                          // the screen: nothing before it, the whole screen after 01, rows as the screen changes while it
                          // is said, and none from 3 s after the last one
      const listen = () => page.evaluate(async () => {
        if (window.__bs) return;
        window.__bs = { rows: 0, ys: new Set(), name: '' };
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const i of a.inputs.values()) if (/FM-1|Matryoshka/i.test(i.name ?? '')) i.addEventListener('midimessage', (e) => {
          const d = e.data;
          if (d[0] !== 0xf0 || d[1] !== 0x7d || d[2] !== 0x46 || d[3] !== 0x53) return;
          if (d[4] === 1) { window.__bs.rows++; window.__bs.ys.add(d[5] | (d[6] << 7)); }
          else if (d[4] === 2) window.__bs.name = String.fromCharCode(...d.slice(5, -1));
        });
      });
      const hello = (cmd) => page.evaluate(async (c) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) o.send([0xf0, 0x7d, 0x46, 0x53, c, 0xf7]);
      }, cmd);
      const seen = async () => { await sleep(400); return page.evaluate(() => ({ rows: window.__bs.rows, ys: window.__bs.ys.size, name: window.__bs.name })); };
      const redraw = async () => { await emu.turn(2, 1); await emu.elapse(150); await emu.turn(2, -1); await emu.elapse(150); };
      await check('big screen: a device page', await emu.home());
      await listen();
      await redraw();
      await emu.elapse(500);
      const quiet = await seen();
      await check('big screen: no row before a hello', quiet.rows === 0, `${quiet.rows} rows`);
      await hello(1);                                  // a new viewer: the whole screen (said again once a second, up to 5 s)
      let whole = await seen();
      for (let i = 0; i < 5 && whole.ys < 240; i++) {
        await emu.elapse(1000);
        await hello(0);
        whole = await seen();
      }
      await check('big screen: after the hello, every row of the screen arrives', whole.ys === 240, `${whole.ys} rows of 240 (${whole.rows} messages)`);
      await hello(0);                                  // the last hello
      await emu.elapse(1500);
      await redraw();
      const on = await seen();
      await check('big screen: 1.5 s after the last hello a redraw still sends rows', on.rows > whole.rows, `${whole.rows} -> ${on.rows}`);
      // (the sound's name waits behind the whole screen's rows in the SysEx ring: looked for once they have gone)
      await check('big screen: the sound\'s name arrives', on.name.length > 0, `'${on.name}'`);
      await emu.elapse(2000);                          // past 3 s since the last hello
      const off = await seen();
      await redraw();
      await emu.elapse(500);
      const after = await seen();
      await check('big screen: from 3 s after the last hello no row is sent', after.rows === off.rows, `${off.rows} -> ${after.rows}`);
      await page.evaluate(() => { window.__bs.name = ''; });
      await hello(2);                                  // only the sound's name: no rows
      await emu.elapse(1000);
      const named = await seen();
      await check('big screen: a name-only hello (02) sends the sound\'s name and no row',
        named.name.length > 0 && named.rows === after.rows, `'${named.name}', ${after.rows} -> ${named.rows} rows`);
    },
    async seqSidechain() {   // D-1367 (owner bug, 1.33-dev): a sidechain's Voicing on its own channel (channel 5, C1 only, as
                             // the other FM-1's Note Out plays it) keeps taking its notes after the SEQ page armed the track
                             // (D-545) and after leaving it; the armed track still takes the device's channel
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      /** SC IN (a Voicing on channel 5, C1 only) opens a VCA on a sine into the Output's left; a track (PATTERN) plays a
       *  Voicing from C3 up (so C1 through the track sounds nothing) that opens a VCA on another sine into its right */
      const fixture = () => page.evaluate(async () => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const p = newPatch(DEFS, 'T1367 SC SEQ');
        const main = p.modules.find((m) => m.type === 'fm1'), out = p.modules.find((m) => m.type === 'output');
        const wire = (a, ap, b, bp) => connect(p, DEFS, { module: a.id, port: ap }, { module: b.id, port: bp });
        const voice = (y, alloc, side) => {
          const v = addModule(p, DEFS.alloc, 200, y), o = addModule(p, DEFS.osc, 400, y), g = addModule(p, DEFS.vca, 600, y);
          Object.assign(v.params, alloc);
          wire(v, 'gate', g, 'cv');
          wire(o, 'out', g, 'in');
          wire(g, 'out', out, side);
          return v;
        };
        const sc = voice(0, { voices: 1, channel: 5, low: 36, high: 36 }, 'l');
        const inst = voice(300, { voices: 1, low: 48 }, 'r');
        const st = addModule(p, DEFS.steps, 0, 300);
        st.name = 'PATTERN';
        wire(main, 'keys', sc, 'keys');
        wire(st, 'keys', inst, 'keys');
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      });
      /** the FM-1's peak while note `note` on channel `ch` is held for 400 ms */
      const hit = async (note, ch) => {
        const m = await emu.mark();
        await midi([[0x90 + ch - 1, note, 100]]);
        await emu.elapse(400);
        const p = await emu.peak(m);
        await midi([[0x80 + ch - 1, note, 0]]);
        await emu.elapse(300);
        return p;
      };
      await check('seq sidechain: SC IN (channel 5, C1) and a track into an instrument open, synced', await openSynced(await fixture()));
      await emu.elapse(300);
      const before = await hit(36, 5);
      await loudCheck('seq sidechain: nothing armed: channel 5 C1 opens SC IN', before, before > LOUD, `peak ${before}`);
      await emu.tap(B.seq);
      await check('seq sidechain: SEQ opens the SEQ page (it arms PATTERN, D-545)', await emu.waitText('PATTERN', 3000));
      const onSeq = await hit(36, 5);
      await loudCheck('seq sidechain: on the SEQ page: channel 5 C1 still opens SC IN', onSeq, onSeq > LOUD, `peak ${onSeq}`);
      await emu.tap(B.home);
      await check('seq sidechain: HOME: the device page', await emu.waitOwnPage(3000));
      const after = await hit(36, 5);
      await loudCheck('seq sidechain: back on the device page, PATTERN still armed: channel 5 C1 still opens SC IN', after, after > LOUD, `peak ${after}`);
      const thru = await hit(60, 1);
      await loudCheck('seq sidechain: the armed PATTERN still plays channel 1 C4 through to its instrument', thru, thru > LOUD, `peak ${thru}`);
      const other = await hit(36, 1);
      await check('seq sidechain: channel 1 C1 opens nothing (not SC IN\'s channel, below the instrument\'s range)', other < QUIET, `peak ${other}`);
    },
    async sidechainCc() {   // D-1273, D-1368, D-1369: CC 119 on channel 16 into the FM-1 (USB) ducks a Compressor set to
                            // SIDE = MIDI, another channel does not, and with an MPE zone over channels 2..16 it still does;
                            // a Note Out sending as CC sends CC 119 on channel 16 at 127 rising and 0 falling
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      const rpn = (ch, lsb, v) => [[0xb0 + ch - 1, 101, 0], [0xb0 + ch - 1, 100, lsb], [0xb0 + ch - 1, 6, v]];
      /** a saw into a Compressor at the factory DUCK's settings, SIDE = MIDI on CC 119 / channel 16 with a 1 s hold, into
       *  the Output's left; `nout`: instead a 2 Hz square into a Note Out sending CC 119 on channel 16 */
      const fixture = (name, nout) => page.evaluate(async ([nm, n]) => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const p = newPatch(DEFS, nm);
        const out = p.modules.find((m) => m.type === 'output');
        const wire = (a, ap, b, bp) => connect(p, DEFS, { module: a.id, port: ap }, { module: b.id, port: bp });
        if (n) {
          const lfo = addModule(p, DEFS.lfo, 0, 0), no = addModule(p, DEFS.nout, 300, 0);
          Object.assign(lfo.params, { wave: 3, rate: 2, depth: 1 });
          Object.assign(no.params, { send: 1, channel: 16, cc: 119 });
          wire(lfo, 'out', no, 'gate');
        } else {
          const o = addModule(p, DEFS.osc, 0, 0), d = addModule(p, DEFS.dyn, 300, 0);
          Object.assign(o.params, { wave: 2, level: 0.8 });
          Object.assign(d.params, { thresh: -20, ratio: 8, attack: 0.003, release: 0.25, sidesrc: 1, sidech: 16, sidemsg: 119, hold: 1 });
          wire(o, 'out', d, 'in');
          wire(d, 'out', out, 'l');
        }
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      }, [name, !!nout]);
      /** the peak at rest, then the peak after `msgs` arrive (the hold is 1 s), then wait for the release */
      const duck = async (msgs) => {
        let m = await emu.mark();
        await emu.elapse(300);
        const rest = await emu.peak(m);
        await midi(msgs);
        await emu.elapse(150);
        m = await emu.mark();
        await emu.elapse(300);
        const after = await emu.peak(m);
        await emu.elapse(1800);
        return { rest, after, ratio: rest > 0 ? after / rest : 1 };
      };
      const show = (d) => `peak ${d.rest} -> ${d.after} (${d.ratio.toFixed(3)})`;
      await check('sidechain cc: a saw through a Compressor at SIDE = MIDI (CC 119, channel 16) opens, synced', await openSynced(await fixture('T1273 SC DUCK')));
      await emu.elapse(500);
      const a = await duck([[0xbf, 119, 127]]);
      await loudCheck('sidechain cc: it plays', a.rest, a.rest > LOUD, show(a));
      await check('sidechain cc: CC 119 at 127 on channel 16 ducks it (to under 0.4 of its peak)', a.ratio < 0.4, show(a));
      const b = await duck([[0xbe, 119, 127], [0xbf, 118, 127], [0xbf, 119, 0]]);
      await check('sidechain cc: CC 119 on channel 15, CC 118 and a value of 0 do not', b.ratio > 0.9, show(b));
      await midi(rpn(1, 6, 15));   // (MPE AUTO as made: RPN 6 makes the zone, channels 2..16)
      await emu.elapse(300);
      const c = await duck([[0xbf, 119, 127]]);
      await check('sidechain cc: with an MPE zone over channels 2..16, CC 119 on member channel 16 still ducks it', c.ratio < 0.4, show(c));
      await midi(rpn(1, 6, 0));
      await emu.elapse(300);
      await page.evaluate(() => { window.__noteLog = []; });
      await check('sidechain cc: a Note Out sending as CC (CC 119, channel 16) opens, synced', await openSynced(await fixture('T1368 SC OUT', true)));
      await emu.elapse(2000);
      const log = await page.evaluate(() => window.__noteLog.splice(0));
      const cc = log.filter((d) => d[0] === 0xbf && d[1] === 119);
      await check('sidechain cc: it sends CC 119 on channel 16, 127 and 0 in turn, and no note',
        cc.length >= 4 && cc.every((d, i) => (d[2] === 127 || d[2] === 0) && (i === 0 || d[2] !== cc[i - 1][2])) && !log.some((d) => (d[0] & 0xe0) === 0x80),
        `${log.length} messages: ${log.slice(0, 10).map((d) => d.map((x) => x.toString(16)).join(' ')).join(', ')}`);
    },
    async factorySidechain() {   // D-1241: the 808 Kit as it ships sends nothing; ARP + black 3 (LEGACY: ARP) switches SC OUT on,
                                 // the bar saying where to (D-1464), and then each kick (F3, the kick row) sends CC 119 on
                                 // channel 16 at its level (D-1242) and nothing else; Hera 6
                                 // with its factory Compressor switched on ducks a held chord to CC 119 on channel 16
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      const kicks = async () => {
        await page.evaluate(() => { window.__noteLog = []; });
        for (let k = 0; k < 4; k++) {
          await midi([[0x90, 53, 100]]);
          await emu.elapse(150);
          await midi([[0x80, 53, 0]]);
          await emu.elapse(250);
        }
        await emu.elapse(300);
        return page.evaluate(() => window.__noteLog.splice(0));
      };
      const show = (log) => `${log.length} messages: ${log.slice(0, 10).map((d) => d.map((x) => x.toString(16)).join(' ')).join(', ')}`;
      await check('factory sidechain: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await emu.elapse(500);
      const off = await kicks();
      await check('factory sidechain: SC OUT off as made: four kicks send nothing', !off.some((d) => (d[0] & 0xf0) === 0xb0 || (d[0] & 0xe0) === 0x80), show(off));
      const performance = (await T()).layout.fm1 === 'modern';
      const toggle = async on => {
        if (performance) {
          await emu.key(B.arp, true);
          await emu.elapse(650);
          await emu.tap(BLACK[2]);
          const state = `3 SC OUT ${on ? 'ON' : 'OFF'}`;
          await check(`factory sidechain: performance panel says ${state}`, await emu.waitText(state, 1500));
          await emu.key(B.arp, false);
        } else {
          await emu.tap(B.arp);
          if (on) await check('factory sidechain: ARP says SIDECHAIN OUT ON: USB', await emu.waitText('SIDECHAIN OUT ON: USB', 1000));
        }
      };
      await toggle(true);
      await emu.elapse(300);
      const on = await kicks();
      const cc = on.filter((d) => d[0] === 0xbf && d[1] === 119);
      await check('factory sidechain: ARP switches SC OUT on: each kick sends CC 119 on channel 16 (its level, 127 at velocity 100 with VELOCITY at 0, D-1242, then 0), and no note',
        cc.filter((d) => d[2] === 127).length === 4 && cc.filter((d) => d[2] > 0).length === 4 && cc.filter((d) => d[2] === 0).length >= 4 && !on.some((d) => (d[0] & 0xe0) === 0x80), show(on));
      await toggle(false);
      await emu.elapse(300);
      const again = await kicks();
      await check('factory sidechain: ARP again switches it off: nothing more after the CC 0 it ends on', !again.some((d) => d[0] === 0xbf && d[2] > 0), show(again));
      const ducked = (n) => page.evaluate(async (x) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { assembliesOf, bypassAssembly } = await import('/src/assembly.ts');
        const p = FM1_PRESETS[x]();
        bypassAssembly(p, assembliesOf(p).find((a) => a.label === 'Compressor'), false);
        return window.__m1test.openFactory(x, JSON.stringify(p));
      }, n);
      await check('factory sidechain: Hera 6 with its factory Compressor switched on opens, synced', await openSynced('Hera 6', ducked));
      await midi([[0x90, 48, 100], [0x90, 60, 100], [0x90, 64, 100], [0x90, 67, 100]]);
      await emu.elapse(1500);
      let m = await emu.mark();
      await emu.elapse(300);
      const rest = await emu.peak(m);
      await midi([[0xbf, 119, 127]]);
      await emu.elapse(30);
      m = await emu.mark();
      await emu.elapse(60);
      const after = await emu.peak(m);
      await midi([[0x80, 48, 0], [0x80, 60, 0], [0x80, 64, 0], [0x80, 67, 0]]);
      await loudCheck('factory sidechain: the held chord plays', rest, rest > LOUD, `peak ${rest}`);
      await check('factory sidechain: CC 119 on channel 16 ducks it (under 0.5 of its peak within the 0.1 s hold)', after < rest * 0.5, `peak ${rest} -> ${after}`);
    },
    async mpe() {   // #1404 (D-1358..D-1361): GLO > MIDI > NOTES > MPE EXP, AUTO as made: the zone over USB MIDI (RPN 6,
                    // RPN 0) in AUTO and ON, a member channel's note under a dense stream of its expression (coalesced,
                    // D-1360), a note under a dense stream of poly aftertouch (D-453), then OFF (RPN 6 ignored) and AUTO
                    // again. The streams go through the emulator's virtual port, which paces to 8 kB/s (#1418): about 1.1 s
                    // and 0.6 s here. On Init, whatever a scenario before left (customWavetable's drone takes no keys)
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      const rpn = (ch, lsb, v) => [[0xb0 + ch - 1, 101, 0], [0xb0 + ch - 1, 100, lsb], [0xb0 + ch - 1, 6, v]];
      await check('mpe: Init opens, synced', await openSynced('Init'));
      await check('mpe: GLO > MIDI > NOTES shows the row MPE EXP, AUTO with no zone as made', await menuTo('MPE EXP')
        && await emu.text('AUTO') && !(await emu.text('2-')));
      await midi(rpn(1, 6, 3));
      await check('mpe: AUTO: RPN 6 on channel 1 makes the zone (AUTO 2-4)', await emu.waitText('AUTO 2-4', 3000));
      await midi(rpn(1, 6, 0));
      await emu.elapse(300);
      await check('mpe: AUTO: RPN 6 = 0 ends it (AUTO)', await emu.waitText('AUTO', 3000) && !(await emu.text('2-4')));
      await emu.turn(ENC.k4, 1);
      await check('mpe: K4 right: ON, the whole lower zone (ON 2-16)', await emu.waitText('ON 2-16', 3000));
      await midi(rpn(1, 6, 3));
      await check('mpe: ON: RPN 6 on channel 1 sets three member channels (ON 2-4)', await emu.waitText('ON 2-4', 3000));
      await midi(rpn(1, 6, 0));
      await check('mpe: ON: RPN 6 = 0 removes the zone (ON NONE)', await emu.waitText('ON NONE', 3000));
      await midi([...rpn(1, 6, 15), ...rpn(2, 0, 12)]);
      await check('mpe: RPN 6 = 15 brings the whole zone back', await emu.waitText('ON 2-16', 3000));
      // a note on member channel 2 under 120 rounds of bend, pressure and CC 74 on channels 2..5 (1,440 messages)
      const stream = [];
      for (let i = 0; i < 120; i++) for (let ch = 2; ch <= 5; ch++) {
        const b = (i * 137 + ch * 1000) & 0x3fff;
        stream.push([0xe0 + ch - 1, b & 0x7f, b >> 7], [0xd0 + ch - 1, (i + ch) & 0x7f], [0xb0 + ch - 1, 74, (i * 3 + ch) & 0x7f]);
      }
      const m = await emu.mark();
      await midi([[0x91, 60, 100], ...stream]);
      await emu.elapse(1500);
      const p = await emu.peak(m);
      await midi([[0x81, 60, 0]]);
      await emu.elapse(400);
      await loudCheck('mpe: a member channel\'s note sounds under a dense stream of member expression', p, p > LOUD, `peak ${p}`);
      await check('mpe: the menu still shows the whole zone after the stream', await emu.waitText('ON 2-16', 3000));
      // a note on the master channel under 600 messages of poly aftertouch on its key and its neighbours (never in the ring)
      const poly = [];
      for (let i = 0; i < 600; i++) poly.push([0xa0, 58 + (i % 5), (i * 7) & 0x7f]);
      const m2 = await emu.mark();
      await midi([[0x90, 60, 100], ...poly]);
      await emu.elapse(1000);
      const p2 = await emu.peak(m2);
      await midi([[0x80, 60, 0]]);
      await emu.elapse(400);
      await loudCheck('mpe: a note sounds under a dense stream of poly aftertouch', p2, p2 > LOUD, `peak ${p2}`);
      await emu.turn(ENC.k4, -1);
      await emu.elapse(300);
      await emu.turn(ENC.k4, -1);
      await check('mpe: K4 left twice: OFF', await emu.waitText('OFF', 3000) && !(await emu.text('AUTO')) && !(await emu.text('2-16')));
      await midi(rpn(1, 6, 3));
      await emu.elapse(300);
      await check('mpe: OFF: RPN 6 is ignored', !(await emu.text('2-4')) && await emu.text('OFF'));
      await emu.turn(ENC.k4, 1);
      await check('mpe: K4 right: AUTO again, no zone', await emu.waitText('AUTO', 3000) && !(await emu.text('2-')));
      await emu.tap(B.glo);
      await check('mpe: GLO again: the device page', await emu.waitOwnPage(3000));
    },
    async tuning() {   // #1795: GLO > SOUND > TUNING > TUNING (EQUAL as made) and TUNING OUT (OFF as made); JI D on the panel, sent as
                       // the MIDI Tuning Standard's 2-byte real-time scale/octave message once TUNING OUT is on; the editor's
                       // FM-1 & MIDI > Tuning sends JI E to the ticked outputs (the emulator's port): the FM-1 shows MTS and
                       // sends nothing on; Equal: EQUAL again
      const mts = () => page.evaluate(() => (window.__mtsLog ?? []).splice(0));
      const want = (root) => page.evaluate(async (r) => {
        const { jiTable, mtsMessage } = await import('/src/tuning.ts');
        return mtsMessage(jiTable(r));
      }, root);
      const same = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);
      await check('tuning: Init opens, synced', await openSynced('Init'));
      await page.evaluate(async () => {   // the FM-1's tuning messages, from an access asked with sysex (FILTER_MIDI's listener has none)
        const a = window.__mtsAccess ??= await navigator.requestMIDIAccess({ sysex: true });
        for (const p of a.inputs.values()) {
          if (p.__mts) continue;
          p.__mts = true;
          p.addEventListener('midimessage', (e) => {
            if (e.data[0] === 0xf0 && e.data[1] === 0x7f && e.data[3] === 8) (window.__mtsLog = window.__mtsLog ?? []).push(Array.from(e.data));
          });
        }
      });
      const tab = await menuTo('TUNING OUT');
      await check('tuning: GLO > SOUND > TUNING shows TUNING EQUAL and TUNING OUT OFF as made', tab && await emu.text('EQUAL')
        && (await rowValue('TUNING OUT')) !== 'ON');
      await mts();
      for (let i = 0; i < 3; i++) {
        await emu.turn(ENC.k1, 1);
        await emu.elapse(150);
      }
      const ji = await emu.waitText('JI D', 3000);
      await emu.elapse(400);
      const quiet = await mts();
      await check('tuning: K1 three clicks right: JI D; TUNING OUT OFF: nothing sent', ji && !quiet.length, `${quiet.length} tuning messages`);
      await emu.turn(ENC.k2, 1);
      await emu.elapse(600);
      const sent = await mts(), d = await want(2);
      await check('tuning: K2 right, TUNING OUT ON: JI D goes out at once, F0 7F 7F 08 09 .. as the editor builds it', sent.length === 1 && same(sent[0], d),
        sent.map((m) => m.map((b) => b.toString(16)).join(' ')).join(', ') || 'nothing');
      await page.evaluate(() => document.querySelectorAll('#tuning-keys button')[5].click());   // (Equal, C, C#, D, D#, E)
      const got = await emu.waitText('MTS', 5000);
      await emu.elapse(600);
      const on = await mts();
      await check('tuning: the editor\'s Tuning E reaches the FM-1 (TUNING MTS), and a received tuning is not sent on', got && !on.length,
        `${got ? 'MTS shown' : 'no MTS'}; ${on.length} sent on`);
      await page.evaluate(() => document.querySelectorAll('#tuning-keys button')[0].click());
      await check('tuning: the editor\'s Equal: TUNING EQUAL', await emu.waitText('EQUAL', 5000));
      await emu.turn(ENC.k2, -1);
      await emu.elapse(300);
      await page.evaluate(() => localStorage.removeItem('matryoshka.tuning'));
      await check('tuning: GLO again: the device page', await menuClose());
    },
    async adaptTuning() {   // #1834 (D-1850, D-1852): GLO > SOUND > TUNING > TUNING ADAPT (zero-sum) with TUNING OUT on, on Hera 6
                            // (poly): C E G then A C E over USB MIDI; TUNING OUT sends each chord's table as real-time MTS,
                            // the same bytes the editor's tuning.ts builds for C major, then A minor (pure over the root,
                            // averaging to equal temperament)
      const mts = () => page.evaluate(() => (window.__mtsLog ?? []).splice(0));
      const want = (chord) => page.evaluate(async (c) => {
        const { adaptTable, mtsMessage } = await import('/src/tuning.ts');
        return mtsMessage(adaptTable(c, -1));
      }, chord);
      const same = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);
      const hex = (ms) => ms.map((m) => m.map((b) => b.toString(16)).join(' ')).join(', ') || 'nothing';
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      await check('adaptTuning: Hera 6 opens, synced', await openSynced('Hera 6'));
      await page.evaluate(async () => {   // the FM-1's tuning messages (as the tuning scenario listens)
        const a = window.__mtsAccess ??= await navigator.requestMIDIAccess({ sysex: true });
        for (const p of a.inputs.values()) {
          if (p.__mts) continue;
          p.__mts = true;
          p.addEventListener('midimessage', (e) => {
            if (e.data[0] === 0xf0 && e.data[1] === 0x7f && e.data[3] === 8) (window.__mtsLog = window.__mtsLog ?? []).push(Array.from(e.data));
          });
        }
      });
      await check('adaptTuning: GLO > SOUND > TUNING', await menuTo('TUNING OUT'));
      for (let i = 0; i < 13; i++) {   // (EQUAL, JI C .. JI B, then ADAPT)
        await emu.turn(ENC.k1, 1);
        await emu.elapse(150);
      }
      await check('adaptTuning: K1 thirteen clicks right: TUNING ADAPT', await emu.waitText('ADAPT', 3000));
      await emu.turn(ENC.k2, 1);
      await emu.elapse(600);
      const first = await mts(), eq = await want(-1);
      await check('adaptTuning: TUNING OUT ON sends the table at once (no chord yet: equal temperament)', first.length === 1 && same(first[0], eq), hex(first));
      await midi([[0x90, 60, 100], [0x90, 64, 100], [0x90, 67, 100]]);
      await emu.elapse(600);
      const cmaj = await mts(), c = await want(0 * 8 + 0);
      await check('adaptTuning: C E G: one message, C major tuned pure and zero-sum', cmaj.length === 1 && same(cmaj[0], c), hex(cmaj));
      await midi([[0x80, 67, 0], [0x90, 57, 100]]);
      await emu.elapse(600);
      const amin = await mts(), am = await want(9 * 8 + 1);
      await check('adaptTuning: A C E (C and E held): one message, A minor', amin.length === 1 && same(amin[0], am), hex(amin));
      await midi([[0x80, 57, 0], [0x80, 60, 0], [0x80, 64, 0]]);
      await emu.elapse(400);
      await check('adaptTuning: every note let go: the chord stays, nothing sent', !(await mts()).length);
      await emu.turn(ENC.k2, -1);
      await emu.elapse(150);
      for (let i = 0; i < 13; i++) {
        await emu.turn(ENC.k1, -1);
        await emu.elapse(150);
      }
      await check('adaptTuning: back to TUNING EQUAL, TUNING OUT OFF', await emu.waitText('EQUAL', 3000) && !(await mts()).length);
      await check('adaptTuning: GLO again: the device page', await menuClose());
    },
    async patterns() {   // #375: a pattern or song chosen on the FM-1 reaches the editor, the editor's reaches the FM-1;
                         // Silver Box ships without them: the editor opens it with the patterns it shipped with up to 1.24.1
      const patterned = (name) => page.evaluate(async (n) => {
        const { factoryWithPatterns } = await import('/src/presets.ts');
        return window.__m1test.openFactory(n, JSON.stringify(factoryWithPatterns(n)));
      }, name);
      await check('patterns: Silver Box with its patterns opens, synced', await openSynced('Silver Box', patterned));
      const seqOf = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'fm1')?.seq ?? {};
      const modern = (await T()).layout.fm1 === 'modern';
      await emu.tap(B.seq);
      await check('patterns: the SEQ bar shows P01', await emu.waitText(modern ? stepsHeading(true, 1) : 'P01', 3000));
      await pickPattern(modern, 2);
      await check('patterns: select pattern 2: the editor follows (pattern 2)', !!(await until(async () => (await seqOf()).pattern === 1, 3000)), JSON.stringify(await seqOf()));
      await page.keyboard.press(']');
      await check('patterns: ] in the editor: the FM-1 plays pattern 3', await emu.waitText(modern ? stepsHeading(true, 3) : 'P03', 3000));
      await emu.snap('patterns');
      await emu.tap(modern ? B.seq : B.scl);
      await check('patterns: from STEPS opens the SONG page with its song', await emu.waitText('SONG 1', 3000));
      if (modern) await seqWith(modern146 ? B.play : B.seq, () => emu.tap(BLACK[0]));
      else await emu.turn(ENC.k4, 1);
      await check('patterns: enable song 1: the editor plays song 1 too', !!(await until(async () => (await seqOf()).song === 1, 3000)), JSON.stringify(await seqOf()));
      await emu.tap(B.play);
      await emu.elapse(400);
      const m = await emu.mark();
      await emu.elapse(1500);
      const p = await emu.peak(m);
      await loudCheck('patterns: PLAY plays the song on the FM-1', p, p > LOUD, `peak ${p}`);
      await emu.tap(B.play);
      if (modern) await seqWith(modern146 ? B.play : B.seq, () => emu.tap(BLACK[0]));
      else await emu.turn(ENC.k4, -1);
      await check('patterns: disable the song: the editor plays the pattern again', !!(await until(async () => !(await seqOf()).song, 3000)));
      await emu.tap(modern ? B.seq : B.scl);
      if (modern) await pickPattern(true, 3);
      const tracksOf = async () => JSON.parse(await patchJson()).modules.filter((m) => m.type === 'steps');
      // LEGACY resizes every track at once; MODERN's SIZE acts on the track in view.
      const resize = async (dir) => {
        if (!modern) {
          await seqWith(B.seq, async () => {
            await emu.tap(dir > 0 ? B.octUp : B.octDown);
            const word = dir > 0 ? 'DOUBLED:' : 'HALVED:';
            await check(`patterns: SEQ held + OCT: ${word} n STEPS`, await emu.waitText(word, 2000));
          });
          return;
        }
        const tracks = await tracksOf();
        for (const [i, track] of tracks.entries()) {
          const len = track.patterns?.[1]?.len || track.params.len || 16;
          const want = dir > 0 ? len * 2 : Math.floor(len / 2);
          await seqWith(B.edit, async () => {
            await emu.turn(ENC.k4, dir);
            await check(`patterns: track ${i + 1} SIZE ${want}`, await emu.waitText('SIZE', 2000) && await emu.waitText(String(want), 2000));
          });
          if (tracks.length > 1) await seqWith(trackButton, () => emu.tap(BLACK[(i + 1) % tracks.length]));
        }
      };
      await resize(1);
      // (a track's `patterns` start at pattern 2: pattern 3 is index 1)
      await check('patterns: the editor doubles pattern 3 too (PATTERN_OP)', !!(await until(async () => (await tracksOf()).every((t) => t.patterns?.[1]?.len), 3000)),
        JSON.stringify((await tracksOf()).map((t) => t.patterns?.[1]?.len)));
      // D-841: SEQ held + OCT- halves pattern 3 of every track again; the editor halves its copy too (PATTERN_OP op 5)
      const doubledLens = (await tracksOf()).map((t) => t.patterns?.[1]?.len);
      await resize(-1);
      await check('patterns: the editor halves pattern 3 too (PATTERN_OP)',
        !!(await until(async () => (await tracksOf()).every((t, i) => t.patterns?.[1]?.len === Math.floor(doubledLens[i] / 2)), 3000)),
        JSON.stringify({ doubled: doubledLens, now: (await tracksOf()).map((t) => t.patterns?.[1]?.len) }));
      await leaveSteps();
      await shot('patterns');
    },
    async seqKnobs() {   // D-1462: K1..K4 on the SEQ page with no step held are the shown track's LEN, RATE, SWING, GATE; the
                         // editor follows through PARAM_NOW
      await check('seqKnobs: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('seqKnobs: the uploaded instrument has focus', await focusDevice('Silver Box'));
      const modern = (await T()).layout.fm1 === 'modern';
      const swingOf = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps')?.params?.swing ?? 50;
      const before = await swingOf();
      await emu.tap(B.seq, 120);
      if (modern) await check('seqKnobs: STEPS shows the track swing', await emu.waitText(stepsHeading(true), 3000) && await emu.waitText('SWING', 2000));
      await emu.turn(ENC.k3, 1);
      const raised = await until(async () => { const swing = await swingOf(); return swing > before ? swing : null; }, 3000);
      await check('seqKnobs: the editor\'s track swing follows', !!raised, `swing ${await swingOf()}`);
      await check('seqKnobs: K3 on the SEQ page names the track\'s swing (SWING n%)',
        !!raised && (modern ? await waitCap(2, 'SWING', `${raised}%`) : await emu.waitText(`SWING ${raised}%`, 2000)));
      await emu.turn(ENC.k3, -1);
      await check('seqKnobs: K3 back restores the track swing', !!(await until(async () => (await swingOf()) === before, 3000)));
      await leaveSteps();
    },
    async seqSolo() {   // PLAY + white on TRACKS (LEGACY: SEQ + white), again brings the mutes back
      await check('seqSolo: Silver Box opens, synced', await openSynced('Silver Box'));
      const modern = (await T()).layout.fm1 === 'modern';
      if (modern) {
        await check('seqSolo: the uploaded instrument has focus', await focusDevice('Silver Box'));
        await emu.tap(B.seq, 120);
        await emu.tap(B.env, 120);
        await check('seqSolo: TRACKS opens', await emu.waitText('TRACKS', 2000));
      }
      await seqWith(modern146 ? B.scl : modern ? B.play : B.seq, async () => {
        const key = modern146 ? BLACK[0] : WHITE[0];
        await emu.tap(key);
        await check('seqSolo: track 1: the bar says SOLO', await emu.waitText('SOLO', 2000));
        await emu.tap(key);
        await check('seqSolo: again: SOLO OFF', await emu.waitText('SOLO OFF', 2000));
      });
      if (modern) {
        await emu.tap(B.env);
        await leaveSteps();
      }
      await emu.elapse(300);
    },
    async seqRowMute() {   // #1510: the 909 Kit's one DRUMS track. PLAY + black or white on STEPS
                           // (LEGACY: SEQ + black or white); the editor follows (MUTE_NOW's rows) and leads (MUTE's)
      await check('seqRowMute: 909 Kit opens, synced', await openSynced('909 Kit'));
      const { modules } = JSON.parse(await patchJson());
      const id = modules.find((m) => m.type === 'steps').id;
      const maps = modules.filter((m) => m.type === 'drummap');
      // Every mapped note but the snare, including the other banks. A zero row is unused.
      const soloMask = [0, 0, 0, 0];
      for (const map of maps) for (let i = 1; i <= BLACK.length; i++) {
        const n = map.params[`n${i}`];
        if (n && n !== maps[0].params.n2) soloMask[n >>> 5] |= 1 << (n & 31);
      }
      const soloed = w => soloMask.every((mask, i) => w[i] === (mask >>> 0));
      const rows = () => page.evaluate((x) => window.__m1test.rowMutes(x), id);
      const count = (w) => w.reduce((s, x) => { let c = 0; for (let v = x >>> 0; v; v >>>= 1) c += v & 1; return s + c; }, 0);
      const modern = (await T()).layout.fm1 === 'modern';
      if (modern) {
        await check('seqRowMute: the uploaded kit has focus', await focusDevice('909 kit'));
        await emu.tap(B.seq, 120);
        await check('seqRowMute: STEPS shows the drum grid', await emu.waitText('KICK', 2000) && await emu.waitText('SNARE', 2000));
      }
      const mute = modern ? B.play : B.seq;
      let held = false, row1 = -1;
      try {
        await emu.key(mute, true);
        held = true;
        await emu.elapse(150);
        await emu.tap(BLACK[0]);
        await check('seqRowMute: mute with black key 1: its row MUTED (the track not: no NO TRACK, no track muted)', await emu.waitText('MUTED', 2000));
        const one = await until(async () => { const w = await rows(); return count(w) === 1 ? w : null; }, 3000);
        await check('seqRowMute: the editor follows: one row muted', !!one, JSON.stringify(await rows()));
        if (one) row1 = one.findIndex((x) => x !== 0) * 32 + Math.log2(one.find((x) => x !== 0) >>> 0);
        await emu.tap(BLACK[0]);
        await check('seqRowMute: again: ON, the editor none', await emu.waitText(' ON', 2000) && !!(await until(async () => count(await rows()) === 0, 3000)));
        await emu.key(mute, false);
        held = false;
        await seqWith(modern146 ? B.scl : mute, async () => {
          const soloKey = modern146 ? BLACK[1] : WHITE[1];
          await emu.tap(soloKey);
          await check('seqRowMute: solo row 2: SOLO, every other row muted in the editor too', await emu.waitText('SNARE SOLO', 2000)
            && !!(await until(async () => soloed(await rows()), 3000)), JSON.stringify(await rows()));
          await emu.tap(soloKey);
          await check('seqRowMute: again: SOLO OFF', await emu.waitText('SOLO OFF', 2000));
          await check('seqRowMute: the editor restores every row after solo', !!(await until(async () => count(await rows()) === 0, 3000)), JSON.stringify(await rows()));
        });
        await emu.elapse(300);
        if (row1 >= 0) {                            // the editor leads: its mute of row 1 reaches the FM-1, whose black key 1 then unmutes it
          await page.evaluate(([x, n]) => window.__m1test.rowMute(x, n, true), [id, row1]);
          await emu.elapse(500);
          await emu.key(mute, true);
          held = true;
          await emu.elapse(150);
          await emu.tap(BLACK[0]);
          await check('seqRowMute: a row the editor muted: the FM-1 had it (black key 1 now says ON), the editor none again',
            await emu.waitText(' ON', 2000) && !!(await until(async () => count(await rows()) === 0, 3000)));
        }
      } finally {
        if (held) await emu.key(mute, false);
        await emu.elapse(300);
        if (modern) await leaveSteps();
      }
    },
    async tapTempo() {   // D-1463: tap PLAY under GLO (LEGACY: GLO under PLAY) on the beat; restore the tempo setting
                         // as it was again at the end, whatever failed (a run left the rig at GLOBAL 101, one before at 20)
      await check('tapTempo: Silver Box opens, synced', await openSynced('Silver Box'));
      const was = await tempoSetting();
      const modern = (await T()).layout.fm1 === 'modern';
      const modifier = modern ? B.glo : B.play, beat = modern ? B.play : B.glo;
      let held = false;
      try {
        // Start outside the target band: the editor's previous 120 must not satisfy the check.
        await setTempo({ mode: was.mode, bpm: 100 });
        await check('tapTempo: the FM-1 starts at 100 bpm', await emu.waitText('100', 2000));
        await emu.key(modifier, true);
        held = true;
        await emu.elapse(150);
        // Schedule downbeats on the target's clock, including each tap and LCD read in the interval.
        const start = await emu.now();
        await emu.tap(beat);
        await check('tapTempo: the first tap says TAP: TAP AGAIN', await emu.waitText('TAP AGAIN', 2000));
        for (let i = 1; i < 4; i++) {
          const left = start + i * 500 - await emu.now();
          if (left > 0) await emu.elapse(left);
          await emu.tap(beat);
        }
        const bpm = await until(async () => {
          const t = await tempoSetting();
          return t.mode === was.mode && Math.abs(t.bpm - 120) <= 2 ? t.bpm : null;
        }, 2000);
        await check('tapTempo: taps 500 ms apart: FM-1 and editor agree on 120 bpm (± 2)',
          !!bpm && await emu.waitText(modern ? String(bpm) : `TEMPO ${bpm}`, 2000), `editor ${(await tempoSetting()).bpm} bpm`);
        await emu.key(modifier, false);
        held = false;
        await emu.elapse(300);
        await check('tapTempo: GLO opened no menu, PLAY started nothing', await emu.waitOwnPage(3000) && !(await T()).deviceRunning);
      } finally {
        if (held) {
          await emu.key(modifier, false);
          await emu.elapse(300);
        }
        const tapped = await tempoSetting();
        await setTempo(was);
        const back = await tempoShows(was);
        await check(`tapTempo: GLO > TIME > TEMPO > TEMPO back to ${back.want}, as it was before the taps`, back.ok, `reads ${back.read} (the taps left ${tapped.bpm})`);
      }
    },
    async seqShift() {   // D-848: SEQ held + ALGO shifts the shown track's pattern round its length; the editor shifts its copy
      const patterned = (name) => page.evaluate(async (n) => {   // (Silver Box with the patterns it shipped with: notes to shift)
        const { factoryWithPatterns } = await import('/src/presets.ts');
        return window.__m1test.openFactory(n, JSON.stringify(factoryWithPatterns(n)));
      }, name);
      await check('seqShift: Silver Box with its patterns opens, synced', await openSynced('Silver Box', patterned));
      const notesOf = async () => JSON.stringify(JSON.parse(await patchJson()).modules.filter((m) => m.type === 'steps').map((m) => [m.notes, m.patterns, m.locks]));   // (every track, every pattern: the one shown may be any)
      const modern = (await T()).layout.fm1 === 'modern';
      await emu.tap(B.seq);
      await emu.elapse(400);
      await pickPattern(modern, 2);
      await check('seqShift: select pattern 2', await emu.waitText(modern ? stepsHeading(true, 2) : 'P02', 3000));
      await emu.elapse(300);
      const before = await notesOf();
      const modifier = modern ? B.edit : B.seq, shift = modern ? ENC.k1 : ENC.algo;
      await emu.key(modifier, true);
      await emu.elapse(150);
      await emu.turn(shift, 1);
      await check('seqShift: SHIFT +1', await emu.waitText('SHIFT +1', 2000));
      await check('seqShift: the editor shifts its copy too (PATTERN_OP 6)', !!(await until(async () => (await notesOf()) !== before, 3000)));
      await emu.turn(shift, -1);
      await check('seqShift: shift back: the notes as they were', !!(await until(async () => (await notesOf()) === before, 3000)));
      await emu.key(modifier, false);
      await emu.elapse(300);
      await leaveSteps();
    },
    async patternLength() {   // #1892: a stored pattern loaded on the SEQ page plays at the length and rate it was saved
                              // with, and the editor follows. Silver Box with its patterns, its first track 32 steps at
                              // 1/8: the send stores pattern 2 (on the track's) and the FM-1 links it; the track then goes to 16
                              // steps at 1/16 from the editor. The store's browser (SEQ held + SEL, then SEL) loads the
                              // entry into P02 (32 steps at 1/8 of its own) and into P01 (the track 32 steps at 1/8 again,
                              // PATTERN_OP 7)
      const patterned = (name) => page.evaluate(async (n) => {
        const { factoryWithPatterns } = await import('/src/presets.ts');
        const p = factoryWithPatterns(n);
        const t = p.modules.find((m) => m.type === 'steps' && m.patterns?.[0]?.notes?.length);
        if (!t) return false;
        t.params.len = 32;
        t.params.rate = 2;
        delete t.patterns[0].len;
        delete t.patterns[0].rate;
        window.__lenTrack = t.id;
        return window.__m1test.openFactory(n, JSON.stringify(p));
      }, name);
      await check('patternLength: Silver Box with its patterns, a track of 32 steps at 1/8, opens synced', await openSynced('Silver Box', patterned));
      await check('patternLength: the uploaded instrument has focus', await focusDevice('Silver Box'));
      const id = await page.evaluate(() => window.__lenTrack);
      const track = async () => JSON.parse(await patchJson()).modules.find((m) => m.id === id);
      const p2 = JSON.stringify((await track()).patterns[0].notes);
      await page.evaluate((m) => { window.__m1test.param(m, 'len', 16); window.__m1test.param(m, 'rate', 4); }, id);
      await emu.elapse(600);
      await check('patternLength: the track now 16 steps at 1/16, pattern 2 on its length and rate',
        (await track()).params.len === 16 && (await track()).params.rate === 4 && !(await track()).patterns[0].len && (await track()).patterns[0].rate === undefined);
      const modern = (await T()).layout.fm1 === 'modern';
      let linkedPosition;
      const load = async (n) => {
        if (modern) {
          // LOAD starts at the linked entry (then the last load). Step away and
          // back to reload that same stored pattern into each destination.
          await seqWith(B.edit, async () => {
            await emu.turn(ENC.algo, 1);
            // While EDIT is held its STORE header replaces the pattern number.
            await check(`patternLength: EDIT shows STORE with LOAD and KEEP for pattern ${n}`,
              await emu.waitText('STORE', 2000) && await emu.waitText('LOAD', 2000) && await emu.waitText('KEEP', 2000));
            await emu.turn(ENC.k1, 1);
            await emu.elapse(400);
            await emu.turn(ENC.k1, -1);
            await check(`patternLength: stored pattern loaded into P${n}`, await emu.waitText('SILVER BOX P02', 2000) && await emu.text(`P${n}: `));
          });
          await check(`patternLength: release EDIT returns to pattern ${n}`, await emu.waitText(stepsHeading(true, n), 2000));
          return;
        }
        await emu.key(B.seq, true);
        await emu.elapse(150);
        await emu.tap(B.scl);
        await emu.key(B.seq, false);
        await emu.elapse(300);
        const target = n === 2 ? 'LOAD INTO P02' : 'LOAD INTO P01  1/';
        await check(`patternLength: the store browser shows ${target}`, await emu.waitText(target, 3000));
        // P02 opens at its link. P01 opens at the first record, which may belong to a previous scenario.
        if (n === 2) {
          const header = (await emu.texts()).find(s => s.includes('LOAD INTO P02'));
          linkedPosition = Number(header?.match(/P02\s+(\d+)\//)?.[1]);
          if (!linkedPosition) throw new Error(`Missing P02 store position: ${header}`);
        } else if (linkedPosition > 1) {
          await emu.turn(ENC.preset, linkedPosition - 1);
          await check('patternLength: P01 selects the same stored entry as P02',
            await emu.waitText(`LOAD INTO P01  ${linkedPosition}/`, 3000));
        }
        await emu.tap(B.scl);
      };
      await emu.tap(B.seq);
      await pickPattern(modern, 2);
      await check('patternLength: select pattern 2', await emu.waitText(modern ? stepsHeading(true, 2) : 'P02', 3000));
      await load(2);
      await check('patternLength: load pattern 2\'s entry into P02: the editor\'s pattern 2 plays its 32 steps at 1/8 (its own)',
        !!(await until(async () => { const p = (await track()).patterns[0]; return p.len === 32 && p.rate === 2 && JSON.stringify(p.notes) === p2; }, 4000)), JSON.stringify((await track()).patterns[0]));
      await pickPattern(modern, 1);
      await check('patternLength: return to pattern 1', await emu.waitText(modern ? stepsHeading(true, 1) : 'P01', 3000));
      await load(1);
      await check('patternLength: load it into P01: the editor\'s track is 32 steps at 1/8 again (PATTERN_OP 7), pattern 2 keeps its own',
        !!(await until(async () => { const t = await track(); return t.params.len === 32 && t.params.rate === 2 && t.patterns[0].len === 32 && t.patterns[0].rate === 2
          && JSON.stringify(t.notes) === p2 && JSON.stringify(t.patterns[0].notes) === p2; }, 4000)),
        JSON.stringify({ len: (await track()).params.len, rate: (await track()).params.rate, p2: (await track()).patterns[0] }));
      await leaveSteps();
    },
    async patternSwing() {   // #1898 (D-1462 amended, D-1565, D-1566): on pattern 2 K3 on the SEQ page sets the pattern's own
                             // swing (PATTERN_OP 8: the editor follows), and K3 on the SONG page an entry's repeat count
                             // (SONG_NOW). After patternLength: the patch it sends stores an entry, which would be first in
                             // that scenario's browser
      const patterned = (name) => page.evaluate(async (n) => {
        const { factoryWithPatterns } = await import('/src/presets.ts');
        return window.__m1test.openFactory(n, JSON.stringify(factoryWithPatterns(n)));
      }, name);
      await check('patternSwing: Silver Box with its patterns opens, synced', await openSynced('Silver Box', patterned));
      await check('patternSwing: the uploaded instrument has focus', await focusDevice('Silver Box'));
      const steps = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps');
      const seqOf = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'fm1')?.seq ?? {};
      const trackSwing = (await steps()).params?.swing ?? 50;
      const modern = (await T()).layout.fm1 === 'modern';
      await emu.tap(B.seq);
      await pickPattern(modern, 2);
      await check('patternSwing: select pattern 2', !!(await until(async () => (await seqOf()).pattern === 1, 3000)), JSON.stringify(await seqOf()));
      await emu.elapse(400);
      // One detent is one swing level. A later detent while SEQ is down would cancel its tap.
      await emu.turn(ENC.k3, 1);
      await check('patternSwing: K3 shows swing on pattern 2', modern
        ? await waitCap(2, 'SWING', '52%') && await emu.waitText(stepsHeading(true, 2), 2000)
        : await emu.waitText('(P02 OWN)', 2000));
      await check('patternSwing: the editor\'s pattern 2 has a swing of its own, the track\'s stays',
        !!(await until(async () => { const t = await steps(); return t.patterns?.[0]?.swing === 52 && (t.params?.swing ?? 50) === trackSwing; }, 3000)),
        JSON.stringify({ own: (await steps()).patterns?.[0]?.swing, track: (await steps()).params?.swing }));
      await emu.tap(modern ? B.seq : B.scl, 120);
      await check('patternSwing: from STEPS opens the SONG page', await emu.waitText('SONG 1', 3000));
      const n = ((await seqOf()).songs?.[0] ?? []).length;
      if (!n) { if (modern) await emu.tap(WHITE[0]); else await emu.turn(ENC.k1, 1); }
      await emu.elapse(300);
      await emu.turn(ENC.k3, 1);
      await check('patternSwing: K3 on the SONG page: the entry plays twice (X2)',
        modern ? await waitCap(2, 'TIMES', '2X') : await emu.waitText('X2', 2000));
      await check('patternSwing: the editor\'s song entry follows (times 2)',
        !!(await until(async () => (await seqOf()).songs?.[0]?.[0]?.times === 2, 3000)), JSON.stringify((await seqOf()).songs?.[0]?.[0]));
      await emu.turn(ENC.k3, -1);
      await check('patternSwing: K3 back restores one pass in the editor',
        !!(await until(async () => { const entry = (await seqOf()).songs?.[0]?.[0]; return entry && (entry.times ?? 1) === 1; }, 3000)));
      await emu.tap(modern ? B.seq : B.scl, 120);
      await leaveSteps();
    },
    async sandbox() {
      await page.evaluate(() => window.__sent.splice(0));
      await openSandbox();
      const s = await until(async () => { const x = await T(); return x.sandbox ? x : null; });
      await check('sandbox: over budget with Live on is sandbox mode', !!s?.sandbox, `chip ${(await T()).chip}`);
      const shown = await emu.waitSandboxPage();
      const sent = await page.evaluate(() => window.__sent.slice());
      const pauseAt = sent.findIndex((x) => x[1] === 0x2c && x[3][0] === 1);
      const pageAt = sent.findIndex((x) => x[1] === 0x31);
      await check('sandbox: pause precedes the page', pauseAt >= 0 && pageAt > pauseAt, `sent ${sent.map((x) => x[1].toString(16)).join(' ')}`);
      await check('sandbox: the FM-1 shows the sandbox page, a device page with SANDBOX in its footer', shown);
      // (the fields after the rows, D-468: the header's dashes, the tempo, unsaved edits, the armed devices; 217 bytes on the wire)
      await check('sandbox: the editor sends SANDBOX with its header and footer fields', sent.some((x) => x[1] === 0x31 && x[2] >= 217),
        `SANDBOX frames of ${[...new Set(sent.filter((x) => x[1] === 0x31).map((x) => x[2]))].join(', ')} bytes`);
      await emu.snap('sandbox');
      const p = await emu.notePeak();
      await check('sandbox: the FM-1 is silent under a key', p < QUIET, `peak ${p}`);
      await check('sandbox: the editor follows the FM-1', (await T()).following);
      await shot('sandbox');
    },
    async arp() {
      await inSandbox();
      const before = await soundJson();
      await emu.tap(B.arp);
      const changed = await until(async () => (await soundJson()) !== before, 1500);
      await emu.elapse(700);
      await emu.tap(B.arp);
      const mid = await soundJson();
      const back = await until(async () => (await soundJson()) === before, 3000);
      if (changed && !back) console.log(`  ARP 1: ${diff(JSON.parse(before), JSON.parse(mid)).join('; ')}\n  ARP 2: ${diff(JSON.parse(mid), JSON.parse(await soundJson())).join('; ')}`);
      if (!changed) return skip('sandbox: ARP toggles on, and off again', 'ARP changes nothing in this patch');
      await check('sandbox: ARP toggles on, and off again', changed && back, `first press ${changed ? 'changed the patch' : 'changed nothing'}, second ${back ? 'undid it' : 'did not undo it'}`);
    },
    async arpQuick() {   // a quick second press, as a hand does it (300 ms apart)
      await inSandbox();
      await page.evaluate(() => { window.__midiLog.splice(0); window.__m1test.inputs(); });
      const before = await soundJson();
      await emu.tap(B.arp);
      await emu.elapse(100);
      await emu.tap(B.arp);
      await emu.elapse(1500);
      // (where the editor ends, once both CCs reached it: a busy machine may still be on the first)
      const after = (await until(async () => { const x = await soundJson(); return x === before ? x : null; }, 2000)) ?? (await soundJson());
      const log = await page.evaluate(() => window.__midiLog.splice(0).filter((x) => x[2] === 86));
      await check('sandbox: ARP pressed twice quickly ends where it began', after === before, after === before ? '' : `${diff(JSON.parse(before), JSON.parse(after)).join('; ')} (CC 86 seen: ${log.map((x) => `${x[3]}@${x[0]}`).join(' ')})`);
      if (after !== before) { await emu.tap(B.arp); await emu.elapse(1500); }
    },
    async oct() {
      await inSandbox();
      const o0 = (await T()).octave;
      await emu.tap(B.octUp);
      const up = await until(async () => (await T()).octave === o0 + 1, 1500);
      await emu.tap(B.octDown);
      const down = await until(async () => (await T()).octave === o0, 1500);
      await check('sandbox: OCT+ / OCT- move the editor\'s octave', !!up && !!down, `from ${o0}: after OCT+ ${up ? o0 + 1 : 'unchanged'}, then ${(await T()).octave}`);
    },
    async preset() {
      await inSandbox();
      const name = (await T()).patch;
      await emu.turn(ENC.preset, 1);
      await check('sandbox: PRESET says SANDBOX: PATCH STAYS', await emu.waitText('SANDBOX: PATCH STAYS', 1500));
      await emu.snap('preset');
      await emu.elapse(300);
      await check('sandbox: PRESET leaves the editor\'s patch', (await T()).patch === name);
    },
    async tempo() {
      await inSandbox();
      // PLAY held + PRESET in sandbox mode sets the browser patch's tempo, a bpm a click (D-232); PLAY's release then
      // starts nothing, and the FM-1's footer shows the new tempo. With Tempo: Global (as made, D-907) it is the global
      // tempo (the setting in the page's storage), else Main's
      const tempoOf = async () => {
        const g = await page.evaluate(() => { try { return JSON.parse(localStorage.getItem('matryoshka.tempo') ?? 'null'); } catch { return null; } });
        return g?.mode === 'global' ? g.bpm : JSON.parse(await patchJson()).modules.find((m) => m.type === 'fm1')?.params.tempo;
      };
      const t0 = await tempoOf();
      if (t0 === undefined) return check('sandbox: PLAY held + PRESET (skipped: the patch has no Main)', true);
      const want = Math.min(300, Math.round(t0) + 2);
      const run0 = (await T()).playing;
      const turn = async (clicks) => {
        await emu.key(B.play, true);
        await emu.elapse(200);
        await emu.turn(ENC.preset, clicks);
        await emu.elapse(200);
        await emu.key(B.play, false);
      };
      const was = await tempoSetting();   // (the editor sends the tempo it turns to the FM-1: as it was at the end, whatever failed)
      try {
        await turn(2);
        const moved = await until(async () => (await tempoOf()) === want, 3000);
        await check('sandbox: PLAY held + PRESET sets the browser patch\'s tempo', !!moved, `${t0} -> ${await tempoOf()} (want ${want})`);
        await emu.elapse(500);
        await check('sandbox: PLAY\'s release after it starts and stops nothing', (await T()).playing === run0, `playing ${(await T()).playing}, was ${run0}`);
        await check('sandbox: the FM-1\'s footer shows the new tempo', await emu.waitText(String(want), 3000));
        await emu.snap('sandbox-tempo');
      } finally {
        await setTempo(was);
        const same = async () => { const s = await tempoSetting(); return s.mode === was.mode && s.bpm === was.bpm ? s : null; };
        await check(`sandbox: the tempo setting back to ${was.mode} ${was.bpm}, as it was`, !!(await until(same, 3000)), JSON.stringify(await tempoSetting()));
        await emu.elapse(1700);
      }
    },
    async nudge() {
      await inSandbox();
      // SEQ in sandbox mode: the FM-1 opens no SEQ page, its header says where that is done (D-249); a second tap undoes
      // whatever the editor did with the first, so the steps after it start where they did
      await emu.elapse(1700);
      await emu.tap(B.seq);
      await check('sandbox: SEQ says SANDBOX: SEQ IN EDITOR', await emu.waitText('SANDBOX: SEQ IN EDITOR', 1500));
      await emu.snap('sandbox-seq-nudge');
      await emu.tap(B.seq);
      await check('sandbox: still sandbox mode after SEQ', (await T()).sandbox && (await emu.waitSandboxPage(3000)));
    },
    async leave() {
      const n = (await T()).loads;
      await open('Init');
      const s = await sentAfter(n);
      await check('leave: under budget again, synced', !!s, `chip ${(await T()).chip}`);
      await check('leave: the FM-1 shows its device page', await emu.waitOwnPage());
      await emu.elapse(500);
      const p = await emu.notePeak();
      await loudCheck('leave: the FM-1 sounds again', p, p > LOUD, `peak ${p}`);
    },
    async reconnect() {
      await openSandbox();
      await check('reconnect: sandbox mode before closing the tab', !!(await until(async () => (await T()).sandbox)) && await emu.waitSandboxPage());
      // (the open patch is saved for the next visit)
      await until(() => page.evaluate((name) => { try { return JSON.parse(localStorage.getItem('matryoshka.patch') ?? 'null')?.name === name; } catch { return false; } }, sandboxName), 4000);
      await emu.elapse(300);
      await page.close();   // the tab goes: the FM-1 plays its own patch again after about 5 s
      const own = await emu.waitOwnPage(9000);
      await check('reconnect: the tab closed, the FM-1 leaves sandbox mode', own);
      page = watch(await context.newPage());
      await load();
      const s0 = await T();
      await check('reconnect: the editor reopens on the sandbox patch', s0.patch === sandboxName && !s0.fits, s0.patch);
      const asked = await connect();
      await check('reconnect: connecting offers Sync', !!asked);
      const s = await until(async () => { const x = await T(); return x.sandbox ? x : null; });
      await check('reconnect: Sync starts sandbox mode', !!s?.sandbox, `chip ${(await T()).chip}`);
      await check('reconnect: the FM-1 shows the sandbox page', await emu.waitSandboxPage());
      await shot('reconnect');
    },
    async switchPlaying() {   // the owner's 1.3 session: Elvira 2 running, then Elvira 2 XL opened
      const n = (await T()).loads;
      await open('Elvira 2');
      await sentAfter(n);
      await emu.waitOwnPage(6000);
      await emu.tap(B.play);
      // its PATTERN is empty: a held key sounds while the transport runs (the first of these keys that does, and stays held)
      let held = -1, p = 0;
      for (const k of [C4, C4 + 1, C4 + 2, C4 + 3, C4 + 4, C4 + 5, C4 - 2, C4 - 4]) {
        await emu.key(k, true);
        await emu.elapse(300);
        const m = await emu.mark();
        await emu.elapse(700);
        p = await emu.peak(m);
        if (p > LOUD) { held = k; break; }
        await emu.key(k, false);
      }
      await emu.snap('switch-0');
      const s0 = await T();
      await loudCheck('switch: Elvira 2 runs and sounds on the FM-1', s0.deviceRunning ? p : LOUD, p > LOUD && s0.deviceRunning, `peak ${p}${held >= 0 ? ` (key ${held})` : ''}, running ${s0.deviceRunning}`);
      await page.evaluate(() => window.__sent.splice(0));
      const t0 = Date.now();
      await open('Elvira 2 XL');
      const s = await until(async () => { const x = await T(); return x.sandbox ? x : null; }, 2000);
      await check('switch: Elvira 2 XL mid-sequence is sandbox mode', !!s?.sandbox);
      const shown = await emu.waitSandboxPage(6000);
      const took = Date.now() - t0;
      const sent = await page.evaluate(() => window.__sent.splice(0));
      const cmds = [...new Set(sent.map((x) => x[1].toString(16)))].join(' ');
      let afterHome = '';
      if (!shown) {
        await emu.snap('switch-stuck');
        await emu.tap(B.home);
        afterHome = (await emu.waitSandboxPage(3000)) ? '; after HOME it shows' : '; not even after HOME';
      }
      await check('switch: the FM-1 shows the sandbox page without HOME', shown, `${shown ? `after ${took} ms` : 'not within 6 s'}; the editor sent commands ${cmds}${afterHome}`);
      await emu.snap('switch');
      const m2 = await emu.mark();
      await emu.elapse(800);
      const p2 = await emu.peak(m2);
      await check('switch: the FM-1 goes silent', p2 < QUIET, `peak ${p2}`);
      const s2 = await T();
      await check('switch: the browser\'s transport runs on', s2.playing, `playing ${s2.playing}`);
      await shot('switch');
      if (held >= 0) await emu.key(held, false);
      await emu.tap(B.play);   // stop
    },
    async tieLire() { await drumTie('tie lire', '8 Lire', 0, true, openDry); },
    async tieElvira() { await drumTie('tie elvira', 'Elvira 2', 0, true); },
    async tie808() {
      await drumTie('tie 808', '808 Kit', 0, false);
      if (DEVICE) {   // TEST_SCREEN also sees a live jack on the device page.
        const modern = (await T()).layout.fm1 === 'modern';
        await emu.key(B.lfo, true);
        await emu.elapse(200);
        const b = (await emu.screen()).buttons;
        await emu.key(B.lfo, false);
        await emu.elapse(200);
        await check('tie 808: device page LFO drives its jack only on LEGACY', b !== undefined && !!(b & LFO_BIT) === !modern, `buttons ${b}`);
        if (modern) {
          const glo = await seqWith(B.glo, async () => { await emu.elapse(550); return (await emu.screen()).buttons; });
          await check('tie 808: TEST_SCREEN sees the fixed GLO jack on the device page', !!(glo & (1 << 5)), `buttons ${glo}`);
        }
      }
    },
    /** With step 3 held, set ratchet x3 and micro +2/24, then no ratchet and micro -1/24.
     *  MODERN uses FX and OCT- with K1; LEGACY uses PRESET and OCT (#675, #677). */
    async seqTiming() {
      const tag = 'seq timing';
      await check(`${tag}: 808 Kit opens, synced`, await openSynced('808 Kit'));
      await check(`${tag}: the SEQ page, the track cleared`, await seqCleared(), fmt(await trackNotes()));
      await emu.tap(BLACK[0]);
      await emu.elapse(200);
      await emu.tap(WHITE[2]);
      let ns = await notesUntil((x) => x.length === 1);
      await check(`${tag}: a hit on step 3`, ns.length === 1 && ns[0].at === 2, fmt(ns));
      const modern = (await T()).layout.fm1 === 'modern';
      const held = async (presetClicks, octs) => {
        if (modern) {
          // FX only increments. Undo the grouped edit before setting the earlier timing.
          if (presetClicks < 0) await seqWith(B.edit, () => emu.tap(B.octDown));
          return seqWith(WHITE[2], async () => {
            for (let i = 0; i < presetClicks; i++) await emu.tap(B.fx);
            const target = presetClicks > 0 ? 2 : -1;
            return seqWith(B.octDown, async () => {
              await emu.turn(ENC.k1, target);
              return waitCap(0, 'MICRO', target > 0 ? '+2/24' : '-1/24');
            });
          });
        }
        await emu.key(WHITE[2], true);
        await emu.elapse(150);
        await emu.turn(ENC.preset, presetClicks);
        await emu.elapse(200);
        const said = presetClicks > 0 ? await emu.waitText('RATCHET X3', 2000) : await emu.waitText('RATCHET OFF', 2000);
        for (const o of octs) await emu.tap(o);
        await emu.elapse(200);
        const micro = await emu.waitText(octs[0] === B.octUp ? 'MICRO +2/24' : 'MICRO -1/24', 2000);
        await emu.key(WHITE[2], false);
        await emu.elapse(300);
        return said && micro;
      };
      const bar = await held(2, [B.octUp, B.octUp]);
      ns = await notesUntil((x) => x[0]?.ratchet === 3 && x[0]?.micro === 2);
      await check(`${tag}: step held: ratchet x3, micro +2/24, the bar says so, the release switches nothing`,
        bar && ns.length === 1 && ns[0].ratchet === 3 && ns[0].micro === 2, fmt(ns));
      const bar2 = await held(-2, [B.octDown, B.octDown, B.octDown]);
      ns = await notesUntil((x) => x[0]?.ratchet === undefined && x[0]?.micro === -1);
      await check(`${tag}: held again: micro -1/24, no ratchet`,
        bar2 && ns.length === 1 && ns[0].ratchet === undefined && ns[0].micro === -1, fmt(ns));
      await leaveSteps();
    },
    /** flams on the SEQ page (format 73, D-833): a hit on step 3, then with step 3 held PRESET five clicks right, past
     *  RATCHET X5: FLAM; the release switches nothing, the track has a flam (no ratchet); held again, PRESET one left:
     *  RATCHET X5, the flam gone */
    async seqFlam() {
      const tag = 'seq flam';
      await check(`${tag}: 808 Kit opens, synced`, await openSynced('808 Kit'));
      await check(`${tag}: the SEQ page, the track cleared`, await seqCleared(), fmt(await trackNotes()));
      await emu.tap(BLACK[0]);
      await emu.elapse(200);
      await emu.tap(WHITE[2]);
      let ns = await notesUntil((x) => x.length === 1);
      await check(`${tag}: a hit on step 3`, ns.length === 1 && ns[0].at === 2, fmt(ns));
      const modern = (await T()).layout.fm1 === 'modern';
      const held = async (clicks, text) => {
        if (modern) {
          // Leave the fifth FX tap in its own undo frame: undo takes the flam back to x5.
          if (clicks < 0) {
            // Releasing EDIT restores the pattern header and ends its message (D-2042).
            return seqWith(B.edit, async () => {
              await emu.tap(B.octDown);
              return emu.waitText('UNDONE', 2000);
            });
          }
          await seqWith(WHITE[2], async () => {
            for (let i = 0; i < 4; i++) await emu.tap(B.fx);
          });
          const five = await notesUntil((x) => x[0]?.ratchet === 5);
          await check(`${tag}: four FX taps reach x5 before the flam`, five.length === 1 && five[0].ratchet === 5 && !five[0].flam, fmt(five));
          await seqWith(WHITE[2], () => emu.tap(B.fx));
          return emu.waitText(stepsHeading(true), 2000);
        }
        await emu.key(WHITE[2], true);
        await emu.elapse(150);
        await emu.turn(ENC.preset, clicks);
        await emu.elapse(200);
        const said = await emu.waitText(text, 2000);
        await emu.key(WHITE[2], false);
        await emu.elapse(300);
        return said;
      };
      const bar = await held(5, 'FLAM');
      ns = await notesUntil((x) => x[0]?.flam === true);
      await check(`${tag}: step held: a flam, no ratchet, the release switches nothing`,
        bar && ns.length === 1 && ns[0].flam === true && ns[0].ratchet === undefined, fmt(ns));
      const bar2 = await held(-1, 'RATCHET X5');
      ns = await notesUntil((x) => x[0]?.ratchet === 5);
      await check(`${tag}: one edit back: ratchet x5, the flam gone`,
        bar2 && ns.length === 1 && ns[0].ratchet === 5 && !ns[0].flam, fmt(ns));
      await leaveSteps();
    },
    async drumHold() {   // #368 (the owner, 2026-10-28): a black key on a drum track's grid sounds while held; REC running records it
      await check('hold: 8 Lire opens (its delay dry), synced', await openSynced('8 Lire', openDry));
      await check('hold: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      // stopped: row 1's plate while black key 1 is held (about 600 ms), then let go
      await emu.windows(4, 25);                     // (quiet first)
      await emu.key(BLACK[0], true);
      const held = await emu.windows(24, 25);
      await emu.key(BLACK[0], false);
      const gone = await emu.windows(20, 25);
      const top = Math.max(held[0][1], held[1][1]), heldLow = Math.min(...held.slice(2).map((x) => x[1]));
      const heldMax = Math.max(...held.map((x) => x[1])), late = gone[gone.length - 1][1];
      console.log(`  hold peaks per 25 ms, held: ${prof(held)}; let go: ${prof(gone)}`);
      const d = `held: peak ${top}, lowest after it ${heldLow} (kept ${top ? (heldLow / top).toFixed(2) : 0}), loudest ${heldMax}; 500 ms after letting go: ${late}`;
      await loudCheck('hold: stopped, a held black key sounds its row as long as it is held (keeps 90 %)', top, top > LOUD && heldLow >= 0.9 * top, d);
      await loudCheck('hold: let go, it decays (500 ms on: under half the held level)', top, late < heldMax / 2, d);
      let ns = await trackNotes();
      await check('hold: stopped, nothing recorded', ns.length === 0, fmt(ns));
      // REC then PLAY (the SEQ page armed this drum track; stopped, REC is step record there, and PLAY makes it a live take,
      // D-548, D-804): black key 2 held about four steps
      const modern = (await T()).layout.fm1 === 'modern';
      await emu.tap(B.rec);
      await check('hold: REC, stopped, on the grid: step record (STEP 1), nothing recorded', (await emu.waitText(cursorAt(modern, 1), 3000))
        && (await trackNotes()).length === 0, fmt(await trackNotes()));
      await emu.tap(B.play);
      await emu.elapse(300);
      await check('hold: PLAY in step record: step record ends (a live take: the note below records)', !(await emu.text(cursorAt(modern, 1))));
      // (#779: with GLO > TIME > TEMPO > COUNT-IN on, the take records from a bar later and the held key below records nothing)
      const cin = await emu.text('COUNT-IN');
      await check('hold: the live take records at once (no COUNT-IN on the bar)', !cin,
        cin ? 'the bar shows COUNT-IN: GLO > TIME > TEMPO > COUNT-IN is not OFF, so the take records from a bar later (a run before left it set?)' : '');
      await emu.elapse(400);
      // #557: the FM-1 records the time it saw the key held, in whole steps from the step the note landed on (engine.c
      // steps_thru / steps_thru_off: round((held + o) / step), o the snap to the nearest step, under half a step either
      // way), so a hold of H ms records floor(H / step) .. ceil(H / step) steps. The emulator's hold is 450 ms on its own
      // clock (#487). The rig's is timed on the Mac: each TEST_KEY crosses USB MIDI and its ACK returns once the FM-1 took
      // it, so the FM-1 took the press between its send and its ACK, the release likewise, and the hold it saw lies between
      // (release sent - press ACKed) and (release ACKed - press sent); once that came to at least 625 ms and recorded 6
      // steps. Plus the release's longer debounce (the HAL's scan, fm1_input.h: about 9 ms against 2) and a block (2.7 ms)
      // either way: 5 ms under, 15 ms over
      const t0 = Date.now();
      await emu.key(BLACK[1], true);
      const t1 = Date.now();
      await emu.elapse(450);                        // (450 ms on the FM-1's clock, however far the emulator lags, #487)
      const t2 = Date.now();
      await emu.key(BLACK[1], false);
      const t3 = Date.now();
      const stepMs = 60000 / ((await tempo()) ?? 120) / 4;
      const [hMin, hMax] = REAL ? [t2 - t1 - 5, t3 - t0 + 15] : [450, 450];
      const [lo, hi] = REAL ? [Math.max(1, Math.floor(hMin / stepMs)), Math.ceil(hMax / stepMs)] : [3, 5];
      ns = await notesUntil((x) => x.length >= 1);
      const rec = ns.find((x) => x.note === 55);
      await check('hold: REC on, running: a black key held about 450 ms records one note on its row, as many steps as the FM-1 saw it held',
        ns.length === 1 && !!rec && rec.len >= lo && rec.len <= hi,
        `${fmt(ns)}; want ${lo} to ${hi} steps (${stepMs.toFixed(1)} ms a step, held ${hMin}..${hMax} ms as the FM-1 saw it)`);
      // step write while REC plays: a white key on the selected row, the one black key 2 picked (#395)
      await emu.tap(WHITE[12]);
      ns = await notesUntil((x) => noteAt(x, 12, 55) !== undefined);
      await check('hold: step write while REC plays: a white key places a step on the row the black key picked', noteAt(ns, 12, 55)?.len === 1 && ns.length === 2, fmt(ns));
      await emu.tap(B.play);                        // PLAY stops the transport and the recording
      if (modern) await emu.tap(B.rec);
      await emu.elapse(300);
      await leaveSteps();
    },
    async quantizeOff() {   // D-843 (Dilla mode): GLO > TIME > RECORD > QUANTIZE OFF; a live take's hits keep how early or late they came
      await check('quant: 8 Lire opens (its delay dry), synced', await openSynced('8 Lire', openDry));
      const shown = await menuTo('QUANTIZE');
      await check('quant: GLO, ALGO to TIME > RECORD: the QUANTIZE row', shown);
      if (!shown) return;
      const QUANT = ['100%', '50%', 'OFF'];           // (menu.c MR_QUANT: K1 right steps toward OFF and stops there)
      /** QUANTIZE to `want`: K1 right twice reaches OFF from any value, then left to `want` (a setting steps once a turn:
       *  menu.c setting_step) */
      const set = async (want) => {
        for (let i = 0; i < 4 - QUANT.indexOf(want); i++) {
          await emu.turn(ENC.k1, i < 2 ? 1 : -1);
          await emu.elapse(250);
        }
        const v = await rowValue('QUANTIZE');
        return v === undefined || v === want;          // (undefined: the emulator's screen has no text boxes to read)
      };
      const read = await rowValue('QUANTIZE');
      const was = QUANT.includes(read) ? read : '100%';   // (put back at the end, whatever failed; the emulator's pixels: as made)
      try {
        await check('quant: K1 right twice: QUANTIZE OFF', await set('OFF'), `QUANTIZE reads ${await rowValue('QUANTIZE')}`);
        await check('quant: GLO again: the device page', await menuClose());
        await check('quant: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
        await emu.tap(B.rec);                           // (stopped: step record; PLAY makes it a live take, D-548, D-804)
        await emu.waitText(cursorAt((await T()).layout.fm1 === 'modern', 1), 3000);
        await emu.tap(B.play);
        // four hits a little off the grid, each more than a step after the one before, timed in steps of the tempo the FM-1
        // plays (the editor follows its TEMPO): at fixed gaps of about 300 ms the rig, its global tempo at 20 BPM (750 ms a
        // step), put two hits on one step twice and recorded 2 of 4, where the emulator's 120 BPM recorded all 4
        const step = 60000 / ((await tempo()) ?? 120) / 4;
        await emu.elapse(Math.round(2.4 * step));       // (at 120 BPM: 300 ms, then hits held 60 ms, 233, 311, 157, 389 ms apart)
        for (const gap of [1.864, 2.488, 1.256, 3.112]) {
          await emu.key(BLACK[1], true);
          await emu.elapse(Math.round(0.48 * step));
          await emu.key(BLACK[1], false);
          await emu.elapse(Math.round(gap * step));
        }
        const ns = await notesUntil((x) => x.length >= 4);
        const timed = ns.filter((n) => n.micro);
        const desc = `${ns.map((n) => `${n.note}@${n.at}${n.micro ? `${n.micro > 0 ? '+' : ''}${n.micro}/24` : ''}`).join(' ') || 'none'} (${step.toFixed(1)} ms a step)`;
        await check('quant: QUANTIZE OFF: each of the four hits records on its row, on a step of its own, at least one with micro timing, none past 23/24',
          ns.length === 4 && new Set(ns.map((n) => n.at)).size === 4 && ns.every((n) => n.note === 55 && Math.abs(n.micro ?? 0) <= 23) && timed.length >= 1, desc);
        await emu.tap(B.play);                          // PLAY stops the transport and the recording: back to step record (D-801)
        await emu.elapse(300);
        await emu.tap(B.rec);                           // (REC ends that step record, D-808; then SEQ closes the page)
        await emu.elapse(300);
        await leaveSteps();
      } finally {
        const back = (await menuTo('QUANTIZE')) && (await set(was));
        await check(`quant: QUANTIZE back to ${was}, as it was (later scenarios count on it, #779)`, back && (await menuClose()));
      }
    },
    // D-844 (Dilla mode): a drum row's black key held + OCT+ moves that row's feel offset (the Drum map's off1..off8), the
    // editor follows, and the row plays that much later. On 8 Lire's grid a hit on row 1 at step 5 and one on row 2 at step
    // 13; row 2's offset +23/24 stretches the gap between their onsets by 23/24 of a step (an eighth of the gap, less 1/24).
    // The onsets are read from the pass's recorded audio, in 5 ms windows on its own samples. emu.windows was not exact
    // enough: the emulator runs on while each window's commands come and go (serve.rs, a few ms a window), and in 25 ms
    // windows an onset counted in the window it starts in or the next, by whether that window's part of the attack passed
    // LOUD (1.38.0's full run: the offset hit's first window at 1037, read a window early, 50 of 96 ms; every run before
    // had it under LOUD)
    async rowOffset() {
      await check('row offset: 8 Lire opens (its delay dry), synced', await openSynced('8 Lire', openDry));
      await check('row offset: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      await emu.tap(BLACK[0]);
      await emu.tap(WHITE[4]);
      await emu.tap(BLACK[1]);
      await emu.tap(WHITE[12]);
      const ns = await notesUntil((x) => x.length === 2);
      await check('row offset: a hit on row 1 at step 5 and on row 2 at step 13', ns.length === 2 && !!noteAt(ns, 4) && !!noteAt(ns, 12), fmt(ns));
      /** a pass and a bit with the transport running, recorded: the peak in 5 ms windows of the audio, [ms at the window's
       *  end, peak] */
      const passAudio = async (name) => {
        await emu.tap(B.play);
        await emu.elapse(300);                      // (on the FM-1's clock, #487)
        const rec = await emu.record(name);
        await emu.elapse(2500);
        const { rate, l, r } = await rec.stop();
        await emu.tap(B.play);
        await emu.elapse(600);
        const n = Math.round(rate / 200), w = [];
        for (let i = 0; i + n <= l.length; i += n) {
          let p = 0;
          for (let k = i; k < i + n; k++) p = Math.max(p, Math.abs(l[k]), Math.abs(r[k]));
          w.push([Math.round(((i + n) * 1000) / rate), Math.round(p * 32768)]);
        }
        return w;
      };
      /** the time from the first onset (a window above LOUD, at least twice the one 25 ms before) to the next one 300 ms on */
      const gap = (w) => {
        const on = w.filter((x, k) => k >= 5 && x[1] > LOUD && x[1] >= 2 * w[k - 5][1]).map((x) => x[0]);
        const next = on.find((t) => t >= on[0] + 300);
        return on.length && next !== undefined ? next - on[0] : 0;
      };
      const w0 = await passAudio('row-offset-on-time'), g0 = gap(w0);
      console.log(`  row offset: peaks per 5 ms, row 2 on time: ${prof(w0)}`);
      await emu.key(BLACK[1], true);
      await emu.elapse(150);
      for (let i = 0; i < 23; i++) {
        await emu.tap(B.octUp);
        await emu.elapse(60);
      }
      const said = await emu.waitText('OFFSET +23/24', 1500);
      await emu.key(BLACK[1], false);
      await emu.elapse(300);
      const synced = await until(async () => JSON.parse(await patchJson()).modules.some((m) => m.type === 'drummap' && m.params.off2 === 23), 3000);
      await check('row offset: row 2\'s key held + OCT+ 23 times: OFFSET +23/24, and the editor\'s Drum map has off2 23', said && !!synced);
      const w1 = await passAudio('row-offset-23'), g1 = gap(w1), want = (g0 * 23) / 192;
      console.log(`  row offset: peaks per 5 ms, row 2 at +23/24: ${prof(w1)}`);
      await loudCheck('row offset: row 2 plays 23/24 of a step later: the gap between the onsets grows by that, within 40 ms', Math.max(...w1.map((x) => x[1])),
        g0 > 0 && g1 > 0 && Math.abs(g1 - g0 - want) <= 40, `gap ${g0} ms on time, ${g1} ms at +23/24 (${Math.round(want)} ms more wanted)`);
      await leaveSteps();
    },
    async drumBanks() {   // D-520 (banks, the owner 2026-11-19; 11 keys 2026-11-27): the 909 Kit's 17 rows from the black keys
      await check('banks: the 909 Kit opens, synced', await openSynced('909 Kit'));
      await check('banks: the device page (its footer\'s help hint, D-1494)', await emu.waitText(FOOT_HELP, 3000));
      await emu.tap(B.octUp);
      // MODERN wraps the nudge at the colon (pages_ui.c msg_split).
      await check('banks: OCT+ shows ROWS 9-17, the nudge names its first rows',
        await emu.waitText('ROWS 9-17:', 3000) && await emu.text('MID TOM CRASH'));
      const before = await emu.windows(8, 25);      // (quiet first)
      await emu.key(BLACK[1], true);                // black key 2 in bank 2: CRASH
      const held = await emu.windows(16, 25);
      await emu.key(BLACK[1], false);
      await emu.windows(20, 25);
      const top = Math.max(...held.map((x) => x[1])), floor = Math.max(...before.map((x) => x[1]));
      // (a cymbal: its peak sits under LOUD, which the plates reach; heard is well over the quiet before it)
      await loudCheck('banks: black key 2 plays CRASH from the FM-1\'s own keys, heard', top, top > 4 * QUIET && top > 4 * floor,
        `peak ${top}, quiet before ${floor}; ${prof(held)}`);
      // the SEQ page shows the same bank by name; SEL held + OCT- / OCT+ picks the bank there
      const modern = (await T()).layout.fm1 === 'modern';
      await emu.tap(B.seq, 120);
      if (modern) await emu.turn(ENC.select, 1);
      await check('banks: SEQ opens the drum grid on ROWS 9-16 (CRASH on screen)', (await emu.waitText(stepsHeading(modern), 3000)) && (await emu.waitText('CRASH', 2000)));
      if (modern) {
        await emu.turn(ENC.select, -8);
        await check('banks: SELECT eight rows back: SNARE, STEPS stays open', await emu.waitText('SNARE', 2000) && await emu.text(stepsHeading(true)));
      } else {
        await emu.key(B.scl, true);
        await emu.elapse(100);
        await emu.tap(B.octDown);
        await emu.key(B.scl, false);
        await emu.elapse(200);
        await check('banks: SEL + OCT- on the grid: ROWS 1-8 (SNARE), the SEQ page stays', (await emu.waitText('SNARE', 2000)) && (await emu.waitText('ROWS 1-8', 2000))
          && (await emu.text('ALGO track')));
      }
      await leaveSteps();
    },
    async drumKeys() {   // D-520 (the owner, 2026-11-27): Verona Drum 1's 10 rows on black keys 1..10 with no paging; the SEQ
      // grid moves to the 8 rows that hold the row a black key picks (D-521); a palette switch sets the octave back (D-1456)
      const BLACK9_11 = [14 + 20, 14 + 22, 14 + 25];   // (black keys 9, 10, 11: C#5 D#5 F#5, the keybed's F3 + 20, 22, 25)
      const hit = async (id) => {
        const before = await emu.windows(6, 25);
        await emu.key(id, true);
        const held = await emu.windows(10, 25);
        await emu.key(id, false);
        await emu.windows(16, 25);
        return { top: Math.max(...held.map((x) => x[1])), floor: Math.max(...before.map((x) => x[1])), held };
      };
      await check('drum keys: Verona Drum 1 opens, synced', await openSynced('Verona Drum 1'));
      await check('drum keys: its 10 rows need no bank: the device page, no ROWS nudge', (await emu.waitText(FOOT_HELP, 3000)) && !(await emu.text('ROWS ')));
      for (const [i, name] of [[0, 'HH 1 CL'], [1, 'HH 2 CL']]) {
        const h = await hit(BLACK9_11[i]);
        await loudCheck(`drum keys: black key ${9 + i} plays row ${9 + i} (${name}) from the device page, heard`, h.top, h.top > 4 * QUIET && h.top > 4 * h.floor,
          `peak ${h.top}, quiet before ${h.floor}; ${prof(h.held)}`);
      }
      const modern = (await T()).layout.fm1 === 'modern';
      await emu.tap(B.seq, 120);
      await check('drum keys: SEQ opens the drum grid', await emu.waitText(stepsHeading(modern), 3000));
      await emu.snap('drum-keys-seq');                // (rows 1-8: KICK .. CLAP)
      const g = await hit(BLACK9_11[1]);             // (the grid's names are not screen text: the snapshot shows HH 1 CL, HH 2 CL)
      await emu.snap('drum-keys-row10');
      await loudCheck('drum keys: black key 10 on the grid sounds row 10 (the grid moves to rows 9-10, drum-keys-row10)', g.top,
        g.top > 4 * QUIET && g.top > 4 * g.floor, `peak ${g.top}, quiet before ${g.floor}; ${prof(g.held)}`);
      await leaveSteps();
      // palette 1 holds Verona Drum 1 (HOME + black key 1 held 1 s); another patch, OCT+ twice, then the palette switch
      await paletteKey(BLACK[0], 1300);
      await check('drum keys: palette + black key 1 held 1 s saves Verona Drum 1 to palette 1', await emu.waitText('PALETTE 1', 2000));
      await emu.elapse(1600);
      await check('drum keys: Meridian 8 opens, synced', await openSynced('Meridian 8'));
      await emu.tap(B.octUp);
      await emu.tap(B.octUp);
      await check('drum keys: OCT+ twice: octave +2', await emu.waitText(modern ? '+2' : 'OCTAVE +2', 2000));
      await paletteKey(BLACK[0], 150);
      await emu.elapse(400);
      const oct = async () => (await page.evaluate(() => window.__m1test.panel())).fm1?.octave;   // (GUIDE_NOW's: the footer has none, D-1494)
      await check('drum keys: palette + black key 1 tapped: palette 1 plays (VERONA), at octave 0', (await emu.waitText('VERONA', 2000))
        && !!(await until(async () => ((await oct()) === 0 ? true : null), 2000)), `octave ${await oct()}`);
    },
    async scroungeArmed() {   // #1517 (D-1056 amended): the SEQ page arms Scrounge's VOICE 1; every row still plays from the
      // MIDI keys and the black keys, near its level with nothing armed (before #1517 only the kick did). The seven rows sit
      // on the white keys 53..64 and black keys 1..7; MIDI 54, 56, 58, 61, 63 and black keys 8, 10, 11 play nothing in either
      // state, and black key 9 reaches a row's own track only (nothing armed), as on 1.32
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      const KEYS = BLACK.slice(0, 7);                       // black keys 1..7
      const NOTES = [53, 55, 57, 59, 60, 62, 64];
      const hit = async (on, off) => {
        const m = await emu.mark();
        await on();
        await emu.elapse(300);
        const p = await emu.peak(m);
        await off();
        await emu.elapse(700);
        return p;
      };
      const levels = async () => {
        const out = [];
        for (const n of NOTES) out.push([`MIDI key ${n}`, await hit(() => midi([[0x90, n, 100]]), () => midi([[0x80, n, 0]]))]);
        for (const [i, k] of KEYS.entries()) out.push([`black key ${i + 1}`, await hit(() => emu.key(k, true), () => emu.key(k, false))]);
        return out;
      };
      // armed first, on a fresh load: a row its own track played keeps its height, which hid the bug when the keys came first
      await check('scrounge armed: Scrounge opens, synced', await openSynced('Scrounge'));
      await emu.elapse(300);
      await emu.tap(B.seq, 120);
      await check('scrounge armed: the SEQ page arms VOICE 1', await emu.waitText('VOICE 1', 3000));
      await emu.elapse(1500);
      const armed = await levels();
      await leaveSteps();
      await check('scrounge armed: Scrounge opens again, nothing armed', (await openSynced('Scrounge')) && await noneArmed());
      await emu.elapse(300);
      const free = await levels();
      await check('scrounge armed: nothing armed, the seven rows sound from MIDI and from the black keys', free.every(([, p]) => p > LOUD),
        free.map(([n, p]) => `${n} ${p}`).join(', '));
      for (const [i, [name, p]] of armed.entries()) {
        const was = free[i][1];
        await loudCheck(`scrounge armed: ${name} plays its row with VOICE 1 armed, near its unarmed level`, p, p > LOUD && p >= 0.5 * was,
          `armed ${p}, unarmed ${was}`);
      }
    },
    async playOnce() {   // #632 (D-820): count in a bar with a click, play the pattern once, stop automatically
      await check('play once: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const modern = (await T()).layout.fm1 === 'modern';
      const once = async () => {
        await emu.key(modern ? B.glo : B.seq, true);
        await emu.elapse(100);
        if (modern) {
          await emu.turn(ENC.algo, 1);
          await emu.elapse(100);
        }
        const t = await emu.now();
        if (modern) await emu.turn(ENC.k4, 1);
        else await emu.key(B.play, true);
        return t;
      };
      const release = async () => {
        if (!modern) await emu.key(B.play, false);
        await emu.key(modern ? B.glo : B.seq, false);
      };
      const t0 = await once();
      const win = await emu.windows(48, 25);       // (the count-in's first 1.2 s: the 808 Kit is silent, so only the click)
      await release();
      // Read the beat, not the COUNT-IN setting on GLO's second page.
      const counting = modern
        ? await emu.waitFor(async () => !(await emu.text('QUANTIZE')) && await emu.text('COUNT-IN'), 500)
        : await emu.text('COUNT-IN');
      const st = await T();
      const onsets = win.filter((w, i) => w[1] > LOUD && (i === 0 || win[i - 1][1] <= LOUD)).map((w) => w[0]);
      // (a beat from the onsets after the first: the first click falls inside the first window, so it reads up to 25 ms late)
      // (the device path hears no click: there a beat is the tempo's)
      const heard = onsets.length >= 3 ? (onsets[onsets.length - 1] - onsets[1]) / (onsets.length - 2) : onsets.length === 2 ? onsets[1] - onsets[0] : 0;
      const beat = CLICK_UNHEARD ? 60000 / ((await tempo()) ?? 120) : heard, bar = 4 * beat;
      console.log(`  play once: the count-in's peaks per 25 ms: ${prof(win)}`);
      await check('play once: from stopped: the bar counts in (COUNT-IN n)', counting);
      if (bar > 1300)
        await check('play once: the transport stays stopped during the count-in (no Start reached the editor)', !st.deviceRunning && !st.playing,
          `FM-1 ${st.deviceRunning ? 'running' : 'stopped'}, editor ${st.playing ? 'playing' : 'stopped'}`);
      if (CLICK_UNHEARD) await skip('play once: a click on each beat of the count-in, a beat apart', CLICK_UNHEARD);
      else await loudCheck('play once: a click on each beat of the count-in, a beat apart', Math.max(...win.map((w) => w[1])),
        // (all four in the 1.2 s, or three when the fourth falls past it: the windows round the onsets by up to 25 ms, so a
        // fourth click near 1200 ms reads either way; a beat of 400 ms put it at 1200 in one run and 1225 in the next)
        beat >= 200 && (onsets.length === 4 || (onsets.length === 3 && onsets[0] + 3 * beat > 1150)) && onsets.slice(1).every((t, i) => Math.abs(t - onsets[i] - beat) <= 40),
        `click onsets at ${onsets.join(' ')} ms (a beat ${beat} ms)`);
      const seen = await emu.waitText('PLAY ONCE', 5000);
      const t1 = await emu.now();
      await check('play once: then it plays (PLAY ONCE), not before a bar from the press', seen && t1 - t0 >= bar - 100,
        `PLAY ONCE seen ${t1 - t0} ms after the press, a bar is ${bar} ms`);
      const ran = await until(async () => (await T()).deviceRunning, 3000);
      await check('play once: the FM-1\'s Start reaches the editor after the count-in', !!ran);
      await emu.elapse(bar * 0.5);
      await check('play once: still playing half a pass in', (await T()).deviceRunning);
      await emu.elapse(bar * 0.8);
      const stopped = await until(async () => !(await T()).deviceRunning && !(await T()).playing, 3000);
      await check('play once: after the pass the FM-1 stops by itself (its Stop reaches the editor)', !!stopped,
        `FM-1 ${(await T()).deviceRunning ? 'running' : 'stopped'}`);
      // PLAY in the count-in: it ends there, nothing starts
      await once();
      await emu.elapse(100);
      await release();
      await emu.elapse(Math.max(beat, 200));
      await check('play once: the second count-in is underway before PLAY', await emu.text('COUNT-IN') && !(await emu.text('QUANTIZE')));
      await emu.tap(B.play);
      await emu.elapse(Math.max(bar, 1000) * 1.5);
      const after = await T();
      await check('play once: PLAY in the count-in ends it, nothing starts', !after.deviceRunning && !after.playing && !(await emu.text('PLAY ONCE')));
      await emu.snap('play-once');
    },
    async recCountIn() {   // #1893 (D-803): REC from a stop with COUNT-IN counts in with the transport held, then starts it
      await check('rec count-in: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const modern = (await T()).layout.fm1 === 'modern';
      if (modern) {
        await check('rec count-in: the uploaded kit has focus', await focusKit());
        await armFirstTrack();
        await check('rec count-in: kit armed', !!(await until(async () => (await T()).armed.length, 2000)) && await emu.waitText('DRUMS', 1500));
      }
      try {
        const set = await setCountIn(1);
        await check(`rec count-in: GLO > TIME > ${modern ? 'RECORD' : 'TEMPO'} > COUNT-IN at 1 BAR`, set === '1 BAR', `read ${set}`);
        await check('rec count-in: back on the device page, stopped', await emu.waitOwnPage(3000) && !(await T()).deviceRunning);
        // REC from a device page starts the count-in in either layout. PLAY would cancel it.
        const bar = 4 * 60000 / ((await tempo()) ?? 120);
        const t0 = await emu.now();
        await emu.tap(B.rec);
        await check('rec count-in: REC, stopped: the bar counts in (COUNT-IN 2)', await emu.waitText('COUNT-IN 2', bar / 2));
        const st = await T();
        await check('rec count-in: the transport stays stopped during the count-in (no Start reached the editor)',
          !st.deviceRunning && !st.playing, `FM-1 ${st.deviceRunning ? 'running' : 'stopped'}, editor ${st.playing ? 'playing' : 'stopped'}`);
        // The count-in advances on the FM-1's clock. On a busy host a wall-clock wait can expire mid-bar.
        const ran = await emu.waitFor(async () => (await T()).deviceRunning, bar + 3000);
        const t1 = await emu.now();
        await check('rec count-in: the FM-1 starts after the bar, its Start reaching the editor', ran && t1 - t0 >= bar - 100,
          `${ran ? 'running' : 'still stopped'} ${t1 - t0} ms after REC, a bar is ${bar} ms`);
        await emu.elapse(bar);
        await check('rec count-in: then it runs on', (await T()).deviceRunning && !(await emu.text('COUNT-IN')));
        await emu.tap(B.rec);                          // (REC off)
        await emu.tap(B.play);                         // (stopped)
        await emu.elapse(300);
        await emu.tap(B.rec);
        await check('rec count-in: REC counts in again', await emu.waitText('COUNT-IN 2', bar / 2) && !(await T()).deviceRunning);
        await emu.tap(B.rec);
        await emu.elapse(bar + 1000);
        const end = await T();
        await check('rec count-in: REC again in the count-in ends it, nothing starts', !end.deviceRunning && !end.playing);
        await emu.snap('rec-count-in');
      } finally {
        await check('rec count-in: COUNT-IN back to OFF', await setCountIn(0) === 'OFF');
      }
    },
    async clickAlways() {   // D-1478: GLO > TIME > TEMPO > CLICK ALWAYS clicks each beat while the transport runs (the analog output only)
      await check('click always: Init opens, synced (no pattern: only the click sounds)', await openSynced('Init'));
      const onsetsOf = (win) => win.filter((w, i) => w[1] > LOUD && (i === 0 || win[i - 1][1] <= LOUD)).map((w) => w[0]);
      const modern = (await T()).layout.fm1 === 'modern';
      const tab = await menuTo('CLICK');
      await check('click always: GLO > TIME > TEMPO shows CLICK at COUNT-IN as made (D-1479)', tab && (await emu.text('COUNT-IN')));
      if (!tab) return;
      const click = modern ? ENC.k3 : ENC.k4;
      await emu.turn(click, 1);
      await check('click always: CLICK right: ALWAYS', await emu.waitText('ALWAYS', 2000));
      await menuClose();
      await emu.tap(B.play);
      const win = await emu.windows(60, 25);       // (1.5 s: three beats at 120 bpm)
      await emu.tap(B.play);
      const on = onsetsOf(win), beat = on.length >= 2 ? (on[on.length - 1] - on[0]) / (on.length - 1) : 0;   // (as play once: the beat heard)
      console.log(`  click always: peaks per 25 ms: ${prof(win)}`);
      if (CLICK_UNHEARD) await skip('click always: a click on each beat while the transport runs', CLICK_UNHEARD);
      else await loudCheck('click always: a click on each beat while the transport runs', Math.max(...win.map((w) => w[1])),
        on.length >= 3 && beat >= 200 && on.slice(1).every((t, i) => Math.abs(t - on[i] - beat) <= 40), `click onsets at ${on.join(' ')} ms (a beat ${beat} ms)`);
      await emu.elapse(500);
      if (await menuTo('CLICK')) {
        await emu.turn(click, -1);
        await check('click always: CLICK left: COUNT-IN again', await emu.waitText('COUNT-IN', 2000));
        await menuClose();
      }
      await emu.tap(B.play);
      const quiet = await emu.windows(40, 25);
      await emu.tap(B.play);
      if (!CLICK_UNHEARD) await check('click always: at COUNT-IN the running transport makes no click', !onsetsOf(quiet).length, `peaks ${prof(quiet)}`);
      await emu.snap('click-always');
    },
    async tieRoll() {   // piano-roll ties are entered through step record
      await check('tie roll: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('tie roll: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      await emu.tap(B.rec);
      await check('tie roll: step record starts', await emu.waitText(cursorAt((await T()).layout.fm1 === 'modern', 1), 2000));
      await seqWith(WHITE[0], async () => {
        for (let i = 0; i < 3; i++) await emu.tap(B.lfo);
      });
      let ns = await notesUntil((x) => x.length === 1 && x[0].len === 4);
      await check('tie roll: held note tied for four steps', ns.length === 1 && ns[0].at === 0 && ns[0].len === 4, fmt(ns));
      await emu.tap(B.rec);
      await lfoKeys([3]);
      await emu.tap(WHITE[2]);
      await emu.elapse(400);
      ns = await trackNotes();
      await check('tie roll: outside step record keys do not cut or toggle the tie', ns.length === 1 && ns[0].at === 0 && ns[0].len === 4, fmt(ns));
      await leaveSteps();
    },
    // #384, the owner's ruling of 2026-11-04: LFO + FX with no step held makes the selected row one drone: its first note
    // held for as long as the pattern plays, the row's other notes gone; again an ordinary one-step note. On 8 Lire's grid,
    // three hits on row 1 (steps 2, 5, 9); heard holding over a pass and its loop point
    async rowDrone() {
      await check('row drone: 8 Lire opens (its delay dry), synced', await openSynced('8 Lire', openDry));
      await check('row drone: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      await emu.tap(BLACK[0]);
      for (const k of [1, 4, 8]) await emu.tap(WHITE[k]);
      let ns = await notesUntil((x) => x.length === 3);
      const note = ns[0]?.note;
      await check('row drone: three hits on row 1', ns.length === 3, fmt(ns));
      const modern = (await T()).layout.fm1 === 'modern';
      const said = modern ? await drumDrone(1, 0) : await seqWith(B.lfo, async () => {
        await emu.tap(B.fx);
        return emu.waitText('DRONE', 1500);
      });
      ns = await notesUntil((x) => x.length === 1 && x[0].wrap === true);
      await check('row drone: the row one drone on its first hit (step 2), the other hits gone (DRONE)',
        said && ns.length === 1 && noteAt(ns, 1, note)?.wrap === true && noteAt(ns, 1, note)?.len === 64, fmt(ns));
      const w = await passProfile(), all = w.filter((x) => !x[2]).map((x) => x[1]);
      const top = all.length ? Math.max(...all) : 0, v = all.slice(Math.max(0, all.findIndex((x) => x >= 0.8 * top)));
      const low = v.length ? Math.min(...v) : 0;
      console.log(`  row drone peaks per 25 ms: ${prof(w)}`);
      await loudCheck(`row drone: it holds through the loop point (every window after its attack keeps 80 % and more, above ${QUIET})`, top,
        top > LOUD && low >= 0.8 * top && low > QUIET, `peak ${top}, lowest ${low}`);
      const off = modern ? await drumLength(1, -63, 1) : await seqWith(B.fx, async () => {
        await emu.tap(B.lfo);
        return emu.waitText('DRONE OFF', 1500);
      });
      ns = await notesUntil((x) => x.length === 1 && !x[0].wrap && x[0].len === 1);
      await check('row drone: an ordinary one-step hit on step 2 (DRONE OFF)', off && ns.length === 1 && noteAt(ns, 1, note)?.len === 1, fmt(ns));
      await leaveSteps();
    },
    // the owner, 2026-12-01 ("all synths should be able to drone in the seq"; D-807, D-819 amended): on the piano roll a step
    // record tie goes on across the loop point, and a chord tied round onto its own step is a drone. Hera 6's PATTERN (a
    // roll, 16 steps): REC held + step 5's white key, a chord held, LFO eleven times to step 16, once more across the loop
    // point to step 1 (no NO TIE PAST THE END), four more round onto step 5: three drones (DRONE), the keys' releases then
    // nothing; heard holding through a pass and its loop point. Relative to the chord's root, so the octave does not matter
    async rollDrone() {
      await check('roll drone: Hera 6 opens, synced', await openSynced('Hera 6'));
      await check('roll drone: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      const modern = (await T()).layout.fm1 === 'modern';
      const chord = [7, 11, 14].map((n) => 14 + n);   // (C E G)
      await emu.key(B.rec, true);
      await emu.elapse(150);
      await emu.tap(WHITE[4]);
      await emu.key(B.rec, false);
      await emu.elapse(200);
      await check('roll drone: REC held + step 5\'s white key: step record on step 5', await emu.waitText(cursorAt(modern, 5) + '16', 4000));
      for (const k of chord) { await emu.key(k, true); await emu.elapse(80); }
      await emu.elapse(200);
      for (let i = 0; i < 11; i++) await emu.tap(B.lfo);
      let ns = await notesUntil((x) => x.length === 3 && x.every((n) => n.len === 12));
      const root = Math.min(...ns.map((n) => n.note));
      await check('roll drone: the chord held, LFO eleven times: tied through step 16 (12 steps), the cursor on step 16',
        ns.length === 3 && ns.every((n) => n.at === 4 && n.len === 12 && !n.wrap) && [0, 4, 7].every((d) => noteAt(ns, 4, root + d))
        && (await emu.waitText('STEP 16/16', 2000)), fmt(ns));
      await emu.tap(B.lfo);
      ns = await notesUntil((x) => x.length === 3 && x.every((n) => n.wrap && n.len === 13));
      await check('roll drone: LFO on the last step: the tie goes on across the loop point to step 1 (13 steps), the cursor on step 1, no refusal',
        ns.length === 3 && ns.every((n) => n.at === 4 && n.len === 13 && n.wrap) && (await emu.waitText(cursorAt(modern, 1) + '16', 2000))
        && !(await emu.text('PAST THE END')), fmt(ns));
      for (let i = 0; i < 4; i++) await emu.tap(B.lfo);
      const said = await emu.waitText(modern ? 'ALL NOTES' : 'DRONE', 1500);
      ns = await notesUntil((x) => x.length === 3 && x.every((n) => n.wrap && n.len === 64));
      await check('roll drone: four more, round onto the chord\'s own step 5: three drones (DRONE), the cursor on step 5',
        said && ns.length === 3 && ns.every((n) => n.at === 4 && n.len === 64 && n.wrap) && (await emu.waitText(cursorAt(modern, 5) + '16', 2000)), fmt(ns));
      for (const k of chord) await emu.key(k, false);
      await emu.elapse(400);
      ns = await trackNotes();
      await check('roll drone: the keys let go then: nothing more (the drones stay, the cursor on step 5)',
        ns.length === 3 && ns.every((n) => n.at === 4 && n.len === 64 && n.wrap) && (await emu.text(cursorAt(modern, 5) + '16')), fmt(ns));
      await emu.tap(B.rec);
      await check('roll drone: REC ends step record', (await emu.waitText(stepsHeading(modern), 2000)) && !(await emu.text(cursorAt(modern, 5) + '16')));
      // (the drones start on step 5, half a second into the pass, and hold through its loop point at 2 s. Hera 6's amp and
      // filter envelopes take the chord from its attack down to its sustain within half a second; from there on, a second
      // and more across the loop point, every window keeps half the median level: notes ended at the loop point would leave
      // steps 1-4 silent)
      const w = await passProfile(), all = w.filter((x) => !x[2]).map((x) => x[1]);
      const top = all.length ? Math.max(...all) : 0, held = all.slice(Math.max(0, all.findIndex((x) => x >= 0.8 * top)) + 20);
      const mid = held.length ? [...held].sort((a, b) => a - b)[held.length >> 1] : 0, low = held.length ? Math.min(...held) : 0;
      console.log(`  roll drone peaks per 25 ms: ${prof(w)}`);
      await loudCheck(`roll drone: the chord holds through the loop point (from 500 ms after its attack, a second and more of windows each at half the median level or more, above ${QUIET})`, top,
        top > LOUD && held.length >= 40 && low >= 0.5 * mid && low > QUIET, `peak ${top}, median ${mid}, lowest ${low} over ${held.length} windows`);
      await leaveSteps();
    },
    // #532: step record on the roll (Silver Box's PATTERN), read back through the link (TRACK_NOW: the editor's copy): REC
    // held + step 1's white key starts it (the owner, 2026-11-02, D-804); a chord, two of its keys let go, LFO ties the one
    // still held onto step 2, a key added there, a rest, a note, then black key 10 clears the last one. Relative to the
    // chord's root, so the FM-1's octave does not matter
    async stepRecord() {
      await check('step record: Silver Box opens, synced', await openSynced('Silver Box'));
      const [C, E, G, D, BK10] = [7, 11, 14, 9, 22].map((n) => 14 + n);
      if ((await T()).layout.fm1 === 'modern') {
        await emu.tap(B.seq);
        await emu.tap(B.rec);
        await check('step record: the empty cursor edits all notes', await emu.waitText('STEP 01/') && await emu.text('ALL NOTES') && !(await trackNotes()).length);
        // The panel scans key state. A down and up in the same scan do not make a note.
        for (const k of [C, E, G]) { await emu.key(k, true); await emu.elapse(80); }
        for (const k of [G, E, C]) { await emu.key(k, false); await emu.elapse(80); }
        const chord = await notesUntil(ns => ns.length === 3);
        const root = Math.min(...chord.map(n => n.note));
        await check('step record: the chord is written once', chord.length === 3 && chord.every(n => n.at === 0 && n.vel === 100)
          && await emu.waitText('STEP 02/'), fmt(chord));
        await emu.turn(ENC.algo, -1);
        await emu.elapse(100);
        await emu.turn(ENC.k1, 4);
        const moved = await notesUntil(ns => ns.length === 3 && ns.every(n => n.at === 4));
        await check('step record: K1 moves C E G together to step 5', [0, 4, 7].every(d => noteAt(moved, 4, root + d))
          && await emu.waitText('STEP 05/'), fmt(moved));
        await emu.key(E, true);
        await emu.elapse(100);
        await emu.turn(ENC.k2, -1);
        await emu.elapse(100);
        await emu.key(E, false);
        const soft = await notesUntil(ns => noteAt(ns, 4, root + 4)?.vel === 99);
        await check('step record: only E is softer, the cursor stays on step 5', soft.length === 3
          && [0, 4, 7].every(d => noteAt(soft, 4, root + d)?.vel === (d === 4 ? 99 : 100))
          && await emu.waitText('ALL NOTES') && await emu.text('STEP 05/'), fmt(soft));
        await emu.tap(B.rec);
        await emu.key(B.edit, true);
        await emu.elapse(100);
        for (let i = 0; i < 3; i++) { await emu.turn(ENC.k1, -1); await emu.elapse(100); }
        await check('step record: three left clicks say SHIFT -3', await emu.waitText('SHIFT -3'));
        await emu.key(B.edit, false);
        const shifted = await notesUntil(ns => ns.length === 3 && ns.every(n => n.at === 1));
        await check('step record: editor shifted the whole chord by three, not six', shifted.length === 3 && shifted.every(n => n.at === 1), fmt(shifted));
        await emu.tap(B.home);
        return;
      }
      await check('step record: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      await emu.key(B.rec, true);
      await emu.elapse(150);
      await emu.tap(WHITE[0]);
      await emu.key(B.rec, false);
      await emu.elapse(200);
      await check('step record: REC held + step 1\'s white key: the bar says STEP 1, nothing written, the transport stopped',
        (await emu.waitText('STEP 1', 4000)) && (await trackNotes()).length === 0 && !(await emu.text('PATTERN REC')), fmt(await trackNotes()));
      for (const k of [C, E, G]) { await emu.key(k, true); await emu.elapse(80); }
      await emu.elapse(200);
      await emu.key(E, false);
      await emu.key(G, false);
      await emu.elapse(200);
      await emu.tap(B.lfo);
      await check('step record: LFO with one key still held: the cursor on step 2', await emu.waitText('STEP 2', 2000));
      await emu.key(D, true);
      await emu.elapse(150);
      await emu.key(D, false);
      await emu.elapse(150);
      await emu.key(C, false);
      let ns = await notesUntil((x) => x.length === 4);
      const root = Math.min(...ns.filter((n) => n.at === 0).map((n) => n.note));
      await check('step record: the chord on step 1, the held key tied over 2 steps, the others 1, the key added on step 2',
        ns.length === 4 && noteAt(ns, 0, root)?.len === 2 && noteAt(ns, 0, root + 4)?.len === 1 && noteAt(ns, 0, root + 7)?.len === 1
        && noteAt(ns, 1, root + 2)?.len === 1 && ns.every((n) => n.vel === 100), fmt(ns));
      await check('step record: the last key let go moves the cursor to step 3', await emu.waitText('STEP 3', 2000));
      await emu.tap(B.lfo);                         // a rest on step 3
      await emu.tap(E);                             // a note on step 4
      ns = await notesUntil((x) => x.length === 5);
      await check('step record: LFO alone a rest (step 3 empty), then a note on step 4, the cursor on step 5',
        ns.length === 5 && !noteAt(ns, 2) && noteAt(ns, 3, root + 4)?.len === 1 && (await emu.waitText('STEP 5', 2000)), fmt(ns));
      await emu.snap('step-record');
      await emu.tap(BK10);
      ns = await notesUntil((x) => x.length === 4);
      await check('step record: black key 10: back to step 4, its note cleared', ns.length === 4 && !noteAt(ns, 3)
        && (await emu.waitText('STEP 4', 2000)), fmt(ns));
      await emu.tap(B.home);
      await check('step record: HOME ends it, the SEQ page stays', (await emu.waitText('ALGO track', 2000)) && !(await emu.text('STEP 4')));
      await emu.tap(B.seq, 120);
      await emu.waitOwnPage(3000);
    },
    // the owner's REC gestures of 2026-11-02 (D-548, D-804, D-808) on the roll (Silver Box's PATTERN): REC, stopped, starts
    // step record on step 1 and REC again ends it; REC again starts it on the page's first step; PLAY then starts the
    // transport and goes on as a live take, which records a key played; PLAY stops both. REC held + a black key still arms
    // (it disarms the track the page armed, and again arms it), and REC's release then starts nothing
    async recStepRecord() {
      await check('rec step: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('rec step: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      const modern = (await T()).layout.fm1 === 'modern';
      const [C, E] = [7, 11].map((n) => 14 + n);
      await emu.tap(B.rec);
      await check('rec step: REC, stopped: step record on step 1, the transport stays stopped', (await emu.waitText(cursorAt(modern, 1), 3000))
        && !(await emu.text('PATTERN REC')) && !(await T()).deviceRunning);
      await emu.tap(B.rec);
      await check('rec step: REC again: step record ends, the SEQ page stays', (await emu.waitText(stepsHeading(modern), 2000)) && !(await emu.text(cursorAt(modern, 1))));
      await emu.tap(B.rec);
      await check('rec step: REC again: step record on (step 1)', await emu.waitText(cursorAt(modern, 1), 3000));
      await emu.tap(C);
      let ns = await notesUntil((x) => x.length === 1);
      await check('rec step: a key writes step 1, the cursor on step 2', ns.length === 1 && ns[0].at === 0 && ns[0].len === 1
        && (await emu.waitText(cursorAt(modern, 2), 2000)), fmt(ns));
      await emu.tap(B.play);
      await check('rec step: PLAY in step record: the transport starts, a live take records (PATTERN REC)',
        await emu.waitText('PATTERN REC', 3000) && !!(await until(async () => (await T()).deviceRunning, 2000)));
      await emu.key(E, true);
      await emu.elapse(300);
      await emu.key(E, false);
      ns = await notesUntil((x) => x.length === 2);
      await check('rec step: a key played in the live take is recorded', ns.length === 2 && Math.abs(ns[0].note - ns[1].note) === 4, fmt(ns));
      await emu.tap(B.play);
      await check('rec step: PLAY stops the transport and the take', modern
        ? !!(await until(async () => {
          const panel = (await page.evaluate(() => window.__m1test.panel())).fm1;
          return panel?.stepRecord && !panel.recording && !(await T()).deviceRunning && (await T()).armed.length;
        }, 3000)) && await emu.waitText('PATTERN', 2000) && !(await emu.text('PATTERN REC'))
        : await emu.waitText('PATTERN ARM', 3000));
      await check('rec step: the stop returns to step record (MODERN keeps the cursor, LEGACY starts the page)',
        await emu.waitText(cursorAt(modern, modern ? 2 : 1), 2000));
      await emu.tap(B.rec);                         // (REC ends that step record, D-808)
      await emu.elapse(300);
      await emu.key(B.rec, true);
      await emu.elapse(150);
      await emu.tap(14 + 1);                        // REC held + black key 1: PATTERN (the page armed it) disarmed
      await emu.key(B.rec, false);
      await emu.elapse(200);
      await check('rec step: REC held + a black key still arms (here: disarms) a track', modern ? !!(await until(async () => (await T()).armed.length === 0, 2000)) : await emu.waitText('DISARMED', 2000));
      await emu.elapse(1300);
      await check('rec step: REC\'s release after it starts no step record', !(await emu.text('STEP ')));
      await emu.key(B.rec, true);
      await emu.elapse(150);
      await emu.tap(14 + 1);                        // (armed again)
      await emu.key(B.rec, false);
      await emu.elapse(300);
      if (modern) await check('rec step: REC + black key 1 arms the track again', !!(await until(async () => (await T()).armed.length, 2000)));
      await emu.snap('rec-step-record');
      await leaveSteps();
    },
    // SELECT pages the view without changing what the piano keys play or writing notes.
    async rollPaging() {
      await check('roll paging: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('roll paging: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      const modern = (await T()).layout.fm1 === 'modern';
      const NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
      const nm = (n) => `${NAMES[n % 12]}${Math.floor(n / 12) - 1}`;
      const range = (lo) => `${nm(lo)}-${nm(lo + 7)}`;
      await emu.tap(B.rec);
      await emu.tap(WHITE[0]);                      // one recorded note identifies the keys' octave
      await emu.tap(B.rec);
      let ns = await notesUntil((x) => x.length === 1);
      const p0 = ns[0]?.note ?? 60, lo0 = Math.floor(p0 / 8) * 8;
      const pitch = (delta) => modern ? nm(p0 + delta) : range(lo0 + delta);
      await check('roll paging: the selected pitch on MODERN or its fixed page on LEGACY', ns.length === 1
        && (await emu.waitText(pitch(0), 2000)), `${fmt(ns)}, ${pitch(0)}`);
      await emu.turn(ENC.select, modern ? 8 : 1);
      await check('roll paging: SELECT: 8 pitches down', await emu.waitText(pitch(-8), 2000), pitch(-8));
      await emu.tap(WHITE[1]);
      await emu.elapse(300);
      ns = await trackNotes();
      await check('roll paging: playing after a page move writes nothing', ns.length === 1 && ns[0].note === p0, fmt(ns));
      if (!modern) await emu.key(B.scl, true);
      await emu.elapse(150);
      await emu.turn(ENC.select, -1);
      await emu.elapse(150);
      if (!modern) await emu.key(B.scl, false);
      await emu.elapse(400);
      await check('roll paging: one pitch up, no SONG page', (await emu.waitText(pitch(-7), 2000))
        && !(await emu.text('SONG 1')) && (await emu.text(stepsHeading(modern))), pitch(-7));
      await emu.tap(WHITE[2]);
      await emu.elapse(300);
      ns = await trackNotes();
      await check('roll paging: playing after a fine move writes nothing', ns.length === 1 && ns[0].note === p0, fmt(ns));
      await emu.turn(ENC.select, modern ? -8 : -1);
      await check('roll paging: SELECT after it: a page up, the pitch offset kept', await emu.waitText(pitch(1), 2000), pitch(1));
      await emu.snap('roll-paging');
      await leaveSteps();
    },
    // the owner on the rig, 2026-11-02 (D-804, D-809): REC from a stop starts step record on the page's first step, never
    // where the cursor last was. In step record on the roll SEL held + any key, white or black, moves the view as the pen
    // does: to the fixed page of 8 pitches that holds the key's pitch, the cursor staying; and it adds that pitch to the
    // cursor's step or deletes it from it (D-1577, #1925). Silver Box's PATTERN; the keys' octave is the FM-1's, so each pitch is checked at the one octave that fits
    // every check. #549: the editor's copy of the FM-1 gets no SEQ-page keys, so it takes SEL's release after the pen (and
    // REC's after REC held + a key) as a tap and guesses wrong; the FM-1's REC must still do what it does there (step
    // record on or off, never a live take), the transport stays stopped, and the editor sends no TRANSPORT
    async rollPen() {
      await check('roll pen: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('roll pen: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      const modern = (await T()).layout.fm1 === 'modern';
      const NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
      const nm = (n) => `${NAMES[n % 12]}${Math.floor(n / 12) - 1}`;
      const pageOf = (p) => { const lo = Math.floor(p / 8) * 8; return `${nm(lo)}-${nm(lo + 7)}`; };
      let octs = [-3, -2, -1, 0, 1, 2, 3];
      /** the octaves at which key n's pitch is on the page the bar names (narrowing `octs`) */
      const penShows = async (n) => {
        await emu.elapse(1100);                     // (past the bar's ADDED / DELETED message, 800 ms)
        const ok = [];
        for (const o of octs) if (await emu.text(pageOf(53 + n + 12 * o))) ok.push(o);
        octs = ok;
        return ok.length > 0;
      };
      await page.evaluate(() => window.__sent.splice(0));
      /** the transport stays stopped: the editor's, the FM-1's as the link last heard, and no TRANSPORT went to the FM-1 */
      const stopped = async () => {
        const st = await T();
        const tr = (await page.evaluate(() => window.__sent.slice())).filter((x) => x[1] === 0x25);
        return { ok: !st.playing && !st.deviceRunning && tr.length === 0 && !(await emu.text('PATTERN REC')),
          why: `editor ${st.playing ? 'playing' : 'stopped'}, FM-1 ${st.deviceRunning ? 'running' : 'stopped'}, ${tr.length} TRANSPORT sent` };
      };
      await emu.tap(B.rec);
      await check('roll pen: REC, stopped: step record on step 1', await emu.waitText(cursorAt(modern, 1), 3000));
      await emu.tap(WHITE[0]);                      // a note on step 1, the cursor on step 2
      let ns = await notesUntil((x) => x.length === 1);
      const root = ns[0]?.note;
      await check('roll pen: a key writes step 1, the cursor on step 2', ns.length === 1 && ns[0].at === 0 && (await emu.waitText(cursorAt(modern, 2), 2000)), fmt(ns));
      await emu.tap(B.rec);
      await check('roll pen: REC ends step record', await emu.waitText(stepsHeading(modern), 2000));
      await emu.tap(B.rec);
      const s1 = await emu.waitText(cursorAt(modern, modern ? 2 : 1), 3000);
      const other = await emu.text(cursorAt(modern, modern ? 1 : 2));
      await check('roll pen: REC again starts at the cursor on MODERN, the page start on LEGACY', s1 && !other);
      if (modern) await seqWith(B.scl, () => emu.tap(WHITE[0]));
      const pen = modern ? B.lfo : B.scl;
      await emu.key(pen, true);
      await emu.elapse(150);
      await emu.tap(WHITE[0]);                      // F3 at the keys' octave
      if (modern) {
        const edited = await notesUntil((x) => x.length === 0);
        await check('roll pen: LFO edits pitch 0 above F without advancing', (edited.length === 0) && await emu.text(cursorAt(true, 1)), fmt(edited));
      } else await check('roll pen: in step record SEL + the lowest white key: the view on its pitch\'s page', await penShows(0), `octaves ${octs}`);
      await emu.tap(WHITE[15]);                     // G5: 26 semitones up, another page
      if (modern) {
        const edited = await notesUntil((x) => x.length === 1 && !!noteAt(x, 0, root + 26));
        await check('roll pen: LFO edits pitch 26 above F without advancing', (edited.length === 1 && !!noteAt(edited, 0, root + 26)) && await emu.text(cursorAt(true, 1)), fmt(edited));
      } else await check('roll pen: SEL + the highest white key: the view on its page', await penShows(26), `octaves ${octs}`);
      await emu.tap(14 + 1);                        // black key 1 (F#3): its own pitch, not a row
      if (modern) {
        const edited = await notesUntil((x) => x.length === 2 && !!noteAt(x, 0, root + 1));
        await check('roll pen: LFO edits pitch 1 above F without advancing', (edited.length === 2 && !!noteAt(edited, 0, root + 1)) && await emu.text(cursorAt(true, 1)), fmt(edited));
      } else await check('roll pen: SEL + black key 1: its own pitch\'s page, not a row', await penShows(1), `octaves ${octs}`);
      await emu.key(pen, false);
      await emu.elapse(400);
      ns = await notesUntil((x) => x.length === 2);
      await check('roll pen: step 1\'s F3 (lit) deleted, G5 and F#3 added on step 1 (D-1577), the cursor stays (STEP 1), release opens no SONG page',
        ns.length === 2 && ns.every((n) => n.at === 0 && n.len === 1) && Math.abs(ns[0].note - ns[1].note) === 25
        && (await emu.text(cursorAt(modern, 1))) && !(await emu.text('SONG 1')), fmt(ns));
      await emu.snap('roll-pen-step-record');
      await emu.tap(B.rec);
      await emu.elapse(600);
      let t = await stopped();
      await check('roll pen (#549): REC after the pen ends step record, no live take, the transport stays stopped',
        (await emu.waitText(stepsHeading(modern), 2000)) && !(await emu.text('STEP ')) && t.ok, t.why);
      const selectedPitch = async () => (await emu.screen()).texts.find(t => t.y < 36 && /^[A-G]#?-?\d$/.test(t.s))?.s;
      const initialPitch = modern && await selectedPitch();
      await emu.key(B.scl, true);
      await emu.elapse(150);
      await emu.tap(modern ? BLACK[7] : BLACK[0]);
      await emu.key(B.scl, false);
      await emu.elapse(400);
      if (modern) await check('roll pen: SEL + a distant black key leaves the selected pitch and notes alone',
        initialPitch && initialPitch !== nm(root + 17) && await selectedPitch() === initialPitch && fmt(await trackNotes()) === fmt(ns));
      await emu.tap(B.rec);
      await emu.elapse(600);
      t = await stopped();
      await check('roll pen (#549): the pen on the roll, then REC: step record (STEP 1), not a live take', (await emu.waitText(cursorAt(modern, 1), 2000)) && t.ok, t.why);
      await emu.tap(B.rec);
      await emu.waitText(stepsHeading(modern), 2000);
      await emu.key(B.rec, true);                   // REC held + step 3's white key: step record from step 3
      await emu.elapse(150);
      await emu.tap(WHITE[2]);
      await emu.key(B.rec, false);
      await emu.elapse(400);
      await check('roll pen (#549): REC held + step 3\'s white key: step record on step 3', await emu.waitText(cursorAt(modern, 3), 2000));
      await emu.tap(B.rec);
      await check('roll pen (#549): REC ends it', await emu.waitText(stepsHeading(modern), 2000));
      await emu.tap(B.rec);
      await emu.elapse(600);
      t = await stopped();
      await check('roll pen (#549): the next REC: step record at the expected cursor, not a live take, the transport stopped', (await emu.waitText(cursorAt(modern, modern ? 3 : 1), 2000)) && t.ok, t.why);
      await emu.tap(B.home);
      await check('roll pen: HOME ends step record', await emu.waitText(stepsHeading(modern), 2000));
      const before = JSON.stringify(await trackNotes());
      await seqWith(WHITE[1], async () => {
        await emu.turn(ENC.k1, 12);
        if (modern) await check('roll pen: K1 with a playing key asks for a step', await emu.waitText('HOLD SEL', 1500) && await emu.text('SELECT A STEP'));
      });
      await emu.elapse(300);
      await check('roll pen: a held playing key does not become a step edit', JSON.stringify(await trackNotes()) === before);
      await emu.snap('roll-pen-playing');
      await leaveSteps();
      // #549: on a device page REC + black arms on LEGACY. MODERN only arms on STEPS or TRACKS;
      // here it still consumes REC. Neither release may start a take or send TRANSPORT.
      await page.evaluate(() => window.__sent.splice(0));
      for (let i = 0; i < 2; i++) {
        await emu.key(B.rec, true);
        await emu.elapse(150);
        await emu.tap(14 + 1);
        await emu.key(B.rec, false);
        await emu.elapse(800);
        t = await stopped();
        await check(`roll pen (#549): REC held + a black key on a device page (${i ? 'again' : 'once'}): the transport stays stopped, no TRANSPORT sent`, t.ok, t.why);
      }
    },
    // #549 (D-481, D-482): the FM-1 reports the keys its pages take (KEYS_NOW) and its panel's state (GUIDE_NOW), so the
    // editor's copy of its panel logic (the FM-1 tab, following it) stays where it is. After each gesture whose key sends
    // no MIDI the copy's state equals the FM-1's (the page, step record and its cursor, the track, the sheet, the buttons
    // held, the octave: protocol.ts panelOffBy), with no realign needed, and the editor sent the FM-1 nothing but LIVE.
    // Then the reports ignored (older firmware): the copy reads SEL + a key as SEL tapped, as before, and still sends
    // nothing; with them back the FM-1's next state puts it back
    async mirrorKeys() {
      await check('mirror keys: Silver Box opens, synced', await openSynced('Silver Box'));
      const modern = (await T()).layout.fm1 === 'modern';
      const P = () => page.evaluate(() => window.__m1test.panel());
      const p0 = await until(async () => { const x = await P(); return x.reported && x.fm1 && x.copy ? x : null; }, 4000) ?? (await P());
      await check('mirror keys: the FM-1 reports its panel (INFO feature bit 18), the editor follows it', p0.reported && !!p0.fm1 && !!p0.copy,
        `reported ${p0.reported}, GUIDE_NOW ${p0.fm1 ? 'heard' : 'none'}`);
      await check('mirror keys: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      const off = (x) => (x.off === null ? ['no state'] : x.off);
      // The FM-1 sees emulator time, the copy sees wall time. Keep the chord short enough
      // that without KEYS_NOW the copy sees a tap, not a 600 ms hold that cancels it.
      const chord = async (button, key) => {
        await emu.key(button, true);
        await emu.elapse(35);
        await emu.press(key, 40);
        await emu.elapse(75);
        await emu.key(button, false);
      };
      /** after a gesture: the copy where the FM-1 is (no realign), nothing but LIVE sent to the FM-1 */
      const inStep = async (what, extra = () => true) => {
        await emu.elapse(400);                           // (the last GUIDE_NOW, then ALIGN_MS)
        const x = (await until(async () => { const y = await P(); return !off(y).length && !y.fm1.held ? y : null; }, 1500)) ?? (await P());
        const sent = (await page.evaluate(() => window.__sent.splice(0))).filter((f) => f[1] !== 0x2c);
        const ok = !off(x).length && !x.fm1.held && x.aligns === aligns && (await extra(x));
        await check(`mirror keys: ${what}: the copy's state is the FM-1's, no realign, nothing sent to the FM-1`, ok && !sent.length,
          `off [${off(x).join(', ')}], realigns ${x.aligns - aligns} (${x.lastOff.join(', ')}), FM-1 page ${x.fm1?.page} state ${x.fm1?.state} held ${x.fm1?.held}, copy page ${x.copy?.page} state ${x.copy?.state}, sent ${sent.map((f) => f[1].toString(16)).join(' ') || 'none'}`);
        aligns = x.aligns;
      };
      let aligns = (await P()).aligns;
      await page.evaluate(() => window.__sent.splice(0));
      await chord(B.scl, WHITE[0]);
      await inStep(modern ? 'SEL + white key 1 selects step 1' : 'SEL + a key (the pen)',
        async (x) => x.fm1.page === 8 && (await emu.text(modern ? 'STEP 01' : 'ALGO track')));
      await chord(B.rec, WHITE[2]);
      await inStep('REC + a white key (step record from step 3)', async (x) => x.fm1.stepRecord && x.fm1.cursor === 2 && (await emu.waitText(modern ? 'STEP 03/' : 'STEP 3', 2000)));
      await emu.tap(B.rec);
      await inStep('REC (step record ends)', async (x) => !x.fm1.stepRecord && x.fm1.page === 8);
      for (const arm of [false, true]) {
        await chord(B.rec, BLACK[0]);
        await inStep(`REC + a black key (${arm ? 'arm' : 'disarm'})`, async (x) => x.fm1.page === 8 && !x.fm1.recording
          && !x.fm1.stepRecord && !!(await T()).armed.length === arm);
      }
      const mute = modern ? B.play : B.seq;
      for (const what of ['mute', 'unmute']) {
        await chord(mute, BLACK[0]);
        await inStep(`${modern ? 'PLAY' : 'SEQ'} + a black key (${what})`, async (x) => x.fm1.page === 8);
      }
      // Without the key reports the copy sees only the button that opens SONG. The FM-1
      // actually picks pattern 1 (MODERN) or uses the pen (LEGACY), staying on STEPS.
      const song = modern ? B.seq : B.scl;
      await page.evaluate(() => window.__m1test.ignorePanel(true));
      await chord(song, modern ? BLACK[0] : WHITE[0]);
      await emu.elapse(900);
      let x = (await until(async () => { const y = await P(); return y.copy?.page === 11 ? y : null; }, 1500)) ?? (await P());
      let sent = (await page.evaluate(() => window.__sent.splice(0))).filter((f) => f[1] !== 0x2c);
      const st = await T();
      await check('mirror keys: reports ignored (as older firmware): the copy opens SONG, nothing sent, the transport stopped',
        !x.reported && x.copy?.page === 11 && x.fm1?.page === 8 && !sent.length && !st.playing && x.aligns === aligns,
        `copy page ${x.copy?.page}, FM-1 page ${x.fm1?.page}, sent ${sent.map((f) => f[1].toString(16)).join(' ') || 'none'}, ${st.playing ? 'playing' : 'stopped'}`);
      await page.evaluate(() => window.__m1test.ignorePanel(false));
      // Realign before going home: in MODERN HOME from SONG and from STEPS both open a device.
      if (modern) {
        await emu.turn(ENC.select, 1);
        await emu.elapse(900);
      }
      await emu.tap(modern ? B.home : B.seq, 120);
      await emu.waitOwnPage(3000);
      await emu.elapse(900);
      x = (await until(async () => { const y = await P(); return !off(y).length && y.aligns > aligns ? y : null; }, 1500)) ?? (await P());
      sent = (await page.evaluate(() => window.__sent.splice(0))).filter((f) => f[1] !== 0x2c);
      await check('mirror keys: the reports back, the FM-1\'s next state puts the copy back where it is (one realign), nothing sent',
        !off(x).length && x.aligns > aligns && x.fm1?.page === 0 && !sent.length, `off [${off(x).join(', ')}], realigns ${x.aligns - aligns} (${x.lastOff.join(', ')}), sent ${sent.length}`);
    },
    // #1053 (D-781, the Side layout): the FM-1's seven lowest keys are a Harmonizer's chord buttons at any octave, the other
    // keys its roots, the same in Live (the FM-1 plays: its bar names the chord, it sends the button's key under `split`)
    // and in sandbox mode (the browser plays: the editor takes the FM-1's lowest seven as the buttons, its other keys as
    // roots, whatever the octave). Monolith D with its Harmonizer on (Main -> Steps -> Harmonizer -> Arpeggiator)
    async harmKeys() {
      const fixture = (sandbox) => page.evaluate(async (sb) => {
        const { PRESETS } = await import('/src/presets.ts');
        const p = PRESETS['Monolith D']();
        p.name = sb ? 'T1053 HARM SANDBOX' : 'T1053 HARM LIVE';
        delete p.modules.find((m) => m.type === 'harm').bypass;
        if (sb) p.modules.find((m) => m.type === 'alloc').params.voices = 16;   // (over the FM-1's budget: a sandbox patch)
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      }, sandbox);
      // what the editor's engine gets (the sink, main.ts) and what the FM-1 sends, since the last read
      await page.evaluate(() => {
        const s = window.__notes;
        if (s.__logged) return;
        const play = s.play.bind(s);
        window.__played = [];
        s.play = (m) => { if (['on', 'off', 'chord'].includes(m.t)) window.__played.push({ ...m }); return play(m); };
        s.__logged = true;
      });
      const heard = () => page.evaluate(() => ({ played: window.__played.splice(0), sent: (window.__noteLog ?? []).splice(0) }));
      const show = (h) => `FM-1 sent [${h.sent.map((d) => `${d[0] >> 4 === 9 && d[2] ? 'on' : 'off'} ${d[1]}`).join(', ')}], editor played [${h.played.map((m) => m.t === 'chord' ? `chord ${m.button}${m.down ? '' : ' up'}` : `${m.t} ${m.note}${m.root ? ' root' : ''}`).join(', ')}]`;
      const octave = async (want) => {
        for (let i = 0; i < 4 && (await T()).octave !== want; i++) {
          await emu.tap((await T()).octave < want ? B.octUp : B.octDown);
          await until(async () => (await T()).octave === want, 1500);
        }
        return (await T()).octave === want;
      };
      /** key n (0 = the lowest) pressed and let go; what the FM-1 sent and the editor played meanwhile */
      const press = async (n, hold = 300) => {
        await heard();
        await emu.key(14 + n, true);
        await emu.elapse(hold);
        await emu.key(14 + n, false);
        await emu.elapse(300);
        await until(async () => (await page.evaluate(() => (window.__noteLog ?? []).length >= 2 && window.__played.length >= 2)), 1500);
        return heard();
      };
      const NAMES = ['SUS2', 'MAJ', 'SUS4', 'MIN', '7', 'DIM', 'ADD9'];
      await check('harm keys: Monolith D with its Harmonizer on opens, synced', await openSynced(await fixture(false)));
      for (const [oct, n] of [[0, 1], [1, 3], [-1, 5]]) {
        await check(`harm keys (Live): the FM-1 at octave ${oct}`, await octave(oct));
        await heard();
        await emu.key(14 + n, true);
        const named = await emu.waitText(`CHORD: ${NAMES[n]}`, 2000);
        await emu.key(14 + n, false);
        await emu.elapse(300);
        await until(async () => (await page.evaluate(() => (window.__noteLog ?? []).length >= 2 && window.__played.length >= 2)), 1500);
        const h = await heard();
        await check(`harm keys (Live, octave ${oct}): key ${n + 1} is the ${NAMES[n]} button: the bar names it, the FM-1 sends the key under split (${53 + n}), the editor plays it as that button`,
          named && h.sent.some((d) => d[0] >> 4 === 9 && d[1] === 53 + n && d[2]) && h.played.some((m) => m.t === 'chord' && m.button === n && m.down)
          && h.played.some((m) => m.t === 'chord' && m.button === n && !m.down) && !h.played.some((m) => m.t === 'on'), show(h));
        const k = oct < 0 ? 13 : 7, note = 53 + k + 12 * oct;   // (C4's key at octaves 0 and 1; at -1 F#4's, which plays 54, under split)
        const r = await press(k);
        await check(`harm keys (Live, octave ${oct}): a key above the seven is a root (${note}), also where it lands under split`,
          r.sent.some((d) => d[0] >> 4 === 9 && d[1] === note && d[2]) && r.played.some((m) => m.t === 'on' && m.note === note && m.root)
          && !r.played.some((m) => m.t === 'chord'), show(r));
      }
      await octave(0);
      await open(await fixture(true));
      await check('harm keys: the same with 16 voices is sandbox mode', !!(await until(async () => (await T()).sandbox, 4000)) && (await emu.waitSandboxPage(3000)), `chip ${(await T()).chip}`);
      for (const [oct, n] of [[0, 1], [1, 3], [-1, 5]]) {
        await check(`harm keys (sandbox): the FM-1 at octave ${oct}`, await octave(oct));
        const h = await press(n);
        await check(`harm keys (sandbox, octave ${oct}): key ${n + 1} is the ${NAMES[n]} button in the editor`,
          h.played.some((m) => m.t === 'chord' && m.button === n && m.down) && h.played.some((m) => m.t === 'chord' && m.button === n && !m.down)
          && !h.played.some((m) => m.t === 'on'), show(h));
        const k = oct < 0 ? 13 : 7, note = 53 + k + 12 * oct;
        const r = await press(k);
        await check(`harm keys (sandbox, octave ${oct}): a key above the seven is a root (${note})`,
          r.played.some((m) => m.t === 'on' && m.note === note && m.root) && !r.played.some((m) => m.t === 'chord'), show(r));
      }
      await octave(0);
      await openSynced('Init');
    },
    // #1311 (D-1041): a Harmonizer's INVKEYS row (its second page: LOCK, SPLIT, INVKEYS, so K3 on ALGO page 2), on the
    // polyphonic Hera 6 (chords need one: owner 2026-11-26). On, the FM-1's three highest keys (24..26) send F5..G5 (77..79)
    // under split and the editor plays them as the 1st..3rd inversion over the chord held (the owner's example: min + 7 +
    // the 3rd inversion over C sounds B♭ C E♭ G); off, they play notes. LOCK on (the owner's 1.28.0 check S2): an inversion
    // key alone replaces only the latched inversion, with TYPE none and with a TYPE, and pressed again alone lets it go; the
    // FM-1's bar names the chord with its inversion (CHORD: MIN7 INV2); held, a new inversion key replaces the one let go.
    // Turned on in the editor under Live, the patch's format changes (66 to 68) and the whole patch goes again (no FM-1 copy
    // is left in an older format with a row it cannot hold); turned on at the FM-1, the editor keeps knowing its copy's
    // format (68 now), so turning it off in the editor is a PARAM, not an upload; turned on at the FM-1 on the factory Hera 6
    // as 1.32 shipped it (format 66, as every factory patch with a Harmonizer did) stored in the bank, the FM-1 raises its
    // copy and SAVE keeps it. Hera 6 without its factory Compressor throughout: it (D-1244) made today's factory Hera 6 format 73; and
    // without its drawer Drive's dc row, as before #1581: the row (D-1125 amended, D-1127, factory set v29) makes it 73 too
    async invKeys() {
      const NAME = 'T1311 INV KEYS';
      const fixture = (invkeys = 0) => page.evaluate(async ([nm, on]) => {
        const { PRESETS } = await import('/src/presets.ts');
        const { assembliesOf } = await import('/src/assembly.ts');
        const { removeEffect } = await import('/src/fx-drawer.ts');
        const p = PRESETS['Hera 6']();
        removeEffect(p, assembliesOf(p).find((a) => a.label === 'Compressor').id);
        for (const a of assembliesOf(p)) if (a.label === 'Drive') a.params = a.params.filter((r) => r.param !== 'dc');   // (D-1127: no dc row, format 66)
        p.name = nm;
        const h = p.modules.find((m) => m.type === 'harm');
        delete h.bypass;
        h.params.invkeys = on;
        window.__m1test.save(JSON.stringify(p));
        return nm;
      }, [NAME, invkeys]);
      const harmId = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'harm').id;
      const invkeys = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'harm').params.invkeys ?? 0;
      await page.evaluate(() => {                    // (as harmKeys: what the editor's engine gets, since the last read)
        const s = window.__notes;
        if (s.__logged) return;
        const play = s.play.bind(s);
        window.__played = [];
        s.play = (m) => { if (['on', 'off', 'chord'].includes(m.t)) window.__played.push({ ...m }); return play(m); };
        s.__logged = true;
      });
      const heard = () => page.evaluate(() => ({ played: window.__played.splice(0), sent: (window.__noteLog ?? []).splice(0) }));
      const show = (h) => `FM-1 sent [${h.sent.map((d) => `${d[0] >> 4 === 9 && d[2] ? 'on' : 'off'} ${d[1]}`).join(', ')}], editor played [${h.played.map((m) => m.t === 'chord' ? `chord ${m.button}${m.down ? '' : ' up'}` : `${m.t} ${m.note}${m.root ? ' root' : ''}`).join(', ')}]`;
      const sentOn = (h, n) => h.sent.some((d) => d[0] >> 4 === 9 && d[1] === n && d[2]);
      /** what the editor's engine sounds over `root` after the chord events `played`: a fresh Engine on the editor's patch
       *  given those events, then the root (the editor's own engine plays in its worklet; Hera 6 is polyphonic, so every
       *  note of the chord is a voice) */
      const chordOf = async (played, root) => page.evaluate(async ([evs, r, json]) => {
        const { Engine } = await import('/src/engine.ts');
        const e = new Engine(44100);
        e.load(JSON.parse(json));
        for (const m of evs) if (m.t === 'chord') e.chordButton(m.button, m.down);
        e.noteOn(r);
        for (let i = 0; i < 4; i++) e.render(new Float32Array(128), new Float32Array(128));
        return e.voiceNotes().filter((v) => v.on).map((v) => v.note).sort((a, b) => a - b);
      }, [played, root, await patchJson()]);
      const octave = async (want) => {
        for (let i = 0; i < 4 && (await T()).octave !== want; i++) {
          await emu.tap((await T()).octave < want ? B.octUp : B.octDown);
          await until(async () => (await T()).octave === want, 1500);
        }
        return (await T()).octave === want;
      };
      /** keys (0 = the lowest) pressed in order and held, then C4's key (the root); what was sent and played while they
       *  were down (`down`), and all of it after they were let go (`all`) */
      const chordKeys = async (keys, rootKey = 7) => {
        await heard();
        for (const k of keys) { await emu.key(14 + k, true); await emu.elapse(80); }
        await emu.key(14 + rootKey, true);
        await emu.elapse(300);
        await until(async () => (await page.evaluate((n) => (window.__noteLog ?? []).length >= n && window.__played.length >= n, keys.length + 1)), 1500);
        const down = await heard();
        await emu.key(14 + rootKey, false);
        for (const k of [...keys].reverse()) { await emu.key(14 + k, false); await emu.elapse(40); }
        await emu.elapse(300);
        const up = await heard();
        return { down, all: { played: [...down.played, ...up.played], sent: [...down.sent, ...up.sent] } };
      };
      const MIN = 3, SEVEN = 4, INV = [24, 25, 26];
      const MIN7 = [[63, 67, 70, 72], [67, 70, 72, 75], [70, 72, 75, 79]];   // (min7 over C: 1st, 2nd, 3rd inversion)

      // the editor turns it on under Live: the format changes, the whole patch goes (CHUNK, COMMIT), not a PARAM
      await check('inv keys: Hera 6 with its Harmonizer on (INVKEYS off) opens, synced', await openSynced(await fixture(0)));
      const id = await harmId();
      const before = await page.evaluate(() => (window.__sent.splice(0), window.__m1test.state().loads));
      await page.evaluate((h) => window.__m1test.param(h, 'invkeys', 1), id);
      await until(async () => { const s = await T(); return !s.uploadPending && s.status === 'patch on the FM-1' && (await page.evaluate(() => window.__sent.some((x) => x[1] === 0x11))); }, 15000);
      let sent = await page.evaluate(() => window.__sent.splice(0).map((x) => x[1]));
      await check('inv keys: INVKEYS on in the editor under Live: the patch is format 68 now, so it goes again (CHUNK, COMMIT), no PARAM',
        sent.includes(0x10) && sent.includes(0x11) && !sent.includes(0x20) && (await T()).chip === 'synced', `sent ${sent.map((c) => c.toString(16)).join(' ')}, loads ${before} -> ${(await T()).loads}, chip ${(await T()).chip}`);
      for (const [oct, invs] of [[0, [0, 1, 2]], [1, [2]]]) {
        await check(`inv keys: the FM-1 at octave ${oct}`, await octave(oct));
        for (const i of invs) {
          const root = 60 + 12 * oct, want = MIN7[i].map((n) => n + 12 * oct);
          const r = await chordKeys([MIN, SEVEN, INV[i]]);
          const got = await chordOf(r.down.played, root);
          await check(`inv keys (octave ${oct}): MIN + 7 + key ${INV[i] + 1}: the FM-1 sends ${77 + i} (inversion ${i + 1}), the editor plays it as inversion key ${7 + i} over the chord held, sounding [${want}]${i === 2 ? ' (B♭ C E♭ G)' : ''}`,
            sentOn(r.down, 56) && sentOn(r.down, 57) && sentOn(r.down, 77 + i) && sentOn(r.down, root)
            && r.down.played.some((m) => m.t === 'chord' && m.button === 7 + i && m.down) && r.all.played.some((m) => m.t === 'chord' && m.button === 7 + i && !m.down)
            && !r.all.played.some((m) => m.t === 'on' && m.note === 77 + i) && JSON.stringify(got) === JSON.stringify(want), `${show(r.all)}; chord ${JSON.stringify(got)}`);
        }
      }
      await octave(0);
      // LOCK on (the editor sends it): keys pressed together latch, the inversion key with them. Then the owner's 1.28.0
      // check S2: an inversion key alone replaces only the latched inversion (before, the card's chord: with TYPE none
      // single notes), and pressed again alone lets it go (root position). The FM-1's bar names its chord with the
      // inversion; the editor, given every chord event since LOCK went on, sounds the same over C
      await page.evaluate((h) => window.__m1test.param(h, 'lock', 1), id);
      await emu.elapse(400);
      let since = [];
      /** keys pressed together and let go, no root; whether the bar then shows `name` (and not `not`) */
      const latch = async (keys, name, not) => {
        await heard();
        for (const k of keys) { await emu.key(14 + k, true); await emu.elapse(80); }
        await emu.elapse(200);
        for (const k of [...keys].reverse()) { await emu.key(14 + k, false); await emu.elapse(40); }
        await emu.elapse(300);
        const named = (await emu.text(name)) && !(not && (await emu.text(not)));
        await until(async () => (await page.evaluate((n) => window.__played.filter((m) => m.t === 'chord').length >= n, 2 * keys.length)), 1500);
        const h = await heard();
        since.push(...h.played.filter((m) => m.t === 'chord'));
        return { named, h };
      };
      const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
      for (const type of [0, 1]) {                   // (TYPE none, as Hera 6 ships, then maj)
        const T_ = type ? 'maj' : 'none';
        await page.evaluate(([h, t]) => window.__m1test.param(h, 'type', t), [id, type]);
        await emu.elapse(400);
        since = [];
        let l = await latch([MIN, SEVEN, INV[0]], 'CHORD: MIN7 INV1');
        let got = await chordOf(since, 60);
        await check(`inv keys: LOCK on, TYPE ${T_}: MIN + 7 + key 25 pressed together latch: the bar says CHORD: MIN7 INV1, over C the editor sounds [${MIN7[0]}]`,
          l.named && same(got, MIN7[0]), `${show(l.h)}; sounds ${JSON.stringify(got)}`);
        l = await latch([INV[1]], 'CHORD: MIN7 INV2');
        got = await chordOf(since, 60);
        await check(`inv keys: LOCK on, TYPE ${T_}: key 26 alone next replaces the inversion, MIN + 7 stay: CHORD: MIN7 INV2, over C [${MIN7[1]}] (owner's S2: ${type ? 'the card\'s chord' : 'single notes'})`,
          l.named && same(got, MIN7[1]), `${show(l.h)}; sounds ${JSON.stringify(got)}`);
        l = await latch([INV[1]], 'CHORD: MIN7', 'MIN7 INV');
        got = await chordOf(since, 60);
        await check(`inv keys: LOCK on, TYPE ${T_}: key 26 alone again lets it go: CHORD: MIN7, over C root position [60,63,67,70]`,
          l.named && same(got, [60, 63, 67, 70]), `${show(l.h)}; sounds ${JSON.stringify(got)}`);
        await latch([MIN], 'CHORD: MIN');            // (unlatched: min alone replaces min + 7, alone again lets it go)
        l = await latch([MIN], type ? 'CHORD: MAJ' : 'CHORD: SINGLE NOTES');
        got = await chordOf(since, 60);
        await check(`inv keys: LOCK on, TYPE ${T_}: nothing latched after, the card's chord plays (${type ? 'C major' : 'C4 alone'})`,
          l.named && same(got, type ? [60, 64, 67] : [60]), `${show(l.h)}; sounds ${JSON.stringify(got)}`);
      }
      await page.evaluate((h) => window.__m1test.param(h, 'type', 0), id);
      await page.evaluate((h) => window.__m1test.param(h, 'lock', 0), id);
      await emu.elapse(400);
      {                                              // held: MIN + 7 held, key 25 let go, key 26 pressed
        await heard();
        for (const k of [MIN, SEVEN, INV[0]]) { await emu.key(14 + k, true); await emu.elapse(80); }
        await emu.key(14 + INV[0], false);
        await emu.elapse(80);
        await emu.key(14 + INV[1], true);
        const named = await emu.waitText('CHORD: MIN7 INV2', 1500);
        await until(async () => (await page.evaluate(() => window.__played.filter((m) => m.t === 'chord').length >= 5)), 1500);
        const h = await heard();
        const got = await chordOf(h.played, 60);
        for (const k of [INV[1], SEVEN, MIN]) { await emu.key(14 + k, false); await emu.elapse(40); }
        await emu.elapse(300);
        await heard();
        await check(`inv keys: held, TYPE none: MIN + 7 held, key 25 let go and key 26 pressed: CHORD: MIN7 INV2, over C [${MIN7[1]}]`,
          named && same(got, MIN7[1]), `${show(h)}; sounds ${JSON.stringify(got)}`);
      }
      // off again: the three keys play notes
      await page.evaluate((h) => (window.__sent.splice(0), window.__m1test.param(h, 'invkeys', 0)), id);
      await emu.elapse(600);
      for (const i of [0, 2]) {
        const r = await chordKeys([], INV[i]);
        await check(`inv keys: INVKEYS off: key ${INV[i] + 1} plays ${77 + i} as a note, no inversion key`,
          sentOn(r.down, 77 + i) && r.all.played.some((m) => m.t === 'on' && m.note === 77 + i && m.root) && !r.all.played.some((m) => m.t === 'chord'), show(r.all));
      }

      // the FM-1 turns it on (K3 on the Harmonizer's second page): the editor follows, the keys are inversion keys
      await check('inv keys: the fixture again (INVKEYS off), synced', await openSynced(await fixture(0)));
      const focused = await page.evaluate(() => window.__m1test.focus('Harmonizer'));
      await emu.elapse(600);
      await emu.turn(ENC.algo, 1);
      const page2 = await until(async () => { const f = (await T()).focus; return f?.page === 1 ? f : null; }, 2000);
      await check('inv keys: the editor\'s focus on the Harmonizer, ALGO on the FM-1: its second page (LOCK, SPLIT, INVKEYS)', focused && !!page2,
        JSON.stringify({ editor: (await T()).focus, mirror: await page.evaluate(() => window.__m1test.emu()) }));
      await emu.turn(ENC.k3, 1);
      await check('inv keys: K3 right on the FM-1: the editor follows, INVKEYS on', !!(await until(async () => (await invkeys()) === 1, 3000)), `invkeys ${await invkeys()}`);
      await emu.elapse(400);
      {
        const r = await chordKeys([MIN, SEVEN, INV[2]]);
        const got = await chordOf(r.down.played, 60);
        await check('inv keys: set on the FM-1: MIN + 7 + key 27 over C sounds B♭ C E♭ G in the editor',
          sentOn(r.down, 79) && r.down.played.some((m) => m.t === 'chord' && m.button === 9 && m.down) && JSON.stringify(got) === JSON.stringify(MIN7[2]), `${show(r.all)}; chord ${JSON.stringify(got)}`);
      }
      // the FM-1 raised its copy to 68 itself: the editor knows (UploadGate.raised), so turning the row off here goes as a
      // PARAM to a copy that holds it, with no upload
      await page.evaluate((h) => (window.__sent.splice(0), window.__m1test.param(h, 'invkeys', 0)), id);
      await emu.elapse(800);
      sent = await page.evaluate(() => window.__sent.splice(0).map((x) => x[1]));
      await check('inv keys: set on the FM-1, then off in the editor: a PARAM, no upload (the copy\'s format is known: 68)',
        sent.includes(0x20) && !sent.includes(0x10) && !sent.includes(0x11) && (await invkeys()) === 0, `sent ${sent.map((c) => c.toString(16)).join(' ')}`);

      // the factory Hera 6 as 1.32 shipped it (presets.ts FM1_PRESETS without the factory Compressor, encoded as export-defs encodes the
      // factory content: format 66; the bank's own is 73 since D-1246), its Harmonizer on so the keys reach it, stored in a
      // free slot; Live off, step the bank to it, INVKEYS on at the FM-1: it raises its copy (no FX bus), SAVE keeps the row.
      // (Copies older than format 64, eng_slim, are host-tested: proto_test --same, old_format.sh, panel_test I1.)
      const slots = await page.evaluate(() => window.__m1test.slots());
      const factory = slots.findIndex((s) => s.used && s.name.toUpperCase() === 'HERA 6');
      const slot = slots.findIndex((s) => !s.used);
      if (factory < 0 || slot < 0) return skip('inv keys: SAVE keeps INVKEYS set on the FM-1', factory < 0 ? `no HERA 6 in the bank (${slots.filter((s) => s.used).map((s) => s.name).join(', ')})` : 'the bank has no empty slot');
      const was = await page.evaluate(async () => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { encodePatch } = await import('/src/patchbin.ts');
        const { assembliesOf } = await import('/src/assembly.ts');
        const { removeEffect } = await import('/src/fx-drawer.ts');
        const p = FM1_PRESETS['Hera 6']();
        removeEffect(p, assembliesOf(p).find((a) => a.label === 'Compressor').id);
        for (const a of assembliesOf(p)) if (a.label === 'Drive') a.params = a.params.filter((r) => r.param !== 'dc');   // (D-1127: 1.32's Drive, no dc row)
        delete p.modules.find((m) => m.type === 'harm').bypass;
        return Array.from(encodePatch(p, true, 0, 1));
      });
      const live = async (on) => {
        if ((await T()).live === on) return true;
        await page.evaluate(() => document.getElementById('dev-sync-btn')?.click());
        if (on && (await until(async () => (await T()).syncAsk, 1500))) await page.click('#sync-ask button[value="sync"]');
        return !!(await until(async () => (await T()).live === on && (!on || (await T()).chip === 'synced'), 6000));
      };
      const patches = await patchButton();
      /** Step the bank until the FM-1 plays slot n (SLOT_NOW); the slots it went through */
      const presetTo = async (n) => {
        const seen = [];
        for (let i = 0; i < 65; i++) {
          await emu.key(patches, true);
          await emu.elapse(150);
          await emu.turn(ENC.preset, 1);
          await emu.elapse(150);
          await emu.key(patches, false);
          await emu.elapse(400);
          if (await emu.text('SAVE CHANGES?')) { await emu.tap(B.rec); await emu.elapse(400); }   // (D-1496: unsaved changes ask first; REC loads without saving)
          const s = (await until(async () => { const x = (await T()).slot; return x === n ? x : null; }, 600 / SLACK)) ?? (await T()).slot;
          seen.push(s);
          if (s === n) return { ok: true, seen };
        }
        return { ok: false, seen };
      };
      try {
        await check('inv keys: the factory Hera 6 as 1.32 shipped it (no factory Compressor), its Harmonizer on, is older than 68', was[1] < 68, `format ${was[1]}`);
        await page.evaluate(([n, b]) => window.__m1test.storeBin(n, 'T1311 INV SAVE', b), [slot, was]);
        await check(`inv keys: copied into slot ${slot + 1}`, await page.evaluate((n) => window.__m1test.slots().then((x) => x[n].used), slot));
        await check('inv keys: Live off', await live(false));
        await emu.elapse(1000);
        let at = await presetTo(slot);
        await check(`inv keys: ${patchButtonName(patches)} + PRESET to it`, at.ok, `slots ${at.seen.join(' ')}`);
        let harm = await emu.text('HARMONIZER');
        for (let i = 0; i < 12 && !harm; i++) {
          await emu.turn(ENC.select, 1);
          harm = await emu.waitText('HARMONIZER', 800);
        }
        await check('inv keys: SELECT to its Harmonizer', harm);
        await emu.turn(ENC.algo, 1);
        await emu.elapse(400);
        await emu.turn(ENC.k3, 1);
        await check('inv keys: K3 on its second page is not refused (no OLD PATCH: SET IN EDITOR: no FX bus, so it is raised)', !(await emu.waitText('OLD PATCH', 800)));
        await emu.elapse(1500);
        /** key k (0 = the lowest) pressed: whether the bar names a chord (a chord or inversion key: CHORD: ...), let go */
        const chordKey = async (k) => {
          await emu.key(14 + k, true);
          const named = await emu.waitText('CHORD:', 1500);
          await emu.key(14 + k, false);
          await emu.elapse(1500);
          return named;
        };
        await check('inv keys: set on the FM-1, key 27 is an inversion key (the bar names the chord)', await chordKey(INV[2]));
        await emu.tap(B.save);
        await check('inv keys: SAVE: SAVED', await emu.waitText('SAVED', 3000));
        await emu.elapse(600);
        const saved = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        await check('inv keys: the slot now holds format 68', saved?.[1] === 68, `format ${saved?.[1]}, ${saved?.length} bytes (was ${was?.length})`);
        // loaded again from the bank: key 27 is an inversion key (a chord key: the bar names the chord), not a note
        const away = await presetTo(factory);
        at = await presetTo(slot);
        await check('inv keys: PRESET round the bank and back to it', away.ok && at.ok, `slots ${away.seen.join(' ')} / ${at.seen.join(' ')}`);
        await emu.elapse(1500);
        const inv = await chordKey(INV[2]);
        await check('inv keys: loaded again, key 27 is still an inversion key (the bar names the chord)', inv, `MIN's key: ${(await chordKey(MIN)) ? 'names a chord' : 'names none'}`);
      } finally {
        await page.evaluate((n) => window.__m1test.eraseSlot(n), slot).catch((e) => console.log(`  note: slot ${slot + 1} not emptied: ${e.message}`));
        await live(true);
      }
      await openSynced('Init');
    },
    // #1338 (D-1455, D-1357): a DX7's voice on the FM-1 and over the link. A patch with a DX7 opens synced; K3 on DX7 2/2
    // (ALGORITHM) turned on the FM-1: the editor's voice follows (VOICE_NOW), nothing goes back; an edit of the voice in
    // the editor goes as VOICE (0x03), no upload, and the FM-1 plays it (the next K3 turn starts from it)
    async dx7Pages() {
      const name = await page.evaluate(async (nm) => {
        const { DEFS } = await import('/src/modules.ts');
        const { newPatch, addModule, connect } = await import('/src/patch.ts');
        const p = newPatch(DEFS, nm);
        const main = p.modules.find((m) => m.type === 'fm1'), out = p.modules.find((m) => m.type === 'output');
        const dx = addModule(p, DEFS.dx7, 300, 20);
        for (const port of ['pitch', 'gate']) connect(p, DEFS, { module: main.id, port }, { module: dx.id, port });
        connect(p, DEFS, { module: dx.id, port: 'out' }, { module: out.id, port: 'l' });
        window.__m1test.save(JSON.stringify(p));
        return nm;
      }, 'T1338 DX7');
      await check('dx7: a patch with a DX7 opens, synced', await openSynced(name));
      const dx7 = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'dx7');
      const algOf = async () => parseInt(((await dx7()).voice ?? '').slice(220, 222) || '0', 16);
      const sentNow = () => page.evaluate(() => window.__sent.splice(0).map((x) => x[1]));
      const hex = (s) => s.map((c) => c.toString(16)).join(' ');
      await check('dx7: the editor\'s focus on the DX7', await page.evaluate(() => window.__m1test.focus('DX7')));
      await emu.elapse(600);
      await emu.turn(ENC.algo, 1);
      await check('dx7: ALGO on the FM-1: DX7 2/2 with ALGORITHM', await emu.waitText('ALGORITHM', 2000));
      await sentNow();
      await emu.turn(ENC.k3, 1);
      await check('dx7: K3 on the FM-1: the editor\'s voice follows (VOICE_NOW), algorithm 2', !!(await until(async () => (await algOf()) === 1, 3000)),
        `algorithm byte ${await algOf()}`);
      await emu.elapse(600);
      let sent = await sentNow();
      await check('dx7: nothing goes back for it (no VOICE, no upload)', !sent.includes(0x03) && !sent.includes(0x10), `sent ${hex(sent)}`);
      const m = await dx7();
      const b = m.voice.match(/../g);
      b[110] = (19).toString(16).padStart(2, '0');    // (algorithm 20)
      await page.evaluate(([id, h]) => window.__m1test.voice(id, h), [m.id, b.join('')]);
      await emu.elapse(800);
      sent = await sentNow();
      await check('dx7: an edit of the voice in the editor goes as VOICE, no upload', sent.includes(0x03) && !sent.includes(0x10) && !sent.includes(0x11),
        `sent ${hex(sent)}`);
      await emu.turn(ENC.k3, 1);
      await check('dx7: the FM-1 took it: K3 again makes algorithm 21 in the editor', !!(await until(async () => (await algOf()) === 20, 3000)),
        `algorithm byte ${await algOf()}`);
      await openSynced('Init');
    },
    // #1553 (D-1276, D-1700): the klatt voice, its Speak a format-74 module, played by the FM-1's own keys. The patch opens
    // synced (the FM-1 reads format 74 and the Speak's 64 bytes of phrases), a held C4 says phrase 1 ("hello") out loud,
    // and once the key is let go the levels fall to silence (the 60 ms release)
    async speak() {
      const name = await page.evaluate(async (nm) => {
        const { DEFS } = await import('/src/modules.ts');
        const { connect, newPatch } = await import('/src/patch.ts');
        const { insertAssembly } = await import('/src/assembly.ts');
        const { FACTORY } = await import('/src/assemblies.ts');
        const p = newPatch(DEFS, nm);
        const main = p.modules.find((m) => m.type === 'fm1'), out = p.modules.find((m) => m.type === 'output');
        const a = insertAssembly(p, DEFS, structuredClone(FACTORY.find((d) => d.name === 'klatt voice')), 300, 0);
        const end = (r) => ({ module: r.module, port: r.port });
        connect(p, DEFS, { module: main.id, port: 'pitch' }, end(a.inputs[0]));
        connect(p, DEFS, { module: main.id, port: 'gate' }, end(a.inputs[1]));
        connect(p, DEFS, end(a.outputs[0]), { module: out.id, port: 'l' });
        connect(p, DEFS, end(a.outputs[0]), { module: out.id, port: 'r' });
        window.__m1test.save(JSON.stringify(p));
        return nm;
      }, 'T1553 SPEAK');
      await check('speak: a patch with the klatt voice (a Speak, format 74) opens, synced', await openSynced(name));
      const said = await emu.notePeak(C4, 900);
      await check('speak: C4 held on the FM-1 says phrase 1 out loud', said > 300, `peak ${said}`);   // (Init's key: about 3000)
      const m = await emu.mark();
      await emu.elapse(600);
      const after = await emu.peak(m);
      await check('speak: silent once the key is let go', after < 30, `peak ${after}`);
      await openSynced('Init');
    },
    // docs/ledger/samples.md (D-1601, D-1609, D-1612, D-1614): a stored sample sent from the editor plays through a Sampler
    // on the FM-1; SMP_GET gives each piece back byte for byte as sent but for the write ID the FM-1 stamps into bytes 12..15
    // of every piece header (samplestore.c smp_put: one nonzero ID, the same in every piece of the write); its slots read
    // back as a sample's (SLOT_INFO 2), not as empty or as a patch, and a patch stored there is refused (S_USED); SMP_DEL
    // gives the slots back and the Sampler goes silent. (A cut write and FACTORY RESET are checked on the host,
    // tools/sample_link_test.sh: the emulator has no reboot or menu path for them here)
    async storedSample() {
      const NUM = 3, NAME = 'T SAMPLER';
      if (!(await page.evaluate(() => window.__m1test.hasSamples()))) {
        await check('stored sample: the FM-1 says it keeps stored samples (INFO byte 26 bit 7)', false);
        return;
      }
      const sent = await page.evaluate(async ([num]) => {
        const { packSample } = await import('/src/adpcm.ts');
        const t = window.__m1test, bank = await t.slots();
        // (a 220 Hz tone, 1 s: three pieces, looped while held, into the bank's last empty slots as the Samples page puts them)
        const pcm = Int16Array.from({ length: 22059 }, (_, i) => Math.round(12000 * Math.sin((2 * Math.PI * 220 * i) / 22059)));
        const pieces = packSample({ num, name: 'TONE', pcm, root: 60, start: 0, loopStart: 2205, loopEnd: 2205 + 1103, release: 2205 + 1103, loop: true, releaseOn: true });
        const free = bank.filter((s) => !s.used).map((s) => s.slot).slice(-pieces.length);
        if (free.length < pieces.length) return { slots: [], why: `${free.length} empty slots` };
        await t.sendSample(num, 'TONE', pieces.map((p) => Array.from(p)), free);
        return { slots: free, list: await t.samples(), pieces: pieces.map((p) => Array.from(p)) };
      }, [NUM]);
      await check('stored sample: SMP_PUT stores a 3-piece sample in the bank\'s last empty slots', sent.slots.length === 3
        && sent.list.some((s) => s.num === NUM && s.whole), JSON.stringify(sent).slice(0, 300));
      const back = await page.evaluate(([num, count]) => window.__m1test.readSample(num, count), [NUM, sent.slots.length]);
      // every byte that differs, as piece:offset sent→read; the write ID is the only field the FM-1 writes itself
      const diff = sent.pieces.flatMap((p, k) => (back[k]?.length === p.length ? p.flatMap((b, i) => (back[k][i] === b ? [] : [`${k}:${i} ${b}→${back[k][i]}`])) : [`${k}: ${p.length} bytes sent, ${back[k]?.length} read`]));
      const uid = (p) => (p[12] | (p[13] << 8) | (p[14] << 16) | (p[15] << 24)) >>> 0;
      const stampOnly = back.length === sent.pieces.length && diff.every((d) => /^\d+:1[2-5] /.test(d))
        && sent.pieces.every((p) => uid(p) === 0) && uid(back[0]) !== 0 && back.every((p) => uid(p) === uid(back[0]));
      await check('stored sample: SMP_GET reads every piece back as sent, but for the write ID the FM-1 stamps in (bytes 12..15)', stampOnly,
        `write ID ${back[0] ? uid(back[0]) : '-'}; differing ${diff.length}: ${diff.join(', ').slice(0, 300)}`);
      const read = await page.evaluate(() => window.__m1test.slots());
      const mine = read.filter((s) => sent.slots.includes(s.slot));
      await check('stored sample: its slots read back as a stored sample\'s (SLOT_INFO 2), not empty, not a patch',
        mine.length === 3 && mine.every((s) => s.used && s.sample), JSON.stringify(mine));
      const refused = await page.evaluate(async ([slot]) => {
        const { DEFS } = await import('/src/modules.ts');
        const { newPatch } = await import('/src/patch.ts');
        const t = window.__m1test, bin = t.binFor(JSON.stringify(newPatch(DEFS, 'OVER')));
        try { await t.storeBin(slot, 'OVER', bin); return 'stored'; } catch (e) { return String(e?.message ?? e); }
      }, [sent.slots[0]]);
      await check('stored sample: a patch stored over one of its slots is refused, and the piece stays',
        refused !== 'stored' && (await page.evaluate(([slot]) => window.__m1test.slots().then((b) => !!b[slot].sample), [sent.slots[0]])), refused);
      const name = await page.evaluate(async ([nm, num]) => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const p = newPatch(DEFS, nm);
        const main = p.modules.find((m) => m.type === 'fm1'), out = p.modules.find((m) => m.type === 'output');
        const smp = addModule(p, DEFS.sampler, 300, 0);
        Object.assign(smp.params, { sample: num, level: 1 });
        connect(p, DEFS, { module: main.id, port: 'pitch' }, { module: smp.id, port: 'pitch' });
        connect(p, DEFS, { module: main.id, port: 'gate' }, { module: smp.id, port: 'gate' });
        connect(p, DEFS, { module: smp.id, port: 'out' }, { module: out.id, port: 'l' });
        connect(p, DEFS, { module: smp.id, port: 'out' }, { module: out.id, port: 'r' });
        window.__m1test.save(JSON.stringify(p));
        return nm;
      }, [NAME, NUM]);
      await check('stored sample: a patch with a Sampler (format 75) opens, synced', await openSynced(name));
      const played = await emu.notePeak(C4, 900);   // (900 ms: past the 1 s tone's loop many times)
      await check('stored sample: C4 held on the FM-1 plays it (looped past its first 150 ms)', played > 300, `peak ${played}`);
      await page.evaluate(([num]) => window.__m1test.deleteSample(num), [NUM]);
      const after = await page.evaluate(async ([num, slots]) => {
        const t = window.__m1test, bank = await t.slots();
        return { list: await t.samples(), free: slots.every((s) => !bank[s].used) };
      }, [NUM, sent.slots]);
      await check('stored sample: SMP_DEL deletes it and its slots are empty patch slots again',
        after.free && !after.list.some((s) => s.num === NUM && s.whole), JSON.stringify(after).slice(0, 300));
      const silent = await emu.notePeak(C4, 400);
      await check('stored sample: the Sampler is silent once its sample is gone', silent < 30, `peak ${silent}`);
      // a half-rate sample (D-1623): the same 220 Hz tone stored at 11,029 Hz, 1 s in two slots; SMP_INFO says
      // half rate, and the Sampler plays it at its pitch (220 Hz at its root C4, not the 440 Hz of its frames read at the
      // usual rate); deleted again after
      const half = await page.evaluate(async ([num]) => {
        const { packSample } = await import('/src/adpcm.ts');
        const t = window.__m1test, bank = await t.slots();
        const pcm = Int16Array.from({ length: 11029 }, (_, i) => Math.round(12000 * Math.sin((2 * Math.PI * 220 * i) / 11029.5)));
        const pieces = packSample({ num, name: 'HALF', pcm, root: 60, start: 0, loopStart: 1103, loopEnd: 1103 + 551, release: 1103 + 551, loop: true, releaseOn: true, half: true });
        const free = bank.filter((s) => !s.used).map((s) => s.slot).slice(-pieces.length);
        if (free.length < pieces.length) return { slots: [], why: `${free.length} empty slots` };
        await t.sendSample(num, 'HALF', pieces.map((p) => Array.from(p)), free);
        return { slots: free, list: await t.samples() };
      }, [NUM]);
      await check('stored sample: a half-rate sample of 1 s takes 2 slots and SMP_INFO says half rate', half.slots.length === 2
        && half.list.some((s) => s.num === NUM && s.whole && s.half), JSON.stringify(half).slice(0, 300));
      await emu.key(C4, true);
      await emu.elapse(300);
      const rec = await emu.record('stored-sample-half');
      await emu.elapse(600);
      const a = await rec.stop();
      await emu.key(C4, false);
      await emu.elapse(400);
      const lv = (f) => toneLevel(a.l, a.rate, f, 0, a.l.length) + toneLevel(a.r, a.rate, f, 0, a.r.length);
      const at220 = lv(220), at440 = lv(440);
      await check('stored sample: C4 plays the half-rate tone at its pitch, 220 Hz (not 440 Hz)', at220 > 4 * at440 && at220 > 0.01,
        `220 Hz ${(at220 * 1000).toFixed(2)}, 440 Hz ${(at440 * 1000).toFixed(2)} (thousandths)`);
      await page.evaluate(([num]) => window.__m1test.deleteSample(num), [NUM]);
      await openSynced('Init');
    },
    // #1329 (D-1262, D-1042): the Harmonizer's RETRIG row on the polyphonic Hera 6 (chords need one: owner 2026-11-26), its
    // Harmonizer on with TYPE maj. C4 held on the FM-1, then its chord button min (black key 2): OFF keeps C major sounding
    // (D-778); ALL and DIFF sound C minor at once: E♭4 heard and E4 gone in the FM-1's own output (Goertzel). The same
    // with Hera 6's Arpeggiator on after the Harmonizer, running on the held root: its next steps play the new chord. RETRIG
    // turned on in the editor under Live moves the patch to format 69, so the whole patch goes; set on the FM-1 (K4 on the
    // Harmonizer's second page: LOCK, SPLIT, INVKEYS, RETRIG) the editor follows, and the FM-1 raised its copy to 69, so OFF
    // from the editor is a PARAM. Hera 6 without its factory Compressor, as 1.32 shipped it: that (D-1244) makes it format 73 already, as
    // does its drawer Drive's dc row since #1581 (D-1125 amended, D-1127, factory set v29), so that goes too
    async retrig() {
      const NAME = 'T1329 RETRIG';
      const fixture = (arp) => page.evaluate(async ([nm, withArp]) => {
        const { PRESETS } = await import('/src/presets.ts');
        const { assembliesOf } = await import('/src/assembly.ts');
        const { removeEffect } = await import('/src/fx-drawer.ts');
        const p = PRESETS['Hera 6']();
        removeEffect(p, assembliesOf(p).find((a) => a.label === 'Compressor').id);
        for (const a of assembliesOf(p)) if (a.label === 'Drive') a.params = a.params.filter((r) => r.param !== 'dc');   // (D-1127: no dc row, format 66)
        p.name = nm;
        const h = p.modules.find((m) => m.type === 'harm');
        delete h.bypass;
        Object.assign(h.params, { type: 1, retrig: 0 });
        if (withArp) delete p.modules.find((m) => m.type === 'arp').bypass;
        window.__m1test.save(JSON.stringify(p));
        return nm;
      }, [NAME, arp]);
      const harmId = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'harm').id;
      const retrigOf = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'harm').params.retrig ?? 0;
      const MIN = 14 + 3;                            // (black key 2: the chord button min)
      /** C4 held, then min pressed: E4 and E♭4 in the FM-1's output from 300 ms after the press, for `ms` */
      const heldThenMin = async (tag, ms) => {
        await emu.key(C4, true);
        await emu.elapse(500);
        await emu.key(MIN, true);
        await emu.elapse(300);
        const rec = await emu.record(`retrig-${tag}`);
        await emu.elapse(ms);
        const a = await rec.stop();
        await emu.key(MIN, false);
        await emu.key(C4, false);
        await emu.elapse(600);
        const lv = (n) => toneLevel(a.l, a.rate, hz(n), 0, a.l.length) + toneLevel(a.r, a.rate, hz(n), 0, a.r.length);
        return { e: lv(64), eb: lv(63) };
      };
      const levels = (x) => `E4 ${(x.e * 1000).toFixed(2)}, E♭4 ${(x.eb * 1000).toFixed(2)} (thousandths)`;
      const setRetrig = async (v) => {
        const id = await harmId();
        await page.evaluate(() => window.__sent.splice(0));
        await page.evaluate(([h, x]) => window.__m1test.param(h, 'retrig', x), [id, v]);
        await until(async () => { const s = await T(); return !s.uploadPending && s.status === 'patch on the FM-1'; }, 15000);
        await emu.elapse(600);
        return page.evaluate(() => window.__sent.splice(0).map((x) => x[1]));
      };
      const hex = (sent) => sent.map((c) => c.toString(16)).join(' ');
      for (const arp of [false, true]) {
        const what = arp ? 'with its Arpeggiator, ' : '';
        const ms = arp ? 750 : 500;
        await check(`retrig: Hera 6 ${what}its Harmonizer on (TYPE maj, RETRIG OFF) opens, synced`, await openSynced(await fixture(arp)));
        let x = await heldThenMin(`off${arp ? '-arp' : ''}`, ms);
        await check(`retrig: ${what}OFF: min pressed while C4 is held, C major keeps sounding (E4 over E♭4)`, x.e > 3 * x.eb, levels(x));
        let sent = await setRetrig(1);
        await check(`retrig: ${what}ALL set in the editor under Live: the patch is format 69 now, so it goes again (CHUNK, COMMIT), no PARAM`,
          sent.includes(0x10) && sent.includes(0x11) && !sent.includes(0x20) && (await T()).chip === 'synced', `sent ${hex(sent)}, chip ${(await T()).chip}`);
        x = await heldThenMin(`all${arp ? '-arp' : ''}`, ms);
        await check(`retrig: ${what}ALL: min pressed while C4 is held, C minor at once (E♭4 over E4)`, x.eb > 3 * x.e, levels(x));
        sent = await setRetrig(2);
        await check(`retrig: ${what}DIFF next: a PARAM (the FM-1's copy is format 69 already)`, sent.includes(0x20) && !sent.includes(0x10), `sent ${hex(sent)}`);
        x = await heldThenMin(`diff${arp ? '-arp' : ''}`, ms);
        await check(`retrig: ${what}DIFF: min pressed while C4 is held, C minor at once (E♭4 over E4)`, x.eb > 3 * x.e, levels(x));
      }
      // set on the FM-1: K4 on the Harmonizer's second page
      await check('retrig: the fixture again (RETRIG OFF), synced', await openSynced(await fixture(false)));
      const focused = await page.evaluate(() => window.__m1test.focus('Harmonizer'));
      await emu.elapse(600);
      await emu.turn(ENC.algo, 1);
      const page2 = await until(async () => { const f = (await T()).focus; return f?.page === 1 ? f : null; }, 2000);
      await check('retrig: the editor\'s focus on the Harmonizer, ALGO on the FM-1: its second page (LOCK, SPLIT, INVKEYS, RETRIG)', focused && !!page2,
        JSON.stringify({ editor: (await T()).focus }));
      await emu.turn(ENC.k4, 1);
      await check('retrig: K4 right on the FM-1: the editor follows, RETRIG ALL', !!(await until(async () => (await retrigOf()) === 1, 3000)), `retrig ${await retrigOf()}`);
      const x = await heldThenMin('fm1-all', 500);
      await check('retrig: set on the FM-1: min while C4 is held sounds C minor at once', x.eb > 3 * x.e, levels(x));
      const sent = await setRetrig(0);
      await check('retrig: set on the FM-1, then OFF in the editor: a PARAM, no upload (the FM-1 raised its copy to format 69)',
        sent.includes(0x20) && !sent.includes(0x10) && !sent.includes(0x11) && (await retrigOf()) === 0, `sent ${hex(sent)}`);
      await openSynced('Init');
    },
    // #375: on a computer where no app reads the FM-1's MIDI, every message the FM-1 sends unasked (TRACK_NOW after a
    // step, PARAM_NOW after a knob) found the SysEx ring full and waited 200 ms: entering steps by hand stalled the panel
    // for seconds. The browser always read, so no scenario saw it: here m1emu stops taking the FM-1's packets (the same
    // ota_wire_send path), steps are entered at a hand's pace, and the panel must still close the page at once. Times are
    // emulated ms (the interpreter runs slower than the wall clock).
    async deafHost() {
      if (DEVICE) return console.log('  (skipped: the deaf host is the emulator\'s, m1emu deaf)');
      const n0 = (await T()).loads;
      await check('deaf: the 808 Kit opens', await open('808 Kit'));
      const modern = (await T()).layout.fm1 === 'modern';
      const grid = modern ? 'PATTERN 1:' : 'ALGO track';
      const close = modern ? B.home : B.seq;
      const devicePage = modern ? '808 KIT' : FOOT_HELP;
      const sent = await sentAfter(n0);           // (the upload starts 150 ms after the change; deaf before it ends, it stalls)
      await check('deaf: the editor sent it, synced', !!sent && (await emu.waitOwnPage(6000)), `chip ${(await T()).chip}, ${(await T()).status}`);
      await emu.deaf(true);
      await emu.press(B.seq, 120);
      await check('deaf: SEQ opens the drum grid', (await emu.until(3000, grid)) !== null);
      await emu.wait(300);
      const t0 = await emu.ms();
      for (let i = 0; i < 30; i++) {                // steps 1..16 switched, then 1..14 back: a TRACK_NOW each, nobody taking them
        await emu.press(WHITE[i % 16], 40);
        await emu.wait(60);
      }
      const took = (await emu.ms()) - t0;
      await emu.snap('deaf-steps');
      await emu.press(close, 120);
      const back = await emu.until(3000, devicePage);
      await check('deaf: 30 steps entered with no app reading the FM-1, the panel keeps up', back !== null && back <= 400,
        `${modern ? 'HOME' : 'SEQ'} closed the page ${back === null ? 'not within 3000' : `after ${back}`} emulated ms (a reading host: about 140; the 30 steps took ${took} ms)`);
      await emu.deaf(false);
      await emu.wait(300);
      await emu.press(B.seq, 120);
      await emu.until(3000, grid);
      await emu.wait(300);
      const before = await patchJson();
      await emu.press(WHITE[0], 40);                // a step: its TRACK_NOW reaches the editor again
      const followed = await until(async () => (await patchJson()) !== before, 3000);
      await check('deaf: read again, the editor follows a step entered on the FM-1', !!followed);
      await emu.wait(200);
      await emu.press(WHITE[0], 40);                // (the step back)
      await emu.wait(200);
      await emu.press(close, 120);
      await emu.until(3000, devicePage);
      const n1 = (await T()).loads;
      await open('Init');
      const s = await sentAfter(n1);
      await check('deaf: the editor syncs a patch to the FM-1 again', !!s && (await emu.waitOwnPage(4000)), `chip ${(await T()).chip}, ${(await T()).status}`);
      await check('deaf: no message from the FM-1 went out without its F7 (#378)', emu.cutSysex === 0, `${emu.cutSysex} cut off`);
      await emu.snap('deaf-after');
    },
    // Piano-roll black and white keys play without editing, including black keys beyond the old eight rows.
    async rollBlack() {
      await check('roll keys: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('roll keys: the SEQ page, the track cleared', await seqCleared(), fmt(await trackNotes()));
      for (const key of [0, 1, 17, 20, 22, 25, 26]) {
        const m = await emu.mark();
        await emu.key(14 + key, true);
        await emu.elapse(300);
        const peak = await emu.peak(m);
        await emu.key(14 + key, false);
        await emu.elapse(300);
        await loudCheck(`roll keys: key ${key} plays`, peak, peak > LOUD, `peak ${peak}`);
      }
      await check('roll keys: playing leaves the pattern empty', (await trackNotes()).length === 0);
      await emu.snap('roll-black');
      await emu.tap((await T()).layout.fm1 === 'modern' ? B.home : B.seq, 120);
      await emu.waitOwnPage(3000);
    },
    // #395: ENV chooses a track, REC on TRACKS adds or removes it (LEGACY: SEL). The last one out leaves the keys
    // WIRED, and the SEQ page arms the track it shows. Read from the FM-1's
    // screen, heard through the peak, and seen in the editor: the FM-1 reports its armed set (ARMS_NOW, #191)
    async arming() {
      await check('arming: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await check('arming: a patch loads with nothing armed: the footer names no track', await noneArmed());
      const modern = (await T()).layout.fm1 === 'modern';
      const noKeys = modern ? 'TAKES NO KEYS' : 'NOTHING HERE TAKES KEYS';
      const unreached = modern ? 'NO KEYS REACH IT' : 'NO KEYS REACH THIS DEVICE';
      const drumsArmed = () => modern
        ? emu.waitFor(async () => (await emu.texts()).some(t => /\bARMED DRUMS\b/.test(t)), 3000)
        : emu.waitText('ARM DRUMS', 3000);
      await armFirstTrack();
      await check('arming: the kit arms with its track', modern ? await drumsArmed() : await emu.waitText('808 KIT ARMED', 1500));
      await check('arming: the editor shows the set the FM-1 armed (ARMS_NOW, #191)', !!(await until(async () => (await T()).armed.length > 0, 2000)));
      await emu.elapse(1300);
      // Two past the kit card: the kit's FX drawer Reverb, switched instead of armed (D-947, #1308).
      await emu.turn(ENC.select, 2);
      await check('arming: SELECT walks to the drawer Reverb', await emu.waitText('REVERB', 2000));
      await emu.elapse(300);
      const reverbSel = async () => {
        const off = modern && await emu.text('REVERB OFF');
        await deviceVerb(B.fx);
        if (modern) {
          const switched = await emu.waitFor(async () => await emu.text('REVERB') && await emu.text('REVERB OFF') !== off, 1500);
          return switched && await drumsArmed() ? (off ? 'ON' : 'OFF') : null;
        }
        if (!(await emu.waitText('REVERB O', 1500))) return null;
        return (await emu.text('REVERB OFF')) ? 'OFF' : (await emu.text('REVERB ON')) ? 'ON' : null;
      };
      const was = await reverbSel();
      await emu.elapse(1300);
      const back = await reverbSel();
      await check('arming: switching the drawer Reverb and back leaves the kit armed (D-947)', !!was && !!back && was !== back, `${was} then ${back}`);
      await emu.elapse(1300);
      // past the kit's SC OUT card (D-1242: a top-level card, in the walk off as it is, as every device is) to the Output:
      // neither takes keys
      await emu.turn(ENC.select, 1);
      const scOut = await emu.waitText('SC OUT', 2000);
      await emu.elapse(300);
      await emu.turn(ENC.select, 1);
      if (modern) {
        await check('arming: SELECT reaches shared Main after SC OUT', scOut && await emu.waitText('TEMPO', 2000));
        await emu.turn(ENC.select, 1);
      }
      await check('arming: SELECT walks on past SC OUT to the Output', scOut && await emu.waitText('OUTPUT', 2000));
      await emu.elapse(300);
      if (modern) {
        await omittedDevice(B.scl, 'OUTPUT');
        await check('arming: inspecting the instrument list keeps DRUMS armed', await drumsArmed());
      } else {
        await deviceVerb(B.scl);
        await check('arming: SEL on a device that takes no keys says so', await emu.waitText(noKeys, 1500));
      }
      await emu.turn(ENC.select, modern ? -5 : -4);
      await emu.elapse(1300);
      await emu.tap(B.seq, 120);
      await check('arming: the SEQ page arms the track it shows', modern
        ? await emu.waitText('PATTERN 1:', 3000) && await emu.waitFor(async () => (await emu.texts()).some(t => /\bDRUMS ARMED\b/.test(t)), 1500)
        : await emu.waitText('DRUMS ARM', 3000));
      await emu.tap(modern ? B.home : B.seq, 120);
      await check('arming: back on the device page, the footer names the armed track', (!modern || await emu.waitText('808 KIT', 3000)) && await drumsArmed());
      const m = await emu.mark();                   // armed: black key 1 plays the kick through DRUMS
      await emu.key(BLACK[0], true);
      await emu.elapse(300);
      await emu.key(BLACK[0], false);
      const p = await emu.peak(m);
      await loudCheck('arming: DRUMS armed, black key 1 plays the kick', p, p > LOUD, `peak ${p}`);
      await emu.elapse(1000);
      const trackPage = modern ? 'TRACKS' : 'ENVIRONMENT';
      const toggleTrack = async () => {
        if (!modern) return emu.tap(B.scl);
        await emu.key(B.rec, true);
        await emu.elapse(150);
        await emu.tap(BLACK[0]);
        await emu.key(B.rec, false);
        await emu.elapse(300);
      };
      if (modern) await emu.tap(B.seq, 120);
      await emu.tap(B.env, 120);
      await check(`arming: ENV opens ${trackPage}`, await emu.waitText(trackPage, 3000));
      await toggleTrack();
      await check('arming: disarming the last track leaves the keys wired', modern
        ? await emu.text('TRACKS') && !(await emu.texts()).some(t => /\bARMED DRUMS\b/.test(t))
        : await emu.waitText('KEYS WIRED', 1500));
      await check('arming: the editor shows nothing armed either (#191)', !!(await until(async () => (await T()).armed.length === 0, 2000)));
      await emu.elapse(1300);
      await emu.tap(B.rec);                         // REC is global (#395): it runs here too, nothing armed records
      const recCheck = `arming: REC on ${trackPage} with the keys wired: REC runs, says nothing records, the page stays`;
      if (modern) {
        // Read both lines on the LCD as smoke does. The warning replaces the title and itself contains TRACKS.
        const header = await headerMessage();
        const warned = await emu.waitFor(async () => await emu.text('ARM ON TRACKS:') && await emu.text('HOLD REC'), 1500);
        const title = await emu.waitShows(trackPage, 2500);
        const panel = await page.evaluate(() => window.__m1test.panel().fm1);   // GUIDE_NOW, not the editor's copy
        const state = await T();
        const ok = warned && title && panel?.page === 9 && panel.recording && state.deviceRunning && !state.armed.length;
        await check(recCheck, ok, ok ? '' : `header "${header}", warning ${warned}, title ${title}, page ${panel?.page}, REC ${panel?.recording}, running ${state.deviceRunning}, arms ${state.armed.length}`);
      } else {
        await check(recCheck, await waitMessage('REC: NO TRACK ARMED', 1500) && await emu.waitText(trackPage, 2500));
      }
      await emu.tap(B.play);                        // (PLAY stops it all)
      await emu.elapse(1300);
      await toggleTrack();
      await check('arming: the same gesture arms the track again', modern ? await drumsArmed() : await emu.waitText('808 KIT ARMED', 1500));
      await emu.snap('arming-env');
      await emu.tap(B.env, 120);
      if (modern) await emu.tap(B.home, 120);
      await emu.waitOwnPage(3000);
      // #191 (D-821): the editor's own arming reaches the FM-1 (ARMS, feature bit 20), and the FM-1 plays by it
      const drums = (await until(async () => { const a = (await T()).armed; return a.length ? a : null; }, 2000)) ?? [];
      await page.evaluate(() => window.__m1test.arm([]));
      await check('arming: disarmed in the editor: the FM-1 disarms too, its footer names no track (ARMS, #191)', await noneArmed());
      await emu.elapse(1300);
      await page.evaluate((k) => window.__m1test.arm(k), drums);
      await check('arming: DRUMS armed in the editor: the FM-1 footer shows DRUMS armed (#191)', drums.length > 0 && await drumsArmed(), `editor's set ${drums.join(' ')}`);
      const ka = await emu.mark();
      await emu.key(BLACK[0], true);
      await emu.elapse(300);
      await emu.key(BLACK[0], false);
      const kp = await emu.peak(ka);
      await loudCheck('arming: armed from the editor, black key 1 plays the kick through DRUMS', kp, kp > LOUD, `peak ${kp}`);
      await check('arming: the editor\'s set stays as it set it (the FM-1 sends nothing back)', JSON.stringify((await T()).armed) === JSON.stringify(drums));
      await page.evaluate(() => window.__m1test.arm([]));
      await noneArmed();
      await emu.elapse(1000);
      // an instrument whose keys come through its Arpeggiator alone (Community's Io 4 v1.13: no PATTERN track, the rig shed
      // voices with it; today's factory Io 4 has one, and Vernon 100 has its track since format 51, #667): the keys play
      // it; the Arpeggiator alone takes no keys. (Opened by its Community title since #1532,
      // D-1247: the bare "Io 4" is the factory one)
      await check('arming: Community\'s Io 4 v1.13 opens, synced', await openSynced('Io 4 v1.13'));
      if (modern) {
        await seqWith(B.scl, () => emu.tap(BLACK[0]));
        await check('arming: SEL + black leaves the only destination, Io 4, wired', await noneArmed());
      } else {
        await emu.tap(B.scl);
        await check('arming: SEL on Io 4\'s first page arms it', await emu.waitText('IO 4 ARMED', 1500));
      }
      await emu.elapse(1300);
      const v = await emu.mark();
      await emu.key(WHITE[7], true);
      await emu.elapse(300);
      await emu.key(WHITE[7], false);
      const vp = await emu.peak(v);
      await loudCheck('arming: a white key plays Io 4 through the Arpeggiator', vp, vp > LOUD, `peak ${vp}`);
      await emu.elapse(1000);
      if (!modern) {
        await emu.tap(B.scl);
        await check('arming: SEL again on its page disarms it, the keys WIRED', await emu.waitText('KEYS WIRED', 1500));
      }
      await emu.elapse(1300);
      await emu.turn(ENC.select, -1);               // the device before: the Arpeggiator
      await emu.elapse(300);
      if (modern) await omittedDevice(B.scl, 'ARPEGGIATOR');
      else {
        await deviceVerb(B.scl);
        await check('arming: SEL on the Arpeggiator alone: nothing here takes keys', await emu.waitText(noKeys, 1500));
      }
      await emu.snap('arming-instrument');
      // #215 (D-905): an instrument that no keys cable reaches, marked by the editor in the device extras, says so on SEL
      // (Monolith D: a mono engine, so its Voicing leaves the patch the FM-1 gets) and arms nothing
      await emu.elapse(1300);
      await check('arming: Monolith D with no keys cables opens, synced',
        await openSynced('Monolith D', (n) => page.evaluate((x) => window.__m1test.openUnkeyed(x), n)));
      if (modern) await omittedDevice(B.scl, 'MONOLITH D');
      else {
        await deviceVerb(B.scl);
        await check(`arming: SEL on an instrument no keys cable reaches: ${unreached} (#215)`, await emu.waitText(unreached, 1500));
      }
      await check('arming: nothing armed, in the editor either', await noneArmed());
      await emu.snap('arming-unreached');
      // D-905 / D-818: a poly engine too (Basic Poly keeps its group without its Voicing): SEL on its page and on its
      // environment row says so and arms nothing, so the editor draws no armed keys into it and plays nothing the FM-1 does not
      await emu.elapse(1300);
      await check('arming: Basic Poly with no keys cables opens, synced',
        await openSynced('Basic Poly', (n) => page.evaluate((x) => window.__m1test.openUnkeyed(x), n)));
      await check('arming: its device page is the one in focus', /basic poly/i.test((await T()).focusName), (await T()).focusName);
      if (modern) await omittedDevice(B.scl, 'BASIC POLY');
      else {
        await deviceVerb(B.scl);
        await check(`arming: SEL on a poly engine no keys cable reaches: ${unreached} (D-905)`, await emu.waitText(unreached, 1500));
      }
      await check('arming: the poly engine is not armed, in the editor either', await noneArmed());
      // the editor's ARM dot of an engine no keys reach (D-905): marked no-keys, and a click on it arms nothing
      const dot = await page.evaluate(() => document.querySelector('.arm-dot.no-keys')?.title ?? null);
      await check('arming: the poly engine\'s ARM dot in the editor is marked no-keys', dot !== null, `${dot}`);
      await page.evaluate(() => document.querySelector('.arm-dot.no-keys')?.click());
      await check('arming: a click on that ARM dot arms nothing', !(await until(async () => ((await T()).armed.length > 0 ? true : null), 400)), JSON.stringify((await T()).armed));
      await emu.elapse(1300);
      if (modern) await omittedDevice(B.fx, 'BASIC POLY');
      else {
        await emu.tap(B.env, 120);
        await check('arming: ENV opens the environment on the poly engine\'s row', await emu.waitText('ENVIRONMENT', 3000));
        await emu.tap(B.scl);
        await check(`arming: adding the poly engine as a layer: ${unreached}`, await emu.waitText(unreached, 1500));
      }
      await emu.elapse(600);
      await check('arming: still nothing armed, in the editor either', (await T()).armed.length === 0);
      await emu.snap('arming-unreached-poly');
      if (!modern) await emu.tap(B.env, 120);
      await emu.waitOwnPage(3000);
    },
    // #1518 (D-1554): opening the SEQ page arms the track it shows (D-545), and a chord held then keeps sounding until its
    // keys are let go: Hera 6 as it ships, C4 E4 G4 held on the panel and then from a MIDI keyboard (USB MIDI), SEQ tapped;
    // the chord still sounds on the SEQ page, stops when let go, and a key pressed after that plays through the armed track
    async seqHeldChord() {
      const midi = (msgs) => page.evaluate(async (m) => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) for (const d of m) o.send(d);
      }, msgs);
      const CHORD = [WHITE[4], WHITE[6], WHITE[8]];   // (C4 E4 G4)
      const holds = [
        ['the panel', async (down) => { for (const k of CHORD) await emu.key(k, down); }],
        ['a MIDI keyboard', (down) => midi([60, 64, 67].map((n) => (down ? [0x90, n, 100] : [0x80, n, 0])))],
      ];
      for (const [from, hold] of holds) {
        await check(`seq held chord (${from}): Hera 6 opens, synced`, await openSynced('Hera 6'));
        const modern = (await T()).layout.fm1 === 'modern';
        const panel = () => page.evaluate(() => window.__m1test.panel().fm1);
        await check(`seq held chord (${from}): starts on the device page with nothing armed`,
          await emu.waitOwnPage(3000) && !!(await until(async () => (await panel())?.page === 0 && !(await T()).armed.length, 2000)));
        await emu.elapse(500);
        await hold(true);
        await emu.elapse(800);
        await emu.tap(B.seq, 120);
        await check(`seq held chord (${from}): SEQ opens the first track and arms it while the chord is held`,
          await emu.waitText(stepsHeading(modern), 3000) && !!(await until(async () => {
            const p = await panel();
            return p?.page === 8 && p.track === 0 && !(p.held & (1 << B.seq)) && (await T()).armed.length;
          }, 2000)));
        await emu.elapse(300);
        const m = await emu.mark();
        await emu.elapse(600);
        const p = await emu.peak(m);
        await loudCheck(`seq held chord (${from}): the chord held still sounds on the SEQ page`, p, p > LOUD, `peak ${p}`);
        await hold(false);
        await emu.elapse(2500);
        const q = await emu.mark();
        await emu.elapse(300);
        const r = await emu.peak(q);
        await check(`seq held chord (${from}): let go, it fades (under a quarter of the held peak after 2.5 s)`, r < p / 4, `peak ${r} (held ${p})`);
        const k = await emu.mark();
        await emu.key(C4, true);
        await emu.elapse(400);
        await emu.key(C4, false);
        const kp = await emu.peak(k);
        await loudCheck(`seq held chord (${from}): then a key plays through the armed track`, kp, kp > LOUD, `peak ${kp}`);
        await emu.tap(modern ? B.home : B.seq, 120);
        await emu.elapse(2000);
      }
    },

    // #721 (the owner, 2026-11-07: "let's raise the module cap to fit the canvas"): a patch of more than 64 modules plays on
    // the FM-1, and arming reaches past module 63 both ways: Silver Box with 64 silent VCAs before its modules (85 in all),
    // Arming on the FM-1 reaches the editor (ARMS_NOW's four words), the editor's own arming reaches the FM-1
    // (ARMS's four words, feature bit 21) and a white key plays the instrument through it
    async armWide() {
      await check('arm wide: Silver Box with 64 modules before its own opens, synced',
        await openSynced('Silver Box', (n) => page.evaluate((x) => window.__m1test.openPadded(x, 64), n)));
      const mods = await page.evaluate(() => window.__m1test.deviceModules());
      await check('arm wide: the FM-1 plays a patch of more than 64 modules', mods > 64, `${mods} modules`);
      await emu.elapse(1300);
      const modern = (await T()).layout.fm1 === 'modern';
      const armShown = () => emu.waitFor(async () => (await emu.texts()).some(t => /^(EDITED )?ARMED PATTERN$/.test(t)), 3000);
      await armFirstTrack();
      await check('arm wide: the FM-1 arms the instrument past module 63', modern ? await armShown() : await emu.waitText('ARMED', 1500));
      const armed = (await until(async () => { const a = (await T()).armed; return a.length ? a : null; }, 2000)) ?? [];
      await check('arm wide: the editor shows what the FM-1 armed (ARMS_NOW past module 63)', armed.length > 0, armed.join(' '));
      await emu.elapse(1300);
      await page.evaluate(() => window.__m1test.arm([]));
      await check('arm wide: disarmed in the editor: the FM-1 disarms too, its footer names no track', await noneArmed());
      await emu.elapse(1300);
      await page.evaluate((k) => window.__m1test.arm(k), armed);
      await check('arm wide: armed in the editor: the FM-1 footer shows the same arm', armed.length > 0 && (modern ? await armShown() : await emu.waitText('ARM ', 3000)));
      const m = await emu.mark();
      await emu.key(WHITE[7], true);
      await emu.elapse(300);
      await emu.key(WHITE[7], false);
      const pk = await emu.peak(m);
      await loudCheck('arm wide: armed past module 63, a white key plays the instrument', pk, pk > LOUD, `peak ${pk}`);
      await check('arm wide: the editor\'s set stays as it set it', JSON.stringify((await T()).armed) === JSON.stringify(armed));
      await page.evaluate(() => window.__m1test.arm([]));
      await noneArmed();
      await emu.elapse(1000);
    },
    // #504: under Live a SELECT or ALGO turn on the FM-1 reaches the editor twice, as FOCUS_NOW and as the mirror's MIDI;
    // the editor's focus must end on the FM-1's device and page, never one further
    async focusTurns() {
      await check('focus turns: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const ready = await focusKit();
      const where = async () => {
        const x = await T();
        const mirror = await page.evaluate(() => window.__m1test.emu());
        return `editor ${x.focusName} page ${x.focus?.page}, mirror ${mirror.device}/${mirror.page}`;
      };
      await check('focus turns: the FM-1 shows the pages the editor focuses (Drive, then the 808 kit page 0)', ready, ready ? '' : await where());
      const at = (x) => `${x.focus?.device}/${x.focus?.page}`;
      /** the editor's focus once it has left `from` and stayed on one page for 700 emulated ms (a second move, #504,
       *  comes within that: the mirror's replay of the turn), or the last one read after 3 s (times SLACK) without */
      const settled = async (from) => {
        const end = (await emu.now()) + 3000 * SLACK;
        let x = await T(), since = await emu.now();
        for (;;) {
          await emu.elapse(100);
          const y = await T(), now = await emu.now();
          if (at(y) !== at(x)) [x, since] = [y, now];
          else if (at(x) !== from && now - since >= 700) return { x, ok: true };
          if (now >= end) return { x: y, ok: false };
        }
      };
      let k = 0;
      for (const [enc, n] of [[ENC.select, 1], [ENC.select, 1], [ENC.algo, 1], [ENC.select, -1], [ENC.algo, -1], [ENC.select, 1]]) {
        const from = at(await T());
        await emu.turn(enc, n);
        const s = await settled(from);
        const ok = s.ok && !!s.x.focusName && (await emu.text(s.x.focusName.toUpperCase().slice(0, 8)));
        await emu.snap(`focus-turn-${k++}`);
        await check(`focus turns: ${enc === ENC.select ? 'SELECT' : 'ALGO'} ${n > 0 ? '+1' : '-1'}: the editor shows the FM-1's device`, ok,
          `${await where()}${s.ok ? '' : `, not settled off ${from}`}`);
      }
    },
    // #1762 (D-1472, D-1469): Cassia 1's card has 37 pages and the FM-1 gets the first 32. From the card's first page (VOICE)
    // ALGO -1 wraps to the last page the FM-1 holds: page 32, line 2's DCA envelope's last page (DCA2: sus, end, dca kf2,
    // vel dca2), and the editor follows to it. ALGO +1 from there wraps back to VOICE, so the device has exactly 32 pages
    async cassiaPages() {
      await check('cassia pages: Cassia 1 opens, synced', await openSynced('Cassia 1'));
      const where = async () => JSON.stringify({ editor: (await T()).focus, mirror: await page.evaluate(() => window.__m1test.emu()) });
      const on = (n) => until(async () => { const x = await T(); return x.focusName === 'Cassia 1' && x.focus?.page === n ? x : null; }, 3000);
      const first = (await page.evaluate(() => window.__m1test.focus('Cassia 1'))) && (await emu.waitText('VOICE', 3000));
      await check('cassia pages: the editor\'s focus on Cassia 1: the FM-1 shows its first page, VOICE', first, first ? '' : await where());
      await emu.elapse(600);
      await emu.turn(ENC.algo, -1);
      const last = (await emu.waitText('DCA2', 3000)) && !!(await on(31));
      await emu.snap('cassia-last-page');
      await check('cassia pages: ALGO -1 from VOICE: the last page is page 32, DCA2, and the editor follows to it', last, last ? '' : await where());
      await emu.elapse(600);
      await emu.turn(ENC.algo, 1);
      const back = (await emu.waitText('VOICE', 3000)) && !!(await on(0));
      await check('cassia pages: ALGO +1 from page 32 wraps back to VOICE: the FM-1 holds 32 pages of Cassia 1', back, back ? '' : await where());
    },
    // #1124 (D-635, D-1055): the 909 Kit's hihat LEVEL also sets the open hat's level VCA, which sits in the sibling open
    // hat card. A K knob turn on the FM-1 moves both in the editor, and a card preset from the FM-1 sets both again
    async hats909() {
      await check('909 hats: the 909 Kit opens, synced', await openSynced('909 Kit'));
      const row = JSON.parse(await patchJson()).assemblies.find((a) => a.name === '909 kit').params.find((r) => r.head === 'hihat');
      await check('909 hats: the hihat LEVEL row sets a second level VCA', row?.label === 'level' && row.also?.length === 1, JSON.stringify(row));
      const gains = async () => { const p = JSON.parse(await patchJson()); return [row.module, row.also[0].module].map((id) => p.modules.find((m) => m.id === id).params.gain); };
      // the hihat page, ALGO a page at a time from the card's first (its name in the header: the rows' big labels are
      // not in the emulator's text font)
      let found = await emu.text('HIHAT');
      for (let n = 0; n < 12 && !found; n++) {
        await emu.turn(ENC.algo, 1);
        found = await emu.waitText('HIHAT', 1000);
      }
      await check('909 hats: ALGO reaches the hihat page', found, JSON.stringify({ editor: (await T()).focus, mirror: await page.evaluate(() => window.__m1test.emu()) }));
      const before = await gains();
      let moved = null;
      for (let k = ENC.k1; k <= ENC.k4 && !moved; k++) {
        await emu.turn(k, -10);
        moved = await until(async () => { const g = await gains(); return g[0] < before[0] ? g : null; }, 1500);
      }
      await emu.snap('hats-909');
      await check('909 hats: turning hihat LEVEL down on the FM-1 moves the closed and the open hat, to the same value',
        !!moved && moved[1] === moved[0], `before ${before}, after ${moved ?? (await gains())}`);
      await emu.elapse(800);
      await emu.turn(ENC.preset, 1);
      const back = await until(async () => { const g = await gains(); return g[0] === 1 && g[1] === 1 ? g : null; }, 3000);
      await check('909 hats: the next card preset from the FM-1 sets both levels back to 1', !!back, `${await gains()}`);
      await emu.elapse(1200);
    },
    // #1202 K1 (D-944): a row a cable's macro range sets does not turn on the FM-1; the bar says SET BY and the source.
    // Init, its filter `ranged` with an LFO `wobble` into p1 and a range of p1 on the cutoff (__m1test.openRanged)
    async setBy() {
      const opened = await openSynced('Init', (n) => page.evaluate((x) => window.__m1test.openRanged(x, 'filter', 'cutoff'), n));
      await check('set by: Init opens with its filter\'s cutoff set by a ranged LFO, synced', opened);
      const cutoff = async () => JSON.parse(await patchJson()).modules.find((m) => m.name === 'ranged')?.params.cutoff;
      const was = await cutoff();
      let found = await emu.text('RANGED');         // (SELECT a device at a time, its name in the header)
      for (let n = 0; n < 12 && !found; n++) {
        await emu.turn(ENC.select, 1);
        found = await emu.waitText('RANGED', 1000);
      }
      await check('set by: SELECT reaches the filter `ranged`, its CUTOFF row on K1', found && (await emu.waitText('CUTOFF', 2000)));
      await emu.turn(ENC.k1, 5);
      await check('set by: K1 on the cutoff row: the bar says SET BY WOBBLE', await emu.waitText('SET BY WOBBLE', 1500));
      await emu.snap('set-by');
      await emu.elapse(600);
      await check('set by: the cutoff stays where it was, in the editor too', (await cutoff()) === was, `cutoff ${was} -> ${await cutoff()}`);
      await emu.elapse(1200);
    },
    // D-1053 amended (Q11): the 808 Kit's VELOCITY row, turned up on the FM-1, plays a key at the default velocity (100, an
    // armed track's) at 100 / 127 of what it played at 0
    async velocity808() {
      await check('808 velocity: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const rows808 = JSON.parse(await patchJson()).assemblies.find((a) => a.name === '808 kit').params;
      const row = rows808[rows808.findIndex((r) => r.head === 'pattern') - 1];   // (the last sound row, before the pattern section, D-1062)
      await check('808 velocity: the card\'s last sound row is VELOCITY, a Macro at 0', row?.label === 'velocity', JSON.stringify(row));
      const value = async () => JSON.parse(await patchJson()).modules.find((m) => m.id === row.module).params.value;
      await armFirstTrack();
      await check('808 velocity: the kit arms with DRUMS', (await T()).layout.fm1 === 'modern'
        ? await emu.waitFor(async () => (await emu.texts()).some(t => /\bARMED DRUMS\b/.test(t)), 1500)
        : await emu.waitText('808 KIT ARMED', 1500));
      await emu.elapse(1300);
      const kick = async () => {
        const m = await emu.mark();
        await emu.key(BLACK[5], true);              // (the tom: a struck resonator peaks the same every hit; the kick's free-running
                                                     // oscillator peaks wherever its phase is, up to 15 % apart)
        await emu.elapse(300);
        await emu.key(BLACK[5], false);
        const p = await emu.peak(m);
        await emu.elapse(1200);
        return p;
      };
      const at0 = await kick();
      await loudCheck('808 velocity: at 0 the low tom plays', at0, at0 > LOUD, `peak ${at0}`);
      // the VELOCITY page, the card's 14th, ALGO a page at a time (its name in the header, as the hihat page in hats909)
      let found = await emu.text('VELOCITY');
      for (let n = 0; n < 16 && !found; n++) {
        await emu.turn(ENC.algo, 1);
        found = await emu.waitText('VELOCITY', 1000);
      }
      await check('808 velocity: ALGO reaches the VELOCITY page', found);
      await emu.turn(ENC.k1, 120);
      const full = await until(async () => ((await value()) === 1 ? 1 : null), 3000);
      await check('808 velocity: K1 turns VELOCITY to 1, the editor follows', full === 1, `value ${await value()}`);
      await emu.elapse(800);
      const at1 = await kick();
      await emu.snap('velocity-808');
      await check('808 velocity: at 1 the same key plays at 100 / 127 of its level at 0', Math.abs(at1 / at0 - 100 / 127) < 0.05, `peak ${at0} -> ${at1} (${(at1 / at0).toFixed(3)})`);
      await emu.turn(ENC.k1, -120);
      await check('808 velocity: back to 0', !!(await until(async () => ((await value()) === 0 ? 1 : null), 3000)), `value ${await value()}`);
      await emu.elapse(800);
    },
    // D-1055 amended (#1158 option 2): the 909 Kit's VELOCITY row, as the 808 Kit's in velocity808
    async velocity909() {
      await check('909 velocity: the 909 Kit opens, synced', await openSynced('909 Kit'));
      const rows909 = JSON.parse(await patchJson()).assemblies.find((a) => a.name === '909 kit').params;
      const row = rows909[rows909.findIndex((r) => r.head === 'pattern') - 1];   // (the last sound row, before the pattern section, D-1062)
      await check('909 velocity: the card\'s last sound row is VELOCITY, a Macro at 0', row?.label === 'velocity', JSON.stringify(row));
      const value = async () => JSON.parse(await patchJson()).modules.find((m) => m.id === row.module).params.value;
      await armFirstTrack();
      await check('909 velocity: the kit arms with DRUMS', (await T()).layout.fm1 === 'modern'
        ? await emu.waitFor(async () => (await emu.texts()).some(t => /\bARMED DRUMS\b/.test(t)), 1500)
        : await emu.waitText('909 KIT ARMED', 1500));
      await emu.elapse(1300);
      const kick = async () => {
        const m = await emu.mark();
        await emu.key(BLACK[0], true);
        await emu.elapse(300);
        await emu.key(BLACK[0], false);
        const p = await emu.peak(m);
        await emu.elapse(1200);
        return p;
      };
      const at0 = await kick();
      await loudCheck('909 velocity: at 0 the kick plays', at0, at0 > LOUD, `peak ${at0}`);
      // the VELOCITY page, the card's last, ALGO a page at a time
      let found = await emu.text('VELOCITY');
      for (let n = 0; n < 16 && !found; n++) {
        await emu.turn(ENC.algo, 1);
        found = await emu.waitText('VELOCITY', 1000);
      }
      await check('909 velocity: ALGO reaches the VELOCITY page', found);
      await emu.turn(ENC.k1, 120);
      const full = await until(async () => ((await value()) === 1 ? 1 : null), 3000);
      await check('909 velocity: K1 turns VELOCITY to 1, the editor follows', full === 1, `value ${await value()}`);
      await emu.elapse(800);
      const at1 = await kick();
      await emu.snap('velocity-909');
      await check('909 velocity: at 1 the same key plays at 100 / 127 of its level at 0', Math.abs(at1 / at0 - 100 / 127) < 0.05, `peak ${at0} -> ${at1} (${(at1 / at0).toFixed(3)})`);
      await emu.turn(ENC.k1, -120);
      await check('909 velocity: back to 0', !!(await until(async () => ((await value()) === 0 ? 1 : null), 3000)), `value ${await value()}`);
      await emu.elapse(800);
    },
    // #2131: a turn on the armed 808 Kit records motion without changing the row's usual value.
    async liveLock() {
      await check('live lock: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const drums = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps');
      const before = JSON.parse(await patchJson());
      await startKitTake('live lock');
      let said = false;
      for (let i = 0; i < 10; i++) {                // (a slow sweep: a click every 100 ms, inside LREC_MS)
        await emu.turn(ENC.k1, 1);
        said ||= await emu.text('LOCK ');
        await emu.elapse(100);
      }
      await check('live lock: K1 while REC records says LOCK and its value', said);
      const locks = await until(async () => { const d = await drums(); return d?.locks?.length >= 2 ? d.locks : null; }, 4000);
      await check('live lock: the editor gets a connected sweep with an endpoint (LOCKS_NOW)',
        locks?.some((l) => l.motion & 8) && locks.some((l) => l.motion !== undefined && !(l.motion & 8)),
        JSON.stringify((await drums())?.locks ?? []));
      const after = JSON.parse(await patchJson());
      const kept = [...new Set((locks ?? []).map((l) => l.module))].every((id) =>
        JSON.stringify(after.modules.find((m) => m.id === id)?.params) === JSON.stringify(before.modules.find((m) => m.id === id)?.params));
      await check('live lock: the locked row keeps its own value', !!locks && kept);
      await emu.tap(B.rec);
      await emu.tap(B.play);
      await emu.elapse(500);
    },
    // Erase on the same row for more than a whole pass so both ends of even a two-point sweep are removed.
    async liveLockErase() {
      await check('live erase: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const drums = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps');
      const P = () => page.evaluate(() => window.__m1test.panel());
      await startKitTake('live erase');
      for (let i = 0; i < 16; i++) {
        await emu.turn(ENC.k1, 1);
        await emu.elapse(100);
      }
      const n0 = await until(async () => { const d = await drums(); return d?.locks?.some((l) => l.motion & 8) ? d.locks.length : null; }, 4000);
      await check('live erase: a sweep left motion to erase', n0 >= 2, `${n0} points`);
      await emu.elapse(400);
      const modern = (await T()).layout.fm1 === 'modern';
      const erase = modern ? B.lfo : B.seq;
      await emu.key(erase, true);
      await emu.elapse(100);
      if (modern) await check('live erase: the device warns before the first turn', await emu.waitText('ERASE?', 1200));
      let said = false;
      for (let i = 0; i < 32; i++) {
        if (!modern || i === 0) await emu.turn(ENC.k1, 1);
        said ||= modern ? await emu.text('HOLD LFO') && await emu.text('LEVEL ') && await emu.text('/16')
          : await emu.text('ERASE LEVEL LOCKS');
        await emu.elapse(100);
      }
      await emu.key(erase, false);
      await emu.elapse(300);
      await check('live erase: modifier + K1 names the erased LEVEL row', said);
      if (modern) await check('live erase: release reports the completed loop and motion removed',
        await emu.text('16/16') && await emu.text('CUT MOTION'));
      const erased = await until(async () => !(await drums())?.locks?.length, 4000);
      await check('live erase: the editor loses the whole sweep (LOCKS_NOW)', n0 >= 2 && !!erased, `${n0} -> ${(await drums())?.locks?.length ?? 0}`);
      const p = await until(async () => { const x = await P(); return x.fm1 ? x : null; }, 1500);
      await check('live erase: releasing the modifier kept the device page', p?.fm1?.page === 0, `page ${p?.fm1?.page}`);
      if (modern) {
        await emu.tap(B.seq);
        await emu.key(B.home, true);
        await emu.elapse(750);
        for (let i = 0; i < 6; i++) {
          await emu.turn(ENC.k1, -1);
          await emu.elapse(100);
        }
        await emu.elapse(400);
        const recorded = await until(async () => (await drums())?.locks?.some((l) => l.motion & 8), 4000);
        await check('live erase: HOME records a new sweep from the grid', !!recorded);
        await emu.key(B.lfo, true);
        await check('live erase: HOME + LFO warns before the first turn', await emu.waitShows('ERASE?', 1200) && !(await emu.shows('ERASE')));
        await emu.turn(ENC.k1, 1);
        await check('live erase: HOME shows the erasing LEVEL knob and hold progress',
          await emu.waitShows('ERASE', 1200) && await emu.text('LEVEL ') && await emu.text('HOLD LFO') && await emu.text('/16'));
        await emu.elapse(3200);
        await emu.key(B.lfo, false);
        await emu.elapse(300);
        await check('live erase: LFO up under HOME confirms just the motion removed',
          await emu.text('16/16') && await emu.text('CUT MOTION'));
        const cleared = await until(async () => !(await drums())?.locks?.length, 4000);
        // The receipt occupies the page title for 1.5 seconds, not the LEVEL value.
        await check('live erase: LFO up keeps the instrument and the editor loses its sweep',
          !!cleared && await emu.text('808 KIT') && !(await emu.text('ERASE')) && await emu.waitText('ACCENT', 2000));
        await emu.key(B.home, false);
        await emu.elapse(300);
        const grid = (await P()).fm1;
        await check('live erase: HOME up returns to STEPS', grid?.page === 8 && grid.recording
          && await emu.text('PATTERN') && !(await emu.text('ACCENT')));
      }
      await emu.tap(B.rec);
      await emu.tap(B.play);
      await emu.elapse(500);
    },
    // #432: a device set to no preset (a patch just opened) stands on the entry whose values it has: Silver Box's engine
    // opens on Init's, so the first PRESET turn right loads the preset after Init, not Init again. It must open on that
    // engine whatever the scenarios before left in focus (#496)
    async devicePreset() {
      // #496: the editor's focus on Main, as a SELECT on the FM-1 can leave it (Main is m1 in every patch). Opened, a patch
      // still starts on its own device (D-217): before, the editor kept the last patch's focus and sent the FM-1 to Main
      const onMain = await page.evaluate(() => window.__m1test.focus('Main'));
      await check('device preset: the editor\'s focus on Main, the FM-1 follows it there', onMain && (await emu.waitText('TEMPO', 3000)));
      await check('device preset: Silver Box opens, synced', await openSynced('Silver Box'));
      await emu.elapse(300);
      await check('device preset: it opens on its own device, not on Main where the last patch was (#496)',
        (await emu.waitText('SILVER BOX', 2000)) && !(await emu.text('TEMPO')), `the editor's focus ${JSON.stringify((await T()).focus)}`);
      const before = await patchJson();
      const factory = await factoryPresets('Silver Box');
      const next = factory[factory.findIndex((x) => x.name === 'Init') + 1]?.name.toUpperCase();
      await emu.turn(ENC.preset, 1);
      await check(`device preset: the first PRESET turn right on a fresh engine loads ${next}, not INIT (#432)`, !!next && (await emu.waitText(`PRESET ${next}`, 2000)));
      await emu.snap('device-preset');
      // (the values reach the editor as PARAM_NOW; the name stays in the FM-1's copy until the patch comes back)
      await check('device preset: its values change in the editor too (Init would change none)', !!(await until(async () => (await patchJson()) !== before, 3000)));
      await emu.elapse(1200);
      await check('device preset: Silver Box opens again, synced', await openSynced('Silver Box'));
      await emu.turn(ENC.preset, -1);
      // (the last of its list, the editor's last factory one, in the emulator; the rig may hold user presets after it)
      const last = DEVICE ? 'PRESET ' : `PRESET ${factory.at(-1)?.name.toUpperCase()}`;
      const shown = await emu.waitText(last, 2000);
      await check('device preset: the first PRESET turn left loads the last of its list, not INIT', shown && !(await emu.text('PRESET INIT')));
      await emu.elapse(1200);
    },
    // 1.36 (owner 2026-12-04): FACTORY RESET empties the user preset store. A Silver Box preset stored on the FM-1 (it sorts
    // after the factory ones: PRESET left loads it), then GLO > SYSTEM > UPDATE > FACTORY RESET by its hold: PRESETS lists none, and
    // PRESET left on Silver Box loads the last factory preset again (the factory region's presets stay)
    async factoryResetPresets() {
      const NAME = 'ZZ RESET';
      await check('factory reset presets: Silver Box opens, synced', await openSynced('Silver Box'));
      const factory = await factoryPresets('Silver Box');
      // (from the second factory preset: one with Init's values would match the device as it opens, and the first turn
      // left would then step past it)
      const n = await page.evaluate(([f, nm]) => window.__m1test.presetOnFm1('Silver Box', f, nm), [factory[1]?.name, NAME]);
      const before = await page.evaluate(() => window.__m1test.presets()).catch(() => null);
      await check('factory reset presets: a user preset stored, PRESETS lists it', n > 0 && !!before?.some((p) => p.name === NAME), JSON.stringify(before?.map((p) => p.name)));
      await check('factory reset presets: Silver Box opens again, synced (the FM-1 reads its list at the load)', await openSynced('Silver Box'));
      await emu.turn(ENC.preset, -1);
      const userShown = await emu.waitText(`PRESET ${NAME}`, 2000);
      await emu.snap('factory-reset-presets-before');
      await check('factory reset presets: before the reset, PRESET left loads it (the last of the list)', userShown, 'factory-reset-presets-before.png');
      await emu.elapse(1200);
      const tab = await menuTo('FACTORY RESET');
      await check('factory reset presets: GLO > SYSTEM > UPDATE', tab);
      if (!tab) return;
      await emu.turn(ENC.k2, 1);
      await check('factory reset presets: K2 right arms FACTORY RESET (the bar says ERASE ALL)', await emu.waitText('ERASE ALL', 2000));
      await emu.press(B.glo, 2300);                     // (the reset runs at 2 s, the hold still down: WRITING THE FACTORY BANK)
      await emu.elapse(5000);
      if (await emu.text('FACTORY RESET')) await menuClose();  // (the reset leaves the menu open; its footer reads the help hint too)
      await check('factory reset presets: back on a device page', !(await emu.text('FACTORY RESET')) && await emu.home(10));
      const after = await until(async () => page.evaluate(() => window.__m1test.presets()).catch(() => null), 5000);
      await check('factory reset presets: PRESETS lists none', !!after && after.length === 0, JSON.stringify(after?.map((p) => p.name)));
      await check('factory reset presets: Silver Box opens again, synced', await openSynced('Silver Box'));
      await emu.turn(ENC.preset, -1);
      const lastShown = await emu.waitText(`PRESET ${factory.at(-1)?.name.toUpperCase()}`, 2000);
      await emu.snap('factory-reset-presets-after');
      await check('factory reset presets: PRESET left loads the last factory preset (none of the user\'s left)',
        lastShown && !(await emu.text(`PRESET ${NAME}`)), `want PRESET ${factory.at(-1)?.name.toUpperCase()}: factory-reset-presets-after.png`);
      await emu.elapse(1200);
    },
    // #1545 (Q7, D-1695, D-1696): a note held through PRESET turns on Silver Box's device page, the output recorded and its
    // peak read in 5 ms windows slid a sample at a time (heardAround). A turn whose preset changes a stepped row (a wave, a
    // mode) dips the sound (12 ms down, 12 up: a window under half the sound around it) and no window is louder than the
    // sound before and after it (no click); a turn that changes only continuous rows glides, with no dip
    async presetSmooth() {
      await check('preset smooth: Silver Box opens, synced', await openSynced('Silver Box'));
      await emu.elapse(300);
      // what each turn right from a fresh engine changes (its first turn loads the entry after the one it matches, #432):
      // 'stepped', 'glide', or 'none', from the editor's copies of the factory presets applied in turn
      const kinds = await page.evaluate(async () => {
        const { presetsOf, applyPreset } = await import('/src/device-presets.ts');
        const { presetStepped } = await import('/src/patch.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = JSON.parse(window.__m1test.patchJson()), a = (p.assemblies ?? []).find((x) => x?.label === 'Silver Box');
        const list = a ? presetsOf(p, a).filter((x) => x.factory) : [];
        const at = (pr) => { const q = structuredClone(p); applyPreset(q, (q.assemblies ?? []).find((x) => x?.id === a.id), pr); return q; };
        const start = Math.max(0, list.findIndex((x) => x.name === 'Init'));
        const out = [];
        for (let k = start; k + 1 < list.length && out.length < 8; k++) {
          const x = at(list[k]), y = at(list[k + 1]);
          let kind = 'none';
          for (const m of y.modules) {
            const o = x.modules.find((n) => n.id === m.id);
            for (const pd of DEFS[m.type]?.params ?? []) {
              if ((o?.params[pd.name] ?? pd.default) === (m.params[pd.name] ?? pd.default)) continue;
              if (presetStepped(pd)) kind = 'stepped';
              else if (kind === 'none') kind = 'glide';
            }
          }
          out.push(kind);
        }
        return out;
      });
      const want = { stepped: kinds.indexOf('stepped'), glide: kinds.indexOf('glide') };
      await check('preset smooth: Silver Box has a turn that changes a stepped row and one that changes only continuous rows', want.stepped >= 0 && want.glide >= 0, kinds.join(' '));
      await emu.key(C4, true);
      try {
        await emu.elapse(400);
        for (let i = 0; i <= Math.max(want.stepped, want.glide); i++) {
          // 30 ms before the turn, 50 across it, 150 on, 30 after
          const h = await heardAround(`preset-smooth-${i}`, 30, 230, () => emu.turn(ENC.preset, 1));
          const before = h.peak(-30, 0), after = h.peak(200, 230), low = h.low(0, 50), high = h.peak(0, 50);
          // (a click is a step from one sample to the next, not a level: the new preset's own swell, up to 1.25 times its
          // settled level, is not one. Against the same measure in the settled sound before the turn and after it, 50 to 80 ms
          // and 200 to 230 ms on, the glide's 29 ms and the dip's 23 over by then. A load across the glide and the dip steps
          // up to 2.8 times the settled sound's; the stepped turn without them, 6.4 times)
          const steady = h.low(-30, 0), settled = Math.max(h.jump(-30, 0), h.jump(50, 80), h.jump(200, 230)), step = h.jump(0, 50);
          const detail = `before ${before} (lowest ${steady}), across ${low} (at ${h.lowAt(0, 50)} ms)..${high}, after ${after} (lowest ${h.low(200, 230)}); largest sample step across ${step}, settled ${settled}`;
          if (i === want.stepped) {
            // (against the sound before it, its lowest window: its Chorus and Delay drawer keep ringing through the dip,
            // D-1695, so it reaches a fifth to two fifths of it; without the dip, the lowest window stays above 0.9 of it)
            await check('preset smooth: a stepped row\'s change dips the sound under 0.6 of the sound before it', low < 0.6 * steady, detail);
            await check('preset smooth: and no sample step is 4 times the settled sound\'s (no click)', step <= settled * 4 + 64, detail);
          }
          if (i === want.glide) {
            await check('preset smooth: only continuous rows changed: no dip, the sound glides', low >= 0.6 * Math.min(h.low(-30, 0), h.low(200, 230)), detail);
            await check('preset smooth: and no sample step is 4 times the settled sound\'s (no click)', step <= settled * 4 + 64, detail);
          }
        }
      } finally {
        await emu.key(C4, false);
        await emu.elapse(1200);
      }
    },
    // #1545 (D-1697): under Live, the editor's preset chip steps Silver Box through its presets, a note held through each
    // step. Each step goes as one PRESET_LIVE, its drawer's effect switches inside it, and never as an upload: the held note
    // keeps sounding (an upload starts the engine again and cuts it), and stepped rows' changes dip it, as presetSmooth's
    // turns. (Silver Box's note decays to its drawer's tails within a second, and there a dip before the drawer hardly
    // shows: each step gets a note of its own, 300 ms old. The PRESET_LIVE frames reach the emulator 40 to 90 emulated ms
    // after the click, so the dip is looked for in the 200 ms after it. Its presets also switch a Delay or Reverb on or off
    // in the same step, and a Delay switched off rings out through the dip, D-1100: not every stepped step shows its dip,
    // so the check asks that most do)
    async presetLive() {
      await check('preset live: Silver Box opens, synced', await openSynced('Silver Box'));
      await emu.elapse(300);
      const next = page.locator('button[title="Next preset"]').first();
      const start = await T();
      let stepped = 0, dipped = 0, switched = 0;
      for (let i = 1; i <= 6; i++) {
        const was = await page.evaluate(() => window.__m1test.patchJson());
        await emu.key(C4, true);
        let h;
        try {
          await emu.elapse(270);
          // 30 ms before the click, 230 after it
          h = await heardAround(`preset-live-${i}`, 30, 230, () => next.click());
        } finally {
          await emu.key(C4, false);
        }
        const before = h.peak(-30, 0), steady = h.low(-30, 0), low = h.low(0, 200), back = h.low(200, 230);
        // what the step changed: 'stepped' (a stepped row), 'glide' (continuous rows only) or 'none', and its effect switches
        const step = await page.evaluate(async (was) => {
          const { presetStepped } = await import('/src/patch.ts');
          const { DEFS } = await import('/src/modules.ts');
          const x = JSON.parse(was), y = JSON.parse(window.__m1test.patchJson());
          let kind = 'none', switches = 0;
          const named = [];   // (the stepped rows and the switches, for the detail)
          for (const m of y.modules) {
            const o = x.modules.find((n) => n.id === m.id);
            if (!!o?.bypass !== !!m.bypass) { switches++; named.push(`${m.type} ${m.id} ${m.bypass ? 'off' : 'on'}`); }
            for (const pd of DEFS[m.type]?.params ?? []) {
              if ((o?.params[pd.name] ?? pd.default) === (m.params[pd.name] ?? pd.default)) continue;
              if (presetStepped(pd)) { kind = 'stepped'; named.push(`${m.type} ${m.id} ${pd.name}`); }
              else if (kind === 'none') kind = 'glide';
            }
          }
          return { kind, switches, named: named.join(', ') };
        }, was);
        const s = await T();
        const dip = low < 0.6 * steady;
        const detail = `${step.kind}${step.kind === 'stepped' ? (dip ? ', dipped' : ', no dip heard') : ''}, ${step.switches} effect switches (${step.named}); PRESET_LIVE ${s.presetLives - start.presetLives}, uploads ${s.uploads - start.uploads}${s.uploadPending ? ' (one pending)' : ''}; before ${before} (lowest ${steady}), lowest ${low} at ${h.lowAt(0, 200)} ms, after ${h.peak(200, 230)}`;
        await check(`preset live: step ${i} went as one PRESET_LIVE, no upload`, s.presetLives - start.presetLives === i && s.uploads === start.uploads && !s.uploadPending, detail);
        // (an upload stops the engine: silence; a preset of a short decay may fall to a tenth of the sound before it itself.
        // Judged after the dip, 200 to 230 ms: a stepped step dips the instrument's output to a silent bottom by design,
        // D-1696, so across the dip only the drawer's tails are left: step 3's lowest window read 0.03 to 0.07 of the sound
        // before it from run to run, as the PRESET_LIVE's arrival moved)
        await check(`preset live: step ${i}: the held note keeps sounding (after the dip, no window under 0.03 of the sound before it)`, back >= 0.03 * before, `${detail}; lowest after the dip ${back}`);
        if (step.kind === 'stepped') {
          stepped++;
          if (dip) dipped++;
        }
        if (step.switches) switched++;
        await emu.elapse(600);
      }
      await check('preset live: the steps changed stepped rows and switched effects', stepped > 0 && switched > 0, `${stepped} stepped, ${switched} with effect switches`);
      await check('preset live: most stepped steps dip the sound under 0.6 of the sound before it', 2 * dipped > stepped, `${dipped} of ${stepped}`);
      await emu.elapse(600);
    },
    // #1214 (the FX drawer, 1.26.3): the shipped 1.14 Oracle V master FX bus becomes its FX drawer when the editor opens
    // it (validatePatch). Today's Oracle V already has a drawer: adding a bus would stack two racks. On the FM-1 FX opens the
    // drawer's first effect and SELECT walks its effects in chain order (devices right after the instrument); a patch with
    // no FX rack and FX set to Nothing says NO FX IN THE RACK
    async fxDrawer() {
      const shown = (name) => emu.waitText(name.toUpperCase().slice(0, 10), 2000);
      const legacy = JSON.parse(readFileSync(join(ROOT, 'web/src/cpu-survey-factory-1.14.json'), 'utf8')).patches['Oracle V'];
      legacy.name = 'T1214 ORACLE BUS';
      await page.evaluate((json) => window.__m1test.save(json), JSON.stringify(legacy));
      await check('fx drawer: Oracle V with the old master FX bus opens converted, synced', await openSynced(legacy.name));
      const { instrument, effects } = await page.evaluate(() => {
        const p = JSON.parse(window.__m1test.patchJson()), all = (p.assemblies ?? []).filter(Boolean);
        const drawer = all.find((a) => a.drawer?.taps);
        const owner = drawer && all.find((a) => a.children?.includes(drawer.id));
        return { instrument: owner?.label ?? '', effects: (drawer?.children ?? []).map((id) => all.find((a) => a.id === id)?.label ?? '') };
      });
      await check('fx drawer: Oracle V owns both converted bus stages in order', instrument === 'Oracle V' && effects.length === 2 &&
        effects[0] === 'Drive' && effects[1] === 'Chorus', JSON.stringify({ instrument, effects }));
      await emu.elapse(300);
      await check(`fx drawer: the FM-1 opens on ${instrument}`, !!instrument && (await shown(instrument)));
      await emu.tap(B.fx);
      await check(`fx drawer: FX opens the first effect, ${effects[0]}`, !!effects[0] && (await shown(effects[0])));
      await emu.snap('fx-drawer-first');
      for (let i = 1; i < effects.length; i++) {
        await emu.turn(ENC.select, 1);
        await check(`fx drawer: SELECT walks to the next effect in chain order, ${effects[i]}`, await shown(effects[i]));
      }
      await emu.tap(B.fx);
      await check('fx drawer: FX on an effect goes to the first effect of its drawer', await shown(effects[0]));
      await emu.tap(B.fx);
      await check(`fx drawer: FX again goes back to ${effects.at(-1)}`, await shown(effects.at(-1)));
      const plain = await page.evaluate(async () => {   // (Main and the Output only: no effect, no drawer)
        const { newPatch } = await import('/src/patch.ts');
        const { DEFS } = await import('/src/modules.ts');
        const { setKind } = await import('/src/buttons.ts');
        const p = newPatch(DEFS, 'T1214 NO RACK');
        setKind(p, 'fx', 'nothing');
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      });
      await check('fx drawer: a patch with no FX rack and FX set to Nothing opens, synced', await openSynced(plain));
      await emu.elapse(300);
      await emu.tap(B.fx);
      await check('fx drawer: FX says NO FX IN THE RACK', await emu.waitText('NO FX IN THE RACK', 2000));
      await emu.snap('fx-drawer-none');
      await emu.elapse(1600);
    },
    // D-947 (the owner, 2026-11-25: "should be SEL, shouldn't it?", "1. yes"): on the 909 Kit, SEL on its drawer's Drive
    // and Reverb pages switches that effect (the bar says DRIVE OFF / ON), the editor follows (its modules bypassed), the
    // kick's peak changes with Drive, and a Reverb switched off right after a hit still rings out (D-1100).
    // #1323: the effect's page header says DRIVE OFF (dim) while it is off, whatever switched it (SEL,
    // the editor's ⏻), the name alone while it plays
    async selFx909() {
      await check('sel fx: the 909 Kit opens, synced', await openSynced('909 Kit'));
      const state = (label) => page.evaluate(async (lb) => {   // an effect's switch in the editor: on, off or mixed
        const { allModules, chainHelpers } = await import('/src/assembly.ts');
        const p = JSON.parse(window.__m1test.patchJson()), helpers = chainHelpers(p);
        const a = (p.assemblies ?? []).filter(Boolean).find((x) => x.label === lb && !x.drawer);
        const ms = a ? allModules(p, a).filter((id) => !helpers.has(id)).map((id) => p.modules.find((m) => m.id === id)) : [];
        return !ms.length ? 'none' : ms.every((m) => m.bypass) ? 'off' : ms.some((m) => m.bypass) ? 'mixed' : 'on';
      }, label);
      const follows = (label, want) => until(async () => ((await state(label)) === want ? want : null), 3000);
      await emu.elapse(300);
      const modern = (await T()).layout.fm1 === 'modern';
      const verb = modern ? 'FX + black key' : 'SEL';
      await armFirstTrack();
      await check('sel fx: the kit arms on its device page', modern
        ? await emu.waitFor(async () => (await emu.texts()).some(t => /\bARMED DRUMS\b/.test(t)), 1500)
        : await emu.waitText('909 KIT ARMED', 1500));
      await emu.elapse(1300);
      const hit = async (ms) => {                  // black key 1 (the kick); the peak over `ms` from the press
        const m = await emu.mark();
        await emu.key(BLACK[0], true);
        await emu.elapse(200);
        await emu.key(BLACK[0], false);
        await emu.elapse(ms - 200);
        return emu.peak(m);
      };
      const sel = async (name, on) => {
        await deviceVerb(B.fx);
        const said = modern ? await emu.waitFor(() => header(name, on), 1500) : await emu.waitText(`${name} ${on ? 'ON' : 'OFF'}`, 1500);
        const ed = await follows(name === 'DRIVE' ? 'Drive' : 'Reverb', on ? 'on' : 'off');
        return said && !!ed;
      };
      const header = async (name, on) => (await emu.text(`${name} OFF`)) === !on && (await emu.text(name));   // (the bar's message gone)
      await emu.tap(B.fx);
      await check('sel fx: FX opens the Drive', await emu.waitText('DRIVE', 2000));
      const drive0 = await state('Drive');
      await check('sel fx: the Drive is on or off as a whole in the editor', drive0 === 'on' || drive0 === 'off', drive0);
      await check(`sel fx: #1323: the Drive's header says it is ${drive0}`, await header('DRIVE', drive0 === 'on'));
      const p0 = await hit(600);
      await emu.elapse(1000);
      await check(`sel fx: ${verb} switches the Drive ${drive0 === 'on' ? 'off' : 'on'}, the screen and editor follow`, await sel('DRIVE', drive0 !== 'on'));
      await emu.snap('sel-fx-drive');
      await emu.elapse(1300);
      await check(`sel fx: #1323: once the bar's message goes the header says ${drive0 === 'on' ? 'DRIVE OFF' : 'DRIVE'}`, await header('DRIVE', drive0 !== 'on'));
      await emu.snap(drive0 === 'on' ? 'sel-fx-drive-header-off' : 'sel-fx-drive-header-on');
      const p1 = await hit(600);
      await emu.elapse(1000);
      await loudCheck('sel fx: the kick plays either way, its peak changes with the Drive', Math.max(p0, p1), Math.min(p0, p1) > LOUD && Math.abs(p1 - p0) > p0 / 50, `peak ${p0} -> ${p1}`);
      await check(`sel fx: ${verb} again switches the Drive back`, await sel('DRIVE', drive0 === 'on'));
      await emu.elapse(1300);
      await check(`sel fx: #1323: the header follows: ${drive0 === 'on' ? 'DRIVE' : 'DRIVE OFF'}`, await header('DRIVE', drive0 === 'on'));
      await emu.snap(drive0 === 'on' ? 'sel-fx-drive-header-on' : 'sel-fx-drive-header-off');
      // the editor's ⏻ on the Drive's card: the FM-1's page header follows with no key pressed
      await check('sel fx: #1323: the editor\'s Drive ⏻ switches it', await page.evaluate(() => window.__m1test.power('Drive'))
        && !!(await follows('Drive', drive0 === 'on' ? 'off' : 'on')));
      await check('sel fx: #1323: the FM-1\'s header follows the editor\'s ⏻', await emu.waitFor(() => header('DRIVE', drive0 !== 'on'), 2000));
      await page.evaluate(() => window.__m1test.power('Drive'));
      await check('sel fx: #1323: and back, the header too', !!(await follows('Drive', drive0))
        && await emu.waitFor(() => header('DRIVE', drive0 === 'on'), 2000));
      await emu.elapse(300);
      await emu.turn(ENC.select, 1);
      await check('sel fx: SELECT walks to the Reverb', await emu.waitText('REVERB', 2000));
      if ((await state('Reverb')) === 'off') {
        await check(`sel fx: ${verb} switches the Reverb on`, await sel('REVERB', true));
        await emu.elapse(1300);
      }
      // the tail: the window from 300 ms to 1.5 s after a hit, the Reverb on throughout, switched off at 250 ms, off before
      // FX + the Reverb key acts on key-down. Keep the measurement window the same
      // as wet and dry: hold FX in the 50 ms before the switch, release after marking.
      let reverb;
      if (modern) await seqWith(B.fx, async () => {
        await emu.elapse(750);
        reverb = await deviceKey('REVERB');
      });
      const tail = async (how) => {
        const switchFx = modern && how === 'switch';
        await emu.key(BLACK[0], true);
        await emu.elapse(200);
        await emu.key(BLACK[0], false);
        if (switchFx) await emu.key(B.fx, true);
        await emu.elapse(50);
        if (switchFx) await emu.key(reverb, true);
        else if (how === 'switch') await emu.tap(B.scl);
        await emu.elapse(50);
        const m = await emu.mark();
        if (switchFx) {
          await emu.key(reverb, false);
          await emu.key(B.fx, false);
        }
        await emu.elapse(1200);
        const p = await emu.peak(m);
        await emu.elapse(2500);
        return p;
      };
      const wet = await tail('on');
      const rung = await tail('switch');
      await check(`sel fx: ${verb} switched the Reverb off mid-tail, the editor follows`, !!(await follows('Reverb', 'off')));
      await check('sel fx: #1323: the Reverb\'s header says REVERB OFF', await header('REVERB', false));
      await emu.snap('sel-fx-reverb-header-off');
      const dry = await tail('off');
      // (the floor scales with the Reverb's own tail, not the emulator's absolute QUIET: the rig's USB audio is quieter,
      // 1.27.1's rig run: on 229, switched off 28, off before 0; the emulator 354 / 78 / 0)
      await loudCheck('sel fx: the Reverb on has a tail (so the next check is not blind)', wet, wet > QUIET, `tail peak on ${wet}`);
      await loudCheck('sel fx: a Reverb switched off right after a hit rings out (its tail stays, louder than with it off before)', rung, rung > dry * 1.1 && rung > wet / 20, `tail peak on ${wet}, switched off ${rung}, off before ${dry}`);
      await check(`sel fx: ${verb} switches the Reverb on again`, await sel('REVERB', true));
      await emu.elapse(1600);
      await check('sel fx: #1323: the Reverb\'s header: REVERB, no OFF', await header('REVERB', true));
    },
    // #1788: per-voice FX sends. The 808 Kit's FX drawer in send mode holding the Gated reverb (as its kernel alone, D-1523),
    // only the snare sent: the patch fits and syncs, the kit's device pages end on its SENDS page, the snare rings into the
    // reverb while the kick stays as dry as with every send at 0 (the FM-1 plays the send bus with the modules it already has)
    async sendGated808() {
      const make = (snare) => page.evaluate(async (level) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { assembliesOf, parentOf, drawerOf, effectsOf } = await import('/src/assembly.ts');
        const fx = await import('/src/fx-drawer.ts');
        const p = FM1_PRESETS['808 Kit']();
        const inst = assembliesOf(p).find((a) => !parentOf(p, a.id) && !a.drawer && !a.chain);
        const d = drawerOf(p, inst.id);
        for (const e of effectsOf(p, d)) fx.removeEffect(p, e.id);
        fx.setSendMode(p, d, true);
        fx.insertEffect(p, d, { def: fx.catalogEffectDef(fx.EFFECT_CATALOG.find((e) => e.name === 'Gated reverb')) });
        const row = inst.params.find((r) => d.drawer.send.includes(r.module) && r.label === 'snare drum');
        p.modules.find((m) => m.id === row.module).params[row.param] = level;
        p.name = `T1788 SEND ${level ? 'SD' : 'OFF'}`;
        window.__m1test.save(JSON.stringify(p));
        return p.name;
      }, snare);
      /** the peak from 60 ms to 250 ms after row `k`'s key (the black keys from F#3 are the rows) */
      const ring = async (k) => {
        await emu.key(BLACK[k], true);
        await emu.elapse(60);
        const m = await emu.mark();
        await emu.elapse(190);
        const p = await emu.peak(m);
        await emu.key(BLACK[k], false);
        await emu.elapse(1200);
        return p;
      };
      await check('sends: the 808 Kit in send mode, sends at 0, opens synced', await openSynced(await make(0)));
      await emu.elapse(300);
      const dry = { kick: await ring(0), snare: await ring(1) };
      await check('sends: the snare sent into the Gated reverb, opens synced', await openSynced(await make(1)));
      await emu.elapse(300);
      let sends = await emu.text('SENDS');
      for (let i = 0; i < 20 && !sends; i++) {
        await emu.turn(ENC.algo, 1);
        sends = await emu.waitText('SENDS', 600);
      }
      await check('sends: ALGO reaches the kit\'s SENDS page', sends);
      await emu.snap('sends-page');
      const wet = { kick: await ring(0), snare: await ring(1) };
      await loudCheck('sends: the snare rings into its gated reverb', wet.snare, wet.snare > dry.snare * 1.1 && wet.snare > QUIET, `snare ${dry.snare} -> ${wet.snare}`);
      await check('sends: the kick, not sent, stays as dry', Math.abs(wet.kick - dry.kick) <= Math.max(dry.kick / 20, QUIET), `kick ${dry.kick} -> ${wet.kick}`);
    },
    // #1788 option b (D-1523): a stereo instrument's send drawer. Scrounge (stereo: its dry sound feeds the Output's l and r)
    // with the Gated reverb in send mode, its kernel alone with one return jack cabled into both of the Output's jacks
    // beside the dry sound: every voice sent, the patch fits and syncs, and a held key rings louder than with every send at 0.
    // (Verona Drum 1, the stereo drum machine, does not fit the FM-1 with any send effect: 3,953 of 3,840 bytes)
    async sendGatedStereo() {
      const make = (level) => page.evaluate(async (v) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { assembliesOf, parentOf, drawerOf, effectsOf } = await import('/src/assembly.ts');
        const fx = await import('/src/fx-drawer.ts');
        const p = FM1_PRESETS['Scrounge']();
        const inst = assembliesOf(p).find((a) => !parentOf(p, a.id) && !a.drawer && !a.chain);
        const d = drawerOf(p, inst.id) ?? fx.addDrawer(p, inst.id);
        for (const e of effectsOf(p, d)) fx.removeEffect(p, e.id);
        fx.setSendMode(p, d, true);
        const gr = fx.insertEffect(p, d, { def: fx.catalogEffectDef(fx.EFFECT_CATALOG.find((e) => e.name === 'Gated reverb')) });
        for (const id of d.drawer.send) for (const k of ['l1', 'l2', 'l3', 'l4']) p.modules.find((m) => m.id === id).params[k] = v;
        const out = p.modules.find((m) => m.type === 'output');
        const ret = gr.outputs[gr.chain.outs[0]];
        const into = new Set(p.cables.filter((c) => c.from.module === ret.module && c.from.port === ret.port && c.to.module === out.id).map((c) => c.to.port));
        p.name = `T1788 ST ${v ? 'ON' : 'OFF'}`;
        window.__m1test.save(JSON.stringify(p));
        return { name: p.name, kernel: !gr.chain.helpers && gr.chain.outs[0] === gr.chain.outs[1], both: into.has('l') && into.has('r') };
      }, level);
      /** the peak from 60 ms to 250 ms after black key 2, Scrounge's row 2 (its white keys are steps and sound nothing) */
      const ring = async () => {
        await emu.key(BLACK[1], true);
        await emu.elapse(60);
        const m = await emu.mark();
        await emu.elapse(190);
        const p = await emu.peak(m);
        await emu.key(BLACK[1], false);
        await emu.elapse(1500);
        return p;
      };
      const off = await make(0);
      await check('sends stereo: the Gated reverb in the send drawer is its kernel alone, its return into the Output\'s l and r', off.kernel && off.both, JSON.stringify(off));
      await check('sends stereo: Scrounge in send mode, sends at 0, opens synced', await openSynced(off.name));
      await emu.elapse(300);
      const dry = await ring();
      await check('sends stereo: every voice sent, opens synced', await openSynced((await make(1)).name));
      await emu.elapse(300);
      const wet = await ring();
      await loudCheck('sends stereo: the sent voices ring into the gated reverb', wet, wet > dry * 1.3 && wet > QUIET, `row 2 ${dry} -> ${wet}`);
    },
    // #1312 (the owner, 2026-11-25: "S2: SEL switches canvas effects"), D-947 amended: Monolith D through effects on the
    // canvas, as the panel fixture fx-canvas (web/scripts/panel-fixtures.ts). SEL on a Delay module's page switches it (the
    // bar DELAY OFF / ON, the editor's card follows), on a Reverb card dragged out of a drawer switches it as a drawer
    // effect, on the factory Overdrive (effect modules the rack lists not) says SWITCH IT WITH A TOGGLE and switches nothing
    async selCanvas() {
      const opener = (n) => page.evaluate(async (x) => {
        const { DEFS } = await import('/src/modules.ts');
        const { addModule, connect, newPatch } = await import('/src/patch.ts');
        const { insertAssembly } = await import('/src/assembly.ts');
        const { FACTORY } = await import('/src/assemblies.ts');
        const { wireEngine } = await import('/src/engines.ts');
        const { addDrawer, EFFECT_CATALOG, insertEffect, takeOut } = await import('/src/fx-drawer.ts');
        const p = newPatch(DEFS);
        const a = insertAssembly(p, DEFS, FACTORY.find((d) => d.name === 'Monolith D'), 300, 0);
        wireEngine(p, a);
        const out = p.modules.find((m) => m.type === 'output');
        p.cables = p.cables.filter((c) => c.to.module !== out.id);
        const delay = addModule(p, DEFS.delay, 900, 0);
        const card = insertEffect(p, addDrawer(p, a.id), { type: 'reverb' });
        takeOut(p, card.id, 1500, 0);
        const factory = (name, at) => insertAssembly(p, DEFS, structuredClone(EFFECT_CATALOG.find((c) => c.name === name).source.def), at, 0);
        const drive = factory('Overdrive', 2100), pan = factory('Auto pan', 2700);
        const end = (r) => ({ module: r.module, port: r.port });
        connect(p, DEFS, end(a.outputs[0]), { module: delay.id, port: DEFS.delay.inputs[0].name });
        for (const i of card.inputs) connect(p, DEFS, { module: delay.id, port: DEFS.delay.outputs[0].name }, end(i));
        connect(p, DEFS, end(card.outputs[0]), end(drive.inputs[0]));
        connect(p, DEFS, end(drive.outputs[0]), end(pan.inputs[0]));
        connect(p, DEFS, end(pan.outputs[0]), { module: out.id, port: 'l' });
        connect(p, DEFS, end(pan.outputs[1]), { module: out.id, port: 'r' });
        return window.__m1test.openFactory(x, JSON.stringify(p));
      }, n);
      await check('sel canvas: Monolith D through effects on the canvas opens, synced', await openSynced('Monolith D', opener));
      const state = () => page.evaluate(async () => {   // the editor's switches: the Delay module, the Reverb card's targets, Overdrive's modules
        const { allModules, assemblyOf, chainHelpers, parentOf } = await import('/src/assembly.ts');
        const p = JSON.parse(window.__m1test.patchJson()), helpers = chainHelpers(p), as = (p.assemblies ?? []).filter(Boolean);
        const off = (a) => (a ? allModules(p, a).filter((id) => !helpers.has(id)).map((id) => !!p.modules.find((m) => m.id === id).bypass) : []);
        const card = as.find((a) => a.chain && !parentOf(p, a.id));
        const drive = as.find((a) => a.modules.some((id) => p.modules.find((m) => m.id === id)?.type === 'dyn'));
        return { delay: !!p.modules.find((m) => m.type === 'delay' && !assemblyOf(p, m.id))?.bypass, reverb: off(card), drive: off(drive) };
      });
      const walkTo = async (re) => {               // SELECT forward until the editor's focus (following the FM-1's) matches
        for (let i = 0; i < 10 && !re.test((await T()).focusName); i++) {
          await emu.turn(ENC.select, 1);
          await emu.elapse(400);
        }
        return re.test((await T()).focusName);
      };
      const header = async (name, on) => (await emu.text(`${name} OFF`)) === !on && (await emu.text(name));   // (#1323: the bar's message gone)
      const modern = (await T()).layout.fm1 === 'modern';
      const verb = modern ? 'FX + black key' : 'SEL';
      const switchEffect = async (name, on) => {
        await deviceVerb(B.fx);
        return modern ? emu.waitFor(() => header(name, on), 1500) : emu.waitText(`${name} ${on ? 'ON' : 'OFF'}`, 1500);
      };
      const s0 = await state();
      await check('sel canvas: every effect plays at load', !s0.delay && s0.reverb.length > 0 && !s0.reverb.some(Boolean) && s0.drive.length > 0 && !s0.drive.some(Boolean), JSON.stringify(s0));
      await check('sel canvas: SELECT reaches the Delay module', await walkTo(/^delay/i), (await T()).focusName);
      await check(`sel canvas: ${verb} switches the Delay module off, the screen says DELAY OFF`, await switchEffect('DELAY', false));
      await check('sel canvas: the editor\'s Delay card follows (bypassed)', !!(await until(async () => ((await state()).delay ? true : null), 3000)));
      await emu.snap('sel-canvas-delay');
      await emu.elapse(1300);
      await check('sel canvas: #1323: the Delay\'s header says DELAY OFF once the bar\'s message goes', await header('DELAY', false));
      await emu.snap('sel-canvas-delay-header-off');
      await check(`sel canvas: ${verb} again: DELAY ON, the editor follows`, await switchEffect('DELAY', true) && !!(await until(async () => (!(await state()).delay ? true : null), 3000)));
      await emu.elapse(1300);
      await check('sel canvas: #1323: and DELAY again, no OFF', await header('DELAY', true));
      await check('sel canvas: SELECT reaches the Reverb card', await walkTo(/reverb/i), (await T()).focusName);
      await check(`sel canvas: ${verb} switches the Reverb card off as a drawer effect, the screen says REVERB OFF, the editor follows`,
        await switchEffect('REVERB', false) && !!(await until(async () => ((await state()).reverb.every(Boolean) ? true : null), 3000)));
      await emu.elapse(1300);
      await check('sel canvas: #1323: the Reverb card\'s header says REVERB OFF', await header('REVERB', false));
      await check(`sel canvas: ${verb} again: REVERB ON, the editor follows`,
        await switchEffect('REVERB', true) && !!(await until(async () => (!(await state()).reverb.some(Boolean) ? true : null), 3000)));
      await emu.elapse(1300);
      await check('sel canvas: SELECT reaches Overdrive', await walkTo(/overdrive/i), (await T()).focusName);
      if (modern) await omittedDevice(B.fx, 'OVERDRIVE');
      else {
        await deviceVerb(B.fx);
        await check(`sel canvas: ${verb} on Overdrive (no rack targets) says SWITCH IT WITH A TOGGLE`, await waitMessage('SWITCH IT WITH A TOGGLE', 1500));
      }
      await emu.snap('sel-canvas-toggle');
      await emu.elapse(1000);
      const s1 = await state();
      await check('sel canvas: nothing switched in the editor', JSON.stringify(s1) === JSON.stringify(s0), JSON.stringify(s1));
      await emu.elapse(600);
      // #1323: Overdrive (a Toggle or the editor's ⏻ switches it): its header says OVERDRIVE OFF while every module is bypassed
      await check('sel canvas: #1323: Overdrive\'s header: OVERDRIVE, no OFF', await header('OVERDRIVE', true));
      const od = (await T()).focusName;            // (its label as the editor has it: the FM-1's page in focus)
      const powered = await page.evaluate((lb) => window.__m1test.power(lb), od);
      await check('sel canvas: #1323: the editor\'s Overdrive ⏻ switches it off', powered
        && !!(await until(async () => ((await state()).drive.every(Boolean) ? true : null), 3000)), `label ${od}, ${powered ? 'switched' : 'no such card'}`);
      await check('sel canvas: #1323: the FM-1\'s header follows: OVERDRIVE OFF', await emu.waitFor(() => header('OVERDRIVE', false), 2000));
      await emu.snap('sel-canvas-overdrive-header-off');
      await page.evaluate((lb) => window.__m1test.power(lb), od);
      await check('sel canvas: #1323: and on, the header too', !!(await until(async () => (!(await state()).drive.some(Boolean) ? true : null), 3000))
        && await emu.waitFor(() => header('OVERDRIVE', true), 2000));
      await emu.elapse(300);
    },
    // #485: a Cassia 1 preset (153 rows since #755, D-747) stored on the FM-1 holds all its rows: sent from the editor (two store slots on
    // firmware with feature bit 17), read back whole, and loaded on the FM-1 with PRESET: every row reaches the editor.
    // Glass Bell differs from Init in 11 of the 31 rows past 88, which an 88-value store left at Init's
    async longPreset() {
      const NAME = 'ZZ 485 TEST';   // (sorts after any user preset: PRESET left from Init loads it)
      await check('long preset: Cassia 1 opens, synced', await openSynced('Cassia 1'));
      await emu.elapse(300);
      const n = await page.evaluate((nm) => window.__m1test.presetOnFm1('Cassia 1', 'Glass Bell', nm), NAME);
      const rows = (await factoryPresets('Cassia 1')).find((x) => x.name === 'Glass Bell')?.rows;
      await check(`long preset: Glass Bell stored on the FM-1 and read back whole, ${rows} values`, !!rows && n === rows, `read back ${n}`);
      await check('long preset: Cassia 1 opens again, on Init', await openSynced('Cassia 1'));
      const init = await page.evaluate(() => window.__m1test.presetNow('Cassia 1'));
      await emu.turn(ENC.preset, -1);
      await check('long preset: PRESET left loads it on the FM-1', await emu.waitText(`PRESET ${NAME}`, 2000));
      const now = await until(async () => { const x = await page.evaluate(() => window.__m1test.presetNow('Cassia 1')); return x && x.name === 'Glass Bell' && x.off === 0 ? x : null; }, 4000);
      await check(`long preset: all ${rows} rows reach the editor as Glass Bell's (none left at Init's)`, !!now && init?.name === 'Init',
        `before ${JSON.stringify(init)}, now ${JSON.stringify(await page.evaluate(() => window.__m1test.presetNow('Cassia 1')))}`);
      await emu.snap('long-preset');
      await emu.elapse(1200);
      await page.evaluate((nm) => window.__m1test.presetOnFm1('Cassia 1', 'Glass Bell', nm, true), NAME);
    },
    // 1.34 (#1578, D-1675..D-1683): a v2 preset record. Cassia 1's Glass Bell (with its factory Compressor since D-1682: 186 values,
    // more than a v1 record's 176) goes to the FM-1 as PRESET_PUT2 with its DRAWER section and a SONG pointer of 80
    // entries, so the record takes all 4 store slots (1 + 186 + 3 + 82 = 272 words); PRESET_GET2 reads it back whole;
    // PRESET left from Init loads its 186 values on the FM-1 (a song of more than 64 entries is no song there: the values
    // only, D-1677). Then a palette entry's tempo (feature bit 42, D-1680) is stored and read back
    async presetV2() {
      const NAME = 'ZZ V2 TEST';   // (sorts after any user preset: PRESET left from Init loads it)
      await check('v2 preset: Cassia 1 opens, synced', await openSynced('Cassia 1'));
      await emu.elapse(300);
      const rows = (await factoryPresets('Cassia 1')).find((x) => x.name === 'Glass Bell')?.rows;
      await check(`v2 preset: Glass Bell holds more than 176 values (${rows}), its Compressor included`, !!rows && rows > 176);
      await page.evaluate(() => window.__sent.splice(0));
      const r = await page.evaluate((nm) => window.__m1test.presetV2OnFm1('Cassia 1', 'Glass Bell', nm, 80), NAME);
      const sent = (await page.evaluate(() => window.__sent.splice(0))).map((x) => x[1]);
      await check('v2 preset: sent as PRESET_PUT2 in 2 chunks (1088 bytes), read with PRESET_GET2', sent.filter((c) => c === 0x04).length === 2 && sent.includes(0x05),
        `sent ${sent.map((c) => c.toString(16)).join(' ')}`);
      await check(`v2 preset: read back whole: ${rows} values, its drawer's effects, the song's 80 entries`, !!r && r.values === rows && r.drawer >= 1 && r.song === 80, JSON.stringify(r));
      await check('v2 preset: Cassia 1 opens again, on Init', await openSynced('Cassia 1'));
      await emu.turn(ENC.preset, -1);
      await check('v2 preset: PRESET left loads it on the FM-1', await emu.waitText(`PRESET ${NAME}`, 2000));
      const now = await until(async () => { const x = await page.evaluate(() => window.__m1test.presetNow('Cassia 1')); return x && x.name === 'Glass Bell' && x.off === 0 ? x : null; }, 4000);
      await check(`v2 preset: all ${rows} rows reach the editor as Glass Bell's`, !!now, JSON.stringify(await page.evaluate(() => window.__m1test.presetNow('Cassia 1'))));
      await emu.snap('preset-v2');
      await emu.elapse(1200);
      await page.evaluate((nm) => window.__m1test.presetOnFm1('Cassia 1', 'Glass Bell', nm, true), NAME);
      // (the palette's tempo: palette 8 holds Cassia 1's slot at 97 bpm, read back so; then palette 8 as it was)
      const pos = 7;
      const was = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
      const slot = (await page.evaluate(() => window.__m1test.slots())).findIndex((s) => s.used && s.name === 'CASSIA 1');
      await check('v2 preset: Cassia 1 has a slot', slot >= 0);
      try {
        await page.evaluate(([p, s, json]) => window.__m1test.putPaletteEntry(p, { ...window.__m1test.entryFor(s, 'CASSIA 1', json), tempo: 97 }), [pos, slot, await patchJson()]);
        const e = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
        await check('v2 preset: palette 8 keeps its tempo, 97 bpm', e?.slot === slot && e?.tempo === 97, JSON.stringify(e));
      } finally {
        await page.evaluate(([p, e]) => window.__m1test.putPaletteEntry(p, e), [pos, was]).catch(() => {});
      }
    },
    // #1846, D-1855: a preset record v2 of 186 values goes as PRESET_PUT2 in 2 chunks while the editor sends LIVE every 5 ms
    // (outside its serial queue, as it sends PARAM, FOCUS, TEMPO and the Live name; convertSlot's upload raced one under a
    // full run's load). Firmware up to 1.41 drops the chunks gathered on any other command, so a LIVE in the gap failed the
    // record with 'bad offset or size'. The editor holds such frames while a multi-chunk transfer runs: every record is
    // stored and reads back the same, and nothing went between two chunks of one
    async presetChunks() {
      const N = 12, KEY = '00c0ffee', NAME = 'ZZ CHUNKS';
      await check('preset chunks: Init opens, synced', await openSynced('Init'));
      const failed = [], between = [], misread = [];
      let noise = 0;
      try {
        for (let i = 0; i < N; i++) {
          const values = Array.from({ length: 186 }, (_, k) => ((k + i) % 32) / 8);
          await page.evaluate(() => window.__sent.splice(0));
          await page.evaluate(() => window.__m1test.linkNoise(5));
          const err = await page.evaluate(([k, n, v]) => window.__m1test.putPreset(k, n, v).then(() => null, (e) => e.message), [KEY, NAME, values]);
          noise += await page.evaluate(() => window.__m1test.linkNoise(0));
          const sent = (await page.evaluate(() => window.__sent.splice(0))).map((x) => x[1]);
          const first = sent.indexOf(0x04), last = sent.lastIndexOf(0x04);
          const other = first < 0 ? [] : sent.slice(first, last + 1).filter((c) => c !== 0x04);
          if (err) failed.push(`${i}: ${err}`);
          if (other.length) between.push(`${i}: ${other.map((c) => c.toString(16)).join(' ')}`);
          if (!err) {
            const there = await page.evaluate(([k, n]) => window.__m1test.fm1Preset(k, n), [KEY, NAME]);
            if (!there || there.length !== values.length || there.some((v, k) => Math.abs(v - values[k]) > 1e-4)) misread.push(i);
          }
        }
      } finally {
        await page.evaluate(() => window.__m1test.linkNoise(0)).catch(() => {});
        await page.evaluate(([k, n]) => window.__m1test.dropFm1Preset(k, n), [KEY, NAME]).catch(() => {});
        await emu.elapse(5200);   // (the FM-1's Live hold lapses 5 s after the last LIVE)
      }
      await check(`preset chunks: ${N} two-chunk records stored with LIVE every 5 ms (${noise} sent)`, !failed.length && noise > N, failed.join('; '));
      await check('preset chunks: no frame between two PRESET_PUT2 chunks', !between.length, between.join('; '));
      await check('preset chunks: each record reads back the same', !misread.length && !failed.length, misread.join(' '));
    },
    // 1.34.1 (D-1684): a drawer preset of the 1.33 Hera 6 drawer (its Drive without the dc row), the owner's HERA 6 2 as
    // his FM-1 holds it (a v1 FXD1 record under 5966904f, 65 values), stored by a raw PRESET_PUT; a palette entry naming it
    // (that namespace) on the factory HERA 6 slot. The switch plays it: the footer names HERA 6 2, which only a preset the
    // FM-1 wrote into the slot's binary does (1.34.0 refused it and played the bare patch). Then the preset and the entry
    // go, as they were
    async olderDrawerPreset() {
      const OLD = 0x5966904f, BASE = 0x24fe2e10, NAME = 'HERA 6 2', pos = 7;
      const Q = [15073, 655, 65536, 16384, -155538, 0, 65536, 30802, 262144, 0, 131072, 131072, 22282240, 0, 0, 13107, 65536, 65536,
        65536, 2621, 131072, 0, 65536, 16384, 0, 65536, 131072, 328, 21845, 38207, 39322, 5243, 65536, 74711, 65536, 0, 0, 65536, 7864,
        5898, 65536, 65536, 0, 16384000, 65536, 16384, 53084, 0, 0, 262144, 65536, 0, 197, 0, 6554, 524288, 16384, 1048576, 7798784,
        65536, -1310720, 772800512, 620625920, 262144, 1515126784];
      const hex = (v) => (v >>> 0).toString(16).padStart(8, '0');
      await check('older drawer preset: Hera 6 opens, synced', await openSynced('Hera 6'));
      const slot = (await page.evaluate(() => window.__m1test.slots())).findIndex((s) => s.used && s.name === 'HERA 6');
      if (slot < 0) return skip('older drawer preset: the palette plays a 1.33 drawer preset', 'no HERA 6 slot in the bank');
      const was = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
      try {
        // (as a 1.33 FM-1 or editor stored it: PRESET_PUT v1, which the 1.34 editor no longer sends for a drawer preset)
        await page.evaluate(async ([st, nm, q]) => {
          const { presetPutFrame } = await import('/src/protocol.ts');
          window.__m1out.send(presetPutFrame(st, nm, q.map((v) => v / 65536)));
        }, [hex(OLD), NAME, Q]);
        const listed = await until(async () => (await page.evaluate(() => window.__m1test.presets()))
          .find((p) => p.structure === hex(OLD) && p.name === NAME && p.n === Q.length), 3000);
        await check('older drawer preset: HERA 6 2 stored as 1.33 did (v1, under the 1.33 drawer, 65 values)', !!listed);
        await page.evaluate(([p, s, json, d]) => window.__m1test.putPaletteEntry(p, { ...window.__m1test.entryFor(s, 'HERA 6', json), devices: [d] }),
          [pos, slot, await patchJson(), { dev: 4, structure: BASE, pstructure: OLD, name: NAME }]);
        const e = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
        await check('older drawer preset: palette 8 names it on the HERA 6 slot', e?.slot === slot && e.devices.some((d) => d.name === NAME && d.pstructure === OLD), JSON.stringify(e));
        await openSynced('8 Lire');                     // (another sound first: the switch loads the slot)
        await paletteKey(BLACK[pos]);
        const shown = await emu.waitText(NAME, 4000);
        await emu.snap('older-drawer-preset');
        await check('older drawer preset: palette 8 plays HERA 6 2, not the bare patch (the footer names it)', shown,
          DEVICE ? (await emu.texts()).join(' | ') : 'the emulator\'s LCD: older-drawer-preset.png');
      } finally {
        await page.evaluate(([p, e]) => window.__m1test.putPaletteEntry(p, e), [pos, was]).catch(() => {});
        await page.evaluate(([st, nm]) => window.__m1test.dropFm1Preset(st, nm), [hex(OLD), NAME]).catch(() => {});
      }
    },
    // 1.35 (D-1684 with D-1685): the owner's 1.33 drawer preset HERA 6 2 (its Drive without the dc row, the factory Compressor off) as a v2
    // record naming the 1.33 Hera 6 drawer, on a Hera 6 whose drawer is another chain (a variant holding only its first
    // effect, loaded first: the drawerRebuild path). PRESET loads it: the FM-1 rebuilds the drawer with today's Drive, its
    // rows moved over and the dc row off, not the old Drive, and the editor's copy follows it the same way (DRAWER_NOW:
    // older-drawer.ts rebuiltRecord). Seen on the FM-1 itself: storing the device preset (Live off) as it now is,
    // and the record lists under today's Hera 6 drawer (a83a1500) with the dc row's value more
    async olderDrawerRebuild() {
      const BASE = 0x24fe2e10, NOW = 'a83a1500', OLD = '5966904f', NAME = 'HERA 6 2', VARIANT = 'ZZ DRAWER';
      const DRAWER = ['9b7858ac', 'a2d9b7f9', '97d6e60c', '402119ae'];   // (1.33: the 1.26 Drive before its dc row, D-1127)
      const Q = [15073, 655, 65536, 16384, -155538, 0, 65536, 30802, 262144, 0, 131072, 131072, 22282240, 0, 0, 13107, 65536, 65536,
        65536, 2621, 131072, 0, 65536, 16384, 0, 65536, 131072, 328, 21845, 38207, 39322, 5243, 65536, 74711, 65536, 0, 0, 65536, 7864,
        5898, 65536, 65536, 0, 16384000, 65536, 16384, 53084, 0, 0, 262144, 65536, 0, 197, 0, 6554, 524288, 16384, 1048576, 7798784,
        65536, -1310720, 772800512, 620625920, 262144, 1515126784];
      const hex = (v) => (v >>> 0).toString(16).padStart(8, '0');
      const live = async (on) => {
        if ((await T()).live === on) return true;
        await page.evaluate(() => document.getElementById('dev-sync-btn')?.click());
        if (on && (await until(async () => (await T()).syncAsk, 1500))) await page.click('#sync-ask button[value="sync"]');
        return !!(await until(async () => (await T()).live === on && (!on || (await T()).chip === 'synced'), 6000));
      };
      const drop = async () => {
        for (const p of (await page.evaluate(() => window.__m1test.presets()).catch(() => [])).filter((x) => x.name === NAME))
          await page.evaluate(([s, n]) => window.__m1test.dropFm1Preset(s, n), [p.structure, p.name]).catch(() => {});
      };
      await check('older drawer rebuild: Hera 6 opens, synced', await openSynced('Hera 6'));
      await emu.elapse(300);
      await check('older drawer rebuild: Hera 6\'s factory drawer is today\'s (a83a1500)', (await page.evaluate(() => window.__m1test.drawerNow('Hera 6')))?.structure === NOW);
      try {
        await drop();
        await page.evaluate(async ([st, nm, q, drawer]) => {
          const { presetPut2Frames } = await import('/src/protocol.ts');
          const { encodePresetV2 } = await import('/src/preset-v2.ts');
          for (const f of presetPut2Frames(st, nm, encodePresetV2({ values: q.map((v) => v / 65536), drawer }))) window.__m1out.send(f);
        }, [hex(BASE), NAME, Q, DRAWER]);
        const listed = await until(async () => (await page.evaluate(() => window.__m1test.presets()))
          .find((p) => p.structure === OLD && p.name === NAME && p.n === Q.length), 3000);
        await check('older drawer rebuild: HERA 6 2 stored as a v2 record of the 1.33 Hera 6 drawer (5966904f, 65 values)', !!listed);
        const r = await page.evaluate((nm) => window.__m1test.drawerPresetOnFm1('Hera 6', '', nm, 1), VARIANT);
        await check('older drawer rebuild: a variant of one effect stored', !!r && r.values > 0, JSON.stringify(r));
        if (!listed || !r) return;
        await check('older drawer rebuild: Hera 6 opens again', await openSynced('Hera 6'));
        let at = false;
        for (let i = 0; i < 6 && !at; i++) {   // (the user presets after the factory ones: the variant sorts last)
          await emu.turn(ENC.preset, -1);
          at = await emu.waitText(`PRESET ${VARIANT}`, 1200);
        }
        await check('older drawer rebuild: PRESET loads the variant: Hera 6\'s drawer is another chain now', at
          && !!(await until(async () => (await page.evaluate(() => window.__m1test.drawerNow('Hera 6')))?.structure === r.structure, 5000)));
        await emu.elapse(600);
        await emu.turn(ENC.preset, -1);
        const loaded = await emu.waitText(`PRESET ${NAME}`, 2000);
        await check('older drawer rebuild: PRESET left loads HERA 6 2', loaded);
        if (!loaded) return;
        await check('older drawer rebuild: no EFFECT MISSING, no FX DRAWER NOT REBUILT', !(await emu.waitText('EFFECT MISSING', 800)) && !(await emu.text('NOT REBUILT')));
        const follow = await until(async () => { const x = await page.evaluate(() => window.__m1test.drawerNow('Hera 6')); return x?.structure === NOW ? x : null; }, 5000);
        await check('older drawer rebuild: DRAWER_NOW: the editor\'s Hera 6 drawer is today\'s too (the Drive with its dc row)', !!follow,
          JSON.stringify(await page.evaluate(() => window.__m1test.drawerNow('Hera 6'))));
        await emu.snap('older-drawer-rebuild');
        await emu.elapse(1200);
        await check('older drawer rebuild: Live off', await live(false));
        await deviceVerb(B.save);
        await check(`older drawer rebuild: storing the device shows STORED ${NAME}`, await emu.waitText(`STORED ${NAME}`, 3000));
        const saved = await until(async () => (await page.evaluate(() => window.__m1test.presets())).find((p) => p.name === NAME && p.structure !== OLD), 3000);
        await check('older drawer rebuild: the FM-1\'s rebuilt drawer is today\'s Hera 6 drawer (the Drive with its dc row), its value count one more',
          saved?.structure === NOW && saved.n === Q.length + 1, JSON.stringify(saved));
      } finally {
        await drop();
        await page.evaluate((nm) => window.__m1test.drawerPresetOnFm1('Hera 6', '', nm, 1, true), VARIANT).catch(() => {});
        await live(true);
        await openSynced('Hera 6');
      }
    },
    // 1.34 (#1550 Q13, D-1691..D-1693; #1551 N7, D-1694): SAVE on a factory slot (8 Lire: its engine is on Init). K1 turned
    // on the FM-1: the footer's preset name gains the asterisk; SAVE says SAVED: <PRESET>, the slot's bytes stay as they
    // were and the FM-1's store holds the user preset of that name; SAVE again: NOTHING TO SAVE. The bank round and back
    // (the slot loaded as at boot: fs_slot_presets) plays the saved preset: its name, no asterisk. The editor, following the
    // FM-1's panel with Live off, writes no preset of its own meanwhile (D-457: its copy's SAVE runs no Save of the editor's,
    // mirror.ts copySave), so SAVE's record is the one preset added. It is deleted after
    async fm1Save() {
      const live = async (on) => {
        if ((await T()).live === on) return true;
        await page.evaluate(() => document.getElementById('dev-sync-btn')?.click());
        if (on && (await until(async () => (await T()).syncAsk, 1500))) await page.click('#sync-ask button[value="sync"]');
        return !!(await until(async () => (await T()).live === on && (!on || (await T()).chip === 'synced'), 6000));
      };
      const patches = await patchButton();
      const presetTo = async (n) => {
        const seen = [];
        for (let i = 0; i < 65; i++) {
          await emu.key(patches, true);
          await emu.elapse(150);
          await emu.turn(ENC.preset, 1);
          await emu.elapse(150);
          await emu.key(patches, false);
          await emu.elapse(400);
          if (await emu.text('SAVE CHANGES?')) { await emu.tap(B.rec); await emu.elapse(400); }   // (D-1496: unsaved changes ask first; REC loads without saving)
          const s = (await until(async () => { const x = (await T()).slot; return x === n ? x : null; }, 600 / SLACK)) ?? (await T()).slot;
          seen.push(s);
          if (s === n) return { ok: true, seen };
        }
        return { ok: false, seen };
      };
      const slots = await page.evaluate(() => window.__m1test.slots());
      const slot = slots.findIndex((s) => s.used && s.name.toUpperCase() === '8 LIRE');
      const other = slots.findIndex((s, i) => s.used && i !== slot);
      if (slot < 0 || other < 0) return skip('fm1 save: SAVE on a factory slot', `no 8 LIRE and another slot in the bank (${slots.filter((s) => s.used).map((s) => s.name).join(', ')})`);
      let added = [];
      try {
        await check('fm1 save: Live off', await live(false));
        let at = await presetTo(slot);
        await check(`fm1 save: ${patchButtonName(patches)} + PRESET to 8 LIRE`, at.ok, `slots ${at.seen.join(' ')}`);
        await emu.elapse(1500);
        const was = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        // (the screen's texts, TEST_SCREEN: a lone '*' matched in the LCD's pixels finds one in other drawings)
        const named = async (s) => { const t = await emu.texts(); return t.includes(s) && !t.some((x) => x.includes('*')); };
        await check('fm1 save: N7: the footer names the engine\'s preset, no asterisk', await named('INIT'), (await emu.texts()).join(' | '));
        await emu.turn(ENC.k1, 3);
        await check('fm1 save: N7: K1 turned: the asterisk', await emu.waitText('INIT*', 2000), (await emu.texts()).join(' | '));
        await emu.elapse(600);
        const before = await page.evaluate(() => window.__m1test.presets());
        const t0 = await page.evaluate(() => Math.round(performance.now()));
        await emu.tap(B.save);
        await check('fm1 save: SAVE: SAVED: INIT, no + PATCH', await emu.waitText('SAVED:', 3000) && (await emu.texts()).some((t) => /SAVED: INIT$/i.test(t)), (await emu.texts()).join(' | '));
        await emu.snap('fm1-save');
        const kept = (await emu.texts()).find((t) => /^-?\d+\.\d\d$/.test(t));   // (K1's value as SAVE kept it)
        await emu.elapse(2500);
        const now = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        await check('fm1 save: the factory slot\'s bytes are as they were', !!was && !!now && now.length === was.length && now.every((b, i) => b === was[i]), `${was?.length} -> ${now?.length} bytes`);
        const after = await page.evaluate(() => window.__m1test.presets());
        added = after.filter((p) => !before.some((q) => q.structure === p.structure && q.name === p.name));
        // (PRESET_PUT 0x2F, PRESET_DEL 0x30, PRESET_PUT2 0x04: the editor's own preset writes since SAVE)
        const wrote = await page.evaluate((t) => window.__sent.filter((s) => s[0] >= t && [0x2f, 0x30, 0x04].includes(s[1])).map((s) => s[1].toString(16)), t0);
        await check('fm1 save: the editor writes no preset of its own (following the FM-1\'s panel)', !wrote.length, `sent ${wrote.join(' ')}`);
        await check('fm1 save: the FM-1 holds one user preset more, INIT (SAVE\'s v1 record)', added.length === 1 && added[0].name.toUpperCase() === 'INIT' && !(added[0].flags & 1), JSON.stringify(added));
        await emu.tap(B.save);
        await check('fm1 save: SAVE again: NOTHING TO SAVE', await emu.waitText('NOTHING TO SAVE', 3000), (await emu.texts()).join(' | '));
        await emu.elapse(2500);
        const away = await presetTo(other);
        at = await presetTo(slot);
        await check('fm1 save: PRESET round the bank and back', away.ok && at.ok, `slots ${away.seen.join(' ')} / ${at.seen.join(' ')}`);
        await emu.elapse(1500);
        await check('fm1 save: loaded again it plays the saved preset (INIT, no asterisk, K1 at its saved value)', await named('INIT') && !!kept && (await emu.texts()).includes(kept), `K1 ${kept}: ${(await emu.texts()).join(' | ')}`);
      } finally {
        for (const p of added) await page.evaluate(([s, n]) => window.__m1test.dropFm1Preset(s, n), [p.structure, p.name]).catch(() => {});
        await live(true);
      }
      await openSynced('Init');
    },
    // 1.34 (#1544, Q1/Q1b, D-1685): loading a v2 drawer preset rebuilds the FM-1's drawer. A variant of a Hera 6 factory
    // drawer preset holding only its first effect goes to the FM-1 as PRESET_PUT2 with its DRAWER section; Hera 6 opened
    // again (the factory drawer), PRESET left loads it: the FM-1 rebuilds the drawer and says DRAWER_NOW, and the editor's
    // card rebuilds its drawer the same way. The FM-1 keeps answering, and a load with the transport running still plays
    async drawerRebuild() {
      // MODERN cannot project the factory rack onto a shorter drawer under Live. Use adjacent user
      // presets with explicit DRAWER sections so both running switches can be mirrored by DRAWER_NOW.
      const NAME = 'ZZ DRAWER', OTHER = 'ZZ TWO';
      const drawerNow = () => page.evaluate(() => window.__m1test.drawerNow('Hera 6'));
      const running = async () => { const x = await T(); return x.playing || x.deviceRunning; };
      const switched = async (preset) => emu.waitFor(async () => (await drawerNow())?.structure === preset.structure, 4000);
      const variant = (name, keep, drop = false) => page.evaluate(([n, k, d]) => window.__m1test.drawerPresetOnFm1('Hera 6', '', n, k, d), [name, keep, drop]);
      await check('drawer rebuild: Hera 6 opens, synced', await openSynced('Hera 6'));
      await emu.elapse(300);
      const factory = await drawerNow();
      await check('drawer rebuild: Hera 6\'s card has an FX drawer of two effects or more', (factory?.effects.length ?? 0) >= 2, JSON.stringify(factory));
      try {
        await page.evaluate(() => window.__sent.splice(0));
        const r = await variant(NAME, 1);
        const sent = (await page.evaluate(() => window.__sent.splice(0))).map((x) => x[1]);
        await check('drawer rebuild: the variant (its first effect only) goes as PRESET_PUT2 and reads back whole with a DRAWER of 1',
          !!r && r.values > 0 && r.drawer === 1 && sent.includes(0x04), `${JSON.stringify(r)}; sent ${sent.map((c) => c.toString(16)).join(' ')}`);
        if (!r) return;
        const other = await variant(OTHER, 2);
        await check('drawer rebuild: the second preset reads back with two effects', !!other && other.values > 0 && other.drawer === 2, JSON.stringify(other));
        if (!other) return;
        await check('drawer rebuild: Hera 6 opens again, on its factory drawer', await openSynced('Hera 6')
          && (await drawerNow())?.structure !== r.structure, JSON.stringify(await drawerNow()));
        await emu.turn(ENC.preset, -2);   // Init wraps left past ZZ TWO to ZZ DRAWER
        await check('drawer rebuild: PRESET left loads it on the FM-1', await emu.waitText(`PRESET ${NAME}`, 2000));
        const now = await until(async () => { const x = await drawerNow(); return x?.structure === r.structure ? x : null; }, 5000);
        await check('drawer rebuild: DRAWER_NOW: the editor\'s Hera 6 drawer holds the variant\'s effects',
          !!now && JSON.stringify(now.effects) === JSON.stringify(r.effects), `editor ${JSON.stringify(await drawerNow())}, variant ${JSON.stringify(r)}`);
        await emu.snap('drawer-rebuild-loaded');
        const listed = await page.evaluate(() => window.__m1test.presets()).catch(() => null);
        await check('drawer rebuild: the FM-1 still answers (PRESETS lists the variant)', !!listed?.some((p) => p.name === NAME), JSON.stringify(listed?.map((p) => p.name)));
        const p0 = await emu.notePeak();
        await loudCheck('drawer rebuild: the rebuilt Hera 6 plays from a key', p0, p0 > 0, `peak ${p0}`);
        // (with the transport running: another preset, then the variant again; it fades back in and plays)
        await emu.tap(B.play);
        await check('drawer rebuild: PLAY starts the transport', !!(await until(running, 3000)));
        // The toast names the queued preset immediately. Wait for the bar-line commit before turning back.
        await emu.turn(ENC.preset, 1);
        await check('drawer rebuild: PRESET right selects the second preset', await emu.waitText(`PRESET ${OTHER}`, 2000));
        await check('drawer rebuild: DRAWER_NOW confirms two effects while the transport runs', await switched(other) && await running(), JSON.stringify(await drawerNow()));
        await emu.turn(ENC.preset, -1);
        await check('drawer rebuild: PRESET left loads it again while the transport runs', await emu.waitText(`PRESET ${NAME}`, 2000));
        await check('drawer rebuild: DRAWER_NOW confirms the original variant while the transport runs', await switched(r) && await running(), JSON.stringify(await drawerNow()));
        await emu.elapse(400);
        const p1 = await emu.notePeak();
        await loudCheck('drawer rebuild: it plays after the switch (faded back in)', p1, p1 > 0, `peak ${p1}`);
        await emu.snap('drawer-rebuild');
        await emu.tap(B.play);
        await until(async () => { const x = await T(); return !x.playing && !x.deviceRunning ? x : null; }, 3000);
      } finally {
        await variant(OTHER, 2, true).catch(() => {});
        await variant(NAME, 1, true).catch(() => {});
        await openSynced('Hera 6');
      }
    },
    // 1.36 (D-1698): under Live, a preset picked in the editor whose drawer chain is not Hera 6's goes to the FM-1 as the
    // preset, not as the whole patch: its record (PRESET_PUT2; EFFECTS PUT of effects the FM-1 lacks: Hera 6's are built
    // in), then PRESET_LOAD, and the FM-1 rebuilds the drawer itself with the palette's fades (the transport stopped: at
    // once). Its DRAWER_NOW confirms the pick: the editor's card holds the variant's chain from the pick on and is not
    // rebuilt again. A note held through the pick fades out with the old patch at the switch, with no click (an engine
    // load, as a palette switch: the held note does not carry on); a key after it plays through the new drawer, and a
    // live edit after it goes out as a PARAM by the rebuilt patch's module index, no upload
    async drawerPick() {
      const NAME = 'ZZ PICK';
      const drawerNow = () => page.evaluate(() => window.__m1test.drawerNow('Hera 6'));
      const drop = () => page.evaluate((nm) => window.__m1test.drawerPresetOnFm1('Hera 6', '', nm, 1, true, true), NAME).catch(() => {});
      await check('drawer pick: Hera 6 opens, synced', await openSynced('Hera 6'));
      await emu.elapse(300);
      try {
        await drop();   // (none left from a run before, in the editor or on the FM-1)
        const r = await page.evaluate((nm) => window.__m1test.drawerPresetOnFm1('Hera 6', '', nm, 1, false, true), NAME);
        await check('drawer pick: the variant (its first effect only) is one of the editor\'s presets', !!r && r.values > 0, JSON.stringify(r));
        if (!r) return;
        const factory = await drawerNow();
        await check('drawer pick: Hera 6 plays its factory drawer, another chain than the variant\'s', !!factory && factory.structure !== r.structure, JSON.stringify(factory));
        const start = await T();
        await page.evaluate(() => window.__sent.splice(0));
        let h = null, span = 0, s = start;
        await emu.key(C4, true);
        try {
          await emu.elapse(400);
          // 100 ms before the pick, its frames and the switch (the act: until DRAWER_NOW confirmed it), 300 ms after
          h = await heardAround('drawer-pick', 100, 300, async () => {
            const t0 = await emu.ms();
            await page.evaluate(() => [...document.querySelectorAll('.preset-name')].find((b) => (b.closest('[data-asm], .asm-card, .card')?.textContent ?? '').includes('Hera 6'))?.click());
            await page.locator('.ctx-fixed [role="menuitem"]', { hasText: NAME }).first().click({ timeout: 3000 }).catch(() => {});
            s = (await until(async () => { const x = await T(); return x.drawerPicks > start.drawerPicks && !x.uploadPending ? x : null; }, 8000)) ?? (await T());
            span = (await emu.ms()) - t0;
          });
        } finally {
          await emu.key(C4, false);
          await emu.elapse(150);   // (the key up before the next press of it: a press of a key still held is no press)
        }
        const sent = (await page.evaluate(() => window.__sent.splice(0))).map((x) => x[1]);
        const detail = `picks ${s.drawerPicks - start.drawerPicks}, uploads ${s.uploads - start.uploads}${s.uploadPending ? ' (one pending)' : ''}; sent ${[...new Set(sent)].map((c) => c.toString(16)).join(' ')}; status ${s.status}`;
        await check('drawer pick: it went as PRESET_PUT2 and PRESET_LOAD, confirmed by DRAWER_NOW, and no upload',
          s.drawerPicks === start.drawerPicks + 1 && s.uploads === start.uploads && !s.uploadPending && sent.includes(0x04) && sent.includes(0x0c) && !sent.includes(0x10) && !sent.includes(0x11), detail);
        const now = await drawerNow();
        await check('drawer pick: the editor\'s Hera 6 drawer holds the variant\'s chain', !!now && now.structure === r.structure && JSON.stringify(now.effects) === JSON.stringify(r.effects), JSON.stringify(now));
        // (a click is a step from one sample to the next: against the settled sound's own before the pick)
        const settled = h.jump(-span - 100, -span), step = h.jump(-span, 300), before = h.peak(-span - 100, -span), after = h.peak(200, 300);
        const heard = `before ${before}, settled step ${settled}, largest step across ${step}, lowest ${h.low(-span, 0)} at ${h.lowAt(-span, 0)} ms, after ${after} (${span} ms from the click to DRAWER_NOW)`;
        await loudCheck('drawer pick: the held note sounds before the pick', before, before > QUIET, heard);
        await check('drawer pick: the switch fades the old patch out with no click (no sample step 4 times the settled sound\'s)', step <= settled * 4 + 64, heard);
        await check('drawer pick: the held note ends at the switch (an engine load, as a palette switch)', after <= QUIET, heard);
        await emu.snap('drawer-pick');
        const p0 = await emu.notePeak();
        await loudCheck('drawer pick: a key after it plays through the rebuilt drawer', p0, p0 > 0, `peak ${p0}`);
        // a live edit by the rebuilt patch's module index: the variant's effect's first row from the editor, to a value
        // within its range (the editor keeps every value in range since 1.36.1, #1665: a lower one past its min, such as
        // the Drive's drive at 1, its min, halved, is put back to the value it holds, which is no edit and sends nothing)
        await page.evaluate(() => window.__sent.splice(0));
        const edited = await page.evaluate(() => {
          const p = JSON.parse(window.__m1test.patchJson());
          const hera = p.assemblies.find((a) => a.label === 'Hera 6');
          const fx = p.assemblies.find((a) => a.chain && a.params?.length);   // (the rebuilt drawer's effect: it keeps its assembly id, D-1698)
          const row = fx?.params[0];
          if (!hera || !row) return null;
          const now = () => JSON.parse(window.__m1test.patchJson()).modules.find((x) => x.id === row.module).params[row.param] ?? 0;
          const from = now();
          window.__m1test.param(row.module, row.param, from === 0 ? 0.25 : from * 0.5);
          if (now() === from) window.__m1test.param(row.module, row.param, from * 1.5);   // (half was past its min)
          return { effect: fx.label, module: row.module, param: row.param, from, to: now() };
        });
        await emu.elapse(400);
        const s2 = await T(), sent2 = (await page.evaluate(() => window.__sent.splice(0))).map((x) => x[1]);
        await check('drawer pick: a live edit of the new effect after it goes as PARAM, no upload', !!edited && edited.to !== edited.from && sent2.includes(0x20) && !sent2.includes(0x10) && s2.uploads === start.uploads && !s2.uploadPending,
          `${JSON.stringify(edited)}; sent ${[...new Set(sent2)].map((c) => c.toString(16)).join(' ')}; uploads ${s2.uploads - start.uploads}`);
      } finally {
        await drop();
        await openSynced('Hera 6');
      }
    },
    // The owner's report (2026-12-05, D-1239, D-1699): under Live, Hera 6 picks a drawer preset without the factory
    // Compressor (its Drive only), then factory Init, whose drawer ends in it. Both go to the FM-1 as PRESET_LOAD (D-1698)
    // and the drawer is rebuilt each time; the rebuilt card is named Compressor, as Init names it and as the FM-1 names it
    // from its built-in record (D-1249; until 1.37 the FX tab said Duck from the load's marks, then Compressor), and Save
    // finds the patch as opened (it made a new patch: the rebuilt effects' new ids read as a structure change)
    async compressorPick() {
      const NAME = 'ZZ NO COMP';
      const drawer = () => page.evaluate(() => {
        const p = JSON.parse(window.__m1test.patchJson());
        const all = (p.assemblies ?? []).filter(Boolean);
        const hera = all.find((a) => a.label === 'Hera 6');
        const d = all.find((a) => a.drawer && hera?.children?.includes(a.id));
        return { fx: (d?.children ?? []).map((id) => all.find((x) => x.id === id)?.label ?? ''), tab: [...document.querySelectorAll('.fx-tr')].map((e) => e.textContent) };
      });
      const drop = () => page.evaluate((nm) => window.__m1test.drawerPresetOnFm1('Hera 6', '', nm, 1, true, true), NAME).catch(() => {});
      /** preset `nm` picked from Hera 6's menu: how it went to the FM-1 (picks confirmed by DRAWER_NOW, uploads) */
      const pick = async (nm) => {
        const s0 = await T();
        await page.evaluate(() => [...document.querySelectorAll('.preset-name')].find((b) => (b.closest('[data-asm], .asm-card, .card')?.textContent ?? '').includes('Hera 6'))?.click());
        await page.locator('.ctx-fixed [role="menuitem"]', { hasText: nm }).first().click({ timeout: 3000 }).catch(() => {});
        const s = (await until(async () => { const x = await T(); return x.drawerPicks > s0.drawerPicks && !x.uploadPending ? x : null; }, 8000)) ?? (await T());
        await emu.elapse(300);
        return `picks ${s.drawerPicks - s0.drawerPicks}, uploads ${s.uploads - s0.uploads}; status ${s.status}`;
      };
      await check('compressor pick: Hera 6 opens, synced', await openSynced('Hera 6'));
      try {
        await drop();
        const r = await page.evaluate((nm) => window.__m1test.drawerPresetOnFm1('Hera 6', '', nm, 1, false, true), NAME);
        await check('compressor pick: a preset of Hera 6 without the factory Compressor (its Drive only) is one of the editor\'s presets', !!r && r.drawer === 1, JSON.stringify(r));
        if (!r) return;
        const one = await pick(NAME);
        const d1 = await drawer();
        await check('compressor pick: picking it goes as PRESET_LOAD; the drawer holds Drive', one.startsWith('picks 1, uploads 0') && JSON.stringify(d1.fx) === '["Drive"]', `${one}; ${JSON.stringify(d1)}`);
        const two = await pick(r.from);
        await sleep(1500);   // (the load's marks on the FX tab: what it shows after them is the cards' names)
        const d2 = await drawer();
        await check(`compressor pick: then ${r.from} goes as PRESET_LOAD; the rebuilt drawer is Drive, Delay, Reverb, Compressor (no Duck)`,
          two.startsWith('picks 1, uploads 0') && JSON.stringify(d2.fx) === '["Drive","Delay","Reverb","Compressor"]' && !d2.tab.some((t) => t.includes('Duck')), `${two}; ${JSON.stringify(d2)}`);
        const plan = await page.evaluate(async () => {
          const { planSave, saveBase } = await import('/src/patch-save.ts');
          const p = JSON.parse(window.__m1test.patchJson());
          const base = saveBase(p, '', []);
          return base && planSave(p, base.patch);
        });
        await check('compressor pick: Save finds Hera 6 as opened (no new patch, nothing to save over)', !!plan && plan.patch === '' && !plan.devices.length, JSON.stringify(plan));
      } finally {
        await drop();
        await openSynced('Hera 6');
      }
    },
    // #103, #943, D-970/D-1425: the candidates' switch with Live on. A = Init; Duplicate makes B, heard, and K1..K4 turned
    // down on the FM-1 edit B (Init's ADSR: attack, decay and release to their shortest, the sustain to about a third).
    // Values only: each switch sends PARAM frames and no upload, each stop sounds as it did, and B keeps its edits across
    // the switch. "Sounds as it did" is the level the held note settles to (heldPeak), which tells A from B (0.7 against
    // 0.24 of the oscillator); the peak of B's 2 ms attack depended on the free oscillator's phase at the press (#1485)
    async abFlip() {
      // (Tempo: Patch for this one, D-907: with the global tempo, Main's tempo row on the FM-1 moves no patch value, and the
      // flip is about the patch's own values; the setting as it was at the end, whatever failed)
      const tempoPatch = (on) => page.evaluate((p) => {
        const b = document.getElementById('tempo-btn');
        if (b && (b.getAttribute('aria-pressed') === 'true') === p) b.click();
      }, on);
      const was = await tempoSetting();
      await tempoPatch(true);
      const commands = async (label) => {
        await page.keyboard.press('/');
        await page.waitForSelector('#commands[open]', { timeout: 2000 });
        await page.fill('#commands-input', label);
        await page.keyboard.press('Enter');
        await page.waitForFunction(() => !document.querySelector('#commands[open]'), null, { timeout: 2000 * SLACK }).catch(() => {});
        await sleep(300);   // (the page's own settle after the dialog closes: an Alt+B at once was lost, 2026-11-04)
      };
      const values = async () => JSON.stringify(JSON.parse(await patchJson()).modules.map((m) => [m.id, m.params, m.att ?? null, !!m.bypass]));
      const heard = () => page.evaluate(() => [...document.querySelectorAll('#snapshot-strip .snap')].map((r) => r.dataset.letter + (r.getAttribute('aria-current') === 'true' ? '*' : '')).join(' '));
      try {
        await check('a/b: Init opens, synced', await openSynced('Init'));
        const a = await values();
        const pA = await emu.heldPeak();
        await commands('Duplicate this candidate');
        await check('a/b: Duplicate makes B, a copy of A, heard', (await until(async () => (await heard()) === 'A B*', 3000)) && (await values()) === a, await heard());
        for (const [k, n] of [[ENC.k1, -40], [ENC.k1 + 1, -40], [ENC.k1 + 2, -10], [ENC.k4, -40]]) await emu.turn(k, n);
        await check('a/b: K1..K4 on the FM-1 change the editor\'s patch (B)', !!(await until(async () => (await values()) !== a, 3000)));
        await emu.elapse(800);
        const pB = await emu.heldPeak();
        const b = await values();   // (B as edited)
        await loudCheck('a/b: B as edited holds a level of its own, apart from A\'s', pB, pB > QUIET && Math.abs(pA - pB) > 0.15 * (pA + pB), `A ${pA}, B ${pB}`);
        const flip = async (to, want, peak) => {
          await page.evaluate(() => window.__sent.splice(0));
          await page.keyboard.press('Alt+KeyB');
          const s = await until(async () => { const x = await T(); return x.chip === 'synced' ? x : null; }, 3000);
          // (the values flipped and their PARAM frames out; then a moment more, for an upload that should not come)
          await until(async () => (await values()) === want && (await page.evaluate(() => window.__sent.some((x) => x[1] === 0x20))), 3000);
          await emu.elapse(400);
          const sent = (await page.evaluate(() => window.__sent.splice(0))).map((x) => x[1]);
          await check(`a/b: Alt+B to ${to}: the editor plays ${to}`, (await values()) === want);
          await check(`a/b: Alt+B to ${to}: PARAM frames and no upload`, sent.includes(0x20) && !sent.includes(0x10) && !sent.includes(0x11), `sent ${sent.map((c) => c.toString(16)).join(' ')}`);
          await check(`a/b: Alt+B to ${to}: still synced`, !!s, `chip ${(await T()).chip}`);
          const p = await emu.heldPeak();
          await loudCheck(`a/b: Alt+B to ${to}: the FM-1 sounds as ${to} did`, p, Math.abs(p - peak) <= Math.max(QUIET, 0.15 * peak), `peak ${p}, ${to} was ${peak} (A ${pA}, B ${pB})`);
        };
        await flip('A', a, pA);
        await flip('B', b, pB);   // (B's edits kept across the switch, D-1425)
        await emu.snap('ab-flip');
        await shot('ab-flip');
      } finally {
        if (was.mode === 'global') await setTempo(was);   // (Global again, at the global tempo it had; Patch stays)
      }
    },
    async paletteFm1() {   // #1196: the palette from the FM-1's own panel: a hold-save, the overview, a switch stopped and at the bar line
      const palette = await patchButton();
      const playKey = async (k, ms) => {
        await paletteKey(BLACK[k], ms);
        await emu.elapse(200);
      };
      const savedTo = async (pos) => {
        await emu.waitText(`PALETTE ${pos}`, 2000);
        const message = await headerMessage();
        return message.includes('SAVED: SLOT ') && message.endsWith(`, PALETTE ${pos}`) ? message : null;
      };
      // the editor's patch runs (Live): a hold-save stores it into a free slot first, named as the editor named it (PALETTE
      // NAME after each Live upload, D-1321)
      await check('palette: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await playKey(2, 1300);
      const s3 = await savedTo(3);
      const slot3 = Number(s3?.match(/SLOT (\d+)/)?.[1] ?? 0);
      await check('palette: palette black key 3 held 1 s: the editor\'s patch into a free slot and palette 3', !!s3 && slot3 > 0, s3 ?? (await emu.texts()).join(' | '));
      const name3 = '808 KIT', sound3 = await soundName(await patchJson());
      await check('palette: the stored slot is named as the editor\'s patch and plays on', await emu.waitText(name3, 2000));
      await check('palette: a second sound opens, synced', await openSynced('8 Lire'));
      await playKey(0, 1300);
      const s1 = await savedTo(1);
      const slot1 = Number(s1?.match(/SLOT (\d+)/)?.[1] ?? 0);
      const name1 = '8 LIRE';
      await check('palette: palette 1 saved the same way, another slot', !!s1 && slot1 > 0 && slot1 !== slot3, s1 ?? '');
      // Palette open: the sidebar of the 8 positions, each black key named by its preset or scene, else by its patch (8
      // Lire and the 808 Kit on their Init presets: their patches' names), cut at its end to the key (D-942); an empty key
      // has no name
      await emu.key(palette, true);
      await emu.elapse(palette === B.home ? 600 : 900);
      const view = await emu.texts();
      await emu.snap('palette-overview');
      await emu.key(palette, false);
      await emu.elapse(400);
      await check('palette: held: the sidebar names palette 1 and 3 on their keys, no title, no EMPTY', view.includes(name1) &&
        view.includes(name3) && !view.includes('PALETTE') && !view.some((t) => t.includes('EMPTY')), view.join(' | '));
      await check('palette: released: the sidebar closes, the device page is back', (await emu.waitOwnPage(2000)) && !(await emu.texts()).includes(name3),
        (await emu.texts()).join(' | '));
      // a tap, stopped: at once
      await playKey(2, 150);
      await check('palette: palette black key 3 tapped, stopped: palette 3 plays at once', (await emu.waitText(name3, 1500)) && !(await emu.text('NEXT:')));
      const d0 = await emu.diagWords(202);
      await check('palette: the stopped switch loaded without a bar line (DIAG 202: run tick -1)', d0[0] === 0xFFFFFFFF && d0[2] >= 1, d0.join(' '));
      // an empty position: nothing changes, the bar says so
      await playKey(5, 150);
      // (the patch stays: no switch counted, DIAG 202, and the footer still names the 808 Kit's sound: by its engine's preset
      // since firmware 1.34, D-1694, no longer the patch's name)
      await check('palette: an empty position tapped: PALETTE 6 EMPTY: HOLD KEY, the patch stays', (await waitMessage('PALETTE 6 EMPTY: HOLD KEY', 1500)) && (await emu.diagWords(202))[2] === d0[2] && (await emu.text(sound3)), sound3);
      // playing: the switch waits for the bar line, NEXT: shows meanwhile
      await emu.tap(B.play);
      await emu.elapse(700);
      await playKey(0, 150);
      // (an entry on its Init preset is named by its patch alone: NEXT: 1 8 LIRE, D-942)
      const waiting = await emu.waitFor(async () => (await emu.texts()).includes(`NEXT: 1 ${name1}`), 1500);
      await check('palette: playing, palette 1 tapped: NEXT: 1 8 LIRE while it waits', waiting, (await emu.texts()).join(' | '));
      await check('palette: then palette 1 plays (at the bar line)', (await emu.waitFor(async () => !(await emu.text('NEXT:')), 4000)) && (await emu.text(name1)));
      const d1 = await emu.diagWords(202);
      await check('palette: the switch loaded on a bar line (DIAG 202: the run tick a whole number of bars)',
        d1[2] === d0[2] + 1 && (d1[0] | 0) > 0 && d1[1] > 0 && d1[0] % d1[1] === 0, `run tick ${d1[0] | 0}, bar ${d1[1]} ticks, switches ${d1[2]}`);
      // the same key again cancels; a patch turn during the wait cancels too (another patch change)
      await playKey(2, 150);
      await check('palette: palette 3 tapped: NEXT: 3', await emu.waitText('NEXT: 3', 1500));
      await playKey(2, 150);
      await emu.elapse(300);
      await check('palette: palette 3 tapped again: cancelled, palette 1 plays on', !(await emu.text('NEXT:')) && (await emu.text(name1)));
      await emu.elapse(2500);
      const d2 = await emu.diagWords(202);
      await check('palette: the cancelled switch never loaded', d2[2] === d1[2] && (await emu.text(name1)), `switches ${d2[2]}`);
      await emu.tap(B.play);
      await emu.snap('palette');
    },
    async paletteNames() {   // D-942 (amended 2026-12-09): the FM-1 names an entry by its preset alone, no patch name
      const palette = await patchButton();
      const playKey = async (k, ms) => {
        await paletteKey(BLACK[k], ms);
        await emu.elapse(200);
      };
      // Silver Box with its engine on a factory preset (the one after Init, #432), held into palette 2
      await check('palette names: Silver Box opens, synced', await openSynced('Silver Box'));
      const factory = await factoryPresets('Silver Box');
      const preset = factory[factory.findIndex((x) => x.name === 'Init') + 1]?.name.toUpperCase();
      await emu.turn(ENC.preset, 1);
      await check(`palette names: PRESET turned: its engine plays ${preset}`, !!preset && (await emu.waitText(`PRESET ${preset}`, 2000)));
      await emu.elapse(1600);
      await playKey(1, 1300);
      await check('palette names: palette black key 2 held 1 s: saved to palette 2', await emu.waitText('PALETTE 2', 2000), (await emu.texts()).join(' | '));
      await check('palette names: 8 Lire opens, synced', await openSynced('8 Lire'));
      await playKey(0, 1300);
      await check('palette names: saved to palette 1', await emu.waitText('PALETTE 1', 2000));
      await emu.elapse(1600);
      // Palette open: the sidebar names palette 2 by its preset alone, cut at its end to the key (D-942)
      await emu.key(palette, true);
      await emu.elapse(palette === B.home ? 600 : 900);
      const view = await emu.texts();
      await emu.snap('palette-names-overview');
      await emu.key(palette, false);
      await emu.elapse(400);
      await check(`palette names: key 2 reads ${preset} (or its start), no SILVER BOX`, view.some((t) => t.length >= 3 && preset.startsWith(t))
        && !view.some((t) => t.includes('SILVER BOX')), view.join(' | '));
      await check('palette names: key 1 names 8 Lire, no EMPTY', view.includes('8 LIRE') && !view.some((t) => t.includes('EMPTY')), view.join(' | '));
      // playing, palette 2 tapped: the bar's NEXT: names it the same way while it waits
      await emu.tap(B.play);
      await emu.elapse(700);
      await playKey(1, 150);
      const next = await emu.waitFor(async () => (await emu.texts()).includes(`NEXT: 2 ${preset}`), 1500);
      await emu.snap('palette-names-next');
      await check(`palette names: NEXT: 2 ${preset} while it waits`, next, (await emu.texts()).join(' | '));
      await check('palette names: then palette 2 plays', (await emu.waitFor(async () => !(await emu.text('NEXT:')), 4000)) && (await emu.text('SILVER BOX')));
      await emu.tap(B.play);
    },
    // #1481 (D-1800..D-1802, D-1470): a scene: Silver Box held into palette 2 with its engine on a factory preset, the entry
    // made a scene (DROP, at the bar line), the engine turned on to the next preset. Stopped, palette 2 tapped loads the
    // scene's preset in place at once; playing, it waits for the bar line and loads it in one pass (DIAG 202 words 3..7:
    // the scenes counted, its bar line, the samples ahead, the time until heard, the halves and the devices), no switch
    // counted and the slot kept. palette black key 2 held 1 s over the scene writes the preset playing into it, no slot
    // written. Then six engines (the 1.40.0 rig check's patch, stored in a free slot, palette 6) and two scenes of all six
    // (palette 7 SIX, palette 8 BACK), recalled with four keys held while playing: every device loads, and the sound has
    // them all within one audio half of the pass's start (the voices and unison kept: no patch reload, D-1800). The
    // palette and the slot are put back after
    async paletteScene() {
      const pos = 1, NAME = 'DROP';
      const playKey = async (k, ms) => {
        await paletteKey(BLACK[k], ms);
        await emu.elapse(200);
      };
      const entry = () => page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
      /** six engines in a free slot and two scenes of all six (the 1.40.0 rig check's, build/release-1.40.0 r5): SIX puts
       *  each on its second factory preset after Init, BACK on its first, as the patch was stored. Palette 6 plays the
       *  slot, then SIX and BACK are recalled at the bar line with four keys held */
      const sixScenes = async () => {
        const made = await page.evaluate(async () => {
          const { newPatch, connect } = await import('/src/patch.ts');
          const { DEFS } = await import('/src/modules.ts');
          const { insertAssembly } = await import('/src/assembly.ts');
          const { FACTORY } = await import('/src/assemblies.ts');
          const { wireEngine } = await import('/src/engines.ts');
          const { applyPreset, presetsOf } = await import('/src/device-presets.ts');
          const { entryOf } = await import('/src/preset-fit.ts');
          const p = newPatch(DEFS);
          p.name = 'SCENE SIX';
          const out = p.modules.find((m) => m.type === 'output');
          const used = ['basic poly', 'mono lead', 'Silver Box', 'supersaw stack', 'drift poly', 'Briefcase 3'].map((name, i) => {
            const a = insertAssembly(p, DEFS, FACTORY.find((d) => d.name === name), 300, 900 * i);
            wireEngine(p, a);
            if (i) connect(p, DEFS, a.outputs[0], { module: out.id, port: i & 1 ? 'r' : 'l' });
            return a;
          });
          const put = (k) => used.every((a) => {
            const x = presetsOf(p, a).filter((q) => q.factory && q.name !== 'Init')[k];
            return !!x && applyPreset(p, a, x);
          });
          if (!put(0)) return null;
          const json = JSON.stringify(p), bytes = window.__m1test.binFor(json);
          const scene = (k, name) => (put(k), { ...entryOf(p, 0, 'SCENE SIX'), scene: { name, atOnce: false } });
          return { json, bytes, six: scene(1, 'SIX'), back: scene(0, 'BACK') };
        });
        await check('palette scene: six engines: the patch and both scenes made (each engine has two factory presets)', !!made);
        if (!made) return;
        const free = (await page.evaluate(() => window.__m1test.slots())).find((s) => !s.used)?.slot;
        await check('palette scene: six engines: the FM-1 has a free slot', free !== undefined);
        if (free === undefined) return;
        const P = [5, 6, 7], kept = await page.evaluate((ps) => Promise.all(ps.map((k) => window.__m1test.paletteEntry(k))), P);
        const late = async () => (await emu.diagWords(119))[2];
        const KEYS = [WHITE[0], WHITE[4], WHITE[7], WHITE[9]];
        try {
          await page.evaluate(async ([slot, m, ps]) => {
            await window.__m1test.storeBin(slot, 'SCENE SIX', m.bytes);
            const plain = window.__m1test.entryFor(slot, 'SCENE SIX', m.json);
            await window.__m1test.putPaletteEntry(ps[0], { ...plain, devices: [] });
            await window.__m1test.putPaletteEntry(ps[1], { ...m.six, slot });
            await window.__m1test.putPaletteEntry(ps[2], { ...m.back, slot });
          }, [free, made, P]);
          await playKey(P[0], 150);
          await check('palette scene: six engines: palette 6 plays the stored patch', await emu.waitFor(async () => (await T()).slot === free, 6000), JSON.stringify(await T()));
          await emu.elapse(1600);
          await emu.tap(B.play);
          await emu.elapse(700);
          for (const k of KEYS) await emu.key(k, true);
          await emu.elapse(1000);
          for (const [k, name] of [[P[1], 'SIX'], [P[2], 'BACK']]) {
            const l0 = await late(), d0 = await emu.diagWords(202);
            await playKey(k, 150);
            const shown = await emu.waitFor(async () => emu.text(`SCENE ${k + 1}: ${name}`), 6000);
            await emu.elapse(1500);
            const d = await emu.diagWords(202), l1 = await late();
            const timing = `bar line ${d[4] | 0}, heard ${d[6]} us into the pass over ${d[7] & 255} halves, the whole pass ${d[7] >>> 24} halves, ${d[7] >> 8 & 255} devices loaded, ${d[7] >> 16 & 255} left out, ${l1 - l0} late halves`;
            console.log(`  palette scene: six engines, ${name}: DIAG 202: ${timing}`);
            await check(`palette scene: six engines: ${name} at the bar line, all 6 loaded, heard within one audio half (DIAG 202)`,
              shown && d[3] === d0[3] + 1 && (d[4] | 0) > 0 && d[2] === d0[2] && (d[7] >> 8 & 255) === 6 && (d[7] >> 16 & 255) === 0 && (d[7] & 255) <= 1, timing);
          }
        } finally {
          for (const k of KEYS) await emu.key(k, false).catch(() => {});
          await emu.tap(B.play).catch(() => {});
          await page.evaluate(async ([ps, es, slot]) => {
            for (let i = 0; i < ps.length; i++) await window.__m1test.putPaletteEntry(ps[i], es[i]);
            await window.__m1test.eraseSlot(slot);
          }, [P, kept, free]).catch(() => {});
        }
      };
      await check('palette scene: Silver Box opens, synced', await openSynced('Silver Box'));
      const factory = await factoryPresets('Silver Box'), at = factory.findIndex((x) => x.name === 'Init');
      const A = factory[at + 1]?.name.toUpperCase(), Bn = factory[at + 2]?.name.toUpperCase();
      if (!A || !Bn) return skip('palette scene: a scene recalled in place', 'Silver Box has fewer than two factory presets after Init');
      const was = await entry();
      try {
        await emu.turn(ENC.preset, 1);
        await check(`palette scene: PRESET turned: its engine plays ${A}`, await emu.waitText(`PRESET ${A}`, 2000));
        await emu.elapse(1600);
        await playKey(pos, 1300);
        await check('palette scene: palette black key 2 held 1 s: saved to palette 2', await emu.waitText('PALETTE 2', 2000), (await emu.texts()).join(' | '));
        await emu.elapse(1600);
        const e0 = await entry();
        await check(`palette scene: palette 2 names ${A}`, !!e0 && e0.devices.some((d) => d.name.toUpperCase() === A), JSON.stringify(e0));
        await page.evaluate(([p, e]) => window.__m1test.putPaletteEntry(p, e), [pos, { ...e0, scene: { name: NAME, atOnce: false } }]);
        const e1 = await entry();
        await check(`palette scene: palette 2 reads back as scene ${NAME}, at the bar line`, e1?.scene?.name === NAME && e1.scene.atOnce === false && e1.slot === e0.slot, JSON.stringify(e1));
        const slot = (await T()).slot;
        /** the footer names preset `x`: after a scene the patch has unsaved changes, so the edited dot (EDITED in the screen
         *  as text, D-1497) comes first and the footer may cut the name's end */
        const plays = async (x) => (await emu.text(x)) || (await emu.texts()).some((t) => t.startsWith('EDITED ') && t.length > 12 && x.startsWith(t.slice(7)));
        const turnOn = async (what) => {
          await emu.turn(ENC.preset, 1);
          await check(`palette scene: ${what}: PRESET turned on: ${Bn}`, await emu.waitText(`PRESET ${Bn}`, 2000));
          await emu.elapse(1600);
        };
        await turnOn('stopped');
        const d0 = await emu.diagWords(202);
        await playKey(pos, 150);
        const shown0 = await emu.waitText(`SCENE 2: ${NAME}`, 1500);
        await emu.snap('palette-scene');
        await check(`palette scene: stopped, palette 2 tapped: SCENE 2: ${NAME} at once`, shown0, (await emu.texts()).join(' | '));
        const d1 = await emu.diagWords(202);
        await check('palette scene: stopped: one scene counted, no bar line, no switch (DIAG 202)', d1[3] === d0[3] + 1 && d1[4] === 0xFFFFFFFF && d1[2] === d0[2] && (d1[7] >> 8 & 255) >= 1 && (d1[7] >> 16 & 255) === 0, d1.join(' '));
        await emu.elapse(1600);
        await check(`palette scene: the engine plays ${A} again, the same slot`, (await plays(A)) && (await T()).slot === slot, (await emu.texts()).join(' | '));
        await turnOn('playing');
        await emu.tap(B.play);
        await emu.elapse(700);
        await playKey(pos, 150);
        const shown1 = await emu.waitFor(async () => emu.text(`SCENE 2: ${NAME}`), 4000);
        await check(`palette scene: playing, palette 2 tapped: SCENE 2: ${NAME} at the bar line`, shown1, (await emu.texts()).join(' | '));
        const d2 = await emu.diagWords(202);
        const timing = `bar line ${d2[4] | 0}, ${d2[5]} samples ahead, pass ${d2[6]} us over ${d2[7] & 255} halves, ${d2[7] >> 8 & 255} devices loaded, ${d2[7] >> 16 & 255} left out`;
        console.log(`  palette scene: DIAG 202: ${timing}`);
        await check('palette scene: playing: loaded on a bar line in one pass, no switch counted (DIAG 202)',
          d2[3] === d1[3] + 1 && (d2[4] | 0) > 0 && d2[2] === d1[2] && d2[6] > 0 && (d2[7] >> 8 & 255) >= 1 && (d2[7] >> 16 & 255) === 0, timing);
        await emu.elapse(1600);
        await check(`palette scene: playing: the engine plays ${A}, the same slot, still running`, (await plays(A)) && (await T()).slot === slot, (await emu.texts()).join(' | '));
        // (the hold over the scene: the preset playing written into it, its name, when and slot kept)
        await emu.turn(ENC.preset, 1);
        await emu.waitText(`PRESET ${Bn}`, 2000);
        await emu.elapse(1600);
        await playKey(pos, 1300);
        await emu.elapse(1600);
        const e2 = await entry();
        await check(`palette scene: palette black key 2 held 1 s: scene ${NAME} now names ${Bn}, its slot and bar line kept`,
          e2?.scene?.name === NAME && e2.scene.atOnce === false && e2.slot === e0.slot && e2.devices.some((d) => d.name.toUpperCase() === Bn), JSON.stringify(e2));
        await emu.tap(B.play);
        await sixScenes();
      } finally {
        await page.evaluate(([p, e]) => window.__m1test.putPaletteEntry(p, e), [pos, was]).catch(() => {});
      }
    },
    async paletteEditor() {   // #1196: the editor's palette chips against the FM-1: collect, reorder, a click that switches at the bar line, Live follow
      const pal = async () => (await T()).palette;
      const chip = (pos) => pal().then((p) => p?.chips[pos]);
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => [s[1], s[3][0]]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      /** a pointer drag from the centre of `from` to the centre of `to` (CSS selectors), in steps, as a hand does it */
      const drag = async (from, to) => {
        const box = (s) => page.evaluate((sel) => { const b = document.querySelector(sel)?.getBoundingClientRect(); return b ? [b.x + b.width / 2, b.y + b.height / 2] : null; }, s);
        const a = await box(from), b = await box(to);
        if (!a || !b) return false;
        await page.mouse.move(a[0], a[1]);
        await page.mouse.down();
        for (let i = 1; i <= 8; i++) await page.mouse.move(a[0] + ((b[0] - a[0]) * i) / 8, a[1] + ((b[1] - a[1]) * i) / 8);
        await page.mouse.up();
        return true;
      };
      /** an add from the editor asks for a name only for an edited sound (owner 2026-11-30, D-1233: a sound that is exactly
       *  presets goes in with no question): the prompt, when it comes, answered with `name`, or its filled-in name with Enter */
      const acceptName = async (name) => {
        if (!(await page.waitForSelector('.name-prompt input', { timeout: 1500 }).catch(() => null))) return;
        if (name) await page.fill('.name-prompt input', name);
        await page.keyboard.press('Enter');
      };
      await check('palette editor: Silver Box opens, synced', await openSynced('Silver Box'));
      await check('palette editor: the chips are live with an FM-1 that keeps a palette (feature bit 31)', !!(await until(async () => (await pal())?.linked, 4000)));
      // a clean palette: each full chip's × (one empty PUT each)
      await page.evaluate(() => { for (const x of document.querySelectorAll('#snap-column .pal-x')) x.click(); });
      await check('palette editor: × empties every position', !!(await until(async () => (await pal()).chips.every((c) => c.state === 'empty'), 6000)), JSON.stringify((await pal()).chips.map((c) => c.state)));
      // another program on the computer asks the FM-1 HELLO (a second editor window, m1_link.py): after any HELLO the FM-1
      // sends PALETTE_NOW unasked only once asked again, so the editor reads the palette again on the INFO it hears (the
      // 1.26.3 candidate's gate lost every chip update after such a HELLO, #1196); the checks below need the chips to follow
      const before = await sentSince(0).then((s) => s.filter((x) => x[0] === 0x1e && x[1] === 0).length);
      await page.evaluate(async () => {
        const a = await navigator.requestMIDIAccess({ sysex: true });
        for (const o of a.outputs.values()) if (/FM-1|Matryoshka/i.test(o.name ?? '')) o.send([0xf0, 0x7d, 0x4d, 0x31, 0x01, 0xf7]);
      });
      await check('palette editor: another program\'s HELLO: the editor reads the palette again (GET)', !!(await until(async () => (await sentSince(0)).filter((x) => x[0] === 0x1e && x[1] === 0).length > before, 3000)));
      // Add to palette in Commands: the current patch into position 1
      await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
      await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
      await page.type('#commands-input', 'add to palette');
      await page.keyboard.press('Enter');
      await acceptName();
      // (the name: the patch's, plus the heard candidate's letter when the set holds more than one, D-1240, as on the 808 Kit below;
      // a run's earlier scenarios can leave Silver Box with candidates)
      await check('palette editor: Commands > Add to palette puts the patch into palette 1', !!(await until(async () => (await chip(0))?.name.startsWith('SILVER BOX'), 6000)), JSON.stringify(await chip(0)));
      const silverName = (await chip(0))?.name;
      // a patch this FM-1 has not got, dragged from Library > Patches onto chip 4: its device set to a preset only this
      // browser has (Mine), so the drop sends that preset (PRESET_PUT), stores the patch into a free slot (SLOT), then PUTs
      // (owner 2026-11-23: adding to the palette saves on the FM-1 the presets it needs)
      const mine = await page.evaluate(async () => {
        const { savePatch } = await import('/src/saved.ts');
        const { addUserPreset, currentValues } = await import('/src/device-presets.ts');
        const { paletteDevices } = await import('/src/preset-fit.ts');
        const { structureOf } = await import('/src/structure.ts');
        const p = { ...JSON.parse(window.__m1test.patchJson()), name: 'Pal Test' };
        // (Silver Box with its Output's level changed, a setting no device preset holds: Add to palette finds the Silver Box
        // slot by its structure, D-1227, and still stores it as a patch of its own)
        const out = p.modules.find((m) => m.type === 'output');
        if (out) out.params.level = 0.33;
        const name = `Pal ${Date.now() % 100000}`;   // (a name no earlier run left on the FM-1)
        for (const a of p.assemblies ?? []) {
          const structure = structureOf(p, a), was = a.preset;
          a.preset = name;
          if (!paletteDevices(p).some((d) => d.name === name)) { a.preset = was; continue; }
          const values = currentValues(p, a);
          addUserPreset(structure, name, values);
          savePatch(p);
          return { structure, name, values };
        }
        return null;
      });
      await check('palette editor: Pal Test has a device set to a preset only this browser has', !!mine);
      await page.click('#view-switch [data-view="library"]');
      await page.waitForSelector('#lib-patches .patch-drag-source', { timeout: 5000 });
      const sel = await page.evaluate(() => {
        const s = [...document.querySelectorAll('#lib-patches .patch-drag-source')].find((e) => e.textContent === 'Pal Test');
        if (s) s.id = 'pal-test-row';
        return !!s;
      });
      const t0 = await now();
      await check('palette editor: Pal Test dragged from Your patches onto chip 4', sel && (await drag('#pal-test-row', '.lib-dock .pal-chip[data-pos="3"]')));
      await acceptName();
      await check('palette editor: chip 4 holds PAL TEST', !!(await until(async () => (await chip(3))?.name === 'PAL TEST', 15000)), JSON.stringify(await chip(3)));
      await check('palette editor: its entry names the browser-only preset', !!mine && !!(await chip(3))?.presets.includes(mine.name), JSON.stringify(await chip(3)));
      const sent = await sentSince(t0);
      const presetAt = sent.findIndex((s) => s[0] === 0x2f), slotAt = sent.findIndex((s) => s[0] === 0x13), putAt = sent.findIndex((s) => s[0] === 0x1e && s[1] === 2);
      await check('palette editor: the drop sent the preset (PRESET_PUT), stored the patch (SLOT), then put it (PALETTE PUT)', presetAt >= 0 && slotAt > presetAt && putAt > slotAt, JSON.stringify(sent.map((s) => s[0].toString(16))));
      const held = mine ? await page.evaluate((m) => window.__m1test.fm1Preset(m.structure, m.name), mine) : null;
      await check('palette editor: the FM-1 holds that preset, its values as the editor\'s', !!held && held.length === mine.values.length && held.every((v, i) => Math.abs(v - mine.values[i]) < 1e-4), JSON.stringify(held?.length ?? null));
      await page.click('#view-switch [data-view="patch"]');
      // a chip dragged onto an empty one: one ORDER
      const t1 = await now();
      await drag('#snap-column .pal-chip[data-pos="0"]', '#snap-column .pal-chip[data-pos="5"]');
      await check('palette editor: chip 1 dragged onto chip 6 moves it there', !!(await until(async () => (await chip(5))?.name === silverName && (await chip(0))?.state === 'empty', 6000)));
      await check('palette editor: the move was one ORDER', (await sentSince(t1)).filter((s) => s[0] === 0x1e && s[1] === 3).length === 1);
      // playing: a click on chip 4 waits for the bar line (NEXT), then the FM-1 plays it and the editor, under Live, opens its
      // copy without sending it back (no COMMIT)
      await emu.tap(B.play);
      await emu.elapse(600);
      const t2 = await now();
      await page.click('#snap-column .pal-chip[data-pos="3"]');
      await check('palette editor: a click while playing: the FM-1 waits for the bar line (NEXT on chip 4)', !!(await until(async () => (await pal()).next === 3, 3000)) || (await pal()).cur === 3);
      // (the FM-1's footer names Pal Test's sound by the preset its Silver Box is set to, the browser-only one: D-1694, firmware
      // 1.34; the patch's name only while no engine is named)
      const palSound = mine ? mine.name.toUpperCase() : 'PAL TEST';
      await check(`palette editor: then palette 4 plays on the FM-1 (its sound named ${palSound})`, !!(await until(async () => (await pal()).cur === 3, 6000)) && (await emu.waitText(palSound, 3000)));
      await check('palette editor: under Live the editor follows to its copy, Pal Test', !!(await until(async () => (await T()).patch === 'Pal Test', 4000)), (await T()).patch);
      await check('palette editor: following sent the patch nowhere (no COMMIT)', !(await sentSince(t2)).some((s) => s[0] === 0x11));
      await emu.tap(B.play);
      const addInCommands = async () => {
        await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
        await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
        await page.fill('#commands-input', 'add to palette');
        await page.keyboard.press('Enter');
        await acceptName();
      };
      const paletteTap = async (k) => {
        await paletteKey(BLACK[k], 150);
        await emu.elapse(200);
      };
      // a switch to a sound of another instrument (owner 2026-11-24: "if you switch to a palette item that does not use the
      // current instrument, whether you switch using the fm1 or by clicking the palette button, the fm1 switches to that
      // instrument but the editor does not switch with it"): an edited drum kit (no saved patch or factory slot holds it)
      // into palette 1, then switches between it and Pal Test by a chip click and by a palette key on the FM-1, also
      // after another patch was opened from the Library (which forgets the candidates that held the kit); the editor follows
      // each, Live stays on
      const outLevel = () => page.evaluate(() => JSON.parse(window.__m1test.patchJson()).modules.find((m) => m.type === 'output')?.params.level ?? null);
      await check('palette editor: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await page.evaluate(() => { const out = JSON.parse(window.__m1test.patchJson()).modules.find((m) => m.type === 'output'); window.__m1test.param(out.id, 'level', 0.37); });
      await addInCommands();
      await check('palette editor: Add to palette puts the edited 808 Kit into palette 1', !!(await until(async () => (await chip(0))?.name.startsWith('808 KIT'), 6000)), JSON.stringify(await chip(0)));
      await page.click('#snap-column .pal-chip[data-pos="3"]');
      await check(`palette editor: chip 4 clicked on the 808 Kit: the FM-1 plays Pal Test (its sound named ${palSound})`, !!(await until(async () => (await pal()).cur === 3, 4000)) && (await emu.waitText(palSound, 3000)));
      await check('palette editor: and the editor follows to Pal Test, another instrument, Live on', !!(await until(async () => { const s = await T(); return s.patch === 'Pal Test' && s.live; }, 4000)), JSON.stringify(await T().then((s) => [s.patch, s.live, s.status])));
      await paletteTap(0);
      await check('palette editor: palette black key 1 on Pal Test: the FM-1 plays the 808 Kit', !!(await until(async () => (await pal()).cur === 0, 4000)) && (await emu.waitText('808 KIT', 3000)));
      await check('palette editor: and the editor follows to the edited 808 Kit, Live on', !!(await until(async () => { const s = await T(); return s.patch === '808 Kit' && s.live && Math.abs((await outLevel()) - 0.37) < 1e-6; }, 4000)), JSON.stringify(await T().then((s) => [s.patch, s.live, s.status])));
      await check('palette editor: Silver Box opens from the Library, synced (the candidates go)', await openSynced('Silver Box'));
      await paletteTap(0);
      await check('palette editor: palette black key 1 on Silver Box: the editor follows to the edited 808 Kit from the copy it kept, Live on', !!(await until(async () => { const s = await T(); return s.patch === '808 Kit' && s.live && s.palette?.cur === 0 && Math.abs((await outLevel()) - 0.37) < 1e-6; }, 6000)), JSON.stringify(await T().then((s) => [s.patch, s.live, s.status])));
      await paletteTap(3);
      await check('palette editor: palette black key 4 on the 808 Kit: the editor follows back to Pal Test, Live on', !!(await until(async () => { const s = await T(); return s.patch === 'Pal Test' && s.live && s.palette?.cur === 3; }, 6000)), JSON.stringify(await T().then((s) => [s.patch, s.live, s.status])));
      // candidates and the palette (#1262): Generate, hear C, Add to palette → a chip named after the patch and C; hear B,
      // a click on that chip: the editor hears C again, its candidates kept, Live still on
      const rows = () => page.evaluate(() => [...document.querySelectorAll('#snapshot-strip .snap')].map((r) => [r.dataset.letter, r.getAttribute('aria-current') === 'true']));
      const hearing = async () => (await rows()).find((r) => r[1])?.[0] ?? null;
      const base = (await T()).patch.toUpperCase();
      await page.click('#snap-generate');
      await check('palette editor: Generate makes candidates B to E', !!(await until(async () => (await rows()).length >= 5, 15000)), JSON.stringify(await rows()));
      await page.click('#snapshot-strip .snap[data-letter="C"]');
      await check('palette editor: a click on C: the editor hears C', !!(await until(async () => (await hearing()) === 'C', 3000)), String(await hearing()));
      const setSize = (await rows()).length;
      await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
      await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
      await page.fill('#commands-input', 'add to palette');
      await page.keyboard.press('Enter');
      const cName = `${base} C`;
      // (C is edited: the prompt holds the preset it was loaded from, which would save over that preset; given C's name)
      await acceptName(cName);
      /** chip `c` holds the sound heard as `name`: stored as a patch of that name, or on its slot with a preset of that name
       *  (a candidate that differs only in device preset values, owner 2026-11-24) */
      const holds = (c, name) => !!c && (c.name === name || c.presets.some((p) => p.toUpperCase() === name));
      const cPos = await until(async () => { const i = (await pal()).chips.findIndex((c) => holds(c, cName)); return i >= 0 ? i + 1 : null; }, 8000);
      await check(`palette editor: Commands > Add to palette from C: a chip named ${cName}, or with a preset of that name`, !!cPos, JSON.stringify((await pal()).chips.map((c) => [c.name, c.presets])));
      await shot('candidates-add-to-palette');
      await page.click('#snapshot-strip .snap[data-letter="B"]');
      await check('palette editor: a click on B: the editor hears B', !!(await until(async () => (await hearing()) === 'B', 3000)));
      if (cPos) await page.click(`#snap-column .pal-chip[data-pos="${cPos - 1}"]`);
      await check('palette editor: a click on the C chip: the FM-1 plays it', !!cPos && !!(await until(async () => (await pal()).cur === cPos - 1, 6000)));
      await check('palette editor: and the editor hears C again', !!(await until(async () => (await hearing()) === 'C', 4000)), String(await hearing()));
      await check('palette editor: its candidates kept', (await rows()).length === setSize, JSON.stringify(await rows()));
      await check('palette editor: Live still on', (await T()).live === true);
      // a full palette (#1258): Add to palette fills the empty positions, then says so beside the chips (a toast there, and
      // the status line) and offers a position to replace (the 1.26.3 editor said it only in the status line: unseen)
      for (let free = (await pal()).chips.findIndex((c) => c.state === 'empty'), n = 0; free >= 0 && n < 8; n++) {
        await addInCommands();
        await until(async () => (await chip(free))?.state !== 'empty', 8000);
        free = (await pal()).chips.findIndex((c) => c.state === 'empty');
      }
      await check('palette editor: Add to palette fills every empty position', (await pal()).chips.every((c) => c.state !== 'empty'), JSON.stringify((await pal()).chips.map((c) => c.state)));
      const FULL = 'Palette full: drag onto a chip to replace';
      /** the toast shown, its text, its action, and whether it sits on the sidebar's palette (just above it, across it) */
      const toast = () => page.evaluate(() => {
        const t = document.querySelector('.toast'), chips = document.querySelector('#snap-column .palette');
        if (!t) return null;
        const a = t.getBoundingClientRect(), b = chips?.getBoundingClientRect();
        return { text: t.querySelector('span')?.textContent ?? '', near: !!b && a.bottom <= b.top + 2 && b.top - a.bottom < 40 && a.right > b.left && a.left < b.right, button: t.querySelector('button:not(.toast-close)')?.textContent ?? '' };
      });
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      await addInCommands();
      const t3 = await until(async () => { const t = await toast(); return t?.text.startsWith('Palette full') ? t : null; }, 4000);
      await check('palette editor: Commands > Add to palette, palette full: a toast over the chips says so', !!t3?.near, JSON.stringify(t3 ?? await toast()));
      await check('palette editor: and the status line says so', (await statusText()) === FULL, await statusText());
      await page.evaluate(() => document.querySelector('.toast .toast-close')?.click());
      await page.click('#patch-menu-btn');
      await page.locator('.ctx-fixed [role="menuitem"]', { hasText: /^Add to palette$/ }).click({ timeout: 3000 }).catch(() => {});
      await acceptName();
      const t4 = await until(async () => { const t = await toast(); return t?.text.startsWith('Palette full') ? t : null; }, 4000);
      await check('palette editor: the patch menu\'s Add to palette, palette full: the toast over the chips, with Replace…', !!t4?.near && t4.button === 'Replace…', JSON.stringify(t4 ?? await toast()));
      await shot('palette-full-toast');
      // Replace… lists the positions; one picked takes the patch there (chip 6 holds SILVER BOX)
      await page.locator('.toast button', { hasText: 'Replace…' }).click({ timeout: 3000 }).catch(() => {});
      await shot('palette-full-replace');
      await page.locator('.ctx-fixed [role="menuitem"]', { hasText: '6 · SILVER BOX' }).click({ timeout: 3000 }).catch(() => {});
      await check('palette editor: Replace… > 6 · SILVER BOX puts the patch there (candidate C, heard since the chip click)', !!(await until(async () => holds(await chip(5), cName), 8000)), JSON.stringify(await chip(5)));
      // a tweak of Monolith D's card values (owner 2026-11-24: "slight tweaks to the monolith send new patches"): Add to
      // palette sends one preset (PRESET_PUT2 to a 1.34 FM-1, D-1683: the instrument with its FX drawer) and points the chip at the FM-1's own
      // Monolith D slot (no SLOT written); a chip click then switches the FM-1 to it, and the editor hears that candidate
      await page.evaluate(() => document.querySelector('#snap-column .pal-chip[data-pos="1"] .pal-x')?.click());
      await check('palette editor: chip 2\'s × empties it for the Monolith D tweak', !!(await until(async () => (await chip(1))?.state === 'empty', 6000)));
      // (the factory patch, as the FM-1's own slot holds it: a saved patch of that name in this browser is another patch)
      await check('palette editor: factory Monolith D opens, synced', await openSynced('Monolith D', (n) => page.evaluate((x) => window.__m1test.openFactory(x), n)));
      await page.click('#snap-duplicate');
      await check('palette editor: Duplicate: B, a copy of A, heard', !!(await until(async () => (await hearing()) === 'B', 3000)), String(await hearing()));
      await page.evaluate(async () => {
        const { rowOrder } = await import('/src/structure.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = JSON.parse(window.__m1test.patchJson());
        const a = p.assemblies.find((x) => x.name === 'Monolith D');
        const r = rowOrder(p, a)[0], m = p.modules.find((x) => x.id === r.module);
        const pd = DEFS[m.type].params.find((x) => x.name === r.param), v = m.params[r.param] ?? pd.min;
        const by = pd.step ?? (pd.max - pd.min) / 10;
        window.__m1test.param(m.id, r.param, v + by <= pd.max ? v + by : v - by);
      });
      const t5 = await now();
      await addInCommands();
      // (asked a name: no preset was loaded on the edited engine, so the patch's, never the candidate's letter: N4, D-1233)
      const tweakName = 'Monolith D';
      await check('palette editor: Add to palette from the tweaked B: chip 2 on the Monolith D slot with preset Monolith D (the patch\'s name, no candidate letter)', !!(await until(async () => { const c = await chip(1); return c?.name.toUpperCase() === 'MONOLITH D' && c.presets.includes(tweakName); }, 8000)), JSON.stringify([await chip(1), await statusText()]));
      const sent5 = await sentSince(t5);
      const put2 = sent5.filter((s) => s[0] === 0x04);
      const put2Keys = await page.evaluate((t0) => [...new Set(window.__sent.filter((s) => s[0] >= t0 && s[1] === 0x04).map((s) => s[3].join()))], t5);
      // (a 1.34 FM-1 takes the instrument with its FX drawer as a preset record v2, PRESET_PUT2 0x04, in its chunks (with
      // its SETTINGS more than one, D-1237: each one starts with the record's key), then the v1 FXD1 record of that name is
      // deleted, PRESET_DEL 0x30: D-1683; never a v1 PRESET_PUT 0x2F)
      await check('palette editor: it sent one preset (PRESET_PUT2, D-1683) and stored no patch (no SLOT)', put2.length > 0 && put2Keys.length === 1 && !sent5.some((s) => s[0] === 0x2f || s[0] === 0x13), JSON.stringify([sent5.map((s) => s[0].toString(16)), put2Keys]));
      const kept = await page.evaluate(async () => {
        const { userPresets } = await import('/src/device-presets.ts');
        const { drawerPresetInfo } = await import('/src/fx-preset-format.ts');
        const mine = userPresets().find((x) => x.name === 'Monolith D');
        const held = mine ? await window.__m1test.fm1Preset(mine.structure, mine.name) : null;
        return { mine: !!mine, drawer: !!mine && !!drawerPresetInfo(mine), same: !!held && held.length === mine.values.length && held.every((v, i) => Math.abs(v - mine.values[i]) < 1e-4) };
      });
      await check('palette editor: the preset is the instrument with its drawer, in this browser\'s presets and on the FM-1 with the same values', kept.mine && kept.drawer && kept.same, JSON.stringify(kept));
      await page.click('#snapshot-strip .snap[data-letter="A"]');
      await check('palette editor: a click on A: the editor hears A', !!(await until(async () => (await hearing()) === 'A', 3000)));
      await page.click('#snap-column .pal-chip[data-pos="1"]');
      await check('palette editor: a click on chip 2: the FM-1 plays the Monolith D tweak', !!(await until(async () => (await pal()).cur === 1, 6000)) && (await emu.waitText('MONOLITH', 3000)));
      await check('palette editor: and the editor hears B again, Live on', !!(await until(async () => (await hearing()) === 'B' && (await T()).live, 4000)), JSON.stringify([await hearing(), (await T()).live, (await T()).status]));
      await shot('palette-preset-tweak');
      await page.screenshot({ path: join(OUT, 'palette-editor-page.png') }).catch(() => {});
      // saved palettes (#1236): Save as a palette on the ON THE FM-1 square keeps the FM-1's palette as a new saved palette,
      // each sound read back (SLOT_GET, the entry's presets and pattern); the FM-1's palette then changes (chip 1's ×), and
      // Send to FM-1 puts the saved one back after a confirm that saves the FM-1's palette first: only what the FM-1 lacks
      // is uploaded (every sound is on it already: no SLOT), and the square says where its palette came from
      const fm1Names = (await pal()).chips.map((c) => (c.state === 'ok' ? c.name : null));
      const savedBefore = (await T()).palettes.length;
      await page.click('#snap-column .palette-save');
      const saved = await until(async () => { const s = (await T()).palettes; return s.length > savedBefore ? s[0] : null; }, 20000);
      await check('palette editor: Save as a palette: a new saved palette holding each chip\'s sound, under its slot\'s name', !!saved && JSON.stringify(saved.sounds) === JSON.stringify(fm1Names), JSON.stringify([saved, fm1Names, await statusText()]));
      await shot('palette-save-from-fm1');
      await page.evaluate(() => document.querySelector('#snap-column .pal-chip[data-pos="0"] .pal-x')?.click());
      await check('palette editor: chip 1\'s × changes the FM-1\'s palette', !!(await until(async () => (await chip(0))?.state === 'empty', 6000)));
      await page.click('#view-switch [data-view="library"]');
      await page.click('#library-tabs [data-section="palettes"]');
      await page.evaluate((id) => [...document.querySelectorAll('.lpal-row')].find((r) => r.querySelector('.lpal-pname')?.textContent === id)?.click(), saved?.name);
      await page.waitForSelector('.lpal-open:not([hidden])', { timeout: 3000 }).catch(() => {});
      await shot('palette-saved-open');
      await page.evaluate(() => [...document.querySelectorAll('.lpal-actions button')].find((b) => b.textContent === 'Send to FM-1')?.click());
      await page.waitForSelector('#palette-send[open]', { timeout: 3000 }).catch(() => {});
      const ask = await page.evaluate(() => ({ open: !!document.querySelector('#palette-send[open]'), keep: !document.getElementById('palette-send-keep').hidden, ticked: document.getElementById('palette-send-first').checked, title: document.getElementById('palette-send-title').textContent }));
      await check('palette editor: Send to FM-1 asks first, offering (ticked) to save the FM-1\'s current palette first', ask.open && ask.keep && ask.ticked && ask.title === `Send ${saved?.name} to the FM-1?`, JSON.stringify(ask));
      await shot('palette-send-confirm');
      const t6 = await now();
      const keptBefore = (await T()).palettes.length;
      await page.click('#palette-send button[value="send"]');
      // (the save first, then each position through the add rules: done when the status line gives the Send's summary)
      await check('palette editor: Send to FM-1 ends with its summary line', !!(await until(async () => (await statusText()).startsWith(`${saved?.name} is on the FM-1`), 60000)), await statusText());
      await check('palette editor: Send to FM-1 puts every sound back where it was', !!(await until(async () => JSON.stringify((await pal()).chips.map((c) => (c.state === 'ok' ? c.name : null))) === JSON.stringify(fm1Names), 30000)), JSON.stringify([(await pal()).chips.map((c) => c.name), await statusText()]));
      const after = await T();
      await check('palette editor: the FM-1\'s palette was saved first, as one more saved palette', after.palettes.length === keptBefore + 1, JSON.stringify(after.palettes));
      const first = after.palettes.find((p) => p.sounds[0] === null);
      await check('palette editor: that saved palette holds the FM-1\'s palette as it was (chip 1 empty, the rest kept)', !!first && JSON.stringify(first.sounds.slice(1)) === JSON.stringify(fm1Names.slice(1)), JSON.stringify(first));
      const sent6 = await sentSince(t6);
      await check('palette editor: Send to FM-1 stored no patch: the FM-1 had every sound (no SLOT)', !sent6.some((s) => s[0] === 0x13), JSON.stringify(sent6.map((s) => s[0].toString(16))));
      await check('palette editor: the palette says where it came from', after.palette?.from?.name === saved?.name, JSON.stringify(after.palette?.from));
      await page.click('#view-switch [data-view="patch"]');
      const head = await page.evaluate(() => document.querySelector('#snap-column .palette-head')?.innerText ?? '');
      await check(`palette editor: the sidebar reads ON THE FM-1 · from ${saved?.name}`, head.includes('ON THE FM-1') && head.includes(`from ${saved?.name}`), head);
      await shot('palette-from-saved');
      // (the palette as last read and the copies kept, for the offline save's browser check)
      await page.evaluate(() => JSON.stringify({ palette: localStorage.getItem('matryoshka.palette'), copies: localStorage.getItem('matryoshka.palette-copies') }))
        .then((s) => writeFileSync(join(OUT, 'palette-kept.json'), s)).catch(() => {});
    },
    // 1.28.1 (#1327, D-605): a slot this browser has no copy of opens from the FM-1. The factory Hera 6 stored on the FM-1
    // under another name (no saved patch, factory patch or kept copy has its name and length) is dragged from the Library's
    // FM-1 column onto an empty chip; its palette key on the FM-1 switches to it: under Live the editor reads the slot
    // back (SLOT_GET, palette.ts follow → bank.ts readFm1Slot), its assemblies rebuilt, Live on, nothing sent back. A row of
    // the rebuilt Hera 6 card turned in the editor then goes to the FM-1 as a PARAM, no upload, and the FM-1 plays it
    async openFromFm1() {
      const NAME = 'T1327 READ';   // (whole in the LCD's footer, which cuts a longer name)
      const pal = async () => (await T()).palette;
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => s[1]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      const hex = (s) => s.map((c) => c.toString(16)).join(' ');
      await check('open from FM-1: Init opens, synced', await openSynced('Init'));
      await check('open from FM-1: the chips are live (an FM-1 that keeps a palette and sends slots back)', !!(await until(async () => (await pal())?.linked, 4000)));
      const slots = await page.evaluate(() => window.__m1test.slots());
      const slot = slots.findIndex((s) => !s.used), pos = (await pal()).chips.findIndex((c) => c.state === 'empty');
      if (slot < 0 || pos < 0) return skip('open from FM-1: a slot this browser has no copy of opens from the FM-1', slot < 0 ? 'the bank has no empty slot' : 'the palette has no empty position');
      // (the factory Hera 6 as the editor encodes it for this FM-1's buffers: 5 assemblies, its card, Drive, Delay, Reverb,
      // Compressor: its FX drawer with the factory Compressor last, D-1244)
      const bin = await page.evaluate(async (alloc) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { encodePatch } = await import('/src/patchbin.ts');
        return Array.from(encodePatch(FM1_PRESETS['Hera 6'](), false, 0, alloc));
      }, (await T()).bufferAllocation);
      try {
        await page.evaluate(([n, nm, b]) => window.__m1test.storeBin(n, nm, b), [slot, NAME, bin]);
        await check(`open from FM-1: the factory Hera 6 stored into slot ${slot + 1} as ${NAME}`, await page.evaluate(([n, nm]) => window.__m1test.slots().then((x) => x[n].used && x[n].name === nm), [slot, NAME]));
        // the FM-1 column read again, its row dragged onto the empty chip (a slot is pointed at as it is: no prompt, no SLOT)
        await page.click('#view-switch [data-view="library"]');
        await page.waitForSelector('#lib-patches section[aria-label="FM-1"]', { timeout: 5000 });
        await page.locator('#lib-patches section[aria-label="FM-1"] button', { hasText: 'Read again' }).click({ timeout: 5000 });
        const row = await until(() => page.evaluate((nm) => {
          const s = [...document.querySelectorAll('#lib-patches section[aria-label="FM-1"] .patch-drag-source')].find((e) => e.textContent === nm);
          if (s) { s.id = 'fm1-read-row'; s.scrollIntoView({ block: 'center' }); }
          return !!s;
        }, NAME), 6000);
        const box = (sel) => page.evaluate((s) => { const b = document.querySelector(s)?.getBoundingClientRect(); return b ? [b.x + b.width / 2, b.y + b.height / 2] : null; }, sel);
        await sleep(200);   // (the scroll settles before the boxes are measured)
        const a = row ? await box('#fm1-read-row') : null, b = await box(`.lib-dock .pal-chip[data-pos="${pos}"]`);
        if (a && b) {
          await page.mouse.move(a[0], a[1]);
          await page.mouse.down();
          for (let i = 1; i <= 8; i++) await page.mouse.move(a[0] + ((b[0] - a[0]) * i) / 8, a[1] + ((b[1] - a[1]) * i) / 8);
          await page.mouse.up();
        }
        await check(`open from FM-1: ${NAME} dragged from the FM-1 column onto chip ${pos + 1}`, !!(await until(async () => (await pal()).chips[pos]?.name === NAME, 8000)), JSON.stringify([a, b, (await pal()).chips[pos], await statusText()]));
        await shot('open-from-fm1-drop');
        const c = (await pal()).chips[pos];
        await check(`open from FM-1: chip ${pos + 1}: no copy of it in this browser, it opens from the FM-1`, c?.state === 'ok' && c.copy === false && c.fromFm1 === true, JSON.stringify(c));
        await page.click('#view-switch [data-view="patch"]');
        // the chip's palette key tapped on the FM-1, stopped: it plays the slot at once, and the editor follows
        const t0 = await now();
        await paletteKey(BLACK[pos], 150);
        // (the footer names the sound by its engines' presets since firmware 1.34, D-1694: the factory Hera 6 as made holds its
        // Init preset's values, so INIT, as the editor names it; NAME shows there once an edit leaves no engine named, below);
        // the header names its top device, HERA 6 (the Init patch before had none of that name)
        const sound = await soundName(await page.evaluate(async () => JSON.stringify((await import('/src/presets.ts')).FM1_PRESETS['Hera 6']())));
        await check(`open from FM-1: palette black key ${pos + 1}: the FM-1 plays ${NAME} (HERA 6, its sound named ${sound})`, !!(await until(async () => (await pal()).cur === pos, 4000)) && (await emu.waitText('HERA 6', 3000)) && (await emu.text(sound)));
        const want = `FM-1 switched to palette ${pos + 1} · ${NAME}: Read from the FM-1 · layout rebuilt · 5 of 5 assemblies recognised`;
        await check('open from FM-1: the editor reads it back: layout rebuilt, 5 of 5 assemblies recognised', !!(await until(async () => (await statusText()) === want, 8000)), await statusText());
        const s = await T();
        await check(`open from FM-1: the editor plays ${NAME}, Live still on, synced`, s.patch === NAME && s.live && s.chip === 'synced', JSON.stringify([s.patch, s.live, s.chip, s.status]));
        const card = await page.evaluate(async () => {
          const { devicesOf } = await import('/src/pages.ts');
          const { DEFS } = await import('/src/modules.ts');
          const p = JSON.parse(window.__m1test.patchJson()), devs = devicesOf(p, DEFS), top = devs.find((d) => !d.kind);
          const level = top?.pages.find((g) => g.name === 'vca')?.rows.find((r) => r.label === 'level');
          return { top: top?.name ?? null, asm: top?.asm !== undefined, cards: devs.filter((d) => d.asm !== undefined).map((d) => d.name), level: level ? { module: level.module, param: level.param, v: p.modules.find((m) => m.id === level.module)?.params[level.param] } : null };
        });
        await check('open from FM-1: its top card is the factory assembly Hera 6, then Drive, Delay, Reverb, Compressor', card.top === 'Hera 6' && card.asm && JSON.stringify(card.cards) === JSON.stringify(['Hera 6', 'Drive', 'Delay', 'Reverb', 'Compressor']), JSON.stringify(card));
        await check('open from FM-1: following sent nothing back (no upload)', !(await sentSince(t0)).some((c) => c === 0x10 || c === 0x11), hex(await sentSince(t0)));
        // a Live edit on the rebuilt card: Hera 6 > vca > level down to 0 reaches the FM-1 as a PARAM, the slot not uploaded
        await emu.elapse(1500);
        const before = await emu.notePeak();
        await loudCheck(`open from FM-1: ${NAME} sounds on the FM-1`, before, before > QUIET, `peak ${before}`);
        const t1 = await now();
        if (card.level) await page.evaluate((l) => window.__m1test.param(l.module, l.param, 0), card.level);
        await until(async () => (await sentSince(t1)).includes(0x20), 3000);
        await emu.elapse(600);
        const sent = await sentSince(t1);
        await check('open from FM-1: Hera 6 > vca > level to 0 in the editor: a PARAM, no upload', !!card.level && sent.includes(0x20) && !sent.includes(0x10) && !sent.includes(0x11), `sent ${hex(sent)}, row ${JSON.stringify(card.level)}`);
        await emu.elapse(1500);
        const after = await emu.notePeak();
        await check('open from FM-1: the FM-1 plays the edit (its voices\' VCA at 0: silent under a key)', after < Math.max(QUIET, before / 8), `peak ${after}, ${before} before`);
        const e = await T();
        await check('open from FM-1: Live still on, synced, on the patch read back', e.live && e.chip === 'synced' && e.patch === NAME, JSON.stringify([e.patch, e.live, e.chip, e.status]));
        await emu.snap('open-from-fm1');
        await shot('open-from-fm1');
      } finally {
        await page.evaluate((p) => document.querySelector(`#snap-column .pal-chip[data-pos="${p}"] .pal-x`)?.click(), pos).catch(() => {});
        await until(async () => (await pal())?.chips[pos]?.state === 'empty', 4000);
        await page.evaluate((n) => window.__m1test.eraseSlot(n), slot).catch((err) => console.log(`  note: slot ${slot + 1} not emptied: ${err.message}`));
      }
      await openSynced('Init');
    },
    async paletteReadBack() {   // owner 2026-11-27: a tweak added to the palette whose slot holds a version this browser has no copy of goes in as a preset on that slot, read back (SLOT_GET), not as a new patch
      const NAME = 'PAL RB', SOUND = 'Pal RB', GIVEN = 'Pal RB pluck';
      const pal = async () => (await T()).palette;
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => s[1]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      const hex = (s) => s.map((c) => c.toString(16)).join(' ');
      /** Hera 6 named Pal RB, its instrument's card row `row` moved by `by` of its range, at tempo `tempo` (undefined: its own) */
      const variant = (row, by, tempo) => page.evaluate(async ([r, b, t, n]) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { rowOrder } = await import('/src/structure.ts');
        const { currentValues } = await import('/src/device-presets.ts');
        const { setRows } = await import('/src/fx-preset.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = FM1_PRESETS['Hera 6']();
        p.name = n;
        const a = p.assemblies.find((x) => x.name === 'Hera 4');
        const rows = rowOrder(p, a), values = currentValues(p, a);
        const pd = DEFS[p.modules.find((x) => x.id === rows[r].module).type].params.find((x) => x.name === rows[r].param);
        const step = (pd.max - pd.min) * b;
        values[r] += values[r] + step <= pd.max ? step : -step;
        setRows(p, rows, values);
        if (t !== undefined) p.modules.find((m) => m.type === 'fm1').params.tempo = t;
        return JSON.stringify(p);
      }, [row, by, tempo, SOUND]);
      await check('palette read back: Init opens, synced', await openSynced('Init'));
      await check('palette read back: the chips are live (an FM-1 that keeps a palette and sends slots back)', !!(await until(async () => (await pal())?.linked, 4000)));
      const slots = await page.evaluate(() => window.__m1test.slots());
      // (a full palette, as paletteEditor leaves it: the last position emptied for this add)
      if ((await pal()).chips.every((c) => c.state !== 'empty')) {
        await page.evaluate(() => document.querySelector('#snap-column .pal-chip[data-pos="7"] .pal-x')?.click());
        await until(async () => (await pal()).chips[7]?.state === 'empty', 4000);
      }
      const slot = slots.findIndex((s) => !s.used), pos = (await pal()).chips.findIndex((c) => c.state === 'empty');
      if (slot < 0 || pos < 0) return skip('palette read back: a tweak goes in as a preset on a slot this browser has no copy of', slot < 0 ? 'the bank has no empty slot' : 'the palette has no empty position');
      // (what an earlier add, an FM-1 hold-save of its own edits or another browser left there: a Pal RB this browser never had)
      const held = await variant(1, 0.2, 97);
      const bin = await page.evaluate(async ([json, alloc]) => {
        const { encodePatch } = await import('/src/patchbin.ts');
        return Array.from(encodePatch(JSON.parse(json), false, 0, alloc));
      }, [held, (await T()).bufferAllocation]);
      try {
        await page.evaluate(([n, nm, b]) => window.__m1test.storeBin(n, nm, b), [slot, NAME, bin]);
        await check(`palette read back: a Pal RB with other card values and tempo 97 stored into slot ${slot + 1} as ${NAME}`, await page.evaluate(([n, nm]) => window.__m1test.slots().then((x) => x[n].used && x[n].name === nm), [slot, NAME]));
        // the editor's Pal RB: another card row moved, its own tempo
        await check('palette read back: the editor opens its own Pal RB (another card row moved), synced', await openSynced('Hera 6', async (n) => page.evaluate(([x, j]) => window.__m1test.openFactory(x, j), [n, await variant(0, 0.1)])));
        const t0 = await now();
        await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
        await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
        await page.fill('#commands-input', 'add to palette');
        await page.keyboard.press('Enter');
        // (the name prompt answered with a name of the user's own, as the owner names his sounds)
        const asked = !!(await page.waitForSelector('.name-prompt input', { timeout: 4000 }).catch(() => null));
        await page.fill('.name-prompt input', GIVEN).catch(() => {});
        await page.keyboard.press('Enter');
        await check('palette read back: Commands > Add to palette asks for a name; given Pal RB pluck', asked);
        await check(`palette read back: chip ${pos + 1} on slot ${slot + 1} · ${NAME} with preset ${GIVEN}`, !!(await until(async () => { const c = (await pal()).chips[pos]; return c?.name === NAME && c.presets.includes(GIVEN); }, 10000)), JSON.stringify([(await pal()).chips[pos], await statusText()]));
        const sent = await sentSince(t0);
        // (Hera 6's instrument with its FX drawer goes to a 1.34 FM-1 as a preset record v2, PRESET_PUT2 0x04, one chunk: D-1683)
        await check('palette read back: it read the slot back (SLOT_GET), sent one preset (PRESET_PUT2, D-1683) and stored no patch (no SLOT)', sent.includes(0x02) && sent.filter((c) => c === 0x04).length === 1 && !sent.includes(0x2f) && !sent.includes(0x13), hex(sent));
        await check(`palette read back: the line says it plays the tempo of slot ${slot + 1}`, (await statusText()).endsWith(`It plays the tempo of slot ${slot + 1}`), await statusText());
        const after = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        await check(`palette read back: slot ${slot + 1} holds what it held`, JSON.stringify(after) === JSON.stringify(bin));
        const kept = await page.evaluate(async (g) => {
          const { userPresets } = await import('/src/device-presets.ts');
          const mine = userPresets().find((x) => x.name === g);
          const there = mine ? await window.__m1test.fm1Preset(mine.structure, mine.name) : null;
          return { mine: !!mine, same: !!there && there.length === mine.values.length && there.every((v, i) => Math.abs(v - mine.values[i]) < 1e-4) };
        }, GIVEN);
        await check(`palette read back: preset ${GIVEN} in this browser's presets and on the FM-1 with the same values`, kept.mine && kept.same, JSON.stringify(kept));
        await shot('palette-read-back');
      } finally {
        await page.evaluate((p) => document.querySelector(`#snap-column .pal-chip[data-pos="${p}"] .pal-x`)?.click(), pos).catch(() => {});
        await until(async () => (await pal())?.chips[pos]?.state === 'empty', 4000);
        // (the slot stored, and a patch the add stored when it failed to reach the slot with a preset)
        const left = (await page.evaluate(() => window.__m1test.slots()).catch(() => [])).filter((s) => s.used && (s.slot === slot || s.name === GIVEN.toUpperCase()));
        for (const s of left) await page.evaluate((n) => window.__m1test.eraseSlot(n), s.slot).catch((err) => console.log(`  note: slot ${s.slot + 1} not emptied: ${err.message}`));
      }
      await openSynced('Init');
    },
    async convertSlot() {   // D-1668: Convert on a saved patch that is Monolith D with other card values writes the factory Monolith D back to the FM-1 slot that holds the patch byte for byte, sends the preset, points its palette entry at it with the preset; Undo puts slot, presets and entry back. A slot of its name holding another version is never written
      const SOUND = 'Conv Mono', NAME = 'CONV MONO', GIVEN = 'Conv Dusty';
      const pal = async () => (await T()).palette;
      const toastText = () => page.evaluate(() => document.querySelector('.toast span')?.textContent ?? '');
      const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
      /** Monolith D named Conv Mono, its first card row moved; `tempo`: a change no preset holds (the negative case) */
      const variant = (tempo) => page.evaluate(async ([n, t]) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { rowOrder } = await import('/src/structure.ts');
        const { currentValues } = await import('/src/device-presets.ts');
        const { setRows } = await import('/src/fx-preset.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = FM1_PRESETS['Monolith D']();
        p.name = n;
        const a = p.assemblies.find((x) => x.name === 'Monolith D' && !x.drawer);
        const rows = rowOrder(p, a), values = currentValues(p, a);
        const pd = DEFS[p.modules.find((x) => x.id === rows[0].module).type].params.find((x) => x.name === rows[0].param);
        const step = (pd.max - pd.min) * 0.15;
        values[0] += values[0] + step <= pd.max ? step : -step;
        setRows(p, rows, values);
        if (t !== undefined) p.modules.find((m) => m.type === 'fm1').params.tempo = t;
        return JSON.stringify(p);
      }, [SOUND, tempo]);
      const factoryBin = () => page.evaluate(async () => { const { FM1_PRESETS } = await import('/src/presets.ts'); return window.__m1test.binFor(JSON.stringify(FM1_PRESETS['Monolith D']())); });
      /** the Library's Convert button on Conv Mono, the name prompt answered; the line it left */
      const convert = async () => {
        await page.click('#view-switch [data-view="library"]');
        await page.click('#library-tabs [data-section="patches"]').catch(() => {});
        const btn = page.locator('#lib-patches .bank-row', { hasText: SOUND }).locator('button', { hasText: 'Convert' });
        await btn.click({ timeout: 5000 });
        if (await page.waitForSelector('.name-prompt input', { timeout: 3000 }).catch(() => null)) {
          await page.fill('.name-prompt input', GIVEN);
          await page.keyboard.press('Enter');
        }
        return until(async () => { const t = await toastText(); return t.includes('became the Monolith D') ? t : null; }, 20000);
      };
      const undo = async () => {
        await page.locator('.toast button', { hasText: 'Undo' }).click({ timeout: 3000 });
        return !!(await until(async () => /is back as before/.test(await page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '')) || null, 20000));
      };
      await check('convert slot: Init opens, synced', await openSynced('Init'));
      await check('convert slot: the chips are live', !!(await until(async () => (await pal())?.linked, 4000)));
      if ((await pal()).chips.every((c) => c.state !== 'empty')) {
        await page.evaluate(() => document.querySelector('#snap-column .pal-chip[data-pos="7"] .pal-x')?.click());
        await until(async () => (await pal()).chips[7]?.state === 'empty', 4000);
      }
      const slots = await page.evaluate(() => window.__m1test.slots());
      const slot = slots.findIndex((s) => !s.used), pos = (await pal()).chips.findIndex((c) => c.state === 'empty');
      if (slot < 0 || pos < 0) return skip('convert slot: Convert writes the factory patch back to the slot', slot < 0 ? 'the bank has no empty slot' : 'the palette has no empty position');
      const sound = await variant();
      const entry = { slot, pattern: 0, name: NAME, devices: [] };
      try {
        await check('convert slot: Conv Mono (Monolith D, a card row moved) saved in Your patches', await page.evaluate((j) => window.__m1test.save(j), sound));
        // the negative case: a slot of its name holding another version (its tempo changed: no preset holds it)
        const other = await page.evaluate((j) => window.__m1test.binFor(j), await variant(97));
        await page.evaluate(([n, nm, b]) => window.__m1test.storeBin(n, nm, b), [slot, NAME, other]);
        await page.evaluate(([p, e]) => window.__m1test.putPaletteEntry(p, e), [pos, entry]);
        const entry0 = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
        const line0 = await convert();
        const kept0 = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        await check(`convert slot: a slot named ${NAME} holding another version is left byte for byte, and the line says so`, same(kept0, other) && !!line0?.includes('left as it is'), line0 ?? '');
        await check('convert slot: its palette entry is left as it was', same(await page.evaluate((p) => window.__m1test.paletteEntry(p), pos), entry0) && entry0?.name === NAME, JSON.stringify(entry0));
        await check('convert slot: Undo puts Conv Mono back in Your patches', await undo());
        // the case Convert is for: the slot holds Conv Mono byte for byte, palette position on it
        const bin = await page.evaluate((j) => window.__m1test.binFor(j), sound);
        await page.evaluate(([n, nm, b]) => window.__m1test.storeBin(n, nm, b), [slot, NAME, bin]);
        const entryBefore = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
        const line = await convert();
        await shot('convert-slot');
        await check('convert slot: Convert said what it did', !!line, line ?? await toastText());
        const after = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        const names = await page.evaluate(() => window.__m1test.slots());
        await check(`convert slot: slot ${slot + 1} holds the factory Monolith D byte for byte, named MONOLITH D`, same(after, await factoryBin()) && names[slot]?.name === 'MONOLITH D', JSON.stringify([names[slot], after?.length]));
        const preset = await page.evaluate(async (g) => {
          const { userPresets } = await import('/src/device-presets.ts');
          const mine = userPresets().find((x) => x.name === g);
          const there = mine ? await window.__m1test.fm1Preset(mine.structure, mine.name) : null;
          return { mine: mine && { structure: mine.structure, values: mine.values }, same: !!there && there.length === mine.values.length && there.every((v, i) => Math.abs(v - mine.values[i]) < 1e-4) };
        }, GIVEN);
        await check(`convert slot: preset ${GIVEN} in this browser and in the FM-1's preset store, same values`, !!preset.mine && preset.same, JSON.stringify(preset.same));
        const e1 = await page.evaluate((p) => window.__m1test.paletteEntry(p), pos);
        await check(`convert slot: palette ${pos + 1} plays slot ${slot + 1} as MONOLITH D with preset ${GIVEN}`, e1?.slot === slot && e1?.name === 'MONOLITH D' && e1.devices.some((d) => d.name.toLowerCase() === GIVEN.toLowerCase()), JSON.stringify(e1));
        await check(`convert slot: chip ${pos + 1} is live on it`, !!(await until(async () => { const c = (await pal()).chips[pos]; return c?.state === 'ok' && c.presets.some((x) => x.toLowerCase() === GIVEN.toLowerCase()); }, 6000)), JSON.stringify((await pal()).chips[pos]));
        await check('convert slot: Undo', await undo());
        const back = await page.evaluate((n) => window.__m1test.slotBin(n), slot);
        const backNames = await page.evaluate(() => window.__m1test.slots());
        await check(`convert slot: Undo puts slot ${slot + 1} back byte for byte as ${NAME}`, same(back, bin) && backNames[slot]?.name === NAME, JSON.stringify(backNames[slot]));
        await check(`convert slot: Undo puts palette ${pos + 1} back as it was`, same(await page.evaluate((p) => window.__m1test.paletteEntry(p), pos), entryBefore));
        const gone = await page.evaluate(async ([g, m]) => {
          const { userPresets } = await import('/src/device-presets.ts');
          return { browser: userPresets().some((x) => x.name === g), fm1: m ? await window.__m1test.fm1Preset(m.structure, g) : null };
        }, [GIVEN, preset.mine]);
        await check(`convert slot: Undo takes preset ${GIVEN} out of this browser and the FM-1`, !gone.browser && !gone.fm1, JSON.stringify(gone));
      } finally {
        await page.evaluate((p) => window.__m1test.putPaletteEntry(p, null), pos).catch(() => {});
        await page.evaluate((n) => window.__m1test.eraseSlot(n), slot).catch((err) => console.log(`  note: slot ${slot + 1} not emptied: ${err.message}`));
        await page.evaluate((n) => window.__m1test.unsave(n), SOUND).catch(() => {});
        await page.click('#view-switch [data-view="patch"]').catch(() => {});
      }
      await openSynced('Init');
    },
    // 1.35.1 (D-1238; owner 2026-12-04), 1.35.2: a slot holding Hera 6 with its drawer as 1.32 built it (no factory Compressor, the Drive
    // without its dc row), a preset of that drawer as 1.32 stored it (a v1 record under the 1.32 drawer's hash) and a
    // palette entry playing the slot with it. The FM-1 plays the entry under Live, and the editor follows: the slot's patch,
    // read back, opens as from that slot. The status line offers Update FX drawer; one click gives the drawer today's
    // factory form (the factory Compressor and the dc row added, off; Live sends it) and writes it into the slot (owner 2026-12-04: on 1.35.1
    // it said it worked and the slot kept its old drawer); Undo puts the slot back, a second click writes it again. After a
    // page reload and a new connection the entry opens the slot with today's drawer, no offer; it still plays its preset:
    // the FM-1 loads the 1.32 record onto today's drawer (D-1684), and the footer names it. Slot, preset and entry are put
    // back after
    async fxDrawerUpdate() {
      const SLOT = 'OLD HERA', NAME = 'OLD GAUZE', NOW = 'a83a1500';
      const pal = async () => (await T()).palette;
      // (the screen as text only on a rig, TEST_SCREEN; the emulator's LCD is in its snapshots)
      const screen = async (snap) => (DEVICE ? (await emu.texts()).join(' | ') : `the emulator's LCD: ${snap}.png`);
      const play = async (p) => {
        await paletteKey(BLACK[p]);
        return emu.waitText(NAME, 4000);
      };
      await check('fx drawer update: Init opens, synced', await openSynced('Init'));
      await check('fx drawer update: the chips are live', !!(await until(async () => (await pal())?.linked, 4000)));
      if ((await pal()).chips.every((c) => c.state !== 'empty')) {   // (a full palette, as the scenarios before leave it: position 8 freed)
        await page.evaluate(() => document.querySelector('#snap-column .pal-chip[data-pos="7"] .pal-x')?.click());
        await until(async () => (await pal()).chips[7]?.state === 'empty', 4000);
      }
      const slot = (await page.evaluate(() => window.__m1test.slots())).findIndex((s) => !s.used), pos = (await pal()).chips.findIndex((c) => c.state === 'empty');
      if (slot < 0 || pos < 0) return skip('fx drawer update: a 1.32 slot updated, its palette entry still plays its preset', slot < 0 ? 'the bank has no empty slot' : 'the palette has no empty position');
      // (the 1.32 Hera 6: today's factory one without the factory Compressor and its Drive's dc row; its preset: its values, the first card row
      // moved, as 1.32 kept them under its drawer's hash; the entry's device)
      const made = await page.evaluate(async ([slotName, name]) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { drawerScope, setRows } = await import('/src/fx-preset.ts');
        const { removeEffect } = await import('/src/fx-drawer.ts');
        const { descendants } = await import('/src/assembly.ts');
        const { capturePreset, currentValues } = await import('/src/device-presets.ts');
        const { rowOrder } = await import('/src/structure.ts');
        const { layout } = await import('/src/patchbin.ts');
        const p = FM1_PRESETS['Hera 6']();
        p.name = 'Old Hera';
        const a = p.assemblies.find((x) => drawerScope(p, x));
        const s = drawerScope(p, a);
        const shape = (r) => r.param === 'dc' && p.modules.find((m) => m.id === r.module)?.type === 'shape';
        for (const e of s.effects) for (const card of [e, ...descendants(p, e)]) card.params = card.params.filter((r) => !shape(r));
        removeEffect(p, s.effects[s.effects.length - 1].id);
        const old = drawerScope(p, a);
        const q = structuredClone(p), qa = q.assemblies.find((x) => x.id === a.id), rows = rowOrder(q, qa), values = currentValues(q, qa);
        values[0] = values[0] > 0 ? values[0] * 0.5 : 0.25;
        setRows(q, rows, values);
        const json = JSON.stringify(p);
        return {
          json, bin: window.__m1test.binFor(json), key: old.structure, base: old.base, effects: old.effects.map((e) => e.label),
          values: capturePreset(q, qa, name).values, dev: layout(p).devs.findIndex((d) => d.asm === a.id), entry: window.__m1test.entryFor(0, slotName, json),
        };
      }, [SLOT, NAME]);
      await check('fx drawer update: the 1.32 Hera 6 made (Drive, Delay, Reverb: no Compressor)', made.dev >= 0 && made.key !== NOW && made.effects.join() === 'Drive,Delay,Reverb', JSON.stringify({ key: made.key, effects: made.effects, dev: made.dev }));
      try {
        await page.evaluate(async ([n, nm, b, key, name, values]) => {
          await window.__m1test.storeBin(n, nm, b);
          const { presetPutFrame } = await import('/src/protocol.ts');
          window.__m1out.send(presetPutFrame(key, name, values));   // (as 1.32 stored it: PRESET_PUT v1)
        }, [slot, SLOT, made.bin, made.key, NAME, made.values]);
        const listed = await until(async () => (await page.evaluate(() => window.__m1test.presets())).find((p) => p.structure === made.key && p.name === NAME), 3000);
        await check(`fx drawer update: ${NAME} stored as 1.32 did (v1, under the 1.32 drawer's hash ${made.key})`, !!listed);
        await page.evaluate(([p, e]) => window.__m1test.putPaletteEntry(p, e), [pos, { ...made.entry, slot, devices: [{ dev: made.dev, structure: parseInt(made.base, 16) >>> 0, pstructure: parseInt(made.key, 16) >>> 0, name: NAME }] }]);
        await check(`fx drawer update: palette ${pos + 1} plays ${SLOT} with ${NAME} on the 1.32 drawer (the footer names it)`, await play(pos), await screen('fx-drawer-update-before'));
        await emu.snap('fx-drawer-update-before');
        await check(`fx drawer update: the FM-1 plays slot ${slot + 1}`, !!(await until(async () => (await T()).slot === slot || null, 4000)), `slot ${(await T()).slot + 1}`);
        // (Live: the editor follows the switch, the slot's patch read back from the FM-1, as opened from slot `slot`)
        const opened = await until(async () => { const d = await page.evaluate(() => window.__m1test.drawerNow('Hera 6')); return d && d.structure === made.key ? d : null; }, 8000);
        await check(`fx drawer update: the editor follows palette ${pos + 1}: slot ${slot + 1}'s patch, its drawer as 1.32 built it`, !!opened, JSON.stringify(await page.evaluate(() => window.__m1test.drawerNow('Hera 6'))));
        const offer = await until(() => page.evaluate(() => { const o = document.querySelector('.sl-offer'); return o && !o.hidden && o.textContent.includes('FX drawer') ? o.textContent : null; }), 4000);
        await check('fx drawer update: the status line offers Update FX drawer', offer === 'Uses an older FX drawer: Hera 6 (1.32) Update FX drawer', offer ?? '');
        /** slot `slot` as the FM-1 holds it, read back: its bytes, its FX drawer's structure, how many older drawers it has */
        const slotNow = () => page.evaluate(async (s) => {
          const b = await window.__m1test.slotBin(s);
          if (!b) return null;
          const { readFm1Bin } = await import('/src/bank.ts');
          const { olderFxDrawers } = await import('/src/patch-update.ts');
          const { drawerScope } = await import('/src/fx-preset.ts');
          const p = (await readFm1Bin({ getPattern: async () => null }, Uint8Array.from(b), 'OLD HERA'))?.patch;
          const a = p?.assemblies?.find((x) => drawerScope(p, x));
          return { bin: b, structure: a ? drawerScope(p, a).structure : null, older: p ? olderFxDrawers(p).length : -1 };
        }, slot);
        const UPDATED = `Updated the FX drawer of slot ${slot + 1} on the FM-1. Hera 6's FX drawer 1.32 → today's: Compressor added, off; Drive's dc row added, off; every setting kept`;
        const update = async (what) => {
          const n = (await T()).uploads;
          await keepUndo('Updated the FX drawer');
          await page.evaluate(() => document.querySelector('.sl-offer .sl-more')?.click());
          const line = await until(async () => { const l = (await T()).line ?? ''; return l.startsWith('Updated') ? l : null; }, 8000);
          await check(`fx drawer update: ${what}: one click: the Compressor and the dc row added, off, every setting kept, written into slot ${slot + 1}`, line === UPDATED, line ?? (await T()).line);
          const now = await page.evaluate(() => window.__m1test.drawerNow('Hera 6'));
          await check(`fx drawer update: ${what}: the editor's drawer is today's Hera 6 drawer (${NOW})`, now?.structure === NOW, JSON.stringify(now));
          const s = await slotNow();
          await check(`fx drawer update: ${what}: slot ${slot + 1} reads back with today's drawer, under its name`, s?.structure === NOW && s.older === 0 && (await page.evaluate(() => window.__m1test.slots()))[slot]?.name === SLOT, JSON.stringify({ structure: s?.structure, older: s?.older }));
          await check(`fx drawer update: ${what}: Live sends it`, !!(await until(async () => { const x = await T(); return x.uploads > n && !x.uploadPending && x.chip === 'synced' ? x : null; }, 10000)), JSON.stringify({ uploads: (await T()).uploads, chip: (await T()).chip, status: (await T()).status }));
          await check(`fx drawer update: ${what}: the FM-1 still plays slot ${slot + 1}`, (await T()).slot === slot, `slot ${(await T()).slot + 1}`);
        };
        await update('Update FX drawer');
        await shot('fx-drawer-update');
        // (this update's own toast's Undo, kept as it showed: by now it may have gone)
        await check('fx drawer update: Undo (the toast\'s own button)', await keptUndo());
        const back = await until(async () => { const l = (await T()).line ?? ''; return l.includes('back as before') ? l : null; }, 10000);
        await check(`fx drawer update: Undo puts back the editor's drawer and slot ${slot + 1}`, back === `The FX drawer is back as before, in the editor and in FM-1 slot ${slot + 1}`, back ?? (await T()).line);
        const was = await slotNow();
        await check(`fx drawer update: Undo: slot ${slot + 1} holds its 1.32 bytes again`, !!was && JSON.stringify(was.bin) === JSON.stringify(made.bin), JSON.stringify({ structure: was?.structure }));
        await check('fx drawer update: Undo: the offer is back', !!(await until(() => page.evaluate(() => { const o = document.querySelector('.sl-offer'); return !!o && !o.hidden && o.textContent.includes('FX drawer') || null; }), 4000)));
        await update('Update FX drawer again');
        // (the page reloaded and connected again, as the owner did: the entry opens the slot with today's drawer)
        await load();
        await check('fx drawer update: the page reloaded, connected, synced', !!(await connect()) && !!(await until(async () => (await T()).live && (await T()).chip === 'synced', 10000)), JSON.stringify({ live: (await T()).live, chip: (await T()).chip }));
        await check('fx drawer update: another sound opens, synced', await openSynced('8 Lire'));
        await check(`fx drawer update: palette ${pos + 1} still plays ${NAME} on today's drawer (the footer names it)`, await play(pos), await screen('fx-drawer-update'));
        await emu.snap('fx-drawer-update');
        const after = await until(async () => { const d = await page.evaluate(() => window.__m1test.drawerNow('Hera 6')); return d?.structure === NOW ? d : null; }, 8000);
        await check(`fx drawer update: after the reload the editor follows palette ${pos + 1} with today's drawer, no offer`, !!after && !(await page.evaluate(() => { const o = document.querySelector('.sl-offer'); return !!o && !o.hidden && o.textContent.includes('FX drawer'); })), JSON.stringify(await page.evaluate(() => window.__m1test.drawerNow('Hera 6'))));
        await check('fx drawer update: no EFFECT MISSING, no FX DRAWER NOT REBUILT', !(await emu.text('EFFECT MISSING')) && !(await emu.text('NOT REBUILT')));
      } finally {
        await page.evaluate((p) => window.__m1test.putPaletteEntry(p, null), pos).catch(() => {});
        await page.evaluate((n) => window.__m1test.eraseSlot(n), slot).catch((err) => console.log(`  note: slot ${slot + 1} not emptied: ${err.message}`));
        await page.evaluate(([k, nm]) => window.__m1test.dropFm1Preset(k, nm), [made.key, NAME]).catch(() => {});
      }
      await openSynced('Init');
    },
    // 1.35.2 (rig run 2026-12-04, build/release-1.35.2/qual/rig/fxdcheck.log): the palette's eight entries each play a slot
    // holding a factory instrument with its drawer as 1.32 built it. The FM-1 plays them in order, 1 to 8, under Live. At
    // each switch the offer still up for the entry before (put back by its Undo) is clicked at once, as the rig's run
    // did while the editor was still following: whatever that click writes is the slot of the patch its line names, else
    // nothing. Then the editor shows the entry's slot: the offer names its instrument, one click writes that slot and no
    // other, Undo puts it back. The palette and the slots are put back after
    async fxDrawerEntries() {
      const KINDS = ['Hera 6', 'Algo Four', 'Expander S', 'Canvas', 'Io 4', 'Monolith D', 'Oracle V', 'Silver Box'];
      const pal = async () => (await T()).palette;
      const play = async (p) => {
        await paletteKey(BLACK[p]);
      };
      const offerText = () => page.evaluate(() => { const o = document.querySelector('.sl-offer'); return o && !o.hidden && o.textContent.includes('FX drawer') ? o.textContent : null; });
      const undo = async () => {
        if (!(await keptUndo())) return null;
        return until(async () => { const l = (await T()).line ?? ''; return l.includes('back as before') ? l : null; }, 15000);
      };
      await check('fx drawer entries: Init opens, synced', await openSynced('Init'));
      await check('fx drawer entries: the chips are live', !!(await until(async () => (await pal())?.linked, 4000)));
      const free = (await page.evaluate(() => window.__m1test.slots())).filter((s) => !s.used).map((s) => s.slot).slice(0, 8);
      if (free.length < 8) return skip('fx drawer entries: eight entries on 1.32 drawers, followed in order', `the bank has ${free.length} empty slots`);
      const kept = await page.evaluate(async () => { const out = []; for (let p = 0; p < 8; p++) out.push(await window.__m1test.paletteEntry(p)); return out; });
      const made = await page.evaluate(async (kinds) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { drawerScope } = await import('/src/fx-preset.ts');
        const { removeEffect } = await import('/src/fx-drawer.ts');
        const { descendants, assemblyById } = await import('/src/assembly.ts');
        const { olderDrawers, todayDrawer } = await import('/src/older-drawer.ts');
        return kinds.map((kind, k) => {
          const p = FM1_PRESETS[kind]();
          p.name = `Old ${k + 1} ${kind}`.slice(0, 20);
          const a = p.assemblies.find((x) => drawerScope(p, x));
          const d = todayDrawer(p, a), form = olderDrawers(d.base, d.effects).find((f) => f.compressor);
          const s = drawerScope(p, assemblyById(p, a.id));
          const dc = (t) => t.param === 'dc' && p.modules.find((m) => m.id === t.module)?.type === 'shape';
          for (const i of form.dc) for (const card of [s.effects[i], ...descendants(p, s.effects[i])]) card.params = card.params.filter((r) => !dc(r));
          removeEffect(p, s.effects[s.effects.length - 1].id);
          const json = JSON.stringify(p);
          return { kind, name: p.name.toUpperCase(), json, bin: window.__m1test.binFor(json), key: drawerScope(p, a).structure, today: d.key };
        });
      }, KINDS);
      const bytes = (slots) => page.evaluate(async (ss) => { const out = []; for (const s of ss) out.push(await window.__m1test.slotBin(s)); return out; }, slots);
      const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
      try {
        for (const [k, m] of made.entries()) {
          await page.evaluate(async ([s, n, b, p, json]) => { await window.__m1test.storeBin(s, n, b); await window.__m1test.putPaletteEntry(p, window.__m1test.entryFor(s, n, json)); }, [free[k], m.name, m.bin, k, m.json]);
        }
        await check('fx drawer entries: eight entries, each on a slot with a 1.32 drawer', same(await bytes(free), made.map((m) => m.bin)) && !!(await until(async () => (await pal()).chips.slice(0, 8).every((c, k) => c.state === 'ok' && c.name === made[k].name) || null, 6000)), JSON.stringify((await pal()).chips.map((c) => c.name)));
        for (const [k, m] of made.entries()) {
          const label = m.kind, slot = free[k];
          await play(k);
          // (the offer still up, the entry before's, clicked at once while the editor follows this one)
          if (await offerText()) {
            const was = (await T()).line ?? '';
            await keepUndo('Updated the FX drawer');
            await page.evaluate(() => document.querySelector('.sl-offer .sl-more')?.click());
            // (what that click says, if anything: an offer worked out again says nothing)
            const l = (await until(async () => { const x = (await T()).line ?? ''; return x !== was ? x : null; }, 3000)) ?? '';
            const w = /^Updated the FX drawer of slot (\d+) on the FM-1\. (.+?)'s FX drawer/.exec(l);
            const at = w ? free.indexOf(Number(w[1]) - 1) : -1;
            await check(`fx drawer entries: palette ${k + 1}: a click on the offer up as the FM-1 switches writes only the slot of the patch its line names`, !w || (at >= 0 && made[at].kind === w[2]), l);
            if (w) await check(`fx drawer entries: palette ${k + 1}: that click's Undo`, !!(await undo()));
          }
          const offer = await until(async () => { const o = await offerText(); const d = await page.evaluate((x) => window.__m1test.drawerNow(x), label); return o === `Uses an older FX drawer: ${label} (1.32) Update FX drawer` && d?.structure === m.key ? o : null; }, 10000);
          await check(`fx drawer entries: palette ${k + 1}: the editor follows slot ${slot + 1}, the offer names ${label}`, !!offer, `${await offerText()} / ${(await T()).status}`);
          const before = await bytes(free), was = (await T()).line ?? '';
          await keepUndo('Updated the FX drawer');
          await page.evaluate(() => document.querySelector('.sl-offer .sl-more')?.click());
          // (this click's own line: the one before can be the early click's "nothing was updated")
          const line = await until(async () => { const l = (await T()).line ?? ''; return l !== was && (l.startsWith('Updated') || l.includes('nothing was updated')) ? l : null; }, 10000);
          await check(`fx drawer entries: palette ${k + 1}: one click writes slot ${slot + 1}`, !!line && line.startsWith(`Updated the FX drawer of slot ${slot + 1} on the FM-1. ${label}'s FX drawer 1.32 → today's`), line ?? (await T()).line);
          const after = await bytes(free);
          const back = await page.evaluate(async ([b, n]) => {
            const { readFm1Bin } = await import('/src/bank.ts');
            const { olderFxDrawers } = await import('/src/patch-update.ts');
            const p = b && (await readFm1Bin({ getPattern: async () => null }, Uint8Array.from(b), n))?.patch;
            return p ? olderFxDrawers(p).length : -1;
          }, [after[k], m.name]);
          await check(`fx drawer entries: palette ${k + 1}: slot ${slot + 1} reads back with today's drawer, no other slot written`, back === 0 && after.every((b, i) => (i === k) !== same(b, before[i])), JSON.stringify({ back, changed: after.map((b, i) => !same(b, before[i])) }));
          await check(`fx drawer entries: palette ${k + 1}: Undo puts slot ${slot + 1} back`, (await undo()) === `The FX drawer is back as before, in the editor and in FM-1 slot ${slot + 1}` && same((await bytes([slot]))[0], m.bin));
        }
        await check('fx drawer entries: every slot as it was', same(await bytes(free), made.map((m) => m.bin)));
        await check('fx drawer entries: no EFFECT MISSING, no FX DRAWER NOT REBUILT', !(await emu.text('EFFECT MISSING')) && !(await emu.text('NOT REBUILT')));
      } finally {
        for (let p = 0; p < 8; p++) await page.evaluate(([q, e]) => window.__m1test.putPaletteEntry(q, e), [p, kept[p]]).catch(() => {});
        for (const s of free) await page.evaluate((n) => window.__m1test.eraseSlot(n), s).catch((err) => console.log(`  note: slot ${s + 1} not emptied: ${err.message}`));
      }
      await openSynced('Init');
    },
    async paletteStructure() {   // owner 2026-11-27 (D-1227): a sound is recognised by its structure, not its name: a Hera 6 tweak under a name no slot has goes in as a preset on a slot that holds Hera 6; and what reading every slot back costs
      const BASE = 'PAL ST BASE', SOUND = 'Pal St Sound', GIVEN = ['Pal St one', 'Pal St two'];
      const pal = async () => (await T()).palette;
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => s[1]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      /** Hera 6 named `n`, its instrument's card row `row` moved by `by` of its range */
      const variant = (n, row, by) => page.evaluate(async ([r, b, nm]) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { rowOrder } = await import('/src/structure.ts');
        const { currentValues } = await import('/src/device-presets.ts');
        const { setRows } = await import('/src/fx-preset.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = FM1_PRESETS['Hera 6']();
        p.name = nm;
        const a = p.assemblies.find((x) => x.name === 'Hera 4');
        const rows = rowOrder(p, a), values = currentValues(p, a);
        const pd = DEFS[p.modules.find((x) => x.id === rows[r].module).type].params.find((x) => x.name === rows[r].param);
        const step = (pd.max - pd.min) * b;
        values[r] += values[r] + step <= pd.max ? step : -step;
        setRows(p, rows, values);
        return JSON.stringify(p);
      }, [row, by, n]);
      await check('palette structure: Init opens, synced', await openSynced('Init'));
      await check('palette structure: the chips are live (an FM-1 that keeps a palette and sends slots back)', !!(await until(async () => (await pal())?.linked, 4000)));
      for (const p of [6, 7]) {
        if ((await pal()).chips[p]?.state === 'empty') continue;
        await page.evaluate((x) => document.querySelector(`#snap-column .pal-chip[data-pos="${x}"] .pal-x`)?.click(), p);
        await until(async () => (await pal()).chips[p]?.state === 'empty', 4000);
      }
      // (the emulator can drop an answer after many reads back to back: asked again)
      const again = async (f) => { for (let k = 0; ; k++) { try { return await f(); } catch (err) { if (k >= 2) throw err; await emu.elapse(500); } } };
      const slots = await again(() => page.evaluate(() => window.__m1test.slots()));
      const slot = slots.findIndex((s) => !s.used);
      if (slot < 0) return skip('palette structure: a Hera 6 tweak under another name goes in as a preset', 'the bank has no empty slot');
      const bin = await page.evaluate(async ([json, alloc]) => {
        const { encodePatch } = await import('/src/patchbin.ts');
        return Array.from(encodePatch(JSON.parse(json), false, 0, alloc));
      }, [await variant(BASE, 1, 0.2), (await T()).bufferAllocation]);
      const added = [];
      try {
        await again(() => page.evaluate(([n, nm, b]) => window.__m1test.storeBin(n, nm, b), [slot, BASE, bin]));
        await check(`palette structure: a Hera 6 with other card values stored into slot ${slot + 1} as ${BASE}`, await page.evaluate(([n, nm]) => window.__m1test.slots().then((x) => x[n].used && x[n].name === nm), [slot, BASE]));
        const frames = [];
        for (const [k, given] of GIVEN.entries()) {
          await check(`palette structure: the editor opens a Hera 6 tweak named ${SOUND}, synced`, await openSynced('Hera 6', async (n) => page.evaluate(([x, j]) => window.__m1test.openFactory(x, j), [n, await variant(SOUND, 0, k ? 0.33 : 0.17)])));
          const pos = (await pal()).chips.findIndex((c) => c.state === 'empty');
          const t0 = await now();
          await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
          await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
          await page.fill('#commands-input', 'add to palette');
          await page.keyboard.press('Enter');
          await page.waitForSelector('.name-prompt input', { timeout: 4000 }).catch(() => null);
          await page.fill('.name-prompt input', given).catch(() => {});
          await page.keyboard.press('Enter');
          const chip = await until(async () => { const c = (await pal()).chips[pos]; return c?.state === 'ok' && c.presets.includes(given) ? c : null; }, 20000);
          const ms = (await now()) - t0;
          if (chip) added.push(pos);
          const sent = await sentSince(t0);
          frames.push(sent.filter((c) => c === 0x02).length);
          console.log(`  timing: add ${k + 1}: ${ms} ms, ${frames[k]} SLOT_GET frames`);
          await check(`palette structure: "${given}" is chip ${pos + 1} on a slot that holds Hera 6 (${chip?.name}) with preset ${given}, no patch stored (no SLOT)`, !!chip && (chip.name === BASE || chip.name === 'HERA 6') && !sent.includes(0x13), JSON.stringify([(await pal()).chips[pos], await statusText()]));
        }
        await check(`palette structure: the second add reads no more slots back than the first (${frames.join(' then ')} SLOT_GET frames)`, frames[1] <= frames[0], JSON.stringify(frames));
        await shot('palette-structure');
      } finally {
        for (const p of added) {
          await page.evaluate((x) => document.querySelector(`#snap-column .pal-chip[data-pos="${x}"] .pal-x`)?.click(), p).catch(() => {});
          await until(async () => (await pal())?.chips[p]?.state === 'empty', 4000);
        }
        const left = (await page.evaluate(() => window.__m1test.slots()).catch(() => [])).filter((s) => s.used && (s.slot === slot || GIVEN.some((g) => s.name === g.toUpperCase())));
        for (const s of left) await page.evaluate((n) => window.__m1test.eraseSlot(n), s.slot).catch((err) => console.log(`  note: slot ${s.slot + 1} not emptied: ${err.message}`));
      }
      // (every used slot read back as Add to palette reads one: SLOT_GET, 256 bytes a frame; the cost of a first add that
      // compares them all. The emulator runs the firmware at about 0.44x and does not time USB: a measure of the round trips)
      const timing = await page.evaluate(async () => {
        const all = await window.__m1test.slots();
        const used = all.filter((s) => s.used);
        const t0 = performance.now();
        let bytes = 0, frames = 0;
        const failed = [];
        for (const s of used) {
          const b = await window.__m1test.slotBin(s.slot).catch(() => null);
          if (!b) failed.push(`${s.slot + 1} ${s.name}`);
          else { bytes += b.length; frames += Math.max(1, Math.ceil(b.length / 256)); }
        }
        return { slots: all.length, used: used.length, bytes, frames, failed, ms: Math.round(performance.now() - t0) };
      });
      const per = timing.used ? timing.ms / timing.used : 0;
      console.log(`  timing: ${timing.used} of ${timing.slots} slots read back, ${timing.bytes} bytes in ${timing.frames} SLOT_GET frames, ${timing.ms} ms (${per.toFixed(1)} ms a slot, ${(timing.ms / Math.max(1, timing.frames)).toFixed(1)} ms a frame; 48 slots ≈ ${Math.round(per * 48)} ms)`);
      if (timing.failed.length) console.log(`  note: slots that sent no binary back: ${timing.failed.join(', ')}`);
      await check(`palette structure: the used slots read back (${timing.used} slots, ${timing.ms} ms)`, timing.used > timing.failed.length, JSON.stringify(timing));
      await openSynced('Init');
    },
    async presetSaves() {   // owner 2026-11-30 (D-1231, D-1233): Save preset writes the FM-1's copy too and Undo puts it back; a sound that is exactly a preset goes into the palette with no question, one only this browser has sent first under its own name
      const SUFFIX = Date.now() % 10000, PAD = `SF Pad ${SUFFIX}`, ONLY = `SF Only ${SUFFIX}`;   // (names no earlier run left on the FM-1)
      const pal = async () => (await T()).palette;
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => s[1]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      /** the instrument's first card row (its module, param and range) and the instrument's structure and values now */
      const engine = () => page.evaluate(async () => {
        const { rowOrder, structureOf } = await import('/src/structure.ts');
        const { currentValues } = await import('/src/device-presets.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = JSON.parse(window.__m1test.patchJson());
        const a = p.assemblies.find((x) => x.name === 'Hera 4');
        const r = rowOrder(p, a)[0];
        const pd = DEFS[p.modules.find((m) => m.id === r.module).type].params.find((d) => d.name === r.param);
        return { module: r.module, param: r.param, min: pd.min, max: pd.max, structure: structureOf(p, a), values: currentValues(p, a) };
      });
      /** the first card row set to `k` tenths of its range */
      const setRow = async (k) => {
        const e = await engine();
        await page.evaluate(([id, n, v]) => window.__m1test.param(id, n, v), [e.module, e.param, e.min + ((e.max - e.min) * k) / 10]);
        await until(async () => Math.abs((await engine()).values[0] - (e.min + ((e.max - e.min) * k) / 10)) < 1e-6, 2000);
        return engine();
      };
      const onFm1 = async (structure, name) => page.evaluate(([s, n]) => window.__m1test.fm1Preset(s, n), [structure, name]);
      const same = (a, b) => !!a && !!b && a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) < 1e-3);
      const addInCommands = async () => {
        await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
        await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
        await page.fill('#commands-input', 'add to palette');
        await page.keyboard.press('Enter');
        return !!(await page.waitForSelector('.name-prompt input', { timeout: 1500 }).catch(() => null));
      };
      await check('preset saves: Hera 6 opens, synced', await openSynced('Hera 6'));
      await check('preset saves: the chips are live', !!(await until(async () => (await pal())?.linked, 4000)));
      // (two empty positions for the adds below)
      for (const pos of [6, 7]) {
        await page.evaluate((p) => document.querySelector(`#snap-column .pal-chip[data-pos="${p}"] .pal-x`)?.click(), pos);
        await until(async () => (await pal()).chips[pos]?.state === 'empty', 4000);
      }
      // Q12: Save as… a new name with the FM-1 linked: the preset is on the FM-1 too
      /** this browser's preset `n` (the instrument with its FX drawer, as Save preset captures it) */
      const mine = (n) => page.evaluate(async (x) => (await import('/src/device-presets.ts')).userPresets().find((p) => p.name === x) ?? null, n);
      await setRow(3);
      await page.click('.snap-preset-as');
      await page.waitForSelector('dialog[open] input', { timeout: 3000 });
      await page.fill('dialog[open] input', PAD);
      await page.keyboard.press('Enter');
      const p1 = await until(() => mine(PAD), 3000);
      await check(`preset saves: Save as… ${PAD}: on the FM-1 too, its values the editor's`, !!p1 && !!(await until(async () => same(await onFm1(p1.structure, PAD), p1.values), 6000)) && (await statusText()).includes('on the FM-1 too'), await statusText());
      await check('preset saves: Save preset reads Saved, greyed out', await page.evaluate(() => { const b = document.querySelector('.snap-preset.main'); return !!b && b.disabled && b.textContent.trim() === 'Saved'; }));
      // Q4, Q5: Save over it: both copies replaced; Undo puts both back
      await setRow(6);
      await page.click('.snap-preset.main');
      const p2 = await until(async () => { const p = await mine(PAD); return p && !same(p.values, p1?.values) ? p : null; }, 3000);
      await check(`preset saves: Save preset saves over ${PAD} on the FM-1 too, with Undo`, !!p2 && !!(await until(async () => same(await onFm1(p2.structure, PAD), p2.values), 6000)) && (await statusText()).startsWith(`Saved over preset ${PAD}`), await statusText());
      await page.locator('.toast button', { hasText: /^Undo$/i }).click({ timeout: 3000 }).catch(() => {});
      await check(`preset saves: Undo puts ${PAD} back in this browser and on the FM-1`, !!p1 && !!(await until(async () => same(await onFm1(p1.structure, PAD), p1.values), 6000)) && same((await mine(PAD))?.values, p1.values), await statusText());
      // Q1: exactly a preset the FM-1 has: no question, no preset sent, the line says it uses it
      await setRow(3);
      const t0 = await now();
      const asked1 = await addInCommands();
      await check('preset saves: Add to palette of a sound that is exactly a preset asks nothing', !asked1);
      // (no PRESET_PUT 0x2F nor PRESET_PUT2 0x04: a drawer preset goes as the latter to a 1.34 FM-1, D-1683)
      await check(`preset saves: it uses preset ${PAD}, sends no preset`, !!(await until(async () => (await pal()).chips.some((c) => c.presets.includes(PAD)), 10000)) && (await statusText()).includes(`uses preset ${PAD}`) && !(await sentSince(t0)).some((c) => c === 0x2f || c === 0x04), JSON.stringify([await statusText(), (await pal()).chips.map((c) => [c.name, c.presets])]));
      // Q2: exactly a preset only this browser has: no question, sent to the FM-1 under its own name first
      await setRow(8);
      // (stored in this browser as Save preset captures it, the instrument with its drawer, and kept off the FM-1)
      const v3 = await page.evaluate(async (n) => {
        const { addUserPreset, capturePreset } = await import('/src/device-presets.ts');
        const p = JSON.parse(window.__m1test.patchJson());
        const c = capturePreset(p, p.assemblies.find((x) => x.name === 'Hera 4'), n);
        addUserPreset(c.structure, n, c.values);
        return { structure: c.structure, values: c.values };
      }, ONLY);
      await check(`preset saves: ${ONLY} is in this browser only`, !(await onFm1(v3.structure, ONLY)));
      const t1 = await now();
      const asked2 = await addInCommands();
      await check(`preset saves: Add to palette of ${ONLY} asks nothing`, !asked2);
      // (the instrument with its FX drawer goes to a 1.34 FM-1 as a preset record v2, PRESET_PUT2 0x04, one chunk: D-1683)
      await check(`preset saves: ${ONLY} sent to the FM-1 under its own name (one PRESET_PUT2, D-1683), the entry names it`, !!(await until(async () => (await pal()).chips.some((c) => c.presets.includes(ONLY)), 10000)) && same(await onFm1(v3.structure, ONLY), v3.values) && (await sentSince(t1)).filter((c) => c === 0x04).length === 1 && !(await sentSince(t1)).includes(0x2f), JSON.stringify([await statusText(), (await pal()).chips.map((c) => [c.name, c.presets]), (await sentSince(t1)).map((c) => c.toString(16)).join(' ')]));
      await check(`preset saves: never "${ONLY} 2"`, !(await pal()).chips.some((c) => c.presets.includes(`${ONLY} 2`)));
      await shot('preset-saves');
      for (const pos of [6, 7]) await page.evaluate((p) => document.querySelector(`#snap-column .pal-chip[data-pos="${p}"] .pal-x`)?.click(), pos);
      await openSynced('Init');
    },
    async olderPresetUpdate() {   // owner 2026-12-02 (Q8, D-1658): an older-version preset's "older version · Update" on the card's preset menu rewrites it for today's version in one click; the result reaches the linked FM-1 as a saved preset does (D-1231), and Undo puts both back
      const NAME = `Old Pad ${Date.now() % 10000}`;   // (a name no earlier run left on the FM-1)
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const onFm1 = (structure, name) => page.evaluate(([s, n]) => window.__m1test.fm1Preset(s, n), [structure, name]);
      const same = (a, b) => !!a && !!b && a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) < 1e-3);
      /** this browser's preset `n`, and whether it is listed as an older-version one */
      const mine = (n) => page.evaluate(async (x) => {
        const dp = await import('/src/device-presets.ts');
        const p = dp.userPresets().find((q) => q.name === x) ?? null;
        return p && { ...p, older: dp.olderPresets().some((l) => l.older.original.name === x) };
      }, n);
      await check('older preset update: Hera 6 opens, synced', await openSynced('Hera 6'));
      // (an instrument-only preset of today's Hera 4 translated onto one of its older versions and kept in this browser only,
      // as one made there)
      const seed = await page.evaluate(async (n) => {
        const ins = await import('/src/instrument.ts');
        const dp = await import('/src/device-presets.ts');
        const { structureOf } = await import('/src/structure.ts');
        const p = JSON.parse(window.__m1test.patchJson());
        const a = p.assemblies.find((x) => x.name === 'Hera 4');
        const id = ins.instrumentOf(p, a);
        const old = ins.versionsOf(id).find((v) => !v.current && v.kind === 'factory');
        const t = old && ins.translatePreset({ structure: structureOf(p, a), name: n, values: dp.currentValues(p, a) }, old.structure, id);
        if (!t) return null;
        dp.addUserPreset(t.preset.structure, n, t.preset.values);
        return { tag: old.tag, structure: t.preset.structure };
      }, NAME);
      await check(`older preset update: ${NAME} stored on an older Hera 4 version`, !!seed && !!(await mine(NAME))?.older, JSON.stringify(seed));
      // (the chip and the badge clicked in the page: at the canvas's zoom the chip may be scaled out of reach)
      await page.evaluate(() => document.querySelector('.preset-chip .preset-name')?.click());
      const badgeText = await page.waitForFunction((n) => [...document.querySelectorAll('.ctx .ctx-row')].find((r) => r.textContent.startsWith(n))?.querySelector('.ctx-badge')?.textContent, NAME, { timeout: 3000 }).then((h) => h.jsonValue()).catch(() => '');
      await check(`older preset update: the card's menu shows ${NAME} with "${seed?.tag} older version · Update"`, (badgeText ?? '').includes(`${seed?.tag} older version · Update`), badgeText);
      await page.evaluate((n) => [...document.querySelectorAll('.ctx .ctx-row')].find((r) => r.textContent.startsWith(n))?.querySelector('.ctx-badge')?.click(), NAME);
      const put = await until(async () => { const p = await mine(NAME); return p && !p.older ? p : null; }, 3000);
      await check(`older preset update: one click rewrites ${NAME} for today's version, on the FM-1 too`, !!put && put.structure !== seed?.structure && !!(await until(async () => same(await onFm1(put.structure, NAME), put.values), 6000)) && (await statusText()).startsWith(`Updated preset ${NAME}`) && (await statusText()).includes('on the FM-1 too'), await statusText());
      await shot('older-preset-update');
      await page.locator('.toast button', { hasText: /^Undo$/i }).click({ timeout: 3000 }).catch(() => {});
      await check(`older preset update: Undo puts ${NAME} back on its older version and takes the FM-1's copy out`, !!(await until(async () => (await mine(NAME))?.structure === seed?.structure, 3000)) && !!put && !!(await until(async () => (await onFm1(put.structure, NAME)) === null, 6000)), await statusText());
      await page.evaluate(async (n) => { const dp = await import('/src/device-presets.ts'); for (const p of dp.userPresets().filter((q) => q.name === n)) dp.deletePreset(p.structure, p.name); }, NAME);
      await openSynced('Init');
    },
    async paletteFactoryPreset() {   // owner 2026-12-01 ("velour bass on the monolith d", FM-1 on factory v28): a custom preset of a factory patch goes into the palette as a preset on its factory slot; Community's Monolith D and a slot from older factory sounds say why they take a patch
      const SUF = Date.now() % 1000, BASS = `Velour Bass ${SUF}`;   // (a name no earlier run left on the FM-1)
      const pal = async () => (await T()).palette;
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => s[1]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      const slots = () => page.evaluate(() => window.__m1test.slots());
      const clear = async () => {
        for (let p = 0; p < 8; p++) {
          if ((await pal()).chips[p]?.state === 'empty') continue;
          await page.evaluate((x) => document.querySelector(`#snap-column .pal-chip[data-pos="${x}"] .pal-x`)?.click(), p);
          await until(async () => (await pal()).chips[p]?.state === 'empty', 4000);
        }
      };
      /** the engine `name`'s first card row moved by a step */
      const tweak = (name) => page.evaluate(async (n) => {
        const { rowOrder } = await import('/src/structure.ts');
        const { DEFS } = await import('/src/modules.ts');
        const p = JSON.parse(window.__m1test.patchJson());
        const a = p.assemblies.find((x) => x.name === n);
        const r = rowOrder(p, a)[0], m = p.modules.find((x) => x.id === r.module);
        const pd = DEFS[m.type].params.find((x) => x.name === r.param), v = m.params[r.param] ?? pd.min;
        const by = pd.step ?? (pd.max - pd.min) / 10;
        window.__m1test.param(m.id, r.param, v + by <= pd.max ? v + by : v - by);
      }, name);
      /** Save as… from the sidebar's ▾, under `name` */
      const saveAs = async (name) => {
        await page.click('.snap-preset-as');
        if (!(await page.waitForSelector('dialog[open] input', { timeout: 3000 }).catch(() => null))) return false;
        await page.fill('dialog[open] input', name);
        await page.keyboard.press('Enter');
        return !!(await until(async () => (await statusText()).startsWith('Saved preset'), 6000));
      };
      /** Add to palette in Commands (a name asked only for an edited sound, D-1233): the chip it filled, the frames it
       *  sent and the slots it stored */
      const add = async () => {
        const before = await slots(), t0 = await now();
        await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
        await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
        await page.fill('#commands-input', 'add to palette');
        await page.keyboard.press('Enter');
        const asked = !!(await page.waitForSelector('.name-prompt input', { timeout: 1500 }).catch(() => null));
        if (asked) await page.keyboard.press('Enter');
        const chip = await until(async () => (await pal()).chips.find((x) => x.state !== 'empty') ?? null, 30000);
        await until(async () => /palette \d/.test(await statusText()), 10000);
        const sent = await sentSince(t0);
        const stored = (await slots()).filter((s) => s.used && !before[s.slot]?.used);
        return { asked, chip, sent, stored, line: await statusText() };
      };
      const erase = async (list) => { for (const s of list) await page.evaluate((n) => window.__m1test.eraseSlot(n), s.slot).catch(() => {}); };
      await check('palette factory preset: the factory Monolith D opens, synced', await openSynced('Monolith D', (n) => page.evaluate((x) => window.__m1test.openFactory(x), n)));
      await check('palette factory preset: the chips are live', !!(await until(async () => (await pal())?.linked, 4000)));
      await clear();
      // the owner's path: factory preset Velour Lead loaded from the card's menu, a row changed, Save as… Velour Bass, Add
      await page.evaluate(() => [...document.querySelectorAll('.preset-name')].find((b) => (b.closest('[data-asm], .asm-card, .card')?.textContent ?? '').includes('Monolith D'))?.click());
      const lead = page.locator('.ctx-fixed [role="menuitem"]', { hasText: /^Velour Lead \(factory\)/ }).first();
      await check('palette factory preset: the card\'s menu lists Velour Lead (factory)', await lead.click({ timeout: 3000 }).then(() => true, () => false));
      await until(async () => JSON.parse(await patchJson()).assemblies.find((x) => x.name === 'Monolith D')?.preset === 'Velour Lead', 3000);
      await tweak('Monolith D');
      await emu.elapse(300);
      await check(`palette factory preset: Save as… ${BASS}, on the FM-1 too`, await saveAs(BASS), await statusText());
      const a = await add();
      await check(`palette factory preset: Add to palette asks nothing and puts ${BASS} on slot MONOLITH D, no patch stored (no SLOT)`,
        !a.asked && a.chip?.name === 'MONOLITH D' && a.chip.presets.includes(BASS) && !a.sent.includes(0x13) && !a.stored.length, JSON.stringify(a));
      await shot('palette-factory-preset');
      await erase(a.stored);
      await clear();
      // a user preset in a factory preset's place (D-1235): Save as… Velour Lead over the factory one, Add
      await tweak('Monolith D');
      await emu.elapse(300);
      await check('palette factory preset: Save as… Velour Lead takes the factory Velour Lead\'s place, on the FM-1 too', await saveAs('Velour Lead'), await statusText());
      const b = await add();
      await check('palette factory preset: Add to palette puts Velour Lead on slot MONOLITH D, no patch stored (no SLOT)',
        !b.asked && b.chip?.name === 'MONOLITH D' && b.chip.presets.includes('Velour Lead') && !b.sent.includes(0x13) && !b.stored.length, JSON.stringify(b));
      await erase(b.stored);
      await clear();
      // (the factory Velour Lead back in this browser, for the runs after)
      await page.evaluate(async () => { const m = await import('/src/device-presets.ts'); const u = m.userPresets().find((p) => p.name === 'Velour Lead'); if (u) m.restoreFactory(u); });
      // Community's Monolith D v1.13 (a preserved former factory instrument: today's Monolith D engine in its patch from
      // before the FX drawer, opened by its Community title since #1532, D-1247): it goes on the factory Monolith D's slot
      // as a preset (#1563, D-1248), the slot's FX drawer every effect off and its Harmonizer off, and the line says which
      // Monolith D it is. Edited from every preset, it is asked a name, the patch's, never a candidate's letter (N4)
      await check('palette factory preset: Community\'s Monolith D v1.13 opens, synced', await openSynced('Monolith D v1.13', open));
      const c = await add();
      await check('palette factory preset: Community\'s Monolith D v1.13 goes on slot MONOLITH D, no patch stored (no SLOT), and the line says it is Community\'s, the factory engine in its patch from before the FX drawer, its Harmonizer off',
        c.chip?.name === 'MONOLITH D' && !c.sent.includes(0x13) && !c.stored.length && c.line.startsWith('"Monolith D v1.13" is palette')
          && /this Monolith D v1\.13 is Community's: the factory Monolith D's engine, in its patch from before the FX drawer, so it goes on slot \d+/.test(c.line)
          && c.line.includes('Harmonizer off, not in this sound'), JSON.stringify(c));
      await shot('palette-factory-preset-community');
      await erase(c.stored);
      await clear();
      // (the preset the asked name saved, off the FM-1 and out of this browser, for the runs after)
      await page.evaluate(() => window.__m1test.presetOnFm1('Monolith D', 'Monolith D v1.13', 'Monolith D v1.13', true)).catch(() => {});
      await page.evaluate(async () => { const m = await import('/src/device-presets.ts'); for (const p of m.userPresets().filter((x) => x.name === 'Monolith D v1.13')) m.deletePreset(p.structure, p.name); });
      // a slot from older factory sounds (Hera 6 of set v27, no factory Compressor, as a 1.33 FM-1 keeps it until the factory update):
      // a patch of its own, the line says so, and a toast offers Update. The slot gets its bytes back after
      if (DEVICE) return skip('palette factory preset: a slot from older factory sounds offers the update', 'it rewrites a factory slot: the emulator only');
      const hera = (await slots()).find((s) => s.used && s.name.toUpperCase() === 'HERA 6');
      if (!hera) return skip('palette factory preset: a slot from older factory sounds offers the update', 'no HERA 6 in the bank');
      const was = await page.evaluate((n) => window.__m1test.slotBin(n), hera.slot);
      const v27 = await page.evaluate(async () => {
        const { lzUnpack } = await import('/scripts/factory-lz.ts');
        const img = new Uint8Array(await (await fetch('/firmware/factory/matryoshka-factory-v27-b749a2.bin')).arrayBuffer());
        const h = new DataView(img.buffer), dir = h.getUint32(32, true);
        for (let i = 0; i < h.getUint16(20, true); i++) {
          const e = dir + 36 * i;
          if (String.fromCharCode(...img.subarray(e, e + 20)).replace(/\0+$/, '').toUpperCase() !== 'HERA 6') continue;
          const at = h.getUint32(e + 20, true);
          return Array.from(lzUnpack(img.subarray(at, at + h.getUint16(e + 24, true))).slice(0, h.getUint16(e + 26, true)));
        }
        return null;
      });
      try {
        await page.evaluate(([n, nm, bin]) => window.__m1test.storeBin(n, nm, bin), [hera.slot, hera.name, v27]);
        await check('palette factory preset: Hera 6 of factory set v27 into its slot', JSON.stringify(await page.evaluate((n) => window.__m1test.slotBin(n), hera.slot)) === JSON.stringify(v27));
        await check('palette factory preset: today\'s Hera 6 opens, synced', await openSynced('Hera 6', (n) => page.evaluate((x) => window.__m1test.openFactory(x), n)));
        await tweak('Hera 4');
        await emu.elapse(300);
        await check(`palette factory preset: Save as… Hera Bass ${SUF} on Hera 6`, await saveAs(`Hera Bass ${SUF}`), await statusText());
        const d = await add();
        const offer = await until(() => page.evaluate(() => { const t = document.querySelector('.toast'); return t && t.querySelector('button:not(.toast-close)')?.textContent === 'Update' ? t.querySelector('span')?.textContent ?? '' : null; }), 4000);
        await check(`palette factory preset: a slot from older factory sounds: stored as a patch, the line says so`,
          d.stored.length === 1 && d.line.includes(`as slot ${hera.slot + 1} · ${hera.name} holds this patch from older factory sounds`) && d.line.endsWith('Update the FM-1\'s factory sounds, then Update palette makes it a preset on that slot'), JSON.stringify(d));
        await check(`palette factory preset: and a toast offers Update: "Slot ${hera.slot + 1} · ${hera.name} holds this patch from older factory sounds: update them…"`, !!offer && offer.startsWith(`Slot ${hera.slot + 1} · ${hera.name} holds this patch from older factory sounds: update them, then Update palette`), String(offer));
        await shot('palette-factory-preset-older');
        await erase(d.stored);
      } finally {
        await clear();
        if (was) await page.evaluate(([n, nm, bin]) => window.__m1test.storeBin(n, nm, bin), [hera.slot, hera.name, was]);
      }
      await openSynced('Init');
    },
    async olderPresetSends() {   // owner 2026-12-02, Q6 (D-1654, D-1231): a preset made on Community's Algo Four v1.13 reaches the FM-1 as its translation for today's Algo Four, under its stored name, by Send all, Add to palette and Send this patch's presets
      const SUF = Date.now() % 1000, NAME = `Velour Old ${SUF}`;   // (a name no earlier run left on the FM-1)
      const pal = async () => (await T()).palette;
      const statusText = () => page.evaluate(() => document.getElementById('audio-status')?.textContent ?? '');
      const sentSince = (t) => page.evaluate((t0) => window.__sent.filter((s) => s[0] >= t0).map((s) => s[1]), t);
      const now = () => page.evaluate(() => Math.round(performance.now()));
      const slots = () => page.evaluate(() => window.__m1test.slots());
      const onFm1 = (structure, name) => page.evaluate(([s, n]) => window.__m1test.fm1Preset(s, n), [structure, name]);
      const same = (a, b) => !!a && !!b && a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) < 1e-3);
      const clear = async () => {
        for (let p = 0; p < 8; p++) {
          if ((await pal()).chips[p]?.state === 'empty') continue;
          await page.evaluate((x) => document.querySelector(`#snap-column .pal-chip[data-pos="${x}"] .pal-x`)?.click(), p);
          await until(async () => (await pal()).chips[p]?.state === 'empty', 4000);
        }
      };
      /** NAME made on Community's Algo Four v1.13 (its first row moved off Init), stored as made and marked not on the
       *  FM-1; how today's Algo Four card lists it, and that card's label */
      const make = () => page.evaluate(async (n) => {
        const { archivedOriginals } = await import('/src/community-factory.ts');
        const { identityOf, instrumentOf } = await import('/src/instrument.ts');
        const { rowOrder, structureOf } = await import('/src/structure.ts');
        const { setRows } = await import('/src/fx-preset.ts');
        const { DEFS } = await import('/src/modules.ts');
        const m = await import('/src/device-presets.ts');
        const old = archivedOriginals().find((o) => o.title === 'Algo Four v1.13').patch();
        const oa = old.assemblies.find((x) => !x.drawer && identityOf(structureOf(old, x)).startsWith('f:'));
        const rows = rowOrder(old, oa), values = m.currentValues(old, oa);
        const pd = DEFS[old.modules.find((x) => x.id === rows[0].module).type].params.find((d) => d.name === rows[0].param);
        values[0] = pd.min + (pd.max - pd.min) * 0.37;
        setRows(old, rows, values);
        m.storePresetOf(old, oa, n);
        const p = JSON.parse(window.__m1test.patchJson());
        const a = p.assemblies.find((x) => instrumentOf(p, x) === 'f:Algo Four');
        const listed = a && m.presetsOf(p, a).find((x) => x.name === n);
        const stored = m.userPresets().find((x) => x.name === n && x.structure === structureOf(old, oa));
        return { made: stored?.structure, unsent: !!stored?.unsent, label: a?.label ?? '', listed: listed ? { structure: listed.structure, values: listed.values, tag: listed.older?.tag } : null };
      }, NAME);
      /** the stored NAME is no longer marked not on the FM-1 */
      const sent = (made) => page.evaluate(([s, n]) => import('/src/device-presets.ts').then((m) => { const p = m.userPresets().find((x) => x.structure === s && x.name === n); return !!p && !p.unsent; }), [made, NAME]);
      /** NAME taken off the FM-1 (today's Algo Four's), and made again here, unsent */
      const again = async (label) => {
        await page.evaluate(([l, n]) => window.__m1test.presetOnFm1(l, n, n, true), [label, NAME]);
        return make();
      };
      await check('older preset sends: the factory Algo Four opens, synced', await openSynced('Algo Four', (n) => page.evaluate((x) => window.__m1test.openFactory(x), n)));
      const v = await make();
      await check(`older preset sends: ${NAME} made on v1.13 is listed on today's Algo Four as made on v1.13, not on the FM-1`, !!v.listed && v.listed.tag === 'v1.13' && v.listed.structure !== v.made && v.unsent && !(await onFm1(v.listed.structure, NAME)), JSON.stringify(v));
      if (!v.listed) return;
      /** the FM-1 lists NAME on today's Algo Four with the values that card loads, and none for v1.13 */
      const lists = async () => !!(await until(async () => same(await onFm1(v.listed.structure, NAME), v.listed.values), 8000)) && !(await onFm1(v.made, NAME)) && (await sent(v.made));
      try {
        // Library › Presets, Send all
        await page.click('#view-switch [data-view="library"]');
        await page.click('#library-tabs [data-section="presets"]');
        await page.locator('button', { hasText: /^Send all to FM-1$/ }).click({ timeout: 3000 });
        await check(`older preset sends: Send all puts ${NAME} on today's Algo Four, under its stored name, translated; no longer marked not on the FM-1`, await lists(), await statusText());
        await shot('older-preset-send-all');
        await page.click('#view-switch [data-view="patch"]');
        // Add to palette: the card loads NAME (made on v1.13), the sound goes in as a preset on slot ALGO FOUR
        await check(`older preset sends: ${NAME} off the FM-1 again, made again here`, !(await onFm1((await again(v.label)).listed.structure, NAME)));
        await check('older preset sends: the chips are live', !!(await until(async () => (await pal())?.linked, 4000)));
        await clear();
        await page.evaluate(() => [...document.querySelectorAll('.preset-name')].find((b) => (b.closest('[data-asm], .asm-card, .card')?.textContent ?? '').includes('Algo Four'))?.click());
        // (its row: the name, then the "v1.13 older version · Update" badge, #1556, D-1658; the name loads it)
        const row = page.locator('.ctx-fixed .ctx-row').filter({ has: page.locator('.ctx-badge', { hasText: /^v1\.13 older version · Update$/ }) })
          .filter({ has: page.locator('[role="menuitem"]:not(.ctx-badge)', { hasText: new RegExp(`^${NAME}( · |$)`) }) }).first();
        await check(`older preset sends: the card's menu lists ${NAME} with its v1.13 older version · Update badge`, await row.locator('[role="menuitem"]:not(.ctx-badge)').click({ timeout: 3000 }).then(() => true, () => false));
        await until(async () => JSON.parse(await patchJson()).assemblies.find((x) => x.label === v.label)?.preset === NAME, 3000);
        const before = await slots(), t0 = await now();
        await page.keyboard.down('Control'); await page.keyboard.press('k'); await page.keyboard.up('Control');
        await page.waitForSelector('#commands[open]', { timeout: 3000 }).catch(() => {});
        await page.fill('#commands-input', 'add to palette');
        await page.keyboard.press('Enter');
        const asked = !!(await page.waitForSelector('.name-prompt input', { timeout: 1500 }).catch(() => null));
        if (asked) await page.keyboard.press('Enter');
        const chip = await until(async () => (await pal()).chips.find((x) => x.state !== 'empty') ?? null, 30000);
        await until(async () => /palette \d/.test(await statusText()), 10000);
        const stored = (await slots()).filter((s) => s.used && !before[s.slot]?.used);
        const a = { asked, chip, sent: await sentSince(t0), stored, line: await statusText() };
        await check(`older preset sends: Add to palette asks nothing, puts ${NAME} on slot ALGO FOUR (no SLOT), and sends it translated under its stored name`,
          !a.asked && a.chip?.name === 'ALGO FOUR' && a.chip.presets.includes(NAME) && !a.sent.includes(0x13) && !a.stored.length && (await lists()), JSON.stringify(a));
        await shot('older-preset-add-to-palette');
        for (const s of stored) await page.evaluate((n) => window.__m1test.eraseSlot(n), s.slot).catch(() => {});
        await clear();
        // FM-1 & MIDI, Send this patch's presets
        await check(`older preset sends: ${NAME} off the FM-1 again, made again here (2)`, !(await onFm1((await again(v.label)).listed.structure, NAME)));
        page.once('dialog', (d) => void d.accept());
        await page.evaluate(() => document.getElementById('dev-presets')?.click());
        await check(`older preset sends: Send this patch's presets sends ${NAME} translated under its stored name`, await lists(), await statusText());
      } finally {
        await page.evaluate(([l, n]) => window.__m1test.presetOnFm1(l, n, n, true), [v.label, NAME]).catch(() => {});
        await page.evaluate(([s, n]) => import('/src/device-presets.ts').then((m) => m.deletePreset(s, n)), [v.made, NAME]).catch(() => {});
        await clear().catch(() => {});
      }
      await openSynced('Init');
    },
    async factoryOffer() {   // D-1503 (owner 2026-12-01: "factory sounds aren't always offered"): an FM-1 on an older set gets
      // the banner pinned at the top on connect, which Connect FM-1's toast of the last status line, Sync and the follow
      // no longer replace; FM-1 & MIDI's Factory sounds line says the version against the newest, and Update brings it
      if (DEVICE) return skip('factory offer: the banner offers the newer set', 'it writes the factory region twice: the emulator only');
      const F = async () => (await T()).factory;
      const done = (re) => until(async () => { const f = await F(); return !f.busy && re.test(f.banner ?? '') ? f : null; }, 120000);
      // the emulated FM-1 gets an older set. 1.38 reads layout 7 alone (D-1705), so the scenario's fixture is today's image
      // with the version before and v31's set written into its header (its CRC fixed), served beside the site's sets
      const sets = JSON.parse(readFileSync(join(ROOT, 'web/public/firmware/factory-sets.json'), 'utf8'));
      const today = sets.sets[0];
      const OLD = today.version - 1, NEW = today.version, FIX = 'factory/fixture-older-set.bin';
      const img = new Uint8Array(readFileSync(join(ROOT, 'web/public/firmware', today.file)));
      const h = new DataView(img.buffer, img.byteOffset, img.byteLength);
      h.setUint16(6, OLD, true);
      h.setUint32(8, 0x4a1ac0, true);
      let c = 0xffff;   // (CRC-16/CCITT-FALSE of header bytes 4..61, factory-region.ts readHeader)
      for (const b of img.subarray(4, 62)) { c ^= b << 8; for (let k = 0; k < 8; k++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xffff : (c << 1) & 0xffff; }
      h.setUint16(62, c, true);
      await page.route('**/firmware/factory-sets.json*', (r) => r.fulfill({ contentType: 'application/json', body: JSON.stringify({ ...sets, sets: [...sets.sets, { ...today, file: FIX, version: OLD, set: '4a1ac0' }] }) }));
      await page.route(`**/firmware/${FIX}*`, (r) => r.fulfill({ contentType: 'application/octet-stream', body: Buffer.from(img) }));
      const has = await page.evaluate((f) => window.__m1test.installFactoryFile(f), FIX);
      const old = has && (await done(new RegExp(`installed \\(version ${OLD}\\)`)));
      await page.unroute('**/firmware/factory-sets.json*');
      await page.unroute(`**/firmware/${FIX}*`);
      await check(`factory offer: the set v${OLD} installs on the FM-1`, !!old, JSON.stringify(await F()));
      if (!old) return;
      await page.evaluate(() => document.querySelector('.pinned-banner button.primary')?.click());   // (its Close)
      await page.evaluate(() => document.getElementById('dev-btn').click());   // (FM-1 & MIDI's Reconnect)
      const banner = `Newer factory sounds (${OLD} → ${NEW})`;
      const offered = await until(async () => { const f = await F(); return f.banner === banner ? f : null; }, 8000);
      await check(`factory offer: on connect the banner says "${banner}"`, !!offered, JSON.stringify(await F()));
      // what used to take the toast's place: Connect FM-1's toast of the status line, Sync, following the panel, another toast
      await page.evaluate(async () => (await import('/src/toast.ts')).showAction('3 presets saved here are not on the FM-1', 'Send', () => {}, 20000));
      await page.waitForTimeout(3000);
      const kept = await F();
      const buttons = await page.evaluate((t) => [...document.querySelectorAll('.pinned-banner')].filter((b) => b.textContent.includes(t)).flatMap((b) => [...b.querySelectorAll('button')]).filter((b) => !b.hidden).map((b) => b.textContent).join(','), banner);
      await check('factory offer: no toast or status line replaces the banner', kept.banner === banner && buttons === 'Update,Not now', JSON.stringify({ ...kept, buttons }));
      await check(`factory offer: FM-1 & MIDI's Factory sounds line says ${OLD} against ${NEW}, with Update`, kept.line === `Version ${OLD} on this FM-1. Recommended for this firmware: version ${NEW}.` && kept.action === 'Update', JSON.stringify(kept));
      await shot('factory-offer');
      await page.evaluate(() => document.querySelector('.pinned-banner button.primary')?.click());   // (Update)
      const now = await done(new RegExp(`installed \\(version ${NEW}\\)`));
      await check(`factory offer: Update installs v${NEW} and the line says no update is needed`, now?.line === `Version ${NEW} on this FM-1. No update needed.` && now.action === 'Install again', JSON.stringify(await F()));
      await page.evaluate(() => document.querySelector('.pinned-banner button.primary')?.click());   // (its Close)
      await check('factory offer: Close takes the banner down', (await F()).banner === null);
    },
    async updatePalette() {   // Q16, Q15 (issues #1541, #1540): a preset made on an older version on the FM-1 is offered in
      // the pinned banner on connect, and Update writes it back for today's version; a palette entry stored as a whole patch
      // of an older Algo Four becomes a preset on the factory ALGO FOUR slot through Update palette, its slot freed
      if (DEVICE) return skip('update palette: older presets and an old entry brought up to date', 'it writes presets, slots and the palette: the emulator only');
      // (Algo Four as the 1.29 editor saved it into a palette: its engine an older version, v1.13)
      const old = await page.evaluate(async () => {
        const file = await (await fetch('/src/test-fixtures/palette-4-1.29.0.palette.json')).json();
        const { validatePatch } = await import('/src/patch.ts');
        const { DEFS } = await import('/src/modules.ts');
        const { currentValues } = await import('/src/device-presets.ts');
        const { structureOf } = await import('/src/structure.ts');
        const p = validatePatch(file.sounds.find((s) => s?.name === 'Algo Four T').patch, DEFS);
        const a = p.assemblies.find((x) => x.name === 'Algo Four' && !x.drawer);
        return { structure: structureOf(p, a), values: currentValues(p, a), json: JSON.stringify(p) };
      });
      await page.evaluate((o) => window.__m1test.putPreset(o.structure, 'OLD VELOUR', o.values), old);
      const O = async () => (await T()).olderPresets;
      await page.evaluate(() => document.getElementById('dev-btn').click());   // (FM-1 & MIDI's Reconnect)
      const offered = await until(async () => { const o = await O(); return o.banner === '1 preset on your FM-1 was made on older versions' ? o : null; }, 15000);
      await check('update palette: on connect the banner says "1 preset on your FM-1 was made on older versions"', !!offered, JSON.stringify(await O()));
      await shot('update-palette-banner');
      await page.evaluate(() => [...document.querySelectorAll('.pinned-banner')].find((b) => b.textContent.includes('older versions'))?.querySelector('button.primary')?.click());   // (Update)
      const done = await until(async () => { const o = await O(); return !o.busy && /^1 preset on the FM-1 updated/.test(o.banner ?? '') ? o : null; }, 15000);
      const presets = await page.evaluate(() => window.__m1test.presets());
      const velour = presets.filter((p) => p.name === 'OLD VELOUR');
      await check('update palette: Update writes it back for today\'s Algo Four and takes the original off the FM-1', !!done && velour.length === 1 && velour[0].structure !== old.structure, JSON.stringify({ banner: (await O()).banner, velour }));
      await shot('update-palette-banner-done');
      await page.evaluate(() => [...document.querySelectorAll('.pinned-banner')].find((b) => b.textContent.includes('updated'))?.querySelector('button.primary')?.click());   // (its Close)
      // (the same patch stored whole in a free slot, palette 1 pointing at it, as an editor before 1.30 stored it)
      const free = (await page.evaluate(() => window.__m1test.slots())).find((s) => !s.used)?.slot;
      await check('update palette: the FM-1 has a free slot', free !== undefined);
      if (free === undefined) return;
      const bytes = await page.evaluate((json) => window.__m1test.binFor(json), old.json);
      await page.evaluate(async ([slot, b, json]) => { await window.__m1test.storeBin(slot, 'ALGO FOUR T', b); await window.__m1test.putPaletteEntry(0, window.__m1test.entryFor(slot, 'ALGO FOUR T', json)); }, [free, bytes, old.json]);
      await page.evaluate(() => document.getElementById('dev-btn').click());
      // (fromFm1: the reconnect has read INFO again, so the editor knows this FM-1 sends its slots back)
      const chip = await until(async () => { const p = (await T()).palette; return p?.linked && p.chips[0]?.name === 'ALGO FOUR T' && p.chips[0].fromFm1 ? p.chips[0] : null; }, 15000);
      await check('update palette: palette 1 plays the stored ALGO FOUR T', !!chip, JSON.stringify((await T()).palette?.chips[0]));
      // (Update palette's one prompt, owner 2026-12-14: the line under the head, once it has counted the entry)
      const older = await until(() => page.evaluate(() => [...document.querySelectorAll('.palette-older')].find((l) => !l.hidden && l.offsetParent)?.textContent ?? null), 60000);
      await check('update palette: the line under the head says "1 entry uses older versions · Update palette"', older === '1 entry uses older versions · Update palette', String(older));
      await page.evaluate(() => [...document.querySelectorAll('.palette-older')].find((l) => !l.hidden && l.offsetParent)?.querySelector('.palette-older-go')?.click());
      const row = await until(() => page.evaluate(() => document.querySelector('form.consolidate .consolidate-line')?.textContent ?? null), 60000);
      await check('update palette: its confirmation lists palette 1 folding onto slot 7 · ALGO FOUR', !!row && row.startsWith('1 · ALGO FOUR T → slot 7 · ALGO FOUR'), String(row));
      await shot('update-palette-confirm');
      await page.evaluate(() => document.querySelector('form.consolidate button.primary')?.click());
      const line = await until(async () => { const l = (await T()).line ?? ''; return /^Updated the FM-1’s palette/.test(l) ? l : null; }, 60000);
      const after = (await T()).palette?.chips[0];
      const slots = await page.evaluate(() => window.__m1test.slots());
      await check('update palette: the summary says palette 1 folded onto slot 7, its slot freed', !!line && line.includes('1 · ALGO FOUR T: folded onto slot 7 · ALGO FOUR') && line.includes(`slot ${free + 1} freed`), String(line));
      await check('update palette: the extra slot is free and palette 1 still plays its sound', !slots.find((s) => s.slot === free)?.used && !!after && after.state === 'ok', JSON.stringify(after));
      await shot('update-palette-done');
    },
    async olderDrawer() {   // 1.34.1 (build/drawerloss/report.md; owner 2026-12-03 "yes, do it"): a palette entry naming an FX
      // drawer preset the FM-1 keeps for the drawer as 1.33 built it (a v1 record under the 808 Kit's 1.33 hash, its Drive
      // from before the dc row) is counted older, and Update palette writes its translation under its own name and points
      // the entry at it
      if (DEVICE) return skip('older drawer: a 1.33 drawer preset translated and its entry pointed at it', 'it writes presets and the palette: the emulator only');
      const slots = await page.evaluate(() => window.__m1test.slots());
      const kit = slots.find((s) => s.used && s.name === '808 KIT');
      if (!kit) return skip('older drawer: a 1.33 drawer preset translated and its entry pointed at it', 'no 808 KIT slot on this FM-1');
      // (today's factory 808 Kit as the slot holds it, its drawer instrument, the record its factory values make, and the
      // same as the 1.33 drawer kept it: the dc row left out, under the 1.33 hash)
      const made = await page.evaluate(async (slot) => {
        const { FM1_PRESETS } = await import('/src/presets.ts');
        const { layout } = await import('/src/patchbin.ts');
        const { capturePreset } = await import('/src/device-presets.ts');
        const { olderDrawers, todayDrawer, drawerRecordUpdate } = await import('/src/older-drawer.ts');
        const p = FM1_PRESETS['808 Kit']();
        const same = JSON.stringify(window.__m1test.binFor(JSON.stringify(p))) === JSON.stringify(await window.__m1test.slotBin(slot));
        const dev = layout(p).devs.findIndex((d) => d.asm !== undefined && todayDrawer(p, p.assemblies.find((a) => a.id === d.asm)));
        const a = p.assemblies.find((x) => x.id === layout(p).devs[dev].asm), d = todayDrawer(p, a), today = capturePreset(p, a, 'x').values;
        const form = olderDrawers(d.base, d.effects)[0];
        // (the 1.33 record: every row but one of each dc effect's, the one whose translation gives today's back)
        const old = (() => { for (let i = 0; i < today.length - 4; i++) { const v = [...today.slice(0, i), ...today.slice(i + 1, -4), ...today.slice(-4)]; v[v.length - 2] = form.effects.length; if (JSON.stringify(drawerRecordUpdate(form.key, v, d.base, d.effects)) === JSON.stringify(today)) return v; } return null; })();
        return { same, dev, base: d.base, key: d.key, from: form.key, old };
      }, kit.slot);
      await check('older drawer: the 808 KIT slot holds today\'s factory 808 Kit and its 1.33 record is made', made.same && !!made.old && made.from === 'e705ffba', JSON.stringify({ ...made, old: made.old?.length }));
      if (!made.same || !made.old) return;
      await page.evaluate(async (m) => {
        await window.__m1test.putPreset(m.from, 'KIT DUSTY', m.old);
        await window.__m1test.putPaletteEntry(1, { slot: m.slot, name: '808 KIT', pattern: 0, devices: [{ dev: m.dev, structure: parseInt(m.base, 16) >>> 0, pstructure: parseInt(m.from, 16) >>> 0, name: 'KIT DUSTY' }] });
      }, { ...made, slot: kit.slot });
      const listed = (await page.evaluate(() => window.__m1test.presets())).filter((p) => p.name === 'KIT DUSTY');
      await check('older drawer: the FM-1 holds KIT DUSTY as a v1 record under the 1.33 hash', listed.length === 1 && listed[0].structure === made.from && !listed[0].flags, JSON.stringify(listed));
      await page.evaluate(() => document.getElementById('dev-btn').click());   // (Reconnect: the palette read again)
      // (fromFm1: the reconnect has read INFO again, so the editor knows this FM-1 sends its slots back)
      await until(async () => { const p = (await T()).palette; return p?.linked && p.chips[1]?.name === '808 KIT' && p.chips[1].fromFm1; }, 15000);
      const banner = (await until(async () => { const b = (await T()).olderPresets?.banner ?? ''; return /made on older versions/.test(b) ? b : null; }, 15000)) ?? '';
      await check('older drawer: on connect the banner counts it among the presets made on older versions', /made on older versions/.test(banner), banner);
      // (Update palette's one prompt, owner 2026-12-14: the line under the head, once it has counted the entry)
      await until(() => page.evaluate(() => [...document.querySelectorAll('.palette-older')].some((l) => !l.hidden && l.offsetParent)), 60000);
      await page.evaluate(() => [...document.querySelectorAll('.palette-older')].find((l) => !l.hidden && l.offsetParent)?.querySelector('.palette-older-go')?.click());
      // (the confirmation comes after Update palette has read the slots and presets: an empty list is no answer yet)
      const rows = await until(() => page.evaluate(() => { const r = [...document.querySelectorAll('form.consolidate .consolidate-step')].map((x) => x.textContent); return r.length ? r : null; }), 60000);
      const row = rows?.find((r) => r.startsWith('2 · 808 KIT'));
      await check('older drawer: Update palette lists palette 2: KIT DUSTY from the 1.33 FX drawer, translated and sent', !!row && row.includes('preset KIT DUSTY from the 1.33 FX drawer'), JSON.stringify(rows));
      await shot('older-drawer-confirm');
      await page.evaluate(() => document.querySelector('form.consolidate button.primary')?.click());
      const line = await until(async () => { const l = (await T()).line ?? ''; return /^Updated the FM-1’s palette/.test(l) ? l : null; }, 60000);
      const after = await page.evaluate(async () => ({ presets: (await window.__m1test.presets()).filter((p) => p.name === 'KIT DUSTY'), entry: await window.__m1test.paletteEntry(1) }));
      const v2 = after.presets.find((p) => p.structure === made.key);
      await check('older drawer: the FM-1 holds KIT DUSTY for today\'s drawer (v2, under its own name) and keeps the 1.33 one', !!line && !!v2 && after.presets.some((p) => p.structure === made.from), JSON.stringify({ line, presets: after.presets }));
      await check('older drawer: palette 2 names it now, under the 808 Kit\'s structure', after.entry?.devices[0]?.pstructure === (parseInt(made.base, 16) >>> 0) && after.entry.devices[0].name === 'KIT DUSTY', JSON.stringify(after.entry));
      await shot('older-drawer-done');
    },
    async modernSwitch() {   // D-194, D-1962: the FM-1 has no CONTROLS row; FM-1 & MIDI › Controls choosing the other layout opens
                             // Install firmware with its legacy box set for that layout's firmware, and changes nothing on the FM-1
      await check('modernSwitch: the 808 Kit opens, synced', await openSynced('808 Kit'));
      const before = (await T()).layout, other = before.fm1 === 'modern' ? 'classic' : 'modern';
      await page.evaluate((v) => { const s = document.getElementById('layout-sel'); s.value = v; s.dispatchEvent(new Event('change')); }, other);
      const shown = await page.evaluate(() => ({ open: !document.getElementById('flash-view').hidden, legacy: document.getElementById('install-legacy').checked }));
      await check(`modernSwitch: choosing ${other === 'classic' ? 'LEGACY' : 'MODERN'} opens Install firmware with the legacy box ${other === 'classic' ? 'ticked' : 'unticked'}`,
        shown.open && shown.legacy === (other === 'classic'), JSON.stringify(shown));
      const after = (await T()).layout;
      await check('modernSwitch: the FM-1 keeps its layout, and FM-1 & MIDI still shows it', after.fm1 === before.fm1 && after.chosen === (before.fm1 ?? 'classic'), JSON.stringify(after));
      await page.evaluate(() => document.getElementById('install-close').click());
    },
    async modernLock() {   // #552 (D-1905): a held button's layer + HOME stays open after the button is let go, until HOME again
      await check('modernLock: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await modern('modernLock', async () => {
        await emu.key(B.play, true);
        await emu.elapse(900);
        await check('modernLock: PLAY held alone shows the track mute keys', await emu.waitText('mute', 2000));
        await emu.tap(B.home);
        await check('modernLock: PLAY held + HOME: PLAY LOCKED', await emu.waitText('LOCKED', 2000));
        await emu.key(B.play, false);
        await emu.elapse(800);
        await check('modernLock: PLAY let go: its layer stays open, the transport stopped', (await emu.text('mute')) && !(await T()).deviceRunning);
        await emu.snap('modern-lock');
        await emu.tap(B.home);
        await emu.elapse(600);
        await check('modernLock: HOME again closes it', !(await emu.text('mute')) && !(await T()).deviceRunning);
      });
    },
    async modernClear() {
      await check('modernClear: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await modern('modernClear', async () => {
        await emu.tap(B.seq, 120);
        const shown = await emu.waitText('PATTERN 1:', 3000);
        for (const k of [0, 4, 8]) await emu.tap(WHITE[k]);
        const before = await notesUntil(ns => ns.length === 3);
        await check('modernClear: three hits on the drum grid', shown && before.length === 3, fmt(before));
        const ask = async () => {
          await emu.key(B.seq, true);
          await emu.elapse(150);
          await emu.tap(B.rec);
          await check('modernClear: SEQ + REC asks before clearing', await emu.waitText('REC AGAIN', 1500) && await emu.text('CLEAR P01'));
        };
        await ask();
        await emu.key(B.seq, false);
        await emu.elapse(400);
        const intact = async () => JSON.stringify(await trackNotes()) === JSON.stringify(before);
        await check('modernClear: releasing SEQ cancels silently, all three hits stay',
          !(await emu.text('REC AGAIN')) && !(await emu.text('NOT CLEARED')) && await intact());
        await emu.snap('modern-not-cleared');
        await ask();
        await emu.tap(B.rec);
        await emu.key(B.seq, false);
        const empty = async () => !(await notesUntil(ns => !ns.length)).length;
        await check('modernClear: REC again clears the track in the editor and on STEPS', await empty() && await emu.waitText('PATTERN 1:', 1500) && !(await emu.text('REC AGAIN')));
        const history = async key => {
          await emu.key(B.edit, true);
          await emu.elapse(150);
          await emu.tap(key);
          // Releasing EDIT restores the pattern header, ending its message.
          const shown = await emu.waitText(key === B.octDown ? 'UNDONE' : 'REDONE', 1500);
          await emu.key(B.edit, false);
          await emu.elapse(300);
          return shown;
        };
        await check('modernClear: EDIT + OCT- restores the hits', await history(B.octDown) && !!(await until(intact, 2000)));
        await emu.snap('modern-undone');
        await check('modernClear: EDIT + OCT+ clears the track again', await history(B.octUp) && await empty());
        await check('modernClear: undo again before CLEAR ALL', await history(B.octDown) && !!(await until(intact, 2000)));
        await emu.tap(B.env);
        await emu.turn(ENC.algo, 1);
        await check('modernClear: TRACKS page two offers CLEAR ALL', await emu.waitText('CLEAR ALL', 2000));
        await emu.turn(ENC.k4, 1);
        await check('modernClear: K4 arms the clear without deleting the hits', await emu.waitText('HOLD GLO', 1500) && await intact());
        await emu.key(B.glo, true);
        await emu.elapse(2300);
        await emu.key(B.glo, false);
        await check('modernClear: GLO held clears patterns and songs', await emu.waitText('PATTERNS + SONGS', 2000) && await emu.text('CLEARED') && await empty());
        await emu.tap(B.env);
        await emu.tap(B.home);
      });
    },
    async modernEnv() {
      await check('modernEnv: Silver Box opens, synced', await openSynced('Silver Box'));
      const swingOf = async () => JSON.parse(await patchJson()).modules.find((m) => m.type === 'steps')?.params?.swing ?? 50;
      await modern('modernEnv', async () => {
        await emu.tap(B.seq);
        await emu.tap(B.env, 120);
        // LENGTH straddles the slider's edge at 16 steps. RATE and GATE sit on solid backgrounds.
        await check('modernEnv: ENV from STEPS opens TRACKS', await emu.waitText('TRACKS', 2000) && await emu.text('RATE') && await emu.text('GATE'));
        await emu.snap('modern-tracks');
        const before = await swingOf();
        await emu.turn(ENC.k3, 3);
        await check('modernEnv: K3: the track\'s swing, the editor follows', !!(await until(async () => (await swingOf()) > before, 3000)), `swing ${await swingOf()}`);
        // Let the reverse turn finish on the swing row. A detent during ENV would consume its tap.
        const raised = await swingOf();
        await emu.turn(ENC.k3, -3);
        await check('modernEnv: K3 back reduces swing', !!(await until(async () => (await swingOf()) < raised, 3000)));
        await emu.turn(ENC.algo, 1);
        await check('modernEnv: ALGO: 2/2, SWING NOTE', await emu.waitText('SWING NOTE', 2000) && await emu.waitText('CLEAR ALL', 2000));
        await emu.tap(B.env, 120);
        const back = await emu.waitText('PRESS REC', 3000) && await emu.text('TO WRITE NOTES');
        await emu.snap('modern-return-roll');
        await check('modernEnv: ENV again returns to the empty piano roll', back, JSON.stringify((await page.evaluate(() => window.__m1test.panel())).fm1));
        await emu.tap(B.home);
      });
    },
    async modernSel() {
      await check('modernSel: the 808 Kit opens, synced', await openSynced('808 Kit'));
      await modern('modernSel', async () => {
        const unarmed = async () => !(await T()).armed.length;
        await omittedDevice(B.scl, '808 KIT');
        await check('modernSel: holding SEL alone leaves the kit unarmed', await unarmed() && !(await emu.text('ARMED')));
        await seqWith(B.scl, () => emu.tap(BLACK[0]));
        await check('modernSel: SEL + black 1 cannot arm a lone kit', await noneArmed());
        await armFirstTrack();
        const kit = JSON.parse(await patchJson()).assemblies.find(a => a.name === '808 kit');
        const kitArmed = async () => {
          const a = (await T()).armed;
          return a.length === 1 && a[0] === `a${kit.id}`;
        };
        await check(`modernSel: ${modern146 ? 'GLO' : 'ENV'} + black 1 arms the kit`, await emu.waitText('DRUMS', 2000)
          && !!(await until(kitArmed, 3000)), JSON.stringify((await T()).armed));
        await seqWith(B.scl, () => emu.tap(BLACK[0]));
        await check('modernSel: SEL + black 1 cannot disarm it either', await emu.text('DRUMS') && await kitArmed());
      });
    },
    async editorIgnore() {   // #702: GLO > LINK > CONNECTIONS > EDITOR at IGNORE: the editor lets go, Connect skips the FM-1 and says why
      // (the rig tools' page connects to an FM-1 at IGNORE all the same: the test rig is set so, D-123)
      if (DEVICE) return skip('editor ignore: the editor leaves an FM-1 at IGNORE alone', 'the test tools\' page connects to it by design (#702)');
      /** GLO > LINK > CONNECTIONS, EDITOR its K4 (#1861; not 'EDITOR': the footer may say FROM EDITOR) */
      const editorRow = () => menuTo('CONNECTIONS');
      const row = await editorRow();
      const was = (await emu.text('IGNORE')) ? 'IGNORE' : 'ALLOW';   // (left as found at the end; nothing here SAVEs it)
      if (was === 'IGNORE') {
        await emu.tap(B.glo);
        return skip('editor ignore: the editor leaves an FM-1 at IGNORE alone', 'EDITOR was IGNORE already: left as it was');
      }
      await emu.turn(ENC.k4, 1);
      await emu.elapse(400);
      await check('editor ignore: GLO > LINK > CONNECTIONS, K4 right: EDITOR IGNORE', row && (await emu.text('IGNORE')) && (await emu.text('CONNECTIONS')));
      await emu.snap('editor-ignore');
      const gone = await until(async () => { const x = await T(); return !x.connected ? x : null; }, 4000);
      await check('editor ignore: set while linked, the editor lets go of the FM-1', !!gone, (await T()).status ?? '');
      await emu.tap(B.glo);
      await emu.waitOwnPage(3000);
      const sent = await page.evaluate(() => (window.__sent ?? []).length);
      await page.evaluate(() => { document.getElementById('dev-status').textContent = ''; });
      await connect();
      // (the attempt holds the port while it waits for HELLO's answer: its end is the status line's message)
      const s = (await until(async () => { const x = await T(); return !x.connected && x.status ? x : null; }, 8000)) ?? (await T());
      const after = await page.evaluate((n) => (window.__sent ?? []).slice(n).map((x) => x[1]), sent);
      await check('editor ignore: Connect does not link to it', !s.connected && s.chip === 'not connected', `connected ${s.connected}, chip ${s.chip}`);
      await check('editor ignore: nothing but HELLO went to it', after.length > 0 && after.every((c) => c === 0x01), after.join(' '));
      await shot('editor-ignore');
      await editorRow();
      await emu.turn(ENC.k4, -1);
      await emu.elapse(400);
      await check('editor ignore: K4 left: EDITOR ALLOW, as it was before the scenario', ((await rowValue('EDITOR')) ?? ((await emu.text('ALLOW')) ? 'ALLOW' : '')) === 'ALLOW' && was === 'ALLOW', `was ${was}`);
      await emu.tap(B.glo);
      await emu.waitOwnPage(3000);
      await connect();
      const back = (await until(async () => { const x = await T(); return x.live ? x : null; })) ?? (await T());
      await check('editor ignore: at ALLOW, Connect links and syncs again', back.connected && back.live && back.chip === 'synced', `chip ${back.chip}`);
      // (a Connect click while still linked opens FM-1 & MIDI: closed, so the next scenarios' clicks reach the page)
      await page.evaluate(() => document.querySelectorAll('dialog[open]').forEach((d) => d.close()));
    },
    async oneCore() {   // #1702 (owner 2026-12-06, "yes for one core"): a second core given up shows in the bar and keeps why
      // (one core until power-off from here: a per-PR scenario, run alone, never before another one)
      // (DIAG 115's record words count only while DIAG 114 says barred: before, .noinit holds whatever power-on left)
      const rec = (w) => ({ why: w[3] & 0xff, selfTest: (w[3] >> 8) & 1, fn: w[4].toString(16), arg: w[5], ms: w[6], halves: w[7] });
      const [c0] = await emu.diagWords(114);
      await check('one core: both cores run and nothing is barred before (DIAG 114)', (c0 & 0xff) === 1 && !((c0 >> 16) & 0xff), `word 0 ${c0.toString(16)}`);
      await emu.diagWords(113);                         // (one wrong check word for the next self-test, within 100 ms)
      await check('one core: core 1 refuses the wrong job; the bar says 1 CORE: POWER OFF TO RESET', await waitMessage('1 CORE: POWER OFF TO RESET', 3000));
      await emu.snap('one-core-bar');
      const [c1] = await emu.diagWords(114);
      const r1 = rec(await emu.diagWords(115));
      await check('one core: held and barred, given up for a refused job (DIAG 114)', (c1 & 0xff) === 0 && ((c1 >> 8) & 0xff) === 1 && ((c1 >> 16) & 0xff) === 1,
        `word 0 ${c1.toString(16)}`);
      await check('one core: DIAG 115 keeps why (refused), the job (the self-test\'s) and when (fm1_ms, audio halves)',
        r1.why === 1 && r1.selfTest === 1 && r1.ms > 0 && r1.halves > 0, JSON.stringify(r1));
      const tab = await menuTo('VERSION');            // (SYSTEM > INFO)
      const v = tab ? await rowValue('PROCESSOR') : null;
      await check('one core: GLO > SYSTEM > INFO > PROCESSOR reads 1 CORE', v === '1 CORE', `${tab ? 'SYSTEM > INFO' : 'no INFO page'}: ${v}`);
      await menuClose();
    },
  };
  // the owner's device check of the release, as scenarios (device-check.mjs, the checks that need no ears, hands or power
  // switch), after the ones above; `page` is a getter (reconnect opens a new one)
  Object.assign(scenarios, checkScenarios({
    emu, get page() { return page; }, T, open, patchJson, openSynced, sentAfter, check, loudCheck, until, trackNotes, notesUntil, fmt,
    noteAt, shot, passProfile, skip, B, BLACK, WHITE, ENC, C4, QUIET, LOUD, SLACK, DEVICE, REAL, OUT,
  }));

  // (what came before the first scenario: the slot's wait, the builds, the dev server, the emulator's boot, the browser)
  const timings = [scenarioTiming('(setup)', Date.now() - runStart, null, [])];
  console.log(`   (setup: ${(timings[0].wallMs / 1000).toFixed(1)} s)`);
  try {
    for (const [name, run] of Object.entries(scenarios)) {
      if ((only || REAL) && name !== 'connect' && !(only ?? Object.keys(RIG_SCENARIOS)).includes(name)) continue;   // (connect opens the editor and syncs: the others need it; a rig runs RIG_SCENARIOS, D-1151)
      if (!only && !REAL && PER_PR_SCENARIOS.includes(name)) continue;   // (D-1158: their pull requests run them)
      console.log(`-- ${name}`);
      const started = Date.now();
      const first = results.length;
      let emuStart = null, emuEnd = null;
      clock.scenario = name;
      clock.last = started;
      const progress = () => ({ scenario: name, elapsedMs: Date.now() - started, pending: emuProc?.channel.pending ?? [], at: new Date().toISOString() });
      const heartbeat = setInterval(() => {
        const state = progress();
        writeFileSync(join(OUT, 'progress.json'), JSON.stringify(state, null, 1));
        console.log(`  ${name}: ${Math.round(state.elapsedMs / 1000)}s; ${state.pending.join(', ') || 'waiting on browser or device'}`);
      }, 30000);
      try {
        await withDeadline(async () => {
          if (emuProc) emuStart = await emuProc.ms();
          if (DEVICE) await ensureRigIgnored(emu, B, ENC);
          if (name !== 'connect') await fresh(name);
          await run();
          if (DEVICE) await ensureRigIgnored(emu, B, ENC);
          if (emuProc) emuEnd = await emuProc.ms();
        }, 600000, `scenario ${name}`);
      } catch (e) {
        writeFileSync(join(OUT, `${name}-failure.json`), JSON.stringify({ ...progress(), error: e.stack }, null, 1));
        await check(`${name}: ran to the end`, false, e.message.split('\n')[0]);
        await withDeadline(() => shot(`${name}-error`), 5000, 'failure screenshot').catch(() => {});
        // A timed-out operation can still be running. Never overlap the next scenario with it.
        if (e instanceof RigIsolationError || e.name === 'DeadlineError' || emuProc?.channel.error) break;
        if (DEVICE) await withDeadline(() => ensureRigIgnored(emu, B, ENC), 15000, 'rig editor isolation recovery');
      } finally {
        clearInterval(heartbeat);
        const t = scenarioTiming(name, Date.now() - started, emuEnd === null ? null : emuEnd - emuStart, results.slice(first));
        timings.push(t);
        writeFileSync(join(OUT, 'timings.json'), JSON.stringify(timings, null, 1));
        console.log(`   (${name}: ${(t.wallMs / 1000).toFixed(1)} s${t.emuMs === null ? '' : `, ${(t.emuMs / 1000).toFixed(1)} s emulated`})`);
      }
    }
    // the stacks' canary (D-373): after a full run, a shard or a part of one, the most each held since boot (its paint,
    // DIAG page 124) stays at most half its size; the build's gate counts only calls by name (D-1124), this load also
    // reaches the ones through pointers. The supervisor stack's since #1904 (6,912 B; it held at most 3,244 B).
    if ((!only || SHARD || PART) && emu.rp) {
      const d = await withDeadline(() => emu.diagWords(124), 10000, 'DIAG 124').catch((e) => e);
      if (d instanceof Error) await check('main stack: held at most half its size since boot (DIAG 124)', false, d.message);
      else {
        await check('main stack: held at most half its size since boot (DIAG 124)', d[4] * 2 <= d[3], `${d[4]} of ${d[3]} B; supervisor ${d[6]} of ${d[5]} B`);
        await check('supervisor stack: held at most half its size since boot (DIAG 124)', d[6] * 2 <= d[5], `${d[6]} of ${d[5]} B`);
      }
    }
  } finally {
    writeFileSync(join(OUT, 'results.json'), JSON.stringify(results, null, 1));
    // the stack paint nobody reached (#273, serve.rs `stacks`): how deep the firmware's stacks went in these scenarios
    if (emuProc instanceof Emu) console.log(`  emu ${await Promise.race([emuProc.cmd('stacks'), new Promise((r) => setTimeout(() => r('stacks: no answer'), 3000))])}`);
    if (!flag('--keep')) {
      await withDeadline(() => browser.close(), 5000, 'browser shutdown').catch(() => {});
      emuProc?.quit();
      vite?.kill();
    }
  }
  const failed = results.filter((r) => !r.ok), skipped = results.filter((r) => r.skipped);
  const passed = results.length - failed.length - skipped.length;
  // (a run of every scenario on the emulator marks its build: passed, its sha256; failed, no mark)
  if (fw && !DEVICE && !only) {
    if (!failed.length) writeFileSync(scenariosMark(fw), `${sha256(fw)}\n${new Date().toISOString()}\n`);
    else rmSync(scenariosMark(fw), { force: true });
  }
  if (installedGate) console.log(`\nthe rig runs firmware CI run ${opt('--install')}, installed after the gate ${installedGate}`);
  console.log(`\n${passed} of ${results.length} checks passed${skipped.length ? `, ${skipped.length} skipped (${skipped.map((f) => `${f.name}: ${f.reason}`).join('; ')})` : ''}${failed.length ? `; failed: ${failed.map((f) => f.name).join('; ')}` : ''}`);
  process.exit(failed.length ? 1 : 0);   // (a skip is no failure)
}

main().catch(async (e) => {
  console.error(e);
  if (existsSync(OUT)) writeFileSync(join(OUT, 'failure.json'), JSON.stringify({ error: e.stack, at: new Date().toISOString() }, null, 1));
  await withDeadline(() => testBrowser?.close() ?? Promise.resolve(), 5000, 'browser shutdown').catch(() => {});
  process.exit(2);
});
