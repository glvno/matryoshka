// SPDX-License-Identifier: GPL-3.0-only
// MODERN's machine: what every slice shares (D-1964, the rebuild's step 2). The controls (each button's held / used
// state, the keys), the held layers' moment (held_ui.c), a layer locked open (HOME), the verbs' page of keys (OCT under a
// held verb), the cards (the help sheet; SAVE CHANGES?), and how an event
// reaches the binding tables (bindings.ts Context). Its rules read the rows' work through the translator's named guards
// (#fires, #marks, #taken) and a slice's through the defs a slice contributes (compose.ts: `sem.*`, `cond.*`,
// `hasLayer:*`, `slice.keys@*`; a def no slice gives is false).
import { and, FALSE, not, or, TRUE, type Context } from '../bindings.ts';
import type { Effect, Guard, Region, Transition } from '../format.ts';
import { TRACK_BUTTON } from '../../controls.ts';
import { MODERN_FIRES } from './fires.ts';

/** the controls a chart has (a slice's chart may have fewer: the hands' combinations grow with them) */
export interface Alphabet { buttons: string[]; keys: { id: string; keyClass: 'white' | 'black' }[]; knobs: string[] }

/** The layer buttons in HL order: lay_held takes the lowest lockable one. Neither HOME nor LFO can latch. */
export const HL_ORDER = ['SEQ', 'PLAY', 'HOME', 'ENV', 'REC', 'SEL', 'FX', 'SAVE', 'GLO', 'EDIT', 'LFO'];
/** OCT under one turns its keys' page. FX numbers devices only on DEVICE. */
export const PAGERS = ['SEQ', 'SEL', 'PLAY', 'REC', 'SAVE', 'FX'];
/** how a button's used mark works: reset at its release (SEQ, REC: their release rows `fresh`), at its press (bind_fresh
 *  rows; the mark outlives the release), OCT's oct_used (cleared at a press), or none the layout reads */
/** HOME, PLAY and ARP start each gesture with a new mark (ARP refused: already used). */
const ALWAYS_FRESH = ['HOME', 'PLAY', 'ARP'];
export const FLAG: Record<string, 'release' | 'press' | 'oct' | 'none'> = {
  SEQ: 'release', REC: 'release', HOME: 'press', ENV: 'press', PLAY: 'press', SAVE: 'press', GLO: 'press',
  'OCT-': 'oct', 'OCT+': 'oct', SEL: 'none', FX: 'press', LFO: 'press', EDIT: 'none', ARP: 'press',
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
  const lockable = HL_ORDER.filter((b) => b !== 'HOME' && b !== 'LFO' && has(b));
  // HOME uses its tap timer for the instrument header on STEPS, not a generic held layer.
  const layered = HL_ORDER.filter((b) => b !== 'HOME' && has(b) && FLAG[b] !== 'none');
  const downS = (b: string) => FLAG[b] === 'none' ? `${b}:down` : `${b}:down|down.used`;
  const upS = (b: string) => FLAG[b] === 'press' && !ALWAYS_FRESH.includes(b) ? `${b}:up|up.used` : `${b}:up`;
  const performance: Guard = has('ARP') ? 'perf:held' : FALSE;
  const fillHeld: Guard = has('PLAY') && has('FX') ? 'fill:held' : FALSE;
  const inactive = (b: string): Guard => not(downS(b));   // up, or physically down but masked by ARP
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
  const pager = (b: string) => b === 'FX' ? and(held(b), '#sem.fxPager') : held(b);
  const verbHeld = or(...PAGERS.filter(has).map(pager));
  const canLock = (b: string) => b === 'FX' ? and(held(b), not(fillHeld)) : held(b);
  const lockedHeld = or(...lockable.map(canLock));
  const lowestHeld = (b: string): Guard => and(canLock(b), ...lockable.slice(0, lockable.indexOf(b)).map((x) => not(canLock(x))));
  /** OCT x pressed with the other OCT held and HOME not: the help sheet (panel_edges, D-245), not the layout */
  const pair = (x: string): Guard => {
    const o = x === 'OCT-' ? 'OCT+' : 'OCT-';
    return has(o) ? and(downS(o), has('HOME') ? inactive('HOME') : TRUE) : FALSE;
  };
  const alone = (b: string, accent = false): Guard => and(...B.filter((x) => x !== b && !(accent && x === 'FX')).map(inactive),
    lockable.length ? (accent && has('FX') ? 'lock:none|FX' : 'lock:none') : TRUE);
  const hasLayer = (b: string): Guard => `#hasLayer:${b}`;
  const marks = (b: string, e: string): Guard => `#marks:${b}@${e}`;
  const fires = (f: string, e: string): Guard => `#fires:${f}@${e}`;

  const events = [
    ...B.flatMap((b) => [`press ${b}`, `release ${b}`]),
    ...a.keys.flatMap((k) => [`down ${k.id}`, `up ${k.id}`]),
    ...a.knobs.map((k) => `turn ${k}`),
  ];

  // ---- the buttons (their held set is part of the state). The tap rule (D-2041, panel.c tap_use): a button's own job on
  // its release only after a tap. Anything else pressed, a key pressed or a knob turned while it is down uses it, under a
  // card too, and so does a hold of 0.6 s (the moment a held layer shows, shown or not: its timer, from its press; only
  // the control pressed last can be unused, so the firmware's one time since the last press is the same)
  const button = (b: string): Region => {
    const f = FLAG[b];
    const always = ALWAYS_FRESH.includes(b);
    const usedBy = (from: string[], to: string): Transition[] => events.filter((e) => e !== `press ${b}` && e !== `release ${b}`)
      .map((e) => (/^(press|down|turn) /.test(e) ? { on: e, from, to } : { on: e, from, if: marks(b, e), to }));
    const timers = [{ id: `tap${b}`, ms: 600, states: ['down'] }];
    const held600: Transition = { on: `after tap${b}`, from: ['down'], to: 'down.used' };
    const tapUnlock = lockable.includes(b) ? `lock:${b}` : FALSE;   // its locked layer tapped closed: that press is no job
    if (f === 'none') return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'down'], initial: 'up',
      on: [{ on: `press ${b}`, from: ['up'], to: 'down' }, { on: `release ${b}`, to: 'up' }],
    };
    if (f === 'release') return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.used'], initial: 'up', timers,
      on: [
        { on: `press ${b}`, from: ['up'], if: or(tapUnlock, marks(b, `press ${b}`)), to: 'down.used' },
        { on: `press ${b}`, from: ['up'], if: not(or(tapUnlock, marks(b, `press ${b}`))), to: 'down' },
        { on: `release ${b}`, to: 'up' },     // (its release row `fresh`; under a card panel_release_quiet; else panel_status)
        ...usedBy(['down'], 'down.used'), held600,
      ],
    };
    if (f === 'oct') {
      const o = b === 'OCT-' ? 'OCT+' : 'OCT-';
      const pairs = has(o) ? downS(o) : FALSE;
      return {
        id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.used'], initial: 'up', timers,
        on: [
          { on: `press ${b}`, from: ['up'], if: or(pairs, marks(b, `press ${b}`)), to: 'down.used' },   // the pair: both used
          { on: `press ${b}`, from: ['up'], if: not(or(pairs, marks(b, `press ${b}`))), to: 'down' },
          { on: `release ${b}`, to: 'up' },
          ...usedBy(['down'], 'down.used'), held600,
        ],
      };
    }
    // press: fresh at its press where the layout sees it (bind_fresh); under a card the mark stays (HOME: help_edges
    // makes it fresh), its release keeps it
    const seen = or(fires('edges.fresh', `press ${b}`), b === 'FX' ? fires('edges.fx_fill', 'press FX') : FALSE);
    const used = or(tapUnlock, marks(b, `press ${b}`));
    if (always) return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.used'], initial: 'up', timers,
      on: [
        { on: `press ${b}`, from: ['up'], if: used, to: 'down.used' },
        { on: `press ${b}`, from: ['up'], if: not(used), to: 'down' },
        { on: `release ${b}`, to: 'up' },
        ...usedBy(['down'], 'down.used'), held600,
      ],
    };
    // HOME unlocks without reviving a held button's tap. Only an already released button gets bind_fresh;
    // FX still counts as used because HOME is down.
    const freshOnUnlock = b !== 'FX' && lockable.includes(b) && has('HOME');
    return {
      id: b, control: 'button', owner: 'machine', states: ['up', 'up.used', 'down', 'down.used'], initial: 'up', timers,
      on: [
        { on: `press ${b}`, from: ['up', 'up.used'], if: used, to: 'down.used' },
        { on: `press ${b}`, from: ['up', 'up.used'], if: and(not(used), b === 'HOME' ? or(seen, helpUp) : seen), to: 'down' },
        { on: `press ${b}`, from: ['up'], if: and(not(used), not(b === 'HOME' ? or(seen, helpUp) : seen)), to: 'down' },
        { on: `press ${b}`, from: ['up.used'], if: and(not(used), not(b === 'HOME' ? or(seen, helpUp) : seen)), to: 'down.used' },
        { on: `release ${b}`, from: ['down'], to: 'up' },
        { on: `release ${b}`, from: ['down.used'], to: 'up.used' },
        ...usedBy(['down'], 'down.used'), held600,
        ...(freshOnUnlock ? [{ on: 'press HOME', from: ['up.used'], if: and(`lock:${b}`, fires('edges.unlock', 'press HOME')), to: 'up' }] : []),
      ],
    };
  };
  // ARP must start alone. Another button pressed under it spends the tap, but that button never
  // reaches the layout, even if ARP comes up first. Count the finger until release and keep its old mark.
  const physicalButton = (b: string): Region => {
    const r = button(b);
    if (!has('ARP') || b === 'ARP') return r;
    const press = `press ${b}`, release = `release ${b}`;
    for (const t of r.on) if (t.on === press) t.if = and(not(performance), t.if ?? TRUE);
    for (const up of r.states.filter((s) => s.startsWith('up'))) {
      const masked = up === 'up' ? 'downMasked' : 'downMasked.used';
      r.states.push(masked);
      r.on.push({ on: press, from: [up], if: performance, to: masked });
      if (!r.on.some((t) => t.on === release && !t.from)) r.on.push({ on: release, from: [masked], to: up });
    }
    return r;
  };
  const PERF: Region = {
    id: 'perf', owner: 'machine', states: ['off', 'held'], initial: 'off',
    on: [
      { on: 'press ARP', if: fires('edges.perf_start', 'press ARP'), to: 'held' },
      { on: 'after tapARP', from: ['held'], do: ['perf_show'] },
      { on: 'release ARP', from: ['held'], to: 'off' },
      { on: 'always', from: ['held'], if: helpUp, to: 'off' },
    ],
  };
  const key = (k: { id: string; keyClass: 'white' | 'black' }): Region => ({
    id: k.id, control: 'key', keyClass: k.keyClass, owner: 'machine', states: ['up', 'down'], initial: 'up',
    on: [{ on: `down ${k.id}`, to: 'down' }, { on: `up ${k.id}`, to: 'up' }],
  });

  // LFO belongs to the recording mode in which it was pressed. A hold still accepts keys after its tap has
  // expired. A card, another button or a mode change cancels it for the rest of this press.
  const lfoPress = and(noHelp, alone('LFO'));
  const LFO: Region = {
    id: 'lfo', owner: 'machine', states: ['idle', 'held'], initial: 'idle',
    on: [
      { on: 'press LFO', if: lfoPress, to: 'held' },
      { on: 'release LFO', from: ['held'], to: 'idle' },
      ...B.filter((b) => b !== 'LFO').map((b) => ({ on: `press ${b}`, from: ['held'], to: 'idle' })),
      { on: 'always', from: ['held'], if: helpUp, to: 'idle' },
    ],
  };
  // ---- the cards (help_edges): the help sheet (the OCT pair, D-245; HOME closes it); SAVE CHANGES? (a patch change,
  // edited, ASK TO SAVE on: SAVE saves and goes on, REC goes on, HOME cancels); the quick start (the boot's, D-247: HOME
  // closes it, HOME + SAVE turns it off for good, the pair opens the sheet in its place, any other button or a knob
  // closes it and then does its job). PLAY works under these cards, but not the track confirmations.
  const patch = fires('knobs.patch', 'turn PRESET');
  // A second REC under one track-button hold asks to clear. Only SEL alone
  // can confirm that question or the track deletion requested with LFO.
  const canClear = has(TRACK_BUTTON) && has('REC'), canDelete = has(TRACK_BUTTON) && has('LFO');
  const questions = [...(canClear ? ['music'] : []), ...(canDelete ? ['delete'] : [])];
  const question: Guard = questions.length ? `help:${questions.join('|')}` : FALSE;
  const stopped = and('transport:stopped', '!#cond.sr', '!#cond.take');
  const clearPress = and(stopped, fires('edges.music_clear', 'press REC'));
  const MUSIC: Region = {
    id: 'musicClear', owner: 'machine', states: ['idle', 'again'], initial: 'idle',
    timers: [{ id: 'music3s', ms: 3000, states: ['again'] }],
    on: [
      { on: 'press REC', from: ['idle'], if: clearPress, to: 'again' },
      ...['after music3s', `release ${TRACK_BUTTON}`, ...events.filter((e) => /^(press|down|turn) /.test(e))]
        .map((on): Transition => ({ on, from: ['again'], to: 'idle', group: 'musicClear.end' })),
    ],
  };
  const quickKeeps = (b: string) => b === 'OCT-' || b === 'OCT+' || b === 'HOME' || b === 'SAVE';
  const HELP: Region = {
    id: 'help', owner: 'machine', states: ['closed', 'sheet', 'ask', 'quick', ...questions], initial: 'closed',
    on: [
      ...(canClear ? [{ on: 'press REC', from: ['closed'], if: and(clearPress, 'musicClear:again'), to: 'music' }] : []),
      ...(canDelete ? [{ on: 'press LFO', from: ['closed'], if: and(stopped, '!#sem.noSteps', fires('edges.track_delete', 'press LFO')), to: 'delete' }] : []),
      ...(has('HOME') && questions.length ? [{ on: 'press HOME', from: questions, to: 'closed', do: ['ask_cancel'] }] : []),
      ...(has('SEL') ? questions : []).map((q): Transition => ({
        on: 'press SEL', from: [q], if: alone('SEL'), exit: `confirm ${q}`, do: [`confirm_${q}`],
      })),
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

  // PLAY + FX starts a fill. Only FX owns it now: its ordinary tap timer decides whether release
  // latches it for the rest of the pass. The audio playhead's pass end is external to the panel.
  const FILL: Region = {
    id: 'fill', owner: 'machine', states: ['off', 'held', 'latched', 'latched.run'], initial: 'off',
    timers: [{ id: 'fillPass', ms: 2000, states: ['latched.run'] }],
    on: has('PLAY') && has('FX') ? [
      { on: 'always', from: ['latched'], if: 'transport:running', to: 'latched.run' },
      { on: 'always', from: ['latched.run'], if: 'transport:stopped', to: 'off' },
      { on: 'after fillPass', from: ['latched.run'], to: 'off' },
      { on: 'press FX', if: fires('edges.fx_fill', 'press FX'), to: 'held' },
      { on: 'release FX', from: ['held'], if: and(noHelp, 'FX:down'), to: 'latched' },
      { on: 'release FX', from: ['held'], if: or(helpUp, 'FX:down.used'), to: 'off' },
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
      // A track shortcut consumes the hold before an armed CLEAR ALL can fire.
      ...(TRACK_BUTTON === 'GLO' ? [
        ...a.keys.filter((k) => k.keyClass === 'black').map((k) => [`down ${k.id}`, 'keys.track_key']),
        ['turn PRESET', 'knobs.track_instrument'], ['press REC', 'edges.music_clear'], ['press LFO', 'edges.track_delete'],
      ].filter(([on]) => events.includes(on)).map(([on, action]): Transition => ({
        on, from: ['down', 'ripe', 'spent'], if: fires(action, on), to: 'idle',
      })) : []),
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
      ...(questions.length ? [{ on: 'always', from: lockable, if: question, to: 'none' }] : []),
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
        if: and(`lock:${b}`, ...PAGERS.filter((v) => v !== b && has(v)).map((v) => not(pager(v)))), to: 'p0' })),
    ],
  };

  // ---- the held layers' moment (held_ui.c hl_press / hl_combo / hl_poll): a layer button pressed alone is the candidate;
  // held alone HL_VIEW_MS with no combination first, its layer shows. Under a card the moment waits (ripe). (Its release
  // does nothing then: the button's own timer, the tap rule)
  const homeLocks = has('HOME') ? and(noHelp, or('!lock:none', lockedHeld)) : FALSE;
  const LAYER: Region = {
    id: 'layer', owner: 'machine', initial: 'none',
    states: ['none', ...layered.map((b) => `wait.${b}`), ...layered.map((b) => `ripe.${b}`)],
    timers: [{ id: 'hl600', ms: 600, states: layered.map((b) => `wait.${b}`) }],
    on: [
      ...layered.map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: `wait.${b}` })),
      ...HL_ORDER.filter((b) => has(b) && !layered.includes(b)).map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: 'none' })),
      // a combination: another button (OCT under a verb is paging), a key (except ENV and GLO), a knob; HOME locking or unlocking
      // a layer closes the candidate instead (hl_lock / lay_unlock)
      ...B.flatMap((y): Transition[] => layered.filter((b) => b !== y).flatMap((b): Transition[] => {
        if ((y === 'OCT-' || y === 'OCT+') && PAGERS.includes(b)) return [];
        return [{ on: `press ${y}`, from: [`wait.${b}`, `ripe.${b}`], if: y === 'HOME' ? not(homeLocks) : undefined, to: 'none' }];
      })),
      ...(has('HOME') ? [{ on: 'press HOME', from: layered.map((b) => `wait.${b}`), if: homeLocks, to: 'none' }] : []),
      ...a.keys.map((k): Transition => ({ on: `down ${k.id}`, from: layered.filter((b) => b !== 'ENV' && b !== 'GLO').flatMap((b) => [`wait.${b}`, `ripe.${b}`]), to: 'none' })),
      ...a.knobs.map((n): Transition => ({ on: `turn ${n}`, from: layered.flatMap((b) => [`wait.${b}`, `ripe.${b}`]), if: open(`turn ${n}`), to: 'none' })),
      ...layered.map((b): Transition => ({ on: `release ${b}`, from: [`wait.${b}`, `ripe.${b}`], to: 'none' })),
      ...layered.flatMap((b): Transition[] => [
        { on: 'after hl600', from: [`wait.${b}`], if: and(noHelp, hasLayer(b)), to: 'none', do: ['layer_shown'] },
        { on: 'after hl600', from: [`wait.${b}`], if: helpUp, to: `ripe.${b}` },
        { on: 'after hl600', from: [`wait.${b}`], if: and(noHelp, not(hasLayer(b))), to: 'none' },
      ]),
    ],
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
    if (t === 'keys') return e.startsWith('down ') ? not(question) : TRUE;
    const [v, b] = e.split(' ');
    return v === 'press' && (b === 'OCT-' || b === 'OCT+') ? and(open(e), not(pair(b))) : open(e);
  };
  const there = (t: string, e: string): Guard => {
    if (t === 'knobs') return `!#slice.takes@${e}`;                 // (a page took the turn first: learn mode's knobs)
    if (t !== 'edges') return TRUE;
    const [v, b] = e.split(' ');
    // A held fill takes FX's release before the tap and drawer rows. ARP masks other buttons through release.
    return and(`!#slice.masks@${e}`, lockable.includes(b) ? `!lock:${b}` : TRUE,
      v === 'press' ? not(performance) : FLAG[b] === 'oct' ? `${b}:down` : downS(b),
      e === 'release FX' ? not(fillHeld) : TRUE);
  };

  /** the conditions the machine answers (BI_*); a slice's state answers the rest (`cond.*` defs) */
  const conds: Record<string, Guard> = {
    help: helpUp, locked: lockable.length ? '!lock:none' : FALSE, layer_held: lockable.length ? and('lock:none', lockedHeld) : FALSE,
    paged: '!verb:p0', verb_held: verbHeld, live_keys: and(noHelp, '!#cond.sb'), rec_white: and(noHelp, '!#cond.sb', has('SEQ') ? not(held('SEQ')) : TRUE),
    learning: learn ? '!learn:off' : FALSE, fx_fill: fillHeld,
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
    { id: 'note', kind: 'job', doc: 'a note' },
    ...questions.map((q): Effect => ({ id: `confirm_${q}`, kind: 'job', destructive: { confirm: `help:${q}` } })),
    ...(has('ARP') ? [{ id: 'perf_show', kind: 'side' as const, doc: 'the performance controls, without toggling a processor' }] : []),
    { id: 'quick_close', kind: 'side', doc: 'the quick start closes (the press or turn then does its job)' },
    { id: 'quick_off', kind: 'job', doc: 'HOME + SAVE: the quick start off for good' },
    { id: 'patch_save', kind: 'job', doc: 'SAVE CHANGES? answered SAVE: saved, then the next patch' },
    { id: 'play_toggle', kind: 'job', doc: 'PLAY under a card: the transport starts or stops' },
    { id: 'menu_open', kind: 'job', doc: 'GLO tapped: the menu' },
    ...(learn ? [{ id: 'learn_row', kind: 'job' as const, doc: 'learn mode: the row the knob turns waits for a MIDI control' }] : []),
  ];

  // rest: nothing held or pending; a locked layer, a latched fill, the transport running are modes, not pending
  const quiet = and(...B.map(upS), ...a.keys.map((k) => `${k.id}:up`), 'layer:none', 'glo:idle', 'fill:off|latched|latched.run',
    not(performance), lockable.length ? or('verb:p0', '!lock:none') : 'verb:p0');
  const regions = [...B.map(physicalButton), ...a.keys.map(key), HELP, TRANSPORT, FILL, GLO, LAYPG, LOCK, VERB, LAYER,
    ...(canClear ? [MUSIC] : []),
    ...(has('ARP') ? [PERF] : []),
    ...(has('LFO') ? [LFO] : []), ...(learn ? [LEARN] : []), NOTES];

  const context = (page: Context['page'], cond: Context['cond'], exits: Context['exits']): Context => ({
    page, cond, buttons: B, keys: a.keys, knobs: a.knobs, held, fresh, runs: runs as Context['runs'], there: there as Context['there'],
    fires: MODERN_FIRES(), exits,
  });
  // A press answering SAVE CHANGES? or dismissing the quick start cannot act again on release.
  const defs: Record<string, Guard> = { 'marks:REC@press REC': 'help:ask',
    'marks:SAVE@press SAVE': and('!lock:SAVE', or('help:ask', has('HOME') ? and('help:quick', downS('HOME')) : FALSE)),
    'sem.homeAlone': and(noHelp, alone('HOME')),
    ...Object.fromEntries(STOPS.map(([e, g]) => [`sem.stops@${e}`, and('transport:running', g)])) };
  if (has('ARP')) {
    defs['sem.performance'] = performance;
    defs['sem.arpHeld'] = held('ARP');
    defs['sem.perfAlone'] = and(alone('ARP'), '!#sem.clearAsking');
    defs['marks:ARP@press ARP'] = not(fires('edges.perf_start', 'press ARP'));
  }
  if (has('FX')) {
    // An FX press that cancels a clear in the layout must not also start a fill.
    defs['marks:FX@press FX'] = or(and('#sem.clearAsking', '#reaches:edges.clear_cancel@press FX'),
      and(fires('edges.fresh', 'press FX'), not(alone('FX'))));
    // Releasing a pitch before FX must not retarget the ratchet to the entire chord.
    for (const k of a.keys) defs[`marks:FX@up ${k.id}`] = not(fillHeld);
  }
  if (has('LFO')) {
    defs['marks:LFO@press LFO'] = and(fires('edges.fresh', 'press LFO'), not(alone('LFO')));
    // FX may sustain the accent while a held chord is tied, but never enables a rest, pitch edit or erase.
    defs['sem.lfoTie'] = and(noHelp, alone('LFO', true));
    defs['sem.srLfo'] = or(upS('LFO'), 'lfo:held');
    defs['sem.eraseKey'] = and('lfo:held', ...a.keys.map((k) => `${k.id}:up`));
  }
  if (questions.length) {
    for (const b of B) {
      const mark = `marks:${b}@press ${b}`;
      defs[mark] = or(defs[mark] ?? FALSE, question);
    }
    for (const k of a.keys) defs[`slice.keys@down ${k.id}`] = question;
  }
  return { regions, effects, conds, defs, quiet, context, held, fresh, noHelp, open, helpUp, verbHeld, pair, lockable, upS, downS };
}
