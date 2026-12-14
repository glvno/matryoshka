#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A naive-owner session live, for a person watching (the "headed" run): a page that shows each new screen with the
action, the player's prediction and what was heard, newest first, and plays what each action sounded like (the
simulator's own render, audio-N.wav: "listen live" plays each one as it arrives). Serves build/fm1_sim/sessions/: the
newest session, or ?s=NAME for another (the page lists them), with its evaluation once run.py has graded and judged it
(grade.json, judge.json, summary.json: at the top, and the judge's verdict beside each forecast); /all lists every
session with whether it reached its goal and its forecasts' hit rate.
  tools/fm1_sim/watch.py [PORT]   then open http://localhost:PORT/ (default 8765; 127.0.0.1 only)"""
import http.server, json, os, sys, urllib.parse

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "build", "fm1_sim", "sessions"))
os.makedirs(ROOT, exist_ok=True)
PAGE = b"""<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>FM-1 naive owner</title>
<style>body{font:15px system-ui;margin:12px;background:#111;color:#ddd}img{width:min(480px,92vw);border:1px solid #444}
.s{display:flex;flex-wrap:wrap;gap:12px;margin-bottom:18px;border-top:1px solid #333;padding-top:10px}.t{max-width:560px}.t b{color:#fff}
.why{color:#bbb;font-size:13px;white-space:pre-wrap;border-left:3px solid #555;padding-left:8px;margin:6px 0;max-height:16em;overflow:auto}.why.k{color:#c9b6ff;border-color:#7a5cc9}
.x{color:#9cf}.h{color:#fc9}.d{color:#8f8;font-size:18px}.g{color:#fff;background:#223;padding:8px;border-radius:6px}
button{font:inherit;padding:8px 14px;border-radius:8px;border:1px solid #666;background:#333;color:#fff}button.on{background:#264;border-color:#6c6}
#bar{position:sticky;top:0;background:#111;padding:6px 0;z-index:2;display:flex;gap:10px;align-items:center;flex-wrap:wrap}
.ev{background:#1b1f2a;border:1px solid #334;border-radius:8px;padding:10px;margin:8px 0}.ev b.ok{color:#8f8}.ev b.no{color:#f88}
.ev li{margin:4px 0}.ev pre{white-space:pre-wrap;font-size:12px;color:#aaa}.vd{font-size:13px;margin:4px 0}
.vb{display:inline-block;border-radius:4px;padding:0 6px;margin-right:6px;color:#111;font-weight:600}.hit{background:#8d8}.partial{background:#ec6}.miss{background:#f77}.vague{background:#999}
a{color:#9cf}.bd{color:#9fd;font-size:13px;margin:3px 0}.nb{color:#e9c;font-size:13px;margin:3px 0}.ev table{border-collapse:collapse;font-size:13px}.ev td,.ev th{padding:2px 6px;border-bottom:1px solid #334;text-align:left}
audio{width:min(480px,92vw);height:32px}select{font:inherit;background:#222;color:#ddd;max-width:92vw}.m{color:#888;font-size:13px}</style>
<div id=bar><button id=live>&#9654; listen live</button><span id=now class=m></span><select id=pick></select><a href="all">all sessions</a></div>
<div id=goal></div><div id=done></div><div id=eval></div><div id=log>Waiting for the player to start...</div>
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
        const div=document.createElement('div'); div.className='s'; div.id='s'+e.step;
        div.innerHTML=`<img src="${S}${e.screen}">`+(e.settled?`<img src="${S}${e.settled}" title="a moment later">`:'')+(e.look?`<img src="${S}${e.look}" title="what the bounded owner's look saw">`:'')+
          `<div class=t><div class=r id="r${e.step}"></div>`+(e.thought?`<div class=why>${esc(e.thought)}</div>`:'')+`<b>step ${e.step}: ${e.tool}</b> ${esc(Object.entries(a).map(([k,v])=>k+'='+(typeof v==='object'?JSON.stringify(v):v)).join(' '))}`+
          (x?`<p class=x>expects: ${esc(x)}</p><div class=vd id="v${e.step}"></div>`:'')+(e.heard?`<p class=h>heard: ${esc(e.heard.replace(/\\n/g,' \\u00b7 '))}</p>`:'')+(e.around?`<p class=h>${esc(e.around)}</p>`:'')+(e.lights?`<p class=m>${esc(e.lights)}</p>`:'')+(e.hands?`<p class=m>${esc(e.hands)}</p>`:'')+
          (e.glance?`<p class=bd>glanced: ${e.glance.map(g=>esc(g.s)).join(' &middot; ')}</p>`:'')+
          ((e.seen||[]).filter(s=>s.how!=='glanced').map(s=>`<p class=bd>${esc(s.how)}: ${esc(s.texts.join(' \\u00b7 '))}</p>`).join(''))+
          (e.coach?`<p class=bd>asked (${esc(e.coach.kind||'?')}): ${esc(e.coach.question)}</p>`:'')+`<p class=nb id="n${e.step}"></p><p class=m id="w${e.step}"></p>`+
          (e.audio?`<audio controls preload=none src="${S}${e.audio}"></audio>`:'')+`</div>`;
        L.prepend(div)});
      heardUpTo=lines.length; seen=lines.length; next();
    }
    const rs=await fetch('reasoning.json?'+(q.get('s')?'s='+encodeURIComponent(q.get('s'))+'&':'')+'t='+Date.now());
    if(rs.ok){const R=await rs.json();for(const[k,v]of Object.entries(R)){const el=document.getElementById('r'+k);if(!el)continue;
      const h=(v.thinking?`<div class="why k">thinking: ${esc(v.thinking)}</div>`:'')+(v.text?`<div class=why>${esc(v.text)}</div>`:'');
      if(el.dataset.h!==h){el.dataset.h=h;el.innerHTML=h}}}
    const g=await fetch(S+'goal.txt?'+Date.now()); if(g.ok) document.getElementById('goal').innerHTML='<p class=g>'+esc(await g.text())+'</p>';
    const d=await fetch(S+'done.json?'+Date.now());
    let h='';
    if(d.ok){const j=await d.json();h+=`<p class=d>done (${esc(j.result)}): ${esc(j.belief)}</p>`}
    document.getElementById('done').innerHTML=h;
    const bj=await fetch(S+'bounded.jsonl?'+Date.now());   // (a bounded owner: its notes after each step, those that faded)
    if(bj.ok) for(const ln of (await bj.text()).trim().split('\\n').filter(Boolean)){const b=JSON.parse(ln), el=document.getElementById('n'+b.step);
      if(el&&!el.dataset.d){el.dataset.d=1;el.innerHTML='notes: '+(b.notebook||[]).map(esc).join(' &middot; ')+((b.faded||[]).length?` <span class=m>(faded: ${b.faded.map(esc).join(' &middot; ')})</span>`:'')}}
    await evaluation();
  }catch(e){}
}
// the run's evaluation, once graded (grade.json), judged (judge.json) and summed up (summary.json)
const get=async f=>{try{const r=await fetch(S+f+'?'+Date.now());return r.ok?await r.json():null}catch(e){return null}};
const usd=v=>v==null?'?':'$'+Number(v).toFixed(2), pct=v=>v==null?'?':Math.round(v*100)+' %';
let evalKey='';
async function evaluation(){
  const [sm,gr,jj,ms]=await Promise.all([get('summary.json'),get('grade.json'),get('judge.json'),get('measures.json')]);
  const key=JSON.stringify([!!sm,!!gr,jj&&jj.steps&&jj.steps.length,!!ms,document.querySelectorAll('.s').length]); if(key===evalKey) return; evalKey=key;
  let h='';
  const g=sm||gr;
  if(g){h+=`<div class=ev><b class="${g.reached?'ok':'no'}">${g.reached?'REACHED':'NOT REACHED'}</b> in ${g.actions} actions`+
    (sm?` &middot; owner ${esc(sm.model||'?')}, ${usd(sm.owner_cost_usd)}, ${sm.owner_minutes} min, ${sm.owner_turns||'?'} turns &middot; judge ${esc(sm.judge_model||'none')}, ${usd(sm.judge_cost_usd)}`:' &middot; (summary still to come)')+
    `<details><summary>what the grader saw</summary><pre>${esc(JSON.stringify(g.seen,null,1))}</pre></details></div>`}
  if(jj){const c=jj.counts||{};
    h+=`<div class=ev><b>Forecasts</b>: hit rate ${pct(jj.hit_rate)} &middot; ${c.hit||0} hit, ${c.partial||0} partial, ${c.miss||0} miss, ${c.vague||0} vague`+
      ((jj.surprises||[]).length?'<ol>'+jj.surprises.map(x=>`<li>${esc(x.what)} <span class=m>(steps ${(x.steps||[]).map(n=>`<a href="#s${n}">${n}</a>`).join(', ')})</span>`+
        (x.screen_told?`<br><span class=m>the screen told: ${esc(x.screen_told)}</span>`:'')+'</li>').join('')+'</ol>':'')+'</div>';
    for(const v of jj.steps||[]){const el=document.getElementById('v'+v.step); if(el) el.innerHTML=`<span class="vb ${esc(v.verdict)}">${esc(v.verdict)}</span>${esc(v.note||'')}`+
      (v.kind?` <span class=m>[${esc(v.kind)}${v.walkthrough?', '+esc(v.walkthrough):''}]</span>`:'')}}
  if(ms){const L=ms.lostness||{}, P=ms.perception||{}, st=n=>n==null?'-':`<a href="#s${n}">${n}</a>`;
    h+=`<div class=ev><b>How the FM-1 conveyed its controls</b> <span class=m>(${esc(ms.mode)} owner${ms.params?', K '+ms.params.k+', N '+ms.params.n_words+', C '+ms.params.c+', dropout '+ms.params.dropout:''})</span><br>`+
      `first action right: ${pct(ms.first_action_correct)} of the route's sub-goals tried &middot; ${ms.false_success?'<b class=no>false success</b>':ms.false_failure?'<b class=no>false failure</b> (reached, but gave up)':'no false success'} &middot; `+
      `destructive actions: ${(ms.destructive||[]).length} &middot; lostness ${L.L==null?'-':L.L+' ('+esc(L.verdict)+'; S '+L.S+', N '+L.N+', R '+L.R+')'} &middot; `+
      `looks ${P.look||0}, reads ${P.read||0}, manual ${P.manual||0}, questions ${P.ask||0}`+
      `<table><tr><th>row</th><th>route</th><th>first shown</th><th>how</th><th>first used</th><th>actions to use</th><th>shown / read before</th></tr>`+
      (ms.exposure||[]).map(x=>`<tr><td>${esc(x.row)}</td><td>${x.on_route?'yes':''}</td><td>${st(x.first_shown_step)}</td><td>${esc(x.first_shown_how||'never')}</td><td>${st(x.first_use_step)}</td><td>${x.actions_to_use==null?'':x.actions_to_use}</td><td>${x.shown_before} / ${x.read_before}</td></tr>`).join('')+'</table>'+
      ((ms.subgoals||[]).length?'<p>sub-goals: '+ms.subgoals.map(x=>`${esc(x.row)} ${x.first_action_correct==null?'(not tried)':x.first_action_correct?'&#10003;':'&#10007;'}${x.reached_step?' reached at '+st(x.reached_step):''}`).join(' &middot; ')+'</p>':'')+
      ((ms.coach||[]).length?'<p>questions: '+ms.coach.map(c=>`${st(c.step)} ${esc(c.question)} <span class=m>(${esc(c.kind)}, ${c.quotes} lines)</span>`).join('<br>')+'</p>':'')+'</div>';
    for(const x of ms.actions||[]){const el=document.getElementById('w'+x.step); if(el&&x.rows.length) el.textContent='triggered: '+x.rows.join(', ')}}
  if(sm&&sm.owner_note) h+=`<div class=ev><b>The owner's closing note</b><p style="white-space:pre-wrap">${esc(sm.owner_note)}</p></div>`;
  document.getElementById('eval').innerHTML=h;
}
fetch('sessions.json').then(r=>r.json()).then(l=>{const p=document.getElementById('pick');
  p.innerHTML='<option value="">newest session</option>'+l.map(n=>`<option ${n===q.get('s')?'selected':''}>${esc(n)}</option>`).join('');
  p.onchange=()=>{location.search=p.value?'?s='+encodeURIComponent(p.value):''}});
setInterval(tick,700);tick();
</script>"""


ALL = b"""<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>FM-1 naive owner: all sessions</title>
<style>body{font:14px system-ui;margin:12px;background:#111;color:#ddd}table{border-collapse:collapse;width:100%}td,th{padding:6px 5px;border-bottom:1px solid #333;text-align:left;vertical-align:top}
th{color:#aaa;font-weight:600;position:sticky;top:0;background:#111}a{color:#9cf}.ok{color:#8f8;font-weight:600}.no{color:#f88;font-weight:600}.run{color:#fc9}.m{color:#888;font-size:12px}
.wrap{overflow-x:auto}</style>
<h2>Naive-owner sessions</h2><p id=tot class=m></p><div class=wrap><table><thead><tr><th>session</th><th>goal</th><th>owner</th><th>reached</th><th>actions</th><th>forecasts hit</th><th>cost</th><th>min</th></tr></thead><tbody id=t></tbody></table></div>
<script>
const esc=t=>String(t==null?'':t).replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));
async function load(){const l=await (await fetch('overview.json?'+Date.now())).json();
  document.getElementById('t').innerHTML=l.map(x=>`<tr><td><a href="./?s=${encodeURIComponent(x.name)}">${esc(x.when)}</a></td><td>${esc(x.goal)} <span class=m>${esc(x.level||'')}</span></td><td>${esc(String(x.model||'').replace(/^claude-/,'').replace(/-\\d{8}$/,''))}${x.mode==='bounded'?' <span class=m>bounded</span>':''}</td>`+
    `<td class="${x.state==='graded'?(x.reached?'ok':'no'):'run'}">${x.state==='graded'?(x.reached?'yes':'no'):esc(x.state)}</td><td>${esc(x.actions)}</td>`+
    `<td>${x.hit_rate==null?'':Math.round(x.hit_rate*100)+' %'} <span class=m>${x.counts?`${x.counts.hit||0}/${x.counts.partial||0}/${x.counts.miss||0}/${x.counts.vague||0}`:''}</span></td>`+
    `<td>${x.cost==null?'':'$'+x.cost.toFixed(2)}</td><td>${esc(x.minutes)}</td></tr>`).join('');
  const g=l.filter(x=>x.state==='graded'), h=g.filter(x=>x.hit_rate!=null);
  document.getElementById('tot').textContent=`${l.length} sessions, ${g.length} graded, ${g.filter(x=>x.reached).length} reached; mean forecast hit rate `+
    (h.length?Math.round(100*h.reduce((a,x)=>a+x.hit_rate,0)/h.length)+' %':'-')+`; cost $${l.reduce((a,x)=>a+(x.cost||0),0).toFixed(2)}. Hit counts: hit/partial/miss/vague.`}
load();setInterval(load,5000);
</script>"""


def overview():
    """Every session, newest first: its goal, owner model, whether it reached the goal, the forecasts' hit rate"""
    out = []
    for n in sorted((n for n in os.listdir(ROOT) if n != "latest" and os.path.isdir(os.path.join(ROOT, n))), reverse=True):
        d = os.path.join(ROOT, n)

        def load(f):
            try:
                return json.load(open(os.path.join(d, f)))
            except (OSError, ValueError):
                return None
        sm, gr, jj = load("summary.json"), load("grade.json"), load("judge.json")
        parts = n.split("-")
        x = {"name": n, "when": "-".join(parts[:2]), "goal": (sm or gr or {}).get("goal") or (parts[2] if len(parts) > 3 else ""),
             "model": (sm or {}).get("model") or (parts[-1] if len(parts) > 3 else ""), "level": (sm or {}).get("level"),
             "mode": (sm or load("run.json") or {}).get("mode")}
        g = sm or gr
        x["state"] = "graded" if g else "done" if os.path.exists(os.path.join(d, "done.json")) else "playing" if n == os.path.basename(os.path.realpath(os.path.join(ROOT, "latest"))) else "stopped"
        if g:
            x.update(reached=g.get("reached"), actions=g.get("actions"))
        if jj:
            x.update(hit_rate=jj.get("hit_rate"), counts=jj.get("counts"))
        if sm:
            x.update(cost=(sm.get("owner_cost_usd") or 0) + (sm.get("judge_cost_usd") or 0), minutes=sm.get("owner_minutes"))
        out.append(x)
    return out


SEEN = {}                                       # a transcript's reading so far: its path -> [offset, tool calls, pending]


def reasoning(name):
    """Each step's reasoning (the text and thinking the owner wrote before its tool call), from the session's
    transcript.jsonl (run.py's stream), read on from where it was last read; matched to log.jsonl's steps by tool and
    arguments (a call the server refused has no step: its reasoning goes with the next one)"""
    d = os.path.join(ROOT, name)
    path = os.path.join(d, "transcript.jsonl")
    if not os.path.isfile(path) or not os.path.realpath(path).startswith(os.path.realpath(ROOT) + os.sep):
        return {}
    st = SEEN.setdefault(os.path.realpath(path), [0, [], {"text": [], "thinking": []}])
    with open(path, "rb") as f:
        f.seek(st[0])
        for raw in f:
            if not raw.endswith(b"\n"):
                break                                   # (a line still being written: read next time)
            st[0] += len(raw)
            if b'"type":"assistant"' not in raw:
                continue
            try:
                m = json.loads(raw)
            except ValueError:
                continue
            for c in m.get("message", {}).get("content", []):
                if c.get("type") in ("text", "thinking") and c.get(c["type"], "").strip():
                    st[2][c["type"]].append(c[c["type"]].strip())
                elif c.get("type") == "tool_use":
                    st[1].append((c.get("name", ""), c.get("input", {}), {k: "\n\n".join(v) for k, v in st[2].items()}))
                    st[2] = {"text": [], "thinking": []}
    out, k = {}, 0
    calls = st[1]
    try:
        log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))]
    except (OSError, ValueError):
        log = []
    for e in log:
        if e["tool"] == "start":
            continue
        j = k
        while j < len(calls) and not (calls[j][0] == "mcp__fm1__" + e["tool"] and calls[j][1] == e["args"]):
            j += 1
        if j == len(calls):
            break                                       # (its call not in the transcript yet)
        r = {"text": [], "thinking": []}
        for c in calls[k:j + 1]:
            for t in r:
                if c[2][t]:
                    r[t].append(c[2][t])
        out[e["step"]] = {t: "\n\n".join(v) for t, v in r.items()}
        k = j + 1
    if st[2]["text"] or st[2]["thinking"]:
        out["after"] = {t: "\n\n".join(v) for t, v in st[2].items()}   # (written since the last call: the next step's, or the end)
    return out


class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=ROOT, **k)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            body = PAGE
        elif path == "/reasoning.json":             # ?s=NAME (else the newest)
            q = dict(p.split("=", 1) for p in self.path.split("?", 1)[1].split("&") if "=" in p) if "?" in self.path else {}
            latest = os.path.join(ROOT, "latest")
            name = urllib.parse.unquote(q.get("s", "")) or (os.readlink(latest) if os.path.islink(latest) else "")
            body = json.dumps(reasoning(name) if name else {}).encode()
        elif path == "/all":
            body = ALL
        elif path == "/overview.json":
            body = json.dumps(overview()).encode()
        elif path == "/sessions.json":            # every session, newest first
            body = json.dumps(sorted((n for n in os.listdir(ROOT) if n != "latest" and os.path.isdir(os.path.join(ROOT, n))), reverse=True)).encode()
        else:
            return super().do_GET()
        self.send_response(200)
        self.send_header("Content-Type", "text/html" if body in (PAGE, ALL) else "application/json")
        self.end_headers()
        self.wfile.write(body)

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 8765), H).serve_forever()
