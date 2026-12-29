import { addModule, connect } from './patch';
// SPDX-License-Identifier: GPL-3.0-only
// The FM-1's UI as WebAssembly (fm1-ui.ts, firmware/wasm/fm1_ui.c) against the host preview of the same firmware
// (tools/ui_preview.sh): the same patch and page must give the same framebuffer, and the panel must drive it.
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync, statSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { resolve } from 'node:path';
import { beforeAll, describe, expect, it } from 'vitest';
import { BUTTONS, ENCODERS, Fm1Ui } from './fm1-ui';
import { encodePatch } from './patchbin';
import { deviceView } from './poly';
import { PROFILES } from './fm1-profiles';
import { factoryWithPatterns, FM1_PRESETS } from './presets';
import { relocatedPatches } from './community-factory';
import { DEFS } from './modules';
import { devicesOf } from './pages';
import { buildFm1Wasm } from '../scripts/fm1-wasm.mjs';
import { panelOffBy, parseGuideNow } from './protocol';
import { copySave } from './mirror';

const ROOT = resolve(__dirname, '../..');
const WASM = resolve(ROOT, 'web/public/fm1-ui.wasm');
const SRC = ['firmware/wasm/fm1_ui.c', 'firmware/test/host_ui.h', 'firmware/src/panel.c', 'firmware/src/poly_edit.h', 'firmware/src/pages_ui.c', 'firmware/src/seq_ui.c', 'firmware/src/ui.c', 'firmware/src/engine.c', 'firmware/src/presets.h', 'firmware/src/help_ui.c',
  'firmware/src/mt_api.h', 'firmware/src/mt_runtime.h', 'firmware/src/mt_source.h', 'firmware/src/multitrack_controls.h', 'firmware/src/controls.h', 'firmware/src/factory_tier.h',
  'firmware/src/custom_controls.h', 'firmware/src/oct_leds.h', 'firmware/src/held_ui.c'];

/** the preview's framebuffer (RGB565 from its PPM's 8-bit channels, as it wrote them) */
function preview(args: string[]): Uint8Array {
  execFileSync(resolve(ROOT, 'tools/ui_preview.sh'), [resolve(tmpdir(), 'fm1-ui-test.png'), ...args], { cwd: ROOT, stdio: 'pipe' });
  const ppm = readFileSync(resolve(ROOT, 'build/ui_preview.ppm'));
  return ppm.subarray(ppm.length - 240 * 240 * 3);
}

let bytes: Uint8Array<ArrayBuffer>;
beforeAll(() => {
  const stale = !existsSync(WASM) || SRC.some((f) => statSync(resolve(ROOT, f)).mtimeMs > statSync(WASM).mtimeMs);
  if (stale) buildFm1Wasm(WASM);
  bytes = new Uint8Array(readFileSync(WASM));
}, 120_000);

describe('the FM-1 UI as WebAssembly', () => {
  it('maps physical controls and lamps, rejects invalid or mid-press changes, and drops the map on a layout switch', async () => {
    const ui = await Fm1Ui.create(bytes);
    ui.setLayout('classic');
    const kit = Object.keys(FM1_PRESETS).find(n => /808/.test(n))!;
    expect(ui.load(encodePatch(factoryWithPatterns(kit)), '808 KIT')).toBe(0);
    ui.tick(1000);
    // PLAY <-> OCT+, SELECT <-> K1, then SELECT <-> ALGO only on the device page.
    const map = Uint8Array.of(1, 0, 0, 12, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 1, 13, 2, 1, 0, 3, 4, 5, 6, 1);
    ui.setControls(map);
    ui.setLayout('classic');
    expect(() => ui.setControls(map.subarray(1))).toThrow();
    const bad = map.slice();
    bad[3] = 1;
    expect(() => ui.setControls(bad)).toThrow();
    ui.encoder(ENCODERS.k1, 1);
    expect([ui.focusDevice, ui.focusPage]).toEqual([1, 1]);
    expect(ui.lights().buttons.lit & (1 << BUTTONS.octUp)).toBeTruthy();
    // OCT changes drum banks on the kit. On a pitched patch it changes octave,
    // and loading that patch must not discard the custom controls.
    expect(ui.load(encodePatch(FM1_PRESETS['Silver Box']()), 'SILVER BOX')).toBe(0);
    ui.tick(1020);
    ui.button(BUTTONS.play, true);
    expect(ui.held).toBe(1 << BUTTONS.octUp);
    expect(() => ui.setControls(map)).toThrow(/release/i);
    ui.tick(1050);
    ui.button(BUTTONS.play, false);
    expect(ui.held).toBe(0);
    expect(ui.octave).toBe(1);
    ui.setLayout('modern');
    expect(() => ui.setControls(map)).toThrow();
    expect(ui.lights().buttons.lit & (1 << BUTTONS.play)).toBeTruthy();
    ui.setLayout('classic');
    ui.button(BUTTONS.octUp, true);
    ui.tick(1100);
    ui.button(BUTTONS.octUp, false);
    expect(ui.octave).toBe(2);
  });

  it('MODERN selects sparse track keys without playing them or changing the editor’s graph', async () => {
    const patch = FM1_PRESETS['Silver Box']();
    addModule(patch, DEFS.steps, 0, 0).name = 'TRACK 3';
    const modules = deviceView(patch, true).patch.modules;
    const third = modules.findIndex(m => m.type === 'steps' && m.name === 'TRACK 3');
    expect(third).toBeGreaterThan(0);
    const arms: number[][] = [];
    const params: number[] = [];
    const ui = await Fm1Ui.create(bytes, { arms: words => arms.push(words), param: m => params.push(m) });
    ui.setLayout('modern');
    expect(ui.load(encodePatch(patch), 'SILVER BOX')).toBe(0);
    ui.tick(1000);
    const select = (key: number): void => {
      ui.button(BUTTONS.env, true);
      expect(ui.keys(1 << key)).toEqual([]);
      ui.button(BUTTONS.env, false);
      expect(ui.keys(0)).toEqual([]);
    };
    select(5); // A#3, black 3
    expect(arms.at(-1)![third >>> 5] >>> (third & 31) & 1).toBe(1);
    select(1); // F#3, black 1
    expect(arms.at(-1)![third >>> 5] >>> (third & 31) & 1).toBe(0);
    const before = arms.length;
    select(3); // G#3: no track here, Live cannot add one
    expect(arms).toHaveLength(before);
    ui.button(BUTTONS.env, true);
    ui.encoder(ENCODERS.preset, 1);
    ui.button(BUTTONS.env, false);
    ui.button(BUTTONS.env, true);
    ui.button(BUTTONS.lfo, true);
    ui.button(BUTTONS.lfo, false);
    ui.button(BUTTONS.env, false);
    ui.button(BUTTONS.scl, true);
    ui.button(BUTTONS.scl, false);
    // Neither swapping nor deleting the first instrument can invalidate the editor's indices.
    ui.encoder(ENCODERS.preset, 1);
    expect(params.length).toBeGreaterThan(0);
    expect(params.every(m => modules[m] && modules[m].type !== 'steps')).toBe(true);
    select(5);
    expect(arms.at(-1)![third >>> 5] >>> (third & 31) & 1).toBe(1);
  });

  it('MODERN clear music reaches the editor only after SEL, never across a patch load', async () => {
    const ops: number[] = [];
    const ui = await Fm1Ui.create(bytes, { patternOp: op => ops.push(op) });
    ui.setLayout('modern');
    const bin = encodePatch(FM1_PRESETS['Silver Box']());
    expect(ui.load(bin, 'SILVER BOX')).toBe(0);
    let t = 1000;
    const tap = (id: number): void => { ui.tick(t += 50); ui.button(id, true); ui.tick(t += 50); ui.button(id, false); };
    const ask = (): void => {
      ui.button(BUTTONS.env, true);
      tap(BUTTONS.rec);
      tap(BUTTONS.rec);
      ui.button(BUTTONS.env, false);
    };
    ask();
    expect(ui.load(bin, 'OTHER PATCH')).toBe(0);
    tap(BUTTONS.scl);
    ask();
    expect(ops).toEqual([]);
    tap(BUTTONS.scl);
    expect(ops).toEqual([2]);
  });

  it('keeps Cassia playable after rapid turns of its voices row, past its top', async () => {
    const patch = relocatedPatches['Cassia 1']();
    const values: number[] = [];
    const ui = await Fm1Ui.create(bytes, { param: (_m, p, v) => { if (p === 0x80) values.push(v); } });
    expect(ui.load(encodePatch(patch), 'CASSIA 1')).toBe(0);
    const devices = devicesOf(patch, DEFS);
    const d = devices.findIndex(d => d.pages.some(p => p.rows.some(r => r.param === 'voices')));
    expect(d).toBeGreaterThanOrEqual(0);
    const p = devices[d].pages.findIndex(p => p.rows.some(r => r.param === 'voices'));
    const k = devices[d].pages[p].rows.findIndex(r => r.param === 'voices');
    ui.focus(d, p);
    for (let i = 0; i < 20; i++) {
      ui.tick(1000 + i * 10);
      ui.encoder(ENCODERS.k1 + k, 5);
    }
    // (#649: the memory holds Cassia's eight voices; the voices row stops at its top in the binary, gen-presets voiceTops)
    const top = devices[d].pages[p].rows[k].top!;
    expect(top).toBeGreaterThan(1);
    expect([...new Set(values)]).toEqual([top << 16]);
    for (let i = 0; i < top; i++) ui.encoder(ENCODERS.k1 + k, -5);   /* (one step a turn, then held at 1) */
    expect(values.slice(-2)).toEqual([1 << 16, 1 << 16]);
  }, 30_000);

  it('D-1678: presets on a device with a VOICES row (each may load the patch again) keep the pattern chosen on the SEQ page', async () => {
    const patch = FM1_PRESETS['Oracle V']();
    const pats: number[] = [];
    const ui = await Fm1Ui.create(bytes, { pattern: (p) => pats.push(p) });
    expect(ui.load(encodePatch(patch, false, 0, 1), 'ORACLE V')).toBe(0);
    let t = 1000;
    const tap = (id: number): void => { ui.tick(t += 50); ui.button(id, true); ui.tick(t += 50); ui.button(id, false); ui.tick(t += 50); };
    const turn = (n: number, clicks: number): void => { ui.tick(t += 50); ui.encoder(n, clicks); ui.tick(t += 50); };
    const d = devicesOf(patch, DEFS).findIndex(d => d.pages.some(p => p.rows.some(r => r.param === 'voices')));
    expect(d).toBeGreaterThanOrEqual(0);
    tap(BUTTONS.seq);
    turn(ENCODERS.preset, 1);                     // PRESET on the SEQ page: pattern 2
    expect(pats).toEqual([1]);
    for (let k = 0; k < 12; k++) {
      tap(BUTTONS.home);
      ui.focus(d, 0);
      turn(ENCODERS.preset, 1);                   // the device's next preset
      pats.length = 0;
      tap(BUTTONS.seq);
      turn(ENCODERS.preset, -1);                  // pattern 2 still chosen: back to pattern 1, then pattern 2 again
      turn(ENCODERS.preset, 1);
      expect(pats, `after preset ${k + 1}`).toEqual([0, 1]);
    }
  }, 30_000);

  it('draws a device page pixel for pixel as the host preview of the same firmware', async () => {
    const ui = await Fm1Ui.create(bytes);
    const name = Object.keys(FM1_PRESETS)[0];
    expect(ui.load(encodePatch(FM1_PRESETS[name]()), name.toUpperCase(), { slot: 0 })).toBe(0);
    ui.focus(1, 4); // (device 0 is Main: #196)
    const rgba = ui.rgba();
    const want = preview(['0', '1:4', '0']);
    let off = 0;
    for (let i = 0; i < 240 * 240; i++)
      if (rgba[4 * i] !== want[3 * i] || rgba[4 * i + 1] !== want[3 * i + 1] || rgba[4 * i + 2] !== want[3 * i + 2]) off++;
    expect(off).toBe(0);
  }, 120_000);

  it('a track muted on the FM-1 it follows blinks its black key; SEQ held there does not switch the page on its release', async () => {
    const ui = await Fm1Ui.create(bytes);
    const patch = FM1_PRESETS['808 Kit']();
    const track = deviceView(patch, true).patch.modules.findIndex((m) => m.type === 'steps');
    expect(ui.load(encodePatch(patch), '808 KIT')).toBe(0);
    ui.tick(1000);
    const home = ui.page;
    ui.button(BUTTONS.seq, true);   // (the FM-1's SEQ held, mirrored; its black key mutes the track there: MUTE_NOW)
    ui.mute(track, true);
    ui.button(BUTTONS.seq, false);
    ui.tick(1100);
    expect(ui.page).toBe(home);
    ui.button(BUTTONS.seq, true);   // the SEQ page: its roll's selected row is on a black key (#387)
    ui.button(BUTTONS.seq, false);
    expect(ui.page).not.toBe(home);
    const BLACK = [1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25].reduce((m, n) => m | 1 << n, 0);
    const key = (ms: number): number => { ui.tick(ms); return ui.lights().keys.lit & BLACK; };
    const [a, b] = [key(2000), key(2200)];
    const row = a | b;
    expect(Math.min(a, b)).toBe(0);                          // muted: the selected row's key blinks (200 ms)
    expect(row && !(row & row - 1)).toBeTruthy();            // (one key)
    ui.mute(track, false);
    expect([key(2400), key(2600)]).toEqual([row, row]);      // playing: steady
  }, 120_000);
  it('step record (#532): REC held + a white key, a chord, a tie of the key still held, a rest; the editor gets the notes', async () => {
    let notes: { at: number; len: number; note: number; vel: number }[] = [];
    const ui = await Fm1Ui.create(bytes, { track: (_m, ns) => { notes = ns.map(({ at, len, note, vel }) => ({ at, len, note, vel })); } });
    expect(ui.load(encodePatch(FM1_PRESETS['Silver Box']()), 'SILVER BOX')).toBe(0);
    ui.tick(1000);
    const tap = (id: number, at: number): void => { ui.tick(at); ui.button(id, true); ui.tick(at + 50); ui.button(id, false); ui.tick(at + 100); };
    tap(BUTTONS.seq, 1200);                       // the SEQ page: PATTERN's roll
    expect(ui.page).toBe(8);
    const [STEP1, C4, E4, G4, D4] = [0, 7, 11, 14, 9].map((n) => 1 << n);
    ui.button(BUTTONS.rec, true);                 // REC held + step 1's white key: step record there (D-804)
    ui.keys(STEP1);
    ui.button(BUTTONS.rec, false);                // (REC's release then does nothing)
    ui.keys(0);
    expect(notes).toEqual([]);                    // (started: nothing written, step 1 not switched)
    const played = ui.keys(C4 | E4 | G4);         // a chord: each key sounds as it goes down
    expect(played.filter((p) => p.on).length).toBe(3);
    ui.keys(C4);                                  // E4, G4 let go; C4 held
    tap(BUTTONS.lfo, 1500);                       // the tie: C4 on through step 2, the cursor there
    ui.keys(C4 | D4);                             // D4 added on step 2
    ui.keys(C4);
    ui.keys(0);                                   // the last key let go: written, the cursor on step 3
    tap(BUTTONS.lfo, 1800);                       // a rest on step 3
    ui.keys(E4);
    ui.keys(0);                                   // E4 on step 4
    const sorted = [...notes].sort((a, b) => a.at - b.at || a.note - b.note);
    expect(sorted).toEqual([
      { at: 0, len: 2, note: 60, vel: 100 }, { at: 0, len: 1, note: 64, vel: 100 }, { at: 0, len: 1, note: 67, vel: 100 },
      { at: 1, len: 1, note: 62, vel: 100 }, { at: 3, len: 1, note: 64, vel: 100 },
    ]);
    tap(BUTTONS.home, 2000);                      // HOME: step record ends, the page stays
    expect(ui.page).toBe(8);
    tap(BUTTONS.rec, 2200);                       // REC tapped, stopped: step record again, on the page's first step (1),
    ui.keys(G4);                                  // not the cursor's last (5): G4 replaces step 1's chord
    ui.keys(0);
    expect(notes.filter((n) => n.at === 0)).toEqual([{ at: 0, len: 1, note: 67, vel: 100 }]);
    expect(notes.some((n) => n.at === 4)).toBe(false);
    tap(BUTTONS.rec, 2400);                       // REC again: it ends
    ui.keys(G4);
    ui.keys(0);
    expect(notes.length).toBe(3);                 // playing after step record leaves the pattern unchanged
  }, 30_000);
  it.each([true, false])('captures a Side chord after Harmonizer with preview %s', async preview => {
    const patch = FM1_PRESETS['Silver Box']();
    const main = patch.modules.find(m => m.type === 'fm1')!;
    const track = patch.modules.find(m => m.type === 'steps')!;
    delete track.notes;
    // The selected Silver Box's own Harmony sits after its track: move it in front, the track then feeds the Arpeggiator.
    const h = patch.modules.find(m => m.type === 'harm')!;
    const arp = patch.modules.find(m => m.type === 'arp')!;
    h.params.type = 1;
    delete h.bypass;
    patch.cables = patch.cables.filter(c => !(c.to.port === 'keys' && [track.id, h.id, arp.id].includes(c.to.module)));
    expect(connect(patch, DEFS, { module: main.id, port: 'keys' }, { module: h.id, port: 'keys' })).toBe(true);
    expect(connect(patch, DEFS, { module: h.id, port: 'keys' }, { module: track.id, port: 'keys' })).toBe(true);
    expect(connect(patch, DEFS, { module: track.id, port: 'keys' }, { module: arp.id, port: 'keys' })).toBe(true);
    let notes: { at: number; note: number }[] = [];
    const ui = await Fm1Ui.create(bytes, { track: (_id, n) => { notes = n; } });
    expect(ui.load(encodePatch(patch), 'HARM CAPTURE')).toBe(0); ui.tick(1000);
    let time = 1000;
    const button = (id: number, down: boolean) => { ui.tick(time += 60); return ui.button(id, down); };
    const tap = (id: number) => { button(id, true); button(id, false); };
    tap(BUTTONS.seq); tap(BUTTONS.rec);
    if (!preview) { button(BUTTONS.scl, true); tap(BUTTONS.fx); button(BUTTONS.scl, false); }
    const control = ui.keys(1 << 3);
    expect(control).toEqual([expect.objectContaining({ kind: 3, note: 3, on: true })]);
    const played = ui.keys((1 << 3) | (1 << 7));
    expect(played.filter(p => p.on).map(p => p.note)).toEqual(preview ? [60,63,67] : []);
    expect(played.every(p => p.kind === 1)).toBe(true); // direct track audition, never harmonized twice
    ui.keys(1 << 7); expect(notes).toEqual([]); // a control release never commits
    ui.keys(0);
    expect(notes.map(n => [n.at,n.note])).toEqual([[0,60],[0,63],[0,67]]);
  });

  it('piano keys play outside recording; step preview can be silent and recover a missed toggle', async () => {
    let notes: { at: number; len: number; note: number; vel: number }[] = [];
    const patch = FM1_PRESETS['Silver Box']();
    const ui = await Fm1Ui.create(bytes, { track: (_m, n) => { notes = n; } });
    const copy = await Fm1Ui.create(bytes);
    for (const u of [ui, copy]) { expect(u.load(encodePatch(patch), 'SILVER BOX')).toBe(0); u.tick(1000); }
    let time = 1000;
    const button = (id: number, down: boolean) => { ui.tick(time += 60); return ui.button(id, down); };
    const tap = (id: number) => { button(id, true); button(id, false); };
    tap(BUTTONS.seq);
    for (let key = 0; key < 27; key++) {
      expect(ui.keys(1 << key)).toEqual([{ note: 53 + key, vel: Math.floor(100 * 65536 / 127), on: true }]);
      expect(ui.keys(0)).toEqual([{ note: 53 + key, vel: 0, on: false }]);
    }
    expect(notes).toEqual([]);
    tap(BUTTONS.rec);
    expect(ui.guide()!.stepRecord).toBe(true);
    expect(ui.keys(1 << 7).some(p => p.note === 60 && p.on)).toBe(true);
    button(BUTTONS.scl, true);
    expect(button(BUTTONS.fx, true)).toEqual([expect.objectContaining({ note: 60, vel: 0, on: false, kind: 1 })]);
    button(BUTTONS.fx, false);
    button(BUTTONS.scl, false);
    expect(ui.keys(0)).toEqual([]);
    expect(notes).toEqual([{ at: 0, len: 1, note: 60, vel: 100 }]);
    expect(ui.keys((1 << 11) | (1 << 14))).toEqual([]);
    expect(ui.keys(0)).toEqual([]);
    expect(notes).toEqual([{ at: 0, len: 1, note: 60, vel: 100 }, { at: 1, len: 1, note: 64, vel: 100 }, { at: 1, len: 1, note: 67, vel: 100 }]);
    expect(panelOffBy(copy.guide()!, ui.guide()!)).toContain('note preview');
    copy.align(ui.guide()!);
    expect(panelOffBy(copy.guide()!, ui.guide()!)).toEqual([]);
    expect(copy.keys(1 << 9)).toEqual([]);
    copy.keys(0);
    button(BUTTONS.scl, true); tap(BUTTONS.fx); button(BUTTONS.scl, false);
    expect(ui.keys(1 << 9).some(p => p.note === 62 && p.on)).toBe(true);
    ui.keys(0);
    tap(BUTTONS.rec);
    expect(ui.guide()!.stepRecord).toBe(false);
    const recorded = [...notes];
    ui.keys(1 << 4); ui.keys(0);
    expect(notes).toEqual(recorded);
  }, 30_000);

  it('#549: a copy that replays the FM-1\'s buttons and keys stays where the FM-1 is; one that gets no keys is put back by its state', async () => {
    // the FM-1 (every input) and two copies of its panel logic following it: one given the buttons and the reported keys
    // (KEYS_NOW), one the buttons only (older firmware: the SEQ page's keys send no MIDI)
    const make = async (): Promise<Fm1Ui> => {
      const u = await Fm1Ui.create(bytes);
      expect(u.load(encodePatch(FM1_PRESETS['Silver Box']()), 'SILVER BOX')).toBe(0);
      u.tick(1000);
      return u;
    };
    const fm1 = await make(), keyed = await make(), plain = await make();
    let t = 1000;
    const all = [fm1, keyed, plain];
    const button = (id: number, down: boolean): void => { t += 60; for (const u of all) { u.tick(t); u.button(id, down); } };
    const keys = (bits: number): void => { t += 60; for (const u of [fm1, keyed]) { u.tick(t); u.keys(bits); } };
    const tap = (id: number): void => { button(id, true); button(id, false); };
    const off = (u: Fm1Ui): string[] => panelOffBy(u.guide()!, fm1.guide()!);
    tap(BUTTONS.seq);                               // the SEQ page: PATTERN's roll
    expect(fm1.page).toBe(8);
    button(BUTTONS.scl, true);                      // SEL held + a key: the pen (the view moves), SEL's release opens nothing
    keys(1 << 0);
    keys(0);
    button(BUTTONS.scl, false);
    expect(fm1.page).toBe(8);
    expect(off(keyed)).toEqual([]);
    expect(off(plain)).toEqual(['page']);           // (it took SEL as tapped: the SONG page)
    plain.align(fm1.guide()!);
    expect(off(plain)).toEqual([]);
    button(BUTTONS.rec, true);                      // REC held + step 3's white key: step record from step 3
    keys(1 << 4);
    button(BUTTONS.rec, false);
    keys(0);
    expect(fm1.guide()!.stepRecord && fm1.guide()!.cursor === 2).toBe(true);
    expect(off(keyed)).toEqual([]);
    expect(off(plain)).toContain('step record');
    plain.align(fm1.guide()!);
    expect(off(plain)).toEqual([]);
    tap(BUTTONS.rec);                               // REC: step record ends on all three
    expect(off(keyed)).toEqual([]);
    expect(off(plain)).toEqual([]);
    expect(fm1.guide()!.raw).toEqual(keyed.guide()!.raw);
  }, 30_000);

  it('#1861: GUIDE_NOW across the menu\'s areas: byte 15 the page, byte 6 the older menu\'s tab for an older editor; a copy follows an older FM-1 by its tab', async () => {
    const make = async (): Promise<Fm1Ui> => {
      const u = await Fm1Ui.create(bytes);
      expect(u.load(encodePatch(FM1_PRESETS['Silver Box']()), 'SILVER BOX')).toBe(0);
      u.tick(1000);
      return u;
    };
    const fm1 = await make(), copy = await make();
    let t = 1000;
    const turn = (enc: number): void => { t += 60; fm1.tick(t); fm1.encoder(enc, 1); };
    fm1.button(BUTTONS.glo, true);
    fm1.button(BUTTONS.glo, false);
    expect(fm1.page).toBe(5);
    // every page in turn (SELECT the next area's first page, ALGO the area's next page): [byte 15, byte 6]. Byte 6 is
    // the tab holding the page's first row as an editor before the areas reads it (MIDI 0, PANEL 1, SYSTEM 2, EQ 3,
    // INFO 4, GUIDE 5; bit 7 the second page, bit 6 the third, bit 5 the fourth), so its copy shows the older menu there
    const seen: number[][] = [];
    for (const n of [4, 3, 3, 2, 4]) {
      for (let i = 0; i < n; i++) {
        const g = fm1.guide()!;
        seen.push([g.raw[15], g.raw[6]]);
        if (i < n - 1) turn(ENCODERS.algo);
      }
      turn(ENCODERS.select);
    }
    // (byte 15 append-only, D-481: 0..10 as 1.42 numbered them, LINK › BT SYNC 15, then SYSTEM's pages 11..14 as before)
    const wire = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 11, 12, 13, 14];
    expect(seen).toEqual([0x01, 0x81, 0x00, 0x00, 0x00, 0xc0, 0xe0, 0x02, 0x03, 0xc2, 0xc2, 0x81, 0x81, 0x02, 0x04, 0x05].map((tab, k) => [wire[k], tab]));
    // a newer copy following an older FM-1 on MIDI 3/4 (its 15 bytes, the tab in byte 6): the copy goes to MIDI > LEARN
    const old = copy.guide()!.raw.slice(0, 15);
    old[1] = 5;
    old[6] = 0xc0;
    const fm1Old = parseGuideNow(old)!;
    expect(panelOffBy(copy.guide()!, fm1Old)).toContain('page');
    copy.align(fm1Old);
    expect(copy.page).toBe(5);
    expect(copy.guide()!.menuPage).toBe(5);
    expect(panelOffBy(copy.guide()!, fm1Old)).toEqual([]);
  }, 30_000);

  it('P-locks (#524) on drums: a held step + ALGO + K1 locks the device\'s first row on it; the editor gets the locks', async () => {
    let got: { module: number; pat: number; locks: { at: number; module: number; param: number; value: number }[] } | null = null;
    const ui = await Fm1Ui.create(bytes, { locks: (module, pat, locks) => { got = { module, pat, locks }; } });
    expect(ui.load(encodePatch(FM1_PRESETS['808 Kit']()), '808 KIT')).toBe(0);
    ui.tick(1000);
    const tap = (id: number, at: number): void => { ui.tick(at); ui.button(id, true); ui.tick(at + 50); ui.button(id, false); ui.tick(at + 100); };
    tap(BUTTONS.seq, 1200);                       // the SEQ page: PATTERN's roll
    ui.keys(1 << 4);                              // step 3 held
    ui.encoder(1, 1);                             // ALGO: the Silver Box's first page
    ui.encoder(2, 2);                             // K1: its first row locked on step 3
    ui.keys(0);
    expect(got).not.toBeNull();
    expect(got!.pat).toBe(0);
    expect(got!.locks.length).toBe(1);
    expect(got!.locks[0].at).toBe(2);
  }, 30_000);
  it('#1177, #1178: SEQ held + SAVE copies the pattern, SEQ held + HOME twice clears all; the page hears each as PATTERN_OP', async () => {
    const ops: number[][] = [];
    const pats: number[] = [];
    const ui = await Fm1Ui.create(bytes, { patternOp: (op, from, to) => ops.push([op, from, to]), pattern: (p) => pats.push(p) });
    expect(ui.load(encodePatch(FM1_PRESETS['Meridian 8']()), 'MERIDIAN 8')).toBe(0);
    let t = 1000;
    const tap = (id: number): void => { ui.tick(t += 50); ui.button(id, true); ui.tick(t += 50); ui.button(id, false); ui.tick(t += 50); };
    tap(BUTTONS.seq);                             // the SEQ page
    ui.button(BUTTONS.seq, true);
    tap(BUTTONS.save);                            // pattern 1 to the first empty number after it: pattern 2
    expect(ops).toEqual([[1, 0, 1]]);
    expect(pats.at(-1)).toBe(1);
    tap(BUTTONS.home);                            // asks
    expect(ops.length).toBe(1);
    tap(BUTTONS.home);                            // again within 3 s: cleared
    expect(ops.at(-1)).toEqual([2, 0, 0]);
    expect(pats.at(-1)).toBe(0);
    tap(BUTTONS.octUp);                           // D-838: pattern 1 of every track doubled
    expect(ops.at(-1)).toEqual([4, 0, 0]);
    tap(BUTTONS.octDown);                         // D-841: and halved
    expect(ops.at(-1)).toEqual([5, 0, 0]);
    ui.button(BUTTONS.seq, false);
    ui.tick(t += 50);
    expect(ui.page).toBe(8);                      // (SEQ's release: the SEQ page stays)
  }, 30_000);
  it('the panel drives it: SELECT / ALGO move the focus (and say so), K1 sets a parameter, HOME goes to the device\'s first page, then back along the trail', async () => {
    const focus: [number, number][] = [];
    const params: number[][] = [];
    const ui = await Fm1Ui.create(bytes, { focus: (d, g) => focus.push([d, g]), param: (m, p, v) => params.push([m, p, v]) });
    const kit = Object.keys(FM1_PRESETS).find((n) => /808/.test(n))!;
    expect(ui.load(encodePatch(factoryWithPatterns(kit)), '808 KIT')).toBe(0);   // (with its 1.24.1 patterns: the kick's steps)
    ui.tick(10_000);
    expect([ui.focusDevice, ui.focusPage]).toEqual([1, 0]); // the home device (#196): the 808 kit card, after Main (its track inside)
    ui.encoder(ENCODERS.algo, 1);
    ui.encoder(ENCODERS.select, 1);
    ui.encoder(ENCODERS.select, 1);
    ui.encoder(ENCODERS.algo, 1);
    // (the kit's FX drawer: its effects Drive and Reverb are devices right after it, D-945; Reverb has two pages)
    expect([ui.focusDevice, ui.focusPage]).toEqual([3, 1]); // (Reverb: its second page)
    ui.encoder(ENCODERS.select, -1);
    ui.encoder(ENCODERS.select, -1);
    ui.encoder(ENCODERS.algo, 1);
    expect([ui.focusDevice, ui.focusPage]).toEqual([1, 1]); // (the 808 kit card: its snare drum page)
    expect(focus.at(-1)).toEqual([1, 1]);
    ui.takeDirty();
    ui.encoder(ENCODERS.k1, 3);
    expect(params.length).toBe(1);
    expect(ui.takeDirty()).toBe(true);
    ui.tick(12_000);
    const tap = (id: number, at: number): void => { ui.tick(at); ui.button(id, true); ui.tick(at + 50); ui.button(id, false); ui.tick(at + 100); };
    tap(BUTTONS.home, 12_000);                 // HOME on a device's second page: its first page, the editor told (#391)
    expect([ui.page, ui.focusDevice, ui.focusPage]).toEqual([0, 1, 0]);
    expect(focus.at(-1)).toEqual([1, 0]);
    tap(BUTTONS.home, 12_300);                 // on the patch's home page: nothing
    expect([ui.page, ui.focusDevice, ui.focusPage]).toEqual([0, 1, 0]);
    tap(BUTTONS.seq, 13_000);                  // the SEQ page, HOME back
    expect(ui.page).toBe(8);
    tap(BUTTONS.home, 13_500);
    expect(ui.page).toBe(0);
    tap(BUTTONS.seq, 13_700);                  // the SEQ page: the kick's steps light their keys
    expect(ui.page).toBe(8);
    expect(ui.lights().keys.lit).not.toBe(0);
    expect(ui.lights().keys.lit & 1).toBe(1);  // (the kick on step 1: the first white key, F3)
    tap(BUTTONS.seq, 13_900);
    expect(ui.lights().buttons.lit & (1 << BUTTONS.play)).not.toBe(0);     // stopped: PLAY's red LED
    tap(BUTTONS.play, 14_000);
    expect(ui.lights().buttons.breath & (1 << BUTTONS.play)).not.toBe(0);  // running: the green one breathes
  }, 30_000);

  it('OCT- / OCT+ show the octave by brightness: the glow, the mid level, lit; nothing breathes for it (D-1495)', async () => {
    const ui = await Fm1Ui.create(bytes);
    expect(ui.load(encodePatch(FM1_PRESETS['Silver Box']()), 'SILVER BOX')).toBe(0);
    const tap = (id: number, at: number): void => { ui.tick(at); ui.button(id, true); ui.tick(at + 50); ui.button(id, false); ui.tick(at + 100); };
    const level = (id: number): string => {
      const b = ui.lights().buttons, m = 1 << id;
      return `${b.lit & m ? 'lit' : ''}${b.mid & m ? 'mid' : ''}${b.dim & m ? 'dim' : ''}${b.breath & m ? 'breath' : ''}`;
    };
    ui.tick(1000);
    expect([ui.octave, level(BUTTONS.octUp), level(BUTTONS.octDown)]).toEqual([0, '', '']);
    const seen: [number, string, string][] = [];
    for (let i = 0; i < 3; i++) {
      tap(BUTTONS.octUp, 2000 + 400 * i);
      seen.push([ui.octave, level(BUTTONS.octUp), level(BUTTONS.octDown)]);
    }
    for (let i = 0; i < 5; i++) {
      tap(BUTTONS.octDown, 4000 + 400 * i);
      seen.push([ui.octave, level(BUTTONS.octUp), level(BUTTONS.octDown)]);
    }
    expect(seen).toEqual([[1, 'dim', ''], [2, 'middim', ''], [3, 'lit', ''],
      [2, 'middim', ''], [1, 'dim', ''], [0, '', ''], [-1, '', 'dim'], [-2, '', 'middim']]);
  });

  it('a Matryoshka FM-1\'s MIDI out, fed back through its profile, does what its panel did (#120)', async () => {
    const focus: [number, number][] = [];
    const ui = await Fm1Ui.create(bytes, { focus: (d, g) => focus.push([d, g]) });
    const kit = Object.keys(FM1_PRESETS).find((n) => /808/.test(n))!;
    expect(ui.load(encodePatch(FM1_PRESETS[kit]()), '808 KIT')).toBe(0);
    let t = 10_000;
    // recorded from the panel: SELECT +1 twice, ALGO +1 (CC 20 / 21), SEQ pressed and let go (CC 89), HOME pressed and let go (CC 87)
    const recorded = [[0xb0, 20, 1], [0xb0, 20, 1], [0xb0, 21, 1], [0xb0, 89, 127], [0xb0, 89, 0], [0xb0, 87, 127], [0xb0, 87, 0]];
    const pages: number[] = [];
    for (const m of recorded)
      for (const i of PROFILES.matryoshka.translate(m)) {
        ui.tick((t += 60));
        if (i.t === 'button') ui.button(i.id, i.down);
        else if (i.t === 'enc') ui.encoder(i.n, i.clicks);
        ui.tick((t += 60));
        pages.push(ui.page);
      }
    // SELECT from the home device (1, the 808 kit card) to its FX drawer's effects (D-945): Drive, Reverb, ALGO Reverb's next page
    expect(focus).toEqual([[2, 0], [3, 0], [3, 1]]);
    expect(pages).toEqual([0, 0, 0, 0, 8, 8, 0]);           // SEQ opens on its release, HOME goes back
  }, 30_000);

  it('the FM-1\'s own SAVE, replayed on the copy that follows it, runs no Save of the editor\'s (D-457; mirror.ts copySave)', async () => {
    // (the editor's Save would write its own copy of each preset the FM-1's SAVE stored: a second record on the FM-1)
    let following = true, saves = 0;
    const ui = await Fm1Ui.create(bytes, { save: copySave(() => following, () => saves++) });
    expect(ui.load(encodePatch(FM1_PRESETS['Silver Box']()), 'SILVER BOX')).toBe(0);
    let t = 10_000;
    const tapSave = (): void => {   // (SAVE pressed and let go on the FM-1: CC 88, through the Matryoshka profile)
      for (const m of [[0xb0, 88, 127], [0xb0, 88, 0]])
        for (const i of PROFILES.matryoshka.translate(m)) {
          ui.tick((t += 60));
          if (i.t === 'button') ui.button(i.id, i.down);
          ui.tick((t += 60));
        }
      ui.tick((t += 600));
    };
    tapSave();
    expect(saves).toBe(0);
    following = false;   // (the FM-1 tab on its own: its SAVE is the editor's)
    tapSave();
    expect(saves).toBe(1);
  }, 30_000);

  it('D-942: the copy\'s palette sidebar names an entry by its preset alone; with none its patch', async () => {
    const ui = await Fm1Ui.create(bytes);
    const kit = Object.keys(FM1_PRESETS).find((n) => /808/.test(n))!;
    expect(ui.load(encodePatch(FM1_PRESETS[kit]()), '808 KIT')).toBe(0);
    let t = 10_000;
    // the sidebar's black keys 1 and 2 (pal_ui.c: x 164 to the edge, from y 39 and 58, 14 px each)
    const sidebar = (name: string, preset: string): string[] => {
      ui.palette([{ state: 1, slot: 0, pattern: 0, name: 'MONOLITH D' }, { state: 1, slot: 1, pattern: 0, name, preset }], 0, null);
      ui.button(BUTTONS.home, true);
      ui.tick((t += 400));
      const fb = ui.rgba();
      const key = (y0: number): string => {
        const px: number[] = [];
        for (let y = y0; y < y0 + 14; y++) px.push(...fb.subarray((y * 240 + 164) * 4, (y * 240 + 240) * 4));
        return px.join();
      };
      const r = [key(39), key(58)];
      ui.button(BUTTONS.home, false);
      ui.tick((t += 100));
      return r;
    };
    const plain = sidebar('808 KIT', '');
    const named = sidebar('808 KIT', 'BRIGHT PAD');
    expect(named[0]).toBe(plain[0]);       // (no preset: the patch's name)
    expect(named[1]).not.toBe(plain[1]);   // BRIGHT PAD
    expect(sidebar('SILVER BOX', 'BRIGHT PAD')[1]).toBe(named[1]);   // (the preset alone: no patch name)
    expect(sidebar('808 KIT', '')[1]).toBe(plain[1]);
  }, 30_000);
});
