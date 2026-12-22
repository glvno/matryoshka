import { readFileSync } from 'node:fs';
import { deviceView } from '../../web/src/poly';
import { allModules, assembliesOf, bypassAssembly, drawerOf, effectsOf, parentOf } from '../../web/src/assembly';
import { prepare, build } from './builder-snapshot';
process.chdir('..');
for(const [slot,name] of [[2,'Monolith D'],[4,'Hera 6']] as const){
  const g=prepare([{name,minVoices:1,keepFx:true}]);if(typeof g==='string')throw new Error(g);
  const p=build(g,{mask:g.original,shared:false,score:0}).set(g.stock.slice(),'full',true);
  const a=assembliesOf(p).find(a=>!a.drawer&&!parentOf(p,a.id)&&drawerOf(p,a.id))!,d=drawerOf(p,a.id)!;
  for(const e of effectsOf(p,d))bypassAssembly(p,e,false);
  const v=deviceView(p,true).patch,at=new Map(v.modules.map((m,i)=>[m.id,i]));
  const us=[1,0].map(on=>(Object.values(JSON.parse(readFileSync(`../fused-engine/build/ab/f-fin-${slot-1+on}.json`,'utf8')).modtime.patches)[0] as {modules_ns:number[][]}).modules_ns.map(m=>m.reduce((x,y)=>x+y,0)/1000));
  if(us[0].length!==v.modules.length)throw new Error(`${us[0].length} vs ${v.modules.length}`);
  console.log(name,'both-core us: on / all off');
  for(const e of effectsOf(p,d)){const ids=allModules(p,e).filter(i=>at.has(i));console.log('  ',e.label.padEnd(12),...us.map(u=>Math.round(ids.reduce((s,i)=>s+u[at.get(i)!],0))),ids.map(i=>v.modules[at.get(i)!].type).join('+'));}
}
