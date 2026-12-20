// SPDX-License-Identifier: GPL-3.0-only
// S6 LIVE TAKE (seq_ui.c seq_rec_press, seq_take, erase_key_*; D-803, D-1564): REC records the armed Steps tracks while
// the transport runs, on whatever page the FM-1 shows. A mode with no page of its own: its regions cross every page, and
// the page's slice goes on answering for the page (the drum grid's keys still hold steps; the roll's play the notes the
// take records; a device page's K1..K4 lock the step playing, S3's `live_rec`).
// - REC tapped (STEPS: step_record with the transport running; SONG: its own take, unless this one runs; elsewhere:
//   record, which starts a stopped transport first) begins the take or ends it. A stop ends it (seq_take): PLAY, or GLO's
//   ONCE (the machine's `sem.stops`); on STEPS the page then goes back to step record, its cursor home (seq_rec_off).
//   COUNT-IN is off: the take begins at once.
// - On TRACKS, REC held shows no layer in a take: its one row, a black key arms, gives way to the erase (tracks.ts).
// - REC held + a key during the take erases that key's notes on the recording track as the playhead passes them, while
//   the key is held (erase_key_down; its release is taken: no step, no note); a stop ends it, under a card once the card
//   closes (erase_poll runs with the layout's edges).
// - PLAY in step record starts the transport: the take begins on STEPS (S5's exit, the entry `steps`).
import { and, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function take(a: Alphabet): Slice {
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const rec = (f: string) => fires(f, 'release REC');
  // (a stop ends the take and the erase: PLAY, or GLO's ONCE, the machine's `sem.stops`)
  const stopEvents = [...(has('PLAY') ? ['release PLAY'] : []), ...(a.knobs.includes('K4') ? ['turn K4'] : [])];
  const stops = (e: string): Guard => `#sem.stops@${e}`;
  // (STEPS: REC with the transport running, not in step record, where it ends step record: sr_rec_tap)
  const starts = or(rec('edges.record'), and(rec('edges.step_record'), 'transport:running', '!#cond.sr'));
  const ends = or(rec('edges.record'), and(rec('edges.step_record'), '!#cond.sr'), rec('edges.song_take'));
  const undo = fires('edges.undo_only', 'press OCT-');
  const TAKE: Region = {
    id: 'take', owner: 'S6', states: ['off', 'on'], initial: 'off',
    on: [
      ...(has('REC') ? [
        { on: 'release REC', from: ['off'], if: starts, to: 'on', do: ['take_on'] },
        { on: 'release REC', from: ['on'], if: ends, to: 'off', do: ['take_off'] },
      ] : []),
      // (a stop on STEPS goes back to step record, its cursor home: seq_rec_off's `back`; elsewhere the page stays)
      ...stopEvents.flatMap((e): Transition[] => [
        { on: e, from: ['on'], if: and(stops(e), '#sem.takeBack'), to: 'off', exit: { slice: 'S5', entry: 'record' } },
        { on: e, from: ['on'], if: and(stops(e), '!#sem.takeBack'), to: 'off' },
      ]),
      // (HOME + OCT-: undo ends the take first, seq_undo_press; HOME + OCT+ finds nothing to redo while it runs)
      ...(has('OCT-') ? [{ on: 'press OCT-', from: ['on'], if: undo, to: 'off' }] : []),
    ] satisfies Transition[],
  };
  /** the key REC + a key erases with (erase_key): its pitch on the recording track (a drum grid's black key's row; the
   *  roll's any key) */
  const ERASE: Region = {
    id: 'erase', owner: 'S6', states: ['none', ...a.keys.map((k) => k.id)], initial: 'none',
    on: [
      ...a.keys.flatMap((k): Transition[] => [
        // (a drum grid's black key under REC's OCT: the rows of the banks after, @rows9 the second's: the 808 Kit's 12)
        { on: `down ${k.id}`, if: and(fires('keys.erase_key', `down ${k.id}`), k.keyClass === 'black' ? or('!@drum', 'verb:p0', and('verb:p1', '@rows9')) : or('!@drum', '@repeat')), to: k.id },
        { on: `up ${k.id}`, from: [k.id], to: 'none' },
      ]),
      // (stopped, the erase ends at the next pass of the layout's edges, erase_poll: under a card, once it closes)
      { on: 'always', from: a.keys.map((k) => k.id), if: and('transport:stopped', 'help:closed'), to: 'none' },
    ],
  };
  return {
    id: 'S6',
    doc: 'LIVE TAKE: REC records while the transport runs, on any page; REC + a key erases',
    pages: [],
    regions: [TAKE, ERASE],
    defs: {
      'cond.take': 'take:on',
      // (the take begins or ends: on the roll its keyboard comes or goes, and the step held or in hand is let go, seq_poll)
      'sem.takeFlips@release REC': or(and('take:off', starts), and('take:on', ends)),
      ...Object.fromEntries(stopEvents.map((e) => [`sem.takeFlips@${e}`, and('take:on', stops(e))])), 'sem.takeFlips@press OCT-': and('take:on', undo),
      // (REC on a page that records starts a stopped transport first, BF_EDGES_RECORD)
      'sem.recStarts': and(rec('edges.record'), 'take:off'),
      // (the erase key's release is taken: it played nothing)
      'sem.keyUpTaken': '!erase:none',
    },
    effects: [
      { id: 'take_on', kind: 'side', doc: 'REC: the armed tracks record' },
      { id: 'take_off', kind: 'side', doc: 'REC again: recording off, the transport goes on' },
    ],
    exits: {},
    // (take: REC's tap where the take's own rules act, the page staying; steps: PLAY in step record, STEPS recording)
    entries: { take: {}, steps: { page: 'STEPS', take: 'on' } },
    leave: {},
    quiet: 'erase:none',
    conds: ['drum', 'repeat', 'rows9'],
    // (a take under way: the transport running, whatever page)
    starts: [{ take: 'on', transport: 'running' }],
  };
}
