// @vitest-environment jsdom
// SPDX-License-Identifier: GPL-3.0-only
// Save scene… (#1481, palette-scene-view.ts): the name, the position chips, when it lands, a row per device with
// Unchanged or a preset, at most SCENE_DEVS set, and the confirmation before replacing a full position.
import { afterEach, describe, expect, it } from 'vitest';
import { askScene, type SceneAnswer, type ScenePosition } from './palette-scene-view';
import type { SceneRow } from './palette-scene';
import { closeFloat } from './popover';
import { SCENE_DEVS } from './protocol';

const preset = (name: string) => ({ structure: '0000abcd', name, values: [0.5] });
const positions: ScenePosition[] = Array.from({ length: 8 }, (_, i) => (i === 1 ? { text: '2 · MONOLITH D', full: true } : { text: `${i + 1} · EMPTY`, full: false }));
const rows: SceneRow[] = [
  { asm: 11, label: 'Monolith D', options: [preset('Warm1'), preset('Bright')], pick: 0 },
  { asm: 12, label: 'Drive', options: [preset('Grit')], pick: null },
];

const form = (): HTMLFormElement => document.querySelector<HTMLFormElement>('form.scene-dialog')!;
const selects = (): HTMLSelectElement[] => [...form().querySelectorAll('select')];
const name = (): HTMLInputElement => form().querySelector<HTMLInputElement>('input.scene-name')!;
const ok = (): HTMLButtonElement => form().querySelector<HTMLButtonElement>('button.primary')!;
const chips = (): HTMLButtonElement[] => [...form().querySelectorAll<HTMLButtonElement>('.scene-pos')];
const pick = (s: HTMLSelectElement, value: string): void => {
  s.value = value;
  s.dispatchEvent(new Event('change', { bubbles: true }));
};
const ask = (o: Partial<Parameters<typeof askScene>[0]> = {}): Promise<SceneAnswer | null> =>
  askScene({ title: 'Save scene', name: 'SCENE 1', atOnce: false, pos: 0, positions, rows, ...o });

afterEach(() => {
  closeFloat();
  document.body.replaceChildren();
});

describe('Save scene…', () => {
  it('starts on the name, the position, the next bar line and each device\'s preset; Save gives them back', async () => {
    const got = ask();
    expect(name().value).toBe('SCENE 1');
    expect(name().maxLength).toBe(16);
    expect(chips().map((c) => c.textContent)).toEqual(positions.map((p) => p.text));
    expect(chips()[0].getAttribute('aria-checked')).toBe('true');
    expect(selects().map((s) => s.value)).toEqual(['0', '']);
    expect([...selects()[0].options].map((o) => o.text)).toEqual(['Unchanged', 'Warm1', 'Bright']);
    expect(form().querySelector<HTMLInputElement>('input[type=radio]')!.checked).toBe(true);
    pick(selects()[1], '0');
    form().requestSubmit();
    expect(await got).toEqual({ name: 'SCENE 1', atOnce: false, pos: 0, picks: [{ asm: 11, preset: rows[0].options[0] }, { asm: 12, preset: rows[1].options[0] }] });
  });
  it('takes at once, another position, Unchanged; Save needs a name and one device set', async () => {
    const got = ask({ atOnce: true, pos: 3 });
    expect(chips()[3].getAttribute('aria-checked')).toBe('true');
    chips()[5].click();
    expect(chips()[5].getAttribute('aria-checked')).toBe('true');
    pick(selects()[0], '');
    expect(ok().disabled).toBe(true);
    pick(selects()[0], '1');
    name().value = '  ';
    name().dispatchEvent(new Event('input'));
    expect(ok().disabled).toBe(true);
    name().value = 'Drop';
    name().dispatchEvent(new Event('input'));
    expect(ok().disabled).toBe(false);
    form().requestSubmit();
    expect(await got).toEqual({ name: 'Drop', atOnce: true, pos: 5, picks: [{ asm: 11, preset: rows[0].options[1] }] });
  });
  it('a full position other than the scene\'s own asks first; No keeps the dialog open; its own position asks nothing', async () => {
    const asked: string[] = [];
    let answer = false;
    const got = ask({ confirm: (t) => (asked.push(t), answer) });
    chips()[1].click();
    form().requestSubmit();
    expect(asked).toEqual(['Palette 2 holds MONOLITH D. Replace it with the scene?']);
    expect(form()).not.toBeNull();
    answer = true;
    form().requestSubmit();
    expect((await got)?.pos).toBe(1);
    const again = ask({ pos: 1, own: 1, confirm: (t) => (asked.push(t), false) });
    form().requestSubmit();
    expect((await again)?.pos).toBe(1);
    expect(asked).toHaveLength(2);
  });
  it(`sets ${SCENE_DEVS} devices at most: the rest offer Unchanged only until one goes back`, async () => {
    const many: SceneRow[] = Array.from({ length: SCENE_DEVS + 1 }, (_, i) => ({ asm: i, label: `D${i}`, options: [preset('P')], pick: i < SCENE_DEVS ? 0 : null }));
    const got = ask({ rows: many });
    const last = selects()[SCENE_DEVS];
    expect(last.options[1].disabled).toBe(true);
    expect(form().querySelector('.scene-count')!.textContent).toBe(`${SCENE_DEVS} of ${SCENE_DEVS} set (a scene sets ${SCENE_DEVS} devices at most)`);
    pick(selects()[0], '');
    expect(last.options[1].disabled).toBe(false);
    form().querySelector<HTMLButtonElement>('.consolidate-actions button:not(.primary)')!.click();
    expect(await got).toBeNull();
  });
});
