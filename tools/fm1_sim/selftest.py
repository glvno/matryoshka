#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Proves grade.py's checks without an agent: for each goal, an owner's actions that reach it and actions that do not,
each played after the goal's prefix as a session in build/fm1_sim/selftest/, then graded.
Each goal's routes are its layout's gestures (goals.py layout): a LEGACY goal's run on LEGACY's controls, marked
(LEGACY) in the output. The owner's senses, the bounded owner, hearing and the side-by-side sessions are proved on
LEGACY goals' prefixes, so on LEGACY too (marked so); MODERN's own checks are its goals' routes and its sheet.
  tools/fm1_sim/selftest.py [GOAL...]   exits 1 when a check says the wrong thing"""
import json, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from goals import (BLACK, CHORDS, GOOD_RIFF, WHITE, chord, held_step, layout, prefix, row, seqheld, step_entry, steps, tap)  # noqa: E402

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


def pick(n):                    # MODERN: PLAY held + black key n, pattern n (D-1990)
    return ["down PLAY"] + tap(BLACK[n - 1]) + ["up PLAY"]


BEAT_A = ["press SEQ"] + row(1) + steps([1, 9]) + row(3) + steps([5, 13])   # (MODERN, from the 909 KIT's device page: kick 1, 3; clap 2, 4)
BEAT_B = row(1) + steps([4, 7, 11]) + row(4) + steps(range(1, 17, 2))       # (the pattern in view changed: more kicks, eighth hats)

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
    # MODERN (the 2026-12-18 study): PLAY held + black key n picks pattern n (D-1990); a pattern the track has not got plays
    # pattern 1 until an edit makes it from that (COPY OF 01); SEQ held + a black key on a drum grid mutes that row
    "twobeats": (BEAT_A + ["press PLAY", "wait 2500"] + pick(2) + ["wait 2500"] + BEAT_B + ["wait 2500"] + pick(1) + ["wait 2500"],
                 BEAT_A + ["press PLAY", "wait 2500"] + pick(2) + ["wait 2500"] + BEAT_B + ["wait 2500"]),
    "hatsout": (["turn K3 6"] + seqheld(tap(BLACK[3])) + ["wait 2500"] + seqheld(tap(BLACK[3])) + ["wait 1000"],
                seqheld(tap(BLACK[3])) + ["wait 2500"] + seqheld(tap(BLACK[3])) + ["wait 1000"]),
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
    "countin": [("played along (play_along) after the count-in", ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press HOME", "press REC",
                                                                    "phrase bar 1:0.5:8;2:0.5:11;3:0.5:13;4:0.5:15;5:0.5:8", "press REC"], True),
                ("play once's count-in (SEQ + PLAY) from step record, then played along", ["press SEQ", "press REC", "down SEQ", "press PLAY", "up SEQ",
                                                                                          "phrase bar 1:0.5:8;2:0.5:11;3:0.5:13;4:0.5:15;5:0.5:8", "press REC"], True),
                ("the same with SEQ still held: the keys solo and mute tracks, nothing recorded", ["press SEQ", "press REC", "down SEQ", "press PLAY",
                                                                                                   "phrase bar 1:0.5:8;2:0.5:11;3:0.5:13;4:0.5:15", "up SEQ", "press REC"], False),
                ("REC on the device page", ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press HOME", "press REC", "wait 1800"] + live([8, 11, 13, 15]) + ["press REC"], True),
                ("in step record, note by note", ["press HOME", "press GLO", "turn K3 1", "press SEQ", "press REC"] + step_entry([8, 11, 13, 15]) + ["press REC", "press PLAY"], False)],
    "chorus": [("separate entries", SWUNG8 + ["press SEL", "turn K1 1", "turn K1 -1", "turn SELECT 1", "turn K1 1", "turn K1 -1",
                                             "turn SELECT 1", "turn K1 1", "turn K4 1", "press PLAY", "wait 3000"], True),
               ("swung by hand: the off-beats a 16th late", ["turn PRESET 1", "press REC"] + step_entry([8, None, None, 8, 11, None, None, 13, 15, None, None, 13, 11, None, None, 8])
                + ["press REC"] + CHORUS_SONG, True),
               ("a copy with SWING 62 % at 1/16 (its eighth notes do not move)", seqheld(["press SAVE"]) + ["turn K3 6"] + CHORUS_SONG, False),
               ("the riff at double speed (16ths), swung", ["turn PRESET 1", "press REC"] + step_entry([8, 8, 11, 13, 15, 13, 11, 8] * 2) + ["press REC", "turn K3 10"] + CHORUS_SONG, False)],
    "keepsafe": [("a copy to wreck, then back to pattern 1", seqheld(["press SAVE"]) + ["wait 2500"] + WILD + ["turn PRESET -1", "wait 2500"], True),
                 ("a copy wrecked straight away (#1927: the edits land in the copy, playing at once)", seqheld(["press SAVE"]) + WILD + ["turn PRESET -1", "wait 2500"], True)],
    "twobeats": [("a copy on TRACKS (SAVE held + white key 2), edited, switched there and back", BEAT_A + ["press PLAY", "wait 2500", "press ENV", "down SAVE"]
                  + tap(WHITE[1]) + ["up SAVE", "press ENV"] + pick(2) + ["wait 2500"] + BEAT_B + ["wait 2500"] + pick(1) + ["wait 2500"] + pick(2) + ["wait 2500"], True),
                 ("pattern 2 picked but never changed: the same beat twice", BEAT_A + ["press PLAY", "wait 2500"] + pick(2) + ["wait 2500"] + pick(1) + ["wait 2500"], False),
                 ("switched while stopped, not while it plays", BEAT_A + ["press PLAY", "wait 2500", "press PLAY"] + pick(2) + BEAT_B + ["press PLAY", "wait 2500", "press PLAY"]
                  + pick(1) + ["press PLAY", "wait 2500"], False),
                 ("the first beat changed into the second (one pattern)", BEAT_A + ["press PLAY", "wait 2500"] + BEAT_B + ["wait 2500"] + BEAT_B + ["wait 2500"], False)],
    "hatsout": [("the hats taken out by hand and put back", ["turn K3 6"] + row(4) + steps(range(1, 17)) + ["wait 2500"] + steps(range(1, 17)) + ["wait 1000"], True),
                ("the hats muted, never back", ["turn K3 6"] + seqheld(tap(BLACK[3])) + ["wait 2500"], False),
                ("the whole track muted (SEQ held + black key 1 on a device page)", ["turn K3 6", "press HOME"] + seqheld(tap(BLACK[0])) + ["wait 2500"]
                 + seqheld(tap(BLACK[0])) + ["wait 1000"], False),
                ("the hats' row cleared for good", ["turn K3 6"] + row(4) + steps(range(1, 17)) + ["wait 2500"], False),
                ("stopped for the breakdown", ["turn K3 6", "press PLAY"] + seqheld(tap(BLACK[3])) + ["press PLAY", "wait 2500"]
                 + seqheld(tap(BLACK[3])) + ["wait 1000"], False)],
    "breakdown": [("the clap soloed", seqheld(tap(WHITE[2])) + ["wait 2500"] + seqheld(tap(WHITE[2])) + ["wait 1000"], True),
                  ("a clap-only pattern and back", seqheld(["press SAVE"]) + ["wait 2500"] + row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15])
                   + ["wait 2500", "turn PRESET -1", "wait 2500"], True),
                  ("the kick and hats taken out by hand, then put back", row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + ["wait 2500"]
                   + row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + ["wait 1000"], True),
                  ("taken out, never put back", row(1) + steps([1, 5, 9, 13]) + row(4) + steps([3, 7, 11, 15]) + ["wait 2500"], False),
                  ("the whole track muted (from a device page)", ["press HOME"] + seqheld(tap(BLACK[0])) + ["wait 2500"] + seqheld(tap(BLACK[0])) + ["wait 1000"], False)],
}


def legacy_env(on):
    """The simulators this process starts on LEGACY's controls (on) or MODERN's (goals.py use_layout's variable)"""
    if on:
        os.environ["FM1_SIM_LAYOUT"] = "legacy"
    else:
        os.environ.pop("FM1_SIM_LAYOUT", None)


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


def play_along():
    """play_along (server.py's `phrase` line): a steady hand lands on the steps a person means, counted in or punching in
    over what plays; with no beat it starts at once; a person's hand spreads its notes but never by more than a step"""
    sim = os.path.join(HERE, "..", "..", "build", "fm1_sim", "fm1_sim")
    d = os.path.join(OUT, "senses-along")
    os.makedirs(d, exist_ok=True)

    def take(acts, steady):
        open(d + "/a.txt", "w").write("\n".join(acts) + "\n")
        subprocess.run([sim, d + "/a.txt", d + "/s.ppm", d + "/s.json"], env=dict(os.environ, **({"FM1_SIM_STEADY": "1"} if steady else {})))
        st = json.load(open(d + "/s.json"))
        t = st["tracks"][0]
        return st["phrase_start"], [(n["s"], n["n"], n["m"]) for n in t["patterns"][str(t["playing"])]["notes"]]
    ph = "phrase bar 1:0.5:8;2:0.5:11;3:0.5:13;4:0.5:15"
    q_off = ["press HOME", "press GLO", "turn ALGO 1", "turn K1 2"]          # (QUANTIZE OFF: the timing kept as played)
    out = []
    for bpm in (0, -30, 60):
        pre = ["press HOME"] + (["down PLAY", "turn PRESET %d" % bpm, "up PLAY"] if bpm else []) + q_off + ["turn ALGO -1", "turn K3 1"]
        came, notes = take(pre + ["press SEQ", "press HOME", "press REC", ph, "press REC"], True)
        out.append(("play along, counted in at %d bpm: a steady hand on beats 1-4 lands on steps 1, 5, 9, 13" % (120 + bpm),
                    came == "count-in" and [x[0] for x in notes] == [0, 4, 8, 12] and all(abs(x[2]) <= 1 for x in notes), str(notes)))
    came, notes = take(q_off + ["press SEQ", "press REC", "down SEQ", "press PLAY", "up SEQ", ph, "press REC"], True)
    out.append(("play along after play once's count-in (SEQ + PLAY, from step record): on the steps meant", came == "count-in"
                and [x[0] for x in notes] == [0, 4, 8, 12] and all(abs(x[2]) <= 1 for x in notes), str(notes)))
    came, notes = take(prefix("chorus") + q_off + ["press SEQ", "press PLAY", "wait 700", "press REC",
                                                   "phrase bar 1:0.5:20;2:0.5:22;3:0.5:24;4:0.5:25", "press REC"], True)
    top = [x for x in notes if x[1] > 70]
    out.append(("play along, punching in over the bassline: on the next bar line's beats", came == "bar" and [x[0] for x in top] == [0, 4, 8, 12]
                and all(abs(x[2]) <= 1 for x in top), str(notes)))
    came, notes = take(["press HOME"] + q_off + ["press SEQ", "press PLAY", "wait 700", "press REC", ph, "press REC"], True)
    out.append(("play along with nothing playing: no beat to hear, it starts at once", came == "no beat", came))
    # (a sonnet countin session, 2026-12-13: a play once count-in cancelled, PLAY on an empty pattern, REC: the clicks were
    # heard 1.5 s before, but no bar line of what runs; play along must not find the engine's silent bar line)
    came, notes = take(["press HOME", "press SEQ", "down SEQ", "press PLAY", "up SEQ", "press REC", "press REC", "press PLAY", "listen 2000",
                        "press PLAY", "press PLAY", "down SEQ", "up SEQ", "press SEQ", "press REC", "press PLAY", "press PLAY", "down SEQ",
                        "press PLAY", "up SEQ", "press REC", "press PLAY", "listen 1500", "press PLAY", "press REC", "down SEQ", "press PLAY",
                        "press PLAY", "up SEQ", "press REC", "press PLAY", "press PLAY", "press REC", ph], True)
    out.append(("play along running an empty pattern after a cancelled count-in's clicks: no beat, it starts at once (not on the silent bar line)",
                came == "no beat" and [x[0] for x in notes] != [0, 4, 8, 12], "%s %s" % (came, notes)))
    came, _ = take(prefix("rolls") + seqheld(tap(BLACK[0]) + tap(BLACK[2]) + tap(BLACK[3])) + ["wait 2000", ph], True)
    out.append(("play along over a drum track with every playing row muted: no beat to hear", came == "no beat", came))
    came, _ = take(prefix("rolls") + seqheld(tap(BLACK[0]) + tap(BLACK[3])) + ["wait 2000", ph], True)
    out.append(("... with the clap still playing: its bar line", came == "bar", came))
    spread, far = 0, 0
    for i in range(20):                             # (a person's hand: 20 takes, each its own spread)
        came, notes = take(prefix("chorus")[:1] * (i + 1) + prefix("chorus")[1:] + q_off + ["press SEQ", "press PLAY", "wait 700", "press REC",
                                                                                           "phrase bar 1:0.5:20;2:0.5:22;3:0.5:24;4:0.5:25", "press REC"], False)
        top = [x for x in notes if x[1] > 70]
        spread += sum(1 for x in top if x[2])
        far += sum(1 for x in top if min(abs(x[0] + x[2] / 24 - s_) for s_ in (0, 4, 8, 12, 16)) > 1)
    out.append(("a person's hand: notes spread off the grid, none more than a step from where it was meant", spread >= 20 and not far, "spread %d far %d" % (spread, far)))
    return out


def senses():
    """The owner's senses through server.py itself (MCP on stdio, a throwaway session): the lights, hearing after every
    action, keys named by note, and the manual (with it, and without for --no-manual). Each: (what, ok, what it said)"""
    pre = os.path.join(OUT, "senses-prefix.txt")
    os.makedirs(OUT, exist_ok=True)
    open(pre, "w").write("".join(a + "\n" for a in prefix("chorus")))   # (MONOLITH D's bassline in pattern 1, stopped)
    calls = [("look", {}), ("press", {"button": "PLAY", "expect": "-"}), ("press", {"button": "HOME", "expect": "-"}), ("press", {"button": "OCT+", "expect": "-"}),
             ("play_key", {"keys": ["C5"], "expect": "-"}), ("play_key", {"keys": ["C4"], "expect": "-"}), ("press", {"button": "OCT-", "expect": "-"}),
             ("play_key", {"keys": ["F3"], "expect": "-"}), ("press", {"button": "GLO", "expect": "-"}), ("press", {"button": "PLAY", "expect": "-"}),
             ("play_along", {"notes": [{"keys": ["C4", "E4"], "beat": 1, "length": 0.5}, {"keys": ["white 5"], "beat": 2.5, "length": 1}], "start": "next bar line", "expect": "-"}),
             ("play_along", {"notes": [{"keys": ["C9"], "beat": 1, "length": 0.5}], "start": "now", "expect": "-"}),
             ("hold", {"button": "SEQ", "expect": "-"}), ("key_down", {"keys": ["C4"], "expect": "-"}), ("key_up", {"keys": ["C4"], "expect": "-"}),
             ("release", {"button": "SEQ", "expect": "-"}), ("hold", {"button": "SEQ", "expect": "-"}), ("press", {"button": "SEQ", "expect": "-"})]
    req = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {}}]
    req += [{"jsonrpc": "2.0", "id": i + 1, "method": "tools/call", "params": {"name": t, "arguments": a}} for i, (t, a) in enumerate(calls)]
    env = dict(os.environ, FM1_SIM_SESSION_NAME="selftest-senses", FM1_SIM_PREFIX=pre)
    shutil.rmtree(os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions", "selftest-senses"), ignore_errors=True)
    r = subprocess.run([sys.executable, os.path.join(HERE, "server.py")], input="".join(json.dumps(x) + "\n" for x in req),
                       capture_output=True, text=True, env=env)
    said = {}
    for ln in r.stdout.splitlines():
        m = json.loads(ln)
        if m.get("id"):
            said[m["id"]] = " | ".join(c["text"] for c in m["result"]["content"] if c["type"] == "text")
    log = [json.loads(ln) for ln in open(os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions", "selftest-senses", "log.jsonl"))]
    act = [l for l in open(os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions", "selftest-senses", "actions.txt")).read().splitlines()]
    quiet = lambda t: "A sequence plays" not in t and ("you hear: silence" in t or "dying away, then silence" in t)
    out = [("stopped: PLAY red, silence going on", "PLAY red" in said[1] and quiet(said[1]), said[1]),
           ("PLAY pressed: PLAY green, the bassline heard going on", "PLAY green, breathing" in said[2] and "A sequence plays these, in order: C4" in said[2], said[2]),
           ("OCT+: its light glows (one octave up, oct_leds.h)", "glowing dimly: OCT+" in said[4] and "OCT+" not in said[3], said[4]),
           ("at OCT+ 1, C5 is key 8 and C4 is no key", "keysdown 8" in act and "no key C4" in said[6], said[6]),
           ("back at octave 0, F3 is key 1", act.count("keysdown 1") == 1, said[8]),
           ("GLO's light lit on its page", "lit: GLO" in said[9], said[9]),
           ("PLAY again: red, the music stops (a tail dies away)", "PLAY red" in said[10] and quiet(said[10]), said[10]),
           ("play_along, nothing playing: told it started at once, and played (keys 8 and 12, then 8)",
            "no beat to play along with" in said[11] and any(a.startswith("phrase bar 1:0.5:8,12;2.5:1:8") for a in act), said[11]),
           ("play_along refuses a note no key plays, and plays nothing", "Nothing happened: each note needs 1 to 10 keys" in said[12], said[12]),
           ("play_along: told what it heard while it played", "While you played, you hear: sound" in said[11], said[11]),
           ("the hands: SEQ held, then a key too, then the key let go, then nothing", "holding down: SEQ." in said[13]
            and "holding down: SEQ, white key 5 (C4)." in said[14] and "holding down: SEQ." in said[15] and "holding down" not in said[16], said[14]),
           ("every action logs its lights and hearing", all(e.get("lights") and e.get("around") for e in log if e["tool"] != "start"), ""),
           ("SEQ held, then pressed: the press lets it go, and the hands feel it", "holding down: SEQ." in said[17] and "holding down" not in said[18], said[18])]
    def feel(acts):                                 # what a listen hears of the timing (fm1_sim's feel line)
        d = os.path.join(OUT, "senses-feel")
        os.makedirs(d, exist_ok=True)
        open(d + "/a.txt", "w").write("\n".join(acts + ([] if acts[-1].startswith("listen") else ["listen 2500"])) + "\n")
        subprocess.run([os.path.join(HERE, "..", "..", "build", "fm1_sim", "fm1_sim"), d + "/a.txt", d + "/s.ppm", d + "/s.json", d + "/h.txt"])
        return open(d + "/h.txt").read().split("feel: ")[-1].strip()
    hat16 = prefix("beat") + KIT909 + row(4) + steps(range(1, 17))
    out += [("a shuffle heard on 16th hats", feel(hat16 + ["turn K3 6", "press PLAY"]).startswith("swung"), ""),
            ("straight 16ths heard even", feel(hat16 + ["press PLAY"]).startswith("even"), ""),
            ("SWING on eighth notes heard even (it moves nothing)", feel(KIT909 + row(4) + steps(range(1, 17, 2)) + ["turn K3 6", "press PLAY"]).startswith("even"), ""),
            ("a sloppy live take heard loose", feel(prefix("tighten")).startswith("loose"), ""),
            ("bar by bar: SWING on eighth-note hats, a 16th roll in bar 4: only bar 4 swings",
             feel(KIT909 + row(4) + steps([3, 7, 11, 15]) + seqheld(["press OCT+", "press OCT+"]) + ["press OCT+"] * 3 + row(2) + steps([13, 14, 15, 16])
                  + ["turn K3 6", "press PLAY", "wait 10", "listen 7000"]).startswith("bar by bar: bar 1 even, bar 2 even, bar 3 even, bar 4 swung"), "")]
    out += play_along()
    src = open(os.path.join(HERE, "run.py")).read()
    ns = {"__file__": os.path.join(HERE, "run.py"), "__name__": "selftest"}
    exec(src[:src.index("\ndef main(")], ns)
    with_m, without = ns["agent_prompt"](True), ns["agent_prompt"](False)
    out += [("the owner has the controls sheet", "## The controls sheet" in with_m and "SEQ held + FX" in with_m and "<!--" not in with_m, ""),
            ("--no-manual: no sheet, and told so", "## The controls sheet" not in without and "You have no manual." in without, "")]
    return out


def modern_senses():
    """MODERN, the layout the simulator starts in: the state says so, the owner's printed sheet is MODERN's (D-1950), PLAY
    held on STEPS names the patterns on its key side (D-1991) and picks one with a black key (D-1990). Each: (what, ok, said)"""
    sim = os.path.join(HERE, "..", "..", "build", "fm1_sim", "fm1_sim")
    d = os.path.join(OUT, "senses-modern")
    os.makedirs(d, exist_ok=True)

    def drawn(acts):                                 # the state the actions leave, and the texts drawn on the settled screen
        open(d + "/a.txt", "w").write("".join(a + "\n" for a in acts))
        subprocess.run([sim, d + "/a.txt", d + "/s.ppm", d + "/s.json", d + "/h.txt", d + "/t.ppm"],
                       env=dict(os.environ, FM1_SIM_DRAWN=d + "/d.json", FM1_SIM_DRAWN_SETTLED=d + "/t.json"), capture_output=True)
        return json.load(open(d + "/s.json")), [x["s"] for x in json.load(open(d + "/d.json"))["texts"]]
    st, _ = drawn([])
    kit = prefix("twobeats") + ["press SEQ"] + row(1) + steps([1, 9])
    held, texts = drawn(kit + ["down PLAY", "wait 1200"])
    picked, _ = drawn(kit + pick(3))
    import server as S
    _, layer = drawn(kit + S.lines_for("hold", {"button": "SEQ"}, 0))   # (the owner's hold, as server.py plays it)
    _, quick = drawn(kit + ["down SEQ"])                                # (a hold of ACTION_MS alone, the old simulator's)
    named = [S.key_of(x, 0) for x in ("white 1", "step 16", "black 1", "Black 11", "C4", "white 17", "black 12", 8)]
    src = open(os.path.join(HERE, "run.py")).read()
    ns = {"__file__": os.path.join(HERE, "run.py"), "__name__": "selftest"}
    exec(src[:src.index("\ndef main(")], ns)
    m = ns["agent_prompt"](True)
    return [("power-on: the simulator runs MODERN's controls", st["layout"] == "MODERN", st["layout"]),
            ("the owner's sheet is MODERN's: its TRACKS tab and PLAY's role, no LEGACY line", "### TRACKS: on TRACKS" in m
             and "- **PLAY held + the keys**: pattern" in m and "SEQ held + FX" not in m and "<!--" not in m, ""),
            ("PLAY held on STEPS: its key side names the patterns", held["page"] == 8 and {"P01", "P02"} <= set(texts), str(texts)),
            ("PLAY held + black key 3 on STEPS, stopped: pattern 3 at once, the transport still stopped",
             picked["tracks"][0]["playing"] == 3 and not picked["transport_running"], str(picked["tracks"][0]["playing"])),
            ("the owner's hold lasts long enough for SEQ's layer (mute) to show on STEPS; a 50 ms hold showed none",
             "mute" in layer and "mute" not in quick, "%s / %s" % (layer, quick)),
            ("keys named by place or note: white 1 F3, step 16 G5, black 1 F#3, black 11 F#5, C4; no white 17, black 12 or number",
             named == [1, 27, 2, 26, 8, None, None, None], str(named))]


def series_check():
    """The task series (series.py, server.py's task mode) through server.py itself: the twelve tasks of drums then roll,
    each by a working route (or left undone), task_done between them, a task's cap ending it; each segment's verdict and
    actions to done. Each: (what, ok, said)"""
    import series as SR
    E = lambda t, **a: (t, dict(a, expect="-"))
    key = lambda t, n: E(t, keys=[n])
    tapk = lambda n: key("play_key", n)
    held = lambda n, acts: [key("key_down", n)] + acts + [key("key_up", n)]
    sel = lambda n: [E("hold", button="SEL"), tapk(n), E("release", button="SEL")]
    switch = lambda b: [E("hold", button="PLAY"), tapk(b), E("release", button="PLAY"), E("wait", ms=2500)]
    clear = [E("hold", button="SEQ"), E("press", button="REC"), E("press", button="REC"), E("release", button="SEQ")]
    drums = [[tapk("white %d" % s) for s in (1, 5, 9, 13)],
             held("white 9", [E("turn", knob="K2", clicks=-20)]),
             [tapk("white 5")],
             held("white 13", [E("press", button="ARP")]),
             switch("black 2")[:3] + [tapk("white 3"), E("press", button="PLAY"), E("wait", ms=2500)] + switch("black 1") + switch("black 2") + switch("black 1"),
             clear]
    roll = [[E("press", button="REC")] + [x for n in ("C4", "D#4", "G4", "C5") for x in [tapk(n)] + [E("press", button="LFO")] * 3][:-3] + [E("press", button="REC")],
            sel("white 9") + [E("turn", knob="K2", clicks=-20), E("press", button="HOME")],   # (the selected step's STEP page, #2086)
            sel("white 5") + [tapk("D#4")],
            [E("press", button="REC")] + sel("white 13") + [E("press", button="ARP"), E("press", button="REC")],   # (step record)
            switch("black 2")[:3] + [E("press", button="REC"), tapk("A4"), E("press", button="REC"), E("press", button="PLAY"), E("wait", ms=2500)]
            + switch("black 1") + switch("black 2") + switch("black 1"),
            clear]
    plan = SR.tasks("drums") + SR.tasks("roll")
    name = "selftest-series"
    run_dir = os.path.join(SESSIONS, name)
    shutil.rmtree(run_dir, ignore_errors=True)
    os.makedirs(run_dir)
    plan[6]["cap"] = 3                              # (roll's enter: ended by its cap, undone)
    script = []
    for i, acts in enumerate(drums + roll):
        script += [tapk("white 1")] * 3 if i == 6 else acts + [E("task_done", result="reached", belief="-")]
    script.append(("done", {"result": "reached", "belief": "-"}))
    tf = os.path.join(run_dir, "tasks.json")
    json.dump({"run": name, "tasks": plan}, open(tf, "w"))
    json.dump({"order": "drums-roll", "tasks": plan}, open(os.path.join(run_dir, "series.json"), "w"))
    req = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {}}]
    req += [{"jsonrpc": "2.0", "id": i + 1, "method": "tools/call", "params": {"name": t, "arguments": a}} for i, (t, a) in enumerate(script)]
    env = {k: v for k, v in os.environ.items() if not k.startswith("FM1_SIM_")}
    r = subprocess.run([sys.executable, os.path.join(HERE, "server.py")], input="".join(json.dumps(x) + "\n" for x in req),
                       capture_output=True, text=True, env=dict(env, FM1_SIM_TASKS=tf))
    said = [" | ".join(c.get("text", "") for c in json.loads(ln)["result"]["content"] if c["type"] == "text") for ln in r.stdout.splitlines()[1:]]
    m = SR.grade_run(run_dir, None)
    done = [g["done"] for g in m["grades"]]
    want = [True] * 6 + [False] + [True] * 5
    return [("series: twelve segments, one per task, in order", SR.segments(run_dir) == ["%02d-%s" % (i + 1, t["name"]) for i, t in enumerate(plan)],
             str(SR.segments(run_dir))),
            ("series: each task done by its route; roll's enter ended by its cap of 3, undone", done == want, str(done)),
            ("series: the cap told the owner, and the next task given with its screen", any("Time is up" in s and "Task 8 of 12" in s for s in said), ""),
            ("series: actions to done counted (drums' enter: done at its fourth action)", m["grades"][0]["actions_to_done"] == 4,
             str(m["grades"][0]["actions_to_done"])),
            ("series: done refused while tasks remain; after the last, accepted", "There are tasks left" not in said[-1] and "Noted" in said[-1], said[-1][:200])]


SESSIONS = os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions")


def scripted(name, goal, script, params=None):
    """A bounded session (bounded.py) on the real simulator with a scripted owner, a stand-in encoder (it notes 9 things, the
    notebook keeps C) and a coach quoting the manual's HOME held + PRESET line; graded. (its folder, grade.py's verdict)"""
    import bounded as B
    import server as S
    from goals import GOALS
    real = next(ln for ln in B.manual_text().splitlines() if "HOME held + PRESET" in ln).strip()
    shutil.rmtree(os.path.join(SESSIONS, name), ignore_errors=True)
    os.environ["FM1_SIM_SESSION_NAME"] = name
    os.environ.pop("FM1_SIM_PREFIX", None)
    it = iter(script)

    def owner(system, content, schema):
        t, a = next(it)
        return {"thought": "-", "tool": t, "args": dict(a), "expect": "-"}, 0.0

    def enc(system, content, schema):
        if "coach" in system:
            return {"quotes": [real], "kind": "task flow"}, 0.0
        return {"notes": ["seen %d" % i for i in range(9)]}, 0.0
    S.SESSION = None
    B.run(GOALS[goal]["text"], owner, enc, enc, "persona", params, True, len(script), 1.0)
    d = os.path.join(SESSIONS, name)
    r = subprocess.run([sys.executable, os.path.join(HERE, "grade.py"), goal, d], capture_output=True, text=True)
    return d, json.loads(r.stdout)


def bounded():
    """The bounded owner (bounded.py, perceive.py, measures.py) without a model: a scripted owner and a stand-in encoder
    and coach on the real simulator. Each: (what, ok, what it said)"""
    import perceive as P
    import bounded as B
    import server as S
    from goals import GOALS
    sim = os.path.join(HERE, "..", "..", "build", "fm1_sim", "fm1_sim")
    sessions = os.path.join(HERE, "..", "..", "build", "fm1_sim", "sessions")
    d0 = os.path.join(OUT, "bounded-drawn")
    os.makedirs(d0, exist_ok=True)

    def drawn(acts):                                 # the screen and LEDs the actions leave, as the firmware drew them
        open(d0 + "/a.txt", "w").write("".join(a + "\n" for a in acts))
        subprocess.run([sim, d0 + "/a.txt", d0 + "/s.ppm", d0 + "/s.json", d0 + "/h.txt", d0 + "/t.ppm"],
                       env=dict(os.environ, FM1_SIM_DRAWN=d0 + "/d.json", FM1_SIM_DRAWN_SETTLED=d0 + "/t.json"), capture_output=True)
        return json.load(open(d0 + "/d.json")), json.load(open(d0 + "/t.json")), json.load(open(d0 + "/s.json"))["leds"]
    out = []
    on, _, leds0 = drawn([])
    g = P.glance(on, None, None, leds0, None)
    card_lines = P.card(on)["lines"]
    out.append(("glance at power-on: at most K (4) items, the quick start one item, none of its words",
                len(g) == 4 and g[0]["s"].startswith("a card (the quick start)") and not any(x["s"] in card_lines for x in g), str([x["s"] for x in g])))
    out.append(("K 2: two items", len(P.glance(on, None, None, leds0, None, k=2)) == 2, ""))
    dev, _, leds1 = drawn(["press HOME"])
    g = P.glance(dev, on, None, leds1, leds0)
    out.append(("the card dismissed: 'went away' first, then the device page's title", g[0]["s"].startswith("the card (the quick start) went away")
                and "MONOLITH D" in g[1]["s"], str([x["s"] for x in g])))
    run_, _, leds2 = drawn(["press HOME", "press PLAY"])
    g = P.glance(run_, dev, None, leds2, leds1)
    out.append(("PLAY: its light's change is in the glance", any("PLAY's light turned green" in x["s"] for x in g), str([x["s"] for x in g])))
    k = P.led_changes({"KEY 1": "lit", "KEY 8": "lit", "KEY 2": "lit"}, {"KEY 1": "lit"})
    out.append(("the keys' lights: one item naming the keys lit (a drum grid's steps, as a person sees them)",
                len(k) == 1 and k[0]["s"].endswith("now lit white keys 1, 5; black keys 1"), str(k)))
    sv, sv_settled, leds3 = drawn(["press HOME", "press SAVE"])
    g = P.glance(sv, dev, sv_settled, leds3, leds1)
    out.append(("SAVE: its message SAVED is a toast in the glance, first", g[0]["s"].startswith("SAVED") and "toast" in g[0]["why"], str(g[:2])))
    big = {"bg": 0, "card": "", "texts": [{"x": 8, "y": 40, "w": 50, "h": 14, "ink": 255, "paper": 0, "s": "A0"}]
           + [{"x": 8, "y": 60 + 20 * i, "w": 50, "h": 14, "ink": 255, "paper": 0, "s": "OLD %d" % i} for i in range(6)]}
    g = P.glance(big, {"bg": 0, "card": "", "texts": big["texts"][1:]}, None, {}, {})
    out.append(("a new line outranks six unchanged ones", g[0]["s"] == "A0" and g[0]["why"] == ["new"], str(g[:2])))
    # the notebook
    nb = B.Notebook(c=4, note_words=5, dropout=0.3, seed=7)
    nb.write(["one two three four five six seven"] + ["note %d" % i for i in range(9)])
    out.append(("notebook: at most C (4) notes, each at most its words (5)", len(nb.notes) == 4 and nb.notes[0] == "one two three four five", str(nb.notes)))
    fades = []
    for seed in (7, 7, 8):
        n2 = B.Notebook(c=8, dropout=0.3, seed=seed)
        n2.notes = ["n%d" % i for i in range(8)]
        fades.append([n2.forget(s) for s in range(1, 6)])
    out.append(("dropout: the same seed fades the same notes, another seed others", fades[0] == fades[1] and fades[0] != fades[2], str(fades[0][:2])))
    n3, n4 = B.Notebook(dropout=0.0), B.Notebook(dropout=1.0)
    n3.notes, n4.notes = ["a", "b"], ["a", "b"]
    out.append(("dropout 0 keeps every note, 1 fades every one", not n3.forget(1) and n3.notes == ["a", "b"] and n4.forget(1) == ["a", "b"] and not n4.notes, ""))
    # the coach: only lines of the manual reach the owner
    man = B.manual_text()
    real = next(ln for ln in man.splitlines() if "HOME held + PRESET" in ln).strip()
    said = B.coach("how do I change patch?", man, lambda *a: ({"quotes": [real, "Press the MAGIC button twice."], "kind": "task flow"}, 0.0))
    out.append(("coach: a quoted manual line reaches the owner (not the PRESET line inside it), a made-up one does not",
                said["lines"] == [real] and "MAGIC" not in said["told"] and said["rejected"] == ["Press the MAGIC button twice."]
                and said["kind"] == "task flow", said["told"][:160]))
    lfo = next(ln for ln in man.splitlines() if ln.strip() == "- **LFO**: play entry next")   # (the bounded skip run, step 11)
    said = B.coach("jump to the chorus next?", man, lambda *a: ({"quotes": ["**LFO**: play entry next (while the song shown plays)"], "kind": "transition"}, 0.0))
    out.append(("coach: the manual's line with the coach's words added: the line alone reaches the owner",
                said["lines"] == [lfo] and "while the song shown plays" not in said["told"] and lfo in said["told"] and not said["rejected"], said["told"]))
    said = B.coach("jump to the chorus next?", man, lambda *a: ({"quotes": ["**LFO** held + SEL: jump to the chorus at once"], "kind": "transition"}, 0.0))
    out.append(("coach: a made-up line in the manual's style still fails", not said["lines"] and "doesn't say" in said["told"], said["told"]))
    said = B.coach("can it make coffee?", man, lambda *a: ({"quotes": ["It makes coffee with SEQ."], "kind": "awareness"}, 0.0))
    out.append(("coach: nothing grounded, so the manual doesn't say", not said["lines"] and "doesn't say" in said["told"], said["told"]))
    shown, ls = B.manual({"do": "search", "query": "tap tempo"}, man)
    out.append(("manual search: a long line shows its parts that hold the words, each word for word, never cut mid-way",
                bool(ls) and all(p in man for ln in ls for p in ln.split(" … ")) and any("tap tempo" in ln for ln in ls)
                and not any(ln.endswith("...") for ln in ls), shown[:300]))

    def session(name, goal, script, params=None):  # a scripted bounded session, graded (measures.json with it)
        d, grade = scripted(name, goal, script, params)
        return d, [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))], grade, json.load(open(os.path.join(d, "measures.json")))
    d, log, grade, m = session("selftest-bounded-1", "patch", [
        ("look", {}), ("read", {}), ("manual", {"do": "search", "query": "patches"}), ("ask", {"question": "how do I change patch?"}),
        ("press", {"button": "HOME"}), ("hold", {"button": "HOME"}), ("turn", {"knob": "PRESET", "clicks": 1}),
        ("release", {"button": "HOME"}), ("done", {"result": "reached", "belief": "the next patch"})])
    acts = open(os.path.join(d, "actions.txt")).read().splitlines()
    by = {e["tool"]: e for e in log}
    lk, rd = by["look"], by["read"]
    out.append(("look: the picture with the card covered, logged with what it made out (not the card's words), a second passing",
                bool(lk.get("look")) and os.path.exists(os.path.join(d, lk["look"])) and any(re.fullmatch(r"\[a card with \d+ lines of text\]", x) for x in lk["seen"][0]["texts"])
                and "SELECT  devices" not in lk["seen"][0]["texts"] and acts[lk["lines"][0] - 1] == "wait 1000", str(lk.get("seen"))[:200]))
    out.append(("read: the card's words, logged, taking its reading time", rd["seen"][0]["how"] == "read" and "HOME  +  PRESET  patches" in rd["seen"][0]["texts"]
                and acts[rd["lines"][0] - 1] == "wait %d" % P.reading_ms("\n".join(rd["seen"][0]["texts"])), str(rd["seen"])[:200]))
    out.append(("the manual and the coach: logged with what they showed", by["manual"]["seen"][0]["how"] == "manual" and by["ask"]["coach"]["lines"] == [real], ""))
    bl = [json.loads(ln) for ln in open(os.path.join(d, "bounded.jsonl"))]
    out.append(("the notebook after each step: within C, logged (the start and every turn)", all(len(x["notebook"]) <= B.DEFAULTS["c"] for x in bl)
                and [x["step"] for x in bl] == [e["step"] for e in log], str(bl[-1])[:160]))
    ex = {x["row"]: x for x in m["exposure"]}
    tags = {e["step"]: e["rows"] for e in m["actions"]}
    turn = by["turn"]["step"]
    out.append(("measures: HOME held + PRESET tagged 'patch' from its effect", tags.get(turn) == ["patch"], str(tags)))
    out.append(("measures: 'patch' first shown by the read (the quick start's line), used 3 actions later, read 3 times before (read, manual, coach)",
                ex.get("patch", {}).get("first_shown_how") == "read" and ex["patch"]["first_shown_step"] == rd["step"]
                and ex["patch"]["actions_to_use"] == 3 and ex["patch"]["read_before"] == 3, str(ex.get("patch"))))
    out.append(("measures: reached, no false success; the route's sub-goal 'patch' reached at the turn", grade["reached"] and not m["false_success"]
                and bool(m["subgoals"]) and m["subgoals"][0]["reached_step"] == turn, str(m["subgoals"])))
    out.append(("measures: the first action towards 'patch' was HOME's tap (wrong)", m["subgoals"][0]["first_action_correct"] is False, ""))
    out.append(("measures: lostness from the screens (S, N, R)", m["lostness"]["S"] >= 2 and m["lostness"]["R"] is not None and m["lostness"]["L"] is not None, str(m["lostness"])))
    d, log, grade, m = session("selftest-bounded-2", "patch", [("hold", {"button": "HOME"}), ("turn", {"knob": "PRESET", "clicks": 1}),
                                                              ("release", {"button": "HOME"}), ("done", {"result": "reached", "belief": "-"})])
    out.append(("measures: HOME held as the first action starts the right gesture (correct)", m["subgoals"][0]["first_action_correct"] is True, str(m["subgoals"])))
    out.append(("measures: a row used but never shown says so", next(x for x in m["exposure"] if x["row"] == "patch")["first_shown_step"] is None, ""))
    d, log, grade, m = session("selftest-bounded-3", "patch", [("press", {"button": "HOME"}), ("done", {"result": "reached", "belief": "-"})])
    out.append(("measures: said reached, not reached: a false success", m["false_success"] and not grade["reached"], ""))
    d, log, grade, m = session("selftest-bounded-4", "patch", [("press", {"button": "HOME"}), ("press", {"button": "SAVE"}), ("look", {}),
                                                              ("press", {"button": "SAVE"}), ("wait", {"ms": 2000}), ("look", {}),
                                                              ("done", {"result": "gave_up", "belief": "-"})])
    looks = [e for e in log if e["tool"] == "look"]
    out.append(("toast: SAVED seen by a look a second after SAVE, gone by a look 2 s later (its 1.5 s, in simulated time)",
                any("SAVED" in t for t in looks[0]["seen"][0]["texts"]) and not any("SAVED" in t for t in looks[1]["seen"][0]["texts"]), str([e["seen"] for e in looks])[:300]))
    # fm1_sim --serve (server.py's one simulator process a session): what replays give, step by step
    import serve_check
    import server as S
    diff, n = serve_check.check(os.path.join(SESSIONS, "selftest-bounded-1"), every=1)
    out.append(("--serve: every step of a scripted session (looks, reads, the manual, the coach) as a replay gives it, byte for byte",
                not diff and n > 5, "; ".join(diff[:4])))
    d, log, grade, m = session("selftest-bounded-5", "patch", [("press", {"button": "HOME"}), ("hold", {"button": "HOME"}),
                                                              ("done", {"result": "gave_up", "belief": "-"})])
    S.run(["nonsense 1"], "press", {"button": "X", "expect": "-"})          # (a line the simulator refuses: its step is dropped)
    S.run(["turn PRESET 1", "up HOME"], "turn", {"knob": "PRESET", "clicks": 1, "expect": "-"})
    log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))]
    diff, n = serve_check.check(d, every=1)
    out.append(("--serve: a refused step is dropped and the session plays on as a replay without it",
                log[-2]["sim_rc"] == 3 and log[-1]["sim_rc"] == 0 and "nonsense 1" not in open(os.path.join(d, "actions.txt")).read() and not diff,
                "; ".join(diff[:4])))
    script = [("look", {}), ("read", {}), ("press", {"button": "HOME"}), ("play_key", {"keys": ["C4"]}), ("listen", {"ms": 500}),
              ("hold", {"button": "HOME"}), ("turn", {"knob": "PRESET", "clicks": 1}), ("release", {"button": "HOME"}), ("look", {}),
              ("done", {"result": "reached", "belief": "-"})]
    da, _ = scripted("selftest-serve-on", "patch", script)
    S.SERVE = False
    try:
        db, _ = scripted("selftest-serve-off", "patch", script)
    finally:
        S.SERVE = True
    la, lb = ([json.loads(ln) for ln in open(os.path.join(x, "log.jsonl"))] for x in (da, db))
    keys = ("tool", "heard", "heard_said", "busy", "lights", "around", "hands", "glance", "seen", "lines", "sim_rc")
    same = len(la) == len(lb) and all({k: a.get(k) for k in keys} == {k: b.get(k) for k in keys} for a, b in zip(la, lb)) and all(
        open(os.path.join(da, a["screen"]), "rb").read() == open(os.path.join(db, b["screen"]), "rb").read() for a, b in zip(la, lb))
    out.append(("the owner perceives the same with --serve as with replays (FM1_SIM_SERVE=0): screens, glances, hearing, lights", same, ""))
    # known gaps (known_gaps.json, gaps.py): which runs get which tips, and that a tip never fades and is left out of the measures
    import gaps
    ids = lambda goal, cond: [t["id"] for t in gaps.tips(goal, cond)]
    out.append(("known gaps: chorus gets the swing tip in every condition; skip's song queue only without the manual and bounded",
                all("swing-sixteenths" in ids("chorus", c) for c in ("attentive", "nomanual", "bounded")) and "song-cue" in ids("skip", "bounded")
                and "song-cue" in ids("skip", "nomanual") and "song-cue" not in ids("skip", "attentive"), str(ids("skip", "attentive"))))
    out.append(("known gaps: fill's tip without the manual only; undo for overdub; nothing for a goal that needs none",
                "fill" in ids("fill", "nomanual") and "fill" not in ids("fill", "bounded") and "undo" in ids("overdub", "nomanual")
                and ids("patch", "bounded") == [], str(ids("fill", "bounded"))))
    src = open(os.path.join(HERE, "run.py")).read()
    ns = {"__file__": os.path.join(HERE, "run.py"), "__name__": "selftest"}
    exec(src[:src.index("\ndef main(")], ns)
    tips = gaps.tips("skip", "bounded")
    att = ns["agent_prompt"](True, "attentive", gaps.tips("chorus", "attentive"))
    out.append(("known gaps: the attentive owner's instructions hold the tip", gaps.TOLD in att and "RATE 1/16" in att, ""))
    seen_sys = []
    it = iter([("press", {"button": "HOME"}), ("look", {}), ("wait", {"ms": 500}), ("listen", {"ms": 500}), ("done", {"result": "gave_up", "belief": "-"})])

    def owner(system, content, schema):
        seen_sys.append(system)
        t, a = next(it)
        return {"thought": "-", "tool": t, "args": dict(a), "expect": "-"}, 0.0

    def enc(system, content, schema):
        return {"notes": ["note %d" % i for i in range(9)]}, 0.0
    os.environ["FM1_SIM_SESSION_NAME"] = "selftest-gaps"
    os.environ["FM1_SIM_PREFIX"] = os.path.join(OUT, "skip-prefix.txt")
    open(os.environ["FM1_SIM_PREFIX"], "w").write("".join(a + "\n" for a in prefix("skip")))
    shutil.rmtree(os.path.join(SESSIONS, "selftest-gaps"), ignore_errors=True)
    S.SESSION = None
    B.run(GOALS["skip"]["text"], owner, enc, enc, ns["agent_prompt"](True, "bounded", tips), {"dropout": 1.0}, True, 10, 1.0)
    os.environ.pop("FM1_SIM_PREFIX")
    bl = [json.loads(ln) for ln in open(os.path.join(SESSIONS, "selftest-gaps", "bounded.jsonl"))]
    out.append(("known gaps: the bounded owner has its tip every turn, outside the notebook (dropout 1: every note fades, the tip stays)",
                len(seen_sys) == 5 and all(tips[0]["tip"] in s for s in seen_sys) and all(len(x.get("faded") or []) == len(bl[i - 1]["notebook"]) for i, x in enumerate(bl) if i and x["tool"] != "done")
                and not any(tips[0]["tip"] in n for x in bl for n in x["notebook"]), ""))
    d = os.path.join(SESSIONS, "selftest-bounded-2")                 # (the patch session above, told HOME held + PRESET as a tip)
    json.dump({"tips": [{"id": "patch", "row": "patch", "tip": "-"}]}, open(os.path.join(d, "run.json"), "w"))
    g = json.loads(subprocess.run([sys.executable, os.path.join(HERE, "grade.py"), "patch", d], capture_output=True, text=True).stdout)
    m = json.load(open(os.path.join(d, "measures.json")))
    ex = next(x for x in m["exposure"] if x["row"] == "patch")
    out.append(("known gaps: a row given as a tip is marked, and left out of first action right and exposure to use; reached still counts",
                ex["given"] and m["subgoals"][0]["given"] and m["first_action_correct"] is None and g["measures"]["rows_used"] == 0 and g["reached"], str(g["measures"])))
    os.remove(os.path.join(d, "run.json"))
    return out


def hearing():
    """How busy the sequence sounds (server.py busy_words): a drum loop's and a melodic line's hits a bar, from what the
    engine played; busier, sparser or the same as the last time the owner heard it, never changed by silence; told to the
    attentive owner (server.call) and the bounded one (its observations); --serve as replays. Each: (what, ok, what it said)"""
    import bounded as B
    import server as S
    import serve_check
    from goals import GOALS
    S.ON_RECORD = None
    said = lambda o: " | ".join(c["text"] for c in o if c["type"] == "text" and "hear" in c["text"])
    pre = os.path.join(OUT, "hearing-prefix.txt")

    def start(name, acts, open_it=True):
        os.makedirs(OUT, exist_ok=True)
        open(pre, "w").write("".join(a + "\n" for a in acts))
        os.environ["FM1_SIM_SESSION_NAME"], os.environ["FM1_SIM_PREFIX"] = name, pre
        shutil.rmtree(os.path.join(SESSIONS, name), ignore_errors=True)
        S.SESSION = None
        if open_it:
            S.session_check()
    rock = prefix("beat") + ROCK + ["press PLAY"]                   # (kick 1, 9; snare 5, 13; hats on the eighths: 12 hits a bar)
    start("selftest-hearing", rock)
    hear = lambda ms=2500: said(S.call("listen", {"ms": ms, "expect": "-"}))
    first = said(S.call("wait", {"ms": 500, "expect": "-"}))
    same = hear()
    S.run(steps(range(2, 17, 2)), "press", {})                     # (8 hats more, made unheard: the next hearing compares with 12)
    busier = hear()
    S.run(steps(range(2, 17, 2)), "press", {})
    sparser = hear()
    again = hear()
    before = dict(S.HEARD_BEFORE)
    stop = said(S.call("press", {"button": "PLAY", "expect": "-"}))
    kept = dict(S.HEARD_BEFORE)
    back = said(S.call("press", {"button": "PLAY", "expect": "-"}))
    short = hear(700)
    out = [("a drum loop: about 12 hits a bar, each drum's share, nothing to compare with yet",
            "about 12 hits a bar (CL HAT 8," in first and "before" not in first, first),
           ("heard again unchanged: the same as before", "about 12 hits a bar (CL HAT 8, KICK 2, SNARE 2), the same as before." in same, same),
           ("8 hats added: busier than before (12)", "about 20 hits a bar (CL HAT 16, KICK 2, SNARE 2), busier than before (12)." in busier, busier),
           ("taken out again: sparser than before (20)", "about 12 hits a bar (CL HAT 8, KICK 2, SNARE 2), sparser than before (20)." in sparser, sparser),
           ("and then unchanged: the same", "the same as before." in again, again),
           ("silence: no hits, no comparison, and what was heard before is kept", "you hear: silence." in stop and "busy" not in stop and kept == before, stop),
           ("started again: compared with the hearing before the silence", "about the same as before (12)" in back or "12 hits a bar" in back and "the same as before" in back, back),
           ("less than half a bar of whole beats: too short to tell", "too short a moment to tell how busy" in short and "a bar" not in short, short)]
    diff, n = serve_check.check(os.path.join(SESSIONS, "selftest-hearing"), every=1)
    out.append(("--serve: the hearing session as replays give it, byte for byte (its hits too)", not diff and n > 5, "; ".join(diff[:4])))
    start("selftest-hearing-melody", prefix("chorus"))             # (MONOLITH D's bassline: 8 notes in 16 steps, stopped)
    melody = said(S.call("press", {"button": "PLAY", "expect": "-"}))
    out.append(("a melodic line: about 8 notes a bar", "about 8 notes a bar." in melody, melody))
    seen, script = [], iter([("wait", {"ms": 500}), ("listen", {"ms": 2500}), ("done", {"result": "gave_up", "belief": "-"})])

    def owner(system, content, schema):
        seen.append(" ".join(c.get("text", "") for c in content))
        t, a = next(script)
        return {"thought": "-", "tool": t, "args": dict(a), "expect": "-"}, 0.0
    start("selftest-hearing-bounded", rock, False)
    B.run(GOALS["jam"]["text"], owner, lambda *a: ({"notes": []}, 0.0), None, "persona", None, True, 3, 1.0)
    out.append(("bounded: the glance's hearing says how busy (the start, then the listen against it)", len(seen) == 3
                and "about 12 hits a bar" in seen[0] and "the same as before." in seen[2], seen[-1][-400:]))
    os.environ.pop("FM1_SIM_PREFIX", None)
    return out


PAR = {"selftest-par-1": ("patch", [("press", {"button": "HOME"}), ("hold", {"button": "HOME"}), ("turn", {"knob": "PRESET", "clicks": 1}),
                                    ("release", {"button": "HOME"}), ("done", {"result": "reached", "belief": "-"})], True),
       "selftest-par-2": ("tempo", [("press", {"button": "HOME"}), ("hold", {"button": "PLAY"}), ("turn", {"knob": "PRESET", "clicks": -20}),
                                    ("release", {"button": "PLAY"}), ("listen", {"ms": 1000}), ("done", {"result": "reached", "belief": "-"})], True),
       "selftest-par-3": ("patch", [("press", {"button": "HOME"}), ("look", {}), ("press", {"button": "SEQ"}), ("listen", {"ms": 1500}),
                                    ("done", {"result": "gave_up", "belief": "-"})], False)}


def parallel():
    """Three bounded sessions at once, each in its own process (as run.py runs them side by side): each keeps to its own
    folder, actions and simulator, and grades as it should"""
    import serve_check
    ps = {n: subprocess.Popen([sys.executable, __file__, "--scripted", n], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) for n in PAR}
    got = {n: p.communicate() for n, p in ps.items()}
    out = []
    for n, (goal, script, want) in PAR.items():
        d = os.path.join(SESSIONS, n)
        try:
            res = json.loads(got[n][0].strip().splitlines()[-1])
            log = [json.loads(ln) for ln in open(os.path.join(d, "log.jsonl"))]
        except (ValueError, IndexError, OSError):
            out.append(("side by side: %s ran" % n, False, got[n][1][-300:]))
            continue
        diff, _ = serve_check.check(d, every=1)
        own = [e["tool"] for e in log if e["tool"] != "start"] == [t for t, _ in script]
        out.append(("side by side: %s (%s) kept its own steps, graded %s, and every step as a replay gives it" % (n, goal, "reached" if want else "not reached"),
                    own and res["reached"] == want and not diff, "%s %s" % (res.get("reached"), "; ".join(diff[:3]))))
    return out


def main():
    if sys.argv[1:2] == ["--scripted"]:            # (one of parallel()'s sessions, in a process of its own)
        goal, script, _ = PAR[sys.argv[2]]
        legacy_env(layout(goal) == "legacy")
        _, grade = scripted(sys.argv[2], goal, script)
        print(json.dumps({"reached": grade["reached"]}))
        return
    names = sys.argv[1:] or list(CASES)
    bad = 0
    if not sys.argv[1:] or "senses" in names:
        for what, ok, txt in modern_senses():
            bad += not ok
            print("%-4s senses     %s%s" % ("ok" if ok else "BAD", what, "" if ok else "   <- " + txt[:300]))
        legacy_env(True)                            # (on LEGACY goals' prefixes: LEGACY's controls)
        for what, ok, txt in senses():
            bad += not ok
            print("%-4s senses     (LEGACY) %s%s" % ("ok" if ok else "BAD", what, "" if ok else "   <- " + txt[:300]))
        legacy_env(False)
        names = [n for n in names if n != "senses"]
    if not sys.argv[1:] or "series" in names:
        for what, ok, txt in series_check():
            bad += not ok
            print("%-4s series     %s%s" % ("ok" if ok else "BAD", what, "" if ok else "   <- " + txt[:300]))
        names = [n for n in names if n != "series"]
    for part, f in (("bounded", bounded), ("parallel", parallel), ("hearing", hearing)):
        if not sys.argv[1:] or part in names:
            legacy_env(True)
            for what, ok, txt in f():
                bad += not ok
                print("%-4s %-10s (LEGACY) %s%s" % ("ok" if ok else "BAD", part, what, "" if ok else "   <- " + txt[:300]))
            legacy_env(False)
            names = [n for n in names if n != part]
    for goal in names:
        runs = [("pass", CASES[goal][0], True), ("fail", CASES[goal][1], False)] + ALT.get(goal, [])
        for i, (kind, acts, want) in enumerate(runs):
            got, seen = session(goal, "%d" % i, acts)   # (grade.py replays it on the goal's layout)
            ok = got == want
            bad += not ok
            print("%-4s %-10s %-6s %-5s %-48s reached=%-5s %s" % ("ok" if ok else "BAD", goal, layout(goal).upper(), "pass" if want else "fail", kind, got,
                                                               json.dumps(seen)[:220]))
    print("layer: not proved (no factory patch of 1.43 has two instruments to layer)" if "layer" not in names else "")
    sys.exit(1 if bad else 0)


main()
