import { writeFileSync } from 'node:fs';
import { solveGroup } from '../../web/src/groove-pair';
const part=(name:string)=>({name,minVoices:1,keepFx:false});
const r=solveGroup([part('Monolith D'),part('Shush 101')]);console.log(r.effects,r.voices,r.cpu.toFixed(1),r.free,r.changes);
const m=solveGroup([part('Monolith D'),part('Monolith D'),part('Monolith D')]);console.log(m.effects,m.voices,m.cpu.toFixed(1),m.free,m.reasons,m.changes);
writeFileSync('../build/preview-sends/pair.json',JSON.stringify(m.patch??r.patch));
