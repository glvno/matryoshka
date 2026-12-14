#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The bracket page: for each goal, the attentive owner with the manual, the attentive owner without it and the bounded
owner (run.py --bounded) side by side, and what the three together say about how the FM-1 conveys its controls.

A bounded owner brackets, it does not predict (README.md "The bounded owner"). So each finding is read by where it
fails:
- fails even attentive: solid. An owner who sees every screen whole and has read the whole sheet still missed it.
- fails only bounded: depends on noticing or remembering. It is there to be found, but not where a person looks.
- succeeds bounded: convincing. A limited owner found it, so a person likely will.

Each session is copied (without its sound and pictures) into build/fm1_sim/bracket/ and graded again there with this
checkout's grade.py and simulator, so every column is measured the same way (measures.py). Nothing in the sessions'
own folders is written. The page cites the static study (static/analysis.json, static/report.md, SimStatic's
conveyance page) where it agrees or disagrees.
  tools/fm1_sim/bracket.py [--sessions DIR] [--since YYYYMMDD-HHMMSS] [--out PAGE]
--since: the first bounded session to take (the batch's start); default: any. The page is a derivative artifact
(D-013): dated, bannered, never committed."""
import argparse, html, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
MAIN = "/Users/mg/projects/music/fm1/modular-1"
WORK = os.path.join(ROOT, "build", "fm1_sim", "bracket")
VIEW = "https://lighght-3.tail5744df.ts.net:8444/?s="           # the session viewer (watch.py) on the tailnet
CONV = "2026-12-13-conveyance.html"                            # SimStatic's page, beside this one
sys.path.insert(0, HERE)
import goals as G  # noqa: E402

CONDS = [("attentive", "attentive, with the manual"), ("nomanual", "attentive, no manual"), ("bounded", "bounded")]
e = lambda x: html.escape(str(x), quote=True)


def load(d, f):
    try:
        return json.load(open(os.path.join(d, f)))
    except (OSError, ValueError):
        return None


def condition(d):
    """A finished session's condition (attentive, nomanual, bounded) and model, None if unfinished or not Sonnet"""
    sm, rj = load(d, "summary.json"), load(d, "run.json") or {}
    if not sm and not (rj and os.path.exists(os.path.join(d, "done.json")) and os.path.exists(os.path.join(d, "grade.json"))):
        return None
    sm = sm or {}
    model = str(sm.get("model") or rj.get("model") or "")
    if "sonnet" not in model:
        return None
    mode = sm.get("mode") or rj.get("mode") or "attentive"
    manual = sm.get("manual", rj.get("manual", True))
    return "bounded" if mode == "bounded" else "attentive" if manual else "nomanual"


ABORTED = {   # sessions left out of the page, and why (a run that stopped for the simulator's own limits says nothing of the FM-1)
    "20261213-161359-beat-sonnet": "bounded, stopped by the 60-minute wall-clock limit at 55 actions (bounded steps take about a minute; the "
                                   "attentive beat needed 65 actions): the limit, not the FM-1, ended it. The batch was restarted with a longer one.",
    "20261213-172039-house-sonnet": "bounded, a partial session from the batch's first restart, stopped within a minute.",
    "20261213-212241-rolls-sonnet": "bounded, the old serial loop's duplicate of rolls, stopped at its start (the parallel runner's rolls is the one shown).",
    "20261213-203907-rolls-sonnet": "bounded, aborted when the batch was paused for calibration (2026-12-13).",
    "20261213-222500-fill-sonnet": "bounded, aborted at its start when the batch was paused for calibration (2026-12-13).",
    "20261213-222922-tempo-sonnet": "bounded, a cancelled calibration agent's run (40 actions, no tips, no judge), not part of the batch.",
    "20261213-222924-patch-sonnet": "bounded, a cancelled calibration agent's run (40 actions, no tips, no judge), not part of the batch.",
    "20261213-172106-house-sonnet": "bounded, from the batch's second restart (--max-steps 150 turns, about 75 actions, below the attentive "
                                    "runs' 136): restarted with --max-steps 300 --budget 12 --timeout 320.",
}
SINCE = [""]                                   # (the batch's start, for the page: main sets it)


def pick(src, since):
    """Each goal's newest finished session of each condition: {goal: {cond: name}}"""
    out = {}
    for n in sorted(os.listdir(src)):
        d = os.path.join(src, n)
        m = re.match(r"(\d{8}-\d{6})-([a-z]+)-", n)
        if not m or not os.path.isdir(d) or m.group(2) not in G.GOALS:
            continue
        c = condition(d)
        if not c or n in ABORTED or (c == "bounded" and since and m.group(1) < since):
            continue
        out.setdefault(m.group(2), {})[c] = n
    return out


def regrade(src, name, goal):
    """The session copied into WORK (no sound, no pictures) and graded there: (grade, measures, judge)"""
    d = os.path.join(WORK, name)
    s = os.path.join(src, name)
    os.makedirs(d, exist_ok=True)
    for f in os.listdir(s):
        if f.endswith((".wav", ".png", ".ppm")) or os.path.isdir(os.path.join(s, f)):
            continue
        if not os.path.exists(os.path.join(d, f)) or os.path.getmtime(os.path.join(s, f)) > os.path.getmtime(os.path.join(d, f)):
            shutil.copy2(os.path.join(s, f), os.path.join(d, f))
    stamp = os.path.join(d, ".graded")
    newest = max(os.path.getmtime(os.path.join(s, f)) for f in os.listdir(s))
    code = max(os.path.getmtime(os.path.join(HERE, f)) for f in ("grade.py", "measures.py"))
    if not os.path.exists(stamp) or os.path.getmtime(stamp) < max(newest, code):
        r = subprocess.run([sys.executable, os.path.join(HERE, "grade.py"), goal, d], capture_output=True, text=True)
        open(os.path.join(d, "regrade.json"), "w").write(r.stdout)
        open(stamp, "w").write(time.strftime("%Y-%m-%d %H:%M"))
    return load(d, "regrade.json") or {}, load(d, "measures.json") or {}, load(s, "judge.json"), load(s, "summary.json") or {}


def tally(judge, k):
    out = {}
    for x in (judge or {}).get("steps") or []:
        if x.get(k):
            out[x[k]] = out.get(x[k], 0) + 1
    return out


def route_rows(goal, routes):
    rows = []
    for x in (routes.get(goal) or {}).get("steps", []):
        if x.get("ctl") and (not rows or rows[-1] != x["ctl"]):
            rows.append(x["ctl"])
    return list(dict.fromkeys(rows))


def row_state(m, reached, r):
    """used (its step), avoided (the goal reached without it), stuck (the first route step the failed run never
    reached) or not reached (a later one); with the row's exposure"""
    x = next((x for x in m.get("exposure", []) if x["row"] == r), None)
    if x and x.get("first_use_step"):
        return "used", x
    if reached:
        return "avoided", x
    return ("stuck" if any(s["row"] == r and s.get("stuck") for s in m.get("subgoals", [])) else "not reached"), x


def reading(res, unaware=False):
    """The bracket reading of a goal or a row from its outcome per condition (True good, False bad, None not run);
    unaware: the bounded owner reached it without knowing (a false failure)"""
    a, b, n = res.get("attentive"), res.get("bounded"), res.get("nomanual")
    if a is False:
        return "solid", "fails even attentive"
    if a and b is False:
        return "noticing", "fails only bounded: depends on noticing / remembering"
    if b:
        return "convincing", "succeeds bounded: convincing" + (" (but it did not know it had: a false failure)" if unaware else "")
    if a and n is False:
        return "sheet", "fails only without the manual: the sheet carries it (no bounded run yet)"
    return "open", "not enough runs yet"


def static_view(r, analysis, walk, findings):
    """What the static study says of row r: its conveyance, distance, the walkthrough's failed questions, the
    report's findings that name it"""
    a = (analysis.get("rows") or {}).get(r) or {}
    fails = sorted({q for g in walk.values() for x in g.get("steps", []) if x.get("ctl") == r
                    for q, v in (x.get("q") or {}).items() if v and v[0] is False})
    g = a.get("gesture", "")                      # (a combination's words, as the report writes it: 'SEQ held + FX' or 'SEQ + FX')
    forms = [g, g.replace(" held", "")] if "+" in g else []
    named = [i for i, t in findings if any(f and f.lower() in t.lower() for f in forms)]
    bad = a.get("conveyance_score", 5) <= 1 or bool(set(fails) & {"B", "C"})
    return {"conveyance": a.get("conveyance"), "score": a.get("conveyance_score"), "dist": a.get("median"), "mark": (a.get("mark") or [None])[0],
            "fails": fails, "findings": named, "bad": bad, "gesture": a.get("gesture") or r, "does": a.get("does") or ""}


SEQ_HELD = ("While SEQ is held, show what it combines with (a hint line or overlay: SAVE copy, OCT+ double, GLO undo, FX fill, PLAY play once, "
            "a black key mute), as the static study's finding 1 proposes?", "Yes: SEQ is the held button of 17 rows and holding it shows nothing.")
HELD_STEP = ("Let a held step's hint line page through all its meanings (ratchet, trig condition, micro timing, locks), not 3 of 8 (finding 3)?",
             "Yes, if the paging is one turn of a knob the hand is not using.")
SEQ_KNOBS = ("Name K1..K4 (length, rate, swing, gate) and PRESET (pattern) on the SEQ page, as finding 2 proposes?",
             "Yes: the one page where they matter never says what they do.")
REMEDY = {   # row -> (question, recommendation): the remedies the static study and the runs agree on; any other row gets one made
    #          from the static view
    **{r: SEQ_HELD for r in ("pattern-copy", "pattern-double", "pattern-halve", "undo", "fill", "fill-latch", "mute", "solo", "play-once",
                             "pattern-browse", "shift", "clear")},
    **{r: HELD_STEP for r in ("held-ratchet", "held-cond", "held-micro", "lock-rows", "held-row-offset")},
    **{r: SEQ_KNOBS for r in ("track-knobs", "pattern")},
    "glo": ("When REC starts a live take with no count-in, say how to get one (COUNT-IN: GLO > ... or SEQ + PLAY)?",
            "Yes: owners who wanted a click never found the setting."),
    "song-cue": ("Name LFO (play entry next) on the SONG page while its song plays?", "Yes: it is the page's one live control and only the sheet names it."),
    "step-record": ("Name REC (step record) on the SEQ page's hint line when the track is empty?", "Yes: an empty track is the moment it is needed."),
}


def remedy(r, sv):
    if r in REMEDY:
        return REMEDY[r]
    g, d = sv["gesture"], sv["does"]
    if sv["conveyance"] in ("persistent (the sheet only)", "nowhere on the FM-1"):
        return ("Name %s (%s) on the screen where it is needed (a hint line, or what a held button shows), not only on the controls sheet?" % (g, d),
                "Yes, if it fits the hint line; the sheet alone did not carry it to the owners.")
    if sv["conveyance"] == "transient (a message)":
        return ("Keep %s (%s) named after its message goes (a hint line on the page it works on)?" % (g, d), "Yes: a message is gone before a person looks.")
    return ("Make %s (%s) stand out where it is shown (the page names it, but owners did not use it)?" % (g, d),
            "Look at the sessions first: the words may be there but not what a person scans.")


def collect(src, since):
    picks = pick(src, since)
    routes = json.load(open(os.path.join(HERE, "static", "walkthrough.json")))
    data = {}
    for goal in [g for g in G.GOALS if g in picks]:
        runs = {}
        for c, _ in CONDS:
            n = picks[goal].get(c)
            if not n:
                continue
            grade, m, judge, sm = regrade(src, n, goal)
            runs[c] = {"name": n, "grade": grade, "m": m, "judge": judge, "sm": sm, "reached": grade.get("reached"),
                       "was": sm.get("reached"), "cut": cut_short(os.path.join(src, n)), "rj": load(os.path.join(src, n), "run.json") or {}}
        data[goal] = {"runs": runs, "route": route_rows(goal, routes)}
    return data, routes


def cut_short(d):
    """Why a run was cut short (its budget, steps or clock ended it, not the owner), None when the owner ended it: such
    a run stays out of the reached / not reached comparison"""
    done = load(d, "done.json")
    if not done:
        return "it never said done (its budget or clock ended it)"
    m = re.match(r"\(ran out of (\w+)\)", str(done.get("belief", "")))
    return "it ran out of %s" % m.group(1) if m else None


def given(r):
    """The rows a run was told as known gaps (run.json tips: gaps.py)"""
    return {t.get("row") for t in r["rj"].get("tips") or [] if t.get("row")}


def outcome(r):
    """A run's outcome for the bracket: True reached, False not, None cut short"""
    return None if r["cut"] or r["reached"] is None else bool(r["reached"])


def verdict(r):
    o = outcome(r)
    return '<span class=m>cut short</span>' if o is None else '<span class="%s">%s</span>' % ("ok" if o else "no", "yes" if o else "no")


def page(data, routes, analysis, findings, sha):
    walk = routes
    allrows = {}
    for goal, g in data.items():
        for r in g["route"]:
            for c, run in g["runs"].items():
                st, _ = row_state(run["m"], run["reached"], r) if not run["cut"] else ("cut short", None)
                if r in given(run):
                    st = "given"                    # (told as a known gap: not a finding about what the FM-1 conveys)
                allrows.setdefault(r, {}).setdefault(c, []).append((goal, st, run["name"]))
    L = []
    a = L.append
    a("""<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>FM-1 naive owner: the bracket (2026-12-13)</title><style>
body{font:15px/1.45 system-ui;margin:0 auto;max-width:760px;padding:10px 14px 90px;background:#f6f5f2;color:#222}
.banner{background:#fff3cd;border:1px solid #e0c46c;border-radius:8px;padding:8px 10px;font-size:13px}
h2{margin:22px 0 6px}div.g{background:#fff;border:1px solid #ccc;border-radius:8px;margin:10px 0;padding:10px}
table{border-collapse:collapse;width:100%;font-size:13px}td,th{padding:4px 5px;border-bottom:1px solid #e3e3e3;text-align:left;vertical-align:top}
th{font-weight:600;color:#444}.ok{color:#2d6a4f;font-weight:600}.no{color:#9b2c2c;font-weight:600}.m{font-size:12px;color:#666}
.b{display:inline-block;border-radius:4px;padding:0 6px;font-size:12px;color:#fff}.solid{background:#9b2c2c}.noticing{background:#b7791f}.convincing{background:#2d6a4f}.sheet{background:#5a67a8}.open{background:#888}
.used{color:#2d6a4f}.stuck{color:#9b2c2c;font-weight:600}.not{color:#9b2c2c}.avoided{color:#666}a{color:#1d5e8c}ol li{margin:10px 0}.rec{display:block;font-size:13px;color:#2d6a4f}
textarea{width:100%;min-height:70px;font:inherit;box-sizing:border-box}
button{position:fixed;bottom:12px;left:14px;right:14px;max-width:732px;margin:auto;padding:14px;font-size:17px;border:0;border-radius:10px;background:#2d6a4f;color:#fff}
.note{background:#fff8e1;border:1px solid #e8d48a;border-radius:8px;padding:8px 10px;font-size:14px}</style></head><body>""")
    names = sorted({r["name"] for g in data.values() for r in g["runs"].values()})
    a('<div class="banner">Generated ad hoc on %s from glvno/matryoshka, branch sim/seq-goals at commit %s (tools/fm1_sim/bracket.py). '
      'Not maintained: stale after 24 hours. Distilled from %d naive-owner sessions (each regraded with this commit\'s grade.py and measures.py), '
      'tools/fm1_sim/static/walkthrough.json, analysis.json and report.md (SimStatic\'s <a href="%s">conveyance page</a>).</div>'
      % (time.strftime("%Y-%m-%d %H:%M"), e(sha), len(names), CONV))
    a("<h1>The bracket: attentive and bounded owners side by side</h1>")
    a('<p>Each goal was run by an attentive owner with the printed controls sheet, one without it, and a bounded owner (a glance of 4 things, '
      '4 notes of memory, the sheet as a tool, a coach that quotes it). A bounded owner brackets a person; it does not predict one. Read each '
      'finding by where it fails: <span class="b solid">solid</span> fails even attentive; <span class="b noticing">noticing</span> fails only '
      'bounded, so it depends on noticing or remembering; <span class="b convincing">convincing</span> a bounded owner succeeds.</p>')
    a('<h2>Left out</h2><ul>' + "".join('<li><a href="%s%s">%s</a>: %s</li>' % (VIEW, n, e(n), e(why)) for n, why in ABORTED.items())
      + '</ul><p class=m>The bounded runs are those of the batch begun %s, one a goal.</p>' % e(SINCE[0] or "?"))
    kg = json.load(open(os.path.join(HERE, "known_gaps.json")))["gaps"]
    a('<h2>Known gaps, given as tips</h2><p class=m>Owner ruling, 2026-12-13: a flaw established in a condition is told, as a tip that never '
      'fades, to later runs in that condition whose goal needs it (known_gaps.json). A row given as a tip is left out of the discoverability '
      'measures of that run. Runs before the ruling had none.</p><ul>'
      + "".join("<li><b>%s</b> <span class=m>(%s)</span>: %s</li>" % (e(g["id"]), e(", ".join(dict(CONDS)[c] for c in g["conditions"])), e(g["tip"])) for g in kg)
      + "</ul>")
    # the overview
    a("<h2>Overview</h2><table><tr><th>goal</th>" + "".join("<th>%s</th>" % e(t) for _, t in CONDS) + "<th>reading</th></tr>")
    for goal, g in data.items():
        res = {c: outcome(r) for c, r in g["runs"].items()}
        k, t = reading(res, (g["runs"].get("bounded") or {}).get("m", {}).get("false_failure"))
        a("<tr><td><a href=\"#%s\">%s</a></td>%s<td><span class=\"b %s\">%s</span></td></tr>" % (goal, e(goal), "".join(
            "<td>%s</td>" % (verdict(g["runs"][c]) if c in g["runs"] else "<span class=m>not run</span>") for c, _ in CONDS), k, e(k)))
    a("</table>")
    # what the FM-1 conveys badly: route rows ranked
    rank = []
    for r, by in allrows.items():
        miss = {c: sum(1 for _, st, _ in v if st == "stuck") for c, v in by.items()}
        used = {c: sum(1 for _, st, _ in v if st == "used") for c, v in by.items()}
        score = 3 * miss.get("attentive", 0) + 2 * miss.get("bounded", 0) + miss.get("nomanual", 0)
        if score:
            rank.append((score, r, miss, used, by))
    rank.sort(key=lambda x: (-x[0], x[1]))
    a("<h2>What the FM-1 conveys badly, ranked</h2><p class=m>For each run that failed its goal: the first step of the reference route it never reached, where it got stuck "
      "(later steps, and steps a run skipped on its way to the goal by another route, do not count). Score: 3 stuck with the manual, 2 stuck bounded, "
      "1 stuck without the manual. The reference routes are the walkthrough&#x27;s (static/walkthrough.json): an owner stuck there may have tried another way.</p><ol>")
    qs = []
    for score, r, miss, used, by in rank[:10]:
        sv = static_view(r, analysis, walk, findings)
        res = {c: (False if miss.get(c) else True if used.get(c) else None) for c in ("attentive", "nomanual", "bounded")}
        k, t = reading(res)
        ev = "; ".join("%s: %s" % (dict(CONDS)[c], ", ".join('<a href="%s%s">%s</a> %s' % (VIEW, n, e(goal), st) for goal, st, n in v)) for c, v in by.items())
        agree = ("agrees: %s%s%s" % (e(sv["conveyance"] or "?"), ", the walkthrough fails " + "/".join(sv["fails"]) if sv["fails"] else "",
                                       ", finding " + ", ".join(map(str, sv["findings"])) if sv["findings"] else "")) if sv["bad"] else \
            ("disagrees: the static study rates it %s (walkthrough %s), yet owners missed it" % (e(sv["conveyance"] or "?"), "/".join(sv["fails"]) or "passes"))
        a('<li><b>%s</b> <span class=m>(%s: %s)</span> <span class="b %s">%s</span><br><span class=m>%s</span><br>Static study (<a href="%s">conveyance page</a>): %s</li>'
          % (e(r), e(sv["gesture"]), e(sv["does"]), k, e(t), ev, CONV, agree))
        q, rec = remedy(r, sv)
        same = next((x for x in qs if x[1] == q), None)
        if same:
            same[0].append(r)                       # (one remedy for several rows: asked once, naming them all)
        else:
            qs.append(([r], q, rec))
    a("</ol>")
    # per goal
    a("<h2>Per goal</h2>")
    for goal, g in data.items():
        res = {c: outcome(r) for c, r in g["runs"].items()}
        k, t = reading(res, (g["runs"].get("bounded") or {}).get("m", {}).get("false_failure"))
        cs = [c for c, _ in CONDS if c in g["runs"]]
        a('<div class="g" id="%s"><b>%s</b> <span class="b %s">%s</span><br><span class=m>%s</span><table><tr><th></th>%s</tr>'
          % (goal, e(G.GOALS[goal].get("title", goal)), k, e(t), e(G.GOALS[goal]["text"]), "".join("<th>%s</th>" % e(dict(CONDS)[c]) for c in cs)))

        def row(label, f):
            a("<tr><th>%s</th>%s</tr>" % (e(label), "".join("<td>%s</td>" % f(g["runs"][c]) for c in cs)))
        row("session", lambda r: '<a href="%s%s">%s</a>' % (VIEW, r["name"], e(r["name"][:15])))
        row("reached", lambda r: verdict(r) + ('<br><span class=m>%s; the grader: %s</span>' % (e(r["cut"]), "reached" if r["reached"] else "not reached") if r["cut"] else "")
            + (' <span class=m>(first graded %s)</span>' % ("yes" if r["was"] else "no") if r["was"] is not None and bool(r["was"]) != bool(r["reached"]) else ""))
        row("said", lambda r: e(((r["grade"].get("said") or {}).get("result")) or "?"))
        row("false success / failure", lambda r: '<span class=m>-</span>' if r["cut"] else '<span class=no>false success</span>' if r["m"].get("false_success") else
            '<span class=no>false failure</span>' if r["m"].get("false_failure") else "no")
        row("actions", lambda r: e(r["grade"].get("actions")))
        row("first action right", lambda r: "-" if r["m"].get("first_action_correct") is None else "%d %%" % round(100 * r["m"]["first_action_correct"]))
        row("lostness", lambda r: "-" if (r["m"].get("lostness") or {}).get("L") is None else "%s (%s)" % (r["m"]["lostness"]["L"], r["m"]["lostness"]["verdict"]))
        row("destructive actions", lambda r: ", ".join("%s (%d)" % (x["row"], x["step"]) for x in r["m"].get("destructive", [])) or "0")
        for rr in g["route"]:
            def cell(r, rr=rr):
                st, x = row_state(r["m"], r["reached"], rr)
                if rr in given(r):
                    st = "given as a tip, " + st
                elif r["cut"] and st != "used":
                    st = "avoided" if st == "avoided" else "not reached (cut short)"
                if st == "used":
                    how = x.get("first_shown_how")
                    return '<span class=used>used %d</span><br><span class=m>%s</span>' % (x["first_use_step"], "never shown first" if not how else
                                                                                         "%s actions after %s; shown %d, read %d before" % (x.get("actions_to_use"), how, x["shown_before"], x["read_before"]))
                return '<span class="%s">%s</span>%s' % (st.split()[0], st, ('<br><span class=m>shown %d, read %d</span>' % (x["shown_before"], x["read_before"])) if x else "")
            row("route: " + rr, cell)
        row("manual / coach", lambda r: ("%d manual reads, %d questions" % (r["m"].get("perception", {}).get("manual", 0), r["m"].get("perception", {}).get("ask", 0))
                                         + "".join('<br><span class=m>asked (%s): %s</span>' % (e(q["kind"]), e(q["question"][:120])) for q in r["m"].get("coach", [])))
            if r["m"].get("mode") == "bounded" else ("the whole sheet, read at the start" if (r["sm"].get("manual", True)) else "none"))
        row("forecasts", lambda r: "-" if not r["judge"] else "%s %% hit" % round(100 * (r["judge"].get("hit_rate") or 0)))
        row("judge: kinds", lambda r: ", ".join("%s %d" % kv for kv in sorted(tally(r["judge"], "kind").items(), key=lambda kv: -kv[1])) or '<span class=m>not labelled</span>')
        row("judge: walkthrough", lambda r: ", ".join("%s %d" % kv for kv in sorted(tally(r["judge"], "walkthrough").items())) or '<span class=m>not labelled</span>')
        row("tips given (known gaps)", lambda r: (", ".join(e(t["id"]) for t in r["rj"]["tips"]) or "none") if "tips" in r["rj"]
            else '<span class=m>none (run before the known gaps)</span>')
        row("firmware", lambda r: e(r["rj"]["commit"]) + (" (changed)" if r["rj"].get("firmware_changed") else "") if r["rj"].get("commit")
            else '<span class=m>not recorded: sim/seq-goals as built on %s</span>' % e(r["name"][:8]))
        row("cost", lambda r: "$%.2f" % ((r["sm"].get("owner_cost_usd") or 0) + (r["sm"].get("judge_cost_usd") or 0)))
        a("</table></div>")
    # questions
    a('<form id="f"><h2>Questions</h2><ol>')
    for i, (rs, q, rec) in enumerate(qs, 1):
        a('<li>%s <span class=m>(%s)</span><span class="rec">➡️ %s</span><label><input type="radio" name="q%d" value="yes" checked> yes</label> '
          '<label><input type="radio" name="q%d" value="no"> no</label> <label><input type="radio" name="q%d" value="later"> later</label></li>'
          % (e(q), e(", ".join(rs)), e(rec), i, i, i))
    a('</ol><h2>Notes</h2><textarea name="notes" placeholder="Anything to change or add…"></textarea></form><button id="copy" type="button">Copy my answers</button>')
    a("""<script>document.getElementById('copy').onclick=async()=>{const f=new FormData(document.getElementById('f'));const g={};for(const[k,v]of f){(g[k]=g[k]||[]).push(v)}
const lines=['Bracket 2026-12-13:'];for(let i=1;i<=%d;i++)lines.push('Q'+i+': '+((g['q'+i]||['?'])[0]));
if((g.notes||[''])[0].trim())lines.push('notes: '+g.notes[0].trim());
const t=lines.join('\\n');try{await navigator.clipboard.writeText(t);document.getElementById('copy').textContent='Copied ✓'}catch(e){prompt('Copy this:',t)}};</script></body></html>""" % len(qs))
    return "\n".join(L)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sessions", default=os.path.join(ROOT, "build", "fm1_sim", "sessions"))
    ap.add_argument("--since", default="")
    ap.add_argument("--out", default=os.path.join(MAIN, "build", "design", "triage", "2026-12-13-bracket.html"))
    a = ap.parse_args()
    SINCE[0] = a.since
    os.makedirs(WORK, exist_ok=True)
    data, routes = collect(a.sessions, a.since)
    analysis = load(os.path.join(HERE, "static"), "analysis.json") or {}
    rep = open(os.path.join(HERE, "static", "report.md")).read() if os.path.exists(os.path.join(HERE, "static", "report.md")) else ""
    findings = [(int(m.group(1)), m.group(2)) for m in re.finditer(r"^(\d+)\. (.*)$", rep, re.M)]
    sha = subprocess.run(["git", "-C", ROOT, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    open(a.out, "w").write(page(data, routes, analysis, findings, sha))
    json.dump({g: {c: {"name": r["name"], "reached": r["reached"], "measures": r["grade"].get("measures")} for c, r in d["runs"].items()}
               for g, d in data.items()}, open(os.path.join(WORK, "bracket.json"), "w"), indent=1)
    print(a.out, "goals:", len(data), "bounded:", sum(1 for d in data.values() if "bounded" in d["runs"]))


if __name__ == "__main__":
    main()
