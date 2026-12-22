import '../web/src/device-shown';
import { FM1_PRESETS } from '../web/src/presets';import { deviceView } from '../web/src/poly';
const {patch:p}=deviceView(FM1_PRESETS['Monolith D'](),true);console.log(p.modules.map((m,i)=>`${i+1}:${m.type}`).join(' '));
const h=deviceView(FM1_PRESETS['Hera 6'](),true).patch;console.log(h.modules.map((m,i)=>`${i+1}:${m.type}#${m.id}`).join(' '));
