// SPDX-License-Identifier: GPL-3.0-only
// S6 LIVE TAKE (seq_ui.c seq_rec_press, seq_take, erase_key_*; D-803, D-1564): REC records the armed Steps tracks while
// the transport runs, on whatever page the FM-1 shows. A mode with no page of its own: its regions cross every page, and
// the page's slice goes on answering for the page (the drum grid's keys still hold steps; the roll's play the notes the
// take records; an armed instrument's K1..K4 record motion on its own page or under HOME on STEPS).
// - REC tapped (STEPS: step_record with the transport running; SONG: its own take, unless this one runs; elsewhere:
//   record, which starts a stopped transport first) begins the take or ends it. A stop ends it (seq_take): PLAY, or GLO's
//   ONCE (the machine's `sem.stops`); on STEPS the page then goes back to step record, its cursor home (seq_rec_off).
//   COUNT-IN is off: the take begins at once.
// - LFO held + a key erases that pitch or row on the focused recording track as the playhead passes its starts.
//   Either release, disarming that track, a card or the end of the take stops the erase.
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
      // (EDIT + OCT-: undo ends the take first, seq_undo_press; EDIT + OCT+ finds nothing to redo while it runs)
      ...(has('OCT-') ? [{ on: 'press OCT-', from: ['on'], if: undo, to: 'off' }] : []),
    ] satisfies Transition[],
  };
  // B1 arms the first track on the first bank, which need not be the focused one (<7PH's roll is track 2).
  const armHere = and(fires('keys.arm', 'down B1'), 'verb:p0', '@firstTrack');
  const ARM: Region = {
    id: 'focusArm', owner: 'S6', states: ['on', 'off'], initial: 'on',
    on: [
      { on: 'down B1', from: ['on'], if: armHere, to: 'off' },
      { on: 'down B1', from: ['off'], if: armHere, to: 'on' },
      // SELECT on TRACKS arms the track it lands on, even when the only track was disarmed (seq_select).
      ...(a.knobs.includes('SELECT') ? [{ on: 'turn SELECT', from: ['off'], if: fires('knobs.track_pick', 'turn SELECT'), to: 'on' }] : []),
    ],
  };
  /** Only the first key pressed under LFO can start erasing. It must name a pitch on the focused track. */
  const ERASE: Region = {
    id: 'erase', owner: 'S6', states: ['none', ...a.keys.map((k) => k.id)], initial: 'none',
    on: [
      ...a.keys.flatMap((k): Transition[] => [
        { on: `down ${k.id}`, from: ['none'], if: and(fires('keys.erase_key', `down ${k.id}`), 'focusArm:on',
          k.keyClass === 'black' ? and() : or('!@drum', '@repeat')), to: k.id },
        { on: `up ${k.id}`, from: [k.id], to: 'none' },
      ]),
      ...(has('LFO') ? [{ on: 'always', from: a.keys.map((k) => k.id), if: or('take:off', 'lfo:idle', 'focusArm:off'), to: 'none' }] : []),
    ],
  };
  return {
    id: 'S6',
    doc: 'LIVE TAKE: REC records while the transport runs; LFO + a key erases notes, LFO + a device knob erases that row',
    pages: [],
    regions: [TAKE, ARM, ERASE],
    defs: {
      'cond.take': 'take:on',
      'hasLayer:LFO': 'take:on',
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
    conds: ['drum', 'repeat', 'firstTrack'],
    // (a take under way: the transport running, whatever page)
    starts: [{ take: 'on', transport: 'running' }],
  };
}
