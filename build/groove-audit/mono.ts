import { readFileSync } from 'node:fs';
import { deviceView } from '../../web/src/poly';
import { prepare, build } from './builder-snapshot';
process.chdir('..');
const g=prepare([{name:'Monolith D',minVoices:1,keepFx:false}]);if(typeof g==='string')throw new Error(g);
const p=deviceView(build(g,{mask:0,shared:false,score:0}).set([1],'full',true),true).patch;
const L=['old','rest'].map(f=>(Object.values(JSON.parse(readFileSync(`../fused-engine/build/ab/g-${f}-1.json`,'utf8')).modtime.patches)[0] as {modules_ns:number[][]}).modules_ns.map(m=>m.reduce((a,b)=>a+b,0)/1000));
const rows=p.modules.map((m,i)=>({i,id:m.id,type:m.type,old:Math.round(L[0][i]),now:Math.round(L[1][i]),into:p.cables.filter(c=>c.from.module===m.id).map(c=>`${c.to.module}.${c.to.port}`).join(' ')}));
console.table(rows.sort((a,b)=>b.now-a.now).slice(0,22));console.log(rows.reduce((s,r)=>s+r.now,0));
