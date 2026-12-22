// SPDX-License-Identifier: GPL-3.0-only
// S8 the cards' edges, sandbox mode and the palette (panel.c, pal_ui.c, sandbox_ui.c). The cards themselves (the help
// sheet, SAVE CHANGES?, the quick start) are the machine's (common.ts), over every page. What is the slice's:
// - sandbox mode (sb_on: the editor plays a patch over the FM-1's budget, D-232): the device page shows the editor's page,
//   SAVE REC SEQ ENV SEL say where they work and the patch's buttons go out as MIDI, so none of them reaches the table
//   (panel_edges: `slice.masks`); SELECT, ALGO and K1..K4 go to the editor (sandbox_knobs), the keys out as MIDI, and HOME
//   has nothing to go back to (home_tap). It begins and ends by the editor's LIVE, not by a control: a fixture starts in it;
// - the palette (#1196, D-1901): ENV held + black key 1..8, anywhere but under a card, holds a palette key (pal_key_down;
//   in sandbox mode only the refusal). Held 1 s with ENV still held, the running sound is saved there (pal_poll); let go
//   before, or after ENV, it is a tap: the patch at that place, SAVE CHANGES? first while the patch is edited and ASK TO
//   SAVE is on (pal_tap: ask_first). Saved, its release does nothing. Its region acts on every page the chart has: the
//   exit other slices name for it (`keys.palette` to S8's `palette`) is an overlay entry, the page stays.
// S8 alone hosts the palette on HOST, a device page standing for the page it is played over (S3's fixture `device`: no
// drawer or learn mode), so its exits are a device page's.
import { and, or } from '../../bindings.ts';
import type { Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

/** the buttons sandbox mode keeps from the table (panel.c: all but SB_OWN_BTNS) */
const SB_MASKED = ['SAVE', 'REC', 'SEQ', 'ENV', 'SEL', 'FX', 'LFO', 'EDIT', 'ARP'];

export function cards(a: Alphabet): Slice {
  const SB: Guard = 'page:SANDBOX', HOST: Guard = 'page:HOST';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const blacks = a.keys.filter((k) => k.keyClass === 'black').map((k) => k.id);

  /** the palette key held (pal_key, pal_timing, pal_fired): timing (ENV held, its 1 s running), tap (ENV let go first:
   *  the release taps), saved (its 1 s saved, ENV held), saved.up (.. ENV let go) */
  const PS = blacks.flatMap((k) => [`timing.${k}`, `tap.${k}`, `saved.${k}`, `saved.up.${k}`]);
  const envUp = has('ENV') ? (k: string): Transition[] => [
    { on: 'release ENV', from: [`timing.${k}`], if: '!lock:ENV', to: `tap.${k}` },
    { on: 'release ENV', from: [`saved.${k}`], if: '!lock:ENV', to: `saved.up.${k}` },
  ] : () => [];
  const PAL: Region = {
    id: 'pal', owner: 'S8', states: ['idle', ...PS], initial: 'idle',
    timers: blacks.map((k) => ({ id: `pal1s.${k}`, ms: 1000, states: [`timing.${k}`] })),
    on: blacks.flatMap((k): Transition[] => [
      { on: `down ${k}`, from: ['idle'], if: and(fires('keys.palette', `down ${k}`), '!page:SANDBOX'), to: `timing.${k}` },
      { on: `after pal1s.${k}`, from: [`timing.${k}`], to: `saved.${k}`, do: ['pal_save'] },
      ...envUp(k),
      // let go: a tap, SAVE CHANGES? first (the machine's card: `slice.asks`), else the patch at that place
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: and('@edited', '$askToSave'), to: 'idle', do: ['pal_tap'] },
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: and('@edited', '!$askToSave'), to: 'idle', exit: 'new patch', do: ['patch_discard'] },
      { on: `up ${k}`, from: [`timing.${k}`, `tap.${k}`], if: '!@edited', to: 'idle', exit: 'new patch', do: ['patch_new'] },
      { on: `up ${k}`, from: [`saved.${k}`, `saved.up.${k}`], to: 'idle' },
    ]),
  };

  return {
    id: 'S8',
    doc: 'the cards\' edges, sandbox mode, the palette key and its 1 s save',
    pages: [{ state: 'HOST', cls: 'device' }, { state: 'SANDBOX', cls: 'device' }],
    regions: [PAL],
    defs: {
      'cond.sb': SB,
      // (sandbox mode: these buttons' edges go out as MIDI, a nudge says where they work)
      ...Object.fromEntries(SB_MASKED.filter(has).flatMap((b) => [[`slice.masks@press ${b}`, SB], [`slice.masks@release ${b}`, SB]])),
      // (a palette key tapped, the patch edited, ASK TO SAVE on: SAVE CHANGES?, help_ui.c ask_first; not in sandbox mode)
      ...Object.fromEntries(blacks.map((k) => [`slice.asks@up ${k}`, and(`pal:timing.${k}|tap.${k}`, '@edited', '$askToSave')])),
      // HOST: a device page (S3's conditions and held layers there)
      'cond.oct_banks': and(HOST, '@octBanks'), 'cond.undo': and(HOST, '@steps'),
      'sem.fxPager': HOST,
      ...Object.fromEntries(['ENV', 'SEL', 'SAVE', 'FX', 'GLO'].map((b) => [`hasLayer:${b}`, HOST])),
      'hasLayer:PLAY': and(HOST, '@steps'), 'hasLayer:EDIT': and(HOST, '@steps'),
    },
    effects: [
      { id: 'pal_save', kind: 'job', doc: 'a palette key held 1 s with ENV: the running sound saved at its place' },
      { id: 'pal_tap', kind: 'job', doc: 'a palette key tapped: the patch at its place (SAVE CHANGES? first, the patch edited)' },
    ],
    exits: {
      // (HOST, a device page: SEQ to STEPS with a Steps track, REC a take)
      'edges.seq_set': [{ if: and(HOST, '@steps'), exit: { slice: 'S1', entry: 'page' } }],
      'edges.record': [{ if: HOST, exit: { slice: 'S6', entry: 'take' } }],
    },
    entries: { host: { page: 'HOST', pal: 'idle' }, sandbox: { page: 'SANDBOX', pal: 'idle' },
      // (from another slice's page: the key held over it)
      ...Object.fromEntries(blacks.map((k) => [blacks.length > 1 ? `palette.${k}` : 'palette', { pal: `timing.${k}` }])) },
    leave: { pal: 'idle' },
    quiet: 'pal:idle',
    conds: ['steps', 'octBanks'],
    // (HOST: the device page; sandbox mode: nothing to go back to)
    home: or(HOST, SB),
    // (sandbox mode begins by the editor's LIVE: a start)
    starts: [{ page: 'SANDBOX' }],
  };
}
