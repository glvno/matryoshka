#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Proves grade.py's checks without an agent: for each goal, an owner's actions that reach it and actions that do not,
each played after the goal's prefix as a session in build/fm1_sim/selftest/, then graded.
  tools/fm1_sim/selftest.py [GOAL...]   exits 1 when a check says the wrong thing"""
import json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from goals import (BLACK, CHORDS, GOOD_RIFF, WHITE, chord, held_step, prefix, row, seqheld, step_entry, steps, tap)  # noqa: E402

OUT = os.path.join(HERE, "..", "..", "build", "fm1_sim", "selftest")
KIT909 = ["press HOME", "down HOME", "turn PRESET 17", "up HOME", "press SEQ"]
STEP = 115                      # a 1/16 step at 120 bpm, in the simulator's wait milliseconds


def live(keys, gap=4):          # keys played in time, one every gap steps
    return [a for k in keys for a in ["keydown %d" % k, "wait %d" % (STEP - 50), "keyup %d" % k, "wait %d" % (gap * STEP - STEP - 50)]]


ROCK = KIT909 + row(1) + steps([1, 9]) + row(2) + steps([5, 13]) + row(4) + steps([1, 3, 5, 7, 9, 11, 13, 15])
HOUSE4 = (row(1) + steps([1, 5, 9, 13]) + row(3) + steps([5, 13]) + row(4) + steps([3, 7, 11, 15]) + row(5) + steps([4, 8, 12, 16])   # (open hats on the
          # last 16th of each beat: the steps swing moves)
          + seqheld(["press OCT+", "press OCT+"]) + ["press OCT+", "press OCT+", "press OCT+"] + row(2) + steps([13, 14, 15, 16]) + row(6) + steps([11, 12]))
FILL = row(2) + steps([14, 15, 16]) + held_step(14, ["turn K4 1"]) + held_step(15, ["turn K4 1"]) + held_step(16, ["turn K4 1"])
BUSIER = seqheld(["press SAVE"]) + ["wait 2500"] + row(5) + steps([3, 7, 11, 15]) + row(2) + steps([8, 14, 16])
ARRANGE = ["press SEL", "turn K1 1", "turn K1 2", "turn SELECT 1", "turn K1 1", "turn K3 1", "turn SELECT 1", "turn K1 1", "turn K1 1",
           "turn SELECT 1", "turn K1 1", "turn K1 2", "turn SELECT 1", "turn K1 1", "turn SELECT -5"]
CHORD_STEPS = [a for c in CHORDS for a in chord(c, 100)[:1] + chord(c, 100)[2:] + ["press LFO"] * 3]
COUNTIN = ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press REC", "press PLAY", "wait 1800"] + live([8, 11, 13, 15]) + ["press REC"]
SWUNG8 = (["turn PRESET 1", "press REC"] + step_entry([8, 8, 11, 13, 15, 13, 11, 8]) + ["press REC", "turn K1 -8", "turn K2 -2", "turn K3 10"])   # P2: the riff at 1/8, swing 70 %
CHORUS_SONG = ["press SEL", "turn K1 1", "turn K1 -1", "turn K3 1", "turn SELECT 1", "turn K1 1", "turn K4 1", "press PLAY", "wait 3000"]
MELODY = [8, 10, 12, 13, 15, 13, 12, 10]
WAIT0, ODUB0 = 1115, 1795       # (when the first re-played chord and the overdub's first note fall: tuned by trying)
WILD = row(1) + steps([2, 3, 5]) + ["turn K1 4"] + row(2) + steps([1, 2, 3, 4]) + ["wait 1000"]

CASES = {   # goal: (actions that reach it, actions that do not)
    "patch": (["press HOME", "down HOME", "turn PRESET 2", "up HOME"], ["press HOME"]),
    "preset": (["press HOME", "turn PRESET 2"], ["press HOME"]),
    "tempo": (["press HOME", "down PLAY", "turn PRESET -20", "up PLAY"], ["press HOME", "down PLAY", "turn PRESET -19", "up PLAY"]),
    "rowboat": (["press HOME", "press SEQ", "press REC"] + step_entry([8, 8, 8, 10, 12]) + ["press REC", "press PLAY"],
                ["press HOME", "press SEQ", "press REC"] + step_entry([8, 8, 10, 10, 12]) + ["press REC", "press PLAY"]),
    "beat": (ROCK + ["press PLAY"], ROCK),
    "house": (HOUSE4 + ["turn K3 6", "press PLAY"], HOUSE4 + ["press PLAY"]),
    "rolls": (["turn K3 6"] + row(4) + held_step(15, ["turn PRESET 2"]) + steps([16]), ["turn K3 6"] + row(4) + held_step(3, ["turn PRESET 2"]) + steps([16])),
    "jam": (BUSIER + ["turn PRESET -1", "wait 2500", "turn PRESET 1", "wait 2500", "turn PRESET -1", "wait 2500"],
            BUSIER + ["turn PRESET -1", "wait 2500", "press PLAY", "turn PRESET 1", "press PLAY", "wait 2500", "turn PRESET -1", "wait 2500"]),
    "fill": (FILL + seqheld(["press FX", "press FX"]) + ["wait 3000"], ["down SEQ", "down FX", "wait 1500", "up FX", "up SEQ", "wait 1000"]),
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
    "chorus": (SWUNG8 + CHORUS_SONG, CHORUS_SONG),
    "keepsafe": (["down FX", "press SAVE", "up FX"] + WILD + seqheld(["press SEL"]) + ["press SEL", "wait 2000"], ["down FX", "press SAVE", "up FX"] + WILD),
    "breakdown": (seqheld(tap(BLACK[0]) + tap(BLACK[3])) + ["wait 2500"] + seqheld(tap(BLACK[0]) + tap(BLACK[3])) + ["wait 1000"],
                  seqheld(tap(BLACK[0])) + ["wait 2500"] + seqheld(tap(BLACK[0])) + ["wait 1000"]),
}
HOUSE1 = row(1) + steps([1, 5, 9, 13]) + row(3) + steps([5, 13]) + row(4) + steps([3, 7, 11, 15]) + row(5) + steps([4, 8, 12, 16])
COND_4_4 = 17                   # held step + K4 clicks from OFF to 4:4 (OFF, FILL, NOT FILL, PRE, NOT PRE, NEI, NOT NEI, 1ST, NOT 1ST, 1:2 ..)
ALT = {     # goal: other routes a musician might take: (name, actions, reaches it)
    "beat": [("Verona Drum 1 at 1/8, 8 steps", ["press HOME", "down HOME", "turn PRESET 19", "up HOME", "press SEQ", "turn K1 -8", "turn K2 -2"]
              + row(1) + steps([1, 5]) + row(5) + steps([3, 7]) + row(6) + steps(range(1, 9)) + ["press PLAY"], True),
             ("no snare", ROCK[:-len(row(4) + steps([1, 3, 5, 7, 9, 11, 13, 15]))] + ["press PLAY"], False)],
    "house": [("a song: P1 x3, P2 with the fill", HOUSE1 + ["turn K3 4"] + seqheld(["press SAVE"]) + row(2) + steps([13, 14, 15, 16])
               + held_step(16, ["turn PRESET 2"]) + ["press SEL", "turn K1 1", "turn K1 -1", "turn K3 1", "turn SELECT 1", "turn K1 1",
                                                      "turn K1 -1", "turn SELECT 1", "turn K1 1", "turn K4 1", "press PLAY"], True),
              ("one bar, a 4:4 fill condition", HOUSE1 + ["turn K3 4"] + row(2) + steps([14, 15, 16])
               + [a for k in (14, 15, 16) for a in held_step(k, ["turn K4 %d" % COND_4_4])] + ["press PLAY"], True),
              ("one bar looping, no fill", HOUSE1 + ["turn K3 4", "press PLAY"], False),
              ("SWING set, but every hat on an eighth note (nothing moves)", HOUSE4[:HOUSE4.index("keydown %d" % BLACK[4])] + HOUSE4[HOUSE4.index("keydown %d" % BLACK[4]) + 10:]
               + ["turn K3 6", "press PLAY"], False)],
    "rolls": [("16th hats in the last beat", ["turn K3 6"] + row(4) + steps([13, 14, 16]), True),
              ("the roll, no shuffle", row(4) + held_step(15, ["turn PRESET 2"]), False)],
    "jam": [("a song alternating them", BUSIER + ["press SEL", "turn K1 1", "turn K1 -1", "turn SELECT 1", "turn K1 1", "turn K4 1", "wait 9000"], True),
            ("switched once", BUSIER + ["turn PRESET -1", "wait 5000"], False)],
    "fill": [("held over the bar's end", FILL + ["wait 1000", "down SEQ", "down FX", "wait 700", "up FX", "up SEQ", "wait 2500"], True),
             ("a fill pattern for one pass", seqheld(["press SAVE"]) + ["wait 2500"] + row(2) + steps([13, 14, 15, 16]) + ["turn PRESET -1", "wait 3000"], True),
             ("the fill pattern left playing", seqheld(["press SAVE"]) + ["wait 2500"] + row(2) + steps([13, 14, 15, 16]) + ["wait 3000"], False)],
    "arrange": [("separate entries, the break copied to P4, play once", ["turn PRESET 2"] + seqheld(["press SAVE"])
                 + ["press SEL", "turn K1 1", "turn K1 -1", "turn SELECT 1", "turn K1 1", "turn K1 -3", "turn SELECT 1", "turn K1 1", "turn K1 -3",
                    "turn SELECT 1", "turn K1 1", "turn K1 -2", "turn SELECT 1", "turn K1 1", "turn SELECT 1", "turn K1 1", "turn K1 -3",
                    "turn SELECT -5", "turn K4 1"] + seqheld(["press PLAY"]) + ["wait 3000"], True),
                ("the order wrong", ARRANGE[:2] + ["turn K1 1"] + ARRANGE[3:] + ["turn K4 1", "press PLAY", "wait 3000"], False)],
    "skip": [("the verse's repeats cut to one", ["turn SELECT 1", "turn K3 -2", "wait 6000"], True),
             ("the verse entry made the chorus", ["turn SELECT 1", "turn K1 1", "wait 4000"], True)],
    "fixnote": [("undone, entered again", seqheld(["press GLO"]) + ["press PLAY", "press REC"] + step_entry(GOOD_RIFF) + ["press REC", "press PLAY"], True),
                ("entered again a step late", seqheld(["press GLO"]) + ["press PLAY", "press REC", "press LFO"] + step_entry(GOOD_RIFF[:-1]) + ["press REC", "press PLAY"], False)],
    "tighten": [("played again with QUANTIZE 100 %", seqheld(["press GLO"]) + ["press GLO", "turn ALGO 1", "turn K1 -2", "press SEQ", "press REC"]
                 + [a for c, w in zip(CHORDS, [WAIT0, 230, 230, 230]) for a in ["wait %d" % w] + chord(c, 130)] + ["press REC"], True),
                ("played again, QUANTIZE still OFF", seqheld(["press GLO"]) + ["press REC"]
                 + [a for c, w in zip(CHORDS, [WAIT0 + 40, 250, 190, 260]) for a in ["wait %d" % w] + chord(c, 130)] + ["press REC"], False)],
    "octave": [("the melody, then the octave line overdubbed live", ["press HOME", "press SEQ", "press REC"] + step_entry(sum(([k, None] for k in MELODY), []))
                + ["press REC", "press PLAY", "wait %d" % ODUB0, "press REC"] + live([k + 12 for k in MELODY], 2) + ["press REC"], True)],
    "overdub": [("cleared, the bassline entered again, overdubbed", seqheld(["press REC", "press REC"]) + ["press PLAY", "press REC"] + step_entry(GOOD_RIFF)
                 + ["press REC", "press PLAY", "wait 200", "press REC"] + live([20, 22, 24, 25], 2) + ["press REC"], True),
                ("erased as it plays", ["press REC", "wait 100"] + seqheld(["press LFO", "wait 2500"]) + ["press REC"] + live([20, 22, 24, 25], 2), False)],
    "countin": [("REC on the device page", ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press HOME", "press REC", "wait 1800"] + live([8, 11, 13, 15]) + ["press REC"], True),
                ("in step record, note by note", ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press REC"] + step_entry([8, 11, 13, 15]) + ["press REC", "press PLAY"], False)],
    "chorus": [("separate entries", SWUNG8 + ["press SEL", "turn K1 1", "turn K1 -1", "turn SELECT 1", "turn K1 1", "turn K1 -1",
                                             "turn SELECT 1", "turn K1 1", "turn K4 1", "press PLAY", "wait 3000"], True),
               ("swung by hand: the off-beats a 16th late", ["turn PRESET 1", "press REC"] + step_entry([8, None, None, 8, 11, None, None, 13, 15, None, None, 13, 11, None, None, 8])
                + ["press REC"] + CHORUS_SONG, True),
               ("a copy with SWING 62 % at 1/16 (its eighth notes do not move)", seqheld(["press SAVE"]) + ["turn K3 6"] + CHORUS_SONG, False),
               ("the riff at double speed (16ths), swung", ["turn PRESET 1", "press REC"] + step_entry([8, 8, 11, 13, 15, 13, 11, 8] * 2) + ["press REC", "turn K3 10"] + CHORUS_SONG, False)],
    "keepsafe": [("a copy to wreck, then back to pattern 1", seqheld(["press SAVE"]) + ["wait 2500"] + WILD + ["turn PRESET -1", "wait 2500"], True),
                 ("a copy wrecked straight away (the edits land in pattern 1)", seqheld(["press SAVE"]) + WILD + ["turn PRESET -1", "wait 2500"], False)],
    "breakdown": [("the clap soloed", seqheld(tap(WHITE[2])) + ["wait 2500"] + seqheld(tap(WHITE[2])) + ["wait 1000"], True),
                  ("a clap-only pattern and back", seqheld(["press SAVE"]) + ["wait 2500"] + row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15])
                   + ["wait 2500", "turn PRESET -1", "wait 2500"], True),
                  ("the kick and hats taken out by hand, then put back", row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + ["wait 2500"]
                   + row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + ["wait 1000"], True),
                  ("taken out, never put back", row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + ["wait 2500"], False),
                  ("the whole track muted (from a device page)", ["press HOME"] + seqheld(tap(BLACK[0])) + ["wait 2500"] + seqheld(tap(BLACK[0])) + ["wait 1000"], False)],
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
        runs = [("pass", CASES[goal][0], True), ("fail", CASES[goal][1], False)] + ALT.get(goal, [])
        for i, (kind, acts, want) in enumerate(runs):
            got, seen = session(goal, "%d" % i, acts)
            ok = got == want
            bad += not ok
            print("%-4s %-10s %-5s %-48s reached=%-5s %s" % ("ok" if ok else "BAD", goal, "pass" if want else "fail", kind, got, json.dumps(seen)[:220]))
    print("layer: not proved (no factory patch of 1.43 has two instruments to layer)" if "layer" not in names else "")
    sys.exit(1 if bad else 0)


main()
