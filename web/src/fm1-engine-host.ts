// SPDX-License-Identifier: GPL-3.0-only
// The page's side of the FM-1 engine (#941, fm1-engine.ts): the binary it loads and the module-index messages it takes,
// made from the editor's patch and its messages to the browser engine as the device link makes them (device.ts): the
// binary is encodePatch of the device form, a parameter is PARAM (module index, parameter index, Q16), and an edit the link
// answers by sending the whole patch again reloads it.
import './device-shown';   // (what the FM-1 shows, for the device compile pass)
import { armMask } from './arm';
import type { Fm1Op } from './fm1-engine';
import { DEFS } from './modules';
import { safeValue, type Patch } from './patch';
import { encodePatch, toQ16 } from './patchbin';
import { ALLOC, deviceView } from './poly';
import { lockAtByte, lockIndexByte, noteWords, TRACK_NOTES_MAX } from './track';
import { LOCK_PAIRS_MAX, lockValue } from './locks';
import { FX_BYPASS_PARAM, TRACK_LEVEL_PARAM } from './protocol';
import type { HostMsg } from './worklet';

export class Fm1Bridge {
  /** module id -> index in the binary last loaded */
  private index = new Map<number, number>();

  /** the binary the FM-1 would get for `patch` (as the Emulator view's: over the budget still goes in), with no pattern store
   *  (every linked pattern written out); throws what encodePatch throws (a key routing the FM-1 cannot play) */
  load(patch: Patch): Fm1Op {
    const bin = encodePatch(patch, true, 0, 0, 'none');
    this.index = new Map(deviceView(patch, true).patch.modules.map((m, i) => [m.id, i]));
    return { op: 'load', bin };
  }

  /** what a message to the browser engine is for the FM-1 engine: module-index messages, 'reload' (the whole patch again),
   *  or none (the messages without a module index go to it as they are: worklet.ts) */
  translate(patch: Patch, m: HostMsg): Fm1Op[] | 'reload' {
    const mod = 'id' in m && typeof m.id === 'number' ? this.index.get(m.id) : undefined;
    const type = 'id' in m ? patch.modules.find((x) => x.id === m.id)?.type : undefined;
    switch (m.t) {
      case 'param': {
        if (!type) return [];
        const par = DEFS[type].params.findIndex((q) => q.name === m.name);
        // a Voice allocator's setting (the poly groups: in the device form the allocator is its group's Part) and a parameter
        // fixed at load (a Delay's length) reach the FM-1 only with the whole patch (main.ts onParam)
        if (type === ALLOC || DEFS[type].params[par]?.fixed) return 'reload';
        return mod === undefined || par < 0 ? [] : [{ op: 'param', mod, par, v: toQ16(safeValue(DEFS[type].params[par], m.value)) }];
      }
      case 'att': return mod === undefined ? [] : [{ op: 'att', mod, input: m.index, v: toQ16(m.value) }];
      case 'bypass': return mod === undefined ? [] : [{ op: 'param', mod, par: FX_BYPASS_PARAM, v: m.on ? 1 : 0 }];
      case 'trackLevel': return mod === undefined || type !== 'steps' ? [] : [{ op: 'param', mod, par: TRACK_LEVEL_PARAM, v: m.percent }];
      case 'mute': return mod === undefined ? [] : [{ op: 'mute', mod, on: m.on }];
      case 'rmute': return mod === undefined ? [] : [{ op: 'rmute', mod, rows: m.rows }];
      case 'track': return mod === undefined ? [] : [{ op: 'track', mod, pat: m.pat ?? -1, words: noteWords(m.notes).slice(0, TRACK_NOTES_MAX) }];
      case 'locks': {
        const target = this.index.get(m.module), own = patch.modules.find((x) => x.id === m.module);
        if (mod === undefined || !own) return [];
        if (target === undefined) return 'reload'; // a newly locked module omitted by the last device compile
        const par = DEFS[own.type].params.findIndex((q) => q.name === m.param);
        if (par < 0) return [];
        const pd = DEFS[own.type].params[par], words: number[] = [], also = [0];
        for (const l of m.locks ?? []) if (l.module === m.module && l.param === m.param)
          words.push(lockAtByte(l.at, l.motion) | (lockIndexByte(par, l.motion) << 8), toQ16(lockValue(pd, l.value)));
        for (const x of m.also ?? []) {
          const i = this.index.get(x.module), extra = patch.modules.find((q) => q.id === x.module);
          if (i === undefined || !extra || extra.type === ALLOC) continue;
          const j = DEFS[extra.type].params.findIndex((q) => q.name === x.param);
          if (j < 0) continue;
          also.push(i, j);
          if (++also[0] === LOCK_PAIRS_MAX - 1) break;
        }
        return [{ op: 'locks', mod, pat: m.pat, target, par, words, also, v: m.value === null ? null : toQ16(lockValue(pd, m.value)) }];
      }
      case 'thru': return mod === undefined ? [] : [{ op: 'thru', mod, note: m.note, vel: m.vel }];
      case 'arm': return [{ op: 'arm', words: armMask(patch, m.devices) }];
      // (rare edits the link sends in its own frames, a DX7's voice: here the whole patch again)
      case 'range': case 'songs': case 'voice': return 'reload';
      default: return [];
    }
  }
}
