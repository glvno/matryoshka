import { DEFS } from '../../web/src/modules';
import { thruInput } from '../../web/src/patch';
for(const [k,d] of Object.entries(DEFS)) if(d.inputs.some(i=>i.kind==='audio')&&d.outputs.some(o=>o.kind==='audio')){const t=thruInput(d);console.log(k.padEnd(9),'thru',t??'NONE','|',d.inputs.map(i=>i.name).join(),'->',d.outputs.map(o=>o.name).join(),'|',d.params.map(p=>`${p.name}=${p.default}`).join(' ').slice(0,150));}
