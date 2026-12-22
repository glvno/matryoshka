// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
// The step grid's P-locks (#524, #519 Q11): a dot under a locked step, its list to edit or delete, a row to lock.
import { afterEach, expect, it } from 'vitest';
import { closeFloat } from './popover';
import { DEFS } from './modules';
import type { ModuleInst } from './patch';
import { stepGrid, type LockRow } from './step-grid';
import type { StepLock } from './track';

afterEach(() => {
  closeFloat();
  document.body.replaceChildren();
});

function grid(locks: StepLock[]) {
  const m: ModuleInst = { id: 3, type: 'steps', x: 0, y: 0, params: { len: 16 }, notes: [{ at: 0, len: 1, note: 60, vel: 100 }], locks };
  const pd = (name: string) => DEFS.filter.params.find((q) => q.name === name)!;
  const rows: LockRow[] = [
    { module: 7, param: 'cutoff', label: 'cutoff', pd: pd('cutoff'), value: 1200 },
    { module: 7, param: 'res', label: 'res', pd: pd('res'), value: 0.2 },
  ];
  const sent: (StepLock[] | undefined)[] = [];
  const g = stepGrid(m, 0, {
    notes: () => {}, begin: () => () => {}, name: () => {}, mute: () => {}, solo: () => {}, rotate: () => {}, fill: () => {}, arm: () => {}, armed: () => false, rec: () => {}, recording: () => false, roll: () => {},
    lockRows: () => rows,
    locks: (l) => { sent.push(l); if (l) m.locks = l; else delete m.locks; },
  });
  document.body.append(g.el);
  const cells = g.el.querySelectorAll<HTMLElement>('.step');
  const pop = (): HTMLElement => document.querySelector('.lock-pop')!;   // (a popover in the top layer: popover.ts)
  return { m, cells, pop, sent };
}

it('a locked step shows a dot; its list edits, removes and adds locks', () => {
  const { m, cells, pop, sent } = grid([{ at: 0, module: 7, param: 'cutoff', value: 500 }]);
  expect(cells[0].classList.contains('locked')).toBe(true);
  expect(cells[1].classList.contains('locked')).toBe(false);
  cells[0].querySelector<HTMLElement>('.lock-dot')!.dispatchEvent(new MouseEvent('pointerdown', { button: 0, bubbles: true }));
  expect(pop().textContent).toContain('step 1');
  const input = pop().querySelector<HTMLInputElement>('.lock-row input')!;
  expect(input.value).toBe('500');
  input.value = '2000';
  input.dispatchEvent(new Event('change'));
  expect(m.locks).toEqual([{ at: 0, module: 7, param: 'cutoff', value: 2000 }]);
  const add = pop().querySelector<HTMLSelectElement>('.lock-add select')!;
  add.value = '0';   // the first free row: res, at its normal value
  add.dispatchEvent(new Event('change'));
  expect(m.locks).toEqual([{ at: 0, module: 7, param: 'cutoff', value: 2000 }, { at: 0, module: 7, param: 'res', value: 0.2 }]);
  pop().querySelector<HTMLButtonElement>('.lock-row button')!.click();
  expect(m.locks).toEqual([{ at: 0, module: 7, param: 'res', value: 0.2 }]);
  // a step without locks: right-click opens its list
  cells[2].dispatchEvent(new MouseEvent('contextmenu', { bubbles: true, cancelable: true }));
  expect(pop().textContent).toContain('step 3');
  expect(sent.length).toBe(3);
});

it('marks a held row through the end of the loop, but not before the first turn', () => {
  const { cells } = grid([{ module: 7, param: 'cutoff', at: 12, motion: 7, value: 400 }]);
  expect([...cells].flatMap((c, k) => c.classList.contains('motion') ? [k] : [])).toEqual([12, 13, 14, 15]);
});

it('shows motion across the loop, including between points, and edits manual locks independently', () => {
  const row = { module: 7, param: 'cutoff' };
  const curve = [
    { ...row, at: 1, value: 2400, motion: 0 },
    { ...row, at: 14, value: 400, motion: 15 },
    { ...row, at: 18, value: 900, motion: 8 }, // hidden
  ];
  const { m, cells, pop } = grid(curve);
  expect([...cells].every((c) => c.classList.contains('motion'))).toBe(true);
  for (const k of [0, 14]) {
    cells[k].querySelector<HTMLElement>('.lock-dot')!.dispatchEvent(new MouseEvent('pointerdown', { button: 0, bubbles: true }));
    expect(pop().textContent).toContain('cutoff motion');
    const add = pop().querySelector<HTMLSelectElement>('.lock-add select')!;
    add.value = '0';
    add.dispatchEvent(new Event('change'));
    const input = pop().querySelector<HTMLInputElement>('.lock-row input')!;
    input.value = '2000';
    input.dispatchEvent(new Event('change'));
    expect(m.locks?.filter((l) => l.motion !== undefined)).toEqual(curve);
    expect(m.locks?.filter((l) => l.motion === undefined)).toEqual([{ ...row, at: k, value: 2000 }]);
    if (!k) {
      pop().querySelector<HTMLButtonElement>('.lock-row button')!.click();
      expect(m.locks).toEqual(curve);
      expect(cells[0].classList.contains('motion')).toBe(true);
      expect(cells[0].classList.contains('locked')).toBe(false);
    }
  }
  pop().querySelector<HTMLButtonElement>('.lock-motion button')!.click();
  expect(m.locks).toEqual([{ ...row, at: 14, value: 2000 }]);
  expect([...cells].some((c) => c.classList.contains('motion'))).toBe(false);
  expect(cells[14].classList.contains('locked')).toBe(true);
});
