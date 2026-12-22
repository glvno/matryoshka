// SPDX-License-Identifier: GPL-3.0-only
import type { Patch } from './patch';
import { cpuSettings } from './cpu';
import { DEVICE, layout } from './patchbin';
import { FORMAT_CABLE16, PATCH_HALF } from './patch-limits';
import type { Instrument, PartChoice } from './groove-pair';
import { maxParts, newPart, patchesFor, type Lineup, type Plan } from './groove-plan';
import type { Job, Reply } from './groove-worker';
import './groovebox.css';

const features = [
  ['arp', 'Arp'], ['harmony', 'Harmony'], ['sidechainOut', 'Sidechain Out'], ['sidechainIn', 'Sidechain In'],
] as const;
const parts: PartChoice[] = [];
let units = 2;
const el = <K extends keyof HTMLElementTagNameMap>(tag: K, text = '', cls = '') => {
  const e = document.createElement(tag);
  e.className = cls;
  e.textContent = text;
  return e;
};
function button(text: string, run: () => void) {
  const b = el('button', text);
  b.onclick = run;
  return b;
}

export function openGroovebox(open: (p: Patch) => void, save: (p: Patch) => void): void {
  const dialog = el('dialog', '', 'groove');
  dialog.setAttribute('aria-label', 'Build a groovebox');
  const head = el('header'), setup = el('div', '', 'gb-setup'), ways = el('nav'), result = el('div', '', 'gb-result');
  const mode = el('select');
  mode.setAttribute('aria-label', 'Number of FM-1s');
  mode.append(new Option('One FM-1', '1'), new Option('Two FM-1s', '2'));
  mode.value = String(units);
  head.append(el('h2', 'Build a groovebox'), mode, button('Close', () => dialog.close()));
  const status = el('p', 'Loading instruments…', 'gb-status');
  status.setAttribute('role', 'status');
  const body = el('div', '', 'gb-body');
  const add = el('div', '', 'gb-add'), progress = el('small'), title = el('h3');
  title.append(el('span', 'Add an instrument'), progress);
  const hint = el('p', 'Pick up to four parts, including repeats. The builder assigns them to your FM-1s. “No fit” means no split works.');
  const help = el('details');
  help.append(el('summary', 'Voices, effects and sidechain'),
    el('p', 'Min voices sets the fewest notes a part can play at once. When two or more instruments’ effects don’t fit, they share one delay and one reverb, each with its own send. Keep FX protects an instrument’s own.'),
    el('p', 'Sidechain Out sends a MIDI message on each kick. Sidechain In lowers the receiving part’s volume. Between FM-1s, use FM-1 LINK, not BT SYNC.'));
  const limits = el('p', '', 'gb-cost');
  body.append(limits, title, hint, add, setup, status, ways, result, help);
  dialog.append(head, body);
  document.body.append(dialog);
  dialog.showModal();

  const worker = new Worker(new URL('./groove-worker.ts', import.meta.url), { type: 'module' });
  let catalog: readonly Instrument[];
  let revision = 0, listening = 0;
  let ctx: AudioContext | undefined, playing: AudioBufferSourceNode | undefined, active: HTMLButtonElement | undefined;
  const picks = new Map<string, HTMLButtonElement>();
  let receive: ((r: Reply) => void) | undefined;
  // Keep at most one fit check in flight so an edit or preview jumps ahead of the remaining instruments.
  let queue = Promise.resolve();
  function send(job: Job, done: (reply: Reply) => void): void {
    const id = revision;
    queue = queue.then(() => {
      if (id !== revision) return;
      return new Promise<void>(resolve => {
        receive = r => {
          receive = undefined;
          resolve();
          if (id !== revision) return;
          if ('error' in r) { stop(); status.textContent = r.error; }
          else done(r);
        };
        worker.postMessage(job);
      });
    });
  }
  function stop() {
    listening++;
    playing?.stop();
    playing = undefined;
    if (active) active.textContent = active.dataset.label!;
    active = undefined;
  }
  function listen(label: string, patches: Patch[]) {
    const b = button(label, async () => {
      const cancel = active === b;
      stop();
      if (cancel) return;
      const token = listening;
      active = b;
      b.textContent = 'Cancel preview';
      try {
        ctx ??= new AudioContext();
        await ctx.resume();
        if (token !== listening) return;
        send({ patches, wasm: new URL(`${import.meta.env.BASE_URL}fm1-engine.wasm`, document.baseURI).href }, r => {
          if (token !== listening || !('audio' in r)) return;
          const buffer = ctx!.createBuffer(2, r.audio[0].length, r.rate);
          r.audio.forEach((channel, i) => buffer.getChannelData(i).set(channel));
          playing = ctx!.createBufferSource();
          playing.buffer = buffer;
          playing.connect(ctx!.destination);
          playing.loop = true;
          playing.start();
          b.textContent = 'Stop preview';
        });
      } catch (e) { if (token === listening) { stop(); status.textContent = (e as Error).message; } }
    });
    b.dataset.label = label;
    return b;
  }
  dialog.onclose = () => {
    revision++;
    stop();
    worker.terminate();
    void ctx?.close();
    dialog.remove();
  };
  function fields() {
    setup.replaceChildren();
    parts.forEach((p, i) => {
      const a = catalog.find(x => x.name === p.name)!;
      const row = el('div'), part = `Part ${i + 1}`;
      row.setAttribute('role', 'group');
      row.setAttribute('aria-label', `${part} ${a.name}`);
      const remove = button('Remove', () => {
        parts.splice(i, 1);
        fields();
        search();
        (setup.querySelector('button') ?? mode).focus();
      });
      remove.setAttribute('aria-label', `Remove ${part} ${a.name}`);
      const name = el('b', a.name);
      name.title = a.notes;
      row.append(el('strong', String(i + 1)), name);
      if (a.voices && a.voices > 1) {
        const min = el('label', 'Min voices '), voices = el('select');
        voices.setAttribute('aria-label', `${part} minimum voices`);
        for (let n = 1; n <= a.voices; n++) voices.append(new Option(String(n)));
        voices.value = String(p.minVoices);
        voices.onchange = () => { p.minVoices = Number(voices.value); search(); };
        min.append(voices);
        row.append(min);
      }
      row.append(remove);
      const filters = el('div', '', 'gb-filters');
      for (const [key, text] of [['keepFx', 'Keep FX'], ...features] as const) {
        if (!(key === 'keepFx' ? a.fx : a[key])) continue;
        const label = el('label'), input = el('input');
        input.type = 'checkbox';
        input.setAttribute('aria-label', `${part} ${text}`);
        input.checked = !!p[key];
        input.onchange = () => { p[key] = input.checked; search(); };
        label.append(input, text);
        filters.append(label);
      }
      row.append(filters);
      setup.append(row);
    });
  }
  function show(lineup: Lineup, plan: Plan) {
    const pairs = patchesFor(plan, lineup), { groups, unmatched } = plan;
    const dual = groups.length === 2;
    stop();
    result.replaceChildren();
    [...ways.children].forEach((b, i) => b.setAttribute('aria-pressed', String(plan === lineup.plans[i])));
    const boxes = el('div', '', 'gb-boxes');
    const patches: Patch[] = [];
    pairs.forEach((v, i) => {
      const box = el('section'), h = el('h3');
      h.append(el('span', units === 2 ? `FM-1 ${i ? 'B' : 'A'}` : 'FM-1'), el('span', v.room ? 'Fits' : 'Tight fit', v.room ? 'gb-fit' : 'gb-warn'));
      box.append(h);
      groups[i].forEach((index, j) => {
        const line = el('div', '', 'gb-part'), n = v.voices[j];
        line.append(el('strong', String(index + 1)), el('b', parts[index].name));
        if (n != null) line.append(el('span', n === 1 ? '1 voice' : `${n} voices`));
        box.append(line);
      });
      const source = v.patch!;
      const p = dual && source.name === pairs[1 - i].patch!.name
        ? { ...source, name: `${i ? 'B' : 'A'} · ${source.name}` } : source;
      patches.push(p);
      box.append(el('p', v.effects), el('p', `${v.cpu.toFixed(1)}% CPU estimate · ${v.free} bytes free`, 'gb-cost'));
      const { size, v: format } = layout(p);
      if (size > PATCH_HALF || format >= FORMAT_CABLE16)
        box.append(el('p', size > PATCH_HALF ? 'Needs new firmware · uses two bank slots' : 'Needs new firmware · uses one bank slot', 'gb-warn'));
      if (v.changes.length) {
        const changes = el('details');
        changes.append(el('summary', 'What changed?'));
        for (const change of v.changes) changes.append(el('small', change));
        box.append(changes);
      }
      const actions = el('footer');
      actions.append(listen(dual ? `Hear ${i ? 'B' : 'A'}` : 'Hear patch', [p]), button('Open in editor', () => { dialog.close(); open(p); }), button('Save .json', () => save(p)));
      box.append(actions);
      boxes.append(box);
    });
    result.append(boxes);
    if (unmatched.length) {
      const who = unmatched.map(i => i + 1).join(', ');
      result.append(el('p', `${unmatched.length === 1 ? 'Part' : 'Parts'} ${who}: Sidechain In needs Sidechain Out on another FM-1. A kick on the same FM-1 won’t trigger it.`, 'gb-warn'));
    }
    const foot = el('footer');
    if (dual) foot.append(listen('Hear both', patches));
    foot.append(el('small', 'FM-1 engine · 120 BPM. Preview leaves your open patch alone.'));
    if (parts.some(p => features.some(([key]) => p[key])))
      foot.append(el('small', 'Arp, Harmony and sidechain start off. The CPU estimate includes them running if requested. In MODERN, hold ARP and press black key 1, 2, 3 or 4 for Arp, Harmony, Out or In. Preview doesn’t send sidechain messages.'));
    result.append(foot);
    status.textContent = lineup.plans.length > 1 ? 'Best fit first. Choose another split to compare.' :
      units > groups.length ? 'FM-1 B is available.' : 'Free space is for more notes and automation.';
  }
  function search() {
    revision++;
    stop();
    ways.replaceChildren();
    result.replaceChildren();
    const full = parts.length === maxParts;
    add.hidden = hint.hidden = full;
    title.firstElementChild!.textContent = full ? 'Remove a part to add another' : 'Add an instrument';
    progress.textContent = `${parts.length} of ${maxParts} parts`;
    for (const b of picks.values()) {
      b.disabled = true;
      b.lastElementChild!.textContent = '…';
    }
    const wide = DEVICE.bytes > PATCH_HALF;
    limits.textContent = wide ? 'New firmware · 7,680 bytes and 512 cables per FM-1' : 'Connected firmware · 3,840 bytes and 255 cables per FM-1';
    const request = { parts, units, wide, velLevel: cpuSettings.velLevel };
    function checkNext(i = 0) {
      if (full || i === catalog.length) return;
      const { name } = catalog[i];
      send({ ...request, add: name }, r => {
        if (!('available' in r)) return;
        const b = picks.get(name)!;
        b.disabled = !r.available;
        b.lastElementChild!.textContent = r.available ? '+' : 'No fit';
        checkNext(i + 1);
      });
    }
    status.textContent = '';
    if (!parts.length) return checkNext();
    status.textContent = 'Checking all assignments…';
    send(request, reply => {
      if (!('lineup' in reply)) return;
      const { lineup } = reply;
      if (!lineup.plans.length) {
        status.textContent = 'No assignment fits. Reduce the minimum voices, uncheck a requirement or remove a part.';
        if (lineup.reason && units === 1) result.append(el('p', lineup.reason, 'gb-warn'));
        return checkNext();
      }
      if (lineup.plans.length > 1) for (const plan of lineup.plans) {
        const text = plan.groups.map(g => g.map(i => i + 1).join(' + ')).join('  /  ');
        ways.append(button(text, () => show(lineup, plan)));
      }
      show(lineup, lineup.plans[0]);
      checkNext();
    });
  }
  mode.disabled = true;
  mode.onchange = () => { units = Number(mode.value); search(); };
  worker.onmessage = ({ data }: MessageEvent<Reply>) => {
    if ('catalog' in data) {
      catalog = [...data.catalog].sort((a, b) => a.name.localeCompare(b.name, 'en', { numeric: true }));
      mode.disabled = false;
      for (const a of catalog) {
        const b = button(a.name, () => {
          parts.push(newPart(a.name));
          fields();
          search();
        });
        b.title = a.notes;
        b.setAttribute('aria-label', `Add ${a.name}`);
        b.append(el('span'));
        picks.set(a.name, b);
        add.append(b);
      }
      fields();
      search();
    } else receive?.(data);
  };
  worker.onerror = () => { stop(); status.textContent = 'Could not load the groovebox builder. Close it and reopen it to retry.'; };
}
