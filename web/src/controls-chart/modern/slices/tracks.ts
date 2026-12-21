// SPDX-License-Identifier: GPL-3.0-only
// S2 TRACKS (the environment page): the tracks on the keys. Its rows do its work (a black key with REC arms, with SEL
// solos, with SEQ mutes; SELECT and PRESET the next track, ALGO the track's first or second four on K1..K4; OCT the drum bank where
// the keys play a drum map in banks); REC + a black key held is the machine's hold ring (common.ts). ENV tapped on STEPS or
// SONG opens it with that page a step on the trail: ENV or HOME then goes back there (tracks_jump, home_tap, D-1981).
// CLEAR ALL (K4 on the track's second four) turned right is armed for 5 s, as the menu's rows that take a hold (S7): GLO
// held 2 s meanwhile clears every pattern and song (menu.c menu_fire, only on TRACKS).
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
  /** CLEAR ALL armed (menu_armed = MR_CLEAR_ALL): on, on.2 (turned again: armed anew, its own 5 s) */
  const ARMS = ['on', 'on.2'];
  const armK4 = and(ON, 'dfPg:p1', fires('knobs.page_rows', 'turn K4'));
  const TARM: Region = {
    id: 'tarm', owner: 'S2', states: ['off', ...ARMS], initial: 'off',
    timers: ARMS.map((s) => ({ id: `tarm.${s}`, ms: 5000, states: [s] })),
    on: [
      ...(a.knobs.includes('K4') ? [{ on: 'turn K4', from: ['off', 'on.2'], if: armK4, to: 'on', do: ['menu_arm'] },
        { on: 'turn K4', from: ['on'], if: armK4, to: 'on.2', do: ['menu_arm'] }] : []),
      ...ARMS.map((s): Transition => ({ on: `after tarm.${s}`, from: [s], to: 'off' })),
      ...(a.buttons.includes('GLO') ? [
        { on: 'after glo2s', from: ARMS, if: and(ON, 'glo:down', 'help:closed'), to: 'off', do: ['clear_all'] },
        { on: 'always', from: ARMS, if: and(ON, 'glo:ripe', 'help:closed'), to: 'off', do: ['clear_all'] },
      ] : []),
    ],
  };
  return {
    id: 'S2',
    doc: 'TRACKS: the tracks on the keys (arm, solo, mute), their rows on K1..K4 in two fours',
    pages: [{ state: 'TRACKS', cls: 'env' }],
    regions: [DFPG, BACK, TARM],
    defs: {
      'cond.oct_banks': and(ON, '@octBanks'), 'cond.undo': ON,
      // the held layers on TRACKS (controls.h HL_START for ENVIRONMENT; FX and EDIT list nothing here)
      ...Object.fromEntries(['SEQ', 'HOME', 'ENV', 'REC', 'SEL', 'SAVE', 'GLO', 'PLAY'].map((b) => [`hasLayer:${b}`, ON])),
      // (REC's one row, a black key arms, is not there in a take, where REC + a key erases: hc_rec_arms)
      'hasLayer:REC': and(ON, '!#cond.take'),
    },
    effects: [
      { id: 'menu_arm', kind: 'side', doc: 'a row that takes a hold turned right: armed for 5 s, HOLD GLO' },
      { id: 'clear_all', kind: 'job', destructive: { confirm: 'tarm:on|on.2' }, doc: 'CLEAR ALL: every pattern and song cleared' },
    ],
    exits: {
      'edges.seq_set': { slice: 'S1', entry: 'page' },
      'edges.home': back({ slice: 'S3', entry: 'home' }),
      'edges.record': { slice: 'S6', entry: 'take' },
      'edges.tracks_jump': back({ slice: 'S1', entry: 'page' }),
      'keys.loop_key': 'pattern n',
      // (PRESET: the next track, armed, on its first four, as SELECT; one track: PATTERNS: HOLD PLAY, PLAY held PATTERNS:
      // BLACK KEYS, nothing changes, D-1997, D-2004)
      'knobs.track_preset': [{ if: '@tracks', exit: 'track' }],
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'TRACKS', tarm: 'off' }, fromSteps: { page: 'TRACKS', back: 'steps', tarm: 'off' }, fromSong: { page: 'TRACKS', back: 'song', tarm: 'off' } },
    leave: { back: 'none', tarm: 'off' },
    quiet: 'tarm:off',
    conds: ['octBanks', 'tracks'],
  };
}
