#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A naive-owner session live, for a person watching (the "headed" run): a page that shows each new screen with the
action, the player's prediction and what was heard, newest first, and plays what each action sounded like (the
simulator's own render, audio-N.wav: "listen live" plays each one as it arrives). Serves build/fm1_sim/sessions/: the
newest session, or ?s=NAME for another (the page lists them).
  tools/fm1_sim/watch.py [PORT]   then open http://localhost:PORT/ (default 8765; 127.0.0.1 only)"""
import http.server, json, os, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "build", "fm1_sim", "sessions"))
os.makedirs(ROOT, exist_ok=True)
PAGE = b"""<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>FM-1 naive owner</title>
<style>body{font:15px system-ui;margin:12px;background:#111;color:#ddd}img{width:min(480px,92vw);border:1px solid #444}
.s{display:flex;flex-wrap:wrap;gap:12px;margin-bottom:18px;border-top:1px solid #333;padding-top:10px}.t{max-width:560px}.t b{color:#fff}
.x{color:#9cf}.h{color:#fc9}.d{color:#8f8;font-size:18px}.g{color:#fff;background:#223;padding:8px;border-radius:6px}
button{font:inherit;padding:8px 14px;border-radius:8px;border:1px solid #666;background:#333;color:#fff}button.on{background:#264;border-color:#6c6}
#bar{position:sticky;top:0;background:#111;padding:6px 0;z-index:2;display:flex;gap:10px;align-items:center;flex-wrap:wrap}
audio{width:min(480px,92vw);height:32px}select{font:inherit;background:#222;color:#ddd;max-width:92vw}.m{color:#888;font-size:13px}</style>
<div id=bar><button id=live>&#9654; listen live</button><span id=now class=m></span><select id=pick></select></div>
<div id=goal></div><div id=done></div><div id=log>Waiting for the player to start...</div>
<script>
const q=new URLSearchParams(location.search), S=(q.get('s')||'latest')+'/';
let seen=-1, live=false, queue=[], playing=null, heardUpTo=0, all=[], firstT=0;
const B=document.getElementById('live');
B.onclick=()=>{live=!live;B.classList.toggle('on',live);B.innerHTML=live?'&#9632; stop listening':'&#9654; listen live';
  if(live){const l=all.filter(e=>e.audio);queue=l.length?[l[l.length-1]]:[];heardUpTo=seen;next()}   // (the newest sound at once: the tap unlocks audio)
  else{if(playing)playing.pause();playing=null;queue=[]}};
function next(){if(!live||playing||!queue.length)return;const e=queue.shift();playing=new Audio(S+e.audio+'?'+e.t);
  document.getElementById('now').textContent='playing step '+e.step+' ('+e.tool+')';
  playing.onended=playing.onerror=()=>{playing=null;document.getElementById('now').textContent='';next()};playing.play().catch(()=>{playing=null})}
const esc=t=>String(t).replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));
async function tick(){
  try{
    const r=await fetch(S+'log.jsonl?'+Date.now()); if(!r.ok) return;
    const lines=(await r.text()).trim().split('\\n').filter(Boolean).map(JSON.parse);
    all=lines;
    if(lines.length!==seen||(lines.length&&lines[0].t!==firstT)){
      if(live) lines.slice(Math.max(heardUpTo,0)).forEach(e=>{if(e.audio)queue.push(e)});
      const L=document.getElementById('log');
      if(seen<0||lines.length<seen||!lines.length||lines[0].t!==firstT){L.innerHTML='';seen=0;firstT=lines.length?lines[0].t:0}           // (a new session: drawn afresh, then each new step on top)
      lines.slice(Math.max(seen,0)).forEach(e=>{
        const a=Object.assign({},e.args), x=a.expect||''; delete a.expect;
        const div=document.createElement('div'); div.className='s';
        div.innerHTML=`<img src="${S}${e.screen}">`+(e.settled?`<img src="${S}${e.settled}" title="a moment later">`:'')+
          `<div class=t><b>step ${e.step}: ${e.tool}</b> ${esc(Object.entries(a).map(([k,v])=>k+'='+v).join(' '))}`+
          (x?`<p class=x>expects: ${esc(x)}</p>`:'')+(e.heard?`<p class=h>heard: ${esc(e.heard.replace(/\\n/g,' \\u00b7 '))}</p>`:'')+
          (e.audio?`<audio controls preload=none src="${S}${e.audio}"></audio>`:'')+`</div>`;
        L.prepend(div)});
      heardUpTo=lines.length; seen=lines.length; next();
    }
    const g=await fetch(S+'goal.txt?'+Date.now()); if(g.ok) document.getElementById('goal').innerHTML='<p class=g>'+esc(await g.text())+'</p>';
    const d=await fetch(S+'done.json?'+Date.now());
    let h='';
    if(d.ok){const j=await d.json();h+=`<p class=d>done (${esc(j.result)}): ${esc(j.belief)}</p>`}
    const m=await fetch(S+'summary.json?'+Date.now());
    if(m.ok){const j=await m.json();h+=`<p class=d>graded: ${j.reached?'REACHED':'not reached'} in ${j.actions} actions`+
      (j.judge&&j.judge.hit_rate!=null?`; forecasts hit ${Math.round(j.judge.hit_rate*100)} %`:'')+` (owner ${esc(j.model||'')})</p>`}
    document.getElementById('done').innerHTML=h;
  }catch(e){}
}
fetch('sessions.json').then(r=>r.json()).then(l=>{const p=document.getElementById('pick');
  p.innerHTML='<option value="">newest session</option>'+l.map(n=>`<option ${n===q.get('s')?'selected':''}>${esc(n)}</option>`).join('');
  p.onchange=()=>{location.search=p.value?'?s='+encodeURIComponent(p.value):''}});
setInterval(tick,700);tick();
</script>"""


class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=ROOT, **k)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            body = PAGE
        elif path == "/sessions.json":            # every session, newest first
            body = json.dumps(sorted((n for n in os.listdir(ROOT) if n != "latest" and os.path.isdir(os.path.join(ROOT, n))), reverse=True)).encode()
        else:
            return super().do_GET()
        self.send_response(200)
        self.send_header("Content-Type", "text/html" if body is PAGE else "application/json")
        self.end_headers()
        self.wfile.write(body)

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 8765), H).serve_forever()
