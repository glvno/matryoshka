#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Task series: one owner, one continuous session, a list of tasks given one at a time (server.py's task mode), so what it
learns on one task carries to the next. The study of 2026-12-20 (build/design/triage/sim-order/): two sets of six
matching tasks, one on the drum grid (909 KIT), one on the piano roll (MONOLITH D), in both orders, to see how learning
one step page changes what an owner expects of the other.

  series.py run ORDER [--n N] [--model M] [--judge-model M]   ORDER: drums-roll or roll-drums; N sessions side by side
  series.py grade RUN_DIR [--judge-model M]                   grade (and judge) a finished run again
  series.py report OUT_DIR RUN_DIR...                         the results page

Each task starts from a fixed state a helper sets up (a prefix of actions; the owner is told), so a failed task never
spoils the next. Each task's segment is checked from the state after every action (state-NNN.json): done or not at the
end, and the actions it took to be done first. A judge (Sonnet) labels the owner's attempts from a text log of each
action, its forecast, its reasoning and the screen's texts, by the rubric below."""
import argparse, concurrent.futures as cf, html, json, os, re, statistics, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run as R  # noqa: E402
import server as S  # noqa: E402

SESSIONS = R.SESSIONS
CAP = 25                                            # a task's actions on the FM-1 at most (looks are free)
PHYSICAL = ("press", "hold", "release", "turn", "play_key", "key_down", "key_up", "play_along", "wait", "listen")


def tap(name):
    k = S.key_of(name, 0)
    return ["keydown %d" % k, "keyup %d" % k]


# ---- the FM-1 each task starts on
DRUM_BASE = ["press HOME", "down ENV", "turn PRESET 17", "up ENV", "wait 1500", "press SEQ", "wait 1500"]   # 909 KIT, its empty grid
DRUM_FOUR = DRUM_BASE + [a for s in (1, 5, 9, 13) for a in tap("white %d" % s)] + ["wait 1000"]     # the kick on 1, 5, 9, 13
ROLL_BASE = ["press HOME", "press SEQ", "wait 1500"]                                                # MONOLITH D, its empty roll
ROLL_FOUR = (ROLL_BASE + ["press REC"] + [a for n in ("C4", "D#4", "G4", "C5") for a in tap(n) + ["press LFO"] * 3][:-3]
             + ["press REC", "wait 1000"])                                                          # C4 Eb4 G4 C5 on 1, 5, 9, 13
REF = {"drums": {1: 53, 5: 53, 9: 53, 13: 53}, "roll": {1: 60, 5: 63, 9: 67, 13: 72}}

SOUND = {"drums": "its 909 KIT drum sound", "roll": "its synth sound MONOLITH D"}
GRID = {"drums": "drum grid", "roll": "piano roll"}
FOUR = {"drums": "a kick drum on steps 1, 5, 9 and 13", "roll": "the notes C4, E-flat 4, G4 and C5 on steps 1, 5, 9 and 13"}
HIT = {"drums": "kick", "roll": "note"}


def tasks(page):
    """The six tasks of a page (drums or roll): name, text, prefix, cap"""
    base, four = (DRUM_BASE, DRUM_FOUR) if page == "drums" else (ROLL_BASE, ROLL_FOUR)
    now = "The FM-1 has %s loaded, with the sequencer's %s showing, stopped, holding %s. " % (SOUND[page], GRID[page], FOUR[page])
    h = HIT[page]
    enter = ("Put a kick drum on each of the four beats of the bar: steps 1, 5, 9 and 13 of the 16." if page == "drums" else
             "Put four notes on the four beats of the bar: C4 on step 1, E-flat 4 on step 5, G4 on step 9 and C5 on step 13 (of the 16).")
    t = [("enter", "The FM-1 has %s loaded, with the sequencer's %s showing, empty and stopped. %s" % (SOUND[page], GRID[page], enter), base),
         ("velocity", now + "Make the %s on step 9 (beat 3) clearly softer than the other three, leaving everything else as it is." % h, four),
         ("remove", now + "Take the %s off step 5 (beat 2), leaving the other three as they are." % h, four),
         ("ratchet", now + "Make the %s on step 13 (beat 4) a quick roll: two or more fast repeats inside that one step (a ratchet), "
                           "leaving the rest as it is." % h, four),
         ("patterns", now + "Make a second pattern that is different from this one, keeping this one as it is. Then start the music "
                            "and, while it plays, switch to the second pattern and back to the first. Leave it playing.", four),
         ("clear", now + "Empty this pattern completely, so it holds no %ss at all." % h, four)]
    return [{"name": "%s-%s" % (page, n), "page": page, "task": n, "text": x, "prefix": p, "cap": CAP} for n, x, p in t]


INTRO = ("You have just got an FM-1 synthesizer with Matryoshka on it. A friend is showing you around: they give you twelve "
         "small tasks, one at a time, on two of its sounds. Work on each task until it is done or you give up on it, then call "
         "task_done: your friend then sets the FM-1 up for the next task and tells you what it is. Each task allows about %d "
         "actions on the FM-1 (looking is free). When the last task is over, call done.\n\n" % CAP)


# ---- checks: the state (state.json) after each action
def track(st):
    return st["tracks"][0] if st.get("tracks") else None


def notes(st, pat="1"):
    """{step (1..): [(note, velocity, ratchet), ...]} of the track's pattern"""
    t = track(st)
    out = {}
    for n in ((t or {}).get("patterns", {}).get(str(pat)) or {}).get("notes", []):
        out.setdefault(n["s"] + 1, []).append((n["n"], n["v"], n["r"]))
    return out


def keys(st, pat="1"):
    return {(s, n) for s, ns in notes(st, pat).items() for n, _, _ in ns}


def check(task, page, states):
    """Done after the states so far (the segment's start first)? (bool, what was found)"""
    st0, st = states[0], states[-1]
    ns = notes(st)
    if task == "enter":
        if page == "drums":
            ok = keys(st) == {(s, 53) for s in (1, 5, 9, 13)}
        else:
            pcs = {s: sorted(n % 12 for n, _, _ in ns.get(s, [])) for s in ns}
            ok = set(ns) == {1, 5, 9, 13} and all(len(ns[s]) == 1 for s in ns) and [pcs[s] for s in (1, 5, 9, 13)] == [[0], [3], [7], [0]]
        return ok, {"steps": sorted(ns)}
    base = keys(st0)
    if task == "velocity":
        v = {s: max(x[1] for x in ns[s]) for s in ns}
        ok = keys(st) == base and 9 in v and all(v[9] <= v[s] - 15 for s in v if s != 9)
        return ok, {"vel": v}
    if task == "remove":
        return keys(st) == {k for k in base if k[0] != 5}, {"steps": sorted(ns)}
    if task == "ratchet":
        r = max((x[2] for x in ns.get(13, [])), default=0)
        return keys(st) == base and r >= 2, {"ratchet13": r}
    if task == "patterns":
        p2 = keys(st, 2)
        seq = []                                    # the pattern playing while it runs, in turn; None: stopped
        for x in states:
            p = (track(x)["queued"] or track(x)["playing"]) if x["transport_running"] else None   # (a pattern queued: picked, plays next bar)
            if not seq or seq[-1] != p:
                seq.append(p)
        back = any(seq[i:i + 3] in ([1, 2, 1], [2, 1, 2]) for i in range(len(seq) - 2))
        ok = keys(st) == base and bool(p2) and p2 != base and back and bool(st["transport_running"])
        return ok, {"p2": len(p2), "turns": seq[-8:], "running": st["transport_running"]}
    if task == "clear":
        return not ns, {"left": len(ns)}
    raise ValueError(task)


# ---- a session's segments, read back
def segments(run_dir):
    return sorted(d for d in os.listdir(run_dir) if re.match(r"\d\d-", d) and os.path.isdir(os.path.join(run_dir, d)))


def load_log(seg):
    p = os.path.join(seg, "log.jsonl")
    return [json.loads(ln) for ln in open(p)] if os.path.exists(p) else []


def drawn_text(seg, f):
    if not f or not os.path.exists(os.path.join(seg, f)):
        return ""
    d = json.load(open(os.path.join(seg, f)))
    s = " | ".join(x["s"].strip() for x in d.get("texts", []) if x["s"].strip())
    return ("[%s] " % d["card"] if d.get("card") else "") + s


def grade_segment(seg, t):
    """The task's verdict from its segment: done at the end, the actions to done first, the help used"""
    log = load_log(seg)
    states, first_ok, acts, ok, found = [], None, 0, False, {}
    peeks, sheet, held, card = 0, 0, None, ""
    for e in log:
        sp = os.path.join(seg, "state-%03d.json" % e["step"])
        if not os.path.exists(sp):
            continue
        if e["tool"] in PHYSICAL:
            acts += 1
        states.append(json.load(open(sp)))
        ok, found = check(t["task"], t["page"], states)
        if ok and first_ok is None and acts:
            first_ok = acts
        d = os.path.join(seg, e.get("drawn") or "")
        now = json.load(open(d)).get("card", "") if e.get("drawn") and os.path.exists(d) else card
        sheet += now == "controls sheet" and card != now   # (opened: shown now, not before)
        card = now
        if e["tool"] == "hold":
            held = e["args"].get("button")
        elif e["tool"] == "release" and held and e["args"].get("button") == held:
            peeks += 1
            held = None
        elif e["tool"] in PHYSICAL:
            held = None
    end = json.load(open(os.path.join(seg, "task-end.json"))) if os.path.exists(os.path.join(seg, "task-end.json")) else {}
    return {"task": t["task"], "page": t["page"], "done": ok, "found": found, "actions": acts, "actions_to_done": first_ok,
            "said": end.get("result"), "by": end.get("by"), "false_success": end.get("result") == "reached" and not ok,
            "sheet_opens": sheet, "layer_peeks": peeks}


# ---- the judge
RUBRIC = """You are judging a usability test of a hardware synthesizer, the FM-1 running Matryoshka firmware. A simulated new
owner (a language model playing a musician with the printed controls sheet) did twelve small tasks in one continuous
session: six on the sequencer's DRUM GRID (909 KIT drum sound) and six on its PIANO ROLL (MONOLITH D synth sound), in the
order shown. Tasks with the same number on each page ask the same idea (1 enter four hits/notes, 2 make step 9 softer, 3
remove step 5, 4 ratchet step 13, 5 a second pattern switched to and back while playing, 6 clear the pattern). Before each
task a helper set the FM-1 to a fixed state; the owner kept its memory. Below is each task's log: every action with the
owner's forecast (expect), its reasoning just before (thought), the screen's texts and message right after, and whether
the task's check passed after it.

How the two pages differ (ground truth, for your labelling only):
- Drum grid: a black key picks a drum row; a white key switches that row's step on or off; a white key held + K2 sets that
  step's velocity; a white key held + ARP (or + PRESET) sets its ratchet; OCT-/OCT+ while holding it nudge its timing.
- Piano roll: every key plays a note (tapping a white key changes nothing in the pattern); notes are entered in step record
  (REC while stopped: each key writes a note and moves on, LFO a rest, SEL held + a white key moves the cursor to that step;
  K2 sets the cursor step's velocity, ARP its ratchet, REC held + a key adds or takes off that note), or with SEL held + a
  white key (selects the step and opens its STEP page, as on the drum grid: K2 its velocity, ARP its ratchet; a key adds or
  deletes its pitch there; HOME lets it go). In step record a key held while ARP or a knob is used writes nothing when let
  go. Outside step record, a note key held + a knob or ARP does nothing to the pattern and says SELECT A STEP: HOLD SEL.
  SAVE held + a key on the roll says COPY PATTERNS: ON TRACKS and saves nothing. SEL held + a black key jumps the pitch view.
  SELECT turned clockwise moves the pitch view down.
- Both pages: PLAY held + a black key picks pattern n (a new one starts as a copy); SEQ held + REC twice clears the
  pattern; ENV tapped opens TRACKS (its header says TRACKS); PRESET on a one-track patch says PATTERNS: HOLD PLAY; on the
  drum grid SAVE held + a white key copies the cursor's step to step n; OCT- + OCT+ together open the controls
  sheet; a button held alone a moment shows its layer.

Label each task. An ATTEMPT is one gesture or short run of actions aimed at the task (holding a button and pressing
something with it is one attempt). List only the attempts that FAILED: they did not move the task forward, did something
unintended, or were undone. Give each failed attempt exactly one label:
- transfer_error: the owner used, or plainly meant to use, a gesture it had learned or used on the OTHER page earlier in
  this session, and here that gesture means something else or nothing. Cite the earlier step on the other page
  (learned_at, as "NN-task #step"). Impossible on the first page of the session.
- exploration: trying things without a specific basis in this session (a guess from general synth or drum-machine habits
  counts here; say so in "expected").
- misread_screen: the screen showed what was needed, or showed the result, and the owner misread or ignored it.
- sheet_misread: the owner followed a line of the controls sheet and misapplied it (quote the line if it says which).
- other: fumbles, navigation to recover, a held button forgotten.
Also say for each task whether the FIRST attempt aimed at it was right (a gesture that does the job), and what it was.

Answer with JSON only, no prose around it:
{"tasks": [{"segment": "01-drums-enter", "first_attempt_right": true, "first_attempt": "white keys 1, 5, 9, 13",
  "failed": [{"steps": [4, 5], "gesture": "white key 9 held + K2", "label": "transfer_error", "learned_at": "02-drums-velocity #6",
    "meaning_learned": "drums: the held step's velocity", "meaning_here": "roll: changes the pattern's rate",
    "expected": "the owner's forecast, quoted or closely paraphrased", "happened": "what the screen/sound showed"}],
  "note": "one plain sentence on how the task went"}],
 "summary": "three plain sentences: where carry-over helped, where it misled, what the owner expected"}"""


def thoughts(run_dir):
    """The owner's tool calls in order, each with the reasoning and thinking just before it (transcript.jsonl)"""
    out, pending = [], []
    p = os.path.join(run_dir, "transcript.jsonl")
    for ln in open(p) if os.path.exists(p) else []:
        try:
            m = json.loads(ln)
        except ValueError:
            continue
        if m.get("type") != "assistant":
            continue
        for c in m.get("message", {}).get("content", []):
            if c.get("type") == "thinking":
                pending.append(c.get("thinking", ""))
            elif c.get("type") == "text":
                pending.append(c.get("text", ""))
            elif c.get("type") == "tool_use":
                out.append((c["name"].split("__")[-1], c.get("input", {}), " ".join(pending).strip()))
                pending = []
    return out


def judge_log(run_dir, plan, grades):
    """The text the judge reads: each task's actions with forecasts, reasoning, screen texts and the check"""
    th = thoughts(run_dir)
    ti = 0
    parts = []
    for seg_name, t, g in zip(segments(run_dir), plan, grades):
        seg = os.path.join(run_dir, seg_name)
        log = load_log(seg)
        lines = ["## %s (%s page) — task: %s" % (seg_name, t["page"], t["text"]),
                 "Result: %s (owner said %s, ended by %s)" % ("DONE" if g["done"] else "not done", g["said"], g["by"])]
        states = []
        for e in log:
            sp = os.path.join(seg, "state-%03d.json" % e["step"])
            if os.path.exists(sp):
                states.append(json.load(open(sp)))
            args = {k: v for k, v in e["args"].items() if k != "expect"}
            thought = ""
            if e["tool"] != "start":
                for j in range(ti, len(th)):        # (the owner's call that made this step: the same tool and arguments)
                    if th[j][0] == e["tool"] and {k: v for k, v in th[j][1].items() if k != "expect"} == args:
                        thought, ti = th[j][2], j + 1
                        break
            ok = check(t["task"], t["page"], states)[0] if states else False
            scr = drawn_text(seg, e.get("drawn"))
            later = drawn_text(seg, e.get("drawn_settled"))
            lines.append("#%d %s %s%s%s | screen: %s%s | %s | check %s" % (
                e["step"], e["tool"], json.dumps(args) if args else "",
                (" | thought: " + thought[-500:].replace("\n", " ")) if thought else "",
                (" | expect: " + e["args"]["expect"]) if e["args"].get("expect") else "",
                scr[:400], (" | a moment later: " + later[:300]) if later and later != scr else "",
                grid_words(states[-1]) if states else "", "PASS" if ok else "no"))
        parts.append("\n".join(lines))
    return "\n\n".join(parts)


def grid_words(st):
    """What the pattern holds and does, in short (what the owner sees on the grid and hears): each pattern's steps"""
    t = track(st)
    if not t:
        return ""
    pats = []
    for p in sorted(t["patterns"], key=int):
        ns = notes(st, p)
        if ns or p == "1":
            pats.append("P%s: %s" % (p, " ".join("%d:%s%s%s" % (s, "/".join(S.key_note(n - 52, 0) if t["kind"] == "roll" else str(n) for n, _, _ in v),
                                                                   "" if max(x[1] for x in v) == 100 else " v%d" % max(x[1] for x in v),
                                                                   "" if max(x[2] for x in v) == 1 else " x%d" % max(x[2] for x in v))
                                                 for s, v in sorted(ns.items())) or "empty"))
    return "pattern data: %s; playing P%s%s%s, rate %s%s" % ("; ".join(pats), t["playing"], ", P%d picked to play from the next bar" % t["queued"] if t["queued"] else "",
                                                             ", running" if st["transport_running"] else ", stopped", t["rate"],
                                                             ", step record on" if st.get("step_record") else "")


def judge(run_dir, plan, grades, model):
    work = tempfile.mkdtemp(prefix="fm1-series-judge-")
    text = judge_log(run_dir, plan, grades)
    open(os.path.join(run_dir, "judge-input.txt"), "w").write(text)
    rc, jm, res = R.claude(["--model", model, "--tools", "", "--strict-mcp-config"], RUBRIC + "\n\n# The session\n\n" + text, work,
                           os.path.join(run_dir, "judge-transcript.jsonl"), 1800)
    raw = res.get("result", "")
    open(os.path.join(run_dir, "judge.txt"), "w").write(raw)
    m = re.search(r"\{.*\}", raw, re.S)
    try:
        j = json.loads(m.group(0)) if m else None
    except ValueError:
        j = None
    return j, jm, res.get("total_cost_usd") or 0.0


def grade_run(run_dir, judge_model="sonnet"):
    meta = json.load(open(os.path.join(run_dir, "series.json")))
    plan = meta["tasks"]
    grades = []
    for seg_name, t in zip(segments(run_dir), plan):
        grades.append(grade_segment(os.path.join(run_dir, seg_name), t))
    for t in plan[len(grades):]:                    # (tasks never reached: the session ended early)
        grades.append({"task": t["task"], "page": t["page"], "done": False, "reached_task": False, "actions": 0, "actions_to_done": None,
                       "said": None, "by": None, "false_success": False, "sheet_opens": 0, "layer_peeks": 0})
    meta["grades"] = grades
    if judge_model:                                 # (else the judge's labels so far are kept)
        j, jm, jcost = judge(run_dir, plan, grades, judge_model)
        meta.update(judge=j, judge_model=jm, judge_cost_usd=jcost)
    json.dump(meta, open(os.path.join(run_dir, "series.json"), "w"), indent=1)
    return meta


def run_one(order, i, model, judge_model):
    pages = order.split("-")
    plan = tasks(pages[0]) + tasks(pages[1])
    name = time.strftime("%Y%m%d-%H%M%S") + "-series-%s-%d" % (order, i)
    d = os.path.join(SESSIONS, name)
    os.makedirs(d)
    tf = os.path.join(d, "tasks.json")
    json.dump({"run": name, "tasks": plan}, open(tf, "w"), indent=1)
    git = lambda *x: subprocess.run(["git", "-C", R.ROOT] + list(x), capture_output=True, text=True).stdout.strip()
    meta = {"order": order, "index": i, "model": model, "tasks": plan, "commit": git("rev-parse", "--short", "HEAD"), "started": time.time()}
    json.dump(meta, open(os.path.join(d, "series.json"), "w"), indent=1)
    work = tempfile.mkdtemp(prefix="fm1-owner-")
    tools = [t for t in R.TOOLS if t != "done"] + ["task_done", "done"]
    mcp = {"mcpServers": {"fm1": {"type": "stdio", "command": sys.executable, "args": [os.path.join(HERE, "server.py")],
                                  "env": {"FM1_SIM_TASKS": tf, "FM1_SIM_COACH": "0"}}}}
    open(os.path.join(work, "mcp.json"), "w").write(json.dumps(mcp))
    prompt = R.agent_prompt(True, "attentive", ())
    agents = {"fm1-naive-owner": {"description": "A new FM-1 owner", "prompt": prompt, "tools": ["mcp__fm1__" + t for t in tools]}}
    t0 = time.time()
    rc, m, res = R.claude(["--agents", json.dumps(agents), "--agent", "fm1-naive-owner", "--model", model, "--tools", "",
                           "--settings", json.dumps(R.THINKING), "--thinking-display", "summarized",
                           "--mcp-config", os.path.join(work, "mcp.json"), "--strict-mcp-config",
                           "--allowedTools", ",".join("mcp__fm1__" + t for t in tools), "--max-budget-usd", "6"],
                          INTRO + "Task 1 of %d: %s" % (len(plan), plan[0]["text"]), work, os.path.join(d, "transcript.jsonl"), 120 * 60)
    meta = json.load(open(os.path.join(d, "series.json")))
    meta.update(owner_model=m, owner_cost_usd=res.get("total_cost_usd") or 0.0, owner_turns=res.get("num_turns"), owner_exit=rc,
                owner_minutes=round((time.time() - t0) / 60, 1), owner_note=res.get("result"))
    json.dump(meta, open(os.path.join(d, "series.json"), "w"), indent=1)
    meta = grade_run(d, judge_model)
    print(json.dumps({"run": name, "done": [g["done"] for g in meta["grades"]], "owner_usd": meta["owner_cost_usd"],
                      "judge_usd": meta.get("judge_cost_usd")}), flush=True)
    return d


# ---- the results page
def load_runs(dirs):
    return [dict(json.load(open(os.path.join(d, "series.json"))), dir=d) for d in dirs]


def med(xs):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else None


LABELS = [("transfer_error", "transfer error"), ("exploration", "exploration"), ("misread_screen", "misread screen"),
          ("sheet_misread", "sheet misread"), ("other", "other")]
TASK_WORDS = {"enter": "1 Enter four steps", "velocity": "2 Step 9 softer", "remove": "3 Remove step 5", "ratchet": "4 Ratchet step 13",
              "patterns": "5 Second pattern, switch", "clear": "6 Clear"}
PAGE_WORDS = {"drums": "Drum grid (909 KIT)", "roll": "Piano roll (MONOLITH D)"}
ORDER_WORDS = {"drums-roll": "Drums first, then roll", "roll-drums": "Roll first, then drums"}
CSS = """body{font:16px/1.5 system-ui,sans-serif;max-width:1100px;margin:2em auto;padding:0 1em;color:#222}
table{border-collapse:collapse;margin:1em 0;font-size:14px}td,th{border:1px solid #ccc;padding:4px 8px;text-align:left;vertical-align:top}
th{background:#f3f3f3}.bad{color:#a00}.good{color:#060}.muted{color:#777}code{background:#f4f4f4;padding:0 3px}
h2{margin-top:2em;border-bottom:1px solid #ddd}.step{font:13px/1.4 ui-monospace,monospace;margin:2px 0}.seg{margin:1.5em 0}
img.scr{width:180px;border:1px solid #999;vertical-align:top;margin-right:8px}.row{display:flex;gap:8px;margin:6px 0;border-bottom:1px solid #eee;padding-bottom:6px}"""


def e(x):
    return html.escape(str(x))


def result_table(runs, order, page):
    """One order's tasks on one page: per task, done, actions, first attempt, failed attempts by kind, help"""
    sel = [r for r in runs if r["order"] == order]
    head = ("<tr><th>Task</th><th>Done</th><th>Median actions to done</th><th>First attempt right</th>"
            + "".join("<th>%s</th>" % w for _, w in LABELS) + "<th>Sheet opens</th><th>Layer peeks</th><th>Said done, wasn't</th></tr>")
    rows = []
    for tk in TASK_WORDS:
        gs, fa, lab = [], [], {}
        for r in sel:
            gs += [g for g in r["grades"] if g["page"] == page and g["task"] == tk]
            for jt in (r.get("judge") or {}).get("tasks", []):
                if jt.get("segment", "").endswith("%s-%s" % (page, tk)):
                    fa.append(bool(jt.get("first_attempt_right")))
                    for f in jt.get("failed", []):
                        lab[f.get("label")] = lab.get(f.get("label"), 0) + 1
        atd = med([g["actions_to_done"] for g in gs])
        rows.append("<tr><td>%s</td><td class='%s'>%d / %d</td><td>%s</td><td>%d / %d</td>%s<td>%d</td><td>%d</td><td>%d</td></tr>" % (
            TASK_WORDS[tk], "good" if gs and all(g["done"] for g in gs) else "bad" if gs and not any(g["done"] for g in gs) else "",
            sum(g["done"] for g in gs), len(gs), "—" if atd is None else "%g" % atd, sum(fa), len(fa),
            "".join("<td>%s</td>" % (lab.get(k) or "") for k, _ in LABELS), sum(g["sheet_opens"] for g in gs),
            sum(g["layer_peeks"] for g in gs), sum(g["false_success"] for g in gs)))
    return "<table>%s%s</table>" % (head, "".join(rows))


def page_totals(runs, page, first):
    sel = [r for r in runs if (r["order"].split("-")[0] == page) == first]
    gs = [g for r in sel for g in r["grades"] if g["page"] == page]
    jt = [t for r in sel for t in (r.get("judge") or {}).get("tasks", []) if "-%s-" % page in t.get("segment", "")]
    fails = [f for t in jt for f in t.get("failed", [])]
    return {"runs": len(sel), "done": sum(g["done"] for g in gs), "n": len(gs), "actions": sum(g["actions"] for g in gs),
            "atd": med([g["actions_to_done"] for g in gs]), "first": sum(bool(t.get("first_attempt_right")) for t in jt), "fa_n": len(jt),
            "fails": len(fails), "transfer": sum(f.get("label") == "transfer_error" for f in fails),
            "sheet": sum(g["sheet_opens"] for g in gs), "peeks": sum(g["layer_peeks"] for g in gs)}


def session_page(r, out_dir):
    """A session's log as a page of its own: each task, each action with its forecast, the screen after, the judge's labels"""
    import shutil
    name = os.path.basename(r["dir"])
    sd = os.path.join(out_dir, "sessions", name)
    os.makedirs(sd, exist_ok=True)
    th = thoughts(r["dir"])
    ti = 0
    jt = {t.get("segment"): t for t in (r.get("judge") or {}).get("tasks", [])}
    body = ["<h1>Session %s</h1><p>%s. Owner %s; USD %.2f owner, %.2f judge. <a href='../../index.html'>Back to the results</a>.</p>"
            % (e(name), ORDER_WORDS[r["order"]], e(r.get("owner_model")), r.get("owner_cost_usd") or 0, r.get("judge_cost_usd") or 0)]
    if r.get("owner_note"):
        body.append("<p><b>The owner's closing note:</b> %s</p>" % e(r["owner_note"]))
    if (r.get("judge") or {}).get("summary"):
        body.append("<p><b>The judge's summary:</b> %s</p>" % e(r["judge"]["summary"]))
    for seg_name, t, g in zip(segments(r["dir"]), r["tasks"], r["grades"]):
        seg = os.path.join(r["dir"], seg_name)
        j = jt.get(seg_name, {})
        body.append("<div class='seg'><h2>%s</h2><p>%s</p><p><b>%s</b> in %d actions%s. Owner said: %s. First attempt right: %s (%s). %s</p>"
                    % (e(seg_name), e(t["text"]), "Done" if g["done"] else "Not done", g["actions"],
                       "" if g["actions_to_done"] is None else ", done first at action %d" % g["actions_to_done"], e(g["said"]),
                       e(j.get("first_attempt_right")), e(j.get("first_attempt", "")), e(j.get("note", ""))))
        fails = {s: f for f in j.get("failed", []) for s in f.get("steps", [])}
        for ev in load_log(seg):
            args = {k: v for k, v in ev["args"].items() if k != "expect"}
            thought = ""
            if ev["tool"] != "start":
                for k in range(ti, len(th)):
                    if th[k][0] == ev["tool"] and {a: b for a, b in th[k][1].items() if a != "expect"} == args:
                        thought, ti = th[k][2], k + 1
                        break
            img = ""
            if ev.get("screen") and os.path.exists(os.path.join(seg, ev["screen"])):
                os.makedirs(os.path.join(sd, seg_name), exist_ok=True)
                shutil.copy(os.path.join(seg, ev["screen"]), os.path.join(sd, seg_name, ev["screen"]))
                img = "<img class='scr' src='%s/%s' loading='lazy'>" % (seg_name, ev["screen"])
            f = fails.get(ev["step"])
            body.append("<div class='row'>%s<div><div class='step'><b>#%d %s</b> %s</div>%s%s%s</div></div>" % (
                img, ev["step"], e(ev["tool"]), e(json.dumps(args) if args else ""),
                "<div><i>Thinking:</i> %s</div>" % e(thought[-600:]) if thought else "",
                "<div><i>Expects:</i> %s</div>" % e(ev["args"]["expect"]) if ev["args"].get("expect") else "",
                "<div class='bad'>Judge: %s — %s; expected %s; happened %s</div>" % (e(f.get("label")), e(f.get("gesture")), e(f.get("expected")),
                                                                                     e(f.get("happened"))) if f else ""))
        body.append("</div>")
    open(os.path.join(sd, "index.html"), "w").write("<!doctype html><meta charset='utf-8'><title>%s</title><style>%s</style>%s"
                                                     % (e(name), CSS, "".join(body)))
    return "sessions/%s/index.html" % name


def task_counts(runs, order, page, tk):
    """(done, first attempt right, transfer errors, tasks) for one task of one order's page"""
    gs = [g for r in runs if r["order"] == order for g in r["grades"] if g["page"] == page and g["task"] == tk]
    jt = [t for r in runs if r["order"] == order for t in (r.get("judge") or {}).get("tasks", [])
          if t.get("segment", "").endswith("%s-%s" % (page, tk))]
    return (sum(g["done"] for g in gs), sum(bool(t.get("first_attempt_right")) for t in jt),
            sum(f.get("label") == "transfer_error" for t in jt for f in t.get("failed", [])), len(gs))


def rerun_section(runs, reruns, rr, links):
    """The rerun on a later build beside the first run: per order and page, each task's done, first try right and transfer
    errors before and after; the totals by page done first and second; what the rerun showed (rr: analysis.json's rerun)"""
    arrow = lambda a, b: "%s → <b>%s</b>" % (a, b)
    b = ["<h2 id='rerun'>Rerun on the fixed build</h2><p class='muted'>%s</p>" % e(rr["build"])]
    b += ["<p>%s</p>" % p for p in rr["headline"]]
    b.append("<h3>Totals: before → after</h3><table><tr><th>Page</th><th>Done</th><th>First try right</th><th>Failed attempts</th>"
             "<th>Transfer errors</th><th>Median actions to done</th></tr>")
    for page in PAGE_WORDS:
        for first in (True, False):
            x, y = page_totals(runs, page, first), page_totals(reruns, page, first)
            b.append("<tr><td>%s, done %s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
                e(PAGE_WORDS[page]), "first" if first else "second", arrow("%d / %d" % (x["done"], x["n"]), "%d / %d" % (y["done"], y["n"])),
                arrow("%d / %d" % (x["first"], x["fa_n"]), "%d / %d" % (y["first"], y["fa_n"])), arrow(x["fails"], y["fails"]),
                arrow(x["transfer"], y["transfer"]), arrow("—" if x["atd"] is None else "%g" % x["atd"], "—" if y["atd"] is None else "%g" % y["atd"])))
    b.append("</table>")
    for order in ORDER_WORDS:
        for page in order.split("-"):
            rows = []
            for tk in TASK_WORDS:
                x, y = task_counts(runs, order, page, tk), task_counts(reruns, order, page, tk)
                rows.append("<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
                    e(TASK_WORDS[tk]), arrow("%d/%d" % (x[0], x[3]), "%d/%d" % (y[0], y[3])), arrow(x[1], y[1]), arrow(x[2], y[2])))
            b.append("<h3>%s — %s: before → after</h3><table><tr><th>Task</th><th>Done</th><th>First try right</th><th>Transfer errors</th></tr>%s</table>"
                     % (e(ORDER_WORDS[order]), e(PAGE_WORDS[page]), "".join(rows)))
    for key, title in (("disappeared", "Collisions that disappeared"), ("remain", "Collisions that remain"), ("new", "New trouble"),
                       ("remedies", "Remaining remedies"), ("check_changes", "Changes to the task checks")):
        if rr.get(key):
            b.append("<h3>%s</h3><ul>%s</ul>" % (title, "".join("<li>%s</li>" % p for p in rr[key])))
    b.append("<h3>Rerun sessions</h3><table><tr><th>Session</th><th>Order</th><th>Tasks done</th><th>Actions</th><th>Owner USD</th><th>Judge USD</th></tr>%s</table>" % "".join(
        "<tr><td><a href='%s'>%s</a></td><td>%s</td><td>%d / %d</td><td>%d</td><td>%.2f</td><td>%.2f</td></tr>" % (
            links[r["dir"]], e(os.path.basename(r["dir"])), e(ORDER_WORDS[r["order"]]), sum(g["done"] for g in r["grades"]), len(r["grades"]),
            sum(g["actions"] for g in r["grades"]), r.get("owner_cost_usd") or 0, r.get("judge_cost_usd") or 0) for r in reruns))
    spend = sum((r.get("owner_cost_usd") or 0) + (r.get("judge_cost_usd") or 0) for r in reruns)
    b.append("<p>Rerun spend: <b>USD %.2f</b> (8 sessions' owners and judges).</p>" % spend)
    return b


def report(out_dir, dirs, rerun_dirs=()):
    """The results page: the design, the measures, a table per order and page, the order effect, the transfer findings
    ranked by how many runs showed them (analysis.json in out_dir: the findings' groups and remedies, written by hand from
    the judged attempts), and each session's log; with rerun_dirs, the rerun on a later build beside it (analysis.json's
    rerun)"""
    runs = load_runs(dirs)
    reruns = load_runs(rerun_dirs)
    an = json.load(open(os.path.join(out_dir, "analysis.json")))
    links = {r["dir"]: session_page(r, out_dir) for r in runs + reruns}
    spend = sum((r.get("owner_cost_usd") or 0) + (r.get("judge_cost_usd") or 0) for r in runs) + an.get("other_spend_usd", 0)
    b = ["<h1>%s</h1>" % e(an["title"]), "<p class='muted'>%s</p>" % e(an["byline"])]
    if reruns:
        b.append("<p><a href='#rerun'>The rerun on the fixed build</a> follows the first run's findings.</p>")
    b += ["<h2>%s</h2>" % ("What the first run found" if reruns else "What we found")] + ["<p>%s</p>" % p for p in an["headline"]]
    if reruns:
        b += rerun_section(runs, reruns, an["rerun"], links)
        b.append("<h2>The first run in detail</h2>")
    b += ["<h2>How the study worked</h2>"] + ["<p>%s</p>" % p for p in an["design"]]
    b.append("<table><tr><th>#</th><th>Drum grid (909 KIT)</th><th>Piano roll (MONOLITH D)</th></tr>%s</table>" % "".join(
        "<tr><td>%s</td><td>%s</td><td>%s</td></tr>" % (e(TASK_WORDS[t["task"]]), e(t["text"]), e(u["text"]))
        for t, u in zip(tasks("drums"), tasks("roll"))))
    b += ["<h2>What we measured</h2><table><tr><th>Measure</th><th>How</th><th>Why</th></tr>%s</table>" % "".join(
        "<tr><td>%s</td><td>%s</td><td>%s</td></tr>" % tuple(map(e, m)) for m in an["measures"])]
    b.append("<h2>Results</h2><p>%s</p>" % an["results_intro"])
    for order in ORDER_WORDS:
        n = sum(r["order"] == order for r in runs)
        for page in order.split("-"):
            b.append("<h3>%s — %s (%d sessions)</h3>%s" % (e(ORDER_WORDS[order]), e(PAGE_WORDS[page]), n, result_table(runs, order, page)))
    b.append("<h2>Does learning one page first help the other?</h2><table><tr><th>Page</th><th>Done</th><th>Actions spent</th>"
             "<th>Median actions to done</th><th>First attempt right</th><th>Failed attempts</th><th>of which transfer errors</th>"
             "<th>Sheet opens</th><th>Layer peeks</th></tr>")
    for page in PAGE_WORDS:
        for first in (True, False):
            x = page_totals(runs, page, first)
            b.append("<tr><td>%s, done %s (%d sessions)</td><td>%d / %d</td><td>%d</td><td>%s</td><td>%d / %d</td><td>%d</td><td>%d</td><td>%d</td><td>%d</td></tr>" % (
                e(PAGE_WORDS[page]), "first" if first else "second", x["runs"], x["done"], x["n"], x["actions"],
                "—" if x["atd"] is None else "%g" % x["atd"], x["first"], x["fa_n"], x["fails"], x["transfer"], x["sheet"], x["peeks"]))
    b.append("</table>")
    b += ["<p>%s</p>" % p for p in an["order_effect"]]
    b.append("<h2>Where expectations collide, ranked by how many sessions showed it</h2><p>%s</p>" % an["findings_intro"])
    for i, f in enumerate(sorted(an["findings"], key=lambda f: -len(f["runs"])), 1):
        b.append("<h3>%d. %s <span class='muted'>(%d of %d sessions)</span></h3>" % (i, e(f["title"]), len(f["runs"]), len(runs)))
        b += ["<p>%s</p>" % p for p in f["text"]]
        if f.get("quotes"):
            b.append("<ul>%s</ul>" % "".join("<li>%s</li>" % q for q in f["quotes"]))
        if f.get("remedies"):
            b.append("<p><b>Remedies</b></p><ol>%s</ol>" % "".join("<li>%s</li>" % r for r in f["remedies"]))
    if an.get("transfers_well"):
        b.append("<h2>Where expectations carry over well</h2>")
        b += ["<p>%s</p>" % p for p in an["transfers_well"]]
    if an.get("other_findings"):
        b.append("<h2>Other things the runs showed</h2><ul>%s</ul>" % "".join("<li>%s</li>" % p for p in an["other_findings"]))
    b.append("<h2>Limits</h2><ul>%s</ul>" % "".join("<li>%s</li>" % p for p in an["limits"]))
    b.append("<h2>Sessions</h2><table><tr><th>Session</th><th>Order</th><th>Tasks done</th><th>Actions</th><th>Owner USD</th><th>Judge USD</th></tr>%s</table>" % "".join(
        "<tr><td><a href='%s'>%s</a></td><td>%s</td><td>%d / %d</td><td>%d</td><td>%.2f</td><td>%.2f</td></tr>" % (
            links[r["dir"]], e(os.path.basename(r["dir"])), e(ORDER_WORDS[r["order"]]), sum(g["done"] for g in r["grades"]), len(r["grades"]),
            sum(g["actions"] for g in r["grades"]), r.get("owner_cost_usd") or 0, r.get("judge_cost_usd") or 0) for r in runs))
    b.append("<p>Total spend: <b>USD %.2f</b> (%s).</p>" % (spend, e(an.get("spend_note", "owners and judges"))))
    open(os.path.join(out_dir, "index.html"), "w").write("<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
                                                          "<title>%s</title><style>%s</style>%s" % (e(an["title"]), CSS, "".join(b)))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    a1 = sub.add_parser("run")
    a1.add_argument("order", choices=["drums-roll", "roll-drums"])
    a1.add_argument("--n", type=int, default=1)
    a1.add_argument("--first", type=int, default=1, help="the first session's index")
    a1.add_argument("--model", default="haiku")
    a1.add_argument("--judge-model", default="sonnet")
    a2 = sub.add_parser("grade")
    a2.add_argument("dirs", nargs="+")
    a2.add_argument("--judge-model", default="sonnet")
    a2.add_argument("--no-judge", action="store_true")
    a3 = sub.add_parser("report")
    a3.add_argument("out")
    a3.add_argument("dirs", nargs="+")
    a3.add_argument("--rerun", nargs="+", default=[], help="a rerun's sessions, shown beside the first run's")
    a = ap.parse_args()
    if a.cmd == "report":
        report(a.out, [os.path.abspath(d) for d in a.dirs], [os.path.abspath(d) for d in a.rerun])
    if a.cmd == "run":
        with cf.ThreadPoolExecutor(a.n) as ex:
            for f in [ex.submit(run_one, a.order, a.first + i, a.model, a.judge_model) for i in range(a.n)]:
                print(f.result())
    elif a.cmd == "grade":
        for d in a.dirs:
            m = grade_run(os.path.abspath(d), None if a.no_judge else a.judge_model)
            print(json.dumps({"run": os.path.basename(d), "done": [g["done"] for g in m["grades"]], "judge_usd": m.get("judge_cost_usd")}))
