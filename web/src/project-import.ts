// SPDX-License-Identifier: GPL-3.0-only
import { parseProject, planProjectImport } from './instrument-library';
import { fitInstrumentProject, reassignLinked, refreshLinked } from './instrument-project';
import type { Patch } from './patch';
import { FM1_PRESETS } from './presets';

type Decision = { use: 'incoming' | 'local' | 'fork'; presets: Map<string, 'incoming' | 'local' | 'both'> };

export function importLinkedProject(text: string, projects: Patch[]): Patch | undefined {
  const bundle = parseProject(text, id => Object.hasOwn(FM1_PRESETS, id.slice(2)));
  bundle.patch = refreshLinked(bundle.patch, bundle.instruments);
  const decisions = new Map<string, Decision>();
  for (;;) {
    const plan = planProjectImport(bundle, projects, reassignLinked, decisions);
    if (plan.errors.length) throw new Error(plan.errors.join('\n'));
    if (!plan.conflicts.length) {
      fitInstrumentProject(plan.patch);
      const affects = [...new Set(plan.affected.map(a => a.before.name))];
      if (affects.length && !confirm(`Opening ${plan.patch.name} changes the sound in ${affects.join(', ')}. Update those instruments?`)) return;
      plan.commit();
      return plan.patch;
    }
    for (const { id, preset } of plan.conflicts) {
      const name = bundle.instruments.find(i => i.id === id)!.name;
      if (preset === undefined) {
        const use = prompt(`${name} differs. Type fork for an independent copy, local to use this browser’s version, or incoming to update it.`, 'fork');
        if (use !== 'fork' && use !== 'incoming' && use !== 'local') return;
        decisions.set(id, { use, presets: new Map() });
      } else {
        const use = prompt(`${name} · ${preset} differs. Type both to keep both presets, local to keep this browser’s, or incoming to replace it.`, 'both');
        if (use !== 'both' && use !== 'incoming' && use !== 'local') return;
        decisions.get(id)!.presets.set(preset, use);
      }
    }
  }
}
