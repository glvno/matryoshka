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
  helpUp: Guard;
  verbHeld: Guard;
  pair: (oct: string) => Guard;
  lockable: string[];
  upS: (b: string) => string;
  downS: (b: string) => string;
}

export function machine(a: Alphabet): Machine {
  const B = a.buttons, has = (b: string) => B.includes(b);
  const lockable = HL_ORDER.filter((b) => b !== 'HOME' && has(b));
  const layered = HL_ORDER.filter((b) => has(b) && FLAG[b] !== 'none');   // a layer whose moment marks a used flag
  const downS = (b: string) => FLAG[b] === 'none' ? `${b}:down` : `${b}:down|down.used`;
  const upS = (b: string) => FLAG[b] === 'press' && b !== 'HOME' ? `${b}:up|up.used` : `${b}:up`;
  /** b counted as held: physically, or its layer locked open (panel_edges: panel_held |= lay_lock_bit) */
  const held = (b: string): Guard => lockable.includes(b) ? or(downS(b), `lock:${b}`) : has(b) ? downS(b) : FALSE;
  /** b held, not used, its release not masked by a lock: `unless` passes */
  const fresh = (b: string): Guard => FLAG[b] === 'none' ? held(b) : lockable.includes(b) ? and(`${b}:down`, `!lock:${b}`) : `${b}:down`;
  const noHelp: Guard = 'help:closed', helpUp: Guard = '!help:closed';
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
    const always = b === 'HOME';     // (HOME's mark is new at every press: bind_fresh, lock / unlock's trig, help_edges)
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
        ...(b === 'REC' ? [{ on: 'always', from: ['down'], if: and('layer:blockedRipe.REC', noHelp, '#sem.recMoment'), to: 'down.used' }] : []),
      ],
    };
    if (f === 'oct') {
      const o = b === 'OCT-' ? 'OCT+' : 'OCT-';
      const pairs = has(o) ? `${o}:down|down.used` : FALSE;
      return {
        id: b, control: 'button', owner: 'machine', states: ['up', 'down', 'down.used'], initial: 'up',
        on: [
          { on: `press ${b}`, from: ['up'], if: or(pairs, marks(b, `press ${b}`)), to: 'down.used' },   // the pair: both used
          { on: `press ${b}`, from: ['up'], if: not(or(pairs, marks(b, `press ${b}`))), to: 'down' },
          ...(has(o) ? [{ on: `press ${o}`, from: ['down'], to: 'down.used' }] : []),
          { on: `release ${b}`, to: 'up' },
          ...usedBy(['down'], 'down.used').filter((t) => t.on !== `press ${o}`),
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
        ...usedBy(['down'], 'down.used'), ...unlock, ...layerShown,
        ...(lockable.includes(b) && has('HOME') ? [{ on: 'press HOME', from: ['up.used'], if: and(`lock:${b}`, fires('edges.unlock', 'press HOME')), to: 'up' }] : []),
      ],
    };
  };
  const key = (k: { id: string; keyClass: 'white' | 'black' }): Region => ({
    id: k.id, control: 'key', keyClass: k.keyClass, owner: 'machine', states: ['up', 'down'], initial: 'up',
    on: [{ on: `down ${k.id}`, to: 'down' }, { on: `up ${k.id}`, to: 'up' }],
  });

  // ---- the cards: the help sheet (the OCT pair, D-245; HOME closes it), SAVE CHANGES? (a patch change, edited: ASK TO SAVE)
  const patch = fires('knobs.patch', 'turn PRESET');
  const HELP: Region = {
    id: 'help', owner: 'machine', states: ['closed', 'sheet', 'ask'], initial: 'closed',
    on: [
      ...(['OCT-', 'OCT+'] as const).filter(has).map((o): Transition => ({ on: `press ${o}`, from: ['closed'], if: pair(o), to: 'sheet', do: ['help_open'] })),
      ...(has('HOME') ? [
        { on: 'release HOME', from: ['sheet'], if: 'HOME:down', to: 'closed', do: ['help_close'] },
        { on: 'release HOME', from: ['ask'], if: 'HOME:down', to: 'closed', do: ['ask_cancel'] },
      ] : []),
      ...(has('REC') ? [{ on: 'press REC', from: ['ask'], if: '!lock:REC', exit: 'new patch', do: ['patch_discard'] }] : []),
      ...(a.knobs.includes('PRESET') ? [
        { on: 'turn PRESET', from: ['closed'], if: and(patch, '@edited', '$askToSave'), to: 'ask', do: ['ask_save'] },
        { on: 'turn PRESET', from: ['closed'], if: and(patch, '@edited', '!$askToSave'), exit: 'new patch', do: ['patch_discard'] },
        { on: 'turn PRESET', from: ['closed'], if: and(patch, '!@edited'), exit: 'new patch', do: ['patch_new'] },
      ] : []),
    ],
  };

  // ---- a layer locked open (BF_EDGES_LOCK / UNLOCK; its own tap: lay_unlock)
  const LOCK: Region = {
    id: 'lock', owner: 'machine', states: ['none', ...lockable], initial: 'none',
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
  // moment waits (ripe). REC's: used at that moment on the SEQ page even after a combination (blocked: BF_EDGES_RING)
  const R = layered.includes('REC');
  const others = layered.filter((b) => b !== 'REC');
  const homeLocks = has('HOME') ? and(noHelp, or('!lock:none', lockedHeld)) : FALSE;
  const LAYER: Region = {
    id: 'layer', owner: 'machine', initial: 'none',
    states: ['none', ...layered.map((b) => `wait.${b}`), ...layered.map((b) => `ripe.${b}`), ...(R ? ['blocked.REC', 'blockedRipe.REC'] : [])],
    timers: [{ id: 'hl600', ms: 600, states: [...layered.map((b) => `wait.${b}`), ...(R ? ['blocked.REC'] : [])] }],
    on: [
      ...layered.map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: `wait.${b}` })),
      ...HL_ORDER.filter((b) => has(b) && !layered.includes(b)).map((b): Transition => ({ on: `press ${b}`, if: alone(b), to: 'none' })),
      // a combination: another button (OCT under a verb is paging), a key (not for ENV), a knob; HOME locking or unlocking
      // a layer closes the candidate instead (hl_lock / lay_unlock)
      ...B.flatMap((y): Transition[] => layered.filter((b) => b !== y).flatMap((b): Transition[] => {
        if ((y === 'OCT-' || y === 'OCT+') && PAGERS.includes(b)) return [];
        const g = y === 'HOME' ? not(homeLocks) : undefined;
        return b === 'REC'
          ? [{ on: `press ${y}`, from: ['wait.REC'], if: g, to: 'blocked.REC' }, { on: `press ${y}`, from: ['ripe.REC'], if: g, to: 'blockedRipe.REC' }]
          : [{ on: `press ${y}`, from: [`wait.${b}`, `ripe.${b}`], if: g, to: 'none' }];
      })),
      ...(has('HOME') ? [{ on: 'press HOME', from: [...others.filter((b) => b !== 'HOME').map((b) => `wait.${b}`), ...(R ? ['wait.REC', 'ripe.REC', 'blocked.REC', 'blockedRipe.REC'] : [])], if: homeLocks, to: 'none' }] : []),
      ...a.keys.flatMap((k): Transition[] => [
        { on: `down ${k.id}`, from: others.filter((b) => b !== 'ENV').flatMap((b) => [`wait.${b}`, `ripe.${b}`]), to: 'none' },
        ...(R ? [{ on: `down ${k.id}`, from: ['wait.REC'], to: 'blocked.REC' }, { on: `down ${k.id}`, from: ['ripe.REC'], to: 'blockedRipe.REC' }] : []),
      ]),
      ...a.knobs.flatMap((n): Transition[] => [
        { on: `turn ${n}`, from: others.flatMap((b) => [`wait.${b}`, `ripe.${b}`]), if: noHelp, to: 'none' },
        ...(R ? [{ on: `turn ${n}`, from: ['wait.REC'], if: noHelp, to: 'blocked.REC' }] : []),
      ]),
      ...layered.map((b): Transition => ({ on: `release ${b}`, from: b === 'REC' ? ['wait.REC', 'ripe.REC', 'blocked.REC', 'blockedRipe.REC'] : [`wait.${b}`, `ripe.${b}`], to: 'none' })),
      ...layered.flatMap((b): Transition[] => [
        { on: 'after hl600', from: [`wait.${b}`], if: and(noHelp, hasLayer(b)), to: 'none', do: ['layer_shown'] },
        { on: 'after hl600', from: [`wait.${b}`], if: helpUp, to: `ripe.${b}` },
        { on: 'after hl600', from: [`wait.${b}`], if: and(noHelp, not(hasLayer(b))), to: b === 'REC' ? 'blockedRipe.REC' : 'none' },
      ]),
      ...(R ? [
        { on: 'after hl600', from: ['blocked.REC'], to: 'blockedRipe.REC' },
        { on: 'always', from: ['blockedRipe.REC'], if: and(noHelp, '#sem.recMoment'), to: 'none' },
      ] : []),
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

  // ---- a key's note: no row took it and no page took it (panel_key after bind_keys)
  const NOTES: Region = {
    id: 'notes', owner: 'machine', states: ['-'], initial: '-', multi: true,
    on: a.keys.map((k): Transition => ({ on: `down ${k.id}`, if: and(not(`#taken@down ${k.id}`), not(`#slice.keys@down ${k.id}`)), do: ['note'] })),
  };

  /** how an event reaches the tables (panel_edges, panel_encoders, panel_key) */
  const runs = (t: string, e: string): Guard => {
    if (t === 'keys') return TRUE;
    if (t === 'knobs') return noHelp;
    const [v, b] = e.split(' ');
    return v === 'press' && (b === 'OCT-' || b === 'OCT+') ? and(noHelp, not(pair(b))) : noHelp;
  };
  const there = (t: string, e: string): Guard => {
    if (t !== 'edges') return TRUE;
    const [v, b] = e.split(' ');
    if (lockable.includes(b)) return `!lock:${b}`;                  // a locked button's edges are masked
    if (v === 'release' && FLAG[b] === 'oct') return `${b}:down`;   // OCT's release only when nothing used it
    return TRUE;
  };

  /** the conditions the machine answers (BI_*); a slice's state answers the rest (`cond.*` defs) */
  const conds: Record<string, Guard> = {
    help: helpUp, locked: lockable.length ? '!lock:none' : FALSE, layer_held: lockable.length ? and('lock:none', lockedHeld) : FALSE,
    paged: '!verb:p0', verb_held: verbHeld, live_keys: noHelp, rec_white: has('SEQ') ? and(noHelp, not(held('SEQ'))) : noHelp,
    undo: TRUE, sb: FALSE, menu_page: FALSE, list: FALSE, learning: FALSE, fill: FALSE, take: FALSE, live_rec: FALSE,
    browser: FALSE, erase: FALSE, seq_rec: FALSE, lock_page: FALSE, drum_banks: FALSE,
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
  ];

  const quiet = and(...B.map(upS), ...a.keys.map((k) => `${k.id}:up`), 'ring:idle', 'layer:none', lockable.length ? or('verb:p0', '!lock:none') : 'verb:p0');
  const regions = [...B.map(button), ...a.keys.map(key), HELP, LOCK, VERB, LAYER, RING, NOTES];

  const context = (page: Context['page'], cond: Context['cond'], exits: Context['exits']): Context => ({
    page, cond, buttons: B, keys: a.keys, knobs: a.knobs, held, fresh, runs: runs as Context['runs'], there: there as Context['there'],
    fires: MODERN_FIRES(lockable, PAGERS.filter(has), held, lowestHeld), exits,
  });
  // SAVE CHANGES? answered: REC's press is used (ask_answer: rec_held_used); HOME held + PRESET there is no cancel at
  // HOME's release (panel_encoders: home_turned)
  const defs: Record<string, Guard> = { 'marks:REC@press REC': 'help:ask', 'marks:HOME@turn PRESET': 'help:ask' };
  return { regions, effects, conds, defs, quiet, context, held, fresh, noHelp, helpUp, verbHeld, pair, lockable, upS, downS };
}
