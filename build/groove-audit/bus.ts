// SPDX-License-Identifier: GPL-3.0-only
// Each instrument with its inserts and the shared Delay and Reverb, starter groove, effects on or off: patches for the
// timing model ("make"), then the summed work of the full lineup ("sum"), the bus counted once.
import { readFileSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { allModules, assembliesOf, bypassAssembly, drawerOf, effectsOf, parentOf } from '../../web/src/assembly';
import type { Patch } from '../../web/src/patch';
import { encodePatch } from '../../web/src/patchbin';
import { deviceView } from '../../web/src/poly';
import { prepare, build } from './builder-snapshot';

process.chdir('..');
const dir=resolve('../fused-engine/build/ab');
const NAMES={mono:'Monolith D',hera6:'Hera 6',verona:'Verona Drum 1'} as const;
const make=(name:string,on:boolean):Patch=>{
  const g=prepare([{name,minVoices:1,keepFx:false}]);if(typeof g==='string')throw new Error(g);
  const p=build(g,{mask:0,inserts:g.original,shared:true,score:0}).set(g.stock.slice(),'full',true);
  for(const a of assembliesOf(p)){if(a.drawer||parentOf(p,a.id))continue;const d=drawerOf(p,a.id);if(d)for(const e of effectsOf(p,d))bypassAssembly(p,e,!on);
    if(a.chain){for(const r of a.params.filter(r=>r.param==='l1'))p.modules.find(m=>m.id===r.module)!.params.l1=.3;bypassAssembly(p,a,!on);}}
  return p;
};
const list=(Object.keys(NAMES) as (keyof typeof NAMES)[]).flatMap(k=>[false,true].map(on=>({id:`${k}-bus${on?'-on':''}`,k,on})));
if(process.env.STEP!=='sum'){
  const lines:string[]=[];
  for(const {id,k,on} of list){try{const b=encodePatch(make(NAMES[k],on),true,0,1);console.log(id,b.length);if(b.length>3840)continue;writeFileSync(`${dir}/groove/${id}.m1p`,b);lines.push(`${id}\t${dir}/groove/${id}.m1p`);}catch(e){console.log(id,String(e).slice(0,140));}}
  writeFileSync(`${dir}/groove/bus.txt`,lines.join('\n')+'\n');
}else{
  const work=(file:string)=>(Object.values(JSON.parse(readFileSync(`${dir}/${file}`,'utf8')).modtime.patches)[0] as {modules_ns:number[][]}).modules_ns.map(m=>m.reduce((x,y)=>x+y,0)/1000);
  const slots=readFileSync(`${dir}/groove/bus.txt`,'utf8').trim().split('\n').map(l=>l.split('\t')[0]);
  const part:Record<string,number>={},bus:Record<string,number>={};
  for(const {id,k,on} of list){const s=slots.indexOf(id);if(s<0)continue;const p=make(NAMES[k],on),v=deviceView(p,true).patch,us=work(`f-bus-${s}.json`);
    if(us.length!==v.modules.length)throw new Error(id);
    const shared=new Set(assembliesOf(p).filter(a=>a.chain&&!parentOf(p,a.id)).flatMap(a=>allModules(p,a)));
    let a=0,b=0;const by:string[]=[];v.modules.forEach((m,i)=>{if(shared.has(m.id)){b+=us[i];by.push(`${m.type} ${us[i].toFixed(0)}`);}else a+=us[i];});
    part[id]=a;bus[id]=b;console.log(id.padEnd(14),'instrument',a.toFixed(0),'bus',b.toFixed(0),by.join(', '));}
  const verona=work('f-fin-0.json').reduce((x,y)=>x+y,0);
  for(const on of ['','-on']){const t=(part[`verona-bus${on}`]??verona)+2*part[`mono-bus${on}`]+part[`hera6-bus${on}`]+bus[`mono-bus${on}`];
    console.log(`LINEUP effects ${on?'on':'off'}: ${t.toFixed(0)} us = ${(100*t/5804).toFixed(1)}% of both cores`);}
}
