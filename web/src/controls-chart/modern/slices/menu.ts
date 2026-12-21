// SPDX-License-Identifier: GPL-3.0-only
// S7 MENU (menu.c, panel.c): the settings, in five areas of pages (TIME, MIDI, SOUND, LINK, SYSTEM; ui.c MP_*). GLO tapped
// opens it on TIME > TEMPO (the machine's GLO region); there GLO tapped goes back (`sem.gloTaps`; held 0.6 s it does
// nothing, D-2016, D-2041). Its rows do most of its work (menu_knobs: SELECT the next area on its first page, ALGO the area's
// next page, wrapping; a page of settings' K1..K4 its rows, page_rows; SAVE saves and goes back). What the rows do not
// say is the slice's:
// - the page on show (menu_pg): HOME on a later page of an area goes to its first page (menu_home), on the first it goes
//   back (home_tap: screen_back); INFO and GUIDE are no page of settings (BI_MENU_PAGE: their K1..K4 change nothing, the
//   GUIDE's scroll);
// - the armed rows (menu_armed, update_arm): a turn right of UPDATE MODE (K1 on SYSTEM > UPDATE), FACTORY RESET (K2
//   there) or CLEAR ALL (K4 on MIDI > PADS) arms it for MENU_ARM_MS; GLO held 2 s meanwhile does it (BF_EDGES_GLO_HOLD:
//   menu_fire). Another page, or the arm running out, disarms it. A turn of the row again arms it anew (its 5 s from
//   then: the `.2` states, so the chart's timer starts again);
// - LEARN (K3 on MIDI > LEARN) turned right: the menu goes back and learn mode starts there (map_step).
// What the chart does not follow: a setting's value (a right turn sets or raises it; none changes what a control does
// here but ASK TO SAVE, which the fixture has on and a right turn keeps on).
import { and } from '../../bindings.ts';
import type { Exit, Guard, Region, Transition } from '../../format.ts';
import type { Alphabet } from '../common.ts';
import type { Slice } from '../compose.ts';

/** the menu's areas, each its pages in order (ui.c MA_P0, MP_*) */
const AREAS = [['TEMPO', 'RECORD', 'SYNC_IN', 'SYNC_OUT'], ['NOTES', 'LEARN', 'PADS'], ['OUTPUT', 'EQ', 'TUNING'], ['CONNECTIONS', 'BSYNC'],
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
  const back = (g: Guard) => BACKS.map((b) => ({ if: and(g, `mback:${b}`), exit: TO[b] }));
  const BACK: Region = {
    id: 'mback', owner: 'S7', states: BACKS, initial: 'device',
    on: has('GLO') ? BACKS.map((b): Transition => ({ on: 'release GLO', if: and(ON, 'glo:down', 'GLO:down', `mback:${b}`, '#reaches:edges.patch_buttons@release GLO'),
      exit: TO[b], do: ['menu_close'] })) : [],
  };

  /** the page on show: SELECT the next area's first page, ALGO the area's next page, HOME a later page's first */
  const MPG: Region = {
    id: 'mpg', owner: 'S7', states: MENU_PAGES, initial: 'TEMPO',
    on: [
      ...(knob('SELECT') ? AREAS.map((p, i): Transition => ({ on: 'turn SELECT', from: p, if: fires('knobs.menu_knobs', 'turn SELECT'), to: AREAS[(i + 1) % AREAS.length][0] })) : []),
      ...(knob('ALGO') ? AREAS.flatMap((p) => p.map((s, j): Transition => ({ on: 'turn ALGO', from: [s], if: fires('knobs.menu_knobs', 'turn ALGO'), to: p[(j + 1) % p.length] }))) : []),
      ...(has('HOME') ? AREAS.flatMap((p) => p.slice(1).map((s): Transition => ({ on: 'release HOME', from: [s], if: home, to: p[0] }))) : []),
      // LEARN turned right: back, learn mode on there
      ...(knob('K3') ? [{ on: 'turn K3', from: ['LEARN'], if: fires('knobs.page_rows', 'turn K3'), exit: 'learn', do: ['learn_on'] }] : []),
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
    regions: [MPG, ARMED, BACK],
    defs: {
      // a page of settings (BI_MENU_PAGE: not INFO, not GUIDE)
      'cond.menu_page': and(ON, '!mpg:INFO|GUIDE'),
      // (HOME + OCT undo and redo: a patch with a Steps track, BI_UNDO)
      'cond.undo': and(ON, '@steps'),
      // GLO tapped here goes back, and its moment marks no use (D-2016)
      'sem.gloTaps': ON,
      // the held layers on the menu (controls.h HL_START for MENU: SEQ's mute and HOME's undo with a Steps track)
      'hasLayer:GLO': ON, 'hasLayer:SEQ': and(ON, '@steps'), 'hasLayer:HOME': and(ON, '@steps'),
    },
    effects: [
      { id: 'menu_arm', kind: 'side', doc: 'a row that takes a hold turned right: armed for 5 s, HOLD GLO' },
      { id: 'menu_update', kind: 'job', destructive: { confirm: 'armed:upd|upd.2' }, doc: 'UPDATE MODE: the FM-1 restarts in its loader' },
      { id: 'menu_reset', kind: 'job', destructive: { confirm: 'armed:rst|rst.2' }, doc: 'FACTORY RESET: the settings and the stores back to the factory\'s' },
      { id: 'menu_pads', kind: 'job', destructive: { confirm: 'armed:pads|pads.2' }, doc: 'CLEAR ALL: every pad of the pad map cleared' },
      { id: 'menu_close', kind: 'job', doc: 'GLO tapped in the menu: back (the machine\'s GLO region)' },
      { id: 'learn_on', kind: 'side', doc: 'LEARN turned right: the menu goes back, learn mode waits for a knob' },
    ],
    exits: {
      // (SEQ: STEPS, with a Steps track)
      'edges.seq_set': [{ if: '@steps', exit: { slice: 'S1', entry: 'page' } }],
      'edges.record': { slice: 'S6', entry: 'take' },
      // (SAVE: saved, and the menu goes back; HOME on an area's first page goes back)
      'edges.save': back(and()),
      'edges.home': back(`mpg:${firsts.join('|')}`),
      'keys.palette': { slice: 'S8', entry: 'palette' },
    },
    entries: { menu: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'device' }, fromSteps: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'steps' },
      fromTracks: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'tracks' }, fromSong: { page: 'MENU', mpg: 'TEMPO', armed: 'off', mback: 'song' } },
    leave: { mpg: 'TEMPO', armed: 'off', mback: 'device' },
    quiet: 'armed:off',
    conds: ['steps'],
  };
}

