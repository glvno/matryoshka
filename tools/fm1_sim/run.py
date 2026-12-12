#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""One naive-owner session for a goal (goals.py), start to summary: the owner agent (fm1-naive-owner.md) plays the
simulated FM-1 through server.py with Claude Code (`claude -p`), then grade.py checks the goal and a judge agent
(judge.md) scores the forecasts. Everything lands in the session's folder: goal.txt, transcript.jsonl (the owner's
stream, its thinking summarized as text), grade.json, judge.json, judge.txt and summary.json; watch.py shows the session live as it plays.
  tools/fm1_sim/run.py GOAL [--model haiku] [--judge-model sonnet] [--no-judge] [--budget USD] [--timeout MIN]
The owner and the judge run in an empty folder outside the checkout, so neither reads the repository's own notes."""
import argparse, json, os, re, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
SESSIONS = os.path.join(ROOT, "build", "fm1_sim", "sessions")
sys.path.insert(0, HERE)
import goals as G  # noqa: E402

THINKING = {"showThinkingSummaries": True}         # the owner's thinking as text in its transcript (else only a signature)
TOOLS = ["look", "press", "hold", "release", "turn", "play_key", "key_down", "key_up", "wait", "listen", "done"]


def agent_prompt():
    """fm1-naive-owner.md's text, without its header (the header's tools and server are given here)"""
    return re.sub(r"\A---\n.*?\n---\n+", "", open(os.path.join(HERE, "fm1-naive-owner.md")).read(), flags=re.S)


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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("goal", choices=list(G.GOALS))
    ap.add_argument("--model", default="haiku", help="the owner's model (default haiku: the newest Haiku)")
    ap.add_argument("--judge-model", default="sonnet", help="the judge's model (default sonnet)")
    ap.add_argument("--no-judge", action="store_true")
    ap.add_argument("--budget", type=float, default=5.0, help="the owner's spending limit in USD (default 5)")
    ap.add_argument("--timeout", type=float, default=60, help="minutes the owner may take (default 60)")
    a = ap.parse_args()
    goal = G.GOALS[a.goal]
    name = time.strftime("%Y%m%d-%H%M%S") + "-" + a.goal + "-" + re.sub(r"[^A-Za-z0-9.]+", "-", a.model)
    d = os.path.join(SESSIONS, name)
    os.makedirs(d)
    open(os.path.join(d, "goal.txt"), "w").write(goal["text"])
    pre = os.path.join(d, "prefix-in.txt")
    open(pre, "w").write("".join(x + "\n" for x in G.prefix(a.goal)))
    work = tempfile.mkdtemp(prefix="fm1-owner-")
    mcp = {"mcpServers": {"fm1": {"type": "stdio", "command": sys.executable, "args": [os.path.join(HERE, "server.py")],
                                  "env": {"FM1_SIM_SESSION_NAME": name, "FM1_SIM_PREFIX": pre}}}}
    open(os.path.join(work, "mcp.json"), "w").write(json.dumps(mcp))
    agents = {"fm1-naive-owner": {"description": "A new FM-1 owner", "prompt": agent_prompt(), "tools": ["mcp__fm1__" + t for t in TOOLS]}}
    print("session:", d, flush=True)
    t0 = time.time()
    rc, model, res = claude(["--agents", json.dumps(agents), "--agent", "fm1-naive-owner", "--model", a.model, "--tools", "",
                             "--settings", json.dumps(THINKING), "--thinking-display", "summarized",   # (Sonnet needs the flag; Haiku the setting)
                             "--mcp-config", os.path.join(work, "mcp.json"), "--strict-mcp-config",
                             "--allowedTools", ",".join("mcp__fm1__" + t for t in TOOLS), "--max-budget-usd", str(a.budget)],
                            goal["text"], work, os.path.join(d, "transcript.jsonl"), a.timeout * 60)
    owner_s = time.time() - t0
    g = subprocess.run([sys.executable, os.path.join(HERE, "grade.py"), a.goal, d], capture_output=True, text=True)
    open(os.path.join(d, "grade.json"), "w").write(g.stdout)
    grade = json.loads(g.stdout) if g.stdout.strip() else {"reached": None, "error": g.stderr[-2000:]}
    judge, jmodel, jcost = None, None, None
    if not a.no_judge:
        jrc, jmodel, jres = claude(["--model", a.judge_model, "--tools", "Read,Write,Glob", "--allowedTools", "Read,Write,Glob",
                                    "--add-dir", d, "--permission-mode", "acceptEdits", "--strict-mcp-config"],
                                   open(os.path.join(HERE, "judge.md")).read() + "\n\nThe session folder: " + d + "\n", work,
                                   os.path.join(d, "judge-transcript.jsonl"), 3600)
        open(os.path.join(d, "judge.txt"), "w").write(jres.get("result", ""))
        jcost = jres.get("total_cost_usd")
        if os.path.exists(os.path.join(d, "judge.json")):
            judge = json.load(open(os.path.join(d, "judge.json")))
    summary = {"goal": a.goal, "text": goal["text"], "start": goal["start"], "level": goal["level"],
               "model": model or a.model, "owner_settings": THINKING, "judge_model": jmodel, "reached": grade.get("reached"), "seen": grade.get("seen"),
               "actions": grade.get("actions"), "said": grade.get("said"), "owner_note": res.get("result"),
               "owner_turns": res.get("num_turns"), "owner_cost_usd": res.get("total_cost_usd"), "owner_minutes": round(owner_s / 60, 1),
               "owner_exit": rc, "judge_cost_usd": jcost,
               "judge": {k: judge.get(k) for k in ("counts", "hit_rate", "surprises")} if judge else None}
    json.dump(summary, open(os.path.join(d, "summary.json"), "w"), indent=1)
    print(json.dumps({k: summary[k] for k in ("goal", "model", "judge_model", "reached", "actions", "owner_minutes", "owner_cost_usd")}))
    if summary["judge"]:
        print("forecasts:", summary["judge"]["counts"], "hit rate", summary["judge"]["hit_rate"])
        for s in summary["judge"]["surprises"] or []:
            print(" -", s.get("what"), s.get("steps"))


main()
