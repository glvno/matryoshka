// SPDX-License-Identifier: GPL-3.0-only
// The spike's slice of MODERN (build/design/triage/controls-data/spike; PR #2003 fixed the firmware it found wrong), kept
// as the checker's and the agreement run's own test chart: hand-written, every rule its own (the rebuild's MODERN chart
// translates the binding rows instead, bindings.ts). As firmware/src/panel.c, seq_ui.c and held_ui.c build it after
// #2003, written as a statechart (format.ts). The slice: STEPS (a drum grid, stopped, not step record), TRACKS and the first
// device page; the controls SEQ, REC, SEL, HOME, ENV, OCT-, OCT+, two white keys (steps 1 and 2), one black key (drum row /
// track 1), K2 and PRESET. Every gesture that leaves the slice (step record, a take, SONG, a patch change, a pattern, the
// palette) ends in an `exit` naming the slice that would own it. Comments cite the code each rule copies.
import type { AgreeSpec, Obs } from './agree.ts';
import type { Chart, Guard, Region, Transition } from './format.ts';

const all = (...g: Guard[]): Guard => ({ all: g });
const any = (...g: Guard[]): Guard => ({ any: g });
const not = (g: Guard): Guard => ({ not: g });

export const BUTTONS = ['SEQ', 'REC', 'SEL', 'HOME', 'ENV', 'OCT-', 'OCT+'] as const;
export const KEYS = ['W1', 'W2', 'B1'] as const;
type B = (typeof BUTTONS)[number];
const LOCKABLE = ['SEQ', 'ENV', 'REC', 'SEL'];     // HL order of the layer buttons in the slice (lay_held: the lowest wins)

/** button b counted as held: physically, or its layer locked open (panel_edges: panel_held |= lay_lock_bit) */
export const held = (b: B): Guard => b === 'SEL' ? any('SEL:down', 'lock:SEL')
  : LOCKABLE.includes(b) ? any(`${b}:down|down.used`, `lock:${b}`) : `${b}:down|down.used`;
/** held and not used yet, its release not masked by a lock: its release does its job ('unless') */
const fresh = (b: B): Guard => LOCKABLE.includes(b) ? all(`${b}:down`, `!lock:${b}`) : `${b}:down`;
const UP: Record<B, string> = { SEQ: 'SEQ:up', REC: 'REC:up', SEL: 'SEL:up', HOME: 'HOME:up', ENV: 'ENV:up|up.used', 'OCT-': 'OCT-:up', 'OCT+': 'OCT+:up' };
/** b is the only button held (hl_press: a candidate for its layer) */
const alone = (b: B): Guard => all(...BUTTONS.filter((x) => x !== b).map((x) => UP[x]), 'lock:none');
const noHelp: Guard = 'help:closed';
const helpUp: Guard = '!help:closed';
const STEPS: Guard = 'page:STEPS', TRACKS: Guard = 'page:TRACKS', DEVICE: Guard = 'page:DEVICE';
const verbHeld = any(held('SEQ'), held('SEL'), held('REC'));          // BI_VERB_HELD (PAGER_BTNS in the slice)
const paged: Guard = '!verb:p0';                                       // BI_PAGED
const hand: Guard = 'step:hand1|hand2';
const stepHeld: Guard = '!step:none';                                  // seq_held >= 0 (a white key's step or the hand)
/** OCT x pressed: the pair (the other OCT held, HOME not: help opens instead of the layout, panel_edges) */
const pair = (other: B): Guard => all(`${other}:down|down.used`, 'HOME:up');
/** OCT x pressed where the layout sees it: page_keys under a held verb, else HOME + OCT: undo / redo */
const pageKeys = (other: B): Guard => all(noHelp, not(pair(other)), verbHeld);
const undoRedo = (other: B): Guard => all(noHelp, not(pair(other)), not(verbHeld), held('HOME'));

// ---- the controls (their held set is part of the state)

/** SEQ and REC: used is reset at the release (panel.c BF_EDGES_FRESH on 'release SEQ'), so a press is always fresh */
function seqRec(b: 'SEQ' | 'REC', usedAtPress: Guard, usedBy: Transition[]): Region {
  return {
    id: b, control: 'button', states: ['up', 'down', 'down.used'], initial: 'up',
    on: [
      { on: `press ${b}`, from: ['up'], if: any(`lock:${b}`, usedAtPress), to: 'down.used' },   // (its locked layer tapped)
      { on: `press ${b}`, from: ['up'], if: all(`!lock:${b}`, not(usedAtPress)), to: 'down' },
      { on: `release ${b}`, to: 'up' },
      ...usedBy,
      { on: 'press HOME', from: ['down.used'], if: all(noHelp, `lock:${b}`), to: 'down' },   // HOME again: unlocked, fresh
      { on: 'press HOME', from: ['down'], if: all(noHelp, 'lock:none', lowestHeld(b)), to: 'down.used' },   // locks it
      { on: 'press OCT-', from: ['down'], if: pageKeys('OCT+'), to: 'down.used' },  // page_keys marks the held verbs
      { on: 'press OCT+', from: ['down'], if: pageKeys('OCT-'), to: 'down.used' },
      { on: 'after hl600', from: ['down'], if: all(`layer:wait.${b}`, noHelp, hasLayer(b)), to: 'down.used' },   // its layer showed
    ],
  };
}
/** button b has a layer here (controls.h HL_START: REC lists no rows on a device page, so it opens none there) */
function hasLayer(b: string): Guard { return b === 'REC' ? '!page:DEVICE' : { all: [] }; }
/** the lowest held layer button is b (lay_held, HL order SEQ ENV REC SEL) */
function lowestHeld(b: string): Guard {
  const i = LOCKABLE.indexOf(b);
  return all(held(b as B), ...LOCKABLE.slice(0, i).map((x) => not(held(x as B))));
}
const lockedHeld = any(...LOCKABLE.map((x) => held(x as B)));

const SEQ = seqRec('SEQ', { any: [] }, [
  { on: 'press REC', from: ['down'], if: all(STEPS, noHelp, '!lock:REC'), to: 'down.used' },        // clear (held)
  { on: 'down B1', from: ['down'], if: all(noHelp, not(held('ENV'))), to: 'down.used' },           // mute (held)
]);
// REC's press is used by the clear (trig) and by SAVE CHANGES? (ask_answer(0): rec_held_used)
const REC = seqRec('REC', any(all(held('SEQ'), STEPS, noHelp), 'help:ask'), [
  { on: 'down B1', from: ['down'], if: all(TRACKS, noHelp, not(held('ENV')), not(held('SEQ'))), to: 'down.used' },  // arm_ring
  { on: 'always', from: ['down'], if: all('layer:blockedRipe.REC', noHelp, STEPS), to: 'down.used' },   // BF_EDGES_RING:
  // REC held alone on STEPS past HL_VIEW_MS, its layer shown or not, does nothing at its release (D-1948)
]);

const SEL: Region = {
  id: 'SEL', control: 'button', states: ['up', 'down'], initial: 'up',   // (SEL's release has no job on these pages:
  on: [                                                                  // its used mark is not modelled)
    { on: 'press SEL', from: ['up'], to: 'down' },
    { on: 'release SEL', to: 'up' },
  ],
};

const HOME: Region = {
  id: 'HOME', control: 'button', states: ['up', 'down', 'down.used'], initial: 'up',
  on: [
    { on: 'press HOME', from: ['up'], if: helpUp, to: 'down' },                                    // help_edges: fresh
    { on: 'press HOME', from: ['up'], if: all(noHelp, any(not('lock:none'), lockedHeld)), to: 'down.used' },   // unlock / lock
    { on: 'press HOME', from: ['up'], if: all(noHelp, 'lock:none', not(lockedHeld)), to: 'down' },
    { on: 'release HOME', to: 'up' },
    { on: 'press OCT-', from: ['down'], if: undoRedo('OCT+'), to: 'down.used' },                   // undo_only
    { on: 'press OCT+', from: ['down'], if: undoRedo('OCT-'), to: 'down.used' },                   // redo
    { on: 'turn PRESET', from: ['down'], if: 'help:ask', to: 'down.used' },                        // no cancel at release
    { on: 'turn PRESET', from: ['down'], if: all(noHelp, held('ENV')), to: 'down.used' },          // patch_turn marks it
    { on: 'after hl600', from: ['down'], if: all('layer:wait.HOME', noHelp), to: 'down.used' },
  ],
};

/** ENV: fresh at its press only where the layout sees the press (not under a card): its used mark outlives a release */
const ENV: Region = {
  id: 'ENV', control: 'button', states: ['up', 'up.used', 'down', 'down.used'], initial: 'up',
  on: [
    { on: 'press ENV', from: ['up', 'up.used'], if: 'lock:ENV', to: 'down.used' },
    { on: 'press ENV', from: ['up', 'up.used'], if: all('!lock:ENV', noHelp), to: 'down' },
    { on: 'press ENV', from: ['up'], if: all('!lock:ENV', helpUp), to: 'down' },
    { on: 'press ENV', from: ['up.used'], if: all('!lock:ENV', helpUp), to: 'down.used' },
    { on: 'release ENV', from: ['down'], to: 'up' },
    { on: 'release ENV', from: ['down.used'], to: 'up.used' },
    { on: 'turn PRESET', from: ['down'], if: noHelp, to: 'down.used' },                            // patch (held)
    { on: 'press HOME', from: ['down.used'], if: all(noHelp, 'lock:ENV'), to: 'down' },
    { on: 'press HOME', from: ['up.used'], if: all(noHelp, 'lock:ENV'), to: 'up' },                 // (bind_fresh at the unlock)
    { on: 'press HOME', from: ['down'], if: all(noHelp, 'lock:none', lowestHeld('ENV')), to: 'down.used' },
    { on: 'after hl600', from: ['down'], if: all('layer:wait.ENV', noHelp), to: 'down.used' },
  ],
};

/** OCT- / OCT+: used (oct_used) is cleared at a press that is no pair, set by the pair and by what uses the press */
function oct(b: 'OCT-' | 'OCT+', other: 'OCT-' | 'OCT+'): Region {
  return {
    id: b, control: 'button', states: ['up', 'down', 'down.used'], initial: 'up',
    on: [
      { on: `press ${b}`, from: ['up'], if: any(`${other}:down|down.used`, pageKeys(other), undoRedo(other)), to: 'down.used' },
      { on: `press ${b}`, from: ['up'], if: not(any(`${other}:down|down.used`, pageKeys(other), undoRedo(other))), to: 'down' },
      { on: `press ${other}`, from: ['down'], to: 'down.used' },                                   // the pair: both used
      { on: `release ${b}`, to: 'up' },
      // OCT- held + K2: a fine turn, OCT-'s release then not taken (MODERN's fb; a held step's K2 marks nothing)
      ...(b === 'OCT-' ? [{ on: 'turn K2', from: ['down'], if: all(noHelp, any(all(STEPS, 'step:none'), TRACKS, DEVICE)), to: 'down.used' }] : []),
    ],
  };
}
const OCTm = oct('OCT-', 'OCT+');
const OCTp = oct('OCT+', 'OCT-');

const key = (id: string, keyClass: 'white' | 'black'): Region => ({
  id, control: 'key', keyClass, states: ['up', 'down'], initial: 'up',
  on: [{ on: `down ${id}`, to: 'down' }, { on: `up ${id}`, to: 'up' }],
});
/** the black key: a drum row's key (seq_row_key: OCT then sets the row's offset) when STEPS took it, else held as any key */
const blackKey = (rowKey: Guard): Region => ({
  id: 'B1', control: 'key', keyClass: 'black', states: ['up', 'down', 'down.row'], initial: 'up',
  on: [{ on: 'down B1', if: rowKey, to: 'down.row' }, { on: 'down B1', if: not(rowKey), to: 'down' }, { on: 'up B1', to: 'up' }],
});

// ---- the page and the cards

/** what a key down does by page (bind_keys' rows in order, then panel_key: the SEQ page's keys or the notes) */
const B1down = {
  palette: all(held('ENV'), noHelp),
  mute: all(held('SEQ'), noHelp),
  arm: all(TRACKS, held('REC'), noHelp),
  solo: any(all(TRACKS, held('SEL'), noHelp), all(STEPS, held('SEL')), all(DEVICE, held('SEL'))),
};
const B1taken = any(B1down.palette, B1down.mute, B1down.arm, B1down.solo);
const Wdown = { hand: all(STEPS, held('SEL')), sr: all(STEPS, held('REC'), not(held('SEL'))) };
const Wtaken = any(Wdown.hand, Wdown.sr);

const PAGE: Region = {
  id: 'page', states: ['STEPS', 'TRACKS', 'DEVICE'], initial: 'STEPS',
  on: [
    // SEQ tapped: STEPS <-> TRACKS, elsewhere STEPS (set_go)
    { on: 'release SEQ', from: ['STEPS'], if: all(fresh('SEQ'), noHelp), to: 'TRACKS', do: ['page_tracks'] },
    { on: 'release SEQ', from: ['TRACKS', 'DEVICE'], if: all(fresh('SEQ'), noHelp), to: 'STEPS', do: ['page_steps'] },
    // HOME tapped: the step in hand let go (hand_drop), else the first device page (home_tap, MODERN: no trail)
    { on: 'release HOME', from: ['STEPS'], if: all('HOME:down', noHelp, hand), do: ['hand_drop'] },
    { on: 'release HOME', from: ['STEPS', 'TRACKS', 'DEVICE'], if: all('HOME:down', noHelp, not(all(STEPS, hand))), to: 'DEVICE', do: ['home'] },
    // REC tapped: step record on STEPS, else a take (BF_EDGES_STEP_RECORD, BF_EDGES_RECORD)
    { on: 'release REC', from: ['STEPS'], if: all(fresh('REC'), noHelp), exit: 'step record', do: ['step_record'] },
    { on: 'release REC', from: ['TRACKS', 'DEVICE'], if: all(fresh('REC'), noHelp), exit: 'live take', do: ['record'] },
    // ENV tapped on STEPS / TRACKS: SONG (song_jump)
    { on: 'release ENV', from: ['STEPS', 'TRACKS'], if: all('ENV:down', '!lock:ENV', noHelp), exit: 'SONG', do: ['song'] },
    // the black key (B1)
    { on: 'down B1', if: B1down.palette, exit: 'palette', do: ['palette'] },
    { on: 'down B1', if: all(not(B1down.palette), B1down.mute), do: ['mute'] },
    { on: 'down B1', if: all(not(B1down.palette), not(B1down.mute), B1down.arm), do: ['arm'] },
    { on: 'down B1', if: all(not(B1down.palette), not(B1down.mute), not(B1down.arm), B1down.solo), do: ['solo'] },
    { on: 'down B1', if: all(not(B1taken), paged), do: [] },                                       // a turned verb's keys
    { on: 'down B1', from: ['STEPS'], if: all(not(B1taken), not(paged), noHelp), do: ['row_pick'] },
    { on: 'down B1', if: all(not(B1taken), not(paged), any(helpUp, not(STEPS))), do: ['note'] },
    // the white keys: REC + white on STEPS is step record there (sr_rec_white); others: the step region, or notes
    ...['W1', 'W2'].flatMap((w): Transition[] => [
      { on: `down ${w}`, if: Wdown.sr, exit: 'step record', do: ['step_record_at'] },
      { on: `down ${w}`, if: all(not(Wtaken), not(paged), any(helpUp, not(STEPS))), do: ['note'] },
    ]),
    // the knobs
    { on: 'turn K2', from: ['TRACKS'], if: noHelp, do: ['track_default'] },
    { on: 'turn K2', from: ['DEVICE'], if: noHelp, do: ['param'] },
    { on: 'turn PRESET', from: ['STEPS', 'TRACKS'], if: all(noHelp, not(held('ENV'))), exit: 'pattern', do: ['pattern'] },
    { on: 'turn PRESET', from: ['DEVICE'], if: all(noHelp, not(held('ENV'))), exit: 'device preset', do: ['device_preset'] },
    // OCT let go, not used: a held step's micro timing, a drum row's offset, else the octave (or the keys' drum bank)
    ...(['OCT-', 'OCT+'] as const).flatMap((o): Transition[] => [
      { on: `release ${o}`, from: ['STEPS'], if: all(`${o}:down`, noHelp, stepHeld), do: ['micro'] },
      { on: `release ${o}`, from: ['STEPS'], if: all(`${o}:down`, noHelp, 'step:none', 'B1:down.row'), do: ['row_offset'] },
      { on: `release ${o}`, from: ['STEPS'], if: all(`${o}:down`, noHelp, 'step:none', 'B1:up|down'), do: ['octave'] },
      { on: `release ${o}`, from: ['TRACKS', 'DEVICE'], if: all(`${o}:down`, noHelp, '@octBanks'), do: ['drum_bank'] },
      { on: `release ${o}`, from: ['TRACKS', 'DEVICE'], if: all(`${o}:down`, noHelp, '!@octBanks'), do: ['octave'] },
    ]),
    { on: 'press OCT-', if: undoRedo('OCT+'), do: ['undo'] },
    { on: 'press OCT+', if: undoRedo('OCT-'), do: ['redo'] },
    { on: 'press OCT-', if: pageKeys('OCT+'), do: ['page_keys'] },
    { on: 'press OCT+', if: pageKeys('OCT-'), do: ['page_keys'] },
  ],
};

const HELP: Region = {
  id: 'help', states: ['closed', 'sheet', 'ask'], initial: 'closed',
  on: [
    { on: 'press OCT-', from: ['closed'], if: pair('OCT+'), to: 'sheet', do: ['help_open'] },      // the OCT pair (D-245)
    { on: 'press OCT+', from: ['closed'], if: pair('OCT-'), to: 'sheet', do: ['help_open'] },
    { on: 'release HOME', from: ['sheet'], if: 'HOME:down', to: 'closed', do: ['help_close'] },
    { on: 'release HOME', from: ['ask'], if: 'HOME:down', to: 'closed', do: ['ask_cancel'] },      // SAVE CHANGES?: HOME cancels
    { on: 'press REC', from: ['ask'], if: '!lock:REC', exit: 'new patch', do: ['patch_discard'] },  // REC: on, without saving
    // ENV + PRESET: another patch; edited, SAVE CHANGES? asks first unless the owner's ASK TO SAVE is off (Q12)
    { on: 'turn PRESET', from: ['closed'], if: all(held('ENV'), '@edited', '$askToSave'), to: 'ask', do: ['ask_save'] },
    { on: 'turn PRESET', from: ['closed'], if: all(held('ENV'), '@edited', '!$askToSave'), exit: 'new patch', do: ['patch_discard'] },
    { on: 'turn PRESET', from: ['closed'], if: all(held('ENV'), '!@edited'), exit: 'new patch', do: ['patch'] },
  ],
};

/** the step held: a white key's (tap pending, or used: a knob, OCT), or the step in hand (SEL + white key, D-1930) */
const stepOn = (w: string): Transition[] => {
  const n = w === 'W1' ? '1' : '2', o = n === '1' ? '2' : '1';
  const plain = all(STEPS, noHelp, not(Wtaken), not(paged));
  return [
    { on: `down ${w}`, from: ['none', `held${o}.used`], if: plain, to: `held${n}` },
    { on: `down ${w}`, from: [`held${o}`], if: plain, to: `held${n}`, do: ['step_toggle'] },        // the other's tap first
    { on: `down ${w}`, from: ['hand1', 'hand2'], if: plain, to: `held${n}`, do: ['hand_drop'] },   // a key takes over
    // (OCT under SEL turned its white keys to steps 17..: past a 16-step pattern the key takes nothing, D-1919)
    { on: `down ${w}`, from: ['none', `hand${o}`], if: all(Wdown.hand, 'verb:p0'), to: `hand${n}`, do: ['hand_take'] },
    { on: `up ${w}`, from: [`held${n}`], to: 'none', do: ['step_toggle'] },                       // a tap switches it
    { on: `up ${w}`, from: [`held${n}.used`], to: 'none' },
  ];
};
const STEP: Region = {
  id: 'step', states: ['none', 'held1', 'held1.used', 'held2', 'held2.used', 'hand1', 'hand2'], initial: 'none',
  on: [
    ...stepOn('W1'),
    ...stepOn('W2'),
    { on: 'turn K2', from: ['held1.used', 'held2.used', 'hand1', 'hand2'], if: all(STEPS, noHelp), do: ['velocity'] },
    { on: 'turn K2', from: ['held1'], if: all(STEPS, noHelp), to: 'held1.used', do: ['velocity'] },
    { on: 'turn K2', from: ['held2'], if: all(STEPS, noHelp), to: 'held2.used', do: ['velocity'] },
    { on: 'turn K2', from: ['none'], if: all(STEPS, noHelp), do: ['track_knob'] },
    ...(['OCT-', 'OCT+'] as const).flatMap((o): Transition[] => [
      { on: `release ${o}`, from: ['held1'], if: all(STEPS, `${o}:down`, noHelp), to: 'held1.used' },
      { on: `release ${o}`, from: ['held2'], if: all(STEPS, `${o}:down`, noHelp), to: 'held2.used' },
    ]),
    { on: 'turn PRESET', from: ['held1'], if: all(STEPS, noHelp), to: 'held1.used' },              // any knob: used
    { on: 'turn PRESET', from: ['held2'], if: all(STEPS, noHelp), to: 'held2.used' },
    // the page left: the hand goes (seq_leave); a held key's step goes with it (the model's reading of D-1930)
    { on: 'release SEQ', from: ['held1', 'held1.used', 'held2', 'held2.used', 'hand1', 'hand2'], if: all(STEPS, fresh('SEQ'), noHelp), to: 'none' },
    { on: 'release HOME', from: ['hand1', 'hand2'], if: all(STEPS, 'HOME:down', noHelp), to: 'none' },
    { on: 'release HOME', from: ['held1', 'held1.used', 'held2', 'held2.used'], if: all(STEPS, 'HOME:down', noHelp), to: 'none' },
    // the pattern cleared: no step held (seq_clear_press: seq_held = -1); with the hand, its locks go and it stays
    { on: 'press REC', from: ['held1', 'held1.used', 'held2', 'held2.used'], if: all('clear:asking', held('SEQ'), STEPS, noHelp, '!lock:REC'), to: 'none' },
  ],
};

/** SEQ + REC twice on STEPS: the clear asks (CLEAR name? REC AGAIN), REC again within SEQ_CLEAR_MS clears; anything else
 *  pressed, turned or a key, or SEQ let go, cancels (seq_clear_press / seq_clear_cancel, D-534, D-1948, D-1949) */
const pressCancels = (b: B): Guard => {
  // a press the layout eats before the cancel row does not cancel: HOME's lock / unlock, OCT's page_keys / undo / redo
  if (b === 'HOME') return all(noHelp, 'lock:none', not(lockedHeld));
  if (b === 'OCT-') return all(noHelp, not(pair('OCT+')), not(verbHeld), not(held('HOME')));
  if (b === 'OCT+') return all(noHelp, not(pair('OCT-')), not(verbHeld), not(held('HOME')));
  if (LOCKABLE.includes(b)) return all(noHelp, `!lock:${b}`);
  return noHelp;
};
const CLEAR: Region = {
  id: 'clear', states: ['idle', 'asking'], initial: 'idle',
  timers: [{ id: 'clear3s', ms: 3000, states: ['asking'] }],
  on: [
    { on: 'press REC', from: ['idle'], if: all(held('SEQ'), STEPS, noHelp, '!lock:REC'), to: 'asking', do: ['ask_clear'] },
    { on: 'press REC', from: ['asking'], if: all(held('SEQ'), STEPS, noHelp, '!lock:REC', not(hand)), to: 'idle', do: ['clear_pattern'] },
    { on: 'press REC', from: ['asking'], if: all(held('SEQ'), STEPS, noHelp, '!lock:REC', hand), to: 'idle', do: ['clear_locks'] },
    ...BUTTONS.filter((b) => b !== 'REC').map((b): Transition => ({ on: `press ${b}`, from: ['asking'], if: pressCancels(b), to: 'idle', do: ['clear_cancel'] })),
    { on: 'release SEQ', from: ['asking'], if: all(noHelp, '!lock:SEQ'), to: 'idle', do: ['clear_cancel'] },
    ...KEYS.map((k): Transition => ({ on: `down ${k}`, from: ['asking'], to: 'idle', do: ['clear_cancel'] })),
    { on: 'turn K2', from: ['asking'], if: noHelp, to: 'idle', do: ['clear_cancel'] },
    { on: 'turn PRESET', from: ['asking'], if: noHelp, to: 'idle', do: ['clear_cancel'] },
    { on: 'after clear3s', from: ['asking'], to: 'idle' },                                        // asked in vain
  ],
};

/** TRACKS: REC + black key n arms track n at once; held RING_MS the ring clears its pattern instead (ring_start / ring_poll,
 *  D-1916): its question after RING_ASK_MS, the clear at RING_MS; REC or the key let go first stops it */
const RING: Region = {
  id: 'ring', states: ['idle', 'arming', 'asking'], initial: 'idle',
  // (ring_poll is a binding of the buttons' table: under a card it does not run, the ring stands still)
  timers: [{ id: 'ringAsk', ms: 600, states: ['arming'], paused: helpUp }, { id: 'ringFull', ms: 1400, states: ['asking'], paused: helpUp }],
  on: [
    { on: 'down B1', from: ['idle'], if: all(not(B1down.palette), not(B1down.mute), B1down.arm), to: 'arming' },
    { on: 'after ringAsk', from: ['arming'], to: 'asking', do: ['ring_ask'] },
    { on: 'after ringFull', from: ['asking'], to: 'idle', do: ['ring_clear'] },
    { on: 'up B1', from: ['arming', 'asking'], to: 'idle', do: ['ring_stop'] },
    { on: 'release REC', from: ['arming', 'asking'], if: '!lock:REC', to: 'idle', do: ['ring_stop'] },
    // REC's locked layer closed: REC no longer held unless it is down (lay_unlock takes it out of panel_held), the ring stops
    { on: 'press REC', from: ['arming', 'asking'], if: 'lock:REC', to: 'idle', do: ['ring_stop'] },
    { on: 'press HOME', from: ['arming', 'asking'], if: all(noHelp, 'lock:REC', 'REC:up'), to: 'idle', do: ['ring_stop'] },
  ],
};

/** a layer button held + HOME locks its layer open (BF_EDGES_LOCK): it counts as held until HOME again or its own tap */
const LOCK: Region = {
  id: 'lock', states: ['none', ...LOCKABLE], initial: 'none',
  on: [
    ...LOCKABLE.map((b): Transition => ({ on: 'press HOME', from: ['none'], if: all(noHelp, lowestHeld(b)), to: b, do: ['layer_lock'] })),
    { on: 'press HOME', from: LOCKABLE, if: noHelp, to: 'none', do: ['layer_unlock'] },
    ...LOCKABLE.map((b): Transition => ({ on: `press ${b}`, from: [b], to: 'none', do: ['layer_unlock'] })),
  ],
};

/** OCT under a held verb: its keys' next things, verb_pg 0..3 (D-1919); back to 0 once no verb is held */
const VERB: Region = {
  id: 'verb', states: ['p0', 'p1', 'p2', 'p3'], initial: 'p0',
  on: [
    { on: 'press OCT+', from: ['p0'], if: pageKeys('OCT-'), to: 'p1' },
    { on: 'press OCT+', from: ['p1'], if: pageKeys('OCT-'), to: 'p2' },
    { on: 'press OCT+', from: ['p2'], if: pageKeys('OCT-'), to: 'p3' },
    { on: 'press OCT-', from: ['p1'], if: pageKeys('OCT+'), to: 'p0' },
    { on: 'press OCT-', from: ['p2'], if: pageKeys('OCT+'), to: 'p1' },
    { on: 'press OCT-', from: ['p3'], if: pageKeys('OCT+'), to: 'p2' },
    // (the firmware resets it in a binding of the buttons' table, which does not run under a card: a page turned there
    // outlives the verb and swallows the keys under the help sheet, D-245; the model says what D-1919 means)
    { on: 'always', from: ['p1', 'p2', 'p3'], if: not(verbHeld), to: 'p0' },
    // a locked verb's layer closed by its own tap: let go for that pass (lay_unlock), its keys back on their first page
    ...['SEQ', 'REC', 'SEL'].map((b): Transition => ({ on: `press ${b}`, from: ['p1', 'p2', 'p3'],
      if: all(`lock:${b}`, ...['SEQ', 'SEL', 'REC'].filter((v) => v !== b).map((v) => `${v}:up`)), to: 'p0' })),
  ],
};

/** the held layers' moment (held_ui.c hl_press / hl_combo / hl_poll): a layer button pressed alone is the candidate; held
 *  alone HL_VIEW_MS (600 ms) with no combination first, its layer shows and its release does nothing. Under a card the
 *  layer waits (ripe) until the card goes; HOME, the card's only way out, is itself a combination (or the candidate's own
 *  release), so a ripe layer never shows. REC on STEPS is used at that moment even after a combination (BF_EDGES_RING):
 *  REC held alone under the sheet, HOME tapped, REC's release then does nothing */
const LAYERED = ['SEQ', 'HOME', 'ENV', 'REC'] as const;
const LAYER: Region = {
  id: 'layer', initial: 'none',
  states: ['none', ...LAYERED.map((b) => `wait.${b}`), ...LAYERED.map((b) => `ripe.${b}`), 'blocked.REC', 'blockedRipe.REC'],
  timers: [{ id: 'hl600', ms: 600, states: [...LAYERED.map((b) => `wait.${b}`), 'blocked.REC'] }],
  on: [
    ...LAYERED.map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: `wait.${b}` })),
    { on: 'press SEL', if: alone('SEL'), to: 'none' },
    // a combination: another button (OCT under SEQ or REC is paging, no combination), a key (not for ENV), a knob
    // (HOME locking or unlocking a layer closes the candidate instead: hl_lock / lay_unlock)
    ...BUTTONS.flatMap((y): Transition[] => LAYERED.filter((b) => b !== y).flatMap((b): Transition[] => {
      if ((y === 'OCT-' || y === 'OCT+') && (b === 'SEQ' || b === 'REC')) return [];
      const g = y === 'HOME' ? any(helpUp, all('lock:none', not(lockedHeld))) : undefined;
      return b === 'REC'
        ? [{ on: `press ${y}`, from: ['wait.REC'], if: g, to: 'blocked.REC' }, { on: `press ${y}`, from: ['ripe.REC'], if: g, to: 'blockedRipe.REC' }]
        : [{ on: `press ${y}`, from: [`wait.${b}`, `ripe.${b}`], if: g, to: 'none' }];
    })),
    { on: 'press HOME', from: ['wait.SEQ', 'wait.ENV', 'wait.REC', 'ripe.REC', 'blocked.REC', 'blockedRipe.REC'], if: all(noHelp, any('!lock:none', lockedHeld)), to: 'none' },
    ...KEYS.flatMap((k): Transition[] => [
      { on: `down ${k}`, from: ['wait.SEQ', 'ripe.SEQ', 'wait.HOME', 'ripe.HOME'], to: 'none' },
      { on: `down ${k}`, from: ['wait.REC'], to: 'blocked.REC' },
      { on: `down ${k}`, from: ['ripe.REC'], to: 'blockedRipe.REC' },
    ]),
    ...['K2', 'PRESET'].flatMap((n): Transition[] => [
      { on: `turn ${n}`, from: ['wait.SEQ', 'ripe.SEQ', 'wait.HOME', 'ripe.HOME', 'wait.ENV', 'ripe.ENV'], if: noHelp, to: 'none' },
      { on: `turn ${n}`, from: ['wait.REC'], if: noHelp, to: 'blocked.REC' },
    ]),
    ...LAYERED.map((b): Transition => ({ on: `release ${b}`, from: b === 'REC' ? ['wait.REC', 'ripe.REC', 'blocked.REC', 'blockedRipe.REC'] : [`wait.${b}`, `ripe.${b}`], to: 'none' })),
    ...LAYERED.flatMap((b): Transition[] => [
      { on: 'after hl600', from: [`wait.${b}`], if: all(noHelp, hasLayer(b)), to: 'none', do: ['layer_shown'] },
      { on: 'after hl600', from: [`wait.${b}`], if: helpUp, to: `ripe.${b}` },
    ]),
    { on: 'after hl600', from: ['wait.REC'], if: all(noHelp, not(hasLayer('REC'))), to: 'blockedRipe.REC' },   // (no rows: none opens; still the candidate)
    { on: 'after hl600', from: ['blocked.REC'], to: 'blockedRipe.REC' },
    { on: 'always', from: ['blockedRipe.REC'], if: all(noHelp, STEPS), to: 'none' },
  ],
};

export const SPIKE_SLICE: Chart = {
  id: 'spike',
  doc: 'the spike: STEPS (drum grid), TRACKS, the first device page; SEQ REC SEL HOME ENV OCT- OCT+, W1 W2 B1, K2 PRESET',
  regions: [SEQ, REC, SEL, HOME, ENV, OCTm, OCTp, key('W1', 'white'), key('W2', 'white'), blackKey(all(STEPS, noHelp, not(B1taken), not(paged))), PAGE, HELP, STEP, CLEAR, RING, LOCK, VERB, LAYER],
  knobs: ['K2', 'PRESET'],
  defs: {},
  openDefs: [],
  maxHeld: 3,
  conds: ['edited', 'octBanks'],
  settings: { askToSave: { doc: 'GLO > ... ASK TO SAVE (Q12, not built yet): SAVE CHANGES? before a patch change', bypasses: 'save-changes' } },
  effects: [
    { id: 'page_steps', kind: 'job' }, { id: 'page_tracks', kind: 'job' }, { id: 'home', kind: 'job' },
    { id: 'help_open', kind: 'job' }, { id: 'help_close', kind: 'job' }, { id: 'ask_cancel', kind: 'job' },
    { id: 'step_record', kind: 'job' }, { id: 'step_record_at', kind: 'job' }, { id: 'record', kind: 'job' }, { id: 'song', kind: 'job' },
    { id: 'palette', kind: 'job' }, { id: 'pattern', kind: 'job' }, { id: 'device_preset', kind: 'job' },
    { id: 'mute', kind: 'job' }, { id: 'arm', kind: 'job' }, { id: 'solo', kind: 'job' }, { id: 'row_pick', kind: 'job' }, { id: 'note', kind: 'job' },
    { id: 'track_default', kind: 'job' }, { id: 'param', kind: 'job' }, { id: 'track_knob', kind: 'job' }, { id: 'velocity', kind: 'job' },
    { id: 'micro', kind: 'job' }, { id: 'row_offset', kind: 'job' }, { id: 'octave', kind: 'job' }, { id: 'drum_bank', kind: 'job' },
    { id: 'undo', kind: 'job' }, { id: 'redo', kind: 'job' }, { id: 'page_keys', kind: 'job' },
    { id: 'hand_take', kind: 'job' }, { id: 'hand_drop', kind: 'job' }, { id: 'step_toggle', kind: 'job' },
    { id: 'ask_clear', kind: 'job', doc: 'CLEAR name? REC AGAIN (3 s)' },
    { id: 'clear_pattern', kind: 'job', destructive: { confirm: 'clear:asking' }, doc: "the shown track's pattern cleared" },
    { id: 'clear_locks', kind: 'job', destructive: { confirm: 'clear:asking' }, doc: "the step in hand's locks cleared" },
    { id: 'clear_cancel', kind: 'side', doc: 'NOT CLEARED' },
    { id: 'ring_ask', kind: 'side', doc: 'CLEAR Pn OF name? and the red line' },
    { id: 'ring_clear', kind: 'job', destructive: { confirm: 'ring:asking' }, doc: "track n's pattern cleared, its arm back" },
    { id: 'ring_stop', kind: 'side' },
    { id: 'ask_save', kind: 'job', doc: 'SAVE CHANGES? (help_on = HELP_ASK)' },
    { id: 'patch', kind: 'job' },
    { id: 'patch_discard', kind: 'job', destructive: { confirm: 'help:ask', card: 'save-changes' }, doc: 'another patch, the edits lost' },
    { id: 'layer_lock', kind: 'job' }, { id: 'layer_unlock', kind: 'job' }, { id: 'layer_shown', kind: 'side' },
  ],
  // rest: nothing held, nothing pending (a locked layer is a latched mode: its verb's page of keys stays with it)
  // (and no step held by a key that is up: the hand is the one step held with no key down)
  quiet: all(...BUTTONS.map((b) => UP[b]), ...KEYS.map((k) => `${k}:up`), 'clear:idle', 'ring:idle', 'layer:none',
    any('verb:p0', '!lock:none'), 'step:none|hand1|hand2'),
  home: all('page:DEVICE', 'help:closed', 'lock:none', 'step:none'),
};

/** the spike chart against the firmware: the 808 Kit's drum grid on STEPS (fixture steps-drum), edited, its keys' drum map
 *  in two banks (oct_banks); ASK TO SAVE on, as the firmware has it */
export const SPIKE_AGREE: AgreeSpec = {
  fixture: 'steps-drum',
  env: { edited: true, octBanks: true },
  settings: { askToSave: true },
  expect(k, c) {
    const st = (r: string) => { const i = k.regions.findIndex((x) => x.id === r); return k.regions[i].states[c[i]]; };
    const o: Partial<Obs> = {
      page: ({ STEPS: 1, TRACKS: 2, DEVICE: 0 } as Record<string, number>)[st('page')],
      help: ({ closed: 0, sheet: 1, ask: 2 } as Record<string, number>)[st('help')],
      sr: 0, take: 0,
      step: ({ none: 0, held1: 1, 'held1.used': 2, held2: 3, 'held2.used': 4, hand1: 5, hand2: 6 } as Record<string, number>)[st('step')],
      clear: st('clear') === 'asking' ? 1 : 0,
      ring: ({ idle: 0, arming: 1, asking: 2 } as Record<string, number>)[st('ring')],
      lock: ({ none: 0, SEQ: 1, ENV: 2, REC: 3, SEL: 4 } as Record<string, number>)[st('lock')],
      verb: Number(st('verb').slice(1)),
      envUsed: st('ENV').endsWith('used') ? 1 : 0,
    };
    if (st('SEQ').startsWith('down')) o.seqUsed = st('SEQ') === 'down.used' ? 1 : 0;
    if (st('REC').startsWith('down')) o.recUsed = st('REC') === 'down.used' ? 1 : 0;
    if (st('HOME').startsWith('down')) o.homeTurned = st('HOME') === 'down.used' ? 1 : 0;
    return o;
  },
  also(k, c, got) {
    const st = (r: string) => { const i = k.regions.findIndex((x) => x.id === r); return k.regions[i].states[c[i]]; };
    const m = st('OCT-'), p = st('OCT+');
    const ok = (!m.startsWith('down') || (got.octUsed & 1) === (m === 'down.used' ? 1 : 0))
      && (!p.startsWith('down') || ((got.octUsed >> 1) & 1) === (p === 'down.used' ? 1 : 0));
    return ok ? null : `octUsed ${got.octUsed} for OCT-=${m} OCT+=${p}`;
  },
  cats: [
    { name: 'pattern', changed: (a, b) => a.notes !== b.notes || a.notesHash !== b.notesHash, must: ['step_toggle', 'clear_pattern', 'ring_clear', 'velocity'], may: ['micro', 'undo', 'redo'] },
    { name: 'locks', changed: (a, b) => a.locks !== b.locks, must: ['clear_locks'], may: ['undo', 'redo'] },
    { name: 'mutes', changed: (a, b) => a.mutes !== b.mutes, must: ['mute'], may: ['solo'] },   // (a solo of the one track mutes nothing)
    { name: 'octave', changed: (a, b) => a.octave !== b.octave, must: [], may: ['octave'] },
    { name: 'drum bank', changed: (a, b) => a.bank !== b.bank, must: [], may: ['drum_bank'] },
    { name: 'arms', changed: (a, b) => a.arms !== b.arms, must: ['arm'], may: ['ring_clear', 'page_steps', 'page_tracks', 'home'] },
    { name: 'parameters', changed: (a, b) => a.params !== b.params, must: [], may: ['track_knob', 'track_default', 'param', 'row_offset', 'velocity', 'micro'] },
    { name: 'notes out', changed: (_a, b) => b.notesOut > 0, must: [], may: ['note', 'row_pick'] },
  ],
  exits: {
    'step record': (_a, b) => b.sr > 0,
    'live take': (a, b) => b.take === 1 || (b.run === 1 && a.run === 0),
    SONG: (_a, b) => b.page === 3,
    'new patch': (a, b) => a.preset !== b.preset,
    pattern: (a, b) => a.pattern !== b.pattern,
    'device preset': () => true,
    palette: (_a, b) => b.palette === 1,
  },
  // (a verb's keys turned to their next page act on thing 8 x page + n, which this fixture may not have)
  loose: (k, c) => c[k.regions.findIndex((r) => r.id === 'verb')] !== 0 ? ['mute', 'arm', 'ring_clear'] : [],
};
