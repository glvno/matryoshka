// SPDX-License-Identifier: GPL-3.0-only
// The full-featured target: each instrument whole, own FX drawer, starter groove; every effect off, then every effect on.
import { writeFileSync, mkdirSync } from 'node:fs';
import { resolve } from 'node:path';
import { bypassAssembly, drawerOf, effectsOf, assembliesOf, parentOf } from '../../web/src/assembly';
import { cpuSettings } from '../../web/src/cpu';
import { deviceBudget, encodePatch, layout } from '../../web/src/patchbin';
import { prepare, build } from './builder-snapshot';

process.chdir('..');cpuSettings.velLevel=0;
const dir=resolve('../fused-engine/build/ab/groove');mkdirSync(dir,{recursive:true});
const lines:string[]=[],rows=[];
const make=(names:string[],on:boolean)=>{
  const g=prepare(names.map(name=>({name,minVoices:1,keepFx:true})));if(typeof g==='string')throw new Error(g);
  const p=build(g,{mask:g.original,shared:false,score:0}).set(g.stock.slice(),'full',true);let fx=0;const kinds:string[]=[];
  for(const a of assembliesOf(p)){if(a.drawer||parentOf(p,a.id))continue;const d=drawerOf(p,a.id);if(!d)continue;
    for(const e of effectsOf(p,d)){fx++;kinds.push(e.label);bypassAssembly(p,e,!on);}}
  return {p,fx,kinds};
};
for(const [file,name] of [['verona','Verona Drum 1'],['mono','Monolith D'],['hera6','Hera 6']] as const)for(const on of [false,true]){
  if(file==='verona'&&on)continue;
  const {p,kinds}=make([name],on),bin=encodePatch(p,true,0,1),b=deviceBudget(p,1),id=file+(on?'-fx':'');
  rows.push({id,fx:kinds.join(', '),bytes:bin.length,copies:b.instances,ram:b.lines.used,lines:b.lines.lines,estimate:Math.round(1000*b.cpu.use)/10});
  writeFileSync(`${dir}/${id}.m1p`,bin);lines.push(`${id}\t${dir}/${id}.m1p`);
}
writeFileSync(`${dir}/full.txt`,lines.join('\n')+'\n');
for(const on of [false,true]){
  const {p,fx}=make(['Monolith D','Monolith D','Hera 6','Verona Drum 1'],on),b=deviceBudget(p,1),w=layout(p);
  rows.push({id:'ALL FOUR'+(on?' fx on':' fx off'),fx:String(fx),bytes:Math.max(w.need,w.size+w.reserve),copies:b.instances,ram:b.lines.used,lines:b.lines.lines,estimate:Math.round(1000*b.cpu.use)/10});
  console.log('over',b.over.map(o=>`${o.key} ${o.used}/${o.max}`).join(', '));
}
console.table(rows);
