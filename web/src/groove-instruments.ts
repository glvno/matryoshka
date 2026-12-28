// SPDX-License-Identifier: GPL-3.0-only
import { allModules, assemblyById } from './assembly';
import type { DeviceLink } from './device';
import type { Editor } from './editor';
import { instruments } from './groove-pair';
import { swapInstrument, swapTracks } from './groove-swap';
import type { MenuItem, MenuList } from './menu';
import { trackLabel, type Patch } from './patch';
import { deviceBudget, overText, withPatchCapacity } from './patchbin';

type Track = ReturnType<typeof swapTracks>[number];
type Previous = ReturnType<Editor['previousInstruments']>;
type Choice = { patch: Patch; cpu: number; voices?: number; parked?: number } | { refusal: string };

function silentRows(n?: number): string {
  return n ? `${n} silent ${n === 1 ? 'row' : 'rows'} · ` : '';
}

/** Check the actual open patch, not a newly built lineup. Never trade another track's voices or effects for space. */
function prepare(p: Patch, track: Track, name: string, previous: Previous, device: DeviceLink): Choice {
  const saved = previous.get(name)?.();
  const result = saved?.exact ? saved : swapInstrument(p, track.track, name, saved?.patch);
  if ('refusal' in result) return result;
  const next = result.patch;
  const check = () => deviceBudget(next, device.connected ? device.bufferAllocation : 1, device.budgetStore);
  let budget = check();
  const target = swapTracks(next).find(t => t.track === track.track);
  const card = target && assemblyById(next, target.card);
  if (!card || target?.refusal) return { refusal: target?.refusal ?? 'No instrument is connected to this track.' };
  const members = new Set(allModules(next, card));
  const alloc = next.modules.find(m => members.has(m.id) && m.type === 'alloc');
  // Match the builder's starting VOICES setting, not a limit on the player's VOICES control.
  if (!saved && alloc && budget.cpu.use > .9) {
    const otherPoly = next.modules.some(m => !members.has(m.id) && m.type === 'alloc' && m.params.voices > 1);
    const start = otherPoly ? 3 : 5;
    if (alloc.params.voices > start) {
      alloc.params.voices = start;
      budget = check();
    }
  }
  const over = budget.over.filter(i => i.key !== 'cpu');
  if (over.length) return { refusal: over.map(overText).join(', ') };
  if (budget.playbackLines.wtSine) return { refusal: 'Not enough memory for the wave tables.' };
  return { patch: next, cpu: Math.ceil(budget.cpu.use * 100), voices: alloc?.params.voices,
    parked: 'parked' in result ? result.parked : undefined };
}

export function instrumentMenu(editor: Editor, device: DeviceLink, card: number | undefined,
  show: (items: MenuList) => void, say: (message: string) => void): void {
  const patch = editor.patch, candidate = editor.snaps.shown, tracks = swapTracks(patch);
  const current = () => editor.patch === patch && candidate === editor.snaps.shown;
  const changed = () => say('The track changed. Open Change instrument again.');
  const open = (track: Track) => {
    if (!current()) return changed();
    if (track.refusal) return say(track.refusal);
    show({ pending: `Checking ${track.drums ? 'kits' : 'instruments'} for ${track.canonical ?? track.name}…`, load: async visible => {
      try {
        return await choices(track, visible);
      } catch (error) {
        say(`Could not check this track: ${(error as Error).message}`);
        return [];
      }
    } });
  };
  const choices = async (track: Track, visible: () => boolean): Promise<MenuItem[]> => {
    const from = track.canonical ?? track.name;
    const previous = editor.previousInstruments(track.track);
    const names = new Set(previous.keys());
    for (const i of instruments()) if (track.drums ? i.drums : !i.drums && i.harmony) names.add(i.name);
    names.delete(from);
    const choose = (name: string) => {
      const read = () => prepare(patch, track, name, previous, device);
      return device.connected ? device.withCapacity(read) : withPatchCapacity(true, read);
    };
    const fits: MenuItem[] = [], blocked: MenuItem[] = [];
    for (const name of names) {
      // Let the loading row paint, and service input and MIDI between individual graph checks.
      await new Promise<void>(resolve => setTimeout(resolve, 0)); // Promise.withResolvers is newer than our ES2022 target.
      if (!visible() || !current()) return [];
      const option = choose(name);
      if ('refusal' in option) {
        blocked.push({ text: name, run: () => say(`${name}: ${option.refusal}`) });
        continue;
      }
      const cpu = `CPU ${option.cpu}%`;
      const voices = option.voices && option.voices > 1 ? `${option.voices} voices · ` : '';
      const parked = option.parked;
      fits.push({ text: previous.has(name) ? `Restore ${name}` : name, key: `${silentRows(parked)}${voices}${option.cpu > 100 ? 'High ' : ''}${cpu}`, run: () => {
        // MIDI may have edited the current object or a different device may have connected while the menu was open.
        if (!current()) return changed();
        const next = choose(name);
        if ('refusal' in next) return say(next.refusal);
        if ((next.parked ?? 0) > (parked ?? 0)) return changed();
        if (!editor.changeInstrument(next.patch, { track: track.track, from, to: name })) return changed();
        const silent = next.parked ? ' · Unmatched hits kept silent' : '';
        say(`${trackLabel(next.patch, track.track)}: ${name}${silent}${next.cpu > 100 ? ` · CPU estimate ${next.cpu}%` : ''}`);
      } });
    }
    if (blocked.length) fits.push({ text: track.drums ? 'Why are other kits unavailable?' : 'Why are other instruments unavailable?',
      rule: true, run: () => show(blocked) });
    return fits;
  };
  if (card !== undefined) {
    const current = tracks.find(t => t.card === card);
    return current ? open(current) : say('Choose an instrument played by one Steps track.');
  }
  if (!tracks.length) return say('Open a patch with a Steps track first.');
  show(tracks.map((t, i) => ({ text: `${i + 1}. ${trackLabel(patch, t.track)}`, key: t.drums ? t.canonical ?? t.name : t.name, run: () => open(t) })));
}
