// SPDX-License-Identifier: GPL-3.0-only
// What MODERN's effects do that their rows do not say (bindings.ts FireSem), from panel.c bind_fire: a row the chart's
// regions model (an every-pass row), an effect that takes its trigger itself, buttons an effect marks used, the knobs an
// every-pass knob row acts on, a key row that takes its key itself. An effect not listed is a job, its row says the rest.
import { and, or, type FireSem } from '../bindings.ts';

export function MODERN_FIRES(): Record<string, FireSem> {
  return {
    // every-pass rows whose work is the regions' (common.ts, the slices)
    'edges.fx_hold': { machine: true }, 'edges.poll': { machine: true }, 'edges.clear_cancel': { machine: true },
    'edges.fx_fill': { acts: '!#sem.clearAsking' },
    'edges.perf_start': { kind: 'side', acts: '#sem.perfAlone' },
    'keys.perf_key': { acts: '#sem.performance' },
    'knobs.perf_knobs': { acts: '#sem.performance' },
    'edges.patch_buttons': { machine: true }, 'edges.glo_hold': { machine: true },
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
    // PRESET changes the song through the earlier level row, which stops the walk.
    'knobs.song_knobs': { knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4'] },
    'knobs.sandbox_knobs': { knobs: ['SELECT', 'ALGO', 'K1', 'K2', 'K3', 'K4'] },
    'knobs.device_focus': { knobs: ['SELECT', 'ALGO'] },
    'edges.sr_lfo': { acts: and('#sem.srLfo', '!#sem.srEditing') },
    'knobs.sr_select': { acts: '!#sem.srEditing' },
    'knobs.sr_step': { acts: '!#sem.invalidPitch' },
    // A refused edit still takes the gesture, including SAVE's white key and OCT-'s turn.
    'knobs.held_knobs': { acts: '!#sem.invalidPitch' },
    'edges.ratchet_btn': { acts: '!#sem.invalidPitch' },
    'keys.copy_key': { acts: '!#sem.copyBlocked' },
    'keys.sr_note': { acts: and('lfo:held', '!#sem.srChord') },
    'keys.erase_key': { acts: '#sem.eraseKey' },
    // The binding stops the walk even if the hold was cancelled or this device isn't recording.
    'knobs.erase_locks': { acts: or(and('lfo:held', '#cond.live_rec'), and('#cond.home_view', '#cond.take')) },
    // an erase's or a palette key's release is taken
    'keys.key_up': { kind: 'side', takes: '#sem.keyUpTaken' },
  };
}
