// SPDX-License-Identifier: GPL-3.0-only
// Parked events stay silent until their original sound returns or the musician explicitly gives one a new target.
import { trackDrumRows } from './drum-rows';
import type { Editor } from './editor';
import { instrumentTrackKey, parkedLockTargets, remapParked } from './instrument-assign';
import { fitInstrumentProject } from './instrument-project';
import { NOTE_NAMES, trackLabel, type Patch } from './patch';

export function reviewParked(editor: Editor, track: number, stopped: () => void, say: (message: string) => void): void {
  const p = editor.patch;
  const music = p.modules.find(m => m.type === 'steps' && m.id === track)?.parkedMusic;
  if (!music || !music.notes.length && !music.locks.length) return say('This track has no parked notes or locks.');
  stopped();
  const before = JSON.stringify(p);
  const key = instrumentTrackKey(p, track);
  const dialog = document.createElement('dialog');
  dialog.className = 'help sync-ask';
  dialog.setAttribute('aria-labelledby', 'parked-title');
  dialog.innerHTML = `<form class="sync-ask-body" method="dialog">
    <h2 id="parked-title"></h2>
    <p>These events are silent. Choose one to play on this instrument, or leave it parked for a matching sound.</p>
    <label for="parked-event">Parked event</label><select id="parked-event"></select>
    <label for="parked-target">Play as</label><select id="parked-target"></select>
    <p role="status"></p><p class="muted">Only the open patch changes. Ctrl/Cmd+Z undoes the change.</p>
    <div class="sync-ask-actions"><button type="button" class="primary" disabled>Remap event</button><button>Cancel</button></div>
  </form>`;
  dialog.querySelector('form')!.style.overflowY = 'auto';
  dialog.querySelector('h2')!.textContent = `Parked music · ${key ? `Track ${key}` : trackLabel(p, track)}`;
  const [event, target] = dialog.querySelectorAll('select');
  const [apply, cancel] = dialog.querySelectorAll('button');
  const preview = dialog.querySelector<HTMLElement>('[role=status]')!;
  const position = (pattern: number, at: number) => `Pattern ${pattern + 1}, step ${at + 1}`;
  for (const { pattern, hit, role } of music.notes) {
    event.add(new Option(`${position(pattern, hit.at)} · ${role ? role + ' ' : ''}${NOTE_NAMES[hit.note]} · velocity ${hit.vel}`));
  }
  for (const { pattern, lock, owner } of music.locks) {
    const from = owner === undefined ? '' : `${trackLabel(p, owner)} · `;
    const type = lock.motion === undefined ? 'P-lock' : `Motion +${lock.motion & 7}/8`;
    event.add(new Option(`${from}${position(pattern, lock.at)} · ${type} · ${lock.param} = ${lock.value}`));
  }
  // Different rows on a kit can share one key. Choosing that note will sound all of them.
  const notes = new Map<number, string>();
  if (music.notes.length) {
    for (const { note, name } of trackDrumRows(p, track)) {
      const other = notes.get(note);
      notes.set(note, other ? `${other} + ${name}` : `${NOTE_NAMES[note]} · ${name}`);
    }
    if (!notes.size) NOTE_NAMES.forEach((name, note) => notes.set(note, `${name} · ${note}`));
  }
  let approved: Patch | undefined;
  const reset = (text: string): void => {
    approved = undefined;
    apply.disabled = true;
    preview.textContent = text;
  };
  const choose = (): void => {
    const i = event.selectedIndex;
    const index = i - music.notes.length;
    const controls = index >= 0 ? parkedLockTargets(p, track, index) : [];
    target.replaceChildren(new Option(index < 0 ? 'Choose a note…' : 'Choose a control…', ''));
    if (index < 0) for (const [note, name] of notes) target.add(new Option(name, String(note)));
    else controls.forEach((control, n) => target.add(new Option(control.label, String(n))));
    target.disabled = target.length === 1;
    reset(target.disabled ? 'No control on this instrument can play that value. The lock stays parked.' : 'Choose a destination to preview the change.');
    target.onchange = () => {
      reset('Choose a destination to preview the change.');
      if (!target.value) return;
      const selection = index < 0 ? { kind: 'note' as const, index: i, note: Number(target.value) }
        : { kind: 'lock' as const, index, ...controls[Number(target.value)] };
      const result = remapParked(p, track, selection);
      if ('refusal' in result) return reset(result.refusal);
      try {
        fitInstrumentProject(result.patch);
      } catch (error) {
        return reset(error instanceof Error ? error.message : String(error));
      }
      approved = result.patch;
      preview.textContent = `${event.options[i].text} → ${target.selectedOptions[0].text}. ${result.parked} left parked.`;
      apply.disabled = false;
    };
  };
  event.onchange = choose;
  choose();
  apply.onclick = () => {
    if (!approved) return;
    try {
      stopped();
    } catch (error) {
      return reset(error instanceof Error ? error.message : String(error));
    }
    // A device update or another edit can change the event at this index, even while the dialog is modal.
    if (editor.patch !== p || JSON.stringify(p) !== before) {
      dialog.close();
      return say('The patch changed. Open parked music again to review the current events.');
    }
    if (!editor.installPatch(approved)) return reset('Finish the current edit, then choose the destination again.');
    dialog.close();
    say(`Remapped ${preview.textContent} Ctrl/Cmd+Z undoes it.`);
  };
  dialog.addEventListener('close', () => dialog.remove(), { once: true });
  document.body.append(dialog);
  dialog.showModal();
  cancel.focus();
}
