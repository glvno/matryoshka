// SPDX-License-Identifier: GPL-3.0-only
// The checker on deliberately broken copies of the slice: each one a mistake a layout author could make, each one must be
// rejected, with a message a person can act on. (Run at maxHeld 2 for speed: each mistake shows with two hands' worth.)
//   node web/scripts/statechart/broken.ts [--json OUT]
import { writeFileSync } from 'node:fs';
import { checkAll, type Problem } from './check.ts';
import type { Chart, Region, Transition } from './format.ts';
import { held, MODERN_SLICE } from './modern-slice.ts';

const copy = (c: Chart): Chart => ({ ...c, maxHeld: 2, regions: c.regions.map((r) => ({ ...r, on: r.on.map((t) => ({ ...t })) })), effects: c.effects.map((e) => ({ ...e })) });
const region = (c: Chart, id: string): Region => c.regions.find((r) => r.id === id)!;
const drop = (r: Region, pred: (t: Transition) => boolean): void => { const i = r.on.findIndex(pred); if (i < 0) throw new Error(`broken.ts: no such rule in ${r.id}`); r.on.splice(i, 1); };

export const VARIANTS: { id: string; mistake: string; expect: string; make: (c: Chart) => void }[] = [
  {
    id: 'conflict', expect: 'determinism',
    mistake: 'SEQ + black key bound twice: mute (as built) and also solo, as an author adding "SEQ + black = solo" for TRACKS would',
    make: (c) => { region(c, 'page').on.push({ on: 'down B1', if: { all: [held('SEQ'), 'help:closed'] }, do: ['solo'] }); },
  },
  {
    id: 'stuck-held', expect: 'dead end',
    mistake: 'a held step with no release path: the rule that ends step 1\'s hold at its key\'s release after a knob used it is missing',
    make: (c) => { drop(region(c, 'step'), (t) => t.on === 'up W1' && t.from?.[0] === 'held1.used'); },
  },
  {
    id: 'single-tap-clear', expect: 'destructive',
    mistake: 'the pattern clear bound to one press: SEQ + REC clears at once, no CLEAR? REC AGAIN',
    make: (c) => {
      const r = region(c, 'clear');
      const i = r.on.findIndex((t) => t.on === 'press REC' && t.from?.[0] === 'idle');
      r.on[i] = { ...r.on[i], to: 'idle', do: ['clear_pattern'] };
    },
  },
  {
    id: 'unreachable-effect', expect: 'unreachable effect',
    mistake: 'an effect bound where it can never happen: SEQ + REC "clear all" on TRACKS while a clear asks (a clear only asks on STEPS)',
    make: (c) => {
      c.effects.push({ id: 'clear_all', kind: 'job', destructive: { confirm: 'clear:asking' } });
      region(c, 'clear').on.unshift({ on: 'press REC', from: ['asking'], if: { all: [held('SEQ'), 'page:TRACKS', 'help:closed'] }, to: 'idle', do: ['clear_all'] });
    },
  },
  {
    id: 'timer-never-resolves', expect: 'timer',
    mistake: 'a timer that never resolves: the clear\'s 3 s window has no timeout rule (a question asked under the help sheet would stay forever)',
    make: (c) => { drop(region(c, 'clear'), (t) => t.on === 'after clear3s'); },
  },
  {
    id: 'no-escape', expect: 'escape',
    mistake: 'the help sheet cannot be closed: HOME\'s release over the sheet does nothing',
    make: (c) => { drop(region(c, 'help'), (t) => t.on === 'release HOME' && t.from?.[0] === 'sheet'); },
  },
  {
    id: 'setting-bypasses-clear', expect: 'destructive',
    mistake: 'ASK TO SAVE off also skips the clear\'s question (the setting covers only SAVE CHANGES?, Q12)',
    make: (c) => {
      const r = region(c, 'clear');
      const i = r.on.findIndex((t) => t.on === 'press REC' && t.from?.[0] === 'idle');
      r.on[i] = { ...r.on[i], if: { all: [r.on[i].if!, '$askToSave'] } };
      r.on.splice(i + 1, 0, { ...r.on[i], if: { all: [{ any: ['SEQ:down|down.used', 'lock:SEQ'] }, 'page:STEPS', 'help:closed', '!lock:REC', '!$askToSave'] }, to: 'idle', do: ['clear_pattern'] });
    },
  },
];

export function runVariants(): { id: string; mistake: string; expect: string; caught: boolean; messages: Problem[] }[] {
  return VARIANTS.map((v) => {
    const c = copy(MODERN_SLICE);
    v.make(c);
    const { problems, unreached } = checkAll(c);
    const all = [...problems, ...unreached];
    return { id: v.id, mistake: v.mistake, expect: v.expect, caught: all.some((p) => p.kind === v.expect), messages: all.slice(0, 4) };
  });
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const res = runVariants();
  for (const r of res) {
    console.log(`${r.caught ? 'REJECTED' : 'MISSED  '} ${r.id}: ${r.mistake}`);
    for (const m of r.messages) console.log(`    ${m.kind}: ${m.msg}`);
  }
  const j = process.argv.indexOf('--json');
  if (j > 0) writeFileSync(process.argv[j + 1], JSON.stringify(res, null, 1));
  process.exitCode = res.every((r) => r.caught) ? 0 : 1;
}
