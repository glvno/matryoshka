import { cpuSettings } from '../../web/src/cpu';
import { deviceBudget, layout, setPatchCapacity } from '../../web/src/patchbin';
import { prepare, build } from './builder-snapshot';
setPatchCapacity(false);
const g=prepare([0,1].map(()=>({name:'Monolith D',minVoices:1,keepFx:false})));if(typeof g==='string')throw new Error(g);
for(const [k,fx] of [['dry',{mask:0,inserts:0,shared:false,score:0}],['bus',{mask:0,inserts:0,shared:true,score:0}],['bus+ins',{mask:0,inserts:3,shared:true,score:0}]] as const)for(const pat of ['full','sparse','single'] as const){const c=build(g,fx),p=c.set(g.stock.slice(),pat,true),w=layout(p),b=c.budget();console.log(k,pat,Math.max(w.need,w.size+w.reserve),'cpu',(100*b.cpu.use).toFixed(1),b.over.map(o=>`${o.key} ${o.used}/${o.max}`).join());}
