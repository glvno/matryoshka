#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A cognitive walkthrough (Wharton, Rieman, Lewis & Polson 1994) of each naive-owner goal's reference route: the
shortest list of actions we know that reaches the goal (goals.py), proved by replaying it through the simulator and
grading it with grade.py. For each step of the route it asks the four questions from what the screen and the panel's
lights show at that moment (the simulator's screen as text, fm1_sim_text.c, and its LED state):
  A  will the owner try for this effect?  (the analyst's judgment, from the goal's words: written here, one line each)
  B  will they notice the action is available?  computed: a plain press or turn of a labelled control passes (the panel
     shows it); a combination, a held step, a double tap or a long hold passes only when the screen names it (before the
     step, or while its first button is held)
  C  will they know it is the right action?  computed: one line of the screen names the control and the effect together,
     or the control's printed name is the effect's word (PLAY, REC, SEQ, SAVE, HOME)
  D  will they understand the feedback?  computed: after the step a line of the screen (right after, or settled) names
     the effect and was not there before, or the light the step should change changed
  tools/fm1_sim/static/walkthrough.py [--selftest] [GOAL ...]
--selftest only replays and grades the routes (exit 1 if one misses its goal). Writes walkthrough.json beside it."""
import json, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import simtext as S  # noqa: E402
from goals import (BLACK, CHORDS, GOALS, GOOD_RIFF, WHITE, chord, held_step, prefix, row, seqheld, step_entry, steps, tap)  # noqa: E402

GRADE = os.path.join(os.path.dirname(HERE), "grade.py")
OUT = os.path.join(S.ROOT, "build", "fm1_sim", "static", "routes")
STEP = 115                                          # a 1/16 step at 120 bpm in simulator milliseconds (selftest.py's)
ROWS = {r["id"]: r for r in S.CONV["rows"]}


def live(keys, gap=4):                              # keys played in time, one every gap steps (selftest.py's)
    return [a for k in keys for a in ["keydown %d" % k, "wait %d" % (STEP - 50), "keyup %d" % k, "wait %d" % (gap * STEP - STEP - 50)]]


def s(ctl, acts, what, words, fb, a=None, led=None, graphic=None, press=None, rowpage=False):
    """One step: the controls row it uses (None: waiting), its actions, what it does, the effect's words (regex, for C),
    the feedback a screen line should give (regex, for D), A's failure reason (None: the owner would try for it), the
    lights the step should change ([(name, words of its state)]) as feedback, `graphic`: feedback drawn, not written
    (a highlight, notes on the grid), which the screen's text cannot show (D left open), `press`: the step is that one
    button pressed alone where the row's gesture is longer (the stored patterns' SEL), `rowpage`: K1..K4 on a page of
    four named rows in the knobs' colours (a device or settings page), which names each knob by its place"""
    if led and isinstance(led, tuple):
        led = [led]
    return {"ctl": ctl, "acts": acts, "what": what, "words": words, "fb": fb, "a": a, "led": led, "graphic": graphic, "press": press, "rowpage": rowpage}


def rowk(r, what):                                  # a drum row picked: its black key lights
    return s("row-key", row(r), what, r"row", r"", led=[("KEY %d" % BLACK[r - 1], "lit")],
             graphic="the row picked already: it sounds (ROW PREVIEW) and stays highlighted")


def stepk(ss, what, a=None):                        # steps switched on: their white keys light
    return s("step", steps(ss), what, r"step", r"", a=a, led=[("KEY %d" % WHITE[x - 1], "lit") for x in ss])


def wait(ms, what="let it play"):
    return s(None, ["wait %d" % ms], what, "", "")


PLAYING = ("PLAY", "green")
ROUTES = {
    "patch": [s("patch", ["down HOME", "turn PRESET 1", "up HOME"], "HOME held + PRESET: the next patch", r"patch", r"ORACLE V")],
    "preset": [s("device-presets", ["turn PRESET 2"], "PRESET: two presets on (the first is INIT)", r"preset", r"PRESET FAT BASS")],
    "tempo": [s("tempo", ["down PLAY", "turn PRESET -20", "up PLAY"], "PLAY held + PRESET: tempo down 20", r"tempo", r"\b100\b")],
    "rowboat": [s("seq", ["press SEQ"], "the SEQ page (piano roll)", r"step|seq|pattern", r"PATTERN"),
                s("step-record", ["press REC"], "step record", r"step record", r"STEP 1/16"),
                s("sr-keys", step_entry([8, 8, 8, 10, 12]), "C C C D E, a key per step", r"note|write", r"STEP 6/16"),
                s("sr-end", ["press REC"], "step record ends", r"done|end", r"KEYS play"),
                s("play", ["press PLAY"], "it plays", r"play|start", r"", led=PLAYING)],
    "beat": [s("patch", ["down HOME", "turn PRESET -2", "up HOME"], "HOME held + PRESET: back two patches to VERONA DRUM 1", r"patch", r"VERONA DRUM",
               a=None),
             s("seq", ["press SEQ"], "the SEQ page (drum grid)", r"step|seq|pattern", r"KICK"),
             rowk(1, "black key 1: the KICK row"),
             stepk([1, 9], "white keys 1 and 9: kicks on beats 1 and 3"),
             rowk(5, "black key 5: the SNARE row"),
             stepk([5, 13], "white keys 5 and 13: snares on 2 and 4"),
             rowk(9, "black key 9: HH 1 CL, the closed hat"),
             stepk([1, 3, 5, 7, 9, 11, 13, 15], "every other white key: eighth-note hats"),
             s("play", ["press PLAY"], "it plays", r"play|start", r"", led=PLAYING)],
    "house": [rowk(1, "black key 1: KICK"),
              stepk([1, 5, 9, 13], "a kick on every beat"),
              rowk(3, "black key 3: CLAP"),
              stepk([5, 13], "claps on 2 and 4"),
              rowk(4, "black key 4: CL HAT"),
              stepk([3, 7, 11, 15], "off-beat closed hats"),
              rowk(5, "black key 5: OP HAT"),
              stepk([4, 8, 12, 16], "open hats on each beat's last 16th (the steps swing moves)",
                    a="the goal asks for off-beat hats with shuffle; that swing moves only the 16th after each eighth is nowhere on the FM-1"),
              s("pattern-double", seqheld(["press OCT+", "press OCT+"]), "SEQ held + OCT+ twice: the pattern doubled to 4 bars", r"double|bars?", r"DOUBLED|64 STEPS|1-16 OF 64",
                a="a four-bar groove from a one-bar one by doubling is an editor idea; nothing on the grid suggests it"),
              s("steps-page", ["press OCT+"] * 3, "OCT+ three times: steps 49-64, the last bar", r"17\+|steps|page", r"49-64"),
              rowk(2, "black key 2: SNARE"),
              stepk([13, 14, 15, 16], "a snare run at the end of bar 4"),
              rowk(6, "black key 6: LOW TOM"),
              stepk([11, 12], "two toms before it"),
              s("track-knobs", ["turn K3 6"], "K3: SWING 62 %", r"swing", r"SWING|SHUFFLE"),
              s("play", ["press PLAY"], "it plays", r"play|start", r"", led=PLAYING)],
    "rolls": [s("track-knobs", ["turn K3 6"], "K3: SWING 62 %", r"swing|shuffle", r"SWING|SHUFFLE"),
              rowk(4, "black key 4: CL HAT"),
              s("held-ratchet", held_step(15, ["turn PRESET 2"]), "hold white key 15, PRESET 2: RATCHET X3", r"ratchet|roll|repeat", r"RATCHET"),
              stepk([16], "white key 16: one more hat")],
    "jam": [s("pattern-copy", seqheld(["press SAVE"]), "SEQ held + SAVE: pattern 1 copied to 2, which plays next", r"copy", r"COPIED"),
            wait(2500, "wait for the copy to come in"),
            rowk(5, "black key 5: OP HAT"),
            stepk([3, 7, 11, 15], "open hats"),
            rowk(2, "black key 2: SNARE"),
            stepk([8, 14, 16], "snares"),
            s("pattern", ["turn PRESET -1"], "PRESET: pattern 1 next", r"pattern|P0", r"P01"), wait(2500),
            s("pattern", ["turn PRESET 1"], "PRESET: pattern 2 next", r"pattern|P0", r"P02"), wait(2500),
            s("pattern", ["turn PRESET -1"], "PRESET: pattern 1 next", r"pattern|P0", r"P01"), wait(2500)],
    "fill": [s("pattern-copy", seqheld(["press SAVE"]), "SEQ held + SAVE: a copy (pattern 2) plays next", r"copy", r"COPIED",
               a="a fill as a second pattern played once is a route the owner must invent; the FM-1's own fill (SEQ + FX) needs FILL conditions"),
             wait(2500, "wait for the copy to come in"),
             rowk(2, "black key 2: SNARE"),
             stepk([13, 14, 15, 16], "a snare run"),
             s("pattern", ["turn PRESET -1"], "PRESET: pattern 1 comes back after this pass", r"pattern|P0", r"P01"),
             wait(3000, "hands off")],
    "arrange": [s("song-page", ["press SEL"], "SEL: the SONG page", r"song", r"SONG 1"),
                s("song-add", ["turn K1 1"], "K1 on END: an entry", r"add", r"ENTRIES|P01"),
                s("song-pattern", ["turn K1 2"], "K1: its pattern, 3 (the break)", r"pat", r"P03"),
                s("song-entry", ["turn SELECT 1"], "SELECT: the next row (END)", r"entry", r"END", graphic="the cursor moves to the row (a highlight)"),
                s("song-add", ["turn K1 1"], "K1: an entry (pattern 1)", r"add", r"P01"),
                s("song-repeat", ["turn K3 1"], "K3: x2", r"times|repeat", r"X2"),
                s("song-entry", ["turn SELECT 1"], "SELECT: END", r"entry", r"END", graphic="the cursor moves to the row (a highlight)"),
                s("song-add", ["turn K1 1", "turn K1 1"], "K1: an entry, then pattern 2", r"add|pat", r"P02"),
                s("song-entry", ["turn SELECT 1"], "SELECT: END", r"entry", r"END", graphic="the cursor moves to the row (a highlight)"),
                s("song-add", ["turn K1 1", "turn K1 2"], "K1: an entry, then pattern 3", r"add|pat", r"P03"),
                s("song-entry", ["turn SELECT 1"], "SELECT: END", r"entry", r"END", graphic="the cursor moves to the row (a highlight)"),
                s("song-add", ["turn K1 1"], "K1: an entry (pattern 1)", r"add", r"P01"),
                s("song-entry", ["turn SELECT -5"], "SELECT: back to the first entry", r"entry", r"", graphic="the cursor moves to the row (a highlight)"),
                s("song-play", ["turn K4 1"], "K4 right: the song on", r"song", r"SONG",
                  a=None),
                s("play", ["press PLAY"], "PLAY: from the top", r"play|start", r"", led=PLAYING), wait(3000)],
    "skip": [s("song-entry", ["turn SELECT 2"], "SELECT: the chorus entry", r"entry", r"", graphic="the cursor moves to the row (a highlight)"),
             s("song-cue", ["press LFO"], "LFO: that entry plays next", r"next|cue", r"NEXT"),
             wait(6000)],
    "fixnote": [s("step-record-there", ["down REC"] + tap(WHITE[8]) + ["up REC"], "REC held + white key 9: step record from step 9", r"step record|step", r"STEP 9/16",
                  a=None),
                s("sr-keys", tap(15), "G4 written on step 9", r"note|write", r"STEP 10/16"),
                s("sr-end", ["press REC"], "step record ends", r"done|end", r"KEYS play")],
    "tighten": [s("undo", seqheld(["press GLO"]), "SEQ held + GLO: the take undone", r"undo", r"UNDONE",
                  a="tightening by undoing the take and entering it again is a detour the owner must think of; no quantize-after exists"),
                s("play", ["press PLAY"], "PLAY: stop", r"play|stop", r"", led=("PLAY", "red")),
                s("step-record", ["press REC"], "step record", r"step record", r"STEP 1/16"),
                s("sr-chord", [a for c in CHORDS for a in chord(c, 100)[:1] + chord(c, 100)[2:] + ["press LFO"] * 3],
                  "each chord, then LFO three rests", r"chord|rest|note", r"",
                  graphic="the chords drawn on the grid; the cursor comes round to STEP 1/16 again"),
                s("sr-end", ["press REC"], "step record ends", r"done|end", r"KEYS play"),
                s("play", ["press PLAY"], "it plays", r"play|start", r"", led=PLAYING)],
    "octave": [s("seq", ["press SEQ"], "the SEQ page (piano roll)", r"step|seq|pattern", r"PATTERN"),
               s("step-record", ["press REC"], "step record", r"step record", r"STEP 1/16"),
               s("sr-chord", [a for k in [8, 10, 12, 13, 15, 13, 12, 10] for a in chord([k, k + 12], 100)[:1] + chord([k, k + 12], 100)[2:]],
                 "eight notes, each with its octave pressed together", r"chord|note", r"STEP 9/16",
                 a="entering the octave line as two-note chords in one pass is not 'adding a second line'; the owner would record a second pass"),
               s("sr-end", ["press REC"], "step record ends", r"done|end", r"KEYS play"),
               s("play", ["press PLAY"], "it plays", r"play|start", r"", led=PLAYING)],
    "overdub": [s("undo", seqheld(["press GLO"]), "SEQ held + GLO: the overdub undone", r"undo", r"UNDONE"),
                s("rec", ["press REC", "wait 200"], "REC: recording over the loop", r"record", r"REC"),
                s("take", live([20, 22, 24, 25], 2), "four notes played in time", r"record", r"", graphic="the notes drawn on the grid as they land"),
                s("rec", ["press REC"], "REC: recording stops", r"record", r"REC OFF")],
    "countin": [s("glo", ["press GLO"], "GLO: settings, TIME > TEMPO", r"settings|count", r"TEMPO"),
                s("menu-set", ["turn K3 1"], "K3: COUNT-IN 1 BAR", r"count", r"1 BAR", rowpage=True),
                s("seq", ["press SEQ"], "the SEQ page", r"step|seq", r"PATTERN"),
                s("step-record", ["press REC"], "REC: step record (stopped)", r"record", r"STEP 1/16",
                  a=None),
                s("sr-live", ["press PLAY", "wait 1800"], "PLAY: the count-in, then a live take", r"live|record|play", r"REC",
                  a=None),
                s("take", live([8, 11, 13, 15]), "four notes played in time", r"record", r"", graphic="the notes drawn on the grid as they land"),
                s("rec", ["press REC"], "REC: recording stops", r"record", r"REC OFF")],
    "chorus": [s("pattern", ["turn PRESET 1"], "PRESET: pattern 2", r"pattern|P0", r"P02"),
               s("step-record", ["press REC"], "step record", r"step record", r"STEP 1/16"),
               s("sr-keys", step_entry([8, 8, 11, 13, 15, 13, 11, 8]), "the riff again, a step a note", r"note", r"STEP 9/16",
                 a="re-entering the riff note by note (no copy before it) to make a swung version at 1/8 is not obvious"),
               s("sr-end", ["press REC"], "step record ends", r"done|end", r"KEYS play"),
               s("track-knobs", ["turn K1 -8"], "K1: LEN 8", r"len", r"LEN"),
               s("track-knobs", ["turn K2 -2"], "K2: RATE 1/8", r"rate", r"RATE"),
               s("track-knobs", ["turn K3 10"], "K3: SWING 70 %", r"swing", r"SWING"),
               s("song-page", ["press SEL"], "SEL: the SONG page", r"song", r"SONG 1"),
               s("song-add", ["turn K1 1", "turn K1 -1"], "K1: an entry, pattern 1", r"add|pat", r"P01"),
               s("song-repeat", ["turn K3 1"], "K3: x2 (verse, verse)", r"times|repeat", r"X2"),
               s("song-entry", ["turn SELECT 1"], "SELECT: END", r"entry", r"END", graphic="the cursor moves to the row (a highlight)"),
               s("song-add", ["turn K1 1"], "K1: an entry, pattern 2 (the chorus)", r"add", r"P02"),
               s("song-play", ["turn K4 1"], "K4 right: the song on", r"song", r"SONG"),
               s("play", ["press PLAY"], "it plays", r"play|start", r"", led=PLAYING), wait(3000)],
    "keepsafe": [s("pattern-new", ["down FX", "press SAVE", "up FX"], "FX held + SAVE: a copy kept in the pattern store", r"keep|kept|copy", r"KEPT"),
                 rowk(1, "black key 1: KICK"),
                 stepk([2, 3, 5], "kicks changed"),
                 s("track-knobs", ["turn K1 4"], "K1: LEN 16", r"len", r"LEN"),
                 rowk(2, "black key 2: SNARE"),
                 stepk([1, 2, 3, 4], "snares"), wait(1000),
                 s("pattern-browse", seqheld(["press SEL"]), "SEQ held + SEL: the stored patterns", r"stored|load", r"LOAD INTO"),
                 s("pattern-browse", ["press SEL"], "SEL: load the one shown", r"load", r"P1: ", press="SEL"), wait(2000)],
    "breakdown": [s("mute", seqheld(tap(BLACK[0]) + tap(BLACK[3])), "SEQ held + black keys 1 and 4: KICK and CL HAT muted", r"mute", r"MUTED"),
                  wait(2500, "the breakdown"),
                  s("mute", seqheld(tap(BLACK[0]) + tap(BLACK[3])), "SEQ held + black keys 1 and 4: back on", r"mute|\bon\b", r"\bON\b"),
                  wait(1000)],
}
UNREACHABLE = {"layer": "no factory patch of 1.43 has two instruments to layer (README)"}


def acts_of(route):
    return [a for st in route for a in st["acts"]]


def grade(goal, route):
    d = os.path.join(OUT, goal)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    pre = prefix(goal)
    open(os.path.join(d, "prefix.txt"), "w").write("".join(a + "\n" for a in pre))
    open(os.path.join(d, "actions.txt"), "w").write("".join(a + "\n" for a in pre + acts_of(route)))
    r = subprocess.run([sys.executable, GRADE, goal, d], capture_output=True, text=True)
    g = json.loads(r.stdout)
    return g["reached"], g["seen"]


def lines(scr):
    """A screen's texts as lines (texts at the same height joined): what a person reads as one line"""
    by = {}
    for y, x, t in scr:
        by.setdefault(y // 6, []).append((x, t))
    return [" ".join(t for _, t in sorted(v)) for _, v in sorted(by.items())]


PRINTED = {"PLAY": r"play|start|stop", "REC": r"rec", "SEQ": r"seq|step|pattern|beat|sequence", "SAVE": r"save|keep|kept",
           "HOME": r"back|home", "GLO": r"setting|global", "OCT-": r"octave", "OCT+": r"octave"}


def names(row):
    """The control names a row's gesture uses, as the screen would write them: its held button, then the acting parts"""
    g = row["gesture"]
    held = [] if not g.get("hold") else ["HELD:"] if g["hold"] in ("step", "row") else [g["hold"]]
    if g.get("first"):
        held = [g["first"]]
    do = []
    for p in g["do"]:
        if "button" in p:
            do.append(p["button"])
        elif "encoder" in p:
            do.append(p["encoder"])
        elif "knobs" in p:
            do.append("K" + p["knobs"] if p["knobs"] != "1234" else "K1-K4")
        else:
            do.append({"white": "WHITE", "black": "BLACK", "any": "KEYS", "keys": "KEYS", "chord": "KEYS", "top": "KEYS"}[p["key"]])
    return held, do


def named(line, name):
    if name == "K1-K4":
        return bool(re.search(r"\bK[1-4]\b", line))
    if name == "KEYS":
        return bool(re.search(r"\bKEYS?\b", line))
    return bool(re.search(r"(?<![A-Z0-9+-])" + re.escape(name) + r"(?![A-Z0-9])", line))


def questions(st, before, during, after, leds0, leds1):
    row = ROWS[st["ctl"]]
    g = row["gesture"]
    held, do = names(row)
    combo = bool(held) or g.get("how") in ("twice", "hold 1 s", "hold 2 s") or g.get("join") == "together"
    if st["press"]:
        held, do, combo = [], [st["press"]], False
    seen = before + during
    # B: the action is there to be seen
    if not combo:
        b = (True, "a labelled control on the panel")
    else:
        hit = [ln for ln in seen if all(named(ln, n) for n in held + do[:1])]
        if not hit and held == ["SEQ"] and SIDE_TITLE in seen:   # (SEQ's sidebar: the held button is its title)
            hit = ["%s / %s" % (SIDE_TITLE, ln) for ln in seen if named(ln, do[0])]
        b = (bool(hit), ("the screen names it: \"%s\"" % hit[0]) if hit else "a combination the screen does not name (%s)" % row["gestureText"])
    # C: the screen ties the control to the effect, or its printed name is the effect
    w = re.compile(st["words"], re.I) if st["words"] else None
    tie = [ln for ln in seen if w and w.search(ln) and any(named(ln, n) for n in do)]
    if not tie and st["rowpage"]:
        tie = ["(a row named for it, in its knob's colour) " + ln for ln in seen if w and w.search(ln)]
    printed = not combo and len(do) == 1 and do[0] in PRINTED and w and re.search(PRINTED[do[0]], st["words"].replace("\\b", ""), re.I)
    c = (bool(tie) or bool(printed), ("\"%s\"" % tie[0]) if tie else "its printed name says it" if printed else "no line ties %s to \"%s\"" % (row["gestureText"], st["what"]))
    # D: the feedback names the effect
    new = [ln for ln in after if ln not in before]
    fb = [ln for ln in new if st["fb"] and re.search(st["fb"], ln)]
    lit = [l for l in st["led"] or [] if l[1] in (leds1.get(l[0]) or "") and l[1] not in (leds0.get(l[0]) or "")]
    if fb or lit:
        d = (True, ("\"%s\"" % fb[0]) if fb else "the light: " + ", ".join("%s %s" % l for l in lit))
    elif st["graphic"]:
        d = (None, "not readable as text: " + st["graphic"])
    else:
        d = (False, "nothing on the screen names the result" + (" (expected /%s/)" % st["fb"] if st["fb"] else ""))
    a = (st["a"] is None, st["a"] or "the goal asks for it")
    return {"A": a, "B": b, "C": c, "D": d}


SIDE_TITLE = "SEQ HELD +"                          # messages.h MSG_SEQ_HELD


def help_state(st):
    """The controls sheet's state (help_ui.c help_state) from the simulator's state file: the page, step record, a live
    take (REC on a melodic track's SEQ page), the track's kind"""
    page = st["page"]
    if page == 5:
        return "menu"
    if page == 9:
        return "env"
    if page == 11:
        return "song"
    if page == 8:
        return "step" if st["step_record"] else "live" if st["recording"] and st["tracks"][0]["kind"] == "roll" else st["tracks"][0]["kind"]
    return "device"


def side_lines(scr, st):
    """SEQ's sidebar (#1932) as lines, when the screen shows it (its title or one of its words): its rows from controls.ts
    (EVERYWHERE's, then the state's, as help_ui.c seq_side_rows lists them; live_rec's only while REC records). Added to
    what the screen's text holds because the text loses the rows the SEQ grid lies under (the screen shows them all)"""
    seen = [t for _, _, t in scr]
    s = help_state(st)
    tabs = S.CONV["tabs"][s]
    rows = []
    for rid in tabs["everywhere"] + tabs["state"]:
        r = ROWS.get(rid)
        if r and r["gesture"].get("hold") == "SEQ" and rid not in rows and (r["when"] != "live_rec" or st["recording"]) and r["listed"]:
            rows.append(rid)
    if SIDE_TITLE not in seen and not any(ROWS[r]["side"].split(" ", 1)[1] in seen for r in rows):
        return []
    return [SIDE_TITLE] + [ROWS[r]["side"] for r in rows]


def walk(goal, route):
    pre = prefix(goal)
    done = list(pre)
    start = S.run(done)
    before, leds0 = lines(start["settled"]), start["leds"]
    seen0 = before
    out = []
    for st in route:
        during = []
        if st["ctl"]:
            g = ROWS[st["ctl"]]["gesture"]
            first = st["acts"][0]
            if g.get("hold") and (first.startswith("down ") or first.startswith("keydown ")):   # (held a moment, as a person
                held = S.run(done + [first, "wait 700"])
                during = lines(held["now"])                                                  # looks before going on)
                if first == "down SEQ":
                    during += side_lines(held["now"], held["state"])
        done += st["acts"]
        r = S.run(done)
        after = lines(r["now"]) + lines(r["settled"])
        q = questions(st, seen0, during, after, leds0, r["leds"]) if st["ctl"] else None
        out.append({"ctl": st["ctl"], "gesture": ROWS[st["ctl"]]["gestureText"] if st["ctl"] else "", "what": st["what"], "acts": st["acts"],
                    "before": before, "during": during, "after": lines(r["settled"]), "right_after": lines(r["now"]), "leds": r["leds"], "q": q})
        before, leds0 = lines(r["settled"]), r["leds"]
        seen0 = lines(r["now"]) + [ln for ln in before if ln not in lines(r["now"])]   # (a message right after, then the page settled)
    return {"start": lines(start["settled"]), "steps": out}


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    only = "--selftest" in sys.argv
    goals = args or list(ROUTES)
    bad, res = 0, {}
    for goal in goals:
        route = ROUTES[goal]
        reached, seen = grade(goal, route)
        bad += not reached
        n = sum(1 for st in route if st["ctl"])
        print("%-4s %-10s %2d steps %3d actions   %s" % ("ok" if reached else "MISS", goal, n, len(acts_of(route)), json.dumps(seen)[:160]))
        if only:
            continue
        w = walk(goal, route)
        res[goal] = {"title": GOALS[goal].get("title", goal), "text": GOALS[goal]["text"], "start": GOALS[goal]["start"], "reached": reached,
                     "actions": len(acts_of(route)), **w}
    if not only:
        for g, why in UNREACHABLE.items():
            res[g] = {"title": g, "text": GOALS[g]["text"], "start": GOALS[g]["start"], "reached": False, "unreachable": why, "steps": []}
        if not args:
            json.dump(res, open(os.path.join(HERE, "walkthrough.json"), "w"), indent=1)
            open(os.path.join(HERE, "walkthrough.json"), "a").write("\n")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
