// SPDX-License-Identifier: GPL-3.0-only
// The full lineup with the shared Delay and Reverb: size and memory, the FX rack and the FM-1 pages it makes.
import { writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { bypassAssembly, assembliesOf, drawerOf, effectsOf, parentOf } from '../../web/src/assembly';
import { cpuSettings } from '../../web/src/cpu';
import { DEFS, DELAY_DIVS, DELAY_SYNC_TOP, DELAY_TIME_MIN, delayDivIndex } from '../../web/src/modules';
import { devicesOf } from '../../web/src/pages';
import { deviceBudget, encodePatch, layout } from '../../web/src/patchbin';
import { rackPlan } from '../../web/src/rack-plan';
import { solveGroup } from '../../web/src/groove-pair';
import { prepare, build } from './builder-snapshot';

process.chdir('..');cpuSettings.velLevel=0;
const dir=resolve('../fused-engine/build/ab/groove'),rows=[],lines:string[]=[];
const make=(names:string[],shared:boolean,on:boolean)=>{
  const g=prepare(names.map(name=>({name,minVoices:1,keepFx:false})));if(typeof g==='string')throw new Error(g);
  const p=build(g,shared?{mask:0,inserts:g.original,shared:true,score:0}:{mask:g.original,inserts:0,shared:false,score:0}).set(g.stock.slice(),'full',true);
  for(const a of assembliesOf(p)){if(a.drawer||parentOf(p,a.id))continue;const d=drawerOf(p,a.id);if(d)for(const e of effectsOf(p,d))bypassAssembly(p,e,!on);if(a.chain)bypassAssembly(p,a,!on);}
  return p;
};
const size=(id:string,p:ReturnType<typeof make>)=>{const b=deviceBudget(p,1),w=layout(p);rows.push({id,bytes:Math.max(w.need,w.size+w.reserve),modules:b.items.find(i=>i.key==='modules')?.used,copies:b.instances,ram:b.lines.used,lines:b.lines.lines,estimate:Math.round(1000*b.cpu.use)/10,over:b.over.map(o=>o.key).join()});};
const all=['Monolith D','Monolith D','Hera 6','Verona Drum 1'];
for(const shared of [false,true])for(const on of [false,true])size(`${shared?'shared':'own'} fx ${on?'on':'off'}`,make(all,shared,on));
for(const [id,names] of [['pair-mm',['Monolith D','Monolith D']],['pair-mv',['Monolith D','Verona Drum 1']],['pair-mh',['Monolith D','Hera 6']]] as const)for(const shared of [false,true]){
  const p=make([...names],shared,true);size(`${id} ${shared?'shared':'own'}`,p);
  try{writeFileSync(`${dir}/${id}-${shared?'s':'o'}.m1p`,encodePatch(p,true,0,1));lines.push(`${id}-${shared?'s':'o'}\t${dir}/${id}-${shared?'s':'o'}.m1p`);}catch(e){console.log(id,shared,String(e).slice(0,160));}
}
writeFileSync(`${dir}/sends.txt`,lines.join('\n')+'\n');
console.table(rows);
const p=make(all,true,true),plan=rackPlan(p)!;
console.log('delay div',DELAY_DIVS[delayDivIndex(p.modules.find(m=>m.type==='delay')!.params.time,DELAY_TIME_MIN,DELAY_SYNC_TOP)].name);
console.log('rack',plan.effects.map(e=>`${assembliesOf(p).find(a=>a.id===e.asm)!.label}:[${e.targets.map(t=>p.modules.find(m=>m.id===t)!.type)}]`).join(' '));
for(const d of devicesOf(p,DEFS))if(/Shared/.test(d.label??''))console.log(d.label,JSON.stringify(d.pages.map(pg=>pg.rows.map(r=>r.label))));
const r=solveGroup([{name:'Monolith D',minVoices:1,keepFx:false},{name:'Verona Drum 1',minVoices:1,keepFx:false}]);console.log(r.effects,r.voices,r.cpu,r.free,r.reasons,r.changes);
