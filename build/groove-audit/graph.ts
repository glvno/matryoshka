// SPDX-License-Identifier: GPL-3.0-only
import { CPU } from '../../web/src/cpu';
import { feedModel, feeds } from '../../web/src/feeds';
import { DEFS } from '../../web/src/modules';
import { hasMorph, processingOrder, type Patch, type Cable } from '../../web/src/patch';
import { deviceBudget, layout, moduleRecordSize } from '../../web/src/patchbin';
import { shownModules } from '../../web/src/device-shown';

const add = (a:number[]) => a.reduce((s,x)=>s+x,0);
const round = (x:number)=>Number(x.toFixed(2));
export function budget(src: Patch) {
  const b=deviceBudget(src,1), w=layout(src), max=Math.max(w.need,w.size+w.reserve);
  const over:string[]=b.over.map(i=>i.key);
  if(max>7680&&!over.includes('bytes'))over.push('bytes');
  if(b.playbackLines.wtSine)over.push('wavetable');
  return {modules:w.p.modules.length,cables:w.p.cables.length,copies:b.instances,groups:w.groups.length,
    bytes:max,binary:w.size,reserve:w.reserve,minimum:w.need,format:w.v,ram:b.lines.used,playback:b.playbackLines.used,
    lines:b.lines.lines,physical:b.lines.pool.physicalBuffers,logical:b.buffers,cpu:round(100*b.cpu.use),over};
}
export function graph(src: Patch) {
  const w=layout(src),p=w.p,x=feedModel(p,w.groups),ms=p.modules,b=deviceBudget(src,1);
  const id=(i:number)=>ms[i].id, ins=ms.map(m=>p.cables.filter(c=>c.to.module===m.id)), outs=ms.map(m=>p.cables.filter(c=>c.from.module===m.id));
  const at=new Map(ms.map((m,i)=>[m.id,i])), shown=shownModules(src), {order}=processingOrder(p),pos=new Map(order.map((m,i)=>[m,i]));
  const live=ms.map((m,i)=>!m.bypass && !!outs[i].length);
  const indices=ms.map((_,i)=>i);
  const scalar=new Set(indices.filter(i=>live[i] && !ins[i].length && (['const','macro'].includes(ms[i].type) ||
    (ms[i].type==='select' && !ms[i].params.fade && !ms[i].paramsB?.fade && !shown.sets.get(id(i))?.has('fade')))));
  const scalarSeeds=[...scalar];
  // Conservative closure: an unmodulated Scale fed exclusively from flat values stays flat each block.
  for (let n=-1;n!==scalar.size;) {
    n=scalar.size;
    for(const i of indices)if(live[i]&&ms[i].type==='scale'&&ins[i].length && ins[i].every(c=>scalar.has(at.get(c.from.module)!) && pos.get(c.from.module)!<pos.get(id(i))!))scalar.add(i);
  }
  const costs=new Map(b.cpu.modules.map(m=>[m.id,m.cycles]));
  function region(ii:number[]) {
    const keys=[...new Set(ii)], ids=keys.map(id);
    return {ids,copies:add(keys.map(i=>x.copies[i])),records:add(keys.map(i=>moduleRecordSize(ms[i],w.v,hasMorph(p),w.keep.get(id(i))))),
      work:round(100*add(ids.map(k=>costs.get(k)??0))/(CPU.blockUs*CPU.cyclesPerUs))};
  }
  const pins=[], sums=[], sharedPins=[],outputs=new Set<string>();
  for(const i of indices){
    const m=ms[i];if(m.bypass)continue;
    const ports=DEFS[m.type].inputs.map(d=>d.name);
    for(let v=0;v<x.copies[i];v++){
      const read=new Map();
      for(const port of ports){
        const f=feeds(x,i,port,v);if(!f.length)continue;
        if(f.some(t=>x.cables[t.cable].scaled||t.w!==1||pos.get(id(x.cables[t.cable].from))!>=pos.get(m.id)!))continue;
        const list=f.map(t=>`${id(x.cables[t.cable].from)}:${t.port}:${t.copy}`);
        const name=`${m.id}:${port}:${v}`;
        if(f.length>1)sums.push({name,list,group:x.group[i],copy:v});
        if(!DEFS[m.type].paramInputs||(port!=='p1'&&port!=='p2')||!m.map?.[port]?.length)continue;
        if(f.every(t=>scalar.has(x.cables[t.cable].from)))pins.push({name,list});
        if(f.length===1){if(read.has(list[0]))sharedPins.push([read.get(list[0]),name]);else read.set(list[0],name);}
      }
    }
  }
  for(const i of scalar)for(const c of outs[i])for(let v=0;v<x.copies[i];v++)outputs.add(`${id(i)}:${c.from.port}:${v}`);
  // Count disjoint identical sums, then greedily match contiguous groups without reordering the sources.
  const byScope=Map.groupBy(sums,s=>`${s.group}:${s.copy}`),common=[];
  for(const group of byScope.values()){
    const remaining=group.map(s=>({...s,list:[...s.list]}));
    for(;;){
      const possibilities=new Map();
      for(const s of remaining)for(let k=0;k<s.list.length;k++)for(let j=k+2;j<=s.list.length;j++){
        const sub=s.list.slice(k,j);if(sub.includes('-'))break;
        const key=sub.join('|'); if(!possibilities.has(key))possibilities.set(key,new Map());
        possibilities.get(key).set(s,k);
      }
      const best=[...possibilities].filter(([,a])=>a.size>1).sort(([k,a],[l,b])=>(l.split('|').length-1)*(b.size-1)-(k.split('|').length-1)*(a.size-1))[0];
      if(!best)break;
      const [key,a]=best,sources=key.split('|');
      common.push({sources,readers:[...a.keys()].map(s=>s.name),adds:(sources.length-1)*(a.size-1)});
      for(const [s,k] of a)s.list.fill('-',k,k+sources.length);
    }
  }
  // Require exactly one reader of each side, no other mixed-in terms, no scaling or side selection.
  const buses=[];
  for(const i of indices){
    if(ms[i].type!=='vca'||!live[i]||x.copies[i]!==1)continue;
    const left=ins[i].filter(c=>c.to.port==='in');
    const simple=(c:Cable)=>c.gain===undefined&&c.offset===undefined&&!c.side;
    if(left.length<2||!left.every(c=>simple(c)&&c.from.port==='l'))continue;
    const pans=left.map(c=>at.get(c.from.module)!);
    if(pans.some(j=>ms[j].type!=='pan'||x.copies[j]!==1||!live[j]||outs[j].length!==2))continue;
    const right=outs[pans[0]].find(c=>c.from.port==='r');if(!right)continue;
    const r=at.get(right.to.module)!,rs=ins[r].filter(c=>c.to.port==='in');
    if(ms[r].type!=='vca'||!live[r]||x.copies[r]!==1||rs.length!==pans.length||!rs.every((c,j)=>simple(c)&&c.from.port==='r'&&c.from.module===id(pans[j])))continue;
    buses.push({pans:pans.map(id),sides:[id(i),id(r)],intermediates:2*pans.length+2,...region([...pans,i,r])});
  }
  const flat=[...scalar],selector=flat.filter(i=>ms[i].type==='select');
  const ambient=indices.filter(i=>live[i]&&['noise','lfo'].includes(ms[i].type)&&!ins[i].length);
  const links=ambient.map(i=>({id:id(i),type:ms[i].type,fanout:outs[i].length,params:ms[i].params}));
  const signalPairs=[...Map.groupBy(links,a=>JSON.stringify([a.type,a.params])).values()].filter(a=>a.length>1).map(a=>a.map(m=>m.id));
  const fused=flat.concat(buses.flatMap(bus=>bus.ids.map(k=>at.get(k)!)));
  return {selectors:region(selector),seed:region(scalarSeeds),flat:region(flat),flatStreams:outputs.size,pins,sharedPins,
    sums:sums.length,common,adds:add(common.map(c=>c.adds)),buses,links,signalPairs,combined:region(fused),
    groups:w.groups.map(g=>({parts:g.cfg.parts,modules:g.modules.size})),workTotal:round(100*add(b.cpu.modules.map(m=>m.cycles))/(CPU.blockUs*CPU.cyclesPerUs))};
}
