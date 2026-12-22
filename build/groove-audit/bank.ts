// SPDX-License-Identifier: GPL-3.0-only
// Single-instrument groovebox patches with the builder's starter patterns, for m1emu cpu --bank ... --run on main-based firmware.
import { writeFileSync, mkdirSync } from 'node:fs';
import { resolve } from 'node:path';
import { layout, encodePatch } from '../../web/src/patchbin';
import { prepare, build } from './builder-snapshot';

process.chdir('..');
const dir=resolve('../fused-engine/build/ab/groove');mkdirSync(dir,{recursive:true});
const lines:string[]=[];
for(const [file,name,voices] of [['verona','Verona Drum 1',null],['mono','Monolith D',1],['hera5','Hera 6',5],['hera3','Hera 6',3]] as const){
  const g=prepare([{name,minVoices:1,keepFx:false}]);if(typeof g==='string')throw new Error(g);
  const p=build(g,{mask:0,shared:false,score:0}).set([voices],'full',true),bin=encodePatch(p,true,0,1),w=layout(p);
  console.log(file,'v'+bin[1],bin.length,'bytes, reserve',w.reserve,p.modules.filter(m=>m.type==='steps').map(m=>m.notes!.length+' notes').join());
  writeFileSync(`${dir}/${file}.m1p`,bin);lines.push(`${file}\t${dir}/${file}.m1p`);
}
writeFileSync(`${dir}/bank.txt`,lines.join('\n')+'\n');
