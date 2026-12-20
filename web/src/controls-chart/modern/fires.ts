// SPDX-License-Identifier: GPL-3.0-only
// What MODERN's effects do that their rows do not say (bindings.ts FireSem), from panel.c bind_fire: a row the chart's
// regions model (an every-pass row), an effect that takes its trigger itself, buttons an effect marks used, the knobs an
// every-pass knob row acts on, a key row that takes its key itself. An effect not listed is a job, its row says the rest.
import { and, type FireSem } from '../bindings.ts';
import type { Guard } from '../format.ts';

const FINE = (held: (b: string) => Guard) => ({ 'OCT-': held('OCT-') });   // (fb: OCT- held, a fine turn marks it)

export function MODERN_FIRES(lockable: string[], pagers: string[], held: (b: string) => Guard, lowestHeld: (b: string) => Guard): Record<string, FireSem> {
  return {
    // every-pass rows whose work is the regions' (common.ts, the slices)
    'edges.arp_hold': { machine: true }, 'edges.ring': { machine: true }, 'edges.clear_cancel': { machine: true },
    'edges.patch_buttons': { machine: true }, 'edges.page_hold': { machine: true }, 'edges.glo_hold': { machine: true },
    'edges.fresh': { kind: 'side' }, 'edges.none': { kind: 'side' }, 'knobs.none': { kind: 'side' }, 'keys.none': { kind: 'side' },
    // the layer locked: its button marked (BF_EDGES_LOCK: bind_mark(HL_BTN[lay_held()]))
    'edges.lock': { marks: Object.fromEntries(lockable.map((b) => [b, lowestHeld(b)])) },
    // OCT under a held verb: every held verb marked (BF_EDGES_PAGE_KEYS)
    'edges.page_keys': { marks: Object.fromEntries(pagers.map((b) => [b, held(b)])) },
    // SEQ + REC: REC marked too (BF_EDGES_CLEAR, MODERN: no step record at its release)
    'edges.clear': { marks: { REC: and() } },
    // a drum row's black key held: OCT sets its offset and is taken (seq_row_offset), else the octave row after it acts
    'edges.row_offset': { acts: '#sem.rowKey', eats: '#sem.rowKey' },
    // ENV + PRESET (patch_turn): HOME held is marked too (home_turned); what follows is the cards' (common.ts)
    'knobs.patch': { marks: { HOME: held('HOME') } },
    'knobs.track_knobs': { marks: FINE(held) },
    // (a key held on the roll: the turn refused, OCT- held still marked, D-2036)
    'knobs.step_where': { marks: FINE(held) },
    // (HOME + a knob in a take on a device page: the row's locks erased; OCT- held, a fine turn, marked as page_rows marks it)
    'knobs.erase_locks': { marks: FINE(held) },
    'knobs.page_rows': { marks: FINE(held), knobs: ['K1', 'K2', 'K3', 'K4'] },
    // (the menu: SELECT the area, ALGO the page; K1..K4 scroll the GUIDE, which the chart does not follow)
    'knobs.menu_knobs': { knobs: ['SELECT', 'ALGO'] },
    'knobs.song_knobs': { knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'] },
    'knobs.sandbox_knobs': { knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4'] },
    'knobs.device_focus': { knobs: ['SELECT', 'ALGO'] },
    // SELECT with a Page button's list open: the list closes beside SELECT's own job, the device moved (the row after it)
    'knobs.leave_list': { kind: 'side' },
    // a palette key (black 1..8) down with ENV held: ENV marked (pal_key_down)
    'keys.palette': { marks: { ENV: held('ENV') } },
    // a key let go: the ring it held stops (common.ts); an erase's or a palette key's release is taken
    'keys.key_up': { kind: 'side', takes: '#sem.keyUpTaken' },
  };
}
