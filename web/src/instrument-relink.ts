// SPDX-License-Identifier: GPL-3.0-only
// Matching wiring only makes a suggestion. Preview each selected track against the result of
// the last one in that patch; publish exactly those copies, in a single saved-patches write.
import type { Editor } from './editor';
import { instrumentTrackKey, linkInstrument } from './instrument-assign';
import { sharedInstrumentTracks } from './instrument-extract';
import { portableInstruments } from './instrument-library';
import { fitInstrumentProject } from './instrument-project';
import { trackLabel, type Patch } from './patch';
import type { PortableInstrument } from './portable-instrument';
import { rewriteSaved, savedPatches, type SavedPatch } from './saved';
import { showUndo } from './toast';
import './track-import-ui.css';

interface Choice { patch: Patch; track: number; label: string; box: HTMLInputElement }
interface Preview { current?: Patch; entries: SavedPatch[]; lines: string[]; errors: string[] }

function preview(choices: Choice[], saved: SavedPatch[], sound: PortableInstrument): Preview {
  const plan: Preview = { entries: [], lines: [], errors: [] };
  const changed = new Map<Patch, Patch>();
  for (const { patch, track, label } of choices) {
    const before = changed.get(patch) ?? patch;
    const result = linkInstrument(before, track, sound);
    if ('refusal' in result) {
      plan.errors.push(`${label}: ${result.refusal}`);
      continue;
    }
    changed.set(patch, result.patch);
    const lane = result.patch.modules.find(m => m.id === track)!;
    const n = lane.instrumentLink!.edits.length;
    const group = (result.patch.assemblies?.length ?? 0) > (before.assemblies?.length ?? 0) ? 'group the sound on one card and ' : '';
    plan.lines.push(`${label}: ${group}${n ? `keep ${n} local setting${n === 1 ? '' : 's'}` : 'use the instrument’s settings'}.`);
  }
  for (const [before, patch] of changed) {
    const entry = saved.find(s => s.patch === before);
    try {
      fitInstrumentProject(patch);
      if (entry) plan.entries.push({ ...entry, patch });
      else plan.current = patch;
    } catch (error) {
      plan.errors.push(`${entry ? 'Saved' : 'Open'} · ${before.name}: ${(error as Error).message}`);
    }
  }
  return plan;
}

/** Check both date and contents: a bulk edit need not change a saved patch's date. */
function unchanged(expected: SavedPatch[]): boolean {
  if (!expected.length) return true;
  const now = savedPatches();
  return expected.every(s => JSON.stringify(now.find(e => e.name === s.name)) === JSON.stringify(s));
}

export function reviewInstrumentLinks(editor: Editor, i: PortableInstrument, stopped: () => void, say: (text: string) => void): void {
  const open = editor.patch, candidate = editor.snaps.shown, saved = savedPatches();
  const library = portableInstruments(), sound = library.find(s => s.id === i.id);
  if (!sound || sound.revision !== i.revision) return say('The instrument changed. Open it again in Instruments.');
  const el = <K extends keyof HTMLElementTagNameMap>(tag: K, text = '', className = '') =>
    Object.assign(document.createElement(tag), { textContent: text, className });
  const choices: Choice[] = [];
  for (const { patch, track } of sharedInstrumentTracks(sound.source, [open, ...saved.map(s => s.patch)])) {
    const lane = patch.modules.find(m => m.id === track)!, link = lane.instrumentLink;
    if (link?.id === sound.id && link.revision === sound.revision) continue;
    const key = instrumentTrackKey(patch, track);
    const prior = link ? ` (replace link to ${library.find(s => s.id === link.id)?.name ?? link.id}, revision ${link.revision})` : '';
    const label = `${patch === open ? 'Open' : 'Saved'} · ${patch.name} · ${key ? `Track ${key}` : 'No black key'} · ${trackLabel(patch, track)}${prior}`;
    const box = el('input');
    box.type = 'checkbox';
    choices.push({ patch, track, box, label });
  }
  if (!choices.length) return say(`No other tracks in this browser match the wiring of ${sound.name}.`);
  const original = JSON.stringify(open), version = JSON.stringify(sound);
  const dialog = el('dialog', '', 'help sync-ask track-import');
  const body = el('div', '', 'sync-ask-body'), heading = el('h2', `Link tracks to ${sound.name}`);
  heading.id = 'instrument-link-title';
  dialog.setAttribute('aria-labelledby', heading.id);
  const status = el('p');
  status.setAttribute('role', 'alert');
  const actions = el('div', '', 'sync-ask-actions'), cancel = el('button', 'Cancel');
  cancel.onclick = () => dialog.close();
  const notice = (e: unknown) => e instanceof Error ? e.message : String(e);
  const review = el('button', 'Review changes', 'primary');
  const list = choices.map(({ label, box }) => {
    const row = el('label');
    row.append(box, ` ${label}`);
    box.onchange = () => { review.disabled = !choices.some(c => c.box.checked); };
    return row;
  });
  function choose() {
    status.textContent = '';
    review.disabled = !choices.some(c => c.box.checked);
    actions.replaceChildren(review, cancel);
    body.replaceChildren(heading, el('p', 'These tracks have the same wiring. Choose which should follow future updates to this instrument. Each keeps its own settings and music.'),
      el('p', 'Open and saved copies are separate. Only checked tracks will change.', 'muted'), ...list, status, actions);
    cancel.focus();
  }
  function apply(plan: Preview) {
    try {
      stopped();
      const before = saved.filter(s => plan.entries.some(e => e.name === s.name));
      if (plan.current && (editor.snaps.shown !== candidate || editor.patch !== open || JSON.stringify(open) !== original) ||
          !unchanged(before) || JSON.stringify(portableInstruments().find(s => s.id === i.id)) !== version)
        throw new Error('A patch or the instrument changed. Close this review and start again.');
      // Storage may refuse the whole batch; never touch the editor in that case.
      const old = plan.entries.length ? rewriteSaved(plan.entries) : [];
      if (!old) throw new Error('The browser could not save the links. Free some space and try again.');
      if (plan.current && !editor.installPatch(plan.current)) {
        if (old.length && !rewriteSaved(old)) throw new Error('The open edit blocked linking and the browser could not restore the saved copies.');
        throw new Error('Finish the open edit before linking tracks.');
      }
      dialog.close();
      const live = plan.current && JSON.stringify(editor.patch);
      const written = old.length ? savedPatches().filter(s => old.some(e => s.name === e.name)) : [];
      const n = plan.lines.length;
      const text = `Linked ${n} track${n === 1 ? '' : 's'} to ${i.name}.`;
      say(text);
      showUndo(text, () => {
        try {
          stopped();
          if (plan.current && (editor.patch !== plan.current || editor.snaps.shown !== candidate || JSON.stringify(editor.patch) !== live) ||
              written.length !== old.length || !unchanged(written)) return say('A linked patch changed. Undo would overwrite later edits.');
          if (old.length && !rewriteSaved(old)) return say('The browser could not restore the saved copies. The links are unchanged.');
          if (plan.current) editor.undo();
          say('Restored the previous track links.');
        } catch (e) { say(notice(e)); }
      });
    } catch (e) { status.textContent = notice(e); }
  }
  review.onclick = () => {
    const selected = choices.filter(c => c.box.checked);
    if (!selected.length) return;
    let plan: Preview;
    try { plan = preview(selected, saved, sound); }
    catch (e) { status.textContent = notice(e); return; }
    const back = el('button', 'Back'), go = el('button', 'Apply links', 'primary');
    back.onclick = choose;
    go.onclick = () => apply(plan);
    actions.replaceChildren(...plan.errors.length ? [] : [go], back, cancel);
    const details = el('ul');
    details.append(...plan.lines.map(line => el('li', line)));
    status.textContent = '';
    body.replaceChildren(heading, el('p', `Revision ${sound.revision}. Future updates to ${sound.name} will also update these tracks.`), ...plan.lines.length ? [details] : [],
      ...plan.errors.length ? [el('h3', 'Cannot link these tracks'), ...plan.errors.map(s => el('p', s)), el('p', 'Go back and uncheck them to continue.')] : [
        ...(plan.current ? [el('p', 'The open patch changes in the editor.')] : []),
        ...(plan.entries.length ? [el('p', `Apply links overwrites ${plan.entries.length} saved ${plan.entries.length === 1 ? 'patch' : 'patches'} in this browser.`)] : []),
        el('p', 'No music changes. Nothing is sent to the FM-1.', 'muted'),
      ], status, actions);
    back.focus();
  };
  dialog.append(body);
  dialog.addEventListener('close', () => dialog.remove(), { once: true });
  document.body.append(dialog);
  choose();
  dialog.showModal();
  cancel.focus();
}
