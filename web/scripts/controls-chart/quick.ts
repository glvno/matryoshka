// SPDX-License-Identifier: GPL-3.0-only
// (in web/) vite-node scripts/controls-chart/quick.ts -- [--chart NAME] [--fixture NAME] [--representative]
// Replay earlier failures. With --representative also try each available first input on every selected fixture.
// An explicit chart or fixture without a saved failure always gets the first inputs.
import { execFileSync } from 'node:child_process';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { compare, GAP, observation, parseFacts, startOf, type Node, type Obs } from '../../src/controls-chart/agree.ts';
import { possible, step } from '../../src/controls-chart/format.ts';
import { RUNS } from '../../src/controls-chart/modern/modern.ts';
import { chartNamed } from './charts.ts';
import { buildHarness, compilePanel } from './harness.ts';

const ROOT = fileURLToPath(new URL('../../../', import.meta.url));
const args = process.argv.slice(2);
if (args[0] === '--') args.shift();
const { values, tokens } = parseArgs({ args, options: {
  chart: { type: 'string' }, fixture: { type: 'string' }, representative: { type: 'boolean' },
}, tokens: true });
if (tokens.length !== Object.keys(values).length) throw new Error('Specify each option at most once');

// One witness per distinct (chart, fixture, path). Keep the entire prefix, even when only the last input differed.
const witnesses = new Map<string, string[][]>();
function record(charts: string[], fixture: string, ...paths: string[]) {
  if (new Set(paths).size !== paths.length) throw new Error(`Duplicate witness for ${fixture}`);
  const inputs = paths.map((path) => path.split(', '));
  for (const chart of charts) {
    const key = `${chart} ${fixture}`;
    if (!RUNS[chart]?.includes(fixture)) throw new Error(`Unknown witness target: ${key}`);
    if (witnesses.has(key)) throw new Error(`Duplicate witness target: ${key}`);
    witnesses.set(key, inputs);
  }
}
const clear = 'press REC, release REC, press REC';
const lockedEnv = 'press ENV, press HOME, release ENV, release HOME';
record(['S3'], 'device-learn', 'press ENV, turn PRESET, release ENV',
  'press ENV, down B1, turn PRESET, release ENV, up B1');
record(['S3/keys'], 'device', `${lockedEnv}, press LFO, release LFO, press HOME, release HOME`,
  `${lockedEnv}, ${clear}, release REC, press HOME, release HOME`);
record(['mini'], 'steps-drum', `press SEQ, ${clear}, release REC, ${clear}`,
  `press SEQ, ${clear}, release REC, press ENV, release ENV, ${clear}`);
record(['S2/tempo'], 'tracks-multi', `press SEQ, turn ALGO, turn K4, turn SELECT, ${clear}`,
  'press GLO, turn SELECT, release GLO, turn ALGO, press ENV, down B1, turn K4');
const drumKeys = [
  'press LFO, down W2, release LFO, down W1, turn K1, turn K1, up W2',
  'press SEQ, press OCT+, press REC, release REC, press OCT-, release OCT-, press FX, release FX',
];
record(['S1/layers'], 'steps-drum', ...drumKeys);
record(['S1/keys'], 'steps-drum', ...drumKeys,
  // The ENV deadline must fire without advancing the sequencer's latched fill.
  'press PLAY, release PLAY, press SEL, press GLO, down W1, release SEL, press PLAY, after keysTapB, up W1, press FX, release FX, after glo2s, release PLAY, press FX, release FX, press ENV, after tapENV');
// Let go of the last pager under DELETE TRACK or CLEAR MUSIC, or consume a locked pager.
const pageSel = 'press FX, press SEL, press OCT+, release OCT+, release FX, press ENV';
record(['S1/keys'], 'steps-roll', `${pageSel}, press LFO, release SEL`, `${pageSel}, ${clear}, release SEL, release REC`);
record(['S1/history'], 'steps-drum-run', `${pageSel}, press PLAY, release PLAY, ${clear}, release REC, release SEL`);
record(['S1/layers'], 'steps-roll',
  'press FX, press HOME, release HOME, press HOME, release HOME, release FX',
  'press SEL, down W1, release SEL, up W1, press FX, press HOME, release HOME, press HOME, release HOME, release FX',
  'press OCT-, press SEL, down W1, release SEL, press SEQ, up W1, press REC, release REC, press OCT+, release OCT-, press FX, release FX');
record(['S2+S6/keys', 'S2+S6/layers'], 'take-tracks', 'press REC, down B1, release REC, press LFO, up B1, turn SELECT, down B1');
const takeHistory = [
  `press EDIT, press OCT-, release OCT-, press SEL, turn ALGO, release EDIT, down W1, up W1, press SEQ, release SEL, ${clear}`,
  ...['W1', 'W2'].flatMap((key) => {
    const start = `press SEL, press REC, release REC, down ${key}, release SEL, press EDIT, up ${key}`;
    return [
      ...['release EDIT', 'release OCT-', 'turn SELECT', 'turn ALGO', 'turn K2'].map((e) => `${start}, press OCT-, ${e}`),
      `${start}, press OCT+, release OCT+, release EDIT, turn SELECT`,
      `${start}, press OCT-, release OCT-, release EDIT, press SEL, down ${key}`,
    ];
  }),
];
record(['S3+S6/layers'], 'take-device', 'press LFO, turn K1',
  'press FX, down B1, release FX, press LFO, turn K1');
record(['S4/layers'], 'song', 'press ENV, press LFO, release ENV, release LFO, press SEL');
const stopAndDelete = 'press REC, release REC, press ENV, press PLAY, release PLAY, press LFO, release ENV, release LFO, press SEL';
record(['S1+S6/keys'], 'take-roll', stopAndDelete);
record(['S1+S6/keys'], 'take-drum', stopAndDelete);
record(['S1+S6/history'], 'take-roll', ...takeHistory);
record(['S1+S6/layers'], 'take-roll', ...takeHistory, 'press OCT-, turn PRESET',
  ...['W1', 'W2'].map((key) => `press FX, press SEL, release FX, press LFO, release LFO, down ${key}, turn PRESET`),
  ...['W1', 'W2', 'B1'].map((key) => 'press FX, press SEL, release FX, press ENV, turn SELECT, release ENV, down W1, ' +
    `release SEL, press LFO, up W1, down ${key}, turn PRESET`));
record(['S1+S2/history', 'S1+S2/layers'], 'tracks', ...['W1', 'W2'].map((key) =>
  `press SEL, press ENV, release ENV, down ${key}, release SEL, press EDIT, up ${key}, turn K2, press OCT-`));
const card = 'press ENV, down B1, release ENV, press ARP, up B1, ';
const answers = [card + 'release ARP', card + 'press REC'];
record(['S8/play', 'S8/tempo'], 'cards', ...answers);
record(['S8/keys', 'S8/layers'], 'cards', ...answers, card + 'press SAVE');

const sheetClear = 'press SEQ, press OCT+, press REC, release REC, press OCT-, release OCT-';
const askAgain = sheetClear + ', release OCT+, press HOME, release HOME, press REC';
const unlockHeld = (b: string) => `press ${b}, press HOME, release HOME, press HOME, release HOME, release ${b}`;
// Stop step record, with EDIT locked, then swap the instrument. Keep the prefixes that leave
// a step selected, a track disarmed, or music in the kit whose drum roles change on the swap.
const swap = 'press ENV, turn PRESET, release ENV';
const lockEdit = 'press HOME, release EDIT, release HOME';
const fxEdit = 'press FX, press EDIT, release FX';
const swapAfter = (prefix: string) => `${prefix}, ${lockEdit}, ${swap}`;
const endAndSwap = (prefix: string) => `${prefix}, ${lockEdit}, press REC, release REC, ${swap}`;
const disarm = 'press REC, down B1, release REC, press EDIT, up B1';
const fxDisarm = swapAfter(`press FX, press REC, release FX, release REC, ${disarm}`);
const selected = (key: string) => `press REC, release REC, down ${key}, release SEL, press EDIT, up ${key}`;
const fxSel = 'press FX, press SEL, release FX';
const selectedOff = 'press REC, release REC, down W1, release SEL, press REC, up W1, down B1, release REC, press EDIT, up B1';
const fxSelLfo = `${fxSel}, press LFO, release LFO`;
record(['S1+S5+S6/history'], 'steprec-live',
  ...[fxEdit, 'press EDIT'].map((start) => `${start}, ${lockEdit}, press PLAY, release PLAY, press REC, release REC, ${swap}`),
  swapAfter(`press FX, press PLAY, release FX, release PLAY, press HOME, release HOME, ${disarm}`),
  swapAfter(`press HOME, release HOME, press PLAY, release PLAY, ${disarm}`),
  `press HOME, release HOME, press SAVE, press EDIT, release SAVE, ${lockEdit}, press PLAY, release PLAY, ${swap}`);
record(['S1+S5+S6/layers'], 'steprec-drum',
  'press FX, press SAVE, press OCT+, release OCT+, release FX, press HOME, release HOME, release SAVE, press REC, release REC, press ENV, press LFO',
  endAndSwap(fxEdit), endAndSwap('press EDIT'), fxDisarm, swapAfter(`press HOME, release HOME, ${disarm}`),
  swapAfter(`${fxSel}, ${selected('W1')}`),
  swapAfter(`${fxSelLfo}, press REC, release REC, down W1, release SEL, press GLO, up W1, press REC, release GLO, down B1, release REC, press EDIT, up B1`),
  ...['W1', 'W2'].flatMap((key) => [fxSelLfo, 'press SEL'].map((start) => swapAfter(`${start}, ${selected(key)}`))),
  ...[fxSel, 'press SEL'].map((start) => swapAfter(`${start}, ${selectedOff}`)));
const heldW2 = 'press SEL, press REC, release REC, down W2, after keysTapB, up W2';
record(['S1+S5+S6/history'], 'steprec-drum',
  endAndSwap(fxEdit), endAndSwap('press EDIT'), fxDisarm, swapAfter(`${fxSel}, ${selected('W2')}`),
  swapAfter(`${heldW2}, press SAVE, release SEL, press EDIT, release SAVE`),
  swapAfter(`${heldW2}, press REC, release SEL, down B1, release REC, press EDIT, up B1`),
  sheetClear + ', press PLAY, release PLAY',
  'press EDIT, press OCT-, release EDIT, press SEQ, press REC, release REC, press OCT+, release SEQ, press HOME, release HOME, press REC, release REC',
  ...['PLAY', 'SEQ', 'REC', 'ENV', 'SAVE', 'FX', 'SEL', 'EDIT'].map(unlockHeld),
  'press PLAY, press HOME, release HOME, press HOME, release PLAY',
  'press PLAY, press HOME, release HOME, release PLAY, press HOME, release HOME, press PLAY, release PLAY',
  'press PLAY, press HOME, release HOME, release PLAY, press PLAY, release PLAY');
record(['S1+S5+S6/tempo'], 'steprec-drum', unlockHeld('GLO'));
record(['S1/play'], 'steps-drum-run', unlockHeld('PLAY'), 'press ENV, turn PRESET, release ENV');
record(['S1'], 'steps-drum', askAgain, 'press SEL, down W1, up W1, release SEL, ' + askAgain,
  sheetClear + ', turn K2, release SEQ, release OCT+, press HOME, release HOME, press SEQ, press REC',
  'press SEQ, press HOME, release HOME, press REC, release REC, release SEQ, press REC',
  'press ENV, press HOME, release HOME, release ENV, press SEQ, press REC, release REC, press ENV, press REC');
record(['S2'], 'tracks', askAgain);
record(['S4'], 'song', askAgain);
record(['S5'], 'steprec-drum', askAgain);

const targets = Object.entries(RUNS).flatMap(([name, fixtures]) => fixtures.flatMap((fixture) => {
  if (values.chart !== undefined && values.chart !== name || values.fixture !== undefined && values.fixture !== fixture) return [];
  const key = `${name} ${fixture}`, paths = witnesses.get(key);
  return paths || tokens.length ? [{ name, fixture, key, paths }] : [];
}));
if (!targets.length) throw new Error(`No controls runs for chart ${values.chart ?? '*'}, fixture ${values.fixture ?? '*'}`);

function replay(bin: string, { name, fixture, key, paths }: typeof targets[number]) {
  const { chart, spec } = chartNamed(name, fixture);
  const k = compilePanel(chart, spec, 3);
  if (k.errors.length) throw new Error(`${key}: ${k.errors.join('; ')}`);
  const start = startOf(k, spec), cfgs = [start], nodes: Node[] = [];
  const cases = paths ? [...paths] : [];
  if (!paths || values.representative) {
    for (const [i, event] of k.events.entries())
      if (!k.timerOfEvent.has(i) && possible(k, start, i)) cases.push([event]);
  }
  if (!cases.length) throw new Error(`${key}: no inputs`);

  // Depth zero restores the fixture. The harness can play the whole batch in one process without sharing edits.
  let input = '';
  const commits: number[] = [];
  const left = new Float64Array(k.timers.length);
  for (const path of cases) {
    if (!path.length) throw new Error(`${key}: empty path`);
    let parent = -1;
    for (const [depth, e] of path.entries()) {
      const from = parent + 1, c = cfgs[from], event = k.eventIx.get(e);
      const invalid = (why: string) => new Error(`${key}: ${why} at ${path.slice(0, depth + 1).join(', ')}`);
      if (event === undefined || !possible(k, c, event)) throw invalid('invalid input');
      const { next, effects, exit, conflicts, livelock } = step(k, c, event);
      if (conflicts.length || livelock) throw invalid('conflict or livelock');
      if (exit && depth + 1 < path.length) throw invalid('premature exit');
      // Like agree.ts, leave one quiet pass after each input and 5 ms before another timer is due.
      const timer = k.timerOfEvent.get(event);
      const dt = timer === undefined ? GAP : left[timer] + 1;
      for (const [i, t] of k.timers.entries()) {
        if (i === timer || !depth || !t.states.has(c[t.region])) left[i] = t.t.ms;
        else if (!t.paused(c) && (left[i] -= dt + 1) < 5) throw invalid(`timer ${t.t.id} due`);
      }
      const id = nodes.length;
      nodes.push({ id, parent, event, dt, from, to: exit ? -1 : id + 1, effects, exit });
      cfgs.push(next);
      input += `${depth} ${id} ${e.replace(' ', '_')} ${dt}\n`;
      parent = id;
    }
    // These stopped-kit witnesses must actually exercise the swap, not a refusal.
    if (fixture.startsWith('steprec-') && path.slice(-3).join(', ') === swap) commits.push(parent);
  }
  const out = execFileSync(bin, ['-', fixture], { cwd: ROOT, input, encoding: 'utf8' });
  const facts = parseFacts(out), obs = new Map<number, Obs>();
  for (const [f, allowed] of Object.entries(spec.facts ?? {}))
    if (!allowed.includes(facts[f])) throw new Error(`${key}: ${f} is ${facts[f]}, expected ${allowed.join(' or ')}`);
  const lines = out.split('\n');
  if (lines.pop() !== '') throw new Error(`${key}: truncated harness output`);
  let factCount = 0;
  for (const line of lines) {
    if (!obs.size && /^F \w+ -?\d+$/.test(line)) { factCount++; continue; }
    const [id, got] = observation(line);
    if (id !== obs.size - 1) throw new Error(`${key}: expected observation ${obs.size - 1}, got ${id}`);
    obs.set(id, got);
  }
  if (factCount !== Object.keys(facts).length || obs.size !== nodes.length + 1) throw new Error(`${key}: invalid harness record count`);
  const { tested, mismatches } = compare(k, { cfgs, nodes, enumerated: nodes.length, untimed: 0 }, obs, spec);
  if (tested !== nodes.length) throw new Error(`${key}: checked only ${tested} of ${nodes.length} edges`);
  if (mismatches.length) {
    const m = mismatches[0];
    throw new Error(`${key}: ${m.path.join(', ')}: ${m.field}: want ${m.want}, got ${m.got} [${m.from}] -> [${m.to}] ${m.effects.join(', ')}`);
  }
  for (const id of commits) {
    if (obs.get(id)!.graph === obs.get(nodes[id].parent)!.graph) throw new Error(`${key}: instrument swap did not commit at node ${id}`);
  }
  console.log(`${key}: ${cases.length} paths, ${tested} edges checked`);
  return { count: cases.length, tested };
}

execFileSync(join(ROOT, 'web/node_modules/.bin/vite-node'), ['scripts/golden.ts', '--panel-fixtures'], { cwd: join(ROOT, 'web'), stdio: 'inherit' });
const bin = buildHarness();
let paths = 0, edges = 0;
for (const target of targets) {
  const { count, tested } = replay(bin, target);
  paths += count;
  edges += tested;
}
console.log(`Quick controls: ${paths} paths, ${edges} edges checked across ${targets.length} chart/fixture pairs`);
