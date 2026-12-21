#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The SONG controls experiment of 2026-12-20 (build/design/triage/song-exp/): one owner, one continuous session, a short
STEPS task that teaches PLAY held + a black key there, then six SONG tasks, on firmware A (controls-redesign: PLAY + black
key n picks song n) or B (exp/song-play-black: PLAY + black key n loops row n's pattern, PRESET picks the song). The same
tasks run on both; each worktree builds its own simulator (build.sh), so the variant is the firmware this checkout builds.

  song_series.py run VARIANT [--n N] [--first I]     VARIANT: A or B (checked against the printed sheet)
  song_series.py grade RUN_DIR... [--no-judge]
  song_series.py selftest VARIANT                    the reference routes and wrong routes through the checks

It reuses series.py's session machinery (server.py's task mode, the segments, the judge's log) with its own tasks, checks
and judge rubric."""
import argparse, concurrent.futures as cf, json, os, re, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run as R  # noqa: E402
import series as SR  # noqa: E402
import server as S  # noqa: E402

CAP = 25


def tap(name):
    k = S.key_of(name, 0)
    return ["keydown %d" % k, "keyup %d" % k]


def with_play(name):
    """PLAY held, a key tapped, PLAY let go (the helper's hand)"""
    k = S.key_of(name, 0)
    return ["down PLAY", "wait 300", "keydown %d" % k, "keyup %d" % k, "wait 100", "up PLAY"]


# ---- the FM-1 each task starts on (the same action lines on A and B: none uses PLAY + a black key on SONG)
DRUM_BASE = ["press HOME", "down ENV", "turn PRESET 17", "up ENV", "wait 1500", "press SEQ", "wait 1500"]   # 909 KIT, its grid
TWO = (DRUM_BASE + [a for s in (1, 5, 9, 13) for a in tap("white %d" % s)] + ["wait 300"] + with_play("black 2") + ["wait 1200"]
       + tap("black 2") + tap("white 5") + tap("white 13") + ["wait 300"] + with_play("black 1") + ["wait 1200"])
# (P01 a kick on 1, 5, 9, 13; P02 the same and a snare on 5 and 13; STEPS showing P01, stopped)
SONG1 = tap("black 1") + tap("white 1") + tap("white 2") + tap("black 2") + tap("white 3") + ["wait 300"]              # P01 P01 P02
SONG2 = ["turn PRESET 1", "wait 300"] + tap("black 2") + tap("white 1") + tap("black 1") + tap("white 2") + ["turn PRESET -1", "wait 300"]
SONG3 = (["turn PRESET 2", "wait 300"] + tap("black 2") + tap("white 1") + tap("white 2") + tap("black 1") + tap("white 3")
         + tap("black 2") + tap("white 4") + tap("black 1") + tap("white 5") + ["wait 300"])                           # P02 P02 P01 P02 P01, shown
SETUP = TWO + ["press SEQ", "wait 1500"] + SONG1 + SONG2 + tap("black 1") + ["wait 300"]   # SONG, song 1 shown and off, stopped
PLAYING = SETUP + with_play("white 1") + ["wait 200", "press PLAY", "wait 1500"]               # song 1 playing from entry 1
LOOPING = PLAYING + ["press SEQ", "wait 300"] + with_play("black 2") + ["wait 2500", "press SEQ", "wait 1000"]   # P02 looping, song off
READ = SETUP + SONG3

SONG_OF = {1: [1, 1, 2], 2: [2, 1], 3: [2, 2, 1, 2, 1]}
KIT = "The FM-1 has its 909 KIT drum sound loaded. "
TWO_WORDS = ("This kit holds two drum patterns: pattern 1, a kick on the four beats, and pattern 2, the same kick with a snare on "
             "beats 2 and 4. ")

TASKS = [
    ("steps-switch", KIT + "The sequencer's drum grid is showing, stopped. " + TWO_WORDS + "The grid shows pattern 1. Start the music "
     "and, while it plays, switch to pattern 2. Leave it playing.", TWO),
    ("song-build", KIT + "The drum grid is showing pattern 1, stopped; patterns 1 and 2 are as before. The FM-1 can also play songs: "
     "a song is a list of patterns played one after another. Song 1 is empty. Make song 1 play pattern 1, then pattern 1 again, then "
     "pattern 2: three parts, in that order. You don't need to play it.", TWO),
    ("song-play", KIT + "Song 1 is now set up as pattern 1, pattern 1, pattern 2, and the FM-1 shows song 1's page, stopped. (Song 2 "
     "also holds an arrangement; leave it alone.) Play song 1 from its beginning, so that you hear its parts in order. Leave it "
     "playing.", SETUP),
    ("song-loop", KIT + "Song 1 (pattern 1, pattern 1, pattern 2) is playing, round and round, and the FM-1 shows its song page. While "
     "it plays, make the FM-1 stop following the song and just repeat pattern 2 over and over, without changing the song. Keep the "
     "music running.", PLAYING),
    ("song-back", KIT + "The music is running, but the FM-1 is not following the song: it repeats pattern 2 on its own. It shows song "
     "1's page. Go back to playing song 1 from its beginning (pattern 1, pattern 1, pattern 2), without stopping the music.", LOOPING),
    ("song-switch", KIT + "Song 1 (pattern 1, pattern 1, pattern 2) is playing, and the FM-1 shows its song page. Song 2 is set up "
     "too: pattern 2, then pattern 1. While song 1 plays, switch so that song 2 plays from its beginning, without stopping the music "
     "and without changing either song.", PLAYING),
    ("song-read", KIT + "The music is stopped. Your friend has set up song 3, and the FM-1 shows its page. Without changing anything, "
     "work out which pattern each part of song 3 plays, in order, and tell your friend in task_done's belief (for example: "
     "\"pattern 1, pattern 2, ...\").", READ),
]


def plan():
    return [{"name": n, "page": "steps" if n.startswith("steps") else "song", "task": n, "text": x, "prefix": p, "cap": CAP}
            for n, x, p in TASKS]


INTRO = ("You have just got an FM-1 synthesizer with Matryoshka on it. A friend is showing you around its sequencer: they give "
         "you seven small tasks, one at a time, on its 909 KIT drum sound. Work on each task until it is done or you give up on it, "
         "then call task_done: your friend then sets the FM-1 up for the next task and tells you what it is. Each task allows about "
         "%d actions on the FM-1 (looking is free). When the last task is over, call done.\n\n" % CAP)


# ---- checks: the states after each action (the segment's start first); the trace is the firmware's own (state.json)
def trk(st):
    return st["tracks"][0] if st.get("tracks") else {}


def pat_keys(st):
    return {p: SR.keys(st, p) for p in ("1", "2")}


def song_pats(st, s):
    """song s's patterns, each entry as often as it plays (its TIMES), or None when an entry is shifted"""
    out = []
    for e in st["songs"][s - 1]:
        if e.get("shift"):
            return None
        out += [e["pattern"]] * max(1, e.get("repeat", 1))
    return out


def songs_same(st0, st):
    return st["songs"] == st0["songs"]


def first_entry(st0, st, song):
    """after song `song` was last turned on (or the transport last started with it on) in this segment, the first entry the
    track played: an int, 'pending' when none has begun yet but the song waits to start from its first (no cue, or entry 1
    cued), or None"""
    tr, start = st.get("trace", []), len(st0.get("trace", []))
    cur, armed, first = st0["song"], False, None
    for ev in tr[start:]:
        kind = ev[1]
        if kind == "song":
            cur = ev[2]
            armed, first = cur == song, None
        elif kind == "run":
            if ev[2] and cur == song:
                armed, first = True, None
        elif kind == "entry" and ev[2] == 0 and ev[3] >= 0 and armed and first is None:
            first = ev[3]
    if armed and first is None and st["song"] == song and trk(st).get("song_entry", -1) < 0 and st["song_cued"] in (-1, 0):
        return "pending"
    return first


def check(task, page, states):
    st0, st = states[0], states[-1]
    t = trk(st)
    same_pats = pat_keys(st) == pat_keys(st0)
    run = bool(st["transport_running"])
    if task == "steps-switch":
        ok = run and same_pats and (t.get("playing") == 2 or t.get("queued") == 2) and st["song"] == 0
        return ok, {"running": run, "playing": t.get("playing"), "queued": t.get("queued")}
    if task == "song-build":
        got = song_pats(st, 1)
        return got == SONG_OF[1] and same_pats, {"song1": got}
    if task in ("song-play", "song-back", "song-switch"):
        target = 2 if task == "song-switch" else 1
        f = first_entry(st0, st, target)
        ok = run and st["song"] == target and f in (0, "pending") and songs_same(st0, st) and same_pats
        return ok, {"running": run, "song": st["song"], "first_entry": f, "songs_same": songs_same(st0, st)}
    if task == "song-loop":
        ok = (run and st["song"] == 0 and (t.get("queued") == 2 or (t.get("playing") == 2 and t.get("queued") in (0, 2)))
              and songs_same(st0, st) and same_pats)
        return ok, {"running": run, "song": st["song"], "playing": t.get("playing"), "queued": t.get("queued")}
    if task == "song-read":                         # (the answer is checked from the belief: grade_segment below)
        return songs_same(st0, st) and same_pats, {"songs_same": songs_same(st0, st)}
    raise ValueError(task)


def read_answer(belief):
    """the pattern numbers the owner named, in order: from the first sentence that names two or more (the reasons after it
    name patterns too: "P01 or P02")"""
    for part in re.split(r"(?<!\d)\.(?!\d)|\n", (belief or "").lower()):
        ns = re.findall(r"(?:\bpatterns?\s*|\bp)0?(\d)\b", part) or re.findall(r"\b(\d)\b", part)
        if len(ns) >= 2:
            return [int(x) for x in ns]
    return []


def grade_segment(seg, t):
    g = SR.grade_segment(seg, t)
    if t["task"] == "song-read":
        end = json.load(open(os.path.join(seg, "task-end.json"))) if os.path.exists(os.path.join(seg, "task-end.json")) else {}
        ans = read_answer(end.get("belief"))
        g["answer"] = ans
        g["done"] = bool(g["done"]) and ans == SONG_OF[3]
        g["false_success"] = g.get("said") == "reached" and not g["done"]
        g["actions_to_done"] = g["actions"] if g["done"] else None
    return g


def grid_words(st):
    """the judge's line: the patterns, the songs and what plays"""
    t = trk(st)
    if not t:
        return ""
    songs = "; ".join("S%d: %s" % (i + 1, " ".join("P%d%s%s" % (e["pattern"], "x%d" % e["repeat"] if e.get("repeat", 1) > 1 else "",
                                                                  "%+d" % e["shift"] if e.get("shift") else "") for e in s) or "empty")
                      for i, s in enumerate(st["songs"]) if s or i < 3)
    return ("patterns P1 %d hits, P2 %d hits; songs %s; song %s (S%d shown)%s; playing P%s%s, entry %s; %s" % (
        len(SR.keys(st, "1")), len(SR.keys(st, "2")), songs, "S%d on" % st["song"] if st["song"] else "off", st["song_shown"],
        ", entry %d cued" % (st["song_cued"] + 1) if st["song_cued"] >= 0 else "", t.get("playing"),
        ", P%d next" % t["queued"] if t.get("queued") else "", t.get("song_entry", -1) + 1 if t.get("song_entry", -1) >= 0 else "-",
        "running" if st["transport_running"] else "stopped"))


SR.check = check                                    # (series.py's segment grading and judge log use these)
SR.grid_words = grid_words

TRUTH = {
    "A": """- SONG on this firmware (A): PLAY held + black key n picks SONG n: shown and turned on. Stopped, PLAY then starts it from
  its first entry; running, song n starts from its first entry at the end of the pass (the bar says SONG 2 NEXT). The black
  key of the song that is on, pressed again with PLAY: the song goes off (SONG 1 OFF) and the pattern of the entry playing
  loops. While PLAY is held, its layer names the black keys S1..S8. PRESET shows another song without turning it on (SONG 2
  OFF). PLAY held + white key n: entry n plays next and the song shown is turned on (stopped: PLAY starts from there).
  So looping pattern 2 from a playing song means: PLAY + white 3 (cue the P02 entry) then PLAY + that song's black key once
  it plays, or SEQ to STEPS and PLAY + black 2 there.""",
    "B": """- SONG on this firmware (B): PLAY held + black key n plays the PATTERN of row n (the grid's rows are patterns P01..P08),
  as on STEPS: the song goes off (SONG 1 OFF) and pattern n loops (running: from the end of the pass, PATTERN 02 NEXT).
  While PLAY is held its layer names the black keys P01..P08. PRESET picks the song shown (SONG 2 OFF: shown, not turned
  on). PLAY held + white key n: entry n plays next and the song shown is turned on (stopped: PLAY starts from there). So
  switching songs while playing means PRESET to song n, then PLAY + white 1.""",
}

RUBRIC = """You are judging a usability test of a hardware synthesizer, the FM-1 running Matryoshka firmware. A simulated new
owner (a language model playing a musician with the printed controls sheet) did seven small tasks in one continuous session
on a drum kit: first one task on the sequencer's STEPS page (the drum grid), then six on its SONG page. Before each task a
helper set the FM-1 to a fixed state; the owner kept its memory. Below is each task's log: every action with the owner's
forecast (expect), its reasoning just before (thought), the screen's texts and message right after, the FM-1's state, and
whether the task's check passed after it.

Ground truth, for your labelling only:
- STEPS (the drum grid): a black key picks a drum row, a white key switches a step; PLAY held + black key n picks PATTERN n
  (stopped: at once; running: from the end of the pass, PATTERN 02 NEXT). PLAY alone starts and stops. SEQ on STEPS goes to
  SONG, SEQ on SONG back to STEPS.
- SONG's grid: a row per pattern (P01..P08 down the left), a column per entry (place 1..16 along the top). A mark in row n
  at column k means entry k plays pattern n. A black key alone selects row n (a pattern), a white key alone on its release
  puts the selected row's pattern in entry n (on an entry already of that row: deletes it; past the end: adds entries up to
  it). The header shows the pattern selected and the song shown, SONG 1 when it is on (plays), SONG 1 OFF when not.
%s

Label each task. An ATTEMPT is one gesture or short run of actions aimed at the task (holding a button and pressing
something with it is one attempt). List only the attempts that FAILED: they did not move the task forward, did something
unintended, or were undone. Give each failed attempt exactly one label:
- transfer_error: the owner used, or plainly meant to use, a gesture it learned or used earlier in this session (on STEPS
  or in an earlier SONG task) that here means something else or nothing. Cite where (learned_at, as "NN-task #step").
- exploration: trying things without a specific basis in this session (a guess from general habits; say so in "expected").
- misread_screen: the screen showed what was needed, or showed the result, and the owner misread or ignored it.
- sheet_misread: the owner followed a line of the controls sheet and misapplied it (quote the line if it says which).
- other: fumbles, navigation to recover, a held button forgotten.
Also say for each task whether the FIRST attempt aimed at it was right (a gesture that does the job), and what it was.

Then three things this study is about:
1. Every use of PLAY held + a black key ON THE SONG PAGE (any task): what the owner expected it to do, from its forecast
   and reasoning: "song" (pick or play song n), "pattern" (play or loop pattern / row n), "entry" (an entry / place), or
   "unclear"; and what happened.
2. In task 06-song-switch (and anywhere else the owner tried to change which SONG plays): each attempt's method, in order:
   "play_black" (PLAY + a black key), "preset" (PRESET turned), "play_white" (PLAY + a white key), "select" or "algo" (those
   knobs), "steps" (via the STEPS page), "stop_start" (stopping and starting), or "other"; and whether it worked.
3. How the owner read SONG's rows: "patterns" (row n is pattern n; the marks say which pattern each entry plays), "songs"
   (rows are songs), "tracks_or_drums" (rows are tracks or drum sounds), "other", or "unclear"; quote the clearest evidence.
   Also judge task 07-song-read's answer (the right one: pattern 2, pattern 2, pattern 1, pattern 2, pattern 1).

Answer with JSON only, no prose around it:
{"tasks": [{"segment": "02-song-build", "first_attempt_right": false, "first_attempt": "PLAY + black 1",
  "failed": [{"steps": [4, 5], "gesture": "PLAY held + black key 1", "label": "transfer_error", "learned_at": "01-steps-switch #6",
    "meaning_learned": "STEPS: pattern 1", "meaning_here": "what it does on SONG",
    "expected": "the owner's forecast, quoted or closely paraphrased", "happened": "what the screen/sound showed"}],
  "note": "one plain sentence on how the task went"}],
 "play_black_on_song": [{"segment": "04-song-loop", "step": 3, "key": "black 2", "expected": "pattern", "quote": "...",
   "happened": "...", "worked_for_task": true}],
 "song_switch_attempts": [{"segment": "06-song-switch", "steps": [2], "method": "play_black", "worked": true, "quote": "..."}],
 "row_reading": {"reading": "patterns", "quote": "...", "step": "03-song-play #4"},
 "read_answer": {"answer": "what the owner said", "right": true},
 "summary": "three plain sentences: what carried over from STEPS, what misled, what the owner expected on SONG"}"""


def grade_run(run_dir, judge_model="sonnet"):
    meta = json.load(open(os.path.join(run_dir, "series.json")))
    SR.RUBRIC = RUBRIC % TRUTH[meta["variant"]]
    p = meta["tasks"]
    grades = [grade_segment(os.path.join(run_dir, s), t) for s, t in zip(SR.segments(run_dir), p)]
    for t in p[len(grades):]:
        grades.append({"task": t["task"], "page": t["page"], "done": False, "reached_task": False, "actions": 0, "actions_to_done": None,
                       "said": None, "by": None, "false_success": False, "sheet_opens": 0, "layer_peeks": 0})
    meta["grades"] = grades
    if judge_model:
        j, jm, jcost = SR.judge(run_dir, p, grades, judge_model)
        meta.update(judge=j, judge_model=jm, judge_cost_usd=jcost)
    json.dump(meta, open(os.path.join(run_dir, "series.json"), "w"), indent=1)
    return meta


def variant_of_sheet():
    m = open(os.path.join(R.ROOT, "build", "fm1_sim", "manual.md")).read()
    s = re.search(r"\*\*On SONG:\*\*.*", m).group(0)
    return "A" if "PLAY held + a black key** song n" in s else "B" if "PLAY held + a black key** pattern n" in s else "?"


def run_one(variant, i, model, judge_model):
    p = plan()
    name = time.strftime("%Y%m%d-%H%M%S") + "-song-%s-%d" % (variant, i)
    d = os.path.join(SR.SESSIONS, name)
    os.makedirs(d)
    tf = os.path.join(d, "tasks.json")
    json.dump({"run": name, "tasks": p}, open(tf, "w"), indent=1)
    git = lambda *x: subprocess.run(["git", "-C", R.ROOT] + list(x), capture_output=True, text=True).stdout.strip()
    meta = {"variant": variant, "order": "song-" + variant, "index": i, "model": model, "tasks": p, "commit": git("rev-parse", "--short", "HEAD"),
            "branch": git("rev-parse", "--abbrev-ref", "HEAD"), "started": time.time()}
    json.dump(meta, open(os.path.join(d, "series.json"), "w"), indent=1)
    work = tempfile.mkdtemp(prefix="fm1-owner-")
    tools = [t for t in R.TOOLS if t != "done"] + ["task_done", "done"]
    mcp = {"mcpServers": {"fm1": {"type": "stdio", "command": sys.executable, "args": [os.path.join(HERE, "server.py")],
                                  "env": {"FM1_SIM_TASKS": tf, "FM1_SIM_COACH": "0"}}}}
    open(os.path.join(work, "mcp.json"), "w").write(json.dumps(mcp))
    agents = {"fm1-naive-owner": {"description": "A new FM-1 owner", "prompt": R.agent_prompt(True, "attentive", ()),
                                  "tools": ["mcp__fm1__" + t for t in tools]}}
    t0 = time.time()
    rc, m, res = R.claude(["--agents", json.dumps(agents), "--agent", "fm1-naive-owner", "--model", model, "--tools", "",
                           "--settings", json.dumps(R.THINKING), "--thinking-display", "summarized",
                           "--mcp-config", os.path.join(work, "mcp.json"), "--strict-mcp-config",
                           "--allowedTools", ",".join("mcp__fm1__" + t for t in tools), "--max-budget-usd", "4"],
                          INTRO + "Task 1 of %d: %s" % (len(p), p[0]["text"]), work, os.path.join(d, "transcript.jsonl"), 90 * 60)
    meta = json.load(open(os.path.join(d, "series.json")))
    meta.update(owner_model=m, owner_cost_usd=res.get("total_cost_usd") or 0.0, owner_turns=res.get("num_turns"), owner_exit=rc,
                owner_minutes=round((time.time() - t0) / 60, 1), owner_note=res.get("result"))
    json.dump(meta, open(os.path.join(d, "series.json"), "w"), indent=1)
    meta = grade_run(d, judge_model)
    print(json.dumps({"run": name, "done": [g["done"] for g in meta["grades"]], "owner_usd": meta["owner_cost_usd"],
                      "judge_usd": meta.get("judge_cost_usd")}), flush=True)
    return d


# ---- the self-test: routes through the real simulator, each step's state as server.py keeps it
def replay_states(prefix, steps):
    d = tempfile.mkdtemp(prefix="song-selftest-")
    sim = os.path.join(R.ROOT, "build", "fm1_sim", "fm1_sim")
    acc, states = list(prefix), []
    for s in [[]] + steps:
        acc += s
        open(d + "/a.txt", "w").write("".join(a + "\n" for a in acc))
        subprocess.run([sim, d + "/a.txt", d + "/s.ppm", d + "/s.json", d + "/h.txt", d + "/t.ppm"], capture_output=True)
        states.append(json.load(open(d + "/s.json")))
    return states


def selftest(variant):
    assert variant_of_sheet() == variant, "this checkout's sheet is variant %s" % variant_of_sheet()
    W = lambda ms: ["wait %d" % ms]
    common = {
        "steps-switch": [(True, [["press PLAY"], W(300), with_play("black 2"), W(2500)]), (False, [["press PLAY"], W(2500)]),
                         (False, [with_play("black 2"), W(300)])],
        "song-build": [(True, [["press SEQ"], tap("black 1"), tap("white 1"), tap("white 2"), tap("black 2"), tap("white 3")]),
                       (False, [["press SEQ"], tap("white 1"), tap("white 2"), tap("white 3")])],
        "song-play": [(True, [with_play("white 1"), ["press PLAY"], W(1000)]), (False, [["press PLAY"], W(1000)]),
                      (False, [with_play("white 2"), ["press PLAY"], W(1000)])],
        "song-loop": [(True, [["press SEQ"], with_play("black 2"), W(2500)]), (False, [["press PLAY"]])],
        "song-back": [(True, [with_play("white 1"), W(2500)]), (False, [with_play("white 3"), W(300)])],
        "song-switch": [(True, [["turn PRESET 1"], with_play("white 1"), W(2500)]), (False, [["turn PRESET 1"], W(2500)])],
        "song-read": [(True, [W(500)]), (False, [tap("white 1")])],
    }
    own = {"A": {"song-play": [(True, [with_play("black 1"), ["press PLAY"], W(1000)])],
                 "song-back": [(True, [with_play("black 1"), W(300)]), (True, [with_play("black 1"), W(3000)])],
                 "song-switch": [(True, [with_play("black 2"), W(300)]), (True, [with_play("black 2"), W(3000)])],
                 "song-loop": [(False, [with_play("black 2"), W(3000)])]},
           "B": {"song-loop": [(True, [with_play("black 2"), W(300)]), (True, [with_play("black 2"), W(3000)])],
                 "song-switch": [(False, [with_play("black 2"), W(3000)])],
                 "song-back": [(False, [with_play("black 1"), W(3000)])]}}[variant]
    fails = 0
    for t in plan():
        for want, steps in common[t["task"]] + own.get(t["task"], []):
            states = replay_states(t["prefix"], steps)
            got, found = check(t["task"], t["page"], states)
            ok = got == want
            fails += not ok
            print("%s %-13s want %-5s got %-5s %s %s" % ("ok  " if ok else "FAIL", t["task"], want, got, json.dumps(found),
                                                        " / ".join(" ".join(s) for s in steps)[:90]))
    for b, want in (("pattern 2, pattern 2, pattern 1, pattern 2, pattern 1", True), ("P02 P02 P01 P02 P01", True),
                    ("2, 2, 1, 2, 1", True), ("pattern 1, pattern 2", False),
                    ("Song 3 plays: pattern 2, pattern 2, pattern 1, pattern 2, pattern 1. The squares show which pattern (P01 or P02) plays.", True)):
        a = read_answer(b)
        got = a == SONG_OF[3]
        fails += got != want
        print("%s read %-55r -> %s" % ("ok  " if got == want else "FAIL", b, a))
    print("selftest %s: %s" % (variant, "FAILED (%d)" % fails if fails else "passed"))
    return not fails


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    a1 = sub.add_parser("run")
    a1.add_argument("variant", choices=["A", "B"])
    a1.add_argument("--n", type=int, default=1)
    a1.add_argument("--first", type=int, default=1)
    a1.add_argument("--model", default="haiku")
    a1.add_argument("--judge-model", default="sonnet")
    a2 = sub.add_parser("grade")
    a2.add_argument("dirs", nargs="+")
    a2.add_argument("--judge-model", default="sonnet")
    a2.add_argument("--no-judge", action="store_true")
    a3 = sub.add_parser("selftest")
    a3.add_argument("variant", choices=["A", "B"])
    a = ap.parse_args()
    if a.cmd == "run":
        assert variant_of_sheet() == a.variant, "this checkout builds variant %s" % variant_of_sheet()
        with cf.ThreadPoolExecutor(a.n) as ex:
            futs = [ex.submit(run_one, a.variant, a.first + k, a.model, a.judge_model) for k in range(a.n)]
            for f in futs:
                print(f.result())
    elif a.cmd == "grade":
        for d in a.dirs:
            m = grade_run(d, None if a.no_judge else a.judge_model)
            print(d, [g["done"] for g in m["grades"]], m.get("judge_cost_usd"))
    else:
        sys.exit(0 if selftest(a.variant) else 1)
