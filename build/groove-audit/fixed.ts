// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import { assembliesOf, allModules, reconcileAll, rowTargets } from '../../web/src/assembly';
import { removeModule, validatePatch, type Patch, type ModuleInst } from '../../web/src/patch';
import { DEFS } from '../../web/src/modules';

// Specialization only. Lock the chosen routes; never presented as a transparent edit.
export function fixed(p: Patch, twoOsc=false, fold=false) {
  const roots=p.modules.filter(m=>['fm1','output','alloc','part','arp','steps','harm','drummap','nout'].includes(m.type));
  const reachable=()=>{
    const seen=new Set<number>(),q=roots.map(m=>m.id);
    while(q.length){const t=q.pop()!;if(seen.has(t))continue;seen.add(t);
      for(const c of p.cables)if(c.to.module===t)q.push(c.from.module);}
    return seen;
  };
  const before=reachable();
  const mono=new Set(assembliesOf(p).filter(a=>a.name==='Monolith D').flatMap(a=>allModules(p,a)));
  if(twoOsc)for(const m of p.modules)if(mono.has(m.id)){
    if(m.type==='mixer')m.params.l3=m.params.l4=0;
    if(m.type==='select'&&assembliesOf(p).some(a=>a.params.some(r=>r.module===m.id&&['osc mod','filter mod','glide on','a-440'].includes(r.label))))m.params.pos=1;
  }
  const frozen=new Map<number,string[]>();
  const mods=new Map(p.modules.map(m=>[m.id,m]));
  const input=(m:ModuleInst,k:string)=>p.cables.some(c=>c.to.module===m.id&&c.to.port===k);
  const cuts=p.cables.filter(c=>{
    const m=mods.get(c.to.module)!,port=c.to.port;
    if(m.bypass||!before.has(m.id)||input(m,'p1')||input(m,'p2')||m.inputMap||m.paramsB)return false;
    let param='';
    if(m.type==='select'&&/^in[1-8]$/.test(port)&&!m.params.fade&&!input(m,'pos')&&port!==`in${m.params.pos}`)param='pos';
    if(m.type==='mixer'&&/^in[1-4]$/.test(port)&&m.params['l'+port[2]]===0)param='l'+port[2];
    if(m.type==='xfade'&&!input(m,'pos')&&!input(m,'mix')&&((port==='a'&&m.params.mix===1)||(port==='b'&&m.params.mix===0)))param='mix';
    if(!param)return false;
    frozen.set(m.id,[...new Set([...(frozen.get(m.id)??[]),param])]);return true;
  });
  const gone=new Set(cuts);p.cables=p.cables.filter(c=>!gone.has(c));
  // Fold frozen zero and one-source selector paths. Only the synth cards, never drum triggers.
  const folded:number[]=[];
  if(fold){
    const synths=new Set(assembliesOf(p).filter(a=>a.name==='Hera 4'||a.name==='Monolith D').flatMap(a=>allModules(p,a)));
    for(const m of p.modules){
      if(!synths.has(m.id)||m.type!=='select'||m.bypass||m.params.fade||m.paramsB||m.inputMap)continue;
      const src=p.cables.filter(c=>c.to.module===m.id),dst=p.cables.filter(c=>c.from.module===m.id);
      if(!dst.length||dst.some(c=>c.from.port!=='out'||c.side||c.gain!==undefined||c.offset!==undefined))continue;
      if(src.length>1||src.some(c=>c.to.port!==`in${m.params.pos}`||c.side||c.gain!==undefined||c.offset!==undefined))continue;
      const value=m.params['v'+m.params.pos];
      if(value!==0)continue;
      // One source must stay in the same poly group as the switch; don't bypass group boundaries.
      const group=(n:number)=>assembliesOf(p).find(a=>a.poly&&allModules(p,a).includes(n))?.id;
      if(src.length&&group(src[0].from.module)!==group(m.id))continue;
      if(!src.length&&dst.some(c=>!['pitch','fm','in','p2'].includes(c.to.port)))continue;
      if(!src.length&&dst.some(c=>c.to.port==='p2'&&p.cables.filter(d=>d.to.module===c.to.module&&d.to.port==='p2').length<2))continue;
      for(const c of dst)if(src.length){
        c.from={...src[0].from};
        for(const a of assembliesOf(p))for(const r of a.outputs)if(r.module===m.id)Object.assign(r,src[0].from);
      }
      if(!src.length)p.cables=p.cables.filter(c=>c.from.module!==m.id);
      folded.push(m.id);
    }
  }
  const after=reachable(),drop=p.modules.filter(m=>before.has(m.id)&&!after.has(m.id));
  for(const m of drop)assert(removeModule(p,m.id));
  // Reconcile parents too: controls can point into a nested voice whose own row was removed.
  if(cuts.length||drop.length)reconcileAll(p,DEFS);
  for(const a of assembliesOf(p))a.params=a.params.filter(r=>!rowTargets(r).some(t=>frozen.get(t.module)?.includes(t.param)));
  const q=validatePatch(JSON.parse(JSON.stringify(p)),DEFS);
  assert.equal(q.modules.length,p.modules.length);assert.equal(q.cables.length,p.cables.length);
  const ids=new Set(q.modules.map(m=>m.id));
  for(const a of assembliesOf(q))for(const r of a.params)for(const t of rowTargets(r))assert(ids.has(t.module),`${a.label}: ${r.label} points to ${t.module}`);
  return {p:q,removed:drop.map(m=>[m.id,m.type]),cuts:cuts.length,locked:[...frozen],folded};
}
