// SPDX-License-Identifier: GPL-3.0-only
// S4 SONG (seq_ui.c song_*, MODERN: STEPS' drum grid one level up, D-1982): the song shown, an entry a column, white key n
// entry n of the 16 on screen, black key n the selected row (a pattern). What the rows do not say is the slice's:
// - a white key held alone is its entry held (song_white): K1..K3 turned on it use it; let go unused, it switches
//   (song_key_up): an entry of the selected row's pattern is deleted (the later ones close up, an entry in hand at or after
//   it is let go), another becomes the selected row's, a place past the last adds entries up to it;
// - SEL + a white key takes its entry in hand (song_hand_take, the same key again lets it go; HOME too); SELECT moves it a
//   place on, to the last;
// - SAVE + a white key copies the entry touched last there (song_copy_to);
// - SEQ + REC asks to clear the song, REC again within 3 s clears it (song_del_press), anything else cancels;
// - REC tapped records a take of the patterns played (song_take_tap, D-1995): stopped, the transport starts; REC again, a
//   stop or leaving the page ends it. In a take the white keys, SEL + a key, PLAY + a key and PRESET do nothing.
// What a key does depends on the song's content, which is data: @w1 @w2 (W1's, W2's entry exists), @w1Row @w2Row (.. and
// is the selected row's pattern: a switch deletes it), @more (an entry after W2's), @copy1 @copy2 (SAVE + W1, W2 copies:
// the entry touched last exists and is another), @past16 (the song reaches the entries OCT under SEL or SAVE turns the
// white keys to). The agreement run knows them for its fixture's song until the first edit
// (`edit`: a switch, a copy, the clear, a take's first entry, another selected row); it tests no transition after that.
// The knobs (song_knobs_m): K1 moves the target (the entry held, else the one in hand) a place on, to the last; with no
// target it turns the selected row. K2 (SHIFT) stands for K3 (TIMES): both edit the target. K1, K2 and K3 use an entry
// held, also where K1 cannot move it. K4 does nothing (its cap reads BARS). SONG's charts have K1 and K4 besides the
// knobs every chart has (modern.ts SLICE_KNOBS).
import { and, not, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

export function song(a: Alphabet): Slice {
  const ON: Guard = 'page:SONG', knobOpen: Guard = 'help:closed|quick';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const [W1, W2] = a.keys.filter((k) => k.keyClass === 'white').map((k) => k.id);
  const B1 = a.keys.find((k) => k.keyClass === 'black')?.id;
  const KS: [string, string][] = [[W1, '1'], [W2, '2']];
  const k1 = a.knobs.includes('K1'), sel = a.knobs.includes('SELECT');
  const noTake: Guard = 'srec:off';

  const keyAlone = (w: string) => and(fires('keys.song_key', `down ${w}`), noTake);
  /** the key's entry exists: on the keys' first page W1's, W2's (@w1, @w2); OCT under SEL or SAVE turned them to entries
   *  17.. (@past16: the song reaches that far) */
  const there = (n: string): Guard => or(and('verb:p0', `@w${n}`), and('!verb:p0', '@past16'));
  const handKey = (w: string, n: string) => and(fires('keys.hand', `down ${w}`), noTake, there(n));
  const clears = and('sdel:asking', fires('edges.clear', 'press REC'), noTake);
  const takeTap = fires('edges.song_take', 'release REC');
  const takeStart = and(takeTap, noTake);
  /** the knobs' target (song_target): the entry held, else the one in hand; none when the entry held does not exist */
  const heldGone = or(and(`sheld:${W1}|${W1}.used`, '!@w1'), and(`sheld:${W2}|${W2}.used`, '!@w2'));
  const noTarget = or(and('sheld:none', 'shand:none'), heldGone);
  const songKnob = (n: string) => fires('knobs.song_knobs', `turn ${n}`);

  /** K1 on the target, where it cannot move: the target is the last entry (the entry after it does not exist) */
  const k1Stays = or(and(`sheld:${W1}|${W1}.used`, '@w1', '!@w2'), and(`sheld:${W2}|${W2}.used`, '@w2', '!@more'),
    and('sheld:none', `shand:${W1}`, '!@w2'), and('sheld:none', `shand:${W2}`, '!@more'));

  /** the entry in hand (song_hand): SEL + its white key (again: let go), a white key alone, HOME, a delete at or before
   *  it, the clear, a take let go of it; SELECT or K1 moves it a place on (to the last; K1 moves the entry with it) */
  const HANDS = ['none', W1, W2, 'beyond'];
  const HAND: Region = {
    id: 'shand', owner: 'S4', states: HANDS, initial: 'none',
    on: [
      ...KS.flatMap(([w, n]): Transition[] => [
        { on: `down ${w}`, from: HANDS.filter((h) => h !== w), if: and(handKey(w, n), 'verb:p0'), to: w },
        { on: `down ${w}`, from: [w], if: and(handKey(w, n), 'verb:p0'), to: 'none' },
        // (a paged key's entry, past the 16th: in hand as one past W2; again, the chart does not follow its toggle)
        { on: `down ${w}`, from: HANDS.filter((h) => h !== 'beyond'), if: and(handKey(w, n), '!verb:p0'), to: 'beyond' },
        { on: `down ${w}`, from: HANDS.filter((h) => h !== 'none'), if: keyAlone(w), to: 'none' },
        { on: `up ${w}`, from: n === '1' ? [W1, W2, 'beyond'] : [W2, 'beyond'], if: and(`sheld:${w}`, `@w${n}`, `@w${n}Row`), to: 'none' },
      ]),
      ...(has('HOME') ? [{ on: 'release HOME', from: HANDS.filter((h) => h !== 'none'), if: fires('edges.hand_drop', 'release HOME'), to: 'none' }] : []),
      ...(sel ? [
        { on: 'turn SELECT', from: [W1], if: and(songKnob('SELECT'), 'sheld:none', '@w2'), to: W2 },
        { on: 'turn SELECT', from: [W2], if: and(songKnob('SELECT'), 'sheld:none', '@more'), to: 'beyond' },
      ] : []),
      ...(k1 ? [
        { on: 'turn K1', from: [W1], if: and(songKnob('K1'), 'sheld:none', '@w2'), to: W2 },
        { on: 'turn K1', from: [W2], if: and(songKnob('K1'), 'sheld:none', '@more'), to: 'beyond' },
      ] : []),
      ...(has('REC') ? [
        { on: 'release REC', from: HANDS.filter((h) => h !== 'none'), if: takeStart, to: 'none' },
        ...(has('SEQ') ? [{ on: 'press REC', from: HANDS.filter((h) => h !== 'none'), if: clears, to: 'none' }] : []),
      ] : []),
    ],
  };

  /** the white key held alone (song_held), used once a knob edits its entry; let go unused, it switches its entry. K1
   *  moves its entry a place on (moved: the key still held, its entry the next place's) */
  const HELDS = ['none', W1, `${W1}.used`, `${W1}.moved`, W2, `${W2}.used`, `${W2}.moved`];
  const HELD: Region = {
    id: 'sheld', owner: 'S4', states: HELDS, initial: 'none',
    timers: KS.map(([w]) => ({ id: `entryTap${w}`, ms: 600, states: [w] })),
    on: [
      ...KS.flatMap(([w, n]): Transition[] => {
        const k1Moves = and(songKnob('K1'), `@w${n}`, n === '1' ? '@w2' : '@more');
        return [
          { on: `down ${w}`, from: HELDS.filter((h) => h !== w), if: keyAlone(w), to: w },
          { on: `up ${w}`, from: [w], to: 'none', do: ['song_switch'] },
          { on: `up ${w}`, from: [`${w}.used`, `${w}.moved`], to: 'none' },
          ...(k1 ? [{ on: 'turn K1', from: [w, `${w}.used`], if: k1Moves, to: `${w}.moved` }] : []),
          // (SEL + a white key on an entry: in hand, the key held before lets go of it)
          { on: `down ${w}`, from: HELDS.filter((h) => h !== 'none'), if: handKey(w, n), to: 'none' },
          // the tap rule (D-2041, panel.c tap_use): a button pressed, another key pressed, a knob turned while the key is
          // down, or the key held 0.6 s, and its release switches nothing (song_used)
          ...a.buttons.map((b): Transition => ({ on: `press ${b}`, from: [w], to: `${w}.used` })),
          ...a.keys.filter((k) => k.id !== w).map((k): Transition => ({ on: `down ${k.id}`, from: [w],
            if: KS.some(([x]) => x === k.id) ? not(or(keyAlone(k.id), handKey(k.id, KS.find(([x]) => x === k.id)![1]))) : undefined, to: `${w}.used` })),
          ...a.knobs.map((m): Transition => ({ on: `turn ${m}`, from: [w], if: m === 'K1' && k1 ? not(k1Moves) : undefined, to: `${w}.used` })),
          { on: `after entryTap${w}`, from: [w], to: `${w}.used` },
        ];
      }),
      ...(has('REC') ? [{ on: 'release REC', from: HELDS.filter((h) => h !== 'none'), if: takeStart, to: 'none' }] : []),
    ],
  };

  /** SEQ + REC: CLEAR SONG n? REC AGAIN (3 s), REC again clears it; another button, SEQ let go, a key, a knob cancels */
  const DEL: Region = {
    id: 'sdel', owner: 'S4', states: ['idle', 'asking'], initial: 'idle',
    timers: [{ id: 'sdel3s', ms: 3000, states: ['asking'] }],
    on: has('REC') && has('SEQ') ? [
      { on: 'press REC', from: ['idle'], if: and(fires('edges.clear', 'press REC'), noTake), to: 'asking', do: ['song_ask'] },
      { on: 'press REC', from: ['asking'], if: clears, to: 'idle', do: ['song_clear'] },
      ...a.buttons.filter((b) => b !== 'REC').map((b): Transition => ({ on: `press ${b}`, from: ['asking'], if: `#reaches:edges.clear_cancel@press ${b}`, to: 'idle', do: ['song_cancel'], group: 'sdel.cancel' })),
      { on: 'release SEQ', from: ['asking'], if: '#reaches:edges.clear_cancel@release SEQ', to: 'idle', do: ['song_cancel'] },
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: ['asking'], to: 'idle', do: ['song_cancel'] })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: ['asking'], if: knobOpen, to: 'idle', do: ['song_cancel'] })),
      { on: 'after sdel3s', from: ['asking'], to: 'idle' },
    ] : [],
  };

  /** a take (song_rec): REC tapped begins it (stopped, the transport starts: `sem.recStarts`), REC again or a stop ends it */
  const REC: Region = {
    id: 'srec', owner: 'S4', states: ['off', 'rec'], initial: 'off',
    on: [
      ...(has('REC') ? [
        { on: 'release REC', from: ['off'], if: takeTap, to: 'rec' },
        { on: 'release REC', from: ['rec'], if: takeTap, to: 'off' },
      ] : []),
      // (the transport stopped, by PLAY or GLO's ONCE: song_take_poll ends it)
      { on: 'always', from: ['rec'], if: 'transport:stopped', to: 'off' },
    ],
  };

  /** the song or the selected row changed since the page opened: what the data conditions say of the song is no longer
   *  the fixture's (a switch, a copy, the clear, a take's first entry, SELECT with no target, K1 moving an entry or
   *  turning the selected row, black key 1 alone). Only the agreement run reads it: the checker leaves it out (withoutObservers) */
  const EDIT: Region = {
    id: 'edit', owner: 'S4', states: ['no', 'yes'], initial: 'no',
    on: [
      ...KS.flatMap(([w]): Transition[] => [
        { on: `up ${w}`, from: ['no'], if: `sheld:${w}`, to: 'yes' },
        { on: `down ${w}`, from: ['no'], if: and(fires('keys.copy_key', `down ${w}`), or(and('verb:p0', `@copy${w === W1 ? 1 : 2}`), and('!verb:p0', '@past16'))), to: 'yes' },
      ]),
      ...(has('REC') ? [
        ...(has('SEQ') ? [{ on: 'press REC', from: ['no'], if: clears, to: 'yes' }] : []),
        { on: 'release REC', from: ['no'], if: and(takeStart, 'transport:stopped'), to: 'yes' },
      ] : []),
      ...(sel ? [{ on: 'turn SELECT', from: ['no'], if: and(songKnob('SELECT'), noTarget), to: 'yes' }] : []),
      ...(k1 ? [{ on: 'turn K1', from: ['no'], if: and(songKnob('K1'), or(noTarget, not(k1Stays))), to: 'yes' }] : []),
      ...(B1 ? [{ on: `down ${B1}`, from: ['no'], if: fires('keys.song_key', `down ${B1}`), to: 'yes' }] : []),
    ],
  };

  return {
    id: 'S4',
    doc: 'SONG: an entry held, in hand, switched; the clear; a take of the patterns played',
    pages: [{ state: 'SONG', cls: 'song' }],
    regions: [HAND, HELD, DEL, REC, EDIT],
    defs: {
      'cond.hand': and(ON, '!shand:none'), 'cond.undo': ON,
      // (ARP's press cancels the clear's question first: no fill with it, clear_took_arp)
      'sem.arpAnswers': 'sdel:asking',
      'sem.recStarts': and(ON, takeStart),
      // the held layers on SONG (controls.h HL_START for SONG)
      ...Object.fromEntries(['SEQ', 'PLAY', 'HOME', 'ENV', 'SEL', 'SAVE', 'GLO'].map((b) => [`hasLayer:${b}`, ON])),
    },
    effects: [
      { id: 'song_switch', kind: 'job', doc: "a white key let go unused: its entry switched (deleted, the selected row's, or added up to it)" },
      { id: 'song_ask', kind: 'side', doc: 'CLEAR SONG n? REC AGAIN (3 s)' },
      { id: 'song_clear', kind: 'side', destructive: { confirm: 'sdel:asking' }, doc: 'the song cleared' },
      { id: 'song_cancel', kind: 'side' },
    ],
    exits: {
      'edges.seq_set': { slice: 'S1', entry: 'page' },
      'edges.tracks_jump': { slice: 'S2', entry: 'fromSong' },
      'edges.home': { slice: 'S3', entry: 'home' },
      // (PRESET: the next song shown, not in a take, D-1997)
      'knobs.level': [{ if: noTake, exit: 'song' }],
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    // (page: SEQ on STEPS, song_prep; back: ENV or HOME on TRACKS, one step back, the page as it was left)
    entries: { page: { page: 'SONG', shand: 'none', sheld: 'none', sdel: 'idle', srec: 'off', edit: 'no' },
      back: { page: 'SONG', shand: 'none', sheld: 'none', sdel: 'idle', srec: 'off', edit: 'no' } },
    leave: { shand: 'none', sheld: 'none', sdel: 'idle', srec: 'off', edit: 'no' },
    quiet: and('sheld:none', 'sdel:idle'),
    conds: ['w1', 'w2', 'w1Row', 'w2Row', 'more', 'copy1', 'copy2', 'past16'],
  };
}
