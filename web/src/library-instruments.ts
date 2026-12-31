// SPDX-License-Identifier: GPL-3.0-only
import { assembliesOf, parentOf } from './assembly';
import type { LibrarySection } from './bank';
import type { DeviceLink } from './device';
import { presetsOf } from './device-presets';
import type { Editor } from './editor';
import { instrumentRoute } from './groove-swap';
import { addInstrument, assignInstrument, instrumentTrackKey } from './instrument-assign';
import { openInstrumentCanvas } from './instrument-canvas';
import { extractAssembly, extractInstrument } from './instrument-extract';
import { reviewInstrumentLinks } from './instrument-relink';
import { reviewParked } from './instrument-remap';
import { FM1_PRESETS } from './presets';
import { deleteInstrument, exportInstrument, forkInstrumentFile, newInstrumentId, parseInstrument, planInstrumentSave, portableInstruments } from './instrument-library';
import { factoryInstrument, fitInstrumentProject, reassignLinked, refreshLinked } from './instrument-project';
import { instrumentRecord, readInstrumentRecord, requiredSamples } from './instrument-record';
import { parseInstrumentArchive } from './instrument-archive';
import { libRow } from './library-row';
import { DEFS } from './modules';
import { trackLabel, validatePatch, type ModuleInst, type Patch } from './patch';
import { PATCH_HALF } from './patchbin';
import type { PortableInstrument } from './portable-instrument';
import { devicePresetName, holdsPatch, slotLabel } from './protocol';
import { savedPatches } from './saved';

interface Events { live(): boolean; toPatch(): void; invite(): void; say(text: string): void }
const el = <K extends keyof HTMLElementTagNameMap>(tag: K, text = '', className = '') =>
  Object.assign(document.createElement(tag), { textContent: text, className });
function group(cls: string, ...kids: Node[]) {
  const box = el('div', '', cls);
  box.append(...kids);
  return box;
}
function sourceSound(source: Patch, name: string, previous?: PortableInstrument): PortableInstrument {
  const card = assembliesOf(source).find(a => !parentOf(source, a.id) && !a.drawer);
  if (!card) throw new Error('Expose the instrument’s controls on a card first.');
  const id = previous?.id ?? newInstrumentId();
  const presets = previous?.presets ?? presetsOf(source, card).map(p => ({ ...p, instrument: id }));
  card.instrument = id;
  return { format: 'matryoshka-instrument', version: 1, id, name: name.trim(), revision: previous?.revision ?? 1,
    kind: source.modules.some(m => m.type === 'drummap') ? 'kit' : 'melodic', source, presets };
}

export function buildInstrumentsSection(root: HTMLElement, editor: Editor, device: DeviceLink, ev: Events): LibrarySection {
  const list = el('div', '', 'bank-list'), remote = el('div', '', 'instrument-review');
  const note = (text: string) => el('p', text, 'muted');
  const state = el('p', '', 'muted');
  const names = new Map<string, string>();
  let connection = 0;
  let updatePrice: (() => void) | undefined;
  function show(...nodes: Node[]) {
    updatePrice = undefined;
    const reveal = root.contains(document.activeElement) || document.querySelector('.instrument-canvas[open]');
    remote.replaceChildren(...nodes);
    if (reveal) remote.scrollIntoView({ block: 'nearest' });
  }
  const message = el('p', '', 'muted lib-status');
  message.setAttribute('role', 'status');
  const say = (s: string) => { message.textContent = s; ev.say(s); };
  const report = (e: unknown) => say(e instanceof Error ? e.message : String(e));
  const button = (title: string, run: () => unknown, cls = '') => {
    const b = el('button', title, cls);
    b.type = 'button';
    b.onclick = async () => {
      b.disabled = true;
      try { await run(); } catch (e) { report(e); } finally {
        b.disabled = false;
        if (b === readBank || b === readSounds || b === exportSounds) updateConnection();
      }
    };
    return b;
  };
  const projects = () => [editor.patch, ...savedPatches().map(s => s.patch)];
  const stopped = () => {
    if (ev.live() || editor.playing || editor.recOn || device.running) throw new Error('Stop playback and recording, then turn Live off first.');
  };
  function save(i: PortableInstrument, afterSave: (sound: PortableInstrument) => void = showSaved): void {
    const all = projects(), choices = new Map<string, 'incoming' | 'local' | 'both'>();
    i.source.name = i.name;
    const previous = portableInstruments().find(s => s.id === i.id);
    let plan = planInstrumentSave(i, all, reassignLinked);
    for (const name of plan.conflicts) {
      const action = window.prompt(`“${name}” differs. Type both to keep both, local to keep this browser’s preset, or incoming to replace it.`, 'both');
      if (action !== 'local' && action !== 'both' && action !== 'incoming') throw new Error('No presets changed.');
      choices.set(name, action);
    }
    if (choices.size) plan = planInstrumentSave(i, all, reassignLinked, choices);
    if (previous) {
      const songs = plan.affected.map(x => `${x.before === editor.patch ? 'Open' : 'Saved'} · ${x.before.name}`).join('\n');
      if (plan.errors.length || !confirm(`Update ${i.name} in this browser?${songs ? `\nChanges the sound in: ${songs}.` : ''}\nCancel to save as a new instrument instead.`)) {
        const name = prompt([...plan.errors, 'Name the independent copy, or cancel to keep everything unchanged.'].join('\n'), `${i.name} 2`);
        if (!name?.trim()) throw new Error('Nothing changed.');
        return save(forkInstrumentFile(i, name), afterSave);
      }
    }
    if (plan.errors.length) throw new Error(plan.errors.join('\n'));
    const current = plan.affected.find(x => x.before === editor.patch);
    if (current) stopped();
    plan.commit();
    if (current && !editor.installPatch(current.after)) say('The instrument was saved. Finish the current edit and reopen the project to hear the update.');
    else say(`${i.name} saved in Instruments.`);
    afterSave(plan.instrument);
  }
  function showSaved(i: PortableInstrument) {
    refreshList();
    inspect(i);
  }
  function checkRevision(i: PortableInstrument) {
    if (!i.id.startsWith('f:') && portableInstruments().find(s => s.id === i.id)?.revision !== i.revision)
      throw new Error('This instrument changed in another tab. Reopen Instruments before continuing.');
  }
  function create(i?: PortableInstrument) {
    stopped();
    openInstrumentCanvas(editor, source => {
      if (i) checkRevision(i);
      save(sourceSound(source, source.name, i));
    }, i?.source);
  }
  function trackName(p: Patch, lane: ModuleInst) {
    const label = trackLabel(p, lane.id);
    const id = lane.instrumentLink?.id;
    const linked = id?.startsWith('f:') ? id.slice(2) : id && names.get(id);
    const card = linked ? undefined : instrumentRoute(p, lane).route?.card;
    const name = linked || card?.label || card?.name;
    if (!name || name === label) return label;
    return label === `TRACK ${instrumentTrackKey(p, lane.id)}` ? name : `${label} · ${name}`;
  }
  function assign(i: PortableInstrument, key: number) {
    stopped();
    checkRevision(i);
    const p = editor.patch, lane = p.modules.find(m => m.type === 'steps' && instrumentTrackKey(p, m.id) === key);
    const result = lane ? assignInstrument(p, lane.id, i) : addInstrument(p, key, i);
    if ('refusal' in result) throw new Error(result.refusal);
    const load = fitInstrumentProject(result.patch);
    const parked = result.parked ? `\n${result.parked} unmatched events will stay silent until a compatible sound returns.` : '';
    const change = lane ? `Replace the sound and FX on track ${key} (${trackName(p, lane)}) with “${i.name}”?`
      : `Add “${i.name}” to empty track ${key}?`;
    if (!confirm(`${change}\nOpen patch: ${p.name}. CPU estimate: ${load}%.${parked}\nSaved patches and the FM-1 won’t change.`)) return;
    if (!editor.installPatch(result.patch)) throw new Error('Finish the open edit first.');
    ev.toPatch();
    ev.say(`${i.name} on track ${key}. Ctrl/Cmd+Z undoes it.`);
  }
  function extract(result: ReturnType<typeof extractInstrument>) {
    if ('refusal' in result) throw new Error(result.refusal);
    stopped();
    openInstrumentCanvas(editor, source => save(sourceSound(source, source.name)), result.source, true);
  }
  function scan(p: Patch, title: string) {
    const tracks = p.modules.filter(m => m.type === 'steps').map(m => {
      const actions = [button('Extract…', () => extract(extractInstrument(p, m.id)))];
      if (p === editor.patch && m.parkedMusic) {
        const count = m.parkedMusic.notes.length + m.parkedMusic.locks.length;
        actions.push(button(`Remap ${count} silent events…`, () => reviewParked(editor, m.id, stopped, say)));
      }
      const key = instrumentTrackKey(p, m.id);
      return libRow('', [el('strong', key ? `Track ${key}` : 'No black key'), trackName(p, m)], actions);
    });
    const cards = assembliesOf(p).filter(a => !a.drawer && !a.chain && !parentOf(p, a.id)).map(a =>
      libRow('', [a.label || a.name], [button('Extract card…', () => extract(extractAssembly(p, a.id)))]));
    show(el('h3', title), ...(tracks.length || cards.length) ? [
      note('Extract opens a copy to play and name. Save instrument keeps the sound and its FX in this browser. Music stays in the original patch.'),
      ...tracks.length ? [group('bank-list', ...tracks)] : [],
      ...cards.length ? [el('h3', 'Individual cards'), group('bank-list', ...cards)] : [],
    ] : [note('No tracks or instrument cards here. Choose another patch or create a new instrument.')]);
  }
  async function scanBank() {
    if (!device.connected || !device.readsSlots) throw new Error('Connect an FM-1 that supports reading patches.');
    const bank = await device.readBank();
    const rows = bank.filter(holdsPatch).map(s => libRow('', [`${slotLabel(s.slot)} · ${s.name}`], [button('Review tracks', async () => {
      const { slotSource } = await import('./track-import-ui');
      const source = await slotSource(device, s.slot, s.name);
      if (source.notes?.length && !confirm(source.notes.join('\n'))) return;
      scan(source.patch, `FM-1 · ${slotLabel(s.slot)} · ${s.name}`);
    })]));
    show(el('h3', 'FM-1 bank'), rows.length ? group('bank-list', ...rows) : note('No readable patches in this bank.'));
  }
  function destination(i: PortableInstrument) {
    const p = editor.patch;
    const tracks = new Map(p.modules.filter(m => m.type === 'steps').map(m => [instrumentTrackKey(p, m.id), m]));
    const key = el('select', '', 'lib-factory'); key.ariaLabel = 'Destination track';
    let firstEmpty = 0;
    for (let n = 1; n <= 11; n++) {
      const lane = tracks.get(n);
      if (!lane && !firstEmpty) firstEmpty = n;
      key.add(new Option(`Track ${n} · ${lane ? trackName(p, lane) : 'empty'}`, String(n)));
    }
    if (firstEmpty) key.value = String(firstEmpty);
    const apply = button('', () => {
      if (editor.patch !== p) throw new Error('The open patch changed. Choose the track again.');
      assign(i, Number(key.value));
    }, 'primary');
    const hint = note('');
    const update = () => {
      const occupied = tracks.has(Number(key.value));
      apply.textContent = occupied ? 'Replace sound…' : 'Add track…';
      hint.textContent = occupied ? 'Replaces this track’s sound and FX. Keeps its music, arpeggiator, harmonizer and mix.'
        : 'Adds a track with no music. Track numbers match the black keys in MODERN.';
    };
    update();
    key.onchange = update;
    return group('instrument-target', el('h3', `Open patch · ${p.name}`), group('toolbar', key, apply), hint);
  }
  function inspect(i: PortableInstrument) {
    const heading = el('strong', i.name, 'instrument-name');
    if (i.id.startsWith('f:')) {
      show(heading, destination(i), button('Audition & save a copy…', () => extract({ source: structuredClone(i.source), kind: i.kind })));
      return;
    }
    const checked = i.presets.map(p => {
      const box = el('input'); box.type = 'checkbox';
      const name = devicePresetName(p.name);
      const label = el('label');
      label.append(box, name === p.name ? name : `${p.name} → ${name || 'needs a name'}`);
      return { box, label, p: { ...p, name } };
    });
    const selected = () => ({ ...i, presets: checked.filter(x => x.box.checked).map(x => x.p) });
    const cost = el('p', '', 'muted');
    const transfer = el('fieldset', '', 'instrument-transfer');
    const send = el('button', 'Send instrument…', 'primary');
    send.type = 'button';
    send.onclick = async () => {
      try {
        stopped();
        checkRevision(i);
        const sound = selected(), required = requiredSamples(sound);
        const bytes = instrumentRecord(sound);
        const slots = bytes.length > PATCH_HALF ? 'two free bank slots' : 'one free bank slot';
        if (!confirm(`Store “${i.name}” and ${sound.presets.length} presets on the FM-1?\nThis uses ${slots}. It won’t replace an instrument or assign a track.\n\nUser instruments and linked projects block firmware installs and bank backups. Choose Read instruments to remove unused sounds. This editor can’t remove linked projects or sounds still in use.`)) return;
        transfer.disabled = true;
        const target = connection;
        if (required.length) {
          const have = await device.listSamples();
          const missing = required.filter(n => !have.some(s => s.num === n && s.whole));
          if (missing.length) throw new Error(`Send samples ${missing.join(', ')} first from Library › Samples.`);
        }
        if (target !== connection || !device.takesInstruments) throw new Error('The connection changed. Check the FM-1 before sending.');
        stopped();
        await device.sendInstrument(bytes);
        say(`${i.name} stored. In MODERN, hold ENV, press the track’s black key and turn PRESET to choose the sound.`);
      } catch (e) { report(e); } finally { transfer.disabled = false; }
    };
    function price() {
      send.disabled = true;
      try {
        const sound = selected();
        const n = instrumentRecord(sound).length, required = requiredSamples(sound);
        cost.textContent = `${sound.presets.length} presets · ${n} bytes · ${Math.ceil(n / PATCH_HALF)} bank slot${n > PATCH_HALF ? 's' : ''}. ` +
          (required.length ? `Needs samples ${required.join(', ')} on the FM-1. ` : '') +
          (!device.connected ? 'Connect an FM-1 to send.' : !device.takesInstruments ? 'This firmware can’t receive instruments.' : 'Sending doesn’t assign a track.');
        send.disabled = !device.takesInstruments;
      } catch (e) { cost.textContent = (e as Error).message; }
    }
    checked.forEach(x => x.box.onchange = price);
    const choose = (all: boolean) => {
      for (const { box } of checked) box.checked = all;
      price();
    };
    transfer.append(el('legend', 'Send to FM-1'), ...checked.length ? [
      note('The default sound is included. Choose any extra presets to send with it.'),
      group('toolbar', button('All presets', () => choose(true)), button('None', () => choose(false))),
      group('instrument-presets', ...checked.map(x => x.label)),
    ] : [], cost, group('toolbar', send));
    show(group('toolbar', heading, button('Audition & edit…', () => create(i))),
      destination(i), el('h3', 'In this browser'),
      note('Review links to choose which matching tracks follow future edits. Nothing is linked automatically when you extract a sound.'),
      group('toolbar', button('Review links…', () => reviewInstrumentLinks(editor, i, stopped, say)), button('Save as new…', () => {
        const name = prompt('Name the independent copy', `${i.name} 2`); if (name?.trim()) save(forkInstrumentFile(i, name));
      }), button('Export file', () => {
        const a = el('a'); a.href = URL.createObjectURL(new Blob([exportInstrument(i)], { type: 'application/json' }));
        a.download = `${i.name}.instrument.json`; a.click(); URL.revokeObjectURL(a.href);
      }), button('Delete…', () => { checkRevision(i); if (confirm(`Delete ${i.name} from this browser?`)) { deleteInstrument(i.id, projects()); refresh(); } })),
      transfer);
    updatePrice = price;
    price();
  }
  function inspectArchive(bytes: Uint8Array) {
    const { instruments, projects, samples } = parseInstrumentArchive(bytes);
    const rows = instruments.map(({ slot, instrument, exact }) => libRow('', [
      el('strong', `${slotLabel(slot)} · ${instrument.name}`),
      el('span', `${instrument.presets.length} presets${exact ? '' : ' · reconstructed layout'}`, 'muted'),
    ], [button('Import…', () => save(structuredClone(instrument), refreshList))]));
    show(el('h3', 'Instruments in this archive'),
      el('p', 'Import one sound at a time. This file omits samples, ordinary patches and settings. It cannot restore an FM-1.', 'muted'),
      ...rows);
    if (!rows.length) remote.append(el('p', 'No user instruments in this file.'));
    if (samples.length) remote.append(el('p', `Check these sample numbers in Library › Samples before importing: ${samples.join(', ')}.`));
    if (projects.length) remote.append(el('h3', 'Linked projects · view only'),
      ...projects.map(p => libRow('', [`${slotLabel(p.slot)} · ${p.name}`], [])));
    say('Archive checked. Nothing has been imported.');
  }
  const file = el('input'); file.type = 'file'; file.accept = '.json,.mta1'; file.hidden = true;
  file.onchange = async () => {
    const f = file.files?.[0]; file.value = '';
    if (!f) return;
    try {
      if (/\.mta1$/i.test(f.name)) {
        if (f.size > 64 * (PATCH_HALF * 2 + 24) + 24) throw new Error('This archive is larger than an FM-1 bank.');
        inspectArchive(new Uint8Array(await f.arrayBuffer()));
      } else save(parseInstrument(await f.text()));
    } catch (e) { report(e); }
  };
  const patchFile = el('input'); patchFile.type = 'file'; patchFile.accept = '.json'; patchFile.hidden = true;
  patchFile.onchange = async () => {
    const f = patchFile.files?.[0]; patchFile.value = '';
    if (!f) return;
    try {
      const patch = validatePatch(JSON.parse(await f.text()), DEFS);
      scan(patch, `File · ${patch.name || f.name}`);
    } catch (e) { report(e); }
  };
  function refreshList() {
    const sounds = portableInstruments();
    names.clear();
    for (const i of sounds) names.set(i.id, i.name);
    list.replaceChildren(...sounds.map(i => libRow('', [el('strong', i.name), el('span', `${i.kind} · revision ${i.revision}`, 'muted')], [button('Assign or send…', () => inspect(i))])));
    if (!sounds.length) list.append(note('Choose a track or card to extract your first sound, or create one from modules. You can play and assign sounds without an FM-1.'));
  }
  function refresh() {
    message.textContent = '';
    refreshList();
    updateConnection();
    scan(editor.patch, `Open patch · ${editor.patch.name}`);
  }
  function updateConnection() {
    readBank.disabled = !device.readsSlots;
    readSounds.disabled = exportSounds.disabled = !device.takesInstruments;
    state.textContent = !device.connected ? 'Connect an FM-1 to read its bank or send an instrument.'
      : device.takesInstruments ? 'Transfer a sound first. In MODERN, hold ENV, press the track’s black key and turn PRESET.'
      : device.readsSlots ? 'This firmware can share patches, but not instruments. Read FM-1 bank to extract sounds in this browser.'
      : 'This firmware can’t share patches or instruments. Use a saved patch or a patch file instead.';
  }
  const readBank = button('Read FM-1 bank', scanBank);
  const readSounds = button('Read instruments', async () => {
    stopped();
    const target = connection;
    const records = await device.readInstruments();
    const rows = records.map(record => {
      // Removing a verified record must not depend on reconstructing its editable layout.
      const { bytes } = record;
      const nameAt = 13 + bytes[10];
      const name = String.fromCharCode(...bytes.subarray(nameAt, nameAt + bytes[12]));
      const revision = new DataView(bytes.buffer, bytes.byteOffset).getUint32(4, true);
      const label = `${slotLabel(record.slot)} · ${name} · revision ${revision}`;
      const remove = button('Remove from FM-1…', async () => {
        stopped();
        if (target !== connection) throw new Error('The connection changed. Choose Read instruments again.');
        if (!confirm(`Remove “${label}” and its presets from the FM-1?\nThis can’t be undone. Import first to keep a copy in this browser.`)) return;
        await device.removeInstrument(record);
        row.remove();
        say(`${name} removed from the FM-1. Browser copies are unchanged.`);
      });
      const row = libRow('', [label, `${bytes[11]} presets`], [
        button('Import…', () => {
          const { instrument, exact } = readInstrumentRecord(bytes);
          if (exact || confirm('This sound is editable, but its layout may differ. Import it?')) save(instrument, refreshList);
        }), remove,
      ]);
      return row;
    });
    show(el('h3', 'FM-1 instruments'), rows.length ? group('bank-list', ...rows) : note('No user instruments on this FM-1.'));
  });
  const exportSounds = button('Export FM-1 instruments…', async () => {
    stopped();
    const bytes = await device.readInstrumentArchive();
    inspectArchive(bytes);
    const a = el('a');
    a.href = URL.createObjectURL(new Blob([bytes], { type: 'application/octet-stream' }));
    a.download = 'fm1-instruments.mta1';
    a.click();
    URL.revokeObjectURL(a.href);
  });
  const sources = group('toolbar', button('Open patch', () => scan(editor.patch, `Open patch · ${editor.patch.name}`)), button('Saved patches', () => {
    const rows = savedPatches().map(s => libRow('', [s.name], [button('Review tracks', () => scan(refreshLinked(s.patch), `Saved · ${s.name}`))]));
    show(el('h3', 'Saved patches'), rows.length ? group('bank-list', ...rows) : note('No patches saved in this browser. Choose Open patch or Patch file instead.'));
  }), button('Factory', () => {
    show(el('h3', 'Factory patches'), group('bank-list', ...Object.entries(FM1_PRESETS).map(([name, make]) => libRow('', [name], [
      button('Review tracks', () => scan(make(), `Factory · ${name}`)),
      button('Use factory…', () => inspect(factoryInstrument(name))),
    ]))));
  }), button('Patch file…', () => patchFile.click()), patchFile);
  root.append(group('lib-cols',
    group('card lib-col', el('h2', 'Your instruments'), group('toolbar', button('Create instrument', () => create(), 'primary'), button('Import file…', () => file.click()), file), list, message,
      el('h3', 'FM-1'), state, group('toolbar', readBank, readSounds, exportSounds)),
    group('card lib-col', el('h2', 'Tracks and sounds'), sources, remote)));
  let invited = false;
  return { refresh, enter: refresh, deviceChanged(shown) {
    connection++;
    if (shown) {
      updateConnection();
      updatePrice?.();
    }
    else if (!invited && device.connected && device.readsSlots) { invited = true; ev.invite(); }
  } };
}
