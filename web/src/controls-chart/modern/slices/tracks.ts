// SPDX-License-Identifier: GPL-3.0-only
// S2 TRACKS (the environment page): the tracks on the keys. Its rows do its work (a black key with REC arms, with SEL
// solos, with SEQ mutes; SELECT the next track, ALGO the track's first or second four on K1..K4; OCT the drum bank where
// the keys play a drum map in banks); REC + a black key held is the machine's hold ring (common.ts). ENV tapped on STEPS or
// SONG opens it with that page a step on the trail: ENV or HOME then goes back there (tracks_jump, home_tap, D-1981).
import { and } from '../../bindings.ts';
import type { Exit, Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function tracks(a: Alphabet): Slice {
  const ON: Guard = 'page:TRACKS';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  /** the page TRACKS goes back to (the trail's top): none (entered with SEQ, or a fixture: ENV goes to STEPS, HOME to the
   *  first device page), STEPS (entered with ENV there), SONG (entered with ENV there) */
  const BACK: Region = { id: 'back', owner: 'S2', states: ['none', 'steps', 'song'], initial: 'none', on: [] };
  const back = (none: Exit) => [{ if: 'back:none', exit: none }, { if: 'back:steps', exit: { slice: 'S1', entry: 'page' } },
    { if: 'back:song', exit: { slice: 'S4', entry: 'back' } }];
  /** the track's knobs page (df_pg): ALGO turned right, its second four (SWING NOTE, CLEAR ALL), left the first; SELECT
   *  picks the next track on its first four (BF_KNOBS_TRACK_WALK, TRACK_PICK, D-1932) */
  const DFPG: Region = {
    id: 'dfPg', owner: 'S2', states: ['p0', 'p1'], initial: 'p0',
    on: [
      ...(a.knobs.includes('ALGO') ? [{ on: 'turn ALGO', from: ['p0'], if: fires('knobs.track_walk', 'turn ALGO'), to: 'p1' }] : []),
      ...(a.knobs.includes('SELECT') ? [{ on: 'turn SELECT', from: ['p1'], if: fires('knobs.track_pick', 'turn SELECT'), to: 'p0' }] : []),
    ] satisfies Transition[],
  };
  return {
    id: 'S2',
    doc: 'TRACKS: the tracks on the keys (arm, solo, mute), their rows on K1..K4 in two fours',
    pages: [{ state: 'TRACKS', cls: 'env' }],
    regions: [DFPG, BACK],
    defs: {
      'cond.oct_banks': and(ON, '@octBanks'), 'cond.undo': ON,
      // the held layers on TRACKS (controls.h HL_START for ENVIRONMENT; FX and EDIT list nothing here)
      ...Object.fromEntries(['SEQ', 'HOME', 'ENV', 'REC', 'SEL', 'SAVE', 'GLO', 'PLAY'].map((b) => [`hasLayer:${b}`, ON])),
    },
    effects: [],
    exits: {
      'edges.seq_set': { slice: 'S1', entry: 'page' },
      'edges.home': back({ slice: 'S3', entry: 'home' }),
      'edges.record': { slice: 'S6', entry: 'take' },
      'edges.tracks_jump': back({ slice: 'S1', entry: 'page' }),
      'keys.loop_key': 'pattern n',
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'TRACKS' }, fromSteps: { page: 'TRACKS', back: 'steps' }, fromSong: { page: 'TRACKS', back: 'song' } },
    leave: { back: 'none' },
    quiet: and(),
    conds: ['octBanks'],
  };
}
