// SPDX-License-Identifier: GPL-3.0-only
import { writeFileSync, readFileSync } from 'node:fs';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { cpuSettings } from '../../web/src/cpu';
import { DEVICE, encodePatch, layout } from '../../web/src/patchbin';
import { validatePatch, type Patch } from '../../web/src/patch';
import { DEFS, DEVICE_SR } from '../../web/src/modules';
import { Fm1Engine } from '../../web/src/fm1-engine';
import { FM1_PRESETS } from '../../web/src/presets';
import { instruments, solveGroup } from '../../web/src/groove-pair';
import { prepare, build } from './builder-snapshot';
import { graph, budget } from './graph';
import { fixed } from './fixed';
import { trimKit } from './kit';

process.chdir('..');
const out='build/groove-audit/', meta='Generated ad hoc 2026-12-22 from glvno/matryoshka 4982d13ff + local changes, not maintained, stale after 24h. Sources: web/src/{groove-pair,device-compile,patchbin,cpu,feeds,signal-buffers,presets,factory-bank}.ts, web/factory/bank.json, web/src/cpu-costs.json, build/cap-publish/fm1-engine.wasm';
const hash=(b:Uint8Array)=>createHash('sha256').update(b).digest('hex');
const wasm=readFileSync('build/cap-publish/fm1-engine.wasm'),engine=new WebAssembly.Module(wasm);
const catalog=instruments().filter(s=>s.factory);assert.deepEqual(catalog.map(s=>s.name),Object.keys(FM1_PRESETS));
const names=['Monolith D','Monolith D','Hera 6','Verona Drum 1'];
cpuSettings.velLevel=null;
function fixture(names:string[],fx:string,voices?:number,compact=false){
  const g=prepare(names.map(name=>({name,minVoices:1,keepFx:false})));if(typeof g==='string')throw new Error(g);
  const mask=fx==='own'?g.original:fx==='hera'?1<<2:0;
  const c=build(g,{mask,shared:fx==='shared',score:0});
  const v=g.stock.slice();if(voices)v[names.indexOf('Hera 6')]=voices;
  return c.set(v,'full',compact);
}
function check(p:Patch){
  const w=layout(p),bin=encodePatch(p,false,0,1);
  assert.equal(bin.length,w.size);assert.equal(bin[2],w.p.modules.length);assert.equal(bin[4]+256*bin[5],w.p.cables.length);
  const q=validatePatch(JSON.parse(JSON.stringify(p)),DEFS);
  assert.deepEqual(encodePatch(q,false,0,1),bin);
  return bin;
}
const factory=[];
for(const s of catalog){
  const own=fixture([s.name],'own'),dry=fixture([s.name],'dry'),a=budget(own),d=budget(dry),profile=graph(dry);
  const trim=fixed(structuredClone(dry));const {p,...changes}=trim;
  const group=prepare([{name:s.name,minVoices:1,keepFx:false}]);if(typeof group==='string')throw new Error(group);
  const floor=s.voices&&s.voices>1?build(group,{mask:0,shared:false,score:0}).set([1],'full',false):dry;
  const row={name:s.name,voices:s.voices,own:a,dry:d,stock:budget(FM1_PRESETS[s.name]()),stockGraph:graph(FM1_PRESETS[s.name]()),profile,minimum:budget(floor),fixed:budget(p),changes};
  if(!a.over.length)check(own);if(!d.over.length)check(dry);if(!row.fixed.over.length)check(p);
  factory.push(row);
}
console.table(factory.map(({name,profile:g,own:a,dry:d,fixed:f,minimum:m})=>({name,mod:d.modules,flat:g.flat.copies,pins:g.pins.length,alias:g.sharedPins.length,adds:g.adds,pan:g.buses.map(b=>b.pans.length).join(','),drop:d.modules-f.modules,fxRAM:a.ram-d.ram,stock:d.cpu,fix:f.cpu,min:m.cpu})));
const dream=[];const candidates=[];
for(const fx of ['own','hera','shared','dry'])for(const v of [6,4,3,2,1]){
  if((fx==='own'||fx==='hera')&&![3,6].includes(v))continue;
  const base=fixture(names,fx,v);
  assert.equal(base.modules.filter((m: {type:string})=>m.type==='steps').length,4);
  const originalNotes=base.modules.filter(m=>m.type==='steps').map(m=>m.notes);
  for(const kit of (fx==='own'||fx==='hera'?[8]:[8,3,2])){
    const k=structuredClone(base);trimKit(k,kit);
    if(kit!==2)assert.deepEqual(k.modules.filter(m=>m.type==='steps').map(m=>m.notes),originalNotes);
    for(const mode of (fx==='own'||fx==='hera'?['live']:['live','fixed','two','fold'])){
      const {p,...changes}=mode==='live'?{p:k}:fixed(structuredClone(k),mode==='two'||mode==='fold',mode==='fold');
      const stats=budget(p);
      const profile=mode==='live'&&kit===8&&v===3?graph(p):undefined;
      const row={fx,v,kit,mode,...stats,profile,changes};dream.push(row);
      if(!stats.over.length){check(p);candidates.push({row,p});}
    }
  }
}
console.table(dream.filter(r=>r.v===3||r.v===6&&r.kit===8&&r.mode==='live'||!r.over.length).map(({changes,profile,...r})=>({fx:r.fx,v:r.v,kit:r.kit,mode:r.mode,mod:r.modules,cab:r.cables,cp:r.copies,need:r.minimum,bytes:r.bytes,ram:r.ram,cpu:r.cpu,over:r.over.join(',')})));
const ref=dream.find(r=>r.fx==='shared'&&r.v===3&&r.kit===8&&r.mode==='live')!;
assert.equal(ref.profile!.buses.some(u=>u.pans.length===8),true);
assert.equal(ref.profile!.sharedPins.length>=6,true);
assert.equal(ref.profile!.selectors.ids.length>=18,true);
assert.equal(solveGroup(names.map(name=>({name,minVoices:1,keepFx:false}))).patch,null);
// Real builder control: only a legal pair, whose encoder and playback can be tested regardless of four-track feasibility.
const pair=solveGroup([names[0],names[3]].map(name=>({name,minVoices:1,keepFx:false})));assert(pair.patch);
assert.equal(pair.free,DEVICE.bytes-budget(pair.patch).bytes);
function playback(p:Patch){
  const bin=check(p),w=layout(p),tracks=w.p.modules.flatMap((m,i)=>m.type==='steps'?[i]:[]);
  const results=[];
  for(const solo of [-2,-1,...tracks]){
    const player=new Fm1Engine(engine,DEVICE_SR);assert.equal(player.apply({op:'load',bin}),0);
    player.hear({t:'tempo',bpm:120});
    for(const mod of tracks)player.apply({op:'mute',mod,on:solo!==-1&&mod!==solo});
    player.hear({t:'transport',on:true});
    const l=new Float32Array(128),r=new Float32Array(128);let peak=0,energy=0;
    const frames=DEVICE_SR*2;
    for(let i=0;i<frames;i+=128){const n=Math.min(128,frames-i);player.render(l,r,n);
      for(let j=0;j<n;j++){peak=Math.max(peak,Math.abs(l[j]),Math.abs(r[j]));energy+=l[j]*l[j]+r[j]*r[j];}}
    const rms=Math.sqrt(energy/(2*frames));
    assert(peak<1 && (solo===-2?peak===0:rms>0.00003),JSON.stringify({solo,peak,rms}));results.push({solo,peak,rms});
  }
  return {hash:hash(bin),results};
}
const control={budget:budget(pair.patch),play:playback(pair.patch)};
assert.equal(control.play.hash,'48f408e8528f293f78332c8fac759fd296474431dc931a3869f68a1b55f60292');
const playable=[];
for(const {row,p} of candidates){
  if(row.kit!==3||row.v<2||row.v>4||row.fx==='shared'&&row.mode!=='fold')continue;
  const play=playback(p);assert.equal(play.results.length,6);
  const drums=p.modules.find(m=>m.name==='DRUMS'&&m.type==='steps')!;
  assert.equal(drums.notes!.length,14);
  const drumPeaks=[];
  for(const pitch of [53,60,62,67]){
    const test=structuredClone(p);
    for(const m of test.modules)if(m.type==='steps')m.notes=m.id===drums.id?[{at:0,note:pitch,len:1,vel:105}]:[];
    const player=new Fm1Engine(engine,DEVICE_SR);assert.equal(player.apply({op:'load',bin:check(test)}),0);
    player.hear({t:'transport',on:true});
    const l=new Float32Array(128),r=new Float32Array(128);let peak=0;
    for(let j=0;j<96;j++){player.render(l,r);for(let i=0;i<128;i++)peak=Math.max(peak,Math.abs(l[i]),Math.abs(r[i]));}
    assert(peak>.0001&&peak<1,JSON.stringify({pitch,peak,mode:row.mode}));drumPeaks.push({pitch,peak});
  }
  const file=`${row.mode}-${row.v}-${row.fx}.json`;
  playable.push({file,row,play,drumPeaks});
  writeFileSync(out+file,JSON.stringify(p));
}
console.log({control:control.budget,playable:playable.map(({row:r})=>[r.mode,r.v,r.fx,r.cpu]),factory:factory.length,variants:dream.length});
const data={meta,limits:DEVICE,wasm:hash(wasm),factory,dream,playable,control};
writeFileSync(out+'2026-12-22-results.json',JSON.stringify(data,null,2)+'\n');
