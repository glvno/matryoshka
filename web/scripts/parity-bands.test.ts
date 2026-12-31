// SPDX-License-Identifier: GPL-3.0-only
// The parity bands' rules (D-149): how a sub-issue's boxes and inputs read, and which band a full-parity cost falls in.
import { describe, expect, it } from 'vitest';
import { relocatedPatches } from '../src/community-factory';
import { deviceBudget, withPatchCapacity } from '../src/patchbin';
import { FM1_PRESETS } from '../src/presets';
import { parityBudget } from './parity-budget';
import { openBoxes, parseInputs, renderInstruments, rowOf, type Base, type Ticket } from './parity-bands';

const base = (cpu: number, over: string[] = []): Base => ({ cpu, modules: 60, maxModules: 128, bytes: 3000, maxBytes: 3840, over });
const tickets = new Map<number, Ticket>([
  [1, { number: 1, title: 'a mode', open: true, cost: { cpu: 2, perVoice: true, modules: 0, bytes: 90, est: true } }],
  [2, { number: 2, title: 'no cost yet', open: true, cost: undefined }],
]);
const band = (body: string, b: Base, isXl = true) => rowOf(9, 'X', 'Orig', openBoxes(body), parseInputs(body)!, b, isXl, tickets, 4);
const inputs = '**Comparand:** Orig, 5 voices\n\n**Measure:** X XL at 5 voices\n';

describe('parityBudget', () => {
  it('fits eight two-line Cassia voices in shared memory without changing the editor target', () => {
    const patch = FM1_PRESETS['Cassia 1']();
    patch.modules.find(m => m.type === 'alloc' && m.params.voices > 1)!.params.voices = 8;
    withPatchCapacity(false, () => {
      // The offline editor now fits effect lines dynamically. Use the fixed-memory
      // target on both sides of the parity check to verify it is restored.
      expect(deviceBudget(patch).lines.fits).toBe(false);
      const budget = parityBudget(patch);
      expect(budget.lines.fits).toBe(true);
      expect(budget.over.filter(i => i.key !== 'cpu')).toEqual([]);
      expect(deviceBudget(patch).lines.fits).toBe(false);
      expect(deviceBudget(patch, 1).over.map(i => i.key)).toContain('instances');
    }, false);
  });

  it('still reports hard limits when shared memory alone would fit Elvira XL', () => {
    const budget = parityBudget(relocatedPatches['Elvira 2 XL']());
    expect(budget.lines.fits).toBe(true);
    expect(budget.over.map(i => i.key)).toEqual(expect.arrayContaining(['modules', 'instances', 'cables']));
  });
});

describe('openBoxes', () => {
  it('reads the first tag as the current one and an engine box\'s first ticket after its tag', () => {
    expect(openBoxes([
      '- [ ] Saw and pulse — `card` (fits now), was `needs XL`',
      '- [x] Done — `card`',
      '- [ ] Linear decay — `engine: linear envelope decay` (#689; see #375)',
    ].join('\n'))).toEqual([
      { name: 'Saw and pulse', tag: 'card', ticket: undefined },
      { name: 'Linear decay', tag: 'engine', ticket: 689 },
    ]);
  });
});

describe('rowOf', () => {
  it('is full with only hardware and samples gaps open, whatever the cost', () => {
    expect(band(`${inputs}- [ ] Jacks — \`hardware\`\n- [ ] Kit — \`samples\``, base(200)).band).toBe('full');
  });
  it('adds a per-voice ticket cost at the comparand\'s voices and marks it an estimate', () => {
    const r = band(`${inputs}- [ ] Mode — \`engine: a mode\` (#1)`, base(70));
    expect([r.band, r.cpu, r.bytes, r.est, r.blockedBy]).toEqual(['reachable', 80, 3090, true, [1]]);
  });
  it('is tight over 90 %, and when the test rig failed under it', () => {
    expect(band(`${inputs}- [ ] Gap — \`needs XL\``, base(95)).band).toBe('tight');
    expect(band(`${inputs}**Rig:** failed\n- [ ] Gap — \`needs XL\``, base(50)).band).toBe('tight');
  });
  it('is xl-only over 130 % or over a limit, even with an input missing', () => {
    expect(band(`${inputs}- [ ] Gap — \`needs XL\``, base(131)).band).toBe('xl-only');
    expect(band(`${inputs}- [ ] Mode — \`engine: x\` (#2)`, base(40, ['300 cables of 255'])).band).toBe('xl-only');
  });
  it('is unmeasured when a ticket has no cost or a patch measured as built lacks an Extra line for a box', () => {
    expect(band(`${inputs}- [ ] Mode — \`engine: x\` (#2)`, base(40)).band).toBe('unmeasured');
    expect(band(`${inputs}- [ ] Card work — \`card\``, base(40), false).band).toBe('unmeasured');
    const extra = `${inputs}**Extra:** Card work: +5 % CPU, +3 modules, +100 B (measured)\n- [ ] Card work — \`card\``;
    expect(band(extra, base(40), false)).toMatchObject({ band: 'reachable', cpu: 45, modules: 63, bytes: 3100, est: false });
  });
});

describe('renderInstruments', () => {
  const cell = (fm1: number | undefined, top?: number): string => {
    const r = rowOf(9, 'X', 'Orig', [], parseInputs(inputs)!, base(40), true, tickets, fm1, top);
    return renderInstruments([r]).split('\n').find((l) => l.startsWith('| #9'))!.split(' | ')[2];
  };
  it('shows the FM-1 voices with the VOICES top in brackets when the top is above them', () => {
    expect(cell(4, 6)).toBe('4 (top 6) / 5');
    expect(cell(5, 5)).toBe('5 / 5');
    expect(cell(8)).toBe('8 / 5');
    expect(cell(undefined, 6)).toBe('? / 5');
  });
});
