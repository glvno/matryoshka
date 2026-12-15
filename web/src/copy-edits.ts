// SPDX-License-Identifier: GPL-3.0-only
// The edits the FM-1 tab's copy of the panel logic makes while it follows a connected FM-1 that reports its panel (#549,
// #552). That FM-1 is the authority: it reports each edit its panel made (TRACK_NOW, LOCKS_NOW, PATTERN_NOW, SONG_NOW,
// MUTE, PATTERN_OP, VOICE_NOW, the origins), and the editor follows those reports. The copy's own result of the same
// press never reaches the editor or goes back to the FM-1. That covers an edit made while the copy replays a press, and
// one made later on the copy's own clock: MODERN's SEQ + REC ring and ENV + SEQ + REC clear all, a take, a knob sweep. The
// copy's clock is not the FM-1's: on an FM-1, USB latency; on the emulator, virtual time. So a hold can end in the copy
// before the FM-1's release reaches it, and the FM-1 never did that edit.
import type { Fm1Events } from './fm1-ui';

/** the copy's events that change what the patch stores: its patterns, songs, P-locks, mutes, a DX7's voice */
export const COPY_EDITS = ['origin', 'track', 'locks', 'pattern', 'song', 'mute', 'rowMutes', 'patternOp', 'voice'] as const satisfies readonly (keyof Fm1Events)[];

/** the copy's events, with its edits dropped whenever `follows()` (the followed FM-1 reports its panel, so it reports
 *  its own edits as well). After a dropped edit, `dropped` puts the copy's patch back to the editor's: the copy's hold
 *  can fill before the FM-1's release reaches it, and the FM-1 may then never make that edit */
export function gateCopyEdits<T extends Fm1Events>(ev: T, follows: () => boolean, dropped: () => void): T {
  const out: T = { ...ev };
  for (const k of COPY_EDITS) {
    const f = ev[k] as ((...a: never[]) => void) | undefined;
    if (f) (out as Record<string, unknown>)[k] = (...a: never[]): void => { if (follows()) dropped(); else f(...a); };
  }
  return out;
}
