// A switch that feeds back into the oscillators, noise and chorus it chooses between: each source's reader runs before it.
import { writeFileSync } from 'node:fs';
import '../web/src/device-shown';
import { DEFS } from '../web/src/modules';
import { addModule, connect, newPatch } from '../web/src/patch';
import { encodePatch } from '../web/src/patchbin';
const p=newPatch(DEFS,'fb'),[main,out]=p.modules;
const w=(a:number,ap:string,b:number,bp:string)=>{if(!connect(p,DEFS,{module:a,port:ap},{module:b,port:bp}))throw new Error(`${ap}>${bp}`);};
const sel=addModule(p,DEFS.select,0,0),mix=addModule(p,DEFS.mixer,0,0),sc=addModule(p,DEFS.scale,0,0);
const o1=addModule(p,DEFS.osc,0,0),o2=addModule(p,DEFS.osc,0,0),no=addModule(p,DEFS.noise,0,0),ch=addModule(p,DEFS.chorus,0,0);
sel.params.count=3;sel.params.fade=0;sc.params.gain=.05;o1.params.wave=3;o2.params.wave=2;o1.params.analog=o2.params.analog=0;
w(sel.id,'out',mix.id,'in1');w(mix.id,'out',out.id,'l');
w(sel.id,'out',sc.id,'in');w(sc.id,'out',o1.id,'pitch');w(sc.id,'out',o2.id,'pitch');
w(o1.id,'out',sel.id,'in1');w(o2.id,'out',sel.id,'in2');w(ch.id,'l',sel.id,'in3');
w(mix.id,'out',ch.id,'in');w(no.id,'out',mix.id,'in2');void main;
writeFileSync('../build/ab/fb.m1p',encodePatch(p,true));
console.log('ok',p.modules.map(m=>`${m.id}:${m.type}`).join(' '));
