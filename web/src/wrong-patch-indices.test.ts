// SPDX-License-Identifier: GPL-3.0-only
// What the FM-1 reports by module index is taken only while it holds the editor's patch (D-1371), and the published editor
// never links to the emulator on its own (D-1370). The incident of 2026-12-05: an editor tab linked to an FM-1 that played
// another patch (the emulator checks' emulated FM-1; a slot or palette switch, or a second program on the link, would do the
// same) took a Verona Drum 1's rows, by their device indices, into its Hera 6. Index 56, Verona's filter cutoff at
// 13483 Hz, is Hera 6's Output level: the patch went to the FM-1 that way and played at full scale. The stream below is
// that one, read back from the patch the owner exported (19 values, each a card row of Verona Drum 1 in range there).
import { describe, expect, it } from 'vitest';
import { emulatorsLinkable, linkCandidates, losesEditorPatch, notFound, takesIndexed, type DeviceEvent } from './device';
import { DEFS } from './modules';
import type { Patch } from './patch';
import { deviceView } from './poly';
import { FM1_PRESETS } from './presets';

/** [device module index, parameter index, value] */
const VERONA_ROWS: [number, number, number][] = [
  [7, 0, 0.25], [8, 0, 2.15], [9, 3, 0.239], [12, 0, 1.04], [13, 2, 0], [20, 0, 0.23], [23, 0, 0.65], [27, 0, 2],
  [28, 3, 0.045], [29, 0, 0], [29, 1, 0], [33, 0, 4], [37, 0, 1.9], [46, 0, 0.12], [48, 0, 228], [50, 2, 30],
  [51, 0, 0.26], [56, 0, 13483], [59, 0, 1.27],
];
const params = (module: number, param: number, value: number): DeviceEvent => ({ kind: 'param', module, param, value });

/** the row a PARAM_NOW names in `p`, as main.ts fm1Event finds it: by the module's place in the device form */
function rowAt(p: Patch, i: number, j: number): { type: string; param: string; min: number; max: number; card: boolean } | null {
  const m = deviceView(p, true).patch.modules[i];
  const pd = m && DEFS[m.type].params[j];
  if (!m || !pd) return null;
  const card = (p.assemblies ?? []).some((a) => a.params.some((r) => [r, ...(r.also ?? [])].some((x) => x.module === m.id && x.param === pd.name)));
  return { type: m.type, param: pd.name, min: pd.min, max: pd.max, card };
}

describe('a patch the editor never sent: its rows by index', () => {
  it('the stream is Verona Drum 1\'s card rows, in range there', () => {
    const verona = FM1_PRESETS['Verona Drum 1']();
    for (const [i, j, v] of VERONA_ROWS) {
      const r = rowAt(verona, i, j);
      expect(r?.card, `${i}.${j}`).toBe(true);
      expect(v).toBeGreaterThanOrEqual(r!.min);
      expect(v).toBeLessThanOrEqual(r!.max);
    }
  });

  it('on Hera 6, index 56 is the Output level: by index the stream lands on rows that are not its own', () => {
    const hera = FM1_PRESETS['Hera 6']();
    expect(rowAt(hera, 56, 0)).toMatchObject({ type: 'output', param: 'level', card: false });
    expect(VERONA_ROWS.filter(([i, j]) => rowAt(hera, i, j)?.card)).toEqual([]);
  });

  it('a slot the FM-1 loads or stores, or another program\'s upload, loses the editor\'s patch; then no row by index is taken', () => {
    expect(losesEditorPatch({ kind: 'slot', slot: 19, name: 'VERONA DRUM 1' })).toBe(true);
    expect(losesEditorPatch({ kind: 'committed' })).toBe(true);
    expect(losesEditorPatch({ kind: 'info' })).toBe(false);   // (the first LIVE after Live starts or lapses brings one)
    expect(losesEditorPatch(params(56, 0, 13483))).toBe(false);
    let held = true;   // (main.ts onEditorPatch: Hera 6 sent, Live on)
    for (const e of [{ kind: 'slot', slot: 19, name: 'VERONA DRUM 1' } as DeviceEvent, ...VERONA_ROWS.map(([i, j, v]) => params(i, j, v))]) {
      if (losesEditorPatch(e)) held = false;
      if (e.kind === 'param') expect(takesIndexed(e, false, held), `${e.module}.${e.param}`).toBe(false);
    }
    const others: DeviceEvent[] = [{ kind: 'track', module: 56, notes: [], pat: 0 }, { kind: 'locks', module: 56, pat: 0, locks: [] }, { kind: 'focus', device: 2, page: 0 }];
    for (const e of others) expect(takesIndexed(e, false, held), e.kind).toBe(false);
    expect(takesIndexed({ kind: 'slot', slot: 3, name: 'HERA 6' }, false, held)).toBe(true);   // (not by index)
  });

  it('the editor\'s own patch on the FM-1, nothing in flight: its knobs are taken; an upload under way: not', () => {
    expect(takesIndexed(params(56, 0, 0.3), false, true)).toBe(true);
    expect(takesIndexed(params(56, 0, 0.3), true, true)).toBe(false);
  });
});

describe('the emulator\'s port', () => {
  type FakePort = { id: string; name: string; state: string; manufacturer: string };
  const port = (id: string, name: string): FakePort => ({ id, name, state: 'connected', manufacturer: '' });
  const ins = [port('a', 'FM-1 (emu 4242)'), port('b', 'Matryoshka FM-1')];
  const outs = [port('A', 'FM-1 (emu 4242)'), port('B', 'Matryoshka FM-1')];
  const names = (emulators?: boolean): string[] =>
    linkCandidates(ins as unknown as MIDIInput[], outs as unknown as MIDIOutput[], emulators).map((c) => c.inp.name ?? '');

  it('is no pair Connect FM-1 links to on its own; asked to choose, it is', () => {
    expect(names()).toEqual(['Matryoshka FM-1']);
    expect(names(true)).toEqual(['FM-1 (emu 4242)', 'Matryoshka FM-1']);
    expect(emulatorsLinkable(true)).toBe(true);
  });

  it('left out, the not-found message says how to link to it', () => {
    expect(notFound([ins[0]] as unknown as MIDIPort[], [outs[0]] as unknown as MIDIPort[], false, false)).toMatch(/An emulator links only from Choose FM-1/);
    expect(notFound([ins[0]] as unknown as MIDIPort[], [outs[0]] as unknown as MIDIPort[], false, true)).not.toMatch(/emulator/);
  });
});
