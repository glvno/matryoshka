// SPDX-License-Identifier: GPL-3.0-only
// S2 TRACKS (the environment page): the tracks on the keys. Its rows do its work (a black key with REC arms, with SEL
// solos; K1..K4 the track's rows; OCT the drum bank where the keys play a drum map in banks); REC + a black key held is
// the machine's hold ring (common.ts). It has no regions of its own.
import { and } from '../../bindings.ts';
import type { Guard } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function tracks(_a: Alphabet): Slice {
  const ON: Guard = 'page:TRACKS';
  return {
    id: 'S2',
    doc: 'TRACKS: the tracks on the keys (arm, solo, mute), their rows on K1..K4',
    pages: [{ state: 'TRACKS', cls: 'env' }],
    regions: [],
    defs: {
      'cond.oct_banks': and(ON, '@octBanks'),
      ...Object.fromEntries(['SEQ', 'HOME', 'ENV', 'REC', 'PLAY', 'SAVE', 'GLO'].map((b) => [`hasLayer:${b}`, ON])),
    },
    effects: [],
    exits: {
      'edges.seq_set': { slice: 'S1', entry: 'page' },
      'edges.home': { slice: 'S3', entry: 'home' },
      'edges.record': { slice: 'S6', entry: 'take' },
      'edges.song_jump': { slice: 'S4', entry: 'jump' },
      'knobs.pattern': 'pattern',
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { page: { page: 'TRACKS' } },
    leave: {},
    quiet: and(),
    conds: ['octBanks'],
  };
}
