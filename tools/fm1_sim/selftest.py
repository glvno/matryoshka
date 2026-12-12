#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Proves grade.py's checks without an agent: for each goal, an owner's actions that reach it and actions that do not,
each played after the goal's prefix as a session in build/fm1_sim/selftest/, then graded.
  tools/fm1_sim/selftest.py [GOAL...]   exits 1 when a check says the wrong thing"""
import json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from goals import (BLACK, CHORDS, GOALS, WHITE, chord, held_step, prefix, row, seqheld, step_entry, steps, tap)  # noqa: E402

OUT = os.path.join(HERE, "..", "..", "build", "fm1_sim", "selftest")
KIT909 = ["press HOME", "down HOME", "turn PRESET 17", "up HOME", "press SEQ"]
STEP = 115                      # a 1/16 step at 120 bpm, in the simulator's wait milliseconds


def live(keys, gap=4):          # keys played in time, one every gap steps
    return [a for k in keys for a in ["keydown %d" % k, "wait %d" % (STEP - 50), "keyup %d" % k, "wait %d" % (gap * STEP - STEP - 50)]]


ROCK = KIT909 + row(1) + steps([1, 9]) + row(2) + steps([5, 13]) + row(4) + steps([1, 3, 5, 7, 9, 11, 13, 15])
HOUSE4 = (row(1) + steps([1, 5, 9, 13]) + row(3) + steps([5, 13]) + row(4) + steps([3, 7, 11, 15])
          + seqheld(["press OCT+", "press OCT+"]) + ["press OCT+", "press OCT+", "press OCT+"] + row(2) + steps([13, 14, 15, 16]) + row(6) + steps([11, 12]))
FILL = row(2) + steps([14, 15, 16]) + held_step(14, ["turn K4 1"]) + held_step(15, ["turn K4 1"]) + held_step(16, ["turn K4 1"])
BUSIER = seqheld(["press SAVE"]) + ["wait 2500"] + row(5) + steps([3, 7, 11, 15]) + row(2) + steps([8, 14, 16])
ARRANGE = ["press SEL", "turn K1 1", "turn K1 2", "turn SELECT 1", "turn K1 1", "turn K3 1", "turn SELECT 1", "turn K1 1", "turn K1 1",
           "turn SELECT 1", "turn K1 1", "turn K1 2", "turn SELECT 1", "turn K1 1", "turn SELECT -5"]
CHORD_STEPS = [a for c in CHORDS for a in chord(c, 100)[:1] + chord(c, 100)[2:] + ["press LFO"] * 3]
COUNTIN = ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press REC", "press PLAY", "wait 1800"] + live([8, 11, 13, 15]) + ["press REC"]
CHORUS_SONG = ["press SEL", "turn K1 1", "turn K1 -1", "turn K3 1", "turn SELECT 1", "turn K1 1", "turn K4 1", "press PLAY", "wait 3000"]
WILD = row(1) + steps([2, 3, 5]) + ["turn K1 4"] + row(2) + steps([1, 2, 3, 4]) + ["wait 1000"]

CASES = {   # goal: (actions that reach it, actions that do not)
    "patch": (["press HOME", "down HOME", "turn PRESET 2", "up HOME"], ["press HOME"]),
    "preset": (["press HOME", "turn PRESET 2"], ["press HOME"]),
    "tempo": (["press HOME", "down PLAY", "turn PRESET -20", "up PLAY"], ["press HOME", "down PLAY", "turn PRESET -19", "up PLAY"]),
    "rowboat": (["press HOME", "press SEQ", "press REC"] + step_entry([8, 8, 8, 10, 12]) + ["press REC", "press PLAY"],
                ["press HOME", "press SEQ", "press REC"] + step_entry([8, 8, 10, 10, 12]) + ["press REC", "press PLAY"]),
    "beat": (ROCK + ["press PLAY"], ROCK),
    "house": (HOUSE4 + ["turn K3 6", "press PLAY"], HOUSE4 + ["press PLAY"]),
    "rolls": (["turn K3 6"] + row(4) + held_step(15, ["turn PRESET 2"]), ["turn K3 6"] + row(4) + held_step(3, ["turn PRESET 2"])),
    "jam": (BUSIER + ["turn PRESET -1", "wait 2500", "turn PRESET 1", "wait 2500", "turn PRESET -1", "wait 2500"],
            BUSIER + ["turn PRESET -1", "wait 2500", "press PLAY", "turn PRESET 1", "press PLAY", "wait 2500", "turn PRESET -1", "wait 2500"]),
    "fill": (FILL + seqheld(["press FX", "press FX"]) + ["wait 3000"], FILL + ["down SEQ", "down FX", "wait 1500", "up FX", "up SEQ", "wait 1000"]),
    "arrange": (ARRANGE + ["turn K4 1", "press PLAY", "wait 3000"], ARRANGE + ["press PLAY", "wait 3000"]),
    "skip": (["turn SELECT 2", "press LFO", "wait 6000"], ["wait 6000"]),
    "fixnote": (["down REC"] + tap(WHITE[8]) + ["up REC"] + tap(15) + ["press REC"],
                ["down REC"] + tap(WHITE[9]) + ["up REC"] + tap(15) + ["press REC"]),
    "tighten": (seqheld(["press GLO"]) + ["press PLAY", "press REC"] + CHORD_STEPS + ["press REC", "press PLAY"],
                seqheld(["press GLO"]) + ["press PLAY", "press REC"] + CHORD_STEPS[:4] + CHORD_STEPS[8:] + ["press REC", "press PLAY"]),
    "octave": (["press HOME", "press SEQ", "press REC"] + [a for k in [8, 10, 12, 13, 15, 13, 12, 10] for a in chord([k, k + 12], 100)[:1] + chord([k, k + 12], 100)[2:]] + ["press REC", "press PLAY"],
               ["press HOME", "press SEQ", "press REC"] + step_entry([8, 10, 12, 13, 15, 13, 12, 10]) + ["press REC", "press PLAY"]),
    "overdub": (seqheld(["press GLO"]) + ["press REC", "wait 200"] + live([20, 22, 24, 25], 2) + ["press REC"],
                ["press REC", "wait 200"] + live([20, 22, 24, 25], 2) + ["press REC"]),
    "countin": (COUNTIN, [a for a in COUNTIN if a != "turn K3 1"]),
    "chorus": (seqheld(["press SAVE"]) + ["turn K3 6"] + CHORUS_SONG, ["turn K3 6"] + seqheld(["press SAVE"]) + CHORUS_SONG),
    "keepsafe": (["down FX", "press SAVE", "up FX"] + WILD + seqheld(["press SEL"]) + ["press SEL", "wait 2000"], ["down FX", "press SAVE", "up FX"] + WILD),
    "breakdown": (seqheld(tap(BLACK[0]) + tap(BLACK[3])) + ["wait 2500"] + seqheld(tap(BLACK[0]) + tap(BLACK[3])) + ["wait 1000"],
                  seqheld(tap(BLACK[0])) + ["wait 2500"] + seqheld(tap(BLACK[0])) + ["wait 1000"]),
}


def session(goal, kind, acts):
    d = os.path.join(OUT, goal + "-" + kind)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    pre = prefix(goal)
    open(os.path.join(d, "prefix.txt"), "w").write("".join(a + "\n" for a in pre))
    open(os.path.join(d, "actions.txt"), "w").write("".join(a + "\n" for a in pre + acts))
    r = subprocess.run([sys.executable, os.path.join(HERE, "grade.py"), goal, d], capture_output=True, text=True)
    g = json.loads(r.stdout)
    return g["reached"], g["seen"]


def main():
    names = sys.argv[1:] or list(CASES)
    bad = 0
    for goal in names:
        for kind, want in (("pass", True), ("fail", False)):
            got, seen = session(goal, kind, CASES[goal][0 if want else 1])
            ok = got == want
            bad += not ok
            print("%-4s %-10s %-4s reached=%-5s %s" % ("ok" if ok else "BAD", goal, kind, got, json.dumps(seen)[:300]))
    print("layer: not proved (no factory patch of 1.43 has two instruments to layer)" if "layer" not in names else "")
    sys.exit(1 if bad else 0)


main()
