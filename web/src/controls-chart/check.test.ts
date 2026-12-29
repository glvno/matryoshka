// SPDX-License-Identifier: GPL-3.0-only
// The checker on the spike's chart: it passes as written, and every broken copy of it is rejected for the right reason.
import { describe, expect, it } from 'vitest';
import { MODERN146 } from '../modern146.ts';
import { TRACK_BUTTON, PALETTE_BUTTON, SONG_BUTTON } from '../controls.ts';
import { runVariants } from './broken.ts';
import { checkAll, explore, Space } from './check.ts';
import { startOf } from './agree.ts';
import { compile, step, type Chart } from './format.ts';
import { CHARTS, MINI, specOf } from './modern/modern.ts';
import { SPIKE_SLICE } from './spike-slice.ts';

/** Follow a player's gestures, including the state carried from one press to the next. */
function play(name: string, fixture: string, data?: Record<string, boolean>) {
  const spec = specOf(fixture, name);
  const k = compile(CHARTS[name], spec.settings);
  expect(k.errors).toEqual([]);
  Object.assign(k.env, spec.env, data);
  let c = startOf(k, spec);
  return (event: string) => {
    const result = step(k, c, k.eventIx.get(event)!);
    c = result.next;
    const obs = spec.expect(k, c);
    return { effects: result.effects.map((i) => k.effects[i].id), exit: result.exit, step: obs.step, obs };
  };
}

it('HOME + SAVE on the quick start changes only the setting, not the patch', () => {
  const send = play('S3/verbs', 'device-quick');
  send('press HOME');
  expect(send('press SAVE').effects).toContain('quick_off');
  expect(send('release SAVE').effects).not.toContain('edges.save');
  expect(send('release HOME').effects).not.toContain('edges.home');
});

describe('MODERN track controls', () => {
  it.each([
    ['S1/play', 'steps-drum'], ['S1/play', 'steps-roll'], ['S2/play', 'tracks'], ['S3/play', 'device'],
    ['S4/play', 'song'], ['S5/play', 'steprec-roll'], ['S1+S6/play', 'take-drum'], ['S1+S6/play', 'take-roll'],
  ])('%s %s: mix under one hold, release PLAY first without a tap or edit', (name, fixture) => {
    const send = play(name, fixture);
    const button = MODERN146 && fixture === 'song' ? 'SEQ' : 'PLAY';
    const { run, take, sr, page } = send(`press ${button}`).obs;
    expect(send('down B1').effects).toEqual(['keys.mute']);
    send('up B1');
    expect(send('down W1').effects).toEqual([MODERN146 ? 'keys.none' : 'keys.solo']);
    expect(send(`release ${button}`).obs).toMatchObject({ run, take, sr, page });
    expect(send('up W1').effects).toEqual(['keys.key_up']);
  });

  it('chooses a song and cues an entry without leaving SONG', () => {
    const send = play('S4/play', 'song');
    send(`press ${SONG_BUTTON}`);
    expect(send('down B1').effects).toEqual(['keys.loop_key']);
    send('up B1');
    expect(send('down W1').effects).toEqual(['keys.cue_key']);
    expect(send(`release ${SONG_BUTTON}`).exit).toBeNull();
    expect(send('up W1').effects).not.toContain('song_switch');
  });

  it.each([['S1', 'steps-drum'], ['S1', 'steps-roll'], ['S5', 'steprec-drum'], ['S1+S6', 'take-drum'], ['S2', 'tracks'], ['S4', 'song'], ['S5', 'steprec-roll'], ['S1+S6', 'take-roll']])(
    '%s: SEL consumes a black key even when released before it', (name, fixture) => {
      const send = play(name, fixture);
      send('press SEL');
      const solo = MODERN146 && (fixture === 'tracks' || fixture.endsWith('-drum'));
      expect(send('down B1').effects).toEqual([solo ? 'keys.solo' : 'keys.none']);
      send('release SEL');
      expect(send('up B1').effects).toEqual(['keys.key_up']);
    });

  it('keeps track selection and instrument choice separate from palette and patch changes', () => {
    const send = play('S1/layers', 'steps-drum');
    send(`press ${TRACK_BUTTON}`);
    expect(send('turn PRESET').effects).toEqual(['knobs.track_instrument']);
    expect(send('down B1').effects).toEqual(['keys.track_key']);
    send('up B1');
    expect(send(`release ${TRACK_BUTTON}`).exit).toBeNull();
    send(`press ${PALETTE_BUTTON}`);
    expect(send('turn PRESET').obs.help).toBe(2);
  });

  it.runIf(MODERN146).each(['down B1', 'turn PRESET', 'press REC'])('GLO + %s cannot execute an armed CLEAR ALL', (event) => {
    const send = play('S2/tempo', 'tracks');
    send('turn ALGO');
    expect(send('turn K4').effects).toContain('menu_arm');
    expect(send('press GLO').obs.glo).toBe(1);
    expect(send(event).obs.glo).toBe(0);
    expect(send('after glo2s').effects).not.toContain('clear_all');
  });

  it('expires the first REC press and lets HOME dismiss the question without navigating', () => {
    const send = play('S1/layers', 'steps-drum');
    send(`press ${TRACK_BUTTON}`);
    send('press REC');
    send('release REC');
    send('after music3s');
    expect(send('press REC').obs.help).toBe(0);
    send('release REC');
    expect(send('press REC').obs.help).toBe(4);
    send('release REC');
    send(`release ${TRACK_BUTTON}`);
    expect(send('press HOME').obs.help).toBe(0);
    expect(send('release HOME').exit).toBeNull();
  });

  it.each(['delete', 'music'])('requires a separate SEL press to confirm %s', (job) => {
    const send = play('S1/layers', 'steps-drum');
    send(`press ${TRACK_BUTTON}`);
    if (job === 'music') {
      expect(send('press REC').obs.help).toBe(0);
      expect(send('release REC').exit).toBeNull();
    }
    const button = job === 'music' ? 'REC' : 'LFO';
    expect(send(`press ${button}`).obs.help).toBe(4);
    send(`release ${button}`);
    expect(send('press SEL').obs.help).toBe(4);
    send('release SEL');
    send(`release ${TRACK_BUTTON}`);
    expect(send('press SEL').exit).toBe(`confirm ${job}`);
  });
});

describe('MODERN ARP performance controls', () => {
  it.each([
    ['S1/play', 'steps-drum'], ['S2/play', 'tracks'], ['S3/play', 'device'],
    ['S4/play', 'song'], ['S5/play', 'steprec-roll'], ['S1+S6/play', 'take-roll'],
  ])('%s: a tap toggles, a hold only shows the controls, keys never play or write', (name, fixture) => {
    const send = play(name, fixture);
    expect(send('press ARP').obs.perf).toBe(1);
    expect(send('release ARP').effects).toEqual(['edges.perf_tap']);
    send('press ARP');
    expect(send('after tapARP').effects).toEqual(['perf_show']);
    expect(send('release ARP').effects).toEqual([]);
    for (const key of ['W1', 'B1']) {
      send('press ARP');
      expect(send(`down ${key}`).effects).toEqual(['keys.perf_key']);
      expect(send('release ARP').effects).toEqual([]);
      expect(send(`up ${key}`).effects).toEqual(['keys.key_up']);
    }
  });

  it('reserves every encoder and all five switches without stealing a MIDI learn assignment', () => {
    const send = play('S3/performance', 'device-learn');
    for (const knob of ['SELECT', 'ALGO', 'PRESET', 'K1', 'K2', 'K3', 'K4']) {
      send('press ARP');
      const turn = send(`turn ${knob}`);
      expect(turn.effects).toEqual(['knobs.perf_knobs']);
      expect(turn.obs.learn).toBe(1);
      expect(send('release ARP').effects).toEqual([]);
    }
    send('press ARP');
    for (const key of ['B1', 'B2', 'B3', 'B4', 'B5']) {
      expect(send(`down ${key}`).effects).toEqual(['keys.perf_key']);
      send(`up ${key}`);
    }
    expect(send('release ARP').effects).toEqual([]);
    expect(send('turn K1').effects).toContain('learn_row');
  });

  it('swallows a second button through release but cannot take over an existing hold', () => {
    const send = play('S1/play', 'steps-drum');
    send('press ARP');
    expect(send('press HOME').obs.lockBtn).toBe(15);
    expect(send('release ARP').effects).toEqual([]);
    expect(send('turn K2').effects).toContain('knobs.track_knobs');
    expect(send('release HOME').exit).toBeNull();
    send('press PLAY');
    expect(send('press ARP').obs.perf).toBe(0);
    expect(send('release PLAY').obs.run).toBe(0);
    expect(send('down B1').effects).toEqual([]);
    send('up B1');
    expect(send('release ARP').effects).toEqual([]);
  });

  it.each(['pending', 'shown'])('the palette question takes over while ARP is %s', (stage) => {
    for (const answer of ['HOME', 'SAVE', 'REC']) {
      const send = play('S8/layers', 'cards');
      send(`press ${PALETTE_BUTTON}`);
      send('down B1');
      send(`release ${PALETTE_BUTTON}`);
      expect(send('press ARP').obs.perf).toBe(1);
      if (stage === 'shown') expect(send('after tapARP').effects).toEqual(['perf_show']);
      expect(send('up B1').obs).toMatchObject({ help: 2, perf: 0 });
      if (answer === 'HOME') {
        expect(send('release ARP')).toMatchObject({ effects: [], obs: { help: 2, perf: 0 } });
        send('press HOME');
        expect(send('release HOME')).toMatchObject({ effects: ['ask_cancel'], obs: { help: 0 } });
      } else {
        expect(send(`press ${answer}`)).toMatchObject({
          effects: [answer === 'SAVE' ? 'patch_save' : 'patch_discard'], exit: 'new patch',
        });
      }
    }
  });

  it('keeps a HOME press taken by ARP from dismissing the palette question on release', () => {
    const send = play('S8/layers', 'cards');
    for (const e of [`press ${PALETTE_BUTTON}`, 'down B1', `release ${PALETTE_BUTTON}`, 'press ARP', 'press HOME', 'up B1', 'release ARP']) send(e);
    expect(send('release HOME')).toMatchObject({ effects: [], obs: { help: 2, perf: 0 } });
    send('press HOME');
    expect(send('release HOME').effects).toEqual(['ask_cancel']);
  });

  it.each([['S7/play', 'menu'], ['S8/play', 'sandbox']])('%s: leaves ARP out of the performance panel', (name, fixture) => {
    const send = play(name, fixture);
    expect(send('press ARP').obs.perf).toBe(0);
    expect(send('turn K2').effects).not.toContain('knobs.perf_knobs');
    expect(send('down B1').effects).not.toContain('keys.perf_key');
    send('up B1');
    expect(send('release ARP').effects).not.toContain('edges.perf_tap');
  });
});

it('moving a drum hit under another held key keeps the original key in charge', () => {
  const send = play('S1/layers', 'steps-drum');
  send('press LFO');
  send('down W2');
  send('release LFO');
  send('down W1');
  send('turn K1');
  expect(send('up W2').step).toBe(2);
  expect(send('up W1').step).toBe(0);
});

describe('MODERN FX order', () => {
  it('accents with FX first and ratchets only with the step first', () => {
    const send = play('S1/play', 'steps-drum');
    send('press FX');
    expect(send('down W1').effects).toContain('step_accent');
    expect(send('release FX').effects).not.toContain('edges.ratchet_btn');
    send('up W1');
    send('down W1');
    expect(send('press FX').effects).not.toContain('edges.ratchet_btn');
    expect(send('release FX').effects).toContain('edges.ratchet_btn');
    expect(send('up W1').effects).not.toContain('step_toggle');
  });

  it('accents the second drum step without toggling the first when FX is pressed between them', () => {
    const send = play('S1/play', 'steps-drum');
    send('down W1');
    send('press FX');
    const second = send('down W2');
    expect(second.effects).toContain('step_accent');
    expect(second.effects).not.toContain('step_toggle');
    expect(send('up W1').effects).not.toContain('step_toggle');
    expect(send('up W2').effects).not.toContain('step_toggle');
    expect(send('release FX').effects).not.toContain('edges.ratchet_btn');
  });

  it('never redirects a released pitch to the whole chord or writes a new chord', () => {
    const send = play('S5/play', 'steprec-roll', { litPitch: true });
    send('down B1');
    send('press FX');
    expect(send('up B1').effects).not.toContain('sr_write');
    expect(send('release FX').effects).not.toContain('edges.ratchet_btn');
    send('press FX');
    expect(send('release FX').effects).toContain('edges.ratchet_btn');
  });

  it('can release PLAY first and latch the fill without touching the held step or transport', () => {
    const send = play('S1/play', 'steps-drum-run');
    send('down W1');
    send('press PLAY');
    expect(send('press FX').obs.fill).toBe(1);
    expect(send('release PLAY').obs).toMatchObject({ fill: 1, run: 1 });
    const latch = send('release FX');
    expect(latch.effects).not.toContain('edges.ratchet_btn');
    expect(latch.obs.fill).toBe(2);
    expect(send('up W1').effects).not.toContain('step_toggle');
    send('press FX');
    expect(send('down W1').effects).toContain('step_accent');
    send('up W1');
    send('release FX');
    expect(send('after fillPass').obs).toMatchObject({ fill: 0, run: 1 });
  });

  it.each([['S1/play', 'steps-drum'], ['S2/play', 'tracks'], ['S3/play', 'device-fx'], ['S4/play', 'song']])(
    '%s: a held fill owns FX and its keys until FX goes up', (name, fixture) => {
      const send = play(name, fixture);
      send('press PLAY');
      expect(send('press FX').obs.fill).toBe(1);
      send('release PLAY');
      expect(send('after tapFX').obs.fill).toBe(1);
      expect(send('down B1').effects).toEqual(['keys.none']);
      send('up B1');
      const end = send('release FX');
      expect(end.obs).toMatchObject({ fill: 0, run: 0 });
      expect(end.effects).toEqual([]);
    });
});

describe('MODERN step-record cursor on the roll', () => {
  it('keeps a pitch edit on release and resumes chord entry on the next press', () => {
    const send = play('S5/keys', 'steprec-roll', { litPitch: true });
    expect(send('turn K1').effects).toContain('knobs.held_knobs');
    send('down B1');
    expect(send('turn K2').effects).toContain('knobs.sr_step');
    send('press FX');
    expect(send('release FX').effects).toContain('edges.ratchet_btn');
    expect(send('press LFO').effects).not.toContain('edges.sr_lfo');
    send('release LFO');
    expect(send('up B1').effects).not.toContain('sr_write');
    send('down B1');
    send('down W1');
    expect(send('press LFO').effects).toContain('edges.sr_lfo');
    send('release LFO');
    expect(send('up W1').effects).not.toContain('sr_write');
    expect(send('up B1').effects).toContain('sr_write');
  });

  it('never edits all notes or overwrites the chord on an invalid pitch hold', () => {
    for (const many of [false, true]) {
      const send = play('S5/keys', 'steprec-roll', { litPitch: many });
      send('down W1');
      if (many) send('down B1');
      expect(send('turn K1').effects).not.toContain('knobs.held_knobs');
      expect(send('turn K2').effects).not.toContain('knobs.sr_step');
      send('press FX');
      expect(send('release FX').effects).not.toContain('edges.ratchet_btn');
      if (many) send('up B1');
      expect(send('up W1').effects).not.toContain('sr_write');
      expect(send('turn K2').effects).toContain('knobs.sr_step');
    }
  });
});

describe('MODERN selected piano roll step', () => {
  function select(send: (event: string) => { effects: string[]; step: number | undefined }, key = 'W1') {
    send('press SEL');
    expect(send(`down ${key}`).effects).toContain('keys.hand');
    send(`up ${key}`);
    return send('release SEL').step;
  }

  it('does not edit a selected step on release of a reserved or mix key', () => {
    const send = play('S1/play', 'steps-roll');
    const selected = select(send);
    for (const [button, key] of [['SEL', 'B1'], ['PLAY', 'B1'], ['PLAY', 'W1']]) {
      send(`press ${button}`);
      send(`down ${key}`);
      send(`release ${button}`);
      expect(send(`up ${key}`)).toMatchObject({ step: selected, effects: ['keys.key_up'] });
    }
  });

  it('stops before an occupied step even at another pitch, on every click', () => {
    const send = play('S1', 'steps-roll');
    const first = select(send);
    expect(send('turn K1').step).toBe(first);
    const second = select(send, 'W2');
    expect(second).not.toBe(first);
    expect(send('turn K1').step).toBe(second);

    const gap = play('S1', 'steps-roll', { move1: true });
    gap('press SEL');
    gap('down W1');
    gap('release SEL');
    // The still-held selection key is not a pitch.
    expect(gap('turn K1').step).toBe(second);
    expect(gap('up W1').effects).not.toContain('hand_note');
    expect(gap('turn K1').step).toBe(second);
  });

  it('edits just one lit pitch, including micro timing, until release', () => {
    const send = play('S1/keys', 'steps-roll', { litPitch: true, movePitch: true });
    const second = select(send, 'W2');
    const first = select(send);
    send('down B1');
    send('press OCT-');
    const micro = send('turn K1');
    expect(micro.effects).toContain('knobs.held_knobs');
    expect(micro.step).toBe(first);
    expect(send('release OCT-').effects).not.toContain('edges.octave');
    send('press FX');
    expect(send('release FX').effects).toContain('edges.ratchet_btn');
    expect(send('turn K1').step).toBe(second);
    expect(send('up B1').effects).not.toContain('hand_note');
    expect(send('turn K1').step).toBe(second);
  });

  it('refuses an unlit pitch or multiple pitches instead of editing the chord', () => {
    for (const many of [false, true]) {
      const send = play('S1/keys', 'steps-roll', { litPitch: many, move1: true, movePitch: true, copyOpen: true });
      const first = select(send);
      send('down B1');
      if (many) send('down W1');
      expect(send('turn K1').step).toBe(first);
      expect(send('turn K2').effects).not.toContain('knobs.held_knobs');
      send('press FX');
      expect(send('release FX').effects).not.toContain('edges.ratchet_btn');
      if (many) send('up W1');
      else {
        send('press SAVE');
        expect(send('down W2').effects).not.toContain('keys.copy_key');
        send('up W2');
        expect(send('release SAVE').effects).not.toContain('edges.save');
      }
      expect(send('up B1').effects).not.toContain('hand_note');
      expect(send('turn K2').effects).toContain('knobs.held_knobs');
    }
  });

  it('keeps device locks step-wide even when the pitch cannot edit a note', () => {
    const send = play('S1/layers', 'steps-roll');
    select(send);
    send('down B1');
    expect(send('turn K4').effects).not.toContain('knobs.held_knobs');
    send('turn SELECT');
    expect(send('turn K4').effects).toContain('knobs.lock');
    expect(send('up B1').effects).not.toContain('hand_note');
  });

  it('copies only a selection, keeps it, and does not count the destination as a second pitch', () => {
    for (const open of [false, true]) {
      const send = play('S1/keys', 'steps-roll', { copyOpen: open, litPitch: true });
      const copy = () => {
        send('press SAVE');
        const result = send('down W2');
        expect(send('up W2').effects).not.toContain('hand_note');
        send('release SAVE');
        return result;
      };
      expect(copy().effects).not.toContain('keys.copy_key');
      const first = select(send);
      const chord = copy();
      expect(chord.effects.includes('keys.copy_key')).toBe(open);
      expect(chord.step).toBe(first);
      send('down B1');
      expect(copy().effects).toContain('keys.copy_key');
      expect(send('up B1').step).toBe(first);
    }
  });
});

describe('MODERN live instrument controls', () => {
  it('SELECT on TRACKS re-arms a disarmed track for live erase, even with only one track', () => {
    const send = play('S2+S6/keys', 'take-tracks');
    send('press REC');
    send('down B1');
    send('release REC');
    send('press LFO');
    send('up B1');
    expect(send('down B1').obs.erase).toBe(0);
    send('up B1');
    expect(send('turn SELECT').effects).toContain('knobs.track_pick');
    expect(send('down B1').obs.erase).toBe(3);
  });

  it('opens the instrument on a tap but keeps the grid after a turn or a hold', () => {
    const send = play('S1', 'steps-roll');
    send('press HOME');
    for (const knob of ['SELECT', 'ALGO', 'K1', 'K2']) {
      const { effects } = send(`turn ${knob}`);
      expect(effects).toContain('knobs.home_knobs');
      expect(effects).not.toContain('knobs.track_knobs');
    }
    expect(send('release HOME').exit).toBeNull();
    send('press HOME');
    expect(send('after tapHOME').effects).toContain('home_show');
    expect(send('release HOME').exit).toBeNull();
    send('press HOME');
    expect(send('release HOME').exit).toEqual({ slice: 'S3', entry: 'home' });
  });

  it('keeps a held step’s knobs and never revives a HOME chord after the other button goes up', () => {
    const send = play('S1', 'steps-drum');
    send('down W1');
    send('press HOME');
    expect(send('turn K2').effects).toContain('knobs.held_knobs');
    send('up W1');
    expect(send('turn K2').effects).not.toContain('knobs.home_knobs');
    send('release HOME');
    send('press HOME');
    send('press OCT-');
    send('release OCT-');
    expect(send('turn K2').effects).not.toContain('knobs.home_knobs');
  });

  for (const fixture of ['take-drum', 'take-roll']) {
    it(`${fixture}: adding LFO erases instead of recording; releasing it restores the instrument`, () => {
      const send = play('S1+S6/keys', fixture);
      send('press HOME');
      expect(send('press LFO').effects).toContain('home_show');
      const erase = send('turn K2').effects;
      expect(erase).toContain('knobs.erase_locks');
      expect(erase).not.toContain('knobs.home_knobs');
      expect(send('down B1').effects).not.toContain('keys.erase_key');
      send('up B1');
      send('release LFO');
      expect(send('turn K2').effects).toContain('knobs.home_knobs');
      expect(send('release HOME').exit).toBeNull();
      send('press LFO');
      send('press HOME');
      const reversed = send('turn K2').effects;
      expect(reversed).not.toContain('knobs.erase_locks');
      expect(reversed).not.toContain('knobs.track_knobs');
    });
  }

  it('does not revive HOME after a drum step takes over the knobs', () => {
    const send = play('S1+S6/keys', 'take-drum');
    send('press HOME');
    send('down W1');
    send('up W1');
    send('press LFO');
    const effects = send('turn K2').effects;
    for (const job of ['knobs.home_knobs', 'knobs.erase_locks', 'knobs.track_knobs']) expect(effects).not.toContain(job);
  });

  it('never writes a value when trying to erase under HOME outside a take', () => {
    const send = play('S1/keys', 'steps-roll');
    send('press HOME');
    send('press LFO');
    const effects = send('turn K2').effects;
    for (const job of ['knobs.home_knobs', 'knobs.erase_locks', 'knobs.track_knobs']) expect(effects).not.toContain(job);
  });

  it('reserves LFO turns even when the hold predates REC or another button cancelled it', () => {
    const send = play('S3+S6/keys', 'take-device');
    send('press REC');
    expect(send('release REC').effects).toContain('take_off');
    send('press LFO');
    send('press REC');
    expect(send('release REC').effects).toContain('take_on');
    const refused = send('turn K2').effects;
    expect(refused).not.toContain('knobs.erase_locks');
    expect(refused).not.toContain('knobs.page_rows');
    send('release LFO');
    send('press LFO');
    expect(send('turn K2').effects).toContain('knobs.erase_locks');
    send('press OCT-');
    send('release OCT-');
    const cancelled = send('turn K2').effects;
    expect(cancelled).not.toContain('knobs.erase_locks');
    expect(cancelled).not.toContain('knobs.page_rows');
    send('release LFO');
    expect(send('turn K2').effects).toContain('knobs.page_rows');
  });
});

describe('controls chart checker', () => {
  const branch: Chart = {
    id: 'branch', doc: 'A turn chooses one of three destinations, one reached by an eventless rule.',
    knobs: ['K1'], effects: [], defs: { ready: { all: ['page:rest', '@a'] } }, openDefs: [], conds: ['a', 'b', 'c'], settings: {}, maxHeld: 1,
    quiet: 'page:rest', home: 'page:rest',
    regions: [{ id: 'page', states: ['rest', 'waiting'], initial: 'rest', on: [
      { on: 'turn K1', if: { all: ['!@a', '@b'] }, exit: 'left' },
      { on: 'turn K1', if: '#ready', to: 'waiting' },
      { on: 'always', from: ['waiting'], if: { all: ['!#ready', '@a', '@c'] }, exit: 'right' },
      { on: 'always', from: ['waiting'], if: '!@a', exit: 'impossible' },
      { on: 'always', from: ['waiting'], if: '!@c', to: 'rest' },
    ] }],
  };
  it('explores both short-circuit branches and keeps each condition fixed through the eventless rules', () => {
    const sp = explore(branch, {});
    expect(sp.exits.sort()).toEqual(['left', 'right']);
    expect(sp.total).toBe(3); // two exits and a single idle outcome
    expect(sp.problems).toEqual([]);
  });
  it('rejects a malformed hand-over chart even if its initial states already exhaust the limit', () => {
    const chart = { ...branch, knobs: [] };
    const sp = new Space(compile(chart, {}));
    explore(chart, {}, 1, undefined, sp);
    expect(sp.problems.map((p) => p.kind)).toEqual(expect.arrayContaining(['chart', 'size']));
  });
  it('passes the spike chart (2 held)', () => {
    const { reports, problems, unreached } = checkAll({ ...SPIKE_SLICE, maxHeld: 2 });
    expect([...problems, ...unreached].map((p) => `${p.kind}: ${p.msg}`)).toEqual([]);
    expect(reports[0].configs).toBeGreaterThan(30000);
  });
  it("passes MODERN's chart translated from its rows (mini: S1 + S2, the spike's controls, 2 held)", () => {
    expect(checkAll({ ...MINI, maxHeld: 2 }).problems.map((p) => `${p.kind}: ${p.msg}`)).toEqual([]);
  });
  it('rejects each broken copy for its own mistake', () => {
    for (const v of runVariants()) expect({ id: v.id, caught: v.caught }).toEqual({ id: v.id, caught: true });
  });
});
