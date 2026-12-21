// SPDX-License-Identifier: GPL-3.0-only
// What MODERN's effects do that their rows do not say (bindings.ts FireSem), from panel.c bind_fire: a row the chart's
// regions model (an every-pass row), an effect that takes its trigger itself, buttons an effect marks used, the knobs an
// every-pass knob row acts on, a key row that takes its key itself. An effect not listed is a job, its row says the rest.
import { and, type FireSem } from '../bindings.ts';

export function MODERN_FIRES(): Record<string, FireSem> {
  return {
    // every-pass rows whose work is the regions' (common.ts, the slices)
    'edges.arp_hold': { machine: true }, 'edges.ring': { machine: true }, 'edges.clear_cancel': { machine: true },
    'edges.patch_buttons': { machine: true }, 'edges.page_hold': { machine: true }, 'edges.glo_hold': { machine: true },
    'edges.fresh': { kind: 'side' }, 'edges.none': { kind: 'side' }, 'knobs.none': { kind: 'side' }, 'keys.none': { kind: 'side' },
    // (a press, a key or a turn uses every button held: the machine's tap rule, common.ts; so the layer locked by HOME,
    // the verbs held under OCT's paging, HOME held with ENV + PRESET, OCT- held with a fine turn need no marks here)
    // SEQ + REC: REC marked too (BF_EDGES_CLEAR, MODERN: no step record at its release)
    'edges.clear': { marks: { REC: and() } },
    // a drum row's black key held: OCT sets its offset and is taken (seq_row_offset), else the octave row after it acts
    'edges.row_offset': { acts: '#sem.rowKey', eats: '#sem.rowKey' },
    'knobs.page_rows': { knobs: ['K1', 'K2', 'K3', 'K4'] },
    // (the menu: SELECT the area, ALGO the page; K1..K4 scroll the GUIDE, which the chart does not follow)
    'knobs.menu_knobs': { knobs: ['SELECT', 'ALGO'] },
    'knobs.song_knobs': { knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4', 'PRESET'] },
    'knobs.sandbox_knobs': { knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4'] },
    'knobs.device_focus': { knobs: ['SELECT', 'ALGO'] },
    // SELECT with a Page button's list open: the list closes beside SELECT's own job, the device moved (the row after it)
    'knobs.leave_list': { kind: 'side' },
    // a key let go: the ring it held stops (common.ts); an erase's or a palette key's release is taken
    'keys.key_up': { kind: 'side', takes: '#sem.keyUpTaken' },
  };
}
