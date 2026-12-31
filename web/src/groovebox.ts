// SPDX-License-Identifier: GPL-3.0-only
// Build a groovebox (#2137): four slots, each with the instruments that fit beside the others.
import type { Patch } from './patch';
import { cpuSettings } from './cpu';
import { MAX_PATCH_BYTES, PATCH_HALF } from './patch-limits';
import { hasCompactPorts, hasElasticMemory, hasNotePools, hasVoicePool, widePatches } from './protocol';
import type { DeviceLink } from './device';
import { GrooveFm1s, labelOf, linkFm1s, play as playOn, refusal } from './groove-fm1s';
import { askReplace, sendOverUnsaved } from './send-ask';
import type { Instrument, PairResult, PartChoice } from './groove-pair';
import { newPart, patchesFor, type Lineup, type Plan } from './groove-plan';
import type { Job, Reply } from './groove-worker';
import './groovebox.css';

export { instrumentMenu } from './groove-instruments';

const kinds: { name: string; add: string; takes: (a: Instrument) => boolean }[] = [
  { name: 'Drums', add: 'Add drums', takes: a => a.drums },
  { name: 'Bass', add: 'Add a bass or lead', takes: a => a.voices === 1 },
  { name: 'Poly', add: 'Add a poly', takes: a => (a.voices ?? 0) > 1 },
  { name: 'Free', add: 'Add any instrument', takes: () => true },
];
/** Lineups that fit one FM-1 and were played in the emulator, in slot order ('': an empty slot). The first opens. */
const starts = [
  ['Light Kit', 'Shush 101', 'Algo Four'],
  ['909 Core', 'Monolith D', '', 'Monolith D'],
  ['808 Core', 'Shush 101', 'Algo Four'],
  ['Verona Core', 'Shush 101', 'Algo Four'],
  ['Light Kit', 'Silver Box', 'Algo Four'],
  ['Light Kit', 'Silver Box', 'Expander S'],
  ['Perun 4', 'Silver Box', 'Algo Four'],
  ['Spokes 6', 'Silver Box', 'Algo Four'],
];
/** How each instrument makes its sound, and what it follows, in the picker's order: the kits cut for a groovebox first
 *  (groove-kits.ts). A new factory instrument shows under Other until it is here. */
const methods: Record<string, Record<string, string>> = {
  'Core kits': { '808 Core': 'TR-808', '909 Core': 'TR-909', 'Verona Core': 'DRM1' },
  'Analog style': {
    'Monolith D': 'Minimoog', 'Oracle V': 'Prophet-5', 'Silver Box': 'TB-303', 'Hera 6': 'Juno-106', 'Sallen 20': 'MS-20',
    'Expander S': 'Oberheim SEM', Wanderer: 'ARP Odyssey', 'Briefcase 3': 'VCS3', 'Io 4': 'Jupiter-4', 'Vernon 100': 'ElectroComp 100',
    'Shush 101': 'SH-101', 'Basic Poly': 'Plain saw poly', 'Mono Lead': 'Gliding lead', '808 Kit': 'TR-808', '909 Kit': 'TR-909',
    'Verona Drum 1': 'DRM1', 'Meridian 8': 'Landscape NOON', 'Light Kit': 'Five light drums', 'Drum Kit': 'Seven simple drums',
  },
  FM: { 'Algo Four': 'DX100', 'Spokes 6': 'Model:Cycles' },
  'Phase distortion': { 'Cassia 1': 'CZ-1' },
  'West Coast': { Canvas: 'Music Easel' },
  Digital: { 'Perun 4': 'Perkons', Scrounge: 'Scrooge' },
  Drones: { '8 Lire': 'Lyra-8', 'Elvira 2': 'Elmyra 2' },
  Other: {},
};
const methodOf = (name: string) => Object.keys(methods).find(m => name in methods[m]) ?? 'Other';
const features = [
  ['arp', 'Arp'], ['harmony', 'Harmony'], ['sidechainOut', 'Sidechain out'], ['sidechainIn', 'Sidechain in'],
] as const;

/** what the editor does for the builder (main.ts) */
export interface GrooveHost {
  open(p: Patch): void;
  save(p: Patch): void;
  /** the FM-1 the editor is linked to, or would be */
  device: DeviceLink;
  /** Connect FM-1 without offering to sync the open patch; '' or why it did not connect */
  connect(): Promise<string>;
  /** Live is on: the FM-1 plays the editor's patch, so a send loses nothing kept only there */
  live(): boolean;
  /** the linked FM-1 is about to play a patch the editor does not have open */
  away(): Promise<void>;
  /** asks for a slot and stores there; what happened */
  store(link: DeviceLink, p: Patch): Promise<string>;
}

type Slots = (PartChoice | undefined)[];
const fill = (names: string[]): Slots => kinds.map((_, i) => names[i] ? newPart(names[i]) : undefined);
// Kept while the page is open, so closing the dialog loses nothing.
let slots = fill(starts[0]), units = 1;
/** the last choices that fit, for Undo */
let good: { slots: Slots; units: number } | undefined;
/** Send sets FM-1 LINK up between two FM-1s */
let linkThem = true;

const el = <K extends keyof HTMLElementTagNameMap>(tag: K, text = '', cls = '') => {
  const e = document.createElement(tag);
  e.className = cls;
  e.textContent = text;
  return e;
};
function button(text: string, run: () => void, cls = '') {
  const b = el('button', text, cls);
  b.type = 'button';
  b.onclick = run;
  return b;
}
const count = (n: number) => n === 1 ? '1 voice' : `${n} voices`;

/** What happened to a part's effects, in one line. */
function effectsLine(v: PairResult, j: number): [text: string, lost: boolean] {
  const drawer = v.drawers[j];
  if (drawer === 'own') return [v.shared ? 'Own effects, plus the shared delay and reverb' : 'Own effects', false];
  if (drawer === 'inserts') return ['Shared delay and reverb, own other effects', false];
  if (v.shared) return ['Shared delay and reverb', false];
  return drawer === 'dry' ? ['Effects removed to fit', true] : ['No effects of its own', false];
}

export function openGroovebox(host: GrooveHost): void {
  const dialog = el('dialog', '', 'groove');
  dialog.setAttribute('aria-label', 'Build a groovebox');
  const head = el('header'), machines = el('div', '', 'gb-seg');
  machines.setAttribute('role', 'group');
  machines.setAttribute('aria-label', 'Number of FM-1s');
  const machine = ['One FM-1', 'Two FM-1s'].map((text, i) => button(text, () => { units = i + 1; change(); }));
  machines.append(...machine);
  const close = button('×', () => dialog.close(), 'gb-x');
  close.setAttribute('aria-label', 'Close');
  head.append(el('h2', 'Build a groovebox'), machines, close);

  const transport = el('div', '', 'gb-transport');
  const play = button('▶', () => void hear('all'), 'gb-play');
  const status = el('p', 'Loading instruments…', 'gb-status');
  status.setAttribute('role', 'status');
  const undo = button('Undo', () => {
    if (!good) return;
    slots = structuredClone(good.slots);
    units = good.units;
    slots.forEach((_, i) => drawSlot(i));
    change();
    play.focus();
  });
  const start = el('select');
  start.setAttribute('aria-label', 'Start from a groovebox that fits');
  start.append(new Option('Start from…', ''), ...starts.map((s, i) => new Option(s.filter(Boolean).join(' + '), String(i))));
  start.onchange = () => {
    slots = fill(starts[Number(start.value)]);
    start.value = '';
    closePicker();
    slots.forEach((_, i) => drawSlot(i));
    change();
  };
  const send1 = button('Send to FM-1', () => void sendTo(patches.map((_, i) => i)), 'gb-send primary');
  transport.append(play, status, undo, start, send1);

  const deck = el('div', '', 'gb-deck'), result = el('div', '', 'gb-result'), body = el('div', '', 'gb-body');
  body.append(transport, deck, result);
  dialog.append(head, body);
  document.body.append(dialog);
  dialog.showModal();

  const worker = new Worker(new URL('./groove-worker.ts', import.meta.url), { type: 'module' });
  let catalog: Instrument[] = [];
  let receive: ((r: Reply) => void) | undefined;
  // One job at a time, so a change or a preview goes ahead of the rest of the picker's checks.
  let queue = Promise.resolve();
  function ask(job: Job, live: () => boolean, done: (reply: Reply) => void): void {
    queue = queue.then(() => {
      if (!live()) return;
      return new Promise<void>(resolve => {
        receive = r => {
          receive = undefined;
          resolve();
          if (!live()) return;
          if ('error' in r) { stop(); status.textContent = r.error; }
          else done(r);
        };
        worker.postMessage(job);
      });
    });
  }
  const job = (choices: Slots, ask?: 'fits' | 'why', on = units): Job =>
    ({ parts: choices.filter(p => p !== undefined), units: on, ...capacityFor(on), cpu: { ...cpuSettings }, ask });

  // ---- hearing it: two bars in a loop, which go on through a change of instrument
  type Heard = 'all' | 0 | 1;
  let patches: Patch[] = [], hearing: Heard | undefined, listening = 0, began = 0;
  let ctx: AudioContext | undefined, playing: { source: AudioBufferSourceNode; gain: GainNode } | undefined;
  const hearButtons = new Map<Heard, HTMLButtonElement>();
  function silence() {
    if (!playing || !ctx) return;
    playing.gain.gain.setTargetAtTime(0, ctx.currentTime, .005);
    playing.source.stop(ctx.currentTime + .04);
    playing = undefined;
  }
  function drawHear() {
    play.disabled = !patches.length;
    send1.disabled = sending || deck.hasAttribute('aria-busy') || !patches.length;
    send1.textContent = patches.length === 2 ? 'Send to both' : 'Send to FM-1';
    play.textContent = hearing === 'all' ? '■' : '▶';
    play.setAttribute('aria-label', hearing === 'all' ? 'Stop' : 'Hear the groovebox');
    play.classList.toggle('on', hearing === 'all');
    transport.toggleAttribute('data-wait', hearing !== undefined && !playing);
    for (const [which, b] of hearButtons) b.textContent = hearing === which ? 'Stop' : `Hear ${which ? 'B' : 'A'}`;
  }
  function stop() {
    listening++;
    hearing = undefined;
    silence();
    drawHear();
  }
  function render() {
    const token = ++listening;
    const wasm = new URL(`${import.meta.env.BASE_URL}fm1-engine.wasm`, document.baseURI).href;
    ask({ patches: hearing === 'all' ? patches : [patches[hearing!]], wasm, wide, compact, pooled, voicePool, elastic }, () => token === listening, r => {
      if (!('audio' in r) || !ctx) return;
      const buffer = ctx.createBuffer(2, r.audio[0].length, r.rate);
      r.audio.forEach((channel, i) => buffer.getChannelData(i).set(channel));
      if (playing) silence();
      else began = ctx.currentTime;
      const source = ctx.createBufferSource(), gain = ctx.createGain();
      source.buffer = buffer;
      source.loop = true;
      source.connect(gain).connect(ctx.destination);
      source.start(0, (ctx.currentTime - began) % buffer.duration);
      playing = { source, gain };
      drawHear();
    });
  }
  async function hear(which: Heard) {
    if (hearing === which) return stop();
    stop();
    hearing = which;
    drawHear();
    const token = listening;
    try {
      ctx ??= new AudioContext();
      await ctx.resume();
      if (token === listening) render();
    } catch (e) { if (token === listening) { stop(); status.textContent = (e as Error).message; } }
  }

  // ---- the FM-1s: Send plays a patch there at once, Store… keeps it in a slot
  const fm1s = new GrooveFm1s(host.device);
  // A split can put either group on either machine. Use the smaller capacity for both.
  function capacityFor(on: number) {
    let wide = true, compact = true, pooled = true, voicePool = true, elastic = true;
    for (let i = 0; i < on; i++) {
      const link = fm1s.targets[i] ?? host.device;
      wide &&= !link.connected || widePatches(link.info);
      compact &&= link.connected && hasCompactPorts(link.info);
      pooled &&= !link.connected || hasNotePools(link.info);
      voicePool &&= !link.connected || hasVoicePool(link.info);
      elastic &&= !link.connected || hasElasticMemory(link.info);
    }
    return { wide, compact, pooled, voicePool, elastic };
  }
  let { wide, compact, pooled, voicePool, elastic } = capacityFor(units);
  function capacityChanged() {
    const next = capacityFor(units);
    return wide !== next.wide || compact !== next.compact || pooled !== next.pooled || voicePool !== next.voicePool || elastic !== next.elastic;
  }
  let sending = false, linking = 0;
  /** each machine's row: its FM-1's name, or the list to choose from */
  const targetCells: HTMLElement[] = [];
  function drawTargets() {
    targetCells.forEach((cell, i) => {
      const { found, targets } = fm1s, now = targets[i];
      if (found.length < 2) return cell.replaceChildren(now ? labelOf(now) : '');
      const list = el('select');
      list.setAttribute('aria-label', targetCells.length === 2 ? `FM-1 for ${'AB'[i]}` : 'FM-1 to send to');
      if (!now) list.append(new Option('Choose…', ''));
      found.forEach((l, k) => list.append(new Option(labelOf(l), String(k))));
      list.value = now ? String(found.indexOf(now)) : '';
      list.onchange = () => {
        fm1s.choose(i, found[Number(list.value)]);
        drawTargets();
        if (capacityChanged()) change();
        targetCells[i].querySelector('select')!.focus();
      };
      cell.replaceChildren(list);
    });
  }
  /** the FM-1s for these machines, connected first when none is; throws what is missing */
  async function reach(which: number[]): Promise<DeviceLink[]> {
    const missing = () => which.some(i => !fm1s.targets[i]?.connected);
    if (!host.device.connected) {
      status.textContent = 'Connecting…';
      const why = await host.connect();
      if (!host.device.connected) throw new Error(why || 'No FM-1 is connected.');
    }
    if (missing()) await fm1s.find();
    // (one cable: A, then the other FM-1 plugged in for B, is the only one there)
    if (which.length === 1 && fm1s.found.length === 1) fm1s.choose(which[0], fm1s.found[0]);
    drawTargets();
    if (capacityChanged()) {
      change();
      throw new Error('Checking what fits the connected FM-1. Try again after the check.');
    }
    if (missing()) throw new Error(fm1s.found.length > patches.length || fm1s.found.length === 2 ? 'Choose which FM-1 is which below, then send.'
      : 'Only one FM-1 answered. Connect the other one by USB too, or send A and B one at a time.');
    return which.map(i => fm1s.targets[i]!);
  }
  /** one FM-1 job at a time, with its outcome in the status line */
  async function onFm1s(run: () => Promise<string>) {
    if (sending) return;
    sending = true;
    linking++;
    stop();
    result.inert = true;
    status.classList.remove('gb-warn');
    try {
      status.textContent = await run();
    } catch (e) {
      status.classList.add('gb-warn');
      status.textContent = (e as Error).message;
    } finally {
      sending = false;
      if (!deck.hasAttribute('aria-busy')) result.inert = false;
      drawHear();
    }
  }
  const sendTo = (which: number[]) => onFm1s(async () => {
    const going = which.map(i => patches[i]), links = await reach(which);
    for (const l of links) {
      const no = refusal(l);
      if (no) throw new Error(no);
    }
    status.textContent = `Ready to send to ${links.map(labelOf).join(' and ')}.`;
    for (const l of links) {
      const go = await sendOverUnsaved({
        live: l === host.device && host.live(), readNow: l.hasPalette ? () => l.readPalette() : null, name: null,
        ask: text => askReplace(links.length > 1 ? `${labelOf(l)}: ${text}` : text, send1),
      });
      if (!go) return 'Nothing was sent.';
    }
    status.textContent = 'Sending…';
    if (links.includes(host.device)) await host.away();
    const done = await Promise.allSettled(links.map((l, k) => playOn(l, going[k])));
    const failed = done.flatMap((d, k) => d.status === 'rejected' ? [`${labelOf(links[k])}: ${(d.reason as Error).message}`] : []);
    if (failed.length) throw new Error(failed.join(' '));
    const notes = done.flatMap(d => d.status === 'fulfilled' && d.value ? [d.value] : []);
    if (links.length === 2 && linkThem) void link(links[0], links[1]);
    return [links.length === 2 ? 'Both have it, not stored yet.' : `${labelOf(links[0])} has it, not stored yet. Press PLAY there.`, ...notes].join(' ');
  });
  const store = (i: number) => onFm1s(async () => {
    const patch = patches[i], [l] = await reach([i]), no = refusal(l);
    if (no) throw new Error(no);
    status.textContent = 'Reading the slots…';
    return host.store(l, patch);
  });
  const linkNote = el('p', '', 'gb-note');
  linkNote.setAttribute('role', 'status');
  async function link(a: DeviceLink, b: DeviceLink) {
    const token = ++linking, live = () => token === linking && dialog.open;
    const say = (text: string) => { if (live()) linkNote.textContent = text; };
    try {
      say('Linking over Bluetooth. This starts once both FM-1s are stopped and silent.');
      say(await linkFm1s(a, b, live) || 'Linked. Press PLAY on A and both play together, also without the computer.');
    } catch (e) { say(`FM-1 LINK was not set up: ${(e as Error).message}`); }
  }

  // ---- the slots
  const draw: ((v?: PairResult, j?: number, unit?: string) => void)[] = [];
  const sections = kinds.map(k => {
    const s = el('section', '', 'gb-slot');
    s.dataset.kind = k.name;
    return s;
  });
  deck.append(...sections);
  function drawSlot(i: number) {
    const s = sections[i], p = slots[i], kind = kinds[i];
    const top = el('div', '', 'gb-top'), unit = el('span', '', 'gb-unit');
    top.append(el('span', kind.name), unit);
    const pick = button('', () => picking === i ? closePicker() : openPicker(i), 'gb-pick');
    pick.setAttribute('aria-expanded', String(picking === i));
    s.setAttribute('role', 'group');
    s.setAttribute('aria-label', p ? `${kind.name}: ${p.name}` : `${kind.name}: empty`);
    s.classList.toggle('empty', !p);
    if (!p) {
      pick.append(el('b', kind.add));
      s.replaceChildren(top, pick);
      draw[i] = () => {};
      return;
    }
    const a = catalog.find(x => x.name === p.name)!, method = methodOf(p.name);
    const clear = button('×', () => { slots[i] = undefined; drawSlot(i); change(); pickButton(i).focus(); }, 'gb-x');
    clear.setAttribute('aria-label', `Clear ${p.name}`);
    top.append(clear);
    pick.append(el('b', p.name), el('span', [method, methods[method][p.name]].filter(Boolean).join(', ')));
    pick.title = a.notes;
    const voices = el('div', '', 'gb-voices'), voiceText = el('span'), pips: HTMLButtonElement[] = [];
    if (a.voices && a.voices > 1) {
      const row = el('div', '', 'gb-pips');
      row.setAttribute('role', 'group');
      row.setAttribute('aria-label', `${p.name}: fewest voices`);
      for (let n = 1; n <= a.voices; n++) {
        const pip = button('', () => { p.minVoices = p.minVoices === n ? 0 : n; change(); });
        pip.setAttribute('aria-label', `At least ${count(n)}`);
        pip.title = `Ask for at least ${count(n)}`;
        pips.push(pip);
      }
      row.append(...pips);
      voices.append(row);
    }
    voices.append(voiceText);
    const fx = el('p', '', 'gb-fx');
    const check = (key: 'keepFx' | typeof features[number][0], text: string) => {
      const label = el('label'), input = el('input');
      input.type = 'checkbox';
      input.checked = !!p[key];
      input.onchange = () => { p[key] = input.checked; change(); };
      label.append(input, text);
      return label;
    };
    const more = el('details'), summary = el('summary'), options = el('div', '', 'gb-options');
    if (a.fx) options.append(check('keepFx', 'Keep its effects'));
    for (const [key, text] of features) if (a[key]) options.append(check(key, text));
    more.append(summary, options);
    draw[i] = (v, j = 0, name = '') => {
      unit.textContent = name;
      const n = v?.voices[j] ?? 0;
      pips.forEach((pip, k) => {
        pip.classList.toggle('lit', k < n);
        pip.classList.toggle('least', k < p.minVoices);
        pip.setAttribute('aria-pressed', String(k + 1 === p.minVoices));
      });
      const least = p.minVoices ? `, at least ${p.minVoices}` : '';
      voiceText.textContent = a.voices === null ? 'Fixed voices' : a.voices === 1 ? '1 voice'
        : v ? `${n} of ${count(a.voices)}${least}` : p.minVoices ? `At least ${count(p.minVoices)}` : `Up to ${count(a.voices)}`;
      const [text, lost] = v ? effectsLine(v, j) : ['', false];
      fx.textContent = text;
      fx.classList.toggle('lost', lost);
      const on = [p.keepFx ? 'Keep effects' : '', ...features.map(([key, label]) => p[key] ? label : '')].filter(Boolean);
      summary.textContent = on.join(', ') || 'Options';
    };
    draw[i]();
    s.replaceChildren(top, pick, voices, fx, more);
  }
  const pickButton = (i: number) => sections[i].querySelector<HTMLButtonElement>('.gb-pick')!;

  // ---- the picker: under the slots on a wide screen, under its own slot on a narrow one
  let picking: number | undefined, pickToken = 0;
  const picker = el('div', '', 'gb-picker');
  function closePicker() {
    pickToken++;
    if (picking === undefined) return;
    const i = picking;
    picking = undefined;
    picker.remove();
    sections[i].classList.remove('open');
    pickButton(i).setAttribute('aria-expanded', 'false');
  }
  function openPicker(i: number) {
    closePicker();
    picking = i;
    sections[i].classList.add('open');
    sections[i].after(picker);
    picker.dataset.kind = kinds[i].name;
    pickButton(i).setAttribute('aria-expanded', 'true');
    fillPicker();
    picker.scrollIntoView({ block: 'nearest' });
  }
  function take(name: string, clear?: number) {
    const i = picking!;
    slots[i] = newPart(name);
    if (clear !== undefined) { slots[clear] = undefined; drawSlot(clear); }
    drawSlot(i);
    markCurrent();
    solve();   // What fits in this slot depends only on the others, so the list stays as it is.
  }
  function markCurrent() {
    for (const b of picker.querySelectorAll<HTMLElement>('[data-name]'))
      b.setAttribute('aria-pressed', String(b.dataset.name === slots[picking!]?.name));
  }
  function fillPicker() {
    const i = picking!, token = ++pickToken, live = () => token === pickToken;
    const others = slots.some((p, j) => p && j !== i);
    const title = el('h3', 'Checking what fits…'), groups = el('div', '', 'gb-groups'), rest = el('details'), summary = el('summary');
    const list = el('div', '', 'gb-rest'), done = button('Done', () => { closePicker(); pickButton(i).focus(); });
    const top = el('div', '', 'gb-pickhead');
    top.append(title, done);
    rest.append(summary, list);
    rest.hidden = true;
    picker.replaceChildren(top, groups, rest);
    const choices = catalog.filter(kinds[i].takes);
    const misses: Instrument[] = [];
    const using = (name: string, clear?: number): Slots => slots.map((p, j) => j === i ? newPart(name) : j === clear ? undefined : p);
    const order = Object.keys(methods), boxes = new Map<string, HTMLElement>();
    choices.sort((a, b) => order.indexOf(methodOf(a.name)) - order.indexOf(methodOf(b.name)));
    function next(k: number) {
      if (k === choices.length) return finish();
      const a = choices[k], method = methodOf(a.name);
      ask(job(using(a.name), 'fits'), live, r => {
        if (!('fits' in r)) return;
        if (r.fits) {
          let box = boxes.get(method);
          if (!box) {
            box = el('div', '', 'gb-group');
            box.append(el('h4', method));
            boxes.set(method, box);
            groups.append(box);
          }
          const b = button('', () => take(a.name), 'gb-choice');
          b.dataset.name = a.name;
          b.title = a.notes;
          b.append(el('b', a.name), el('span', methods[method][a.name] ?? ''));
          box.append(b);
          markCurrent();
        } else misses.push(a);
        next(k + 1);
      });
    }
    function finish() {
      title.textContent = misses.length === choices.length ? 'Nothing more fits beside the other instruments'
        : others ? 'These fit beside the other instruments' : 'Choose an instrument';
      if (!misses.length) return;
      rest.hidden = false;
      summary.textContent = `${misses.length} ${misses.length === 1 ? 'doesn’t' : 'don’t'} fit`;
      rest.open = misses.length === choices.length;
    }
    rest.addEventListener('toggle', () => {
      if (!rest.open || list.children.length) return;
      for (const a of misses) {
        const row = el('div'), why = el('span'), ways = button('Make room', () => makeRoom(a.name, ways));
        ways.setAttribute('aria-label', `Make room for ${a.name}`);
        row.append(el('b', a.name), why, ways);
        list.append(row);
        if (units === 2) why.textContent = 'No split fits';
        else ask(job(using(a.name), 'why'), live, r => { if ('why' in r) why.textContent = r.why.join(', '); });
      }
    });
    /** Each single change that lets an instrument in: another slot cleared, or a second FM-1. */
    function makeRoom(name: string, ways: HTMLButtonElement) {
      ways.disabled = true;
      ways.textContent = 'Checking…';
      const tries: { text: string; clear?: number; units: number }[] = slots.flatMap((p, j) =>
        p && j !== i ? [{ text: `Clear ${p.name}`, clear: j, units }] : []);
      if (units === 1) tries.push({ text: 'Use two FM-1s', units: 2 });
      const found: HTMLButtonElement[] = [];
      tries.forEach((t, k) => ask(job(using(name, t.clear), 'fits', t.units), live, r => {
        if ('fits' in r && r.fits) found.push(button(t.text, () => {
          units = t.units;
          take(name, t.clear);
          fillPicker();
          picker.querySelector('button')!.focus();
        }));
        if (k < tries.length - 1) return;
        ways.replaceWith(...(found.length ? found : [el('small', 'No single change makes room')]));
        found[0]?.focus();
      }));
      if (!tries.length) ways.replaceWith(el('small', 'Too big for one FM-1'));
    }
    next(0);
  }

  // ---- the result: how full each FM-1 is, and its patch
  function meter(name: string, used: number, text: string, near: boolean) {
    const m = el('div', '', near ? 'gb-meter near' : 'gb-meter'), bar = el('i'), fillBar = el('i');
    fillBar.style.width = `${Math.min(100, 100 * used)}%`;
    bar.append(fillBar);
    m.append(el('span', name), bar, el('span', text));
    return m;
  }
  function show(lineup: Lineup, plan: Plan) {
    const solved = patchesFor(plan, lineup), dual = solved.length === 2;
    const at = slots.flatMap((p, i) => p ? [i] : []);
    result.replaceChildren();
    hearButtons.clear();
    targetCells.length = 0;
    if (lineup.plans.length > 1) {
      const label = el('label', 'Split ', 'gb-split'), split = el('select');
      const names = (group: number[]) => group.map(i => slots[at[i]]!.name).join(' + ');
      lineup.plans.forEach((p, i) => split.append(new Option(
        p.groups.length === 2 ? `A: ${names(p.groups[0])}  /  B: ${names(p.groups[1])}` : names(p.groups[0]), String(i))));
      split.value = String(lineup.plans.indexOf(plan));
      split.onchange = () => {
        show(lineup, lineup.plans[Number(split.value)]);
        result.querySelector('select')!.focus();
      };
      label.append(split);
      result.append(label);
    }
    patches = solved.map((v, i) => dual && v.patch!.name === solved[1 - i].patch!.name
      ? { ...v.patch!, name: `${i ? 'B' : 'A'} · ${v.patch!.name}` } : v.patch!);
    solved.forEach((v, i) => {
      const letter = units === 2 ? 'AB'[i] : '', patch = patches[i];
      plan.groups[i].forEach((part, j) => draw[at[part]](v, j, letter));
      const box = el('div', '', 'gb-machine'), actions = el('div', '', 'gb-actions'), name = el('div', '', 'gb-name'), target = el('span');
      name.append(el('b', letter ? `FM-1 ${letter}` : 'FM-1'), target);
      targetCells.push(target);
      box.append(name,
        meter('Patch', 1 - v.free / (wide ? MAX_PATCH_BYTES : PATCH_HALF), `${v.free} ${v.free === 1 ? 'byte' : 'bytes'} left`, v.free < 256),
        meter('CPU', v.cpu / 100, `${Math.round(v.cpu)} %`, v.cpu > 90));
      if (dual) {
        const b = button('', () => void hear(i as 0 | 1));
        hearButtons.set(i as 0 | 1, b);
        actions.append(b, button(`Send ${letter}`, () => void sendTo([i])));
      }
      actions.append(button('Store…', () => void store(i)), button('Save .json', () => host.save(patch)),
        button('Open in editor', () => { dialog.close(); host.open(patch); }));
      box.append(actions);
      if (v.changes.length) {
        const changes = el('details'), list = el('ul');
        list.append(...v.changes.map(c => el('li', c)));
        changes.append(el('summary', 'What changed to fit'), list);
        box.append(changes);
      }
      result.append(box);
    });
    drawTargets();
    if (dual) {
      const label = el('label', '', 'gb-link'), box = el('input');
      box.type = 'checkbox';
      box.checked = linkThem;
      box.onchange = () => { linkThem = box.checked; };
      label.append(box, 'Link both over Bluetooth when sending, so they play together. A leads.');
      linkNote.textContent = '';
      linking++;
      result.append(label, linkNote);
    }
    if (plan.unmatched.length) {
      const who = plan.unmatched.map(i => slots[at[i]]!.name).join(', ');
      result.append(el('p', `${who}: Sidechain in needs Sidechain out on the other FM-1. A kick on the same FM-1 won’t trigger it.`, 'gb-note gb-warn'));
    }
    const has = (keys: readonly (typeof features[number][0])[]) => slots.some(p => p && keys.some(k => p[k]));
    if (has(features.map(([key]) => key)))
      result.append(el('p', 'Arp, Harmony and Sidechain start off. Turn each on from its card. The CPU figure counts them as on.', 'gb-note'));
    if (has(['sidechainOut', 'sidechainIn']))
      result.append(el('p', 'Sidechain out sends a MIDI message on each kick. Sidechain in turns its instrument down when it hears one. Join two FM-1s with FM-1 LINK, not BT SYNC. You won’t hear it here.', 'gb-note'));
    status.textContent = units === 2 && !dual ? 'It all fits on one FM-1. FM-1 B is free.'
      : solved.some(v => v.cpu > 90) ? 'It fits, with the CPU nearly full.'
      : solved.every(v => v.room) ? 'It fits, with room for more notes.' : 'It fits, with little room for more notes.';
    const heavy = Math.max(...solved.map(v => v.cpu));
    status.classList.toggle('gb-warn', heavy > 100);
    if (heavy > 100) status.textContent = `CPU estimate ${Math.round(heavy)} %. The estimate reads high, so try it. If the FM-1 drops voices or goes silent, choose fewer voices.`;
    // Keep playing through a change. One FM-1's preview has no meaning once the split is gone.
    if (hearing !== undefined && !dual) hearing = 'all';
    drawHear();
    if (hearing !== undefined) render();
  }

  let revision = 0;
  function solve() {
    const id = ++revision;
    ({ wide, compact, pooled, voicePool, elastic } = capacityFor(units));
    machine.forEach((b, i) => b.setAttribute('aria-pressed', String(units === i + 1)));
    undo.hidden = true;
    status.classList.remove('gb-warn');
    if (!slots.some(Boolean)) {
      patches = [];
      result.replaceChildren();
      stop();
      status.textContent = 'Choose an instrument for any slot.';
      return;
    }
    status.textContent = 'Checking…';
    deck.setAttribute('aria-busy', 'true');
    send1.disabled = true;
    result.inert = true;
    ask(job(slots), () => id === revision, reply => {
      if (!('lineup' in reply)) return;
      const { lineup } = reply;
      deck.removeAttribute('aria-busy');
      result.inert = false;
      if (lineup.plans.length) {
        good = structuredClone({ slots, units });
        return show(lineup, lineup.plans[0]);
      }
      patches = [];
      stop();
      result.replaceChildren();
      draw.forEach(d => d());
      status.classList.add('gb-warn');
      status.textContent = units === 1 ? `This doesn’t fit one FM-1: ${lineup.reason}.` : 'No split of this fits two FM-1s.';
      undo.hidden = !good;
    });
  }
  /** Anything but a pick for the open slot changes what fits in it. */
  function change() {
    solve();
    if (picking !== undefined) fillPicker();
  }

  dialog.onclose = () => {
    revision++;
    pickToken++;
    stop();
    fm1s.close();
    worker.terminate();
    void ctx?.close();
    dialog.remove();
  };
  undo.hidden = true;
  play.disabled = start.disabled = send1.disabled = true;
  if (host.device.connected) void fm1s.find().then(() => {
    if (!dialog.open) return fm1s.close();
    drawTargets();
    if (catalog.length && capacityChanged()) change();
  }, () => {});
  machine.forEach(b => { b.disabled = true; });
  worker.onmessage = ({ data }: MessageEvent<Reply>) => {
    if (!('catalog' in data)) return receive?.(data);
    catalog = [...data.catalog].sort((a, b) => a.name.localeCompare(b.name, 'en', { numeric: true }));
    start.disabled = false;
    machine.forEach(b => { b.disabled = false; });
    kinds.forEach((_, i) => drawSlot(i));
    change();
  };
  worker.onerror = () => { stop(); status.textContent = 'Could not load the groovebox builder. Close it and open it again.'; };
}
