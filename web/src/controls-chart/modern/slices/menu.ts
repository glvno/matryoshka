// SPDX-License-Identifier: GPL-3.0-only
// S7 MENU (menu.c, panel.c): the settings, in five areas of pages (TIME, MIDI, SOUND, LINK, SYSTEM; ui.c MP_*). GLO tapped
// opens it on TIME > TEMPO (the machine's GLO region); there GLO tapped goes back (`sem.gloTaps`; held 0.6 s it does
// nothing, D-2016, D-2041). Its rows do most of its work (menu_knobs: SELECT the next area on its first page, ALGO the area's
// next page, wrapping; a page of settings' K1..K4 its rows, page_rows; SAVE saves and goes back). What the rows do not
// say is the slice's:
// - the page on show (menu_pg): HOME on a later page of an area goes to its first page (menu_home), on the first it goes
//   back (home_tap: screen_back); MEMORY, INFO and GUIDE are no page of settings (BI_MENU_PAGE: their K1..K4 change
//   nothing, the GUIDE's scroll, MEMORY's pick a row); FX tapped on MEMORY opens the picked row's device page (fx_button);
// - the armed rows (menu_armed, update_arm): a turn right of UPDATE MODE (K1 on SYSTEM > UPDATE), FACTORY RESET (K2
//   there) or CLEAR ALL (K4 on MIDI > PADS) arms it for MENU_ARM_MS; GLO held 2 s meanwhile does it (BF_EDGES_GLO_HOLD:
//   menu_fire). Another page, or the arm running out, disarms it. A turn of the row again arms it anew (its 5 s from
//   then: the `.2` states, so the chart's timer starts again);
// - LEARN (K3 on MIDI > LEARN) turned right: the menu goes back and learn mode starts there (map_step);
// - sandbox mode (sb_on, S8): opened from the sandbox page, or begun by the editor's LIVE while the menu shows (it stays
//   up: panel_status), REC SEQ ENV SEL go out as MIDI and only nudge, SAVE keeps its job (panel_edges, D-249), and the
//   way back is the device page in sandbox mode, from whichever page GLO opened the menu (D-232: STEPS, TRACKS and
//   SONG do not open in sandbox mode; #2108).
// What the chart does not follow: a setting's value (a right turn sets or raises it; none changes what a control does
// here but ASK TO SAVE, which the fixture has on and a right turn keeps on).
import { MODERN146 } from '../../../modern146.ts';
import { and } from '../../bindings.ts';
import type { Exit, Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

/** the menu's areas, each its pages in order (ui.c MA_P0, MP_*) */
const AREAS = [['TEMPO', 'RECORD', 'SYNC_IN', 'SYNC_OUT'], ['NOTES', 'LEARN', 'PADS'], ['OUTPUT', 'EQ', 'TUNING', 'MEMORY'], ['CONNECTIONS', 'BSYNC'],
  ['PANEL', 'UPDATE', 'INFO', 'GUIDE']];
export const MENU_PAGES = AREAS.flat();
/** the armed rows: where, on which knob, and the row (ui.c MR_*: what the harness prints) */
export const ARMS = [{ id: 'upd', page: 'UPDATE', knob: 'K1', row: 11 }, { id: 'rst', page: 'UPDATE', knob: 'K2', row: 12 },
  { id: 'pads', page: 'PADS', knob: 'K4', row: 35 }];

export function menu(a: Alphabet): Slice {
  const ON: Guard = 'page:MENU', noHelp: Guard = 'help:closed';
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;
  const has = (b: string) => a.buttons.includes(b);
  const knob = (n: string) => a.knobs.includes(n);
  const firsts = AREAS.map((p) => p[0]);
  const home = fires('edges.home', 'release HOME');

  /** the page the menu goes back to (the trail's top, where GLO opened it): a device page, STEPS, TRACKS, SONG. Back is
   *  GLO tapped (the machine's GLO region: `sem.gloTaps`), SAVE, HOME on an area's first page */
  const BACKS = ['device', 'steps', 'tracks', 'song'];
  const TO: Record<string, Exit> = { device: { slice: 'S3', entry: 'home' }, steps: { slice: 'S1', entry: 'page' }, tracks: { slice: 'S2', entry: 'page' },
    song: { slice: 'S4', entry: 'back' } };
  /** the way back: to b, or with sandbox mode on to the sandbox page from whichever page GLO opened it (menu_back, #2108) */
  const ways: { g: Guard; exit: Exit }[] = [...BACKS.map((b) => ({ g: and(`mback:${b}`, 'msb:off'), exit: TO[b] })),
    { g: 'msb:on', exit: { slice: 'S8', entry: 'sandbox' } }];
  const back = (g: Guard) => ways.map((w) => ({ if: and(g, w.g), exit: w.exit }));
  /** LEARN turned right: back, learn mode on that page (map_step) */
  const learnWays = ways.map((w) => ({ g: w.g, exit: typeof w.exit === 'string' ? w.exit : { slice: w.exit.slice, entry: 'learn' } }));
  const BACK: Region = {
    id: 'mback', owner: 'S7', states: BACKS, initial: 'device',
    on: has('GLO') ? ways.map((w): Transition => ({ on: 'release GLO', if: and(ON, 'glo:down', 'GLO:down', w.g, '#reaches:edges.patch_buttons@release GLO'),
      exit: w.exit, do: ['menu_close'] })) : [],
  };
  /** sandbox mode on (sb_on): it begins by the editor's LIVE, not by a control, and the chart does not end it */
  const SB: Region = { id: 'msb', owner: 'S7', states: ['off', 'on'], initial: 'off', on: [] };
  const sb: Guard = and(ON, 'msb:on');

  /** the page on show: SELECT the next area's first page, ALGO the area's next page, HOME a later page's first */
  const MPG: Region = {
    id: 'mpg', owner: 'S7', states: MENU_PAGES, initial: 'TEMPO',
    on: [
      ...(knob('SELECT') ? AREAS.map((p, i): Transition => ({ on: 'turn SELECT', from: p, if: fires('knobs.menu_knobs', 'turn SELECT'), to: AREAS[(i + 1) % AREAS.length][0] })) : []),
      ...(knob('ALGO') ? AREAS.flatMap((p) => p.map((s, j): Transition => ({ on: 'turn ALGO', from: [s], if: fires('knobs.menu_knobs', 'turn ALGO'), to: p[(j + 1) % p.length] }))) : []),
      ...(has('HOME') ? AREAS.flatMap((p) => p.slice(1).map((s): Transition => ({ on: 'release HOME', from: [s], if: home, to: p[0] }))) : []),
      // FX on MEMORY: the device page of the row picked (`memRow`: the list has one on a page); not in sandbox mode
      ...(has('FX') ? [{ on: 'release FX', from: ['MEMORY'], if: and(ON, '@memRow', 'FX:down', 'msb:off', '#reaches:edges.patch_buttons@release FX'),
        exit: { slice: 'S3', entry: 'page' }, do: ['memory_open'] } satisfies Transition] : []),
      // LEARN turned right: back, learn mode on there
      ...(knob('K3') ? learnWays.map((w): Transition => ({ on: 'turn K3', from: ['LEARN'], if: and(fires('knobs.page_rows', 'turn K3'), w.g), exit: w.exit, do: ['learn_on'], group: 'mpg.learn' })) : []),
    ],
  };

  /** the row armed, each in two states (a turn again arms anew), each its own 5 s */
  const armStates = ARMS.flatMap((r) => [r.id, `${r.id}.2`]);
  const fire = (id: string) => ({ upd: 'menu_update', rst: 'menu_reset', pads: 'menu_pads' } as Record<string, string>)[id];
  const ARMED: Region = {
    id: 'armed', owner: 'S7', states: ['off', ...armStates], initial: 'off',
    timers: armStates.map((s) => ({ id: `arm.${s}`, ms: 5000, states: [s] })),
    on: [
      ...ARMS.filter((r) => knob(r.knob)).flatMap((r): Transition[] => {
        const g = and(`mpg:${r.page}`, fires('knobs.page_rows', `turn ${r.knob}`));
        return [
          { on: `turn ${r.knob}`, from: armStates.filter((s) => s !== r.id).concat('off'), if: g, to: r.id, do: ['menu_arm'] },
          { on: `turn ${r.knob}`, from: [r.id], if: g, to: `${r.id}.2`, do: ['menu_arm'] },
        ];
      }),
      ...armStates.map((s): Transition => ({ on: `after arm.${s}`, from: [s], to: 'off' })),
      // (another page: menu_go)
      ...(['SELECT', 'ALGO'] as const).filter(knob).map((n): Transition => ({ on: `turn ${n}`, from: armStates, if: fires('knobs.menu_knobs', `turn ${n}`), to: 'off' })),
      ...(has('HOME') ? [{ on: 'release HOME', from: armStates, if: and(home, `!mpg:${firsts.join('|')}`), to: 'off' }] : []),
      // GLO held 2 s (where its press was seen, no card: the machine's glo down, or ripe once the card closes)
      ...(has('GLO') ? ARMS.flatMap((r): Transition[] => [
        { on: 'after glo2s', from: [r.id, `${r.id}.2`], if: and('glo:down', noHelp), to: 'off', do: [fire(r.id)] },
        { on: 'always', from: [r.id, `${r.id}.2`], if: and('glo:ripe', noHelp), to: 'off', do: [fire(r.id)] },
      ]) : []),
    ],
  };

  return {
    id: 'S7',
    doc: 'MENU: the settings\' pages, HOME to an area\'s first page, the armed rows and GLO\'s 2 s hold, LEARN',
    pages: [{ state: 'MENU', cls: 'menu' }],
    regions: [MPG, ARMED, BACK, SB],
    defs: {
      // a page of settings (BI_MENU_PAGE: not MEMORY, INFO, GUIDE)
      'cond.menu_page': and(ON, '!mpg:MEMORY|INFO|GUIDE'),
      // (EDIT + OCT undo and redo: a patch with a Steps track, BI_UNDO)
      'cond.undo': and(ON, '@steps'), 'sem.noSteps': and(ON, '!@steps'),
      // GLO tapped here goes back.
      'sem.gloTaps': ON,
      // the held layers on the menu (controls.h HL_START for MENU: PLAY mutes, EDIT undoes)
      ...(MODERN146 ? { 'hasLayer:ENV': ON } : {}),
      'hasLayer:GLO': ON, 'hasLayer:PLAY': and(ON, '@steps'), 'hasLayer:EDIT': and(ON, '@steps'),
      // sandbox mode (BI_SB); REC SEQ ENV SEL go out as MIDI, SAVE keeps its job in the menu (panel_edges)
      'cond.sb': sb,
      ...Object.fromEntries(['REC', 'SEQ', 'ENV', 'SEL'].filter(has).flatMap((b) => [[`slice.masks@press ${b}`, sb], [`slice.masks@release ${b}`, sb]])),
    },
    effects: [
      { id: 'menu_arm', kind: 'side', doc: 'a row that takes a hold turned right: armed for 5 s, HOLD GLO' },
      { id: 'menu_update', kind: 'job', destructive: { confirm: 'armed:upd|upd.2' }, doc: 'UPDATE MODE: the FM-1 restarts in its loader' },
      { id: 'menu_reset', kind: 'job', destructive: { confirm: 'armed:rst|rst.2' }, doc: 'FACTORY RESET: the settings and the stores back to the factory\'s' },
      { id: 'menu_pads', kind: 'job', destructive: { confirm: 'armed:pads|pads.2' }, doc: 'CLEAR ALL: every pad of the pad map cleared' },
      { id: 'menu_close', kind: 'job', doc: 'GLO tapped in the menu: back (the machine\'s GLO region)' },
      { id: 'memory_open', kind: 'job', doc: 'FX on SOUND > MEMORY: the device page of the row picked' },
      { id: 'learn_on', kind: 'side', doc: 'LEARN turned right: the menu goes back, learn mode waits for a knob' },
    ],
    exits: {
      // (SEQ: STEPS, with a Steps track)
      'edges.seq_set': [{ if: '@steps', exit: { slice: 'S1', entry: 'page' } }],
      'edges.record': { slice: 'S6', entry: 'take' },
      // (SAVE: saved, and the menu goes back; HOME on an area's first page goes back)
      'edges.save': back(and()),
      'edges.home': back(`mpg:${firsts.join('|')}`),
      // (in sandbox mode the palette key only refuses: pal_request)
      'keys.palette': [{ if: 'msb:off', exit: { slice: 'S8', entry: 'palette' } }],
    },
    entries: { menu: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'device', msb: 'off' },
      fromSteps: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'steps', msb: 'off' },
      fromTracks: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'tracks', msb: 'off' },
      fromSong: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'song', msb: 'off' },
      fromSandbox: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'device', msb: 'on' } },
    leave: { mpg: 'TEMPO', armed: 'off', mback: 'device', msb: 'off' },
    quiet: 'armed:off',
    conds: ['steps', 'memRow'],
    // (sandbox mode begun by the editor's LIVE while the menu shows, opened from any page)
    starts: BACKS.map((b) => ({ page: 'MENU', mback: b, msb: 'on' })),
    // (back to a page whose HOME goes on home: the join check follows the chain)
    homeVia: ['S1:page', 'S2:page', 'S4:back', 'S8:sandbox'],
  };
}

