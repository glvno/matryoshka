import { DEFS } from '../../web/src/modules';
import { FM1_PRESETS } from '../../web/src/presets';
import { assembliesOf, drawerOf, effectsOf, parentOf } from '../../web/src/assembly';
for(const t of ['delay','reverb','mixer'])console.log(t,DEFS[t].inputs.map(i=>i.name).join(),'->',DEFS[t].outputs.map(i=>i.name).join(),DEFS[t].params.map(p=>`${p.name}=${p.default}[${p.min}..${p.max}]`).join(' '));
for(const n of ['Monolith D','Hera 6']){const p=FM1_PRESETS[n]();const a=assembliesOf(p).find(a=>!a.drawer&&!parentOf(p,a.id)&&drawerOf(p,a.id))!;for(const e of effectsOf(p,drawerOf(p,a.id)!))if(/Delay|Reverb/.test(e.label))console.log(n,e.label,e.params.map(r=>`${r.label}:${p.modules.find(m=>m.id===r.module)!.type}.${r.param}=${p.modules.find(m=>m.id===r.module)!.params[r.param]}`).join(' '),JSON.stringify(e.modules.map(i=>{const m=p.modules.find(m=>m.id===i)!;return [m.type,m.bypass,m.type==='delay'||m.type==='reverb'?m.params:0]})));}
