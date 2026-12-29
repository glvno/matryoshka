// SPDX-License-Identifier: GPL-3.0-only
// S8 the cards' edges, sandbox mode and the palette (panel.c, pal_ui.c, sandbox_ui.c). The cards themselves (the help
// sheet, SAVE CHANGES?, the quick start) are the machine's (common.ts), over every page. What is the slice's:
// - sandbox mode (sb_on: the editor plays a patch over the FM-1's budget, D-232): the device page shows the editor's page,
//   SAVE REC SEQ ENV SEL say where they work and the patch's buttons go out as MIDI, so none of them reaches the table
//   (panel_edges: `slice.masks`); SELECT, ALGO and K1..K4 go to the editor (sandbox_knobs), the keys out as MIDI, and HOME
//   has nothing to go back to (home_tap). It begins and ends by the editor's LIVE, not by a control: a fixture starts in it;
// - the palette (#1196, D-1901): the button held + black key 1..8, anywhere but under a card, holds a palette key (pal_key_down;
//   in sandbox mode only the refusal). Held 1 s with the button still held, the running sound is saved there (pal_poll); let go
//   before, or after the button, it is a tap: the patch at that place, SAVE CHANGES? first while the patch is edited and ASK TO
//   SAVE is on (pal_tap: ask_first). Saved, its release does nothing. A switch with the music running waits for the next
//   bar line (palette.c pal_request, pal_fade.h): the page plays on meanwhile, the key tapped again cancels it, held 1 s
//   it still saves, and a stop switches at once. Nothing edits the patch while it waits (ui.c pal_refuse, D-2038), so
//   the bar line throws edits away only when they were there at the tap, ASK TO SAVE off; with it on the patch was
//   unedited then and still is. Its region acts on every page the chart has: the exit other slices name
//   for it (`keys.palette` to S8's `palette`) is an overlay entry, the page stays (`palette`: the region alone, which the
//   join check adds to every slice's chart).
// S8 alone hosts the palette on HOST, a device page standing for the page it is played over (S3's fixture `device`: no
// drawer or learn mode), so its exits are a device page's.
import { PALETTE_BUTTON } from '../../../controls.ts';
import { and, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

/** the buttons sandbox mode keeps from the table (panel.c: all but SB_OWN_BTNS) */
const SB_MASKED = ['SAVE', 'REC', 'SEQ', 'ENV', 'SEL', 'FX', 'LFO', 'EDIT', 'ARP'];

/** the palette key alone (S8's region, an overlay with no page of its own): what the join check composes with every
 *  slice, whose `keys.palette` exit enters it over that slice's page */
export function palette(a: Alphabet): Slice {
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const blacks = a.keys.filter((k) => k.keyClass === 'black').map((k) => k.id);

  /** the palette key held (pal_key, pal_timing, pal_fired): timing (the button held, its 1 s running), tap (the button let go first:
   *  the release taps), saved (its 1 s saved, the button held), saved.up (.. the button let go); with a switch waiting for the bar line
   *  (pal_next): wait, and the key held again over it (w.timing ..) */
  const held = ['timing', 'tap', 'saved', 'saved.up'];
  const PS = blacks.flatMap((k) => [...held.map((s) => `${s}.${k}`), `wait.${k}`, ...held.map((s) => `w.${s}.${k}`)]);
  const paletteUp = (w: string, k: string): Transition[] => has(PALETTE_BUTTON) ? [
    { on: `release ${PALETTE_BUTTON}`, from: [`${w}timing.${k}`], if: `!lock:${PALETTE_BUTTON}`, to: `${w}tap.${k}` },
    { on: `release ${PALETTE_BUTTON}`, from: [`${w}saved.${k}`], if: `!lock:${PALETTE_BUTTON}`, to: `${w}saved.up.${k}` },
  ] : [];
  const waits: Guard = and('transport:running', or('!@edited', '!$askToSave'));
  // (at the switch: edits are refused while it waits, D-2038, so an edited patch there was edited at the tap, which with
  // ASK TO SAVE on asks instead of waiting: with it on the patch the switch replaces is unedited)
  const lost: Guard = and('@edited', '!$askToSave'), kept: Guard = or('!@edited', '$askToSave');
  const PAL: Region = {
    id: 'pal', owner: 'S8', states: ['idle', ...PS], initial: 'idle',
    timers: blacks.flatMap((k) => [{ id: `pal1s.${k}`, ms: 1000, states: [`timing.${k}`] }, { id: `palw1s.${k}`, ms: 1000, states: [`w.timing.${k}`] },
      // (the next bar line: at most a bar, 2 s at 120 BPM)
      { id: `bar.${k}`, ms: 2000, states: [`wait.${k}`, ...held.map((s) => `w.${s}.${k}`)] }]),
    on: blacks.flatMap((k): Transition[] => [
      // (sandbox mode: the key only refuses, pal_request)
      { on: `down ${k}`, from: ['idle'], if: and(fires('keys.palette', `down ${k}`), '!#cond.sb'), to: `timing.${k}` },
      { on: `down ${k}`, from: [`wait.${k}`], if: fires('keys.palette', `down ${k}`), to: `w.timing.${k}` },
      { on: `after pal1s.${k}`, from: [`timing.${k}`], to: `saved.${k}`, do: ['pal_save'] },
      { on: `after palw1s.${k}`, from: [`w.timing.${k}`], to: `w.saved.${k}`, do: ['pal_save'] },
      ...paletteUp('', k), ...paletteUp('w.', k),
      // let go: a tap, SAVE CHANGES? first (the machine's card: `slice.asks`), else the patch at that place, at once when
      // stopped, else at the next bar line
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: and('@edited', '$askToSave'), to: 'idle', do: ['pal_tap'] },
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: and('@edited', '!$askToSave', 'transport:stopped'), to: 'idle', exit: 'new patch', do: ['patch_discard'] },
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: and('!@edited', 'transport:stopped'), to: 'idle', exit: 'new patch', do: ['patch_new'] },
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: waits, to: `wait.${k}`, do: ['pal_wait'] },
      { on: `up ${k}`, from: [`saved.${k}`, `saved.up.${k}`], to: 'idle' },
      // (waiting: the same key tapped again cancels it; saved, it still waits)
      { on: `up ${k}`, from: [`w.timing.${k}`, `w.tap.${k}`], to: 'idle', do: ['pal_cancel'] },
      { on: `up ${k}`, from: [`w.saved.${k}`, `w.saved.up.${k}`], to: `wait.${k}` },
      // the bar line, or a stop (the fade at once): the switch
      { on: `after bar.${k}`, from: [`wait.${k}`, ...held.map((s) => `w.${s}.${k}`)], if: lost, to: 'idle', exit: 'new patch', do: ['patch_discard'] },
      { on: `after bar.${k}`, from: [`wait.${k}`, ...held.map((s) => `w.${s}.${k}`)], if: kept, to: 'idle', exit: 'new patch', do: ['patch_new'] },
      { on: 'always', from: [`wait.${k}`, ...held.map((s) => `w.${s}.${k}`)], if: and('transport:stopped', lost), to: 'idle', exit: 'new patch', do: ['patch_discard'] },
      { on: 'always', from: [`wait.${k}`, ...held.map((s) => `w.${s}.${k}`)], if: and('transport:stopped', kept), to: 'idle', exit: 'new patch', do: ['patch_new'] },
    ]),
  };
  return {
    id: 'S8',
    doc: 'the palette key and its 1 s save, over every page',
    pages: [],
    regions: [PAL],
    defs: {
      // (a palette key tapped, the patch edited, ASK TO SAVE on: SAVE CHANGES?, help_ui.c ask_first; not in sandbox mode)
      ...Object.fromEntries(blacks.map((k) => [`slice.asks@up ${k}`, and(`pal:timing.${k}|tap.${k}`, '@edited', '$askToSave')])),
      // (the palette key's release is taken: pal_key_up, BF_KEYS_KEY_UP; the alphabets have one black key)
      'sem.keyUpTaken': `pal:${blacks.flatMap((k) => [...held.map((s) => `${s}.${k}`), ...held.map((s) => `w.${s}.${k}`)]).join('|')}`,
    },
    effects: [
      { id: 'pal_save', kind: 'job', doc: `a palette key held 1 s with ${PALETTE_BUTTON}: the running sound saved at its place` },
      { id: 'pal_tap', kind: 'job', doc: 'a palette key tapped: the patch at its place (SAVE CHANGES? first, the patch edited)' },
      { id: 'pal_wait', kind: 'job', doc: 'a palette key tapped with the music running: its patch waits for the next bar line' },
      { id: 'pal_cancel', kind: 'job', doc: 'the waiting palette key tapped again: no switch' },
    ],
    exits: {},
    // PAL's own down rule starts timing and remembers whether another tap would cancel a switch.
    entries: { palette: {} },
    leave: { pal: 'idle' },
    quiet: 'pal:idle',
    conds: [],
  };
}

export function cards(a: Alphabet): Slice {
  const SB: Guard = 'page:SANDBOX', HOST: Guard = 'page:HOST';
  const has = (b: string) => a.buttons.includes(b);
  const pal = palette(a);
  return {
    ...pal,
    doc: 'the cards\' edges, sandbox mode, the palette key and its 1 s save',
    pages: [{ state: 'HOST', cls: 'device' }, { state: 'SANDBOX', cls: 'device', menu: 'fromSandbox' }],
    defs: {
      ...pal.defs,
      'cond.sb': SB,
      // (sandbox mode: these buttons' edges go out as MIDI, a nudge says where they work)
      ...Object.fromEntries(SB_MASKED.filter(has).flatMap((b) => [[`slice.masks@press ${b}`, SB], [`slice.masks@release ${b}`, SB]])),
      // HOST: a device page (S3's conditions and held layers there)
      'cond.oct_banks': and(HOST, '@octBanks'), 'cond.undo': and(HOST, '@steps'), 'sem.noSteps': and(HOST, '!@steps'),
      'sem.fxPager': HOST,
      ...Object.fromEntries(['ENV', 'SEL', 'SAVE', 'FX', 'GLO'].map((b) => [`hasLayer:${b}`, HOST])),
      'hasLayer:PLAY': and(HOST, '@steps'), 'hasLayer:EDIT': and(HOST, '@steps'),
    },
    exits: {
      // (HOST, a device page: SEQ to STEPS with a Steps track, REC a take)
      'edges.seq_set': [{ if: and(HOST, '@steps'), exit: { slice: 'S1', entry: 'page' } }],
      'edges.record': [{ if: HOST, exit: { slice: 'S6', entry: 'take' } }],
    },
    // (from another slice's page: the key held over it, `palette`)
    entries: { host: { page: 'HOST', pal: 'idle' }, sandbox: { page: 'SANDBOX', pal: 'idle' }, learn: { page: 'SANDBOX', pal: 'idle', learn: 'knob' }, ...pal.entries },
    conds: ['steps', 'octBanks'],
    // (HOST: the device page; sandbox mode: nothing to go back to)
    home: or(HOST, SB),
    // (sandbox mode begins by the editor's LIVE: a start)
    starts: [{ page: 'SANDBOX' }],
  };
}
