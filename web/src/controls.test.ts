// SPDX-License-Identifier: GPL-3.0-only
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { BUTTON_ID, CONDITIONS, CONTROLS, fixedDoes, LAYOUT_KEYS, LAYOUT_NAME, rowsOf, type Gesture, gestureSpec, gestureText, HELP_STATES, HINTS, hintText, rowSpec, sheetRows, stateRows } from './controls';
import { MODERN146 } from './modern146';
import { fm1HelpGroups } from './controls-help';
import { FIXED_DOES } from './modules';
import { BUTTONS } from './fm1-ui';
import { controlsHeader, readmeWithControls } from '../scripts/controls-h';
import { checkLayout, checkOneHeld, CLASSIC, MODERN, type Layout } from './controls-layout';

describe('the controls table (#553)', () => {
  it('names the buttons by the panel\'s matrix ids', () => {
    const want: Record<string, number> = { 'OCT-': BUTTONS.octDown, 'OCT+': BUTTONS.octUp, FX: BUTTONS.fx, SEL: BUTTONS.scl, ENV: BUTTONS.env,
      LFO: BUTTONS.lfo, EDIT: BUTTONS.edit, GLO: BUTTONS.glo, HOME: BUTTONS.home, SAVE: BUTTONS.save, ARP: BUTTONS.arp, SEQ: BUTTONS.seq,
      PLAY: BUTTONS.play, REC: BUTTONS.rec };
    for (const [b, id] of Object.entries(want)) expect(BUTTON_ID[b as keyof typeof BUTTON_ID], b).toBe(id);
  });
  it('writes a gesture in the sheet\'s row spec', () => {
    expect(gestureSpec({ hold: 'HOME', do: [{ encoder: 'PRESET' }] })).toBe('k:HOME|t:+|n:PRESET');
    expect(gestureSpec({ do: [{ button: 'REC' }, { button: 'HOME' }] })).toBe('k:REC|t:/|k:HOME');
    expect(gestureSpec({ do: [{ button: 'GLO' }], how: 'hold 2 s' })).toBe('t:hold|k:GLO|t:2 s');
    expect(gestureSpec({ hold: 'step', do: [{ knobs: '2' }] })).toBe('t:hold step +|c:2');
    expect(gestureSpec({ do: [{ knobs: '1' }], where: 'on END' })).toBe('c:1|t:on END');
    expect(gestureSpec({ do: [{ key: 'black', n: 10 }] })).toBe('b:10');
    const together: Gesture = { do: [{ button: 'HOME' }, { button: 'OCT-' }, { button: 'OCT+' }], join: 'together', how: 'hold 2 s' };
    expect(gestureSpec(together)).toBe('k:HOME|t:+|k:OCT-|t:+|k:OCT+|t:2 s');   // (#631: held together, 2 s)
    expect(gestureText(together)).toBe('HOME + OCT- + OCT+ held 2 s');
  });
  it('uses every condition, and a state never lists the same words twice', () => {
    for (const c of CONDITIONS) expect(LAYOUT_KEYS.some((l) => rowsOf(l).some((r) => r.when?.replace('!', '') === c)), c).toBe(true);
    for (const l of LAYOUT_KEYS)
      for (const s of HELP_STATES)
        for (const tab of ['state', 'everywhere'] as const) {
          const specs = sheetRows(s, tab, false, l).flatMap((r) => ('gesture' in r ? [`${tab === 'state' ? rowSpec(r, s) : rowSpec(r)}|${r.when ?? ''}`] : []));
          expect(new Set(specs).size, `${l} ${s} ${tab}`).toBe(specs.length);
        }
  });
  it('MODERN (#552): CLASSIC\'s rows as they were, its own gestures, each gesture once per state', () => {
    const modern = rowsOf('modern'), ids = new Set(modern.map((r) => r.id));
    expect(rowsOf('classic')).toBe(CONTROLS);
    for (const gone of ['clear', 'list-home', 'list-pages', 'out-35mm', 'seq', 'sr-lock-pages', 'pattern-browse', 'held-chance-select', 'sr-back', 'seq-back', 'arm-several', 'tempo', 'learn-mode',
      'song-page', 'song-back', 'song-play', 'song-delete', 'song-pattern', 'song-add', 'held-micro']) expect(ids.has(gone), gone).toBe(false);
    for (const own of ['lock', 'redo', 'erase-key', 'held-move', 'held-copy', 'sr-micro', 'track-defaults', 'play-page', 'hand', 'lock-devices', 'track-page',
      'tracks-page', 'tracks-back', 'song-pages', 'song-cursor-key', 'song-pattern-key', 'song-pen']) expect(ids.has(own), own).toBe(true);
    for (const kept of ['held-velocity', 'held-row-offset', 'lock-pages']) expect(ids.has(kept), kept).toBe(true);   // (the held step and the row's feel offset as CLASSIC's, owner and DiveAudit 2026-12-14)
    const g = (id: string): string => gestureText(modern.find((r) => r.id === id)!.gesture);
    const track = MODERN146 ? 'GLO' : 'ENV', palette = MODERN146 ? 'ENV' : 'GLO', song = MODERN146 ? 'PLAY' : 'SEQ';
    expect(ids.has('pen')).toBe(false);
    expect(ids.has('song-mute')).toBe(MODERN146);
    if (MODERN146) expect(g('song-mute')).toBe('SEQ held + a black key');
    // G1, "thing, verb" (D-1914..D-1921, D-1930..D-1934): SEQ jumps to STEPS (on STEPS to SONG), ENV to TRACKS (D-1981); SELECT
    // down, ALGO sideways; a verb held + key n is thing n; SEL + white key n takes step n in hand; the palette button + PRESET the patches;
    // on SONG the keys alone as STEPS' (no cursor), an entry held or in hand, and a held button + a key for song selection or cue
    expect([g('tracks-page'), g('track'), g('track-page'), g('steps-page'), g('hand'), g('lock-devices'), g('patch')]).toEqual([
      'ENV tapped', 'SELECT', 'ALGO', 'ALGO', 'SEL held + a white key', 'a held step + SELECT', `${palette} held + PRESET`]);
    expect([g('track-key'), g('track-instrument'), g('track-delete'), g('music-clear')]).toEqual([
      `${track} held + a black key`, `${track} held + PRESET`, `${track} held + LFO`, `${track} held + REC twice`]);
    expect([g('song-pages'), g('song-cursor-key'), g('song-pattern-key'), g('song-cue'), g('song-sel'), g('song-pen'), g('song-shift')]).toEqual([
      'ALGO', 'a white key', 'a black key', `${song} held + a white key`, `${song} held + a black key`, 'K1..K3', 'a held step + K2']);
    expect([g('env'), g('palette'), g('mute'), g('arm'), g('solo'), g('fx-switch'), g('pattern-copy'), g('pattern-pick')]).toEqual([
      'SEQ', `${palette} held + a black key tapped`, 'PLAY held + a black key', 'REC held + a black key', MODERN146 ? 'SEL held + a black key' : 'PLAY held + a white key',
      'FX held + a black key', 'SAVE held + a black key', 'SEQ held + a black key']);
    expect([g('undo'), g('redo'), g('sr-note'), g('erase-key')]).toEqual(['EDIT held + OCT-', 'EDIT held + OCT+', 'LFO held + any key', 'LFO held + any key']);
    expect([g('held-ratchet'), g('accent'), g('sr-accent'), g('fill')]).toEqual([
      'a held step + FX tapped', 'FX held + a white key', 'FX held + the keys', 'PLAY held + FX held']);
    expect([g('arp-toggle'), g('arp-panel'), g('arp-instrument'), g('arp-switch'), g('arp-knobs')]).toEqual([
      'ARP tapped', 'ARP held', 'ARP held + SELECT', 'ARP held + a black key', 'ARP held + K1..K4']);
    for (const s of HELP_STATES) {
      const everywhere = sheetRows(s, 'everywhere', false, 'modern').map((r) => r.id);
      for (const id of ['arp-toggle', 'arp-panel', 'fill']) expect(everywhere.includes(id), `${s}: ${id}`).toBe(s !== 'menu' && s !== 'sandbox');
    }
    const ratchet = sheetRows('step', 'state', false, 'modern').find((r) => r.id === 'sr-ratchet');
    expect(ratchet && 'gesture' in ratchet && gestureText(ratchet.gesture)).toBe('FX tapped');
    expect(sheetRows('device', 'state', false, 'modern').some((r) => r.id === 'patch-buttons')).toBe(false);
    expect(fm1HelpGroups('modern').flatMap((g) => g.rows.map((r) => r.text)).join(' ')).not.toMatch(/patch buttons|Page button/);
    expect(g('clear-all')).toBe('K4');
    expect(LAYOUT_NAME).toEqual({ classic: 'CLASSIC', modern: 'MODERN' });
  });
  it('controls.h is what export-defs writes from it (npm run export-defs)', () => {
    const src = (p: string): string => readFileSync(new URL(`../../firmware/src/${p}`, import.meta.url), 'utf8');
    expect(controlsHeader(src('help_ui.c'), src('font_bc.h'), src('panel.c'))).toBe(src(MODERN146 ? 'controls146.h' : 'controls.h'));
  });
  it('refuses a condition help_ui.c does not define', () => {
    expect(() => controlsHeader('', readFileSync(new URL('../../firmware/src/font_bc.h', import.meta.url), 'utf8'), '')).toThrow(/hc_list/);
  });
  it('makes the hint lines from the rows\' hints', () => {
    for (const x of HINTS) expect(hintText(x), x.id).not.toBe('');
    expect(() => hintText({ id: 'x', items: ['no-such-row'], width: 228 })).toThrow(/no row/);
  });
  it('the ? card lists every row of every state, in the sheet\'s order', () => {
    const groups = fm1HelpGroups();
    for (const s of HELP_STATES) {
      const g = groups.find((x) => x.state === s);
      expect(g?.rows.map((r) => r.keys) ?? [], s).toEqual(stateRows(s).map((r) => gestureText(r.gesture)));   // (CLASSIC's SOUNDS: none)
    }
    expect(groups.find((g) => g.title === 'Everywhere')!.rows.some((r) => r.keys === 'PLAY held + PRESET')).toBe(true);
  });
  it('FIXED_DOES says what the table says GLO, SEL and ENV do', () => {
    expect(FIXED_DOES).toEqual({ glo: fixedDoes('GLO'), scl: fixedDoes('SEL'), env: fixedDoes('ENV') });
  });
  // export-defs writes the README once, from the default MODERN table.
  it.runIf(!MODERN146)('the README\'s list of controls is the table\'s (npm run export-defs)', () => {
    const readme = readFileSync(new URL('../../README.md', import.meta.url), 'utf8');
    expect(readmeWithControls(readme)).toBe(readme);
  });
});

describe('the layouts (#552)', () => {
  const edit = (f: (l: Layout) => void): Layout => {
    const l = structuredClone(CLASSIC);
    f(l);
    return l;
  };
  it('refuses a binding whose row has another gesture: a row changed without its dispatch', () => {
    expect(() => checkLayout(edit((l) => { l.edges.find((b) => b.fire === 'undo')!.held = 'HOME'; }))).toThrow(/row undo is held with SEQ/);
    expect(() => checkLayout(edit((l) => { l.edges.find((b) => b.fire === 'undo')!.on = 'press SAVE'; }))).toThrow(/row undo's gesture is not "press SAVE"/);
  });
  it('refuses a layout that dispatches a row nowhere', () => {
    expect(() => checkLayout(edit((l) => { l.keys = l.keys.filter((b) => b.fire !== 'solo'); }))).toThrow(/dispatches no row solo/);
  });
  it('MODERN: every knob action needs a route with at most one held control', () => {
    expect(() => checkOneHeld(MODERN)).not.toThrow();
    const shortcutOnly = structuredClone(MODERN);
    shortcutOnly.knobs = shortcutOnly.knobs.filter((b) => !b.rows?.includes('erase-locks'));
    expect(() => checkOneHeld(shortcutOnly)).toThrow(/home-erase/);
    const two = structuredClone(MODERN);   // (a held step's knobs needing HOME held too)
    two.knobs.find((b) => b.fire === 'held_knobs' && !b.held)!.held = 'HOME';
    two.knobs.find((b) => b.fire === 'held_knobs' && b.held === 'HOME')!.if = 'held_step';
    expect(() => checkOneHeld(two)).toThrow(/at most one held control.*held_knobs: 2 held/);
    expect(() => checkOneHeld(CLASSIC)).not.toThrow();   // (SEQ held + K1..K4 alone; its knob rows hold at most one)
  });
});

