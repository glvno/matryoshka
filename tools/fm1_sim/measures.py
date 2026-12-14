# SPDX-License-Identifier: GPL-3.0-only
"""How well the FM-1 conveyed its controls in one naive-owner session (grade.py writes measures.json with it; watch.py
shows it). Every measure is computed from what the firmware did and drew, not from the owner's words:

- rows: each action tagged with the row of the controls table (web/src/controls.ts) it triggered, judged by the row's
  own effect (fm1_sim STATE.json "rows", firmware/test/controls_effect.h: the check panel_test.c makes of every row).
- exposure: for each row the owner used, when it was first shown to them and how (glanced, looked, read on the
  screen, read in the manual, quoted by the coach; in an attentive session every line of every screen it saw, and the
  whole manual at the start), how many actions later they first used it, and how often it was shown or read before.
  A line shows a row when it holds one of the row's hint words, or its gesture's controls and what it does.
- sub-goals: the reference route's steps (tools/fm1_sim/static/walkthrough.json, SimStatic's): for each, whether the
  owner's first action towards it (the first after the last one reached; one never reached is skipped, the first of a run of them marked stuck) was the right row (Bailey & Wolfson's
  first action, MeasuringU's replications).
- false success (the owner said reached, the grader says not), destructive fallback (actions whose row destroys
  work), and lostness (Smith 1996: N unique screens, S screens in all, R the route's unique screens;
  L = sqrt((N/S - 1)^2 + (R/N - 1)^2), below 0.4 not lost, above 0.5 lost) as secondary measures.
  tools/fm1_sim/measures.py GOAL SESSION_DIR   (normally grade.py runs it)"""
import json, math, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
CONV = os.path.join(HERE, "static", "conveyance.json")
ROUTES = os.path.join(HERE, "static", "walkthrough.json")
PHYSICAL = ("press", "hold", "release", "turn", "play_key", "key_down", "key_up", "play_along", "wait", "listen")
DESTRUCTIVE = {"clear", "clear_all", "delete_entry", "live_erase_notes", "back_clear", "run_row"}   # (row effects that destroy work)


def _n(t):
    return " " + re.sub(r"[^a-z0-9+#/-]+", " ", str(t).lower().replace("*", "")).strip() + " "


def _controls(gesture_text):
    """The controls a gesture names: its capitalised words (HOME, PRESET, OCT-) and 'black key' / 'white key' / 'keys'"""
    caps = re.findall(r"\b[A-Z][A-Z0-9]+[-+]?|\bK[1-4]\b", gesture_text)
    low = [w for w in ("black key", "white key", "keys") if w in gesture_text.lower()]
    return [_n(c) for c in caps] + [_n(w) for w in low]


class Rows:
    """The controls table's rows and the words that show each: hint items, and gesture + what it does"""

    def __init__(self, conv=None):
        c = conv or (json.load(open(CONV)) if os.path.exists(CONV) else {"rows": [], "hints": [], "hintRows": []})
        self.rows = {r["id"]: r for r in c["rows"]}
        self.hint = []                              # (words, row ids)
        for h in c.get("hints", []):
            for it in h["items"]:
                if len(_n(it["text"])) > 4:
                    self.hint.append((_n(it["text"]), it["rows"]))
        for h in c.get("hintRows", []):
            if h.get("text") and len(_n(h["text"])) > 4:
                self.hint.append((_n(h["text"]), [h["id"]]))
        self.pair = []                              # (controls, does variants, row id)
        for r in c["rows"]:
            does = {_n(d) for d in [r.get("does", "")] + list((r.get("doesIn") or {}).values()) if d and len(_n(d)) > 4}
            ctl = _controls(r.get("gestureText", ""))
            if does and ctl:
                self.pair.append((ctl, does, r["id"]))

    def shown(self, text):
        """The rows a line of text shows"""
        t = _n(text)
        out = set()
        for w, ids in self.hint:
            if w in t:
                out |= set(ids)
        for ctl, does, rid in self.pair:
            if all(c in t for c in ctl) and any(d in t for d in does):
                out.add(rid)
        return out

    def effect(self, rid):
        return (self.rows.get(rid) or {}).get("effect")


def steps_lines(log, n0):
    """Each logged step's lines in actions.txt [first, last] (None: it added none): from the log, or for a session
    logged before steps named them, from the tools' own lines (server.lines_for)"""
    sys.path.insert(0, HERE)
    import server as S
    out, nxt = {}, n0 + 1
    for e in log:
        if "lines" in e:
            out[e["step"]] = e["lines"]
            if e["lines"]:
                nxt = e["lines"][1] + 1
            continue
        if e["tool"] in PHYSICAL and e.get("sim_rc") != 3:
            k = len(S.lines_for(e["tool"], e["args"], 0))
            out[e["step"]] = [nxt, nxt + k - 1]
            nxt += k
        else:
            out[e["step"]] = None
    return out


def drawn_lines(d, e):
    """The lines of the screens a step left (right after and settled), from its drawn files"""
    sys.path.insert(0, HERE)
    import perceive as P
    out = []
    for k in ("drawn", "drawn_settled"):
        f = e.get(k)
        if f and os.path.exists(os.path.join(d, f)):
            out += [ln["s"] for ln in P.lines(json.load(open(os.path.join(d, f))))]
    return out


def ensure_drawn(d, log, lines, sim):
    """An older session's steps get the drawn files they lack: each step's actions replayed with FM1_SIM_DRAWN"""
    for e in log:
        if e.get("drawn") is not None or "drawn" in e:
            continue
        ln = e.get("lines")
        upto = ln[1] if ln else None
        if upto is None:                            # (a look, the start, done: the screen of the lines so far)
            upto = e.get("_upto", 0)
        f = "drawn-%03d.json" % e["step"]
        if not os.path.exists(os.path.join(d, f)):
            a = os.path.join(d, "measures-actions.txt")
            open(a, "w").write("".join(x + "\n" for x in lines[:upto]))
            subprocess.run([sim, a, os.path.join(d, "measures.ppm"), os.path.join(d, "measures-state.json"), os.path.join(d, "measures-heard.txt"),
                            os.path.join(d, "measures-settled.ppm")], env=dict(os.environ, FM1_SIM_DRAWN=os.path.join(d, f),
                                                                                 FM1_SIM_DRAWN_SETTLED=os.path.join(d, f.replace(".json", "-settled.json"))),
                           capture_output=True)
        e["drawn"] = f
        e["drawn_settled"] = f.replace(".json", "-settled.json")


def lostness(n_unique, total, r):
    if not total or not n_unique:
        return None
    return round(math.sqrt((n_unique / total - 1) ** 2 + (r / n_unique - 1) ** 2), 3)


def compute(goal, d, st, grade, replay=None, sim=None, manual_text=None, rows=None, routes=None):
    """measures.json's content for session d: st the final replay's state (with "rows" and "screens"), grade the
    grader's verdict, replay(lines) -> state (for the route's screens), manual_text the manual an attentive owner had in
    its prompt (None: none, or a bounded owner's tool)"""
    R = rows or Rows()
    log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))]
    lines = [ln for ln in open(os.path.join(d, "actions.txt")).read().splitlines() if ln.strip()]
    pre = os.path.join(d, "prefix.txt")
    n0 = len([ln for ln in open(pre).read().splitlines() if ln.strip()]) if os.path.exists(pre) else 0
    bounded = any(e.get("mode") == "bounded" for e in log)
    rj = os.path.join(d, "run.json")
    given = {t["row"] for t in (json.load(open(rj)) if os.path.exists(rj) else {}).get("tips") or [] if t.get("row")}   # (rows the run
    #     was told as known gaps, gaps.py: left out of exposure to use and first action right)
    sl = steps_lines(log, n0)
    upto = n0
    for e in log:
        e["lines"] = sl.get(e["step"])
        if e["lines"]:
            upto = e["lines"][1]
        e["_upto"] = upto
    if not bounded and sim:
        ensure_drawn(d, log, lines, sim)
    by_line = {}
    for ln, rid in st.get("rows", []):
        by_line.setdefault(ln, []).append(rid)
    acts, shows = [], []                          # (step, rows) of physical actions; (step, how, rows) of showings
    if manual_text and not bounded:
        shows.append((0, "manual", set().union(*[R.shown(t) for t in manual_text.splitlines()] or [set()])))
    for e in log:
        rs = sorted({r for i in range(e["lines"][0], e["lines"][1] + 1) for r in by_line.get(i, [])}) if e["lines"] else []
        e["rows"] = rs
        if e["tool"] in PHYSICAL and not e.get("refused"):
            acts.append((e["step"], rs))
        if bounded:
            for s in e.get("seen") or []:
                shown = set().union(*[R.shown(t) for t in s["texts"]] or [set()])
                if shown:
                    shows.append((e["step"], s["how"], shown))
        else:
            shown = set().union(*[R.shown(t) for t in drawn_lines(d, e)] or [set()])
            if shown:
                shows.append((e["step"], "screen", shown))
    # a gesture begun with a held button or key (hold, key_down) and finished by the action that triggered the row: its
    # first part counts as an action towards that row too (for the first action's measure)
    part = {}
    phys = [e for e in log if e["tool"] in PHYSICAL and not e.get("refused")]
    for i, e in enumerate(phys):
        j = i - 1
        while e["rows"] and j >= 0 and phys[j]["tool"] in ("hold", "key_down") and not phys[j]["rows"]:
            part.setdefault(phys[j]["step"], set()).update(e["rows"])
            j -= 1
    toward = [(s, sorted(set(rs) | part.get(s, set()))) for s, rs in acts]
    act_steps = [s for s, _ in acts]
    first_use = {}
    for s, rs in acts:
        for r in rs:
            first_use.setdefault(r, s)
    route = (routes if routes is not None else (json.load(open(ROUTES)) if os.path.exists(ROUTES) else {})).get(goal)
    route_rows = [x["ctl"] for x in (route or {}).get("steps", []) if x.get("ctl")]
    exposure = []
    for r in sorted(set(first_use) | set(route_rows), key=lambda r: (first_use.get(r, 1 << 30), r)):
        u = first_use.get(r)
        sh = [(s, how) for s, how, rs in shows if r in rs and (u is None or s < u)]
        first = sh[0] if sh else None
        exposure.append({"row": r, "on_route": r in route_rows, "first_use_step": u, "given": r in given,
                         "first_shown_step": first and first[0], "first_shown_how": first and first[1],
                         "actions_to_use": (sum(1 for s in act_steps if first[0] < s <= u) if first and u else None),
                         "shown_before": sum(1 for _, how in sh if how in ("glanced", "looked", "screen")),
                         "read_before": sum(1 for _, how in sh if how in ("read", "manual", "coach"))})
    # sub-goals: the route's steps, a run of the same row one sub-goal
    subs = []
    for x in route_rows:
        if not subs or subs[-1] != x:
            subs.append(x)
    sub_out, since, stuck = [], 0, False        # (a sub-goal never reached is skipped: the next is looked for from the same point,
    for r in subs:                              # as an owner may take another way; of a run of them only the first counts as stuck)
        first = next(((s, rs) for s, rs in toward if s > since), None)
        reached = next((s for s, rs in acts if s > since and r in rs), None)
        ok = bool(first and r in first[1]) if (reached or not stuck) else None
        sub_out.append({"row": r, "first_action_step": first and first[0] if ok is not None else None, "first_action_rows": first and first[1] if ok is not None else None,
                        "first_action_correct": ok, "reached_step": reached, "stuck": reached is None and not stuck, "given": r in given})
        stuck = reached is None
        if reached:
            since = reached
    done = json.load(open(os.path.join(d, "done.json"))) if os.path.exists(os.path.join(d, "done.json")) else {}
    said = done.get("result")
    destructive = [{"step": s, "row": r} for s, rs in acts for r in rs if R.effect(r) in DESTRUCTIVE]
    # lostness: the screens the owner went through, and the route's
    scr = st.get("screens", [])
    mine = [k for ln, k in scr if ln > n0]
    before = [k for ln, k in scr if ln <= n0]
    seq = before[-1:] + mine
    rr = None
    if route and replay:
        ra = [a for x in route["steps"] for a in x["acts"]]
        rs_ = replay(lines[:n0] + ra).get("screens", [])
        rseq = [k for ln, k in rs_ if ln <= n0][-1:] + [k for ln, k in rs_ if ln > n0]
        rr = len(set(rseq))
    lost = {"S": len(seq), "N": len(set(seq)), "R": rr, "L": lostness(len(set(seq)), len(seq), rr) if rr else None}
    lost["verdict"] = None if lost["L"] is None else "not lost" if lost["L"] < .4 else "lost" if lost["L"] > .5 else "between"
    perc = {k: sum(1 for e in log if e["tool"] == k) for k in ("look", "read", "manual", "ask")}
    perc["glances"] = sum(1 for e in log if e.get("glance") is not None)
    return {
        "goal": goal, "mode": "bounded" if bounded else "attentive", "reached": grade.get("reached"), "said": said,
        "false_success": said == "reached" and not grade.get("reached"),
        "false_failure": said == "gave_up" and bool(grade.get("reached")),
        "actions": [{"step": e["step"], "tool": e["tool"], "rows": e["rows"]} for e in log if e["tool"] not in ("start",)],
        "exposure": exposure,
        "route_rows_never_shown": [x["row"] for x in exposure if x["on_route"] and x["first_shown_step"] is None and x["first_use_step"] is None],
        "subgoals": sub_out,
        "first_action_correct": (sum(bool(x["first_action_correct"]) for x in tried) / len(tried))
        if (tried := [x for x in sub_out if x["first_action_step"] and not x["given"]]) else None,
        "given": sorted(given),
        "destructive": destructive, "lostness": lost, "perception": perc,
        "coach": [{"step": e["step"], "question": e["coach"]["question"], "kind": e["coach"]["kind"], "quotes": len(e["coach"].get("lines", e["coach"]["quotes"]))}
                  for e in log if e.get("coach")],
        "params": json.load(open(os.path.join(d, "bounded-params.json"))) if os.path.exists(os.path.join(d, "bounded-params.json")) else None,
    }


def summary(m):
    """The few numbers grade.json and the session list show (the discoverability ones without the rows the run was
    given as tips)"""
    used = [x for x in m["exposure"] if x["first_use_step"] and not x.get("given")]
    timed = sorted(x["actions_to_use"] for x in used if x["actions_to_use"] is not None)
    return {"mode": m["mode"], "false_success": m["false_success"], "false_failure": m["false_failure"], "first_action_correct": m["first_action_correct"],
            "subgoals_reached": sum(1 for x in m["subgoals"] if x["reached_step"]), "subgoals": len(m["subgoals"]),
            "rows_used": len(used), "used_unshown": sum(1 for x in used if x["first_shown_step"] is None),
            "median_actions_to_use": timed[len(timed) // 2] if timed else None, "given": m.get("given", []),
            "destructive": len(m["destructive"]), "lostness": m["lostness"]["L"], "coach_questions": len(m["coach"]), "perception": m["perception"]}
