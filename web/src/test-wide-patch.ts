// SPDX-License-Identifier: GPL-3.0-only
import { DEFS } from './modules';
import { addModule, connect, newPatch, type Patch } from './patch';

/** Index 256 is the source of the Output cable. Keep Steps low so the same graph can carry stored patterns. */
export function widePatch(): Patch {
  const p = newPatch(DEFS), steps = addModule(p, DEFS.steps, 0, 0);
  let prev = addModule(p, DEFS.osc, 0, 0);
  connect(p, DEFS, { module: steps.id, port: 'pitch' }, { module: prev.id, port: 'pitch' });
  while (p.modules.length < 257) {
    const next = addModule(p, DEFS.scale, 0, 0);
    connect(p, DEFS, { module: prev.id, port: 'out' }, { module: next.id, port: 'in' });
    prev = next;
  }
  connect(p, DEFS, { module: prev.id, port: 'out' }, { module: p.modules[1].id, port: 'l' });
  return p;
}
