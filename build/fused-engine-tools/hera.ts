import '../web/src/device-shown';
import { FM1_PRESETS } from '../web/src/presets';
import { deviceView } from '../web/src/poly';
import { shownModules } from '../web/src/device-shown';
import { cpuEstimate } from '../web/src/cpu';
const src=FM1_PRESETS['Hera 6'](),{patch:p,groups}=deviceView(src,true),sh=shownModules(src),est=cpuEstimate(src);
const cost=new Map(est.modules.map(m=>[m.id,m]));
const g=new Map(groups.flatMap((x,i)=>[...x.modules].map(m=>[m,i] as const)));
for(const m of p.modules){const ins=p.cables.filter(c=>c.to.module===m.id).map(c=>`${c.from.module}.${c.from.port}>${c.to.port}`);
 const c=cost.get(m.id);console.log([m.id,m.type,g.has(m.id)?`g${g.get(m.id)}x${groups[g.get(m.id)!].cfg.parts}`:'-',m.bypass?'OFF':'',c?Math.round(c.cycles/c.copies):'',ins.join(' '),'live:'+[...(sh.sets.get(m.id)??[])].join('/')].join(' | '));}
