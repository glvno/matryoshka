import { it } from 'vitest';
import { writeFileSync } from 'node:fs';
import { addDrawer, dcEffectForms, EFFECT_CATALOG, insertEffect } from '../fx-drawer';
import { renamedModuleEffects } from '../library-effects';
import { DEFS } from '../modules';
import { newPatch } from '../patch';
import { defStructure, structureOf } from '../structure';
import { identityOf, versionsOf } from '../instrument';
it('d', () => {
  const out: string[] = [];
  out.push(JSON.stringify(renamedModuleEffects(EFFECT_CATALOG).map(x => [x.entry.name, x.module])));
  for (const f of dcEffectForms()) out.push(`${f.name} ${f.legacy} def ${defStructure(f.def)} before ${defStructure(f.before)}`);
  const p = newPatch(DEFS);
  const e = insertEffect(p, addDrawer(p, 'output'), EFFECT_CATALOG.find(x => x.name === 'Overdrive')!.source);
  out.push(`inserted ${structureOf(p, e)} id ${identityOf(structureOf(p, e))} ${JSON.stringify(versionsOf(identityOf(structureOf(p, e))).map(v => v.structure))}`);
  out.push(JSON.stringify(versionsOf('s:96aa6ac1').map(v => [v.structure, v.rows?.length])));
  writeFileSync('/tmp/dc1513-d.txt', out.join('\n'));
});
