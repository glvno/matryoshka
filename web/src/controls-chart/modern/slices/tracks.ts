// SPDX-License-Identifier: GPL-3.0-only
// S2 TRACKS (the environment page): the tracks on the keys. Its rows do its work (a black key with REC arms, with SEL
// solos, with PLAY mutes, with SEQ picks a pattern; SELECT and PRESET the next track, ALGO the track's first or second
// four on K1..K4; OCT the drum bank where the keys play a drum map in banks). ENV tapped on STEPS or
// SONG opens it with that page a step on the trail: ENV or HOME then goes back there (tracks_jump, home_tap, D-1981).
// CLEAR ALL (K4 on the track's second four) turned right is armed for 5 s, as the menu's rows that take a hold (S7): GLO
// held 2 s meanwhile clears every pattern and song (menu.c menu_fire, only on TRACKS). SEQ + REC twice clears the track in
// view's pattern, as on STEPS (seq_clear_press; the owner 2026-12-20, D-1948).
import { and } from '../../bindings.ts';
import type { Exit, Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

/** The occupied-destination case of TRACKS, with P02 shown and B1 always P01. Keep a cancelled or expired
 *  question distinct from idle so agreement actually presses B1 again after each, not only from the start. */
export function replaceTracks(a: Alphabet): Slice {
  const t = tracks(a);
  delete t.exits['keys.pattern_copy'];
  const copy = '#fires:keys.pattern_copy@down B1';
  t.regions.push({
    id: 'replace', owner: 'S2', states: ['idle', 'asking', 'cancelled', 'expired'], initial: 'idle',
    timers: [{ id: 'replace3s', ms: 3000, states: ['asking'] }],
    on: [
      { on: 'down B1', from: ['idle', 'cancelled', 'expired'], if: copy, to: 'asking' },
      { on: 'down B1', from: ['asking'], if: copy, exit: 'pattern replaced', do: ['replace_pattern'] },
      { on: 'after replace3s', from: ['asking'], to: 'expired' },
      ...[...a.buttons.flatMap((b) => [`press ${b}`, `release ${b}`]),
        ...a.knobs.map((n) => `turn ${n}`), ...a.keys.filter((k) => k.id !== 'B1').flatMap((k) => [`down ${k.id}`, `up ${k.id}`])]
        .map((on): Transition => ({ on, from: ['asking'], to: 'cancelled', group: 'replace.cancel' })),
    ],
  });
  t.effects.push({ id: 'replace_pattern', kind: 'side', destructive: { confirm: 'replace:asking' }, doc: 'P02 replaces P01' });
  t.quiet = and(t.quiet, '!replace:asking');
  return t;
}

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
  /** SEQ + REC twice, as on STEPS (S1's clear): the clear asks (CLEAR P01? REC AGAIN), REC again within SEQ_CLEAR_MS clears
   *  the track in view's pattern with its P-locks (CLEARED); another button the layout has not eaten, SEQ let go, a key, a
   *  knob cancels (seq_clear_press / BF_EDGES_CLEAR_CANCEL, D-1948) */
  const clear = fires('edges.clear', 'press REC');
  const knobOpen: Guard = 'help:closed|quick';
  const TCLEAR: Region = {
    id: 'tclear', owner: 'S2', states: ['idle', 'asking'], initial: 'idle',
    timers: [{ id: 'tclear3s', ms: 3000, states: ['asking'] }],
    on: a.buttons.includes('REC') ? [
      { on: 'press REC', from: ['idle'], if: and(ON, clear), to: 'asking', do: ['tclear_ask'] },
      { on: 'press REC', from: ['asking'], if: and(ON, clear), to: 'idle', do: ['tclear_pattern'] },
      ...a.buttons.filter((b) => b !== 'REC').map((b): Transition => ({ on: `press ${b}`, from: ['asking'], if: `#reaches:edges.clear_cancel@press ${b}`, to: 'idle', do: ['tclear_cancel'], group: 'tclear.cancel' })),
      ...(a.buttons.includes('SEQ') ? [{ on: 'release SEQ', from: ['asking'], if: '#reaches:edges.clear_cancel@release SEQ', to: 'idle', do: ['tclear_cancel'] }] : []),
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: ['asking'], to: 'idle', do: ['tclear_cancel'] })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: ['asking'], if: knobOpen, to: 'idle', do: ['tclear_cancel'] })),
      { on: 'after tclear3s', from: ['asking'], to: 'idle' },
    ] : [],
  };
  return {
    id: 'S2',
    doc: 'TRACKS: the tracks on the keys (arm, solo, mute), their rows on K1..K4 in two fours',
    pages: [{ state: 'TRACKS', cls: 'env', menu: 'fromTracks' }],
    regions: [DFPG, BACK, TARM, TCLEAR],
    defs: {
      'cond.oct_banks': and(ON, '@octBanks'), 'cond.undo': ON,
      // Arming stays available throughout a take.
      ...Object.fromEntries(['SEQ', 'ENV', 'REC', 'SEL', 'SAVE', 'GLO', 'PLAY', 'EDIT'].map((b) => [`hasLayer:${b}`, ON])),
      'sem.clearAsking': 'tclear:asking',
    },
    effects: [
      { id: 'menu_arm', kind: 'side', doc: 'a row that takes a hold turned right: armed for 5 s, HOLD GLO' },
      { id: 'clear_all', kind: 'job', destructive: { confirm: 'tarm:on|on.2' }, doc: 'CLEAR ALL: every pattern and song cleared' },
      { id: 'tclear_ask', kind: 'side', doc: 'CLEAR P01? REC AGAIN (3 s)' },
      { id: 'tclear_pattern', kind: 'side', destructive: { confirm: 'tclear:asking' }, doc: "the track in view's pattern cleared" },
      { id: 'tclear_cancel', kind: 'side', doc: 'the question goes, no message' },
    ],
    exits: {
      'edges.seq_set': { slice: 'S1', entry: 'page' },
      'edges.home': back({ slice: 'S3', entry: 'home' }),
      'edges.record': { slice: 'S6', entry: 'take' },
      'edges.tracks_jump': back({ slice: 'S1', entry: 'page' }),
      'keys.loop_key': 'pattern n',
      'knobs.track_preset': [{ if: '@tracks', exit: 'track' }],
      'keys.pattern_copy': 'pattern copy',
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'TRACKS', tarm: 'off' }, fromSteps: { page: 'TRACKS', back: 'steps', tarm: 'off' }, fromSong: { page: 'TRACKS', back: 'song', tarm: 'off' },
      learn: { page: 'TRACKS', tarm: 'off', learn: 'knob' } },
    homeVia: ['S1:page', 'S4:back'],
    leave: { back: 'none', tarm: 'off', tclear: 'idle' },
    quiet: and('tarm:off', 'tclear:idle'),
    conds: ['octBanks', 'tracks'],
  };
}
