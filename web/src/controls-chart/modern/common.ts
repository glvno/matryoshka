// SPDX-License-Identifier: GPL-3.0-only
// MODERN's machine: what every slice shares (D-1964, the rebuild's step 2). The controls (each button's held / used
// state, the keys), the held layers' moment (held_ui.c), a layer locked open (HOME), the verbs' page of keys (OCT under a
// held verb), the cards (the help sheet; SAVE CHANGES?), the hold ring (REC + a black key held RING_MS), and how an event
// reaches the binding tables (bindings.ts Context). Its rules read the rows' work through the translator's named guards
// (#fires, #marks, #taken) and a slice's through the defs a slice contributes (compose.ts: `sem.*`, `cond.*`,
// `hasLayer:*`, `slice.keys@*`; a def no slice gives is false).
import { and, FALSE, not, or, TRUE, type Context } from '../bindings.ts';
import type { Effect, Guard, Region, Transition } from '../format.ts';
import { MODERN_FIRES } from './fires.ts';

/** the controls a chart has (a slice's chart may have fewer: the hands' combinations grow with them) */
export interface Alphabet { buttons: string[]; keys: { id: string; keyClass: 'white' | 'black' }[]; knobs: string[] }

/** the layer buttons, in HL order (controls.h HL_BTN: lay_held takes the lowest held), HOME's own is not lockable */
export const HL_ORDER = ['SEQ', 'PLAY', 'HOME', 'ENV', 'REC', 'SEL', 'FX', 'SAVE', 'GLO', 'EDIT'];
/** the verbs (controls.h PAGER_BTNS): OCT under one turns its keys' page, no combination */
export const PAGERS = ['SEQ', 'SEL', 'PLAY', 'REC', 'SAVE'];
/** how a button's used mark works: reset at its release (SEQ, REC: their release rows `fresh`), at its press (bind_fresh
 *  rows; the mark outlives the release), OCT's oct_used (cleared at a press), or none the layout reads */
/** HOME's and PLAY's marks are new at every press: bind_fresh, a lock's trig, help_edges under a card */
const ALWAYS_FRESH = ['HOME', 'PLAY'];
export const FLAG: Record<string, 'release' | 'press' | 'oct' | 'none'> = {
  SEQ: 'release', REC: 'release', HOME: 'press', ENV: 'press', PLAY: 'press', SAVE: 'press', GLO: 'press',
  'OCT-': 'oct', 'OCT+': 'oct', SEL: 'none', FX: 'none', LFO: 'none', EDIT: 'none', ARP: 'none',
};

/** the machine for an alphabet: its regions and effects, what it answers of the conditions, its part of rest, the
 *  translator's context, and the guards a slice builds on */
export interface Machine {
  regions: Region[];
  effects: Effect[];
  conds: Record<string, Guard>;
  defs: Record<string, Guard>;
  quiet: Guard;
  context: (page: Context['page'], cond: Context['cond'], exits: Context['exits']) => Context;
  held: (b: string) => Guard;
  fresh: (b: string) => Guard;
  noHelp: Guard;
  open: (e: string) => Guard;
  helpUp: Guard;
  verbHeld: Guard;
  pair: (oct: string) => Guard;
  lockable: string[];
  upS: (b: string) => string;
  downS: (b: string) => string;
}

/** learn: some slice of the chart enters learn mode (S3: a device page, where the menu's LEARN row turns it on) */
export function machine(a: Alphabet, learn = false): Machine {
  const B = a.buttons, has = (b: string) => B.includes(b);
  const lockable = HL_ORDER.filter((b) => b !== 'HOME' && has(b));
  const layered = HL_ORDER.filter((b) => has(b) && FLAG[b] !== 'none');   // a layer whose moment marks a used flag
  const downS = (b: string) => FLAG[b] === 'none' ? `${b}:down` : FLAG[b] === 'oct' ? `${b}:down|down.ripe|down.used` : `${b}:down|down.used`;
  const upS = (b: string) => FLAG[b] === 'press' && !ALWAYS_FRESH.includes(b) ? `${b}:up|up.used` : `${b}:up`;
  /** b counted as held: physically, or its layer locked open (panel_edges: panel_held |= lay_lock_bit) */
  const held = (b: string): Guard => lockable.includes(b) ? or(downS(b), `lock:${b}`) : has(b) ? downS(b) : FALSE;
  /** b held, not used, its release not masked by a lock: `unless` passes */
  const fresh = (b: string): Guard => FLAG[b] === 'none' ? held(b) : lockable.includes(b) ? and(`${b}:down`, `!lock:${b}`) : `${b}:down`;
  const noHelp: Guard = 'help:closed', helpUp: Guard = '!help:closed';
  /** the event meets no card: none shows, or the quick start, which a press (but OCT, HOME, SAVE; a locked layer's tap is
   *  no press) or a knob closes first (panel_edges, panel_encoders) */
  const open = (e: string): Guard => {
    const [v, c] = e.split(' ');
    if (v === 'turn') return 'help:closed|quick';
    if (v !== 'press' || ['OCT-', 'OCT+', 'HOME', 'SAVE'].includes(c)) return noHelp;
    return or(noHelp, and('help:quick', lockable.includes(c) ? `!lock:${c}` : TRUE));
  };
  const verbHeld = or(...PAGERS.filter(has).map(held));
  const lockedHeld = or(...lockable.map(held));
  const lowestHeld = (b: string): Guard => and(held(b), ...lockable.slice(0, lockable.indexOf(b)).map((x) => not(held(x))));
  /** OCT x pressed with the other OCT held and HOME not: the help sheet (panel_edges, D-245), not the layout */
  const pair = (x: string): Guard => {
    const o = x === 'OCT-' ? 'OCT+' : 'OCT-';
    return has(o) ? and(downS(o), has('HOME') ? upS('HOME') : TRUE) : FALSE;
  };
  const alone = (b: string): Guard => and(...B.filter((x) => x !== b).map(upS), lockable.length ? 'lock:none' : TRUE);
  const hasLayer = (b: string): Guard => `#hasLayer:${b}`;
  /** the buttons used at their layer's moment even after a combination (BF_EDGES_RING, D-1948, D-2016): REC on the SEQ
   *  page (`sem.recMoment`), GLO on every page but the menu (`sem.gloTaps`: where a tap goes back) */
  const MOMENT: Record<string, Guard> = { REC: '#sem.recMoment', GLO: '!#sem.gloTaps' };
  const timed = layered.filter((b) => b in MOMENT);
  const momentUsed = (b: string): Transition[] => timed.includes(b)
    ? [{ on: 'always', from: ['down'], if: and(`layer:blockedRipe.${b}`, noHelp, MOMENT[b]), to: 'down.used' }] : [];
  const marks = (b: string, e: string): Guard => `#marks:${b}@${e}`;
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;

  const events = [
    ...B.flatMap((b) => [`press ${b}`, `release ${b}`]),
    ...a.keys.flatMap((k) => [`down ${k.id}`, `up ${k.id}`]),
    ...a.knobs.map((k) => `turn ${k}`),
  ];

  // ---- the buttons (their held set is part of the state)
  const button = (b: string): Region => {
    const f = FLAG[b];
    const always = ALWAYS_FRESH.includes(b);
    const usedBy = (from: string[], to: string): Transition[] => events.filter((e) => e !== `press ${b}` && e !== `release ${b}`)
      .map((e) => ({ on: e, from, if: marks(b, e), to }));
    const unlock: Transition[] = lockable.includes(b) && has('HOME')
      ? [{ on: 'press HOME', from: ['down.used'], if: and(`lock:${b}`, fires('edges.unlock', 'press HOME')), to: 'down' }]   // bind_fresh
      : [];
    const layerShown: Transition[] = layered.includes(b)
      ? [{ on: 'after hl600', from: ['down'], if: and(`layer:wait.${b}`, noHelp, hasLayer(b)), to: 'down.used' }]   // its layer showed
      : [];
    const tapUnlock = lockable.includes(b) ? `lock:${b}` : FALSE;   // its locked layer tapped closed: that press is no job
    if (f === 'none') return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'down'], initial: 'up',
      on: [{ on: `press ${b}`, from: ['up'], to: 'down' }, { on: `release ${b}`, to: 'up' }],
    };
    if (f === 'release') return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.used'], initial: 'up',
      on: [
        { on: `press ${b}`, from: ['up'], if: or(tapUnlock, marks(b, `press ${b}`)), to: 'down.used' },
        { on: `press ${b}`, from: ['up'], if: not(or(tapUnlock, marks(b, `press ${b}`))), to: 'down' },
        { on: `release ${b}`, to: 'up' },     // (its release row `fresh`; under a card panel_release_quiet)
        ...usedBy(['down'], 'down.used'), ...unlock, ...layerShown,
        // REC held alone past its moment on the SEQ page is used, its layer shown or not (BF_EDGES_RING, D-1948)
        ...momentUsed(b),
      ],
    };
    if (f === 'oct') {
      const o = b === 'OCT-' ? 'OCT+' : 'OCT-';
      const pairs = has(o) ? downS(o) : FALSE;
      // held HL_VIEW_MS from its press (oct_t0, a card up or not): used, its release no octave (D-2016); the buttons'
      // table marks it, so under a card once the card closes (ripe)
      return {
        id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.ripe', 'down.used'], initial: 'up',
        timers: [{ id: `hold${b}`, ms: 600, states: ['down'] }],
        on: [
          { on: `press ${b}`, from: ['up'], if: or(pairs, marks(b, `press ${b}`)), to: 'down.used' },   // the pair: both used
          { on: `press ${b}`, from: ['up'], if: not(or(pairs, marks(b, `press ${b}`))), to: 'down' },
          ...(has(o) ? [{ on: `press ${o}`, from: ['down', 'down.ripe'], to: 'down.used' }] : []),
          { on: `release ${b}`, to: 'up' },
          ...usedBy(['down', 'down.ripe'], 'down.used').filter((t) => t.on !== `press ${o}`),
          { on: `after hold${b}`, from: ['down'], if: noHelp, to: 'down.used' },
          { on: `after hold${b}`, from: ['down'], if: helpUp, to: 'down.ripe' },
          { on: 'always', from: ['down.ripe'], if: noHelp, to: 'down.used' },
        ],
      };
    }
    // press: fresh at its press where the layout sees it (bind_fresh); under a card the mark stays (HOME: help_edges
    // makes it fresh), its release keeps it
    const seen = fires('edges.fresh', `press ${b}`);
    const used = or(tapUnlock, marks(b, `press ${b}`));
    if (always) return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.used'], initial: 'up',
      on: [
        { on: `press ${b}`, from: ['up'], if: used, to: 'down.used' },
        { on: `press ${b}`, from: ['up'], if: not(used), to: 'down' },
        { on: `release ${b}`, to: 'up' },
        ...usedBy(['down'], 'down.used'), ...layerShown,
      ],
    };
    return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'up.used', 'down', 'down.used'], initial: 'up',
      on: [
        { on: `press ${b}`, from: ['up', 'up.used'], if: used, to: 'down.used' },
        { on: `press ${b}`, from: ['up', 'up.used'], if: and(not(used), b === 'HOME' ? or(seen, helpUp) : seen), to: 'down' },
        { on: `press ${b}`, from: ['up'], if: and(not(used), not(b === 'HOME' ? or(seen, helpUp) : seen)), to: 'down' },
        { on: `press ${b}`, from: ['up.used'], if: and(not(used), not(b === 'HOME' ? or(seen, helpUp) : seen)), to: 'down.used' },
        { on: `release ${b}`, from: ['down'], to: 'up' },
        { on: `release ${b}`, from: ['down.used'], to: 'up.used' },
        ...usedBy(['down'], 'down.used'), ...unlock, ...layerShown, ...momentUsed(b),
        ...(lockable.includes(b) && has('HOME') ? [{ on: 'press HOME', from: ['up.used'], if: and(`lock:${b}`, fires('edges.unlock', 'press HOME')), to: 'up' }] : []),
      ],
    };
  };
  const key = (k: { id: string; keyClass: 'white' | 'black' }): Region => ({
    id: k.id, control: 'key', keyClass: k.keyClass, owner: 'machine', states: ['up', 'down'], initial: 'up',
    on: [{ on: `down ${k.id}`, to: 'down' }, { on: `up ${k.id}`, to: 'up' }],
  });

  // ---- the cards (help_edges): the help sheet (the OCT pair, D-245; HOME closes it); SAVE CHANGES? (a patch change,
  // edited, ASK TO SAVE on: SAVE saves and goes on, REC goes on, HOME cancels); the quick start (the boot's, D-247: HOME
  // closes it, HOME + SAVE turns it off for good, the pair opens the sheet in its place, any other button or a knob
  // closes it and then does its job). Under every card PLAY starts and stops
  const patch = fires('knobs.patch', 'turn PRESET');
  const quickKeeps = (b: string) => b === 'OCT-' || b === 'OCT+' || b === 'HOME' || b === 'SAVE';
  const HELP: Region = {
    id: 'help', owner: 'machine', states: ['closed', 'sheet', 'ask', 'quick'], initial: 'closed',
    on: [
      ...(['OCT-', 'OCT+'] as const).filter(has).map((o): Transition => ({ on: `press ${o}`, from: ['closed', 'quick'], if: pair(o), to: 'sheet', do: ['help_open'] })),
      ...(has('HOME') ? [
        { on: 'release HOME', from: ['sheet', 'quick'], if: 'HOME:down', to: 'closed', do: ['help_close'] },
        { on: 'release HOME', from: ['ask'], if: 'HOME:down', to: 'closed', do: ['ask_cancel'] },
      ] : []),
      ...(has('REC') ? [{ on: 'press REC', from: ['ask'], if: '!lock:REC', exit: 'new patch', do: ['patch_discard'] }] : []),
      // (a palette key tapped, the patch edited: SAVE CHANGES? first, S8's `slice.asks`)
      ...a.keys.filter((k) => k.keyClass === 'black').map((k): Transition => ({ on: `up ${k.id}`, from: ['closed'], if: `#slice.asks@up ${k.id}`, to: 'ask', do: ['ask_save'] })),
      ...(has('SAVE') ? [
        { on: 'press SAVE', from: ['ask'], if: '!lock:SAVE', exit: 'new patch', do: ['patch_save'] },
        ...(has('HOME') ? [{ on: 'press SAVE', from: ['quick'], if: and('!lock:SAVE', downS('HOME')), to: 'closed', do: ['quick_off'] }] : []),
      ] : []),
      ...B.filter((b) => !quickKeeps(b)).map((b): Transition => ({ on: `press ${b}`, from: ['quick'], if: lockable.includes(b) ? `!lock:${b}` : undefined, to: 'closed', do: ['quick_close'] })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: ['quick'], if: n === 'PRESET' ? not(patch) : undefined, to: 'closed', do: ['quick_close'] })),
      ...(a.knobs.includes('PRESET') ? [
        // (sandbox mode, S8: no patch change, the editor's Live holds it: preset_step waits)
        { on: 'turn PRESET', from: ['closed', 'quick'], if: and(patch, '@edited', '$askToSave', '!#cond.sb'), to: 'ask', do: ['ask_save'] },
        { on: 'turn PRESET', from: ['closed', 'quick'], if: and(patch, '@edited', '!$askToSave', '!#cond.sb'), exit: 'new patch', do: ['patch_discard'] },
        { on: 'turn PRESET', from: ['closed', 'quick'], if: and(patch, '!@edited', '!#cond.sb'), exit: 'new patch', do: ['patch_new'] },
      ] : []),
    ],
  };

  // ---- the transport (play_toggle): PLAY tapped (BF_EDGES_PLAY; under a card help_edges)
  /** the events that stop a running transport, and when: PLAY tapped, or let go under a card; GLO's ONCE (K4 right on
   *  GLO's second four). The fill and a take end with a stop too (`sem.stops@<event>`) */
  const STOPS: [string, Guard][] = [
    ...(has('PLAY') ? [['release PLAY', or(fires('edges.play', 'release PLAY'), and(helpUp, 'PLAY:down', lockable.includes('PLAY') ? '!lock:PLAY' : TRUE))] as [string, Guard]] : []),
    ...(a.knobs.includes('K4') ? [['turn K4', and(fires('knobs.layer_knobs', 'turn K4'), 'layPg:p1')] as [string, Guard]] : []),
  ];
  const TRANSPORT: Region = {
    id: 'transport', owner: 'machine', states: ['stopped', 'running'], initial: 'stopped',
    on: [
      // (REC tapped where a take starts the transport: SONG's take, `sem.recStarts`)
      ...(has('REC') ? [{ on: 'release REC', from: ['stopped'], if: '#sem.recStarts', to: 'running' }] : []),
      ...(has('PLAY') ? [
      { on: 'release PLAY', from: ['stopped'], if: fires('edges.play', 'release PLAY'), to: 'running' },
      { on: 'release PLAY', from: ['running'], if: fires('edges.play', 'release PLAY'), to: 'stopped' },
      { on: 'release PLAY', from: ['stopped'], if: and(helpUp, 'PLAY:down', lockable.includes('PLAY') ? '!lock:PLAY' : TRUE), to: 'running', do: ['play_toggle'] },
      { on: 'release PLAY', from: ['running'], if: and(helpUp, 'PLAY:down', lockable.includes('PLAY') ? '!lock:PLAY' : TRUE), to: 'stopped', do: ['play_toggle'] },
      ] : []),
      // (GLO's layer turned to its second four: K4 right is ONCE, play_once_press. Running, it stops; stopped, one bar
      // counted in and the pattern or song played once, which the chart does not follow. The patch has a Steps track)
      ...(a.knobs.includes('K4') ? [
        { on: 'turn K4', from: ['running'], if: and(fires('knobs.layer_knobs', 'turn K4'), 'layPg:p1'), to: 'stopped' },
        // (no Steps track, a page's `sem.noSteps`: NO STEPS, nothing plays)
        { on: 'turn K4', from: ['stopped'], if: and(fires('knobs.layer_knobs', 'turn K4'), 'layPg:p1', '!#sem.noSteps'), exit: 'play once' },
      ] : []),
    ],
  };

  // ---- ARP's fill on the sequencer's pages (BF_EDGES_ARP_FILL / ARP_HOLD, seq_fill): held, a fill; let go within
  // HL_VIEW_MS, to the end of the pass (latched); held longer, it ends. A latched fill waits while the transport is stopped
  // (latched), then plays (latched.run) to the end of the running pattern's pass (`after fillPass`: where in the pass it
  // began is the playhead's, so the chart takes the longest, one pass of 16 steps at 120 BPM), or a stop ends it (#1903,
  // #2081). A press that answered the page's question (`sem.arpAnswers`: S1's clear cancelled, clear_took_arp) starts none
  // (F10, #2027)
  const FILL: Region = {
    id: 'fill', owner: 'machine', states: ['off', 'tap', 'hold', 'latched', 'latched.run'], initial: 'off',
    timers: [{ id: 'fill600', ms: 600, states: ['tap'] }, { id: 'fillPass', ms: 2000, states: ['latched.run'] }],
    on: has('ARP') ? [
      { on: 'always', from: ['latched'], if: 'transport:running', to: 'latched.run' },
      { on: 'always', from: ['latched.run'], if: 'transport:stopped', to: 'off' },
      { on: 'after fillPass', from: ['latched.run'], to: 'off' },
      { on: 'press ARP', if: and(fires('edges.arp_fill', 'press ARP'), '!#sem.arpAnswers'), to: 'tap' },
      { on: 'after fill600', from: ['tap'], to: 'hold' },
      { on: 'release ARP', from: ['tap'], if: '#reaches:edges.arp_hold@release ARP', to: 'latched' },
      { on: 'release ARP', from: ['hold'], if: '#reaches:edges.arp_hold@release ARP', to: 'off' },
      // (let go under a card: ended, as CLASSIC's FX FILL is, panel_release_quiet; F6, #2014)
      { on: 'release ARP', from: ['tap', 'hold', 'latched', 'latched.run'], if: helpUp, to: 'off' },
    ] : [],
  };

  // ---- GLO (panel_button_set, BF_EDGES_GLO_HOLD): its press times it (glo_t0, where the layout sees it); held 2 s it does
  // an armed row (none armed here: it only spends the press); let go after a tap, not used, the menu opens. Let go with
  // its layer locked open (a masked release, panel_edges) the press is spent (F8, #2017)
  const gloSeen = (e: string) => `#reaches:edges.patch_buttons@${e}`;
  const GLO: Region = {
    id: 'glo', owner: 'machine', states: ['idle', 'down', 'ripe', 'spent'], initial: 'idle',
    timers: [{ id: 'glo2s', ms: 2000, states: ['down'] }],
    on: has('GLO') ? [
      { on: 'press GLO', from: ['idle'], if: gloSeen('press GLO'), to: 'down' },
      ...(lockable.includes('GLO') ? [{ on: 'release GLO', from: ['down', 'ripe', 'spent'], if: 'lock:GLO', to: 'idle' }] : []),
      { on: 'after glo2s', from: ['down'], if: noHelp, to: 'spent' },
      { on: 'after glo2s', from: ['down'], if: helpUp, to: 'ripe' },
      { on: 'always', from: ['ripe'], if: noHelp, to: 'spent' },
      { on: 'release GLO', from: ['down'], if: and(gloSeen('release GLO'), 'GLO:down', '!#sem.gloTaps'), to: 'idle', exit: { slice: 'S7', entry: 'menu' }, do: ['menu_open'] },
      // (in the menu a tap goes back: screen_back, S7's way out)
      { on: 'release GLO', from: ['down'], if: and(gloSeen('release GLO'), 'GLO:down', '#sem.gloTaps'), to: 'idle' },
      { on: 'release GLO', from: ['down'], if: and(gloSeen('release GLO'), 'GLO:down.used'), to: 'idle' },
      { on: 'release GLO', from: ['ripe', 'spent'], if: gloSeen('release GLO'), to: 'idle' },
      { on: 'release GLO', from: ['down', 'ripe', 'spent'], if: and(helpUp, '!lock:GLO'), to: 'idle' },   // (panel_release_quiet)
    ] : [],
  };

  // ---- the GLO and EDIT layers' page (g1s.lay_pg): ALGO with GLO or EDIT held, their other four; a layer button pressed
  // alone, back to the first
  const LAYPG: Region = {
    id: 'layPg', owner: 'machine', states: ['p0', 'p1'], initial: 'p0',
    on: [
      ...(a.knobs.includes('ALGO') ? [{ on: 'turn ALGO', from: ['p0'], if: fires('knobs.lay_page', 'turn ALGO'), to: 'p1' }] : []),
      ...HL_ORDER.filter(has).map((b): Transition => ({ on: `press ${b}`, from: ['p1'], if: alone(b), to: 'p0' })),
    ],
  };

  // ---- a layer locked open (BF_EDGES_LOCK / UNLOCK; its own tap: lay_unlock)
  const LOCK: Region = {
    id: 'lock', owner: 'machine', states: ['none', ...lockable], initial: 'none', latch: true,
    on: has('HOME') ? [
      ...lockable.map((b): Transition => ({ on: 'press HOME', from: ['none'], if: and(fires('edges.lock', 'press HOME'), lowestHeld(b)), to: b })),
      { on: 'press HOME', from: lockable, if: fires('edges.unlock', 'press HOME'), to: 'none' },
      ...lockable.map((b): Transition => ({ on: `press ${b}`, from: [b], to: 'none', do: ['layer_unlock'] })),
    ] : [],
  };

  // ---- OCT under a held verb: its keys' next things, verb_pg 0..3 (D-1919); back to 0 once no verb is held
  const pk = (o: string) => fires('edges.page_keys', `press ${o}`);
  const VERB: Region = {
    id: 'verb', owner: 'machine', states: ['p0', 'p1', 'p2', 'p3'], initial: 'p0',
    on: [
      ...(has('OCT+') ? [['p0', 'p1'], ['p1', 'p2'], ['p2', 'p3']].map(([f, t]): Transition => ({ on: 'press OCT+', from: [f], if: pk('OCT+'), to: t })) : []),
      ...(has('OCT-') ? [['p1', 'p0'], ['p2', 'p1'], ['p3', 'p2']].map(([f, t]): Transition => ({ on: 'press OCT-', from: [f], if: pk('OCT-'), to: t })) : []),
      { on: 'always', from: ['p1', 'p2', 'p3'], if: not(verbHeld), to: 'p0' },
      // a locked verb's layer closed by its own tap: let go for that pass (lay_unlock), its keys back on their first page
      ...PAGERS.filter((b) => lockable.includes(b)).map((b): Transition => ({ on: `press ${b}`, from: ['p1', 'p2', 'p3'],
        if: and(`lock:${b}`, ...PAGERS.filter((v) => v !== b && has(v)).map(upS)), to: 'p0' })),
    ],
  };

  // ---- the held layers' moment (held_ui.c hl_press / hl_combo / hl_poll): a layer button pressed alone is the candidate;
  // held alone HL_VIEW_MS with no combination first, its layer shows and its release does nothing. Under a card the
  // moment waits (ripe). REC's and GLO's: used at that moment even after a combination, where MOMENT says (blocked:
  // BF_EDGES_RING)
  const others = layered.filter((b) => !timed.includes(b));
  const all4 = (b: string) => [`wait.${b}`, `ripe.${b}`, `blocked.${b}`, `blockedRipe.${b}`];
  const homeLocks = has('HOME') ? and(noHelp, or('!lock:none', lockedHeld)) : FALSE;
  const LAYER: Region = {
    id: 'layer', owner: 'machine', initial: 'none',
    states: ['none', ...layered.map((b) => `wait.${b}`), ...layered.map((b) => `ripe.${b}`), ...timed.flatMap((b) => [`blocked.${b}`, `blockedRipe.${b}`])],
    timers: [{ id: 'hl600', ms: 600, states: [...layered.map((b) => `wait.${b}`), ...timed.map((b) => `blocked.${b}`)] }],
    on: [
      ...layered.map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: `wait.${b}` })),
      ...HL_ORDER.filter((b) => has(b) && !layered.includes(b)).map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: 'none' })),
      // a combination: another button (OCT under a verb is paging), a key (not for ENV), a knob; HOME locking or unlocking
      // a layer closes the candidate instead (hl_lock / lay_unlock)
      ...B.flatMap((y): Transition[] => layered.filter((b) => b !== y).flatMap((b): Transition[] => {
        if ((y === 'OCT-' || y === 'OCT+') && PAGERS.includes(b)) return [];
        const g = y === 'HOME' ? not(homeLocks) : undefined;
        return timed.includes(b)
          ? [{ on: `press ${y}`, from: [`wait.${b}`], if: g, to: `blocked.${b}` }, { on: `press ${y}`, from: [`ripe.${b}`], if: g, to: `blockedRipe.${b}` }]
          : [{ on: `press ${y}`, from: [`wait.${b}`, `ripe.${b}`], if: g, to: 'none' }];
      })),
      ...(has('HOME') ? [{ on: 'press HOME', from: [...others.filter((b) => b !== 'HOME').map((b) => `wait.${b}`), ...timed.flatMap(all4)], if: homeLocks, to: 'none' }] : []),
      ...a.keys.flatMap((k): Transition[] => [
        { on: `down ${k.id}`, from: others.filter((b) => b !== 'ENV').flatMap((b) => [`wait.${b}`, `ripe.${b}`]), to: 'none' },
        ...timed.flatMap((b): Transition[] => [{ on: `down ${k.id}`, from: [`wait.${b}`], to: `blocked.${b}` }, { on: `down ${k.id}`, from: [`ripe.${b}`], to: `blockedRipe.${b}` }]),
      ]),
      ...a.knobs.flatMap((n): Transition[] => [
        { on: `turn ${n}`, from: others.flatMap((b) => [`wait.${b}`, `ripe.${b}`]), if: open(`turn ${n}`), to: 'none' },
        ...timed.map((b): Transition => ({ on: `turn ${n}`, from: [`wait.${b}`], if: open(`turn ${n}`), to: `blocked.${b}` })),
      ]),
      ...layered.map((b): Transition => ({ on: `release ${b}`, from: timed.includes(b) ? all4(b) : [`wait.${b}`, `ripe.${b}`], to: 'none' })),
      ...layered.flatMap((b): Transition[] => [
        { on: 'after hl600', from: [`wait.${b}`], if: and(noHelp, hasLayer(b)), to: 'none', do: ['layer_shown'] },
        { on: 'after hl600', from: [`wait.${b}`], if: helpUp, to: `ripe.${b}` },
        { on: 'after hl600', from: [`wait.${b}`], if: and(noHelp, not(hasLayer(b))), to: timed.includes(b) ? `blockedRipe.${b}` : 'none' },
      ]),
      ...timed.flatMap((b): Transition[] => [
        { on: 'after hl600', from: [`blocked.${b}`], to: `blockedRipe.${b}` },
        { on: 'always', from: [`blockedRipe.${b}`], if: and(noHelp, MOMENT[b]), to: 'none' },
      ]),
    ],
  };

  // ---- the hold ring (ring_start / ring_poll, D-1916): REC + black key n on a page whose keys arm (arm_ring) starts it;
  // its question after RING_ASK_MS, the clear at RING_MS; REC or the key let go first stops it. Under a card it stands
  // still (ring_card, #2003)
  const blacks = a.keys.filter((k) => k.keyClass === 'black').map((k) => k.id);
  const RING: Region = {
    id: 'ring', owner: 'machine', initial: 'idle',
    states: ['idle', ...blacks.flatMap((k) => [`arming.${k}`, `asking.${k}`])],
    timers: [
      { id: 'ringAsk', ms: 600, states: blacks.map((k) => `arming.${k}`), paused: helpUp },
      { id: 'ringFull', ms: 1400, states: blacks.map((k) => `asking.${k}`), paused: helpUp },
    ],
    on: has('REC') ? [
      ...blacks.map((k): Transition => ({ on: `down ${k}`, from: ['idle'], if: fires('keys.arm_ring', `down ${k}`), to: `arming.${k}` })),
      ...blacks.map((k): Transition => ({ on: 'after ringAsk', from: [`arming.${k}`], to: `asking.${k}`, do: ['ring_ask'] })),
      ...blacks.map((k): Transition => ({ on: 'after ringFull', from: [`asking.${k}`], to: 'idle', do: ['ring_clear'] })),
      ...blacks.map((k): Transition => ({ on: `up ${k}`, from: [`arming.${k}`, `asking.${k}`], to: 'idle', do: ['ring_stop'] })),
      { on: 'release REC', from: blacks.flatMap((k) => [`arming.${k}`, `asking.${k}`]), if: '!lock:REC', to: 'idle', do: ['ring_stop'] },
      // REC's locked layer closed: REC no longer held unless it is down, the ring stops
      { on: 'press REC', from: blacks.flatMap((k) => [`arming.${k}`, `asking.${k}`]), if: 'lock:REC', to: 'idle', do: ['ring_stop'] },
      ...(has('HOME') ? [{ on: 'press HOME', from: blacks.flatMap((k) => [`arming.${k}`, `asking.${k}`]), if: and(noHelp, 'lock:REC', 'REC:up'), to: 'idle', do: ['ring_stop'] }] : []),
    ] : [],
  };

  // ---- learn mode (D-939, midi_learn.c): entered from the menu's LEARN row (S7) on a device page or TRACKS, it outlives the
  // page: waiting for a knob (K1..K4 turned there pick their row, learn_knob: `slice.takes@turn K`), then for a MIDI control
  // (the row picked takes MIDI: the page's `sem.learnRow`, else it still waits for a knob). HOME's release ends it (learn_end) instead of
  // its own job; LEARN_MS without a step ends it too, longer than any path here
  const LEARN: Region = {
    id: 'learn', owner: 'machine', states: ['off', 'knob', 'midi'], initial: 'off',
    on: !learn ? [] : [
      ...(has('HOME') ? [{ on: 'release HOME', from: ['knob', 'midi'], if: fires('edges.learn_end', 'release HOME'), to: 'off' }] : []),
      ...a.knobs.filter((n) => /^K[1-4]$/.test(n)).flatMap((n): Transition[] => [
        { on: `turn ${n}`, from: ['knob'], if: and(`#slice.takes@turn ${n}`, '#sem.learnRow'), to: 'midi', do: ['learn_row'] },
        { on: `turn ${n}`, from: ['knob'], if: and(`#slice.takes@turn ${n}`, '!#sem.learnRow'), do: ['learn_row'] },
      ]),
    ],
  };

  // ---- a key's note: no row took it and no page took it (panel_key after bind_keys)
  const NOTES: Region = {
    id: 'notes', owner: 'machine', states: ['-'], initial: '-', multi: true,
    on: a.keys.map((k): Transition => ({ on: `down ${k.id}`, if: and(not(`#taken@down ${k.id}`), not(`#slice.keys@down ${k.id}`)), do: ['note'] })),
  };

  /** how an event reaches the tables (panel_edges, panel_encoders, panel_key) */
  const runs = (t: string, e: string): Guard => {
    if (t === 'keys') return TRUE;
    const [v, b] = e.split(' ');
    return v === 'press' && (b === 'OCT-' || b === 'OCT+') ? and(open(e), not(pair(b))) : open(e);
  };
  const there = (t: string, e: string): Guard => {
    if (t === 'knobs') return `!#slice.takes@${e}`;                 // (a page took the turn first: learn mode's knobs)
    if (t !== 'edges') return TRUE;
    const [v, b] = e.split(' ');
    // (a page that takes the button's edges before the table: sandbox mode's, which go out as MIDI, S8)
    if (lockable.includes(b)) return and(`!lock:${b}`, `!#slice.masks@${e}`);   // a locked button's edges are masked
    if (v === 'release' && FLAG[b] === 'oct') return and(`${b}:down`, `!#slice.masks@${e}`);   // OCT's release only when nothing used it
    return `!#slice.masks@${e}`;
  };

  /** the conditions the machine answers (BI_*); a slice's state answers the rest (`cond.*` defs) */
  const conds: Record<string, Guard> = {
    help: helpUp, locked: lockable.length ? '!lock:none' : FALSE, layer_held: lockable.length ? and('lock:none', lockedHeld) : FALSE,
    paged: '!verb:p0', verb_held: verbHeld, live_keys: and(noHelp, '!#cond.sb'), rec_white: and(noHelp, '!#cond.sb', has('SEQ') ? not(held('SEQ')) : TRUE),
    learning: learn ? '!learn:off' : FALSE, fill: has('ARP') ? '!fill:off' : FALSE,
    browser: FALSE, erase: FALSE, seq_rec: FALSE, lock_page: FALSE, drum_banks: FALSE,
    // (a key alone: no button held, a locked layer's counting, and no card; SONG's keys, D-1982)
    keys_free: and(...B.map((b) => not(held(b))), noHelp, '!#cond.sb'),
  };

  const effects: Effect[] = [
    { id: 'help_open', kind: 'job', doc: 'the help sheet' }, { id: 'help_close', kind: 'job' },
    { id: 'ask_cancel', kind: 'job' }, { id: 'ask_save', kind: 'side', doc: 'SAVE CHANGES? (help_on = HELP_ASK)' },
    { id: 'patch_new', kind: 'side' },
    { id: 'patch_discard', kind: 'side', destructive: { confirm: 'help:ask', card: 'save-changes' }, doc: 'another patch, the edits lost' },
    { id: 'layer_unlock', kind: 'job', doc: "a locked layer closed by its own button's tap" }, { id: 'layer_shown', kind: 'side' },
    { id: 'ring_ask', kind: 'side', doc: 'CLEAR Pn OF name? and the red line' },
    { id: 'ring_clear', kind: 'job', destructive: { confirm: `ring:${blacks.map((k) => `asking.${k}`).join('|') || 'idle'}` }, doc: "track n's pattern cleared" },
    { id: 'ring_stop', kind: 'side' },
    { id: 'note', kind: 'job', doc: 'a note' },
    { id: 'quick_close', kind: 'side', doc: 'the quick start closes (the press or turn then does its job)' },
    { id: 'quick_off', kind: 'job', doc: 'HOME + SAVE: the quick start off for good' },
    { id: 'patch_save', kind: 'job', doc: 'SAVE CHANGES? answered SAVE: saved, then the next patch' },
    { id: 'play_toggle', kind: 'job', doc: 'PLAY under a card: the transport starts or stops' },
    { id: 'menu_open', kind: 'job', doc: 'GLO tapped: the menu' },
    ...(learn ? [{ id: 'learn_row', kind: 'job' as const, doc: 'learn mode: the row the knob turns waits for a MIDI control' }] : []),
  ];

  // rest: nothing held or pending; a locked layer, a latched fill, the transport running are modes, not pending
  const quiet = and(...B.map(upS), ...a.keys.map((k) => `${k.id}:up`), 'ring:idle', 'layer:none', 'glo:idle', 'fill:off|latched|latched.run',
    lockable.length ? or('verb:p0', '!lock:none') : 'verb:p0');
  const regions = [...B.map(button), ...a.keys.map(key), HELP, TRANSPORT, FILL, GLO, LAYPG, LOCK, VERB, LAYER, RING, ...(learn ? [LEARN] : []), NOTES];

  const context = (page: Context['page'], cond: Context['cond'], exits: Context['exits']): Context => ({
    page, cond, buttons: B, keys: a.keys, knobs: a.knobs, held, fresh, runs: runs as Context['runs'], there: there as Context['there'],
    fires: MODERN_FIRES(lockable, PAGERS.filter(has), held, lowestHeld), exits,
  });
  // SAVE CHANGES? answered: REC's press is used (ask_answer: rec_held_used); HOME held + PRESET there is no cancel at
  // HOME's release (panel_encoders: home_turned); the quick start turned off (HOME + SAVE): HOME's release does nothing
  const defs: Record<string, Guard> = { 'marks:REC@press REC': 'help:ask', 'marks:HOME@turn PRESET': 'help:ask',
    ...(has('SAVE') && has('HOME') ? { 'marks:HOME@press SAVE': and('help:quick', '!lock:SAVE') } : {}),
    ...Object.fromEntries(STOPS.map(([e, g]) => [`sem.stops@${e}`, and('transport:running', g)])) };
  return { regions, effects, conds, defs, quiet, context, held, fresh, noHelp, open, helpUp, verbHeld, pair, lockable, upS, downS };
}
