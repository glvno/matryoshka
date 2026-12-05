// A Library list's row (#1697): its text in `.bank-row-info`, the one part that scrolls sideways when the content is
// wide, and its buttons in `.bank-row-actions`, pinned at the row's right edge outside that scroll so they stay in reach.

/** a `.bank-row` (plus `cls`) of `info` (names, notes, chips) and `actions` (its buttons) */
export function libRow(cls: string, info: (Node | string)[], actions: Node[]): HTMLDivElement {
  const row = document.createElement('div');
  row.className = cls ? `bank-row ${cls}` : 'bank-row';
  const main = document.createElement('div');
  main.className = 'bank-row-info';
  main.append(...info);
  const act = document.createElement('div');
  act.className = 'bank-row-actions';
  act.append(...actions);
  row.append(main, act);
  return row;
}
