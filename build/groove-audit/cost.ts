// SPDX-License-Identifier: GPL-3.0-only
// Where each factory patch as shipped spends its estimated time: by module type, and per voice / always on / FX drawer.
import { writeFileSync } from 'node:fs';
import { CPU, cpuSettings } from '../../web/src/cpu';
import { allModules } from '../../web/src/assembly';
import { rackOf } from '../../web/src/fx-drawer';
import { deviceBudget } from '../../web/src/patchbin';
import { deviceView } from '../../web/src/poly';
import { FM1_PRESETS } from '../../web/src/presets';

process.chdir('..');
cpuSettings.velLevel=0;
const block=CPU.blockUs*CPU.cyclesPerUs,pct=(x:number)=>Number((100*x).toFixed(1));
// Control and arithmetic helpers: no oscillator, filter, envelope, effect or sequencer among them.
const GLUE=new Set(['math','scale','select','const','macro','vca','xfade','mixer','logic','pan','sh','quant','glide','matrix']);
const bank:Record<string,number>={},rows=[];
for(const [name,make] of Object.entries(FM1_PRESETS)){
  const p=make(),b=deviceBudget(p,1),{groups,patch}=deviceView(p,true);
  const poly=new Set(groups.filter(g=>g.cfg.parts>1).flatMap(g=>[...g.modules]));
  const fx=new Set(rackOf(p).drawers.flatMap(d=>d.effects).flatMap(id=>allModules(p,p.assemblies!.find(a=>a.id===id)!)));
  const off=new Set(patch.modules.filter(m=>m.bypass).map(m=>m.id));
  const type:Record<string,number>={};let voice=0,fxs=0,on=0,total=0;
  for(const m of b.cpu.modules){
    total+=m.cycles;type[m.type]=(type[m.type]??0)+m.cycles;bank[m.type]=(bank[m.type]??0)+m.cycles/block;
    if(fx.has(m.id))fxs+=m.cycles;else if(poly.has(m.id))voice+=m.cycles;else on+=m.cycles;
  }
  const copies=b.cpu.modules.filter(m=>GLUE.has(m.type)).reduce((n,m)=>n+m.copies,0),all=b.cpu.modules.reduce((n,m)=>n+m.copies,0);
  const glue=Math.round(100*Object.entries(type).filter(([t])=>GLUE.has(t)).reduce((n,[,c])=>n+c,0)/total);
  const top=Object.entries(type).sort((a,b)=>b[1]-a[1]).slice(0,5).map(([t,c])=>`${t} ${Math.round(100*c/total)}`).join(', ');
  rows.push({name,estimate:pct(b.cpu.use),oneCore:pct(b.cpu.oneCoreUs/CPU.blockUs),modules:pct(total/block),polyVoices:Math.round(100*voice/total),alwaysOn:Math.round(100*on/total),fx:Math.round(100*fxs/total),glue,glueCopies:`${copies}/${all}`,top});
}
console.table(rows);
const sum=Object.values(bank).reduce((a,b)=>a+b,0);
const types=Object.entries(bank).sort((a,b)=>b[1]-a[1]).slice(0,16).map(([t,c])=>({type:t,share:pct(c/sum)}));
console.table(types);
writeFileSync('build/groove-audit/2026-12-22-cost.json',JSON.stringify({rows,types},null,1)+'\n');
