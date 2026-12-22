// SPDX-License-Identifier: GPL-3.0-only
// Kick/snare/hat, Hera 3, no FX drawers. Does freezing, then folding, change a sample against the unfrozen patch?
import { readFileSync, writeFileSync } from 'node:fs';
import { DEVICE_SR } from '../../web/src/modules';
import { encodePatch } from '../../web/src/patchbin';
import { Fm1Engine } from '../../web/src/fm1-engine';
import type { Patch } from '../../web/src/patch';
import { prepare, build } from './builder-snapshot';
import { fixed } from './fixed';
import { trimKit } from './kit';

process.chdir('..');
const engine=new WebAssembly.Module(readFileSync('build/cap-publish/fm1-engine.wasm'));
const g=prepare(['Monolith D','Monolith D','Hera 6','Verona Drum 1'].map(name=>({name,minVoices:1,keepFx:false})));
if(typeof g==='string')throw new Error(g);
const base=build(g,{mask:0,shared:false,score:0}).set([1,1,3,null],'full',false);trimKit(base,3);
function render(p:Patch,track:string){
  const q=structuredClone(p);
  if(track!=='MIX')for(const m of q.modules)if(m.type==='steps'&&m.name!==track)m.notes=[];
  const e=new Fm1Engine(engine,DEVICE_SR),rc=e.apply({op:'load',bin:encodePatch(q,true,0,1)});
  if(rc)throw new Error(`load ${rc}`);
  e.hear({t:'tempo',bpm:120});e.hear({t:'transport',on:true});
  const n=128*690,out=new Float32Array(2*n),l=new Float32Array(128),r=new Float32Array(128);
  for(let i=0;i<n;i+=128){e.render(l,r);out.set(l,i);out.set(r,n+i);}
  return out;
}
const rows=[];
for(const analog of [true,false]){
  const start=structuredClone(base);
  if(!analog)for(const m of start.modules)if(m.type==='osc')m.params.analog=0;
  // two starts from an unfrozen patch with the same two-oscillator settings, so only the pruning differs
  const quiet=structuredClone(start);
  for(const m of quiet.modules){
    const rows=quiet.assemblies!.filter(a=>a.name==='Monolith D').flatMap(a=>a.params.filter(r=>r.module===m.id));
    if(m.type==='mixer'&&rows.length)m.params.l3=m.params.l4=0;
    if(m.type==='select'&&rows.some(r=>['osc mod','filter mod','glide on','a-440'].includes(r.label)))m.params.pos=1;
  }
  const cases:[string,Patch,Patch][]=[['fixed',start,fixed(structuredClone(start)).p],['two',quiet,fixed(structuredClone(quiet),true).p],['fold',quiet,fixed(structuredClone(quiet),true,true).p]];
  for(const [mode,from,to] of cases)for(const track of ['BASS','LEAD','PAD','DRUMS','MIX']){
    const a=render(from,track),b=render(to,track);let d=0,s=0,diff=0;
    for(let i=0;i<a.length;i++){const x=a[i]-b[i];if(x)diff++;d=Math.max(d,Math.abs(x));s=Math.max(s,Math.abs(a[i]));}
    rows.push({analog,mode,track,identical:!diff,differing:diff,maxDiff:Number(d.toFixed(6)),peak:Number(s.toFixed(4))});
  }
}
console.table(rows);
writeFileSync('build/groove-audit/2026-12-22-compare.json',JSON.stringify(rows,null,1)+'\n');
