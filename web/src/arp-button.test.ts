import { describe, expect, it } from 'vitest';
import { litWhileEnabled, kindOf, setKind, setTarget, switches, toggleEngaged, toggleTargets } from './buttons';
import { arpChoices, arpFree, arpsOf, insertArpeggiator, keysTargetName } from './arp-button';
import { DEFS, PANEL_BUTTONS } from './modules';
import { Engine } from './engine';
import { addModule, connect, emptyPatch, removeModule, type ModuleInst, type Patch } from './patch';
import { PRESETS } from './presets';
import { withPatchCapacity } from './patchbin';

describe('+ Add arpeggiator (#119)', () => {
  it('goes between Main\'s keys and the allocator, and ARP becomes its switching Toggle', () => {
    const p = emptyPatch('t');
    const main = addModule(p, DEFS.fm1, 0, 0);
    const alloc = addModule(p, DEFS.alloc, 600, 0);
    connect(p, DEFS, { module: main.id, port: 'keys' }, { module: alloc.id, port: 'keys' });
    const arp = insertArpeggiator(p)!;
    expect(arpsOf(p)).toEqual([arp]);
    const keys = p.cables.filter((c) => c.from.port === 'keys').map((c) => `${c.from.module}>${c.to.module}`).sort();
    expect(keys).toEqual([`${arp.id}>${alloc.id}`, `${main.id}>${arp.id}`].sort());
    const panel = p.modules.find((m) => m.type === 'fm1')!.panel;
    expect(kindOf(panel, 'arp')).toBe('bypass');
    expect(switches(panel, 'arp')).toBe(true);
    expect(toggleTargets(p, 'arp')).toEqual([arp.id]);
  });

  it('bypassed (ARP engaged) the keys play straight, as without it; ARP released, it arpeggiates (D-425)', () => {
    const voice = (): ReturnType<typeof emptyPatch> => {
      const p = emptyPatch('t');
      const main = addModule(p, DEFS.fm1, 0, 0);
      const alloc = addModule(p, DEFS.alloc, 600, 0);
      alloc.params.voices = 3;
      const osc = addModule(p, DEFS.osc, 900, 0);
      const out = addModule(p, DEFS.output, 1200, 0);
      connect(p, DEFS, { module: main.id, port: 'keys' }, { module: alloc.id, port: 'keys' });
      connect(p, DEFS, { module: alloc.id, port: 'pitch' }, { module: osc.id, port: 'pitch' });
      connect(p, DEFS, { module: alloc.id, port: 'gate' }, { module: osc.id, port: 'p1' });
      connect(p, DEFS, { module: osc.id, port: 'out' }, { module: out.id, port: 'l' });
      return p;
    };
    const render = (p: ReturnType<typeof emptyPatch>, press?: boolean): Float32Array => {
      const e = new Engine(44118);
      e.load(p);
      if (press !== undefined) e.setButton(PANEL_BUTTONS.indexOf('arp'), press);
      e.noteOn(48);
      e.noteOn(55);
      const l = new Float32Array(44118 / 2), r = new Float32Array(l.length);
      e.render(l, r);
      return l;
    };
    const plain = render(voice());
    const p = voice();
    insertArpeggiator(p)!.bypass = true;
    expect(render(p)).toEqual(plain);                         // saved bypassed: ARP is engaged
    expect(render(p, false)).not.toEqual(plain);              // ARP released: the arpeggiator plays
    const q = voice();
    insertArpeggiator(q);
    expect(render(q)).not.toEqual(plain);
    expect(render(q, true)).toEqual(plain);                   // ARP pressed before the keys: straight
  });

  it('a MIDI CC 86 never switches the arpeggiator behind the patch and the ARP button: the editor presses ARP (#1041)', () => {
    const render = (raw: boolean): Float32Array => {
      const e = new Engine(44118);
      e.load(PRESETS['Monolith D']());           // (ARP engaged: its Arpeggiator bypassed, as every factory patch has it)
      if (raw) {                                 // an FM-1's ARP pressed and let go, as it sends it out over MIDI
        e.cc(80 + PANEL_BUTTONS.indexOf('arp'), 127);
        e.cc(80 + PANEL_BUTTONS.indexOf('arp'), 0);
      }
      e.noteOn(48);
      e.noteOn(55);
      const l = new Float32Array(44118), r = new Float32Array(l.length);
      e.render(l, r);
      return l;
    };
    const straight = render(false);
    expect(render(true).findIndex((v, i) => v !== straight[i])).toBe(-1);   // (the first sample that differs: none)
  });

  it('with nothing on Main\'s keys it is just fed by them', () => {
    const p = emptyPatch('t');
    const main = addModule(p, DEFS.fm1, 0, 0);
    const arp = insertArpeggiator(p)!;
    expect(p.cables).toEqual([{ from: { module: main.id, port: 'keys' }, to: { module: arp.id, port: 'keys' } }]);
  });

});

describe('ARP with nothing on it: what a click does', () => {
  const base = (allocs: number, arps: number) => {
    const p = emptyPatch('t');
    const main = addModule(p, DEFS.fm1, 0, 0);
    setKind(p, 'arp', 'nothing');
    const as = Array.from({ length: arps }, (_, i) => addModule(p, DEFS.arp, 300, i * 200));
    const vs = Array.from({ length: allocs }, (_, i) => addModule(p, DEFS.alloc, 600, i * 200));
    as.forEach((a) => connect(p, DEFS, { module: main.id, port: 'keys' }, { module: a.id, port: 'keys' }));
    // the first arps.length allocators play through an arpeggiator each, the rest the keys straight
    vs.forEach((v, i) => connect(p, DEFS, { module: (as[i] ?? main).id, port: 'keys' }, { module: v.id, port: 'keys' }));
    return { p, main, as, vs };
  };
  const enabled = (p: ReturnType<typeof emptyPatch>) => arpChoices(p).filter((c) => !c.disabled);

  it('is free while unassigned and uncabled, or a Toggle whose target is gone', () => {
    const { p, main } = base(1, 0);
    expect(arpFree(p)).toBe(true);
    connect(p, DEFS, { module: main.id, port: 'arp' }, { module: addModule(p, DEFS.adsr, 0, 400).id, port: 'gate' });
    expect(arpFree(p)).toBe(false);
    const q = base(1, 0).p;
    const arp = insertArpeggiator(q)!;
    expect(arpFree(q)).toBe(false);
    q.modules = q.modules.filter((m) => m !== arp);
    expect(arpFree(q)).toBe(true);
  });

  it('one voice group: a single choice, a new arpeggiator before it', () => {
    const { p, vs } = base(1, 0);
    const [c] = enabled(p);
    expect(enabled(p)).toHaveLength(1);
    const arp = c.apply(p)!;
    expect(p.cables.some((x) => x.from.module === arp.id && x.to.module === vs[0].id)).toBe(true);
    expect(toggleTargets(p, 'arp')).toEqual([arp.id]);
  });

  it('two voice groups: all, or each alone', () => {
    const { p, main, vs } = base(2, 0);
    expect(arpChoices(p).map((c) => c.cables.length)).toEqual([2, 1, 1]);
    const arp = arpChoices(p)[2].apply(p)!;
    expect(p.cables.some((x) => x.from.module === arp.id && x.to.module === vs[1].id)).toBe(true);
    expect(p.cables.some((x) => x.from.module === main.id && x.to.module === vs[0].id)).toBe(true);
  });

  it('an arpeggiator already there and nothing straight: put it on ARP, no new module', () => {
    const { p, as } = base(1, 1);
    expect(enabled(p)).toHaveLength(1);
    const n = p.modules.length;
    expect(enabled(p)[0].apply(p)).toBe(as[0]);
    expect(p.modules).toHaveLength(n);
  });

  it('offers a third arpeggiator for a straight route unless the connected FM-1 only runs two', () => {
    const { p } = base(3, 2);
    expect(enabled(p)).toHaveLength(5);
    const old = withPatchCapacity(true, () => arpChoices(p), true, true, false);
    expect(old.filter(c => c.disabled)).toHaveLength(1);
  });

  it('one group through an arpeggiator, one straight: reuse, add, or route it through', () => {
    const { p, as, vs } = base(2, 1);
    const cs = arpChoices(p);
    expect(cs).toHaveLength(3);
    expect(cs[2].apply(p)).toBe(as[0]);
    expect(p.cables.some((x) => x.from.module === as[0].id && x.to.module === vs[1].id)).toBe(true);
  });

  it('no Main module: nothing to offer', () => {
    expect(arpChoices(emptyPatch('t'))).toEqual([]);
  });
});

describe('ARP pressed again after the Arpeggiator is taken out (owner 2026-11-23: "it seems to think there are two hera 6s")', () => {
  const withArp = Object.keys(PRESETS).filter((n) => arpsOf(PRESETS[n]()).length > 0);
  /** the keys cables, the arpeggiator as ARP: the route a patch plays */
  const route = (p: Patch, arp: number): string[] => p.cables.filter((c) => c.from.port === 'keys')
    .map((c) => `${c.from.module === arp ? 'ARP' : c.from.module}>${c.to.module === arp ? 'ARP' : c.to.module}`).sort();
  /** the factory patch, the patch with its Arpeggiator deleted, and that Arpeggiator's keys cables */
  const takenOut = (name: string) => {
    const factory = PRESETS[name]();
    const [arp] = arpsOf(factory);
    const p = structuredClone(factory);
    removeModule(p, arp.id);
    const feed = factory.cables.find((c) => c.to.module === arp.id && c.to.port === 'keys')!.from;
    const played = factory.cables.filter((c) => c.from.module === arp.id && c.from.port === 'keys').map((c) => c.to);
    return { factory, arp, p, feed, played };
  };
  /** one thing to do, naming the instrument once; done, the route is the factory's and ARP switches the new arpeggiator */
  const pressRestores = (name: string, factory: Patch, arp: ModuleInst, p: Patch, played: { module: number }[]) => {
    const cs = arpChoices(p).filter((c) => !c.disabled);
    expect(cs.map((c) => c.label), name).toEqual([`New arpeggiator for ${keysTargetName(factory, played[0].module)}`]);
    const fresh = cs[0].apply(p)!;
    expect(route(p, fresh.id), name).toEqual(route(factory, arp.id));
    expect(toggleTargets(p, 'arp'), name).toEqual([fresh.id]);
  };

  it('covers the poly and the mono instruments the owner named', () => {
    expect(withArp).toEqual(expect.arrayContaining(['Hera 6', 'Vernon 100', 'Monolith D']));
    expect(takenOut('Hera 6').played).toHaveLength(2);
    expect(takenOut('Vernon 100').played).toHaveLength(2);
    expect(takenOut('Monolith D').played).toHaveLength(1);
  });

  it('deleted: ARP puts a new one where it was, after the Harmonizer and Steps, playing what it played', () => {
    for (const name of withArp) {
      const { factory, arp, p, played } = takenOut(name);
      expect(arpFree(p), name).toBe(true);
      pressRestores(name, factory, arp, p, played);
    }
  });

  it('deleted and the instrument patched straight again: one instrument, not one per Voicing', () => {
    for (const name of withArp) {
      const { factory, arp, p, feed, played } = takenOut(name);
      for (const to of played) expect(connect(p, DEFS, feed, to), name).toBe(true);
      pressRestores(name, factory, arp, p, played);
    }
  });

  it('taken off ARP but kept: putting it back says once what it plays', () => {
    for (const name of withArp) {
      const { factory, played } = takenOut(name);
      setKind(factory, 'arp', 'nothing');
      expect(arpChoices(factory).map((c) => c.sub), name).toEqual([`it plays ${keysTargetName(factory, played[0].module)}`]);
    }
  });
});

describe('ARP\'s light (D-231): lit while its Arpeggiator plays', () => {
  it('ARP on an Arpeggiator: the light is the inverse of the Toggle (lit = not bypassed); on anything else, or another button, as the Toggle', () => {
    const p = emptyPatch('t');
    addModule(p, DEFS.fm1, 0, 0);
    const arp = insertArpeggiator(p)!;
    expect(litWhileEnabled(p, 'arp')).toBe(true);
    arp.bypass = true;
    expect(toggleEngaged(p, 'arp')).toBe(true); // (engaged: its target bypassed; so the light is dark)
    const fold = addModule(p, DEFS.shape, 300, 0);
    setTarget(p, 'arp', { module: fold.id });
    expect(litWhileEnabled(p, 'arp')).toBe(false);
    setKind(p, 'fx', 'bypass');
    setTarget(p, 'fx', { module: arp.id });
    expect(litWhileEnabled(p, 'fx')).toBe(false);
  });

  it('LFO on Harmonies lights by enabled state like the firmware\'s format 55 panel (D-888); on anything else, as the Toggle', () => {
    const p = emptyPatch('t');
    addModule(p, DEFS.fm1, 0, 0);
    const harm = addModule(p, DEFS.harm, 300, 0);
    setKind(p, 'lfo', 'bypass');
    setTarget(p, 'lfo', { module: harm.id });
    expect(litWhileEnabled(p, 'lfo')).toBe(true);
    setTarget(p, 'lfo', { module: addModule(p, DEFS.shape, 600, 0).id });
    expect(litWhileEnabled(p, 'lfo')).toBe(false);
  });
});
