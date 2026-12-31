// SPDX-License-Identifier: GPL-3.0-only
import { storeAssembly } from './assemblies';
import { assembliesOf, assemblyById, assemblyOf, cardWidth, GRID, parentOf } from './assembly';
import { addableModules, assemblyShelves } from './catalog';
import { Editor } from './editor';
import { attachKeyboard, isOpenSelect, isTextEntry } from './input';
import { extractInstrument } from './instrument-extract';
import { addToDrawer, effectCatalog, instrumentsOf, ownerTarget } from './library-effects';
import { popMenu } from './menu';
import { DEFS } from './modules';
import { addModule, connect, newPatch, type Patch } from './patch';
import { Piano } from './piano';
import { closeFloat } from './popover';
import { loadLocalSamples } from './sample-edit';
import { showUndo } from './toast';
import type { HostMsg } from './worklet';
import workletUrl from './worklet.ts?worker&url';
import './instrument-canvas.css';

/** Only the two ends of this rig are drawn. The track's empty sequencer passes the keyboard straight through. */
export function instrumentDraft(initial?: Patch): Patch {
  if (initial) {
    const draft = structuredClone(initial);
    delete draft.view;
    // The source card keeps its patch coordinates. Place the two audition jacks around it,
    // including room for the FX drawer. Kits can hide Steps inside the card.
    const card = assembliesOf(draft).find(a => !a.drawer && !parentOf(draft, a.id));
    if (card && !card.open) {
      const lane = draft.modules.find(m => m.type === 'steps')!;
      const input = assemblyOf(draft, lane.id) ? draft.modules.find(m => m.type === 'fm1')! : lane;
      const output = draft.modules.find(m => m.type === 'output')!;
      input.x = card.x - GRID.x;
      output.x = card.x + cardWidth(card.params) + GRID.x;
      input.y = output.y = card.y;
    }
    return draft;
  }
  const draft = newPatch(DEFS, 'New instrument');
  const main = draft.modules.find((m) => m.type === 'fm1')!;
  const steps = addModule(draft, DEFS.steps, 20, 20);
  connect(draft, DEFS, { module: main.id, port: 'keys' }, { module: steps.id, port: 'keys' });
  return draft;
}

export function instrumentSource(draft: Patch): Patch {
  const steps = draft.modules.find((m) => m.type === 'steps')!;
  const output = draft.modules.find((m) => m.type === 'output')!;
  if (!draft.cables.some((c) => c.from.module === steps.id && c.from.port === 'keys')) {
    throw new Error('Connect Performance → Keys to Voicing, a Drum map or an assembly that takes keys.');
  }
  if (!draft.cables.some((c) => c.to.module === output.id)) throw new Error('Connect your sound to Audio out. Use L alone for mono.');
  const result = extractInstrument(draft, steps.id, 'canvas');
  if ('refusal' in result) throw new Error(result.refusal);
  const kept = new Set(result.source.modules.filter((m) => m.type !== 'fm1' && m.type !== 'output').map((m) => m.id));
  const unused = draft.modules.find((m) => !['fm1', 'output', 'scope'].includes(m.type) && !kept.has(m.id));
  if (unused) throw new Error(`Connect ${unused.name || DEFS[unused.type].label} #${unused.id} to the sound or remove it before saving.`);
  result.source.name = draft.name;
  return result.source;
}

// A separate worklet, never the patch's audio host or the Live link. Start on the first played key; a quick key-up
// while the worklet loads must follow that key-down. Edits during startup are already in the patch it will load.
class Audition {
  private context?: AudioContext;
  private node?: AudioWorkletNode;
  private pending: HostMsg[] = [];

  constructor(private editor: Editor, private say: (s: string) => void) {}

  send(msg: HostMsg): void {
    if (this.node) this.node.port.postMessage(msg);
    else if (msg.t === 'on' || (msg.t === 'off' && this.context)) {
      this.pending.push(msg);
      if (!this.context) {
        try {
          this.context = new AudioContext({ latencyHint: 'interactive' });
          void this.start(this.context);
        } catch (error) {
          this.pending.length = 0;
          this.say(`Could not start the keyboard: ${error}`);
        }
      }
    }
  }

  private async start(ctx: AudioContext): Promise<void> {
    try {
      await Promise.all([ctx.resume(), ctx.audioWorklet.addModule(workletUrl)]);
      if (this.context !== ctx) return;
      const node = this.node = new AudioWorkletNode(ctx, 'matryoshka', { numberOfInputs: 0, outputChannelCount: [2] });
      node.port.onmessage = ({ data }) => { if (data.error) this.say(data.error); };
      node.connect(ctx.destination);
      for (const { num, pieces } of loadLocalSamples()) this.send({ t: 'sample', num, pieces });
      this.send({ t: 'patch', patch: this.editor.patch });
      for (const msg of this.pending) this.send(msg);
      this.pending.length = 0;
    } catch (error) {
      if (this.context === ctx) {
        this.stop();
        this.say(`Could not start the keyboard: ${error}`);
      }
    }
  }

  stop(): void {
    this.pending.length = 0;
    if (this.node) {
      this.node.port.close();
      this.node.disconnect();
      this.node = undefined;
    }
    void this.context?.close();
    this.context = undefined;
  }
}

const TRACK_MODULES = ['fm1', 'output', 'steps', 'arp', 'harm', 'nout'];
const GUIDE = 'Connect Keys to Voicing or a Drum map, then wire your sound to Audio out. Or add an engine from Assemblies.';

/** Editor and Piano install window listeners for the life of the page. Keep one workspace; each visit gets its own
 * draft, undo stack and audio context. The dialog is non-modal so the editor's body-mounted popover menus work. */
function buildCanvas() {
  const dialog = document.createElement('dialog');
  dialog.className = 'instrument-canvas';
  dialog.setAttribute('aria-label', 'Instrument editor');
  dialog.innerHTML = `
    <div class="instrument-tools">
      <strong></strong><input aria-label="Instrument name" maxlength="40" />
      <div class="instrument-edit-actions">
        <select aria-label="Add module"><option value="">+ Module</option></select>
        <select aria-label="Add assembly"><option value="">+ Assemblies</option></select>
        <button>Group</button><button>+ FX</button><button>Delete</button>
        <button>Undo</button><button>Redo</button><button>Tidy</button><button>Fit</button>
      </div>
      <button>Cancel</button><button class="primary">Save instrument</button>
    </div>
    <div class="canvas" aria-label="Instrument canvas"><div class="canvas-space"><div class="patch-world">
      <svg class="cables canvas-cables"></svg><div class="canvas-modules"></div>
      <svg class="cables cable-glow" aria-hidden="true"></svg><svg class="cables patch-preview"></svg>
    </div></div></div>
    <div class="instrument-monitor"><button>Silence</button><span role="status"></span></div>
    <div class="piano" aria-label="Audition keyboard"></div>`;
  const canvas = dialog.querySelector<HTMLElement>('.canvas')!;
  const title = dialog.querySelector('strong')!;
  const name = dialog.querySelector('input')!;
  const [modules, assemblies] = dialog.querySelectorAll('select');
  const [group, fx, remove, undo, redo, tidy, fit, cancel, save, silence] = dialog.querySelectorAll('button');
  const status = dialog.querySelector<HTMLElement>('[role=status]')!;
  const say = (text: string): void => { status.textContent = text; };
  let editor: Editor;
  let audio: Audition | undefined;
  const send = (msg: HostMsg): void => { audio?.send(msg); };
  const play = (msg: HostMsg): void => { piano.track(msg); send(msg); };
  const piano: Piano = new Piano(dialog.querySelector<HTMLElement>('.piano')!, {
    on: (note, vel) => play({ t: 'on', note, vel }), off: (note) => play({ t: 'off', note }), shift: (d) => keys.shift(d),
  });
  const active = (): boolean => dialog.open && !document.querySelector('dialog[open]:not(.instrument-canvas), [popover]:popover-open');
  const keys = attachKeyboard({ send: play }, active, (o) => piano.setOctave(o));
  for (const { type, name } of addableModules(DEFS)) if (!TRACK_MODULES.includes(type)) modules.add(new Option(name, type));
  modules.onchange = () => {
    if (modules.value) editor.add(modules.value);
    modules.selectedIndex = 0;
  };
  const chooseFx = (owner: number, at?: number): void => popMenu(effectCatalog().map(({ name, source }) => ({
    text: name, run: () => editor.transact(() => addToDrawer(editor.patch, source, owner, at)),
  })), fx);
  fx.onclick = () => {
    const cards = instrumentsOf(editor.patch);
    if (!cards.length) return say('Group the modules that make your sound first. The FX drawer goes on that card.');
    if (cards.length === 1) return chooseFx(cards[0].id);
    popMenu(cards.map((a) => ({ text: a.label || a.name, run: () => chooseFx(a.id) })), fx);
  };
  group.onclick = () => editor.makeAssembly();
  remove.onclick = () => editor.removeSelected();
  undo.onclick = () => editor.undo();
  redo.onclick = () => editor.redo();
  tidy.onclick = () => { editor.tidyUp(); editor.zoomToFit(); };
  fit.onclick = () => editor.zoomToFit();
  silence.onclick = () => { audio?.stop(); piano.track({ t: 'panic' }); };
  window.addEventListener('keydown', (e) => {
    if (!active() || e.defaultPrevented || isTextEntry(e.target) || isOpenSelect(e.target)) return;
    const k = e.key.toLowerCase();
    if (e.ctrlKey || e.metaKey) {
      if (k === 'z') e.shiftKey ? editor.redo() : editor.undo();
      else if (k === 'y') editor.redo();
      else if (k === 'a') editor.selectAll();
      else if (k === 's') save.click();
      else return;
    } else if (k === 'delete' || k === 'backspace') editor.removeSelected();
    else if (k === 'escape') { if (!editor.cancelArm()) cancel.click(); }
    else return;
    e.preventDefault();
  });

  return (host: Editor, store: (source: Patch) => void, initial?: Patch, extracting = false): void => {
    if (dialog.open) return;
    const workspace = document.querySelector<HTMLElement>('.workspace');
    const back = document.activeElement;
    const draft = instrumentDraft(initial);
    closeFloat();
    if (workspace) workspace.inert = true;
    document.body.append(dialog);
    title.textContent = extracting ? 'Extract instrument' : initial ? 'Audition & edit' : 'Create instrument';
    name.value = draft.name;
    say(!initial ? GUIDE : 'Play the keys below or type the letters on them. ' + (extracting
      ? 'Save instrument keeps a separate copy in this browser. The original patch stays unchanged.'
      : 'Cancel returns to Instruments without saving your edits.'));
    dialog.show();
    if (editor) editor.setPatch(draft);
    else editor = new Editor(canvas, draft, {
      instrumentCanvas: true,
      onStructure: (patch) => send({ t: 'patch', patch }),
      onParam: (id, name, value) => send({ t: 'param', id, name, value }),
      onRange: (id, index, name, range) => send({ t: 'range', id, index, name, range }),
      onAtt: (id, index, value) => send({ t: 'att', id, index, value }),
      onBypass: (id, on) => send({ t: 'bypass', id, on }),
      onListen: (srcs) => send({ t: 'listen', srcs }),
      onTransport: (on) => send({ t: 'transport', on }),
      onLayout: () => { /* The draft stays local until Save. */ },
      onError: say,
      onSaveAssembly: (def) => {
        const { undo, result } = storeAssembly(def);
        showUndo(`${def.name} ${result} in Assemblies`, undo);
      },
      onAddEffect: (id, at) => {
        const owner = ownerTarget(editor.patch, assemblyById(editor.patch, id)!);
        if (owner !== 'output') chooseFx(owner, at);
      },
    });
    const content = (label = name.value) => JSON.stringify({ ...editor.patch, view: undefined, name: label });
    const original = content();
    editor.bufferAllocation = host.bufferAllocation;
    audio = new Audition(editor, say);
    keys.set(draft.modules.some((m) => m.type === 'drummap') ? -2 : 0);
    const entries = assemblyShelves().filter(({ def }) => !def.modules.some((m) => TRACK_MODULES.includes(m.type)));
    assemblies.length = 1;
    entries.forEach(({ def, shelf }, i) => assemblies.add(new Option(`${shelf} · ${def.name}`, String(i))));
    assemblies.onchange = () => {
      if (assemblies.value) {
        const { def } = entries[Number(assemblies.value)];
        editor.insert(def);
        if (def.modules.some((m) => m.type === 'drummap')) keys.set(-2);
      }
      assemblies.selectedIndex = 0;
    };
    const close = (): void => {
      closeFloat();
      audio?.stop();
      audio = undefined;
      piano.track({ t: 'panic' });
      dialog.close();
      dialog.remove();
      save.onclick = cancel.onclick = assemblies.onchange = null;
      if (workspace) workspace.inert = false;
      if (back instanceof HTMLElement) back.focus();
    };
    cancel.onclick = () => { if (content() === original || window.confirm('Discard your changes to this instrument?')) close(); };
    save.onclick = () => {
      const label = name.value.trim();
      if (!label) { name.focus(); return say('Enter a name for your instrument.'); }
      try {
        editor.patch.name = label;
        // Preserve the original layout and card metadata when only naming an extracted sound.
        store(extracting && initial && content(initial.name) === original
          ? { ...initial, name: label } : instrumentSource(editor.patch));
        close();
      } catch (error) {
        say(error instanceof Error ? error.message : String(error));
      }
    };
    dialog.querySelector('.instrument-edit-actions')!.scrollLeft = 0;
    fit.focus({ preventScroll: true });
  };
}

let workspace: typeof openInstrumentCanvas | undefined;
export function openInstrumentCanvas(editor: Editor, save: (source: Patch) => void, initial?: Patch, extracting = false): void {
  (workspace ??= buildCanvas())(editor, save, initial, extracting);
}
