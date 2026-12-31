// SPDX-License-Identifier: GPL-3.0-only
// From the repo root after tools/instrument_test.sh:
//   node web/scripts/emu-instrument.mjs APP_BIN LINK_BIN [build/glass.ins] [--modern146]
// m1emu's in-process mailbox only; never open a MIDI port or audio device.
import { execFileSync } from 'node:child_process';
import { accessSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { acquireEmulatorSlot } from './emu-slot.mjs';
import { factoryFor, runEmulatorProcess } from './emu-process.mjs';

const cwd = fileURLToPath(new URL('../../', import.meta.url));
const args = process.argv.slice(2);
const [app, link, record = join(cwd, 'build/glass.ins'), ...extra] = args.filter(a => a !== '--modern146');
if (!app || !link || extra.length) throw new Error('Usage: node web/scripts/emu-instrument.mjs APP_BIN LINK_BIN [glass.ins] [--modern146]');
const factory = factoryFor(cwd, args.includes('--modern146') ? 'matryoshka-modern146.bin' : app);
for (const path of [app, link, record, factory]) accessSync(path);
const release = await acquireEmulatorSlot();
try {
  const isa = execFileSync('tools/emu/isa_fix.sh', { cwd, encoding: 'utf8', stdio: ['ignore', 'pipe', 'inherit'] }).trim();
  process.exitCode = await runEmulatorProcess('cargo', ['run', '--release', '--quiet', '--manifest-path', 'tools/emu/Cargo.toml',
    '--config', isa, '--', 'instrument', resolve(app), '--link', resolve(link), '--record', resolve(record), '--factory', factory],
  { cwd, timeoutMs: 300000 });
} finally {
  release();
}
