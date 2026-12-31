// SPDX-License-Identifier: GPL-3.0-only
// Import patch as track: choose a patch, read what the import does, then approve it. Nothing changes before that.
import { allModules, assembliesOf, assemblyOf, drawers, effectsOf, parentOf } from './assembly';
import { readFm1Bin } from './bank';
import type { DeviceLink } from './device';
import type { Editor } from './editor';
import type { MenuItem, MenuList } from './menu';
import { DEFS } from './modules';
import { trackLabel, validatePatch, type Patch } from './patch';
import { adjustText, deviceBudget, kb, lineAdjustments, lineChanges, lineLocation, overText, patternOneSpills, withPatchCapacity, type Budget } from './patchbin';
import { readLabel } from './patch-reader';
import { PAYLOAD_MAX, storePlan, withLinks } from './pattern-store';
import { holdsPatch, slotLabel } from './protocol';
import { savedPatches } from './saved';
import { importTrack } from './track-import';
import './track-import-ui.css';

/** `notes`: what reading the patch could not bring back */
export interface TrackSource { name: string; from: string; patch: Patch; notes?: string[] }
export interface ImportHost {
  editor: Editor;
  device: DeviceLink;
  live: () => boolean;
  show: (items: MenuList) => void;
  say: (text: string) => void;
}
/** `patch` only when the import can go ahead */
export interface ImportPlan { patch?: Patch; label?: string; sections: [heading: string, lines: string[]][] }

const count = (n: number, one: string): string => `${n} ${one}${n === 1 ? '' : 's'}`;

/** what arrives with the new track, read from the merged patch itself */
function arrivals(p: Patch, next: Patch): { label: string; lines: string[] } {
  const had = new Set(p.modules.map(m => m.id)), cards = new Set(assembliesOf(p).map(a => a.id));
  const tracks = next.modules.filter(m => m.type === 'steps' && !had.has(m.id));
  const lines = tracks.map(t => {
    const patterns = [t, ...t.patterns ?? []];
    const locks = patterns.reduce((n, x) => n + (x?.locks?.length ?? 0), 0);
    return `Track ${trackLabel(next, t.id)}: ${count(patterns.filter(x => x?.notes?.length).length, 'pattern')} with notes, ${count(locks, 'P-lock')}`;
  });
  for (const a of assembliesOf(next)) {
    if (cards.has(a.id) || a.drawer || a.chain || parentOf(next, a.id)) continue;
    const members = new Set(allModules(next, a));
    const voices = next.modules.reduce((n, m) => n + (m.type === 'alloc' && members.has(m.id) ? m.params.voices : 0), 0);
    lines.push(`Instrument ${a.label}${voices ? `: ${count(voices, 'voice')}` : ''}`);
  }
  const effects = drawers(next).filter(d => !cards.has(d.id)).flatMap(d => effectsOf(next, d));
  lines.push(`FX drawer: ${effects.map(e => e.label + (e.bypass ? ' (off)' : '')).join(', ') || 'no effects'}`);
  return { label: tracks.map(t => trackLabel(next, t.id)).join(', '), lines };
}

/** what the FM-1 gives a line effect after the import, where that differs from before it */
function memoryChanges(next: Patch, before: Budget, after: Budget): string[] {
  const old = new Map(before.playbackLines.modules.map(u => [u.id, u]));
  const changes = lineChanges(after.playbackLines).flatMap(u => {
    const was = old.get(u.id), name = lineLocation(next, u.id).join(', ');
    if (u.parked) return was?.parked ? [] : [`${name}: it is off, so the FM-1 gives its memory to other effects. It cannot be switched on again until you free memory`];
    const from = was?.effectiveMs ?? u.savedMs;
    if (u.effectiveMs !== undefined && from !== undefined)
      return u.effectiveMs === from ? [] : [`${name}: the longest delay time becomes ${u.effectiveMs} ms (now ${from} ms)`];
    const bytes = was?.bytes ?? u.savedBytes;
    return bytes === u.bytes ? [] : [`${name}: its memory becomes ${kb(u.bytes)} KB (now ${kb(bytes)} KB)`];
  });
  return [...new Set(changes)]; // (the two sides of a stereo effect read the same)
}

/** the settings that free the most effect memory, by the names the cards show */
function memoryTips(p: Patch, next: Patch, budget: Budget): string[] {
  const had = new Set(p.modules.map(m => m.id));
  // One row can set both sides of a stereo effect: one tip per card, with what both free.
  const tips = new Map<string, { tip: string; bytes: number }>();
  for (const a of lineAdjustments(budget.playbackLines)) {
    const where = [...lineLocation(next, a.module).slice(1), ...had.has(a.module) ? [] : ['in the patch you are importing']];
    const tip = adjustText(next, a) + (where.length ? ` (${where.join(', ')})` : '');
    const key = `${tip} ${assemblyOf(next, a.module)?.id ?? `m${a.module}`}`;
    tips.set(key, { tip, bytes: (tips.get(key)?.bytes ?? 0) + a.frees });
  }
  return [...tips.values()].sort((a, b) => b.bytes - a.bytes).slice(0, 3).map(({ tip, bytes }) => `${tip}. Frees up to ${kb(bytes)} KB`);
}

/** Merge and measure without touching the open patch. */
export function planImport(p: Patch, source: TrackSource, device: DeviceLink): ImportPlan {
  const result = importTrack(p, source.patch);
  if ('refusal' in result) return { sections: [['Cannot import', [result.refusal]]] };
  const next = result.patch;
  const read = (): ImportPlan => {
    const allocation = device.connected ? device.bufferAllocation : 1, store = device.budgetStore;
    const measure = (x: Patch) => {
      const projected = deviceBudget(x, allocation, store);
      if (store === 'assume' || projected.over.some(i => i.key !== 'cpu')) return projected;
      // As in DeviceLink.storeFirst, even an empty store cannot take an oversized payload.
      // Count those patterns inline, leaving only the storable ones linked for this measurement.
      const { put, links } = storePlan(x, [], x.name, store === 'spill' && patternOneSpills(x));
      if (!put.some(e => e.payload.length > PAYLOAD_MAX)) return projected;
      for (const e of put) if (e.payload.length <= PAYLOAD_MAX)
        for (const p of e.ps) links[p] = { id: p + 1, hash: e.hash };
      return deviceBudget(withLinks(x, links), allocation);
    };
    const before = measure(p), after = measure(next);
    // The CPU figure is an estimate that reads high: it warns, as it does for a groovebox. Hard limits refuse.
    const over = after.over.filter(i => i.key !== 'cpu');
    const why = over.map(overText);
    if (after.playbackLines.wtSine) why.push('Not enough memory for the wave tables');
    if (why.length) {
      if (over.some(i => before.over.some(b => b.key === i.key))) why.push('The open patch is already over a limit without the new track');
      const tips = over.some(i => i.key === 'memory') ? memoryTips(p, next, after) : [];
      return { sections: [['Does not fit the FM-1', why], ['To make room', tips]] };
    }
    const cpu = Math.round(after.cpu.use * 100), { label, lines } = arrivals(p, next);
    const check = [...source.notes ?? [], ...result.warnings, ...memoryChanges(next, before, after)];
    if (after.cpu.use > 1) check.push('This may be too much for the FM-1 to play at once. If notes drop out, try fewer voices.');
    return { patch: next, label, sections: [['Comes over', lines], ['What changes', check],
      ['After the import', [`Effect and patch memory: ${kb(after.playbackLines.used)} of ${kb(after.playbackLines.max)} KB`, `CPU estimate: ${cpu} %`]]] };
  };
  return device.connected ? device.withCapacity(read) : withPatchCapacity(true, read);
}

/** the approval dialog; Import installs exactly what it lists, as one undo step */
export function reviewImport(host: ImportHost, source: TrackSource): void {
  const { editor, device, live, say } = host;
  const make = () => {
    const plan = planImport(editor.patch, source, device);
    const sends = live() ? 'Live sync is on: Import track also sends the changed patch to the FM-1.' : 'Only the open patch changes. Nothing is sent to the FM-1.';
    const shown = [editor.snaps.current, plan.sections, plan.patch && sends];
    return { plan, sends, key: JSON.stringify(shown) };
  };
  let now = make();
  const dialog = document.createElement('dialog');
  dialog.className = 'help sync-ask track-import';
  dialog.setAttribute('aria-labelledby', 'track-import-title');
  const form = document.createElement('form');
  form.method = 'dialog';
  form.className = 'sync-ask-body';
  dialog.append(form);
  const el = <K extends keyof HTMLElementTagNameMap>(tag: K, text = '', className = ''): HTMLElementTagNameMap[K] =>
    Object.assign(document.createElement(tag), { textContent: text, className });
  const draw = (notice = ''): void => {
    const { plan, sends } = now;
    const title = el('h2', 'Import patch as track');
    title.id = 'track-import-title';
    const actions = el('div', '', 'sync-ask-actions'), cancel = el('button', plan.patch ? 'Cancel' : 'Close');
    if (plan.patch) {
      const go = el('button', 'Import track', 'primary');
      go.type = 'button';
      go.onclick = approve;
      actions.append(go);
    }
    actions.append(cancel);
    const alert = el('p', notice);
    alert.setAttribute('role', 'alert');
    form.replaceChildren(title, el('p', `${source.name} · ${source.from}`, 'muted'), ...notice ? [alert] : [],
      ...plan.sections.filter(([, lines]) => lines.length).flatMap(([heading, lines]) => {
        const list = el('ul');
        list.append(...lines.map(line => el('li', line)));
        return [el('h3', heading), list];
      }), ...plan.patch ? [el('p', sends, 'muted')] : [], actions);
    if (dialog.open) cancel.focus();
  };
  const approve = (): void => {
    // The FM-1 can edit the patch, connect or disconnect behind the dialog. Approval covers only what it showed.
    const again = make(), same = again.key === now.key;
    now = again;
    if (!same) return draw('The open patch or the FM-1 changed. Read this again before importing.');
    if (!editor.installPatch(now.plan.patch!)) return draw('Another edit is still open. Finish it, then import.');
    dialog.close();
    say(`Imported ${source.name} as ${now.plan.label}. Ctrl/Cmd+Z undoes it.`);
  };
  draw();
  dialog.addEventListener('close', () => dialog.remove(), { once: true });
  document.body.append(dialog);
  dialog.showModal();
  form.querySelector<HTMLButtonElement>('button:not([type])')?.focus();
}

/** slot `slot` read back from the FM-1, which keeps its copy. Refused when a stored pattern it links does not come over */
export async function slotSource(device: Pick<DeviceLink, 'readSlotBin' | 'getPattern'>, slot: number, name: string): Promise<TrackSource> {
  const bin = await device.readSlotBin(slot);
  let missing = 0;
  const read = bin && await readFm1Bin({ getPattern: async id => {
    const pattern = await device.getPattern(id).catch(() => null);
    if (!pattern) missing++;
    return pattern;
  } }, bin, name);
  if (!read) throw new Error('the FM-1 did not send a patch this editor can read');
  if (missing) throw new Error(`${count(missing, 'stored pattern')} could not be read from the FM-1. Try again`);
  const notes = read.exact ? [] : ['The editor could not rebuild every detail of the patch on the FM-1. Compare the sound after importing.'];
  return { name, from: `FM-1 slot ${slotLabel(slot)}. ${readLabel(read)}`, patch: read.patch, notes };
}

/** the menu of sources: Your patches, a file, a slot of the connected FM-1 */
export function importTrackMenu(host: ImportHost): void {
  const { device, show, say } = host;
  const failed = (name: string, e: unknown): void => say(`Could not import ${name}: ${(e as Error).message}`);
  const review = (source: TrackSource): void => {
    try {
      reviewImport(host, source);
    } catch (e) {
      failed(source.name, e);
    }
  };
  const file = (): void => {
    const input = Object.assign(document.createElement('input'), { type: 'file', accept: '.json,application/json' });
    input.onchange = async () => {
      const f = input.files?.[0];
      if (!f) return;
      try {
        const patch = validatePatch(JSON.parse(await f.text()), DEFS);
        review({ name: patch.name || f.name, from: f.name, patch });
      } catch (e) {
        failed(f.name, e);
      }
    };
    input.click();
  };
  const slot = (s: number, name: string): void => show({ pending: `Reading slot ${slotLabel(s)} from the FM-1…`, load: async visible => {
    try {
      const source = await slotSource(device, s, name);
      if (visible()) setTimeout(() => review(source)); // (the menu closes first)
    } catch (e) {
      failed(name, e);
    }
    return [];
  } });
  const slots = (): void => show({ pending: 'Reading the FM-1’s slots…', load: async () => {
    try {
      const bank = await device.readBank();
      const held = bank.filter(holdsPatch);
      if (!held.length) say(bank.some(s => s.protected)
        ? 'No patches to import. Instruments and linked projects are not patches.'
        : 'The FM-1 has no stored patches.');
      return held.map((s): MenuItem => ({ text: s.name || '(no name)', key: slotLabel(s.slot), run: () => slot(s.slot, s.name) }));
    } catch (e) {
      say(`Could not read the FM-1’s slots: ${(e as Error).message}`);
      return [];
    }
  } });
  const saved = savedPatches();
  show([
    { text: 'From Your patches ▸', disabled: saved.length ? undefined : 'Your patches is empty. Save a patch first.',
      run: () => show(saved.map(s => ({ text: s.name, run: () => review({ name: s.name, from: 'Your patches', patch: s.patch }) }))) },
    { text: 'From a .json file…', run: file },
    { text: 'From an FM-1 slot ▸', disabled: !device.connected ? 'Connect the FM-1 first.' : device.readsSlots ? undefined : 'This FM-1 cannot send patches back. Update its firmware first.',
      run: slots },
  ]);
}
