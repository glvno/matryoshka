import { FM1_PRESETS } from '../web/src/presets';
const p=FM1_PRESETS['Hera 6']();
for(const id of [6,8,9,10,13,14,31,30,32,41,42,52,53,55,56,57,11,23,24,4]){const m=p.modules.find(m=>m.id===id)!;console.log(id,m.type,JSON.stringify(m.params),JSON.stringify(m.map));}
