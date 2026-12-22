import '../web/src/device-shown';
import { FM1_PRESETS } from '../web/src/presets';
import { deviceView } from '../web/src/poly';
import { assembliesOf } from '../web/src/assembly';
const src=FM1_PRESETS['Verona Drum 1'](),{patch:p}=deviceView(src,true);
const own=new Map(assembliesOf(src).flatMap(a=>a.modules.map(m=>[m,a.label] as const)));
p.modules.forEach((m,i)=>console.log(`${i} #${m.id} ${m.type} [${own.get(m.id)??''}]${m.bypass?' OFF':''} <- ${p.cables.filter(c=>c.to.module===m.id).map(c=>`${c.from.module}.${c.from.port}>${c.to.port}`).join(' ')}${m.type==='env'||m.type==='osc'?'  '+JSON.stringify(m.params):''}`));
