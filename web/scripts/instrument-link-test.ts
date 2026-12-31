// SPDX-License-Identifier: GPL-3.0-only
// From web, after generating panel fixtures: npx vite-node scripts/instrument-link-test.ts ../build/glass.ins
// A private pipe takes whole SysEx messages. No access to Web MIDI, an emulator or a physical FM-1.
import assert from 'node:assert/strict';
import { execFileSync, spawn } from 'node:child_process';
import { once } from 'node:events';
import { readFileSync, writeFileSync } from 'node:fs';
import { parseInstrumentArchive } from '../src/instrument-archive';
import { crc16, frame, helloFrame, parse, parseInfo } from '../src/protocol';
import { DeviceLink } from '../src/device';
import { FEATURE35_BANK_CLEAR, FEATURE35_INSTRUMENTS, INSTRUMENT, InstrumentRefused, readInstrumentArchive, readInstruments, removeInstrument, sendInstrument, type InstrumentRequest } from '../src/instrument-link';

const path = process.argv[2];
assert(path, 'Supply the path of a compiled INS1 file.');
const source = new Uint8Array(readFileSync(path));
assert(source.length > 384, 'Use a multi-chunk instrument.');
const test = '../firmware/test/instrument_link_test.c';
const exe = '../build/instrument_link_test';
const cc = process.env.CC || 'cc';
const flags = ['-O0', '-ffunction-sections', '-Wno-macro-redefined'];
execFileSync(cc, [...flags, '-DINSTRUMENT_CODEC', '-c', test, '-o', `${exe}.o`], { stdio: 'inherit' });
execFileSync(cc, [...flags, '-DINSTRUMENT_LEGACY', '-c', test, '-o', `${exe}-legacy.o`], { stdio: 'inherit' });
execFileSync(cc, [...flags, process.platform === 'darwin' ? '-Wl,-dead_strip' : '-Wl,--gc-sections', test, `${exe}.o`, `${exe}-legacy.o`, '-o', exe], { stdio: 'inherit' });
const host = spawn(exe, { stdio: ['pipe', 'pipe', 'inherit'] });
const exit = once(host, 'exit');
const replies = host.stdout[Symbol.asyncIterator]();
const request: InstrumentRequest = async (wire, match) => {
  host.stdin.write(wire);
  const answer: number[] = [];
  while (answer.at(-1) !== 0xf7) {
    const data = await replies.next();
    assert(!data.done, 'RAM receiver ended without replying');
    answer.push(...data.value);
  }
  const reply = parse(answer);
  assert(reply && match(reply));
  return reply;
};
const refused = (code: InstrumentRefused['code']) => (e: unknown) => e instanceof InstrumentRefused && e.code === code;
try {
  const hello = await request(helloFrame(), () => true);
  assert.equal(parseInfo(hello)?.features35, FEATURE35_INSTRUMENTS | FEATURE35_BANK_CLEAR);
  const first = { slot: 0, bytes: source };
  assert(!parseInfo({ ...hello, payload: hello.payload.slice(0, 35) })?.features35);
  const offline = new DeviceLink();
  offline.info = parseInfo(hello);
  assert.equal(offline.takesInstruments, false);
  await assert.rejects(offline.sendInstrument(source), refused('unsupported'));
  await assert.rejects(offline.readInstruments(), refused('unsupported'));
  await assert.rejects(offline.removeInstrument(first), refused('unsupported'));
  await assert.rejects(offline.readInstrumentArchive(), refused('unsupported'));
  assert.deepEqual(await readInstruments(request), []);
  // Disconnect after accepting the first chunk. The next chunk cannot continue the old transaction after boot.
  let cut = false;
  await assert.rejects(sendInstrument(async (...args) => {
    const p = await request(...args);
    if (!cut) { host.stdin.write(Uint8Array.of(0)); cut = true; }
    return p;
  }, source), refused('interrupted'));
  assert.deepEqual(await readInstruments(request), []);
  // Corrupt data without changing the declared CRC. No slot may be committed.
  await assert.rejects(sendInstrument((wire, ...args) => {
    const p = parse(wire)!;
    if (p.payload[0] === INSTRUMENT.chunk && !p.payload[2] && !p.payload[3]) p.payload[8] ^= 1;
    return request(frame(p.cmd, p.payload), ...args);
  }, source), refused('checksum'));
  assert.deepEqual(await readInstruments(request), []);
  // A repeated upload chunk is harmless, even when the receiver saw it before the reply was lost.
  await sendInstrument(async (wire, ...args) => {
    if (parse(wire)!.payload[0] === INSTRUMENT.chunk) await request(wire, ...args);
    return request(wire, ...args);
  }, source);
  host.stdin.write(Uint8Array.of(0));
  assert.deepEqual(await readInstruments(request), [first]);
  assert.equal(parseInfo(await request(helloFrame(), () => true))?.features35, FEATURE35_INSTRUMENTS);
  await assert.rejects(sendInstrument(request, source), refused('duplicate'));
  const invalid = source.slice();
  invalid[12] = 0;
  await assert.rejects(sendInstrument(request, invalid), refused('invalid'));
  await assert.rejects(readInstruments(async (...args) => {
    const reply = await request(...args);
    if (reply.payload[0] === INSTRUMENT.get) reply.payload[9] ^= 1;
    return reply;
  }), refused('checksum'));
  assert.deepEqual(await readInstruments(request), [first]);
  // A second instrument may share its name, structure and all presets. Drop the final reply, then recover by reading.
  const fork = source.slice();
  const last = 12 + fork[10];
  fork[last] = fork[last] === 49 ? 50 : 49;
  let commits = 0;
  await assert.rejects(sendInstrument(async (...args) => {
    const reply = await request(...args);
    if (reply.payload[0] === INSTRUMENT.install) {
      assert.equal(args[3], 1);
      commits++;
      throw new Error('commit response lost');
    }
    return reply;
  }, fork), refused('interrupted'));
  assert.equal(commits, 1);
  host.stdin.write(Uint8Array.of(0));
  const second = { slot: 1, bytes: fork };
  assert.deepEqual(await readInstruments(request), [first, second]);
  const archive = await readInstrumentArchive(request);
  assert.deepEqual(archive.subarray(44, 44 + source.length), source);
  await assert.rejects(readInstrumentArchive(async (...args) => {
    const p = await request(...args);
    if (p.payload[0] === INSTRUMENT.record && !p.payload[2] && !p.payload[3]) p.payload[9] ^= 1;
    return p;
  }), refused('checksum'));
  let reads = 0;
  await assert.rejects(readInstrumentArchive(async (...args) => {
    const p = await request(...args);
    if (p.payload[0] === INSTRUMENT.inventory && ++reads === 2) p.payload[25] ^= 1;
    return p;
  }), refused('interrupted'));
  // A stale CRC, identity or revision, or an incomplete REMOVE, must not delete either copy.
  for (const [at, refusal] of [[6, 'interrupted'], [8, 'changed'], [12, 'changed'], [15, 'invalid']] as const) {
    await assert.rejects(removeInstrument((wire, ...args) => {
      const p = parse(wire)!;
      if (at === 15) p.payload.pop();
      else p.payload[at] ^= 1;
      return request(frame(p.cmd, p.payload), ...args);
    }, first), refused(refusal));
  }
  assert.deepEqual(await readInstruments(request), [first, second]);
  await assert.rejects(removeInstrument(async (...args) => {
    assert.equal(args[3], 1);
    await request(...args);
    throw new Error('remove response lost');
  }, first), refused('interrupted'));
  host.stdin.write(Uint8Array.of(0));
  assert.deepEqual(await readInstruments(request), [second]);
  await assert.rejects(removeInstrument(request, first), refused('missing'));
  await removeInstrument(request, second);
  host.stdin.write(Uint8Array.of(0));
  assert.deepEqual(await readInstruments(request), []);
  assert.equal(parseInfo(await request(helloFrame(), () => true))?.features35, FEATURE35_INSTRUMENTS | FEATURE35_BANK_CLEAR);
  await sendInstrument(request, source);
  await sendInstrument(request, fork);
  // Fill all remaining sectors with different IDs. Even the last failed install must leave both first copies intact.
  if (source[13] === 117) { // u: user identity
    const capacity = source.length <= 3840 ? 48 : 24;
    const record = source.slice();
    record[last - 2] = source[last - 2] === 122 ? 121 : 122;
    for (let i = 2; i <= capacity; i++) {
      record[last - 1] = 48 + Math.floor(i / 10);
      record[last] = 48 + i % 10;
      if (i < capacity) await sendInstrument(request, record);
      else await assert.rejects(sendInstrument(request, record), refused('full'));
    }
    host.stdin.write(Uint8Array.of(0));
    const all = await readInstruments(request);
    assert.equal(all.length, capacity);
    assert.deepEqual(all.slice(0, 2), [first, second]);
  }
  console.log(`INS1 ${source.length} bytes, CRC ${crc16(source).toString(16)}: transfer, cut, retry, duplicate, fork, guarded removal, lost replies, bad record, CRC, reboot and exact readback passed.`);
} finally {
  host.stdin.end();
  const [status] = await exit;
  assert.equal(status, 0);
}

// The backup fixture adds projects with parked notes and locks. The C process
// serves the decoded requests and restores the file to a fresh RAM bank.
if (process.argv.length > 3) {
  const fixtures = process.argv.slice(2);
  assert.equal(fixtures.length, 3, 'Supply glass.ins, drums.ins and poly.ins in that order.');
  const backup = '../build/mt_archive_test';
  execFileSync(cc, [...flags, '../firmware/test/mt_backup_test.c', '-o', backup], { stdio: 'inherit' });
  execFileSync(backup, fixtures, { stdio: 'inherit' });
  const receiver = spawn(backup, [...fixtures, '--archive'], { stdio: ['pipe', 'pipe', 'inherit'] });
  const finished = once(receiver, 'exit');
  const chunks = receiver.stdout[Symbol.asyncIterator]();
  try {
    const archive = await readInstrumentArchive(async (message, matches) => {
      const request = parse(message)!;
      assert.equal(request.cmd, INSTRUMENT.request);
      receiver.stdin.write(Uint8Array.from(request.payload));
      const data: number[] = [];
      while (data.length < 2 || data.length < 2 + data[0] + 256 * data[1]) {
        const chunk = await chunks.next();
        assert(!chunk.done, 'Archive receiver stopped');
        data.push(...chunk.value);
      }
      const reply = parse(frame(INSTRUMENT.reply, data.slice(2)));
      assert(reply && matches(reply));
      return reply;
    });
    receiver.stdin.write(archive);
    const { instruments, projects } = parseInstrumentArchive(archive);
    assert.equal(instruments.length, 3);
    assert.equal(instruments.reduce((n, item) => n + item.instrument.presets.length, 0), 6);
    assert.equal(projects.length, 2);
    writeFileSync('../build/fm1-instruments.mta1', archive);
    console.log(`MTA1: ${archive.length} bytes, three instruments and two linked projects`);
  } finally {
    receiver.stdin.end();
    assert.equal((await finished)[0], 0);
  }
}
