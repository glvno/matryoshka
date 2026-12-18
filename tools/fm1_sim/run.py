#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""One naive-owner session for a goal (goals.py), start to summary: the owner agent (fm1-naive-owner.md) plays the
simulated FM-1 through server.py with Claude Code (`claude -p`), then grade.py checks the goal and a judge agent
(judge.md) scores the forecasts. Everything lands in the session's folder: goal.txt, transcript.jsonl (the owner's
stream, its thinking summarized as text), grade.json, judge.json, judge.txt and summary.json; watch.py shows the session live as it plays.
  tools/fm1_sim/run.py GOAL [--model haiku] [--judge-model sonnet] [--no-judge] [--no-manual] [--budget USD] [--timeout MIN]
  tools/fm1_sim/run.py --rejudge SESSION_DIR... [--judge-model sonnet]   a finished session graded and judged again
The owner and the judge run in an empty folder outside the checkout, so neither reads the repository's own notes."""
import argparse, json, os, re, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
SESSIONS = os.path.join(ROOT, "build", "fm1_sim", "sessions")
sys.path.insert(0, HERE)
import goals as G  # noqa: E402
import bounded as B  # noqa: E402
import gaps  # noqa: E402

THINKING = {"showThinkingSummaries": True}         # the owner's thinking as text in its transcript (else only a signature)
TOOLS = ["look", "press", "hold", "release", "turn", "play_key", "key_down", "key_up", "play_along", "wait", "listen", "done"]
STEP_MINUTES = 3        # a bounded session's clock: --max-steps (actions) times this (an action is about 2 turns, a turn about 35 s)
STEP_USD = 0.10         # ... and its budget (a turn, Sonnet and its note, costs about $0.038)


def agent_prompt(manual=True, mode="attentive", tips=()):
    """fm1-naive-owner.md's text, without its header (the header's tools and server are given here), its parts for the
    mode (attentive or bounded), and the known gaps' tips the run gets (gaps.py: in the instructions, so they never fade,
    for the bounded owner too: they are outside its notebook); the attentive owner has the printed controls sheet at its
    end, the bounded owner as a tool (bounded.py); without it (manual False: the self-teaching test, D-134) the owner has none"""
    t = re.sub(r"\A---\n.*?\n---\n+", "", open(os.path.join(HERE, "fm1-naive-owner.md")).read(), flags=re.S)
    other = "bounded" if mode == "attentive" else "attentive"
    t = re.sub(r"<!-- %s -->.*?<!-- /%s -->\n?" % (other, other), "", t, flags=re.S)
    t = re.sub(r"<!-- /?%s -->" % mode, "", t)
    t += ("\n\n" + gaps.told(tips)) if tips else ""
    if not manual:
        return re.sub(r"<!-- manual -->.*?<!-- /manual -->", "You have no manual.", t, flags=re.S)
    t = re.sub(r"<!-- /?manual -->", "", t)
    return t + "\n\n---\n\n" + open(G.manual_path()).read() if mode == "attentive" else t   # (the goal's layout's sheet: build.sh)


def claude(args, prompt, cwd, out_path, timeout):
    """claude -p, its stream (stream-json) into out_path; the result message and the model it ran on"""
    with open(out_path, "w") as out:
        p = subprocess.run(["claude", "-p", prompt, "--output-format", "stream-json", "--verbose", "--no-session-persistence",
                            "--setting-sources", "project"] + args, cwd=cwd, stdout=out, stderr=subprocess.STDOUT, timeout=timeout)
    model, result = None, {}
    for ln in open(out_path):
        try:
            m = json.loads(ln)
        except ValueError:
            continue
        if m.get("type") == "system" and m.get("subtype") == "init":
            model = m.get("model")
        if m.get("type") == "result":
            result = m
    return p.returncode, model, result


def forecasts(d):
    """forecasts.jsonl for the judge: each forecast with the screens it is judged against named in full (the one before it,
    the one after, the settled one), so no image is found by counting steps"""
    before = None
    with open(os.path.join(d, "forecasts.jsonl"), "w") as out:
        for ln in open(os.path.join(d, "log.jsonl")):
            e = json.loads(ln)
            full = lambda f: os.path.join(d, f) if f else None
            if "expect" in e["args"]:
                out.write(json.dumps({"step": e["step"], "tool": e["tool"], "args": {k: v for k, v in e["args"].items() if k != "expect"},
                                      "expect": e["args"]["expect"], "before": before, "screen": full(e["screen"]),
                                      "settled": full(e.get("settled")), "heard": e.get("heard", ""),
                                      "lights": e.get("lights", ""), "around": e.get("around", ""), "hands": e.get("hands", ""),
                                      **({"glance": [x["s"] for x in e["glance"]]} if e.get("glance") is not None else {})}) + "\n")
            before = full(e.get("settled") or e["screen"])


def grade_and_judge(goal, d, judge_model, work):
    """grade.py's verdict, then (unless judge_model is None) the judge's (judge.json) on forecasts.jsonl"""
    g = subprocess.run([sys.executable, os.path.join(HERE, "grade.py"), goal, d], capture_output=True, text=True)
    open(os.path.join(d, "grade.json"), "w").write(g.stdout)
    grade = json.loads(g.stdout) if g.stdout.strip() else {"reached": None, "error": g.stderr[-2000:]}
    judge, jmodel, jcost = None, None, None
    if judge_model:
        forecasts(d)
        if os.path.exists(os.path.join(d, "judge.json")):
            os.replace(os.path.join(d, "judge.json"), os.path.join(d, "judge-before.json"))
        jrc, jmodel, jres = claude(["--model", judge_model, "--tools", "Read,Write,Glob", "--allowedTools", "Read,Write,Glob",
                                    "--add-dir", d, "--permission-mode", "acceptEdits", "--strict-mcp-config"],
                                   open(os.path.join(HERE, "judge.md")).read() + "\n\nThe session folder: " + d + "\n", work,
                                   os.path.join(d, "judge-transcript.jsonl"), 3600)
        open(os.path.join(d, "judge.txt"), "w").write(jres.get("result", ""))
        jcost = jres.get("total_cost_usd")
        if os.path.exists(os.path.join(d, "judge.json")):
            judge = json.load(open(os.path.join(d, "judge.json")))
    return grade, judge, jmodel, jcost


def judged(judge):
    """The judge's verdict for summary.json: its counts, hit rate and surprises, and how its misses and partials spread
    over Grossman's kinds and the walkthrough's questions"""
    if not judge:
        return None
    tally = lambda k: {v: sum(1 for x in judge.get("steps") or [] if x.get(k) == v) for v in sorted({x.get(k) for x in judge.get("steps") or [] if x.get(k)})}
    return dict({k: judge.get(k) for k in ("counts", "hit_rate", "surprises")}, kinds=tally("kind"), walkthrough=tally("walkthrough"))


def rejudge(d, judge_model):
    """A finished session graded and judged again (run.py --rejudge DIR): its summary.json keeps the owner's part"""
    sp = os.path.join(d, "summary.json")
    sm = json.load(open(sp)) if os.path.exists(sp) else {}
    rj = os.path.join(d, "run.json")                # (a session whose summary never got written: what run.json says of it)
    for k, v in (json.load(open(rj)) if os.path.exists(rj) else {}).items():
        sm.setdefault(k, v)
    goal = sm.get("goal") or os.path.basename(d.rstrip("/")).split("-")[2]
    grade, judge, jmodel, jcost = grade_and_judge(goal, d, judge_model, tempfile.mkdtemp(prefix="fm1-judge-"))
    sm.update(goal=goal, reached=grade.get("reached"), seen=grade.get("seen"), actions=grade.get("actions"), judge_model=jmodel,
              judge_cost_usd=jcost, judge=judged(judge), measures=grade.get("measures"), rejudged=time.strftime("%Y-%m-%d %H:%M"))
    json.dump(sm, open(sp, "w"), indent=1)
    print(json.dumps({"session": os.path.basename(d), "reached": sm["reached"], "judge": sm["judge"] and sm["judge"]["counts"],
                      "hit_rate": sm["judge"] and sm["judge"]["hit_rate"]}))


def main():
    ap = argparse.ArgumentParser()
    if "--rejudge" in sys.argv:                     # run.py --rejudge DIR [DIR...] [--judge-model M]
        jm = sys.argv[sys.argv.index("--judge-model") + 1] if "--judge-model" in sys.argv else "sonnet"
        for d in sys.argv[sys.argv.index("--rejudge") + 1:]:
            if d.startswith("--"):
                break
            rejudge(os.path.abspath(d), jm)
        return
    ap.add_argument("goal", choices=list(G.GOALS))
    ap.add_argument("--model", default="haiku", help="the owner's model (default haiku: the newest Haiku)")
    ap.add_argument("--judge-model", default="sonnet", help="the judge's model (default sonnet)")
    ap.add_argument("--no-judge", action="store_true")
    ap.add_argument("--budget", type=float, default=None, help="the owner's spending limit in USD (default: attentive 5; bounded "
                    "--max-steps times %g, so the steps govern)" % STEP_USD)
    ap.add_argument("--timeout", type=float, default=None, help="minutes the owner may take (default: attentive 60; bounded --max-steps "
                    "times %g, a safety net: the steps govern)" % STEP_MINUTES)
    ap.add_argument("--no-manual", action="store_true", help="no printed controls sheet: the self-teaching test (D-134)")
    ap.add_argument("--no-tips", action="store_true", help="no tips from known_gaps.json (gaps.py), even where a gap applies")
    ap.add_argument("--coach", action="store_true", help="attentive: the ask tool too (a coach answering from the manual alone)")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--attentive", dest="bounded", action="store_false", help="the owner sees every screen whole and keeps its "
                      "transcript (the default)")
    mode.add_argument("--bounded", dest="bounded", action="store_true", help="the bounded owner (bounded.py): glances, a notebook "
                      "of C notes, the manual as a tool")
    ap.set_defaults(bounded=False)                  # (two actions share the dest: the first one's default, True, would win)
    for k, v in B.DEFAULTS.items():
        ap.add_argument("--" + k.replace("_", "-"), type=type(v), default=v, help="bounded: %s (default %s)" % (k, v))
    ap.add_argument("--encode-model", default="haiku", help="bounded: the notebook's encoding and the coach's model (default haiku)")
    ap.add_argument("--max-steps", type=int, default=150, help="bounded: the owner's actions on the FM-1 at most, as grade.py counts them "
                    "(default 150: the attentive runs took up to 136); its turns at most %d times that" % B.TURNS_PER_ACTION)
    a = ap.parse_args()
    goal = G.GOALS[a.goal]
    G.use_layout(a.goal)                            # (the server, the simulator, the grader and the manual: the goal's layout)
    name = time.strftime("%Y%m%d-%H%M%S") + "-" + a.goal + "-" + re.sub(r"[^A-Za-z0-9.]+", "-", a.model)
    d = os.path.join(SESSIONS, name)
    os.makedirs(d)
    open(os.path.join(d, "goal.txt"), "w").write(goal["text"])
    pre = os.path.join(d, "prefix-in.txt")
    open(pre, "w").write("".join(x + "\n" for x in G.prefix(a.goal)))
    params = {k: getattr(a, k) for k in B.DEFAULTS}
    a.tips = [] if a.no_tips else gaps.tips(a.goal, gaps.condition(a.bounded, not a.no_manual))   # (known_gaps.json: given, never relearnt)
    git = lambda *x: subprocess.run(["git", "-C", ROOT] + list(x), capture_output=True, text=True).stdout.strip()
    json.dump({"goal": a.goal, "layout": G.layout(a.goal), "mode": "bounded" if a.bounded else "attentive", "manual": not a.no_manual, "model": a.model,
               "coach": a.coach, "params": params if a.bounded else None, "tips": a.tips,
               "commit": git("rev-parse", "--short", "HEAD"),           # (the checkout the run's simulator was built from)
               "firmware_changed": bool(git("status", "--porcelain", "firmware"))}, open(os.path.join(d, "run.json"), "w"), indent=1)
    if a.bounded:
        json.dump(params, open(os.path.join(d, "bounded-params.json"), "w"), indent=1)
        return bounded_session(a, goal, name, d, pre, params)
    work = tempfile.mkdtemp(prefix="fm1-owner-")
    tools = TOOLS + (["ask"] if a.coach and not a.no_manual else [])
    mcp = {"mcpServers": {"fm1": {"type": "stdio", "command": sys.executable, "args": [os.path.join(HERE, "server.py")],
                                  "env": {"FM1_SIM_SESSION_NAME": name, "FM1_SIM_PREFIX": pre, "FM1_SIM_COACH": "1" if "ask" in tools else "0",
                                          "FM1_SIM_COACH_MODEL": a.encode_model}}}}
    open(os.path.join(work, "mcp.json"), "w").write(json.dumps(mcp))
    agents = {"fm1-naive-owner": {"description": "A new FM-1 owner", "prompt": agent_prompt(not a.no_manual, "attentive", a.tips),
                                  "tools": ["mcp__fm1__" + t for t in tools]}}
    print("session:", d, flush=True)
    t0 = time.time()
    rc, model, res = claude(["--agents", json.dumps(agents), "--agent", "fm1-naive-owner", "--model", a.model, "--tools", "",
                             "--settings", json.dumps(THINKING), "--thinking-display", "summarized",   # (Sonnet needs the flag; Haiku the setting)
                             "--mcp-config", os.path.join(work, "mcp.json"), "--strict-mcp-config",
                             "--allowedTools", ",".join("mcp__fm1__" + t for t in tools), "--max-budget-usd", str(a.budget or 5.0)],
                            goal["text"], work, os.path.join(d, "transcript.jsonl"), (a.timeout or 60) * 60)
    owner_s = time.time() - t0
    grade, judge, jmodel, jcost = grade_and_judge(a.goal, d, None if a.no_judge else a.judge_model, work)
    summarize(a, goal, d, model or a.model, grade, judge, jmodel, jcost, res.get("result"), res.get("num_turns"), res.get("total_cost_usd"),
              owner_s, rc)


def summarize(a, goal, d, model, grade, judge, jmodel, jcost, note, turns, cost, owner_s, rc):
    """summary.json, and the run's line on the terminal"""
    summary = {"goal": a.goal, "text": goal["text"], "start": goal["start"], "level": goal["level"],
               "mode": "bounded" if a.bounded else "attentive", "params": {k: getattr(a, k) for k in B.DEFAULTS} if a.bounded else None,
               "model": model, "owner_settings": THINKING, "manual": not a.no_manual, "judge_model": jmodel, "reached": grade.get("reached"), "seen": grade.get("seen"),
               "actions": grade.get("actions"), "said": grade.get("said"), "owner_note": note,
               "owner_turns": turns, "owner_cost_usd": cost, "owner_minutes": round(owner_s / 60, 1), "measures": grade.get("measures"),
               "owner_exit": rc, "judge_cost_usd": jcost,
               "judge": judged(judge), "tips": a.tips}
    json.dump(summary, open(os.path.join(d, "summary.json"), "w"), indent=1)
    print(json.dumps({k: summary[k] for k in ("goal", "model", "judge_model", "reached", "actions", "owner_minutes", "owner_cost_usd")}))
    if summary["judge"]:
        print("forecasts:", summary["judge"]["counts"], "hit rate", summary["judge"]["hit_rate"])
        for s in summary["judge"]["surprises"] or []:
            print(" -", s.get("what"), s.get("steps"))


def bounded_session(a, goal, name, d, pre, params):
    """A bounded owner's session (bounded.py) on this process's own copy of the simulated FM-1, then grade, judge, sum up"""
    os.environ.update(FM1_SIM_SESSION_NAME=name, FM1_SIM_PREFIX=pre)
    calls = []
    owner = B.model_call(a.model, calls)
    enc = B.model_call(a.encode_model, calls, thinking=False)

    def on_step(rec, o):
        with open(os.path.join(d, "calls.jsonl"), "a") as f:
            for c in calls:
                f.write(json.dumps(c) + "\n")
        calls.clear()
        print("step %d %s %s  notes %d  $%.3f" % (rec["step"], rec["tool"], json.dumps({k: v for k, v in rec["args"].items() if k != "expect"})[:80],
                                                len(o.nb.notes), o.cost), flush=True)
    print("session:", d, flush=True)
    t0 = time.time()
    cost = B.run(goal["text"], owner, enc, enc, agent_prompt(not a.no_manual, "bounded", a.tips), params, not a.no_manual, a.max_steps,
                 a.budget or a.max_steps * STEP_USD, on_step,
                 t0 + (a.timeout or a.max_steps * STEP_MINUTES) * 60)   # (the steps govern; the clock is a safety net of hours)
    owner_s = time.time() - t0
    grade, judge, jmodel, jcost = grade_and_judge(a.goal, d, None if a.no_judge else a.judge_model, tempfile.mkdtemp(prefix="fm1-judge-"))
    summarize(a, goal, d, a.model, grade, judge, jmodel, jcost, None, None, cost, owner_s, 0)


if __name__ == "__main__":
    main()
