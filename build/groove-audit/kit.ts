// Ad hoc 2026-12-22, repository 4982d13ff + local changes. Unmaintained; stale after 24h.
// Source: web/src/groove-pair.ts, web/scripts/gen-assemblies.ts (Verona Drum 1), web/src/drum-rows.ts.
import { assembliesOf, childrenOf, deleteAssembly } from '../../web/src/assembly';
import { keyFeed } from '../../web/src/key-routing';
import { DRUM_ROWS, type Patch } from '../../web/src/patch';

/** Fixed audit variants of one fresh builder Verona. Count channels, not trigger rows. */
export function trimKit(p: Patch, voices: number): void {
  if (voices === 8) return;
  if (voices !== 2 && voices !== 3) throw new Error('Expected 2, 3 or 8 Verona channels');
  const kit = assembliesOf(p).find(a => a.name === 'Verona Drum 1')!;
  const maps = p.modules.filter(m => m.type === 'drummap' && kit.modules.includes(m.id));
  let track = keyFeed(p, maps[0]);
  while (track && track.type !== 'steps') track = keyFeed(p, track);
  if (!track) throw new Error('Missing Verona Steps track');

  // deleteAssembly uses removeModule on every member, then reconciles the parent rows and ports.
  // Shared noise, master and both output VCAs are direct members of the parent, not voice cards.
  for (const card of childrenOf(p, kit)) {
    if (card.drawer || card.name === 'kick' || card.name === 'snare' || (voices === 3 && card.name === 'hi hat 1')) continue;
    deleteAssembly(p, card.id);
  }

  // Keep both maps: the second carries the independent closed hit. Even with no hats,
  // drumRowList hides note-zero slots only when there are multiple maps.
  const removed = new Set<number>();
  for (const map of maps) for (let row = 1; row <= DRUM_ROWS; row++) {
    const key = `n${row}`;
    if (!map.params[key] || p.cables.some(c => c.from.module === map.id && c.from.port === `g${row}`)) continue;
    removed.add(map.params[key]);
    map.params[key] = 0;
    map.names![row - 1] = '';
  }
  track.notes = track.notes?.filter(n => !removed.has(n.note));
}
